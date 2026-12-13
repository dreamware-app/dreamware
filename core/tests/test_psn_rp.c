/* SPDX-License-Identifier: AGPL-3.0-or-later
 * Test dei passi 1-3 del gioco fuori casa con dati FINTI (nessun identificativo vero). */
#include "dw/https.h"
#include "dw/json.h"
#include "dw/psn.h"
#include "dw/psn_rp.h"
#include "dwtest.h"
#include "psn_oauth.h"

#include <stdlib.h>

#define J(s) s, sizeof(s) - 1

/* identificativi finti */
#define DUID_A "00112233445566778899aabbccddeeff00112233445566778899aabbccddeeff"
#define DUID_B "FFEEDDCCBBAA99887766554433221100FFEEDDCCBBAA99887766554433221100"
#define SID "abcdef01-2345-4678-9abc-def012345678"

TEST(test_psn_consoles)
{
	static const char doc[] =
		"{\"clients\":["
		"{\"duid\":\"" DUID_A "\",\"platform\":\"PS5\",\"device\":{\"name\":\"PS5-Prova\","
		"\"enabledFeatures\":[\"remotePlay\",\"altro\"],\"powerState\":\"STANDBY\","
		"\"wakeupEnabledPowerModes\":[\"REST_MODE\",\"x y\",5,\"ALTRO\"]}},"
		"{\"duid\":\"" DUID_B "\",\"device\":{\"name\":\"Seconda \\u00e8\\n\",\"enabledFeatures\":[\"x\"]}},"
		"{\"duid\":\"zz\",\"device\":{}},"
		"5"
		"],\"totalResults\":4}";
	dw_psn_console c[DW_PSN_CONSOLES_MAX];
	int n = -1, total = -1;
	CHECK(dw_psn_parse_consoles(J(doc), DW_PSN_PLATFORM_PS5, c, DW_PSN_CONSOLES_MAX, &n, &total) == DW_OK);
	CHECK(n == 3 && total == 4);
	char tail[5];
	CHECK(c[0].duid_ok && c[0].remote_play && c[0].n_features == 2);
	CHECK_STR(c[0].name, "PS5-Prova");
	CHECK(c[0].platform == DW_PSN_PLATFORM_PS5);
	CHECK_STR(c[0].state, "STANDBY");
	CHECK_STR(c[0].state_field, "powerState");
	CHECK_STR(dw_psn_state_label(c[0].state), "a riposo");
	CHECK(c[0].n_wake_modes == 4);
	CHECK_STR(c[0].wake_modes, "REST_MODE, ALTRO"); /* voci non di sole lettere scartate */
	CHECK(c[1].n_wake_modes == -1 && c[1].wake_modes[0] == '\0');
	dw_psn_console_tail(&c[0], tail);
	CHECK_STR(tail, "eeff");
	CHECK(c[1].duid_ok && !c[1].remote_play && c[1].n_features == 1 && c[1].state[0] == '\0');
	CHECK_STR(c[1].name, "Seconda \xc3\xa8?"); /* a capo tolto, UTF-8 conservato */
	dw_psn_console_tail(&c[1], tail);
	CHECK_STR(tail, "1100");
	CHECK(!c[2].duid_ok && c[2].duid[0] == '\0' && c[2].n_features == -1 && c[2].name[0] == '\0');
	dw_psn_console_tail(&c[2], tail);
	CHECK_STR(tail, "----");

	/* scelta da riga di comando */
	CHECK(dw_psn_select_console(c, n, "1") == 0);
	CHECK(dw_psn_select_console(c, n, "3") == 2);
	CHECK(dw_psn_select_console(c, n, "4") == -1);
	CHECK(dw_psn_select_console(c, n, "0") == -1);
	CHECK(dw_psn_select_console(c, n, "EEFF") == 0);
	CHECK(dw_psn_select_console(c, n, "1100") == 1); /* 4 cifre: ultimi 4, non posizione */
	CHECK(dw_psn_select_console(c, n, "abcd") == -1);
	CHECK(dw_psn_select_console(c, n, "12345") == -3);
	CHECK(dw_psn_select_console(c, n, "xyz!") == -3);
	CHECK(dw_psn_select_console(c, n, NULL) == -3);
	dw_psn_console twin[2] = {c[0], c[0]};
	CHECK(dw_psn_select_console(twin, 2, "eeff") == -2);

	/* piattaforma chiesta come ripiego, PS4 dichiarata nel device, limite max */
	static const char ps4[] = "{\"clients\":[{\"duid\":\"" DUID_A "\",\"device\":{\"platform\":\"PS4\"}},"
	                          "{\"duid\":\"" DUID_A "\"}]}";
	CHECK(dw_psn_parse_consoles(J(ps4), DW_PSN_PLATFORM_PS5, c, 1, &n, &total) == DW_OK);
	CHECK(n == 1 && total == 2 && c[0].platform == DW_PSN_PLATFORM_PS4);

	/* nome troppo lungo: troncato senza spezzare un carattere UTF-8 */
	char longdoc[512];
	char name[200];
	memset(name, 'a', 62);
	strcpy(name + 62, "\xc3\xa8zzzzzzzzzzzzz");
	snprintf(longdoc, sizeof(longdoc), "{\"clients\":[{\"duid\":\"%s\",\"device\":{\"name\":\"%s\"}}]}",
	         DUID_A, name);
	CHECK(dw_psn_parse_consoles(longdoc, strlen(longdoc), DW_PSN_PLATFORM_PS5, c, 1, &n, &total) == DW_OK);
	CHECK(strlen(c[0].name) == 62);

	/* risposte sbagliate */
	CHECK(dw_psn_parse_consoles(J("{\"clients\":[]}"), DW_PSN_PLATFORM_PS5, c, 4, &n, &total) == DW_OK);
	CHECK(n == 0 && total == 0);
	CHECK(dw_psn_parse_consoles(J("{\"error\":{}}"), DW_PSN_PLATFORM_PS5, c, 4, &n, &total) == DW_ERR_PARSE);
	CHECK(dw_psn_parse_consoles(J("{\"clients\":{}}"), DW_PSN_PLATFORM_PS5, c, 4, &n, &total) == DW_ERR_PARSE);
	CHECK(dw_psn_parse_consoles(J("<html>"), DW_PSN_PLATFORM_PS5, c, 4, &n, &total) == DW_ERR_PARSE);

	CHECK_STR(dw_psn_state_label("on"), "accesa");
	CHECK(dw_psn_state_label("boh") == NULL && dw_psn_state_label("") == NULL);
	CHECK_STR(dw_psn_platform_name(DW_PSN_PLATFORM_PS4), "PS4");
}

