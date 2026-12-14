/* SPDX-License-Identifier: AGPL-3.0-or-later */
#include "dw/discovery.h"
#include "dw/log.h"
#include "dw/net.h"
#include "dw/psn.h"

#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

const char *dw_host_state_str(dw_host_state s)
{
	switch (s) {
	case DW_HOST_STATE_READY: return "accesa";
	case DW_HOST_STATE_STANDBY: return "rest mode";
	default: return "sconosciuto";
	}
}

/* ------------------------------------------------------------ costruzione */

static size_t finish_msg(char *buf, size_t cap, int n)
{
	/* n = caratteri scritti senza NUL; il messaggio inviato include il NUL. */
	if (n < 0 || (size_t)n + 1 > cap)
		return 0;
	return (size_t)n + 1;
}

size_t dw_discovery_build_search(char *buf, size_t cap, bool ps5)
{
	int n = snprintf(buf, cap, "SRCH * HTTP/1.1\ndevice-discovery-protocol-version:%s\n",
	                 ps5 ? DW_DISCOVERY_PROTO_PS5 : DW_DISCOVERY_PROTO_PS4);
	return finish_msg(buf, cap, n);
}

size_t dw_discovery_build_wakeup(char *buf, size_t cap, bool ps5, uint64_t credential)
{
	int n = snprintf(buf, cap,
	                 "WAKEUP * HTTP/1.1\n"
	                 "client-type:vr\n"
	                 "auth-type:R\n"
	                 "model:w\n"
	                 "app-type:r\n"
	                 "user-credential:%" PRIu64 "\n"
	                 "device-discovery-protocol-version:%s\n",
	                 credential, ps5 ? DW_DISCOVERY_PROTO_PS5 : DW_DISCOVERY_PROTO_PS4);
	return finish_msg(buf, cap, n);
}

/* ------------------------------------------------------------ parsing */

dw_target dw_target_from_system_version(const char *system_version, bool is_ps5)
{
	if (!system_version || !*system_version)
		return is_ps5 ? DW_TARGET_PS5_UNKNOWN : DW_TARGET_UNKNOWN;
	char *end = NULL;
	long long v = strtoll(system_version, &end, 10);
	if (end == system_version || v < 0)
		return is_ps5 ? DW_TARGET_PS5_UNKNOWN : DW_TARGET_UNKNOWN;
	if (is_ps5)
		return v >= 8050001 ? DW_TARGET_PS5_1 : DW_TARGET_PS5_UNKNOWN;
	if (v >= 8000000)
		return DW_TARGET_PS4_10;
	if (v >= 7000000)
		return DW_TARGET_PS4_9;
	if (v > 0)
		return DW_TARGET_PS4_8;
	return DW_TARGET_UNKNOWN;
}

/* Copia [s, e) togliendo spazi/CR ai bordi. */
static void copy_trimmed(char *dst, size_t cap, const char *s, const char *e)
{
	while (s < e && (*s == ' ' || *s == '\t'))
		s++;
	while (e > s && (e[-1] == ' ' || e[-1] == '\t' || e[-1] == '\r'))
		e--;
	size_t n = (size_t)(e - s);
	if (cap == 0)
		return;
	if (n >= cap) {
		n = cap - 1;
		/* Non spezzare un carattere UTF-8 (nomi di giochi giapponesi ecc.):
		 * s[n] è il primo byte escluso; se è di continuazione, si arretra. */
		while (n > 0 && ((unsigned char)s[n] & 0xC0) == 0x80)
			n--;
	}
	memcpy(dst, s, n);
	dst[n] = '\0';
}

static bool key_eq(const char *s, const char *e, const char *key)
{
	size_t n = strlen(key);
	/* confronto case-insensitive, chiave già senza spazi */
	while (s < e && (*s == ' ' || *s == '\t'))
		s++;
	while (e > s && (e[-1] == ' ' || e[-1] == '\t'))
		e--;
	if ((size_t)(e - s) != n)
		return false;
	for (size_t i = 0; i < n; i++) {
		char a = s[i], b = key[i];
		if (a >= 'A' && a <= 'Z') a = (char)(a - 'A' + 'a');
		if (b >= 'A' && b <= 'Z') b = (char)(b - 'A' + 'a');
		if (a != b)
			return false;
	}
	return true;
}

