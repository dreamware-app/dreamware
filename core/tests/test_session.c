/* SPDX-License-Identifier: AGPL-3.0-or-later */
#include "dw/ctrl.h"
#include "dw/http.h"
#include "dw/session.h"
#include "dwtest.h"

#include <stdio.h>

static const uint8_t NONCE[16] = {0x13, 0x37, 0x42, 0x07, 0x99, 0xab, 0xcd, 0xef,
                                  0x10, 0x20, 0x30, 0x40, 0x50, 0x60, 0x70, 0x80};
static const uint8_t MORNING[16] = {0xa1, 0xb2, 0xc3, 0xd4, 0xe5, 0xf6, 0x07, 0x18,
                                    0x29, 0x3a, 0x4b, 0x5c, 0x6d, 0x7e, 0x8f, 0x90};
static const uint8_t REGIST_KEY[16] = {'1', '2', '3', '4', 'a', 'b', 'c', 'd', 0, 0, 0, 0, 0, 0, 0, 0};
static const char SID74[] = "1728028815ABCDEFGHIJKLMNOPQRSTUVWXYZ234567ABCDEFGHIJKLMNOPQRSTUVWXYZ234567";

static void session_ctx(dw_rpcrypt *c)
{
	CHECK(dw_rpcrypt_init_session(c, DW_TARGET_PS5_1, NONCE, MORNING) == DW_OK);
}

/* base64 -> decifra al contatore n; ritorna i byte decodificati o -1 */
static int dec_b64(const dw_rpcrypt *c, uint64_t n, const char *b64, uint8_t *out, size_t cap)
{
	uint8_t tmp[64];
	int l = dw_base64_decode(b64, strlen(b64), tmp, sizeof(tmp));
	if (l < 0 || (size_t)l > cap || dw_rpcrypt_decrypt(c, n, tmp, out, (size_t)l) != DW_OK)
		return -1;
	return l;
}

TEST(test_session_init)
{
	char buf[512];
	int n = dw_session_build_init(buf, sizeof(buf), "192.168.1.50", "3132333435363738");
	static const char exp[] = "GET /sie/ps5/rp/sess/init HTTP/1.1\r\n"
	                          "Host: 192.168.1.50:9295\r\n"
	                          "User-Agent: remoteplay Windows\r\n"
	                          "Connection: close\r\n"
	                          "Content-Length: 0\r\n"
	                          "RP-Registkey: 3132333435363738\r\n"
	                          "Rp-Version: 1.0\r\n"
	                          "\r\n";
	CHECK(n == (int)sizeof(exp) - 1);
	CHECK(n == 170 + 12); /* lunghezza attesa dalla specifica: 170 + strlen(IP) */
	CHECK_STR(buf, exp);
	CHECK(dw_session_build_init(buf, sizeof(buf), "not-an-ip", "3132") == -1);
	CHECK(dw_session_build_init(buf, sizeof(buf), "192.168.1.50", "") == -1);
	CHECK(dw_session_build_init(buf, sizeof(buf), "192.168.1.50", "31\r\nX: y") == -1); /* niente iniezioni */
	CHECK(dw_session_build_init(buf, 100, "192.168.1.50", "3132333435363738") == -1);

	/* risposta reale di una PS5 (forma dal log pubblico chiaki-ng #426) */
	static const char ok[] = "HTTP/1.1 200 OK\r\nConnection: close\r\nPragma: no-cache\r\n"
	                         "Content-Length: 0\r\nRP-Nonce: AAECAwQFBgcICQoLDA0ODw==\r\n"
	                         "RP-Version: 1.0\r\nRP-SupportCmd: 100100\r\n\r\n";
	dw_http_response r;
	CHECK(dw_http_parse_response(ok, sizeof(ok) - 1, &r) == DW_OK);
	uint8_t nonce[16];
	uint32_t reason = 1;
	CHECK(dw_session_parse_init(&r, nonce, &reason) == DW_OK && reason == 0);
	CHECK(nonce[0] == 0x00 && nonce[15] == 0x0f);

	static const char busy[] = "HTTP/1.1 403 Forbidden\r\nRP-Application-Reason: 80108b10\r\n\r\n";
	CHECK(dw_http_parse_response(busy, sizeof(busy) - 1, &r) == DW_OK);
	CHECK(dw_session_parse_init(&r, nonce, &reason) == DW_ERR_REFUSED && reason == DW_RP_REASON_IN_USE);

	static const char short_nonce[] = "HTTP/1.1 200 OK\r\nRP-Nonce: AAECAwQFBgcICQoLDA0O\r\n\r\n"; /* 15 byte */
	CHECK(dw_http_parse_response(short_nonce, sizeof(short_nonce) - 1, &r) == DW_OK);
	CHECK(dw_session_parse_init(&r, nonce, &reason) == DW_ERR_PARSE);
	static const char no_nonce[] = "HTTP/1.1 200 OK\r\nContent-Length: 0\r\n\r\n";
	CHECK(dw_http_parse_response(no_nonce, sizeof(no_nonce) - 1, &r) == DW_OK);
	CHECK(dw_session_parse_init(&r, nonce, &reason) == DW_ERR_PARSE);
}

