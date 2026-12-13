/* SPDX-License-Identifier: AGPL-3.0-or-later */
#include "dw/http.h"
#include "dw/regist.h"
#include "dw/rpcrypt.h"
#include "dwtest.h"

#include <stdio.h>

static const char *ACCOUNT = "ASNFZ4mrze8="; /* 8 byte inventati */

TEST(test_account_and_pin)
{
	uint8_t id[8];
	CHECK(dw_account_id_parse(ACCOUNT, id) == DW_OK);
	CHECK(id[0] == 0x01 && id[7] == 0xef);
	CHECK(dw_account_id_parse("TWFu", id) == DW_ERR_INVALID);       /* 3 byte */
	CHECK(dw_account_id_parse("not base64!!", id) == DW_ERR_INVALID);
	uint32_t pin;
	CHECK(dw_regist_parse_pin("12345678", &pin) == DW_OK && pin == 12345678u);
	CHECK(dw_regist_parse_pin("00000042", &pin) == DW_OK && pin == 42u);
	CHECK(dw_regist_parse_pin("1234567", &pin) == DW_ERR_INVALID);
	CHECK(dw_regist_parse_pin("1234567a", &pin) == DW_ERR_INVALID);
}

TEST(test_regist_payload_layout)
{
	static const uint8_t amb[16] = {0x10, 0x21, 0x32, 0x43, 0x54, 0x65, 0x76, 0x87,
	                                0x98, 0xa9, 0xba, 0xcb, 0xdc, 0xed, 0xfe, 0x0f};
	uint8_t buf[1024];
	size_t len = 0;
	dw_rpcrypt c;
	CHECK(dw_regist_build_payload(DW_TARGET_PS5_1, amb, ACCOUNT, 12345678, buf, sizeof(buf), &len, &c) == DW_OK);

	static const char inner[] =
		"Client-Type: dabfa2ec873de5839bee8d3f4c0239c4282c07c25c6077a2931afcf0adc0d34f\r\n"
		"Np-AccountId: ASNFZ4mrze8=\r\n";
	CHECK(len == 0x1E0 + sizeof(inner) - 1);

	/* riempitivo 'A' fuori dalle due finestre del nonce offuscato */
	bool pad_ok = true;
	for (size_t i = 0; i < 0x1E0; i++) {
		bool in_win = (i >= 0xC7 && i < 0xCF) || (i >= 0x191 && i < 0x199);
		if (!in_win && buf[i] != 'A')
			pad_ok = false;
	}
	CHECK(pad_ok);

	/* nonce offuscato (aeropause, key_1_off = 'A' >> 3 = 8): vettore di regressione
	 * validato con confronto differenziale verso chiaki-ng e ricalcolo indipendente
	 * con le formule di pyremoteplay. */
	static const uint8_t aero[16] = {0x8b, 0xea, 0x28, 0xcc, 0x4a, 0x71, 0x4a, 0xc3,
	                                 0xd5, 0xc6, 0x5d, 0x4a, 0xbc, 0x58, 0x55, 0x6c};
	CHECK(memcmp(buf + 0xC7, aero + 8, 8) == 0);
	CHECK(memcmp(buf + 0x191, aero, 8) == 0);

	/* chiave: key_0_off = 'A' & 0x1F = 1, stesso vettore di test_rpcrypt_regist_bright */
	static const uint8_t key_exp[16] = {0xd8, 0x60, 0xe1, 0x46, 0xbd, 0xb0, 0xbd, 0x94,
	                                    0xb4, 0x60, 0x07, 0x0b, 0xb1, 0xf3, 0x86, 0x6d};
	CHECK(memcmp(c.bright, key_exp, 16) == 0);

	/* testo interno cifrato a contatore 0 */
	uint8_t dec[256];
	CHECK(dw_rpcrypt_decrypt(&c, 0, buf + 0x1E0, dec, len - 0x1E0) == DW_OK);
	CHECK(memcmp(dec, inner, sizeof(inner) - 1) == 0);

	/* PS4 non supportata (D6) */
	CHECK(dw_regist_build_payload(DW_TARGET_PS4_10, amb, ACCOUNT, 1, buf, sizeof(buf), &len, &c) == DW_ERR_UNSUPPORTED);
	CHECK(dw_regist_build_payload(DW_TARGET_PS5_1, amb, "xx", 1, buf, sizeof(buf), &len, &c) == DW_ERR_INVALID);
	CHECK(dw_regist_build_payload(DW_TARGET_PS5_1, amb, ACCOUNT, 1, buf, 0x1E0 + 10, &len, &c) == DW_ERR_BUFFER);
}

