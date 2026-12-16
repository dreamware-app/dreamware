/* SPDX-License-Identifier: AGPL-3.0-or-later
 * Dreamware — connessione dello stream Takion (dopo la sessione init + ctrl).
 *
 *  1. handshake Takion su UDP 9296 (INIT/INIT_ACK/COOKIE/COOKIE_ACK)
 *  2. BIG: versione 12, ID di sessione, launch spec (JSON cifrato con il
 *     keystream RPCrypt della sessione a contatore 0), chiave pubblica ECDH
 *     firmata con la handshake key. Frammentato in datagrammi <= mtu - 50.
 *  3. BANG: chiave pubblica della console -> segreto -> GKCrypt locale (2) e
 *     remoto (3); da qui ogni pacchetto è autenticato col GMAC
 *  4. STREAMINFO: risoluzione, video header (SPS/PPS), audio header; risposta
 *     STREAMINFOACK, CONTROLLERCONNECTION, STREAMINFO del microfono
 *  5. in corso: HEARTBEAT ogni 1 s, CONGESTION ogni 200 ms, FEEDBACK_STATE a
 *     riposo ogni 200 ms, DATA_ACK di ogni DATA; i pacchetti AV vengono
 *     verificati (GMAC), decifrati e passati al chiamante
 *  6. chiusura: DISCONNECT, attesa dell'ACK fino a 400 ms
 *  7. microfono (facoltativo, dw/mic.h): spento finché qualcuno non chiama
 *     dw_stream_mic_enable; i frame Opus arrivano da un altro thread nella coda
 *     (dw_stream_mic_push) e li firma e manda dw_stream_poll
 *
 * Un solo thread per ora: dw_stream_poll gestisce anche il canale ctrl della
 * sessione (heartbeat 0xFE/0x1FE). Struttura grande: allocarla staticamente.
 */
#ifndef DW_STREAM_H
#define DW_STREAM_H

#include "dw/gkcrypt.h"
#include "dw/input.h"
#include "dw/mic.h"
#include "dw/session.h"
#include "dw/takion.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
	int width;        /* 960 */
	int height;       /* 540 */
	int max_fps;      /* 60 */
	int bitrate_kbps; /* bwKbpsSent della launch spec */
	int mtu;          /* launch spec e frammentazione dei nostri invii: DW_STREAM_MTU_HOME di serie */
	/* buffer di ricezione del socket dello stream: 0 = il più grande accettato da
	 * DW_STREAM_RCVBUF_WANT in giù (dw_sock_set_rcvbuf_best), > 0 = quello (o il più
	 * grande sotto), < 0 = quello di serie del sistema (prove A/B) */
	int rcvbuf;
} dw_stream_config;

/* Buffer di ricezione chiesto di serie (il video arriva a raffiche: un IDR sono 20-26
 * pacchetti di fila). Non aggiunge attese: il ciclo legge ogni pacchetto appena può;
 * il buffer serve solo quando il thread è occupato altrove e la coda supererebbe
 * quella di serie (allora il sistema butterebbe i pacchetti). Sulla Vita il tetto per
 * socket è 512 KB. Rischio da misurare (revisione 2026-12-09): se il thread resta
 * indietro per secondi di fila la coda può arrivare a 512 KB, ~280 ms a 15 Mbit/s
 * (con quello di serie ~65 ms): stream_run lo segnala (riga W e riepilogo) e prima della
 * build pubblica va provato con una scena pesante in Alta o Ultra. */
#define DW_STREAM_RCVBUF_WANT (1024 * 1024)
/* Lettura "senza attesa" (il pacchetto era già nel socket): entro questi µs
 * dall'inizio della chiamata (setsockopt + recvfrom sulla Vita: poche decine di µs). */
#define DW_STREAM_RX_QUEUED_US 150

/* Partita in corso e nessun pacchetto dalla console da tanto, con il socket vuoto: dw_stream_poll torna DW_ERR_TIMEOUT.
 * La PS5 conferma ogni secondo il nostro HEARTBEAT, anche con l'immagine ferma: un silenzio così vuol dire una PS5
 * sparita senza DISCONNECT (corrente, cavo, blocco). Prima l'immagine restava ferma senza messaggio (controllo 1.0, A2). */
#define DW_STREAM_SILENZIO_US 10000000u

