/* SPDX-License-Identifier: AGPL-3.0-or-later
 * Gioco fuori casa, passo 4: holepunch del canale CTRL. Formati e sequenza dalle note
 * research_notes/Gioco fuori casa/segnalazione_psn.md (par. 2, 5, 7, 8), fatti ricavati
 * da chiaki-ng; le stringhe del protocollo PSN stanno in third_party/psn_oauth. Codice
 * scritto da zero. Tutte le piattaforme (solo UDP e callback).
 */
#include "dw/psn_punch.h"
#include "dw/crypto.h"
#include "dw/json.h"
#include "dw/log.h"
#include "dw/stun.h"
#include "psn_oauth.h"

#include <inttypes.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ------------------------------------------------------------ nomi */

const char *dw_psn_cand_type_name(dw_psn_cand_type t)
{
	switch (t) {
	case DW_PSN_CAND_STATIC: return "STATIC";
	case DW_PSN_CAND_LOCAL: return "LOCAL";
	case DW_PSN_CAND_STUN: return "STUN";
	case DW_PSN_CAND_DERIVED: return "DERIVED";
	default: return "?";
	}
}

const char *dw_psn_action_name(dw_psn_action a)
{
	switch (a) {
	case DW_PSN_ACT_OFFER: return "OFFER";
	case DW_PSN_ACT_RESULT: return "RESULT";
	case DW_PSN_ACT_ACCEPT: return "ACCEPT";
	case DW_PSN_ACT_TERMINATE: return "TERMINATE";
	default: return "?";
	}
}

const char *dw_psn_punch_stage_name(dw_psn_punch_stage s)
{
	switch (s) {
	case DW_PSN_ST_WAIT_OFFER: return "attesa dell'OFFER della console";
	case DW_PSN_ST_SEND_RESULT: return "conferma (RESULT) dell'OFFER della console";
	case DW_PSN_ST_SEND_OFFER: return "invio della nostra OFFER";
	case DW_PSN_ST_WAIT_RESULT: return "attesa della conferma della nostra OFFER";
	case DW_PSN_ST_CHECK: return "prova dei candidati (pacchetti da 88 byte)";
	case DW_PSN_ST_SEND_ACCEPT: return "invio dell'ACCEPT";
	case DW_PSN_ST_WAIT_ACCEPT: return "attesa dell'ACCEPT della console";
	case DW_PSN_ST_SEND_ACCEPT_RESULT: return "conferma (RESULT) dell'ACCEPT della console";
	case DW_PSN_ST_EXTRA: return "risposte alle richieste in più";
	case DW_PSN_ST_DONE: return "canale aperto";
	default: return "-";
	}
}

static dw_psn_cand_type cand_type_from(const char *s)
{
	if (strcmp(s, "LOCAL") == 0)
		return DW_PSN_CAND_LOCAL;
	if (strcmp(s, "STUN") == 0)
		return DW_PSN_CAND_STUN;
	if (strcmp(s, "DERIVED") == 0)
		return DW_PSN_CAND_DERIVED;
	return DW_PSN_CAND_STATIC; /* come chiaki-ng: un tipo sconosciuto vale STATIC */
}

static dw_psn_action action_from(const char *s)
{
	if (strcmp(s, "OFFER") == 0)
		return DW_PSN_ACT_OFFER;
	if (strcmp(s, "RESULT") == 0)
		return DW_PSN_ACT_RESULT;
	if (strcmp(s, "ACCEPT") == 0)
		return DW_PSN_ACT_ACCEPT;
	if (strcmp(s, "TERMINATE") == 0)
		return DW_PSN_ACT_TERMINATE;
	return DW_PSN_ACT_UNKNOWN;
}

/* "a.b.c.d" con 4 numeri da 0 a 255. */
static bool ipv4_text_ok(const char *s)
{
	struct sockaddr_in a;
	if (!s || !s[0] || strlen(s) > 15)
		return false;
	for (const char *p = s; *p; p++)
		if (!((*p >= '0' && *p <= '9') || *p == '.'))
			return false;
	return dw_addr_ipv4(s, 0, &a) == DW_OK;
}

static void ipv4_to_text(uint32_t ip_be, char *out, size_t cap)
{
	const uint8_t *b = (const uint8_t *)&ip_be;
	snprintf(out, cap, "%u.%u.%u.%u", b[0], b[1], b[2], b[3]);
}

void dw_psn_addr_for_log(const char *ip, char *out, size_t cap)
{
	struct sockaddr_in a;
	if (!ip || dw_addr_ipv4(ip, 0, &a) != DW_OK) {
		dw_strlcpy(out, "?", cap);
		return;
	}
	uint32_t host = ntohl(a.sin_addr.s_addr);
	dw_ip_class c = dw_ipv4_class(host);
	char pfx[24];
	dw_ipv4_prefix2(host, pfx, sizeof(pfx));
	if (c == DW_IP_PUBLIC)
		dw_strlcpy(out, "pubblico", cap);
	else if (c == DW_IP_CGNAT)
		snprintf(out, cap, "%s (CGNAT)", pfx);
	else
		dw_strlcpy(out, pfx, cap);
}

/* ------------------------------------------------------------ messaggi: lettura */

