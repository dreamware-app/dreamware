/* SPDX-License-Identifier: AGPL-3.0-or-later */
#include "font_vita.h"

#include "dw/log.h"

#include <psp2/pvf.h>

#include <ft2build.h>
#include FT_FREETYPE_H
#include FT_MULTIPLE_MASTERS_H

#include <stdlib.h>
#include <string.h>

#define MAX_FACES 8
/* simboli oltre U+00FF tenuti in cache dopo i primi 256 */
static const uint16_t k_extra[] = {0x2192, 0x2190, 0x2022, 0x2026, 0x2713, 0x00b7, 0x2014, 0x2013};
#define N_EXTRA (sizeof(k_extra) / sizeof(k_extra[0]))
#define N_GLYPHS (256 + N_EXTRA)
_Static_assert(N_GLYPHS == FNT_GLYPHS, "FNT_GLYPHS va aggiornato");

typedef struct {
	bool done;
	gfx_mask m;
	int left, top, adv;
} glyph;

struct fnt_face {
	float px;
	bool bold;
	ScePvfFontId font; /* regolare o bold */
	FT_Face ft;        /* font TTF (titoli): se c'è, si usa al posto di quello di sistema */
	int ascent;
	glyph g[N_GLYPHS];
};

static struct {
	ScePvfLibId lib;
	ScePvfFontId font, font_bold; /* font_bold: NULL se il sistema non ne ha uno */
	bool ok;
	fnt_face faces[MAX_FACES];
	int nfaces;
	FT_Library ftlib; /* FreeType, solo per i font TTF dei titoli */
} F;

static ScePvfPointer pvf_alloc(ScePvfPointer user, ScePvfU32 size)
{
	(void)user;
	return malloc(size);
}

static ScePvfPointer pvf_realloc(ScePvfPointer user, ScePvfPointer old, ScePvfU32 size)
{
	(void)user;
	return realloc(old, size);
}

static void pvf_free(ScePvfPointer user, ScePvfPointer p)
{
	(void)user;
	free(p);
}

bool fnt_init(void)
{
	if (F.ok)
		return true;
	ScePvfInitRec init;
	memset(&init, 0, sizeof(init));
	init.maxNumFonts = 4;
	init.allocFunc = pvf_alloc;
	init.reallocFunc = pvf_realloc;
	init.freeFunc = pvf_free;
	ScePvfError err = 0;
	F.lib = scePvfNewLib(&init, &err);
	if (!F.lib || err != 0) {
		DW_LOGE("font: scePvfNewLib: 0x%08x", (unsigned)err);
		return false;
	}
	scePvfSetResolution(F.lib, 72.0f, 72.0f); /* a 72 dpi un punto è un pixel */
	F.font = scePvfOpenDefaultLatinFontOnSharedMemory(F.lib, &err);
	if (!F.font || err != 0) {
		DW_LOGE("font: font latino di sistema non aperto: 0x%08x", (unsigned)err);
		scePvfDoneLib(F.lib);
		return false;
	}
	/* bold vero (meglio dell'ispessimento artificiale) */
	ScePvfFontStyleInfo st;
	memset(&st, 0, sizeof(st));
	st.familyCode = SCE_PVF_FAMILY_SANSERIF;
	st.style = SCE_PVF_STYLE_BOLD;
	st.languageCode = SCE_PVF_LANGUAGE_LATIN;
	ScePvfError e2 = 0;
	ScePvfFontIndex idx = scePvfFindOptimumFont(F.lib, &st, &e2);
	if (e2 == 0 && idx >= 0) {
		F.font_bold = scePvfOpen(F.lib, idx, 1, &e2);
		if (e2 != 0)
			F.font_bold = NULL;
	}
	DW_LOGI("font: bold di sistema %s (indice %d, 0x%08x)", F.font_bold ? "aperto" : "assente, uso l'ispessimento",
	        (int)idx, (unsigned)e2);
	F.ok = true;
	return true;
}

void fnt_term(void)
{
	for (int i = 0; i < F.nfaces; i++) {
		for (unsigned k = 0; k < N_GLYPHS; k++)
			gfx_mask_free(&F.faces[i].g[k].m);
		if (F.faces[i].ft)
			FT_Done_Face(F.faces[i].ft);
	}
	if (F.ftlib)
		FT_Done_FreeType(F.ftlib);
	if (F.font_bold)
		scePvfClose(F.font_bold);
	if (F.font)
		scePvfClose(F.font);
	if (F.lib)
		scePvfDoneLib(F.lib);
	memset(&F, 0, sizeof(F));
}

