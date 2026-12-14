/* SPDX-License-Identifier: AGPL-3.0-or-later
 * Dreamware — gioco fuori casa, passi 1-3 riusabili: righe di diagnosi, accesso
 * all'account PSN (token, con un rinnovo dopo un HTTP 401), elenco delle console e
 * canale push osservato (WebSocket con PING/PONG, notifiche della sessione, coda dei
 * messaggi della console per il holepunch). PC e Vita: li usano dwcli (psn-ws, psn-wake,
 * psn-connect) e la sequenza completa dw/psn_connect.h.
 *
 * Righe di diagnosi: testi in italiano per lo sviluppo (non per l'interfaccia), sempre
 * senza token, identificativi completi, customData1 o IP pubblici: della console solo
 * gli ultimi 4 caratteri, dei messaggi solo tipo, lunghezza e nomi dei campi. dwcli le
 * stampa; senza callback vanno nel log (sulla Vita: il registro letto da 'dwcli vita').
 *
 * Thread: un dw_psn_account e un dw_psn_watch appartengono a un thread alla volta.
 */
#ifndef DW_PSN_PUSH_H
#define DW_PSN_PUSH_H

#include "dw/https.h"
#include "dw/log.h"
#include "dw/psn.h"
#include "dw/psn_net.h"
#include "dw/psn_punch.h"
#include "dw/psn_rp.h"
#include "dw/ws.h"

