/* SPDX-License-Identifier: AGPL-3.0-or-later */
#include "dw/psn.h"
#include "dw/crypto.h"
#include "dw/json.h"
#include "psn_oauth.h"

#include <mbedtls/platform_util.h>

#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void dw_psn_wipe(void *p, size_t len)
{
	if (p && len)
		mbedtls_platform_zeroize(p, len);
}

bool dw_psn_secret_equal(const char *a, const char *b)
{
	size_t la = strlen(a), lb = strlen(b);
	unsigned char diff = (unsigned char)(la != lb);
	size_t n = la < lb ? la : lb;
	for (size_t i = 0; i < n; i++)
		diff |= (unsigned char)(a[i] ^ b[i]);
	return diff == 0;
}

/* ------------------------------------------------------------ duid */

static bool is_lower_hex(char c) { return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'); }

dw_err dw_psn_make_duid(char out[DW_PSN_DUID_LEN + 1])
{
	uint8_t rnd[16];
	size_t pl = strlen(dw_psn_duid_prefix);
	if (pl + 2 * sizeof(rnd) != DW_PSN_DUID_LEN)
		return DW_ERR_INVALID;
	if (dw_random_bytes(rnd, sizeof(rnd)) != DW_OK)
		return DW_ERR_CRYPTO;
	memcpy(out, dw_psn_duid_prefix, pl);
	dw_hex_encode(rnd, sizeof(rnd), out + pl, DW_PSN_DUID_LEN + 1 - pl);
	return DW_OK;
}

bool dw_psn_duid_valid(const char *duid)
{
	size_t pl = strlen(dw_psn_duid_prefix);
	if (!duid || strlen(duid) != DW_PSN_DUID_LEN || strncmp(duid, dw_psn_duid_prefix, pl) != 0)
		return false;
	for (size_t i = pl; i < DW_PSN_DUID_LEN; i++)
		if (!is_lower_hex(duid[i]))
			return false;
	return true;
}

/* ------------------------------------------------------------ URL e corpi */

int dw_psn_url_encode(const char *in, char *out, size_t cap)
{
	static const char hexd[] = "0123456789ABCDEF";
	if (!out || cap == 0)
		return -1;
	size_t o = 0;
	for (const unsigned char *p = (const unsigned char *)in; *p; p++) {
		unsigned char c = *p;
		bool keep = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') ||
		            c == '-' || c == '.' || c == '_' || c == '~';
		size_t need = keep ? 1 : 3;
		if (o + need >= cap) {
			out[0] = '\0';
			return -1;
		}
		if (keep) {
			out[o++] = (char)c;
		} else {
			out[o++] = '%';
			out[o++] = hexd[c >> 4];
			out[o++] = hexd[c & 15];
		}
	}
	out[o] = '\0';
	return (int)o;
}

/* Costruzione di stringhe con controllo della capienza. */
typedef struct {
	char *out;
	size_t cap;
	size_t len;
	bool err;
} sbuf;

static void sb_raw(sbuf *b, const char *s)
{
	size_t n = strlen(s);
	if (b->err || b->len + n >= b->cap) {
		b->err = true;
		return;
	}
	memcpy(b->out + b->len, s, n + 1);
	b->len += n;
}

static void sb_enc(sbuf *b, const char *s)
{
	if (b->err)
		return;
	int n = dw_psn_url_encode(s, b->out + b->len, b->cap - b->len);
	if (n < 0)
		b->err = true;
	else
		b->len += (size_t)n;
}

static void sb_param(sbuf *b, const char *name, const char *value)
{
	if (b->len > 0 && b->out[b->len - 1] != '?')
		sb_raw(b, "&");
	sb_enc(b, name);
	sb_raw(b, "=");
	sb_enc(b, value);
}

static int sb_done(sbuf *b)
{
	if (b->err) {
		dw_psn_wipe(b->out, b->cap);
		return -1;
	}
	return (int)b->len;
}

int dw_psn_authorize_url(const char *duid, char *out, size_t cap)
{
	if (!out || cap == 0 || !dw_psn_duid_valid(duid))
		return -1;
	out[0] = '\0';
	sbuf b = {out, cap, 0, false};
	sb_raw(&b, "https://");
	sb_raw(&b, dw_psn_auth_host);
	sb_raw(&b, dw_psn_authorize_path);
	sb_raw(&b, "?");
	for (int i = 0; i < dw_psn_authorize_params_count; i++)
		sb_param(&b, dw_psn_authorize_params[i].name, dw_psn_authorize_params[i].value);
	sb_param(&b, "client_id", dw_psn_client_id);
	sb_param(&b, "redirect_uri", dw_psn_redirect_uri);
	sb_param(&b, "scope", dw_psn_scopes);
	sb_param(&b, "duid", duid);
	return sb_done(&b);
}

static int form_body(const char *grant, const char *secret_name, const char *secret, char *out,
                     size_t cap)
{
	if (!out || cap == 0 || !secret || !secret[0])
		return -1;
	out[0] = '\0';
	sbuf b = {out, cap, 0, false};
	sb_param(&b, "grant_type", grant);
	sb_param(&b, secret_name, secret);
	sb_param(&b, "scope", dw_psn_scopes);
	sb_param(&b, "redirect_uri", dw_psn_redirect_uri);
	return sb_done(&b);
}

int dw_psn_body_from_code(const char *code, char *out, size_t cap)
{
	return form_body("authorization_code", "code", code, out, cap);
}

int dw_psn_body_from_refresh(const char *refresh_token, char *out, size_t cap)
{
	return form_body("refresh_token", "refresh_token", refresh_token, out, cap);
}

int dw_psn_basic_auth(char *out, size_t cap)
{
	char pair[128];
	int n = snprintf(pair, sizeof(pair), "%s:%s", dw_psn_client_id, dw_psn_client_secret);
	if (n < 0 || (size_t)n >= sizeof(pair) || cap < 7)
		return -1;
	memcpy(out, "Basic ", 6);
	int m = dw_base64_encode((const uint8_t *)pair, (size_t)n, out + 6, cap - 6);
	dw_psn_wipe(pair, sizeof(pair));
	if (m < 0) {
		out[0] = '\0';
		return -1;
	}
	return 6 + m;
}

/* ------------------------------------------------------------ codice incollato */

static int hexval(char c)
{
	if (c >= '0' && c <= '9')
		return c - '0';
	if (c >= 'a' && c <= 'f')
		return c - 'a' + 10;
	if (c >= 'A' && c <= 'F')
		return c - 'A' + 10;
	return -1;
}

static bool is_trim(char c) { return c && strchr(" \t\r\n\"'<>", c) != NULL; }

static bool span_has(const char *s, const char *e, const char *needle)
{
	size_t n = strlen(needle);
	for (const char *p = s; p + n <= e; p++)
		if (memcmp(p, needle, n) == 0)
			return true;
	return false;
}

dw_err dw_psn_extract_code(const char *input, char *code, size_t cap)
{
	if (!code || cap == 0)
		return DW_ERR_BUFFER;
	code[0] = '\0';
	if (!input)
		return DW_ERR_INVALID;
	const char *s = input, *e = input + strlen(input);
	while (s < e && is_trim(*s))
		s++;
	while (e > s && is_trim(e[-1]))
		e--;
	if (s == e)
		return DW_ERR_INVALID;

	/* "code=..." all'inizio, oppure dopo ? & # in un URL */
	const char *v = NULL;
	if (e - s >= 5 && memcmp(s, "code=", 5) == 0) {
		v = s + 5;
	} else {
		for (const char *p = s; p + 6 <= e; p++) {
			if ((*p == '?' || *p == '&' || *p == '#') && memcmp(p + 1, "code=", 5) == 0) {
				v = p + 6;
				break;
			}
		}
	}
	const char *ve;
	if (v) {
		ve = v;
		while (ve < e && *ve != '&' && *ve != '#')
			ve++;
	} else {
		/* niente "code=": deve essere il solo codice, non un URL senza codice */
		if (span_has(s, e, "://") || memchr(s, '?', (size_t)(e - s)) || memchr(s, '=', (size_t)(e - s)))
			return DW_ERR_INVALID;
		v = s;
		ve = e;
	}

	size_t o = 0;
	for (const char *p = v; p < ve; p++) {
		int c = (unsigned char)*p;
		if (c == '%') {
			int hi = ve - p >= 3 ? hexval(p[1]) : -1;
			int lo = ve - p >= 3 ? hexval(p[2]) : -1;
			if (hi < 0 || lo < 0)
				goto invalid;
			c = (hi << 4) | lo;
			p += 2;
		}
		if (c <= 0x20 || c >= 0x7f)
			goto invalid;
		if (o + 1 >= cap || o + 1 >= DW_PSN_CODE_MAX) {
			dw_psn_wipe(code, cap);
			return DW_ERR_BUFFER;
		}
		code[o++] = (char)c;
	}
	if (o == 0)
		goto invalid;
	code[o] = '\0';
	return DW_OK;

invalid:
	dw_psn_wipe(code, cap);
	return DW_ERR_INVALID;
}

void dw_psn_code_shape_of(const char *code, dw_psn_code_shape *out)
{
	memset(out, 0, sizeof(*out));
	out->len = strlen(code);
	out->v3_prefix = strncmp(code, "v3.", 3) == 0;
	for (const char *p = code; *p; p++) {
		char c = *p;
		if (c >= 'A' && c <= 'Z')
			out->upper = true;
		else if (c >= 'a' && c <= 'z')
			out->lower = true;
		else if (c >= '0' && c <= '9')
			out->digit = true;
		else
			out->other = true;
	}
}

/* ------------------------------------------------------------ risposte */

static bool token_chars_ok(const char *t)
{
	for (const unsigned char *p = (const unsigned char *)t; *p; p++)
		if (*p <= 0x20 || *p >= 0x7f)
			return false;
	return true;
}

static void printable_only(char *s)
{
	for (; *s; s++)
		if ((unsigned char)*s < 0x20 || (unsigned char)*s >= 0x7f)
			*s = '?';
}

dw_err dw_psn_parse_token_response(const char *json, size_t len, dw_psn_token_response *out)
{
	memset(out, 0, sizeof(*out));
	out->expires_in = -1;
	out->refresh_expires_in = -1;
	out->error_code = -1;
	int nk = dw_json_list_keys(json, len, out->fields, sizeof(out->fields));
	if (nk < 0)
		return DW_ERR_PARSE;
	out->n_fields = nk;
	printable_only(out->fields); /* i nomi dei campi si stampano: niente caratteri di controllo */

	dw_err e = dw_json_get_string(json, len, "access_token", out->access_token,
	                              sizeof(out->access_token), NULL);
	dw_err e2 = dw_json_get_string(json, len, "refresh_token", out->refresh_token,
	                               sizeof(out->refresh_token), NULL);
	if (e == DW_ERR_BUFFER || e2 == DW_ERR_BUFFER || !token_chars_ok(out->access_token) ||
	    !token_chars_ok(out->refresh_token)) {
		dw_err r = (e == DW_ERR_BUFFER || e2 == DW_ERR_BUFFER) ? DW_ERR_BUFFER : DW_ERR_INVALID;
		dw_psn_wipe(out, sizeof(*out));
		return r;
	}
	dw_json_get_string(json, len, "token_type", out->token_type, sizeof(out->token_type), NULL);
	dw_json_get_string(json, len, "scope", out->scope, sizeof(out->scope), NULL);
	printable_only(out->token_type);
	printable_only(out->scope);
	int64_t v;
	if (dw_json_get_int64(json, len, "expires_in", &v) == DW_OK && v >= 0)
		out->expires_in = v;
	if (dw_json_get_int64(json, len, "refresh_token_expires_in", &v) == DW_OK && v >= 0)
		out->refresh_expires_in = v;
	dw_json_get_string(json, len, "error", out->error, sizeof(out->error), NULL);
	printable_only(out->error);
	if (dw_json_get_string(json, len, "error_description", out->error_description,
	                       sizeof(out->error_description), NULL) == DW_ERR_BUFFER)
		dw_strlcpy(out->error_description, "(testo troppo lungo)", sizeof(out->error_description));
	printable_only(out->error_description);
	if (dw_json_get_int64(json, len, "error_code", &v) == DW_OK)
		out->error_code = v;
	return DW_OK;
}

dw_err dw_psn_parse_user_id(const char *json, size_t len, uint64_t *user_id)
{
	uint64_t v = 0;
	dw_err e = dw_json_get_uint64(json, len, "user_id", &v);
	if (e != DW_OK)
		return e;
	if (v == 0)
		return DW_ERR_INVALID;
	*user_id = v;
	return DW_OK;
}

int dw_psn_account_id_from_user_id(uint64_t user_id, char *out, size_t cap)
{
	uint8_t b[8];
	for (int i = 0; i < 8; i++)
		b[i] = (uint8_t)(user_id >> (8 * i));
	return dw_base64_encode(b, sizeof(b), out, cap);
}

static bool has_word(const char *list, const char *word, size_t wl)
{
	const char *p = list;
	while (*p) {
		while (*p == ' ')
			p++;
		const char *q = p;
		while (*q && *q != ' ')
			q++;
		if ((size_t)(q - p) == wl && memcmp(p, word, wl) == 0)
			return true;
		p = q;
	}
	return false;
}

int dw_psn_scopes_granted(const char *granted, int *requested)
{
	int req = 0, ok = 0;
	const char *p = dw_psn_scopes;
	while (*p) {
		while (*p == ' ')
			p++;
		const char *q = p;
		while (*q && *q != ' ')
			q++;
		if (q > p) {
			req++;
			if (granted && has_word(granted, p, (size_t)(q - p)))
				ok++;
		}
		p = q;
	}
	if (requested)
		*requested = req;
	return ok;
}

/* ------------------------------------------------------------ file dei token */

static bool line_safe(const char *s) { return strpbrk(s, "\r\n") == NULL; }

int dw_psn_tokens_to_text(const dw_psn_tokens *t, char *out, size_t cap)
{
	if (!line_safe(t->access_token) || !line_safe(t->refresh_token) || !line_safe(t->duid) ||
	    !line_safe(t->scope) || !line_safe(t->account_id))
		return -1;
	int n = snprintf(out, cap,
	                 "# Dreamware - token PSN di sviluppo (SEGRETI: non condividere, non pubblicare)\n"
	                 "# Scritto da 'dwcli psn-login' e 'dwcli psn-refresh'. Orari in secondi Unix.\n"
	                 "duid=%s\n"
	                 "account_id=%s\n"
	                 "scope=%s\n"
	                 "login_time=%" PRId64 "\n"
	                 "issued_time=%" PRId64 "\n"
	                 "expires_in=%" PRId64 "\n"
	                 "refresh_expires_in=%" PRId64 "\n"
	                 "refresh_count=%" PRId64 "\n"
	                 "rejected_time=%" PRId64 "\n"
	                 "access_token=%s\n"
	                 "refresh_token=%s\n",
	                 t->duid, t->account_id, t->scope, t->login_time, t->issued_time, t->expires_in,
	                 t->refresh_expires_in, t->refresh_count, t->rejected_time, t->access_token,
	                 t->refresh_token);
	if (n < 0 || (size_t)n >= cap) {
		dw_psn_wipe(out, cap);
		return -1;
	}
	return n;
}

static bool parse_i64(const char *s, int64_t *out)
{
	char *end = NULL;
	long long v = strtoll(s, &end, 10);
	if (!*s || !end || *end != '\0')
		return false;
	*out = (int64_t)v;
	return true;
}

dw_err dw_psn_tokens_from_text(const char *text, size_t len, dw_psn_tokens *t)
{
	memset(t, 0, sizeof(*t));
	t->expires_in = -1;
	t->refresh_expires_in = -1;
	const struct {
		const char *key;
		char *dst;
		size_t cap;
	} strs[] = {
		{"access_token", t->access_token, sizeof(t->access_token)},
		{"refresh_token", t->refresh_token, sizeof(t->refresh_token)},
		{"duid", t->duid, sizeof(t->duid)},
		{"scope", t->scope, sizeof(t->scope)},
		{"account_id", t->account_id, sizeof(t->account_id)},
	};
	const struct {
		const char *key;
		int64_t *dst;
	} ints[] = {
		{"login_time", &t->login_time},       {"issued_time", &t->issued_time},
		{"expires_in", &t->expires_in},       {"refresh_expires_in", &t->refresh_expires_in},
		{"refresh_count", &t->refresh_count}, {"rejected_time", &t->rejected_time},
	};
	const char *p = text, *end = text + len;
	while (p < end) {
		const char *le = memchr(p, '\n', (size_t)(end - p));
		if (!le)
			le = end;
		const char *eq = memchr(p, '=', (size_t)(le - p));
		if (*p != '#' && eq) {
			const char *vs = eq + 1, *ve = le;
			while (ve > vs && (ve[-1] == '\r' || ve[-1] == ' '))
				ve--;
			size_t kl = (size_t)(eq - p), vl = (size_t)(ve - vs);
			bool known = false;
			for (size_t i = 0; i < DW_ARRAY_LEN(strs) && !known; i++) {
				if (strlen(strs[i].key) == kl && memcmp(p, strs[i].key, kl) == 0) {
					known = true;
					if (vl >= strs[i].cap)
						goto bad;
					memcpy(strs[i].dst, vs, vl);
					strs[i].dst[vl] = '\0';
				}
			}
			for (size_t i = 0; i < DW_ARRAY_LEN(ints) && !known; i++) {
				if (strlen(ints[i].key) == kl && memcmp(p, ints[i].key, kl) == 0) {
					char num[32];
					known = true;
					if (vl >= sizeof(num))
						goto bad;
					memcpy(num, vs, vl);
					num[vl] = '\0';
					if (!parse_i64(num, ints[i].dst))
						goto bad;
				}
			}
		}
		p = le < end ? le + 1 : end;
	}
	if (!t->refresh_token[0] || !token_chars_ok(t->refresh_token) ||
	    !token_chars_ok(t->access_token))
		goto bad;
	return DW_OK;

bad:
	dw_psn_wipe(t, sizeof(*t));
	return DW_ERR_PARSE;
}
