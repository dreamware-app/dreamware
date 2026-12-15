/* SPDX-License-Identifier: AGPL-3.0-or-later */
#include "ui_gpu.h"

#include "dw/atlas.h"
#include "dw/log.h"
#include "dw/net.h" /* dw_time_us */

#include <psp2/kernel/sysmem.h>
#include <vita2d.h>

#include <math.h>
#include <stdio.h>
#include <string.h>

#define BG_STEP 40 /* passo della griglia del motivo dello sfondo */
#define SLICE 6 /* lato degli angoli del pannello (raggio 3 + bordo sfumato): angoli quasi vivi, tema piatto */
#define TONDI 16  /* raggi diversi per uig_tondo (oggi ne servono una dozzina); uno in più si disegna a spigoli */
#define TONDO_MAX 40

/* Glifi in un atlante: poche texture grandi a 8 bit (la copertura fa da trasparenza,
 * colore bianco: U8_R111), riempite a ripiani (dw/atlas.h). Una texture per glifo
 * prendeva 256 KiB di CDRAM l'una (il minimo di un blocco): 88 glifi già nel primo
 * menu, 237 dopo qualche schermata, e la CDRAM per il video finiva (OSSERVAZIONI,
 * 2026-12-09). La prima pagina (1 MiB) si prende all'avvio; le altre, solo se
 * servono, in RAM: dopo l'avvio l'interfaccia non prende più CDRAM. */
#define ATLAS_W 1024
#define ATLAS_H 1024
#define ATLAS_PAGES 4
#define GLYPH_PAD 1 /* aria fra i glifi (disegnati 1:1, senza interpolazione) */

enum { GLYPH_NEW, GLYPH_READY, GLYPH_NONE };

typedef struct {
	uint16_t x, y, w, h;
	uint8_t page, state;
} glyph_slot;

static struct {
	bool ok;
	vita2d_texture *icon[UIG_ICON_COUNT], *panel, *light, *grad;
	uint32_t band; /* fascia in basso del tema */
	glyph_slot glyph[8][FNT_GLYPHS]; /* glifi dei nostri font, nell'atlante alla prima occorrenza */
	vita2d_texture *page[ATLAS_PAGES];
	dw_atlas atlas[ATLAS_PAGES];
	int n_page;
	unsigned n_glyph;  /* glifi nell'atlante */
	uint32_t glyph_px; /* pixel dell'atlante occupati (con l'aria) */
	bool atlas_full_logged;
	fnt_face *font[UIG_F_COUNT];
	vita2d_texture *qr; /* codice QR in vista (uig_qr_set), un pixel per modulo, in RAM */
	struct {
		int r;
		vita2d_texture *t;
	} disco[TONDI]; /* un disco per raggio, per gli angoli di uig_tondo: si crea al primo uso */
} U;

/* ------------------------------------------------------------ forme (distanza con segno) */

static float clampf(float v, float lo, float hi)
{
	return v < lo ? lo : v > hi ? hi : v;
}

static float sd_round_box(float x, float y, float hx, float hy, float r)
{
	float qx = fabsf(x) - hx + r, qy = fabsf(y) - hy + r;
	float ox = qx > 0 ? qx : 0, oy = qy > 0 ? qy : 0;
	float in = qx > qy ? qx : qy;
	return sqrtf(ox * ox + oy * oy) + (in < 0 ? in : 0) - r;
}

static float sd_segment(float x, float y, float ax, float ay, float bx, float by)
{
	float px = x - ax, py = y - ay, dx = bx - ax, dy = by - ay;
	float h = clampf((px * dx + py * dy) / (dx * dx + dy * dy), 0.0f, 1.0f);
	float ex = px - dx * h, ey = py - dy * h;
	return sqrtf(ex * ex + ey * ey);
}

#define PI_F 3.14159265f
#define HW_CAT 3.25f /* metà tratto delle categorie: 6,5 px su 96 */
#define HW_IT 1.5f   /* metà tratto delle voci: 3 px su 40 */

static float vlen(float x, float y)
{
	return sqrtf(x * x + y * y);
}

static float sd_circle(float x, float y, float cx, float cy, float r)
{
	return vlen(x - cx, y - cy) - r;
}

/* arco di raggio r intorno a (cx,cy), largo 2*ah intorno alla direzione am
 * (radianti in -pi..pi, y in giù: -pi/2 = in alto); distanza esatta, estremi tondi */
static float sd_arc(float x, float y, float cx, float cy, float r, float am, float ah)
{
	float px = x - cx, py = y - cy;
	float d = atan2f(py, px) - am;
	if (d > PI_F)
		d -= 2.0f * PI_F;
	else if (d < -PI_F)
		d += 2.0f * PI_F;
	if (fabsf(d) <= ah)
		return fabsf(vlen(px, py) - r);
	float e = d > 0.0f ? am + ah : am - ah;
	return vlen(px - r * cosf(e), py - r * sinf(e));
}

/* spezzata di n punti {x0,y0,x1,y1,...} (chiusa se closed): distanza dalla linea */
static float sd_path(float x, float y, const float *p, int n, bool closed)
{
	float d = 1e9f;
	for (int i = 0; i + 1 < n; i++)
		d = fminf(d, sd_segment(x, y, p[2 * i], p[2 * i + 1], p[2 * i + 2], p[2 * i + 3]));
	if (closed)
		d = fminf(d, sd_segment(x, y, p[2 * n - 2], p[2 * n - 1], p[0], p[1]));
	return d;
}

/* ingranaggio pieno: disco di raggio rb più n denti (rettangoli arrotondati da
 * rb/2 a rt, mezza larghezza th); si piega sul dente più vicino, distanza esatta fuori */
static float sd_gear(float x, float y, float rb, float rt, float th, int n)
{
	float step = 2.0f * PI_F / (float)n;
	float a = roundf(atan2f(y, x) / step) * step;
	float c = cosf(a), s = sinf(a);
	float u = x * c + y * s, v = y * c - x * s;
	float tooth = sd_round_box(u - (rt + 0.5f * rb) * 0.5f, v, (rt - 0.5f * rb) * 0.5f, th, 1.5f);
	return fminf(vlen(x, y) - rb, tooth);
}

/* la D di Dreamware (unità da 96): gambo da x -26 a 2, alto e basso ±30, mezzo
 * cerchio di raggio 30 centrato a x -4. Il cerchio è tagliato a x >= -16, dentro il
 * gambo: così i bordi interni restano lontani e non si vede nessuna giuntura */
static float sd_dmark(float x, float y)
{
	float stem = sd_round_box(x + 12.0f, y, 14.0f, 30.0f, 6.0f);
	float bowl = fmaxf(sd_circle(x, y, -4.0f, 0.0f, 30.0f), -16.0f - x);
	return fminf(stem, bowl);
}

/* poligono chiuso pieno di n vertici {x0,y0,...}: distanza dal contorno, negativa dentro
 * (pari/dispari sui lati) */
static float sd_poly_fill(float x, float y, const float *p, int n)
{
	float d = sd_path(x, y, p, n, true);
	bool in = false;
	for (int i = 0, j = n - 1; i < n; j = i++) {
		float xi = p[2 * i], yi = p[2 * i + 1], xj = p[2 * j], yj = p[2 * j + 1];
		if ((yi > y) != (yj > y) && x < (xj - xi) * (y - yi) / (yj - yi) + xi)
			in = !in;
	}
	return in ? -d : d;
}

/* raccordo di un vertice per sd_fillet_poly: arco di centro (cx,cy) e raggio r fra il
 * punto di tangenza (ax,ay), sul lato che arriva dal vertice precedente, e (bx,by),
 * sul lato che va al successivo; o è il verso dell'arco (+1 o -1) */
typedef struct {
	float cx, cy, r, o, ax, ay, bx, by;
} fillet_t;

/* poligono chiuso di n vertici {x0,y0,x1,y1,...} con l'angolo i raccordato da un arco
 * di raggio r[i] tangente ai due lati (angoli convessi o concavi, niente vertici
 * allineati). Su ogni lato le due tangenti, r / tan(angolo / 2) a ciascun capo, devono
 * lasciare un pezzo dritto: i raccordi non si toccano. Si calcola una volta sola */
