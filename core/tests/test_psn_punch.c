/* SPDX-License-Identifier: AGPL-3.0-or-later
 * Test dei passi 4-6 del gioco fuori casa con dati FINTI (nessun identificativo vero):
 * RUDP, messaggi di sessione, pacchetti di punch da 88 byte, punch completo in locale con
 * una "console" finta (anche il punch DATA con l'OFFER CTRL ripetuta), registrazione PSN
 * (crittografia), init/ctrl e "passa allo stream" su RUDP in locale, STUN servito a
 * fette, stream sul socket DATA del chiamante. */
#include "dw/crypto.h"
#include "dw/ctrl.h"
#include "dw/net.h"
#include "dw/proto.h"
#include "dw/psn_punch.h"
#include "dw/psn_rp.h"
#include "dw/regist.h"
#include "dw/rpcrypt.h"
#include "dw/rudp.h"
#include "dw/session.h"
#include "dw/stream.h"
#include "dw/stun.h"
#include "dw/thread.h"
#include "dwtest.h"
#include "rp_keys.h"

#include <stdio.h>
#include <stdlib.h>

#define J(s) s, sizeof(s) - 1

static uint16_t g16(const uint8_t *p) { return (uint16_t)(p[0] << 8 | p[1]); }

static bool memmem_simple(const uint8_t *hay, size_t n, const char *needle)
{
	size_t nl = strlen(needle);
	for (size_t i = 0; i + nl <= n; i++)
		if (memcmp(hay + i, needle, nl) == 0)
			return true;
	return false;
}
static uint32_t g32(const uint8_t *p)
{
	return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3];
}

/* ------------------------------------------------------------ RUDP: formati */

TEST(test_rudp_formats)
{
	uint8_t b[256];
	size_t n = dw_rudp_build_init(0x1234, 0xA1B2C3D4u, b, sizeof(b));
	static const uint8_t init_exp[22] = {0xC0, 0x16, 0x24, 0x4F, 0x24, 0x4F, 0x80, 0x30, 0x12, 0x34, 0x0B,
	                                     0x01, 0x01, 0x00, 0x01, 0x00, 0xA1, 0xB2, 0xC3, 0xD4, 0x05, 0x82};
	CHECK(n == 22 && memcmp(b, init_exp, 22) == 0);
	CHECK(dw_rudp_build_init(1, 2, b, 21) == 0);

	static const uint8_t cookie[5] = {9, 8, 7, 6, 5};
	n = dw_rudp_build_cookie(0x1235, 0xA1B2C3D4u, cookie, sizeof(cookie), b, sizeof(b));
	CHECK(n == 27 && g16(b) == (0xC000 | 27) && g16(b + 6) == DW_RUDP_COOKIE_REQUEST && g16(b + 8) == 0x1235);
	CHECK(memcmp(b + 22, cookie, 5) == 0);

	/* SESSION_MESSAGE con un messaggio dati accodato, stesso contatore */
	n = dw_rudp_build_session(0x1236, 0x0777, (const uint8_t *)"GET", 3, b, sizeof(b));
	CHECK(n == 12 + 13);
	CHECK(g16(b) == (0xC000 | 12) && g16(b + 6) == DW_RUDP_SESSION_MESSAGE && g16(b + 8) == 0x1236 &&
	      g16(b + 10) == 0x0777);
	CHECK(g16(b + 12) == (0xC000 | 13) && g16(b + 18) == DW_RUDP_DATA && g16(b + 20) == 0x1236);
	CHECK(memcmp(b + 22, "GET", 3) == 0);
	dw_rudp_msg m[DW_RUDP_MSGS_MAX];
	int k = dw_rudp_parse(b, n, m, DW_RUDP_MSGS_MAX);
	CHECK(k == 2);
	CHECK(m[0].type == DW_RUDP_SESSION_MESSAGE && m[0].subtype == 0x20 && m[0].data_len == 4 &&
	      m[0].counter == 0x1236);
	CHECK(m[1].type == DW_RUDP_DATA && m[1].subtype == 0x02 && m[1].data_len == 5 && m[1].counter == 0x1236);

	n = dw_rudp_build_ack(0x1237, 0x0778, b, sizeof(b));
	static const uint8_t ack_exp[14] = {0xC0, 0x0E, 0x24, 0x4F, 0x24, 0x4F, 0x24, 0x30, 0x12, 0x37, 0x07, 0x78, 0x00, 0x92};
	CHECK(n == 14 && memcmp(b, ack_exp, 14) == 0);

	/* non RUDP: costante sbagliata o troppo corto */
	b[2] = 0;
	CHECK(dw_rudp_parse(b, n, m, DW_RUDP_MSGS_MAX) == 0);
	CHECK(dw_rudp_parse(b, 7, m, DW_RUDP_MSGS_MAX) == 0);
	/* lunghezza dichiarata oltre il datagramma: dati troncati a ciò che c'è */
	n = dw_rudp_build_data(5, (const uint8_t *)"abcdef", 6, b, sizeof(b));
	k = dw_rudp_parse(b, n - 3, m, DW_RUDP_MSGS_MAX);
	CHECK(k == 1 && m[0].data_len == 5);

	CHECK(dw_rudp_seq_le(10, 10) && dw_rudp_seq_le(10, 11) && !dw_rudp_seq_le(11, 10));
	CHECK(dw_rudp_seq_le(0xFFFE, 0x0002) && !dw_rudp_seq_le(0x0002, 0xFFFE));
}

/* frame ctrl finto: lunghezza payload (BE), tipo, 00 00, payload */
static size_t fake_frame(uint16_t type, const uint8_t *pl, size_t len, uint8_t *out)
{
	out[0] = (uint8_t)(len >> 24);
	out[1] = (uint8_t)(len >> 16);
	out[2] = (uint8_t)(len >> 8);
	out[3] = (uint8_t)len;
	out[4] = (uint8_t)(type >> 8);
	out[5] = (uint8_t)type;
	out[6] = out[7] = 0;
	if (len)
		memcpy(out + 8, pl, len);
	return 8 + len;
}

/* messaggio RUDP grezzo: tipo, dati */
static size_t raw_msg(uint16_t type, const uint8_t *data, size_t len, uint8_t *out)
{
	size_t total = 8 + len;
	out[0] = (uint8_t)(0xC0 | ((total >> 8) & 0x0F));
	out[1] = (uint8_t)total;
	out[2] = 0x24;
	out[3] = 0x4F;
	out[4] = 0x24;
	out[5] = 0x4F;
	out[6] = (uint8_t)(type >> 8);
	out[7] = (uint8_t)type;
	memcpy(out + 8, data, len);
	return total;
}

TEST(test_rudp_ctrl_classify)
{
	uint8_t fr[32], d[64], b[96];
	size_t fl = fake_frame(0x0033, (const uint8_t *)"xyz", 3, fr);
	dw_rudp_msg m[2];
	dw_rudp_ctrl_item it;

	/* 0x02: ACK, frame all'offset 2 */
	d[0] = 0x10;
	d[1] = 0x00;
	memcpy(d + 2, fr, fl);
	size_t n = raw_msg(0x0230, d, 2 + fl, b);
	CHECK(dw_rudp_parse(b, n, m, 2) == 1);
	dw_rudp_ctrl_classify(&m[0], &it);
	CHECK(it.ack_peer && !it.has_acked && !it.finish && it.frame && it.frame_len == fl &&
	      memcmp(it.frame, fr, fl) == 0);

	/* 0x12: conferma ai byte 2-3, frame all'offset 8 */
	memset(d, 0, sizeof(d));
	d[2] = 0x22;
	d[3] = 0x33;
	memcpy(d + 8, fr, fl);
	n = raw_msg(0x1230, d, 8 + fl, b);
	dw_rudp_parse(b, n, m, 2);
	dw_rudp_ctrl_classify(&m[0], &it);
	CHECK(it.ack_peer && it.has_acked && it.acked == 0x2233 && it.frame && it.frame_len == fl);

	/* 0x26: frame all'offset 6 */
	memset(d, 0, sizeof(d));
	memcpy(d + 6, fr, fl);
	n = raw_msg(0x2630, d, 6 + fl, b);
	dw_rudp_parse(b, n, m, 2);
	dw_rudp_ctrl_classify(&m[0], &it);
	CHECK(it.has_acked && it.frame && it.frame_len == fl);

	/* lunghezza dichiarata del frame sbagliata: niente frame */
	fr[3] = 9;
	memset(d, 0, sizeof(d));
	memcpy(d + 2, fr, fl);
	n = raw_msg(0x0230, d, 2 + fl, b);
	dw_rudp_parse(b, n, m, 2);
	dw_rudp_ctrl_classify(&m[0], &it);
	CHECK(it.ack_peer && !it.frame);

	/* ACK della console */
	static const uint8_t ackd[6] = {0x50, 0x00, 0x12, 0x40, 0x00, 0x92};
	n = raw_msg(0x2430, ackd, sizeof(ackd), b);
	dw_rudp_parse(b, n, m, 2);
	dw_rudp_ctrl_classify(&m[0], &it);
	CHECK(!it.ack_peer && it.has_acked && it.acked == 0x1240 && !it.frame);

	/* FINISH, anche senza dati */
	n = raw_msg(0xC000, d, 0, b);
	dw_rudp_parse(b, n, m, 2);
	dw_rudp_ctrl_classify(&m[0], &it);
	CHECK(it.finish);

	/* troppo corto */
	n = raw_msg(0x0230, d, 3, b);
	dw_rudp_parse(b, n, m, 2);
	dw_rudp_ctrl_classify(&m[0], &it);
	CHECK(!it.ack_peer && !it.frame);
}

/* ------------------------------------------------------------ RUDP: trasporto in locale */

static dw_socket udp_local(struct sockaddr_in *addr)
{
	dw_socket s = dw_udp_open();
	if (!dw_sock_valid(s) || dw_sock_bind_any(s, 0) != DW_OK)
		return DW_INVALID_SOCKET;
	dw_addr_ipv4("127.0.0.1", dw_sock_local_port(s), addr);
	return s;
}

