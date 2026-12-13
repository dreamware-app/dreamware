/* SPDX-License-Identifier: AGPL-3.0-or-later */
#include "dw/http.h"
#include "dw/log.h"

#include <stdlib.h>
#include <string.h>

static void copy_span(char *dst, size_t cap, const char *s, const char *e)
{
	while (s < e && (*s == ' ' || *s == '\t'))
		s++;
	while (e > s && (e[-1] == ' ' || e[-1] == '\t' || e[-1] == '\r'))
		e--;
	size_t n = (size_t)(e - s);
	if (n >= cap)
		n = cap - 1;
	memcpy(dst, s, n);
	dst[n] = '\0';
}

int dw_http_parse_header_lines(const char *buf, size_t len, dw_http_header *out, int max)
{
	int n = 0;
	const char *p = buf, *end = buf + len;
	while (p < end) {
		const char *le = memchr(p, '\n', (size_t)(end - p));
		if (!le)
			le = end;
		const char *colon = memchr(p, ':', (size_t)(le - p));
		if (colon && colon > p && n < max) {
			copy_span(out[n].key, sizeof(out[n].key), p, colon);
			copy_span(out[n].value, sizeof(out[n].value), colon + 1, le);
			if (out[n].key[0])
				n++;
		}
		p = le < end ? le + 1 : end;
	}
	return n;
}

static bool ieq(const char *a, const char *b)
{
	for (; *a && *b; a++, b++) {
		char x = *a, y = *b;
		if (x >= 'A' && x <= 'Z') x = (char)(x - 'A' + 'a');
		if (y >= 'A' && y <= 'Z') y = (char)(y - 'A' + 'a');
		if (x != y)
			return false;
	}
	return *a == *b;
}

const char *dw_http_header_get(const dw_http_header *headers, int n, const char *key)
{
	for (int i = 0; i < n; i++)
		if (ieq(headers[i].key, key))
			return headers[i].value;
	return NULL;
}

/* Cerca la fine dell'intestazione: "\r\n\r\n" (o "\n\n" per tolleranza). */
static const char *find_header_end(const char *buf, size_t len, size_t *term_len)
{
	for (size_t i = 0; i + 1 < len; i++) {
		if (buf[i] == '\n' && buf[i + 1] == '\n') {
			*term_len = 2;
			return buf + i;
		}
		if (i + 3 < len && buf[i] == '\r' && buf[i + 1] == '\n' && buf[i + 2] == '\r' &&
		    buf[i + 3] == '\n') {
			*term_len = 4;
			return buf + i;
		}
	}
	return NULL;
}

dw_err dw_http_parse_response(const char *buf, size_t len, dw_http_response *out)
{
	memset(out, 0, sizeof(*out));
	size_t term = 0;
	const char *hend = find_header_end(buf, len, &term);
	if (!hend) {
		/* se l'inizio non è nemmeno HTTP, inutile aspettare altri dati */
		if (len >= 5 && memcmp(buf, "HTTP/", 5) != 0)
			return DW_ERR_PARSE;
		return DW_ERR_BUFFER;
	}
	/* La riga di stato può terminare dentro il terminatore stesso (risposta senza
	 * header, es. "HTTP/1.1 403 Forbidden\r\n\r\n"): si cerca fino a fine terminatore. */
	const char *line_end = memchr(buf, '\n', (size_t)(hend - buf) + term);
	if (!line_end || (size_t)(line_end - buf) < 12 || memcmp(buf, "HTTP/", 5) != 0)
		return DW_ERR_PARSE;
	const char *sp = memchr(buf, ' ', (size_t)(line_end - buf));
	if (!sp || line_end - sp < 4)
		return DW_ERR_PARSE;
	int code = 0;
	for (int i = 1; i <= 3; i++) {
		char c = sp[i];
		if (c < '0' || c > '9')
			return DW_ERR_PARSE;
		code = code * 10 + (c - '0');
	}
	out->status = code;
	const char *hdr = line_end + 1;
	out->n_headers = hdr < hend ? dw_http_parse_header_lines(hdr, (size_t)(hend - hdr), out->headers,
	                                                         DW_HTTP_MAX_HEADERS)
	                            : 0;
	out->header_len = (size_t)(hend - buf) + term;
	return DW_OK;
}

long dw_http_content_length(const dw_http_response *resp)
{
	const char *v = dw_http_header_get(resp->headers, resp->n_headers, "Content-Length");
	if (!v || !*v)
		return -1;
	char *end = NULL;
	long n = strtol(v, &end, 10);
	if (end == v || *end != '\0' || n < 0)
		return -1;
	return n;
}

