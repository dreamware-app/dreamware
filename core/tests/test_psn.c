/* SPDX-License-Identifier: AGPL-3.0-or-later
 * Test dell'accesso PSN con dati FINTI (nessun token vero). */
#include "dw/http.h"
#include "dw/psn.h"
#include "dw/regist.h"
#include "dwtest.h"
#include "psn_oauth.h"

#include <stdlib.h>

#define J(s) s, sizeof(s) - 1

TEST(test_psn_duid)
{
	char a[DW_PSN_DUID_LEN + 1], b[DW_PSN_DUID_LEN + 1];
	CHECK(dw_psn_make_duid(a) == DW_OK);
	CHECK(dw_psn_make_duid(b) == DW_OK);
	CHECK(strlen(a) == DW_PSN_DUID_LEN);
	CHECK(strncmp(a, dw_psn_duid_prefix, strlen(dw_psn_duid_prefix)) == 0);
	CHECK(dw_psn_duid_valid(a) && dw_psn_duid_valid(b));
	CHECK(strcmp(a, b) != 0);
	b[DW_PSN_DUID_LEN - 1] = 'A'; /* solo esadecimale minuscolo */
	CHECK(!dw_psn_duid_valid(b));
	CHECK(!dw_psn_duid_valid(dw_psn_duid_prefix));
	CHECK(!dw_psn_duid_valid(NULL));
}

TEST(test_psn_url_encode)
{
	char out[64];
	CHECK(dw_psn_url_encode("a b:c/d~e_f.g-h", out, sizeof(out)) == 21);
	CHECK_STR(out, "a%20b%3Ac%2Fd~e_f.g-h");
	CHECK(dw_psn_url_encode("\xc3\xac+&=", out, sizeof(out)) == 15);
	CHECK_STR(out, "%C3%AC%2B%26%3D");
	CHECK(dw_psn_url_encode("", out, sizeof(out)) == 0);
	char tiny[4];
	CHECK(dw_psn_url_encode("a b", tiny, sizeof(tiny)) == -1);
	CHECK(tiny[0] == '\0');
}

/* "&nome=" + valore codificato, costruito qui per cercarlo nell'URL */
static bool has_param(const char *url, const char *name, const char *value)
{
	char enc[512], needle[600];
	if (dw_psn_url_encode(value, enc, sizeof(enc)) < 0)
		return false;
	snprintf(needle, sizeof(needle), "%s=%s", name, enc);
	const char *p = strstr(url, needle);
	if (!p)
		return false;
	char before = p > url ? p[-1] : '\0';
	char after = p[strlen(needle)];
	return (before == '?' || before == '&') && (after == '&' || after == '\0');
}

TEST(test_psn_authorize_url)
{
	char duid[DW_PSN_DUID_LEN + 1];
	char url[2048];
	CHECK(dw_psn_make_duid(duid) == DW_OK);
	int n = dw_psn_authorize_url(duid, url, sizeof(url));
	CHECK(n > 0 && (size_t)n == strlen(url));
	char base[256];
	snprintf(base, sizeof(base), "https://%s%s?", dw_psn_auth_host, dw_psn_authorize_path);
	CHECK(strncmp(url, base, strlen(base)) == 0);
	for (int i = 0; i < dw_psn_authorize_params_count; i++)
		CHECK(has_param(url, dw_psn_authorize_params[i].name, dw_psn_authorize_params[i].value));
	CHECK(has_param(url, "client_id", dw_psn_client_id));
	CHECK(has_param(url, "redirect_uri", dw_psn_redirect_uri));
	CHECK(has_param(url, "scope", dw_psn_scopes));
	CHECK(has_param(url, "duid", duid));
	CHECK(strchr(url, ' ') == NULL);
	CHECK(strstr(url, "%20") != NULL); /* gli scope sono separati da spazi codificati */
	char small[64];
	CHECK(dw_psn_authorize_url(duid, small, sizeof(small)) == -1);
	CHECK(small[0] == '\0');
	CHECK(dw_psn_authorize_url("1234", url, sizeof(url)) == -1);
}

