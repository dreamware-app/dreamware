/* SPDX-License-Identifier: AGPL-3.0-or-later
 * Dreamware Aggiornamento (DRMW00002) — schermata di testo: un titolo e qualche riga sul fondo del
 * tema Grafite, disegnata dal processore in un framebuffer in CDRAM (come il programma di prova
 * vita/otaprova). Font di sistema (PVF); senza font si vede solo il fondo.
 *
 * Il menu di emergenza (menu.c) disegna da sé in s->ram con gfx_* e fnt_*, poi ags_presenta; per lui
 * ags_menu_init aggiunge tre font, i simboli dei tasti (croce e cerchio) e il fulmine della batteria in
 * carica, come nel client. La schermata di un lavoro vero (installa.c, ags_disegna_lavoro) ha lo stesso aspetto
 * del menu: titolo in alto, la fascia in basso e in mezzo "File i di n" con la sua barra.
 */
#ifndef DW_AGGIORNA_SCHERMO_H
#define DW_AGGIORNA_SCHERMO_H

#include "font_vita.h"
#include "gfx.h"

#include <psp2/types.h>

#include <stdbool.h>
#include <stdint.h>

/* dimensioni dei font di sistema (pixel) */
#define AGS_PX_TITOLO 28
#define AGS_PX_TESTO 22
#define AGS_PX_PICCOLO 18 /* solo menu: sottotitoli e fascia in basso */
#define AGS_PX_STATO 21   /* solo menu: la percentuale della batteria, come la barra in alto del client */

typedef struct {
	uint32_t *fb;
	SceUID blk;
	gfx_surface ram, scr;
	fnt_face *title, *body;
	bool font;
	uint64_t ultimo_us; /* ultimo disegno: al massimo uno al secondo, salvo forza */
	/* solo menu (ags_menu_init): testo piccolo, testo in grassetto, batteria, simboli croce e cerchio,
	 * fulmine (fulmine.a NULL = non c'è) */
	fnt_face *small, *body_bold, *stato;
	gfx_mask croce, cerchio, fulmine;
	bool simboli;
} ags;

/* Framebuffer e font; false = niente schermata (si va avanti lo stesso). */
bool ags_init(ags *s);
/* Titolo a y=120, righe ogni 34 px da y=180, in basso il nome e la versione. Ridisegna al massimo
 * una volta al secondo; con ags_disegna_ora subito. */
void ags_disegna(ags *s, const char *titolo, const char *const *righe, int n);
void ags_disegna_ora(ags *s, const char *titolo, const char *const *righe, int n);
void ags_fine(ags *s);

/* ---- installazione e ritorno indietro (installa.c) ---- */
typedef struct {
	const char *titolo;
	const char *riga;   /* "File 3 di 9", o il messaggio finale */
	const char *avviso; /* riga sotto la barra ("Non spegnere la PSVITA..."), NULL = niente */
	const char *fascia; /* tasti in basso, con {X} e {O}; NULL = niente */
	int fatti, tutti;   /* barra d'avanzamento; tutti = 0: niente barra */
} ags_lavoro;
/* Disegna e mostra subito (circa 20 ms di processore). Vuole i font di ags_menu_init; senza schermata o senza font
 * non fa niente. */
void ags_disegna_lavoro(ags *s, const ags_lavoro *l);

/* ---- menu di emergenza ---- */
/* Font piccolo, grassetto e della batteria, simboli dei tasti, fulmine. Dopo ags_init riuscita; false = manca
 * qualcosa (al posto dei font mancanti quello del testo, al posto dei simboli le lettere X e O, senza fulmine
 * in carica resta il riempimento verde). */
bool ags_menu_init(ags *s);
/* Simbolo di un tasto con il centro in (cx, cy): 'X' croce, 'O' cerchio, '+' frecce. */
void ags_simbolo(ags *s, char tasto, int cx, int cy, uint32_t col);
/* Fulmine della batteria in carica (l'icona da 30 px del client) con il centro in (cx, cy). */
void ags_fulmine(ags *s, int cx, int cy, uint32_t col);
/* Testo dalla posizione x con la riga di base a base, con i simboli al posto di {X}, {O} e {+} (px: la
 * dimensione del font, per centrare i simboli sulle maiuscole); croce e cerchio nei loro colori, le
 * frecce come il testo. Ritorna la larghezza; con disegna false misura soltanto. */
int ags_testo_tasti(ags *s, fnt_face *f, int px, int x, int base, const char *testo, uint32_t col, unsigned alpha,
                    uint32_t col_croce, uint32_t col_cerchio, bool disegna);
/* Copia sullo schermo quello che è stato disegnato in s->ram. */
void ags_presenta(ags *s);

#endif