static dw_err recv_http(dw_socket s, char *buf, size_t cap, size_t *len, dw_http_response *resp,
                        int timeout_ms, bool header_only)
{
	size_t have = 0;
	uint64_t deadline = dw_time_ms() + (uint64_t)(timeout_ms > 0 ? timeout_ms : 0);
	bool header_done = false;
	size_t need_total = 0;
	*len = 0;
	while (true) {
		if (header_done && have >= need_total)
			break;
		if (have >= cap)
			return DW_ERR_BUFFER;
		uint64_t now = dw_time_ms();
		if (now >= deadline)
			return DW_ERR_TIMEOUT;
		int r = dw_sock_recv_timeout(s, buf + have, cap - have, (int)(deadline - now));
		if (r == DW_RECV_TIMEOUT)
			return DW_ERR_TIMEOUT;
		if (r < 0)
			return DW_ERR_NETWORK;
		if (r == 0) {
			/* chiusura prima della fine del corpo dichiarato (senza Content-Length il
			 * ciclo termina appena l'intestazione è completa e non arriva qui) */
			if (header_done && dw_http_content_length(resp) < 0)
				break;
			return header_done ? DW_ERR_PARSE : DW_ERR_NETWORK;
		}
		have += (size_t)r;
		if (!header_done) {
			dw_err e = dw_http_parse_response(buf, have, resp);
			if (e == DW_ERR_BUFFER)
				continue;
			if (e != DW_OK)
				return e;
			header_done = true;
			long cl = header_only ? 0 : dw_http_content_length(resp);
			if (cl > 0 && (size_t)cl > cap - resp->header_len)
				return DW_ERR_BUFFER;
			need_total = resp->header_len + (size_t)(cl > 0 ? cl : 0);
		}
	}
	*len = have;
	return DW_OK;
}

dw_err dw_http_recv_response(dw_socket s, char *buf, size_t cap, size_t *len,
                             dw_http_response *resp, int timeout_ms)
{
	return recv_http(s, buf, cap, len, resp, timeout_ms, false);
}

dw_err dw_http_recv_header(dw_socket s, char *buf, size_t cap, size_t *len, dw_http_response *resp,
                           int timeout_ms)
{
	return recv_http(s, buf, cap, len, resp, timeout_ms, true);
}

bool dw_http_ieq(const char *a, const char *b)
{
	return ieq(a, b);
}

bool dw_http_header_da_registro(const char *key)
{
	static const char *const si[] = {"RP-Application-Reason", "RP-Version", "RP-Prohibit", "Content-Length",
	                                 "Content-Type", "Connection"};
	for (size_t i = 0; i < DW_ARRAY_LEN(si); i++)
		if (ieq(key, si[i]))
			return true;
	return false;
}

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

#define DW_HTTP_CHUNK_MAX 0x4000000u /* 64 MiB: oltre è certamente un errore */

dw_err dw_http_dechunk(const char *in, size_t len, char *out, size_t *out_len)
{
	size_t pos = 0, o = 0;
	while (true) {
		const char *nl = pos < len ? memchr(in + pos, '\n', len - pos) : NULL;
		if (!nl)
			return DW_ERR_BUFFER;
		size_t line_end = (size_t)(nl - in);
		/* dimensione in esadecimale, poi eventuali estensioni dopo ';' */
		size_t size = 0, i = pos;
		int digits = 0;
		for (int h; i < line_end && (h = hexval(in[i])) >= 0; i++) {
			size = size * 16u + (size_t)h;
			if (size > DW_HTTP_CHUNK_MAX)
				return DW_ERR_PARSE;
			digits++;
		}
		while (i < line_end && (in[i] == ' ' || in[i] == '\t'))
			i++;
		if (digits == 0 || (i < line_end && in[i] != ';' && in[i] != '\r'))
			return DW_ERR_PARSE;
		pos = line_end + 1;
		if (size == 0) {
			/* eventuali header finali, fino a una riga vuota */
			while (true) {
				const char *t = pos < len ? memchr(in + pos, '\n', len - pos) : NULL;
				if (!t)
					return DW_ERR_BUFFER;
				size_t tl = (size_t)(t - (in + pos));
				bool empty = tl == 0 || (tl == 1 && in[pos] == '\r');
				pos += tl + 1;
				if (empty)
					break;
			}
			if (out_len)
				*out_len = o;
			return DW_OK;
		}
		if (len - pos < size)
			return DW_ERR_BUFFER;
		if (out)
			memmove(out + o, in + pos, size);
		o += size;
		pos += size;
		/* CRLF (o LF) dopo i dati del pezzo */
		if (pos >= len || (in[pos] == '\r' && pos + 1 >= len))
			return DW_ERR_BUFFER;
		if (in[pos] == '\r' && in[pos + 1] == '\n')
			pos += 2;
		else if (in[pos] == '\n')
			pos += 1;
		else
			return DW_ERR_PARSE;
	}
}
