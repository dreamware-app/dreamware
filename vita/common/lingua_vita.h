/* SPDX-License-Identifier: AGPL-3.0-or-later
 * Dreamware: la lingua sullo schermo, per il client e per Dreamware Aggiornamento. La regola sta in testi.h (dwt_lingua):
 * italiano se la PSVITA è in italiano, inglese con ogni altra lingua, oppure quella scelta dall'utente.
 *
 * lng_sistema_leggi chiama il sistema: all'avvio e al ritorno dalle Impostazioni di Sony, mai in partita. Tutto il resto
 * legge numeri già in memoria. Si scrive solo dal thread principale. */
#ifndef DW_VITA_LINGUA_VITA_H
#define DW_VITA_LINGUA_VITA_H

#include "testi.h"

#include <stdbool.h>

/* Legge lingua, formato della data e dell'ora della PSVITA. */
void lng_sistema_leggi(void);
/* Scelta dell'utente: DWT_AUTO, DWT_SOLO_IT o DWT_SOLO_EN. */
void lng_scegli(int scelta);
/* DWT_IT o DWT_EN. */
int lng_lingua(void);
/* Solo in inglese: ore a 12 e mese prima del giorno, se la PSVITA è impostata così. In italiano sempre no. */
bool lng_dodici(void);
bool lng_mese_prima(void);

#endif
