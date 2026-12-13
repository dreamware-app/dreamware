/* SPDX-License-Identifier: AGPL-3.0-or-later */
#include "dw/json.h"

#include <string.h>

#define JSON_MAX_DEPTH 32
#define JSON_KEY_MAX 128

typedef struct {
	const char *p;
	const char *end;
} jreader;

/* Uscita con controllo della capienza; con out == NULL si conta soltanto. */
typedef struct {
	char *out;
	size_t cap;
	size_t len;
	bool overflow;
} jsink;

static void sink_put(jsink *s, char c)
{
	if (s->out) {
		if (s->len + 1 < s->cap)
			s->out[s->len] = c;
		else
			s->overflow = true;
	}
	s->len++;
}

static void sink_finish(jsink *s)
{
	if (s->out && s->cap > 0)
		s->out[s->overflow ? s->cap - 1 : s->len] = '\0';
}

static void sink_utf8(jsink *s, unsigned cp)
{
	if (cp < 0x80) {
		sink_put(s, (char)cp);
	} else if (cp < 0x800) {
		sink_put(s, (char)(0xC0 | (cp >> 6)));
		sink_put(s, (char)(0x80 | (cp & 0x3F)));
	} else if (cp < 0x10000) {
		sink_put(s, (char)(0xE0 | (cp >> 12)));
		sink_put(s, (char)(0x80 | ((cp >> 6) & 0x3F)));
		sink_put(s, (char)(0x80 | (cp & 0x3F)));
	} else {
		sink_put(s, (char)(0xF0 | (cp >> 18)));
		sink_put(s, (char)(0x80 | ((cp >> 12) & 0x3F)));
		sink_put(s, (char)(0x80 | ((cp >> 6) & 0x3F)));
		sink_put(s, (char)(0x80 | (cp & 0x3F)));
	}
}

static void skip_ws(jreader *r)
{
	while (r->p < r->end && (*r->p == ' ' || *r->p == '\t' || *r->p == '\n' || *r->p == '\r'))
		r->p++;
}

static int hex4(const char *p, const char *end, unsigned *out)
{
	if (end - p < 4)
		return -1;
	unsigned v = 0;
	for (int i = 0; i < 4; i++) {
		char c = p[i];
		unsigned d;
		if (c >= '0' && c <= '9')
			d = (unsigned)(c - '0');
		else if (c >= 'a' && c <= 'f')
			d = (unsigned)(c - 'a' + 10);
		else if (c >= 'A' && c <= 'F')
			d = (unsigned)(c - 'A' + 10);
		else
			return -1;
		v = (v << 4) | d;
	}
	*out = v;
	return 0;
}

/* Legge una stringa (r->p sulle virgolette). Con s == NULL la valida e basta. */
static dw_err read_string(jreader *r, jsink *s)
{
	if (r->p >= r->end || *r->p != '"')
		return DW_ERR_PARSE;
	r->p++;
	while (r->p < r->end) {
		unsigned char c = (unsigned char)*r->p++;
		if (c == '"')
			return DW_OK;
		if (c < 0x20)
			return DW_ERR_PARSE; /* caratteri di controllo non ammessi dentro le stringhe */
		if (c != '\\') {
			if (s)
				sink_put(s, (char)c);
			continue;
		}
		if (r->p >= r->end)
			return DW_ERR_PARSE;
		char e = *r->p++;
		unsigned cp;
		switch (e) {
		case '"': cp = '"'; break;
		case '\\': cp = '\\'; break;
		case '/': cp = '/'; break;
		case 'b': cp = '\b'; break;
		case 'f': cp = '\f'; break;
		case 'n': cp = '\n'; break;
		case 'r': cp = '\r'; break;
		case 't': cp = '\t'; break;
		case 'u':
			if (hex4(r->p, r->end, &cp) != 0)
				return DW_ERR_PARSE;
			r->p += 4;
			if (cp >= 0xD800 && cp <= 0xDBFF) {
				unsigned lo = 0;
				if (r->end - r->p >= 6 && r->p[0] == '\\' && r->p[1] == 'u' &&
				    hex4(r->p + 2, r->end, &lo) == 0 && lo >= 0xDC00 && lo <= 0xDFFF) {
					r->p += 6;
					cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00);
				} else {
					cp = 0xFFFD; /* surrogato isolato: carattere di sostituzione */
				}
			} else if ((cp >= 0xDC00 && cp <= 0xDFFF) || cp == 0) {
				cp = 0xFFFD; /* niente NUL dentro le stringhe C */
			}
			break;
		default:
			return DW_ERR_PARSE;
		}
		if (s)
			sink_utf8(s, cp);
	}
	return DW_ERR_PARSE; /* stringa non chiusa */
}

