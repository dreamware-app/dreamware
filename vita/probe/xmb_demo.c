/* SPDX-License-Identifier: AGPL-3.0-or-later */
#include "xmb_demo.h"

#include "dw/log.h"
#include "dw/net.h" /* dw_time_us */
#include "font_vita.h"
#include "gfx.h"

#include <psp2/ctrl.h>
#include <psp2/display.h>
#include <psp2/kernel/sysmem.h>
#include <psp2/power.h>
#include <psp2/rtc.h>

#include <malloc.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define W 960
#define H 544
#define FB_SIZE (2 * 1024 * 1024)
#define HALF_W (W / 2)
#define HALF_H (H / 2)

#define CAT_X 250       /* colonna della categoria selezionata */
#define CAT_Y 122       /* centro delle icone delle categorie */
#define CAT_STEP 170    /* distanza fra le categorie */
#define ICON 96         /* lato delle icone grandi */
#define ITEM_Y 254      /* linea di base del titolo della prima voce */
#define ITEM_STEP 58
#define ITEMS_VISIBLE 4
#define N_LIGHTS 5
#define STRIP 16       /* righe per striscia: si compone in cache e si scrive lo schermo una volta */

/* ------------------------------------------------------------ contenuti */

typedef struct {
	const char *title, *sub;
	int status; /* 0 nessuno, 1 accesa, 2 a riposo, 3 non registrata */
} item;

typedef struct {
	const char *name;
	int icon;
	const item *items;
	int n;
} category;

static const item k_console[] = {
	{"PS5-Camera", "Accesa · registrata · 192.168.1.42", 1},
	{"PS5-Studio", "A riposo · registrata", 2},
	{"PS5-123", "A riposo · da registrare", 3},
	{"Cerca console", "Nuova ricerca in rete", 0},
};
static const item k_regist[] = {
	{"Nuova console", "Registra con il PIN mostrato dalla PS5", 0},
	{"ID account PSN", "Impostato · si cambia da qui", 0},
};
static const item k_settings[] = {
	{"Statistiche a schermo", "No", 0},
	{"Suoni", "Sì", 0},
	{"Sfondo animato", "Sì", 0},
	{"Luminosità", "Regola lo schermo della Vita", 0},
};
static const item k_system[] = {
	{"Wi-Fi", "Rete: collegata", 0},
	{"Bluetooth", "Cuffie: aggiungono ritardo all'audio", 0},
	{"Impostazioni di sistema", "Apre le impostazioni della Vita", 0},
};
static const item k_info[] = {
	{"Dreamware 0.1", "Client Remote Play per PS5", 0},
	{"Licenza", "AGPL-3.0, codice libero", 0},
	{"Crediti", "Componenti di terzi e ringraziamenti", 0},
};
static const category k_cats[] = {
	{"Console", 0, k_console, 4}, {"Registra", 1, k_regist, 2}, {"Impostazioni", 2, k_settings, 4},
	{"Sistema", 3, k_system, 3},  {"Info", 4, k_info, 3},
};
#define N_CATS ((int)(sizeof(k_cats) / sizeof(k_cats[0])))

/* ------------------------------------------------------------ icone (distanza con segno) */

static float clampf(float v, float lo, float hi)
{
	return v < lo ? lo : v > hi ? hi : v;
}

/* distanza da un rettangolo arrotondato centrato (mezze misure hx, hy, raggio r) */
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

/* distanza della forma dell'icona k nel punto (x, y), coordinate centrate (unità: pixel a 96) */
static float icon_sd(int k, float x, float y)
{
	float d = 1e9f;
	switch (k) {
	case 0: { /* console: scatola arrotondata con una fessura e un punto */
		float box = fabsf(sd_round_box(x, y + 2, 34, 24, 9)) - 2.5f;
		float slot = sd_segment(x, y, -18, 6, 10, 6) - 2.5f;
		float dot = sqrtf((x - 20) * (x - 20) + (y - 6) * (y - 6)) - 3.5f;
		d = fminf(box, fminf(slot, dot));
		break;
	}
	case 1: { /* registra: anello con un più */
		float ring = fabsf(sqrtf(x * x + y * y) - 32) - 2.5f;
		float plus = fminf(sd_segment(x, y, -14, 0, 14, 0), sd_segment(x, y, 0, -14, 0, 14)) - 3.0f;
		d = fminf(ring, plus);
		break;
	}
	case 2: { /* impostazioni: ingranaggio */
		float r = sqrtf(x * x + y * y), a = atan2f(y, x);
		float teeth = 0.5f + 0.5f * cosf(8.0f * a);
		teeth = clampf((teeth - 0.35f) * 3.0f, 0.0f, 1.0f);
		float outer = r - (25.0f + 8.0f * teeth);
		float hole = 10.0f - r;
		d = fmaxf(outer, hole);
		break;
	}
	case 3: { /* sistema: archi del Wi-Fi e punto */
		float yy = y - 22;
		float r = sqrtf(x * x + yy * yy);
		float cone = fabsf(x) - (-yy) * 0.95f; /* solo il ventaglio verso l'alto */
		float arcs = 1e9f;
		for (int i = 1; i <= 3; i++)
			arcs = fminf(arcs, fabsf(r - 13.0f * i) - 2.6f);
		arcs = fmaxf(arcs, cone);
		float dot = r - 4.5f;
		d = fminf(arcs, dot);
		break;
	}
	default: { /* info: anello con la i */
		float ring = fabsf(sqrtf(x * x + y * y) - 32) - 2.5f;
		float stem = sd_segment(x, y, 0, -2, 0, 16) - 3.5f;
		float dot = sqrtf(x * x + (y + 14) * (y + 14)) - 4.0f;
		d = fminf(ring, fminf(stem, dot));
		break;
	}
	}
	return d;
}

static void make_icon(gfx_mask *m, int k)
{
	for (int j = 0; j < m->h; j++)
		for (int i = 0; i < m->w; i++) {
			float x = (float)i + 0.5f - m->w * 0.5f, y = (float)j + 0.5f - m->h * 0.5f;
			float cov = clampf(0.5f - icon_sd(k, x, y), 0.0f, 1.0f);
			m->a[(size_t)j * m->stride + i] = (uint8_t)(cov * 255.0f + 0.5f);
		}
}

/* anello piccolo per le voci */
static void make_ring(gfx_mask *m, float r, float t)
{
	for (int j = 0; j < m->h; j++)
		for (int i = 0; i < m->w; i++) {
			float x = (float)i + 0.5f - m->w * 0.5f, y = (float)j + 0.5f - m->h * 0.5f;
			float d = fabsf(sqrtf(x * x + y * y) - r) - t;
			m->a[(size_t)j * m->stride + i] = (uint8_t)(clampf(0.5f - d, 0.0f, 1.0f) * 255.0f + 0.5f);
		}
}

