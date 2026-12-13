/* SPDX-License-Identifier: AGPL-3.0-or-later
 * Dreamware Aggiornamento (DRMW00002) — schermata di testo (vedi schermo.h). Ripresa dalla
 * schermata del programma di prova vita/otaprova/main.c.
 */
#include "schermo.h"

#include "aggiorna.h"     /* ag_versione: la versione dal versione.txt dell'app, non compilata */
#include "menu_logica.h" /* misure in comune con il menu di emergenza */

#include "dw/log.h"

#include <psp2/display.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/kernel/sysmem.h>

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define SCR_W 960
#define SCR_H 544
#define FB_SIZE (2 * 1024 * 1024)
#define COL_BG GFX_RGB(52, 53, 56)      /* tema Grafite: fondo */
#define COL_TEXT GFX_RGB(242, 240, 234) /* tema Grafite: testo */
#define RIGHE_MAX 9 /* la decima toccherebbe la riga in basso */

bool ags_init(ags *s)
{
	memset(s, 0, sizeof(*s));
	s->blk = sceKernelAllocMemBlock("agg_fb", SCE_KERNEL_MEMBLOCK_TYPE_USER_CDRAM_RW, FB_SIZE, NULL);
	void *base = NULL;
	if (s->blk < 0 || sceKernelGetMemBlockBase(s->blk, &base) < 0) {
		DW_LOGW("aggiorna: schermata non disponibile (memoria 0x%08x)", (unsigned)s->blk);
		return false;
	}
	s->fb = (uint32_t *)base;
	s->ram.px = (uint32_t *)malloc((size_t)SCR_W * SCR_H * 4);
	if (!s->ram.px) {
		DW_LOGW("aggiorna: schermata non disponibile (memoria)");
		return false;
	}
	s->ram.w = s->scr.w = SCR_W;
	s->ram.h = s->scr.h = SCR_H;
	s->ram.stride = s->scr.stride = SCR_W;
	s->scr.px = s->fb;
	gfx_fill(&s->ram, 0, 0, SCR_W, SCR_H, COL_BG);
	gfx_copy(&s->scr, &s->ram);
	SceDisplayFrameBuf fb;
	memset(&fb, 0, sizeof(fb));
	fb.size = sizeof(fb);
	fb.base = base;
	fb.pitch = SCR_W;
	fb.pixelformat = SCE_DISPLAY_PIXELFORMAT_A8B8G8R8;
	fb.width = SCR_W;
	fb.height = SCR_H;
	sceDisplaySetFrameBuf(&fb, SCE_DISPLAY_SETBUF_NEXTFRAME);
	s->font = fnt_init();
	if (s->font) {
		s->title = fnt_open(AGS_PX_TITOLO, true);
		s->body = fnt_open(AGS_PX_TESTO, false);
		s->font = s->title && s->body;
	}
	if (!s->font)
		DW_LOGW("aggiorna: font di sistema non disponibile: solo il fondo");
	return true;
}

void ags_disegna_ora(ags *s, const char *titolo, const char *const *righe, int n)
{
	if (!s->ram.px)
		return;
	s->ultimo_us = (uint64_t)sceKernelGetProcessTimeWide();
	gfx_fill(&s->ram, 0, 0, SCR_W, SCR_H, COL_BG);
	if (s->font) {
		if (titolo)
			fnt_draw(&s->ram, s->title, 60, 120, titolo, COL_TEXT, 255);
		for (int i = 0; i < n && i < RIGHE_MAX; i++)
			if (righe[i])
				fnt_draw(&s->ram, s->body, 60, 180 + 34 * i, righe[i], COL_TEXT, 255);
		char nome[48];
		const char *ver = ag_versione(); /* sconosciuta: solo il nome */
		snprintf(nome, sizeof(nome), AGM_NOME "%s%s", ver[0] ? " " : "", ver);
		fnt_draw(&s->ram, s->body, 60, SCR_H - 40, nome, COL_TEXT, 160);
	}
	gfx_copy(&s->scr, &s->ram);
}