static void set_face(const fnt_face *f)
{
	scePvfSetCharSize(f->font, f->px, f->px);
	scePvfSetEmboldenRate(f->font, f->bold && f->font == F.font ? 6.0f : 0.0f);
}

fnt_face *fnt_open(float px, bool bold)
{
	if (!F.ok || F.nfaces >= MAX_FACES)
		return NULL;
	fnt_face *f = &F.faces[F.nfaces++];
	memset(f, 0, sizeof(*f));
	f->px = px;
	f->bold = bold;
	f->font = bold && F.font_bold ? F.font_bold : F.font;
	set_face(f);
	ScePvfFontInfo info;
	memset(&info, 0, sizeof(info));
	if (scePvfGetFontInfo(f->font, &info) >= 0)
		f->ascent = (int)((info.maxIGlyphMetrics.ascender64 + 32) >> 6);
	if (f->ascent <= 0)
		f->ascent = (int)(px * 0.8f);
	return f;
}

fnt_face *fnt_open_ttf(const char *path, float px, float weight)
{
	if (!F.ok || F.nfaces >= MAX_FACES)
		return NULL;
	if (!F.ftlib && FT_Init_FreeType(&F.ftlib) != 0) {
		DW_LOGW("font: FreeType non avviato");
		return NULL;
	}
	FT_Face face;
	FT_Error e = FT_New_Face(F.ftlib, path, 0, &face);
	if (e != 0) {
		DW_LOGW("font: %s non aperto (%d): uso il font di sistema", path, (int)e);
		return NULL;
	}
	/* font variabile: il peso sull'asse wght, gli altri assi al valore di serie */
	FT_MM_Var *mm = NULL;
	if (weight > 0.0f && FT_Get_MM_Var(face, &mm) == 0 && mm) {
		FT_Fixed coords[8];
		unsigned n = mm->num_axis < 8 ? mm->num_axis : 8;
		for (unsigned i = 0; i < n; i++) {
			coords[i] = mm->axis[i].def;
			if (mm->axis[i].tag == FT_MAKE_TAG('w', 'g', 'h', 't'))
				coords[i] = (FT_Fixed)(weight * 65536.0f);
		}
		FT_Set_Var_Design_Coordinates(face, n, coords);
		FT_Done_MM_Var(F.ftlib, mm);
	}
	FT_Set_Pixel_Sizes(face, 0, (FT_UInt)(px + 0.5f));
	fnt_face *f = &F.faces[F.nfaces++];
	memset(f, 0, sizeof(*f));
	f->px = px;
	f->ft = face;
	f->ascent = (int)(face->size->metrics.ascender >> 6);
	if (f->ascent <= 0)
		f->ascent = (int)(px * 0.8f);
	return f;
}

/* glifo da un font TTF: stessa forma della cache (maschera A8 con un pixel di margine) */
static void ft_glyph(fnt_face *f, unsigned code, glyph *g)
{
	if (FT_Load_Char(f->ft, code, FT_LOAD_RENDER | FT_LOAD_TARGET_NORMAL) != 0)
		return;
	FT_GlyphSlot sl = f->ft->glyph;
	g->adv = (int)((sl->advance.x + 32) >> 6);
	const FT_Bitmap *bm = &sl->bitmap;
	if (bm->width == 0 || bm->rows == 0 || bm->pixel_mode != FT_PIXEL_MODE_GRAY)
		return;
	if (!gfx_mask_alloc(&g->m, (int)bm->width + 2, (int)bm->rows + 2))
		return;
	for (unsigned y = 0; y < bm->rows; y++)
		memcpy(g->m.a + (size_t)(y + 1) * g->m.stride + 1, bm->buffer + (size_t)y * (size_t)bm->pitch, bm->width);
	g->left = sl->bitmap_left - 1;
	g->top = sl->bitmap_top + 1;
}

int fnt_ascent(const fnt_face *f)
{
	return f ? f->ascent : 0;
}

static int glyph_index(unsigned code)
{
	if (code < 256)
		return (int)code;
	for (unsigned i = 0; i < N_EXTRA; i++)
		if (k_extra[i] == code)
			return (int)(256 + i);
	return '?';
}

static unsigned index_code(int idx)
{
	return idx < 256 ? (unsigned)idx : k_extra[idx - 256];
}