TEST(test_session_ctrl_request)
{
	dw_rpcrypt c;
	session_ctx(&c);
	static const uint8_t rnd[16] = {0xa0, 0xa1, 0xa2, 0xa3, 0xa4, 0xa5, 0xa6, 0xa7,
	                                0xa8, 0xa9, 0xaa, 0xab, 0xac, 0xad, 0xae, 0xaf};
	uint8_t did[DW_SESSION_DID_SIZE];
	dw_session_make_did(rnd, did);
	static const uint8_t did_exp[32] = {0x00, 0x18, 0x00, 0x00, 0x00, 0x07, 0x00, 0x40, 0x00, 0x80,
	                                    0xa0, 0xa1, 0xa2, 0xa3, 0xa4, 0xa5, 0xa6, 0xa7, 0xa8, 0xa9,
	                                    0xaa, 0xab, 0xac, 0xad, 0xae, 0xaf, 0, 0, 0, 0, 0, 0};
	CHECK(memcmp(did, did_exp, 32) == 0);

	char buf[1024];
	uint64_t local = 0;
	int n = dw_session_build_ctrl(buf, sizeof(buf), "192.168.1.50", &c, REGIST_KEY, did,
	                              DW_SESSION_STREAMING_H264, &local);
	CHECK(n == 389 + 12); /* lunghezza attesa dalla specifica, con RP-PadProcNo */
	CHECK(local == 5);
	static const char line0[] = "GET /sie/ps5/rp/sess/ctrl HTTP/1.1\r\n";
	CHECK(n > 0 && strncmp(buf, line0, sizeof(line0) - 1) == 0);
	CHECK(n > 4 && memcmp(buf + n - 4, "\r\n\r\n", 4) == 0);

	dw_http_header h[DW_HTTP_MAX_HEADERS];
	int nh = dw_http_parse_header_lines(buf + sizeof(line0) - 1, (size_t)n - (sizeof(line0) - 1), h,
	                                    DW_HTTP_MAX_HEADERS);
	static const char *const order[] = {"Host", "User-Agent", "Connection", "Content-Length", "RP-Auth",
	                                    "RP-Version", "RP-Did", "RP-ControllerType", "RP-ClientType",
	                                    "RP-OSType", "RP-ConPath", "RP-PadProcNo", "RP-StartBitrate",
	                                    "RP-StreamingType"};
	CHECK(nh == 14);
	bool order_ok = nh == 14;
	for (int i = 0; i < 14 && order_ok; i++)
		order_ok = strcmp(h[i].key, order[i]) == 0;
	CHECK(order_ok);
	if (nh != 14)
		return;
	CHECK_STR(h[0].value, "192.168.1.50:9295");
	CHECK_STR(h[1].value, "remoteplay Windows");
	CHECK_STR(h[2].value, "keep-alive");
	CHECK_STR(h[3].value, "0");
	CHECK_STR(h[5].value, "1.0");
	CHECK_STR(h[7].value, "3");
	CHECK_STR(h[8].value, "11");
	CHECK_STR(h[10].value, "1");
	CHECK_STR(h[11].value, "3");
	CHECK(strlen(h[4].value) == 24 && strlen(h[6].value) == 44 && strlen(h[9].value) == 16);
	CHECK(strlen(h[12].value) == 8 && strlen(h[13].value) == 8);

	/* ogni valore cifrato si decifra al contatore previsto (0..4) */
	uint8_t out[64];
	CHECK(dec_b64(&c, 0, h[4].value, out, sizeof(out)) == 16 && memcmp(out, REGIST_KEY, 16) == 0);
	CHECK(dec_b64(&c, 1, h[6].value, out, sizeof(out)) == 32 && memcmp(out, did, 32) == 0);
	CHECK(dec_b64(&c, 2, h[9].value, out, sizeof(out)) == 10 && memcmp(out, "Win10.0.0\0", 10) == 0);
	CHECK(dec_b64(&c, 3, h[12].value, out, sizeof(out)) == 4 && memcmp(out, "\0\0\0\0", 4) == 0);
	CHECK(dec_b64(&c, 4, h[13].value, out, sizeof(out)) == 4 && memcmp(out, "\x01\0\0\0", 4) == 0);

	local = 0;
	CHECK(dw_session_build_ctrl(buf, 300, "192.168.1.50", &c, REGIST_KEY, did, 1, &local) == -1);
	CHECK(local == 0); /* contatore intatto se la richiesta non sta nel buffer */
	CHECK(dw_session_build_ctrl(buf, sizeof(buf), "x", &c, REGIST_KEY, did, 1, &local) == -1);
}

