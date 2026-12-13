/* SPDX-License-Identifier: AGPL-3.0-or-later
 * Dreamware — microfono della Vita verso la PS5 (passi 3 e 4 di
 * research_notes/Microfono/proposta.md).
 *
 * Un thread suo ("dw_mic", core 2 con l'audio, priorità 170: più bassa di audio e
 * decoder, 64, e anche del thread principale della rete e dei tasti, 160), che esiste
 * solo col microfono acceso e in partita:
 *  - legge la porta VOICE di sceAudioIn a 16 kHz, blocchi da 256 campioni (16 ms; lettura
 *    bloccante, niente attese attive);
 *  - pulisce la voce (dw/voice.h: passa-alto, guadagno fisso, gate con tenuta e recupero
 *    dell'inizio delle parole, limitatore); a gate chiuso niente codifica e niente invio;
 *  - codifica in Opus solo CELT, CBR 32 kbit/s, frame da 10 ms: 40 byte esatti (quelli di
 *    altra misura si scartano); di serie 16 kHz mono, il formato della porta VOICE (la PS5
 *    lo accetta, provato dal PC il 2026-12-09; 48 kHz stereo come chiaki-ng resta con micset),
 *    complessità 10 (scelta dall'utente all'ascolto il 2026-12-09: ~1,9 ms per frame da 10 ms
 *    a 333 MHz, circa il 19% del core 2, solo a gate aperto; la 6 costava 1,24 ms);
 *  - consegna i frame al core (dw_stream_mic_push): li firma e manda il thread dello
 *    stream, nel tempo in cui aspetterebbe la rete;
 *  - il volume del gioco non lo tocca mai (niente abbassamento mentre si parla, decisione
 *    dell'utente del 2026-12-09): contro il gioco che rientra nel microfono interno ci sono
 *    solo gate e soglia;
 *  - soglia scelta dall'utente (dwm_set_threshold, livello 1..10 di dw/voice.h): il thread la
 *    rilegge a ogni blocco da un int, vale dal frame dopo senza ripartire (niente pause,
 *    encoder e gate come prima); a ogni blocco scrive in un int il livello e la soglia
 *    d'apertura vera per la barra del menu in gioco (dwm_get_meter). Nessun lock fra i thread.
 * Microfono spento = nessun thread, nessuna porta aperta, il core non ne sa niente.
 * Lo stato verso la PS5 (MIC_CONNECT dopo il primo audio, MIC_TOGGLE) lo gestisce il core.
 *
 * Tutte le funzioni dwm_* (tranne dwm_get_stats, dwm_get_meter e dwm_take_event, da
 * qualunque thread) si chiamano dal thread dello stream: dws_run le chiama da sé (dwm_tick a
 * ogni giro); fuori dal gioco dal thread principale (lo stesso che poi fa girare dws_run).
 */
#ifndef DW_VITA_MIC_VITA_H
#define DW_VITA_MIC_VITA_H

#include "dw/stream.h"
#include "dw/voice.h"

#include <stdbool.h>
#include <stdint.h>

/* complessità di Opus di serie (anche quella data a un valore fuori da 0..10) */
#define DWM_COMPLEXITY_DEFAULT 10

typedef struct {
	int rate;       /* frequenza dell'encoder: 16000 (di serie) o 48000 (come chiaki-ng) */
	int channels;   /* 1 (di serie) o 2 (come chiaki-ng) */
	int complexity; /* 0..10, di serie DWM_COMPLEXITY_DEFAULT (micset cx=N per le prove) */
	int active_byte; /* terzo byte di MIC_TOGGLE per "attivo" (0 come chiaki-ng; la prova dal PC decide) */
	dw_voice_cfg voice;
} dwm_config;

/* via d'ingresso (sceAudioInGetInput) */
enum { DWM_ROUTE_UNKNOWN = -2, DWM_ROUTE_NONE = -1, DWM_ROUTE_INTERNAL = 0, DWM_ROUTE_HEADSET = 1,
       DWM_ROUTE_BLUETOOTH = 0x10 };

