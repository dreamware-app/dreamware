/* SPDX-License-Identifier: AGPL-3.0-or-later
 * Dreamware — gioco fuori casa: "connetti alla console X via PSN", uguale per dwcli e
 * per la Vita (tappa 2). La sequenza intera, prima orchestrata in pc/psn_rp_cli.c:
 *
 *   accesso (token) -> elenco console -> canale push -> sessione PSN -> candidati locali
 *   (socket + STUN) -> comando remotePlay (accende la PS5 a riposo) -> customData1 ->
 *   holepunch CTRL -> RUDP -> registrazione PSN senza PIN -> sess/init e sess/ctrl ->
 *   SESSION_ID -> holepunch DATA -> "passa allo stream" -> Takion (dw_stream_start_on)
 *
 * poi lo stream lo fa girare il chiamante (dw_stream_poll, input, video, audio) come in
 * casa, e alla fine: GOTO_BED (facoltativo) -> chiusura del canale ctrl -> uscita dalla
 * sessione PSN -> chiusura del canale push.
 *
 * Annullamento: opts.cancel si controlla almeno ogni ~100 ms in tutte le attese (canale
 * push, HTTPS, STUN, holepunch, RUDP, SESSION_ID, avvio di Takion). Restano non
 * interrompibili solo la risoluzione dei nomi (DNS: sulla Vita fino a ~4 s) e la
 * chiusura pulita (dw_psnc_close: limitata a pochi secondi, va fatta comunque).
 *
 * Thread: tutte le funzioni e tutte le callback dal thread che chiama dw_psnc_connect
 * (sulla Vita: pila di almeno 64 KiB, TLS), tranne quelle indicate. Dopo il holepunch
 * DATA, fino a dw_psnc_close, il canale push e la coda dei messaggi della PS5 li serve un
 * thread a parte (thread di servizio): lì girano le chiamate HTTPS bloccanti (RESULT alle
 * OFFER ripetute, rinnovo del token), così il ciclo dello stream non si ferma mai. Il
 * ciclo dello stream legge solo due flag con dw_psnc_poll (costo nullo). Dal thread di
 * servizio si chiamano solo opts.out e opts.tokens.
 *
 * SICUREZZA: nelle righe di diagnosi e nei log mai token, ID account, duid completi,
 * customData1, chiavi, IP pubblici (degli IP privati al massimo i primi due numeri).
 */
#ifndef DW_PSN_CONNECT_H
#define DW_PSN_CONNECT_H

#include "dw/psn_punch.h"
#include "dw/psn_push.h"
#include "dw/regist.h"
#include "dw/rudp.h"
#include "dw/session.h"
#include "dw/stream.h"
#include "dw/thread.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Fase in corso (per l'interfaccia: dw_psnc_phase_name dà un testo semplice). */
typedef enum {
	DW_PSNC_PH_NONE = 0,
	DW_PSNC_PH_LOGIN,      /* token */
	DW_PSNC_PH_FIND,       /* elenco delle console, scelta */
	DW_PSNC_PH_PSN,        /* canale push e sessione PSN */
	DW_PSNC_PH_WAKE,       /* comando remotePlay, attesa della PS5 (customData1) */
	DW_PSNC_PH_WAKE_AGAIN, /* la PS5 non è entrata in 30 s: secondo comando, attesa fino a 60 s */
	DW_PSNC_PH_PUNCH,      /* holepunch CTRL */
	DW_PSNC_PH_REGIST,     /* registrazione PSN */
	DW_PSNC_PH_SESSION,    /* sess/init, sess/ctrl, SESSION_ID */
	DW_PSNC_PH_PUNCH_DATA, /* holepunch DATA */
	DW_PSNC_PH_STREAM,     /* "passa allo stream" e Takion */
	DW_PSNC_PH_PLAYING,    /* stream avviato */
	DW_PSNC_PH_CLOSING,    /* chiusura */
} dw_psnc_phase;

