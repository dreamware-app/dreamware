/* SPDX-License-Identifier: AGPL-3.0-or-later
 * Dreamware — testo con il font vettoriale di sistema della Vita (libreria PVF).
 *
 * Il font è quello già presente sulla console: non si distribuisce niente. I
 * glifi si rendono una volta (maschere A8 con i bordi sfumati) e si tengono in
 * cache per dimensione; il testo è UTF-8 (caratteri fino a U+00FF più alcuni
 * simboli comuni).
 */
#ifndef DW_PROBE_FONT_VITA_H
#define DW_PROBE_FONT_VITA_H

#include "gfx.h"

#include <stdbool.h>

typedef struct fnt_face fnt_face;

bool fnt_init(void);
void fnt_term(void);
/* Una dimensione (in pixel) e un peso (bold: più spesso). */
fnt_face *fnt_open(float px, bool bold);
/* Font TTF dal file path (FreeType), per i titoli; weight = peso sull'asse wght dei font
 * variabili (es. 400 normale, 600 semi-grassetto; 0 = quello di serie). NULL se il file manca:
 * chi chiama ripiega sul font di sistema. */
fnt_face *fnt_open_ttf(const char *path, float px, float weight);
/* Disegna dalla posizione x con la linea di base a y; ritorna la larghezza. */
int fnt_draw(gfx_surface *s, fnt_face *f, int x, int baseline, const char *utf8, uint32_t color, unsigned alpha);
int fnt_measure(fnt_face *f, const char *utf8);
int fnt_ascent(const fnt_face *f);

/* Accesso ai glifi (per disegnarli con la GPU): face 0..7 e index 0..FNT_GLYPHS-1
 * identificano il glifo nella cache; mask è NULL per gli spazi. */
#define FNT_GLYPHS 264
typedef struct {
	const gfx_mask *mask;
	int left, top, adv;
	int face, index;
} fnt_glyph;
void fnt_get_glyph(fnt_face *f, unsigned code, fnt_glyph *out);
/* prossimo carattere di una stringa UTF-8 (avanza *p) */
unsigned fnt_next_code(const char **p);

#endif