static void fillet_poly_init(fillet_t *f, const float *p, const float *r, int n)
{
	for (int i = 0; i < n; i++) {
		int a = (i + n - 1) % n, b = (i + 1) % n;
		float vx = p[2 * i], vy = p[2 * i + 1];
		float ux = p[2 * a] - vx, uy = p[2 * a + 1] - vy, wx = p[2 * b] - vx, wy = p[2 * b + 1] - vy;
		float lu = vlen(ux, uy), lw = vlen(wx, wy);
		ux /= lu;
		uy /= lu;
		wx /= lw;
		wy /= lw;
		float c = ux * wx + uy * wy;                      /* coseno dell'angolo al vertice */
		float t = r[i] * sqrtf((1.0f + c) / (1.0f - c)); /* tangente: r / tan(angolo / 2) */
		float hx = ux + wx, hy = uy + wy;                 /* bisettrice: il centro è a r / sin(angolo / 2) */
		float s = r[i] / (sqrtf((1.0f - c) * 0.5f) * vlen(hx, hy));
		fillet_t *q = &f[i];
		q->cx = vx + hx * s;
		q->cy = vy + hy * s;
		q->r = r[i];
		q->ax = vx + ux * t;
		q->ay = vy + uy * t;
		q->bx = vx + wx * t;
		q->by = vy + wy * t;
		q->o = (q->ax - q->cx) * (q->by - q->cy) - (q->ay - q->cy) * (q->bx - q->cx) < 0.0f ? -1.0f : 1.0f;
	}
}

/* distanza esatta dal contorno (linea, senza tratto: il tratto si fa con "- HW_CAT").
 * Ogni arco conta solo dentro lo spicchio fra i suoi estremi (meno di mezzo giro):
 * fuori, il punto più vicino è un estremo, che è anche il capo di un lato dritto */
static float sd_fillet_poly(float x, float y, const fillet_t *f, int n)
{
	float d = 1e9f;
	for (int i = 0; i < n; i++) {
		const fillet_t *q = &f[i], *nx = &f[(i + 1) % n];
		float px = x - q->cx, py = y - q->cy;
		if (q->o * ((q->ax - q->cx) * py - (q->ay - q->cy) * px) >= 0.0f &&
		    q->o * (px * (q->by - q->cy) - py * (q->bx - q->cx)) >= 0.0f)
			d = fminf(d, fabsf(vlen(px, py) - q->r));
		d = fminf(d, sd_segment(x, y, q->bx, q->by, nx->ax, nx->ay));
	}
	return d;
}

/* arco da A a B con freccia s (s > 0: si gonfia a destra di chi va da A a B, con y in
 * giù; s < 0 dall'altra parte; mai 0, e |s| meno di metà della corda); distanza esatta,
 * estremi tondi come sd_segment */
static float sd_bow(float x, float y, float ax, float ay, float bx, float by, float s)
{
	float dx = bx - ax, dy = by - ay, l = vlen(dx, dy);
	float r = (0.25f * l * l + s * s) / (2.0f * s); /* raggio, con il segno di s */
	float k = (r - s) / l; /* il centro sta oltre il punto medio, dalla parte opposta alla freccia */
	float cx = 0.5f * (ax + bx) + dy * k, cy = 0.5f * (ay + by) - dx * k;
	float px = x - cx, py = y - cy, ux = ax - cx, uy = ay - cy, vx = bx - cx, vy = by - cy;
	float cr = ux * vy - uy * vx;
	if ((ux * py - uy * px) * cr >= 0.0f && (px * vy - py * vx) * cr >= 0.0f) /* dentro lo spicchio */
		return fabsf(vlen(px, py) - fabsf(r));
	return fminf(vlen(x - ax, y - ay), vlen(x - bx, y - by));
}

/* PS5 in piedi vista di fronte: i due fianchi, più alti del corpo, e in mezzo il corpo
 * scuro (il vuoto fra -c e c, senza contorno). Ogni fianco: bordo interno dritto da it a
 * ib, bordo in alto incavato (freccia st < 0) che sale alla punta (tx,ty), bordo esterno
 * incavato verso il corpo (freccia so) fino alla punta in basso (bx,by), bordo in basso
 * dritto. La punta in alto sporge di più: i fianchi si aprono verso l'alto. */
typedef struct {
	float c, it, ib, tx, ty, bx, by, st, so;
	float lo;  /* riga dei pannelli più sottile del contorno: tanto in meno di metà tratto */
	int snap;  /* voce da 40 px: riga su mezzo pixel, così resta netta */
} ps5_shape;

/* Fianchi che si aprono con misura (richieste dell'utente: meno accentuata della prima
 * versione, e punte in alto ancora più contenute): le punte superiori sporgono poco oltre
 * quelle inferiori e appena sopra il corpo, bordi appena incavati.
 * Fra i fianchi uno spazio sottile quanto la riga dei pannelli (richiesta dell'utente;
 * provato anche il supporto ad anello sotto: scartato, l'utente preferisce senza).
 * categoria (96 px): x ±21,65, y da -36,75 a 37,25 col tratto; 3,3 px fra i fianchi */
static const ps5_shape PS5_CAT = {4.9f, -29.0f, 30.0f, 18.4f, -33.5f, 17.4f, 34.0f, -1.0f, 2.4f, 1.6f, 0}; /* riga 3,3 px */
/* voce (40 px), centrata a x -4,5: bordi interni a -7 e -2, interi e quindi netti (vedi item_sd);
 * 2 px fra i fianchi come la riga */
static const ps5_shape PS5_IT = {2.5f, -13.0f, 13.0f, 8.8f, -15.0f, 8.5f, 15.0f, -0.5f, 0.9f, 0.5f, 1}; /* riga 2 px */
#define PS5_IT_X (-4.5f)

/* linea della PS5 (senza tratto), x dal centro della forma */
static float ps5_line(float x, float y, const ps5_shape *g)
{
	float u = -fabsf(x); /* simmetrica: si lavora sul fianco sinistro */
	float d = sd_segment(u, y, -g->c, g->it, -g->c, g->ib);
	d = fminf(d, sd_bow(u, y, -g->c, g->it, -g->tx, g->ty, g->st));
	d = fminf(d, sd_bow(u, y, -g->tx, g->ty, -g->bx, g->by, -g->so));
	d = fminf(d, sd_segment(u, y, -g->bx, g->by, -g->c, g->ib));
	/* riga orizzontale dei pannelli a 4/7 dell'altezza, più sottile del contorno, come
	 * sulla PS5 vera (richieste dell'utente): dal bordo interno a quello esterno (stimato
	 * con una parabola fra le punte; il capo finisce dentro il tratto del bordo) */
	float yl = g->by - (g->by - g->ty) * (4.0f / 7.0f);
	if (g->snap)
		yl = floorf(yl) + 0.5f;
	float t = (yl - g->ty) / (g->by - g->ty);
	float xo = g->tx + (g->bx - g->tx) * t - g->so * 4.0f * t * (1.0f - t);
	return fminf(d, sd_segment(u, y, -g->c, yl, -xo, yl) + g->lo);
}

