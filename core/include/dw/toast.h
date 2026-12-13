/* SPDX-License-Identifier: AGPL-3.0-or-later
 * Dreamware — popup rapidi dell'interfaccia: tempi dell'animazione (parte pura, senza GPU).
 *
 * Un popup entra con una dissolvenza e un piccolo scorrimento (DW_TOAST_IN_MS), resta in
 * vista per un tempo che cresce con la lunghezza del testo (da 2,5 a 5 s) ed esce allo
 * stesso modo (DW_TOAST_OUT_MS). Un popup nuovo con il vecchio ancora in vista non riparte
 * da zero: il pannello resta, la larghezza passa a quella nuova e il testo vecchio sfuma
 * prima che compaia il nuovo (DW_TOAST_SWAP_MS). I tempi partono dal primo frame in cui il
 * popup si disegna: chiesto durante una partita (GPU ferma), si vede intero al ritorno.
 * Tutto è calcolato dal tempo trascorso, senza stato che avanza a ogni frame.
 */
#ifndef DW_TOAST_H
#define DW_TOAST_H

#include "dw/common.h"

#ifdef __cplusplus
extern "C" {
#endif

#define DW_TOAST_IN_MS 180   /* entrata */
#define DW_TOAST_OUT_MS 150  /* uscita */
#define DW_TOAST_SWAP_MS 200 /* cambio di testo con il popup in vista */
#define DW_TOAST_MIN_MS 2500 /* in vista, uscita compresa: almeno */
#define DW_TOAST_MAX_MS 5000 /* al massimo */

/* Caratteri visibili di un testo UTF-8; i simboli dei tasti ("{X}", "{O}"...) contano uno. */
int dw_toast_chars(const char *text);
/* Durata in vista (uscita compresa) per un testo: 1,5 s più 55 ms a carattere, fra 2,5 e 5 s. */
uint32_t dw_toast_hold_ms(const char *text);

typedef struct {
	uint32_t hold_ms; /* durata totale dal primo frame, uscita compresa */
	float vis0;       /* visibilità di partenza: > 0 se prende il posto di un popup in vista */
	bool swap;        /* c'è un testo vecchio da sostituire */
} dw_toast_anim;

typedef struct {
	float vis;   /* 0 nascosto .. 1 in vista, già con l'andamento morbido (trasparenza, scorrimento) */
	float level; /* la stessa senza andamento morbido: vis0 di un popup che prende il posto di questo */
	float old_a; /* testo vecchio: da 1 a 0 nella prima metà del cambio */
	float new_a; /* testo nuovo: da 0 a 1 nella seconda metà (1 senza cambio) */
	float morph; /* larghezza: 0 = quella vecchia, 1 = quella nuova (andamento morbido) */
	bool done;   /* finito: niente da disegnare */
} dw_toast_frame;

/* Stato al tempo t_ms dal primo frame. */
void dw_toast_at(const dw_toast_anim *a, uint32_t t_ms, dw_toast_frame *f);
/* Andamento morbido (cubica che rallenta alla fine): 0 -> 0, 1 -> 1. */
float dw_ease_out(float x);

#ifdef __cplusplus
}
#endif

#endif /* DW_TOAST_H */
