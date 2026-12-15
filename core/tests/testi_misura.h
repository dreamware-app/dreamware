/* SPDX-License-Identifier: AGPL-3.0-or-later
 * Quanto è largo un testo sullo schermo della PSVITA, misurato sul PC: i posti (testi_posti.h) e la larghezza di ogni
 * lettera (testi_larghezze.h). Solo per test_testi.c e test_misure.c. */
#ifndef DW_TESTI_MISURA_H
#define DW_TESTI_MISURA_H

#include "testi_larghezze.h"
#include "testi_posti.h"

#include <stdint.h>
#include <string.h>

enum {
#define P(nome, font, px, grasso, max, byte, righe) TXP_##nome,
	TX_POSTI(P)
#undef P
	TXP_N
};
static const struct {
	const char *nome;
	int font, px, grasso, max, byte, righe;
} POSTI[TXP_N] = {
#define P(nome, font, px, grasso, max, byte, righe) {#nome, font, px, grasso, max, byte, righe},
	TX_POSTI(P)
#undef P
};

/* prossimo carattere UTF-8, 0 alla fine, 0xFFFFFFFF se non valido */
static uint32_t car(const char **p)
{
	const unsigned char *s = (const unsigned char *)*p;
	if (!*s)
		return 0;
	int n = *s < 0x80 ? 0 : (*s & 0xE0) == 0xC0 ? 1 : (*s & 0xF0) == 0xE0 ? 2 : -1;
	if (n < 0)
		return 0xFFFFFFFFu;
	uint32_t c = n == 0 ? *s : *s & (0x3Fu >> n);
	s++;
	for (int i = 0; i < n; i++, s++) {
		if ((*s & 0xC0) != 0x80)
			return 0xFFFFFFFFu;
		c = c << 6 | (*s & 0x3Fu);
	}
	*p = (const char *)s;
	return c;
}

/* pixel di t (fino a n byte) in un posto: come uig_text_width, più 24 px per ogni simbolo di un tasto */
static int largo(const char *t, size_t n, int posto)
{
	int tot = 0;
	const char *fine = t + n;
	for (const char *p = t; p < fine;) {
		if (p[0] == '{' && p + 2 < fine && p[2] == '}') {
			tot += 24;
			p += 3;
			continue;
		}
		uint32_t c = car(&p);
		if (c == 0 || c == 0xFFFFFFFFu)
			break;
		int i = c == 0x2026 ? 224 : c >= 32 && c <= 255 ? (int)c - 32 : '?' - 32;
		const int px = POSTI[posto].px;
		if (POSTI[posto].font == TXF_SISTEMA)
			tot += TX_SISTEMA[px == 16 ? 0 : px == 17 ? 1 : px == 21 ? 2 : POSTI[posto].grasso ? 4 : 3][i];
		else
			tot += (TX_PLEX[POSTI[posto].font == TXF_PLEX400][i] * px + 5000) / 10000;
	}
	return tot;
}

/* Larghezza della riga più larga come la disegna il programma, e quante righe vengono, se il posto fosse largo max */
static int misura_in(const char *t, int posto, int max, int *righe)
{
	int w = largo(t, strlen(t), posto);
	*righe = 1;
	if (w <= max || POSTI[posto].righe == 1)
		return w;
	if (POSTI[posto].righe == 2) { /* toast_layout: lo spazio che fa venire le due righe più uguali */
		int meglio = w;
		for (const char *p = strchr(t, ' '); p; p = strchr(p + 1, ' ')) {
			int a = largo(t, (size_t)(p - t), posto), b = largo(p + 1, strlen(p + 1), posto);
			if ((a > b ? a : b) < meglio)
				meglio = a > b ? a : b;
		}
		*righe = 2;
		return meglio;
	}
	int piu = 0; /* draw_wrapped: a capo prima della parola che non ci sta */
	const char *ini = t, *buono = NULL;
	*righe = 0;
	for (const char *p = t;; p++) {
		if (*p && *p != ' ')
			continue;
		if (largo(ini, (size_t)(p - ini), posto) > max && buono) {
			int a = largo(ini, (size_t)(buono - ini), posto);
			piu = a > piu ? a : piu;
			++*righe;
			ini = buono + 1;
			buono = NULL;
		}
		if (!*p) {
			int a = largo(ini, (size_t)(p - ini), posto);
			piu = a > piu ? a : piu;
			++*righe;
			return piu;
		}
		buono = p;
	}
}

static inline int misura(const char *t, int posto, int *righe)
{
	return misura_in(t, posto, POSTI[posto].max, righe);
}

#endif