TEST(test_psn_extract_code)
{
	char c[DW_PSN_CODE_MAX];
	CHECK(dw_psn_extract_code("https://example.invalid/redirect?code=v3.AbC123&cid=xyz", c, sizeof(c)) == DW_OK);
	CHECK_STR(c, "v3.AbC123");
	CHECK(dw_psn_extract_code("  v3.AbC123 \r\n", c, sizeof(c)) == DW_OK);
	CHECK_STR(c, "v3.AbC123");
	CHECK(dw_psn_extract_code("code=v3.XyZ", c, sizeof(c)) == DW_OK);
	CHECK_STR(c, "v3.XyZ");
	CHECK(dw_psn_extract_code("\"https://example.invalid/r?foo=1&code=v3.Ab%2BC#frammento\"", c, sizeof(c)) == DW_OK);
	CHECK_STR(c, "v3.Ab+C");
	CHECK(dw_psn_extract_code("https://example.invalid/r#code=abc", c, sizeof(c)) == DW_OK);
	CHECK_STR(c, "abc");

	CHECK(dw_psn_extract_code("https://example.invalid/r?error=access_denied", c, sizeof(c)) == DW_ERR_INVALID);
	CHECK(c[0] == '\0');
	CHECK(dw_psn_extract_code("https://example.invalid/r?xcode=1", c, sizeof(c)) == DW_ERR_INVALID);
	CHECK(dw_psn_extract_code("https://example.invalid/r?code=&x=1", c, sizeof(c)) == DW_ERR_INVALID);
	CHECK(dw_psn_extract_code("", c, sizeof(c)) == DW_ERR_INVALID);
	CHECK(dw_psn_extract_code("   \t ", c, sizeof(c)) == DW_ERR_INVALID);
	CHECK(dw_psn_extract_code("v3.Ab C", c, sizeof(c)) == DW_ERR_INVALID);
	CHECK(dw_psn_extract_code("ab%zz", c, sizeof(c)) == DW_ERR_INVALID);
	CHECK(dw_psn_extract_code("ab%2", c, sizeof(c)) == DW_ERR_INVALID);
	CHECK(dw_psn_extract_code("code=ab%0Acd", c, sizeof(c)) == DW_ERR_INVALID);
	CHECK(dw_psn_extract_code(NULL, c, sizeof(c)) == DW_ERR_INVALID);

	char lungo[700];
	memset(lungo, 'a', sizeof(lungo) - 1);
	lungo[sizeof(lungo) - 1] = '\0';
	CHECK(dw_psn_extract_code(lungo, c, sizeof(c)) == DW_ERR_BUFFER);
	char tiny[4];
	CHECK(dw_psn_extract_code("abcdef", tiny, sizeof(tiny)) == DW_ERR_BUFFER);
	CHECK(tiny[0] == '\0');

	dw_psn_code_shape s;
	dw_psn_code_shape_of("v3.AbC123", &s);
	CHECK(s.len == 9 && s.v3_prefix && s.upper && s.lower && s.digit && s.other);
	dw_psn_code_shape_of("abc", &s);
	CHECK(s.len == 3 && !s.v3_prefix && !s.upper && s.lower && !s.digit && !s.other);
}

TEST(test_psn_bodies)
{
	char b[1024];
	const char *start = "grant_type=authorization_code&code=v3.Ab%2BC%2F%3D&scope=";
	CHECK(dw_psn_body_from_code("v3.Ab+C/=", b, sizeof(b)) > 0);
	CHECK(strncmp(b, start, strlen(start)) == 0);
	CHECK(has_param(b, "scope", dw_psn_scopes));
	CHECK(has_param(b, "redirect_uri", dw_psn_redirect_uri));
	start = "grant_type=refresh_token&refresh_token=FINTO-123&scope=";
	CHECK(dw_psn_body_from_refresh("FINTO-123", b, sizeof(b)) > 0);
	CHECK(strncmp(b, start, strlen(start)) == 0);
	CHECK(has_param(b, "redirect_uri", dw_psn_redirect_uri));
	CHECK(dw_psn_body_from_code("", b, sizeof(b)) == -1);
	char tiny[16];
	CHECK(dw_psn_body_from_refresh("abc", tiny, sizeof(tiny)) == -1);
	CHECK(tiny[0] == '\0');

	/* Basic: base64 di "client_id:segreto" */
	char auth[128], pair[128];
	uint8_t dec[128];
	int n = dw_psn_basic_auth(auth, sizeof(auth));
	CHECK(n > 6 && strncmp(auth, "Basic ", 6) == 0);
	snprintf(pair, sizeof(pair), "%s:%s", dw_psn_client_id, dw_psn_client_secret);
	int dl = dw_base64_decode(auth + 6, strlen(auth + 6), dec, sizeof(dec));
	CHECK(dl == (int)strlen(pair) && memcmp(dec, pair, (size_t)dl) == 0);
	CHECK(dw_psn_basic_auth(auth, 20) == -1);
}