#ifdef __cplusplus
extern "C" {
#endif

/* ------------------------------------------------------------ righe di diagnosi */

/* Una riga completa (senza a capo; "" = riga vuota). error = da mostrare come errore. */
typedef void (*dw_psn_out_fn)(void *user, bool error, const char *line);

typedef struct {
	dw_psn_out_fn fn; /* NULL = nel log (DW_LOGI, DW_LOGE per gli errori; righe vuote saltate) */
	void *user;
	char line[640];   /* riga in costruzione: i pezzi si uniscono fino all'a capo */
	size_t len;
	bool err;
} dw_psn_out;

void dw_psn_out_init(dw_psn_out *o, dw_psn_out_fn fn, void *user);
/* Testo come printf: può contenere più righe o un pezzo di riga (al massimo 1023
 * caratteri per chiamata; una riga più lunga di 639 caratteri si spezza). */
void dw_psn_say(dw_psn_out *o, const char *fmt, ...) DW_PRINTF(2, 3);
void dw_psn_say_err(dw_psn_out *o, const char *fmt, ...) DW_PRINTF(2, 3);
/* Manda la riga in costruzione, se c'è. */
void dw_psn_out_flush(dw_psn_out *o);

/* millisecondi -> "12,3" (secondi con una cifra decimale) */
void dw_psn_fmt_s(uint64_t ms, char *out, size_t cap);
const char *dw_psn_yes_no(bool b); /* "sì" / "no" */

/* Esito di una chiamata HTTPS: "<what>: HTTP 200 in 123 ms (TLSv1.2)" e, se va male,
 * campi ed errore di Sony. */
void dw_psn_print_http(dw_psn_out *o, const char *what, dw_err e, const dw_psn_http *info);
/* Una console dell'elenco (idx da 1): nome, stato, Remote Play, ultimi 4 caratteri. */
void dw_psn_print_console(dw_psn_out *o, int idx, const dw_psn_console *k);
/* "  <what>: a +12,3 s (4,5 s dopo il comando)" oppure "non arrivato"; since < 0: senza
 * la parte "dopo il comando". */
void dw_psn_print_arrival(dw_psn_out *o, const char *what, int64_t at, int64_t since);

/* ------------------------------------------------------------ account */

/* Token pronti: legge (o rinnova) i token dell'utente in t. force = il server ha
 * risposto 401: rinnovo forzato. DW_OK = t pronto; DW_ERR_CLOCK, DW_ERR_NETWORK,
 * DW_ERR_TIMEOUT dicono il motivo se lo si conosce; altro = accesso da rifare.
 * dwcli: psn-token.dat (pc/psn_cli.c); Vita: ux0:data/dreamware/psn-token.dat
 * (vita/common/psn_vita.c, sigillato nella versione per tutti). Può essere chiamata anche dal
 * thread di servizio dello stream (dw/psn_connect.h); la sequenza la chiama senza
 * annullamento (un rinnovo interrotto a metà può far perdere il refresh token). Ogni volta t va riempita da capo: il
 * refresh token di prima è già stato azzerato (dw_psn_account_open, dw_psn_account_retry_401). */
typedef dw_err (*dw_psn_tokens_fn)(void *user, dw_psn_tokens *t, bool force);

typedef struct {
	dw_https *h;              /* del chiamante, condivisa */
	dw_psn_tokens *t;         /* nello heap, azzerato alla chiusura */
	dw_psn_tokens_fn tokens;
	void *tokens_user;
	bool forced;              /* rinnovo forzato già fatto dopo un 401 */
	int last_status;          /* codice HTTP dell'ultima risposta controllata (0 = nessuna) */
	dw_psn_out *out;
} dw_psn_account;

dw_err dw_psn_account_open(dw_psn_account *a, dw_https *h, dw_psn_tokens_fn tokens, void *user, dw_psn_out *out);
void dw_psn_account_close(dw_psn_account *a);
/* HTTP 401: un solo rinnovo forzato per account aperto, poi la richiesta si ripete una
 * volta (uso: do { e = chiamata(...); } while (dw_psn_account_retry_401(a, e, status))). */
bool dw_psn_account_retry_401(dw_psn_account *a, dw_err e, int status);

/* Elenco di una piattaforma (con il rinnovo dopo un 401); show = righe di diagnosi. */
dw_err dw_psn_fetch_consoles(dw_psn_account *a, dw_psn_platform p, dw_psn_console *out, int max, int *n,
                             int *total, bool show);

/* ------------------------------------------------------------ canale push */

#define DW_PSN_PING_EVERY_MS 10000 /* come VitaRPS5 (chiaki-ng: 5 s) */
#define DW_PSN_PONG_WAIT_MS 5000
#define DW_PSN_WS_TIMEOUT_MS 15000
#define DW_PSN_WATCH_SLICE_MS 100  /* attese a fette brevi: l'annullamento vale subito */
#define DW_PSN_WATCH_QUEUE 8       /* messaggi di sessione della console in coda */

typedef struct dw_psn_watch {
	dw_ws *ws;
	uint64_t t0;              /* origine dei tempi "+12,3 s" */
	dw_psn_out *out;
	bool (*stop)(void *user); /* true = smetti di aspettare (annullamento); NULL = mai */
	void *stop_user;
	const char *console_duid; /* PS5 scelta: solo confronti (NULL = nessuna) */
	const char *session_id;   /* nostra sessione: solo confronti (NULL = nessuna) */
	int n_msgs, n_text, n_binary;
	int by_kind[DW_PSN_PUSH_SESSION_DELETED + 1];
	int pings_sent, pongs, missing_pongs, server_pings;
	uint32_t ping_seq;
	bool ping_pending;
	uint64_t ping_sent_at, next_ping_at, rtt_sum, rtt_max;
	bool lost, closed_by_server;
	uint16_t close_code;
	/* momenti di arrivo (ms da t0), -1 = non arrivato */
	int64_t at_session_created, at_member_self, at_member_console, at_custom_data1;
	int64_t at_session_message, at_member_deleted, at_session_deleted;
	bool custom_data1_16;
	/* messaggi di sessione della console in coda (sq NULL = non si accodano; il
	 * chiamante fornisce DW_PSN_WATCH_QUEUE elementi) e customData1 tenuto in memoria
	 * (segreto: mai stampato) */
	dw_psn_sess_msg *sq;
	int sq_head, sq_count, sq_dropped, sq_bad;
	bool keep_cd1, cd1_set;
	char cd1[64];
} dw_psn_watch;

void dw_psn_watch_init(dw_psn_watch *w, dw_ws *ws, uint64_t t0, dw_psn_out *out, bool (*stop)(void *user),
                       void *stop_user);
/* Canale ancora aperto (né perso né chiuso dal server). */
bool dw_psn_watch_alive(const dw_psn_watch *w);
/* Aperto e senza richiesta di smettere (stop). */
bool dw_psn_watch_usable(const dw_psn_watch *w);

typedef bool (*dw_psn_watch_done_fn)(const dw_psn_watch *w);
/* Elabora il canale fino a done(w), alla scadenza, a stop o alla chiusura. Manda un PING
 * ogni DW_PSN_PING_EVERY_MS e controlla che il PONG arrivi entro DW_PSN_PONG_WAIT_MS. */
void dw_psn_watch_until(dw_psn_watch *w, uint64_t deadline, dw_psn_watch_done_fn done);
/* Come sopra ignorando stop (attese brevi della chiusura, anche dopo un annullamento). */
void dw_psn_watch_until_nostop(dw_psn_watch *w, uint64_t deadline, dw_psn_watch_done_fn done);
/* Serve il canale per un attimo (PING, messaggi già arrivati), senza attese. */
void dw_psn_watch_service(dw_psn_watch *w);
/* Toglie il primo messaggio dalla coda in *out (e lo azzera nella coda). false = vuota. */
bool dw_psn_watch_pop(dw_psn_watch *w, dw_psn_sess_msg *out);

/* condizioni d'uscita pronte */
bool dw_psn_watch_session_ready(const dw_psn_watch *w); /* sessione creata e noi dentro */
bool dw_psn_watch_console_joined(const dw_psn_watch *w);
bool dw_psn_watch_custom_data1(const dw_psn_watch *w);
bool dw_psn_watch_left(const dw_psn_watch *w);          /* uscita confermata */
bool dw_psn_watch_queue_ready(const dw_psn_watch *w);   /* coda non vuota o sessione chiusa */

/* Chiude il canale (CLOSE 1000, attesa della risposta fino a 3 s) e ne riassume la vita
 * ("Riepilogo del canale push"). opened_at = apertura del canale (dw_time_ms). */
void dw_psn_watch_close(dw_psn_watch *w, uint64_t opened_at);
/* Come sopra con l'attesa della risposta scelta (0 = manda CLOSE e non aspetta). */
void dw_psn_watch_close_wait(dw_psn_watch *w, uint64_t opened_at, int wait_ms);

/* Nodo push e WebSocket aperto (rinnovo forzato una volta se il server dice 401). Metà
 * dei nodi push manda solo il certificato finale (note, par. 4.3): se la verifica
 * fallisce si chiede un altro nodo, fino a 3 volte. Il token non parte finché TLS non è
 * verificato. fake_token non NULL = upgrade con quel token (prova del rifiuto).
 * retry_min/retry_max (possono essere NULL): secondi di attesa chiesti da Sony, -1 se
 * assenti. ci va azzerato dal chiamante (letto anche se si esce prima del WebSocket). */
dw_err dw_psn_open_push(dw_psn_account *a, const char *fake_token, dw_ws **ws, dw_ws_connect_info *ci,
                        int *retry_min, int *retry_max);

#ifdef __cplusplus
}
#endif

#endif /* DW_PSN_PUSH_H */