TEST(test_session_ctrl_response)
{
	dw_rpcrypt c;
	session_ctx(&c);
	/* RP-Server-Type come lo manda una PS5: 02 + 15 zeri, cifrato al contatore remoto 0 */
	uint8_t st_plain[16] = {2}, st_enc[16];
	CHECK(dw_rpcrypt_encrypt(&c, 0, st_plain, st_enc, 16) == DW_OK);
	char st_b64[32];
	CHECK(dw_base64_encode(st_enc, 16, st_b64, sizeof(st_b64)) == 24);
	char resp[512];
	snprintf(resp, sizeof(resp),
	         "HTTP/1.1 200 OK\r\nConnection: keep-alive\r\nPragma: no-cache\r\nContent-Length: 0\r\n"
	         "RP-Prohibit: 0\r\nRP-Device: 0\r\nRP-Server-Type: %s\r\nRP-Server-IPv4: 192.168.1.50\r\n\r\n",
	         st_b64);
	dw_http_response r;
	CHECK(dw_http_parse_response(resp, strlen(resp), &r) == DW_OK);
	uint64_t remote = 0;
	int stype = 0;
	bool prohibit = true;
	CHECK(dw_session_parse_ctrl(&r, &c, &remote, &stype, &prohibit) == DW_OK);
	CHECK(remote == 1 && stype == 2 && !prohibit);

	/* Verifica fatta sul log reale #426: RP-Auth (locale 0) e RP-Server-Type
	 * (remoto 0) usano lo stesso keystream, quindi lo XOR dei cifrati è lo XOR
	 * dei testi in chiaro. */
	uint8_t auth_enc[16];
	CHECK(dw_rpcrypt_encrypt(&c, 0, REGIST_KEY, auth_enc, 16) == DW_OK);
	bool xor_ok = true;
	for (int i = 0; i < 16; i++)
		xor_ok = xor_ok && (uint8_t)(auth_enc[i] ^ st_enc[i]) == (uint8_t)(REGIST_KEY[i] ^ st_plain[i]);
	CHECK(xor_ok);

	/* senza RP-Server-Type: tollerato, contatore fermo */
	static const char none[] = "HTTP/1.1 200 OK\r\nRP-Prohibit: 1\r\n\r\n";
	CHECK(dw_http_parse_response(none, sizeof(none) - 1, &r) == DW_OK);
	remote = 0;
	CHECK(dw_session_parse_ctrl(&r, &c, &remote, &stype, &prohibit) == DW_OK);
	CHECK(remote == 0 && stype == -1 && prohibit);
	/* troppo corto (8 byte): ignorato */
	static const char shorty[] = "HTTP/1.1 200 OK\r\nRP-Server-Type: AAECAwQFBgc=\r\n\r\n";
	CHECK(dw_http_parse_response(shorty, sizeof(shorty) - 1, &r) == DW_OK);
	CHECK(dw_session_parse_ctrl(&r, &c, &remote, &stype, &prohibit) == DW_OK && remote == 0);
	/* troppo lungo (24 byte) o base64 non valido: errore */
	static const char longy[] = "HTTP/1.1 200 OK\r\nRP-Server-Type: AAECAwQFBgcICQoLDA0ODxAREhMUFRYX\r\n\r\n";
	CHECK(dw_http_parse_response(longy, sizeof(longy) - 1, &r) == DW_OK);
	CHECK(dw_session_parse_ctrl(&r, &c, &remote, &stype, &prohibit) == DW_ERR_PARSE);
	static const char bad[] = "HTTP/1.1 200 OK\r\nRP-Server-Type: !!!!\r\n\r\n";
	CHECK(dw_http_parse_response(bad, sizeof(bad) - 1, &r) == DW_OK);
	CHECK(dw_session_parse_ctrl(&r, &c, &remote, &stype, &prohibit) == DW_ERR_PARSE);
	static const char refused[] = "HTTP/1.1 403 Forbidden\r\n\r\n";
	CHECK(dw_http_parse_response(refused, sizeof(refused) - 1, &r) == DW_OK);
	CHECK(dw_session_parse_ctrl(&r, &c, &remote, &stype, &prohibit) == DW_ERR_REFUSED);
}