TEST(test_psn_token_response)
{
	dw_psn_token_response *r = (dw_psn_token_response *)calloc(1, sizeof(*r));
	if (!r) {
		CHECK(r != NULL);
		return;
	}
	static const char ok[] =
		"{\"access_token\":\"FINTO-ACCESS-0001\",\"token_type\":\"bearer\","
		"\"refresh_token\":\"FINTO-REFRESH-0001\",\"expires_in\":3599,"
		"\"scope\":\"psn:clientapp referenceDataService:countryConfig.read\","
		"\"refresh_token_expires_in\":\"863999\"}";
	CHECK(dw_psn_parse_token_response(J(ok), r) == DW_OK);
	CHECK_STR(r->access_token, "FINTO-ACCESS-0001");
	CHECK_STR(r->refresh_token, "FINTO-REFRESH-0001");
	CHECK_STR(r->token_type, "bearer");
	CHECK(r->expires_in == 3599);
	CHECK(r->refresh_expires_in == 863999);
	CHECK(r->n_fields == 6);
	CHECK_STR(r->fields, "access_token, token_type, refresh_token, expires_in, scope, refresh_token_expires_in");
	CHECK(r->error[0] == '\0' && r->error_code == -1);
	int req = 0;
	CHECK(dw_psn_scopes_granted(r->scope, &req) == 2 && req == 4);
	CHECK(dw_psn_scopes_granted(dw_psn_scopes, &req) == 4);
	CHECK(dw_psn_scopes_granted("psn:clientappX", &req) == 0);

	/* senza durate: -1 */
	CHECK(dw_psn_parse_token_response(J("{\"access_token\":\"A\",\"refresh_token\":\"R\"}"), r) == DW_OK);
	CHECK(r->expires_in == -1 && r->refresh_expires_in == -1);

	static const char err[] =
		"{\"error\":\"invalid_grant\",\"error_description\":\"Invalid refresh token\","
		"\"error_code\":4159,\"parameters\":[{\"name\":\"refresh_token\"}]}";
	CHECK(dw_psn_parse_token_response(J(err), r) == DW_OK);
	CHECK(r->access_token[0] == '\0' && r->refresh_token[0] == '\0');
	CHECK_STR(r->error, "invalid_grant");
	CHECK_STR(r->error_description, "Invalid refresh token");
	CHECK(r->error_code == 4159);
	CHECK_STR(r->fields, "error, error_description, error_code, parameters");

	CHECK(dw_psn_parse_token_response(J("{\"error_description\":\"a\\nb\\u00e8\"}"), r) == DW_OK);
	CHECK_STR(r->error_description, "a?b??"); /* solo ASCII stampabile */

	CHECK(dw_psn_parse_token_response(J("<html>Forbidden</html>"), r) == DW_ERR_PARSE);
	CHECK(dw_psn_parse_token_response(J("{\"access_token\":\"a b\",\"refresh_token\":\"R\"}"), r) == DW_ERR_INVALID);
	CHECK(r->access_token[0] == '\0' && r->refresh_token[0] == '\0');

	/* token più lungo del massimo */
	size_t cap = DW_PSN_TOKEN_MAX + 64;
	char *big = (char *)malloc(cap);
	if (big) {
		size_t n = (size_t)snprintf(big, cap, "{\"access_token\":\"");
		memset(big + n, 'x', DW_PSN_TOKEN_MAX);
		n += DW_PSN_TOKEN_MAX;
		n += (size_t)snprintf(big + n, cap - n, "\"}");
		CHECK(dw_psn_parse_token_response(big, n, r) == DW_ERR_BUFFER);
		CHECK(r->access_token[0] == '\0');
		free(big);
	}
	free(r);
}

