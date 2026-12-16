/* SPDX-License-Identifier: AGPL-3.0-or-later
 * Dreamware — RUDP: il piccolo protocollo affidabile sopra UDP che la PS5 usa sul
 * canale CTRL aperto con il holepunch del gioco fuori casa (passo 5). Al posto della
 * connessione TCP 9295 di casa passano, in ordine: la registrazione PSN, sess/init,
 * sess/ctrl e poi i frame del canale ctrl (cifrati come a casa).
 *
 * Formato (fatti dalle note research_notes/Gioco fuori casa/segnalazione_psn.md,
 * par. 10, ricavati da chiaki-ng; codice scritto da zero):
 *   u16 BE  0xC000 | lunghezza (intestazione di 8 byte + dati, senza i messaggi accodati)
 *   u32 BE  costante 0x244F244F
 *   u16 BE  tipo (il byte alto è il "sottotipo" che si confronta in ricezione)
 *   dati; poi, eventualmente, un altro messaggio accodato con la stessa forma.
 * I primi 2 byte dei dati sono il contatore di chi manda; il "contatore remoto" da
 * confermare è quello letto più 1.
 *
 * Una richiesta HTTP: INIT -> INIT_RESPONSE, COOKIE (con i dati della risposta dal
 * byte 8) -> COOKIE_RESPONSE, SESSION_MESSAGE con la richiesta -> risposta intera in un
 * messaggio dati, poi ACK -> FINISH (per sess/ctrl solo l'ACK: il canale resta aperto).
 *
 * Il socket è UDP non connesso: si manda con sendto all'indirizzo scelto dal holepunch
 * e si scarta ciò che arriva da altri indirizzi o che non è RUDP.
 */
#ifndef DW_RUDP_H
#define DW_RUDP_H

#include "dw/common.h"
#include "dw/net.h"

