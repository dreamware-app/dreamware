/* SPDX-License-Identifier: AGPL-3.0-or-later
 * Dreamware — avvio della sessione Remote Play (solo PS5).
 *
 *  1. init: GET /sie/ps5/rp/sess/init su una connessione TCP 9295 dedicata, con
 *     la RegistKey (stringa esadecimale della registrazione, così com'è) e
 *     "Rp-Version" (p minuscola). Risposta 200 con RP-Nonce (base64 di 16 byte).
 *  2. chiavi: dw_rpcrypt_init_session(nonce, RP-Key della registrazione).
 *  3. ctrl: nuova connessione TCP 9295, GET /sie/ps5/rp/sess/ctrl con header
 *     cifrati ai contatori locali 0..4 (RP-Auth, RP-Did, RP-OSType,
 *     RP-StartBitrate, RP-StreamingType). Risposta 200 con RP-Server-Type
 *     (contatore remoto 0). La connessione resta aperta: è il canale ctrl.
 *  4. la console manda LOGIN, SESSION_ID, DISPLAYB e poi un HEARTBEAT_REQ ogni
 *     5 s, a cui si risponde subito. Il SESSION_ID serve allo stream Takion.
 *
 * Specifica: docs/OSSERVAZIONI.md e la ricerca in reports/ (verificata su
 * chiaki-ng, pyremoteplay e log reali di PS5).
 */
#ifndef DW_SESSION_H
#define DW_SESSION_H

#include "dw/ctrl.h"
#include "dw/http.h"
#include "dw/net.h"
#include "dw/regist.h"
#include "dw/rudp.h"