/* icone delle categorie, 96 px, coordinate centrate */
static float icon_sd(int k, float x, float y)
{
	const float w = HW_CAT;
	switch (k) {
	case UIG_ICON_CONSOLE: /* PS5 in piedi, di fronte: x ±28,75, y ±37,75 */
		return ps5_line(x, y, &PS5_CAT) - w;
	case UIG_ICON_GAME: { /* DualSense stilizzato: spalle strette, impugnature lunghe e tonde, touchpad appeso al bordo, croce, quattro tasti, due stick: x ±40, y da -31 a 31,3 */
		static const float pts[] = {
			-26.0f,  -27.75f, 26.0f, -27.75f, /* spalle (raggio 12): il bordo esterno in alto cade su y -31 */
			36.75f,  -14.25f, 36.75f, 37.75f, /* fianco (23,75) e punta tonda dell'impugnatura destra (9) */
			0.0f,    8.5f,                    /* arco fra le impugnature (14) */
			-36.75f, 37.75f, -36.75f, -14.25f,
		};
		static const float rad[] = {12.0f, 12.0f, 23.75f, 9.0f, 14.0f, 9.0f, 23.75f};
		static const float tpp[] = {-13.0f, -27.75f, 13.0f, -27.75f, 8.0f, -14.75f, -8.0f, -14.75f}; /* touchpad: trapezio sul bordo */
		static const float tpr[] = {2.0f, 2.0f, 4.5f, 4.5f};
		static fillet_t body[7], pad[4];
		static bool ready = false;
		if (!ready) {
			fillet_poly_init(body, pts, rad, 7);
			fillet_poly_init(pad, tpp, tpr, 4);
			ready = true;
		}
		float d = fminf(sd_fillet_poly(x, y, body, 7), sd_fillet_poly(x, y, pad, 4));
		d = fminf(d, sd_segment(x, y, -25.0f, -7.75f, -15.0f, -7.75f)); /* croce, bracci di 5 */
		d = fminf(d, sd_segment(x, y, -20.0f, -12.75f, -20.0f, -2.75f));
		float u = fabsf(x - 20.0f), v = fabsf(y + 7.75f); /* quattro tasti a rombo: 6,75 dal centro, raggio 2,75 */
		float keys = fminf(sd_circle(u, v, 6.75f, 0.0f, 2.75f), sd_circle(u, v, 0.0f, 6.75f, 2.75f));
		float sticks = sd_circle(fabsf(x), y, 9.25f, 2.5f, 4.5f); /* stick bassi, più grandi dei tasti */
		return fminf(d - w, fminf(keys, sticks)); /* aria fra i pezzi: almeno 3,7 */
	}
	case UIG_ICON_VITA: { /* portatile: corpo 80x54,5, schermo largo, due stick (aria 5,5 e 4,25) */
		float body = fabsf(sd_round_box(x, y, 36.75f, 24.0f, 20.0f)) - w;
		float screen = fabsf(sd_round_box(x, y, 14.0f, 10.5f, 3.0f)) - w;
		float sticks = sd_circle(fabsf(x), y, 26.0f, 0.0f, 3.25f);
		return fminf(body, fminf(screen, sticks));
	}
	case UIG_ICON_DREAMWARE: /* la D: x ±29,25, y ±33,25 */
		return fabsf(sd_dmark(x, y)) - w;
	default:
		return 1e9f;
	}
}

/* Voci, 40 px. make_shape passa x + 0,5 e y + 0,5: qui i centri dei pixel cadono su
 * coordinate intere, così un tratto da 3 px orizzontale o verticale messo su una
 * coordinata intera copre esattamente 3 pixel ed è netto come gli altri (su una
 * coordinata intera del sistema centrato sarebbe 2 pixel pieni e 2 a metà). Tutta
 * l'icona risulta spostata di mezzo pixel in alto a sinistra: non si vede.
 * Il punto di stato, disegnato a (UIG_IT_DOT_X, UIG_IT_DOT_Y) dal centro, qui sta a +0,5. */
#define IT_DOT_CX (UIG_IT_DOT_X + 0.5f)
#define IT_DOT_CY (UIG_IT_DOT_Y + 0.5f)

/* incavo di raggio 7,5 intorno a (cx,cy): il punto ha raggio 5,5, restano 2 px d'aria */
static float notch(float d, float x, float y, float cx, float cy)
{
	return fmaxf(d, 7.5f - vlen(x - cx, y - cy));
}

/* "spento" del microfono: barra diagonale con 3 px d'aria intorno */
static float slashed(float d, float x, float y)
{
	float s = sd_segment(x, y, -13.0f, -13.0f, 13.0f, 13.0f);
	return fminf(fmaxf(d, HW_IT + 3.0f - s), s - HW_IT);
}

/* altoparlante (linea, senza tratto): bordi verticali a x -13 e -2 */
static float speaker(float x, float y)
{
	static const float sp[] = {-13, -5, -8, -5, -2, -11, -2, 11, -8, 5, -13, 5};
	return sd_path(x, y, sp, 6, true);
}

