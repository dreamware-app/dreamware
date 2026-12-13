/* SPDX-License-Identifier: AGPL-3.0-or-later
 * Dreamware Aggiornamento (DRMW00002) — menu di emergenza (menu.c; la logica pura in menu_logica.h).
 */
#ifndef DW_AGGIORNA_MENU_H
#define DW_AGGIORNA_MENU_H

#include "menu_logica.h"

/* Mostra il menu di emergenza e aspetta la scelta: AGM_ESCI_APRI, AGM_ESCI_RIAVVIA, AGM_ESCI_SPEGNI,
 * AGM_ESCI_RIPRISTINA (già confermato) o AGM_ESCI_CONTINUA; il resto lo fa main.c, che dopo un lavoro andato male
 * può richiamarla. avviso: testo da mostrare subito in una finestra (AGM_T_PIENA, AGM_T_INTERVENTO o
 * AGM_T_NESSUNA_PRECEDENTE, da agi_esegui), -1 = nessuno.
 * Da chiamare con la schermata pronta (ags_init riuscita, font compresi) e dopo l'avvio della rete (registro e
 * comandi dal PC). Non prende blocchi; dei file di Dreamware legge solo versione.txt e non ne scrive nessuno. */
int agm_menu(int avviso);

#endif
