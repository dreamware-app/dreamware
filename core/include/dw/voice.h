/* SPDX-License-Identifier: AGPL-3.0-or-later
 * Dreamware — pulizia della voce del microfono prima di Opus (parte pura, senza Vita).
 *
 * Catena per ogni frame di 10 ms a 16 kHz (160 campioni), passi 4 di
 * research_notes/Microfono/proposta.md e §4.1 di rumore_eco.md:
 *  1. filtro passa-alto (biquad di Butterworth, ~100 Hz) contro rombo e colpi;
 *  2. guadagno fisso (il volume del microfono della Vita non si regola);
 *  3. gate: si apre quando il livello del frame supera di open_above_db il rumore di
 *     fondo (minimo dei livelli degli ultimi ~3 s, che segue anche le pause fra le
 *     parole; il silenzio digitale, zeri esatti, non conta), mai sotto open_min_dbfs; si
 *     chiude open_above_db - hyst_db più in basso, dopo una tenuta di hold_ms;
 *     all'apertura si recuperano i preroll frame precedenti,
 *     così l'inizio della parola non si perde; alla chiusura l'ultimo frame sfuma a zero;
 *  4. limitatore di picco senza anticipo (nessun ritardo): attacco immediato, ritorno
 *     morbido, mai oltre ceiling.
 * A gate chiuso non esce niente: niente codifica e niente invio (batteria e niente
 * rumore in chat). Nessun ritardo aggiunto oltre ai 10 ms del frame; il recupero
 * dell'inizio della parola manda insieme al primo frame i preroll precedenti (20 ms di
 * serie): è il minimo per non tagliare le parole.
 *
 * Più dw_up3: da 16 a 48 kHz (interpolazione polifase con sinc finestrato, ~0,5 ms di
 * ritardo), per l'encoder Opus a 48 kHz come chiaki-ng.
 *
 * Soglia del microfono scelta dall'utente (menu principale e menu in gioco): livello 1..10
 * = soglia assoluta minima d'apertura (open_min_dbfs) a passi da 5 dB, da -60 a -15 dBFS;
 * il livello 5 (-40 dBFS) è quello di serie (dal 2026-12-10; prima 3, -50). La parte adattiva resta: l'apertura è sempre
 * max(rumore di fondo + open_above_db, soglia del livello). Si cambia dal vivo
 * (dw_voice_set_open_min): vale dal frame dopo, gate e stima del rumore restano com'erano.
 * Per la barra del livello: meter_db, il picco del livello che scende piano, open_db, la soglia
 * d'apertura vera dell'ultimo frame (quella del livello o, col rumore alto, quella adattiva), e
 * dw_voice_meter_pack per passarli con un solo intero a un altro thread, senza lock.
 *
 * Statistiche per il registro: dw_voice_tally (totali della partita, anche dopo un riavvio del
 * gate) e dw_voice_second (la riga "stats: microfono ..." una volta al secondo).
 */
#ifndef DW_VOICE_H
#define DW_VOICE_H

#include "dw/common.h"

