/* SPDX-License-Identifier: AGPL-3.0-or-later
 * Dreamware — client WebSocket (RFC 6455) scritto da zero, per il canale push PSN
 * del gioco fuori casa (passo 2).
 *
 * Due parti:
 *  - funzioni pure (chiave e controllo di Sec-WebSocket-Accept, richiesta di upgrade,
 *    frame, ricomposizione dei messaggi): tutte le piattaforme, con test unitari;
 *  - connessione sopra TLS (dw_ws_connect...): PC e Vita, come dw/https.h.
 *    TODO(passo 2 sulla Vita): provarla lì con il canale push vero.
 *
 * Solo lato client, senza estensioni (niente compressione): i frame in uscita sono
 * sempre mascherati, quelli del server non devono esserlo.
 *
 * SICUREZZA: il modulo non scrive mai nei log gli header della richiesta (contengono
 * il token) né il contenuto dei messaggi.
 */
#ifndef DW_WS_H
#define DW_WS_H

#include "dw/common.h"
#include "dw/http.h"

#ifdef __cplusplus
extern "C" {
#endif

#define DW_WS_KEY_LEN 24     /* base64 di 16 byte casuali */
#define DW_WS_ACCEPT_LEN 28  /* base64 dei 20 byte di SHA-1 */
#define DW_WS_HEADER_MAX 14  /* intestazione più lunga di un frame (con maschera) */
#define DW_WS_CONTROL_MAX 125

enum {
	DW_WS_OP_CONT = 0x0,
	DW_WS_OP_TEXT = 0x1,
	DW_WS_OP_BINARY = 0x2,
	DW_WS_OP_CLOSE = 0x8,
	DW_WS_OP_PING = 0x9,
	DW_WS_OP_PONG = 0xA,
};

/* Codici di chiusura usati (RFC 6455, 7.4.1) */
#define DW_WS_CLOSE_NORMAL 1000
#define DW_WS_CLOSE_PROTOCOL 1002
#define DW_WS_CLOSE_NO_CODE 1005   /* solo in ricezione: chiusura senza codice */
#define DW_WS_CLOSE_TOO_BIG 1009

/* ------------------------------------------------------------ handshake */

/* Sec-WebSocket-Key: base64 di 16 byte casuali. */
dw_err dw_ws_make_key(char out[DW_WS_KEY_LEN + 1]);
/* Sec-WebSocket-Accept atteso: base64(SHA-1(chiave + GUID dell'RFC)). */
dw_err dw_ws_accept_for_key(const char *key, char out[DW_WS_ACCEPT_LEN + 1]);

/* Richiesta GET di upgrade. port 443 non compare in Host. protocol può essere NULL.
 * headers: righe "Nome: valore" aggiuntive, senza CRLF (possono contenere segreti:
 * azzerare out dopo l'invio). Ritorna la lunghezza oppure -1 se non sta. */
int dw_ws_build_request(const char *host, uint16_t port, const char *path, const char *key,
                        const char *protocol, const char *const *headers, int n_headers,
                        char *out, size_t cap);

typedef struct {
	int status;          /* codice HTTP della risposta: 101 = upgrade accettato */
	bool upgrade_ok;     /* "Upgrade: websocket" e "Connection: Upgrade" */
	bool accept_ok;      /* Sec-WebSocket-Accept uguale a quello atteso */
	bool protocol_ok;    /* sottoprotocollo uguale a quello chiesto (o nessuno chiesto) */
	bool extensions;     /* il server ha scelto estensioni: non supportate */
	char protocol[32];   /* Sec-WebSocket-Protocol del server, vuoto se assente */
} dw_ws_handshake;

/* Controlla la risposta all'upgrade (intestazione già letta con dw_http_parse_response).
 * DW_OK solo se tutto è giusto; DW_ERR_REFUSED se lo stato non è 101; DW_ERR_PARSE se
 * è 101 ma un controllo dell'RFC fallisce. out è sempre compilato. */
dw_err dw_ws_check_response(const dw_http_response *resp, const char *key, const char *protocol,
                            dw_ws_handshake *out);

/* ------------------------------------------------------------ frame */

/* Frame del client, mascherato con mask. Ritorna la lunghezza oppure -1 se non sta,
 * se l'opcode non è valido o se un frame di controllo è troppo lungo o frammentato. */
int dw_ws_build_frame(uint8_t opcode, bool fin, const uint8_t mask[4], const void *payload,
                      size_t len, uint8_t *out, size_t cap);

typedef struct {
	bool fin;
	uint8_t opcode;
	bool masked;
	uint8_t mask[4];
	uint64_t payload_len;
	size_t header_len;
} dw_ws_frame;

/* Intestazione di un frame. DW_OK: intestazione completa (il frame intero è lungo
 * header_len + payload_len, forse non ancora tutto in buf); DW_ERR_BUFFER: servono
 * altri byte; DW_ERR_PARSE: frame non valido (bit RSV, opcode sconosciuto, controllo
 * frammentato o più lungo di 125 byte, lunghezza a 64 bit col bit alto, frame del
 * server mascherato quando from_server). */
dw_err dw_ws_parse_frame(const uint8_t *buf, size_t len, bool from_server, dw_ws_frame *out);

/* XOR con la maschera (maschera e smaschera: è la stessa operazione). */
void dw_ws_mask(uint8_t *data, size_t len, const uint8_t mask[4]);

/* ------------------------------------------------------------ ricezione */

typedef enum {
	DW_WS_EV_NONE = 0, /* nessun evento completo: servono altri byte */
	DW_WS_EV_TEXT,
	DW_WS_EV_BINARY,
	DW_WS_EV_PING,
	DW_WS_EV_PONG,
	DW_WS_EV_CLOSE,
} dw_ws_event_type;

typedef struct {
	dw_ws_event_type type;
	const uint8_t *data; /* contenuto, valido fino alla chiamata successiva */
	size_t len;
	uint16_t close_code; /* solo DW_WS_EV_CLOSE: DW_WS_CLOSE_NO_CODE se assente */
} dw_ws_event;

/* Ricomposizione dei messaggi del server: i byte ricevuti si scrivono in
 * dw_ws_rx_space/dw_ws_rx_commit, gli eventi si leggono con dw_ws_rx_next. I buffer
 * sono del chiamante: in (frame grezzi) deve contenere un frame intero, msg il
 * messaggio più lungo accettato. */
typedef struct {
	uint8_t *in;
	size_t in_cap, in_len;
	uint8_t *msg;
	size_t msg_cap, msg_len;
	uint8_t msg_op;   /* opcode del messaggio frammentato in corso */
	bool in_msg;
	uint8_t ctrl[DW_WS_CONTROL_MAX];
} dw_ws_rx;

void dw_ws_rx_init(dw_ws_rx *rx, uint8_t *in, size_t in_cap, uint8_t *msg, size_t msg_cap);
uint8_t *dw_ws_rx_space(dw_ws_rx *rx, size_t *avail);
void dw_ws_rx_commit(dw_ws_rx *rx, size_t n);
/* DW_OK con ev->type != NONE: un evento; DW_OK con NONE: servono altri byte;
 * DW_ERR_PARSE: violazione del protocollo (chiudere con 1002); DW_ERR_BUFFER:
 * messaggio o frame troppo grande (chiudere con 1009). */
dw_err dw_ws_rx_next(dw_ws_rx *rx, dw_ws_event *ev);

/* ------------------------------------------------------------ connessione (sopra TLS) */

struct dw_https;
typedef struct dw_ws dw_ws;

typedef struct {
	dw_ws_handshake hs;
	uint32_t connect_ms;  /* connessione TCP + handshake TLS */
	uint32_t upgrade_ms;  /* dalla richiesta di upgrade alla risposta */
	char tls_version[16];
	char ciphersuite[64];
} dw_ws_connect_info;

/* Apre wss://host:port/path. DW_OK = upgrade 101 verificato e *out aperto.
 * Se il server risponde con un altro codice: DW_ERR_REFUSED, info->hs.status
 * compilato e, se resp non è NULL, la copia dell'intestazione della risposta
 * (per gli header di attesa del server). max_message = messaggio più lungo accettato. */
dw_err dw_ws_connect(struct dw_https *h, const char *host, uint16_t port, const char *path,
                     const char *protocol, const char *const *headers, int n_headers,
                     int timeout_ms, size_t max_message, dw_ws **out, dw_ws_connect_info *info,
                     dw_http_response *resp);

/* Prossimo evento entro timeout_ms (0 = solo ciò che è già arrivato). DW_OK con
 * ev->type NONE se non arriva niente. Ai PING del server risponde da solo con PONG
 * (l'evento viene comunque riportato); a CLOSE risponde da solo con CLOSE.
 * DW_ERR_NETWORK se la connessione cade, DW_ERR_PARSE/DW_ERR_BUFFER se il server
 * viola il protocollo (la connessione viene chiusa con 1002/1009). */
dw_err dw_ws_next(dw_ws *ws, int timeout_ms, dw_ws_event *ev);
/* Manda un frame (TEXT, BINARY, PING, PONG) mascherato. */
dw_err dw_ws_send(dw_ws *ws, uint8_t opcode, const void *data, size_t len);
/* Manda CLOSE (se non già mandato) e aspetta il CLOSE del server fino a timeout_ms.
 * peer_code (può essere NULL): codice del server, 0 se non è arrivato. */
dw_err dw_ws_close(dw_ws *ws, uint16_t code, int timeout_ms, uint16_t *peer_code);
bool dw_ws_closed(const dw_ws *ws);
void dw_ws_free(dw_ws *ws);
/* Da un altro thread: chi è fermo in una lettura di questo canale torna con un errore (dw_tls_sblocca). */
void dw_ws_sblocca(dw_ws *ws);

#ifdef __cplusplus
}
#endif

#endif /* DW_WS_H */