/* icone delle voci, 40 px (coordinate con i centri dei pixel sugli interi, vedi sopra) */
static float item_sd(int k, float x, float y)
{
	const float w = HW_IT;
	switch (k) {
	case UIG_IT_PS5: /* PS5 di fronte, incavo concentrico al punto di stato */
		return notch(ps5_line(x - PS5_IT_X, y, &PS5_IT) - w, x, y, IT_DOT_CX, IT_DOT_CY);
	case UIG_IT_ADD_PS5: { /* stessa PS5, "+" al posto del punto (bracci su coordinate intere) */
		float px = x - UIG_IT_DOT_X, py = y - UIG_IT_DOT_Y;
		float plus = fminf(sd_segment(px, py, -4.0f, 0.0f, 4.0f, 0.0f), sd_segment(px, py, 0.0f, -4.0f, 0.0f, 4.0f));
		return fminf(notch(ps5_line(x - PS5_IT_X, y, &PS5_IT) - w, x, y, UIG_IT_DOT_X, UIG_IT_DOT_Y), plus - w);
	}
	case UIG_IT_SEARCH: /* lente */
		return fminf(fabsf(sd_circle(x, y, -2.5f, -2.5f, 9.5f)), sd_segment(x, y, 4.2f, 4.2f, 12.5f, 12.5f)) - w;
	case UIG_IT_ACCOUNT: /* testa e spalle (arco di ±70° verso l'alto), 3,5 px d'aria */
		return fminf(fabsf(sd_circle(x, y, 0.0f, -8.0f, 5.5f)), sd_arc(x, y, 0.0f, 17.0f, 13.0f, -PI_F / 2, 1.2217f)) - w;
	case UIG_IT_REKEY: { /* chiave: occhio, gambo, due denti */
		float d = fabsf(sd_circle(x, y, -8.0f, 0.0f, 6.0f));
		d = fminf(d, sd_segment(x, y, -2.0f, 0.0f, 15.0f, 0.0f));
		d = fminf(d, sd_segment(x, y, 8.0f, 0.0f, 8.0f, 6.0f));
		d = fminf(d, sd_segment(x, y, 15.0f, 0.0f, 15.0f, 6.0f));
		return d - w;
	}
	case UIG_IT_QUALITY: { /* schermo con il triangolo di riproduzione pieno (dettaglio) */
		float scr = fabsf(sd_round_box(x, y, 15.0f, 11.0f, 3.0f)) - w;
		float tri = fmaxf(-3.5f - x, 0.5145f * (x - 6.5f) + 0.8575f * fabsf(y)); /* (-3.5,±6) (6.5,0) */
		return fminf(scr, tri);
	}
	case UIG_IT_TEARING: /* le due metà dello schermo sfalsate di 8 px, 3 px d'aria */
		return fminf(fabsf(sd_round_box(x + 4.0f, y + 7.5f, 12.0f, 4.5f, 2.5f)),
		             fabsf(sd_round_box(x - 4.0f, y - 7.5f, 12.0f, 4.5f, 2.5f))) - w;
	case UIG_IT_STATS: /* tre colonne */
		return fminf(sd_segment(x, y, -11.0f, 12.0f, -11.0f, 2.0f),
		             fminf(sd_segment(x, y, 0.0f, 12.0f, 0.0f, -12.0f), sd_segment(x, y, 11.0f, 12.0f, 11.0f, -3.0f))) - w;
	case UIG_IT_MIC:
	case UIG_IT_MIC_OFF: { /* capsula, forcella (±100° verso il basso), asta, base; 3 px d'aria */
		float d = fabsf(sd_round_box(x, y + 7.0f, 5.0f, 8.0f, 5.0f));
		d = fminf(d, sd_arc(x, y, 0.0f, -3.0f, 11.0f, PI_F / 2, 1.745f));
		d = fminf(d, sd_segment(x, y, 0.0f, 8.0f, 0.0f, 15.0f));
		d = fminf(d, sd_segment(x, y, -6.0f, 15.0f, 6.0f, 15.0f));
		d -= w;
		return k == UIG_IT_MIC_OFF ? slashed(d, x, y) : d;
	}
	case UIG_IT_REAR: { /* retro della Vita: le due zone negli angoli in alto, chiuse da una L */
		static const float zn[] = {15, -1, 7, -1, 7, -11};
		return fminf(fabsf(sd_round_box(x, y, 15.0f, 11.0f, 6.0f)), sd_path(fabsf(x), y, zn, 3, false)) - w;
	}
	case UIG_IT_POWER: /* anello aperto in alto (80°) e barretta */
		return fminf(sd_arc(x, y, 0.0f, 2.5f, 13.0f, PI_F / 2, 2.4435f), sd_segment(x, y, 0.0f, -15.5f, 0.0f, -2.0f)) - w;
	case UIG_IT_SWAP: { /* scambio: freccia in alto verso destra, in basso verso sinistra */
		float d = sd_segment(x, y, -13.0f, -6.0f, 13.0f, -6.0f);
		d = fminf(d, sd_segment(x, y, 13.0f, -6.0f, 7.5f, -11.5f));
		d = fminf(d, sd_segment(x, y, 13.0f, -6.0f, 7.5f, -0.5f));
		d = fminf(d, sd_segment(x, y, -13.0f, 6.0f, 13.0f, 6.0f));
		d = fminf(d, sd_segment(x, y, -13.0f, 6.0f, -7.5f, 0.5f));
		d = fminf(d, sd_segment(x, y, -13.0f, 6.0f, -7.5f, 11.5f));
		return d - w;
	}
	case UIG_IT_RESTART: { /* arco da -60° a 240° (raggio 13 come Spegni), punta in alto a sinistra verso l'apertura */
		float d = sd_arc(x, y, 0.0f, 0.0f, 13.0f, PI_F / 2, 2.618f);
		d = fminf(d, sd_segment(x, y, -6.5f, -11.26f, -12.3f, -12.81f));
		d = fminf(d, sd_segment(x, y, -6.5f, -11.26f, -8.05f, -5.46f));
		return d - w;
	}
	case UIG_IT_WIFI: { /* punto e tre archi (±45°), 4 px d'aria; centrato nella tela (x 0,5) */
		float d = sd_circle(x, y, 0.5f, 11.0f, 2.5f);
		for (int i = 0; i < 3; i++)
			d = fminf(d, sd_arc(x, y, 0.5f, 11.0f, 9.0f + 7.0f * (float)i, -PI_F / 2, PI_F / 4) - w);
		return d;
	}
	case UIG_IT_BRIGHT: { /* sole: anello e otto raggi, 3 px d'aria */
		float d = fabsf(sd_circle(x, y, 0.0f, 0.0f, 5.0f));
		for (int i = 0; i < 8; i++) {
			float c = cosf((float)i * PI_F / 4), s = sinf((float)i * PI_F / 4);
			d = fminf(d, sd_segment(x, y, 11.0f * c, 11.0f * s, 15.0f * c, 15.0f * s));
		}
		return d - w;
	}
	case UIG_IT_GEAR: /* ingranaggio a sei denti, vuoto, con il foro */
		return fminf(fabsf(sd_gear(x, y, 11.0f, 15.5f, 3.0f, 6)), fabsf(sd_circle(x, y, 0.0f, 0.0f, 4.0f))) - w;
	case UIG_IT_AUTOSTART: { /* freccia che entra in una cornice */
		static const float br[] = {4, -14, 14, -14, 14, 14, 4, 14};
		static const float ar[] = {1, -6, 7, 0, 1, 6};
		float d = fminf(sd_path(x, y, br, 4, false), sd_path(x, y, ar, 3, false));
		return fminf(d, sd_segment(x, y, -14.0f, 0.0f, 7.0f, 0.0f)) - w;
	}
	case UIG_IT_SOUND: { /* altoparlante e due onde (±40°), 3 px d'aria */
		float d = speaker(x, y);
		d = fminf(d, sd_arc(x, y, -2.0f, 0.0f, 8.0f, 0.0f, 0.698f));
		d = fminf(d, sd_arc(x, y, -2.0f, 0.0f, 14.0f, 0.0f, 0.698f));
		return d - w;
	}
	case UIG_IT_SOUND_OFF: /* altoparlante muto: una x al posto delle onde (la barra lasciava schegge) */
		return fminf(speaker(x, y), fminf(sd_segment(x, y, 4.0f, -4.0f, 12.0f, 4.0f), sd_segment(x, y, 4.0f, 4.0f, 12.0f, -4.0f))) - w;
	case UIG_IT_ANIM: /* luci dello sfondo: due anelli e un punto */
		return fminf(fminf(fabsf(sd_circle(x, y, -6.0f, 4.0f, 8.5f)), fabsf(sd_circle(x, y, 10.0f, -8.0f, 5.0f))) - w,
		             sd_circle(x, y, 11.0f, 10.0f, 2.5f));
	case UIG_IT_VERSION: /* la D a metà misura (gambo a x -13, y ±15: bordi netti), s * f(p / s) */
		return fabsf(0.5f * sd_dmark(x * 2.0f, y * 2.0f)) - w;
	case UIG_IT_LICENSE: { /* foglio con l'angolo piegato (9 px) e due righe */
		static const float pg[] = {-11, -15, 2, -15, 11, -6, 11, 15, -11, 15};
		static const float fd[] = {2, -15, 2, -6, 11, -6};
		float d = fminf(sd_path(x, y, pg, 5, true), sd_path(x, y, fd, 3, false));
		d = fminf(d, fminf(sd_segment(x, y, -5.0f, 1.0f, 5.0f, 1.0f), sd_segment(x, y, -5.0f, 7.0f, 5.0f, 7.0f)));
		return d - w;
	}
	case UIG_IT_CREDITS: { /* cuore: rombo (semidiagonale 12) e due cerchi sui lati alti */
		const float c = 1.24f, h = 8.485f;
		float u = (x + y - c) * 0.7071f, v = (y - c - x) * 0.7071f;
		float heart = fminf(sd_round_box(u, v, h, h, 1.0f), sd_circle(fabsf(x), y, 6.0f, c - 6.0f, h));
		return fabsf(heart) - w;
	}
	case UIG_IT_LINGUA: { /* globo: cerchio, equatore e un meridiano (due archi da polo a polo, 6,5 px ai lati) */
		float d = fabsf(sd_circle(x, y, 0.0f, 0.0f, 14.0f));
		d = fminf(d, sd_segment(x, y, -14.0f, 0.0f, 14.0f, 0.0f));
		float m = fabsf(sd_circle(fabsf(x), y, -11.83f, 0.0f, 18.33f));
		return fminf(d, fmaxf(m, sd_circle(x, y, 0.0f, 0.0f, 14.0f))) - w;
	}
	default:
		return 1e9f;
	}
}

/* copertura 0..255 da una distanza con segno (bordo sfumato di un pixel) */
static uint8_t cov(float d)
{
	return (uint8_t)(clampf(0.5f - d, 0.0f, 1.0f) * 255.0f + 0.5f);
}

/* ------------------------------------------------------------ texture */

static vita2d_texture *texture_in_ram(unsigned w, unsigned h, SceGxmTextureFormat format);

/* texture bianca con la copertura come trasparenza; premul: colore = trasparenza
 * (per le luci in somma, dove vita2d ignora la trasparenza della texture); ram: nella RAM
 * normale invece che in CDRAM (le icone aggiunte dopo l'atlante: la CDRAM resta quella) */
