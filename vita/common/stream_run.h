/* SPDX-License-Identifier: AGPL-3.0-or-later
 * Dreamware — una sessione di gioco sulla Vita: connessione (con risveglio della
 * console; in casa o via PSN), stream, decodifica video in un thread suo, audio e input.
 *
 * È il percorso misurato nell'app di prova, usato così com'è anche dal client:
 * la rete e l'input girano nel thread che chiama dws_run (core 0), la
 * decodifica sul core 1, l'audio sul core 2. Chi chiama riceve gli eventi con
 * le callback (tutte facoltative) e legge lo stato con dws_get_state.
 */
#ifndef DW_VITA_STREAM_RUN_H
#define DW_VITA_STREAM_RUN_H

#include "dw/audio.h"
#include "dw/connect.h"
#include "dw/input.h"
#include "dw/psn_connect.h"
#include "dw/regist.h"
#include "dw/stream.h"
#include "dw/video.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct dws_state {
	const dw_stream *st;
	const dw_video *video;
	const dw_audio *audio;
	uint32_t frames, idr, frame_bytes_max;
	uint32_t dropped;      /* AU scartati perché la coda del decoder era piena */
	bool decoder;          /* decoder preparato (i suoi numeri sono validi) */
	bool threaded;         /* decoder nel suo thread */
	bool audio_on;
	uint64_t t0_ms;        /* inizio dello stream */
	uint64_t elapsed_ms;   /* durata dello stream (alla fine) */
	dw_err err;            /* esito dello stream (DW_OK se chiuso normalmente) */
	bool quit_by_user;     /* read_input ha chiesto di uscire */
	bool via_psn;          /* partita fuori casa (dws_config.psn) */
	dw_psnc_result psn;    /* via_psn: esito, fase e tempi della connessione PSN */
	bool psn_terminated;   /* via_psn: la partita è finita perché la PS5 ha chiuso la sessione PSN */
	/* ultimo secondo (per on_second): andata e ritorno min/max, coda più lunga letta di fila */
	dw_stream_window win;
	/* GOTO_BED a fine partita: mandato; confermato = in casa la risposta 0x8050 della console
	 * con codice 0 o la chiusura dello stream da parte sua, entro 1,5 s (la sola chiusura del
	 * canale ctrl non conta), via PSN la conferma su RUDP */
	bool bed_sent, bed_confirmed;
	bool standby_lost; /* la partita è caduta con uno standby: al risveglio la rete o la PS5 non c'erano più */
} dws_state;