#ifdef __cplusplus
extern "C" {
#endif

#define DW_RUDP_HEADER_SIZE 8
#define DW_RUDP_MAGIC 0x244F244Fu
#define DW_RUDP_MAX_PACKET 1500
#define DW_RUDP_MSGS_MAX 4      /* messaggi letti da un datagramma (principale + accodati) */

/* Tipi (u16) */
enum {
	DW_RUDP_INIT_REQUEST = 0x8030,
	DW_RUDP_INIT_RESPONSE = 0xD000,
	DW_RUDP_COOKIE_REQUEST = 0x9030,
	DW_RUDP_COOKIE_RESPONSE = 0xA030,
	DW_RUDP_SESSION_MESSAGE = 0x2030,
	DW_RUDP_SWITCH_ACK = 0x242E,  /* conferma di "passa allo stream" (passo 6) */
	DW_RUDP_ACK = 0x2430,
	DW_RUDP_DATA = 0x0230,        /* dati: risposta HTTP o frame ctrl */
	DW_RUDP_FINISH = 0xC000,
};

/* Sottotipi (byte alto del tipo) confrontati in ricezione */
#define DW_RUDP_SUB_INIT_RESPONSE 0xD0
#define DW_RUDP_SUB_COOKIE_RESPONSE 0xA0
#define DW_RUDP_SUB_ACK 0x24
#define DW_RUDP_SUB_FINISH 0xC0

/* Ritrasmissione dei frame ctrl e attese (valori di chiaki-ng, note par. 10.1) */
#define DW_RUDP_QUEUE 16
#define DW_RUDP_QUEUE_PACKET 560
#define DW_RUDP_RESEND_MS 400
#define DW_RUDP_RESEND_MAX 25
#define DW_RUDP_TRY_MS 1000
#define DW_RUDP_TRIES 3

/* ------------------------------------------------------------ funzioni pure */

typedef struct {
	uint16_t type;
	uint8_t subtype;      /* byte alto del tipo */
	const uint8_t *data;  /* dati dopo l'intestazione, dentro il datagramma */
	size_t data_len;
	bool has_counter;     /* data_len >= 2 */
	uint16_t counter;     /* contatore di chi manda (primi 2 byte dei dati) */
} dw_rudp_msg;

/* Divide un datagramma nei suoi messaggi (principale + accodati). Ritorna quanti ne ha
 * letti (al massimo max); 0 se non è RUDP (troppo corto o senza la costante). */
int dw_rudp_parse(const uint8_t *buf, size_t len, dw_rudp_msg *out, int max);

/* Costruttori: ritornano i byte scritti, 0 se cap non basta. */
size_t dw_rudp_build_init(uint16_t counter, uint32_t header, uint8_t *out, size_t cap);
size_t dw_rudp_build_cookie(uint16_t counter, uint32_t header, const uint8_t *cookie,
                            size_t cookie_len, uint8_t *out, size_t cap);
/* SESSION_MESSAGE (contatore + contatore remoto) con accodato un messaggio dati con lo
 * stesso contatore e il testo della richiesta. */
size_t dw_rudp_build_session(uint16_t counter, uint16_t remote, const uint8_t *payload, size_t len,
                             uint8_t *out, size_t cap);
/* ACK: contatore attuale (senza incremento) + contatore remoto + 00 92. */
size_t dw_rudp_build_ack(uint16_t counter, uint16_t remote, uint8_t *out, size_t cap);
/* Messaggio dati: contatore + frame ctrl. */
size_t dw_rudp_build_data(uint16_t counter, const uint8_t *frame, size_t len, uint8_t *out,
                          size_t cap);

/* "Passa allo stream" (passo 6, note par. 10.1 e 10.5): la forma di un frame ctrl di tipo
 * 0x0D con 16 byte casuali, ma NON cifrato (non consuma contatori del canale ctrl):
 *   00 00 00 10 00 0D 00 00 + 16 byte casuali.
 * Si manda come gli altri frame (dw_rudp_send_frame: confermato e ritrasmesso); la PS5
 * risponde sul canale ctrl con il messaggio cifrato 0x34 (DW_CTRL_SWITCH_TO_STREAM). */
#define DW_RUDP_SWITCH_FRAME_SIZE 24
void dw_rudp_build_switch_frame(const uint8_t rnd[16], uint8_t out[DW_RUDP_SWITCH_FRAME_SIZE]);

/* Che cosa fare di un messaggio ricevuto sul canale ctrl (dopo sess/ctrl). Regole come
 * chiaki-ng (note par. 10.4):
 *   sottotipi 0x12 / 0x26 / 0x36: i byte 2-3 sono il nostro contatore confermato; poi
 *     come 0x02, con il frame all'offset 8, 6 o 2;
 *   0x02: va confermato con un ACK, frame all'offset 2;
 *   0x24: conferma della console (byte 2-3);
 *   0xC0: FINISH, il canale è chiuso;
 *   altri: ACK e frame all'offset 4.
 * Un frame vale solo se la lunghezza dichiarata nella sua intestazione combacia. */
typedef struct {
	bool ack_peer;          /* rispondere con un ACK */
	bool has_acked;
	uint16_t acked;         /* nostro contatore confermato dalla console */
	bool finish;
	const uint8_t *frame;   /* frame ctrl completo (8 byte + payload), NULL se nessuno */
	size_t frame_len;
} dw_rudp_ctrl_item;

void dw_rudp_ctrl_classify(const dw_rudp_msg *m, dw_rudp_ctrl_item *it);

/* Confronto di numeri di sequenza a 16 bit (aritmetica circolare): a <= b. */
bool dw_rudp_seq_le(uint16_t a, uint16_t b);

/* ------------------------------------------------------------ trasporto */

typedef struct {
	bool used;
	uint16_t seq;        /* contatore + 1: il valore che la console conferma */
	uint16_t len;
	uint8_t tries;
	uint64_t last_ms;
	uint8_t buf[DW_RUDP_QUEUE_PACKET];
} dw_rudp_pending;

typedef struct {
	dw_socket sock;            /* del chiamante: dw_rudp non lo chiude */
	struct sockaddr_in peer;
	uint16_t counter;          /* prossimo contatore locale */
	uint32_t header;
	dw_rudp_pending q[DW_RUDP_QUEUE];
	bool failed;               /* un frame ha esaurito le ritrasmissioni */
	/* Facoltativo (da impostare dopo dw_rudp_init): annullamento controllato almeno ogni
	 * 100 ms durante le attese di handshake, richieste e FINISH (registrazione, init,
	 * ctrl), che allora finiscono con DW_ERR_CANCELLED. NULL = attese intere. */
	bool (*cancel)(void *user);
	void *cancel_user;
	/* statistiche (diagnostica, nessun contenuto) */
	uint32_t sent, received, resent, ignored, acked;
	uint32_t send_errors; /* invii falliti: il frame resta in coda e conta come un tentativo (controllo 1.0, A3) */
	uint8_t rx[DW_RUDP_MAX_PACKET];
} dw_rudp;

/* Contatore casuale in [0x1FF, 0x1FF + 0x5E00) e "header" casuale + 0x8000. */
dw_err dw_rudp_init(dw_rudp *r, dw_socket sock, const struct sockaddr_in *peer);

/* Riceve un datagramma RUDP dalla console entro timeout_ms (scarta il resto).
 * Ritorna il numero di messaggi (>0), 0 alla scadenza, -1 su errore di rete. */
int dw_rudp_recv(dw_rudp *r, int timeout_ms, dw_rudp_msg *msgs, int max);

/* INIT + COOKIE. *remote = contatore remoto da usare nella richiesta. */
dw_err dw_rudp_handshake(dw_rudp *r, uint16_t *remote);
/* Manda una richiesta HTTP e attende la risposta (intera, in un messaggio dati).
 * *remote viene aggiornato con il contatore della risposta + 1. */
dw_err dw_rudp_request(dw_rudp *r, uint16_t *remote, const void *req, size_t req_len, uint8_t *resp,
                       size_t cap, size_t *resp_len);
/* ACK e attesa del FINISH (fine della richiesta). DW_ERR_TIMEOUT se non arriva. */
dw_err dw_rudp_finish(dw_rudp *r, uint16_t remote);
dw_err dw_rudp_send_ack(dw_rudp *r, uint16_t remote);

/* Frame ctrl: lo manda e lo tiene in coda finché la console non lo conferma. */
dw_err dw_rudp_send_frame(dw_rudp *r, const uint8_t *frame, size_t len);
/* Conferma della console: toglie dalla coda i pacchetti con seq <= acked. */
void dw_rudp_on_acked(dw_rudp *r, uint16_t acked);
/* Ritrasmette i frame scaduti (ogni 400 ms). DW_ERR_TIMEOUT se uno ha superato i 25
 * tentativi (r->failed). */
dw_err dw_rudp_service(dw_rudp *r);
/* Millisecondi alla prossima ritrasmissione, -1 se la coda è vuota. */
int dw_rudp_next_resend_ms(const dw_rudp *r);
int dw_rudp_pending_count(const dw_rudp *r);

#ifdef __cplusplus
}
#endif

#endif /* DW_RUDP_H */