TEST(test_ctrl_frames)
{
	dw_rpcrypt c;
	session_ctx(&c);
	/* lato console: il suo contatore 0 è servito per RP-Server-Type */
	dw_ctrl ps5;
	dw_ctrl_init(&ps5, &c, 1, 5);
	uint8_t stream[512];
	size_t sl = 0;
	static const uint8_t login_ok[1] = {0};
	size_t l = dw_ctrl_build(&ps5, DW_CTRL_LOGIN, login_ok, 1, stream + sl, sizeof(stream) - sl);
	CHECK(l == 9 && memcmp(stream, "\x00\x00\x00\x01\x00\x05\x00\x00", 8) == 0);
	sl += l;
	size_t hb_at = sl;
	l = dw_ctrl_build(&ps5, DW_CTRL_HEARTBEAT_REQ, NULL, 0, stream + sl, sizeof(stream) - sl);
	CHECK(l == 8 && memcmp(stream + hb_at, "\x00\x00\x00\x00\x00\xfe\x00\x00", 8) == 0);
	CHECK(ps5.local == 2); /* i frame vuoti non consumano contatori */
	sl += l;
	uint8_t sid[75];
	sid[0] = 0x4a;
	memcpy(sid + 1, SID74, 74);
	sl += dw_ctrl_build(&ps5, DW_CTRL_SESSION_ID, sid, sizeof(sid), stream + sl, sizeof(stream) - sl);
	static const uint8_t displayb[2] = {0x01, 0xff};
	sl += dw_ctrl_build(&ps5, DW_CTRL_DISPLAYB, displayb, 2, stream + sl, sizeof(stream) - sl);
	static const uint8_t t41[8] = {0, 0, 0, 0, 2, 1, 0, 0}; /* tipo non gestito: va decifrato lo stesso */
	sl += dw_ctrl_build(&ps5, 0x0041, t41, 8, stream + sl, sizeof(stream) - sl);
	CHECK(ps5.local == 5);

	/* lato nostro: remoto parte da 1, i byte arrivano spezzati */
	dw_ctrl me;
	dw_ctrl_init(&me, &c, 5, 1);
	uint8_t out[DW_CTRL_MAX_PAYLOAD];
	uint16_t type = 0;
	size_t len = 0;
	CHECK(dw_ctrl_feed(&me, stream, 3) == DW_OK);
	CHECK(dw_ctrl_next(&me, &type, out, sizeof(out), &len) == 0);
	CHECK(dw_ctrl_feed(&me, stream + 3, sl - 3 - 2) == DW_OK);
	CHECK(dw_ctrl_next(&me, &type, out, sizeof(out), &len) == 1);
	CHECK(type == DW_CTRL_LOGIN && len == 1 && out[0] == 0);
	CHECK(dw_ctrl_next(&me, &type, out, sizeof(out), &len) == 1);
	CHECK(type == DW_CTRL_HEARTBEAT_REQ && len == 0);
	CHECK(dw_ctrl_next(&me, &type, out, sizeof(out), &len) == 1);
	CHECK(type == DW_CTRL_SESSION_ID && len == 75);
	char id[96];
	CHECK(dw_ctrl_parse_session_id(out, len, id, sizeof(id)) == DW_OK);
	CHECK_STR(id, SID74);
	CHECK(dw_ctrl_next(&me, &type, out, sizeof(out), &len) == 1);
	CHECK(type == DW_CTRL_DISPLAYB && len == 2 && out[0] == 0x01 && out[1] == 0xff);
	CHECK(dw_ctrl_next(&me, &type, out, sizeof(out), &len) == 0); /* 0x41 incompleto */
	CHECK(dw_ctrl_feed(&me, stream + sl - 2, 2) == DW_OK);
	CHECK(dw_ctrl_next(&me, &type, out, sizeof(out), &len) == 1);
	CHECK(type == 0x0041 && len == 8 && memcmp(out, t41, 8) == 0);
	CHECK(me.remote == 5 && me.rx_len == 0);

	/* nostre risposte: heartbeat vuoto (nessun contatore), poi MIC_TOGGLE al locale 5 */
	uint8_t frame[64];
	CHECK(dw_ctrl_build(&me, DW_CTRL_HEARTBEAT_REP, NULL, 0, frame, sizeof(frame)) == 8);
	CHECK(memcmp(frame, "\x00\x00\x00\x00\x01\xfe\x00\x00", 8) == 0 && me.local == 5);
	static const uint8_t mic[4] = {0x00, 0x01, 0x01, 0x59};
	l = dw_ctrl_build(&me, DW_CTRL_MIC_TOGGLE, mic, 4, frame, sizeof(frame));
	CHECK(l == 12 && me.local == 6 && memcmp(frame, "\x00\x00\x00\x04\x00\x36\x00\x00", 8) == 0);
	CHECK(dw_ctrl_feed(&ps5, frame, l) == DW_OK);
	CHECK(dw_ctrl_next(&ps5, &type, out, sizeof(out), &len) == 1);
	CHECK(type == DW_CTRL_MIC_TOGGLE && len == 4 && memcmp(out, mic, 4) == 0 && ps5.remote == 6);

	/* frame che dichiara una lunghezza oltre il buffer: errore */
	dw_ctrl_init(&me, &c, 5, 1);
	static const uint8_t huge[8] = {0x00, 0x01, 0x00, 0x00, 0x00, 0x33, 0x00, 0x00};
	CHECK(dw_ctrl_feed(&me, huge, 8) == DW_OK);
	CHECK(dw_ctrl_next(&me, &type, out, sizeof(out), &len) < 0);
	static uint8_t big[DW_CTRL_RX_SIZE + 1];
	CHECK(dw_ctrl_feed(&me, big, sizeof(big)) == DW_ERR_BUFFER);
	CHECK(dw_ctrl_build(&me, 1, big, DW_CTRL_MAX_PAYLOAD + 1, frame, sizeof(frame)) == 0);
	CHECK(dw_ctrl_build(&me, 1, mic, 4, frame, 10) == 0);
}