/* Il JSON della PS5 a volte ha "localPeerAddr": senza valore: si inserisce {} come fa
 * chiaki-ng. Ritorna una copia (da liberare) o NULL. */
static char *fix_peer_addr(const char *body, size_t len, bool *fixed)
{
	static const char key[] = "\"localPeerAddr\":";
	char *out = (char *)malloc(len + 3);
	if (!out)
		return NULL;
	memcpy(out, body, len);
	out[len] = '\0';
	*fixed = false;
	char *k = strstr(out, key);
	if (!k)
		return out;
	char *v = k + sizeof(key) - 1;
	char *p = v;
	while (*p == ' ')
		p++;
	if (*p == ',' || *p == '}') {
		size_t pre = (size_t)(v - out);
		memmove(v + 2, v, len - pre + 1);
		v[0] = '{';
		v[1] = '}';
		*fixed = true;
	}
	return out;
}

static bool get_int(const char *json, size_t len, const char *key, int *out)
{
	int64_t v;
	if (dw_json_get_int64(json, len, key, &v) != DW_OK || v < -2147483647LL || v > 2147483647LL)
		return false;
	*out = (int)v;
	return true;
}

static void parse_candidates(const char *arr, size_t arr_len, dw_psn_sess_msg *m)
{
	int count = dw_json_array_len(arr, arr_len);
	if (count < 0)
		return;
	m->n_cand_total = count;
	for (int i = 0; i < count; i++) {
		const char *el;
		size_t el_len;
		char type[16], addr[64], maddr[64];
		int port = -1, mport = 0;
		if (dw_json_array_at(arr, arr_len, i, &el, &el_len) != DW_OK || dw_json_value_kind(el, el_len) != 'o' ||
		    dw_json_get_string(el, el_len, "type", type, sizeof(type), NULL) != DW_OK ||
		    dw_json_get_string(el, el_len, "addr", addr, sizeof(addr), NULL) != DW_OK ||
		    !get_int(el, el_len, "port", &port) || port <= 0 || port > 65535 || !ipv4_text_ok(addr) ||
		    m->n_cand >= DW_PSN_CANDIDATES_MAX) {
			m->n_cand_skipped++;
			continue;
		}
		dw_psn_candidate *c = &m->cand[m->n_cand++];
		memset(c, 0, sizeof(*c));
		c->type = cand_type_from(type);
		dw_strlcpy(c->addr, addr, sizeof(c->addr));
		if (dw_json_get_string(el, el_len, "mappedAddr", maddr, sizeof(maddr), NULL) == DW_OK &&
		    ipv4_text_ok(maddr))
			dw_strlcpy(c->mapped_addr, maddr, sizeof(c->mapped_addr));
		else
			dw_strlcpy(c->mapped_addr, "0.0.0.0", sizeof(c->mapped_addr));
		if (get_int(el, el_len, "mappedPort", &mport) && mport >= 0 && mport <= 65535)
			c->mapped_port = (uint16_t)mport;
		c->port = (uint16_t)port;
	}
}

dw_err dw_psn_sess_msg_parse(const char *body, size_t len, dw_psn_sess_msg *out)
{
	memset(out, 0, sizeof(*out));
	bool fixed = false;
	char *j = fix_peer_addr(body, len, &fixed);
	if (!j)
		return DW_ERR_BUFFER;
	size_t jl = strlen(j);
	dw_err rc = DW_ERR_PARSE;
	char action[24];
	const char *cr;
	size_t cr_len;
	out->peer_addr_fixed = fixed;
	if (dw_json_get_string(j, jl, "action", action, sizeof(action), NULL) != DW_OK ||
	    !get_int(j, jl, "reqId", &out->req_id) || !get_int(j, jl, "error", &out->error) ||
	    dw_json_get_raw(j, jl, "connRequest", &cr, &cr_len) != DW_OK || dw_json_value_kind(cr, cr_len) != 'o')
		goto out;
	out->action = action_from(action);
	rc = DW_OK;
	if (dw_json_list_keys(cr, cr_len, NULL, 0) <= 0)
		goto out; /* connRequest vuoto (RESULT) */
	out->has_conn = true;
	if (!get_int(cr, cr_len, "sid", &out->sid) || !get_int(cr, cr_len, "peerSid", &out->peer_sid)) {
		rc = DW_ERR_PARSE;
		goto out;
	}
	get_int(cr, cr_len, "natType", &out->nat_type);
	char hid[64];
	if (dw_json_get_string(cr, cr_len, "localHashedId", hid, sizeof(hid), NULL) == DW_OK && hid[0]) {
		uint8_t tmp[48];
		int n = dw_base64_decode(hid, strlen(hid), tmp, sizeof(tmp));
		if (n > 0) {
			size_t take = (size_t)n < DW_PSN_HASHED_ID_SIZE ? (size_t)n : DW_PSN_HASHED_ID_SIZE;
			memcpy(out->hashed_id, tmp, take);
			out->hashed_id_len = (size_t)n;
		}
		memset(tmp, 0, sizeof(tmp));
	}
	memset(hid, 0, sizeof(hid));
	const char *arr;
	size_t arr_len;
	if (dw_json_get_raw(cr, cr_len, "candidate", &arr, &arr_len) == DW_OK &&
	    dw_json_value_kind(arr, arr_len) == 'a')
		parse_candidates(arr, arr_len, out);
out:
	memset(j, 0, jl);
	free(j);
	return rc;
}

