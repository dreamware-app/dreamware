/* SPDX-License-Identifier: AGPL-3.0-or-later
 * Dreamware — collegamento di sviluppo con il PC (app di prova e client).
 *
 * SOLO BUILD DI SVILUPPO (DW_STRUMENTI = 1): nella pubblica devlink.c non si compila, non si
 * apre nessuna porta e qui ci sono solo le risposte "niente" per le funzioni che il codice vero
 * chiama. Il registro in memoria e quello della partita su file stanno in registro.h e ci sono
 * in tutte le build.
 *
 * Il log va in un anello in memoria (registro.c); un server TCP (dw/probe.h,
 * porta DW_PROBE_PORT) lo manda ai PC che si collegano (dwcli vita, fino a 3
 * insieme) e ne riceve i comandi, uno per riga. "stop" non si accoda: segnala di
 * interrompere quello che è in corso. Il server non si blocca su un PC sparito
 * (chiuso dopo 8 s senza ricevere) e riapre la porta quando cambia la rete.
 * Facoltativo: l'eco UDP per misurare la latenza del Wi-Fi (dwcli ping). I
 * thread stanno sul core 0, con il thread di rete.
 */
#ifndef DW_VITA_DEVLINK_H
#define DW_VITA_DEVLINK_H

#include "registro.h" /* dwl_init_log, dwl_game_*, DW_STRUMENTI */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define DWL_STOP_MS 200 /* attesa di dwl_stop */

#if DW_STRUMENTI
/* Server del log e dei comandi (dopo che la rete è pronta); echo: eco UDP. */
void dwl_start(bool echo);
/* Chiusura: lascia al server il tempo di inviare le ultime righe. */
void dwl_stop(void);

/* Prova: chiude i collegamenti e riapre la porta, come quando cambia la rete. */
void dwl_reopen(void);
/* Nel registro: stato del server (PC collegati, riaperture, PC chiusi perché fermi). */
void dwl_server_log(void);

/* Prossimo comando ricevuto dal PC. */
bool dwl_take_command(char *out, size_t cap);
/* "stop" ricevuto dal PC (si azzera con dwl_clear_stop). */
bool dwl_stop_requested(void);
void dwl_clear_stop(void);
bool dwl_client_connected(void);
uint32_t dwl_echo_count(void);
/* diagnosi dei blocchi: stato del server del log, giri, byte di log scritti */
void dwl_debug_state(int *where, uint32_t *loops, uint32_t *log_bytes);

#else /* build pubblica */

#include "dw/net.h" /* dw_sleep_ms */

/* La stessa attesa di sempre anche senza un server da chiudere: i tempi delle uscite (passaggio a Dreamware
 * Aggiornamento compreso) restano quelli provati. */
static inline void dwl_stop(void) { dw_sleep_ms(DWL_STOP_MS); }
#endif

#endif
