/* SPDX-License-Identifier: AGPL-3.0-or-later
 * Dreamware — riproduzione dell'audio di gioco, parte pura (senza Vita): coda dei frame
 * Opus, decisioni del prelievo, raccordi (dissolvenze e rampe) e contatori. La decodifica,
 * il lock della coda e l'orologio arrivano da fuori (dw_aplay_io): sulla Vita libopus,
 * sceKernelLwMutex e dw_time_us (vita/common/audio_vita.c), sul PC i test con PCM
 * sintetico (core/tests/test_aplay.c).
 *
 * Modello a prelievo: il thread di rete accoda i frame (dw_aplay_push); il thread audio
 * prepara un blocco da DW_APLAY_GRAIN campioni alla volta (dw_aplay_block) e preleva un
 * frame quando i campioni decodificati finiscono. Frame mancante: PLC del decoder; dopo
 * DW_APLAY_SILENCE_AFTER frame mascherati di fila, silenzio e ripartenza riempiendo la coda.
 * Ritardo: si parte con "target" frame in coda; i frame il cui posto è già stato mascherato
 * (stale) si scartano; una raffica (coda oltre target + DW_APLAY_BURST_EXTRA) torna subito a
 * target; se in un secondo intero (DW_APLAY_WINDOW prelievi) la coda non scende mai sotto
 * target + 1, si scarta un frame (deriva).
 *
 * Due modi (comando di prova "audiomodo"), da un prelievo all'altro senza fermare niente:
 *  - DW_APLAY_MODE_OLD (0): come fino al 2026-12-10. Dei frame stale veri se ne tiene uno
 *    se la coda è corta (target + 1 o meno) e si suona in ritardo; gli scarti tolgono 10 ms
 *    di audio senza raccordo; dopo il 10° PLC silenzio netto e ripartenza netta.
 *  - DW_APLAY_MODE_NEW (1, di serie):
 *    . Frame stale: dopo una pausa del Wi-Fi si scartano (tenerli è ritardo aggiunto: il
 *      frame dopo è già in orario). Si tiene un frame stale solo se il ritardo è cronico:
 *      un altro prelievo con un solo frame stale (non una pausa, che ne porta diversi) entro
 *      DW_APLAY_CHRONIC prelievi. Succede quando la rete rallenta e resta così o quando
 *      l'orologio della PSVITA va più in fretta di quello della PS5: senza tenerne uno il
 *      margine non tornerebbe più e i frame arriverebbero tutti tardi. Si tiene il più
 *      nuovo dei frame stale, con al massimo target frame dietro (il modo 0 tiene il più
 *      vecchio): il margine sale del minimo che serve.
 *    . Mai dietro al modo 0: dentro gira un modo 0 "ombra" (stesse decisioni del modo 0 sui
 *      numeri dei frame, senza dati né decoder, sugli stessi arrivi e blocchi). Un frame che
 *      il modo 0 avrebbe già cominciato prima di adesso non si suona più: si toglie (con la
 *      dissolvenza, se era D). Se è l'ultimo cominciato dal modo 0, meno di un frame fa, si
 *      suona dal punto in cui è arrivato il modo 0, saltando i primi campioni (dissolvenza
 *      dal suo inizio se prima c'era audio): così i posti tornano allineati a quelli del
 *      modo 0 invece di perdere 10 ms di margine. Copre i casi in cui il modo 1 per conto suo
 *      resterebbe indietro (la raffica che il modo 0 taglia e il modo 1 no, un silenzio con
 *      ripartenza solo nel modo 1, la griglia dei posti sfasata dopo una ripartenza o un
 *      cambio di modo). L'ombra non sa dei pacchetti che libopus rifiuta (li conta veri).
 *    . Dissolvenze: il frame in orario in testa alla coda (D) si decodifica in anticipo
 *      nell'ultimo blocco senza decodifiche prima del prelievo, in un buffer suo: al
 *      prelievo o lo si suona (nessuna decodifica in quel blocco) o, se le regole lo
 *      scartano (deriva, raffica in orario, ombra), il frame dopo (N) parte con una
 *      dissolvenza dall'inizio di D: pend[i] = D[i]·(1−w) + N[i]·w,
 *      w = sin²(π/2·(i+0.5)/DW_APLAY_XFADE), ad ampiezza costante (con D e N scorrelati
 *      l'energia cala un po' a metà, in media 1,5 dB per 2-3 ms). N parte allo stesso
 *      campione d'uscita di prima e le decisioni sono le stesse: nessun ritardo. Mai due
 *      decodifiche nello stesso blocco. Quando un frame stale potrebbe essere tenuto (entro
 *      DW_APLAY_CHRONIC prelievi da un episodio) D non si decodifica in anticipo: il decoder
 *      vedrebbe D prima del frame tenuto.
 *    . Silenzi morbidi: discesa a coseno sul 10° PLC di fila e salita di DW_APLAY_FADE_IN
 *      campioni sul primo audio dopo silenzio, ripartenza o avvio: solo sui campioni del
 *      posto corrente, ritardo zero. Mai un reset del decoder (dopo OPUS_RESET_STATE il primo
 *      frame vero può esplodere). Alla ripartenza (e all'avvio) si parte con target frame,
 *      non con tutta la coda: prima si suonava il più vecchio di fino a target + 4 frame.
 *
 * Contatori (dw_aplay_stats): quelli di prima, più tenuti in ritardo, scarti con dissolvenza
 * e secchi, raffica divisa fra frame mascherati e in orario, tolti per non restare dietro al
 * modo 0, passaggi da PLC a vero e da PLC a silenzio, gradini (dw_aplay_step), età al
 * prelievo (adesso − arrivo dei frame veri suonati: istogramma a fasce di
 * DW_APLAY_AGE_BIN_US, dw_aplay_age_pct) e deriva fra gli orologi (dw_aplay_drift_ppm).
 */
