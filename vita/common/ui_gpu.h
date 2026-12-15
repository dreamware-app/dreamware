/* SPDX-License-Identifier: AGPL-3.0-or-later
 * Dreamware — disegno dell'interfaccia con la GPU (vita2d), fuori dal gioco.
 *
 * Aspetto approvato con la demo (OSSERVAZIONI 2026-12-07): sfondo a sfumatura
 * con luci morbide che si muovono, icone generate dal codice, pannelli "vetro"
 * arrotondati, testo con i nostri glifi del font di sistema (font_vita).
 * Durante il gioco la GPU resta inattiva: il video va dal decoder allo schermo.
 * Colori: GFX_RGB (gfx.h), alpha a parte (0..255).
 */
#ifndef DW_VITA_UI_GPU_H
#define DW_VITA_UI_GPU_H

#include "font_vita.h"
#include "gfx.h"

#include <stdbool.h>
#include <stdint.h>

#define UIG_W 960
#define UIG_H 544

/* icone */
enum {
	UIG_ICON_CONSOLE,
	UIG_ICON_GAME,
	UIG_ICON_VITA,
	UIG_ICON_DREAMWARE,
	UIG_ICON_COUNT_BIG, /* le precedenti sono da 96 px */
	UIG_IT_FIRST = UIG_ICON_COUNT_BIG, /* icone delle voci, 40 px */
	UIG_IT_PS5 = UIG_IT_FIRST, /* con l'incavo per il punto di stato */
	UIG_IT_ADD_PS5,
	UIG_IT_SEARCH,
	UIG_IT_ACCOUNT,
	UIG_IT_REKEY,
	UIG_IT_QUALITY,
	UIG_IT_TEARING,
	UIG_IT_STATS,
	UIG_IT_MIC,
	UIG_IT_MIC_OFF,
	UIG_IT_REAR,
	UIG_IT_SWAP, /* due frecce opposte: scambiare (tasti dorsali) */
	UIG_IT_POWER,
	UIG_IT_RESTART,
	UIG_IT_WIFI, /* la voce PSVITA > Wi-Fi è stata tolta (2026-12-10): per ora non usata */
	UIG_IT_BRIGHT,
	UIG_IT_GEAR,
	UIG_IT_AUTOSTART,
	UIG_IT_SOUND,
	UIG_IT_SOUND_OFF,
	UIG_IT_ANIM,
	UIG_IT_VERSION,
	UIG_IT_LICENSE,
	UIG_IT_CREDITS,
	UIG_IT_LINGUA, /* globo */
	UIG_IT_END,
	UIG_ICON_RING = UIG_IT_END, /* 30 px; l'XMB non la usa più */
	UIG_ICON_DISC,
	UIG_ICON_BTN_CROSS, /* simboli dei tasti, ~18 px dentro i 30 */
	UIG_ICON_BTN_CIRCLE,
	UIG_ICON_BTN_DPAD,
	UIG_ICON_BTN_SQUARE,
	UIG_ICON_BTN_TRIANGLE,
	UIG_ICON_CHECK_OFF, /* casella da spuntare, vuota e spuntata */
	UIG_ICON_CHECK_ON,
	UIG_ICON_BOLT, /* fulmine pieno: batteria in carica (30 px) */
	UIG_ICON_NOTE_OK, /* popup rapidi (30 px, pieni con il segno scavato): riuscito, avviso, informazione */
	UIG_ICON_NOTE_WARN,
	UIG_ICON_NOTE_INFO,
	UIG_ICON_COUNT
};
/* centro del punto di stato (UIG_ICON_DISC) rispetto al centro dell'icona di una voce */
#define UIG_IT_DOT_X 9
#define UIG_IT_DOT_Y 10

/* font */
enum { UIG_F_LABEL, UIG_F_TITLE, UIG_F_TITLE_B, UIG_F_SUB, UIG_F_SMALL, UIG_F_BIG, UIG_F_CLOCK, UIG_F_STATUS, UIG_F_COUNT };
/* UIG_F_STATUS: la barra in alto del menu principale (ora, batteria, Wi-Fi), più grande dei suggerimenti */