static void make_disc(gfx_mask *m, float r)
{
	for (int j = 0; j < m->h; j++)
		for (int i = 0; i < m->w; i++) {
			float x = (float)i + 0.5f - m->w * 0.5f, y = (float)j + 0.5f - m->h * 0.5f;
			float d = sqrtf(x * x + y * y) - r;
			m->a[(size_t)j * m->stride + i] = (uint8_t)(clampf(0.5f - d, 0.0f, 1.0f) * 255.0f + 0.5f);
		}
}

/* ------------------------------------------------------------ stato */

static struct {
	SceUID fb_mem[2];
	void *fb[2];
	int back;
	gfx_surface target, bgfull, bghalf, screen;
	uint32_t *strip; /* buffer di una striscia */
	gfx_mask light, light_bg, icons[5], ring, disc;
	fnt_face *f_label, *f_title, *f_title_b, *f_sub, *f_small;
	int cat, item[N_CATS];
	float cat_pos, item_pos;
	bool hud;
	char right[64]; /* ora e batteria, preparate una volta per frame */
} X;

static void *alloc_cdram(SceUID *uid)
{
	*uid = sceKernelAllocMemBlock("dw_ui_fb", SCE_KERNEL_MEMBLOCK_TYPE_USER_CDRAM_RW, FB_SIZE, NULL);
	void *base = NULL;
	if (*uid < 0 || sceKernelGetMemBlockBase(*uid, &base) < 0) {
		*uid = -1;
		return NULL;
	}
	memset(base, 0, FB_SIZE);
	return base;
}

static bool alloc_surface(gfx_surface *s, int w, int h)
{
	s->px = (uint32_t *)malloc((size_t)w * h * sizeof(uint32_t));
	s->w = w;
	s->h = h;
	s->stride = w;
	s->y0 = 0;
	return s->px != NULL;
}

static void show_fb(void *base)
{
	SceDisplayFrameBuf fb;
	memset(&fb, 0, sizeof(fb));
	fb.size = sizeof(fb);
	fb.base = base;
	fb.pitch = W;
	fb.pixelformat = SCE_DISPLAY_PIXELFORMAT_A8B8G8R8;
	fb.width = W;
	fb.height = H;
	sceDisplaySetFrameBuf(&fb, SCE_DISPLAY_SETBUF_NEXTFRAME);
}

static void cleanup(void *restore_fb)
{
	if (restore_fb) {
		show_fb(restore_fb);
		sceDisplayWaitVblankStart();
	}
	for (int i = 0; i < 2; i++)
		if (X.fb_mem[i] >= 0)
			sceKernelFreeMemBlock(X.fb_mem[i]);
	free(X.target.px);
	free(X.strip);
	gfx_mask_free(&X.light_bg);
	free(X.bgfull.px);
	free(X.bghalf.px);
	gfx_mask_free(&X.light);
	for (int i = 0; i < 5; i++)
		gfx_mask_free(&X.icons[i]);
	gfx_mask_free(&X.ring);
	gfx_mask_free(&X.disc);
	fnt_term();
}

/* ------------------------------------------------------------ disegno */

static uint32_t lerp_color(uint32_t a, uint32_t b, float t)
{
	int r = (int)((a & 0xff) + ((int)(b & 0xff) - (int)(a & 0xff)) * t);
	int g = (int)(((a >> 8) & 0xff) + ((int)((b >> 8) & 0xff) - (int)((a >> 8) & 0xff)) * t);
	int bl = (int)(((a >> 16) & 0xff) + ((int)((b >> 16) & 0xff) - (int)((a >> 16) & 0xff)) * t);
	return GFX_RGB(r, g, bl);
}

static void draw_background(float t)
{
	/* colori che derivano lentamente (minuti) */
	float drift = 0.5f + 0.5f * sinf(t * 0.05f);
	uint32_t top = lerp_color(GFX_RGB(8, 12, 38), GFX_RGB(10, 22, 44), drift);
	uint32_t bottom = lerp_color(GFX_RGB(40, 14, 58), GFX_RGB(22, 12, 60), drift);
	gfx_vgradient_fast(&X.bghalf, 0, HALF_H, top, bottom);
	static const uint32_t colors[N_LIGHTS] = {GFX_RGB(40, 120, 255), GFX_RGB(200, 60, 220), GFX_RGB(0, 190, 200),
	                                          GFX_RGB(255, 120, 60), GFX_RGB(120, 80, 255)};
	for (int i = 0; i < N_LIGHTS; i++) {
		float a = t * (0.07f + 0.023f * i) + i * 1.7f, b = t * (0.05f + 0.017f * i) + i * 2.9f;
		int cx = (int)(HALF_W * (0.5f + 0.45f * sinf(a))), cy = (int)(HALF_H * (0.5f + 0.42f * sinf(b * 1.3f)));
		gfx_mask_add_neon(&X.bghalf, cx - X.light_bg.w / 2, cy - X.light_bg.h / 2, &X.light_bg, colors[i]);
	}
	/* l'ingrandimento si fa striscia per striscia al momento del disegno */
}

/* ------------------------------------------------------------ impaginazione comune
 * Un solo codice decide dove va ogni cosa; le due versioni (processore e GPU)
 * forniscono solo le operazioni di disegno. Così l'aspetto è identico. */

#define ICON_RING 5
#define ICON_DISC 6

typedef struct {
	void *ctx;
	/* icona centrata in (cx, cy) con lato size (anello e disco: 30 px, size ignorato) */
	void (*icon)(void *ctx, int which, float cx, float cy, float size, uint32_t color, unsigned alpha);
	/* alone di 200 px sommato al fondo */
	void (*light)(void *ctx, float cx, float cy, uint32_t color, unsigned alpha);
	/* pannello "vetro" 600x56 arrotondato */
	void (*panel)(void *ctx, int x, int y, unsigned alpha);
	void (*rect)(void *ctx, int x, int y, int w, int h, uint32_t color, unsigned alpha);
	void (*text)(void *ctx, fnt_face *f, int x, int baseline, const char *t, uint32_t color, unsigned alpha);
} ui_r;

typedef struct {
	int cat;
	const int *item;
	float cat_pos, item_pos;
	const char *right; /* ora e batteria */
	const char *hud;   /* NULL se nascosto */
} ui_state;