static vita2d_texture *tex_from_mask(const gfx_mask *m, bool premul, bool linear, bool ram)
{
	vita2d_texture *t = ram ? texture_in_ram((unsigned)m->w, (unsigned)m->h, SCE_GXM_TEXTURE_FORMAT_U8U8U8U8_ABGR)
	                        : vita2d_create_empty_texture((unsigned)m->w, (unsigned)m->h);
	if (!t)
		return NULL;
	uint32_t *d = (uint32_t *)vita2d_texture_get_datap(t);
	unsigned stride = vita2d_texture_get_stride(t) / 4;
	for (int j = 0; j < m->h; j++)
		for (int i = 0; i < m->w; i++) {
			uint32_t c = m->a[(size_t)j * m->stride + i];
			d[(size_t)j * stride + i] = premul ? (c << 24) | (c << 16) | (c << 8) | c : (c << 24) | 0x00ffffffu;
		}
	SceGxmTextureFilter f = linear ? SCE_GXM_TEXTURE_FILTER_LINEAR : SCE_GXM_TEXTURE_FILTER_POINT;
	vita2d_texture_set_filters(t, f, f);
	return t;
}

/* icone dei popup rapidi (30 px): forma piena con il segno scavato, come la casella spuntata */
static float note_sd(int kind, float x, float y)
{
	/* alte ~21 px: stanno nel popup da 36 px con 7-8 px d'aria */
	if (kind == UIG_ICON_NOTE_OK) { /* cerchio con la spunta */
		float mark = fminf(sd_segment(x, y, -4.6f, 0.2f, -1.4f, 3.4f), sd_segment(x, y, -1.4f, 3.4f, 4.8f, -3.2f)) - 1.6f;
		return fmaxf(sd_circle(x, y, 0.0f, 0.0f, 10.5f), -mark);
	}
	if (kind == UIG_ICON_NOTE_WARN) { /* triangolo con gli angoli smussati e il punto esclamativo */
		static const float tri[] = {0.0f, -8.4f, 9.6f, 8.2f, -9.6f, 8.2f};
		float mark = fminf(sd_segment(x, y, 0.0f, -2.6f, 0.0f, 2.2f) - 1.45f, sd_circle(x, y, 0.0f, 5.4f, 1.6f));
		return fmaxf(sd_poly_fill(x, y, tri, 3) - 1.4f, -mark);
	}
	/* informazione: cerchio con la i */
	float mark = fminf(sd_segment(x, y, 0.0f, -0.6f, 0.0f, 5.0f) - 1.45f, sd_circle(x, y, 0.0f, -4.7f, 1.6f));
	return fmaxf(sd_circle(x, y, 0.0f, 0.0f, 10.5f), -mark);
}

static vita2d_texture *make_shape(int w, int h, int kind, bool premul, bool linear)
{
	gfx_mask m;
	if (!gfx_mask_alloc(&m, w, h))
		return NULL;
	for (int j = 0; j < h; j++)
		for (int i = 0; i < w; i++) {
			float x = (float)i + 0.5f - w * 0.5f, y = (float)j + 0.5f - h * 0.5f;
			float d;
			if (kind < UIG_ICON_COUNT_BIG)
				d = icon_sd(kind, x, y);
			else if (kind < UIG_IT_END) /* voci: centri dei pixel sugli interi (vedi item_sd) */
				d = item_sd(kind, x + 0.5f, y + 0.5f);
			else if (kind == UIG_ICON_RING)
				d = fabsf(sqrtf(x * x + y * y) - 11.0f) - 1.6f;
			else if (kind == UIG_ICON_DISC)
				d = sqrtf(x * x + y * y) - 5.5f;
			else if (kind == UIG_ICON_BTN_CROSS) /* croce: due tratti in diagonale */
				d = fminf(sd_segment(x, y, -6.5f, -6.5f, 6.5f, 6.5f), sd_segment(x, y, -6.5f, 6.5f, 6.5f, -6.5f)) - 1.5f;
			else if (kind == UIG_ICON_BTN_CIRCLE) /* cerchio: anello sottile */
				d = fabsf(sqrtf(x * x + y * y) - 7.5f) - 1.5f;
			else if (kind == UIG_ICON_BTN_DPAD) /* frecce: croce piena arrotondata */
				d = fminf(sd_round_box(x, y, 3.6f, 9.0f, 1.5f), sd_round_box(x, y, 9.0f, 3.6f, 1.5f));
			else if (kind == UIG_ICON_BTN_SQUARE) /* quadrato: contorno sottile */
				d = fabsf(sd_round_box(x, y, 6.8f, 6.8f, 0.8f)) - 1.5f;
			else if (kind == UIG_ICON_BTN_TRIANGLE) /* triangolo: contorno sottile */
				d = fminf(fminf(sd_segment(x, y, 0.0f, -7.8f, 7.4f, 4.9f), sd_segment(x, y, 7.4f, 4.9f, -7.4f, 4.9f)),
				          sd_segment(x, y, -7.4f, 4.9f, 0.0f, -7.8f)) -
				    1.5f;
			else if (kind == UIG_ICON_CHECK_OFF) /* casella vuota */
				d = fabsf(sd_round_box(x, y, 9.5f, 9.5f, 3.0f)) - 1.4f;
			else if (kind == UIG_ICON_CHECK_ON) /* casella piena con il segno di spunta scavato */
				d = fmaxf(sd_round_box(x, y, 10.9f, 10.9f, 4.0f),
				          -(fminf(sd_segment(x, y, -5.5f, 0.5f, -1.5f, 4.5f), sd_segment(x, y, -1.5f, 4.5f, 6.0f, -4.5f)) -
				            1.9f));
			else if (kind == UIG_ICON_BOLT) { /* fulmine: zig-zag pieno, punte leggermente smussate */
				static const float bolt[] = {3.5f, -12.0f, -6.5f, 1.5f, -0.8f, 1.5f, -3.5f, 12.0f, 6.5f, -1.8f, 0.8f, -1.8f};
				d = sd_poly_fill(x, y, bolt, 6) - 0.4f;
			}
			else if (kind >= UIG_ICON_NOTE_OK && kind <= UIG_ICON_NOTE_INFO)
				d = note_sd(kind, x, y);
			else if (kind == 100) /* pannello: rettangolo arrotondato */
				d = sd_round_box(x, y, w * 0.5f, h * 0.5f, 3.0f);
			else if (kind == 102) /* disco pieno: gli angoli di uig_tondo */
				d = sqrtf(x * x + y * y) - w * 0.5f;
			else /* 101: luce radiale (1 - r)^2 */
				d = 0.0f;
			if (kind == 101) {
				float r = sqrtf(x * x + y * y) / (w * 0.5f);
				float v = r >= 1.0f ? 0.0f : (1.0f - r) * (1.0f - r);
				m.a[(size_t)j * m.stride + i] = (uint8_t)(v * 255.0f + 0.5f);
			} else {
				m.a[(size_t)j * m.stride + i] = cov(d);
			}
		}
	vita2d_texture *t = tex_from_mask(&m, premul, linear, kind >= UIG_ICON_NOTE_OK && kind <= UIG_ICON_NOTE_INFO);
	gfx_mask_free(&m);
	return t;
}

static unsigned rgba(uint32_t rgb, unsigned a)
{
	return (rgb & 0x00ffffffu) | ((uint32_t)(a > 255 ? 255 : a) << 24);
}

uint32_t uig_mix(uint32_t a, uint32_t b, float t)
{
	int r = (int)((a & 0xff) + ((int)(b & 0xff) - (int)(a & 0xff)) * t);
	int g = (int)(((a >> 8) & 0xff) + ((int)((b >> 8) & 0xff) - (int)((a >> 8) & 0xff)) * t);
	int bl = (int)(((a >> 16) & 0xff) + ((int)((b >> 16) & 0xff) - (int)((a >> 16) & 0xff)) * t);
	return GFX_RGB(r, g, bl);
}

/* ------------------------------------------------------------ atlante dei glifi */

/* texture vuota nella RAM normale invece che in CDRAM (vita2d le prende in CDRAM) */
static vita2d_texture *texture_in_ram(unsigned w, unsigned h, SceGxmTextureFormat format)
{
	SceKernelMemBlockType old = vita2d_texture_get_alloc_memblock_type();
	vita2d_texture_set_alloc_memblock_type(SCE_KERNEL_MEMBLOCK_TYPE_USER_RW_UNCACHE);
	vita2d_texture *t = vita2d_create_empty_texture_format(w, h, format);
	vita2d_texture_set_alloc_memblock_type(old);
	return t;
}

