/* SPDX-License-Identifier: AGPL-3.0-or-later */
#include "dw/stun.h"
#include "dw/crypto.h"
#include "dw/log.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Server STUN pubblici noti, di gestori diversi (note nat_e_reti.md, paragrafo 1). */
static const struct {
	const char *host;
	uint16_t port;
} k_stun_servers[] = {
	{"stun.cloudflare.com", 3478},
	{"stun.l.google.com", 19302},
	{"stun1.l.google.com", 19302},
	{"stun.moonlight-stream.org", 3478},
};

int dw_stun_default_count(void) { return (int)DW_ARRAY_LEN(k_stun_servers); }

const char *dw_stun_default_host(int i, uint16_t *port)
{
	if (i < 0 || i >= (int)DW_ARRAY_LEN(k_stun_servers))
		return NULL;
	if (port)
		*port = k_stun_servers[i].port;
	return k_stun_servers[i].host;
}

int dw_stun_resolve_defaults(struct sockaddr_in *out, int max, bool (*cancel)(void *user), void *user)
{
	int n = 0;
	for (int i = 0; i < (int)DW_ARRAY_LEN(k_stun_servers) && n < max; i++) {
		if (cancel && cancel(user))
			break;
		if (dw_net_resolve_ipv4(k_stun_servers[i].host, k_stun_servers[i].port, &out[n]) == DW_OK)
			n++;
	}
	return n;
}

static void put16(uint8_t *p, uint16_t v)
{
	p[0] = (uint8_t)(v >> 8);
	p[1] = (uint8_t)v;
}

static void put32(uint8_t *p, uint32_t v)
{
	p[0] = (uint8_t)(v >> 24);
	p[1] = (uint8_t)(v >> 16);
	p[2] = (uint8_t)(v >> 8);
	p[3] = (uint8_t)v;
}

static uint16_t get16(const uint8_t *p) { return (uint16_t)((p[0] << 8) | p[1]); }

static uint32_t get32(const uint8_t *p)
{
	return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | p[3];
}

size_t dw_stun_build_binding_request(const uint8_t tid[DW_STUN_TID_SIZE], uint8_t *out, size_t cap)
{
	if (cap < DW_STUN_HEADER_SIZE)
		return 0;
	put16(out, DW_STUN_BINDING_REQUEST);
	put16(out + 2, 0); /* nessun attributo */
	put32(out + 4, DW_STUN_MAGIC_COOKIE);
	memcpy(out + 8, tid, DW_STUN_TID_SIZE);
	return DW_STUN_HEADER_SIZE;
}

dw_err dw_stun_parse(const uint8_t *buf, size_t len, dw_stun_message *out)
{
	memset(out, 0, sizeof(*out));
	if (len < DW_STUN_HEADER_SIZE)
		return DW_ERR_PARSE;
	uint16_t type = get16(buf), mlen = get16(buf + 2);
	/* i due bit alti del tipo sono sempre 0; lunghezza multipla di 4 */
	if ((type & 0xC000) != 0 || get32(buf + 4) != DW_STUN_MAGIC_COOKIE || (mlen & 3) != 0 ||
	    (size_t)mlen + DW_STUN_HEADER_SIZE > len)
		return DW_ERR_PARSE;
	out->type = type;
	memcpy(out->tid, buf + 8, DW_STUN_TID_SIZE);

	const uint8_t *p = buf + DW_STUN_HEADER_SIZE, *end = p + mlen;
	while (end - p >= 4) {
		uint16_t at = get16(p), al = get16(p + 2);
		const uint8_t *v = p + 4;
		size_t padded = ((size_t)al + 3u) & ~(size_t)3u; /* valori allineati a 4 byte */
		if ((size_t)(end - v) < padded)
			return DW_ERR_PARSE;
		if ((at == DW_STUN_ATTR_XOR_MAPPED_ADDRESS || at == DW_STUN_ATTR_MAPPED_ADDRESS) && al >= 8 &&
		    v[1] == 0x01 /* famiglia IPv4 */) {
			bool x = at == DW_STUN_ATTR_XOR_MAPPED_ADDRESS;
			uint16_t port = get16(v + 2);
			uint32_t ip = get32(v + 4);
			if (x) {
				port ^= (uint16_t)(DW_STUN_MAGIC_COOKIE >> 16);
				ip ^= DW_STUN_MAGIC_COOKIE;
			}
			/* XOR-MAPPED-ADDRESS vince su MAPPED-ADDRESS (che certi NAT riscrivono) */
			if (x || !out->from_xor) {
				out->has_mapped = true;
				out->from_xor = x;
				out->mapped_ip = ip;
				out->mapped_port = port;
			}
		} else if (at == DW_STUN_ATTR_ERROR_CODE && al >= 4) {
			out->error_code = (v[2] & 0x07) * 100 + v[3];
		}
		p = v + padded;
	}
	return p == end ? DW_OK : DW_ERR_PARSE;
}

