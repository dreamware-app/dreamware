/* SPDX-License-Identifier: AGPL-3.0-or-later
 * Dreamware — motore 2D minimo disegnato dal processore (prova per l'interfaccia).
 *
 * Superfici a 32 bit nel formato dello schermo della Vita (A8B8G8R8: in memoria
 * R, G, B, A). Si disegna in RAM con cache e si copia nel framebuffer in CDRAM:
 * fondere i colori leggendo la CDRAM (senza cache) sarebbe lentissimo.
 * Maschere A8 (copertura 0..255) per testo, icone e luci.
 */
#ifndef DW_PROBE_GFX_H
#define DW_PROBE_GFX_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define GFX_RGB(r, g, b) (0xff000000u | ((uint32_t)(b) << 16) | ((uint32_t)(g) << 8) | (uint32_t)(r))

typedef struct {
	uint32_t *px;
	int w, h, stride; /* stride in pixel */
	int y0;            /* prima riga disegnabile (0, o l'inizio di una striscia) */
} gfx_surface;

typedef struct {
	uint8_t *a;
	int w, h, stride; /* stride in byte */
} gfx_mask;

/* Rettangolo pieno opaco. */
void gfx_fill(gfx_surface *s, int x, int y, int w, int h, uint32_t color);
/* Rettangolo con trasparenza (alpha 0..255). */
void gfx_fill_blend(gfx_surface *s, int x, int y, int w, int h, uint32_t color, unsigned alpha);
/* Sfumatura verticale da top a bottom, con dithering ordinato contro le bande. */
void gfx_vgradient(gfx_surface *s, int x, int y, int w, int h, uint32_t top, uint32_t bottom);
/* Maschera colorata: ogni pixel prende color con alpha = copertura * alpha / 255. */
void gfx_mask_blend(gfx_surface *s, int x, int y, const gfx_mask *m, uint32_t color, unsigned alpha);
/* Come sopra ma ridimensionata (bilineare) a w x h. */
void gfx_mask_blend_scaled(gfx_surface *s, int x, int y, int w, int h, const gfx_mask *m, uint32_t color,
                           unsigned alpha);
/* Luce: somma (saturata) di color * copertura * alpha. */
void gfx_mask_add(gfx_surface *s, int x, int y, const gfx_mask *m, uint32_t color, unsigned alpha);
/* Rettangolo arrotondato con angoli sfumati. */
void gfx_round_rect(gfx_surface *s, int x, int y, int w, int h, int r, uint32_t color, unsigned alpha);
/* dst = src ingrandita 2x (bilineare); dst deve essere grande almeno 2w x 2h. */
void gfx_upscale2x(gfx_surface *dst, const gfx_surface *src);
/* Copia di tutta la superficie (stesse dimensioni). */
void gfx_copy(gfx_surface *dst, const gfx_surface *src);

/* Versioni NEON delle operazioni pesanti (stessi risultati, salvo arrotondamenti). */
void gfx_copy_neon(void *dst, const void *src, size_t bytes);
void gfx_upscale2x_neon(gfx_surface *dst, const gfx_surface *src);
/* Luce con la maschera già scalata per l'intensità. */
void gfx_mask_add_neon(gfx_surface *s, int x, int y, const gfx_mask *m, uint32_t color);
/* Righe y_out0..y_out0+rows-1 dell'immagine 2x di half, scritte in dst (riga 0 = y_out0). */
void gfx_upscale2x_strip_neon(uint32_t *dst, int dst_stride, const gfx_surface *half, int y_out0, int rows);
/* Luce con intensità alpha (0..255); le colonne oltre l'ultimo gruppo di 8 si ignorano. */
void gfx_mask_add_alpha_neon(gfx_surface *s, int x, int y, const gfx_mask *m, uint32_t color, unsigned alpha);
/* Sfumatura su tutta la larghezza, righe y0..y0+h0. */
void gfx_vgradient_fast(gfx_surface *s, int y0, int h0, uint32_t top, uint32_t bottom);

/* Maschere generate dal codice (forme con distanza con segno, bordi sfumati). */
bool gfx_mask_alloc(gfx_mask *m, int w, int h);
void gfx_mask_free(gfx_mask *m);
/* Luce morbida radiale (copertura (1 - r)^2). */
void gfx_mask_radial(gfx_mask *m);

#endif