/* Esito (ogni valore avrà un messaggio dell'interfaccia: tappa 3). */
typedef enum {
	DW_PSNC_OK = 0,
	DW_PSNC_CANCELLED,    /* annullato (o domanda di conferma con risposta no) */
	DW_PSNC_AUTH,         /* token assente, rifiutato o rinnovo non riuscito: accesso da rifare */
	DW_PSNC_CLOCK,        /* ora del dispositivo sbagliata (o certificati da aggiornare: vedi log) */
	DW_PSNC_UNREACHABLE,  /* PSN non raggiungibile (DNS, TCP, TLS, rete) */
	DW_PSNC_CERT,         /* certificato di Sony non riconosciuto (aggiornare Dreamware) */
	DW_PSNC_NO_CONSOLE,   /* console non nell'elenco, non PS5, senza Remote Play */
	DW_PSNC_COOLDOWN,     /* il canale push chiede di aspettare (retry_min_s/retry_max_s) */
	DW_PSNC_PSN,          /* altra risposta inattesa di PSN */
	DW_PSNC_NO_ANSWER,    /* la PS5 non ha risposto al comando (customData1 non arrivato) */
	DW_PSNC_PUNCH,        /* holepunch fallito: rete che non permette il collegamento diretto */
	DW_PSNC_REGIST,       /* registrazione PSN rifiutata o fallita */
	DW_PSNC_IN_USE,       /* un'altra sessione Remote Play è attiva */
	DW_PSNC_SESSION,      /* init/ctrl falliti, canale ctrl caduto, SESSION_ID mancante */
	DW_PSNC_STREAM,       /* "passa allo stream" o Takion falliti */
	DW_PSNC_PUSH_LOST,    /* canale push perso */
	DW_PSNC_TERMINATED,   /* la PS5 ha chiuso (TERMINATE o sessione PSN chiusa) */
	DW_PSNC_ERROR,        /* memoria o errore interno */
} dw_psnc_status;

/* Dove fermarsi (le prove di dwcli si fermano prima dello stream). */
typedef enum {
	DW_PSNC_UNTIL_PUNCH = 1, /* holepunch CTRL */
	DW_PSNC_UNTIL_REGIST,    /* registrazione PSN */
	DW_PSNC_UNTIL_CTRL,      /* canale ctrl e SESSION_ID */
	DW_PSNC_UNTIL_STREAM,    /* stream avviato (uso normale) */
} dw_psnc_goal;

typedef struct {
	dw_https *https;            /* configurazione TLS condivisa, del chiamante (Vita: dwtls_new) */
	dw_psn_tokens_fn tokens;    /* token dell'utente (vedi dw/psn_push.h) */
	void *tokens_user;
	const char *console;        /* scelta: ultimi 4 caratteri del DUID o posizione "1".."99" */
	/* oppure, con console NULL, il nome della PS5 (Vita: quello della PS5 registrata in casa;
	 * senza nome uguale vale l'unica PS5 utilizzabile dell'elenco) */
	const char *console_name;
	dw_psnc_goal goal;
	uint64_t t0_ms;             /* origine dei tempi (dw_time_ms); 0 = all'avvio */
	int ctrl_hold_ms;           /* goal CTRL: canale ctrl tenuto vivo dopo il SESSION_ID */
	/* stream (goal STREAM): struttura del chiamante (grande: statica o nello heap) */
	dw_stream *stream;
	dw_stream_config stream_cfg; /* mtu: DW_STREAM_MTU_REMOTE (dw_psnc_opts_default) */
	dw_stream_av_cb on_av;
	void *av_user;
	/* callback (tutte facoltative), con user */
	void *user;
	void (*on_phase)(void *user, dw_psnc_phase phase);
	bool (*cancel)(void *user);
	/* console scelta, prima di ogni comando: false = non procedere (DW_PSNC_CANCELLED) */
	bool (*confirm)(void *user, const dw_psn_console *k);
	/* prima di "passa allo stream" (per esempio per preparare il decoder): false = fermati */
	bool (*before_stream)(void *user);
	/* righe di diagnosi (anche dal thread di servizio); NULL = nel log */
	dw_psn_out_fn out;
	void *out_user;
} dw_psnc_opts;

void dw_psnc_opts_default(dw_psnc_opts *o);

