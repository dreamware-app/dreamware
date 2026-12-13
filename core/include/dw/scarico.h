/* SPDX-License-Identifier: AGPL-3.0-or-later
 * Dreamware — scaricamento HTTPS su file o in memoria per gli aggiornamenti OTA (tappa 3;
 * research_notes/Aggiornamenti OTA/proposta.md, 4.4, 4.7 e 5.6). PC e PSVITA, lo stesso codice
 * (dwcli ota-scarica, otaprova scarica, poi l'aggiornamento vero).
 *
 * Regole (le parti pure sono funzioni a sé, provate nei test):
 *  - solo https, con la verifica del certificato e del nome del server sempre attiva (dw/https.h,
 *    TLS 1.2);
 *  - l'indirizzo si scompone (schema, host, porta, percorso) e l'host si controlla dopo, mai con un
 *    confronto di testo sull'indirizzo intero: solo "github.com" esatto e i nomi che finiscono con
 *    ".githubusercontent.com" (punto iniziale compreso); niente '@' in tutto l'indirizzo, porta solo
 *    443 (o assente). Così "github.com.evil.com" e "https://github.com@evil.com" sono rifiutati e
 *    l'indirizzo della PSVITA non arriva a terzi;
 *  - al massimo 3 rimandi (301, 302, 303, 307, 308), ognuno controllato con le stesse regole;
 *  - ripresa con "Range: bytes=N-": 206 con Content-Range giusto = si aggiunge in coda, 200 = si
 *    ricomincia da capo, altro = errore;
 *  - mai un byte oltre la dimensione dichiarata (manifesto) o, se non c'è, oltre il massimo;
 *  - SHA-256 calcolato mentre si scrive, con la ripresa anche dei byte già nel file;
 *  - annullamento subito (dw_scarico_tls_annulla), anche mentre i dati arrivano senza pause o a gocce
 *    e mentre si rilegge un file da riprendere;
 *  - attese massime: ogni connessione con il suo handshake e ogni lettura (timeout_ms), anche con i
 *    byte a gocce, e tutto lo scaricamento (durata_max_ms): nessun blocco infinito. Il DNS non si
 *    interrompe (dw/https.h).
 * Il file si scrive un pezzo alla volta con stdio (fopen, fwrite): nessun file intero in memoria.
 * Radici TLS: quelle del file certs/ota-ca.pem e, se un certificato è rifiutato con quelle (o il file
 * non si legge), quelle di riserva compilate nel programma (third_party/ca-certs/ota-ca.pem al
 * momento della build, cmake/ota_radici.cmake): un ota-ca.pem sbagliato arrivato via OTA non chiude il
 * canale.
 * Registro: host (dw_host_for_log), codici HTTP, rimandi, byte; mai percorsi e query (i link firmati del
 * server dei file) né IP. Le chiamate bloccano: mai dal thread dell'interfaccia né durante una partita.
 */
#ifndef DW_SCARICO_H
#define DW_SCARICO_H

#include "dw/common.h"
#include "dw/crypto.h"
#include "dw/https.h"