static bool is_digit(char c) { return c >= '0' && c <= '9'; }

static dw_err skip_number(jreader *r)
{
	const char *p = r->p, *d;
	if (p < r->end && *p == '-')
		p++;
	d = p;
	while (p < r->end && is_digit(*p))
		p++;
	if (p == d)
		return DW_ERR_PARSE;
	if (p < r->end && *p == '.') {
		d = ++p;
		while (p < r->end && is_digit(*p))
			p++;
		if (p == d)
			return DW_ERR_PARSE;
	}
	if (p < r->end && (*p == 'e' || *p == 'E')) {
		p++;
		if (p < r->end && (*p == '+' || *p == '-'))
			p++;
		d = p;
		while (p < r->end && is_digit(*p))
			p++;
		if (p == d)
			return DW_ERR_PARSE;
	}
	r->p = p;
	return DW_OK;
}

static dw_err skip_literal(jreader *r, const char *lit)
{
	size_t n = strlen(lit);
	if ((size_t)(r->end - r->p) < n || memcmp(r->p, lit, n) != 0)
		return DW_ERR_PARSE;
	r->p += n;
	return DW_OK;
}

static dw_err skip_value(jreader *r, int depth)
{
	if (depth > JSON_MAX_DEPTH)
		return DW_ERR_PARSE;
	skip_ws(r);
	if (r->p >= r->end)
		return DW_ERR_PARSE;
	switch (*r->p) {
	case '"':
		return read_string(r, NULL);
	case '{':
	case '[': {
		const char close = *r->p == '{' ? '}' : ']';
		const bool is_obj = close == '}';
		r->p++;
		skip_ws(r);
		if (r->p < r->end && *r->p == close) {
			r->p++;
			return DW_OK;
		}
		while (true) {
			dw_err e;
			if (is_obj) {
				skip_ws(r);
				if ((e = read_string(r, NULL)) != DW_OK)
					return e;
				skip_ws(r);
				if (r->p >= r->end || *r->p != ':')
					return DW_ERR_PARSE;
				r->p++;
			}
			if ((e = skip_value(r, depth + 1)) != DW_OK)
				return e;
			skip_ws(r);
			if (r->p >= r->end)
				return DW_ERR_PARSE;
			if (*r->p == ',') {
				r->p++;
				continue;
			}
			if (*r->p == close) {
				r->p++;
				return DW_OK;
			}
			return DW_ERR_PARSE;
		}
	}
	case 't':
		return skip_literal(r, "true");
	case 'f':
		return skip_literal(r, "false");
	case 'n':
		return skip_literal(r, "null");
	default:
		return skip_number(r);
	}
}

/* Visita i campi di primo livello. Se visit ritorna true ci si ferma con r->p
 * all'inizio del valore e si ritorna DW_OK; se l'oggetto finisce senza fermarsi si
 * ritorna DW_ERR_INVALID; DW_ERR_PARSE se il testo non è valido. */
typedef bool (*member_visit)(const char *key, bool key_truncated, void *user);