#ifndef DW_APLAY_H
#define DW_APLAY_H

#include "dw/common.h"

#ifdef __cplusplus
extern "C" {
#endif

#define DW_APLAY_SLOTS 16
#define DW_APLAY_SLOT_SIZE 256   /* i frame audio della PS5 sono al massimo di 255 byte */
#define DW_APLAY_GRAIN 192       /* campioni per blocco d'uscita (4 ms a 48 kHz) */
#define DW_APLAY_MAX_FRAME 960   /* campioni per frame Opus accettati (20 ms) */
#define DW_APLAY_BURST_EXTRA 4   /* coda oltre target + 4: arrivati a raffica, si torna a target */
#define DW_APLAY_WINDOW 100      /* prelievi (1 s): se la coda non scende mai sotto target + 1, uno in meno */
#define DW_APLAY_SILENCE_AFTER 10 /* frame mascherati di fila (100 ms) dopo i quali si dà silenzio */
/* frame indietro da cui è una numerazione nuova, non un ritardo: il ricevitore (dw/audio.h)
 * lascia passare solo salti all'indietro di oltre DW_AUDIO_MAX_CONCEAL frame, mentre un frame
 * stale vero è al massimo ~11 posti indietro (dopo 11 posti mancanti si riparte da capo) */
#define DW_APLAY_STALE_RANGE 26  /* DW_AUDIO_MAX_CONCEAL + 1 */
#define DW_APLAY_CHRONIC 200     /* prelievi (2 s): due episodi con un solo frame stale = ritardo cronico */
#define DW_APLAY_TARGET_MAX 6
#define DW_APLAY_XFADE 240       /* dissolvenza sugli scarti: 5 ms */
#define DW_APLAY_FADE_IN 240     /* salita dopo silenzio, ripartenza o avvio: 5 ms */
#define DW_APLAY_STEP_CTX 16     /* campioni prima e dopo un confine di frame per i gradini */
#define DW_APLAY_AGE_BIN_US 500u /* fasce dell'età al prelievo: 0,5 ms */
#define DW_APLAY_AGE_BINS 256    /* fino a 127,5 ms; l'ultima fascia raccoglie anche oltre */
#define DW_APLAY_DRIFT_WIN 1000  /* frame (10 s) per finestra della misura della deriva */

typedef enum {
	DW_APLAY_MODE_OLD = 0, /* comportamento fino al 2026-12-10 */
	DW_APLAY_MODE_NEW = 1, /* niente frame tenuti dopo le pause, mai dietro al modo 0, dissolvenze, silenzi morbidi */
} dw_aplay_mode;

typedef struct {
	/* Un frame (data NULL: PLC di max_samples campioni) in pcm, stereo interlacciato.
	 * Restituisce i campioni per canale (> 0) oppure un errore (<= 0). */
	int (*decode)(void *user, const uint8_t *data, int len, int16_t *pcm, int max_samples);
	void (*lock)(void *user);   /* coda condivisa col thread di rete (può essere NULL) */
	void (*unlock)(void *user);
	uint64_t (*now_us)(void *user); /* per l'età al prelievo (può essere NULL: età 0) */
	/* facoltativo, per i test: frame vero decodificato e suonato (o usato per un posto) */
	void (*on_play)(void *user, uint16_t seq, uint64_t age_us);
	void *user;
} dw_aplay_io;

typedef struct {
	uint32_t pushed;    /* frame ricevuti dalla rete (persi compresi) */
	uint32_t decoded;   /* frame veri suonati */
	uint32_t lost;      /* frame persi in rete, mascherati */
	uint32_t underruns; /* frame non arrivati in tempo (coda vuota), mascherati o silenzio */
	uint32_t silent;    /* frame dati come silenzio (buco oltre 100 ms) */
	uint32_t waiting;   /* blocchi (o resti di blocco) di silenzio mentre si riempie la coda */
	uint32_t stale;     /* frame scartati perché il loro posto era già stato mascherato */
	uint32_t dropped;   /* scartati per raffica, alla ripartenza (modo 1) o con la coda piena */
	uint32_t trimmed;   /* scartati per la deriva (coda più lunga dell'obiettivo per 1 s) */
	uint32_t bad, errors, queue_max;
	uint32_t queue_min; /* minimo della coda nell'ultima finestra di 1 s */
	int last_error;
	/* dal 2026-12-10 */
	uint32_t kept_late;   /* frame stale veri tenuti e suonati in ritardo (modo 0; modo 1: solo ritardo cronico) */
	uint32_t burst_stale; /* raffica: frame tolti il cui posto era già mascherato */
	uint32_t burst_live;  /* raffica: frame tolti ancora in orario */
	uint32_t restart_trim; /* tolti alla ripartenza dopo un silenzio per ripartire da target (modo 1) */
	uint32_t full_drops;  /* tolti dal thread di rete con la coda piena (16 frame) */
	uint32_t behind;      /* tolti perché il modo 0 li avrebbe già cominciati (modo 1, ombra) */
	uint32_t aligns;      /* frame cominciati dal punto del modo 0, saltando qualche ms (modo 1, ombra) */
	uint32_t late_single, late_multi; /* prelievi con un solo frame stale vero / con diversi (pause) */
	uint32_t xfades;      /* prelievi con uno scarto raccordato da una dissolvenza */
	uint32_t hard_drops;  /* prelievi con uno scarto secco subito dopo audio vero */
	uint32_t pre_decodes; /* frame decodificati in anticipo (modo 1) */
	/* ... e poi né suonati né usati per una dissolvenza: atteso 0, salvo D buttato con la coda
	 * piena o una raffica che toglie D quando in testa resta un frame perso dopo il 10° PLC */
	uint32_t pre_unused;
	uint32_t plc_to_real; /* passaggi da PLC ad audio vero */
	uint32_t plc_to_silence; /* passaggi da PLC a silenzio (oltre 100 ms di buco) */
	uint32_t fade_ins, fade_outs; /* salite e discese applicate (modo 1) */
	/* gradini: confini di frame con un salto anomalo (dw_aplay_step). Con libopus non vedono
	 * gli scarti (li raccorda la sovrapposizione MDCT di 2,5 ms), ma l'inizio di qualche PLC e,
	 * nel modo 0, i passaggi netti da PLC a silenzio e le ripartenze nette */
	uint32_t steps;
	uint32_t mode;        /* modo dell'ultimo prelievo */
	uint32_t mode_switches;
	uint32_t blocks;      /* blocchi preparati */
	/* età al prelievo dei frame veri suonati (adesso − arrivo) */
	uint32_t age_n, age_min_us, age_max_us;
	uint64_t age_sum_us;
	uint32_t age_hist[DW_APLAY_AGE_BINS];
	/* deriva: per finestre di DW_APLAY_DRIFT_WIN frame, il minimo di (posizione d'uscita −
	 * posizione del frame nella numerazione) al suo arrivo, in campioni (il ritardo più
	 * piccolo); la seconda e l'ultima finestra chiusa (dw_aplay_drift_ppm) */
	uint32_t drift_windows;
	int64_t drift_first, drift_last;
	uint32_t drift_first_blocks, drift_last_blocks;
} dw_aplay_stats;

/* Il modo 0 "ombra": le sue decisioni sugli stessi arrivi e sugli stessi blocchi, solo sui
 * numeri dei frame (vedi sopra). Sempre in moto, anche nel modo 0. */
typedef struct {
	uint16_t seq[DW_APLAY_SLOTS];
	bool real[DW_APLAY_SLOTS]; /* false = frame perso */
	unsigned head, count;
	bool restart, have_seq;
	uint16_t play_seq;
	unsigned win_n, win_min, missing;
	unsigned pend_off, pend_len;
	uint64_t pos;       /* campioni d'uscita prima del blocco corrente */
	bool have_last;     /* ha già suonato un frame vero */
	uint16_t last_seq;  /* l'ultimo frame vero cominciato ... */
	uint64_t last_pos;  /* ... e il campione d'uscita del suo inizio */
} dw_aplay_shadow;

typedef struct {
	dw_aplay_io io;
	/* coda (sotto lock: thread di rete e thread audio) */
	uint8_t data[DW_APLAY_SLOTS][DW_APLAY_SLOT_SIZE];
	uint16_t len[DW_APLAY_SLOTS]; /* 0 = frame perso */
	uint16_t seq[DW_APLAY_SLOTS]; /* indice del frame (numerazione del ricevitore) */
	uint64_t t_us[DW_APLAY_SLOTS]; /* arrivo */
	unsigned head, count;
	dw_aplay_shadow sh; /* anche lei sotto lock nel push */
	/* misura della deriva (thread di rete, sotto lock) */
	bool dr_have;
	uint16_t dr_last_seq;
	int64_t dr_useq; /* numerazione senza giri */
	int64_t dr_min;
	unsigned dr_n;
	/* solo thread audio */
	volatile int mode_req; /* modo chiesto: vale dal prelievo successivo */
	unsigned target, frame_samples;
	bool restart;      /* in attesa di target frame prima di suonare */
	bool have_seq;     /* play_seq valido */
	uint16_t play_seq; /* indice del prossimo frame da suonare */
	unsigned win_n, win_min; /* finestra per la deriva */
	unsigned missing;        /* frame mascherati di fila */
	unsigned take_n;         /* prelievi fatti */
	bool late_seen;          /* c'è stato un prelievo con un solo frame stale vero ... */
	unsigned late_at;        /* ... a questo prelievo */
	int16_t pend[DW_APLAY_MAX_FRAME * 2]; /* campioni del posto corrente non ancora usciti */
	unsigned pend_off, pend_len;
	unsigned pend_skip; /* campioni iniziali del frame in pend saltati per allinearsi al modo 0 */
	/* D: frame in orario decodificato in anticipo (modo 1) */
	bool d_ready;
	uint16_t d_seq;
	int d_len;
	int16_t dbuf[DW_APLAY_MAX_FRAME * 2];
	int last_kind;   /* cosa c'era nel posto precedente: silenzio, PLC o audio vero */
	bool faded;      /* l'uscita è a zero (silenzio o discesa): il prossimo audio sale */
	bool ends_faded; /* il posto corrente finisce a zero (10° PLC con la discesa) */
	int16_t hist[DW_APLAY_STEP_CTX * 2]; /* ultimi campioni usciti, per i gradini */
	unsigned hist_n;
	uint16_t ramp[DW_APLAY_XFADE];          /* sin² in Q15 (32768 = 1) */
	uint16_t fade_out[DW_APLAY_MAX_FRAME];  /* cos² sul frame intero, Q15 */
	dw_aplay_stats st;
} dw_aplay;

/* frame_samples: multiplo di 120 fino a DW_APLAY_MAX_FRAME (il PLC dura un frame);
 * target: frame in coda all'avvio (1..DW_APLAY_TARGET_MAX). false: formato non valido. */
bool dw_aplay_init(dw_aplay *p, const dw_aplay_io *io, unsigned frame_samples, unsigned target, int mode);
/* Thread di rete: un frame con il suo indice (opus NULL = frame perso, da mascherare). */
void dw_aplay_push(dw_aplay *p, const uint8_t *opus, size_t len, uint16_t seq);
/* Da qualunque thread: vale dal prelievo successivo (mai a metà di un frame). */
static inline void dw_aplay_set_mode(dw_aplay *p, int mode)
{
	p->mode_req = mode == DW_APLAY_MODE_OLD ? DW_APLAY_MODE_OLD : DW_APLAY_MODE_NEW;
}
/* Thread audio: un blocco di DW_APLAY_GRAIN campioni stereo interlacciati. */
void dw_aplay_block(dw_aplay *p, int16_t out[DW_APLAY_GRAIN * 2]);

/* Gradino a un confine di frame: before = gli ultimi nb campioni usciti (stereo, dal più
 * vecchio), after = i primi na del frame nuovo. Si confronta la differenza seconda al
 * confine (i due punti che lo toccano) con la più grande dei vicini: un salto vero è molto
 * più grande, un acuto forte o il rumore no (niente soglia fissa). */
bool dw_aplay_step(const int16_t *before, unsigned nb, const int16_t *after, unsigned na);

/* Età al prelievo fra due istantanee (prev NULL = dall'inizio): minimo, mediana e p90 in µs,
 * al limite inferiore della fascia di DW_APLAY_AGE_BIN_US. false: nessun frame. */
bool dw_aplay_age_pct(const dw_aplay_stats *now, const dw_aplay_stats *prev, uint32_t out_us[3]);

/* Deriva fra l'orologio della PS5 (numerazione dei frame) e l'uscita audio della PSVITA, in
 * parti per milione, dalla prima all'ultima finestra di DW_APLAY_DRIFT_WIN frame: positiva =
 * la PS5 manda più in fretta di quanto la PSVITA suona (la coda cresce, scarti per deriva),
 * negativa = la PSVITA suona più in fretta (il margine cala, frame tenuti per ritardo
 * cronico). Minimo per finestra: la variazione della rete e le pause non contano, un salto
 * stabile del ritardo di rete sì (poco, su una partita lunga). La prima finestra non conta
 * (l'uscita sta partendo). false: meno di 60 s fra le due finestre. Con xrun > 0 la misura
 * non vale (l'uscita si è fermata). */
bool dw_aplay_drift_ppm(const dw_aplay_stats *st, int32_t *ppm);

#ifdef __cplusplus
}
#endif

#endif /* DW_APLAY_H */