bool uig_init(void);
void uig_fini(void);
fnt_face *uig_font(int which);

/* Un frame: sfondo (con le luci in movimento se animated), poi le primitive,
 * poi uig_end che lo mostra al prossimo vblank. t: secondi dall'avvio. */
void uig_begin(float t, bool animated);
void uig_end(void);
/* Menu sopra il gioco: frame senza sfondo, poi il video del gioco (framebuffer
 * del decoder già mappato nella GPU) scurito a bright/255; uig_finish aspetta
 * che la GPU abbia finito (per rilasciare il framebuffer al decoder). */
void uig_begin_plain(void);
void uig_video(const void *fb, unsigned bright);
void uig_finish(void);
#if DW_STRUMENTI
/* salva il prossimo frame (RGBA 960x544) in path, per le prove dal PC */
void uig_capture(const char *path);
#endif
/* un dialogo di sistema (tastiera, sceImeDialog) è aperto: uig_end lo disegna */
void uig_set_dialog(bool on);

void uig_icon(int which, float cx, float cy, float size, uint32_t color, unsigned alpha);
/* colore fra a (t = 0) e b (t = 1) */
uint32_t uig_mix(uint32_t a, uint32_t b, float t);
/* tema del fondo: grigio piatto, motivo tono su tono, fascia in basso (44 px) */
typedef struct {
	uint32_t bg, pattern, band;
} uig_theme;
void uig_set_theme(const uig_theme *t);
/* luce morbida sommata al fondo, diametro in pixel */
void uig_light(float cx, float cy, float diameter, uint32_t color, unsigned alpha);
/* pannello "vetro" arrotondato di qualsiasi misura */
void uig_panel(int x, int y, int w, int h, uint32_t color, unsigned alpha);
void uig_rect(int x, int y, int w, int h, uint32_t color, unsigned alpha);
/* rettangolo con gli angoli arrotondati di raggio r (al massimo metà del lato corto); r = 0: spigoli vivi */
void uig_tondo(int x, int y, int w, int h, int r, uint32_t color, unsigned alpha);
/* lo stesso, con una striscia larga largo px del colore striscia a sinistra, che segue la curva degli angoli. Trasparente usa un
 * ritaglio: mai dentro un altro uig_clip */
void uig_tondo_striscia(int x, int y, int w, int h, int r, uint32_t color, uint32_t striscia, int largo, unsigned alpha);
/* da qui si disegna solo dentro il rettangolo [x0,x1) x [y0,y1), fino a uig_clip_off */
void uig_clip(int x0, int y0, int x1, int y1);
void uig_clip_off(void);
/* testo dalla linea di base; ritorna la larghezza */
int uig_text(fnt_face *f, int x, int baseline, const char *t, uint32_t color, unsigned alpha);
int uig_text_width(fnt_face *f, const char *t);

/* Codice QR: mod[size * size] riga per riga (1 = modulo scuro, dw/qr.h), in una texture
 * con un pixel per modulo; uig_qr_draw lo disegna nero su bianco a px pixel per modulo
 * (il margine chiaro attorno lo disegna chi chiama), senza sfumature. Una sola alla volta;
 * uig_qr_clear la libera (aspetta la GPU). */
bool uig_qr_set(const uint8_t *mod, int size);
void uig_qr_draw(int x, int y, int px);
void uig_qr_clear(void);

/* Nel registro: memoria libera (CDRAM, RAM, RAM contigua) e glifi creati, con where
 * per dire dove si misura (avvio, prima e dopo la partita...). */
void uig_mem_log(const char *where);
/* Fluidità dall'ultima chiamata: frame, quanti oltre i 25 ms (vblank saltati), tempo
 * per prepararli; print false la azzera soltanto. */
void uig_frames_log(bool print);

#endif
