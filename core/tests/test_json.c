/* SPDX-License-Identifier: AGPL-3.0-or-later */
#include "dw/json.h"
#include "dwtest.h"

#define J(s) s, sizeof(s) - 1

TEST(test_json_strings)
{
	/* la prima "b" è dentro un oggetto annidato: deve vincere quella di primo livello */
	static const char doc[] =
		"{ \"a\" : \"uno\", \"nested\": {\"b\": \"no\", \"arr\": [1, {\"b\":\"x\"}, \"]\"]},\n"
		"  \"b\":\"s\\u00ec \\\"q\\\" \\/ \\n\", \"emoji\":\"\\ud83d\\ude00\", \"nul\":\"a\\u0000b\" }";
	char out[64];
	size_t n = 0;
	CHECK(dw_json_get_string(J(doc), "a", out, sizeof(out), &n) == DW_OK);
	CHECK_STR(out, "uno");
	CHECK(n == 3);
	CHECK(dw_json_get_string(J(doc), "b", out, sizeof(out), NULL) == DW_OK);
	CHECK_STR(out, "s\xc3\xac \"q\" / \n");
	CHECK(dw_json_get_string(J(doc), "emoji", out, sizeof(out), NULL) == DW_OK);
	CHECK_STR(out, "\xf0\x9f\x98\x80");
	CHECK(dw_json_get_string(J(doc), "nul", out, sizeof(out), NULL) == DW_OK);
	CHECK_STR(out, "a\xef\xbf\xbd" "b"); /* niente NUL dentro le stringhe C */
	CHECK(dw_json_get_string(J(doc), "manca", out, sizeof(out), NULL) == DW_ERR_INVALID);
	CHECK(out[0] == '\0');
	CHECK(dw_json_get_string(J(doc), "nested", out, sizeof(out), NULL) == DW_ERR_INVALID);
	char small[3];
	CHECK(dw_json_get_string(J(doc), "a", small, sizeof(small), NULL) == DW_ERR_BUFFER);
	CHECK(small[0] == '\0' && small[1] == '\0');
	CHECK(dw_json_get_string(J("{}"), "a", out, sizeof(out), NULL) == DW_ERR_INVALID);
}

TEST(test_json_numbers)
{
	static const char doc[] =
		"{\"n\": 3599, \"neg\": -12, \"big\": 18446744073709551615, \"str\": \"1234567890123456789\","
		" \"f\": 1.5, \"e\": 1e3, \"t\": true, \"z\": null, \"over\": 18446744073709551616,"
		" \"min\": -9223372036854775808, \"s2\": \"12a\"}";
	int64_t v = 0;
	uint64_t u = 0;
	CHECK(dw_json_get_int64(J(doc), "n", &v) == DW_OK && v == 3599);
	CHECK(dw_json_get_int64(J(doc), "neg", &v) == DW_OK && v == -12);
	CHECK(dw_json_get_int64(J(doc), "min", &v) == DW_OK && v == INT64_MIN);
	CHECK(dw_json_get_int64(J(doc), "big", &v) == DW_ERR_INVALID);
	CHECK(dw_json_get_uint64(J(doc), "big", &u) == DW_OK && u == UINT64_MAX);
	CHECK(dw_json_get_uint64(J(doc), "str", &u) == DW_OK && u == 1234567890123456789ull);
	CHECK(dw_json_get_int64(J(doc), "f", &v) == DW_ERR_INVALID);
	CHECK(dw_json_get_int64(J(doc), "e", &v) == DW_ERR_INVALID);
	CHECK(dw_json_get_int64(J(doc), "t", &v) == DW_ERR_INVALID);
	CHECK(dw_json_get_int64(J(doc), "z", &v) == DW_ERR_INVALID);
	CHECK(dw_json_get_int64(J(doc), "s2", &v) == DW_ERR_INVALID);
	CHECK(dw_json_get_uint64(J(doc), "neg", &u) == DW_ERR_INVALID);
	CHECK(dw_json_get_uint64(J(doc), "over", &u) == DW_ERR_INVALID);
	CHECK(dw_json_get_int64(J(doc), "manca", &v) == DW_ERR_INVALID);
}

TEST(test_json_malformed)
{
	static const char *const bad[] = {
		"", "[]", "{", "{\"a\"}", "{\"a\":}", "{\"a\":\"x}", "{\"a\":1,}", "{\"a\":tru}",
		"{\"a\":\"\\q\"}", "{\"a\":\"ctl\x01\"}", "{\"a\":[1,2}", "{\"a\":1 \"b\":2}", "{\"a\":-}",
		"{\"a\":1.}", "{\"a\":\"\\u12g4\"}",
	};
	char out[16];
	for (size_t i = 0; i < DW_ARRAY_LEN(bad); i++) {
		CHECK(dw_json_get_string(bad[i], strlen(bad[i]), "zzz", out, sizeof(out), NULL) == DW_ERR_PARSE);
		CHECK(dw_json_list_keys(bad[i], strlen(bad[i]), out, sizeof(out)) == -1);
	}
	/* annidamento eccessivo */
	char deep[128];
	size_t n = 0;
	n += (size_t)snprintf(deep, sizeof(deep), "{\"a\":");
	for (int i = 0; i < 40; i++)
		deep[n++] = '[';
	for (int i = 0; i < 40; i++)
		deep[n++] = ']';
	deep[n++] = '}';
	deep[n] = '\0';
	CHECK(dw_json_get_string(deep, n, "zzz", out, sizeof(out), NULL) == DW_ERR_PARSE);
}