TEST(test_psn_push_server)
{
	char host[256];
	uint16_t port = 0;
	CHECK(dw_psn_parse_push_server(J("{\"fqdn\":\"1-2-3-4-pushcl.np.communication.playstation.net\","
	                                 "\"keepAliveStatus\":{}}"),
	                               host, sizeof(host), &port) == DW_OK);
	CHECK_STR(host, "1-2-3-4-pushcl.np.communication.playstation.net");
	CHECK(port == 443);
	CHECK(dw_psn_parse_push_server(J("{\"fqdn\":\"x-pushcl.np.communication.playstation.net:8443\"}"),
	                               host, sizeof(host), &port) == DW_OK);
	CHECK(port == 8443 && strcmp(host, "x-pushcl.np.communication.playstation.net") == 0);
	const char *bad[] = {
		"{\"fqdn\":\"evil.example.com\"}",
		"{\"fqdn\":\"pushcl.np.communication.playstation.net.evil.com\"}",
		"{\"fqdn\":\"np.communication.playstation.net\"}",
		"{\"fqdn\":\".np.communication.playstation.net\"}",
		"{\"fqdn\":\"a..np.communication.playstation.net\"}",
		"{\"fqdn\":\"-a.np.communication.playstation.net\"}",
		"{\"fqdn\":\"a b.np.communication.playstation.net\"}",
		"{\"fqdn\":\"a.np.communication.playstation.net:0\"}",
		"{\"fqdn\":\"a.np.communication.playstation.net:99999\"}",
		"{\"fqdn\":\"a.np.communication.playstation.net:\"}",
		"{\"altro\":1}",
	};
	for (size_t i = 0; i < DW_ARRAY_LEN(bad); i++) {
		CHECK(dw_psn_parse_push_server(bad[i], strlen(bad[i]), host, sizeof(host), &port) ==
		      DW_ERR_INVALID);
		CHECK(host[0] == '\0');
	}
	CHECK(dw_psn_parse_push_server(J("non json"), host, sizeof(host), &port) == DW_ERR_PARSE);
	CHECK(dw_psn_push_host_valid("MOBILE-PUSHCL.NP.COMMUNICATION.PLAYSTATION.NET"));
	CHECK(!dw_psn_push_host_valid(NULL));

	/* nomi nei log: l'IP nel nome del nodo sparisce */
	char shown[128];
	dw_host_for_log("44-234-164-247-pushcl.np.communication.playstation.net", shown, sizeof(shown));
	CHECK_STR(shown, "*-pushcl.np.communication.playstation.net");
	dw_host_for_log("web.np.playstation.com", shown, sizeof(shown));
	CHECK_STR(shown, "web.np.playstation.com");
	dw_host_for_log("1-2-3-4.example.test", shown, sizeof(shown));
	CHECK_STR(shown, "*.example.test");
	dw_host_for_log("a.b2c.test", shown, sizeof(shown));
	CHECK_STR(shown, "a.*.test");

	CHECK(dw_psn_parse_retry_seconds("120") == 120);
	CHECK(dw_psn_parse_retry_seconds(" 1200 ") == 1200);
	CHECK(dw_psn_parse_retry_seconds("12a") == -1);
	CHECK(dw_psn_parse_retry_seconds("") == -1);
	CHECK(dw_psn_parse_retry_seconds("12345678") == -1);
	CHECK(dw_psn_parse_retry_seconds(NULL) == -1);
}

