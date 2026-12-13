/* SPDX-License-Identifier: AGPL-3.0-or-later */
#include "dw/common.h"
#include "dw/discovery.h"
#include "dw/http.h"
#include "dw/log.h"
#include "dw/regist.h"
#include "dwtest.h"

TEST(test_hex)
{
	uint8_t out[8];
	CHECK(dw_hex_decode("00ff10Ab", 8, out, sizeof(out)) == 4);
	CHECK(out[0] == 0x00 && out[1] == 0xff && out[2] == 0x10 && out[3] == 0xab);
	CHECK(dw_hex_decode("abc", 3, out, sizeof(out)) == -1);     /* lunghezza dispari */
	CHECK(dw_hex_decode("zz", 2, out, sizeof(out)) == -1);      /* non esadecimale */
	CHECK(dw_hex_decode("000000000000000000", 18, out, sizeof(out)) == -1); /* troppo lungo */

	char hex[9];
	dw_hex_encode(out, 4, hex, sizeof(hex));
	CHECK_STR(hex, "00ff10ab");
	char small[4];
	dw_hex_encode(out, 4, small, sizeof(small)); /* troncato, sempre terminato */
	CHECK(strlen(small) <= 3);
}

TEST(test_strlcpy)
{
	char b[4];
	CHECK(dw_strlcpy(b, "abcdef", sizeof(b)) == 6);
	CHECK_STR(b, "abc");
	CHECK(dw_strlcpy(b, "x", sizeof(b)) == 1);
	CHECK_STR(b, "x");
}

/* Registro riservato (build pubblica della PSVITA): mai nomi delle PS5 né indirizzi interi */
static char g_righe[4096];
static void raccogli(dw_log_level level, const char *msg, void *user)
{
	(void)level;
	(void)user;
	size_t n = strlen(g_righe);
	snprintf(g_righe + n, sizeof(g_righe) - n, "%s\n", msg);
}

TEST(test_log_riservato)
{
	CHECK(!dw_log_riservato()); /* sul PC di serie tutto in chiaro, come sempre */
	CHECK_STR(dw_log_ip("192.168.1.40"), "192.168.1.40");
	CHECK_STR(dw_log_nome("PS5 di Mario"), "PS5 di Mario");
	CHECK_STR(dw_log_ip(NULL), "");
	CHECK_STR(dw_log_nome(NULL), "");

	dw_log_set_riservato(true);
	CHECK(dw_log_riservato());
	CHECK_STR(dw_log_ip("192.168.1.40"), ".40");
	CHECK_STR(dw_log_ip("10.0.0.1"), ".1");
	CHECK_STR(dw_log_ip("255.255.255.255"), ".255");
	/* quello che non è un IPv4 scritto per bene non si mostra, neanche in parte */
	static const char *const strani[] = {"", "fe80::1", "::ffff:192.168.1.40", "192.168.1", "192.168.1.", "192.168.1.40:9295",
	                                     "192.168.1.40 ", "1.2.3.4.5", "1234.1.1.1", "1..1.1", "ps5-di-mario.local", "a.b.c.d"};
	for (size_t i = 0; i < DW_ARRAY_LEN(strani); i++)
		CHECK_STR(dw_log_ip(strani[i]), "(nascosto)");
	CHECK_STR(dw_log_ip(NULL), "(nascosto)");
	CHECK_STR(dw_log_nome("PS5 di Mario"), "PS5");
	CHECK_STR(dw_log_nome(""), "PS5");
	CHECK_STR(dw_log_nome(NULL), "PS5");

	/* le intestazioni della console: solo quelle dell'elenco chiuso mostrano il valore */
	CHECK(dw_http_header_da_registro("RP-Application-Reason") && dw_http_header_da_registro("content-length"));
	CHECK(!dw_http_header_da_registro("PS5-Nickname") && !dw_http_header_da_registro("PS5-Mac") &&
	      !dw_http_header_da_registro("RP-Nonce") && !dw_http_header_da_registro("AP-Ssid") && !dw_http_header_da_registro(""));
	dw_log_set_riservato(false);
}

/* Le righe vere, dal codice vero: una registrazione con il MAC sbagliato, una console che non risponde. Senza il
 * registro riservato nome, MAC e indirizzo ci sono (il controllo vede qualcosa), con il riservato no. */
TEST(test_log_riservato_righe)
{
	static const char testo[] = "PS5-RegistKey: 3132333435363738\r\nRP-Key: 00112233445566778899aabbccddeeff\r\n"
	                            "PS5-Mac: 0a1b2c3d4e5fZZ\r\nPS5-Nickname: Salotto di Mario\r\n";
	const dw_log_level prima = dw_log_get_level();
	dw_log_set_callback(raccogli, NULL);
	dw_log_set_level(DW_LOG_VERBOSE);
	for (int riservato = 0; riservato < 2; riservato++) {
		g_righe[0] = '\0';
		dw_log_set_riservato(riservato != 0);
		/* la risposta della console: testo cifrato con la chiave della registrazione, contatore 0 */
		dw_rpcrypt c;
		uint8_t amb[16] = {1, 2, 3}, corpo[sizeof(testo)];
		CHECK(dw_rpcrypt_init_regist(&c, DW_TARGET_PS5_1, amb, 1, 12345678) == DW_OK);
		CHECK(dw_rpcrypt_encrypt(&c, 0, (const uint8_t *)testo, corpo, sizeof(testo) - 1) == DW_OK);
		dw_registration r;
		CHECK(dw_regist_parse_payload(&c, DW_TARGET_PS5_1, corpo, sizeof(testo) - 1, &r) == DW_ERR_PARSE);
		CHECK(dw_discovery_search("192.168.1.400", 10, NULL, NULL) == DW_ERR_INVALID);
		CHECK((strstr(g_righe, "0a1b2c3d4e5f") != NULL) == !riservato);
		CHECK((strstr(g_righe, "192.168.1.400") != NULL) == !riservato);
		CHECK(strstr(g_righe, "MAC") != NULL); /* la riga c'è comunque: si sa che cosa non va */
		CHECK(!strstr(g_righe, "00112233445566778899aabbccddeeff") && !strstr(g_righe, "Mario")); /* mai, in nessun caso */
	}
	dw_log_set_riservato(false);
	dw_log_set_level(prima);
	dw_log_set_callback(NULL, NULL);
}
