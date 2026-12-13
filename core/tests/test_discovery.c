/* SPDX-License-Identifier: AGPL-3.0-or-later */
#include "dw/connect.h"
#include "dw/discovery.h"
#include "dwtest.h"

/* PS5 messa a riposo da noi: stessa console, stessa rete, entro 3 minuti */
TEST(test_bed_memo)
{
	static const uint8_t mac[6] = {0x02, 0x00, 0x00, 0x00, 0x00, 0x01};
	static const uint8_t other[6] = {0x02, 0x00, 0x00, 0x00, 0x00, 0x02};
	dw_bed_memo m;
	memset(&m, 0xAA, sizeof(m)); /* memoria sporca: _set la pulisce */
	uint64_t ago = 0;
	dw_bed_memo_set(&m, mac, "Casa|192.168.1.1", 1000);
	CHECK(m.valid && m.at_ms == 1000);
	CHECK(dw_bed_memo_recent(&m, mac, "Casa|192.168.1.1", 1000, &ago) && ago == 0);
	CHECK(dw_bed_memo_recent(&m, mac, "Casa|192.168.1.1", 1000 + 18000, &ago) && ago == 18000);
	CHECK(dw_bed_memo_recent(&m, mac, "Casa|192.168.1.1", 1000 + DW_BED_RECENT_MS, NULL));
	CHECK(!dw_bed_memo_recent(&m, mac, "Casa|192.168.1.1", 1000 + DW_BED_RECENT_MS + 1, NULL)); /* troppo tempo */
	CHECK(!dw_bed_memo_recent(&m, other, "Casa|192.168.1.1", 2000, NULL));                    /* altra PS5 */
	CHECK(!dw_bed_memo_recent(&m, mac, "Casa|192.168.1.254", 2000, NULL));                    /* altro gateway */
	CHECK(!dw_bed_memo_recent(&m, mac, "Bar|192.168.1.1", 2000, NULL));                       /* altra rete */
	CHECK(!dw_bed_memo_recent(&m, mac, "", 2000, NULL) && !dw_bed_memo_recent(&m, mac, NULL, 2000, NULL));
	CHECK(!dw_bed_memo_recent(&m, mac, "Casa|192.168.1.1", 999, NULL)); /* orologio indietro */
	/* rete sconosciuta o identità troppo lunga: niente da ricordare */
	dw_bed_memo_set(&m, mac, "", 1000);
	CHECK(!m.valid && !dw_bed_memo_recent(&m, mac, "", 1000, NULL));
	char lunga[DW_BED_NET_MAX + 8];
	memset(lunga, 'x', sizeof(lunga) - 1);
	lunga[sizeof(lunga) - 1] = '\0';
	dw_bed_memo_set(&m, mac, lunga, 1000);
	CHECK(!m.valid && !dw_bed_memo_recent(&m, mac, lunga, 1000, NULL));
	/* mai impostata */
	dw_bed_memo z;
	memset(&z, 0, sizeof(z));
	CHECK(!dw_bed_memo_recent(&z, mac, "Casa|192.168.1.1", 0, NULL));
}

TEST(test_target_mapping)
{
	CHECK(dw_target_from_system_version("09608011", true) == DW_TARGET_PS5_1);
	CHECK(dw_target_from_system_version("8050001", true) == DW_TARGET_PS5_1);
	CHECK(dw_target_from_system_version("8050000", true) == DW_TARGET_PS5_UNKNOWN);
	CHECK(dw_target_from_system_version("", true) == DW_TARGET_PS5_UNKNOWN);
	CHECK(dw_target_from_system_version("11008001", false) == DW_TARGET_PS4_10);
	CHECK(dw_target_from_system_version("8000000", false) == DW_TARGET_PS4_10);
	CHECK(dw_target_from_system_version("7550001", false) == DW_TARGET_PS4_9);
	CHECK(dw_target_from_system_version("6720001", false) == DW_TARGET_PS4_8);
	CHECK(dw_target_from_system_version("abc", false) == DW_TARGET_UNKNOWN);
	CHECK(dw_target_is_supported(DW_TARGET_PS5_1));
	CHECK(!dw_target_is_supported(DW_TARGET_PS4_10)); /* solo PS5 (D6) */
	CHECK(!dw_target_is_supported(DW_TARGET_PS4_9));
	CHECK_STR(dw_target_rp_version(DW_TARGET_PS5_1), "1.0");
	CHECK_STR(dw_target_rp_version(DW_TARGET_PS4_10), "10.0");
}

TEST(test_build_search)
{
	char buf[128];
	size_t n = dw_discovery_build_search(buf, sizeof(buf), true);
	static const char ps5[] = "SRCH * HTTP/1.1\ndevice-discovery-protocol-version:00030010\n";
	CHECK(n == sizeof(ps5)); /* include il NUL finale */
	CHECK(memcmp(buf, ps5, sizeof(ps5)) == 0);

	n = dw_discovery_build_search(buf, sizeof(buf), false);
	static const char ps4[] = "SRCH * HTTP/1.1\ndevice-discovery-protocol-version:00020020\n";
	CHECK(n == sizeof(ps4));
	CHECK(memcmp(buf, ps4, sizeof(ps4)) == 0);

	CHECK(dw_discovery_build_search(buf, 10, true) == 0); /* buffer piccolo */
}