dw_err dw_psn_sess_msg_from_push(const char *json, size_t len, dw_psn_sess_msg *out)
{
	memset(out, 0, sizeof(*out));
	const char *v;
	size_t vl;
	if (dw_json_pointer(json, len, "/body/data/sessionMessage/payload", &v, &vl) != DW_OK ||
	    dw_json_value_kind(v, vl) != 's')
		return DW_ERR_INVALID;
	char *payload = (char *)malloc(vl + 1);
	if (!payload)
		return DW_ERR_BUFFER;
	size_t pl = 0;
	dw_err rc = dw_json_value_string(v, vl, payload, vl + 1, &pl);
	if (rc == DW_OK) {
		const char *b = strstr(payload, dw_psn_msg_body_marker);
		rc = b ? dw_psn_sess_msg_parse(b + strlen(dw_psn_msg_body_marker),
		                               pl - (size_t)(b - payload) - strlen(dw_psn_msg_body_marker), out)
		       : DW_ERR_PARSE;
	}
	memset(payload, 0, vl + 1);
	free(payload);
	return rc;
}

/* ------------------------------------------------------------ messaggi: scrittura */

/* Appende con snprintf; false se non sta. */
static bool app(char *out, size_t cap, size_t *o, const char *fmt, ...) DW_PRINTF(4, 5);

static bool app(char *out, size_t cap, size_t *o, const char *fmt, ...)
{
	if (*o >= cap)
		return false;
	va_list ap;
	va_start(ap, fmt);
	int n = vsnprintf(out + *o, cap - *o, fmt, ap);
	va_end(ap);
	if (n < 0 || (size_t)n >= cap - *o)
		return false;
	*o += (size_t)n;
	return true;
}

int dw_psn_msg_body(dw_psn_action a, int req_id, const dw_psn_conn_req *cr, char *out, size_t cap)
{
	if (!out || cap == 0 || a == DW_PSN_ACT_UNKNOWN)
		return -1;
	size_t o = 0;
	bool ok = app(out, cap, &o, "{\"action\":\"%s\",\"reqId\":%d,\"error\":0,\"connRequest\":",
	              dw_psn_action_name(a), req_id);
	if (ok && !cr) {
		ok = app(out, cap, &o, "{}}");
	} else if (ok) {
		static const uint8_t zero_skey[16] = {0};
		char skey[32], hid[48] = "";
		if (dw_base64_encode(zero_skey, sizeof(zero_skey), skey, sizeof(skey)) < 0 ||
		    (cr->hashed_id &&
		     dw_base64_encode(cr->hashed_id, DW_PSN_HASHED_ID_SIZE, hid, sizeof(hid)) < 0))
			ok = false;
		ok = ok && app(out, cap, &o, "{\"sid\":%d,\"peerSid\":%d,\"skey\":\"%s\",\"natType\":%d,\"candidate\":[",
		               cr->sid, cr->peer_sid, skey, cr->nat_type);
		for (int i = 0; ok && i < cr->n_cand; i++) {
			const dw_psn_candidate *c = &cr->cand[i];
			const char *maddr = c->mapped_addr[0] ? c->mapped_addr : "0.0.0.0";
			if (!ipv4_text_ok(c->addr) || !ipv4_text_ok(maddr)) {
				ok = false;
				break;
			}
			ok = app(out, cap, &o,
			         "%s{\"type\":\"%s\",\"addr\":\"%s\",\"mappedAddr\":\"%s\",\"port\":%u,\"mappedPort\":%u}",
			         i ? "," : "", dw_psn_cand_type_name(c->type), c->addr, maddr, (unsigned)c->port,
			         (unsigned)c->mapped_port);
		}
		ok = ok && app(out, cap, &o,
		               "],\"defaultRouteMacAddr\":\"\",\"localPeerAddr\":{\"accountId\":\"%" PRIu64
		               "\",\"platform\":\"%s\"},\"localHashedId\":\"%s\"}}",
		               cr->account_id, dw_psn_msg_peer_platform, hid);
		memset(hid, 0, sizeof(hid));
	}
	if (!ok) {
		memset(out, 0, cap);
		return -1;
	}
	return (int)o;
}

static bool hex_id_ok(const char *s)
{
	size_t n = s ? strlen(s) : 0;
	if (n < 16 || n > 64)
		return false;
	for (size_t i = 0; i < n; i++) {
		char c = s[i];
		if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F')))
			return false;
	}
	return true;
}