static glyph *get_glyph(fnt_face *f, unsigned code)
{
	int idx = glyph_index(code);
	glyph *g = &f->g[idx];
	if (g->done)
		return g;
	g->done = true;
	if (f->ft) {
		ft_glyph(f, index_code(idx), g);
		return g;
	}
	set_face(f);
	ScePvfCharCode cc = (ScePvfCharCode)index_code(idx);
	ScePvfCharInfo ci;
	memset(&ci, 0, sizeof(ci));
	if (scePvfGetCharInfo(f->font, cc, &ci) < 0)
		return g;
	g->adv = (int)((ci.glyphMetrics.horizontalAdvance64 + 32) >> 6);
	/* I campi bitmap* di ScePvfCharInfo restano a zero: la dimensione
	 * dell'immagine si chiede a parte e la posizione viene dalle metriche (26.6). */
	ScePvfIrect rect;
	memset(&rect, 0, sizeof(rect));
	int rrect = scePvfGetCharImageRect(f->font, cc, &rect);
	int bx64 = ci.glyphMetrics.horizontalBearingX64, by64 = ci.glyphMetrics.horizontalBearingY64;
	/* Un pixel di margine su ogni lato: la sfumatura dei bordi può uscire dal
	 * rettangolo del glifo (senza margine si perdeva, il testo piccolo era tagliato
	 * in alto). Linea di base su una riga intera: testo più nitido. */
	int left_px = bx64 >> 6, top_px = (by64 + 63) >> 6;
	int mw = rect.width + 3, mh = rect.height + 3;
	if (rrect < 0 || rect.width == 0 || rect.height == 0 || !gfx_mask_alloc(&g->m, mw, mh))
		return g;
	ScePvfUserImageBufferRec ib;
	memset(&ib, 0, sizeof(ib));
	ib.pixelFormat = SCE_PVF_USERIMAGE_DIRECT8;
	/* penna dentro la bitmap: il glifo inizia almeno a un pixel dal bordo */
	ib.xPos64 = (1 - left_px) * 64;
	ib.yPos64 = (top_px + 1) * 64;
	ib.rect.width = (ScePvfU16)mw;
	ib.rect.height = (ScePvfU16)mh;
	ib.bytesPerLine = (ScePvfU16)mw;
	ib.buffer = g->m.a;
	int rimg = scePvfGetCharGlyphImage(f->font, cc, &ib);
	if (rimg < 0) {
		gfx_mask_free(&g->m);
		return g;
	}
	g->left = left_px - 1;
	g->top = top_px + 1;
	return g;
}

/* prossimo carattere UTF-8 (sequenze non valide: un byte alla volta) */
unsigned fnt_next_code(const char **p)
{
	const unsigned char *s = (const unsigned char *)*p;
	unsigned c = s[0];
	if (c < 0x80) {
		*p += 1;
		return c;
	}
	if ((c & 0xe0) == 0xc0 && (s[1] & 0xc0) == 0x80) {
		*p += 2;
		return ((c & 0x1f) << 6) | (s[1] & 0x3f);
	}
	if ((c & 0xf0) == 0xe0 && (s[1] & 0xc0) == 0x80 && (s[2] & 0xc0) == 0x80) {
		*p += 3;
		return ((c & 0x0f) << 12) | ((s[1] & 0x3f) << 6) | (s[2] & 0x3f);
	}
	if ((c & 0xf8) == 0xf0 && (s[1] & 0xc0) == 0x80 && (s[2] & 0xc0) == 0x80 && (s[3] & 0xc0) == 0x80) {
		*p += 4; /* fuori dal piano di base (emoji): un solo segno, non quattro */
		return ((c & 0x07) << 18) | ((s[1] & 0x3f) << 12) | ((s[2] & 0x3f) << 6) | (s[3] & 0x3f);
	}
	*p += 1;
	return '?';
}

int fnt_draw(gfx_surface *s, fnt_face *f, int x, int baseline, const char *utf8, uint32_t color, unsigned alpha)
{
	if (!f || !utf8)
		return 0;
	int x0 = x;
	while (*utf8) {
		glyph *g = get_glyph(f, fnt_next_code(&utf8));
		if (g->m.a)
			gfx_mask_blend(s, x + g->left, baseline - g->top, &g->m, color, alpha);
		x += g->adv;
	}
	return x - x0;
}

int fnt_measure(fnt_face *f, const char *utf8)
{
	if (!f || !utf8)
		return 0;
	int w = 0;
	while (*utf8)
		w += get_glyph(f, fnt_next_code(&utf8))->adv;
	return w;
}

void fnt_get_glyph(fnt_face *f, unsigned code, fnt_glyph *out)
{
	glyph *g = get_glyph(f, code);
	out->mask = g->m.a ? &g->m : NULL;
	out->left = g->left;
	out->top = g->top;
	out->adv = g->adv;
	out->face = (int)(f - F.faces);
	out->index = (int)(g - f->g);
}