static void draw_ui(const ui_r *r, const ui_state *u)
{
	const uint32_t white = GFX_RGB(255, 255, 255);
	void *k = r->ctx;

	/* ora e batteria, indicatore dei tempi */
	r->text(k, X.f_small, W - 32 - fnt_measure(X.f_small, u->right), 40, u->right, white, 220);
	if (u->hud)
		r->text(k, X.f_small, 32, 40, u->hud, white, 200);

	/* categorie */
	for (int i = 0; i < N_CATS; i++) {
		float off = (float)i - u->cat_pos;
		float near = clampf(1.0f - fabsf(off), 0.0f, 1.0f);
		float scale = 0.62f + 0.38f * near;
		int size = (int)(ICON * scale);
		int cx = CAT_X + (int)(off * CAT_STEP);
		if (cx < -ICON || cx > W + ICON)
			continue;
		unsigned alpha = (unsigned)(130 + 125 * near);
		if (near > 0.01f) /* alone dietro la selezionata */
			r->light(k, (float)cx, (float)CAT_Y, GFX_RGB(90, 140, 255), (unsigned)(40 * near));
		r->icon(k, k_cats[i].icon, (float)cx, (float)CAT_Y, (float)size, white, alpha);
		if (near > 0.05f) {
			const char *name = k_cats[i].name;
			r->text(k, X.f_label, cx - fnt_measure(X.f_label, name) / 2, CAT_Y + ICON / 2 + 34, name, white,
			        (unsigned)(255 * near));
		}
	}

	/* voci della categoria più vicina, in dissolvenza durante il passaggio */
	int ci = (int)lroundf(u->cat_pos);
	if (ci < 0)
		ci = 0;
	if (ci >= N_CATS)
		ci = N_CATS - 1;
	float fade = clampf(1.0f - fabsf(u->cat_pos - (float)ci) * 2.0f, 0.0f, 1.0f);
	const category *c = &k_cats[ci];
	float ipos = ci == u->cat ? u->item_pos : (float)u->item[ci];
	/* elenco fermo: si muove l'evidenziazione; si scorre solo oltre ITEMS_VISIBLE voci */
	float scroll = clampf(ipos - (ITEMS_VISIBLE - 1), 0.0f, (float)(c->n > ITEMS_VISIBLE ? c->n - ITEMS_VISIBLE : 0));
	int x = CAT_X - ICON / 2 + 6;
	if (fade > 0.01f) { /* pannello "vetro" che scorre fra le voci */
		int hb = ITEM_Y + (int)((ipos - scroll) * ITEM_STEP);
		r->panel(k, x - 22, hb - 34, (unsigned)(34 * fade));
		r->rect(k, x - 8, hb - 34, 572, 1, white, (unsigned)(60 * fade));
	}
	for (int j = 0; j < c->n; j++) {
		float off = (float)j - ipos;
		int base = ITEM_Y + (int)(((float)j - scroll) * ITEM_STEP);
		if (base < ITEM_Y - ITEM_STEP / 2 || base > H - 40)
			continue;
		float sel = clampf(1.0f - fabsf(off), 0.0f, 1.0f);
		unsigned a = (unsigned)((165 + 90 * sel) * fade);
		if (a == 0)
			continue;
		/* indicatore: anello con lo stato al centro */
		r->icon(k, ICON_RING, (float)(x + 15), (float)(base - 10), 30, white, a);
		if (c->items[j].status) {
			static const uint32_t st[4] = {0, GFX_RGB(74, 222, 128), GFX_RGB(251, 191, 36), GFX_RGB(148, 163, 184)};
			r->icon(k, ICON_DISC, (float)(x + 15), (float)(base - 10), 30, st[c->items[j].status], a);
		}
		r->text(k, sel > 0.5f ? X.f_title_b : X.f_title, x + 40, base - 6, c->items[j].title, white, a);
		r->text(k, X.f_sub, x + 40, base + 16, c->items[j].sub, GFX_RGB(200, 210, 235), (unsigned)(a * 0.85f));
	}

	/* suggerimenti in basso */
	r->text(k, X.f_small, 48, H - 18, "Croce: muovi    X: scegli    Select: tempi    Start: esci", white, 120);
}

/* operazioni di disegno del processore (ctx: superficie, anche una striscia) */
static void cpu_icon(void *ctx, int which, float cx, float cy, float size, uint32_t color, unsigned alpha)
{
	gfx_surface *s = (gfx_surface *)ctx;
	if (which == ICON_RING || which == ICON_DISC) {
		const gfx_mask *m = which == ICON_RING ? &X.ring : &X.disc;
		gfx_mask_blend(s, (int)cx - m->w / 2, (int)cy - m->h / 2, m, color, alpha);
		return;
	}
	int sz = (int)size;
	gfx_mask_blend_scaled(s, (int)cx - sz / 2, (int)cy - sz / 2, sz, sz, &X.icons[which], color, alpha);
}

static void cpu_light(void *ctx, float cx, float cy, uint32_t color, unsigned alpha)
{
	gfx_mask_add_alpha_neon((gfx_surface *)ctx, (int)cx - X.light.w / 2, (int)cy - X.light.h / 2, &X.light, color, alpha);
}

static void cpu_panel(void *ctx, int x, int y, unsigned alpha)
{
	gfx_round_rect((gfx_surface *)ctx, x, y, 600, 56, 14, GFX_RGB(255, 255, 255), alpha);
}

static void cpu_rect(void *ctx, int x, int y, int w, int h, uint32_t color, unsigned alpha)
{
	gfx_fill_blend((gfx_surface *)ctx, x, y, w, h, color, alpha);
}

static void cpu_text(void *ctx, fnt_face *f, int x, int baseline, const char *t, uint32_t color, unsigned alpha)
{
	fnt_draw((gfx_surface *)ctx, f, x, baseline, t, color, alpha);
}

static const ui_r k_cpu_r = {NULL, cpu_icon, cpu_light, cpu_panel, cpu_rect, cpu_text};

/* ------------------------------------------------------------ ciclo */

/* microsecondi -> "12.3" (ms con un decimale), senza virgola mobile nei log */
static const char *ms1(char *buf, size_t cap, uint64_t us)
{
	uint64_t t = (us + 50) / 100;
	snprintf(buf, cap, "%llu.%llu", (unsigned long long)(t / 10), (unsigned long long)(t % 10));
	return buf;
}