dw_err dw_discovery_parse_response(const char *buf, size_t len, dw_discovery_host *out)
{
	if (!buf || !out)
		return DW_ERR_INVALID;
	memset(out, 0, sizeof(*out));

	/* Il datagramma può contenere un NUL finale: lo si esclude. */
	const char *end = buf;
	while ((size_t)(end - buf) < len && *end != '\0')
		end++;

	/* L'eco della nostra richiesta (broadcast) va ignorata. */
	if ((size_t)(end - buf) >= 4 && (memcmp(buf, "SRCH", 4) == 0 || memcmp(buf, "WAKE", 4) == 0))
		return DW_ERR_INVALID;

	/* Prima riga: "HTTP/1.1 <codice> <testo>" */
	const char *line_end = memchr(buf, '\n', (size_t)(end - buf));
	if (!line_end)
		line_end = end;
	static const char prefix[] = "HTTP/1.1 ";
	if ((size_t)(line_end - buf) < sizeof(prefix) - 1 + 3 ||
	    memcmp(buf, prefix, sizeof(prefix) - 1) != 0)
		return DW_ERR_PARSE;
	const char *p = buf + sizeof(prefix) - 1;
	int code = 0, digits = 0;
	while (p < line_end && *p >= '0' && *p <= '9' && digits < 4) {
		code = code * 10 + (*p - '0');
		p++;
		digits++;
	}
	if (digits != 3)
		return DW_ERR_PARSE;
	out->status_code = code;
	out->state = code == 200 ? DW_HOST_STATE_READY
	           : code == 620 ? DW_HOST_STATE_STANDBY
	                         : DW_HOST_STATE_UNKNOWN;

	/* Header "chiave:valore" */
	const char *ls = line_end < end ? line_end + 1 : end;
	while (ls < end) {
		const char *le = memchr(ls, '\n', (size_t)(end - ls));
		if (!le)
			le = end;
		const char *colon = memchr(ls, ':', (size_t)(le - ls));
		if (colon) {
			const char *vs = colon + 1;
			char tmp[16];
			if (key_eq(ls, colon, "host-id"))
				copy_trimmed(out->host_id, sizeof(out->host_id), vs, le);
			else if (key_eq(ls, colon, "host-type"))
				copy_trimmed(out->host_type, sizeof(out->host_type), vs, le);
			else if (key_eq(ls, colon, "host-name"))
				copy_trimmed(out->host_name, sizeof(out->host_name), vs, le);
			else if (key_eq(ls, colon, "host-request-port")) {
				copy_trimmed(tmp, sizeof(tmp), vs, le);
				long v = strtol(tmp, NULL, 10);
				out->host_request_port = (v > 0 && v <= 65535) ? (uint16_t)v : 0;
			} else if (key_eq(ls, colon, "system-version"))
				copy_trimmed(out->system_version, sizeof(out->system_version), vs, le);
			else if (key_eq(ls, colon, "device-discovery-protocol-version"))
				copy_trimmed(out->protocol_version, sizeof(out->protocol_version), vs, le);
			else if (key_eq(ls, colon, "running-app-titleid"))
				copy_trimmed(out->running_app_titleid, sizeof(out->running_app_titleid), vs, le);
			else if (key_eq(ls, colon, "running-app-name"))
				copy_trimmed(out->running_app_name, sizeof(out->running_app_name), vs, le);
		}
		ls = le < end ? le + 1 : end;
	}

	/* PS5 se la versione del protocollo di discovery è quella PS5 (criterio dei client
	 * esistenti); host-type come conferma secondaria. */
	out->is_ps5 = strcmp(out->protocol_version, DW_DISCOVERY_PROTO_PS5) == 0 ||
	              strcmp(out->host_type, "PS5") == 0;
	out->target = dw_target_from_system_version(out->system_version, out->is_ps5);
	return DW_OK;
}