typedef struct {
	/* video */
	bool video;     /* decodifica e schermo */
	bool sync;      /* decodifica nel thread della rete (vecchio modo) */
	bool low_delay, vsync, pts, aud, yuv, pull;
	int pull_max; /* AU vuoti al massimo dopo ogni AU (0 = 1) */
	int pull_backoff; /* AU senza pull dopo un pull vuoto (<0 = 30, di serie) */
	bool flip_early, decmem_cdram, trace; /* esperimenti sulla latenza del decoder */
	bool rp_mode; /* configurazione 2 + low-delay 6 (dwv_config.rp_mode) */
	int bitrate_kbps; /* bitrate chiesto alla console (bwKbpsSent), 0 = di serie */
	int rcvbuf;       /* buffer di ricezione (dw_stream_config.rcvbuf): 0 = il più grande, < 0 = di serie */
	/* prova "mtu N": MTU della launch spec e dei nostri invii, in casa e via PSN, se è un
	 * valore accettato (dw_stream_mtu_test_ok); 0 = di serie (DW_STREAM_MTU_HOME in casa,
	 * DW_STREAM_MTU_REMOTE via PSN) */
	int mtu;
	/* in casa: console messa a riposo da noi da poco, sulla stessa rete (dw_connect_opts.
	 * wake_blind): sveglia anche se non risponde, per wake_timeout_ms (0 = 25 s di serie) */
	bool wake_blind;
	unsigned wake_timeout_ms;
	int refs, dfb;  /* > 0: riferimenti del decoder e SPS riscritto */
	/* audio e input */
	bool audio;
	int audio_target; /* frame audio in coda all'avvio */
	bool input;
	int seconds;      /* durata massima, 0 = senza limite */
	void *restore_fb; /* framebuffer da rimettere sullo schermo quando il decoder si ferma */

	void *user;
	/* interrompe la connessione o lo stream */
	bool (*should_stop)(void *user);
	void (*on_connected)(void *user, const dw_connect_result *r);
	void (*on_streaming)(void *user, const dw_stream *st);
	/* una volta al secondo durante lo stream */
	void (*on_second)(void *user, const dws_state *s);
	/* ogni access unit, con SPS+PPS da anteporre al primo IDR (per le prove) */
	void (*on_au)(void *user, const uint8_t *hdr, size_t hlen, const uint8_t *au, size_t len, bool idr);
	/* stato del controller ogni 8 ms; NULL = tasti della Vita (input_vita).
	 * false = chiudere la sessione */
	bool (*read_input)(void *user, dw_controller_state *s);
	/* fine del gioco, prima di fermare audio e decoder (il client chiude il menu
	 * e smappa i buffer del video dalla GPU prima che vengano liberati) */
	void (*before_teardown)(void *user);
	/* Standby in arrivo o in corso: true da quando il sistema lo annuncia fino al risveglio. Finché è true il ciclo non
	 * tocca la rete; al risveglio un thread a parte prova i socket e, se non rispondono subito, la partita finisce con
	 * DW_ERR_NETWORK senza restare ferma ad aspettare il Wi-Fi. NULL = mai. Chiamata a ogni giro. */
	bool (*suspended)(void *user);
	/* A ciclo finito: true = chi ha chiamato l'ha fermato perché la PS5 non manda più niente. La partita finisce con
	 * DW_ERR_NETWORK e la chiusura non aspetta una rete che non c'è. NULL = mai. */
	bool (*lost)(void *user);
	/* Subito dopo before_teardown. true = la chiusura (rete, sessione, audio, decoder) va in un altro
	 * thread e intanto qui, nel thread di chi ha chiamato dws_run, gira closing_tick: l'interfaccia
	 * risponde anche se la rete è sparita (schermata di blocco dopo uno standby). NULL o false = come
	 * sempre. on_psn_phase(DW_PSNC_PH_CLOSING) arriva allora da quel thread: lì non si disegna. */
	bool (*closing_behind)(void *user);
	void (*closing_tick)(void *user);
	/* fine del gioco chiesta dall'utente: true = mettere la console in riposo
	 * (GOTO_BED sul canale ctrl) prima di chiudere. NULL = mai. */
	bool (*goto_bed)(void *user);

	/* Gioco fuori casa (tappa 2): "via PSN". Non NULL = connessione con la sequenza del
	 * core (dw/psn_connect.h) al posto di dw_connect + dw_stream_start; poi stream,
	 * video, audio e input come in casa. Struttura preparata con dw_psnc_opts_default
	 * (stream_cfg con l'MTU fuori casa); se ne usano https (una sola
	 * dwtls_new condivisa), tokens, console, stream_cfg (bitrate da bitrate_kbps qui
	 * sopra) e out; goal, stream, on_av, cancel (= should_stop), before_stream e user li
	 * imposta dws_run. Chiamare dws_run dal thread principale (should_stop, che sul client
	 * disegna l'interfaccia, gira dentro le letture TLS sulla stessa pila: 64 KiB non
	 * bastano a tutti e due). La chiusura (uscita dalla sessione PSN) di solito sta sotto
	 * 1 s; con la rete che non risponde fino a ~10 s (dw_psnc_close), quasi niente se lo
	 * stream è finito per la rete persa (dw_psnc_link_lost). Prima on_psn_phase riceve
	 * DW_PSNC_PH_CLOSING: il client mostra "Chiudo il collegamento". */
	const dw_psnc_opts *psn;
	/* via PSN: fase in corso, per l'interfaccia (dw_psnc_phase_name). */
	void (*on_psn_phase)(void *user, dw_psnc_phase phase);
} dws_config;

void dws_config_default(dws_config *c);
/* Ritorna quando la sessione finisce (durata, should_stop, read_input o errore).
 * r (facoltativo) riceve l'esito della connessione (via PSN: DW_CONNECT_OK,
 * DW_CONNECT_CANCELLED o DW_CONNECT_SESSION; il dettaglio in dws_get_state()->psn).
 * reg può essere NULL via PSN (la registrazione PSN nasce in memoria a ogni partita). */
dw_err dws_run(const dw_registration *reg, const dws_config *cfg, dw_connect_result *r);
/* Pacchetti video arrivati nella partita in corso, anche quelli buttati senza decifrarli */
uint32_t dws_video_packets(void);
/* Stato della sessione in corso o dell'ultima (valido anche dopo la fine). */
const dws_state *dws_get_state(void);

#endif
