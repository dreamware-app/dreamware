/* SPDX-License-Identifier: AGPL-3.0-or-later
 * Test del WebSocket (RFC 6455): esempi dell'RFC e casi limite. */
#include "dw/http.h"
#include "dw/ws.h"
#include "dwtest.h"

#include <stdlib.h>

/* RFC 6455, 1.3 e 4.2.2: chiave di esempio e risposta attesa */
TEST(test_ws_accept)
{
	char acc[DW_WS_ACCEPT_LEN + 1];
	CHECK(dw_ws_accept_for_key("dGhlIHNhbXBsZSBub25jZQ==", acc) == DW_OK);
	CHECK_STR(acc, "s3pPLMBiTxaQ9kYGzzhZRbK+xOo=");
	char key[DW_WS_KEY_LEN + 1], key2[DW_WS_KEY_LEN + 1];
	uint8_t raw[32];
	CHECK(dw_ws_make_key(key) == DW_OK && dw_ws_make_key(key2) == DW_OK);
	CHECK(strlen(key) == DW_WS_KEY_LEN);
	CHECK(dw_base64_decode(key, strlen(key), raw, sizeof(raw)) == 16);
	CHECK(strcmp(key, key2) != 0);
	CHECK(dw_ws_accept_for_key(NULL, acc) == DW_ERR_INVALID);
}

/* RFC 6455, 5.7: "Hello" mascherato con 37 fa 21 3d */
TEST(test_ws_frames_rfc)
{
	static const uint8_t mask[4] = {0x37, 0xfa, 0x21, 0x3d};
	static const uint8_t text_masked[] = {0x81, 0x85, 0x37, 0xfa, 0x21, 0x3d,
	                                      0x7f, 0x9f, 0x4d, 0x51, 0x58};
	static const uint8_t pong_masked[] = {0x8a, 0x85, 0x37, 0xfa, 0x21, 0x3d,
	                                      0x7f, 0x9f, 0x4d, 0x51, 0x58};
	static const uint8_t text_plain[] = {0x81, 0x05, 0x48, 0x65, 0x6c, 0x6c, 0x6f};
	uint8_t out[64];
	int n = dw_ws_build_frame(DW_WS_OP_TEXT, true, mask, "Hello", 5, out, sizeof(out));
	CHECK(n == (int)sizeof(text_masked) && memcmp(out, text_masked, sizeof(text_masked)) == 0);
	n = dw_ws_build_frame(DW_WS_OP_PONG, true, mask, "Hello", 5, out, sizeof(out));
	CHECK(n == (int)sizeof(pong_masked) && memcmp(out, pong_masked, sizeof(pong_masked)) == 0);
	/* frame di controllo frammentato o troppo lungo, opcode sconosciuto, spazio scarso */
	uint8_t big[200] = {0};
	CHECK(dw_ws_build_frame(DW_WS_OP_PING, false, mask, "x", 1, out, sizeof(out)) == -1);
	CHECK(dw_ws_build_frame(DW_WS_OP_PING, true, mask, big, 126, big, sizeof(big)) == -1);
	CHECK(dw_ws_build_frame(0x3, true, mask, "x", 1, out, sizeof(out)) == -1);
	CHECK(dw_ws_build_frame(DW_WS_OP_TEXT, true, mask, "Hello", 5, out, 10) == -1);

	dw_ws_frame f;
	CHECK(dw_ws_parse_frame(text_plain, sizeof(text_plain), true, &f) == DW_OK);
	CHECK(f.fin && f.opcode == DW_WS_OP_TEXT && !f.masked && f.payload_len == 5 && f.header_len == 2);
	/* il server non maschera: un frame mascherato dal server è un errore */
	CHECK(dw_ws_parse_frame(text_masked, sizeof(text_masked), true, &f) == DW_ERR_PARSE);
	CHECK(dw_ws_parse_frame(text_masked, sizeof(text_masked), false, &f) == DW_OK);
	CHECK(f.masked && f.header_len == 6 && memcmp(f.mask, mask, 4) == 0);
	uint8_t pl[5];
	memcpy(pl, text_masked + 6, 5);
	dw_ws_mask(pl, 5, f.mask);
	CHECK(memcmp(pl, "Hello", 5) == 0);
	/* intestazioni incomplete */
	CHECK(dw_ws_parse_frame(text_plain, 1, true, &f) == DW_ERR_BUFFER);
	static const uint8_t len16[] = {0x82, 0x7E, 0x01};
	CHECK(dw_ws_parse_frame(len16, sizeof(len16), true, &f) == DW_ERR_BUFFER);
	CHECK(dw_ws_parse_frame(text_masked, 4, false, &f) == DW_ERR_BUFFER);
	/* violazioni */
	static const uint8_t rsv[] = {0xC1, 0x00};        /* RSV1 */
	static const uint8_t op3[] = {0x83, 0x00};        /* opcode riservato */
	static const uint8_t ping_frag[] = {0x09, 0x00};  /* PING senza FIN */
	static const uint8_t ping_long[] = {0x89, 0x7E, 0x00, 0x7E};
	static const uint8_t len64_hi[] = {0x82, 0x7F, 0x80, 0, 0, 0, 0, 0, 0, 0};
	CHECK(dw_ws_parse_frame(rsv, sizeof(rsv), true, &f) == DW_ERR_PARSE);
	CHECK(dw_ws_parse_frame(op3, sizeof(op3), true, &f) == DW_ERR_PARSE);
	CHECK(dw_ws_parse_frame(ping_frag, sizeof(ping_frag), true, &f) == DW_ERR_PARSE);
	CHECK(dw_ws_parse_frame(ping_long, sizeof(ping_long), true, &f) == DW_ERR_PARSE);
	CHECK(dw_ws_parse_frame(len64_hi, sizeof(len64_hi), true, &f) == DW_ERR_PARSE);
}