TEST(test_psn_account_id)
{
	uint64_t uid = 0;
	CHECK(dw_psn_parse_user_id(J("{\"user_id\":\"1234567890123456789\",\"online_id\":\"finto\"}"), &uid) == DW_OK);
	CHECK(uid == 1234567890123456789ull);
	CHECK(dw_psn_parse_user_id(J("{\"user_id\":42}"), &uid) == DW_OK && uid == 42);
	CHECK(dw_psn_parse_user_id(J("{\"user_id\":0}"), &uid) == DW_ERR_INVALID);
	CHECK(dw_psn_parse_user_id(J("{\"user_id\":-5}"), &uid) == DW_ERR_INVALID);
	CHECK(dw_psn_parse_user_id(J("{}"), &uid) == DW_ERR_INVALID);
	CHECK(dw_psn_parse_user_id(J("non json"), &uid) == DW_ERR_PARSE);

	char acc[16];
	CHECK(dw_psn_account_id_from_user_id(1, acc, sizeof(acc)) == DW_PSN_ACCOUNT_B64_LEN);
	CHECK_STR(acc, "AQAAAAAAAAA=");
	CHECK(dw_psn_account_id_from_user_id(0x0123456789ABCDEFull, acc, sizeof(acc)) == 12);
	CHECK_STR(acc, "782riWdFIwE="); /* 8 byte little-endian: ef cd ab 89 67 45 23 01 */
	uint8_t raw[DW_PSN_ACCOUNT_ID_SIZE];
	CHECK(dw_account_id_parse(acc, raw) == DW_OK);
	CHECK(raw[0] == 0xEF && raw[7] == 0x01);
	char small[8];
	CHECK(dw_psn_account_id_from_user_id(1, small, sizeof(small)) == -1);
}