TEST(test_psn_session)
{
	char u[DW_PSN_UUID_LEN + 1], u2[DW_PSN_UUID_LEN + 1];
	CHECK(dw_psn_make_uuid4(u) == DW_OK && dw_psn_make_uuid4(u2) == DW_OK);
	CHECK(dw_psn_uuid_valid(u) && strcmp(u, u2) != 0);
	CHECK(u[14] == '4' && strchr("89ab", u[19]) != NULL);
	CHECK(!dw_psn_uuid_valid("123e4567e89b42d3a456426614174000"));
	CHECK(!dw_psn_uuid_valid("123e4567-e89b-42d3-a456-42661417400g"));

	char body[512];
	int n = dw_psn_session_body("123e4567-e89b-42d3-a456-426614174000", body, sizeof(body));
	CHECK_STR(body, "{\"remotePlaySessions\":[{\"members\":[{\"accountId\":\"me\","
	                "\"deviceUniqueId\":\"me\",\"platform\":\"me\",\"pushContexts\":"
	                "[{\"pushContextId\":\"123e4567-e89b-42d3-a456-426614174000\"}]}]}]}");
	CHECK(n == (int)strlen(body));
	CHECK(dw_json_list_keys(body, strlen(body), NULL, 0) == 1);
	CHECK(dw_psn_session_body("non-uuid", body, sizeof(body)) == -1);
	CHECK(dw_psn_session_body("123e4567-e89b-42d3-a456-426614174000", body, 32) == -1);

	dw_psn_session s;
	static const char resp[] = "{\"remotePlaySessions\":[{\"sessionId\":\"" SID "\","
	                           "\"members\":[{\"accountId\":1234567890123456789,\"platform\":\"REMOTE_PLAY\"}]}]}";
	CHECK(dw_psn_parse_session(J(resp), &s) == DW_OK);
	CHECK_STR(s.session_id, SID);
	CHECK(s.has_account_id && s.account_id == 1234567890123456789ull);
	CHECK_STR(s.fields, "sessionId, members");
	static const char resp_str[] = "{\"remotePlaySessions\":[{\"sessionId\":\"" SID "\","
	                               "\"members\":[{\"accountId\":\"42\"}]}]}";
	CHECK(dw_psn_parse_session(J(resp_str), &s) == DW_OK && s.account_id == 42);
	static const char no_acc[] = "{\"remotePlaySessions\":[{\"sessionId\":\"" SID "\"}]}";
	CHECK(dw_psn_parse_session(J(no_acc), &s) == DW_OK && !s.has_account_id);
	static const char evil_sid[] = "{\"remotePlaySessions\":[{\"sessionId\":\"../../x?y=1\"}]}";
	CHECK(dw_psn_parse_session(J(evil_sid), &s) == DW_ERR_INVALID && s.session_id[0] == '\0');
	CHECK(dw_psn_parse_session(J("{\"remotePlaySessions\":[]}"), &s) == DW_ERR_INVALID);
	CHECK(dw_psn_parse_session(J("[]"), &s) == DW_ERR_PARSE);
}