int dw_psn_msg_envelope(const char *body, uint64_t account_id, const char *console_duid, char *out,
                        size_t cap)
{
	if (!out || cap == 0 || !body || account_id == 0 || !hex_id_ok(console_duid))
		return -1;
	size_t o = 0;
	bool ok = app(out, cap, &o, "{\"channel\":\"%s\",\"payload\":\"%s", dw_psn_msg_channel,
	              dw_psn_msg_payload_prefix);
	/* il corpo diventa una stringa JSON: virgolette e barre con la barra davanti */
	for (const char *p = body; ok && *p; p++) {
		if ((unsigned char)*p < 0x20) {
			ok = false;
			break;
		}
		if (o + 3 >= cap) {
			ok = false;
			break;
		}
		if (*p == '"' || *p == '\\')
			out[o++] = '\\';
		out[o++] = *p;
	}
	if (ok) {
		out[o] = '\0';
		char duid[72];
		size_t dl = strlen(console_duid);
		for (size_t i = 0; i <= dl; i++)
			duid[i] = (console_duid[i] >= 'A' && console_duid[i] <= 'F') ? (char)(console_duid[i] + 32)
			                                                            : console_duid[i];
		ok = app(out, cap, &o,
		         "\",\"to\":[{\"accountId\":\"%" PRIu64 "\",\"deviceUniqueId\":\"%s\",\"platform\":\"PS5\"}]}",
		         account_id, duid);
		memset(duid, 0, sizeof(duid));
	}
	if (!ok) {
		memset(out, 0, cap);
		return -1;
	}
	return (int)o;
}

/* ------------------------------------------------------------ pacchetti da 88 byte */

static void put16(uint8_t *p, uint16_t v)
{
	p[0] = (uint8_t)(v >> 8);
	p[1] = (uint8_t)v;
}

static void put_ids(uint8_t *out, uint32_t type, const dw_psn_punch_ids *ids)
{
	memset(out, 0, DW_PSN_PUNCH_MSG_SIZE);
	out[0] = (uint8_t)(type >> 24);
	out[1] = (uint8_t)(type >> 16);
	out[2] = (uint8_t)(type >> 8);
	out[3] = (uint8_t)type;
	memcpy(out + 0x04, ids->hashed_local, DW_PSN_HASHED_ID_SIZE);
	memcpy(out + 0x24, ids->hashed_console, DW_PSN_HASHED_ID_SIZE);
	put16(out + 0x44, ids->sid_local);
	put16(out + 0x46, ids->sid_console);
}

void dw_psn_punch_build_request(const dw_psn_punch_ids *ids, const uint8_t req_id[5],
                                uint8_t out[DW_PSN_PUNCH_MSG_SIZE])
{
	put_ids(out, DW_PSN_PUNCH_REQ, ids);
	memcpy(out + 0x4B, req_id, 5);
}

void dw_psn_punch_build_response(const dw_psn_punch_ids *ids, const uint8_t req[DW_PSN_PUNCH_MSG_SIZE],
                                 uint32_t console_ip_be, uint16_t console_port,
                                 uint8_t out[DW_PSN_PUNCH_MSG_SIZE])
{
	put_ids(out, DW_PSN_PUNCH_RESP, ids);
	memcpy(out + 0x4B, req + 0x4B, 5);
	const uint8_t *ip = (const uint8_t *)&console_ip_be;
	put16(out + 0x50, ids->sid_local);
	put16(out + 0x52, ids->sid_console);
	put16(out + 0x54, ids->sid_local);
	for (int i = 0; i < 4; i++)
		out[0x50 + i] ^= ip[i];
	out[0x54] ^= (uint8_t)(console_port >> 8);
	out[0x55] ^= (uint8_t)console_port;
}

int dw_psn_punch_kind(const uint8_t *buf, size_t len)
{
	if (!buf || len != DW_PSN_PUNCH_MSG_SIZE)
		return 0;
	uint32_t t = (uint32_t)buf[0] << 24 | (uint32_t)buf[1] << 16 | (uint32_t)buf[2] << 8 | buf[3];
	return t == DW_PSN_PUNCH_REQ ? 1 : t == DW_PSN_PUNCH_RESP ? 2 : 0;
}

/* ------------------------------------------------------------ preparazione */

dw_err dw_psn_punch_init(dw_psn_punch *p, uint64_t account_id)
{
	if (!p)
		return DW_ERR_INVALID;
	memset(p, 0, sizeof(*p));
	p->sock = DW_INVALID_SOCKET;
	p->account_id = account_id;
	p->next_req_id = 1;
	p->console_offer_req_id = -1;
	p->stale_offer_req_id = -1;
	uint8_t sid[2];
	if (dw_random_bytes(sid, sizeof(sid)) != DW_OK ||
	    dw_random_bytes(p->ids.hashed_local, sizeof(p->ids.hashed_local)) != DW_OK)
		return DW_ERR_CRYPTO;
	p->ids.sid_local = (uint16_t)(sid[0] << 8 | sid[1]);
	return DW_OK;
}

dw_err dw_psn_punch_init_data(dw_psn_punch *data, const dw_psn_punch *ctrl)
{
	if (!data || !ctrl || !ctrl->established)
		return DW_ERR_INVALID;
	memset(data, 0, sizeof(*data));
	data->sock = DW_INVALID_SOCKET;
	data->ids = ctrl->ids;
	data->next_req_id = ctrl->next_req_id;
	data->offer_peer_sid = ctrl->ids.sid_console;
	data->is_data = true;
	data->account_id = ctrl->account_id;
	data->console_offer_req_id = -1;
	data->stale_offer_req_id = ctrl->console_offer_req_id;
	data->stale_offer_port = ctrl->console_offer_port;
	return DW_OK;
}

