/* SPDX-License-Identifier: AGPL-3.0-or-later
 * Dreamware Aggiornamento (DRMW00002) — installazione vera della metà dreamware e ritorno indietro (codice vero,
 * anche nella build pubblica). Specifica: research_notes/Aggiornamenti OTA/piano_tappa4.md, sezioni 5.4, 5.5, 5.8,
 * 10 e 14. Le decisioni e i file sono del core (dw/ota_installa.h) con il file system della PSVITA
 * (ota_installa_vita.h, dwi_fs(DW_OI_AGGIORNA)); qui ci sono la riverifica della firma, la batteria, lo schermo e
 * la scelta di cosa fare dopo. Blocchi, guardiano, lancio e riavvio restano a main.c.
 */
#ifndef DW_AGGIORNA_INSTALLA_H
#define DW_AGGIORNA_INSTALLA_H

#include "ota_installa_vita.h"

#include <stdbool.h>

/* Cosa deve fare main.c dopo agi_esegui. */
typedef enum {
	AGI_DREAMWARE = 0, /* via aggiornamento.in_corso, sblocchi, Dreamware riaperto */
	AGI_RIAVVIA,       /* via aggiornamento.in_corso, sblocchi, riavvio (giornale in PROVA, o in RIPRISTINATO con dwps o
	                    * dwboot fra le voci: dw_oi_riavvio_dopo_ritorno) */
	AGI_MENU,          /* menu di emergenza con un avviso: sblocchi prima di aprirlo */
} agi_dopo;

/* Un lavoro intero: aspetta Dreamware chiuso (R3, dwi_app_chiusa, 10 s), legge il giornale (o l'elenco), decide
 * con dw_oi_decidi_aggiorna, riverifica, installa o torna indietro, mostra "File %d di %d" e il messaggio finale
 * (5 s). Torna sempre.
 *  - da: DW_OI_R_DWBOOT (ripristina.richiesta fresca), DW_OI_R_INSTALLA o DW_OI_R_RIPRISTINA (richiesta.txt fresca,
 *    oppure Continua e Ripristina del menu);
 *  - causa: quella di richiesta.txt per RIPRISTINA (AVVII, PLUGIN, RIPRESA), DW_OI_CAUSA_DWBOOT per dwboot,
 *    DW_OI_CAUSA_MANO dal menu;
 *  - a_mano: scelto dall'utente nel menu (fermo torna a 0);
 *  - avviso: con AGI_MENU l'id del testo da mostrare all'apertura del menu (AGM_T_PIENA, AGM_T_INTERVENTO o
 *    AGM_T_NESSUNA_PRECEDENTE, oppure -1), altrimenti non cambia.
 * Prima di chiamarla main.c ha già tolto la richiesta, preso i blocchi di base, acceso il guardiano a
 * DW_OI_GUARDIANO_S e avviato sveglia.c. Dal menu solo se al tetto di DW_OI_TETTO_S mancano almeno
 * DW_OI_MARGINE_MENU_S secondi. */
agi_dopo agi_esegui(dw_oi_da da, dw_oi_causa causa, bool a_mano, int *avviso);

/* Stato del giornale per il menu di emergenza, letto a ogni apertura (non cambia lo stato dell'aggiornamento: al
 * massimo finisce la rinomina di un giornale.txt.tmp intero). */
typedef struct {
	bool interrotto;   /* voce "Continua l'aggiornamento" (INSTALLA e RIPRISTINO) */
	bool precedente;   /* c'è una versione da rimettere */
	char versione[6];  /* quale ("0.2"), "" se non c'è */
	bool perde;        /* quella versione non legge i dati cifrati (dw_oi_ritorno_perde) */
} agi_stato_menu;
void agi_per_menu(agi_stato_menu *s);

/* "Apri Dreamware" dal menu con un aggiornamento a metà: fermo=1, così il client non lo riapre da solo. Negli altri
 * casi non scrive niente. */
void agi_apri_dreamware(void);

#endif