TEST(test_psn_token_file)
{
	dw_psn_tokens *a = (dw_psn_tokens *)calloc(1, sizeof(*a));
	dw_psn_tokens *b = (dw_psn_tokens *)calloc(1, sizeof(*b));
	char *text = (char *)malloc(2 * DW_PSN_TOKEN_MAX + 4096);
	if (!a || !b || !text) {
		CHECK(false);
		free(a);
		free(b);
		free(text);
		return;
	}
	size_t cap = 2 * DW_PSN_TOKEN_MAX + 4096;
	dw_strlcpy(a->access_token, "FINTO-A.1", sizeof(a->access_token));
	dw_strlcpy(a->refresh_token, "FINTO-R.2", sizeof(a->refresh_token));
	CHECK(dw_psn_make_duid(a->duid) == DW_OK);
	dw_strlcpy(a->scope, "psn:clientapp altro:scope", sizeof(a->scope));
	dw_strlcpy(a->account_id, "AQAAAAAAAAA=", sizeof(a->account_id));
	a->login_time = 1700000000;
	a->issued_time = 1700003600;
	a->expires_in = 3599;
	a->refresh_expires_in = -1;
	a->refresh_count = 2;
	a->rejected_time = 0;
	int n = dw_psn_tokens_to_text(a, text, cap);
	CHECK(n > 0 && text[0] == '#');
	CHECK(strstr(text, "\nrefresh_token=FINTO-R.2\n") != NULL);
	CHECK(dw_psn_tokens_from_text(text, (size_t)n, b) == DW_OK);
	CHECK_STR(b->access_token, a->access_token);
	CHECK_STR(b->refresh_token, a->refresh_token);
	CHECK_STR(b->duid, a->duid);
	CHECK_STR(b->scope, a->scope);
	CHECK_STR(b->account_id, a->account_id);
	CHECK(b->login_time == a->login_time && b->issued_time == a->issued_time);
	CHECK(b->expires_in == 3599 && b->refresh_expires_in == -1);
	CHECK(b->refresh_count == 2 && b->rejected_time == 0);

	/* CRLF, chiavi sconosciute, durate assenti */
	static const char crlf[] = "# commento\r\nrefresh_token=R1\r\naltro=1\r\nexpires_in=10\r\n";
	CHECK(dw_psn_tokens_from_text(J(crlf), b) == DW_OK);
	CHECK_STR(b->refresh_token, "R1");
	CHECK(b->expires_in == 10 && b->refresh_expires_in == -1 && b->access_token[0] == '\0');

	CHECK(dw_psn_tokens_from_text(J("access_token=A\n"), b) == DW_ERR_PARSE); /* manca il refresh */
	CHECK(dw_psn_tokens_from_text(J("refresh_token=R\nlogin_time=12a\n"), b) == DW_ERR_PARSE);
	CHECK(dw_psn_tokens_from_text(J("refresh_token=R R\n"), b) == DW_ERR_PARSE);
	CHECK(b->refresh_token[0] == '\0');

	dw_strlcpy(a->refresh_token, "riga\nspezzata", sizeof(a->refresh_token));
	CHECK(dw_psn_tokens_to_text(a, text, cap) == -1);
	dw_strlcpy(a->refresh_token, "R", sizeof(a->refresh_token));
	CHECK(dw_psn_tokens_to_text(a, text, 32) == -1);

	CHECK(dw_psn_secret_equal("abc", "abc"));
	CHECK(!dw_psn_secret_equal("abc", "abd"));
	CHECK(!dw_psn_secret_equal("abc", "ab"));
	CHECK(dw_psn_secret_equal("", ""));
	free(a);
	free(b);
	free(text);
}

TEST(test_http_dechunk)
{
	char buf[128];
	size_t n = 0;
	strcpy(buf, "4\r\nWiki\r\n5;ext=1\r\npedia\r\nE\r\n in\r\n\r\nchunks.\r\n0\r\n\r\n");
	CHECK(dw_http_dechunk(buf, strlen(buf), NULL, NULL) == DW_OK);
	CHECK(dw_http_dechunk(buf, strlen(buf), buf, &n) == DW_OK);
	CHECK(n == 23 && memcmp(buf, "Wikipedia in\r\n\r\nchunks.", 23) == 0);

	CHECK(dw_http_dechunk(J("4\r\nWik"), NULL, NULL) == DW_ERR_BUFFER);
	CHECK(dw_http_dechunk(J("4\r\nWiki\r\n"), NULL, NULL) == DW_ERR_BUFFER);
	CHECK(dw_http_dechunk(J("4\r\nWiki\r\n0\r\n"), NULL, NULL) == DW_ERR_BUFFER);
	CHECK(dw_http_dechunk(J("4\r\nWiki\r"), NULL, NULL) == DW_ERR_BUFFER);
	CHECK(dw_http_dechunk(J(""), NULL, NULL) == DW_ERR_BUFFER);
	CHECK(dw_http_dechunk(J("0\r\n\r\n"), NULL, &n) == DW_OK && n == 0);
	strcpy(buf, "3\nabc\n0\nX-Fine: 1\r\n\r\n");
	CHECK(dw_http_dechunk(buf, strlen(buf), buf, &n) == DW_OK && n == 3 && memcmp(buf, "abc", 3) == 0);
	CHECK(dw_http_dechunk(J("zz\r\n"), NULL, NULL) == DW_ERR_PARSE);
	CHECK(dw_http_dechunk(J("4x\r\nWiki\r\n0\r\n\r\n"), NULL, NULL) == DW_ERR_PARSE);
	CHECK(dw_http_dechunk(J("4\r\nWikiXX0\r\n\r\n"), NULL, NULL) == DW_ERR_PARSE);
	CHECK(dw_http_dechunk(J("FFFFFFFFF\r\n"), NULL, NULL) == DW_ERR_PARSE);
}