dw_err dw_stun_query(dw_socket s, const struct sockaddr_in *server, int timeout_ms,
                     uint32_t *mapped_ip, uint16_t *mapped_port)
{
	return dw_stun_query_idle(s, server, timeout_ms, NULL, NULL, mapped_ip, mapped_port);
}

#define STUN_IDLE_SLICE_MS 100

dw_err dw_stun_query_idle(dw_socket s, const struct sockaddr_in *server, int timeout_ms,
                          bool (*idle)(void *user), void *user, uint32_t *mapped_ip, uint16_t *mapped_port)
{
	uint8_t tid[DW_STUN_TID_SIZE], req[DW_STUN_HEADER_SIZE], buf[576];
	if (dw_random_bytes(tid, sizeof(tid)) != DW_OK)
		return DW_ERR_CRYPTO;
	size_t req_len = dw_stun_build_binding_request(tid, req, sizeof(req));
	uint64_t now = dw_time_ms();
	uint64_t deadline = now + (uint64_t)(timeout_ms > 0 ? timeout_ms : 1);
	uint64_t next_send = now;
	unsigned rto = 500;
	bool sent = false;
	while ((now = dw_time_ms()) < deadline) {
		if (now >= next_send) {
			if (dw_sock_sendto(s, req, req_len, server) == (int)req_len)
				sent = true;
			else if (!sent)
				return DW_ERR_NETWORK;
			next_send = now + rto;
			rto *= 2;
		}
		uint64_t until = next_send < deadline ? next_send : deadline;
		int wait = until > now ? (int)(until - now) : 1;
		if (idle && wait > STUN_IDLE_SLICE_MS)
			wait = STUN_IDLE_SLICE_MS; /* a fette: idle serve altri canali nel frattempo */
		struct sockaddr_in from;
		int r = dw_sock_recvfrom_timeout(s, buf, sizeof(buf), &from, wait);
		if (r < 0)
			return DW_ERR_NETWORK;
		if (r == 0) {
			if (idle && idle(user))
				return DW_ERR_CANCELLED;
			continue;
		}
		if (from.sin_addr.s_addr != server->sin_addr.s_addr || from.sin_port != server->sin_port)
			continue;
		dw_stun_message m;
		if (dw_stun_parse(buf, (size_t)r, &m) != DW_OK || memcmp(m.tid, tid, sizeof(tid)) != 0)
			continue;
		if (m.type == DW_STUN_BINDING_ERROR) {
			DW_LOGD("STUN: risposta di errore %d", m.error_code);
			return DW_ERR_REFUSED;
		}
		if (m.type != DW_STUN_BINDING_SUCCESS || !m.has_mapped)
			continue;
		*mapped_ip = m.mapped_ip;
		*mapped_port = m.mapped_port;
		return DW_OK;
	}
	return DW_ERR_TIMEOUT;
}