/* CONNECTIONQUALITY della console (TakionMessage tipo 16, campo 17,
 * ConnectionQualityPayload di takion.proto; tutti i campi facoltativi), circa una volta
 * al secondo. Verificato sulla Vita con una PS5 vera (OSSERVAZIONI 2026-12-09, 42 byte):
 *  1 target_bitrate in bit/s: il bitrate chiesto diviso 1,03 (Alta 15000 kbit/s ->
 *    14563000), rimasto fermo in tutte le partite in casa (perdite minime);
 *  6 loss: le unità perse che le abbiamo segnalato con le CONGESTION nell'ultimo
 *    secondo (uguale al conto "unità perse" della riga stats);
 *  8 (varint, non in takion.proto): il totale delle unità segnalate nella stessa
 *    finestra, video + audio (~220 al secondo con la Home ferma: 120 unità video e 100
 *    pacchetti audio);
 *  7 (double, non in takion.proto): la perdita in percentuale = 100 x campo 6 / campo 8
 *    (verificato su 11 secondi con perdite: 1/243 -> 0,411, 2/225 -> 0,888...);
 *  5 rtt: NON torna con il nostro andata e ritorno (2-6 ms): valori da 0 a 400 che
 *    salgono e scendono, unità sconosciuta;
 *  2 upstream_bitrate sempre 2, 3 upstream_loss 0, 4 disable_upstream_audio 0. */
typedef struct {
	uint32_t present;        /* bit n = campo n presente (1..8) */
	uint32_t other;          /* bit n = campo n con un tipo diverso da quello atteso, o sconosciuto */
	uint64_t target_bitrate; /* 1 */
	uint64_t upstream_bitrate; /* 2 */
	float upstream_loss;     /* 3 (float) */
	bool disable_upstream_audio; /* 4 */
	double rtt;              /* 5 (double) */
	uint64_t loss;           /* 6 */
	double loss_pct;         /* 7 (double), fuori da takion.proto */
	uint64_t units;          /* 8 (varint), fuori da takion.proto */
} dw_conn_quality;

/* MTU della launch spec fuori casa, finché non c'è Senkusha (note segnalazione_psn.md
 * par. 14.4): su Internet un pacchetto IP da 1454 + 28 rischia di non passare (PPPoE,
 * DS-Lite, reti mobili, VPN). */
#define DW_STREAM_MTU_REMOTE 1400
/* MTU della launch spec in casa (dw_stream_config_default): il valore di ripiego di
 * chiaki-ng senza Senkusha. La PS5 lo rispetta: nelle partite lunghe datagrammi fino a
 * 1424 byte in casa e 1372 via PSN con 1400 (circa mtu - 30; nelle prove corte, con poca
 * immagine, anche meno); i nostri sono al massimo mtu - 50 (dw_takion_fragment_plan). */
#define DW_STREAM_MTU_HOME 1454

/* Prova dal PC "mtu N" (OSSERVAZIONI 2026-12-10: via PSN si perdono più pezzi di video
 * anche in casa, e via PSN l'MTU è 1400): un MTU forzato per launch spec e frammentazione,
 * in casa e via PSN. Valori accettati:
 *  - da 576, la misura che ogni host IPv4 deve saper ricevere (RFC 791): il BIG più grande che
 *    stream_start può costruire (boot.big, 2600 byte) sta negli 8 pezzi del piano di
 *    frammentazione già da MTU 401 in su, e i nostri datagrammi diventano solo più piccoli;
 *  - fino a DW_STREAM_MTU_HOME: oltre, la PS5 manderebbe datagrammi più grandi di quelli
 *    mai visti (pacchetto IP vicino ai 1500 byte del Wi-Fi, mai provato).
 * Con un MTU basso le unità video sono più piccole e un frame grande (IDR) ne ha di più:
 * oltre DW_FEC_MAX_UNITS (256) la FEC non lo ripara. Valori bassi: solo per prove. */
#define DW_STREAM_MTU_TEST_MIN 576
#define DW_STREAM_MTU_TEST_MAX DW_STREAM_MTU_HOME
/* true se mtu è un valore di prova accettato (0 = nessuna prova: false) */
bool dw_stream_mtu_test_ok(int mtu);
/* MTU da usare: test se è un valore di prova accettato, altrimenti base (quello di serie
 * del percorso: DW_STREAM_MTU_HOME in casa, DW_STREAM_MTU_REMOTE via PSN). */
int dw_stream_mtu_pick(int base, int test);

void dw_stream_config_default(dw_stream_config *cfg);

/* Pacchetto AV verificato e decifrato: pkt[0..data_off) è l'intestazione in
 * chiaro, pkt[data_off..len) i dati decifrati. */