#ifdef __cplusplus
extern "C" {
#endif

#define DW_URL_MAX 2048u           /* indirizzo intero, NUL compreso (i link del server dei file: ~1 KB) */
#define DW_URL_HOST_MAX 254u       /* nome del server, NUL compreso */
#define DW_SCARICO_RIMANDI_MAX 3   /* rimandi seguiti al massimo */
#define DW_SCARICO_PASSI_MAX (DW_SCARICO_RIMANDI_MAX + 1)
#define DW_SCARICO_INTESTAZIONE_MAX (32u * 1024u)  /* intestazione di una risposta (github.com: ~6 KB) */
#define DW_SCARICO_MASSIMO_DI_SERIE (64ull * 1024u * 1024u) /* senza dimensione né massimo */

/* ------------------------------------------------------------ indirizzi (puri) */

typedef struct {
	char schema[8];               /* minuscolo ("https") */
	char host[DW_URL_HOST_MAX];   /* minuscolo, solo [a-z0-9.-], etichette di 1..63 caratteri */
	uint16_t porta;               /* quella scritta o quella dello schema (https 443, http 80) */
	char percorso[DW_URL_MAX];    /* da '/' compreso, con la query, senza il frammento ('#...') */
} dw_url;

typedef enum {
	DW_URL_OK = 0,
	DW_URL_MALFORMATO = 1,     /* schema, host vuoto o con caratteri non ammessi, porta, caratteri di
	                            * controllo, spazi, '\\' o non ASCII */
	DW_URL_TROPPO_LUNGO = 2,
	DW_URL_CHIOCCIOLA = 3,     /* '@' in qualunque punto (nome utente) */
	DW_URL_NON_HTTPS = 4,
	DW_URL_PORTA = 5,          /* porta diversa da 443 */
	DW_URL_HOST = 6,           /* host fuori dall'elenco (github.com, *.githubusercontent.com) */
	DW_URL_RELATIVO = 7,       /* rimando relativo che non comincia con '/' */
	DW_URL_TROPPI_RIMANDI = 8, /* più di DW_SCARICO_RIMANDI_MAX */
} dw_url_esito;

/* Testo per il registro ("ok", "malformato", "host non ammesso", ...). */
const char *dw_url_esito_testo(dw_url_esito e);

/* Scompone url senza giudicarlo (solo la sintassi): schema "://" host [":" porta] [percorso].
 * '@' in qualunque punto è DW_URL_CHIOCCIOLA. Non accetta IPv6 fra parentesi né host con '_'. */
dw_url_esito dw_url_scomponi(const char *url, dw_url *out);

/* true solo per "github.com" e per i nomi che finiscono con ".githubusercontent.com" con almeno
 * un'etichetta davanti. host già scomposto (minuscolo); NULL = false. */
bool dw_scarico_host_ammesso(const char *host);

/* dw_url_scomponi più le regole: https, porta 443, host ammesso. */
dw_url_esito dw_scarico_url_ammesso(const char *url, dw_url *out);

/* Codici HTTP di rimando: 301, 302, 303, 307, 308. */
bool dw_scarico_e_rimando(int status);

/* Il rimando (valore di Location, len byte, senza NUL) dalla pagina da, dopo rimandi_fatti rimandi:
 * DW_URL_OK con l'indirizzo nuovo in a, oppure il motivo del rifiuto. Location assoluta: stesse regole
 * dell'indirizzo iniziale; "//host/..." = https; "/percorso" = stesso server di da; ogni altro relativo
 * è rifiutato. a può essere da. */
dw_url_esito dw_scarico_rimando(const dw_url *da, int rimandi_fatti, const char *location, size_t len, dw_url *a);

/* ------------------------------------------------------------ risposta (pura) */

typedef struct {
	int status;
	size_t lunghezza;          /* byte dell'intestazione, riga vuota compresa: il corpo comincia qui */
	int64_t content_length;    /* -1 = assente */
	const char *location;      /* dentro buf, NULL = assente */
	size_t location_len;
	const char *content_range; /* dentro buf, NULL = assente */
	size_t content_range_len;
	bool chunked;              /* Transfer-Encoding presente e diverso da "identity" */
	bool compresso;            /* Content-Encoding presente e diverso da "identity" */
} dw_scarico_risposta;

/* Intestazione di una risposta HTTP/1.x (righe CRLF o LF). DW_OK; DW_ERR_BUFFER se non è ancora
 * finita (servono altri byte); DW_ERR_PARSE se non è HTTP, se Content-Length non è un numero o è
 * ripetuto con valori diversi, se Location o Content-Range sono ripetuti. */
dw_err dw_scarico_intestazione(const char *buf, size_t len, dw_scarico_risposta *out);

/* Regola 206/200 della ripresa (proposta 4.4). da = byte già nel file (0 = nessun Range chiesto);
 * dimensione = dichiarata (0 = sconosciuta). */
typedef enum {
	DW_RANGE_DA_CAPO = 0,  /* 200: il file si riscrive da capo */
	DW_RANGE_IN_CODA = 1,  /* 206 con "bytes da-(fine)/totale" giusto: si aggiunge in coda */
	DW_RANGE_ERRORE = 2,   /* ogni altro caso (206 senza Range chiesto, Content-Range sbagliato, 416...) */
} dw_range_esito;
dw_range_esito dw_scarico_range(int status, uint64_t da, const char *content_range, size_t cr_len,
                                uint64_t dimensione);

/* ------------------------------------------------------------ scaricamento */

typedef enum {
	DW_SCARICO_FATTO = 0,
	DW_SCARICO_URL = 1,            /* indirizzo iniziale rifiutato (dettaglio in url_esito) */
	DW_SCARICO_RIMANDO = 2,        /* rimando rifiutato (dettaglio in url_esito) */
	DW_SCARICO_TROPPI_RIMANDI = 3,
	DW_SCARICO_HTTP = 4,           /* codice HTTP inatteso (passi[n_passi-1].status) */
	DW_SCARICO_RISPOSTA = 5,       /* intestazione malformata o più grande di DW_SCARICO_INTESTAZIONE_MAX */
	DW_SCARICO_NON_SUPPORTATO = 6, /* corpo chunked o compresso */
	DW_SCARICO_RANGE = 7,          /* risposta alla ripresa non valida (regola 206/200) */
	DW_SCARICO_TROPPO_GRANDE = 8,  /* più byte della dimensione dichiarata o del massimo */
	DW_SCARICO_DIMENSIONE = 9,     /* Content-Length diverso dalla dimensione dichiarata */
	DW_SCARICO_CORTO = 10,         /* connessione chiusa prima della fine (il file resta: si riprende) */
	DW_SCARICO_RETE = 11,          /* connessione, TLS, ora del dispositivo, attesa scaduta (dw_err) */
	DW_SCARICO_TEMPO = 12,         /* durata massima superata */
	DW_SCARICO_ANNULLATO = 13,     /* annullamento (dw_scarico_tls_annulla) */
	DW_SCARICO_FERMATO = 14,       /* stop_dopo raggiunto (solo prove) */
	DW_SCARICO_FILE = 15,          /* file non aperto, non letto o non scritto */
	DW_SCARICO_PARAMETRI = 16,     /* richiesta sbagliata */
	DW_SCARICO_MEMORIA = 17,       /* memoria esaurita (spazio di lavoro, ~37 KB) */
} dw_scarico_fine;

/* Testo per il registro ("fatto", "rimando rifiutato", ...). */
const char *dw_scarico_fine_testo(dw_scarico_fine f);

/* Quanti byte può portare il corpo di una risposta 200 o 206 (puro). gia = byte già nel file (0 dopo
 * un 200), content_length -1 = assente, dimensione 0 = sconosciuta (allora vale massimo).
 * DW_SCARICO_FATTO con *limite (mai scrivere oltre) e *esatto (true: il corpo deve essere proprio di
 * *limite byte; false: si legge fino alla chiusura, al massimo *limite); altrimenti
 * DW_SCARICO_TROPPO_GRANDE o DW_SCARICO_DIMENSIONE. */
dw_scarico_fine dw_scarico_dimensione(uint64_t gia, int64_t content_length, uint64_t dimensione,
                                      uint64_t massimo, uint64_t *limite, bool *esatto);

/* Le radici TLS di uno scaricamento: certs/ota-ca.pem e quelle di riserva compilate. */
typedef struct {
	dw_https *ca;       /* radici del file (NULL se il file non si legge) */
	dw_https *riserva;  /* radici compilate (NULL solo se manca la memoria) */
} dw_scarico_tls;

/* Carica le radici del file ca_path (NULL = nessun file, solo la riserva) e quelle compilate.
 * DW_OK se c'è almeno una delle due (un file che manca o è rotto è solo un avviso nel registro);
 * DW_ERR_CRYPTO se nessuna. Da chiudere con dw_scarico_tls_chiudi. */
dw_err dw_scarico_tls_apri(dw_scarico_tls *t, const char *ca_path);
void dw_scarico_tls_chiudi(dw_scarico_tls *t);
/* Annullamento per tutte e due le configurazioni (dw_https_set_cancel): fn chiamata dal thread che
 * scarica, a fette di 100 ms durante le attese (anche con i byte a gocce), dopo ogni pezzo ricevuto e a
 * ogni pezzo della rilettura di un file da riprendere; true = smetti subito. NULL = nessuno. */
void dw_scarico_tls_annulla(dw_scarico_tls *t, bool (*fn)(void *user), void *user);
/* Radici di riserva compilate (quante: test e registro). */
int dw_scarico_radici_riserva_n(void);

/* Solo prove: trasporto finto al posto di TLS (core/tests/test_scarico.c). Ogni funzione come la
 * corrispondente di dw/https.h; leggi come dw_tls_read (>0 byte, 0 chiusa, DW_RECV_TIMEOUT, -1). */
typedef struct dw_scarico_trasporto {
	void *ctx;
	dw_err (*apri)(void *ctx, const char *host, uint16_t porta, int timeout_ms, void **conn,
	               bool *con_riserva);
	dw_err (*scrivi)(void *conn, const void *buf, size_t len);
	int (*leggi)(void *conn, void *buf, size_t cap, int timeout_ms);
	void (*chiudi)(void *conn, bool notify);
	bool (*annullato)(void *ctx);
} dw_scarico_trasporto;

typedef struct {
	const char *url;            /* indirizzo iniziale (https://github.com/...) */
	/* destinazione: un file (stdio) oppure la memoria, non tutte e due */
	const char *file;
	bool riprendi;              /* file: se c'è già, si chiede il resto con Range (regola 206/200); un
	                             * file più lungo della dimensione si riscrive da capo; lungo proprio
	                             * la dimensione: nessuna richiesta, solo lo SHA-256 */
	uint8_t *mem;               /* in memoria (manifesto e firma): niente ripresa */
	size_t mem_cap;
	uint64_t dimensione;        /* dichiarata (manifesto): il file deve avere proprio tanti byte, mai uno
	                             * in più; 0 = sconosciuta (un 206 dichiara la sua: la fine del suo
	                             * Content-Range, mai oltre il massimo) */
	uint64_t massimo;           /* con la dimensione sconosciuta: mai oltre (0 = DW_SCARICO_MASSIMO_DI_SERIE;
	                             * in memoria al massimo mem_cap) */
	uint64_t stop_dopo;         /* solo prove: si ferma apposta dopo tanti byte ricevuti in questo giro
	                             * (DW_SCARICO_FERMATO, il file resta per la ripresa); 0 = mai */
	int timeout_ms;             /* ogni connessione+handshake e ogni lettura; 0 = 15 s */
	uint32_t durata_max_ms;     /* tutto lo scaricamento; 0 = 60 s più 1 s ogni 16 KiB della dimensione
	                             * (o del massimo), al massimo un'ora */
	const char *user_agent;     /* NULL = "Dreamware" (nient'altro: niente cookie né ID) */
	const dw_scarico_trasporto *trasporto; /* solo prove: NULL = TLS vero */
} dw_scarico_req;

typedef struct {
	char host[64];      /* dw_host_for_log */
	int status;         /* codice HTTP, 0 = nessuna risposta */
	uint32_t ms;        /* connessione, richiesta e intestazione della risposta */
	bool con_riserva;   /* certificato verificato con le radici di riserva */
} dw_scarico_passo;

typedef struct {
	dw_scarico_fine fine;
	dw_url_esito url_esito;      /* con DW_SCARICO_URL, DW_SCARICO_RIMANDO, DW_SCARICO_TROPPI_RIMANDI */
	int n_passi;                 /* richieste fatte: 1 + rimandi seguiti (0 = nessuna) */
	dw_scarico_passo passi[DW_SCARICO_PASSI_MAX];
	uint64_t da;                 /* byte già nel file all'inizio e tenuti (ripresa) */
	uint64_t ricevuti;           /* byte del corpo scritti in questo giro */
	uint64_t dimensione;         /* byte del file (o in memoria) alla fine, anche se non finito */
	bool ripreso;                /* 206: aggiunto in coda */
	bool ricominciato;           /* file riscritto da capo (200 a una ripresa, file troppo lungo) */
	bool completo;               /* con DW_OK: dimensione dichiarata raggiunta (o fine del corpo) */
	uint8_t sha256[DW_SHA256_SIZE]; /* di tutto il file o della memoria (valido con DW_OK) */
	uint32_t ms_totale;
	uint32_t ms_dati;            /* dal primo byte del corpo alla fine: la velocità è ricevuti/ms_dati */
} dw_scarico_esito;

/* Scarica req->url seguendo le regole qui sopra. t: radici (può essere NULL solo con un trasporto di
 * prova). Esiti:
 *   DW_OK                 fatto (esito->completo, sha256, dimensione);
 *   DW_ERR_INVALID        richiesta sbagliata (DW_SCARICO_PARAMETRI);
 *   DW_ERR_REFUSED        indirizzo, rimando, codice HTTP, regola 206/200 o Content-Length rifiutati;
 *   DW_ERR_BUFFER         più byte della dimensione o del massimo (mai scritti), o memoria esaurita;
 *   DW_ERR_PARSE          intestazione della risposta malformata o troppo grande;
 *   DW_ERR_UNSUPPORTED    corpo chunked o compresso;
 *   DW_ERR_NETWORK, DW_ERR_TIMEOUT, DW_ERR_CLOCK, DW_ERR_CRYPTO  rete e TLS (DW_ERR_NETWORK anche
 *                         per la connessione chiusa prima della fine; DW_ERR_TIMEOUT anche per la
 *                         durata massima);
 *   DW_ERR_CANCELLED      annullato, o fermato da stop_dopo (esito->fine dice quale);
 *   DW_ERR_UNKNOWN        file non aperto, letto o scritto.
 * Con un file, ciò che è arrivato resta scritto (si riprende con riprendi=true); il chiamante
 * controlla dimensione e SHA-256 prima di usarlo. */
dw_err dw_https_scarica(dw_scarico_tls *t, const dw_scarico_req *req, dw_scarico_esito *out);

#ifdef __cplusplus
}
#endif

#endif /* DW_SCARICO_H */