TEST(test_regist_header)
{
	char h[512];
	int n = dw_regist_build_header(h, sizeof(h), DW_TARGET_PS5_1, 589);
	static const char exp[] = "POST /sie/ps5/rp/sess/rgst HTTP/1.1\r\n HTTP/1.1\r\n"
	                          "HOST: 10.0.2.15\r\n"
	                          "User-Agent: remoteplay Windows\r\n"
	                          "Connection: close\r\n"
	                          "Content-Length: 589\r\n"
	                          "RP-Version: 1.0\r\n"
	                          "\r\n";
	CHECK(n == (int)sizeof(exp) - 1);
	CHECK_STR(h, exp);
	CHECK(dw_regist_build_header(h, sizeof(h), DW_TARGET_PS4_10, 1) == -1); /* PS4 non supportata */
	CHECK(dw_regist_build_header(h, 20, DW_TARGET_PS5_1, 1) == -1);
}

TEST(test_regist_response)
{
	/* Risposta sintetica cifrata col contesto della richiesta, contatore 0. */
	static const uint8_t amb[16] = {9, 8, 7, 6, 5, 4, 3, 2, 1, 0, 1, 2, 3, 4, 5, 6};
	dw_rpcrypt c;
	CHECK(dw_rpcrypt_init_regist(&c, DW_TARGET_PS5_1, amb, 1, 87654321) == DW_OK);
	char body[512];
	int n = snprintf(body, sizeof(body),
	                 "AP-Ssid: test\r\n"
	                 "PS5-Mac: 02a1b2c3d45e\r\n"
	                 "PS5-RegistKey: 3132333461626364\r\n"
	                 "RP-KeyType: 2\r\n"
	                 "RP-Key: 00112233445566778899aabbccddeeff\r\n"
	                 "PS5-Nickname: PS5-Studio\r\n");
	uint8_t enc[512];
	CHECK(dw_rpcrypt_encrypt(&c, 0, (const uint8_t *)body, enc, (size_t)n) == DW_OK);

	dw_registration r;
	CHECK(dw_regist_parse_payload(&c, DW_TARGET_PS5_1, enc, (size_t)n, &r) == DW_OK);
	CHECK_STR(r.regist_key_hex, "3132333461626364");
	CHECK(memcmp(r.regist_key, "1234abcd", 8) == 0 && r.regist_key[8] == 0);
	CHECK(r.rp_key[0] == 0x00 && r.rp_key[15] == 0xff);
	CHECK(r.mac[0] == 0x02 && r.mac[5] == 0x5e);
	CHECK_STR(r.nickname, "PS5-Studio");
	CHECK(r.key_type == 2);

	/* persistenza: testo e ritorno */
	char text[512];
	strcpy(r.host_addr, "192.168.1.98");
	CHECK(dw_registration_to_text(&r, text, sizeof(text)) > 0);
	dw_registration r2;
	CHECK(dw_registration_from_text(text, strlen(text), &r2) == DW_OK);
	CHECK(r2.target == DW_TARGET_PS5_1);
	CHECK_STR(r2.host_addr, "192.168.1.98");
	CHECK_STR(r2.regist_key_hex, r.regist_key_hex);
	CHECK(memcmp(r2.rp_key, r.rp_key, 16) == 0 && memcmp(r2.mac, r.mac, 6) == 0);
	CHECK(dw_registration_from_text("target=1000100\n", 15, &r2) == DW_ERR_PARSE);

	/* risposta senza RegistKey: errore */
	n = snprintf(body, sizeof(body), "RP-Key: 00112233445566778899aabbccddeeff\r\nPS5-Mac: 001122334455\r\n");
	CHECK(dw_rpcrypt_encrypt(&c, 0, (const uint8_t *)body, enc, (size_t)n) == DW_OK);
	CHECK(dw_regist_parse_payload(&c, DW_TARGET_PS5_1, enc, (size_t)n, &r) == DW_ERR_PARSE);

	/* RegistKey vuota: rifiutata (prima veniva salvata e il wake falliva dopo) */
	n = snprintf(body, sizeof(body),
	             "PS5-RegistKey: \r\nRP-Key: 00112233445566778899aabbccddeeff\r\nPS5-Mac: 001122334455\r\n");
	CHECK(dw_rpcrypt_encrypt(&c, 0, (const uint8_t *)body, enc, (size_t)n) == DW_OK);
	CHECK(dw_regist_parse_payload(&c, DW_TARGET_PS5_1, enc, (size_t)n, &r) == DW_ERR_PARSE);
	static const char empty_rk[] = "target=1000100\nregist_key=\nrp_key=00112233445566778899aabbccddeeff\n";
	CHECK(dw_registration_from_text(empty_rk, sizeof(empty_rk) - 1, &r2) == DW_ERR_PARSE);

	/* RP-Key di lunghezza sbagliata e MAC mancante: rifiutati */
	n = snprintf(body, sizeof(body), "PS5-RegistKey: 3132333461626364\r\nRP-Key: 0011\r\nPS5-Mac: 001122334455\r\n");
	CHECK(dw_rpcrypt_encrypt(&c, 0, (const uint8_t *)body, enc, (size_t)n) == DW_OK);
	CHECK(dw_regist_parse_payload(&c, DW_TARGET_PS5_1, enc, (size_t)n, &r) == DW_ERR_PARSE);
	n = snprintf(body, sizeof(body), "PS5-RegistKey: 3132333461626364\r\nRP-Key: 00112233445566778899aabbccddeeff\r\n");
	CHECK(dw_rpcrypt_encrypt(&c, 0, (const uint8_t *)body, enc, (size_t)n) == DW_OK);
	CHECK(dw_regist_parse_payload(&c, DW_TARGET_PS5_1, enc, (size_t)n, &r) == DW_ERR_PARSE);
}