typedef void (*dw_stream_av_cb)(void *user, const uint8_t *pkt, size_t len, size_t data_off, uint64_t key_pos);
/* Facoltativo (dw_stream.av_skip, da impostare dopo dw_stream_start): cosa serve di
 * un pacchetto video secondo il ricevitore (vedi dw_video_need_of):
 * DW_AV_FULL verifica e decifra; DW_AV_DROP niente verifica né decifratura, il
 * pacchetto non arriva al ricevitore; DW_AV_VERIFY_ONLY verifica, niente
 * decifratura, poi al ricevitore (che ne legge solo l'intestazione). */
enum { DW_AV_FULL = 0, DW_AV_DROP = 1, DW_AV_VERIFY_ONLY = 2 };
typedef int (*dw_stream_skip_cb)(void *user, const uint8_t *pkt, size_t len);

enum {
	DW_STREAM_IDLE = 0,
	DW_STREAM_EXPECT_BANG,
	DW_STREAM_EXPECT_STREAMINFO,
	DW_STREAM_RUNNING,
	DW_STREAM_CLOSED,
};

#define DW_STREAM_TX_SLOTS 64
#define DW_STREAM_RX_SLOTS 8
/* Pacchetti di storico conservati per le ripetizioni, indicizzati seq % N: N
 * divide 65536, così l'indice resta coerente quando seq si riavvolge. */
#define DW_STREAM_HIST_KEEP 32 /* almeno gli eventi di un campione (22) */
#define DW_STREAM_TAIL_SLOTS 4 /* pacchetti con ripetizioni in corso */

typedef struct {
	bool used;
	uint32_t tsn;
	uint64_t sent_ms;
	uint64_t sent_us; /* per il tempo di andata e ritorno */
	int tries;
	uint16_t len;
	uint8_t data[DW_TAKION_MAX_PKT];
} dw_stream_tx;

typedef struct {
	bool used;
	uint32_t tsn;
	uint16_t len;
	uint8_t data[DW_TAKION_MAX_PKT];
} dw_stream_rx;

