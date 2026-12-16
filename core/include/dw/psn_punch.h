/* SPDX-License-Identifier: AGPL-3.0-or-later
 * Dreamware — gioco fuori casa, passo 4: holepunch del canale CTRL verso la PS5.
 *
 * Dopo customData1 la PS5 e il client si scambiano, attraverso PSN (messaggi di
 * sessione), i propri candidati (indirizzi e porte), poi si mandano pacchetti UDP da
 * 88 byte finché uno dei candidati risponde: da lì il socket è il canale CTRL, sopra cui
 * gira RUDP (dw/rudp.h).
 *
 * Sequenza (note research_notes/Gioco fuori casa/segnalazione_psn.md par. 2, 5, 7, 8;
 * fatti ricavati da chiaki-ng, codice scritto da zero):
 *   a. si attende l'OFFER della console (candidati, sid, localHashedId);
 *   b. le si risponde RESULT con il suo reqId;
 *   c. si manda la nostra OFFER (candidati locali);
 *   d. si attende il RESULT con il nostro reqId (le OFFER ripetute si confermano);
 *   e. richieste da 88 byte a tutti i candidati della console, ogni 0,5 s, fino a 20
 *      giri; alle sue richieste si risponde; la prima risposta giusta sceglie il candidato;
 *      poi si risponde alle richieste della console da quel candidato (1 s dall'ultima):
 *      se non le abbiamo mai risposto la prova fallisce (la console non manderebbe ACCEPT);
 *   f. si manda ACCEPT con il candidato scelto, che in mappedAddr/mappedPort porta il
 *      nostro candidato corrispondente (LOCAL se il suo è locale, altrimenti il primo
 *      della nostra OFFER);
 *   g. si attende l'ACCEPT della console e (h) le si risponde RESULT;
 *   i. per 1 s si risponde alle sue richieste in più.
 * Candidati locali: LOCAL (IP della rete in cui si trova il client: in casa basta), e,
 * se STUN risponde, STUN (indirizzo e porta pubblici visti dal server) e STATIC
 * (indirizzo pubblico con la porta locale). DERIVED = indirizzo da cui la console
 * risponde e che non era tra i suoi candidati (al massimo 3). Niente port guessing.
 *
 * I messaggi di sessione viaggiano su PSN (POST .../sessionMessage in uscita, canale
 * push in entrata): qui passano da dw_psn_signal, così questo modulo non dipende da
 * HTTPS e WebSocket (compila anche sulla Vita) e si prova in locale.
 *
 * SICUREZZA: indirizzi pubblici, ID account, localHashedId e contenuto dei messaggi non
 * vanno nei log; per gli indirizzi c'è dw_psn_addr_for_log.
 */
#ifndef DW_PSN_PUNCH_H
#define DW_PSN_PUNCH_H

#include "dw/common.h"
#include "dw/net.h"