/* ------------------------------------------------------------ indirizzi */

dw_ip_class dw_ipv4_class(uint32_t ip)
{
	unsigned a = ip >> 24, b = (ip >> 16) & 0xFFu;
	if (a == 10 || (a == 172 && (b & 0xF0u) == 16) || (a == 192 && b == 168))
		return DW_IP_PRIVATE;
	if (a == 100 && (b & 0xC0u) == 64)
		return DW_IP_CGNAT;
	if (a == 127)
		return DW_IP_LOOPBACK;
	if (a == 169 && b == 254)
		return DW_IP_LINK_LOCAL;
	if (a == 0 || a >= 224)
		return DW_IP_SPECIAL;
	return DW_IP_PUBLIC;
}

const char *dw_ip_class_str(dw_ip_class c)
{
	switch (c) {
	case DW_IP_PUBLIC: return "pubblico";
	case DW_IP_PRIVATE: return "privato";
	case DW_IP_CGNAT: return "CGNAT, 100.64.0.0/10";
	case DW_IP_LOOPBACK: return "loopback";
	case DW_IP_LINK_LOCAL: return "link-local";
	case DW_IP_SPECIAL: return "riservato";
	}
	return "?";
}

void dw_ipv4_prefix2(uint32_t ip, char *out, size_t cap)
{
	snprintf(out, cap, "%u.%u.x.x", (unsigned)(ip >> 24), (unsigned)((ip >> 16) & 0xFFu));
}

/* ------------------------------------------------------------ tipo di NAT */

void dw_nat_classify(const dw_nat_probe *p, dw_nat_result *r)
{
	memset(r, 0, sizeof(*r));
	bool all_local = p->local_ip != 0;
	for (int i = 0; i < 2; i++) {
		for (int j = 0; j < 2; j++) {
			const dw_stun_mapping *m = &p->map[i][j];
			if (!m->ok)
				continue;
			r->responses++;
			if (!r->public_ip)
				r->public_ip = m->ip;
			else if (m->ip != r->public_ip)
				r->multiple_ips = true;
			if (m->port == p->local_port[i])
				r->preserved++;
			if (m->ip != p->local_ip || m->port != p->local_port[i])
				all_local = false;
		}
	}
	if (r->responses == 0) {
		r->type = DW_NAT_BLOCKED;
		return;
	}
	int same = 0, different = 0;
	for (int i = 0; i < 2; i++) {
		const dw_stun_mapping *a = &p->map[i][0], *b = &p->map[i][1];
		if (!a->ok || !b->ok)
			continue;
		r->delta_known[i] = true;
		r->port_delta[i] = (int)b->port - (int)a->port;
		if (a->ip == b->ip && a->port == b->port)
			same++;
		else
			different++;
	}
	if (all_local)
		r->type = DW_NAT_NONE;
	else if (same && different)
		r->type = DW_NAT_INCONSISTENT;
	else if (same)
		r->type = DW_NAT_EASY;
	else if (different)
		r->type = DW_NAT_SYMMETRIC;
	else
		r->type = DW_NAT_UNKNOWN;

	if (r->type == DW_NAT_SYMMETRIC && !r->multiple_ips) {
		bool seq = true;
		for (int i = 0; i < 2; i++) {
			int d = abs(r->port_delta[i]);
			if (r->delta_known[i] && (d < 1 || d > 16))
				seq = false;
		}
		r->sequential = seq;
	}
}

const char *dw_nat_type_str(dw_nat_type t)
{
	switch (t) {
	case DW_NAT_UNKNOWN: return "non determinato";
	case DW_NAT_BLOCKED: return "UDP bloccato";
	case DW_NAT_NONE: return "nessun NAT";
	case DW_NAT_EASY: return "facile (a cono)";
	case DW_NAT_SYMMETRIC: return "simmetrico";
	case DW_NAT_INCONSISTENT: return "incerto";
	}
	return "?";
}