void xmb_demo_run(int seconds, void *restore_fb, bool (*abort_cb)(void))
{
	memset(&X, 0, sizeof(X));
	X.fb_mem[0] = X.fb_mem[1] = -1;
	X.hud = true;
	X.fb[0] = alloc_cdram(&X.fb_mem[0]);
	X.fb[1] = alloc_cdram(&X.fb_mem[1]);
	X.strip = (uint32_t *)memalign(64, (size_t)W * STRIP * sizeof(uint32_t));
	bool ok = X.fb[0] && X.fb[1] && X.strip && alloc_surface(&X.bgfull, W, H) &&
	          alloc_surface(&X.bghalf, HALF_W, HALF_H) && gfx_mask_alloc(&X.light, 200, 200) &&
	          gfx_mask_alloc(&X.light_bg, 200, 200) &&
	          gfx_mask_alloc(&X.ring, 30, 30) && gfx_mask_alloc(&X.disc, 30, 30);
	for (int i = 0; i < 5 && ok; i++)
		ok = gfx_mask_alloc(&X.icons[i], ICON, ICON);
	if (!ok) {
		DW_LOGE("xmb: memoria non disponibile");
		cleanup(restore_fb);
		return;
	}
	uint64_t t_setup = dw_time_us();
	gfx_mask_radial(&X.light);
	for (int i = 0; i < 200 * 200; i++) /* luci dello sfondo: intensità già applicata */
		X.light_bg.a[i] = (uint8_t)((X.light.a[i] * 70) / 255);
	for (int i = 0; i < 5; i++)
		make_icon(&X.icons[i], i);
	make_ring(&X.ring, 11.0f, 1.6f);
	make_disc(&X.disc, 5.5f);
	if (!fnt_init()) {
		cleanup(restore_fb);
		return;
	}
	X.f_label = fnt_open(22, true);
	X.f_title = fnt_open(25, false);
	X.f_title_b = fnt_open(25, true);
	X.f_sub = fnt_open(16, false);
	X.f_small = fnt_open(17, false);
	DW_LOGI("xmb: pronta in %u ms (icone, luci, font); CPU %d MHz", (unsigned)((dw_time_us() - t_setup) / 1000),
	        scePowerGetArmClockFrequency());

	sceCtrlSetSamplingMode(SCE_CTRL_MODE_DIGITAL);
	uint64_t t0 = dw_time_us(), last = t0, next_log = t0 + 1000000, last_input = t0, next_auto = 0, next_repeat = 0;
	unsigned prev_buttons = 0, frames = 0, bg_frames = 0, auto_step = 0, drawn_frames = 0;
	int redraw = 2, last_minute = -1, cshots = 0;
	char hud_drawn[96] = "";
	draw_background(0.0f); /* sfondo fisso: un'immagine sola, calcolata qui */
	int clock_prev = scePowerGetArmClockFrequency();
	scePowerSetArmClockFrequency(444); /* nei menu si può: in gioco l'interfaccia è ferma */
	uint64_t s_bg = 0, s_clear = 0, s_ui = 0, s_copy = 0, s_work_max = 0, s_frame_max = 0;
	uint64_t a_frames = 0, a_work = 0, a_work_max = 0;
	char hud[96] = "";
	bool quit = false;
	while (!quit && dw_time_us() - t0 < (uint64_t)seconds * 1000000u && !(abort_cb && abort_cb())) {
		uint64_t now = dw_time_us();
		float dt = (float)(now - last) / 1e6f;
		if (dt > 0.1f)
			dt = 0.1f;
		s_frame_max = now - last > s_frame_max ? now - last : s_frame_max;
		last = now;

		/* input: frecce con ripetizione, Select per l'indicatore, Start per uscire */
		SceCtrlData pad;
		unsigned b = 0;
		if (sceCtrlPeekBufferPositive(0, &pad, 1) >= 0)
			b = pad.buttons;
		unsigned pressed = b & ~prev_buttons;
		unsigned dirs = b & (SCE_CTRL_LEFT | SCE_CTRL_RIGHT | SCE_CTRL_UP | SCE_CTRL_DOWN);
		unsigned step = pressed & dirs;
		if (dirs && !step && now >= next_repeat)
			step = dirs;
		if (pressed & dirs)
			next_repeat = now + 320000;
		else if (step)
			next_repeat = now + 95000;
		if (b)
			last_input = now;
		if (pressed & SCE_CTRL_START)
			quit = true;
		if (pressed & SCE_CTRL_SELECT)
			X.hud = !X.hud;
		prev_buttons = b;
		/* senza input: naviga da sola */
		if (now - last_input > 2500000 && now >= next_auto) {
			static const unsigned seq[] = {SCE_CTRL_DOWN, SCE_CTRL_DOWN, SCE_CTRL_RIGHT, SCE_CTRL_DOWN,
			                               SCE_CTRL_RIGHT, SCE_CTRL_RIGHT, SCE_CTRL_UP,   SCE_CTRL_RIGHT,
			                               SCE_CTRL_LEFT, SCE_CTRL_LEFT,  SCE_CTRL_LEFT, SCE_CTRL_LEFT,
			                               SCE_CTRL_UP};
			step = seq[auto_step++ % (sizeof(seq) / sizeof(seq[0]))];
			next_auto = now + 1100000;
		}
		if ((step & SCE_CTRL_RIGHT) && X.cat + 1 < N_CATS)
			X.cat++;
		if ((step & SCE_CTRL_LEFT) && X.cat > 0)
			X.cat--;
		if ((step & SCE_CTRL_DOWN) && X.item[X.cat] + 1 < k_cats[X.cat].n)
			X.item[X.cat]++;
		if ((step & SCE_CTRL_UP) && X.item[X.cat] > 0)
			X.item[X.cat]--;
		if (step & (SCE_CTRL_LEFT | SCE_CTRL_RIGHT))
			X.item_pos = (float)X.item[X.cat];

		/* animazioni: avvicinamento esponenziale, indipendente dai fps */
		float k = 1.0f - expf(-dt * 11.0f);
		X.cat_pos += ((float)X.cat - X.cat_pos) * k;
		X.item_pos += ((float)X.item[X.cat] - X.item_pos) * k;
		if (fabsf(X.cat_pos - (float)X.cat) < 0.001f)
			X.cat_pos = (float)X.cat;
		if (fabsf(X.item_pos - (float)X.item[X.cat]) < 0.001f)
			X.item_pos = (float)X.item[X.cat];

		/* Si ridisegna solo quando qualcosa cambia (due frame: doppio buffer). Lo
		 * schermo si scrive una volta: per ogni striscia sfondo e interfaccia si
		 * compongono in un buffer piccolo che resta in cache, poi lo si copia. */
		bool moving = X.cat_pos != (float)X.cat || X.item_pos != (float)X.item[X.cat];
		SceDateTime clk;
		int minute = 0;
		if (sceRtcGetCurrentClockLocalTime(&clk) >= 0) {
			minute = clk.minute;
			int bat = scePowerGetBatteryLifePercent();
			snprintf(X.right, sizeof(X.right), "%02u:%02u    %d%%", clk.hour, clk.minute,
			         bat >= 0 && bat <= 100 ? bat : 0);
		}
		if (moving || step || pressed || minute != last_minute || strcmp(hud, hud_drawn) != 0) {
			redraw = 2;
			last_minute = minute;
			snprintf(hud_drawn, sizeof(hud_drawn), "%s", hud);
		}
		uint64_t a = dw_time_us(), b1 = a, b2 = a, b3 = a, b4 = a;
		if (redraw > 0) {
			redraw--;
			uint32_t *fb = (uint32_t *)X.fb[X.back];
			uint64_t t_bg = 0, t_ui = 0, t_cp = 0;
			for (int sy = 0; sy < H; sy += STRIP) {
				uint64_t u0 = dw_time_us();
				gfx_upscale2x_strip_neon(X.strip, W, &X.bghalf, sy, STRIP);
				uint64_t u1 = dw_time_us();
				gfx_surface view = {X.strip - (size_t)sy * W, W, sy + STRIP, W, sy};
				ui_r rr = k_cpu_r;
				rr.ctx = &view;
				ui_state us = {X.cat, X.item, X.cat_pos, X.item_pos, X.right, X.hud ? hud : NULL};
				draw_ui(&rr, &us);
				uint64_t u2 = dw_time_us();
				gfx_copy_neon(fb + (size_t)sy * W, X.strip, (size_t)W * STRIP * sizeof(uint32_t));
				uint64_t u3 = dw_time_us();
				t_bg += u1 - u0;
				t_ui += u2 - u1;
				t_cp += u3 - u2;
			}
			b1 = a;
			b2 = a + t_bg;
			b3 = b2 + t_ui;
			b4 = b3 + t_cp;
			show_fb(X.fb[X.back]);
			if ((cshots == 0 && now - t0 > 3000000) || (cshots == 1 && now - t0 > 8000000)) {
				char path[64];
				snprintf(path, sizeof(path), "ux0:data/dreamware/cpu%d.rgba", ++cshots);
				FILE *f = fopen(path, "wb");
				if (f) {
					fwrite(X.fb[X.back], 1, (size_t)W * H * 4, f);
					fclose(f);
					DW_LOGI("xmb: cattura %s", path);
				}
			}
			X.back ^= 1;
			drawn_frames++;
		}
		sceDisplayWaitVblankStart();

		uint64_t work = b4 - a;
		s_bg += b1 - a;
		s_clear += b2 - b1;
		s_ui += b3 - b2;
		s_copy += b4 - b3;
		if (work > s_work_max)
			s_work_max = work;
		frames++;
		a_frames++;
		a_work += work;
		if (work > a_work_max)
			a_work_max = work;
		if (now >= next_log) {
			next_log += 1000000;
			char avg[24], mx[24], bg[24], cl[24], ui[24], cp[24], fm[24];
			unsigned df = drawn_frames ? drawn_frames : 1;
			ms1(avg, sizeof(avg), (s_bg + s_clear + s_ui + s_copy) / df);
			ms1(mx, sizeof(mx), s_work_max);
			ms1(bg, sizeof(bg), 0);
			ms1(cl, sizeof(cl), s_clear / df);
			ms1(ui, sizeof(ui), s_ui / df);
			ms1(cp, sizeof(cp), s_copy / df);
			ms1(fm, sizeof(fm), s_frame_max);
			(void)bg;
			DW_LOGI("xmb %3u s: %u vblank, %u ridisegnati, lavoro medio %s ms (max %s): sfondo %s, interfaccia %s, "
			        "schermo %s; frame max %s ms; CPU %d MHz",
			        (unsigned)((now - t0) / 1000000), frames, drawn_frames, avg, mx, cl, ui, cp, fm,
			        scePowerGetArmClockFrequency());
			snprintf(hud, sizeof(hud), "%u/%u · %s ms (max %s) · %d MHz", drawn_frames, frames, avg, mx,
			         scePowerGetArmClockFrequency());
			drawn_frames = 0;
			frames = bg_frames = 0;
			s_bg = s_clear = s_ui = s_copy = s_work_max = s_frame_max = 0;
		}
	}
	scePowerSetArmClockFrequency(clock_prev);
	char ra[24], rm[24];
	DW_LOGI("xmb: riepilogo: %llu frame, lavoro medio %s ms, max %s ms", (unsigned long long)a_frames,
	        ms1(ra, sizeof(ra), a_frames ? a_work / a_frames : 0), ms1(rm, sizeof(rm), a_work_max));
	cleanup(restore_fb);
}