TEST(test_psn_start_body)
{
	uint8_t d1[16], d2[16];
	for (int i = 0; i < 16; i++) {
		d1[i] = (uint8_t)i;
		d2[i] = (uint8_t)(0x10 + i);
	}
	char body[1024];
	int n = dw_psn_start_body(DUID_B, 42, SID, d1, d2, body, sizeof(body));
	static const char expected[] =
		"{\"commandDetail\":{\"commandType\":\"remotePlay\",\"duid\":"
		"\"ffeeddccbbaa99887766554433221100ffeeddccbbaa99887766554433221100\","
		"\"messageDestination\":\"SQS\",\"parameters\":{\"initialParams\":"
		"\"{\\\"accountId\\\":42,\\\"roomId\\\":0,\\\"sessionId\\\":\\\"" SID "\\\","
		"\\\"clientType\\\":\\\"Windows\\\",\\\"data1\\\":\\\"AAECAwQFBgcICQoLDA0ODw==\\\","
		"\\\"data2\\\":\\\"EBESExQVFhcYGRobHB0eHw==\\\"}\"},\"platform\":\"PS5\"}}";
	CHECK_STR(body, expected);
	CHECK(n == (int)strlen(expected));

	/* rilettura: il JSON interno è una stringa valida che contiene un oggetto valido */
	const char *v;
	size_t vl;
	char inner[512], s[64];
	uint64_t acc = 0;
	CHECK(dw_json_pointer(body, (size_t)n, "/commandDetail/parameters/initialParams", &v, &vl) == DW_OK);
	CHECK(dw_json_value_string(v, vl, inner, sizeof(inner), NULL) == DW_OK);
	CHECK(dw_json_get_uint64(inner, strlen(inner), "accountId", &acc) == DW_OK && acc == 42);
	CHECK(dw_json_get_string(inner, strlen(inner), "sessionId", s, sizeof(s), NULL) == DW_OK);
	CHECK_STR(s, SID);
	uint8_t back[16];
	CHECK(dw_json_get_string(inner, strlen(inner), "data1", s, sizeof(s), NULL) == DW_OK);
	CHECK(dw_base64_decode(s, strlen(s), back, sizeof(back)) == 16 && memcmp(back, d1, 16) == 0);

	CHECK(dw_psn_start_body("xyz", 42, SID, d1, d2, body, sizeof(body)) == -1);
	CHECK(dw_psn_start_body(DUID_A, 0, SID, d1, d2, body, sizeof(body)) == -1);
	CHECK(dw_psn_start_body(DUID_A, 42, "a\"b", d1, d2, body, sizeof(body)) == -1);
	CHECK(dw_psn_start_body(DUID_A, 42, SID, d1, d2, body, 64) == -1);
	CHECK(body[0] == '\0');

	char b64[16];
	uint64_t uid = 0;
	CHECK(dw_psn_account_id_from_user_id(0x0123456789ABCDEFull, b64, sizeof(b64)) == 12);
	CHECK(dw_psn_user_id_from_account_b64(b64, &uid) == DW_OK && uid == 0x0123456789ABCDEFull);
	CHECK(dw_psn_user_id_from_account_b64("", &uid) == DW_ERR_INVALID);
	CHECK(dw_psn_user_id_from_account_b64("AAAAAAAAAAA=", &uid) == DW_ERR_INVALID); /* zero */
}

/* customData1 finto: base64(base64(16 byte) + extra) */
static void make_cd1(const char *extra, char *out, size_t cap)
{
	uint8_t raw[16];
	char mid[64];
	for (int i = 0; i < 16; i++)
		raw[i] = (uint8_t)(0xA0 + i);
	int m = dw_base64_encode(raw, sizeof(raw), mid, sizeof(mid));
	strcat(mid, extra);
	dw_base64_encode((const uint8_t *)mid, (size_t)m + strlen(extra), out, cap);
}