TEST(test_session_id)
{
	uint8_t p[100];
	char id[96];
	p[0] = 0x4a;
	memcpy(p + 1, SID74, 74);
	CHECK(dw_ctrl_parse_session_id(p, 75, id, sizeof(id)) == DW_OK && strlen(id) == 74);
	CHECK(dw_ctrl_parse_session_id(p, 75, id, 74) == DW_ERR_PARSE); /* manca posto per il NUL */
	/* l'ID anomalo visto su alcune PS5 */
	static const uint8_t invalid[17] = {0x10, 'I', 'n', 'v', 'a', 'l', 'i', 'd', 'S',
	                                    'e', 's', 's', 'i', 'o', 'n', 'I', 'd'};
	CHECK(dw_ctrl_parse_session_id(invalid, sizeof(invalid), id, sizeof(id)) == DW_ERR_PARSE);
	memset(p + 1, 'A', 78);
	CHECK(dw_ctrl_parse_session_id(p, 1 + 78, id, sizeof(id)) == DW_OK);
	CHECK(dw_ctrl_parse_session_id(p, 1 + 79, id, sizeof(id)) == DW_ERR_PARSE);
	CHECK(dw_ctrl_parse_session_id(p, 1 + 24, id, sizeof(id)) == DW_OK);
	CHECK(dw_ctrl_parse_session_id(p, 1 + 23, id, sizeof(id)) == DW_ERR_PARSE);
	p[5] = '+';
	CHECK(dw_ctrl_parse_session_id(p, 1 + 30, id, sizeof(id)) == DW_ERR_PARSE);
	CHECK(dw_ctrl_parse_session_id(p, 1, id, sizeof(id)) == DW_ERR_PARSE);

	char fb[96];
	CHECK(dw_ctrl_fallback_session_id(fb, sizeof(fb)) == DW_OK);
	CHECK(strlen(fb) >= 64 + 1 && fb[0] >= '0' && fb[0] <= '9');
	CHECK(dw_ctrl_fallback_session_id(fb, 20) == DW_ERR_BUFFER);
}