static bool atlas_page_new(void)
{
	if (U.n_page >= ATLAS_PAGES)
		return false;
	vita2d_texture *t = U.n_page == 0 ? vita2d_create_empty_texture_format(ATLAS_W, ATLAS_H, SCE_GXM_TEXTURE_FORMAT_U8_R111)
	                                  : texture_in_ram(ATLAS_W, ATLAS_H, SCE_GXM_TEXTURE_FORMAT_U8_R111);
	if (!t)
		return false;
	memset(vita2d_texture_get_datap(t), 0, (size_t)vita2d_texture_get_stride(t) * ATLAS_H);
	/* glifi disegnati 1:1: niente interpolazione */
	vita2d_texture_set_filters(t, SCE_GXM_TEXTURE_FILTER_POINT, SCE_GXM_TEXTURE_FILTER_POINT);
	U.page[U.n_page] = t;
	dw_atlas_init(&U.atlas[U.n_page], ATLAS_W, ATLAS_H);
	U.n_page++;
	if (U.n_page > 1)
		DW_LOGI("ui: atlante dei glifi: pagina %d aggiunta in RAM (%u glifi finora)", U.n_page, U.n_glyph);
	return true;
}

/* Il glifo nell'atlante: la maschera (copertura 0..255) copiata così com'è. La GPU
 * può stare disegnando altri glifi della stessa pagina: questa zona non la legge
 * ancora nessuno. */
static bool glyph_put(glyph_slot *s, const gfx_mask *m)
{
	int x = 0, y = 0, p = 0;
	while (p < U.n_page && !dw_atlas_place(&U.atlas[p], m->w, m->h, GLYPH_PAD, &x, &y))
		p++;
	if (p == U.n_page && (!atlas_page_new() || !dw_atlas_place(&U.atlas[p], m->w, m->h, GLYPH_PAD, &x, &y))) {
		if (!U.atlas_full_logged)
			DW_LOGW("ui: atlante dei glifi pieno (%d pagine, %u glifi): i caratteri nuovi non si vedono", U.n_page,
			        U.n_glyph);
		U.atlas_full_logged = true;
		return false;
	}
	uint8_t *d = (uint8_t *)vita2d_texture_get_datap(U.page[p]);
	size_t stride = vita2d_texture_get_stride(U.page[p]);
	for (int j = 0; j < m->h; j++)
		memcpy(d + (size_t)(y + j) * stride + (size_t)x, m->a + (size_t)j * (size_t)m->stride, (size_t)m->w);
	s->page = (uint8_t)p;
	s->x = (uint16_t)x;
	s->y = (uint16_t)y;
	s->w = (uint16_t)m->w;
	s->h = (uint16_t)m->h;
	U.n_glyph++;
	U.glyph_px += (uint32_t)((m->w + GLYPH_PAD) * (m->h + GLYPH_PAD));
	return true;
}

/* ------------------------------------------------------------ ciclo di vita */

bool uig_init(void)
{
	if (U.ok)
		return true;
	memset(&U, 0, sizeof(U));
	int r = vita2d_init();
	if (r < 0) {
		DW_LOGE("ui: vita2d_init: 0x%08x", (unsigned)r);
		return false;
	}
	vita2d_set_vblank_wait(1);
	bool ok = true;
	for (int i = 0; i < UIG_ICON_COUNT && ok; i++) {
		int sz = i < UIG_ICON_COUNT_BIG ? 96 : i < UIG_IT_END ? 40 : 30;
		ok = (U.icon[i] = make_shape(sz, sz, i, false, true)) != NULL;
	}
	ok = ok && (U.panel = make_shape(SLICE * 4, SLICE * 4, 100, false, false)) != NULL;
	ok = ok && (U.light = make_shape(256, 256, 101, true, true)) != NULL;
	ok = ok && atlas_page_new(); /* prima pagina dei glifi */
	/* fondo del tema (piatto con il motivo), più largo di BG_STEP per lo scorrimento */
	ok = ok && (U.grad = vita2d_create_empty_texture(UIG_W + BG_STEP, UIG_H)) != NULL;
	if (ok) {
		vita2d_texture_set_filters(U.grad, SCE_GXM_TEXTURE_FILTER_POINT, SCE_GXM_TEXTURE_FILTER_POINT);
		static const uig_theme def = {GFX_RGB(52, 53, 56), GFX_RGB(58, 59, 62), GFX_RGB(40, 41, 44)};
		uig_set_theme(&def);
	}
	ok = ok && fnt_init();
	if (ok) {
		/* titoli (nomi delle categorie, titoli grandi, orologio) in IBM Plex Sans, il TTF nel
		 * VPK (scelta dell'utente: un po' più di carattere, in tema con la PS1); tutto il resto
		 * con il font di sistema della Vita. Senza il file si torna al font di sistema. */
		static const struct {
			float px;
			bool bold;
			float ttf; /* peso del TTF (0 = font di sistema) */
		} f[UIG_F_COUNT] = {{22, true, 600}, {25, false, 0}, {25, true, 0}, {16, false, 0},
		                    {17, false, 0},  {34, true, 600}, {104, false, 400}, {21, false, 0}};
		for (int i = 0; i < UIG_F_COUNT; i++) {
			U.font[i] = f[i].ttf > 0.0f ? fnt_open_ttf("app0:fonts/IBMPlexSans.ttf", f[i].px, f[i].ttf) : NULL;
			if (!U.font[i])
				U.font[i] = fnt_open(f[i].px, f[i].bold);
		}
	}
	if (!ok) {
		DW_LOGE("ui: risorse grafiche non create");
		U.ok = true; /* per liberare quello che c'è */
		uig_fini();
		return false;
	}
	U.ok = true;
	return true;
}

void uig_fini(void)
{
	if (!U.ok)
		return;
	vita2d_wait_rendering_done();
	for (int i = 0; i < UIG_ICON_COUNT; i++)
		if (U.icon[i])
			vita2d_free_texture(U.icon[i]);
	vita2d_texture *t[] = {U.panel, U.light, U.grad};
	for (unsigned i = 0; i < sizeof(t) / sizeof(t[0]); i++)
		if (t[i])
			vita2d_free_texture(t[i]);
	for (int p = 0; p < U.n_page; p++)
		vita2d_free_texture(U.page[p]);
	if (U.qr)
		vita2d_free_texture(U.qr);
	for (int i = 0; i < TONDI; i++)
		if (U.disco[i].t)
			vita2d_free_texture(U.disco[i].t);
	fnt_term();
	vita2d_fini();
	memset(&U, 0, sizeof(U));
}

fnt_face *uig_font(int which)
{
	return which >= 0 && which < UIG_F_COUNT ? U.font[which] : NULL;
}

/* ------------------------------------------------------------ frame */

/* Tema "secco" (ispirato alla PS1 del 30° anniversario, originale): fondo grigio piatto
 * con un motivo tono su tono di piccole D di Dreamware, su una griglia sfalsata ogni
 * BG_STEP px, e in basso una fascia di un grigio diverso. Niente luci né sfumature: colori
 * pieni e bordi netti. Si ricalcola solo quando cambia il tema. */
void uig_set_theme(const uig_theme *th)
{
	U.band = th->band;
	if (!U.grad)
		return;
	if (U.ok)
		vita2d_wait_rendering_done(); /* la GPU non deve leggere la texture mentre la si riscrive */
	uint32_t *px = (uint32_t *)vita2d_texture_get_datap(U.grad);
	int stride = (int)(vita2d_texture_get_stride(U.grad) / 4), w = UIG_W + BG_STEP;
	for (int y = 0; y < UIG_H; y++)
		for (int x = 0; x < w; x++)
			px[(size_t)y * stride + x] = th->bg;
	const float s = 11.0f / 66.0f; /* la D (66 unità di altezza in sd_dmark) alta 11 px */
	for (int gy = 0; gy * BG_STEP < UIG_H + BG_STEP; gy++)
		for (int gx = -1; gx * BG_STEP < w + BG_STEP; gx++) {
			int cx = gx * BG_STEP + (gy & 1 ? BG_STEP / 2 : 0) + BG_STEP / 4, cy = gy * BG_STEP + BG_STEP / 4;
			for (int y = cy - 7; y <= cy + 7; y++)
				for (int x = cx - 7; x <= cx + 7; x++) {
					if (x < 0 || x >= w || y < 0 || y >= UIG_H)
						continue;
					float d = sd_dmark(((float)x + 0.5f - (float)cx) / s, ((float)y + 0.5f - (float)cy) / s) * s;
					float c = clampf(0.5f - d, 0.0f, 1.0f);
					if (c > 0.0f)
						px[(size_t)y * stride + x] = uig_mix(th->bg, th->pattern, c);
				}
		}
}