/* ------------------------------------------------------------ misure delle singole operazioni */

static void bench_line(const char *name, uint64_t us_total, int reps)
{
	char b[24];
	DW_LOGI("gfxbench: %-44s %s ms", name, ms1(b, sizeof(b), us_total / (uint64_t)reps));
}

void xmb_bench(void)
{
	enum { REPS = 8 };
	gfx_surface half, full, full2;
	gfx_mask light, light_scaled;
	SceUID nc_uid = -1, wb_uid = -1;
	void *nc = alloc_cdram(&nc_uid);
	void *wb = NULL;
	wb_uid = sceKernelAllocMemBlock("dw_ui_wb", SCE_KERNEL_MEMBLOCK_TYPE_USER_CDRAM_L1WBWA_RW, FB_SIZE, NULL);
	if (wb_uid >= 0)
		sceKernelGetMemBlockBase(wb_uid, &wb);
	if (!nc || !wb || !alloc_surface(&half, HALF_W, HALF_H) || !alloc_surface(&full, W, H) ||
	    !alloc_surface(&full2, W, H) || !gfx_mask_alloc(&light, 200, 200) || !gfx_mask_alloc(&light_scaled, 200, 200)) {
		DW_LOGE("gfxbench: memoria non disponibile (CDRAM con cache: 0x%08x)", (unsigned)wb_uid);
		return;
	}
	gfx_mask_radial(&light);
	for (int i = 0; i < 200 * 200; i++)
		light_scaled.a[i] = (uint8_t)((light.a[i] * 70) / 255);
	gfx_surface snc = {(uint32_t *)nc, W, H, W, 0}, swb = {(uint32_t *)wb, W, H, W, 0};
	const size_t bytes = (size_t)W * H * 4;
	DW_LOGI("gfxbench: CPU %d MHz, bus %d MHz, %d ripetizioni", scePowerGetArmClockFrequency(),
	        scePowerGetBusClockFrequency(), REPS);
	uint64_t t;
#define BENCH(name, stmt)                    \
	do {                                     \
		t = dw_time_us();                    \
		for (int r = 0; r < REPS; r++) {     \
			stmt;                            \
		}                                    \
		bench_line(name, dw_time_us() - t, REPS); \
	} while (0)
	BENCH("sfumatura 480x272 (C)", gfx_vgradient(&half, 0, 0, HALF_W, HALF_H, GFX_RGB(8, 12, 38), GFX_RGB(40, 14, 58)));
	BENCH("sfumatura 480x272 (NEON)", gfx_vgradient_fast(&half, 0, HALF_H, GFX_RGB(8, 12, 38), GFX_RGB(40, 14, 58)));
	BENCH("5 luci 200x200 (C)", for (int i = 0; i < 5; i++) gfx_mask_add(&half, 40 + 60 * i, 30, &light, GFX_RGB(40, 120, 255), 70));
	BENCH("5 luci 200x200 (NEON)", for (int i = 0; i < 5; i++) gfx_mask_add_neon(&half, 40 + 60 * i, 30, &light_scaled, GFX_RGB(40, 120, 255)));
	BENCH("ingrandimento 2x -> RAM (C)", gfx_upscale2x(&full, &half));
	BENCH("ingrandimento 2x -> RAM (NEON)", gfx_upscale2x_neon(&full, &half));
	BENCH("ingrandimento 2x -> CDRAM con cache (NEON)", gfx_upscale2x_neon(&swb, &half));
	BENCH("copia 2 MB RAM -> RAM (memcpy)", memcpy(full2.px, full.px, bytes));
	BENCH("copia 2 MB RAM -> RAM (NEON)", gfx_copy_neon(full2.px, full.px, bytes));
	BENCH("copia 2 MB RAM -> CDRAM (memcpy)", memcpy(nc, full.px, bytes));
	BENCH("copia 2 MB RAM -> CDRAM (NEON)", gfx_copy_neon(nc, full.px, bytes));
	BENCH("copia 2 MB RAM -> CDRAM con cache (NEON)", gfx_copy_neon(wb, full.px, bytes));
	BENCH("svuotamento cache 2 MB (SyncVMDomain)", sceKernelSyncVMDomain(wb_uid, wb, FB_SIZE));
	BENCH("copia 2 MB CDRAM con cache -> CDRAM (NEON)", gfx_copy_neon(nc, wb, bytes));
	BENCH("pannello 960x200 trasparente in RAM", gfx_fill_blend(&full, 0, 100, W, 200, GFX_RGB(255, 255, 255), 40));
	BENCH("pannello 960x200 in CDRAM con cache", gfx_fill_blend(&swb, 0, 100, W, 200, GFX_RGB(255, 255, 255), 40));
	BENCH("pannello 960x200 in CDRAM senza cache", gfx_fill_blend(&snc, 0, 100, W, 200, GFX_RGB(255, 255, 255), 40));
#undef BENCH
	free(half.px);
	free(full.px);
	free(full2.px);
	gfx_mask_free(&light);
	gfx_mask_free(&light_scaled);
	sceKernelFreeMemBlock(nc_uid);
	sceKernelFreeMemBlock(wb_uid);
}

