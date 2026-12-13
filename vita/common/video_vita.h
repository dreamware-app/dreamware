/* SPDX-License-Identifier: AGPL-3.0-or-later
 * Dreamware — video sulla Vita: decoder H.264 hardware e schermo, senza GPU.
 *
 * Il decoder scrive in RGBA direttamente in uno di tre framebuffer in CDRAM
 * (960x544, il formato dello schermo) e il buffer appena decodificato va subito
 * allo schermo con sceDisplaySetFrameBuf: nessuna copia, nessuna coda. Si mostra
 * sempre il frame più recente (regola di ARCHITETTURA.md).
 */
#ifndef DW_PROBE_VIDEO_VITA_H
#define DW_PROBE_VIDEO_VITA_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct {
	bool low_delay; /* sceAvcdecSetLowDelayModeNongameapp prima dell'init */
	bool vsync;     /* flip al vblank (niente tearing) invece che immediato */
	unsigned ref_frames; /* dall'SPS (max_num_ref_frames), almeno 1 */
	bool bt709;     /* matrice dei colori dell'SPS (1 = BT.709) per la conversione in RGBA */
	bool pts;       /* numero d'invio nel pts anche in low-delay (misura del ritardo) */
	bool aud;       /* Access Unit Delimiter in coda a ogni AU (fine del frame esplicita) */
	bool yuv;       /* uscita NV12 (YUV420 packed) invece di RGBA: solo misura, niente schermo */
	bool pull;      /* dopo ogni immagine, un AU vuoto per farsi dare quelle trattenute */
	unsigned pull_max; /* AU vuoti al massimo dopo ogni AU (0 = 1) */
	/* esperimenti sulla latenza (docs/OSSERVAZIONI, fase 4) */
	bool backoff_custom;   /* pull_backoff vale (altrimenti 30) */
	unsigned pull_backoff; /* AU senza pull dopo un pull vuoto */
	bool flip_early;       /* immagine dell'AU sullo schermo subito, il pull in un altro buffer */
	bool decmem_cdram;     /* memoria del decoder in CDRAM invece che in RAM fisica contigua */
	bool trace;            /* traccia di ogni chiamata (dwv_trace_save) */
	/* configurazione 2 del decoder + low-delay 6, come il Remote Play di Sony: ogni
	 * AU restituisce subito la sua immagine, niente frame trattenuti (prova da
	 * banco asynctest). Resta attiva per il processo fino al riavvio dell'app. */
	bool rp_mode;
	bool csc_force; /* prova: cscCoefficient = csc invece che dalla matrice dell'SPS */
	uint8_t csc;
} dwv_config;

typedef struct {
	uint32_t submitted, output, errors, flips, skipped; /* skipped: AU prima del primo IDR */
	uint32_t held_max;                  /* AU inviati meno immagini uscite, massimo osservato */
	uint64_t decode_us_total, decode_us_max;
	uint64_t lag_total;                 /* frame di ritardo misurati dal pts (senza low-delay) */
	uint32_t lag_count, lag_max;
	uint32_t pulls, pulled; /* AU vuoti inviati e immagini ottenute */
	uint32_t pull_skipped;  /* pull saltati perché un altro AU era già in coda */
	uint64_t pull_us_total; /* tempo speso nei pull */
	int last_error;
	/* durate separate (esperimenti sulla latenza) */
	uint64_t au_img_us, au_noimg_us, pull_full_us, pull_empty_us;
	uint32_t au_img_n, au_noimg_n, pull_full_n, pull_empty_n, pull_errors;
} dwv_stats;

bool dwv_init(const dwv_config *cfg);
/* Un access unit Annex-B. header (SPS+PPS, può essere NULL) si antepone al
 * primo IDR. Ritorna false su errore del decoder (contato nelle statistiche). */
bool dwv_decode(const uint8_t *header, size_t header_len, const uint8_t *au, size_t len, bool idr);
const dwv_stats *dwv_get_stats(void);
/* Prova: copia in buf l'immagine in uscita con pts uguale a pts (con cfg.pts),
 * RGBA 960x544 (pitch 960) o NV12 (luminanza 960x544 e poi crominanza).
 * dwv_captured() dice se è successo. len 0 in dwv_decode = AU vuoto (flush). */