static void set_cand(dw_psn_candidate *c, dw_psn_cand_type t, const char *addr, uint16_t port)
{
	memset(c, 0, sizeof(*c));
	c->type = t;
	dw_strlcpy(c->addr, addr, sizeof(c->addr));
	dw_strlcpy(c->mapped_addr, "0.0.0.0", sizeof(c->mapped_addr));
	c->port = port;
}

dw_err dw_psn_punch_open(dw_psn_punch *p, const struct sockaddr_in *route,
                         const struct sockaddr_in *stun, int n_stun, int stun_timeout_ms)
{
	if (!p || !route)
		return DW_ERR_INVALID;
	p->sock = dw_udp_open();
	if (!dw_sock_valid(p->sock))
		return DW_ERR_NETWORK;
	if (dw_sock_bind_any(p->sock, 0) != DW_OK) {
		dw_psn_punch_close(p);
		return DW_ERR_NETWORK;
	}
	p->local_port = dw_sock_local_port(p->sock);
	if (dw_net_local_ipv4_for(route, &p->local_ip_be) != DW_OK || p->local_port == 0) {
		DW_LOGE("punch: IP locale non trovato (nessuna rete?)");
		dw_psn_punch_close(p);
		return DW_ERR_NETWORK;
	}
	ipv4_to_text(p->local_ip_be, p->local_ip, sizeof(p->local_ip));
	/* STUN sullo stesso socket: l'indirizzo pubblico che vedrà anche la console */
	uint64_t t0 = dw_time_ms();
	for (int i = 0; i < n_stun && !p->stun_ok; i++) {
		uint32_t ip = 0;
		uint16_t port = 0;
		dw_err se = dw_stun_query_idle(p->sock, &stun[i], stun_timeout_ms, p->idle, p->idle_user, &ip, &port);
		if (se == DW_ERR_CANCELLED) { /* idle ha chiesto di smettere */
			dw_psn_punch_close(p);
			return DW_ERR_CANCELLED;
		}
		if (se == DW_OK && ip && port) {
			p->stun_ok = true;
			p->stun_ip = ip;
			p->stun_port = port;
		}
	}
	p->stun_ms = (uint32_t)(dw_time_ms() - t0);
	/* ordine come l'app ufficiale (via chiaki-ng): STUN per primo, poi STATIC, poi LOCAL */
	p->n_local = 0;
	if (p->stun_ok) {
		char pub[16];
		ipv4_to_text(htonl(p->stun_ip), pub, sizeof(pub));
		if (p->stun_port != p->local_port)
			set_cand(&p->local_cand[p->n_local++], DW_PSN_CAND_STUN, pub, p->stun_port);
		set_cand(&p->local_cand[p->n_local++], DW_PSN_CAND_STATIC, pub, p->local_port);
	}
	set_cand(&p->local_cand[p->n_local++], DW_PSN_CAND_LOCAL, p->local_ip, p->local_port);
	return DW_OK;
}

void dw_psn_punch_close(dw_psn_punch *p)
{
	if (!p)
		return;
	if (dw_sock_valid(p->sock))
		dw_sock_close(p->sock);
	p->sock = DW_INVALID_SOCKET;
}

/* ------------------------------------------------------------ sequenza */

static uint32_t since(uint64_t t0) { return (uint32_t)(dw_time_ms() - t0); }

static dw_err send_body(dw_psn_punch *p, const dw_psn_signal *sig, dw_psn_action a, int req_id,
                        const dw_psn_conn_req *cr)
{
	char body[2048];
	int n = dw_psn_msg_body(a, req_id, cr, body, sizeof(body));
	if (n < 0)
		return DW_ERR_BUFFER;
	dw_err e = sig->send(sig->user, body);
	memset(body, 0, sizeof(body));
	(void)p;
	return e;
}

bool dw_psn_punch_is_stale_offer(const dw_psn_punch *p, const dw_psn_sess_msg *m)
{
	if (!p || !m || m->action != DW_PSN_ACT_OFFER || p->stale_offer_req_id < 0 ||
	    m->req_id != p->stale_offer_req_id)
		return false;
	if (!m->has_conn || m->n_cand == 0 || p->stale_offer_port == 0)
		return true;
	for (int i = 0; i < m->n_cand; i++)
		if (m->cand[i].port == p->stale_offer_port)
			return true;
	return false; /* stesso reqId ma altre porte: è un'OFFER nuova */
}

/* Attende un messaggio dell'azione voluta (e, se req_id >= 0, con quel reqId). Le OFFER
 * ripetute della console si confermano con RESULT se confirm_offers; TERMINATE
 * interrompe. */