TEST(test_session_edge_cases)
{
	dw_rpcrypt c;
	session_ctx(&c);
	dw_http_response r;
	uint8_t nonce[16];
	uint32_t reason = 0;
	/* nome dell'header in minuscolo: accettato */
	static const char lower[] = "HTTP/1.1 200 OK\r\nrp-nonce: AAECAwQFBgcICQoLDA0ODw==\r\n\r\n";
	CHECK(dw_http_parse_response(lower, sizeof(lower) - 1, &r) == DW_OK);
	CHECK(dw_session_parse_init(&r, nonce, &reason) == DW_OK && nonce[1] == 1);
	/* rifiuto senza motivo: REFUSED con reason 0 */
	static const char bare[] = "HTTP/1.1 403 Forbidden\r\n\r\n";
	CHECK(dw_http_parse_response(bare, sizeof(bare) - 1, &r) == DW_OK);
	CHECK(dw_session_parse_init(&r, nonce, &reason) == DW_ERR_REFUSED && reason == 0);

	/* contatori che partono da un valore diverso da 0 e streaming type HEVC (LE) */
	uint8_t did[DW_SESSION_DID_SIZE] = {0};
	char buf[1024];
	uint64_t local = 7;
	CHECK(dw_session_build_ctrl(buf, sizeof(buf), "10.0.0.1", &c, REGIST_KEY, did, 2, &local) > 0);
	CHECK(local == 12);
	const char *st = strstr(buf, "RP-StreamingType: ");
	const char *au = strstr(buf, "RP-Auth: ");
	uint8_t out[64];
	char v[64];
	CHECK(st && au);
	if (st && au) {
		sscanf(st + 18, "%63[^\r]", v);
		CHECK(dec_b64(&c, 11, v, out, sizeof(out)) == 4 && memcmp(out, "\x02\0\0\0", 4) == 0);
		sscanf(au + 9, "%63[^\r]", v);
		CHECK(dec_b64(&c, 7, v, out, sizeof(out)) == 16 && memcmp(out, REGIST_KEY, 16) == 0);
	}

	/* frame della dimensione massima: occupa esattamente il buffer */
	static uint8_t payload[DW_CTRL_MAX_PAYLOAD], frame[DW_CTRL_RX_SIZE], got[DW_CTRL_MAX_PAYLOAD];
	for (size_t i = 0; i < sizeof(payload); i++)
		payload[i] = (uint8_t)(i * 7);
	dw_ctrl tx, rx;
	dw_ctrl_init(&tx, &c, 1, 0);
	dw_ctrl_init(&rx, &c, 0, 1);
	CHECK(dw_ctrl_build(&tx, 0x0041, payload, sizeof(payload), frame, sizeof(frame)) == DW_CTRL_RX_SIZE);
	CHECK(dw_ctrl_feed(&rx, frame, sizeof(frame)) == DW_OK);
	uint16_t type = 0;
	size_t len = 0;
	CHECK(dw_ctrl_next(&rx, &type, got, sizeof(got), &len) == 1);
	CHECK(len == DW_CTRL_MAX_PAYLOAD && memcmp(got, payload, len) == 0 && rx.rx_len == 0);
	/* buffer del chiamante troppo piccolo: errore, frame e contatore intatti */
	CHECK(dw_ctrl_build(&tx, 0x0041, payload, 100, frame, sizeof(frame)) == 108);
	CHECK(dw_ctrl_feed(&rx, frame, 108) == DW_OK);
	CHECK(dw_ctrl_next(&rx, &type, got, 50, &len) < 0);
	CHECK(rx.remote == 2 && rx.rx_len == 108);
}

/* Console simulata su loopback: verifica pump, gestori dei messaggi, risposta agli
 * heartbeat sul filo, frame grandi, ID di ripiego e chiusura da parte della console. */
/* MIC_CONNECT e MIC_TOGGLE sul canale ctrl vero (TCP in loopback): tipo, payload,
 * cifratura al contatore locale come gli altri messaggi. */