typedef struct {
	bool running;           /* thread vivo */
	bool ready;             /* porta aperta ed encoder pronto */
	bool failed;            /* non è partito, o fermato da troppi errori di lettura */
	int last_error;         /* ultimo codice d'errore (porta, encoder, lettura) */
	int route;              /* DWM_ROUTE_* */
	bool headphones;        /* bit SCE_CTRL_HEADPHONE visto (se il sistema lo dà alle app) */
	int sys_mute;           /* sceAudioInGetStatus(MUTE) all'apertura: 1 = microfono di sistema muto */
	/* contatori: totali della partita, sommati su tutti gli avvii del thread (dwm_reset_stats
	 * li azzera); gate e stima del rumore invece ripartono da zero a ogni avvio */
	uint32_t starts;        /* avvii del thread */
	uint32_t blocks;        /* blocchi da 256 campioni letti */
	uint32_t frames;        /* frame da 10 ms analizzati */
	uint32_t frames_open;   /* frame col gate aperto (passati all'encoder, recuperati compresi) */
	uint32_t opens;         /* aperture del gate */
	uint32_t encoded;       /* frame codificati di 40 byte e consegnati */
	uint32_t bad_size;      /* uscite di Opus non di 40 byte (scartate) */
	uint32_t refused;       /* frame rifiutati dalla coda del core (piena) */
	uint32_t in_errors;     /* letture fallite */
	uint64_t enc_us_total;  /* tempo di Opus (frame codificati) */
	uint32_t enc_us_max;
	uint64_t dsp_us_total;  /* tempo della pulizia (tutti i blocchi) */
	float level_db, noise_db; /* ultimo frame e rumore di fondo stimato */
} dwm_stats;

enum { DWM_EV_NONE = 0, DWM_EV_READY, DWM_EV_FAILED };

void dwm_config_default(dwm_config *c);
void dwm_get_config(dwm_config *c);
/* Nuova configurazione: un thread in corso riparte con questa (poche decine di ms) se cambia
 * qualcosa oltre alla soglia minima d'apertura (voice.open_min_dbfs), che vale dal frame dopo
 * senza ripartire; uguale a quella di prima: niente ripartenza. */
void dwm_set_config(const dwm_config *c);
/* Soglia del microfono scelta dall'utente, livello 1..10 (fuori intervallo riportato
 * dentro): soglia minima d'apertura dw_voice_thr_level_dbfs(level), dal vivo. */
void dwm_set_threshold(int level);
/* Livello per la barra del menu in gioco: picco della voce che scende piano (dBFS, dopo
 * filtro e guadagno, come la soglia), gate aperto e soglia d'apertura vera dello stesso frame
 * (quella del livello o, col rumore di fondo alto, quella adattiva più su). false = microfono
 * fermo o non pronto. */
bool dwm_get_meter(float *db, bool *open, float *thr_db);
/* L'utente vuole il microfono acceso (true) o spento. Riaccenderlo dopo un errore riprova. */
void dwm_request(bool on);
bool dwm_requested(void);
/* Thread dello stream, a ogni giro: avvia o ferma il thread, accende o spegne il core; se
 * il core dà il microfono per guasto (DW_MIC_FAILED) ferma il thread e lo segnala. */
void dwm_tick(dw_stream *st);
/* Fine della partita: ferma il thread e attende che abbia chiuso porta ed encoder. */
void dwm_stop(dw_stream *st);
/* Statistiche (copia senza lock: ogni campo ha un solo scrittore). */
dwm_stats dwm_get_stats(void);
/* Inizio della partita: azzera statistiche, guasto e avviso in sospeso (si riprova una
 * volta a partita se l'utente lo vuole acceso). */
void dwm_reset_stats(void);
/* Evento per l'interfaccia (pronto, non disponibile), una volta sola. */
int dwm_take_event(void);
const char *dwm_route_name(int route);
#if DW_STRUMENTI
/* Prova dal PC: tempo di Opus (e della pulizia) per frame, per formato e complessità,
 * nel thread che chiama; mhz > 0: processore a quella frequenza durante la prova, poi
 * com'era. Risultati nel log. */
void dwm_bench(int frames, int mhz);
/* Prova dal PC: via d'ingresso e cuffie adesso (senza aprire la porta). */
void dwm_probe_route(int *route, bool *headphones);
/* Prove dal PC, fuori dal gioco (passo 2 della proposta), nel thread che chiama:
 *  - dwm_probe_ports: quali porte di sceAudioIn si aprono e con che codice (VOICE 16 kHz
 *    da 256 e 512, RAW 16 kHz/256 e 48 kHz/768, più due misure che dovrebbero essere
 *    rifiutate), con qualche lettura per porta (tempi e livello);
 *  - dwm_record: registra secs secondi (1..10) dalla porta VOICE 16 kHz (raw48: RAW
 *    48 kHz) in un WAV e scrive nel log livelli, rumore di fondo e, per VOICE, cosa farebbe
 *    il gate con la configurazione attuale. Ferma il chiamante per tutta la registrazione. */
void dwm_probe_ports(void);
void dwm_record(int secs, bool raw48, const char *path);
#endif

#endif