static dw_err wait_msg(dw_psn_punch *p, const dw_psn_signal *sig, dw_psn_action want, int req_id,
                       bool confirm_offers, dw_psn_sess_msg *m)
{
	uint64_t deadline = dw_time_ms() + DW_PSN_PUNCH_MSG_WAIT_MS;
	while (true) {
		uint64_t now = dw_time_ms();
		if (now >= deadline)
			return DW_ERR_TIMEOUT;
		dw_err e = sig->next(sig->user, (int)(deadline - now), m);
		if (e != DW_OK)
			return e;
		if (m->peer_addr_fixed)
			p->peer_addr_fixed = true;
		if (m->action == DW_PSN_ACT_TERMINATE) {
			p->terminated = true;
			DW_LOGW("punch: la console ha mandato TERMINATE");
			return DW_ERR_REFUSED;
		}
		/* punch DATA: ripetizione in ritardo dell'OFFER CTRL della console, da confermare
		 * e scartare (non è l'OFFER del canale DATA) */
		if (dw_psn_punch_is_stale_offer(p, m)) {
			p->stale_offers++;
			DW_LOGD("punch: OFFER CTRL ripetuta (reqId %d) durante il punch DATA: confermata e scartata",
			        m->req_id);
			e = send_body(p, sig, DW_PSN_ACT_RESULT, m->req_id, NULL);
			if (e != DW_OK)
				return e;
			continue;
		}
		if (m->action == want && (want != DW_PSN_ACT_OFFER || m->has_conn) &&
		    (req_id < 0 || m->req_id == req_id))
			return DW_OK;
		if (m->action == DW_PSN_ACT_OFFER && confirm_offers) {
			p->dup_offers++;
			e = send_body(p, sig, DW_PSN_ACT_RESULT, m->req_id, NULL);
			if (e != DW_OK)
				return e;
			continue;
		}
		p->other_msgs++;
	}
}

typedef struct {
	dw_psn_candidate cand[DW_PSN_CANDIDATES_MAX + DW_PSN_DERIVED_MAX];
	struct sockaddr_in addr[DW_PSN_CANDIDATES_MAX + DW_PSN_DERIVED_MAX];
	bool valid[DW_PSN_CANDIDATES_MAX + DW_PSN_DERIVED_MAX];
	int responses[DW_PSN_CANDIDATES_MAX + DW_PSN_DERIVED_MAX];
	int n;
} cand_set;

static bool same_addr(const struct sockaddr_in *a, const struct sockaddr_in *b)
{
	return a->sin_addr.s_addr == b->sin_addr.s_addr && a->sin_port == b->sin_port;
}

static void send_requests(dw_psn_punch *p, cand_set *cs, const uint8_t req[DW_PSN_PUNCH_MSG_SIZE])
{
	for (int i = 0; i < cs->n; i++) {
		if (!cs->valid[i])
			continue;
		if (dw_sock_sendto(p->sock, req, DW_PSN_PUNCH_MSG_SIZE, &cs->addr[i]) == DW_PSN_PUNCH_MSG_SIZE)
			p->req_sent++;
	}
}

static void respond(dw_psn_punch *p, const uint8_t *req, const struct sockaddr_in *to)
{
	uint8_t resp[DW_PSN_PUNCH_MSG_SIZE];
	dw_psn_punch_build_response(&p->ids, req, to->sin_addr.s_addr, ntohs(to->sin_port), resp);
	if (dw_sock_sendto(p->sock, resp, sizeof(resp), to) == (int)sizeof(resp))
		p->resp_sent++;
}

/* Attende un datagramma fino a ms, chiamando idle ogni ~100 ms, anche se i datagrammi non smettono di arrivare (prima
 * solo nel silenzio: con un pacchetto ogni 50 ms il disegno e O si fermavano, controllo 1.0, A4). Ritorna i byte, 0 alla
 * scadenza, -1 errore, -2 annullato. */
static int recv_idle(dw_psn_punch *p, const dw_psn_signal *sig, uint8_t *buf, size_t cap,
                     struct sockaddr_in *from, int ms)
{
	uint64_t deadline = dw_time_ms() + (uint64_t)ms;
	while (true) {
		uint64_t now = dw_time_ms();
		if (now - p->idle_ms >= 100) {
			p->idle_ms = now;
			if (sig->idle && sig->idle(sig->user))
				return -2;
		}
		if (now >= deadline)
			return 0;
		int slice = (int)(deadline - now);
		if (slice > 100)
			slice = 100;
		int n = dw_sock_recvfrom_timeout(p->sock, buf, cap, from, slice);
		if (n != 0)
			return n;
	}
}

/* Risponde alle richieste da 88 byte della console scelta finché per 1 s non ne arrivano
 * altre (come chiaki-ng), e al massimo per DW_PSN_PUNCH_EXTRA_MAX_MS. *count conta le richieste risposte.
 * false = annullato da chi chiama. */
static bool answer_requests(dw_psn_punch *p, const dw_psn_signal *sig, int *count)
{
	uint8_t buf[DW_PSN_PUNCH_MSG_SIZE + 64];
	const uint64_t fine = dw_time_ms() + DW_PSN_PUNCH_EXTRA_MAX_MS;
	uint64_t deadline = dw_time_ms() + DW_PSN_PUNCH_EXTRA_MS;
	while (true) {
		uint64_t now = dw_time_ms();
		if (deadline > fine)
			deadline = fine;
		if (now >= deadline)
			return true;
		struct sockaddr_in from;
		int n = recv_idle(p, sig, buf, sizeof(buf), &from, (int)(deadline - now));
		if (n == -2)
			return false;
		if (n <= 0)
			return true;
		if (!same_addr(&from, &p->peer) || dw_psn_punch_kind(buf, (size_t)n) != 1)
			continue;
		(*count)++;
		respond(p, buf, &p->peer);
		deadline = dw_time_ms() + DW_PSN_PUNCH_EXTRA_MS; /* 1 s dall'ultima */
	}
}