/* "console" finta: manda un messaggio RUDP con contatore crescente */
static uint16_t g_console_counter = 0x3000;

static void console_send(dw_socket s, const struct sockaddr_in *to, uint16_t type, const uint8_t *extra,
                         size_t extra_len)
{
	uint8_t d[1600], b[1700];
	d[0] = (uint8_t)(g_console_counter >> 8);
	d[1] = (uint8_t)g_console_counter;
	g_console_counter++;
	if (extra_len)
		memcpy(d + 2, extra, extra_len);
	size_t n = raw_msg(type, d, 2 + extra_len, b);
	dw_sock_sendto(s, b, n, to);
}

TEST(test_rudp_loopback)
{
	CHECK(dw_net_init() == DW_OK);
	struct sockaddr_in ca, pa;
	dw_socket cli = udp_local(&ca), con = udp_local(&pa);
	CHECK(dw_sock_valid(cli) && dw_sock_valid(con));
	if (!dw_sock_valid(cli) || !dw_sock_valid(con))
		return;
	static dw_rudp r;
	CHECK(dw_rudp_init(&r, cli, &pa) == DW_OK);
	CHECK(r.counter >= 0x1FF && r.counter < 0x1FF + 0x5E00 && r.header >= 0x8000);
	uint16_t c0 = r.counter;

	/* risposte già in coda, nell'ordine in cui il client le aspetta; prima un pacchetto da
	 * 88 byte (punch in ritardo) e un datagramma da un altro indirizzo, da scartare */
	uint8_t junk[88] = {0x06, 0, 0, 0};
	dw_sock_sendto(con, junk, sizeof(junk), &ca);
	struct sockaddr_in oa;
	dw_socket other = udp_local(&oa);
	console_send(other, &ca, DW_RUDP_INIT_RESPONSE, (const uint8_t *)"xxxxxxCK1", 9);
	uint8_t initd[14] = {0, 0, 0, 0, 0, 0, 'C', 'O', 'O', 'K', 'I', 'E', '!', '!'};
	console_send(con, &ca, DW_RUDP_INIT_RESPONSE, initd, sizeof(initd));
	console_send(con, &ca, DW_RUDP_COOKIE_RESPONSE, NULL, 0);
	console_send(con, &ca, DW_RUDP_ACK, (const uint8_t *)"\x00\x00\x00\x92", 4); /* da ignorare */
	const char *http = "HTTP/1.1 200 OK\r\nContent-Length: 0\r\n\r\n";
	console_send(con, &ca, DW_RUDP_DATA, (const uint8_t *)http, strlen(http));
	console_send(con, &ca, DW_RUDP_FINISH, NULL, 0);

	uint16_t remote = 0;
	CHECK(dw_rudp_handshake(&r, &remote) == DW_OK);
	CHECK(remote == 0x3003); /* contatore della COOKIE_RESPONSE + 1 */
	uint8_t resp[256];
	size_t rl = 0;
	CHECK(dw_rudp_request(&r, &remote, "GET /x HTTP/1.1\r\n\r\n", 19, resp, sizeof(resp), &rl) == DW_OK);
	CHECK(rl == strlen(http) && memcmp(resp, http, rl) == 0 && remote == 0x3005);
	CHECK(dw_rudp_finish(&r, remote) == DW_OK);
	CHECK(r.ignored >= 2);

	/* che cosa ha ricevuto la console */
	uint8_t b[1600];
	struct sockaddr_in from;
	dw_rudp_msg m[DW_RUDP_MSGS_MAX];
	int n = dw_sock_recvfrom_timeout(con, b, sizeof(b), &from, 500);
	CHECK(n == 22 && dw_rudp_parse(b, (size_t)n, m, 4) == 1 && m[0].type == DW_RUDP_INIT_REQUEST &&
	      m[0].counter == c0);
	n = dw_sock_recvfrom_timeout(con, b, sizeof(b), &from, 500);
	CHECK(n == 22 + 8 && dw_rudp_parse(b, (size_t)n, m, 4) == 1 && m[0].type == DW_RUDP_COOKIE_REQUEST &&
	      m[0].counter == (uint16_t)(c0 + 1) && memcmp(m[0].data + 14, "COOKIE!!", 8) == 0);
	n = dw_sock_recvfrom_timeout(con, b, sizeof(b), &from, 500);
	CHECK(n > 22 && dw_rudp_parse(b, (size_t)n, m, 4) == 2 && m[0].type == DW_RUDP_SESSION_MESSAGE &&
	      g16(m[0].data + 2) == 0x3003 && m[1].type == DW_RUDP_DATA &&
	      memcmp(m[1].data + 2, "GET /x", 6) == 0);
	n = dw_sock_recvfrom_timeout(con, b, sizeof(b), &from, 500);
	CHECK(n == 14 && dw_rudp_parse(b, (size_t)n, m, 4) == 1 && m[0].type == DW_RUDP_ACK &&
	      g16(m[0].data + 2) == 0x3005);

	/* frame ctrl: in coda finché la console non conferma; ritrasmissione dopo 400 ms */
	uint8_t fr[16];
	size_t fl = fake_frame(DW_CTRL_HEARTBEAT_REP, NULL, 0, fr);
	uint16_t cf = r.counter;
	CHECK(dw_rudp_send_frame(&r, fr, fl) == DW_OK && dw_rudp_pending_count(&r) == 1);
	n = dw_sock_recvfrom_timeout(con, b, sizeof(b), &from, 500);
	CHECK(n == 18 && g16(b + 8) == cf);
	CHECK(dw_rudp_next_resend_ms(&r) > 0);
	dw_sleep_ms(420);
	CHECK(dw_rudp_service(&r) == DW_OK && r.resent >= 1);
	n = dw_sock_recvfrom_timeout(con, b, sizeof(b), &from, 500);
	CHECK(n == 18 && g16(b + 8) == cf);
	dw_rudp_on_acked(&r, (uint16_t)(cf + 1));
	CHECK(dw_rudp_pending_count(&r) == 0 && dw_rudp_next_resend_ms(&r) == -1);

	dw_sock_close(other);
	dw_sock_close(cli);
	dw_sock_close(con);
}

/* ------------------------------------------------------------ messaggi di sessione */

