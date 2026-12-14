/* SPDX-License-Identifier: AGPL-3.0-or-later
 * Dreamware — client HTTPS minimo su Mbed TLS: TLS 1.2 (auth.api di Sony rifiuta
 * TLS 1.3), verifica dei certificati SEMPRE attiva con le CA di un file PEM, SNI.
 * Una richiesta per connessione ("Connection: close"); in più una connessione TLS che
 * resta aperta, per il WebSocket del canale push (dw/ws.h).
 * PC e Vita. Sulla Vita i nomi si risolvono con sceNetResolver (dw_net_resolve_ipv4)
 * e il file delle CA viaggia nel VPK (app0:certs/psn-ca.pem, vita/common/tls_vita.h).
 * Prima di ogni connessione si controlla l'ora del dispositivo: TLS verifica le date
 * dei certificati, e con l'ora sbagliata l'errore è DW_ERR_CLOCK, non un generico
 * "certificato non valido".
 *
 * SICUREZZA: questo modulo non scrive mai nei log il percorso, gli header o i corpi
 * di richiesta e risposta (possono contenere token), né l'IP dei server.
 */
#ifndef DW_HTTPS_H
#define DW_HTTPS_H

#include "dw/common.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct dw_https dw_https; /* configurazione TLS condivisa: CA, generatore casuale */

/* Carica i certificati CA dal file PEM. NULL in caso di errore (il motivo è nel log). */
dw_https *dw_https_new(const char *ca_pem_path);
/* Come dw_https_new, dal testo PEM in memoria (len byte, il NUL finale non serve): le radici
 * compilate nel programma (aggiornamenti OTA, dw/scarico.h). nome: solo per il registro. */
dw_https *dw_https_new_pem(const char *pem, size_t len, const char *nome);
void dw_https_free(dw_https *h);
/* Certificati CA caricati. */
int dw_https_ca_count(const dw_https *h);

/* Solo diagnosi: fn viene chiamata durante ogni connessione (a ogni invio e ricezione,
 * per ogni certificato verificato, a handshake finito) per misurare memoria e stack.
 * Deve essere velocissima e non usare questo modulo. NULL = nessuna. */
typedef void (*dw_https_probe_fn)(void *ctx);
void dw_https_set_probe(dw_https *h, dw_https_probe_fn fn, void *ctx);

/* Annullamento: con fn impostata, le attese di ogni connessione (connessione TCP,
 * handshake, letture) si fanno a fette di 100 ms al massimo e fn si chiede a ogni fetta,
 * anche quando i byte arrivano a gocce senza lasciarne una vuota; se fn risponde true, la
 * richiesta finisce con DW_ERR_CANCELLED (dw_tls_read: come se fosse scaduta). La
 * risoluzione del nome (DNS) resta non interrompibile. fn viene chiamata dal thread che
 * sta usando la connessione: la configurazione con un annullamento impostato va usata
 * da un solo thread alla volta (il gioco fuori casa la passa di mano, psn_connect.c).
 * NULL = nessun annullamento (attese intere, come prima). */
void dw_https_set_cancel(dw_https *h, bool (*fn)(void *user), void *user);
/* Una richiesta fatta adesso con h verrebbe annullata? (prove e diagnosi) */
bool dw_https_cancel_pending(const dw_https *h);

typedef struct {
	const char *method;         /* "GET", "POST" */
	const char *host;           /* nome del server: SNI e verifica del certificato */
	uint16_t port;              /* 0 = 443 */
	const char *path;           /* può contenere segreti: mai nei log */
	const char *const *headers; /* righe "Nome: valore" aggiuntive, senza CRLF */
	int n_headers;
	const char *body;           /* NULL = nessun corpo */
	size_t body_len;
	int timeout_ms;             /* connessione, handshake e letture; 0 = 15 s. Il DNS
	                             * non è compreso: si aggiunge (Vita: fino a ~4 s, net.h) */
	const char *user_agent;     /* NULL = "Dreamware" */
} dw_https_request;

typedef struct {
	int status;              /* codice HTTP */
	char *body;              /* dentro il buffer del chiamante, terminato da NUL */
	size_t body_len;
	char tls_version[16];
	char ciphersuite[64];
	uint32_t connect_ms;     /* connessione TCP + handshake TLS */
} dw_https_response;

/* Esegue la richiesta. buf deve contenere tutta la risposta (intestazione + corpo):
 * il corpo viene decodificato se "chunked" e terminato da NUL. */