TEST(test_session_mic_ctrl)
{
	CHECK(dw_net_init() == DW_OK);
	dw_socket lis = dw_tcp_listen(0, 1);
	CHECK(dw_sock_valid(lis));
	if (!dw_sock_valid(lis))
		return;
	dw_socket cli = dw_tcp_connect("127.0.0.1", dw_sock_local_port(lis), 2000);
	dw_socket srv = dw_sock_valid(cli) ? dw_tcp_accept(lis, NULL) : DW_INVALID_SOCKET;
	CHECK(dw_sock_valid(cli) && dw_sock_valid(srv));
	if (dw_sock_valid(srv)) {
		dw_rpcrypt c;
		session_ctx(&c);
		static dw_session s;
		memset(&s, 0, sizeof(s));
		s.sock = cli;
		s.started_ms = dw_time_ms();
		dw_ctrl_init(&s.ctrl, &c, 5, 1);
		dw_ctrl ps5;
		dw_ctrl_init(&ps5, &c, 1, 5);
		CHECK(dw_session_send_mic_connect(&s) == DW_OK);
		CHECK(dw_session_send_mic_toggle(&s, true, 0) == DW_OK);
		CHECK(dw_session_send_mic_toggle(&s, false, 0) == DW_OK);
		CHECK(dw_session_send_mic_toggle(&s, true, 1) == DW_OK);
		CHECK(s.ctrl.local == 9); /* quattro payload non vuoti: quattro contatori */
		static uint8_t in[256], out[DW_CTRL_MAX_PAYLOAD];
		size_t got = 0;
		while (got < 10 + 3 * 12) { /* MIC_CONNECT 8 + 2 byte, tre MIC_TOGGLE da 8 + 4 */
			int r = dw_sock_recv_timeout(srv, in + got, sizeof(in) - got, 1000);
			if (r <= 0)
				break;
			got += (size_t)r;
		}
		CHECK(got == 10 + 3 * 12 && dw_ctrl_feed(&ps5, in, got) == DW_OK);
		uint16_t type = 0;
		size_t len = 0;
		CHECK(dw_ctrl_next(&ps5, &type, out, sizeof(out), &len) == 1);
		CHECK(type == DW_CTRL_MIC_CONNECT && len == 2 && memcmp(out, "\x00\x00", 2) == 0);
		static const uint8_t want[3][4] = {{0, 1, 0, 0x59}, {0, 1, 1, 0x59}, {0, 1, 1, 0x59}};
		for (int i = 0; i < 3; i++) {
			CHECK(dw_ctrl_next(&ps5, &type, out, sizeof(out), &len) == 1);
			CHECK(type == DW_CTRL_MIC_TOGGLE && len == 4 && memcmp(out, want[i], 4) == 0);
		}
		CHECK(ps5.remote == 9);
		dw_session_close(&s);
		dw_sock_close(srv);
	} else if (dw_sock_valid(cli)) {
		dw_sock_close(cli);
	}
	dw_sock_close(lis);
	dw_net_shutdown();
}