/* ------------------------------------------------------------ versione GPU (vita2d) */

#include <vita2d.h>

typedef struct {
	int cat, item[N_CATS];
	float cat_pos, item_pos;
	unsigned prev_buttons, auto_step;
	uint64_t last_input, next_auto, next_repeat;
	bool hud, quit;
} nav_state;

/* Input (frecce con ripetizione, Select, Start), navigazione automatica senza
 * input e animazioni; ritorna true se qualcosa si muove o è cambiato. */
static bool nav_update(nav_state *n, uint64_t now, float dt)
{
	SceCtrlData pad;
	unsigned b = 0;
	if (sceCtrlPeekBufferPositive(0, &pad, 1) >= 0)
		b = pad.buttons;
	unsigned pressed = b & ~n->prev_buttons;
	unsigned dirs = b & (SCE_CTRL_LEFT | SCE_CTRL_RIGHT | SCE_CTRL_UP | SCE_CTRL_DOWN);
	unsigned step = pressed & dirs;
	if (dirs && !step && now >= n->next_repeat)
		step = dirs;
	if (pressed & dirs)
		n->next_repeat = now + 320000;
	else if (step)
		n->next_repeat = now + 95000;
	if (b)
		n->last_input = now;
	if (pressed & SCE_CTRL_START)
		n->quit = true;
	if (pressed & SCE_CTRL_SELECT)
		n->hud = !n->hud;
	n->prev_buttons = b;
	if (now - n->last_input > 2500000 && now >= n->next_auto) {
		static const unsigned seq[] = {SCE_CTRL_DOWN, SCE_CTRL_DOWN, SCE_CTRL_RIGHT, SCE_CTRL_DOWN, SCE_CTRL_RIGHT,
		                               SCE_CTRL_RIGHT, SCE_CTRL_UP, SCE_CTRL_RIGHT, SCE_CTRL_LEFT, SCE_CTRL_LEFT,
		                               SCE_CTRL_LEFT, SCE_CTRL_LEFT, SCE_CTRL_UP};
		step = seq[n->auto_step++ % (sizeof(seq) / sizeof(seq[0]))];
		n->next_auto = now + 1100000;
	}
	if ((step & SCE_CTRL_RIGHT) && n->cat + 1 < N_CATS)
		n->cat++;
	if ((step & SCE_CTRL_LEFT) && n->cat > 0)
		n->cat--;
	if ((step & SCE_CTRL_DOWN) && n->item[n->cat] + 1 < k_cats[n->cat].n)
		n->item[n->cat]++;
	if ((step & SCE_CTRL_UP) && n->item[n->cat] > 0)
		n->item[n->cat]--;
	if (step & (SCE_CTRL_LEFT | SCE_CTRL_RIGHT))
		n->item_pos = (float)n->item[n->cat];
	float k = 1.0f - expf(-dt * 11.0f);
	n->cat_pos += ((float)n->cat - n->cat_pos) * k;
	n->item_pos += ((float)n->item[n->cat] - n->item_pos) * k;
	if (fabsf(n->cat_pos - (float)n->cat) < 0.001f)
		n->cat_pos = (float)n->cat;
	if (fabsf(n->item_pos - (float)n->item[n->cat]) < 0.001f)
		n->item_pos = (float)n->item[n->cat];
	return step || pressed || n->cat_pos != (float)n->cat || n->item_pos != (float)n->item[n->cat];
}

/* texture bianca con la copertura della maschera come trasparenza */
static vita2d_texture *tex_from_mask(const gfx_mask *m)
{
	vita2d_texture *t = vita2d_create_empty_texture((unsigned)m->w, (unsigned)m->h);
	if (!t)
		return NULL;
	uint32_t *d = (uint32_t *)vita2d_texture_get_datap(t);
	unsigned stride = vita2d_texture_get_stride(t) / 4;
	for (int j = 0; j < m->h; j++)
		for (int i = 0; i < m->w; i++)
			d[(size_t)j * stride + i] = ((uint32_t)m->a[(size_t)j * m->stride + i] << 24) | 0x00ffffffu;
	vita2d_texture_set_filters(t, SCE_GXM_TEXTURE_FILTER_LINEAR, SCE_GXM_TEXTURE_FILTER_LINEAR);
	return t;
}

static void make_round_rect_mask(gfx_mask *m, float r)
{
	for (int j = 0; j < m->h; j++)
		for (int i = 0; i < m->w; i++) {
			float x = (float)i + 0.5f - m->w * 0.5f, y = (float)j + 0.5f - m->h * 0.5f;
			float d = sd_round_box(x, y, m->w * 0.5f, m->h * 0.5f, r);
			m->a[(size_t)j * m->stride + i] = (uint8_t)(clampf(0.5f - d, 0.0f, 1.0f) * 255.0f + 0.5f);
		}
}

static unsigned rgba_a(uint32_t rgb, unsigned a)
{
	return (rgb & 0x00ffffffu) | ((uint32_t)(a > 255 ? 255 : a) << 24);
}

/* texture premoltiplicata (colore = trasparenza = copertura): per le luci in
 * somma, dove vita2d non usa la trasparenza della texture */
static vita2d_texture *tex_premul_from_mask(const gfx_mask *m)
{
	vita2d_texture *t = vita2d_create_empty_texture((unsigned)m->w, (unsigned)m->h);
	if (!t)
		return NULL;
	uint32_t *d = (uint32_t *)vita2d_texture_get_datap(t);
	unsigned stride = vita2d_texture_get_stride(t) / 4;
	for (int j = 0; j < m->h; j++)
		for (int i = 0; i < m->w; i++) {
			uint32_t c = m->a[(size_t)j * m->stride + i];
			d[(size_t)j * stride + i] = (c << 24) | (c << 16) | (c << 8) | c;
		}
	vita2d_texture_set_filters(t, SCE_GXM_TEXTURE_FILTER_LINEAR, SCE_GXM_TEXTURE_FILTER_LINEAR);
	return t;
}