dw_err dw_https_do(dw_https *h, const dw_https_request *req, char *buf, size_t cap,
                   dw_https_response *resp);

/* Solo handshake TLS, nessuna richiesta HTTP: per controllare certificati e versione. */
#define DW_TLS_CHAIN_MAX 4
typedef struct {
	char tls_version[16];
	char ciphersuite[64];
	uint32_t dns_ms;     /* risoluzione del nome */
	uint32_t tcp_ms;     /* connessione TCP */
	uint32_t connect_ms; /* connessione TCP + handshake TLS (DNS escluso) */
	int chain_len;
	char chain[DW_TLS_CHAIN_MAX][96]; /* CN dei certificati mandati dal server */
	char server_valid_to[16];         /* scadenza del certificato del server, AAAA-MM-GG */
} dw_tls_info;

dw_err dw_https_handshake(dw_https *h, const char *host, uint16_t port, int timeout_ms,
                          dw_tls_info *info);

/* ---- connessione TLS che resta aperta (WebSocket del canale push, passo 2) ----
 * Stessa configurazione e stessa verifica dei certificati di dw_https_do. */
typedef struct dw_tls_conn dw_tls_conn;

typedef struct {
	uint32_t connect_ms; /* connessione TCP + handshake TLS */
	char tls_version[16];
	char ciphersuite[64];
} dw_tls_open_info;

/* timeout_ms: connessione TCP e handshake insieme, anche con i byte a gocce (DNS escluso). */
dw_err dw_tls_open(dw_https *h, const char *host, uint16_t port, int timeout_ms, dw_tls_conn **out,
                   dw_tls_open_info *info);
/* Manda tutto il buffer. */
dw_err dw_tls_write(dw_tls_conn *c, const void *buf, size_t len);
/* Legge fino a cap byte entro timeout_ms (0 = solo ciò che è già arrivato), che vale per tutta
 * la lettura anche se il record arriva a gocce.
 * Ritorna >0 byte letti, 0 se il server ha chiuso, DW_RECV_TIMEOUT, -1 su errore. */
int dw_tls_read(dw_tls_conn *c, void *buf, size_t cap, int timeout_ms);
/* L'ultima dw_tls_read è tornata DW_RECV_TIMEOUT perché annullata (dw_https_set_cancel). */
bool dw_tls_cancelled(const dw_tls_conn *c);
/* Da un altro thread: chi sta leggendo o scrivendo qui torna subito con un errore (dw_sock_sblocca). Poi va chiusa lo stesso. */
void dw_tls_sblocca(dw_tls_conn *c);
/* Chiude (close_notify se notify) e libera; azzera i buffer interni di Mbed TLS. */
void dw_tls_close(dw_tls_conn *c, bool notify);

/* dw_host_for_log (nomi dei server per i log, senza IP) sta in dw/common.h. */

/* ---- data e ora del dispositivo (funzioni pure, tranne dw_clock_now_unix) ---- */

/* Ora attuale del dispositivo in secondi Unix (UTC): quella che usa Mbed TLS. */
int64_t dw_clock_now_unix(void);
/* Solo prove: sposta di seconds l'ora vista dal controllo prima della connessione
 * (non quella con cui Mbed TLS verifica i certificati). 0 = ora vera.
 * ATTENZIONE: vale per TUTTE le connessioni del processo, anche quelle vere del gioco
 * fuori casa: non usarla mentre una connessione PSN è in corso (dw_psnc_active). */
void dw_clock_set_test_offset(int64_t seconds);
/* __DATE__ ("Mmm gg aaaa") -> mezzanotte UTC di quel giorno in secondi Unix; -1 se non valida. */
int64_t dw_build_date_unix(const char *date);
/* false se l'ora viene prima della data di compilazione di Dreamware (un giorno di
 * margine per i fusi orari): è sicuramente sbagliata. build_unix <= 0: nessun controllo. */
bool dw_clock_plausible(int64_t now_unix, int64_t build_unix);
/* Esito della verifica X.509 (flag MBEDTLS_X509_BADCERT_*): true se gli unici
 * problemi sono le date (scaduto, non ancora valido) = ora del dispositivo sbagliata. */
bool dw_tls_flags_only_dates(uint32_t flags);
/* Secondi Unix -> "AAAA-MM-GG hh:mm UTC". */
void dw_format_utc(int64_t t, char *out, size_t cap);

#ifdef __cplusplus
}
#endif

#endif /* DW_HTTPS_H */