TEST(test_psn_msg_build_parse)
{
	char body[2048];
	int n = dw_psn_msg_body(DW_PSN_ACT_RESULT, 5, NULL, body, sizeof(body));
	CHECK(n > 0);
	CHECK_STR(body, "{\"action\":\"RESULT\",\"reqId\":5,\"error\":0,\"connRequest\":{}}");

	dw_psn_candidate c[2];
	memset(c, 0, sizeof(c));
	c[0].type = DW_PSN_CAND_STATIC;
	strcpy(c[0].addr, "203.0.113.7");
	c[0].port = 50000;
	c[1].type = DW_PSN_CAND_LOCAL;
	strcpy(c[1].addr, "192.168.1.20");
	c[1].port = 50000;
	uint8_t hid[20];
	for (int i = 0; i < 20; i++)
		hid[i] = (uint8_t)i;
	dw_psn_conn_req cr = {4660, 0, 2, c, 2, 1234567890123ULL, hid};
	n = dw_psn_msg_body(DW_PSN_ACT_OFFER, 2, &cr, body, sizeof(body));
	CHECK(n > 0);
	CHECK_STR(body,
	          "{\"action\":\"OFFER\",\"reqId\":2,\"error\":0,\"connRequest\":{\"sid\":4660,\"peerSid\":0,"
	          "\"skey\":\"AAAAAAAAAAAAAAAAAAAAAA==\",\"natType\":2,\"candidate\":["
	          "{\"type\":\"STATIC\",\"addr\":\"203.0.113.7\",\"mappedAddr\":\"0.0.0.0\",\"port\":50000,\"mappedPort\":0},"
	          "{\"type\":\"LOCAL\",\"addr\":\"192.168.1.20\",\"mappedAddr\":\"0.0.0.0\",\"port\":50000,\"mappedPort\":0}],"
	          "\"defaultRouteMacAddr\":\"\",\"localPeerAddr\":{\"accountId\":\"1234567890123\","
	          "\"platform\":\"REMOTE_PLAY\"},\"localHashedId\":\"AAECAwQFBgcICQoLDA0ODxAREhM=\"}}");
	/* e si rilegge */
	dw_psn_sess_msg *m = (dw_psn_sess_msg *)calloc(1, sizeof(*m));
	CHECK(dw_psn_sess_msg_parse(body, (size_t)n, m) == DW_OK);
	CHECK(m->action == DW_PSN_ACT_OFFER && m->req_id == 2 && m->has_conn && m->sid == 4660 &&
	      m->peer_sid == 0 && m->nat_type == 2 && m->n_cand == 2 && m->hashed_id_len == 20 &&
	      memcmp(m->hashed_id, hid, 20) == 0);
	CHECK(m->cand[0].type == DW_PSN_CAND_STATIC && m->cand[1].type == DW_PSN_CAND_LOCAL &&
	      strcmp(m->cand[1].addr, "192.168.1.20") == 0 && m->cand[1].port == 50000);

	/* ACCEPT: localHashedId vuoto */
	dw_psn_conn_req acr = {4660, 777, 0, &c[1], 1, 99, NULL};
	n = dw_psn_msg_body(DW_PSN_ACT_ACCEPT, 3, &acr, body, sizeof(body));
	CHECK(n > 0 && strstr(body, "\"localHashedId\":\"\"}}") && strstr(body, "\"peerSid\":777,") &&
	      strstr(body, "\"natType\":0,"));

	/* indirizzo non IPv4: niente messaggio (niente iniezioni nel JSON) */
	strcpy(c[1].addr, "1.2.3.4\",\"x");
	CHECK(dw_psn_msg_body(DW_PSN_ACT_ACCEPT, 3, &acr, body, sizeof(body)) == -1);
	CHECK(dw_psn_msg_body(DW_PSN_ACT_OFFER, 2, &cr, body, 64) == -1);

	/* messaggio come lo manda la PS5: localPeerAddr senza valore, un candidato IPv6 */
	static const char ps5[] =
		"{\"action\":\"OFFER\",\"reqId\":1,\"error\":0,\"connRequest\":{\"sid\":321,\"peerSid\":0,"
		"\"skey\":\"AAAAAAAAAAAAAAAAAAAAAA==\",\"natType\":2,\"candidate\":["
		"{\"type\":\"LOCAL\",\"addr\":\"10.1.2.3\",\"mappedAddr\":\"0.0.0.0\",\"port\":9303,\"mappedPort\":0},"
		"{\"type\":\"STATIC\",\"addr\":\"fe80::1\",\"mappedAddr\":\"0.0.0.0\",\"port\":9303,\"mappedPort\":0},"
		"{\"type\":\"STRANO\",\"addr\":\"198.51.100.9\",\"mappedAddr\":\"0.0.0.0\",\"port\":40000,\"mappedPort\":0}],"
		"\"defaultRouteMacAddr\":\"aa:bb:cc:dd:ee:ff\",\"localPeerAddr\":,"
		"\"localHashedId\":\"FBQUFBQUFBQUFBQUFBQUFBQUFBQ=\"}}";
	CHECK(dw_psn_sess_msg_parse(J(ps5), m) == DW_OK);
	CHECK(m->peer_addr_fixed && m->sid == 321 && m->n_cand_total == 3 && m->n_cand == 2 &&
	      m->n_cand_skipped == 1);
	CHECK(m->cand[0].type == DW_PSN_CAND_LOCAL && m->cand[0].port == 9303);
	CHECK(m->cand[1].type == DW_PSN_CAND_STATIC); /* tipo sconosciuto = STATIC */
	CHECK(m->hashed_id_len == 20 && m->hashed_id[0] == 0x14 && m->hashed_id[19] == 0x14);

	/* RESULT e TERMINATE; testo rotto */
	CHECK(dw_psn_sess_msg_parse(J("{\"action\":\"RESULT\",\"reqId\":2,\"error\":0,\"connRequest\":{}}"), m) ==
	      DW_OK);
	CHECK(m->action == DW_PSN_ACT_RESULT && !m->has_conn && m->req_id == 2);
	CHECK(dw_psn_sess_msg_parse(J("{\"action\":\"TERMINATE\",\"reqId\":9,\"error\":1,\"connRequest\":{}}"),
	                            m) == DW_OK);
	CHECK(m->action == DW_PSN_ACT_TERMINATE && m->error == 1);
	CHECK(dw_psn_sess_msg_parse(J("{\"action\":\"OFFER\",\"reqId\":\"x\"}"), m) == DW_ERR_PARSE);
	CHECK(dw_psn_sess_msg_parse(J("non json"), m) == DW_ERR_PARSE);

	/* busta e notifica push (il corpo diventa una stringa con le virgolette protette) */
	static char env[4096], push[4096];
	n = dw_psn_msg_body(DW_PSN_ACT_RESULT, 1, NULL, body, sizeof(body));
	int el = dw_psn_msg_envelope(body, 42, "AABBCCDDEEFF00112233445566778899", env, sizeof(env));
	CHECK(el > 0);
	CHECK_STR(env, "{\"channel\":\"remote_play:1\",\"payload\":\"ver=1.0, type=text, body={\\\"action\\\":"
	               "\\\"RESULT\\\",\\\"reqId\\\":1,\\\"error\\\":0,\\\"connRequest\\\":{}}\",\"to\":[{"
	               "\"accountId\":\"42\",\"deviceUniqueId\":\"aabbccddeeff00112233445566778899\","
	               "\"platform\":\"PS5\"}]}");
	CHECK(dw_psn_msg_envelope(body, 42, "xyz", env, sizeof(env)) == -1);
	CHECK(dw_psn_msg_envelope(body, 0, "AABBCCDDEEFF00112233445566778899", env, sizeof(env)) == -1);
	/* la stessa busta letta come notifica in arrivo */
	snprintf(push, sizeof(push),
	         "{\"dataType\":\"psn:sessionManager:sys:rps:sessionMessage:created\",\"body\":{\"data\":"
	         "{\"sessionMessage\":{\"payload\":\"ver=1.0, type=text, body=%s\"}}}}",
	         strstr(env, "body=") + 5);
	*strstr(push, "\",\"to\"") = '\0'; /* taglia il destinatario */
	strcat(push, "\"}}}}");
	CHECK(dw_psn_sess_msg_from_push(push, strlen(push), m) == DW_OK);
	CHECK(m->action == DW_PSN_ACT_RESULT && m->req_id == 1);
	CHECK(dw_psn_sess_msg_from_push(J("{\"body\":{\"data\":{}}}"), m) == DW_ERR_INVALID);
	free(m);

	char a[32];
	dw_psn_addr_for_log("192.168.1.20", a, sizeof(a));
	CHECK_STR(a, "192.168.x.x");
	dw_psn_addr_for_log("203.0.113.7", a, sizeof(a));
	CHECK_STR(a, "pubblico");
	dw_psn_addr_for_log("100.70.1.2", a, sizeof(a));
	CHECK(strstr(a, "CGNAT") != NULL);
}

TEST(test_psn_custom_data1_forms)
{
	uint8_t raw[16], out[16], inner_b[18];
	char mid[64], cd1[64];
	for (int i = 0; i < 16; i++)
		raw[i] = (uint8_t)(0xC0 + i);
	dw_psn_cd1_form f;
	int extra = -1;
	/* doppio base64 classico (24 caratteri con "==" al secondo livello) */
	int m = dw_base64_encode(raw, 16, mid, sizeof(mid));
	dw_base64_encode((const uint8_t *)mid, (size_t)m, cd1, sizeof(cd1));
	CHECK(strlen(cd1) == 32);
	CHECK(dw_psn_decode_custom_data1_ex(cd1, out, &f, &extra) == DW_OK && f == DW_PSN_CD1_BASE64_TWICE &&
	      extra == 0 && memcmp(out, raw, 16) == 0);
	/* secondo livello di 24 caratteri senza "=": 18 byte, 2 in più da ignorare */
	memcpy(inner_b, raw, 16);
	inner_b[16] = 0x55;
	inner_b[17] = 0x66;
	m = dw_base64_encode(inner_b, 18, mid, sizeof(mid));
	CHECK(m == 24 && strchr(mid, '=') == NULL);
	dw_base64_encode((const uint8_t *)mid, 24, cd1, sizeof(cd1));
	CHECK(strlen(cd1) == 32);
	CHECK(dw_psn_decode_custom_data1_ex(cd1, out, &f, &extra) == DW_OK && f == DW_PSN_CD1_BASE64_TWICE &&
	      extra == 2 && memcmp(out, raw, 16) == 0);
	/* primo livello senza "=" finali */
	m = dw_base64_encode(raw, 16, mid, sizeof(mid));
	dw_base64_encode((const uint8_t *)mid, 22, cd1, sizeof(cd1)); /* senza i due '=' interni */
	char *eq = strchr(cd1, '=');
	if (eq)
		*eq = '\0';
	CHECK(dw_psn_decode_custom_data1_ex(cd1, out, &f, NULL) == DW_OK && memcmp(out, raw, 16) == 0);
	/* 32 cifre esadecimali */
	dw_hex_encode(raw, 16, cd1, sizeof(cd1));
	CHECK(dw_psn_decode_custom_data1_ex(cd1, out, &f, NULL) == DW_OK && f == DW_PSN_CD1_HEX &&
	      memcmp(out, raw, 16) == 0);
	dw_psn_cd1_shape sh;
	dw_psn_custom_data1_shape(cd1, &sh);
	CHECK(sh.len == 32 && sh.hex_chars == 32 && sh.level1_bytes == 24 && !sh.level1_printable);
	/* niente di riconoscibile */
	CHECK(dw_psn_decode_custom_data1_ex("QUJDREVG", out, &f, NULL) == DW_ERR_INVALID && f == DW_PSN_CD1_UNKNOWN);
	CHECK(dw_psn_decode_custom_data1_ex("****", out, &f, NULL) == DW_ERR_INVALID);
}

/* ------------------------------------------------------------ pacchetti da 88 byte */

TEST(test_psn_punch_packets)
{
	dw_psn_punch_ids ids;
	for (int i = 0; i < 20; i++) {
		ids.hashed_local[i] = (uint8_t)(0x10 + i);
		ids.hashed_console[i] = (uint8_t)(0x80 + i);
	}
	ids.sid_local = 0x1234;
	ids.sid_console = 0xABCD;
	uint8_t rid[5] = {1, 2, 3, 4, 5}, req[88], resp[88];
	dw_psn_punch_build_request(&ids, rid, req);
	CHECK(g32(req) == DW_PSN_PUNCH_REQ && req[4] == 0x10 && req[23] == 0x23 && req[24] == 0 && req[35] == 0);
	CHECK(req[0x24] == 0x80 && req[0x24 + 19] == 0x93 && req[0x24 + 20] == 0);
	CHECK(g16(req + 0x44) == 0x1234 && g16(req + 0x46) == 0xABCD && req[0x48] == 0 && req[0x4A] == 0);
	CHECK(memcmp(req + 0x4B, rid, 5) == 0 && req[0x50] == 0 && req[0x57] == 0);
	CHECK(dw_psn_punch_kind(req, 88) == 1 && dw_psn_punch_kind(req, 87) == 0);

	struct sockaddr_in a;
	dw_addr_ipv4("192.168.1.50", 9303, &a);
	dw_psn_punch_build_response(&ids, req, a.sin_addr.s_addr, 9303, resp);
	CHECK(g32(resp) == DW_PSN_PUNCH_RESP && dw_psn_punch_kind(resp, 88) == 2);
	CHECK(memcmp(resp + 0x4B, rid, 5) == 0);
	/* (sid_local, sid_console) XOR IPv4, sid_local XOR porta */
	CHECK(resp[0x50] == (0x12 ^ 192) && resp[0x51] == (0x34 ^ 168) && resp[0x52] == (0xAB ^ 1) &&
	      resp[0x53] == (0xCD ^ 50));
	CHECK(resp[0x54] == (0x12 ^ (9303 >> 8)) && resp[0x55] == (0x34 ^ (9303 & 0xFF)));
	CHECK(resp[0x56] == 0 && resp[0x57] == 0);
}