/* fluidità dell'interfaccia (uig_frames_log): intervallo fra i frame (60 al secondo
 * con il vblank: 16,7 ms) e tempo per prepararli; si azzera a ogni uig_frames_log */
static struct {
	uint64_t last_us, begin_us, prep_us_total, prep_us_max, gap_us_max;
	uint32_t frames, slow;
} FS;

static void frame_start(void)
{
	uint64_t now = dw_time_us();
	if (FS.last_us) {
		uint64_t gap = now - FS.last_us;
		if (gap < 1000000) { /* più di 1 s: l'interfaccia era ferma (partita), non un frame lento */
			if (gap > FS.gap_us_max)
				FS.gap_us_max = gap;
			if (gap > 25000) /* un vblank saltato almeno */
				FS.slow++;
		}
	}
	FS.last_us = FS.begin_us = now;
	FS.frames++;
}

void uig_begin(float t, bool animated)
{
	frame_start();
	vita2d_start_drawing();
	/* con lo sfondo animato il motivo scorre piano verso sinistra (la texture si ripete ogni
	 * BG_STEP px); un solo disegno a schermo intero, come prima */
	float ox = animated ? fmodf(t * 6.0f, (float)BG_STEP) : 0.0f;
	vita2d_draw_texture(U.grad, -ox, 0);
	uig_rect(0, UIG_H - 44, UIG_W, 44, U.band, 255); /* fascia dei suggerimenti */
}

void uig_begin_plain(void)
{
	frame_start();
	vita2d_start_drawing();
}

void uig_video(const void *fb, unsigned bright)
{
	/* RGBA del decoder (960x544, pitch 960) come texture lineare, alpha ignorato */
	static vita2d_texture t;
	memset(&t, 0, sizeof(t));
	if (sceGxmTextureInitLinear(&t.gxm_tex, fb, SCE_GXM_TEXTURE_FORMAT_X8U8U8U8_1BGR, UIG_W, UIG_H, 0) < 0)
		return;
	sceGxmTextureSetMinFilter(&t.gxm_tex, SCE_GXM_TEXTURE_FILTER_POINT);
	sceGxmTextureSetMagFilter(&t.gxm_tex, SCE_GXM_TEXTURE_FILTER_POINT);
	unsigned k = bright > 255 ? 255 : bright;
	vita2d_draw_texture_tint(&t, 0, 0, RGBA8(k, k, k, 255));
}

void uig_finish(void)
{
	vita2d_wait_rendering_done();
}

/* ------------------------------------------------------------ codice QR */

void uig_qr_clear(void)
{
	if (!U.qr)
		return;
	vita2d_wait_rendering_done(); /* la GPU non la legge più */
	vita2d_free_texture(U.qr);
	U.qr = NULL;
}

bool uig_qr_set(const uint8_t *mod, int size)
{
	uig_qr_clear();
	if (!mod || size <= 0 || size > 256)
		return false;
	/* in RAM: la CDRAM resta quella presa all'avvio (OSSERVAZIONI, 2026-12-09) */
	U.qr = texture_in_ram((unsigned)size, (unsigned)size, SCE_GXM_TEXTURE_FORMAT_U8U8U8U8_ABGR);
	if (!U.qr)
		return false;
	uint32_t *d = (uint32_t *)vita2d_texture_get_datap(U.qr);
	unsigned stride = vita2d_texture_get_stride(U.qr) / 4;
	for (int y = 0; y < size; y++)
		for (int x = 0; x < size; x++) /* nero pieno su bianco pieno, opachi, in tutti i temi */
			d[(size_t)y * stride + x] = mod[y * size + x] ? 0xff000000u : 0xffffffffu;
	/* "point": moduli a spigoli netti anche ingranditi */
	vita2d_texture_set_filters(U.qr, SCE_GXM_TEXTURE_FILTER_POINT, SCE_GXM_TEXTURE_FILTER_POINT);
	return true;
}

void uig_qr_draw(int x, int y, int px)
{
	if (U.qr && px > 0)
		vita2d_draw_texture_scale(U.qr, (float)x, (float)y, (float)px, (float)px);
}

static bool g_dialog;

void uig_set_dialog(bool on)
{
	g_dialog = on;
}

#if DW_STRUMENTI
static char g_capture[96];

void uig_capture(const char *path)
{
	snprintf(g_capture, sizeof(g_capture), "%s", path);
}
#endif

void uig_end(void)
{
	uint64_t prep = dw_time_us() - FS.begin_us; /* preparazione del frame (CPU), glifi nuovi compresi */
	FS.prep_us_total += prep;
	if (prep > FS.prep_us_max)
		FS.prep_us_max = prep;
	vita2d_end_drawing();
	if (g_dialog)
		vita2d_common_dialog_update(); /* tastiera di sistema sopra l'interfaccia */
#if DW_STRUMENTI
	if (g_capture[0]) { /* cattura per le prove: RGBA, righe da 960 pixel */
		vita2d_wait_rendering_done();
		FILE *f = fopen(g_capture, "wb");
		if (f) {
			fwrite(vita2d_get_current_fb(), 1, (size_t)UIG_W * UIG_H * 4, f);
			fclose(f);
		}
		DW_LOGI("ui: cattura %s %s", g_capture, f ? "salvata" : "NON salvata");
		g_capture[0] = '\0';
	}
#endif
	vita2d_swap_buffers();
}

void uig_icon(int which, float cx, float cy, float size, uint32_t color, unsigned alpha)
{
	if (which < 0 || which >= UIG_ICON_COUNT || !U.icon[which])
		return;
	if (which >= UIG_IT_FIRST) { /* voci 40 px e piccole 30 px: sempre a misura naturale */
		int half = which < UIG_IT_END ? 20 : 15;
		vita2d_draw_texture_tint(U.icon[which], (float)((int)cx - half), (float)((int)cy - half), rgba(color, alpha));
		return;
	}
	int sz = (int)size;
	float sc = (float)sz / 96.0f;
	vita2d_draw_texture_tint_scale(U.icon[which], (float)((int)cx - sz / 2), (float)((int)cy - sz / 2), sc, sc,
	                               rgba(color, alpha));
}

void uig_light(float cx, float cy, float diameter, uint32_t color, unsigned alpha)
{
	unsigned r = ((color & 0xff) * alpha) / 255, g = (((color >> 8) & 0xff) * alpha) / 255,
	         b = (((color >> 16) & 0xff) * alpha) / 255;
	float sc = diameter / 256.0f;
	vita2d_set_blend_mode_add(1);
	vita2d_draw_texture_tint_scale(U.light, cx - diameter / 2, cy - diameter / 2, sc, sc, RGBA8(r, g, b, 255));
	vita2d_set_blend_mode_add(0);
}