TEST(test_psn_push)
{
	char cd1[96];
	make_cd1("", cd1, sizeof(cd1));
	CHECK(strlen(cd1) == 32);
	char msg[512];
	snprintf(msg, sizeof(msg),
	         "{\"dataType\":\"psn:sessionManager:sys:rps:customData1:updated\",\"to\":{\"onlineId\":\"x\"},"
	         "\"body\":{\"data\":{\"sessionId\":\"%s\",\"customData1\":\"%s\"}}}", SID, cd1);
	dw_psn_push_msg m;
	dw_psn_parse_push(msg, strlen(msg), &m);
	CHECK(m.kind == DW_PSN_PUSH_CUSTOM_DATA1);
	CHECK_STR(m.data_type, dw_psn_push_custom_data1);
	CHECK_STR(m.fields, "dataType, to, body");
	CHECK_STR(m.data_fields, "sessionId, customData1");
	CHECK(m.has_custom_data1 && m.custom_data1_len == 32);
	CHECK(m.has_session_id && strcmp(m.session_id, SID) == 0);
	uint8_t d[16];
	CHECK(dw_psn_decode_custom_data1(m.custom_data1, d) == DW_OK && d[0] == 0xA0 && d[15] == 0xAF);
	char cd1x[96];
	make_cd1("xyzw", cd1x, sizeof(cd1x)); /* 4 caratteri in più dopo il secondo livello */
	CHECK(dw_psn_decode_custom_data1(cd1x, d) == DW_OK && d[15] == 0xAF);
	CHECK(dw_psn_decode_custom_data1("QUJD", d) == DW_ERR_INVALID);
	CHECK(dw_psn_decode_custom_data1("!!!!", d) == DW_ERR_INVALID);

	snprintf(msg, sizeof(msg),
	         "{\"dataType\":\"%s\",\"body\":{\"data\":{\"members\":[{\"deviceUniqueId\":\"%s\"}]}}}",
	         dw_psn_push_member_created, DUID_B);
	dw_psn_parse_push(msg, strlen(msg), &m);
	CHECK(m.kind == DW_PSN_PUSH_MEMBER_CREATED && m.has_member_duid);
	CHECK(dw_psn_hex_id_equal(m.member_duid,
	                          "ffeeddccbbaa99887766554433221100ffeeddccbbaa99887766554433221100"));
	CHECK(!dw_psn_hex_id_equal(m.member_duid, DUID_A));
	CHECK(!dw_psn_hex_id_equal("", ""));

	dw_psn_parse_push(J("{\"dataType\":\"psn:sessionManager:sys:remotePlaySession:deleted\","
	                    "\"body\":{\"data\":{\"sessionId\":\"" SID "\"}}}"), &m);
	CHECK(m.kind == DW_PSN_PUSH_SESSION_DELETED && m.has_session_id);
	dw_psn_parse_push(J("{\"dataType\":\"foo:bar.baz\",\"n\":1}"), &m);
	CHECK(m.kind == DW_PSN_PUSH_OTHER && strcmp(m.data_type, "foo:bar.baz") == 0);
	dw_psn_parse_push(J("{\"dataType\":\"a b<c>\"}"), &m);
	CHECK(m.kind == DW_PSN_PUSH_OTHER && m.data_type[0] == '\0' && m.data_type_hidden);
	dw_psn_parse_push(J("{\"altro\":true}"), &m);
	CHECK(m.kind == DW_PSN_PUSH_OTHER && !m.data_type_hidden && m.data_type[0] == '\0');
	dw_psn_parse_push(J("\x01\x02 binario"), &m);
	CHECK(m.kind == DW_PSN_PUSH_NOT_JSON && m.fields[0] == '\0');
	CHECK_STR(dw_psn_push_kind_name(DW_PSN_PUSH_CUSTOM_DATA1), "customData1");

	/* nomi di campi che sembrano identificativi: non si mostrano */
	char list[160] = "a, 1234567890, deadbeefdeadbeefdeadbeef, ok_name, x y, b, !";
	dw_psn_sanitize_field_list(list);
	CHECK_STR(list, "a, (?), (?), ok_name, (?), b, ?");
	snprintf(msg, sizeof(msg), "{\"%s\":1,\"dataType\":\"x\"}", DUID_A);
	dw_psn_parse_push(msg, strlen(msg), &m);
	CHECK_STR(m.fields, "(?), dataType");
}