TEST(test_build_wakeup)
{
	char buf[256];
	size_t n = dw_discovery_build_wakeup(buf, sizeof(buf), true, 1234567890123ull);
	static const char exp[] = "WAKEUP * HTTP/1.1\n"
	                          "client-type:vr\n"
	                          "auth-type:R\n"
	                          "model:w\n"
	                          "app-type:r\n"
	                          "user-credential:1234567890123\n"
	                          "device-discovery-protocol-version:00030010\n";
	CHECK(n == sizeof(exp));
	CHECK(memcmp(buf, exp, sizeof(exp)) == 0);
}

TEST(test_parse_ps5_ready)
{
	/* Risposta sintetica nel formato documentato (valori inventati). */
	static const char resp[] = "HTTP/1.1 200 Ok\n"
	                           "host-id:A1B2C3D4E5F6\n"
	                           "host-type:PS5\n"
	                           "host-name:PS5-Dev\n"
	                           "host-request-port:9295\n"
	                           "device-discovery-protocol-version:00030010\n"
	                           "system-version:09608011\n"
	                           "running-app-titleid:PPSA01234\n"
	                           "running-app-name:Gioco di prova\n";
	dw_discovery_host h;
	CHECK(dw_discovery_parse_response(resp, sizeof(resp), &h) == DW_OK);
	CHECK(h.status_code == 200);
	CHECK(h.state == DW_HOST_STATE_READY);
	CHECK(h.is_ps5);
	CHECK(h.target == DW_TARGET_PS5_1);
	CHECK_STR(h.host_id, "A1B2C3D4E5F6");
	CHECK_STR(h.host_name, "PS5-Dev");
	CHECK(h.host_request_port == 9295);
	CHECK_STR(h.running_app_name, "Gioco di prova");
	CHECK(h.addr[0] == '\0'); /* l'indirizzo lo riempie il ricevitore */
}

TEST(test_parse_ps4_standby_crlf)
{
	/* Tolleranza: CRLF e spazi dopo i due punti. */
	static const char resp[] = "HTTP/1.1 620 Server Standby\r\n"
	                           "host-id: 001122334455\r\n"
	                           "host-type: PS4\r\n"
	                           "host-name: Salotto\r\n"
	                           "system-version: 11008001\r\n"
	                           "device-discovery-protocol-version: 00020020\r\n";
	dw_discovery_host h;
	CHECK(dw_discovery_parse_response(resp, sizeof(resp) - 1, &h) == DW_OK);
	CHECK(h.status_code == 620);
	CHECK(h.state == DW_HOST_STATE_STANDBY);
	CHECK(!h.is_ps5);
	CHECK(h.target == DW_TARGET_PS4_10);
	CHECK_STR(h.host_id, "001122334455");
	CHECK_STR(h.host_name, "Salotto");
}

TEST(test_parse_echo_and_garbage)
{
	dw_discovery_host h;
	char echo[128];
	size_t n = dw_discovery_build_search(echo, sizeof(echo), true);
	CHECK(dw_discovery_parse_response(echo, n, &h) == DW_ERR_INVALID);
	CHECK(dw_discovery_parse_response("ciao", 4, &h) == DW_ERR_PARSE);
	CHECK(dw_discovery_parse_response("HTTP/1.1 2", 10, &h) == DW_ERR_PARSE);
	CHECK(dw_discovery_parse_response("", 0, &h) == DW_ERR_PARSE);
	/* codice sconosciuto ma formato valido */
	CHECK(dw_discovery_parse_response("HTTP/1.1 503 X\n", 15, &h) == DW_OK);
	CHECK(h.state == DW_HOST_STATE_UNKNOWN);
}

TEST(test_regist_key_credential)
{
	/* RegistKey "3132616263" -> testo "12abc" -> 0x12abc = 76476 */
	uint64_t c = 0;
	CHECK(dw_regist_key_to_credential("3132616263", &c) == DW_OK);
	CHECK(c == 0x12abcull);
	/* con riempimento a NUL (come nel buffer da 16 byte) */
	CHECK(dw_regist_key_to_credential("61623000000000000000000000000000", &c) == DW_OK);
	CHECK(c == 0xab0ull);
	/* 16 cifre esadecimali = 64 bit pieni */
	CHECK(dw_regist_key_to_credential("66666666666666666666666666666666", &c) == DW_OK);
	CHECK(c == 0xffffffffffffffffull);
	CHECK(dw_regist_key_to_credential("7a7a", &c) == DW_ERR_INVALID); /* "zz" */
	CHECK(dw_regist_key_to_credential("", &c) == DW_ERR_INVALID);
	CHECK(dw_regist_key_to_credential("xyz", &c) == DW_ERR_INVALID);
}

TEST(test_parse_utf8_truncation)
{
	/* host-name di 67 byte: "x" + 22 volte U+3042 (3 byte: E3 81 82).
	 * host_name ha 64 byte -> max 63: il taglio cadrebbe a metà del 21° carattere,
	 * quindi si devono tenere "x" + 20 caratteri interi = 61 byte. */
	char resp[256];
	size_t n = 0;
	n += (size_t)snprintf(resp + n, sizeof(resp) - n, "HTTP/1.1 200 Ok\nhost-name:x");
	for (int i = 0; i < 22; i++) {
		resp[n++] = (char)0xE3;
		resp[n++] = (char)0x81;
		resp[n++] = (char)0x82;
	}
	n += (size_t)snprintf(resp + n, sizeof(resp) - n, "\nhost-id:AA\n");
	dw_discovery_host h;
	CHECK(dw_discovery_parse_response(resp, n, &h) == DW_OK);
	CHECK(strlen(h.host_name) == 61);
	CHECK((unsigned char)h.host_name[60] == 0x82); /* ultimo carattere completo */
	CHECK_STR(h.host_id, "AA");
}
