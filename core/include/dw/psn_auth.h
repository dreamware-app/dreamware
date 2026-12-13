/* SPDX-License-Identifier: AGPL-3.0-or-later
 * Dreamware — accesso all'account PSN e rinnovo dei token, uguali per dwcli e per la Vita:
 * scambio del codice scritto dall'utente, rinnovo con il refresh token, decisione "serve
 * un rinnovo?" ed esito in poche categorie per l'interfaccia ("codice scaduto", "ora
 * sbagliata", "nessuna rete", "accesso da rifare").
 *
 * La conservazione dei token (file, in futuro sigillato) resta al chiamante: dopo ogni
 * scambio o rinnovo riuscito i token nuovi vanno salvati SUBITO, prima di ogni altra
 * richiesta, perché Sony può cambiare il refresh token a ogni uso. Un solo rinnovo alla
 * volta per account (lo stesso refresh token presentato due volte può essere annullato).
 *
 * SICUREZZA: codice, token e ID account non vanno mai nei log né a schermo.
 */
#ifndef DW_PSN_AUTH_H
#define DW_PSN_AUTH_H

#include "dw/https.h"
#include "dw/psn.h"
#include "dw/psn_net.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
	DW_PSN_AUTH_OK = 0,
	DW_PSN_AUTH_CODE_BAD, /* codice rifiutato: scaduto, già usato o scritto male */
	DW_PSN_AUTH_REJECTED, /* refresh token rifiutato (400 invalid_grant): accesso da rifare */
	DW_PSN_AUTH_CLOCK,    /* ora del dispositivo sbagliata (certificati "fuori data") */
	DW_PSN_AUTH_NETWORK,  /* nessuna rete, nome non risolto, connessione o tempo scaduti */
	DW_PSN_AUTH_CERT,     /* certificato di Sony non riconosciuto (aggiornare Dreamware) */
	DW_PSN_AUTH_SERVER,   /* altra risposta di Sony (errore temporaneo, risposta non valida) */
	DW_PSN_AUTH_ERROR,    /* memoria o errore interno */
	DW_PSN_AUTH_WAIT,     /* HTTP 429: Sony chiede di aspettare prima di riprovare */
} dw_psn_auth_status;

const char *dw_psn_auth_status_str(dw_psn_auth_status s); /* breve, per il log */

/* Esito di uno scambio (refresh = false) o di un rinnovo (refresh = true) da: errore della
 * richiesta, codice HTTP, risposta JSON e campo "error" di OAuth (funzione pura). */
dw_psn_auth_status dw_psn_auth_classify(dw_err net, int http_status, bool json_ok, const char *oauth_error,
                                        bool tokens_present, bool refresh);

/* Errore da restituire dalla callback dei token (dw_psn_tokens_fn, dw/psn_push.h): CLOCK,
 * CRYPTO, NETWORK e TIMEOUT dicono il motivo; REFUSED = accesso da rifare. */
dw_err dw_psn_auth_to_err(dw_psn_auth_status s);

/* Serve un rinnovo? Sì se force, se manca l'access token, se gli restano meno di 2 minuti
 * (durata dichiarata da Sony, un'ora se non detta) o se l'emissione risulta nel futuro
 * (orologio spostato). left_s (può essere NULL): secondi di validità rimasti. */
bool dw_psn_tokens_need_refresh(const dw_psn_tokens *t, int64_t now, bool force, int64_t *left_s);

/* Scambio del codice: out riceve access e refresh token, duid, scope, durate e ore (login e
 * emissione = now); account_id resta vuoto (dw_psn_fetch_account_id, dopo il salvataggio).
 * tr (del chiamante, grande: nello heap) riceve la risposta per la diagnosi. */
dw_psn_auth_status dw_psn_login_with_code(dw_https *h, const char *code, const char *duid, int64_t now,
                                          dw_psn_tokens *out, dw_psn_token_response *tr, dw_psn_http *info);

/* Rinnovo con il refresh token di t. Riuscito: t aggiornato (access token, refresh token se
 * Sony ne manda uno nuovo, scope, durate, emissione = now, un rinnovo in più) e changed dice
 * se il refresh token è cambiato. REJECTED: t->rejected_time = now. In tutti e due i casi t
 * va salvato subito. */
typedef struct {
	dw_psn_auth_status status;
	dw_err net;           /* esito della richiesta HTTPS */
	bool json_ok;         /* risposta JSON (anche di errore OAuth) */
	bool changed;         /* il refresh token è cambiato */
	bool has_new_refresh; /* la risposta conteneva un refresh token */
} dw_psn_refresh_result;

void dw_psn_tokens_refresh(dw_https *h, dw_psn_tokens *t, dw_psn_token_response *tr, int64_t now,
                           dw_psn_refresh_result *res, dw_psn_http *info);

#ifdef __cplusplus
}
#endif

#endif /* DW_PSN_AUTH_H */