static struct {
	vita2d_texture *icons[5], *ring, *disc, *panel, *light, *grad;
	vita2d_texture *glyph[8][FNT_GLYPHS]; /* glifi del nostro font, creati alla prima occorrenza */
} G;

static void gpu_icon(void *ctx, int which, float cx, float cy, float size, uint32_t color, unsigned alpha)
{
	(void)ctx;
	if (which == ICON_RING || which == ICON_DISC) {
		vita2d_texture *t = which == ICON_RING ? G.ring : G.disc;
		vita2d_draw_texture_tint(t, (float)((int)cx - 15), (float)((int)cy - 15), rgba_a(color, alpha));
		return;
	}
	int sz = (int)size; /* stessi conti interi della versione del processore */
	float sc = (float)sz / (float)ICON;
	vita2d_draw_texture_tint_scale(G.icons[which], (float)((int)cx - sz / 2), (float)((int)cy - sz / 2), sc, sc,
	                               rgba_a(color, alpha));
}

static void gpu_add_light(float cx, float cy, float diameter, uint32_t color, unsigned alpha)
{
	/* somma: colore già moltiplicato per l'intensità */
	unsigned r = ((color & 0xff) * alpha) / 255, g = (((color >> 8) & 0xff) * alpha) / 255,
	         b = (((color >> 16) & 0xff) * alpha) / 255;
	float sc = diameter / 256.0f;
	vita2d_set_blend_mode_add(1);
	vita2d_draw_texture_tint_scale(G.light, cx - diameter / 2, cy - diameter / 2, sc, sc, RGBA8(r, g, b, 255));
	vita2d_set_blend_mode_add(0);
}

static void gpu_light(void *ctx, float cx, float cy, uint32_t color, unsigned alpha)
{
	(void)ctx;
	gpu_add_light(cx, cy, 200.0f, color, alpha);
}

static void gpu_panel(void *ctx, int x, int y, unsigned alpha)
{
	(void)ctx;
	vita2d_draw_texture_tint(G.panel, (float)x, (float)y, rgba_a(0x00ffffffu, alpha));
}

static void gpu_rect(void *ctx, int x, int y, int w, int h, uint32_t color, unsigned alpha)
{
	(void)ctx;
	vita2d_draw_rectangle((float)x, (float)y, (float)w, (float)h, rgba_a(color, alpha));
}

static void gpu_text(void *ctx, fnt_face *f, int x, int baseline, const char *t, uint32_t color, unsigned alpha)
{
	(void)ctx;
	if (!f || !t)
		return;
	int pen = x;
	while (*t) {
		fnt_glyph g;
		fnt_get_glyph(f, fnt_next_code(&t), &g);
		if (g.mask && g.face >= 0 && g.face < 8) {
			vita2d_texture **slot = &G.glyph[g.face][g.index];
			if (!*slot) {
				*slot = tex_from_mask(g.mask);
				if (*slot) /* glifi disegnati 1:1: niente interpolazione */
					vita2d_texture_set_filters(*slot, SCE_GXM_TEXTURE_FILTER_POINT, SCE_GXM_TEXTURE_FILTER_POINT);
			}
			if (*slot)
				vita2d_draw_texture_tint(*slot, (float)(pen + g.left), (float)(baseline - g.top), rgba_a(color, alpha));
		}
		pen += g.adv;
	}
}

static const ui_r k_gpu_r = {NULL, gpu_icon, gpu_light, gpu_panel, gpu_rect, gpu_text};

static void gpu_free(void)
{
	vita2d_texture *all[] = {G.icons[0], G.icons[1], G.icons[2], G.icons[3], G.icons[4], G.ring, G.disc, G.panel, G.light,
	                         G.grad};
	for (unsigned i = 0; i < sizeof(all) / sizeof(all[0]); i++)
		if (all[i])
			vita2d_free_texture(all[i]);
	for (int f = 0; f < 8; f++)
		for (int i = 0; i < FNT_GLYPHS; i++)
			if (G.glyph[f][i])
				vita2d_free_texture(G.glyph[f][i]);
	memset(&G, 0, sizeof(G));
}