void ags_disegna(ags *s, const char *titolo, const char *const *righe, int n)
{
	uint64_t now = (uint64_t)sceKernelGetProcessTimeWide();
	if (s->ultimo_us && now - s->ultimo_us < 1000000)
		return;
	ags_disegna_ora(s, titolo, righe, n);
}

void ags_fine(ags *s)
{
	free(s->ram.px);
	s->ram.px = NULL;
	gfx_mask_free(&s->croce);
	gfx_mask_free(&s->cerchio);
	gfx_mask_free(&s->fulmine);
	s->simboli = false;
	if (s->blk >= 0 && s->fb) {
		sceDisplayWaitVblankStart();
		sceKernelFreeMemBlock(s->blk);
	}
	s->blk = -1;
	s->fb = NULL;
}

/* ------------------------------------------------------------ menu di emergenza */

#define SIMBOLO_LATO 30  /* maschera dei simboli: ~19 px di disegno dentro 30, come le icone del client */
#define SIMBOLO_POSTO 26 /* posto di un simbolo nel testo, margine compreso */
#define FULMINE_LATO 30  /* maschera del fulmine: la piccola icona da 30 px del client, a misura naturale */

static float dist_segmento(float px, float py, float ax, float ay, float bx, float by)
{
	float pax = px - ax, pay = py - ay, bax = bx - ax, bay = by - ay;
	float h = (pax * bax + pay * bay) / (bax * bax + bay * bay);
	h = h < 0.0f ? 0.0f : h > 1.0f ? 1.0f : h;
	float dx = pax - bax * h, dy = pay - bay * h;
	return sqrtf(dx * dx + dy * dy);
}

/* copertura 0..255 da una distanza con segno (bordo sfumato di un pixel) */
static uint8_t copertura(float d)
{
	float c = 0.5f - d;
	c = c < 0.0f ? 0.0f : c > 1.0f ? 1.0f : c;
	return (uint8_t)(c * 255.0f + 0.5f);
}

/* croce (due tratti in diagonale) o cerchio (anello sottile): le forme dei simboli del client
 * (vita/common/ui_gpu.c), poco più grandi per il testo da 22 px */
static bool simbolo_crea(gfx_mask *m, char tasto)
{
	if (!gfx_mask_alloc(m, SIMBOLO_LATO, SIMBOLO_LATO))
		return false;
	for (int j = 0; j < SIMBOLO_LATO; j++)
		for (int i = 0; i < SIMBOLO_LATO; i++) {
			float x = (float)i + 0.5f - SIMBOLO_LATO * 0.5f, y = (float)j + 0.5f - SIMBOLO_LATO * 0.5f;
			float d = tasto == 'X' ? fminf(dist_segmento(x, y, -6.8f, -6.8f, 6.8f, 6.8f),
			                               dist_segmento(x, y, -6.8f, 6.8f, 6.8f, -6.8f)) - 1.6f
			                       : fabsf(sqrtf(x * x + y * y) - 7.9f) - 1.6f;
			m->a[(size_t)j * m->stride + i] = copertura(d);
		}
	return true;
}

/* Fulmine della batteria in carica: UIG_ICON_BOLT del client (vita/common/ui_gpu.c), lo zig-zag pieno con gli
 * stessi sei vertici, la stessa distanza (dal contorno, negativa dentro: pari/dispari sui lati, come
 * sd_poly_fill) e le punte smussate di 0,4 px. */
static bool fulmine_crea(gfx_mask *m)
{
	static const float p[] = {3.5f, -12.0f, -6.5f, 1.5f, -0.8f, 1.5f, -3.5f, 12.0f, 6.5f, -1.8f, 0.8f, -1.8f};
	const int n = 6;
	if (!gfx_mask_alloc(m, FULMINE_LATO, FULMINE_LATO))
		return false;
	for (int j = 0; j < FULMINE_LATO; j++)
		for (int i = 0; i < FULMINE_LATO; i++) {
			float x = (float)i + 0.5f - FULMINE_LATO * 0.5f, y = (float)j + 0.5f - FULMINE_LATO * 0.5f;
			float d = 1e9f;
			bool dentro = false;
			for (int a = 0, b = n - 1; a < n; b = a++) {
				float xa = p[2 * a], ya = p[2 * a + 1], xb = p[2 * b], yb = p[2 * b + 1];
				d = fminf(d, dist_segmento(x, y, xb, yb, xa, ya));
				if ((ya > y) != (yb > y) && x < (xb - xa) * (y - ya) / (yb - ya) + xa)
					dentro = !dentro;
			}
			m->a[(size_t)j * m->stride + i] = copertura((dentro ? -d : d) - 0.4f);
		}
	return true;
}