/* ------------------------------------------------------------ punch completo in locale */

/* Console finta: risponde ai messaggi via una coda e ai pacchetti da 88 byte. */
typedef struct {
	dw_socket sock;
	struct sockaddr_in addr;
	dw_psn_punch_ids ids; /* dal punto di vista della console */
	dw_psn_sess_msg queue[6];
	int head, count;
	int our_offer_req, accept_req;
	int results_seen, offers_seen, accepts_seen;
	int requests_answered;
	bool sent_own_request, got_response_ok;
	uint16_t our_port;    /* porta locale del client: deve tornare nel mappedPort dell'ACCEPT */
	bool accept_mapped_ok;
	uint8_t own_rid[5];
	char console_offer[1024];
} fake_console;

static void fc_push(fake_console *f, const char *body)
{
	dw_psn_sess_msg *m = &f->queue[(f->head + f->count) % 6];
	if (dw_psn_sess_msg_parse(body, strlen(body), m) == DW_OK)
		f->count++;
}

static dw_err fc_send(void *user, const char *body)
{
	fake_console *f = (fake_console *)user;
	dw_psn_sess_msg *m = (dw_psn_sess_msg *)calloc(1, sizeof(*m));
	dw_err rc = DW_ERR_PARSE;
	char reply[256];
	if (m && dw_psn_sess_msg_parse(body, strlen(body), m) == DW_OK) {
		rc = DW_OK;
		if (m->action == DW_PSN_ACT_RESULT) {
			f->results_seen++;
		} else if (m->action == DW_PSN_ACT_OFFER) {
			f->offers_seen++;
			f->our_offer_req = m->req_id;
			memcpy(f->ids.hashed_console, m->hashed_id, 20); /* il nostro, per la console */
			f->ids.sid_console = (uint16_t)m->sid;
			/* una OFFER ripetuta della console prima del RESULT: va confermata */
			fc_push(f, f->console_offer);
			snprintf(reply, sizeof(reply),
			         "{\"action\":\"RESULT\",\"reqId\":%d,\"error\":0,\"connRequest\":{}}", m->req_id);
			fc_push(f, reply);
		} else if (m->action == DW_PSN_ACT_ACCEPT) {
			f->accepts_seen++;
			f->accept_req = m->req_id;
			f->accept_mapped_ok = m->n_cand == 1 && strcmp(m->cand[0].mapped_addr, "127.0.0.1") == 0 &&
			                      m->cand[0].mapped_port == f->our_port && m->cand[0].type == DW_PSN_CAND_LOCAL;
			if (m->n_cand == 1 && m->cand[0].port == ntohs(f->addr.sin_port))
				fc_push(f, "{\"action\":\"ACCEPT\",\"reqId\":7,\"error\":0,\"connRequest\":{\"sid\":4660,"
				           "\"peerSid\":1,\"skey\":\"AAAAAAAAAAAAAAAAAAAAAA==\",\"natType\":0,"
				           "\"candidate\":[],\"defaultRouteMacAddr\":\"\",\"localPeerAddr\":,"
				           "\"localHashedId\":\"\"}}");
		}
	}
	free(m);
	return rc;
}

static dw_err fc_next(void *user, int timeout_ms, dw_psn_sess_msg *out)
{
	fake_console *f = (fake_console *)user;
	(void)timeout_ms;
	if (f->count == 0)
		return DW_ERR_TIMEOUT;
	*out = f->queue[f->head];
	f->head = (f->head + 1) % 6;
	f->count--;
	return DW_OK;
}

static bool fc_idle(void *user)
{
	fake_console *f = (fake_console *)user;
	uint8_t b[128];
	struct sockaddr_in from;
	int n;
	while ((n = dw_sock_recvfrom_timeout(f->sock, b, sizeof(b), &from, 0)) > 0) {
		int kind = dw_psn_punch_kind(b, (size_t)n);
		if (kind == 1) {
			if (!f->sent_own_request) {
				/* prima una richiesta della console verso di noi */
				uint8_t q[88];
				dw_psn_punch_build_request(&f->ids, f->own_rid, q);
				dw_sock_sendto(f->sock, q, sizeof(q), &from);
				f->sent_own_request = true;
			}
			/* poi la risposta della console alla nostra richiesta */
			uint8_t r[88];
			dw_psn_punch_build_response(&f->ids, b, from.sin_addr.s_addr, ntohs(from.sin_port), r);
			dw_sock_sendto(f->sock, r, sizeof(r), &from);
			f->requests_answered++;
		} else if (kind == 2) {
			/* la nostra risposta: id ricopiato e XOR con l'indirizzo della console */
			uint16_t want = (uint16_t)(f->ids.sid_console ^ ntohs(f->addr.sin_port));
			const uint8_t *ip = (const uint8_t *)&f->addr.sin_addr.s_addr;
			f->got_response_ok = memcmp(b + 0x4B, f->own_rid, 5) == 0 &&
			                     (b[0x50] ^ ip[0]) == (f->ids.sid_console >> 8) &&
			                     (b[0x51] ^ ip[1]) == (f->ids.sid_console & 0xFF) &&
			                     g16(b + 0x54) == want;
		}
	}
	return false;
}

TEST(test_psn_punch_loopback)
{
	CHECK(dw_net_init() == DW_OK);
	static fake_console f;
	memset(&f, 0, sizeof(f));
	f.sock = udp_local(&f.addr);
	CHECK(dw_sock_valid(f.sock));
	if (!dw_sock_valid(f.sock))
		return;
	f.ids.sid_local = 4660;
	for (int i = 0; i < 20; i++)
		f.ids.hashed_local[i] = (uint8_t)(0xA0 + i);
	memcpy(f.own_rid, "\x09\x08\x07\x06\x05", 5);
	/* OFFER della console: un candidato LOCAL (la console finta) e uno irraggiungibile */
	snprintf(f.console_offer, sizeof(f.console_offer),
	         "{\"action\":\"OFFER\",\"reqId\":1,\"error\":0,\"connRequest\":{\"sid\":4660,\"peerSid\":0,"
	         "\"skey\":\"AAAAAAAAAAAAAAAAAAAAAA==\",\"natType\":2,\"candidate\":["
	         "{\"type\":\"STATIC\",\"addr\":\"127.0.0.1\",\"mappedAddr\":\"0.0.0.0\",\"port\":9,\"mappedPort\":0},"
	         "{\"type\":\"LOCAL\",\"addr\":\"127.0.0.1\",\"mappedAddr\":\"0.0.0.0\",\"port\":%u,\"mappedPort\":0}],"
	         "\"defaultRouteMacAddr\":\"aa:bb:cc:dd:ee:ff\",\"localPeerAddr\":,"
	         "\"localHashedId\":\"oKGio6SlpqeoqaqrrK2ur7CxsrM=\"}}",
	         (unsigned)ntohs(f.addr.sin_port));
	fc_push(&f, f.console_offer);

	static dw_psn_punch p;
	CHECK(dw_psn_punch_init(&p, 1234567) == DW_OK);
	struct sockaddr_in route;
	dw_addr_ipv4("127.0.0.1", 9, &route);
	CHECK(dw_psn_punch_open(&p, &route, NULL, 0, 100) == DW_OK);
	CHECK(p.n_local == 1 && p.local_cand[0].type == DW_PSN_CAND_LOCAL &&
	      strcmp(p.local_cand[0].addr, "127.0.0.1") == 0 && p.local_cand[0].port == p.local_port);
	f.our_port = p.local_port;
	dw_psn_signal sig = {&f, fc_send, fc_next, fc_idle};
	dw_err e = dw_psn_punch_run(&p, &sig);
	CHECK(e == DW_OK && p.established && p.stage == DW_PSN_ST_DONE);
	CHECK(f.accept_mapped_ok && strcmp(p.chosen.mapped_addr, "127.0.0.1") == 0);
	CHECK(p.chosen.type == DW_PSN_CAND_LOCAL && p.chosen.port == ntohs(f.addr.sin_port));
	CHECK(p.peer.sin_port == f.addr.sin_port && p.peer.sin_addr.s_addr == f.addr.sin_addr.s_addr);
	CHECK(p.ids.sid_console == 4660 && p.ids.hashed_console[0] == 0xA0 && p.ids.hashed_console[19] == 0xB3);
	CHECK(f.offers_seen == 1 && f.accepts_seen == 1 && f.results_seen == 3); /* OFFER, ripetuta, ACCEPT */
	CHECK(f.our_offer_req == 2 && f.accept_req == 3 && p.dup_offers == 1);
	CHECK(f.requests_answered >= 1 && p.resp_received == 1);
	CHECK(p.req_from_console == 1 && p.resp_sent == 1 && f.got_response_ok);
	CHECK(p.console_cands == 2 && p.peer_addr_fixed);
	/* secondo punch (DATA): stessa identità, reqId che proseguono, peerSid = sid della console */
	static dw_psn_punch pd;
	CHECK(dw_psn_punch_init_data(&pd, &p) == DW_OK);
	CHECK(pd.is_data && pd.offer_peer_sid == 4660 && pd.next_req_id == p.next_req_id &&
	      pd.ids.sid_local == p.ids.sid_local && memcmp(pd.ids.hashed_local, p.ids.hashed_local, 20) == 0 &&
	      !dw_sock_valid(pd.sock) && !pd.established);
	CHECK(p.console_offer_req_id == 1 && pd.stale_offer_req_id == 1 && pd.console_offer_req_id == -1 &&
	      pd.stale_offer_port == 9); /* porta del primo candidato dell'OFFER CTRL */

	/* Punch DATA con una ripetizione in ritardo dell'OFFER CTRL in coda prima dell'OFFER
	 * DATA (revisione dei passi 4-5): va confermata e scartata, i candidati sono quelli
	 * della nuova OFFER. Nuovo socket della console finta = nuova porta (canale DATA). */
	char ctrl_offer[1024];
	memcpy(ctrl_offer, f.console_offer, sizeof(ctrl_offer));
	uint16_t ctrl_port = ntohs(f.addr.sin_port);
	dw_socket ctrl_sock = f.sock;
	f.sock = udp_local(&f.addr);
	CHECK(dw_sock_valid(f.sock) && ntohs(f.addr.sin_port) != ctrl_port);
	snprintf(f.console_offer, sizeof(f.console_offer),
	         "{\"action\":\"OFFER\",\"reqId\":4,\"error\":0,\"connRequest\":{\"sid\":4660,\"peerSid\":0,"
	         "\"skey\":\"AAAAAAAAAAAAAAAAAAAAAA==\",\"natType\":2,\"candidate\":["
	         "{\"type\":\"LOCAL\",\"addr\":\"127.0.0.1\",\"mappedAddr\":\"0.0.0.0\",\"port\":%u,\"mappedPort\":0}],"
	         "\"defaultRouteMacAddr\":\"aa:bb:cc:dd:ee:ff\",\"localPeerAddr\":,"
	         "\"localHashedId\":\"oKGio6SlpqeoqaqrrK2ur7CxsrM=\"}}",
	         (unsigned)ntohs(f.addr.sin_port));
	memset(&f.queue, 0, sizeof(f.queue));
	f.head = f.count = 0;
	f.results_seen = f.offers_seen = f.accepts_seen = f.requests_answered = 0;
	f.sent_own_request = f.got_response_ok = f.accept_mapped_ok = false;
	fc_push(&f, ctrl_offer);      /* ripetizione dell'OFFER CTRL (reqId 1, porta CTRL) */
	fc_push(&f, f.console_offer); /* OFFER DATA */
	{
		/* riconoscimento: stesso reqId e porta CTRL = ripetizione; altra porta = OFFER nuova */
		dw_psn_sess_msg *mm = (dw_psn_sess_msg *)calloc(1, sizeof(*mm));
		CHECK(mm && dw_psn_sess_msg_parse(ctrl_offer, strlen(ctrl_offer), mm) == DW_OK);
		CHECK(mm && dw_psn_punch_is_stale_offer(&pd, mm) && !dw_psn_punch_is_stale_offer(&p, mm));
		if (mm) {
			mm->cand[0].port = mm->cand[1].port = 7777;
			CHECK(!dw_psn_punch_is_stale_offer(&pd, mm));
			mm->req_id = 4;
			mm->cand[1].port = ctrl_port;
			CHECK(!dw_psn_punch_is_stale_offer(&pd, mm));
		}
		free(mm);
	}
	CHECK(dw_psn_punch_open(&pd, &route, NULL, 0, 100) == DW_OK);
	f.our_port = pd.local_port;
	e = dw_psn_punch_run(&pd, &sig);
	CHECK(e == DW_OK && pd.established && pd.stale_offers == 1 && pd.console_offer_req_id == 4);
	CHECK(pd.chosen.port == ntohs(f.addr.sin_port) && pd.peer.sin_port == f.addr.sin_port);
	CHECK(f.offers_seen == 1 && f.accepts_seen == 1 && f.accept_mapped_ok);
	CHECK(f.results_seen == 4); /* OFFER CTRL scartata, OFFER DATA, sua ripetizione, ACCEPT */
	CHECK(f.our_offer_req == 5 && f.accept_req == 6); /* reqId che proseguono dal CTRL */
	dw_psn_punch_close(&pd);
	dw_sock_close(f.sock);
	f.sock = ctrl_sock;
	f.addr.sin_port = htons(ctrl_port);
	memcpy(f.console_offer, ctrl_offer, sizeof(ctrl_offer));
	dw_psn_punch_close(&p);
	static dw_psn_punch none; /* mai aperto */
	CHECK(dw_psn_punch_init_data(&pd, &none) == DW_ERR_INVALID); /* serve un CTRL aperto */

	/* TERMINATE dalla console: si interrompe */
	memset(&f.queue, 0, sizeof(f.queue));
	f.head = f.count = 0;
	fc_push(&f, "{\"action\":\"TERMINATE\",\"reqId\":1,\"error\":0,\"connRequest\":{}}");
	CHECK(dw_psn_punch_init(&p, 1) == DW_OK);
	CHECK(dw_psn_punch_open(&p, &route, NULL, 0, 100) == DW_OK);
	e = dw_psn_punch_run(&p, &sig);
	CHECK(e == DW_ERR_REFUSED && p.terminated && p.stage == DW_PSN_ST_WAIT_OFFER && !p.established);
	dw_psn_punch_close(&p);
	dw_sock_close(f.sock);
}