/* Passo e: prova dei candidati della console. */
static dw_err check_candidates(dw_psn_punch *p, const dw_psn_signal *sig, const dw_psn_sess_msg *offer)
{
	cand_set *cs = (cand_set *)calloc(1, sizeof(*cs));
	if (!cs)
		return DW_ERR_BUFFER;
	for (int i = 0; i < offer->n_cand; i++) {
		cs->cand[cs->n] = offer->cand[i];
		cs->valid[cs->n] = dw_addr_ipv4(offer->cand[i].addr, offer->cand[i].port, &cs->addr[cs->n]) == DW_OK;
		cs->n++;
	}
	uint8_t req_id[5], req[DW_PSN_PUNCH_MSG_SIZE], buf[DW_PSN_PUNCH_MSG_SIZE + 64];
	dw_err rc = DW_ERR_CRYPTO;
	if (dw_random_bytes(req_id, sizeof(req_id)) != DW_OK)
		goto out;
	dw_psn_punch_build_request(&p->ids, req_id, req);
	send_requests(p, cs, req);
	p->rounds = 1;
	/* un giro ogni 500 ms anche se arrivano pacchetti (le richieste della console non
	 * devono fermare i nostri invii), al massimo 20 giri */
	uint64_t next_round = dw_time_ms() + DW_PSN_PUNCH_ROUND_MS;
	int selected = -1;
	rc = DW_ERR_TIMEOUT;
	while (selected < 0) {
		uint64_t now = dw_time_ms();
		if (now >= next_round) {
			if (p->rounds >= DW_PSN_PUNCH_ROUNDS)
				goto out; /* nessuna risposta utile */
			p->rounds++;
			send_requests(p, cs, req);
			next_round = now + DW_PSN_PUNCH_ROUND_MS;
			continue;
		}
		struct sockaddr_in from;
		int n = recv_idle(p, sig, buf, sizeof(buf), &from, (int)(next_round - now));
		if (n == -2) {
			rc = DW_ERR_CANCELLED; /* idle ha chiesto di smettere */
			goto out;
		}
		if (n < 0) {
			rc = DW_ERR_NETWORK;
			goto out;
		}
		if (n == 0)
			continue;
		int kind = dw_psn_punch_kind(buf, (size_t)n);
		if (kind == 0) {
			p->ignored++; /* per esempio una risposta STUN in ritardo */
			continue;
		}
		int idx = -1;
		for (int i = 0; i < cs->n && idx < 0; i++)
			if (cs->valid[i] && same_addr(&cs->addr[i], &from))
				idx = i;
		if (idx < 0) {
			/* candidato DERIVED: la console ci raggiunge da un indirizzo non annunciato */
			if (p->derived >= DW_PSN_DERIVED_MAX || cs->n >= (int)DW_ARRAY_LEN(cs->cand)) {
				p->ignored++;
				continue;
			}
			idx = cs->n++;
			dw_psn_candidate *c = &cs->cand[idx];
			memset(c, 0, sizeof(*c));
			c->type = DW_PSN_CAND_DERIVED;
			ipv4_to_text(from.sin_addr.s_addr, c->addr, sizeof(c->addr));
			dw_strlcpy(c->mapped_addr, "0.0.0.0", sizeof(c->mapped_addr));
			c->port = ntohs(from.sin_port);
			cs->addr[idx] = from;
			cs->valid[idx] = true;
			p->derived++;
		}
		if (kind == 1) {
			p->req_from_console++;
			respond(p, buf, &cs->addr[idx]);
			if (cs->cand[idx].type == DW_PSN_CAND_DERIVED && cs->responses[idx] == 0 &&
			    dw_sock_sendto(p->sock, req, sizeof(req), &cs->addr[idx]) == (int)sizeof(req))
				p->req_sent++;
			continue;
		}
		if (memcmp(buf + 0x4B, req_id, sizeof(req_id)) != 0) {
			p->resp_bad_id++;
			continue;
		}
		p->resp_received++;
		cs->responses[idx]++;
		selected = idx;
	}
	p->chosen = cs->cand[selected];
	p->peer = cs->addr[selected];
	/* Come chiaki-ng: dopo la scelta si aspettano le richieste della console dal candidato
	 * scelto e si risponde (fino a 1 s dall'ultima). La console manda l'ACCEPT solo se la
	 * sua prova riesce, cioè se le abbiamo risposto almeno una volta. */
	if (!answer_requests(p, sig, &p->post_requests)) {
		rc = DW_ERR_CANCELLED;
		goto out;
	}
	if (p->req_from_console == 0 && p->post_requests == 0) {
		DW_LOGW("punch: la console non ha mandato richieste da 88 byte (firewall del PC?)");
		rc = DW_ERR_TIMEOUT;
		goto out;
	}
	/* Nell'ACCEPT il candidato scelto porta il nostro candidato corrispondente: LOCAL se il
	 * candidato della console è locale, altrimenti il primo della nostra OFFER. */
	bool local = p->chosen.type == DW_PSN_CAND_LOCAL;
	if (p->chosen.type == DW_PSN_CAND_DERIVED)
		local = dw_ipv4_class(ntohl(p->peer.sin_addr.s_addr)) == DW_IP_PRIVATE;
	const dw_psn_candidate *ours = local ? &p->local_cand[p->n_local - 1] : &p->local_cand[0];
	dw_strlcpy(p->chosen.mapped_addr, ours->addr, sizeof(p->chosen.mapped_addr));
	p->chosen.mapped_port = ours->port;
	rc = DW_OK;
out:
	free(cs);
	return rc;
}