TEST(test_http_parse)
{
	static const char ok[] = "HTTP/1.1 200 OK\r\nContent-Length: 5\r\nRP-Nonce: abc\r\n\r\nhelloEXTRA";
	dw_http_response r;
	CHECK(dw_http_parse_response(ok, sizeof(ok) - 1, &r) == DW_OK);
	CHECK(r.status == 200);
	CHECK(dw_http_content_length(&r) == 5);
	CHECK_STR(dw_http_header_get(r.headers, r.n_headers, "rp-nonce"), "abc");
	CHECK(memcmp(ok + r.header_len, "hello", 5) == 0);
	CHECK(dw_http_parse_response("HTTP/1.1 403 Forbidden\r\nRP-App", 30, &r) == DW_ERR_BUFFER);
	CHECK(dw_http_parse_response("garbage data\r\n\r\n", 16, &r) == DW_ERR_PARSE);
	static const char err[] = "HTTP/1.1 403 Forbidden\r\nRP-Application-Reason: 80108b09\r\n\r\n";
	CHECK(dw_http_parse_response(err, sizeof(err) - 1, &r) == DW_OK);
	CHECK(r.status == 403);
	CHECK(dw_http_content_length(&r) == -1);
	CHECK_STR(dw_http_header_get(r.headers, r.n_headers, "RP-Application-Reason"), "80108b09");

	/* risposte senza header (casi emersi in revisione) */
	static const char bare403[] = "HTTP/1.1 403 Forbidden\r\n\r\n";
	CHECK(dw_http_parse_response(bare403, sizeof(bare403) - 1, &r) == DW_OK);
	CHECK(r.status == 403 && r.n_headers == 0 && r.header_len == sizeof(bare403) - 1);
	static const char bare_lf[] = "HTTP/1.1 200 OK\n\n";
	CHECK(dw_http_parse_response(bare_lf, sizeof(bare_lf) - 1, &r) == DW_OK);
	CHECK(r.status == 200 && r.n_headers == 0 && r.header_len == sizeof(bare_lf) - 1);
	static const char mixed[] = "HTTP/1.1 200 OK\r\n\n";
	CHECK(dw_http_parse_response(mixed, sizeof(mixed) - 1, &r) == DW_OK);
	CHECK(r.status == 200 && r.n_headers == 0);
}