typedef struct {
	dw_session *sess;
	dw_stream_config cfg;
	dw_socket sock;
	bool sock_owned;   /* false: socket del chiamante (canale DATA del holepunch), non si chiude */
	struct sockaddr_in addr;
	int state;
	uint32_t tag_local, tag_remote;
	uint32_t tsn_local;  /* prossimo TSN da inviare */
	uint32_t tsn_remote; /* prossimo TSN atteso dalla console */
	uint8_t hk[DW_HANDSHAKE_KEY_SIZE];
	dw_ecdh ecdh;
	bool ecdh_ready;
	dw_gkcrypt gk_local, gk_remote;
	bool keys;
	uint64_t kp_local;  /* prossimo key_pos in uscita */
	uint64_t kp_remote; /* ultimo key_pos valido in ingresso (esteso a 64 bit) */
	dw_stream_tx tx[DW_STREAM_TX_SLOTS];
	dw_stream_rx rx[DW_STREAM_RX_SLOTS];
	uint32_t tsn_keys; /* primo TSN della console dopo il BANG (DATA autenticati da qui) */
	/* dallo STREAMINFO */
	int width, height;
	uint8_t video_header[512];
	size_t video_header_len;
	uint8_t audio_header[14];
	/* tempi */
	uint64_t started_ms, next_heartbeat_ms, next_congestion_ms, next_feedback_ms, next_ctrl_ms,
		next_retransmit_ms;
	uint16_t feedback_seq;
	/* input del controller */
	dw_controller_state ctrl;
	bool ctrl_dirty;
	uint64_t last_state_ms;
	dw_fb_history hist;
	/* Ultimi pacchetti di storico (indice seq % DW_STREAM_HIST_KEEP) e
	 * ripetizioni in corso. Dopo un campione si ripete il pacchetto più nuovo e,
	 * se il campione ha prodotto più di 9 eventi, anche un pacchetto ogni 9
	 * eventi più indietro (un campione ne produce al massimo 22: 16 pulsanti,
	 * 2 dita x (su + giù), L2, R2). Un campione
	 * nuovo non cancella le ripetizioni dei pacchetti che portano eventi che il
	 * suo pacchetto non porta più; con la coda piena esce la più vecchia. */
	struct {
		uint8_t payload[DW_FB_HISTORY_MAX_PAYLOAD];
		size_t len;
		uint16_t seq;
		uint8_t count;
	} hist_pkt[DW_STREAM_HIST_KEEP];
	struct {
		uint16_t seq;
		uint8_t done; /* ripetizioni già fatte */
		uint64_t t0;  /* istante del primo invio */
	} hist_tail[DW_STREAM_TAIL_SLOTS];
	unsigned hist_tail_n;
	dw_err hist_err; /* primo invio di storico fallito nel campione corrente */
	/* CORRUPTFRAME accorpati: al massimo uno ogni 30 ms */
	bool corrupt_pending;
	uint16_t corrupt_start, corrupt_end;
	uint64_t next_corrupt_ms;
	/* invii falliti: non fatali, salvo se durano più di qualche secondo */
	uint64_t send_fail_since_ms;
	uint32_t send_errors;
	/* finestra della congestione (unità video e frame audio, da dw_stream_report_units) */
	uint32_t win_received, win_lost;
	/* statistiche */
	uint32_t video_packets, audio_packets, other_packets, gmac_failures, av_before_keys, stale_packets;
	uint32_t punch_late; /* fuori casa: messaggi di holepunch da 88 byte arrivati in ritardo, ignorati */
	uint32_t dropped_units;   /* pacchetti video buttati senza verifica né decifratura (av_skip) */
	uint32_t undecrypted_units; /* pacchetti video verificati ma non decifrati (av_skip) */
	uint64_t video_bytes, audio_bytes;
	/* andata e ritorno sulla rete (DATA affidabile -> DATA_ACK della console, solo
	 * i DATA inviati una volta sola), in µs: misura della latenza */
	uint32_t rtt_last_us, rtt_min_us, rtt_max_us, rtt_count;
	uint64_t rtt_sum_us;
	/* lo stesso nella finestra corrente (dw_stream_take_rtt_window la legge e la azzera) */
	uint32_t rtt_win_min_us, rtt_win_max_us, rtt_win_n;
	/* CONNECTIONQUALITY della console: l'ultimo, quanti, e obiettivo (target_bitrate)
	 * minimo, massimo e somma per la media; i primi due si registrano interi (livello D) */
	dw_conn_quality cq;
	uint32_t cq_n, cq_bad, cq_target_n;
	uint64_t cq_target_min, cq_target_max, cq_target_sum;
	uint32_t data_retransmits; /* nostri DATA rimandati (nessun DATA_ACK in 200 ms) */
	uint32_t rx_max_len;       /* datagramma più grande ricevuto dalla console */
	int rcvbuf_default, rcvbuf_set; /* buffer di ricezione: di serie e quello in uso (byte, -1 = non letto) */
	/* Coda nel socket (stima, solo contatori): un pacchetto "era già in coda" se la
	 * lettura torna entro DW_STREAM_RX_QUEUED_US dall'inizio della chiamata. Una serie
	 * di letture di fila senza attesa è un periodo in cui il thread è rimasto
	 * indietro: i suoi byte sono un tetto della coda vista dal sistema. Se il tetto
	 * resta sotto il buffer di serie, un buffer più grande non cambia niente (né
	 * perdite né ritardi); se lo supera, senza buffer più grande quei pacchetti
	 * sarebbero stati buttati dal sistema. */
	uint32_t rx_queued;        /* pacchetti letti senza attesa */
	uint32_t rx_run_bytes, rx_run_max, rx_run_max_pkts, rx_run_pkts;
	uint32_t rx_run_win_max;   /* il massimo nella finestra di dw_stream_take_window */
	/* buchi nella ricezione (la radio ferma, per esempio il risparmio energetico
	 * del Wi-Fi): pause fra due pacchetti della console di almeno 30, 50 e 100 ms
	 * e la più lunga, su tutta la sessione. La console manda ~60 frame video e
	 * ~100 pacchetti audio al secondo: di norma la pausa è di pochi ms. */
	uint64_t rx_last_us;
	uint32_t rx_gaps_30ms, rx_gaps_50ms, rx_gaps_100ms, rx_gap_max_us;
	/* tempo trascorso (non CPU in senso stretto: include eventuali
	 * interruzioni) sui pacchetti AV validi: verifica GMAC + decifratura, e
	 * ricevitore (callback on_av: ricostruzione dei frame, FEC, audio), in µs */
	uint64_t us_crypto, us_receiver;
	uint64_t first_video_ms;
	/* messaggi Takion di tipo sconosciuto già scritti nel log (il primo di ogni tipo va
	 * nel registro normale: risposte della console mai viste, per esempio al microfono) */
	uint32_t unknown_types[8];
	unsigned unknown_types_n;
	/* Microfono (dw/mic.h). Tutto del thread dello stream, tranne la coda (produttore: il
	 * thread del microfono) e want (qualunque thread, con dw_stream_mic_enable). Le
	 * opzioni di prova (active_byte, startup_mutes) si impostano dopo dw_stream_start. */
	struct {
		dw_mic_queue q;
		dw_mic_tx tx;
		volatile int want;    /* 1 = l'utente vuole il microfono attivo */
		uint8_t active_byte;  /* terzo byte di MIC_TOGGLE per "attivo" (0 di serie); muto = l'altro */
		bool startup_mutes;   /* prova: due MIC_TOGGLE "muto" all'inizio dello stream, come chiaki-ng
		                       * dopo il SESSION_ID */
		bool startup_done;
		bool connected;       /* MIC_CONNECT già mandato in questa sessione */
		bool active;          /* la PS5 sa che il microfono è attivo */
		bool failed;          /* un messaggio ctrl non è partito: fermo per questa sessione */
		uint32_t packets;     /* pacchetti mandati */
		uint32_t late;        /* frame scartati perché in coda da troppo (thread dello stream fermo) */
		uint32_t muted;       /* frame arrivati col microfono non attivo, scartati */
		uint32_t toggles;     /* MIC_TOGGLE mandati (anche quelli iniziali) */
		uint64_t first_ms;    /* primo pacchetto (dw_time_ms), 0 = nessuno */
		uint64_t us_send;     /* tempo passato a cifrare, firmare e mandare i pacchetti, in µs */
	} mic;
	bool disconnected_by_console;
	char disconnect_reason[96];
	dw_stream_av_cb on_av;
	dw_stream_skip_cb av_skip;
	void *user;
	/* solo durante dw_stream_start_on: annullamento controllato almeno ogni 100 ms */
	bool (*cancel)(void *user);
	void *cancel_user;
	uint8_t rbuf[DW_TAKION_MAX_PKT + 64];
	struct { /* area di lavoro dell'avvio: fuori dallo stack, azzerata dopo l'uso */
		char json[1400];
		char ls[2000];
		uint8_t big[2600];
	} boot;
} dw_stream;