void xmb_gpu_run(int seconds, void *restore_fb, bool (*abort_cb)(void))
{
	int r = vita2d_init();
	if (r < 0) {
		DW_LOGE("xmbgpu: vita2d_init: 0x%08x", (unsigned)r);
		return;
	}
	vita2d_set_vblank_wait(1);
	memset(&G, 0, sizeof(G));
	uint64_t t_setup = dw_time_us();
	/* stesse maschere della versione del processore */
	gfx_mask m;
	bool ok = true;
	for (int i = 0; i < 5 && ok; i++)
		if ((ok = gfx_mask_alloc(&m, ICON, ICON))) {
			make_icon(&m, i);
			G.icons[i] = tex_from_mask(&m);
			gfx_mask_free(&m);
		}
	if (ok && (ok = gfx_mask_alloc(&m, 30, 30))) {
		make_ring(&m, 11.0f, 1.6f);
		G.ring = tex_from_mask(&m);
		make_disc(&m, 5.5f); /* riscrive tutti i pixel */
		G.disc = tex_from_mask(&m);
		gfx_mask_free(&m);
	}
	if (ok && (ok = gfx_mask_alloc(&m, 600, 56))) {
		make_round_rect_mask(&m, 14.0f);
		G.panel = tex_from_mask(&m);
		gfx_mask_free(&m);
	}
	if (ok && (ok = gfx_mask_alloc(&m, 256, 256))) {
		gfx_mask_radial(&m);
		G.light = tex_premul_from_mask(&m);
		gfx_mask_free(&m);
	}
	/* sfumatura con il dithering, calcolata una volta come nella versione del processore */
	G.grad = vita2d_create_empty_texture(W, H);
	if (G.grad) {
		gfx_surface gs = {(uint32_t *)vita2d_texture_get_datap(G.grad), W, H, (int)(vita2d_texture_get_stride(G.grad) / 4), 0};
		gfx_vgradient_fast(&gs, 0, H, lerp_color(GFX_RGB(8, 12, 38), GFX_RGB(10, 22, 44), 0.5f),
		                   lerp_color(GFX_RGB(40, 14, 58), GFX_RGB(22, 12, 60), 0.5f));
		vita2d_texture_set_filters(G.grad, SCE_GXM_TEXTURE_FILTER_POINT, SCE_GXM_TEXTURE_FILTER_POINT);
	}
	if (!ok || !G.icons[4] || !G.ring || !G.disc || !G.panel || !G.light || !G.grad || !fnt_init()) {
		DW_LOGE("xmbgpu: risorse non create");
		gpu_free();
		vita2d_fini();
		return;
	}
	X.f_label = fnt_open(22, true);
	X.f_title = fnt_open(25, false);
	X.f_title_b = fnt_open(25, true);
	X.f_sub = fnt_open(16, false);
	X.f_small = fnt_open(17, false);
	DW_LOGI("xmbgpu: pronta in %u ms; CPU %d MHz, GPU %d MHz", (unsigned)((dw_time_us() - t_setup) / 1000),
	        scePowerGetArmClockFrequency(), scePowerGetGpuClockFrequency());

	nav_state n;
	memset(&n, 0, sizeof(n));
	n.hud = true;
	sceCtrlSetSamplingMode(SCE_CTRL_MODE_DIGITAL);
	uint64_t t0 = dw_time_us(), last = t0, next_log = t0 + 1000000;
	n.last_input = t0;
	unsigned frames = 0;
	int shots = 0;
	uint64_t s_cpu = 0, s_gpu = 0, s_cpu_max = 0, s_gpu_max = 0, s_frame_max = 0, a_frames = 0, a_cpu = 0;
	char hud[96] = "", right[64] = "";
	static const uint32_t lcol[N_LIGHTS] = {GFX_RGB(40, 120, 255), GFX_RGB(200, 60, 220), GFX_RGB(0, 190, 200),
	                                        GFX_RGB(255, 120, 60), GFX_RGB(120, 80, 255)};
	while (!n.quit && dw_time_us() - t0 < (uint64_t)seconds * 1000000u && !(abort_cb && abort_cb())) {
		uint64_t now = dw_time_us();
		float dt = (float)(now - last) / 1e6f;
		if (dt > 0.1f)
			dt = 0.1f;
		if (now - last > s_frame_max)
			s_frame_max = now - last;
		last = now;
		nav_update(&n, now, dt);
		float t = (float)(now - t0) / 1e6f;
		SceDateTime clk;
		if (sceRtcGetCurrentClockLocalTime(&clk) >= 0) {
			int bat = scePowerGetBatteryLifePercent();
			snprintf(right, sizeof(right), "%02u:%02u    %d%%", clk.hour, clk.minute, bat >= 0 && bat <= 100 ? bat : 0);
		}

		uint64_t c0 = dw_time_us();
		vita2d_start_drawing();
		vita2d_draw_texture(G.grad, 0, 0);
		/* luci dello sfondo che si muovono (le stesse della versione del processore) */
		for (int i = 0; i < N_LIGHTS; i++) {
			float aa = t * (0.07f + 0.023f * i) + i * 1.7f, bb = t * (0.05f + 0.017f * i) + i * 2.9f;
			float cx = W * (0.5f + 0.45f * sinf(aa)), cy = H * (0.5f + 0.42f * sinf(bb * 1.3f));
			gpu_add_light(cx, cy, 400.0f, lcol[i], 70);
		}
		ui_state us = {n.cat, n.item, n.cat_pos, n.item_pos, right, n.hud ? hud : NULL};
		draw_ui(&k_gpu_r, &us);
		vita2d_end_drawing();
		uint64_t c1 = dw_time_us();
		vita2d_wait_rendering_done(); /* solo per misurare il tempo della GPU */
		uint64_t c2 = dw_time_us();
		if ((shots == 0 && now - t0 > 3000000) || (shots == 1 && now - t0 > 8000000)) {
			char path[64];
			snprintf(path, sizeof(path), "ux0:data/dreamware/shot%d.rgba", ++shots);
			FILE *f = fopen(path, "wb");
			if (f) {
				fwrite(vita2d_get_current_fb(), 1, (size_t)W * H * 4, f); /* righe da 960 pixel */
				fclose(f);
				DW_LOGI("xmbgpu: cattura %s", path);
			}
		}
		vita2d_swap_buffers();

		uint64_t cpu = c1 - c0, gpu = c2 - c1;
		s_cpu += cpu;
		s_gpu += gpu;
		if (cpu > s_cpu_max)
			s_cpu_max = cpu;
		if (gpu > s_gpu_max)
			s_gpu_max = gpu;
		frames++;
		a_frames++;
		a_cpu += cpu;
		if (now >= next_log) {
			next_log += 1000000;
			char ca[24], cm[24], ga[24], fm[24];
			ms1(ca, sizeof(ca), s_cpu / frames);
			ms1(cm, sizeof(cm), s_cpu_max);
			ms1(ga, sizeof(ga), s_gpu / frames);
			ms1(fm, sizeof(fm), s_frame_max);
			DW_LOGI("xmbgpu %3u s: %u fps, CPU per frame %s ms (max %s), attesa GPU %s ms, frame max %s ms; CPU %d MHz, "
			        "GPU %d MHz",
			        (unsigned)((now - t0) / 1000000), frames, ca, cm, ga, fm, scePowerGetArmClockFrequency(),
			        scePowerGetGpuClockFrequency());
			snprintf(hud, sizeof(hud), "%u fps · CPU %s ms", frames, ca);
			frames = 0;
			s_cpu = s_gpu = s_cpu_max = s_gpu_max = s_frame_max = 0;
		}
	}
	char ra[24];
	DW_LOGI("xmbgpu: riepilogo: %llu frame, CPU per frame %s ms", (unsigned long long)a_frames,
	        ms1(ra, sizeof(ra), a_frames ? a_cpu / a_frames : 0));
	vita2d_wait_rendering_done();
	gpu_free();
	fnt_term();
	vita2d_fini();
	if (restore_fb) {
		show_fb(restore_fb);
		sceDisplayWaitVblankStart();
	}
}

/* Prova minima di vita2d: rosso pieno, rettangolo bianco, una texture; cattura e
 * valori di alcuni pixel nel log. */
void xmb_gpu_test(void *restore_fb)
{
	int r = vita2d_init();
	DW_LOGI("gputest: vita2d_init 0x%08x", (unsigned)r);
	if (r < 0)
		return;
	gfx_mask m;
	vita2d_texture *t = NULL;
	if (gfx_mask_alloc(&m, 64, 64)) {
		make_disc(&m, 28.0f);
		t = tex_from_mask(&m);
		gfx_mask_free(&m);
	}
	for (int frame = 0; frame < 90; frame++) {
		vita2d_start_drawing();
		vita2d_set_clear_color(RGBA8(200, 0, 0, 255));
		vita2d_clear_screen();
		vita2d_draw_rectangle(100, 100, 300, 120, RGBA8(255, 255, 255, 255));
		if (t)
			vita2d_draw_texture_tint(t, 500, 100, RGBA8(0, 255, 0, 255));
		vita2d_end_drawing();
		vita2d_wait_rendering_done();
		if (frame == 60) {
			const uint32_t *fb = (const uint32_t *)vita2d_get_current_fb();
			DW_LOGI("gputest: fb %p, pixel (10,10) %08x, (150,150) %08x, (532,132) %08x", (const void *)fb,
			        (unsigned)fb[10 * W + 10], (unsigned)fb[150 * W + 150], (unsigned)fb[132 * W + 532]);
			FILE *f = fopen("ux0:data/dreamware/gputest.rgba", "wb");
			if (f) {
				fwrite(fb, 1, (size_t)W * H * 4, f);
				fclose(f);
			}
		}
		vita2d_swap_buffers();
	}
	if (t)
		vita2d_free_texture(t);
	vita2d_fini();
	if (restore_fb) {
		show_fb(restore_fb);
		sceDisplayWaitVblankStart();
	}
}