/* ------------------------------------------------------------ registrazione PSN */

TEST(test_regist_psn_crypto)
{
	uint8_t amb[16], cd1[16], d1[16], d2[16];
	for (int i = 0; i < 16; i++) {
		amb[i] = (uint8_t)(0x30 + i);
		cd1[i] = (uint8_t)(0x50 + i);
		d1[i] = (uint8_t)(0x70 + i);
		d2[i] = (uint8_t)(0x90 + i);
	}
	/* chiave: tabella XOR RPCrypt(data1, data2, contatore 0)(customData1) */
	dw_rpcrypt c, cd;
	CHECK(dw_rpcrypt_init_regist_psn(&c, DW_TARGET_PS5_1, amb, 13, cd1, d1, d2) == DW_OK);
	cd.target = DW_TARGET_PS5_1;
	memcpy(cd.bright, d1, 16);
	memcpy(cd.ambassador, d2, 16);
	uint8_t e[16];
	CHECK(dw_rpcrypt_encrypt(&cd, 0, cd1, e, 16) == DW_OK);
	bool ok = memcmp(c.ambassador, amb, 16) == 0;
	for (int i = 0; i < 16; i++)
		ok = ok && c.bright[i] == (uint8_t)(dw_rp_regist_keys_0[i * DW_RP_REGIST_STRIDE + 13] ^ e[i]);
	CHECK(ok);
	CHECK(dw_rpcrypt_init_regist_psn(&c, DW_TARGET_PS5_1, amb, 32, cd1, d1, d2) == DW_ERR_INVALID);
	CHECK(dw_rpcrypt_init_regist_psn(&c, DW_TARGET_PS4_10, amb, 1, cd1, d1, d2) == DW_ERR_UNSUPPORTED);

	/* ambassador offuscato, e il suo inverso (quello che fa la console) */
	uint8_t aero[16];
	CHECK(dw_rpcrypt_aeropause_psn(DW_TARGET_PS5_1, 8, amb, aero) == DW_OK);
	ok = true;
	for (int i = 0; i < 16; i++) {
		uint8_t k = dw_rp_regist_keys_1[i * DW_RP_REGIST_STRIDE + 8];
		ok = ok && aero[i] == (uint8_t)((uint8_t)(amb[i] - i + 0x2B) ^ k);
		ok = ok && (uint8_t)((aero[i] ^ k) + i - 0x2B) == amb[i];
	}
	CHECK(ok);

	/* corpo della richiesta: la console finta ricava l'ambassador, decifra il testo
	 * interno, cifra la risposta; il client la legge */
	static uint8_t buf[1024];
	size_t len = 0;
	dw_rpcrypt crypt;
	CHECK(dw_regist_build_payload_psn(DW_TARGET_PS5_1, amb, "AQIDBAUGBwg=", cd1, d1, d2, buf, sizeof(buf), &len,
	                                  &crypt) == DW_OK);
	size_t k0 = buf[0x18D] & 0x1F, k1 = buf[0] >> 3;
	uint8_t got_aero[16], amb2[16];
	memcpy(got_aero + 8, buf + 0xC7, 8);
	memcpy(got_aero, buf + 0x191, 8);
	for (int i = 0; i < 16; i++)
		amb2[i] = (uint8_t)((got_aero[i] ^ dw_rp_regist_keys_1[i * DW_RP_REGIST_STRIDE + k1]) + i - 0x2B);
	CHECK(memcmp(amb2, amb, 16) == 0);
	dw_rpcrypt console;
	CHECK(dw_rpcrypt_init_regist_psn(&console, DW_TARGET_PS5_1, amb2, k0, cd1, d1, d2) == DW_OK);
	uint8_t inner[256];
	size_t il = len - DW_REGIST_PADDING_SIZE;
	CHECK(dw_rpcrypt_decrypt(&console, 0, buf + DW_REGIST_PADDING_SIZE, inner, il) == DW_OK);
	CHECK(il > 20 && memcmp(inner, "Client-Type: ", 13) == 0 && strstr((char *)inner, "Np-AccountId: AQIDBAUGBwg=") != NULL);
	static char resp_body[] = "PS5-RegistKey: 0a1b2c3d\r\nRP-KeyType: 2\r\n"
	                          "RP-Key: 00112233445566778899aabbccddeeff\r\nPS5-Mac: 001122334455\r\n";
	uint8_t enc[256];
	size_t rl = strlen(resp_body);
	CHECK(dw_rpcrypt_encrypt(&console, 0, (uint8_t *)resp_body, enc, rl) == DW_OK);
	dw_registration reg;
	CHECK(dw_regist_parse_payload(&crypt, DW_TARGET_PS5_1, enc, rl, &reg) == DW_OK);
	CHECK_STR(reg.regist_key_hex, "0a1b2c3d");
	CHECK(reg.rp_key[0] == 0x00 && reg.rp_key[15] == 0xff && reg.regist_key[0] == 0x0a && reg.regist_key[4] == 0);

	/* intestazione con l'IP locale nell'header HOST */
	char hdr[512];
	int hl = dw_regist_build_header_host(hdr, sizeof(hdr), DW_TARGET_PS5_1, len, "192.168.1.20");
	CHECK(hl > 0 && strstr(hdr, "HOST: 192.168.1.20\r\n") && strstr(hdr, "/sie/ps5/rp/sess/rgst"));
	CHECK(dw_regist_build_header_host(hdr, sizeof(hdr), DW_TARGET_PS5_1, len, "a\r\nb") == -1);
	/* la variante di casa resta com'era */
	hl = dw_regist_build_header(hdr, sizeof(hdr), DW_TARGET_PS5_1, len);
	CHECK(hl > 0 && strstr(hdr, "HOST: 10.0.2.15\r\n"));
}

