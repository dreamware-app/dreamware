/* SPDX-License-Identifier: AGPL-3.0-or-later
 * Testi a schermo che vengono da fuori: ripuliti e adattati alla riga (dw/uitext.h). */
#include "dw/uitext.h"

#include <string.h>

#define ELLIPSIS "\xE2\x80\xA6" /* … (U+2026, nel font della PSVITA) */
#define ELLIPSIS_LEN 3

/* byte di continuazione di una sequenza UTF-8 */
static bool utf8_cont(unsigned char c)
{
	return (c & 0xC0) == 0x80;
}

/* lunghezza di text tagliata a n byte al più, senza lasciare a metà un carattere */
static size_t utf8_cut(const char *text, size_t n)
{
	while (n > 0 && utf8_cont((unsigned char)text[n]))
		n--;
	return n;
}

void dw_text_printable(char *out, size_t cap, const char *text)
{
	if (!out || cap == 0)
		return;
	out[0] = '\0';
	if (!text)
		return;
	size_t len = strlen(text);
	if (len >= cap)
		len = utf8_cut(text, cap - 1);
	for (size_t i = 0; i < len; i++) {
		unsigned char c = (unsigned char)text[i];
		out[i] = c < 0x20 || c == 0x7F ? '?' : (char)c;
	}
	out[len] = '\0';
}

bool dw_text_fit(char *out, size_t cap, const char *text, int max_w, dw_text_measure_fn measure, void *user)
{
	if (!out || cap == 0)
		return false;
	out[0] = '\0';
	if (!text || !measure)
		return false;
	size_t len = strlen(text);
	if (len < cap && measure(user, text) <= max_w) {
		memcpy(out, text, len + 1);
		return false;
	}
	/* il prefisso più lungo, finito fra due caratteri, che con "…" sta nella larghezza e in
	 * out; le larghezze crescono col prefisso, quindi ci si ferma al primo che non sta. out fa
	 * da appoggio per le misure. */
	size_t best = 0;
	bool any = false;
	for (size_t b = 0; b < len;) {
		if (b + ELLIPSIS_LEN + 1 > cap)
			break;
		memcpy(out, text, b);
		memcpy(out + b, ELLIPSIS, ELLIPSIS_LEN + 1);
		if (measure(user, out) > max_w)
			break;
		best = b;
		any = true;
		b++;
		while (b < len && utf8_cont((unsigned char)text[b]))
			b++;
	}
	if (!any) {
		out[0] = '\0';
		return true;
	}
	while (best > 0 && text[best - 1] == ' ')
		best--;
	memcpy(out, text, best);
	memcpy(out + best, ELLIPSIS, ELLIPSIS_LEN + 1);
	return true;
}
