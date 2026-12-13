/* SPDX-License-Identifier: AGPL-3.0-or-later
 * Dreamware — account PSN sulla Vita (tappa 3 del gioco fuori casa): token conservati in
 * DWP_TOKEN_FILE, accesso con il codice scritto dall'utente e rinnovo a ogni accensione,
 * tutti e due in un thread (l'interfaccia resta viva), callback dei token per la sequenza
 * PSN del core (dw/psn_connect.h). La logica vera (scambio, rinnovo, esiti) è nel core
 * (dw/psn_auth.h), uguale a dwcli: qui solo file, thread e blocco.
 *
 * Un solo rinnovo alla volta (blocco interno): lo stesso refresh token presentato due
 * volte può essere annullato da Sony. I token nuovi si salvano subito (file temporaneo,
 * sync, rinomina; alla lettura il temporaneo vale se manca il file vero).
 *
 * Versione di sviluppo: il file è in chiaro, come i .dwreg (sigillarlo con la chiave
 * della Vita è un lavoro della versione per tutti, docs/DA_FARE.md).
 * SICUREZZA: mai token, codici, duid o ID account nel registro.
 */
#ifndef DW_VITA_PSN_VITA_H
#define DW_VITA_PSN_VITA_H

#include "dw/psn.h"
#include "dw/psn_auth.h"

#include <stdbool.h>

#define DWP_TOKEN_FILE "ux0:data/dreamware/psn-token.dat"

typedef enum {
	DWP_NONE = 0, /* nessun accesso */
	DWP_LINKED,   /* accesso fatto: si gioca anche fuori casa */
	DWP_REJECTED, /* Sony ha rifiutato il rinnovo: accesso da rifare */
} dwp_state;

/* All'avvio, prima di tutto il resto (legge solo lo stato del file, niente rete). */
void dwp_init(void);
dwp_state dwp_get_state(void);

/* Rinnovo dell'accesso (forzato) in un thread: a ogni accensione, quando c'è il Wi-Fi.
 * false se non c'è un accesso o se un rinnovo è già in corso. */
bool dwp_refresh_start(void);
/* Prima di una partita via Internet: lo stesso rinnovo, ma solo se all'access token restano
 * meno di min_left_s secondi (così la partita parte con un'ora quasi intera). */
bool dwp_refresh_start_if(int min_left_s);
bool dwp_refresh_busy(void);
/* Esito dell'ultimo rinnovo finito (DW_PSN_AUTH_OK anche se non ne è stato fatto
 * nessuno) e "Sony l'ha appena rifiutato": vero una volta sola, per un avviso. */
dw_psn_auth_status dwp_refresh_result(void);
bool dwp_refreshed(void); /* almeno un rinnovo finito da quando Dreamware è aperto */
bool dwp_take_rejected_notice(void);

/* duid da usare per un accesso nuovo: quello del file se c'è (come dwcli), altrimenti
 * uno nuovo. */
bool dwp_login_duid(char out[DW_PSN_DUID_LEN + 1]);

/* Accesso con il codice (già estratto con dw_psn_extract_code) in un thread: scambio,
 * salvataggio subito, poi ID account. false anche se un rinnovo è in corso: prima
 * aspettare dwp_refresh_busy() == false (senza bloccare l'interfaccia). */
bool dwp_login_start(const char *code, const char *duid);
bool dwp_login_busy(void);
typedef struct {
	dw_psn_auth_status status;
	int http_status;
	bool saved;          /* token salvati nel file */
	bool account_ok;     /* ID account ricavato */
	char account_b64[16]; /* segreto: mai nel registro; azzerare dopo l'uso */
} dwp_login_result;
/* Esito dell'accesso finito (false se è ancora in corso o non è mai partito). */
bool dwp_login_take(dwp_login_result *r);

/* Callback dei token per dw_psnc_opts.tokens (user = dw_https della partita): legge il
 * file e rinnova se serve (o se force), salvando subito. Errori come vuole
 * dw_psn_tokens_fn: DW_ERR_REFUSED = accesso da rifare. Blocca finché un rinnovo in corso
 * (dwp_refresh_start) non finisce: chi chiama dal thread dell'interfaccia aspetti prima
 * dwp_refresh_busy() == false. */
dw_err dwp_tokens(void *user, dw_psn_tokens *t, bool force);

/* Scollega: cancella il file dei token (l'ID account per il gioco in casa resta). */
void dwp_unlink(void);

#endif