#ifdef __cplusplus
extern "C" {
#endif

#define DW_SESSION_PORT 9295
#define DW_SESSION_DID_SIZE 32
#define DW_SESSION_STREAMING_H264 1u

/* --- Funzioni pure (testabili senza rete) --- */

/* Richiesta di init. Ritorna la lunghezza oppure -1. */
int dw_session_build_init(char *buf, size_t cap, const char *host_ip, const char *regist_key_hex);
/* Come sopra con la porta dell'header Host (fuori casa: la porta del candidato scelto
 * dal holepunch invece di 9295). */
int dw_session_build_init_port(char *buf, size_t cap, const char *host_ip, uint16_t port,
                               const char *regist_key_hex);

/* Interpreta la risposta all'init: DW_OK con il nonce, DW_ERR_REFUSED se la
 * console rifiuta (*reason = RP-Application-Reason, 0 se assente), DW_ERR_PARSE
 * se manca un RP-Nonce valido. */
dw_err dw_session_parse_init(const dw_http_response *resp, uint8_t nonce[16], uint32_t *reason);

/* Device id di 32 byte: prefisso fisso + 16 byte casuali + 6 zeri. */
void dw_session_make_did(const uint8_t rnd[16], uint8_t did[DW_SESSION_DID_SIZE]);

/* Richiesta ctrl. regist_key = i 16 byte della registrazione (8 decodificati + 8
 * zeri). Cifra con i contatori locali da *local (di norma 0) e lo fa avanzare
 * (di norma a 5). Ritorna la lunghezza oppure -1. */
int dw_session_build_ctrl(char *buf, size_t cap, const char *host_ip, const dw_rpcrypt *crypt,
                          const uint8_t regist_key[16], const uint8_t did[DW_SESSION_DID_SIZE],
                          uint32_t streaming_type, uint64_t *local);
int dw_session_build_ctrl_port(char *buf, size_t cap, const char *host_ip, uint16_t port,
                               const dw_rpcrypt *crypt, const uint8_t regist_key[16],
                               const uint8_t did[DW_SESSION_DID_SIZE], uint32_t streaming_type,
                               uint64_t *local);

/* Interpreta la risposta ctrl. *remote parte da 0 e passa a 1 se RP-Server-Type
 * è valido (16 byte); *server_type = byte 0 decifrato (2 = PS5) oppure -1.
 * DW_ERR_REFUSED se il codice non è 200, DW_ERR_PARSE se RP-Server-Type è
 * malformato. */
dw_err dw_session_parse_ctrl(const dw_http_response *resp, const dw_rpcrypt *crypt,
                             uint64_t *remote, int *server_type, bool *prohibit);

/* --- Sessione in rete ---
 *
 * Contratto di thread: una dw_session appartiene a UN thread, l'unico che chiama
 * pump, send e close. Contatore locale, cifratura e invio devono restare in
 * quell'ordine sul filo: altri thread che vogliono inviare passeranno da una
 * coda svuotata dal pump (da fare insieme al client Vita).
 * La struttura contiene le aree di lavoro (~25 KB) per non pesare sullo stack
 * dei thread Vita: allocarla staticamente o sullo heap. */

typedef enum {
	DW_SESSION_OPEN = 0,
	DW_SESSION_CLOSED_BY_CONSOLE, /* FIN: chiusura ordinata */
	DW_SESSION_BROKEN,            /* reset o errore di rete */
} dw_session_link;

/* Frame ctrl già consegnati via RUDP (per scartare le ritrasmissioni della console). */
#define DW_SESSION_RUDP_SEEN 8

typedef struct {
	dw_target target;
	char host[46];
	dw_rpcrypt crypt;
	uint8_t did[DW_SESSION_DID_SIZE];
	dw_socket sock; /* canale ctrl (TCP, in casa) */
	/* fuori casa: canale ctrl su RUDP (del chiamante, che chiude il socket) */
	dw_rudp *rudp;
	uint16_t rudp_remote;     /* contatore remoto da confermare */
	bool hb_auto;             /* heartbeat spontaneo attivo (dopo la prima richiesta) */
	uint64_t hb_rep_last_ms;
	uint32_t hb_auto_sent;
	struct {
		uint16_t counter, len, type;
	} seen[DW_SESSION_RUDP_SEEN];
	int seen_pos;
	uint32_t frames_dup;      /* frame ritrasmessi dalla console e scartati */
	/* tipi di messaggio ctrl sconosciuti già scritti nel log (il primo di ogni tipo va nel
	 * registro normale: risposte della console mai viste, per esempio al microfono) */
	uint16_t unknown_types[8];
	unsigned unknown_types_n;
	dw_ctrl ctrl;
	int server_type;
	bool prohibit;
	bool login_ok;
	bool have_session_id;
	bool session_id_fallback; /* la console non ha dato un ID valido (o nessun ID) */
	bool session_id_invalid;  /* ha mandato il testo fisso "InvalidSessionId" (anche in casa) */
	uint64_t session_id_msg_ms; /* arrivo del messaggio SESSION_ID (ms da started_ms), 0 = no */
	/* fuori casa (passo 6): conferma 0x34 di "passa allo stream" */
	bool stream_switch_sent, stream_switch_ok;
	uint64_t stream_switch_ms;  /* arrivo della conferma (ms da started_ms) */
	/* risposta della console al GOTO_BED (0x8050): conferma del riposo, e i 4 byte (0 = ok) */
	bool bed_reply;
	uint32_t bed_reply_code;
	dw_session_link link;
	char session_id[96];
	uint32_t heartbeats; /* richieste di heartbeat ricevute (e risposte) */
	uint64_t started_ms;
	struct {
		dw_http_response resp;
		char buf[4096];
		uint8_t payload[DW_CTRL_MAX_PAYLOAD];
	} work;
} dw_session;

/* Init + connessione ctrl. *reason riceve RP-Application-Reason se la console
 * rifiuta l'init o il ctrl (può essere NULL). La console deve essere accesa
 * (discovery 200). s viene sovrascritta: chiudere prima una sessione aperta. */
dw_err dw_session_start(dw_session *s, const dw_registration *reg, const char *host_ip,
                        uint32_t *reason);

/* Fuori casa (passo 5): init e ctrl dentro RUDP sul canale CTRL aperto dal holepunch,
 * con le chiavi della registrazione PSN appena fatta. Differenze dal percorso in casa
 * (note segnalazione_psn.md par. 10): Host = IP e porta del candidato scelto; dopo la
 * richiesta ctrl il contatore di cifratura salta di uno (primo messaggio: 6); i frame
 * passano in messaggi RUDP confermati con ACK e ritrasmessi; dopo la prima richiesta
 * di heartbeat la risposta parte anche da sola ogni 4950 ms.
 * Poi dw_session_pump / wait_id / send / close funzionano come in casa. */
typedef struct {
	uint32_t init_ms;    /* risposta a sess/init (dall'inizio) */
	uint32_t ctrl_ms;    /* risposta a sess/ctrl (dall'inizio) */
	bool init_finish_ok; /* FINISH dopo sess/init */
	int init_status, ctrl_status;
} dw_session_rudp_info;

dw_err dw_session_start_rudp(dw_session *s, const dw_registration *reg, dw_rudp *r,
                             const char *host_ip, uint16_t ctrl_port, uint32_t *reason,
                             dw_session_rudp_info *info);

/* Elabora i messaggi ctrl per al massimo timeout_ms (0 = solo ciò che è già
 * arrivato, senza attese): risponde agli heartbeat,
 * registra LOGIN e SESSION_ID. Con until_session_id ritorna appena c'è un ID;
 * se allo scadere la console non l'ha mandato si usa un ID di ripiego (come
 * chiaki-ng) e si ritorna comunque DW_OK. Ritorna DW_ERR_NETWORK se la console
 * chiude (s->link dice come) o in caso di errore. */
dw_err dw_session_pump(dw_session *s, int timeout_ms, bool until_session_id);
/* Come dw_session_pump con until_session_id, ma alla scadenza senza ID ritorna
 * DW_OK senza ripiego (s->have_session_id resta false): per attese a fette. */
dw_err dw_session_wait_id(dw_session *s, int timeout_ms);
/* ID di ripiego (come chiaki-ng), se la console non manda SESSION_ID. */
void dw_session_use_fallback_id(dw_session *s);

/* Invia un messaggio sul canale ctrl (solo dal thread proprietario). */
dw_err dw_session_send(dw_session *s, uint16_t type, const uint8_t *payload, size_t len);

/* Microfono (dw/mic.h; di norma li manda dw_stream_poll): MIC_CONNECT "00 00", una volta
 * per sessione, e MIC_TOGGLE "00 01 XX 59" con XX = active_byte per "attivo" e l'altro
 * valore per "muto" (active_byte 0 = come chiaki-ng: 0 attivo, 1 muto). */
dw_err dw_session_send_mic_connect(dw_session *s);
dw_err dw_session_send_mic_toggle(dw_session *s, bool active, uint8_t active_byte);

/* Fuori casa (passo 6), dopo il SESSION_ID e il holepunch del canale DATA: manda su RUDP
 * "passa allo stream" (dw_rudp_build_switch_frame, non cifrato: il contatore del ctrl
 * non cambia). DW_ERR_INVALID se la sessione non è su RUDP. */
dw_err dw_session_send_stream_switch(dw_session *s);
/* Elabora il canale ctrl finché arriva la conferma 0x34 (s->stream_switch_ok) o per al
 * massimo timeout_ms: DW_OK in entrambi i casi (il chiamante guarda stream_switch_ok),
 * DW_ERR_NETWORK se il canale si chiude. */
dw_err dw_session_wait_stream_switch(dw_session *s, int timeout_ms);

/* Chiude il canale ctrl (sul ctrl non esiste un messaggio di commiato). */
void dw_session_close(dw_session *s);

#ifdef __cplusplus
}
#endif

#endif /* DW_SESSION_H */