/* lunghezze a 16 e 64 bit (RFC 6455, 5.7: 256 byte e 64 KiB) */
TEST(test_ws_frames_long)
{
	static const uint8_t mask[4] = {1, 2, 3, 4};
	const size_t sizes[2] = {256, 65536 + 7};
	for (int k = 0; k < 2; k++) {
		size_t len = sizes[k];
		uint8_t *pl = (uint8_t *)malloc(len);
		uint8_t *fr = (uint8_t *)malloc(len + DW_WS_HEADER_MAX);
		if (!pl || !fr) {
			CHECK(0);
			free(pl);
			free(fr);
			return;
		}
		for (size_t i = 0; i < len; i++)
			pl[i] = (uint8_t)(i * 7);
		int n = dw_ws_build_frame(DW_WS_OP_BINARY, true, mask, pl, len, fr, len + DW_WS_HEADER_MAX);
		size_t hl = len <= 0xFFFF ? 8 : 14;
		CHECK(n == (int)(len + hl));
		CHECK(fr[1] == (len <= 0xFFFF ? 0xFE : 0xFF));
		if (len == 256)
			CHECK(fr[2] == 0x01 && fr[3] == 0x00);
		dw_ws_frame f;
		CHECK(dw_ws_parse_frame(fr, (size_t)n, false, &f) == DW_OK);
		CHECK(f.payload_len == len && f.header_len == hl && f.opcode == DW_WS_OP_BINARY);
		dw_ws_mask(fr + hl, len, f.mask);
		CHECK(memcmp(fr + hl, pl, len) == 0);
		free(pl);
		free(fr);
	}
}

static dw_err feed(dw_ws_rx *rx, const uint8_t *data, size_t len, dw_ws_event *ev)
{
	size_t avail;
	uint8_t *sp = dw_ws_rx_space(rx, &avail);
	if (avail < len)
		return DW_ERR_BUFFER;
	memcpy(sp, data, len);
	dw_ws_rx_commit(rx, len);
	return dw_ws_rx_next(rx, ev);
}

