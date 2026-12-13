/* SPDX-License-Identifier: AGPL-3.0-or-later */
#include "dw/log.h"

#include <stdarg.h>
#include <stdio.h>
#include <string.h>

static dw_log_cb g_cb = NULL;
static void *g_user = NULL;
static dw_log_level g_level = DW_LOG_INFO;
#if defined(__vita__)
static bool g_riservato = true;
#else
static bool g_riservato = false;
#endif

void dw_log_set_callback(dw_log_cb cb, void *user)
{
	g_cb = cb;
	g_user = user;
}

void dw_log_set_level(dw_log_level max_level) { g_level = max_level; }
dw_log_level dw_log_get_level(void) { return g_level; }

void dw_log_set_riservato(bool on) { g_riservato = on; }
bool dw_log_riservato(void) { return g_riservato; }

const char *dw_log_ip(const char *ip)
{
	if (!g_riservato)
		return ip ? ip : "";
	/* quattro numeri da una a tre cifre, e basta: di tutto il resto non si mostra niente */
	const char *p = ip ? ip : "", *ultimo = NULL;
	for (int i = 0; i < 4; i++) {
		size_t n = strspn(p, "0123456789");
		if (n < 1 || n > 3 || p[n] != (i < 3 ? '.' : '\0'))
			return "(nascosto)";
		if (i == 2)
			ultimo = p + n;
		p += n + 1;
	}
	return ultimo;
}

const char *dw_log_nome(const char *nome) { return g_riservato ? "PS5" : nome ? nome : ""; }

static void emit(dw_log_level level, const char *msg)
{
	static const char *const tags[] = {"E", "W", "I", "D", "V"};
	if (g_cb) {
		g_cb(level, msg, g_user);
		return;
	}
	fprintf(stderr, "[%s] %s\n", tags[level], msg);
}

#if defined(__vita__)
/* La printf di VitaSDK non conosce il modificatore z (size_t) e sposterebbe gli
 * argomenti successivi: lo si toglie dal formato. Sulla Vita size_t è un
 * unsigned a 32 bit, quindi %u legge lo stesso argomento. */
static const char *strip_z(const char *fmt, char *out, size_t cap)
{
	if (!strchr(fmt, 'z'))
		return fmt;
	size_t o = 0;
	for (const char *p = fmt; *p && o + 1 < cap; p++) {
		out[o++] = *p;
		if (*p != '%')
			continue;
		p++;
		while (*p && strchr("-+ #0123456789.*", *p) && o + 1 < cap)
			out[o++] = *p++;
		if (*p == 'z')
			p++;
		if (!*p || o + 1 >= cap)
			break;
		out[o++] = *p;
	}
	out[o] = '\0';
	return out;
}
#endif

int dw_vsnprintf(char *buf, size_t cap, const char *fmt, va_list ap)
{
#if defined(__vita__)
	char fmt2[512];
	fmt = strip_z(fmt, fmt2, sizeof(fmt2));
#endif
	return vsnprintf(buf, cap, fmt, ap);
}

void dw_log(dw_log_level level, const char *fmt, ...)
{
	if (level > g_level)
		return;
	char buf[1024];
	va_list ap;
	va_start(ap, fmt);
	dw_vsnprintf(buf, sizeof(buf), fmt, ap);
	va_end(ap);
	emit(level, buf);
}

void dw_log_hexdump(dw_log_level level, const char *label, const void *buf, size_t len)
{
	if (level > g_level)
		return;
	const unsigned char *p = (const unsigned char *)buf;
	dw_log(level, "%s (%zu byte):", label ? label : "dump", len);
	for (size_t off = 0; off < len; off += 16) {
		char line[16 * 3 + 2 + 16 + 16];
		size_t n = 0;
		n += (size_t)snprintf(line + n, sizeof(line) - n, "%04x  ", (unsigned)off);
		for (size_t i = 0; i < 16; i++) {
			if (off + i < len)
				n += (size_t)snprintf(line + n, sizeof(line) - n, "%02x ", p[off + i]);
			else
				n += (size_t)snprintf(line + n, sizeof(line) - n, "   ");
		}
		for (size_t i = 0; i < 16 && off + i < len && n + 1 < sizeof(line); i++) {
			unsigned char c = p[off + i];
			line[n++] = (c >= 0x20 && c < 0x7f) ? (char)c : '.';
		}
		line[n] = '\0';
		emit(level, line);
	}
}