/* nove pezzi: angoli 1:1, bordi e centro allungati (sono uniformi lungo l'allungamento) */
void uig_panel(int x, int y, int w, int h, uint32_t color, unsigned alpha)
{
	if (w < 2 * SLICE)
		w = 2 * SLICE;
	if (h < 2 * SLICE)
		h = 2 * SLICE;
	unsigned c = rgba(color, alpha);
	const float S = SLICE, M = SLICE * 2; /* lato del pezzo centrale nella texture */
	float sx = (float)(w - 2 * SLICE) / M, sy = (float)(h - 2 * SLICE) / M;
	float x1 = (float)x, y1 = (float)y, x2 = (float)(x + w - SLICE), y2 = (float)(y + h - SLICE);
	vita2d_draw_texture_tint_part(U.panel, x1, y1, 0, 0, S, S, c);
	vita2d_draw_texture_tint_part(U.panel, x2, y1, S + M, 0, S, S, c);
	vita2d_draw_texture_tint_part(U.panel, x1, y2, 0, S + M, S, S, c);
	vita2d_draw_texture_tint_part(U.panel, x2, y2, S + M, S + M, S, S, c);
	vita2d_draw_texture_tint_part_scale(U.panel, x1 + S, y1, S, 0, M, S, sx, 1.0f, c);
	vita2d_draw_texture_tint_part_scale(U.panel, x1 + S, y2, S, S + M, M, S, sx, 1.0f, c);
	vita2d_draw_texture_tint_part_scale(U.panel, x1, y1 + S, 0, S, S, M, 1.0f, sy, c);
	vita2d_draw_texture_tint_part_scale(U.panel, x2, y1 + S, S + M, S, S, M, 1.0f, sy, c);
	vita2d_draw_texture_tint_part_scale(U.panel, x1 + S, y1 + S, S, S, M, M, sx, sy, c);
}

void uig_rect(int x, int y, int w, int h, uint32_t color, unsigned alpha)
{
	vita2d_draw_rectangle((float)x, (float)y, (float)w, (float)h, rgba(color, alpha));
}

/* disco di raggio r (diametro 2r), dalla cache; NULL se la cache è piena o manca la memoria */
static vita2d_texture *disco(int r)
{
	for (int i = 0; i < TONDI; i++) {
		if (U.disco[i].r == r)
			return U.disco[i].t;
		if (!U.disco[i].r) {
			U.disco[i].r = r;
			U.disco[i].t = make_shape(2 * r, 2 * r, 102, false, false);
			if (!U.disco[i].t)
				DW_LOGW("ui: angolo di raggio %d non creato", r);
			return U.disco[i].t;
		}
	}
	static bool detto;
	if (!detto) { /* una volta sola: da qui quel raggio esce a spigoli vivi */
		detto = true;
		DW_LOGW("ui: angoli, già %d raggi diversi: il raggio %d si disegna a spigoli", TONDI, r);
	}
	return NULL;
}

/* Quattro quarti di disco agli angoli e tre rettangoli che non si sovrappongono: anche trasparente, nessun punto è disegnato
 * due volte. Le coordinate sono intere, quindi niente si sfuma fuori dagli angoli. */
void uig_tondo(int x, int y, int w, int h, int r, uint32_t color, unsigned alpha)
{
	if (w <= 0 || h <= 0)
		return;
	r = r > w / 2 ? w / 2 : r;
	r = r > h / 2 ? h / 2 : r;
	r = r > TONDO_MAX ? TONDO_MAX : r;
	vita2d_texture *t = r > 0 ? disco(r) : NULL;
	if (!t) {
		uig_rect(x, y, w, h, color, alpha);
		return;
	}
	const unsigned c = rgba(color, alpha);
	const float R = (float)r;
	vita2d_draw_texture_tint_part(t, (float)x, (float)y, 0, 0, R, R, c);
	vita2d_draw_texture_tint_part(t, (float)(x + w - r), (float)y, R, 0, R, R, c);
	vita2d_draw_texture_tint_part(t, (float)x, (float)(y + h - r), 0, R, R, R, c);
	vita2d_draw_texture_tint_part(t, (float)(x + w - r), (float)(y + h - r), R, R, R, R, c);
	if (w > 2 * r) {
		vita2d_draw_rectangle((float)(x + r), (float)y, (float)(w - 2 * r), R, c);
		vita2d_draw_rectangle((float)(x + r), (float)(y + h - r), (float)(w - 2 * r), R, c);
	}
	if (h > 2 * r)
		vita2d_draw_rectangle((float)x, (float)(y + r), (float)w, (float)(h - 2 * r), c);
}

void uig_tondo_striscia(int x, int y, int w, int h, int r, uint32_t color, uint32_t striscia, int largo, unsigned alpha)
{
	if (r <= 0) {
		uig_rect(x, y, w, h, color, alpha);
		uig_rect(x, y, largo, h, striscia, alpha);
		return;
	}
	if (alpha >= 255) {
		/* la forma del colore più corta del raggio a destra: sotto il pannello non sbuca dalla curva. La striscia ha il bordo
		 * destro curvo, come nelle immagini approvate */
		uig_tondo(x, y, w - r, h, r, striscia, alpha);
		uig_tondo(x + largo, y, w - largo, h, r, color, alpha);
		return;
	}
	/* trasparente (passaggio fra due categorie): due forme sovrapposte si sommerebbero e tutta la barra prenderebbe il colore della
	 * striscia. La forma intera, poi la stessa ritagliata ai primi largo px */
	uig_tondo(x, y, w, h, r, color, alpha);
	uig_clip(x, y, x + largo, y + h);
	uig_tondo(x, y, w, h, r, striscia, alpha);
	uig_clip_off();
}

/* ritaglio di vita2d (stencil): il rettangolo vale per i disegni che seguono */
void uig_clip(int x0, int y0, int x1, int y1)
{
	vita2d_enable_clipping();
	vita2d_set_clip_rectangle(x0, y0, x1, y1);
}

void uig_clip_off(void)
{
	vita2d_disable_clipping();
}

int uig_text(fnt_face *f, int x, int baseline, const char *t, uint32_t color, unsigned alpha)
{
	if (!f || !t)
		return 0;
	int pen = x;
	unsigned c = rgba(color, alpha);
	while (*t) {
		fnt_glyph g;
		fnt_get_glyph(f, fnt_next_code(&t), &g);
		if (g.mask && g.face >= 0 && g.face < 8 && g.index >= 0 && g.index < FNT_GLYPHS) {
			glyph_slot *s = &U.glyph[g.face][g.index];
			if (s->state == GLYPH_NEW)
				s->state = glyph_put(s, g.mask) ? GLYPH_READY : GLYPH_NONE;
			if (s->state == GLYPH_READY)
				vita2d_draw_texture_tint_part(U.page[s->page], (float)(pen + g.left), (float)(baseline - g.top),
				                              (float)s->x, (float)s->y, (float)s->w, (float)s->h, c);
		}
		pen += g.adv;
	}
	return pen - x;
}

int uig_text_width(fnt_face *f, const char *t)
{
	return fnt_measure(f, t);
}

void uig_mem_log(const char *where)
{
	SceKernelFreeMemorySizeInfo mi;
	memset(&mi, 0, sizeof(mi));
	mi.size = sizeof(mi);
	int r = sceKernelGetFreeMemorySize(&mi);
	if (r < 0) {
		DW_LOGW("memoria (%s): sceKernelGetFreeMemorySize 0x%08x", where, (unsigned)r);
		return;
	}
	unsigned fill = U.n_page ? (unsigned)((uint64_t)U.glyph_px * 100 / ((uint64_t)U.n_page * ATLAS_W * ATLAS_H)) : 0;
	DW_LOGI("memoria (%s): CDRAM libera %d KiB, RAM %d KiB, RAM contigua %d KiB; glifi %u in %d pagin%s dell'atlante "
	        "(%u%% usato)",
	        where, mi.size_cdram / 1024, mi.size_user / 1024, mi.size_phycont / 1024, U.n_glyph, U.n_page,
	        U.n_page == 1 ? "a" : "e", fill);
}

void uig_frames_log(bool print)
{
	if (print && FS.frames > 1)
		DW_LOGI("interfaccia: %u frame, %u oltre i 25 ms (intervallo massimo %u,%u ms), preparazione media %u us, "
		        "massima %u us",
		        (unsigned)FS.frames, (unsigned)FS.slow, (unsigned)(FS.gap_us_max / 1000),
		        (unsigned)(FS.gap_us_max / 100 % 10), (unsigned)(FS.prep_us_total / FS.frames),
		        (unsigned)FS.prep_us_max);
	uint64_t last = FS.last_us;
	memset(&FS, 0, sizeof(FS));
	FS.last_us = last;
}