bool ags_menu_init(ags *s)
{
	if (!s->ram.px || !s->font)
		return false;
	bool ok = true;
	if (!s->small)
		s->small = fnt_open(AGS_PX_PICCOLO, false);
	if (!s->body_bold)
		s->body_bold = fnt_open(AGS_PX_TESTO, true);
	if (!s->small || !s->body_bold) {
		DW_LOGW("aggiorna: menu: font %s non disponibile: uso quello del testo", !s->small ? "piccolo" : "grassetto");
		ok = false;
		if (!s->small)
			s->small = s->body;
		if (!s->body_bold)
			s->body_bold = s->body;
	}
	if (!s->stato) {
		s->stato = fnt_open(AGS_PX_STATO, false);
		if (!s->stato) {
			DW_LOGW("aggiorna: menu: font della batteria non disponibile: uso quello del testo");
			s->stato = s->body;
			ok = false;
		}
	}
	if (!s->fulmine.a && !fulmine_crea(&s->fulmine)) {
		DW_LOGW("aggiorna: menu: fulmine della batteria non disponibile (memoria): in carica solo il verde");
		gfx_mask_free(&s->fulmine);
		ok = false;
	}
	if (!s->simboli) {
		s->simboli = simbolo_crea(&s->croce, 'X') && simbolo_crea(&s->cerchio, 'O');
		if (!s->simboli) {
			DW_LOGW("aggiorna: menu: simboli dei tasti non disponibili (memoria): le lettere X e O");
			gfx_mask_free(&s->croce);
			gfx_mask_free(&s->cerchio);
			ok = false;
		}
	}
	return ok;
}

void ags_simbolo(ags *s, char tasto, int cx, int cy, uint32_t col)
{
	if (!s->ram.px)
		return;
	if (tasto == '+') { /* frecce: croce piena */
		gfx_fill(&s->ram, cx - 3, cy - 9, 7, 19, col);
		gfx_fill(&s->ram, cx - 9, cy - 3, 19, 7, col);
		return;
	}
	if (!s->simboli) { /* ripiego: la lettera del tasto */
		const char *l = tasto == 'X' ? "X" : "O";
		fnt_draw(&s->ram, s->body, cx - fnt_measure(s->body, l) / 2, cy + AGS_PX_TESTO * 36 / 100, l, col, 255);
		return;
	}
	const gfx_mask *m = tasto == 'X' ? &s->croce : &s->cerchio;
	gfx_mask_blend(&s->ram, cx - m->w / 2, cy - m->h / 2, m, col, 255);
}

void ags_fulmine(ags *s, int cx, int cy, uint32_t col)
{
	if (s->ram.px && s->fulmine.a) /* come uig_icon del client: angolo in (cx - 15, cy - 15) */
		gfx_mask_blend(&s->ram, cx - s->fulmine.w / 2, cy - s->fulmine.h / 2, &s->fulmine, col, 255);
}