TEST(test_json_list_keys)
{
	char keys[64];
	CHECK(dw_json_list_keys(J("{\"access_token\":\"x\",\"expires_in\":3600,\"o\":{\"inner\":1}}"), keys,
	                        sizeof(keys)) == 3);
	CHECK_STR(keys, "access_token, expires_in, o");
	CHECK(dw_json_list_keys(J(" { } "), keys, sizeof(keys)) == 0);
	CHECK_STR(keys, "");
	char tiny[16];
	CHECK(dw_json_list_keys(J("{\"aaaaaaaa\":1,\"bbbbbbbb\":2}"), tiny, sizeof(tiny)) == 2);
	CHECK_STR(tiny, "aaaaaaaa...");
	CHECK(dw_json_list_keys(J("[1]"), keys, sizeof(keys)) == -1);
}

TEST(test_json_nested)
{
	static const char doc[] =
		"{ \"a\": {\"b\": [10, {\"c\": \"ok\"}, [\"x\", \"y\"]], \"s/t\": 1, \"m~n\": 2},"
		"  \"n\": \"123\", \"z\": null, \"e\": [] }";
	const char *v;
	size_t vl;
	char out[32];
	uint64_t u = 0;
	CHECK(dw_json_get_raw(J(doc), "e", &v, &vl) == DW_OK && vl == 2 && memcmp(v, "[]", 2) == 0);
	CHECK(dw_json_get_raw(J(doc), "a", &v, &vl) == DW_OK && dw_json_value_kind(v, vl) == 'o');
	CHECK(dw_json_get_raw(J(doc), "manca", &v, &vl) == DW_ERR_INVALID);
	CHECK(dw_json_list_keys(v, vl, out, sizeof(out)) == 3);
	CHECK_STR(out, "b, s/t, m~n");

	CHECK(dw_json_pointer(J(doc), "/a/b/1/c", &v, &vl) == DW_OK);
	CHECK(dw_json_value_string(v, vl, out, sizeof(out), NULL) == DW_OK);
	CHECK_STR(out, "ok");
	CHECK(dw_json_pointer(J(doc), "/a/b/0", &v, &vl) == DW_OK && dw_json_value_kind(v, vl) == 'n');
	CHECK(dw_json_value_uint64(v, vl, &u) == DW_OK && u == 10);
	CHECK(dw_json_pointer(J(doc), "/n", &v, &vl) == DW_OK && dw_json_value_uint64(v, vl, &u) == DW_OK &&
	      u == 123);
	CHECK(dw_json_pointer(J(doc), "/a/s~1t", &v, &vl) == DW_OK && vl == 1 && v[0] == '1');
	CHECK(dw_json_pointer(J(doc), "/a/m~0n", &v, &vl) == DW_OK && vl == 1 && v[0] == '2');
	CHECK(dw_json_pointer(J(doc), "/z", &v, &vl) == DW_OK && dw_json_value_kind(v, vl) == 'z');
	CHECK(dw_json_pointer(J(doc), "", &v, &vl) == DW_OK && v[0] == '{' && v[vl - 1] == '}');
	/* percorsi inesistenti o non validi */
	CHECK(dw_json_pointer(J(doc), "/a/b/3", &v, &vl) == DW_ERR_INVALID);
	CHECK(dw_json_pointer(J(doc), "/a/b/01", &v, &vl) == DW_ERR_INVALID);
	CHECK(dw_json_pointer(J(doc), "/a/b/x", &v, &vl) == DW_ERR_INVALID);
	CHECK(dw_json_pointer(J(doc), "/a/b/0/c", &v, &vl) == DW_ERR_INVALID);
	CHECK(dw_json_pointer(J(doc), "/a/~2", &v, &vl) == DW_ERR_INVALID);
	CHECK(dw_json_pointer(J(doc), "a", &v, &vl) == DW_ERR_INVALID);
	CHECK(dw_json_pointer(J(doc), "/manca", &v, &vl) == DW_ERR_INVALID);

	CHECK(dw_json_get_raw(J(doc), "a", &v, &vl) == DW_OK);
	const char *arr;
	size_t al;
	CHECK(dw_json_get_raw(v, vl, "b", &arr, &al) == DW_OK);
	CHECK(dw_json_array_len(arr, al) == 3);
	CHECK(dw_json_array_at(arr, al, 2, &v, &vl) == DW_OK && dw_json_value_kind(v, vl) == 'a');
	CHECK(dw_json_array_has_string(v, vl, "y") && !dw_json_array_has_string(v, vl, "w"));
	CHECK(!dw_json_array_has_string(arr, al, "ok")); /* stringhe solo di primo livello */
	CHECK(dw_json_array_at(arr, al, 3, &v, &vl) == DW_ERR_INVALID);
	CHECK(dw_json_array_at(arr, al, -1, &v, &vl) == DW_ERR_INVALID);
	CHECK(dw_json_array_len(J(" [ ] ")) == 0);
	CHECK(dw_json_array_len(J("[1,]")) == -1);
	CHECK(dw_json_array_len(J("{}")) == -1);
	CHECK(dw_json_value_string(J("12"), out, sizeof(out), NULL) == DW_ERR_INVALID);
	CHECK(dw_json_value_string(J("\"troppo lungo per il buffer\""), out, 8, NULL) == DW_ERR_BUFFER);
	CHECK(out[0] == '\0');
	CHECK(dw_json_value_uint64(J("-3"), &u) == DW_ERR_INVALID);
	CHECK(dw_json_value_kind(J("  ")) == 0 && dw_json_value_kind(J("true")) == 'b');
}