/* Esito e tempi. Tempi "at_*" in ms dall'origine t0, durate "t_*" in ms; -1 = no. */
typedef struct {
	dw_psnc_status status;
	dw_psnc_phase phase;     /* fase in cui si è fermato (o raggiunta) */
	dw_err err;              /* errore del passo fallito */
	uint32_t reason;         /* RP-Application-Reason della PS5, se c'è */
	int retry_min_s, retry_max_s; /* DW_PSNC_COOLDOWN: attesa chiesta da Sony, -1 = non detta */
	bool in_use;             /* la PS5 dice che un'altra sessione è attiva */
	bool declined;           /* confirm ha risposto no */
	int64_t t_access, t_list, t_ws, t_create, t_stun;
	int64_t at_command, at_punch_start, at_punch_end, at_regist_end, at_ctrl_end, at_sid;
	int64_t at_command2;     /* secondo comando remotePlay (-1 = non servito) */
	int wake_commands;       /* comandi remotePlay mandati (1 o 2) */
	int64_t at_data_start, at_data_end, at_switch_sent, at_switch_ok, at_takion_ok, at_first_frame;
	uint32_t switch_ms;      /* da "passa allo stream" alla conferma 0x34 */
	uint32_t takion_ms;      /* avvio di Takion (handshake, BIG/BANG, STREAMINFO) */
	uint32_t first_video_ms; /* dal primo pacchetto Takion al primo pacchetto video */
	uint32_t first_frame_ms; /* dall'avvio di Takion al primo fotogramma (dw_psnc_first_frame) */
	bool cd1_ok, punch_ok, regist_ok, ctrl_ok, data_ok, got_sid, switch_ok, stream_ok;
	bool bed_sent, bed_acked;
} dw_psnc_result;

/* Stato della connessione: grande (~70 KB), nello heap (dw_psnc_new). I campi si leggono
 * per la diagnosi (dwcli); si scrivono solo dal modulo. */
typedef struct dw_psnc {
	dw_psnc_opts o;
	dw_psnc_result r;
	uint64_t t0;
	dw_psn_out out;          /* righe del thread principale */
	dw_psn_out out_svc;      /* righe del thread di servizio */
	dw_psn_account acc;
	bool acc_open;
	dw_psn_console list[DW_PSN_CONSOLES_MAX];
	int n_list, idx;
	const dw_psn_console *k; /* console scelta (dentro list) */
	dw_ws *ws;
	dw_psn_watch w;
	bool have_watch;
	uint64_t opened;         /* apertura del canale push */
	dw_psn_sess_msg sq[DW_PSN_WATCH_QUEUE];
	dw_psn_session sess;     /* identificativi: mai stampati */
	bool session_open;
	uint64_t account;        /* identificativo: mai stampato */
	char account_b64[16];
	struct sockaddr_in stun[4], route;
	int n_stun;
	dw_psn_punch p, pd;      /* holepunch CTRL e DATA */
	bool punch_open, data_open;
	uint8_t data1[16], data2[16], cd1[16]; /* segreti della registrazione PSN */
	dw_rudp ru;
	dw_registration reg;     /* chiavi nuove, solo in memoria */
	dw_session ss;
	bool ctrl_open;
	/* canale dei messaggi di sessione */
	int sent, send_ms_max;
	bool sig_ctrl;           /* canale ctrl aperto: va servito durante le attese */
	bool serve_queue;        /* dopo il punch DATA: OFFER ripetute -> RESULT, TERMINATE */
	volatile int terminated; /* la PS5 ha mandato TERMINATE o la sessione PSN è chiusa */
	int auto_results, late_msgs;
	/* thread di servizio */
	dw_thread *svc;
	volatile int svc_stop, push_lost;
	int https_mode;
	uint64_t t_tk;           /* inizio dell'avvio di Takion (dw_time_ms) */
	uint64_t next_fallback;  /* senza thread di servizio: prossimo servizio da dw_psnc_poll */
	bool closed;
	bool link_lost;          /* la rete è caduta (dw_psnc_link_lost): chiusura senza attese */
} dw_psnc;

dw_psnc *dw_psnc_new(const dw_psnc_opts *o);
/* Esegue la sequenza fino a opts.goal. DW_OK = obiettivo raggiunto (goal STREAM: stream
 * avviato in opts.stream, da far girare con dw_stream_poll); altrimenti c->r.status e
 * c->r.phase dicono dove e perché si è fermato. In ogni caso poi dw_psnc_close. */
dw_err dw_psnc_connect(dw_psnc *c);
/* Durante lo stream, dal suo ciclo (non blocca, costo nullo): DW_PSNC_OK, oppure
 * DW_PSNC_TERMINATED / DW_PSNC_PUSH_LOST (fine della partita) o DW_PSNC_SESSION (canale
 * ctrl chiuso). */