#ifdef __cplusplus
extern "C" {
#endif

#define DW_VOICE_RATE 16000
#define DW_VOICE_FRAME 160 /* 10 ms a 16 kHz */
#define DW_VOICE_PREROLL_MAX 4
#define DW_VOICE_NOISE_SLOTS 15 /* finestre da 200 ms: ~3 s di memoria del rumore di fondo */

/* soglia del microfono scelta dall'utente */
#define DW_VOICE_THR_LEVELS 10
#define DW_VOICE_THR_DEFAULT 5   /* -40 dBFS: la soglia di serie (open_min_dbfs) */
#define DW_VOICE_THR_STEP_DB 5.0f
#define DW_VOICE_THR_BASE_DB (-65.0f) /* livello N = DW_VOICE_THR_BASE_DB + 5 * N */

/* barra del livello: il picco scende di tanto a ogni frame da 10 ms (30 dB/s) */
#define DW_VOICE_METER_FALL_DB 0.3f
#define DW_VOICE_METER_FLOOR_DB (-120.0f)

typedef struct {
	float gain;          /* guadagno fisso, lineare (2 = +6 dB) */
	float hpf_hz;        /* taglio del passa-alto (0 = niente filtro) */
	float open_above_db; /* apertura: dB sopra il rumore di fondo */
	float open_min_dbfs; /* apertura: mai sotto questa soglia assoluta */
	float hyst_db;       /* chiusura: dB sotto la soglia di apertura */
	unsigned hold_ms;    /* tenuta dopo l'ultimo frame sopra la soglia di chiusura */
	unsigned preroll;    /* frame recuperati all'apertura (0..DW_VOICE_PREROLL_MAX) */
	float ceiling;       /* limitatore: picco massimo (0..1 del fondo scala) */
	float release_ms;    /* limitatore: tempo di ritorno */
} dw_voice_cfg;

/* Frame da codificare (gate aperto), in ordine. reset = primo frame di un tratto di voce:
 * l'encoder va azzerato prima di questo frame (riparte pulito dopo un silenzio). */
typedef void (*dw_voice_frame_cb)(void *user, const int16_t pcm[DW_VOICE_FRAME], bool reset);

typedef struct {
	dw_voice_cfg cfg;
	float b0, b1, b2, a1, a2;  /* passa-alto */
	float x1, x2, y1, y2;
	float lim_env, lim_rel;    /* limitatore */
	float noise_db;            /* rumore di fondo stimato */
	float slot_min[DW_VOICE_NOISE_SLOTS];
	float cur_min;
	unsigned slot_pos, slot_frames;
	bool open;
	unsigned hold_frames, hold_left;
	int16_t frame[DW_VOICE_FRAME];
	unsigned fill;
	int16_t pre[DW_VOICE_PREROLL_MAX][DW_VOICE_FRAME];
	unsigned pre_n, pre_head;
	float level_db;            /* livello dell'ultimo frame (dopo filtro e guadagno) */
	float meter_db;            /* picco di level_db che scende di DW_VOICE_METER_FALL_DB a frame */
	float open_db;             /* soglia d'apertura dell'ultimo frame: max(noise_db + open_above_db,
	                            * open_min_dbfs), quella che il gate confronta davvero */
	/* statistiche */
	uint32_t frames;           /* frame analizzati */
	uint32_t frames_open;      /* frame mandati a cb (recuperati compresi) */
	uint32_t opens;            /* aperture del gate */
	uint32_t limited;          /* campioni ridotti dal limitatore */
} dw_voice;

void dw_voice_cfg_default(dw_voice_cfg *c);
void dw_voice_init(dw_voice *v, const dw_voice_cfg *c);
/* n campioni a 16 kHz, blocchi di qualunque misura (sulla Vita 256 = 16 ms). Per ogni
 * frame da mandare chiama cb. Ritorna i frame mandati. */
unsigned dw_voice_feed(dw_voice *v, const int16_t *in, unsigned n, dw_voice_frame_cb cb, void *user);

/* --- soglia del microfono scelta dall'utente --- */
/* livello riportato in 1..DW_VOICE_THR_LEVELS (sotto 1 = 1, sopra 10 = 10) */
int dw_voice_thr_level_clamp(int level);
/* livello -> soglia assoluta minima d'apertura in dBFS: -65 + 5 * livello (1 = -60,
 * 3 = -50 di serie, 10 = -15); fuori intervallo come dw_voice_thr_level_clamp */
float dw_voice_thr_level_dbfs(int level);
/* dBFS -> posizione sulla scala dei livelli (0..10, limitata): il livello N sta a N.
 * Per disegnare il livello della voce sulla stessa barra della soglia. */
float dw_voice_thr_scale(float dbfs);
/* Cambio dal vivo della soglia assoluta minima d'apertura su un dw_voice già avviato: vale
 * dal prossimo frame; gate aperto o chiuso, tenuta, frame recuperati, rumore di fondo,
 * filtro, limitatore e statistiche restano com'erano (niente da azzerare). */
void dw_voice_set_open_min(dw_voice *v, float dbfs);

/* --- barra del livello fra due thread --- */
/* Picco, gate aperto e soglia d'apertura vera (open_db) dello stesso frame in un intero da
 * scrivere e leggere in un colpo solo (un solo scrittore): picco e soglia in dBFS, limitati a
 * DW_VOICE_METER_FLOOR_DB..0, in decimi di dB. 0 = niente da mostrare. */
int dw_voice_meter_pack(float db, bool open, float thr_db);
/* false con 0 (niente da mostrare: picco e soglia a DW_VOICE_METER_FLOOR_DB, gate chiuso) */
bool dw_voice_meter_unpack(int w, float *db, bool *open, float *thr_db);

/* --- statistiche del microfono nella partita (riga del secondo del registro) ---
 * I contatori di dw_voice (frames, frames_open, opens) ripartono da zero a ogni dw_voice_init:
 * chi riavvia il gate nella stessa partita li somma a quelli degli avvii prima
 * (dw_voice_tally_gate), come i frame codificati e i pacchetti, che sono già totali. La riga
 * del secondo fa le differenze fra due di questi totali: così non attraversano mai due avvii
 * e il "gate aperto %" ha senso (prima, dopo un riavvio, la sottrazione girava: 100% sul
 * silenzio). */
typedef struct {
	uint32_t packets;     /* pacchetti mandati alla PS5 */
	uint32_t frames;      /* frame analizzati dal gate */
	uint32_t frames_open; /* frame passati col gate aperto (recuperati compresi) */
	uint32_t opens;       /* aperture del gate */
	uint32_t encoded;     /* frame codificati */
	uint64_t enc_us;      /* tempo di Opus in tutto, µs */
} dw_voice_tally;

/* Totali della partita durante un avvio del gate: in *t frames, frames_open e opens diventano
 * quelli di *base (i totali letti prima di dw_voice_init di questo avvio) più quelli di v; il
 * resto di *t non cambia. t e base distinti. */
void dw_voice_tally_gate(dw_voice_tally *t, const dw_voice_tally *base, const dw_voice *v);

typedef struct {
	uint32_t packets;    /* pacchetti mandati dall'ultima riga */
	uint32_t encoded;    /* frame codificati dall'ultima riga */
	unsigned open_pct;   /* frame col gate aperto su quelli analizzati, 0..100 */
	unsigned enc_us_avg; /* tempo medio di Opus per frame codificato */
} dw_voice_line;

/* Riga del secondo: differenze fra now e *last (i totali dell'ultima riga scritta). La riga va
 * scritta (true, *out pieno e *last = *now) col microfono acceso o il thread vivo (on), oppure
 * se dall'ultima riga c'è qualcosa di nuovo: la coda dopo lo spegnimento, che altrimenti
 * finirebbe nella prima riga dell'avvio dopo. Altrimenti false, *last com'era. Spento e
 * riacceso fra due righe (stesso secondo, o riavvio da micset): la riga dopo comprende la fine
 * del vecchio avvio e l'inizio del nuovo. */
bool dw_voice_second(dw_voice_tally *last, const dw_voice_tally *now, bool on, dw_voice_line *out);

/* --- da 16 a 48 kHz --- */
#define DW_UP3_TAPS 16 /* per fase: 48 coefficienti a 48 kHz */
typedef struct {
	float h[3][DW_UP3_TAPS];
	float hist[DW_UP3_TAPS]; /* ultimi campioni d'ingresso, il più recente in [0] */
} dw_up3;

void dw_up3_init(dw_up3 *u);
void dw_up3_reset(dw_up3 *u); /* storia a zero (nuovo tratto di voce) */
/* n campioni a 16 kHz -> 3n a 48 kHz */
void dw_up3_run(dw_up3 *u, const int16_t *in, unsigned n, int16_t *out);

#ifdef __cplusplus
}
#endif

#endif /* DW_VOICE_H */