/* bytes e ascii: di dw_regist_key_to_credential, che li azzera (sono la RegistKey) */
static dw_err credenziale(const char *regist_key_hex, uint64_t *out, uint8_t bytes[64], char ascii[65])
{
	size_t hl = strlen(regist_key_hex);
	int n = dw_hex_decode(regist_key_hex, hl, bytes, 63);
	if (n <= 0)
		return DW_ERR_INVALID;
	/* I byte decodificati sono a loro volta testo esadecimale, eventualmente
	 * terminato da NUL di riempimento. */
	size_t m = 0;
	while (m < (size_t)n && bytes[m] != 0) {
		ascii[m] = (char)bytes[m];
		m++;
	}
	ascii[m] = '\0';
	if (m == 0 || m > 16)
		return DW_ERR_INVALID;
	uint64_t v = 0;
	for (size_t i = 0; i < m; i++) {
		char c = ascii[i];
		int d = (c >= '0' && c <= '9') ? c - '0'
		      : (c >= 'a' && c <= 'f') ? c - 'a' + 10
		      : (c >= 'A' && c <= 'F') ? c - 'A' + 10
		                               : -1;
		if (d < 0)
			return DW_ERR_INVALID;
		v = (v << 4) | (uint64_t)d;
	}
	*out = v;
	return DW_OK;
}

dw_err dw_regist_key_to_credential(const char *regist_key_hex, uint64_t *out)
{
	if (!regist_key_hex || !out)
		return DW_ERR_INVALID;
	uint8_t bytes[64];
	char ascii[65];
	dw_err e = credenziale(regist_key_hex, out, bytes, ascii);
	dw_psn_wipe(bytes, sizeof(bytes));
	dw_psn_wipe(ascii, sizeof(ascii));
	return e;
}

/* ------------------------------------------------------------ rete */

#define DW_DISCOVERY_MAX_HOSTS 16

static dw_socket open_discovery_socket(void)
{
	dw_socket s = dw_udp_open();
	if (!dw_sock_valid(s))
		return s;
	dw_sock_set_broadcast(s, true); /* non fatale se fallisce */
	for (uint16_t port = DW_DISCOVERY_LOCAL_PORT_MIN; port <= DW_DISCOVERY_LOCAL_PORT_MAX; port++) {
		if (dw_sock_bind_any(s, port) == DW_OK) {
			DW_LOGD("discovery: bind su porta locale %u", port);
			return s;
		}
	}
	if (dw_sock_bind_any(s, 0) == DW_OK) {
		DW_LOGW("discovery: porte 9303-9319 occupate, uso la porta %u (alcune PS5 "
		        "potrebbero non rispondere)", dw_sock_local_port(s));
		return s;
	}
	DW_LOGE("discovery: bind fallito");
	dw_sock_close(s);
	return DW_INVALID_SOCKET;
}

/* Invia la richiesta SRCH PS5 (porta 9302) a un indirizzo: Dreamware supporta solo
 * PS5 (D6), quindi la porta PS4 987 non viene interrogata.
 * Ritorna 1 se il datagramma è stato inviato per intero, altrimenti 0. */
static int send_search_to(dw_socket s, uint32_t addr_be)
{
	char msg[128];
	size_t len = dw_discovery_build_search(msg, sizeof(msg), true);
	struct sockaddr_in to;
	memset(&to, 0, sizeof(to));
	to.sin_family = AF_INET;
	to.sin_addr.s_addr = addr_be;
	to.sin_port = htons(DW_DISCOVERY_PORT_PS5);
	return dw_sock_sendto(s, msg, len, &to) == (int)len ? 1 : 0;
}

/* Unicast verso target, oppure broadcast limitato + broadcast diretti delle
 * interfacce (Windows con più schede invia 255.255.255.255 da una sola). */
static int send_search(dw_socket s, const struct sockaddr_in *target)
{
	if (target)
		return send_search_to(s, target->sin_addr.s_addr);
	int sent = send_search_to(s, htonl(INADDR_BROADCAST));
	uint32_t bcast[8];
	int nb = dw_net_broadcast_addrs(bcast, (int)DW_ARRAY_LEN(bcast));
	for (int i = 0; i < nb; i++)
		sent += send_search_to(s, bcast[i]);
	return sent;
}

int dw_discovery_search(const char *target_ip, int timeout_ms, dw_discovery_cb cb, void *user)
{
	return dw_discovery_search_ex(target_ip, timeout_ms, cb, user, NULL, NULL);
}