dw_psnc_status dw_psnc_poll(dw_psnc *c);
/* Il chiamante ha ricostruito il primo fotogramma: segna i tempi (r.at_first_frame...). */
void dw_psnc_first_frame(dw_psnc *c);
/* GOTO_BED (PS5 a riposo) con lo stream ancora aperto, come in casa: lo manda e attende
 * la conferma RUDP fino a 2 s servendo lo stream (stream_up) o il solo canale ctrl. Da
 * chiamare prima di dw_stream_stop. Non interrompibile. */
void dw_psnc_goto_bed(dw_psnc *c, bool stream_up);
/* La partita è finita perché la rete è caduta (stream scaduto, hotspot perso): la chiusura
 * salta l'uscita dalla sessione PSN (scade da sola) e l'attesa delle risposte, invece di
 * bloccare il chiamante per secondi su una rete che non risponde. */
void dw_psnc_link_lost(dw_psnc *c);
/* Chiusura pulita (da chiamare sempre dopo dw_psnc_connect, a stream già fermato):
 * ferma il thread di servizio, GOTO_BED se goto_bed e non già mandato (canale ctrl
 * aperto), chiude il canale ctrl, esce dalla sessione PSN e chiude il canale push. Non
 * interrompibile. Di solito meno di 1 s. Al massimo, con la rete che non risponde: uscita
 * dalla sessione 3 s (più DNS e un eventuale rinnovo del token dopo un 401), conferma
 * dell'uscita 3 s, CLOSE del canale push 3 s, GOTO_BED 2 s; con dw_psnc_link_lost quasi
 * niente (GOTO_BED a parte). La fase DW_PSNC_PH_CLOSING arriva a on_phase prima: il
 * chiamante può mostrare "Chiudo il collegamento". */
void dw_psnc_close(dw_psnc *c, bool goto_bed);
/* Righe "Esito per fase" (tempi dall'origine). Solo se il canale push si era aperto. */
void dw_psnc_report(dw_psnc *c);
/* Libera (azzerando chiavi e identificativi). Chiama dw_psnc_close se serve. */
void dw_psnc_free(dw_psnc *c);

/* Attesa della PS5 dopo il comando remotePlay (decisione dell'utente, 2026-12-09: "prova a
 * connettersi per 60 secondi e dopo 30 fa un ri-check"). Se dopo DW_PSNC_WAKE_RESEND_MS dal
 * primo comando la PS5 non è entrata nella sessione, il comando si manda di nuovo (stessa
 * sessione, stessi data1/data2: vale qualunque dei due la PS5 esegua); in tutto si aspetta
 * fino a DW_PSNC_WAKE_TOTAL_MS dal primo. Caso visto: Disconnetti con la PS5 a riposo e
 * subito una partita nuova, il comando arrivato mentre la PS5 andava ancora a riposo. */
#define DW_PSNC_WAKE_RESEND_MS 30000
#define DW_PSNC_WAKE_TOTAL_MS 60000

typedef enum {
	DW_PSNC_WAKE_WAIT,    /* aspetta l'ingresso della PS5 fino a *until_ms (dal primo comando) */
	DW_PSNC_WAKE_RESEND,  /* manda di nuovo il comando, poi chiedi ancora */
	DW_PSNC_WAKE_GIVE_UP, /* tempo finito: la PS5 non ha risposto */
} dw_psnc_wake_step;

/* Funzione pura: elapsed_ms dal primo comando, sent = comandi già mandati (almeno 1). */
dw_psnc_wake_step dw_psnc_wake_plan(uint64_t elapsed_ms, int sent, uint64_t *until_ms);

const char *dw_psnc_phase_name(dw_psnc_phase p);   /* testo semplice per l'interfaccia */
const char *dw_psnc_status_str(dw_psnc_status s);  /* breve, per il log */
/* Esito di una chiamata HTTPS o del token (funzione pura): CLOCK, CERT, UNREACHABLE,
 * CANCELLED, AUTH (401), otherwise = il valore dato. */
dw_psnc_status dw_psnc_status_for(dw_err e, int http_status, dw_psnc_status otherwise);

/* Connessioni PSN in corso nel processo (fra dw_psnc_new e dw_psnc_free): per le prove
 * che cambiano l'ora vista da TLS (tlscheck ora=, dw_clock_set_test_offset). */
int dw_psnc_active(void);

#ifdef __cplusplus
}
#endif

#endif /* DW_PSN_CONNECT_H */