static dw_err for_each_member(const char *json, size_t len, member_visit visit, void *user,
                              jreader *r)
{
	r->p = json;
	r->end = json + len;
	skip_ws(r);
	if (r->p >= r->end || *r->p != '{')
		return DW_ERR_PARSE;
	r->p++;
	skip_ws(r);
	if (r->p < r->end && *r->p == '}')
		return DW_ERR_INVALID;
	while (true) {
		char key[JSON_KEY_MAX];
		jsink ks = {key, sizeof(key), 0, false};
		skip_ws(r);
		dw_err e = read_string(r, &ks);
		sink_finish(&ks);
		if (e != DW_OK)
			return e;
		skip_ws(r);
		if (r->p >= r->end || *r->p != ':')
			return DW_ERR_PARSE;
		r->p++;
		skip_ws(r);
		if (visit(key, ks.overflow, user))
			return DW_OK;
		if ((e = skip_value(r, 1)) != DW_OK)
			return e;
		skip_ws(r);
		if (r->p >= r->end)
			return DW_ERR_PARSE;
		if (*r->p == ',') {
			r->p++;
			continue;
		}
		if (*r->p == '}')
			return DW_ERR_INVALID;
		return DW_ERR_PARSE;
	}
}

static bool match_key(const char *key, bool key_truncated, void *user)
{
	return !key_truncated && strcmp(key, (const char *)user) == 0;
}

dw_err dw_json_get_string(const char *json, size_t len, const char *key, char *out, size_t cap,
                          size_t *out_len)
{
	if (!out || cap == 0)
		return DW_ERR_BUFFER;
	out[0] = '\0';
	if (out_len)
		*out_len = 0;
	jreader r;
	dw_err e = for_each_member(json, len, match_key, (void *)key, &r);
	if (e != DW_OK)
		return e;
	if (r.p >= r.end || *r.p != '"')
		return DW_ERR_INVALID;
	jsink s = {out, cap, 0, false};
	e = read_string(&r, &s);
	sink_finish(&s);
	if (e == DW_OK && s.overflow)
		e = DW_ERR_BUFFER;
	if (e != DW_OK) {
		memset(out, 0, cap); /* niente pezzi di valore (può essere un segreto) */
		return e;
	}
	if (out_len)
		*out_len = s.len;
	return DW_OK;
}

/* Intero, anche tra virgolette. mag = valore assoluto. */
static dw_err read_integer(jreader *r, bool *neg, uint64_t *mag)
{
	bool quoted = false;
	if (r->p < r->end && *r->p == '"') {
		quoted = true;
		r->p++;
	}
	*neg = false;
	if (r->p < r->end && *r->p == '-') {
		*neg = true;
		r->p++;
	}
	uint64_t v = 0;
	int digits = 0;
	while (r->p < r->end && is_digit(*r->p)) {
		unsigned d = (unsigned)(*r->p - '0');
		if (v > (UINT64_MAX - d) / 10u)
			return DW_ERR_INVALID; /* troppo grande */
		v = v * 10u + d;
		digits++;
		r->p++;
	}
	if (digits == 0)
		return DW_ERR_INVALID;
	if (quoted) {
		if (r->p >= r->end || *r->p != '"')
			return DW_ERR_INVALID;
		r->p++;
	} else if (r->p < r->end && (*r->p == '.' || *r->p == 'e' || *r->p == 'E')) {
		return DW_ERR_INVALID;
	}
	*mag = v;
	return DW_OK;
}

static dw_err find_integer(const char *json, size_t len, const char *key, bool *neg, uint64_t *mag)
{
	jreader r;
	dw_err e = for_each_member(json, len, match_key, (void *)key, &r);
	if (e != DW_OK)
		return e;
	return read_integer(&r, neg, mag);
}

dw_err dw_json_get_int64(const char *json, size_t len, const char *key, int64_t *out)
{
	bool neg;
	uint64_t mag;
	dw_err e = find_integer(json, len, key, &neg, &mag);
	if (e != DW_OK)
		return e;
	if (neg) {
		if (mag > (uint64_t)INT64_MAX + 1u)
			return DW_ERR_INVALID;
		*out = mag == (uint64_t)INT64_MAX + 1u ? INT64_MIN : -(int64_t)mag;
	} else {
		if (mag > (uint64_t)INT64_MAX)
			return DW_ERR_INVALID;
		*out = (int64_t)mag;
	}
	return DW_OK;
}