/* ------------------------------------------------------------ init + ctrl su RUDP */

TEST(test_session_rudp_loopback)
{
	CHECK(dw_net_init() == DW_OK);
	struct sockaddr_in ca, pa;
	dw_socket cli = udp_local(&ca), con = udp_local(&pa);
	CHECK(dw_sock_valid(cli) && dw_sock_valid(con));
	if (!dw_sock_valid(cli) || !dw_sock_valid(con))
		return;
	static dw_registration reg;
	memset(&reg, 0, sizeof(reg));
	reg.target = DW_TARGET_PS5_1;
	strcpy(reg.regist_key_hex, "0a1b2c3d");
	reg.regist_key[0] = 0x0a;
	reg.regist_key[1] = 0x1b;
	reg.regist_key[2] = 0x2c;
	reg.regist_key[3] = 0x3d;
	for (int i = 0; i < 16; i++)
		reg.rp_key[i] = (uint8_t)(0x11 * i);
	uint8_t nonce[16];
	for (int i = 0; i < 16; i++)
		nonce[i] = (uint8_t)(0xE0 + i);
	dw_rpcrypt sc;
	CHECK(dw_rpcrypt_init_session(&sc, DW_TARGET_PS5_1, nonce, reg.rp_key) == DW_OK);
	char nonce_b64[32], st_b64[32];
	dw_base64_encode(nonce, 16, nonce_b64, sizeof(nonce_b64));
	uint8_t st[16] = {2}, st_enc[16];
	dw_rpcrypt_encrypt(&sc, 0, st, st_enc, 16);
	dw_base64_encode(st_enc, 16, st_b64, sizeof(st_b64));

	/* risposte della console in coda, nell'ordine */
	g_console_counter = 0x4000;
	uint8_t initd[14] = {0, 0, 0, 0, 0, 0, 'C', 'K', 1, 2, 3, 4, 5, 6};
	char http[256];
	console_send(con, &ca, DW_RUDP_INIT_RESPONSE, initd, sizeof(initd));
	console_send(con, &ca, DW_RUDP_COOKIE_RESPONSE, NULL, 0);
	snprintf(http, sizeof(http), "HTTP/1.1 200 OK\r\nRP-Nonce: %s\r\nContent-Length: 0\r\n\r\n", nonce_b64);
	console_send(con, &ca, DW_RUDP_DATA, (const uint8_t *)http, strlen(http));
	console_send(con, &ca, DW_RUDP_FINISH, NULL, 0);
	console_send(con, &ca, DW_RUDP_INIT_RESPONSE, initd, sizeof(initd));
	console_send(con, &ca, DW_RUDP_COOKIE_RESPONSE, NULL, 0);
	snprintf(http, sizeof(http), "HTTP/1.1 200 OK\r\nRP-Server-Type: %s\r\nContent-Length: 0\r\n\r\n", st_b64);
	console_send(con, &ca, DW_RUDP_DATA, (const uint8_t *)http, strlen(http));
	/* SESSION_ID cifrato al contatore remoto 1, poi lo stesso messaggio ritrasmesso
	 * (stesso contatore RUDP: va scartato), poi una richiesta di heartbeat */
	uint8_t sid[75], sid_enc[75], fr[128], d[160];
	sid[0] = 0x4A;
	for (int i = 1; i < 75; i++)
		sid[i] = (uint8_t)('A' + i % 26);
	dw_rpcrypt_encrypt(&sc, 1, sid, sid_enc, sizeof(sid));
	size_t fl = fake_frame(DW_CTRL_SESSION_ID, sid_enc, sizeof(sid_enc), fr);
	uint16_t sid_counter = g_console_counter;
	console_send(con, &ca, DW_RUDP_DATA, fr, fl);
	d[0] = (uint8_t)(sid_counter >> 8);
	d[1] = (uint8_t)sid_counter;
	memcpy(d + 2, fr, fl);
	uint8_t b[512];
	size_t bn = raw_msg(DW_RUDP_DATA, d, 2 + fl, b);
	dw_sock_sendto(con, b, bn, &ca);
	fl = fake_frame(DW_CTRL_HEARTBEAT_REQ, NULL, 0, fr);
	console_send(con, &ca, DW_RUDP_DATA, fr, fl);

	static dw_rudp r;
	static dw_session s;
	CHECK(dw_rudp_init(&r, cli, &pa) == DW_OK);
	uint32_t reason = 1;
	dw_session_rudp_info info;
	dw_err e = dw_session_start_rudp(&s, &reg, &r, "127.0.0.1", 50123, &reason, &info);
	CHECK(e == DW_OK && reason == 0);
	CHECK(info.init_status == 200 && info.ctrl_status == 200 && info.init_finish_ok);
	CHECK(s.server_type == 2 && s.ctrl.local == 6 && s.ctrl.remote == 1);
	CHECK(dw_session_wait_id(&s, 1000) == DW_OK);
	CHECK(s.have_session_id && !s.session_id_fallback && strlen(s.session_id) == 74);
	CHECK(dw_session_pump(&s, 300, false) == DW_OK);
	CHECK(s.frames_dup == 1 && s.heartbeats == 1 && s.hb_auto && s.ctrl.remote == 2);

	/* lato console: richieste HTTP con Host = IP:porta del candidato, ACK, heartbeat */
	struct sockaddr_in from;
	dw_rudp_msg m[DW_RUDP_MSGS_MAX];
	int n, k, sessions = 0, acks = 0, frames = 0;
	bool host_ok = true, hb_rep = false;
	uint16_t hb_counter = 0;
	while ((n = dw_sock_recvfrom_timeout(con, b, sizeof(b), &from, 200)) > 0) {
		k = dw_rudp_parse(b, (size_t)n, m, DW_RUDP_MSGS_MAX);
		if (k == 2 && m[0].type == DW_RUDP_SESSION_MESSAGE) {
			sessions++;
			host_ok = host_ok && memmem_simple(m[1].data, m[1].data_len, "Host: 127.0.0.1:50123\r\n");
		} else if (k == 1 && m[0].type == DW_RUDP_ACK) {
			acks++;
		} else if (k == 1 && m[0].type == DW_RUDP_DATA && m[0].data_len == 10) {
			frames++;
			hb_rep = g16(m[0].data + 2 + 4) == DW_CTRL_HEARTBEAT_REP;
			hb_counter = m[0].counter;
		}
	}
	CHECK(sessions == 2 && host_ok);
	CHECK(acks >= 4); /* FINISH dell'init, risposta ctrl, frame */
	CHECK(frames >= 1 && hb_rep && dw_rudp_pending_count(&r) == 1);
	/* conferma della console: la coda si svuota */
	/* dati dell'ACK: [contatore della console] [nostro contatore confermato] 00 92 */
	uint8_t ackd[4] = {(uint8_t)((hb_counter + 1) >> 8), (uint8_t)(hb_counter + 1), 0x00, 0x92};
	console_send(con, &ca, DW_RUDP_ACK, ackd, sizeof(ackd));
	CHECK(dw_session_pump(&s, 200, false) == DW_OK);
	CHECK(dw_rudp_pending_count(&r) == 0);

	/* passo 6: "passa allo stream" (non cifrato, il contatore del ctrl non cambia), poi la
	 * conferma 0x34 della console (frame vuoto: niente cifratura) */
	while (dw_sock_recvfrom_timeout(con, b, sizeof(b), &from, 50) > 0)
		; /* eventuali ritrasmissioni già partite */
	uint64_t local_before = s.ctrl.local;
	CHECK(!s.stream_switch_ok && dw_session_send_stream_switch(&s) == DW_OK && s.stream_switch_sent);
	CHECK(s.ctrl.local == local_before && dw_rudp_pending_count(&r) == 1);
	n = dw_sock_recvfrom_timeout(con, b, sizeof(b), &from, 500);
	k = n > 0 ? dw_rudp_parse(b, (size_t)n, m, DW_RUDP_MSGS_MAX) : 0;
	CHECK(k == 1 && m[0].type == DW_RUDP_DATA && m[0].data_len == 2 + DW_RUDP_SWITCH_FRAME_SIZE &&
	      memcmp(m[0].data + 2, "\x00\x00\x00\x10\x00\x0D\x00\x00", 8) == 0);
	uint16_t sw_counter = k == 1 ? m[0].counter : 0;
	CHECK(dw_session_wait_stream_switch(&s, 100) == DW_OK && !s.stream_switch_ok); /* niente ancora */
	fl = fake_frame(DW_CTRL_SWITCH_TO_STREAM, NULL, 0, fr);
	{
		/* conferma RUDP (sottotipo 0x12: contatore, nostro contatore + 1, frame all'offset 8) */
		uint8_t dd[64];
		dd[0] = (uint8_t)(g_console_counter >> 8);
		dd[1] = (uint8_t)g_console_counter;
		g_console_counter++;
		dd[2] = (uint8_t)((sw_counter + 1) >> 8);
		dd[3] = (uint8_t)(sw_counter + 1);
		memset(dd + 4, 0, 4);
		memcpy(dd + 8, fr, fl);
		bn = raw_msg(0x1230, dd, 8 + fl, b);
		dw_sock_sendto(con, b, bn, &ca);
	}
	CHECK(dw_session_wait_stream_switch(&s, 1000) == DW_OK && s.stream_switch_ok);
	CHECK(dw_rudp_pending_count(&r) == 0 && s.ctrl.remote == 2); /* frame vuoto: nessun contatore */
	while (dw_sock_recvfrom_timeout(con, b, sizeof(b), &from, 50) > 0)
		; /* ACK del client */

	/* FINISH della console: canale chiuso */
	console_send(con, &ca, DW_RUDP_FINISH, NULL, 0);
	CHECK(dw_session_pump(&s, 500, false) == DW_ERR_NETWORK && s.link == DW_SESSION_CLOSED_BY_CONSOLE);
	CHECK(dw_session_send(&s, DW_CTRL_HEARTBEAT_REP, NULL, 0) == DW_ERR_NETWORK);
	CHECK(dw_session_send_stream_switch(&s) == DW_ERR_NETWORK); /* canale chiuso */
	dw_session_close(&s);
	dw_sock_close(cli);
	dw_sock_close(con);
}

