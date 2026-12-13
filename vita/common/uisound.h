/* SPDX-License-Identifier: AGPL-3.0-or-later
 * Dreamware — suoni dei menu (XMB, menu in gioco, schermata di blocco).
 *
 * Suoni brevi e discreti, sintetizzati nel programma (nessun campione di
 * terzi), suonati da un thread su una porta audio VOICE separata da quella del
 * gioco (MAIN): si sommano all'audio della partita senza toccarlo.
 */
#ifndef DW_VITA_UISOUND_H
#define DW_VITA_UISOUND_H

#include <stdbool.h>

typedef enum {
	UISND_MOVE,     /* su/giù fra le voci */
	UISND_CATEGORY, /* sinistra/destra fra le categorie */
	UISND_SELECT,   /* X */
	UISND_BACK,     /* O, chiusura di un menu */
	UISND_TICK,     /* un passo di una barra (volume, luminosità) o un tocco della schermata di blocco */
	UISND_UNLOCK,   /* sbloccato */
	UISND_COUNT
} uisnd_kind;

/* Prepara i suoni e il thread (una volta). */
bool uisnd_init(void);
void uisnd_set_enabled(bool on);
/* Non blocca: il suono parte dal thread (uno alla volta, l'ultimo vince). */
void uisnd_play(uisnd_kind k);

#endif