dw_err dw_json_get_uint64(const char *json, size_t len, const char *key, uint64_t *out)
{
	bool neg;
	uint64_t mag;
	dw_err e = find_integer(json, len, key, &neg, &mag);
	if (e != DW_OK)
		return e;
	if (neg && mag != 0)
		return DW_ERR_INVALID;
	*out = mag;
	return DW_OK;
}

typedef struct {
	char *out;
	size_t cap;
	size_t len;
	int count;
	bool truncated;
} key_list;

static bool add_key(const char *key, bool key_truncated, void *user)
{
	key_list *kl = (key_list *)user;
	(void)key_truncated;
	kl->count++;
	if (kl->truncated || !kl->out)
		return false;
	const char *sep = kl->count > 1 ? ", " : "";
	size_t need = strlen(sep) + strlen(key);
	/* si tiene sempre posto per "..." e il NUL */
	if (kl->len + need + 4 > kl->cap) {
		kl->truncated = true;
		return false;
	}
	memcpy(kl->out + kl->len, sep, strlen(sep));
	kl->len += strlen(sep);
	memcpy(kl->out + kl->len, key, strlen(key));
	kl->len += strlen(key);
	kl->out[kl->len] = '\0';
	return false;
}

int dw_json_list_keys(const char *json, size_t len, char *out, size_t cap)
{
	key_list kl = {cap >= 4 ? out : NULL, cap, 0, 0, false};
	if (out && cap > 0)
		out[0] = '\0';
	jreader r;
	dw_err e = for_each_member(json, len, add_key, &kl, &r);
	if (e == DW_ERR_PARSE)
		return -1;
	if (kl.truncated && kl.out) {
		memcpy(kl.out + kl.len, "...", 4);
	}
	return kl.count;
}

/* ------------------------------------------------------------ valori annidati */

dw_err dw_json_get_raw(const char *json, size_t len, const char *key, const char **val,
                       size_t *val_len)
{
	jreader r;
	dw_err e = for_each_member(json, len, match_key, (void *)key, &r);
	if (e != DW_OK)
		return e;
	const char *start = r.p;
	if ((e = skip_value(&r, 1)) != DW_OK)
		return e;
	*val = start;
	*val_len = (size_t)(r.p - start);
	return DW_OK;
}

/* Visita gli elementi di un array. want >= 0: si ferma sull'elemento want (DW_OK) o
 * DW_ERR_INVALID se l'array è più corto; want < 0: conta tutti gli elementi in *count. */
static dw_err array_walk(const char *json, size_t len, int want, const char **val, size_t *val_len,
                         int *count)
{
	jreader r = {json, json + len};
	int n = 0;
	skip_ws(&r);
	if (r.p >= r.end || *r.p != '[')
		return DW_ERR_PARSE;
	r.p++;
	skip_ws(&r);
	if (r.p < r.end && *r.p == ']')
		goto done;
	while (true) {
		skip_ws(&r);
		const char *start = r.p;
		dw_err e = skip_value(&r, 1);
		if (e != DW_OK)
			return e;
		if (want >= 0 && n == want) {
			*val = start;
			*val_len = (size_t)(r.p - start);
			return DW_OK;
		}
		n++;
		skip_ws(&r);
		if (r.p >= r.end)
			return DW_ERR_PARSE;
		if (*r.p == ',') {
			r.p++;
			continue;
		}
		if (*r.p == ']')
			break;
		return DW_ERR_PARSE;
	}
done:
	if (count)
		*count = n;
	return want >= 0 ? DW_ERR_INVALID : DW_OK;
}

int dw_json_array_len(const char *json, size_t len)
{
	int n = 0;
	return array_walk(json, len, -1, NULL, NULL, &n) == DW_OK ? n : -1;
}

dw_err dw_json_array_at(const char *json, size_t len, int index, const char **val,
                        size_t *val_len)
{
	if (index < 0)
		return DW_ERR_INVALID;
	return array_walk(json, len, index, val, val_len, NULL);
}

bool dw_json_array_has_string(const char *json, size_t len, const char *s)
{
	int n = dw_json_array_len(json, len);
	for (int i = 0; i < n; i++) {
		const char *v;
		size_t vl;
		char item[128];
		if (dw_json_array_at(json, len, i, &v, &vl) == DW_OK &&
		    dw_json_value_string(v, vl, item, sizeof(item), NULL) == DW_OK && strcmp(item, s) == 0)
			return true;
	}
	return false;
}