dw_err dw_psn_punch_run(dw_psn_punch *p, const dw_psn_signal *sig)
{
	if (!p || !sig || !sig->send || !sig->next || !dw_sock_valid(p->sock) || p->n_local == 0)
		return DW_ERR_INVALID;
	dw_psn_sess_msg *m = (dw_psn_sess_msg *)calloc(1, sizeof(*m));
	dw_psn_sess_msg *offer = (dw_psn_sess_msg *)calloc(1, sizeof(*offer));
	dw_err e = DW_ERR_BUFFER;
	if (!m || !offer)
		goto out;
	uint64_t t0 = dw_time_ms();

	/* a. OFFER della console */
	p->stage = DW_PSN_ST_WAIT_OFFER;
	e = wait_msg(p, sig, DW_PSN_ACT_OFFER, -1, false, offer);
	if (e != DW_OK)
		goto out;
	p->at_offer = since(t0);
	p->console_offer_req_id = offer->req_id;
	p->console_offer_port = offer->n_cand > 0 ? offer->cand[0].port : 0;
	p->ids.sid_console = (uint16_t)offer->sid;
	memcpy(p->ids.hashed_console, offer->hashed_id, sizeof(p->ids.hashed_console));
	p->console_cands = offer->n_cand;
	p->console_skipped = offer->n_cand_skipped;
	for (int i = 0; i < offer->n_cand; i++)
		p->console_by_type[offer->cand[i].type & 3]++;
	if (offer->n_cand == 0) {
		DW_LOGE("punch: l'OFFER della console non ha candidati IPv4 utilizzabili");
		e = DW_ERR_PARSE;
		goto out;
	}

	/* b. conferma */
	p->stage = DW_PSN_ST_SEND_RESULT;
	e = send_body(p, sig, DW_PSN_ACT_RESULT, offer->req_id, NULL);
	if (e != DW_OK)
		goto out;

	/* c. nostra OFFER: come l'app ufficiale (via chiaki-ng) un reqId si consuma alla
	 * preparazione e uno all'invio; peerSid 0 nella prima OFFER (CTRL), per DATA il sid
	 * della console noto dal CTRL */
	p->stage = DW_PSN_ST_SEND_OFFER;
	p->next_req_id++;
	int offer_id = p->next_req_id++;
	dw_psn_conn_req cr = {p->ids.sid_local, p->offer_peer_sid, 2, p->local_cand, p->n_local,
	                      p->account_id, p->ids.hashed_local};
	e = send_body(p, sig, DW_PSN_ACT_OFFER, offer_id, &cr);
	if (e != DW_OK)
		goto out;

	/* d. RESULT della nostra OFFER */
	p->stage = DW_PSN_ST_WAIT_RESULT;
	e = wait_msg(p, sig, DW_PSN_ACT_RESULT, offer_id, true, m);
	if (e != DW_OK)
		goto out;
	p->at_result = since(t0);
	p->console_result_error = m->error;

	/* e. prova dei candidati */
	p->stage = DW_PSN_ST_CHECK;
	e = check_candidates(p, sig, offer);
	if (e != DW_OK)
		goto out;
	p->at_checked = since(t0);

	/* f. ACCEPT con il candidato scelto */
	p->stage = DW_PSN_ST_SEND_ACCEPT;
	int accept_id = p->next_req_id++;
	dw_psn_conn_req acr = {p->ids.sid_local, p->ids.sid_console, 0, &p->chosen, 1, p->account_id, NULL};
	e = send_body(p, sig, DW_PSN_ACT_ACCEPT, accept_id, &acr);
	if (e != DW_OK)
		goto out;

	/* g-h. ACCEPT della console e sua conferma */
	p->stage = DW_PSN_ST_WAIT_ACCEPT;
	e = wait_msg(p, sig, DW_PSN_ACT_ACCEPT, -1, true, m);
	if (e != DW_OK)
		goto out;
	p->at_accept = since(t0);
	p->stage = DW_PSN_ST_SEND_ACCEPT_RESULT;
	e = send_body(p, sig, DW_PSN_ACT_RESULT, m->req_id, NULL);
	if (e != DW_OK)
		goto out;

	/* i. richieste in più */
	p->stage = DW_PSN_ST_EXTRA;
	if (!answer_requests(p, sig, &p->extra_requests)) {
		e = DW_ERR_CANCELLED;
		goto out;
	}
	p->stage = DW_PSN_ST_DONE;
	p->established = true;
	p->at_done = since(t0);
	e = DW_OK;
out:
	if (m)
		memset(m, 0, sizeof(*m));
	if (offer)
		memset(offer, 0, sizeof(*offer));
	free(m);
	free(offer);
	return e;
}