TEST(test_ws_rx)
{
	uint8_t in[256], msg[64];
	dw_ws_rx rx;
	dw_ws_event ev;
	/* RFC 6455, 5.7: "Hel" + "lo" frammentato, con un PING in mezzo, a un byte alla volta */
	static const uint8_t stream[] = {0x01, 0x03, 'H', 'e', 'l',            /* TEXT senza FIN */
	                                 0x89, 0x02, 'p', 'q',                 /* PING */
	                                 0x80, 0x02, 'l', 'o',                 /* CONT con FIN */
	                                 0x8A, 0x00,                           /* PONG vuoto */
	                                 0x88, 0x02, 0x03, 0xE8};              /* CLOSE 1000 */
	dw_ws_rx_init(&rx, in, sizeof(in), msg, sizeof(msg));
	int seen = 0;
	for (size_t i = 0; i < sizeof(stream); i++) {
		CHECK(feed(&rx, stream + i, 1, &ev) == DW_OK);
		if (ev.type == DW_WS_EV_NONE)
			continue;
		seen++;
		if (seen == 1)
			CHECK(ev.type == DW_WS_EV_PING && ev.len == 2 && memcmp(ev.data, "pq", 2) == 0);
		else if (seen == 2)
			CHECK(ev.type == DW_WS_EV_TEXT && ev.len == 5 && memcmp(ev.data, "Hello", 5) == 0);
		else if (seen == 3)
			CHECK(ev.type == DW_WS_EV_PONG && ev.len == 0);
		else if (seen == 4)
			CHECK(ev.type == DW_WS_EV_CLOSE && ev.close_code == 1000);
	}
	CHECK(seen == 4);
	CHECK(dw_ws_rx_next(&rx, &ev) == DW_OK && ev.type == DW_WS_EV_NONE);

	/* due frame nello stesso blocco: due eventi di seguito */
	static const uint8_t two[] = {0x82, 0x01, 0xAA, 0x88, 0x00};
	dw_ws_rx_init(&rx, in, sizeof(in), msg, sizeof(msg));
	CHECK(feed(&rx, two, sizeof(two), &ev) == DW_OK && ev.type == DW_WS_EV_BINARY && ev.len == 1 &&
	      ev.data[0] == 0xAA);
	CHECK(dw_ws_rx_next(&rx, &ev) == DW_OK && ev.type == DW_WS_EV_CLOSE &&
	      ev.close_code == DW_WS_CLOSE_NO_CODE);

	/* violazioni: continuazione senza messaggio, nuovo messaggio a metà, CLOSE di 1 byte,
	 * codice 1005 dentro un CLOSE, frame mascherato dal server */
	static const uint8_t cont[] = {0x80, 0x01, 'x'};
	static const uint8_t restart[] = {0x01, 0x01, 'a', 0x81, 0x01, 'b'};
	static const uint8_t close1[] = {0x88, 0x01, 0x03};
	static const uint8_t close1005[] = {0x88, 0x02, 0x03, 0xED};
	static const uint8_t masked[] = {0x81, 0x81, 1, 2, 3, 4, 'x'};
	const struct {
		const uint8_t *d;
		size_t n;
	} bad[] = {{cont, sizeof(cont)}, {restart, sizeof(restart)}, {close1, sizeof(close1)},
	           {close1005, sizeof(close1005)}, {masked, sizeof(masked)}};
	for (size_t i = 0; i < DW_ARRAY_LEN(bad); i++) {
		dw_ws_rx_init(&rx, in, sizeof(in), msg, sizeof(msg));
		dw_err e = feed(&rx, bad[i].d, bad[i].n, &ev);
		while (e == DW_OK && ev.type != DW_WS_EV_NONE)
			e = dw_ws_rx_next(&rx, &ev);
		CHECK(e == DW_ERR_PARSE);
	}

	/* messaggio più lungo del buffer dei messaggi; frame più lungo del buffer d'ingresso */
	uint8_t small_msg[4];
	static const uint8_t five[] = {0x81, 0x05, 'H', 'e', 'l', 'l', 'o'};
	dw_ws_rx_init(&rx, in, sizeof(in), small_msg, sizeof(small_msg));
	CHECK(feed(&rx, five, sizeof(five), &ev) == DW_ERR_BUFFER);
	static const uint8_t huge[] = {0x82, 0x7E, 0x10, 0x00}; /* 4096 byte */
	dw_ws_rx_init(&rx, in, sizeof(in), msg, sizeof(msg));
	CHECK(feed(&rx, huge, sizeof(huge), &ev) == DW_ERR_BUFFER);
}