TEST(test_session_pump_loopback)
{
	CHECK(dw_net_init() == DW_OK);
	dw_socket lis = dw_tcp_listen(0, 1);
	CHECK(dw_sock_valid(lis));
	if (!dw_sock_valid(lis))
		return;
	uint16_t port = dw_sock_local_port(lis);
	dw_socket cli = dw_tcp_connect("127.0.0.1", port, 2000);
	dw_socket srv = dw_sock_valid(cli) ? dw_tcp_accept(lis, NULL) : DW_INVALID_SOCKET;
	CHECK(dw_sock_valid(cli) && dw_sock_valid(srv));
	if (!dw_sock_valid(srv)) {
		dw_sock_close(cli);
		dw_sock_close(lis);
		return;
	}
	dw_rpcrypt c;
	session_ctx(&c);
	static dw_session s;
	memset(&s, 0, sizeof(s));
	s.sock = cli;
	s.target = DW_TARGET_PS5_1;
	s.server_type = 2;
	s.started_ms = dw_time_ms();
	dw_ctrl_init(&s.ctrl, &c, 5, 1);
	dw_ctrl ps5;
	dw_ctrl_init(&ps5, &c, 1, 5);

	static uint8_t out[8192];
	size_t ol = 0;
	static const uint8_t login_ok[1] = {0};
	static const uint8_t invalid[17] = {0x10, 'I', 'n', 'v', 'a', 'l', 'i', 'd', 'S',
	                                    'e', 's', 's', 'i', 'o', 'n', 'I', 'd'};
	static const uint8_t displayb[2] = {0x01, 0xff};
	ol += dw_ctrl_build(&ps5, DW_CTRL_LOGIN, login_ok, 1, out + ol, sizeof(out) - ol);
	ol += dw_ctrl_build(&ps5, DW_CTRL_SESSION_ID, invalid, sizeof(invalid), out + ol, sizeof(out) - ol);
	ol += dw_ctrl_build(&ps5, DW_CTRL_DISPLAYB, displayb, 2, out + ol, sizeof(out) - ol);
	ol += dw_ctrl_build(&ps5, DW_CTRL_HEARTBEAT_REQ, NULL, 0, out + ol, sizeof(out) - ol);
	CHECK(dw_sock_send_all(srv, out, ol) == DW_OK);

	CHECK(dw_session_pump(&s, 2000, true) == DW_OK);
	CHECK(s.login_ok && s.have_session_id && s.session_id_fallback && strlen(s.session_id) > 64);
	CHECK(s.session_id_invalid); /* il testo fisso "InvalidSessionId" è riconosciuto */
	CHECK(dw_session_pump(&s, 300, false) == DW_OK);
	CHECK(s.heartbeats == 1);
	uint8_t rep[64];
	CHECK(dw_sock_recv_timeout(srv, rep, sizeof(rep), 1000) == 8);
	CHECK(memcmp(rep, "\x00\x00\x00\x00\x01\xfe\x00\x00", 8) == 0);

	/* frame da quasi 4 KB tra due heartbeat: non deve chiudere la sessione */
	static uint8_t big[3992];
	memset(big, 0x5a, sizeof(big));
	ol = 0;
	ol += dw_ctrl_build(&ps5, 0x0041, big, 1000, out + ol, sizeof(out) - ol);
	ol += dw_ctrl_build(&ps5, 0x0041, big, sizeof(big), out + ol, sizeof(out) - ol);
	ol += dw_ctrl_build(&ps5, DW_CTRL_HEARTBEAT_REQ, NULL, 0, out + ol, sizeof(out) - ol);
	CHECK(dw_sock_send_all(srv, out, ol) == DW_OK);
	CHECK(dw_session_pump(&s, 500, false) == DW_OK);
	CHECK(s.heartbeats == 2 && s.ctrl.remote == ps5.local);
	CHECK(dw_sock_recv_timeout(srv, rep, sizeof(rep), 1000) == 8);

	/* chiusura ordinata da parte della console */
	dw_sock_close(srv);
	CHECK(dw_session_pump(&s, 1000, false) == DW_ERR_NETWORK);
	CHECK(s.link == DW_SESSION_CLOSED_BY_CONSOLE && !dw_sock_valid(s.sock));
	CHECK(dw_session_send(&s, DW_CTRL_HEARTBEAT_REP, NULL, 0) == DW_ERR_NETWORK);

	/* nessun SESSION_ID entro il timeout: ID di ripiego, come chiaki-ng */
	cli = dw_tcp_connect("127.0.0.1", port, 2000);
	srv = dw_sock_valid(cli) ? dw_tcp_accept(lis, NULL) : DW_INVALID_SOCKET;
	CHECK(dw_sock_valid(srv));
	if (dw_sock_valid(srv)) {
		memset(&s, 0, sizeof(s));
		s.sock = cli;
		s.started_ms = dw_time_ms();
		dw_ctrl_init(&s.ctrl, &c, 5, 1);
		dw_ctrl_init(&ps5, &c, 1, 5);
		ol = dw_ctrl_build(&ps5, DW_CTRL_LOGIN, login_ok, 1, out, sizeof(out));
		CHECK(dw_sock_send_all(srv, out, ol) == DW_OK);
		CHECK(dw_session_pump(&s, 200, true) == DW_OK);
		CHECK(s.login_ok && s.have_session_id && s.session_id_fallback);
		dw_session_close(&s);
		dw_sock_close(srv);
	}

	/* la console chiede il codice di accesso dell'utente: DW_ERR_UNSUPPORTED, con cui il client lo dice a schermo */
	cli = dw_tcp_connect("127.0.0.1", port, 2000);
	srv = dw_sock_valid(cli) ? dw_tcp_accept(lis, NULL) : DW_INVALID_SOCKET;
	CHECK(dw_sock_valid(srv));
	if (dw_sock_valid(srv)) {
		memset(&s, 0, sizeof(s));
		s.sock = cli;
		s.started_ms = dw_time_ms();
		dw_ctrl_init(&s.ctrl, &c, 5, 1);
		dw_ctrl_init(&ps5, &c, 1, 5);
		ol = dw_ctrl_build(&ps5, DW_CTRL_LOGIN_PIN_REQ, NULL, 0, out, sizeof(out));
		CHECK(dw_sock_send_all(srv, out, ol) == DW_OK);
		CHECK(dw_session_wait_id(&s, 2000) == DW_ERR_UNSUPPORTED);
		CHECK(!s.have_session_id && !s.login_ok);
		dw_session_close(&s);
		dw_sock_close(srv);
	}
	dw_sock_close(lis);
	dw_net_shutdown();
}
