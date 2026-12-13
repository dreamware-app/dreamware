/* SPDX-License-Identifier: AGPL-3.0-or-later */
#include "dw/common.h"

#include <string.h>

const char *dw_err_str(dw_err e)
{
	switch (e) {
	case DW_OK: return "ok";
	case DW_ERR_UNKNOWN: return "errore sconosciuto";
	case DW_ERR_NETWORK: return "errore di rete";
	case DW_ERR_TIMEOUT: return "timeout";
	case DW_ERR_PARSE: return "risposta non valida";
	case DW_ERR_INVALID: return "parametro non valido";
	case DW_ERR_BUFFER: return "buffer troppo piccolo";
	case DW_ERR_CRYPTO: return "errore crittografico";
	case DW_ERR_REFUSED: return "rifiutato dalla console";
	case DW_ERR_UNSUPPORTED: return "non supportato";
	case DW_ERR_CLOCK: return "data e ora del dispositivo sbagliate";
	case DW_ERR_CANCELLED: return "annullato";
	}
	return "?";
}

const char *dw_target_rp_version(dw_target t)
{
	switch (t) {
	case DW_TARGET_PS4_8: return "8.0";
	case DW_TARGET_PS4_9: return "9.0";
	case DW_TARGET_PS4_10: return "10.0";
	case DW_TARGET_PS5_UNKNOWN:
	case DW_TARGET_PS5_1: return "1.0";
	default: return NULL;
	}
}

const char *dw_target_name(dw_target t)
{
	switch (t) {
	case DW_TARGET_PS4_8:
	case DW_TARGET_PS4_9:
	case DW_TARGET_PS4_10: return "PS4 (non supportata)";
	case DW_TARGET_PS5_UNKNOWN: return "PS5 (versione sconosciuta)";
	case DW_TARGET_PS5_1: return "PS5";
	default: return "sconosciuto";
	}
}

static int hex_val(char c)
{
	if (c >= '0' && c <= '9') return c - '0';
	if (c >= 'a' && c <= 'f') return c - 'a' + 10;
	if (c >= 'A' && c <= 'F') return c - 'A' + 10;
	return -1;
}

int dw_hex_decode(const char *hex, size_t hex_len, uint8_t *out, size_t out_cap)
{
	if (!hex || (hex_len % 2) != 0 || hex_len / 2 > out_cap)
		return -1;
	for (size_t i = 0; i < hex_len / 2; i++) {
		int hi = hex_val(hex[2 * i]);
		int lo = hex_val(hex[2 * i + 1]);
		if (hi < 0 || lo < 0)
			return -1;
		out[i] = (uint8_t)((hi << 4) | lo);
	}
	return (int)(hex_len / 2);
}

void dw_hex_encode(const uint8_t *buf, size_t len, char *out, size_t out_cap)
{
	static const char digits[] = "0123456789abcdef";
	if (!out || out_cap == 0)
		return;
	size_t n = 0;
	for (size_t i = 0; i < len && n + 2 < out_cap; i++) {
		out[n++] = digits[buf[i] >> 4];
		out[n++] = digits[buf[i] & 0xF];
	}
	out[n] = '\0';
}

static const char b64_chars[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

int dw_base64_encode(const uint8_t *in, size_t len, char *out, size_t out_cap)
{
	size_t need = ((len + 2) / 3) * 4;
	if (!out || out_cap < need + 1)
		return -1;
	size_t o = 0;
	for (size_t i = 0; i < len; i += 3) {
		uint32_t v = (uint32_t)in[i] << 16;
		if (i + 1 < len) v |= (uint32_t)in[i + 1] << 8;
		if (i + 2 < len) v |= in[i + 2];
		out[o++] = b64_chars[(v >> 18) & 0x3F];
		out[o++] = b64_chars[(v >> 12) & 0x3F];
		out[o++] = i + 1 < len ? b64_chars[(v >> 6) & 0x3F] : '=';
		out[o++] = i + 2 < len ? b64_chars[v & 0x3F] : '=';
	}
	out[o] = '\0';
	return (int)o;
}

static int b64_val(char c)
{
	if (c >= 'A' && c <= 'Z') return c - 'A';
	if (c >= 'a' && c <= 'z') return c - 'a' + 26;
	if (c >= '0' && c <= '9') return c - '0' + 52;
	if (c == '+') return 62;
	if (c == '/') return 63;
	return -1;
}

int dw_base64_decode(const char *in, size_t len, uint8_t *out, size_t out_cap)
{
	if (!in)
		return -1;
	while (len > 0 && (in[len - 1] == ' ' || in[len - 1] == '\r' || in[len - 1] == '\n' ||
	                   in[len - 1] == '\t'))
		len--;
	if (len % 4 != 0)
		return -1;
	size_t o = 0;
	for (size_t i = 0; i < len; i += 4) {
		int v[4];
		int pad = 0;
		for (int k = 0; k < 4; k++) {
			char c = in[i + k];
			if (c == '=') {
				/* '=' solo negli ultimi due caratteri dell'ultimo gruppo */
				if (i + 4 != len || k < 2)
					return -1;
				v[k] = 0;
				pad++;
			} else {
				if (pad)
					return -1;
				v[k] = b64_val(c);
				if (v[k] < 0)
					return -1;
			}
		}
		uint32_t w = ((uint32_t)v[0] << 18) | ((uint32_t)v[1] << 12) | ((uint32_t)v[2] << 6) | (uint32_t)v[3];
		int n = 3 - pad;
		if (o + (size_t)n > out_cap)
			return -1;
		out[o++] = (uint8_t)(w >> 16);
		if (n > 1) out[o++] = (uint8_t)(w >> 8);
		if (n > 2) out[o++] = (uint8_t)w;
	}
	return (int)o;
}

size_t dw_strlcpy(char *dst, const char *src, size_t cap)
{
	size_t len = strlen(src);
	if (cap > 0) {
		size_t n = len < cap - 1 ? len : cap - 1;
		memcpy(dst, src, n);
		dst[n] = '\0';
	}
	return len;
}

void dw_host_for_log(const char *host, char *out, size_t cap)
{
	if (!out || cap == 0)
		return;
	out[0] = '\0';
	if (!host)
		return;
	size_t o = 0;
	const char *p = host;
	while (*p) {
		const char *e = strchr(p, '.');
		if (!e)
			e = p + strlen(p);
		bool digits = false;
		for (const char *q = p; q < e; q++)
			if (*q >= '0' && *q <= '9')
				digits = true;
		const char *from = p, *to = e;
		char piece[80];
		if (digits) {
			/* "1-2-3-4-pushcl" -> "*-pushcl" (se dopo l'ultimo '-' non ci sono cifre) */
			const char *dash = NULL;
			for (const char *q = p; q < e; q++)
				if (*q == '-')
					dash = q;
			bool tail_clean = dash != NULL;
			for (const char *q = dash ? dash : e; q < e; q++)
				if (*q >= '0' && *q <= '9')
					tail_clean = false;
			piece[0] = '*';
			size_t tl = tail_clean ? (size_t)(e - dash) : 0;
			if (tl > sizeof(piece) - 2)
				tl = sizeof(piece) - 2;
			if (tl)
				memcpy(piece + 1, dash, tl);
			piece[1 + tl] = '\0';
			from = piece;
			to = piece + 1 + tl;
		}
		for (const char *q = from; q < to && o + 1 < cap; q++)
			out[o++] = *q;
		if (*e == '.' && o + 1 < cap)
			out[o++] = '.';
		p = *e ? e + 1 : e;
	}
	out[o] = '\0';
}