TEST(test_ws_handshake)
{
	const char *hdr[] = {"Authorization: Bearer FINTO", "X-Prova: 1"};
	char req[1024];
	int n = dw_ws_build_request("push.example.test", 443, "/np/pushNotification",
	                            "dGhlIHNhbXBsZSBub25jZQ==", "np-pushpacket", hdr, 2, req, sizeof(req));
	CHECK(n > 0 && (size_t)n == strlen(req));
	CHECK(strncmp(req, "GET /np/pushNotification HTTP/1.1\r\nHost: push.example.test\r\n", 60) == 0);
	CHECK(strstr(req, "\r\nUpgrade: websocket\r\n") != NULL);
	CHECK(strstr(req, "\r\nConnection: Upgrade\r\n") != NULL);
	CHECK(strstr(req, "\r\nSec-WebSocket-Key: dGhlIHNhbXBsZSBub25jZQ==\r\n") != NULL);
	CHECK(strstr(req, "\r\nSec-WebSocket-Version: 13\r\n") != NULL);
	CHECK(strstr(req, "\r\nSec-WebSocket-Protocol: np-pushpacket\r\n") != NULL);
	CHECK(strstr(req, "\r\nX-Prova: 1\r\n\r\n") != NULL);
	n = dw_ws_build_request("h.test", 8443, "/", "k", NULL, NULL, 0, req, sizeof(req));
	CHECK(n > 0 && strstr(req, "Host: h.test:8443\r\n") != NULL && !strstr(req, "Protocol"));
	const char *evil[] = {"X-A: 1\r\nX-B: 2"};
	CHECK(dw_ws_build_request("h.test", 443, "/", "k", NULL, evil, 1, req, sizeof(req)) == -1);
	CHECK(req[0] == '\0');
	CHECK(dw_ws_build_request("h.test", 443, "/", "k", NULL, hdr, 2, req, 40) == -1);

	static const char ok[] = "HTTP/1.1 101 Switching Protocols\r\nUpgrade: WebSocket\r\n"
	                         "Connection: keep-alive, Upgrade\r\n"
	                         "Sec-WebSocket-Accept: s3pPLMBiTxaQ9kYGzzhZRbK+xOo=\r\n"
	                         "Sec-WebSocket-Protocol: np-pushpacket\r\n\r\n\x81\x00";
	dw_http_response *r = (dw_http_response *)calloc(1, sizeof(*r));
	dw_ws_handshake hs;
	if (!r) {
		CHECK(0);
		return;
	}
	CHECK(dw_http_parse_response(ok, sizeof(ok) - 1, r) == DW_OK);
	CHECK(r->header_len == sizeof(ok) - 1 - 2); /* il frame dopo l'intestazione resta fuori */
	CHECK(dw_ws_check_response(r, "dGhlIHNhbXBsZSBub25jZQ==", "np-pushpacket", &hs) == DW_OK);
	CHECK(hs.status == 101 && hs.upgrade_ok && hs.accept_ok && hs.protocol_ok && !hs.extensions);
	CHECK_STR(hs.protocol, "np-pushpacket");
	/* chiave diversa: Accept sbagliato */
	CHECK(dw_ws_check_response(r, "AAAAAAAAAAAAAAAAAAAAAA==", "np-pushpacket", &hs) == DW_ERR_PARSE);
	CHECK(!hs.accept_ok);
	/* sottoprotocollo non chiesto */
	CHECK(dw_ws_check_response(r, "dGhlIHNhbXBsZSBub25jZQ==", NULL, &hs) == DW_ERR_PARSE);
	CHECK(!hs.protocol_ok);

	static const char no_upgrade[] = "HTTP/1.1 101 Switching Protocols\r\n"
	                                 "Sec-WebSocket-Accept: s3pPLMBiTxaQ9kYGzzhZRbK+xOo=\r\n\r\n";
	CHECK(dw_http_parse_response(no_upgrade, sizeof(no_upgrade) - 1, r) == DW_OK);
	CHECK(dw_ws_check_response(r, "dGhlIHNhbXBsZSBub25jZQ==", NULL, &hs) == DW_ERR_PARSE);
	CHECK(!hs.upgrade_ok && hs.protocol_ok);

	static const char forbidden[] = "HTTP/1.1 403 Forbidden\r\nX-PSN-RETRY-INTERVAL-MIN: 120\r\n"
	                                "Content-Length: 0\r\n\r\n";
	CHECK(dw_http_parse_response(forbidden, sizeof(forbidden) - 1, r) == DW_OK);
	CHECK(dw_ws_check_response(r, "dGhlIHNhbXBsZSBub25jZQ==", "np-pushpacket", &hs) == DW_ERR_REFUSED);
	CHECK(hs.status == 403);
	free(r);
}