void dwv_set_capture(uint32_t pts, void *buf, size_t size);
bool dwv_captured(void);
/* Menu sopra il gioco (client). Con l'overlay il decoder continua a decodificare
 * ma non mette i frame sullo schermo: la GPU disegna l'ultimo, preso con
 * dwv_lock_latest (NULL se non ce n'è ancora uno) e rilasciato con dwv_unlock
 * quando la GPU ha finito di leggerlo; intanto il decoder non lo sovrascrive.
 * dwv_overlay_shown: il primo frame della GPU è sullo schermo, il buffer del
 * video mostrato prima si può riusare. dwv_frame_buffers: i buffer del video,
 * da mappare nella GPU (sceGxmMapMemory) prima di disegnarli. */
void dwv_set_overlay(bool on);
/* Riquadri (RGBA come lo schermo, righe da stride pixel) copiati in (x, y) in
 * ogni frame prima di mostrarlo; px NULL = niente. Il buffer deve restare
 * valido finché non lo si sostituisce: si scrive in un altro e poi si passa.
 * Due posti: statistiche a schermo e avvisi (batteria). */
enum { DWV_OSD_STATS, DWV_OSD_NOTICE, DWV_OSD_SLOTS };
void dwv_set_osd(int slot, const uint32_t *px, int w, int h, int stride, int x, int y);
void dwv_overlay_shown(void);
void *dwv_lock_latest(void);
void dwv_unlock(void);
int dwv_frame_buffers(void **fb, size_t *size, int max);
/* Misura della latenza (prove): per ogni immagine decodificata, quanto è
 * cambiata la zona [x0,x1) x [y0,y1) (griglia di passo step) rispetto alla
 * precedente, con l'istante di arrivo dell'AU dalla rete (serve cfg.pts per
 * sapere da quale AU viene l'immagine) e l'istante della decodifica. */
typedef struct {
	uint32_t seq;          /* numero dell'immagine in uscita */
	uint64_t t_arrival_us; /* AU arrivato completo dalla rete (0 = non noto) */
	uint64_t t_decoded_us; /* immagine pronta, subito prima del flip */
	uint32_t sad, samples; /* somma delle differenze di luminanza, punti */
} dwv_probe_rec;
void dwv_probe_set(int x0, int y0, int x1, int y1, int step);
void dwv_probe_off(void);
/* il prossimo record dopo *cursor (che avanza); false se non ce ne sono */
bool dwv_probe_read(uint32_t *cursor, dwv_probe_rec *out);
/* Traccia (cfg.trace): una riga per ogni chiamata al decoder, scritta in CSV;
 * ritorna il numero di righe. */
int dwv_trace_save(const char *path);
/* Riserva subito (all'avvio, con la CDRAM ancora libera) e per tutta la vita
 * dell'app la memoria del video: dec_bytes per il decoder in CDRAM (usata da ogni
 * partita con cfg.decmem_cdram), i 4 framebuffer in CDRAM e il buffer degli AU.
 * Niente viene liberato fra una partita e l'altra (dwv_term li lascia). */
void dwv_reserve(size_t dec_bytes);
/* La configurazione 2 del decoder è già stata attivata in questo processo (resta
 * fino al riavvio dell'app: una prova "senza" va fatta dopo un riavvio). */
bool dwv_config2_active(void);
/* Ferma il decoder e libera la memoria della partita (non quella di dwv_reserve);
 * restore_fb (se non NULL) torna allo schermo. */
void dwv_term(void *restore_fb);

/* Decodifica in un thread suo (core 1, priorità alta): il thread prepara il
 * decoder subito (aspetta l'esito), poi decodifica in ordine gli AU accodati
 * con dwv_submit, che copia e ritorna senza attese. Così la rete non resta mai
 * ferma sui ~6 ms di una decodifica. */
bool dwv_thread_start(const dwv_config *cfg, void *restore_fb);
/* header (può essere NULL) si antepone all'AU: va passato con il primo IDR.
 * false se la coda è piena o l'AU troppo grande (frame scartato). */
bool dwv_submit(const uint8_t *header, size_t header_len, const uint8_t *au, size_t len, bool idr);
/* Ferma il thread (che chiude il decoder e rimette restore_fb sullo schermo). */
void dwv_thread_stop(void);
#define DWV_Q_SLOT_SIZE (256 * 1024) /* posto di un AU nella coda del decoder */
typedef struct {
	uint32_t queued, dropped, depth_max; /* AU accodati, scartati, coda massima */
	uint32_t au_max;                     /* AU più grande arrivato, in byte (anche se scartato) */
} dwv_queue_stats;
dwv_queue_stats dwv_get_queue_stats(void);

#endif