/* ------------------------------------------------------------ passo 6: pezzi puri */

TEST(test_rudp_switch_frame)
{
	uint8_t rnd[16], f[DW_RUDP_SWITCH_FRAME_SIZE], b[64];
	for (int i = 0; i < 16; i++)
		rnd[i] = (uint8_t)(0xA0 + i);
	dw_rudp_build_switch_frame(rnd, f);
	CHECK(memcmp(f, "\x00\x00\x00\x10\x00\x0D\x00\x00", 8) == 0 && memcmp(f + 8, rnd, 16) == 0);
	/* dentro un messaggio dati: lunghezza 8 + 2 + 24 = 34, tipo 0x0230 */
	size_t n = dw_rudp_build_data(0x1234, f, sizeof(f), b, sizeof(b));
	CHECK(n == 34 && g16(b) == (0xC000 | 34) && g32(b + 2) == DW_RUDP_MAGIC && g16(b + 6) == DW_RUDP_DATA &&
	      g16(b + 8) == 0x1234 && memcmp(b + 10, f, sizeof(f)) == 0);
	/* una sessione senza RUDP (in casa) non lo manda */
	static dw_session s;
	memset(&s, 0, sizeof(s));
	s.sock = DW_INVALID_SOCKET;
	CHECK(dw_session_send_stream_switch(&s) == DW_ERR_INVALID && !s.stream_switch_sent);
	CHECK(dw_session_send_stream_switch(NULL) == DW_ERR_INVALID);
	CHECK(strcmp(dw_ctrl_type_name(DW_CTRL_SWITCH_TO_STREAM), "SWITCH_TO_STREAM") == 0);
}

/* STUN servito a fette: la "rete" è la callback idle stessa, che fa da server STUN e
 * risponde alla seconda chiamata (serve che idle venga chiamata durante l'attesa). */
typedef struct {
	dw_socket srv;
	int calls;
	bool answered;
} stun_idle_ctx;

static bool stun_idle_server(void *user)
{
	stun_idle_ctx *c = (stun_idle_ctx *)user;
	c->calls++;
	if (c->answered || c->calls < 2)
		return false;
	uint8_t b[64];
	struct sockaddr_in from;
	int n = dw_sock_recvfrom_timeout(c->srv, b, sizeof(b), &from, 0);
	if (n != DW_STUN_HEADER_SIZE)
		return false;
	/* Binding Success con XOR-MAPPED-ADDRESS 203.0.113.5:40000 (dati di prova) */
	uint8_t r[32];
	r[0] = 0x01;
	r[1] = 0x01;
	r[2] = 0;
	r[3] = 12;
	memcpy(r + 4, b + 4, 16); /* cookie + ID di transazione */
	uint32_t ip = (203u << 24 | 0u << 16 | 113u << 8 | 5u) ^ DW_STUN_MAGIC_COOKIE;
	uint16_t port = (uint16_t)(40000 ^ (DW_STUN_MAGIC_COOKIE >> 16));
	uint8_t a[12] = {0x00, 0x20, 0x00, 0x08, 0x00, 0x01, (uint8_t)(port >> 8), (uint8_t)port,
	                 (uint8_t)(ip >> 24), (uint8_t)(ip >> 16), (uint8_t)(ip >> 8), (uint8_t)ip};
	memcpy(r + 20, a, sizeof(a));
	dw_sock_sendto(c->srv, r, sizeof(r), &from);
	c->answered = true;
	return false;
}

TEST(test_stun_query_idle)
{
	CHECK(dw_net_init() == DW_OK);
	struct sockaddr_in ca, sa;
	dw_socket cli = udp_local(&ca);
	stun_idle_ctx c;
	memset(&c, 0, sizeof(c));
	c.srv = udp_local(&sa);
	CHECK(dw_sock_valid(cli) && dw_sock_valid(c.srv));
	if (!dw_sock_valid(cli) || !dw_sock_valid(c.srv))
		return;
	uint32_t ip = 0;
	uint16_t port = 0;
	uint64_t t0 = dw_time_ms();
	CHECK(dw_stun_query_idle(cli, &sa, 2000, stun_idle_server, &c, &ip, &port) == DW_OK);
	CHECK(c.answered && c.calls >= 2 && ip == (203u << 24 | 113u << 8 | 5u) && port == 40000);
	CHECK(dw_time_ms() - t0 < 1500); /* la risposta arriva alla seconda fetta (~200 ms) */
	/* senza risposta: idle chiamata a fette, poi il tetto */
	c.calls = 0;
	c.answered = true; /* il "server" non risponde più */
	t0 = dw_time_ms();
	CHECK(dw_stun_query_idle(cli, &sa, 450, stun_idle_server, &c, &ip, &port) == DW_ERR_TIMEOUT);
	CHECK(c.calls >= 3 && dw_time_ms() - t0 < 1000);
	dw_sock_close(cli);
	dw_sock_close(c.srv);
}

/* Stream sul socket DATA del chiamante: argomenti, messaggi di punch in ritardo ignorati,
 * socket lasciato aperto da dw_stream_stop. */
TEST(test_stream_external_socket)
{
	CHECK(dw_net_init() == DW_OK);
	struct sockaddr_in ca, pa;
	dw_socket cli = udp_local(&ca), con = udp_local(&pa);
	CHECK(dw_sock_valid(cli) && dw_sock_valid(con));
	if (!dw_sock_valid(cli) || !dw_sock_valid(con))
		return;
	static dw_stream st;
	static dw_session s;
	memset(&s, 0, sizeof(s));
	s.sock = DW_INVALID_SOCKET;
	dw_stream_config cfg;
	dw_stream_config_default(&cfg);
	cfg.mtu = DW_STREAM_MTU_REMOTE;
	/* senza ID di sessione, senza socket o senza indirizzo: rifiutato, socket intatto */
	CHECK(dw_stream_start_on(&st, &s, &cfg, NULL, NULL, 100, cli, &pa, NULL, NULL) == DW_ERR_INVALID);
	s.have_session_id = true;
	CHECK(dw_stream_start_on(&st, &s, &cfg, NULL, NULL, 100, cli, &pa, NULL, NULL) == DW_ERR_INVALID); /* ctrl chiuso */
	CHECK(dw_stream_start_on(&st, &s, &cfg, NULL, NULL, 100, DW_INVALID_SOCKET, &pa, NULL, NULL) == DW_ERR_INVALID);
	CHECK(dw_stream_start_on(&st, &s, &cfg, NULL, NULL, 100, cli, NULL, NULL, NULL) == DW_ERR_INVALID);
	CHECK(dw_sock_valid(st.sock) == false);
	/* stream "a mano" sul socket esterno: un messaggio di punch da 88 byte dalla console
	 * si ignora (contato), uno da un altro indirizzo nemmeno si guarda */
	memset(&st, 0, sizeof(st));
	st.sock = cli;
	st.sock_owned = false;
	st.addr = pa;
	uint8_t punch[88];
	memset(punch, 0, sizeof(punch));
	punch[0] = 0x06;
	dw_sock_sendto(con, punch, sizeof(punch), &ca);
	punch[0] = 0x07;
	dw_sock_sendto(con, punch, sizeof(punch), &ca);
	CHECK(dw_stream_poll(&st, 100) == DW_OK);
	CHECK(st.punch_late == 2 && st.other_packets == 0);
	dw_stream_stop(&st);
	CHECK(!dw_sock_valid(st.sock));
	/* il socket del chiamante resta aperto e utilizzabile */
	CHECK(dw_sock_sendto(cli, punch, sizeof(punch), &pa) == (int)sizeof(punch));
	uint8_t b[128];
	struct sockaddr_in from;
	CHECK(dw_sock_recvfrom_timeout(con, b, sizeof(b), &from, 500) == (int)sizeof(punch));
	dw_sock_close(cli);
	dw_sock_close(con);
}

/* Prova "mtu N" sul filo: una "console" finta in un thread risponde all'handshake Takion e
 * raccoglie i pezzi del BIG (DATA senza conferme: le ripetizioni si riconoscono dal TSN) */
typedef struct {
	dw_socket sock;
	volatile int done;  /* BIG completo, o la console ha smesso */
	int pieces;         /* pezzi del BIG */
	int max_len;        /* datagramma DATA più grande */
	bool bad;           /* pezzo malformato o BIG troppo grande */
	size_t big_len;
	uint8_t big[4096];
} mtu_console;

static void mtu_console_run(void *arg)
{
	mtu_console *f = (mtu_console *)arg;
	static uint8_t b[2048];
	struct sockaddr_in from;
	uint32_t tag_cli = 0, next_tsn = 0;
	bool have_tsn = false;
	uint64_t until = dw_time_ms() + 5000;
	while (!dw_flag_get(&f->done) && dw_time_ms() < until) {
		int n = dw_sock_recvfrom_timeout(f->sock, b, sizeof(b), &from, 50);
		dw_takion_ctrl c;
		if (n <= 0 || dw_takion_parse_ctrl(b, (size_t)n, &c) != DW_OK)
			continue;
		if (c.chunk_type == DW_TAKION_CHUNK_INIT && c.body_len == 16) {
			/* INIT_ACK: tag della console, a_rwnd, stream 100/100, TSN, cookie a zero */
			uint8_t a[65];
			memset(a, 0, sizeof(a));
			tag_cli = dw_rd32(c.body);
			a[0] = DW_TAKION_PKT_CONTROL;
			dw_wr32(a + 1, tag_cli);
			a[13] = DW_TAKION_CHUNK_INIT_ACK;
			dw_wr16(a + 15, 48 + 4);
			dw_wr32(a + 17, 0x1234abcdu);
			dw_wr32(a + 21, DW_TAKION_A_RWND);
			dw_wr16(a + 25, 100);
			dw_wr16(a + 27, 100);
			dw_wr32(a + 29, 0x1234abcdu);
			dw_sock_sendto(f->sock, a, sizeof(a), &from);
		} else if (c.chunk_type == DW_TAKION_CHUNK_COOKIE) {
			uint8_t a[17];
			memset(a, 0, sizeof(a));
			a[0] = DW_TAKION_PKT_CONTROL;
			dw_wr32(a + 1, tag_cli);
			a[13] = DW_TAKION_CHUNK_COOKIE_ACK;
			dw_wr16(a + 15, 4);
			dw_sock_sendto(f->sock, a, sizeof(a), &from);
		} else if (c.chunk_type == DW_TAKION_CHUNK_DATA && c.body_len >= 8) {
			uint32_t tsn = dw_rd32(c.body);
			if (have_tsn && tsn != next_tsn)
				continue; /* ripetizione (nessun DATA_ACK da qui) */
			have_tsn = true;
			next_tsn = tsn + 1;
			size_t skip = f->pieces == 0 ? 9 : 8; /* il primo pezzo ha il byte di tipo */
			if (c.body_len < skip || f->big_len + (c.body_len - skip) > sizeof(f->big)) {
				f->bad = true;
				break;
			}
			memcpy(f->big + f->big_len, c.body + skip, c.body_len - skip);
			f->big_len += c.body_len - skip;
			f->pieces++;
			if (n > f->max_len)
				f->max_len = n;
			if (c.chunk_flags & 1) /* ultimo pezzo */
				break;
		}
	}
	dw_flag_set(&f->done, 1);
}