int dw_discovery_search_ex(const char *target_ip, int timeout_ms, dw_discovery_cb cb, void *user,
                           bool (*stop)(void *stop_user), void *stop_user)
{
	struct sockaddr_in target;
	if (target_ip && dw_addr_ipv4(target_ip, 0, &target) != DW_OK) {
		DW_LOGE("discovery: IP non valido: %s", dw_log_ip(target_ip));
		return DW_ERR_INVALID;
	}
	if (timeout_ms <= 0)
		return DW_ERR_INVALID;

	dw_socket s = open_discovery_socket();
	if (!dw_sock_valid(s))
		return DW_ERR_NETWORK;

	char seen[DW_DISCOVERY_MAX_HOSTS][32];
	int stored = 0;
	bool any_sent = false;
	bool stopped = false; /* interrotta da stop(): nessun errore di rete */
	bool full_warned = false;
	uint64_t start = dw_time_ms();
	uint64_t deadline = start + (uint64_t)timeout_ms;
	uint64_t next_send = start;

	char buf[1024];
	while (true) {
		if (stop && stop(stop_user)) {
			stopped = true;
			break;
		}
		uint64_t now = dw_time_ms();
		if (now >= deadline)
			break;
		if (now >= next_send) {
			if (send_search(s, target_ip ? &target : NULL) > 0)
				any_sent = true;
			next_send = now + 1000;
		}
		uint64_t wake_at = next_send < deadline ? next_send : deadline;
		int wait = (int)(wake_at - now);
		if (stop && wait > 30)
			wait = 30; /* a fette: stop si controlla spesso */
		struct sockaddr_in from;
		int n = dw_sock_recvfrom_timeout(s, buf, sizeof(buf) - 1, &from, wait);
		if (n < 0)
			dw_sleep_ms(10); /* rete caduta: torna subito, senza pausa girerebbe a vuoto fino alla fine */
		if (n <= 0)
			continue;
		buf[n] = '\0';

		/* In unicast si accettano solo risposte dalla console richiesta. */
		if (target_ip && from.sin_addr.s_addr != target.sin_addr.s_addr)
			continue;

		dw_discovery_host host;
		dw_err e = dw_discovery_parse_response(buf, (size_t)n, &host);
		if (e == DW_ERR_INVALID)
			continue; /* eco della nostra richiesta */
		char ip[46];
		dw_addr_to_str(&from, ip, sizeof(ip));
		if (e != DW_OK) {
			DW_LOGD("discovery: datagramma non riconosciuto da %s", dw_log_ip(ip));
			continue;
		}
		dw_strlcpy(host.addr, ip, sizeof(host.addr));
		const char *id = host.host_id[0] ? host.host_id : host.addr;

		bool dup = false;
		for (int i = 0; i < stored; i++) {
			if (strcmp(seen[i], id) == 0) {
				dup = true;
				break;
			}
		}
		if (dup)
			continue;
		if (stored == DW_DISCOVERY_MAX_HOSTS) {
			if (!full_warned)
				DW_LOGW("discovery: più di %d console, le altre vengono ignorate",
				        DW_DISCOVERY_MAX_HOSTS);
			full_warned = true;
			continue;
		}
		dw_strlcpy(seen[stored], id, sizeof(seen[stored]));
		stored++;
		if (cb)
			cb(&host, user);
		/* Unicast: la risposta della console richiesta basta. */
		if (target_ip)
			break;
	}
	dw_sock_close(s);
	if (stored == 0 && !any_sent && !stopped) {
		DW_LOGE("discovery: nessuna richiesta inviata (rete assente?)");
		return DW_ERR_NETWORK;
	}
	return stored;
}

dw_err dw_discovery_wakeup(const char *ip, bool ps5, uint64_t credential)
{
	if (!ip)
		return DW_ERR_INVALID;
	struct sockaddr_in to;
	if (dw_addr_ipv4(ip, ps5 ? DW_DISCOVERY_PORT_PS5 : DW_DISCOVERY_PORT_PS4, &to) != DW_OK)
		return DW_ERR_INVALID;
	dw_socket s = open_discovery_socket();
	if (!dw_sock_valid(s))
		return DW_ERR_NETWORK;
	char msg[256]; /* la credenziale in chiaro: si azzera sempre */
	size_t len = dw_discovery_build_wakeup(msg, sizeof(msg), ps5, credential);
	dw_err e = len == 0 ? DW_ERR_BUFFER : dw_sock_sendto(s, msg, len, &to) == (int)len ? DW_OK : DW_ERR_NETWORK;
	dw_psn_wipe(msg, sizeof(msg));
	dw_sock_close(s);
	return e;
}