/* --- Funzioni pure (testabili) --- */

/* Launch spec JSON (senza NUL). Ritorna la lunghezza o -1. */
int dw_stream_launch_spec(char *out, size_t cap, const dw_stream_config *cfg,
                          const uint8_t hk[DW_HANDSHAKE_KEY_SIZE]);
/* JSON + NUL messo in XOR col keystream RPCrypt a contatore 0, poi base64. */
int dw_stream_launch_spec_encode(const dw_rpcrypt *crypt, const char *json, size_t json_len, char *out,
                                 size_t cap);
/* TakionMessage BIG. Ritorna la lunghezza o 0. */
size_t dw_stream_build_big(uint8_t *out, size_t cap, const char *session_id, const char *launch_spec_b64,
                           const uint8_t pub[DW_ECDH_PUB_SIZE], const uint8_t sig[32]);

/* CONNECTIONQUALITY: msg = TakionMessage intero (tipo 16). DW_OK con *out pieno (campi
 * assenti a zero, vedi present); DW_ERR_PARSE se malformato o di un altro tipo. */
dw_err dw_stream_parse_conn_quality(const uint8_t *msg, size_t len, dw_conn_quality *out);
/* v x 1e6 come intero (0 se NaN o fuori scala): per scrivere float e double nel
 * registro senza printf in virgola mobile */
long long dw_micro(double v);
/* FEEDBACK_STATE v12 (40 B): payload di 28 B cifrato a key_pos+16, GMAC a key_pos. */
size_t dw_stream_build_feedback_state(dw_gkcrypt *gk, uint64_t key_pos, uint16_t seq,
                                      const uint8_t payload[28], uint8_t out[40]);

/* FEEDBACK_HISTORY: [0]=01 [1..2] numero dell'evento più nuovo [3] eventi - 1
 * [4..7] key_pos [8..11] GMAC, poi gli eventi cifrati a key_pos+16. */
size_t dw_stream_build_feedback_history(dw_gkcrypt *gk, uint64_t key_pos, uint16_t seq, uint8_t count,
                                        const uint8_t *payload, size_t len, uint8_t *out, size_t cap);

/* --- Rete --- */

/* Handshake Takion, BIG, attesa di BANG e STREAMINFO (al massimo timeout_ms).
 * La sessione deve avere il canale ctrl aperto e l'ID di sessione. */
