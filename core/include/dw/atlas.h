/* SPDX-License-Identifier: AGPL-3.0-or-later
 * Dreamware — posti in un atlante di texture, a ripiani (parte pura, senza GPU).
 *
 * I glifi dei font stanno in poche texture grandi invece che in una texture ciascuno:
 * sulla Vita ogni texture in CDRAM occupa almeno 256 KiB, e un glifo a texture
 * consumava la CDRAM che serve al video (OSSERVAZIONI, 2026-12-09). Una pagina si
 * riempie a ripiani: righe di altezza fissa riempite da sinistra. Un rettangolo va nel
 * ripiano più basso che lo contiene (alto al massimo una volta e mezza il necessario) e
 * ha posto a destra; se non c'è, in un ripiano nuovo sotto gli altri.
 */
#ifndef DW_ATLAS_H
#define DW_ATLAS_H

#include "dw/common.h"

#ifdef __cplusplus
extern "C" {
#endif

#define DW_ATLAS_SHELVES 128

typedef struct {
	uint16_t y, h; /* riga d'inizio e altezza del ripiano */
	uint16_t used; /* pixel già occupati da sinistra */
} dw_atlas_shelf;

typedef struct {
	uint16_t w, h;   /* misura della pagina */
	uint16_t bottom; /* prima riga libera sotto i ripiani */
	uint16_t n;      /* ripiani aperti */
	dw_atlas_shelf shelf[DW_ATLAS_SHELVES];
} dw_atlas;

/* Pagina vuota di w x h pixel (da 1 a 65535). */
void dw_atlas_init(dw_atlas *a, int w, int h);
/* Posto per un rettangolo w x h con pad pixel d'aria a destra e sotto: true e
 * l'angolo in alto a sinistra in *x, *y; false se nella pagina non c'è posto. */
bool dw_atlas_place(dw_atlas *a, int w, int h, int pad, int *x, int *y);

#ifdef __cplusplus
}
#endif

#endif /* DW_ATLAS_H */
