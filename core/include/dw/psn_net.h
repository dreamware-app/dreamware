/* SPDX-License-Identifier: AGPL-3.0-or-later
 * Dreamware — gioco fuori casa: chiamate HTTPS ai server PSN (passi 0-3): rinnovo del
 * token, elenco delle console, server push e WebSocket, sessione Remote Play, comando
 * di avvio, uscita dalla sessione.
 * PC e Vita, come dw/https.h (sulla Vita compilato e con TLS provato verso i tre
 * server; le chiamate vere con l'account vanno provate lì nelle tappe successive).
 *
 * SICUREZZA: nessuna funzione scrive nei log token, identificativi o corpi delle
 * risposte; i buffer con i segreti vengono azzerati. dw_psn_http riporta solo stato,
 * tempi, lunghezza e nomi dei campi.
 */
#ifndef DW_PSN_NET_H
#define DW_PSN_NET_H

#include "dw/https.h"
#include "dw/psn.h"
#include "dw/psn_rp.h"
#include "dw/ws.h"

#ifdef __cplusplus
extern "C" {
#endif

#define DW_PSN_RESP_CAP (64 * 1024)
#define DW_PSN_HTTP_TIMEOUT_MS 10000   /* come chiaki-ng per le chiamate PSN */
#define DW_PSN_WS_MAX_MESSAGE (64 * 1024)

typedef struct {
	int status;         /* codice HTTP, 0 se la richiesta non è riuscita */
	uint32_t ms;        /* durata totale della richiesta */
	uint32_t connect_ms;
	size_t body_len;
	char tls_version[16];
	char fields[256];   /* nomi dei campi JSON della risposta (resi sicuri), mai i valori */
	char error_code[24];      /* error.code delle risposte di errore di Sony, vuoto se assente */
	char error_message[112];  /* error.message solo se ASCII e senza sequenze da identificativo */
} dw_psn_http;

/* Richiesta al server di autenticazione con l'autenticazione del client (Basic):
 * scambio del codice, rinnovo, dati del token. buf (cap byte) riceve la risposta. */
dw_err dw_psn_auth_request(dw_https *h, const char *method, const char *path, const char *body,
                           int timeout_ms, char *buf, size_t cap, dw_https_response *resp);

/* Rinnovo con il refresh token: tr riceve la risposta (anche di errore OAuth).
 * DW_OK se la risposta è arrivata (vedi info->status e tr); *json_ok dice se era JSON. */
dw_err dw_psn_refresh(dw_https *h, const char *refresh_token, dw_psn_token_response *tr,
                      bool *json_ok, dw_psn_http *info);

/* Scambio del codice dell'accesso (quello scritto dall'utente) con i token: come
 * dw_psn_refresh. Il codice vale pochi minuti e una volta sola. */
dw_err dw_psn_exchange_code(dw_https *h, const char *code, dw_psn_token_response *tr, bool *json_ok,
                            dw_psn_http *info);

/* ID account (base64 di 8 byte, 12 caratteri) da GET /2.0/oauth/token/<access token>.
 * DW_ERR_REFUSED con un codice HTTP diverso da 200 (in info->status), DW_ERR_PARSE se la
 * risposta non ha user_id. Il valore non va mai nei log. */
dw_err dw_psn_fetch_account_id(dw_https *h, const char *access_token, char *out, size_t cap,
                               dw_psn_http *info);

/* Passo 1: console della piattaforma indicata. DW_OK con status 200; DW_ERR_REFUSED
 * con un altro codice HTTP (in info->status); DW_ERR_PARSE se la risposta non va. */
dw_err dw_psn_list_consoles(dw_https *h, const char *access_token, dw_psn_platform platform,
                            dw_psn_console *out, int max, int *n, int *total, dw_psn_http *info);

/* Passo 2: nome e porta del nodo push (già controllati: dominio di Sony). */
dw_err dw_psn_push_server(dw_https *h, const char *access_token, char *host, size_t cap,
                          uint16_t *port, dw_psn_http *info);

/* Passo 2: WebSocket verso il nodo push con gli header dell'app Remote Play.
 * DW_ERR_REFUSED se Sony rifiuta l'upgrade (ci->hs.status) e, se li manda, i secondi
 * di attesa prima di riprovare (-1 se assenti). */
dw_err dw_psn_push_connect(dw_https *h, const char *access_token, const char *host, uint16_t port,
                           int timeout_ms, dw_ws **ws, dw_ws_connect_info *ci, int *retry_min,
                           int *retry_max);

/* Passo 3: crea la sessione Remote Play legata al canale push (push_context_id). */
dw_err dw_psn_session_create(dw_https *h, const char *access_token, const char *push_context_id,
                             dw_psn_session *out, dw_psn_http *info);
/* Passo 3: comando "remotePlay" alla console (la accende se è a riposo). */
dw_err dw_psn_start_remote_play(dw_https *h, const char *access_token, const char *console_duid,
                                uint64_t account_id, const char *session_id,
                                const uint8_t data1[16], const uint8_t data2[16], dw_psn_http *info);
/* Passi 4-6: messaggio di sessione alla console (busta da dw_psn_msg_envelope):
 * POST .../remotePlaySessions/<id>/sessionMessage. Basta un codice 2xx. */
dw_err dw_psn_session_message(dw_https *h, const char *access_token, const char *session_id,
                              const char *envelope, dw_psn_http *info);
/* Passo 3: esce dalla sessione (DELETE .../members/me). */
dw_err dw_psn_session_leave(dw_https *h, const char *access_token, const char *session_id,
                            dw_psn_http *info);
/* Come sopra con un tempo massimo scelto (la chiusura sulla Vita non deve bloccare a lungo). */
dw_err dw_psn_session_leave_t(dw_https *h, const char *access_token, const char *session_id, int timeout_ms,
                              dw_psn_http *info);

#ifdef __cplusplus
}
#endif

#endif /* DW_PSN_NET_H */