dw_err dw_stream_start(dw_stream *st, dw_session *sess, const dw_stream_config *cfg, dw_stream_av_cb on_av,
                       void *user, int timeout_ms);
/* Fuori casa (passo 6): come dw_stream_start, ma sul socket già aperto dal holepunch del
 * canale DATA, verso l'indirizzo e la porta della PS5 scelti dal punch (non 9296). Il
 * socket resta del chiamante: dw_stream_stop non lo chiude. La sessione può essere su
 * RUDP (dw_session_start_rudp) e deve avere l'ID di sessione; di norma si chiama dopo la
 * conferma 0x34 di "passa allo stream" (qui non controllata). I messaggi di punch da 88
 * byte in ritardo si ignorano. cancel (può essere NULL) si controlla almeno ogni 100 ms
 * durante l'avvio: true = DW_ERR_CANCELLED. */
dw_err dw_stream_start_on(dw_stream *st, dw_session *sess, const dw_stream_config *cfg, dw_stream_av_cb on_av,
                          void *user, int timeout_ms, dw_socket sock, const struct sockaddr_in *peer,
                          bool (*cancel)(void *user), void *cancel_user);
/* Elabora pacchetti e timer per al massimo timeout_ms. DW_ERR_NETWORK se la
 * console chiude lo stream o il canale ctrl. */
dw_err dw_stream_poll(dw_stream *st, int timeout_ms);
/* Nuovo stato del controller: gli eventi dei pulsanti partono subito (un
 * pacchetto di storico ciascuno), lo stato di stick e sensori al più presto
 * (almeno 8 ms tra due invii). Solo dal thread che possiede lo stream. */
dw_err dw_stream_set_controller(dw_stream *st, const dw_controller_state *s);
/* Ripetizioni dello storico ancora da inviare (prima di chiudere, per non
 * lasciare un rilascio senza le sue ripetizioni). */
bool dw_stream_history_pending(const dw_stream *st);
/* Manda un messaggio protobuf affidabile (DATA). */
dw_err dw_stream_send_message(dw_stream *st, uint16_t channel, const uint8_t *msg, size_t len);
/* CORRUPTFRAME{start, end} sul canale 2: frame persi, la console rimanda un
 * frame decodificabile. Le richieste ravvicinate si accorpano in un solo
 * messaggio (al massimo uno ogni 30 ms). */
dw_err dw_stream_send_corrupt(dw_stream *st, uint16_t start, uint16_t end);
/* Unità video (o frame audio) ricevute e perse: alimentano la CONGESTION, con
 * cui la console adatta bitrate e risoluzione. */
void dw_stream_report_units(dw_stream *st, uint32_t received, uint32_t lost);
/* Valori dall'ultima chiamata, poi la finestra riparte (una volta al secondo, per il
 * registro). */
typedef struct {
	uint32_t rtt_min_us, rtt_max_us, rtt_n; /* andata e ritorno dei DATA confermati */
	uint32_t run_max_bytes;                 /* coda più lunga letta di fila (rx_run_max) */
} dw_stream_window;
void dw_stream_take_window(dw_stream *st, dw_stream_window *w);

/* Microfono (dw/mic.h). Da qualunque thread: l'utente lo vuole attivo (true) o muto.
 * Il thread dello stream, quando è arrivato il primo audio della partita, manda
 * MIC_CONNECT (solo la prima volta nella sessione) e MIC_TOGGLE "attivo", poi i frame
 * della coda; tornato a false manda i frame rimasti, MIC_TOGGLE "muto" e da lì niente.
 * Mai chiamata = la PS5 non sa che il microfono esiste. Il lavoro (cifratura, firma,
 * invio) si fa dentro dw_stream_poll solo mentre il thread aspetterebbe la rete, mai
 * subito prima di tornare al chiamante: la lettura dei tasti non aspetta il microfono. */
void dw_stream_mic_enable(dw_stream *st, bool on);
/* Thread del microfono: un frame Opus di 40 byte esatti. false = scartato (misura
 * sbagliata o coda piena). Parte entro il prossimo giro di dw_stream_poll. */
bool dw_stream_mic_push(dw_stream *st, const uint8_t *opus, size_t len);
/* Stato per l'interfaccia (lettura da qualunque thread, valore indicativo). */
dw_mic_state dw_stream_mic_state(const dw_stream *st);
/* DISCONNECT, attesa dell'ACK, chiusura del socket e delle chiavi. */
void dw_stream_stop(dw_stream *st);

#ifdef __cplusplus
}
#endif

#endif /* DW_STREAM_H */