int ags_testo_tasti(ags *s, fnt_face *f, int px, int x, int base, const char *testo, uint32_t col, unsigned alpha,
                    uint32_t col_croce, uint32_t col_cerchio, bool disegna)
{
	if (!f || !testo)
		return 0;
	int mezza = (px * 36 + 50) / 100; /* metà dell'altezza delle maiuscole sopra la riga di base */
	char seg[160];
	size_t n = 0;
	int cx = x;
	for (const char *p = testo;; p++) {
		bool tok = p[0] == '{' && (p[1] == 'X' || p[1] == 'O' || p[1] == '+') && p[2] == '}';
		if (*p == '\0' || tok || n + 1 >= sizeof(seg)) {
			seg[n] = '\0';
			if (n)
				cx += disegna && s->ram.px ? fnt_draw(&s->ram, f, cx, base, seg, col, alpha) : fnt_measure(f, seg);
			n = 0;
			if (*p == '\0')
				break;
			if (tok) {
				if (disegna)
					ags_simbolo(s, p[1], cx + SIMBOLO_POSTO / 2 - 1, base - mezza,
					            p[1] == 'X' ? col_croce : p[1] == 'O' ? col_cerchio : col);
				cx += SIMBOLO_POSTO;
				p += 2;
				continue;
			}
		}
		seg[n++] = *p;
	}
	return cx - x;
}

void ags_presenta(ags *s)
{
	if (!s->ram.px)
		return;
	s->ultimo_us = (uint64_t)sceKernelGetProcessTimeWide();
	gfx_copy(&s->scr, &s->ram);
}

/* ------------------------------------------------------------ installazione e ritorno indietro */

/* misure e colori del menu di emergenza (menu_logica.h, menu.c): le due schermate si danno il cambio */
#define COL_VOCE GFX_RGB(200, 200, 196)
#define COL_SOTTO GFX_RGB(160, 161, 158)
#define COL_FASCIA GFX_RGB(40, 41, 44)
#define COL_BINARIO GFX_RGB(88, 90, 95)  /* barra vuota */
#define COL_BARRA GFX_RGB(194, 194, 190) /* barra piena */
#define COL_CROCE GFX_RGB(96, 136, 232)
#define COL_CERCHIO GFX_RGB(234, 60, 72)
#define LAV_RIGA_Y 236  /* riga di base di "File i di n" */
#define LAV_BARRA_Y 260
#define LAV_BARRA_H 12
#define LAV_AVVISO_Y 318
#define LAV_W (SCR_W - 2 * AGM_TESTO_X)

void ags_disegna_lavoro(ags *s, const ags_lavoro *l)
{
	gfx_surface *r = &s->ram;
	if (!r->px || !s->font || !s->small)
		return;
	gfx_fill(r, 0, 0, SCR_W, SCR_H, COL_BG);
	fnt_draw(r, s->title, AGM_TESTO_X, AGM_TITOLO_Y, l->titolo, COL_TEXT, 255);
	if (l->riga)
		fnt_draw(r, s->body, AGM_TESTO_X, LAV_RIGA_Y, l->riga, COL_TEXT, 255);
	if (l->tutti > 0) {
		int f = l->fatti < 0 ? 0 : l->fatti > l->tutti ? l->tutti : l->fatti;
		gfx_fill(r, AGM_TESTO_X, LAV_BARRA_Y, LAV_W, LAV_BARRA_H, COL_BINARIO);
		if (f > 0)
			gfx_fill(r, AGM_TESTO_X, LAV_BARRA_Y, LAV_W * f / l->tutti, LAV_BARRA_H, COL_BARRA);
	}
	if (l->avviso)
		fnt_draw(r, s->body, AGM_TESTO_X, LAV_AVVISO_Y, l->avviso, COL_VOCE, 255);
	gfx_fill(r, 0, AGM_FASCIA_Y, SCR_W, AGM_FASCIA_H, COL_FASCIA);
	if (l->fascia)
		ags_testo_tasti(s, s->small, AGS_PX_PICCOLO, AGM_LISTA_X, SCR_H - 18, l->fascia, COL_TEXT, 230, COL_CROCE,
		                COL_CERCHIO, true);
	char nome[64];
	const char *ver = ag_versione();
	snprintf(nome, sizeof(nome), AGM_NOME "%s%s", ver[0] ? " " : "", ver);
	fnt_draw(r, s->small, AGM_LISTA_X + AGM_LISTA_W - fnt_measure(s->small, nome), SCR_H - 18, nome, COL_SOTTO, 255);
	ags_presenta(s);
}