#ifdef __cplusplus
extern "C" {
#endif

#define DW_PSN_HASHED_ID_SIZE 20
#define DW_PSN_PUNCH_MSG_SIZE 88
#define DW_PSN_PUNCH_REQ 0x06000000u
#define DW_PSN_PUNCH_RESP 0x07000000u
#define DW_PSN_CANDIDATES_MAX 16
#define DW_PSN_DERIVED_MAX 3

/* Tempi (come chiaki-ng, note par. 2) */
#define DW_PSN_PUNCH_MSG_WAIT_MS 30000   /* attesa di OFFER, RESULT, ACCEPT */
#define DW_PSN_PUNCH_ROUND_MS 500        /* attesa per giro di richieste */
#define DW_PSN_PUNCH_ROUNDS 20
#define DW_PSN_PUNCH_EXTRA_MS 1000       /* richieste della console: 1 s dall'ultima */
/* ...ma non oltre tanto in tutto: chi manda una richiesta ogni 50 ms teneva fermo il collegamento senza fine, anche con
 * l'annullamento chiesto (controllo 1.0, A4) */
#define DW_PSN_PUNCH_EXTRA_MAX_MS 5000

/* ------------------------------------------------------------ candidati e messaggi */

typedef enum {
	DW_PSN_CAND_STATIC = 0,
	DW_PSN_CAND_LOCAL = 1,
	DW_PSN_CAND_STUN = 2,
	DW_PSN_CAND_DERIVED = 3,
} dw_psn_cand_type;

const char *dw_psn_cand_type_name(dw_psn_cand_type t); /* "STATIC", "LOCAL"... */

typedef struct {
	dw_psn_cand_type type;
	char addr[46];        /* IPv4 "a.b.c.d" */
	char mapped_addr[46];
	uint16_t port;
	uint16_t mapped_port;
} dw_psn_candidate;

typedef enum {
	DW_PSN_ACT_UNKNOWN = 0,
	DW_PSN_ACT_OFFER,
	DW_PSN_ACT_RESULT,
	DW_PSN_ACT_ACCEPT,
	DW_PSN_ACT_TERMINATE,
} dw_psn_action;

const char *dw_psn_action_name(dw_psn_action a);

/* Messaggio di sessione ricevuto (corpo dopo "body=" nel payload). */
typedef struct {
	dw_psn_action action;
	int req_id;
	int error;
	bool has_conn;              /* connRequest non vuoto */
	int sid, peer_sid, nat_type;
	uint8_t hashed_id[DW_PSN_HASHED_ID_SIZE]; /* localHashedId (zeri in fondo se più corto) */
	size_t hashed_id_len;
	int n_cand;                 /* candidati IPv4 letti */
	int n_cand_total;           /* elementi dell'array "candidate" */
	int n_cand_skipped;         /* scartati: non IPv4, porta non valida, oltre il massimo */
	dw_psn_candidate cand[DW_PSN_CANDIDATES_MAX];
	bool peer_addr_fixed;       /* "localPeerAddr" senza valore (JSON rotto), corretto */
} dw_psn_sess_msg;

/* Interpreta il corpo JSON di un messaggio (tollera "localPeerAddr":, senza valore,
 * come lo manda la PS5). DW_ERR_PARSE se non è un messaggio valido. */
dw_err dw_psn_sess_msg_parse(const char *body, size_t len, dw_psn_sess_msg *out);
/* Dalla notifica push "sessionMessage:created": /body/data/sessionMessage/payload,
 * testo dopo "body=". DW_ERR_INVALID se la notifica non contiene un payload. */
dw_err dw_psn_sess_msg_from_push(const char *json, size_t len, dw_psn_sess_msg *out);

/* connRequest delle nostre OFFER e ACCEPT */
typedef struct {
	int sid, peer_sid, nat_type;
	const dw_psn_candidate *cand;
	int n_cand;
	uint64_t account_id;        /* per localPeerAddr (identificativo: mai nei log) */
	const uint8_t *hashed_id;   /* 20 byte, NULL = stringa vuota (ACCEPT) */
} dw_psn_conn_req;

/* Corpo JSON del messaggio (ancora da mettere nella busta). cr NULL = "connRequest":{}
 * (RESULT). Ritorna la lunghezza oppure -1. */
int dw_psn_msg_body(dw_psn_action a, int req_id, const dw_psn_conn_req *cr, char *out, size_t cap);
/* Busta JSON di POST .../sessionMessage: canale, payload "ver=1.0, type=text, body=..."
 * (corpo messo come stringa) e destinatario. Contiene identificativi: azzerarla dopo
 * l'uso. Ritorna la lunghezza oppure -1. */
int dw_psn_msg_envelope(const char *body, uint64_t account_id, const char *console_duid, char *out,
                        size_t cap);

/* ------------------------------------------------------------ pacchetti da 88 byte */

typedef struct {
	uint16_t sid_local, sid_console;
	uint8_t hashed_local[DW_PSN_HASHED_ID_SIZE];
	uint8_t hashed_console[DW_PSN_HASHED_ID_SIZE];
} dw_psn_punch_ids;

/* Richiesta: tipo, hashed id (nostro poi della console, 20 byte in campi da 32), sid,
 * id richiesta di 5 byte all'offset 0x4B. */
void dw_psn_punch_build_request(const dw_psn_punch_ids *ids, const uint8_t req_id[5],
                                uint8_t out[DW_PSN_PUNCH_MSG_SIZE]);
/* Risposta a una richiesta della console: ricopia l'id richiesta e mette all'offset 0x50
 * (sid_local, sid_console, sid_local) in XOR con IPv4 e porta del candidato della console
 * (console_ip in ordine di rete, console_port in ordine dell'host). */
void dw_psn_punch_build_response(const dw_psn_punch_ids *ids, const uint8_t req[DW_PSN_PUNCH_MSG_SIZE],
                                 uint32_t console_ip_be, uint16_t console_port,
                                 uint8_t out[DW_PSN_PUNCH_MSG_SIZE]);
/* 1 = richiesta, 2 = risposta, 0 = altro (lunghezza o tipo diversi). */
int dw_psn_punch_kind(const uint8_t *buf, size_t len);

/* Indirizzo da scrivere nei log o a schermo: privato -> primi due numeri ("192.168.x.x"),
 * pubblico -> "pubblico", CGNAT -> "100.64.x.x (CGNAT)". */
void dw_psn_addr_for_log(const char *ip, char *out, size_t cap);

/* ------------------------------------------------------------ punch */

/* Canale dei messaggi di sessione (in pratica: POST HTTPS e canale push). */
typedef struct {
	void *user;
	/* manda un messaggio alla console (corpo da dw_psn_msg_body) */
	dw_err (*send)(void *user, const char *body);
	/* prossimo messaggio di sessione della console entro timeout_ms: DW_OK,
	 * DW_ERR_TIMEOUT, altro = canale perso o annullato */
	dw_err (*next)(void *user, int timeout_ms, dw_psn_sess_msg *out);
	/* chiamata ogni ~100 ms durante la prova dei candidati (per servire il canale push);
	 * true = annulla (la prova finisce con DW_ERR_CANCELLED). Può essere NULL. */
	bool (*idle)(void *user);
} dw_psn_signal;

typedef enum {
	DW_PSN_ST_NONE = 0,
	DW_PSN_ST_WAIT_OFFER,
	DW_PSN_ST_SEND_RESULT,
	DW_PSN_ST_SEND_OFFER,
	DW_PSN_ST_WAIT_RESULT,
	DW_PSN_ST_CHECK,
	DW_PSN_ST_SEND_ACCEPT,
	DW_PSN_ST_WAIT_ACCEPT,
	DW_PSN_ST_SEND_ACCEPT_RESULT,
	DW_PSN_ST_EXTRA,
	DW_PSN_ST_DONE,
} dw_psn_punch_stage;

const char *dw_psn_punch_stage_name(dw_psn_punch_stage s);

typedef struct {
	dw_psn_punch_ids ids;
	int next_req_id;
	int offer_peer_sid;           /* peerSid della nostra OFFER: 0 per CTRL, sid della console per DATA */
	bool is_data;
	uint64_t account_id;          /* identificativo: mai nei log */
	int console_offer_req_id;     /* reqId dell'OFFER della console accettata da questo punch, -1 = nessuna */
	uint16_t console_offer_port;  /* porta del suo primo candidato */
	/* Punch DATA: reqId dell'OFFER CTRL della console. Una sua ripetizione in ritardo (la
	 * PS5 ripete l'OFFER) si conferma con RESULT e si scarta, invece di prenderla per
	 * l'OFFER DATA (avrebbe i candidati del canale CTRL). -1 = nessuno. Per sicurezza
	 * conta come ripetizione solo se ha anche la stessa porta
	 * (stale_offer_port, porta del primo candidato dell'OFFER CTRL): un'OFFER nuova con lo
	 * stesso reqId ma altre porte si usa. */
	int stale_offer_req_id;
	uint16_t stale_offer_port;

	/* Facoltativo: chiamata ogni ~100 ms durante le attese STUN di dw_psn_punch_open (per
	 * servire il canale push e il canale ctrl già aperto durante il punch DATA). true =
	 * annulla: dw_psn_punch_open chiude il socket e ritorna DW_ERR_CANCELLED. */
	bool (*idle)(void *user);
	void *idle_user;

	/* socket del canale e candidati locali */
	dw_socket sock;
	uint16_t local_port;
	uint32_t local_ip_be;
	char local_ip[16];            /* header HOST della registrazione PSN */
	bool stun_ok;
	uint32_t stun_ip;             /* ordine dell'host */
	uint16_t stun_port;
	uint32_t stun_ms;
	dw_psn_candidate local_cand[3];
	int n_local;

	/* esito */
	bool established;
	dw_psn_candidate chosen;      /* candidato della console che ha risposto */
	struct sockaddr_in peer;      /* suo indirizzo: destinazione del canale */

	/* diagnostica (nessun contenuto) */
	dw_psn_punch_stage stage;     /* fase in corso o fallita */
	uint32_t at_offer, at_result, at_checked, at_accept, at_done; /* ms dall'inizio */
	int console_cands, console_by_type[4], console_skipped;
	int console_result_error;     /* "error" del RESULT alla nostra OFFER */
	int rounds;                   /* giri di richieste */
	int req_sent, req_from_console, resp_sent, resp_received, resp_bad_id;
	int post_requests;            /* richieste della console risposte dopo la scelta */
	int derived, ignored, extra_requests;
	int dup_offers, other_msgs;
	int stale_offers;             /* OFFER CTRL ripetute arrivate durante il punch DATA, scartate */
	bool terminated;              /* la console ha mandato TERMINATE */
	bool peer_addr_fixed;
	uint64_t idle_ms;             /* ultima chiamata a idle (disegno e annullamento) */
} dw_psn_punch;

/* Identità casuali della connessione (sid, hashed id). */
dw_err dw_psn_punch_init(dw_psn_punch *p, uint64_t account_id);

/* Secondo punch, per il canale DATA (dopo sess/ctrl): stessi sid e hashed id del punch
 * CTRL, reqId che proseguono, peerSid della nostra OFFER = sid della console noto dal
 * CTRL (come chiaki-ng); le ripetizioni dell'OFFER CTRL della console si scartano
 * (stale_offer_req_id). Poi dw_psn_punch_open (nuovo socket) e dw_psn_punch_run, che
 * prende la nuova OFFER della console. Al termine ctrl->next_req_id va riallineato con
 * data->next_req_id se si fanno altri messaggi. */
dw_err dw_psn_punch_init_data(dw_psn_punch *data, const dw_psn_punch *ctrl);

/* true se m è una ripetizione dell'OFFER CTRL della console (vedi stale_offer_req_id):
 * da confermare con RESULT e scartare. Serve anche a chi legge la coda dei messaggi
 * fuori dal punch (per esempio per decidere se è arrivata l'OFFER DATA). */
bool dw_psn_punch_is_stale_offer(const dw_psn_punch *p, const dw_psn_sess_msg *m);

/* Socket UDP su una porta qualsiasi e candidati locali. route = indirizzo per capire
 * quale IP locale usare verso Internet (nessun pacchetto inviato); di solito il primo
 * server STUN. stun/n_stun: server STUN da provare in ordine sullo stesso socket (il
 * primo che risponde dà i candidati STUN e STATIC); n_stun 0 = solo LOCAL. */
dw_err dw_psn_punch_open(dw_psn_punch *p, const struct sockaddr_in *route,
                         const struct sockaddr_in *stun, int n_stun, int stun_timeout_ms);

/* Passi a-i. DW_OK con p->established, p->peer e p->chosen; altrimenti p->stage dice
 * dove si è fermato. Il socket resta aperto (va a RUDP). */
dw_err dw_psn_punch_run(dw_psn_punch *p, const dw_psn_signal *sig);

void dw_psn_punch_close(dw_psn_punch *p);

#ifdef __cplusplus
}
#endif

#endif /* DW_PSN_PUNCH_H */