char dw_json_value_kind(const char *val, size_t len)
{
	jreader r = {val, val + len};
	skip_ws(&r);
	if (r.p >= r.end)
		return 0;
	switch (*r.p) {
	case '{': return 'o';
	case '[': return 'a';
	case '"': return 's';
	case 't':
	case 'f': return 'b';
	case 'n': return 'z';
	default: return (*r.p == '-' || is_digit(*r.p)) ? 'n' : 0;
	}
}

dw_err dw_json_pointer(const char *json, size_t len, const char *ptr, const char **val,
                       size_t *val_len)
{
	const char *cur = json;
	size_t cur_len = len;
	if (!ptr || (*ptr && *ptr != '/'))
		return DW_ERR_INVALID;
	while (*ptr == '/') {
		char seg[JSON_KEY_MAX];
		size_t sl = 0;
		ptr++;
		while (*ptr && *ptr != '/') {
			char c = *ptr++;
			if (c == '~') {
				if (*ptr == '0')
					c = '~';
				else if (*ptr == '1')
					c = '/';
				else
					return DW_ERR_INVALID;
				ptr++;
			}
			if (sl + 1 >= sizeof(seg))
				return DW_ERR_INVALID;
			seg[sl++] = c;
		}
		seg[sl] = '\0';
		const char *next = NULL;
		size_t next_len = 0;
		dw_err e;
		char kind = dw_json_value_kind(cur, cur_len);
		if (kind == 'o') {
			e = dw_json_get_raw(cur, cur_len, seg, &next, &next_len);
		} else if (kind == 'a') {
			/* indice di array: solo cifre, senza zeri iniziali */
			long idx = 0;
			if (sl == 0 || sl > 6 || (sl > 1 && seg[0] == '0'))
				return DW_ERR_INVALID;
			for (size_t i = 0; i < sl; i++) {
				if (!is_digit(seg[i]))
					return DW_ERR_INVALID;
				idx = idx * 10 + (seg[i] - '0');
			}
			e = dw_json_array_at(cur, cur_len, (int)idx, &next, &next_len);
		} else {
			return DW_ERR_INVALID;
		}
		if (e != DW_OK)
			return e;
		cur = next;
		cur_len = next_len;
	}
	/* documento intero o valore trovato, senza spazi iniziali né finali */
	jreader r = {cur, cur + cur_len};
	skip_ws(&r);
	const char *end = r.end;
	while (end > r.p && (end[-1] == ' ' || end[-1] == '\t' || end[-1] == '\n' || end[-1] == '\r'))
		end--;
	*val = r.p;
	*val_len = (size_t)(end - r.p);
	return *val_len ? DW_OK : DW_ERR_PARSE;
}

dw_err dw_json_value_string(const char *val, size_t len, char *out, size_t cap, size_t *out_len)
{
	if (!out || cap == 0)
		return DW_ERR_BUFFER;
	out[0] = '\0';
	if (out_len)
		*out_len = 0;
	jreader r = {val, val + len};
	skip_ws(&r);
	if (r.p >= r.end || *r.p != '"')
		return DW_ERR_INVALID;
	jsink s = {out, cap, 0, false};
	dw_err e = read_string(&r, &s);
	sink_finish(&s);
	if (e == DW_OK && s.overflow)
		e = DW_ERR_BUFFER;
	if (e != DW_OK) {
		memset(out, 0, cap); /* niente pezzi di valore (può essere un segreto) */
		return e;
	}
	if (out_len)
		*out_len = s.len;
	return DW_OK;
}

dw_err dw_json_value_uint64(const char *val, size_t len, uint64_t *out)
{
	jreader r = {val, val + len};
	bool neg;
	uint64_t mag;
	skip_ws(&r);
	dw_err e = read_integer(&r, &neg, &mag);
	if (e != DW_OK)
		return e;
	if (neg && mag != 0)
		return DW_ERR_INVALID;
	*out = mag;
	return DW_OK;
}