static bool mtu_console_done(void *user)
{
	return dw_flag_get(&((mtu_console *)user)->done) != 0;
}

/* L'MTU della configurazione arriva davvero alla PS5 nel percorso fuori casa
 * (dw_stream_start_on, quello di psn_connect; in casa dw_stream_start passa dalla stessa
 * stream_start): pezzi del BIG grandi al massimo mtu - 50 e quanti ne dice il piano di
 * frammentazione, e "mtu" giusto nella launch spec decifrata come farebbe la PS5. Dopo il
 * BIG lo stream si annulla (la console finta non manda il BANG). */
TEST(test_stream_mtu_on_wire)
{
	CHECK(dw_net_init() == DW_OK);
	static const int mtus[] = {DW_STREAM_MTU_HOME, DW_STREAM_MTU_TEST_MIN};
	for (size_t i = 0; i < sizeof(mtus) / sizeof(mtus[0]); i++) {
		const int mtu = mtus[i];
		struct sockaddr_in ca, pa, xa;
		dw_socket cli = udp_local(&ca), con = udp_local(&pa), ctrl = udp_local(&xa);
		CHECK(dw_sock_valid(cli) && dw_sock_valid(con) && dw_sock_valid(ctrl));
		if (!dw_sock_valid(cli) || !dw_sock_valid(con) || !dw_sock_valid(ctrl))
			return;
		/* sessione finta: ID di 73 caratteri (BIG di 1404 B come quello reale), chiavi da un
		 * nonce e una RP-Key di prova, canale ctrl su un socket che non riceve niente */
		static dw_session s;
		memset(&s, 0, sizeof(s));
		s.sock = ctrl;
		s.have_session_id = true;
		memset(s.session_id, 'A', 73);
		s.session_id[73] = '\0';
		static const uint8_t nonce[16] = {1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16};
		static const uint8_t morning[16] = {16, 15, 14, 13, 12, 11, 10, 9, 8, 7, 6, 5, 4, 3, 2, 1};
		CHECK(dw_rpcrypt_init_session(&s.crypt, DW_TARGET_PS5_1, nonce, morning) == DW_OK);
		dw_stream_config cfg;
		dw_stream_config_default(&cfg);
		cfg.mtu = mtu;
		static mtu_console f;
		memset(&f, 0, sizeof(f));
		f.sock = con;
		dw_thread *t = dw_thread_start("mtu_console", mtu_console_run, &f, 0);
		CHECK(t != NULL);
		if (!t)
			return;
		static dw_stream st;
		dw_err e = dw_stream_start_on(&st, &s, &cfg, NULL, NULL, 3000, cli, &pa, mtu_console_done, &f);
		dw_thread_join(t);
		CHECK(e == DW_ERR_CANCELLED); /* BIG mandato, niente BANG */
		CHECK(!f.bad && f.big_len == 1404);
		size_t sz[8];
		int k = dw_takion_fragment_plan(f.big_len, mtu, sz, 8);
		CHECK(k >= 2 && f.pieces == k && f.max_len == mtu - 50);
		/* BIG: TakionMessage {1: tipo 0 (BIG), 2: BigPayload {3: launch spec in base64}} */
		dw_pb_reader r;
		dw_pb_field fl;
		const uint8_t *inner = NULL, *b64 = NULL;
		size_t il = 0, bl = 0;
		dw_pbr_init(&r, f.big, f.big_len);
		while (dw_pbr_next(&r, &fl) == 1)
			if (fl.field == 2 && fl.wire == DW_PB_LEN) {
				inner = fl.data;
				il = fl.len;
			}
		if (inner) {
			dw_pbr_init(&r, inner, il);
			while (dw_pbr_next(&r, &fl) == 1)
				if (fl.field == 3 && fl.wire == DW_PB_LEN) {
					b64 = fl.data;
					bl = fl.len;
				}
		}
		CHECK(b64 != NULL);
		/* JSON + NUL in XOR col keystream RPCrypt a contatore 0 (dw_stream_launch_spec_encode) */
		static uint8_t raw[2048], ks[2048];
		int rl = b64 ? dw_base64_decode((const char *)b64, bl, raw, sizeof(raw)) : -1;
		CHECK(rl > 0);
		if (rl > 0) {
			memset(ks, 0, (size_t)rl);
			CHECK(dw_rpcrypt_encrypt(&s.crypt, 0, ks, ks, (size_t)rl) == DW_OK);
			for (int j = 0; j < rl; j++)
				raw[j] ^= ks[j];
			char want[24];
			snprintf(want, sizeof(want), "\"mtu\":%d,", mtu);
			CHECK(raw[rl - 1] == 0 && strstr((const char *)raw, want) != NULL);
		}
		dw_sock_close(cli);
		dw_sock_close(con);
		dw_sock_close(ctrl);
	}
}

/* Qualcuno manda richieste da 88 byte ogni 50 ms senza mai smettere (controllo 1.0, A4): idle si chiama lo stesso
 * almeno ogni ~100 ms, e l'annullamento chiesto a 3 s ferma il collegamento. Prima idle si chiamava solo nel silenzio
 * e tutto restava fermo finché l'altro smetteva (qui 12 s). */
typedef struct {
	fake_console *f;
	uint16_t porta; /* del client */
	volatile int basta;
} inondazione;

static void inonda(void *arg)
{
	inondazione *in = (inondazione *)arg;
	struct sockaddr_in a;
	dw_addr_ipv4("127.0.0.1", in->porta, &a);
	uint8_t q[88];
	const uint8_t rid[5] = {1, 2, 3, 4, 5};
	dw_psn_punch_build_request(&in->f->ids, rid, q);
	uint64_t t0 = dw_time_ms();
	while (!in->basta && dw_time_ms() - t0 < 12000) {
		dw_sock_sendto(in->f->sock, q, sizeof(q), &a);
		dw_sleep_ms(50);
	}
}

static uint64_t g_inonda_t0;
static int g_inonda_idle;
static bool fc_idle_annulla(void *user)
{
	g_inonda_idle++;
	fc_idle(user);
	return dw_time_ms() - g_inonda_t0 > 3000;
}

TEST(test_psn_punch_inondata)
{
	CHECK(dw_net_init() == DW_OK);
	static fake_console f;
	memset(&f, 0, sizeof(f));
	f.sock = udp_local(&f.addr);
	CHECK(dw_sock_valid(f.sock));
	if (!dw_sock_valid(f.sock))
		return;
	f.ids.sid_local = 4660;
	for (int i = 0; i < 20; i++)
		f.ids.hashed_local[i] = (uint8_t)(0xA0 + i);
	memcpy(f.own_rid, "\x09\x08\x07\x06\x05", 5);
	snprintf(f.console_offer, sizeof(f.console_offer),
	         "{\"action\":\"OFFER\",\"reqId\":1,\"error\":0,\"connRequest\":{\"sid\":4660,\"peerSid\":0,"
	         "\"skey\":\"AAAAAAAAAAAAAAAAAAAAAA==\",\"natType\":2,\"candidate\":["
	         "{\"type\":\"LOCAL\",\"addr\":\"127.0.0.1\",\"mappedAddr\":\"0.0.0.0\",\"port\":%u,\"mappedPort\":0}],"
	         "\"defaultRouteMacAddr\":\"aa:bb:cc:dd:ee:ff\",\"localPeerAddr\":,"
	         "\"localHashedId\":\"oKGio6SlpqeoqaqrrK2ur7CxsrM=\"}}",
	         (unsigned)ntohs(f.addr.sin_port));
	fc_push(&f, f.console_offer);
	static dw_psn_punch p;
	CHECK(dw_psn_punch_init(&p, 1234567) == DW_OK);
	struct sockaddr_in route;
	dw_addr_ipv4("127.0.0.1", 9, &route);
	CHECK(dw_psn_punch_open(&p, &route, NULL, 0, 100) == DW_OK);
	f.our_port = p.local_port;
	static inondazione in;
	in.f = &f;
	in.porta = p.local_port;
	in.basta = 0;
	dw_thread *th = dw_thread_start("inonda", inonda, &in, 64 * 1024);
	CHECK(th != NULL);
	dw_psn_signal sig = {&f, fc_send, fc_next, fc_idle_annulla};
	g_inonda_t0 = dw_time_ms();
	g_inonda_idle = 0;
	dw_err e = dw_psn_punch_run(&p, &sig);
	uint32_t ms = (uint32_t)(dw_time_ms() - g_inonda_t0);
	in.basta = 1;
	if (th)
		dw_thread_join(th);
	CHECK(e == DW_ERR_CANCELLED);
	CHECK(ms < 4500);
	CHECK(g_inonda_idle >= 20); /* circa uno ogni 100 ms per 3 s */
	CHECK(p.post_requests > 0); /* la console era scelta e si rispondeva */
	dw_psn_punch_close(&p);
	dw_sock_close(f.sock);
}
