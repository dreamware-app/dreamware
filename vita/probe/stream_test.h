/* SPDX-License-Identifier: AGPL-3.0-or-later
 * Dreamware — prove dello stream sulla Vita (app di prova, fase 3 passo 1).
 */
#ifndef DW_PROBE_STREAM_TEST_H
#define DW_PROBE_STREAM_TEST_H

#include <stdbool.h>

/* Costo sul processore della Vita di GMAC e decifratura di un pacchetto video e
 * della ricostruzione FEC di un frame. Risultati nel log. */
void dwt_bench(void);

/* Sessione e stream Takion dalla PS5 registrata (primo .dwreg in
 * ux0:data/dreamware/), senza decodifica, per seconds secondi: statistiche al
 * secondo nel log. abort_cb (se c'è) interrompe l'attesa del wake e dell'ID di
 * sessione e la ricezione; discovery, avvio della sessione e avvio dello stream
 * (handshake, BANG, STREAMINFO) non sono interrompibili. */
typedef struct {
	int seconds;
	bool video;      /* decodifica e mostra il video (decoder hardware) */
	bool vsync;      /* flip al vblank invece che immediato */
	bool low_delay;  /* modalità low-delay del decoder */
	int dfb;         /* se > 0: SPS riscritto con 8 riferimenti e max_dec_frame_buffering = dfb */
	bool pts;        /* numero di frame nel pts anche in low-delay */
	bool aud;        /* delimitatore in coda a ogni AU */
	bool yuv;        /* uscita NV12 senza schermo (misura) */
	bool pull;       /* AU vuoto dopo ogni immagine */
	int refs;        /* se > 0: frame di riferimento del decoder e dell'SPS riscritto */
	bool sync;       /* decodifica nel thread della rete (vecchio modo) invece che nel suo */
	bool input;      /* tasti, stick e touch della Vita verso la PS5 */
	bool audio;      /* audio della PS5 sugli altoparlanti o le cuffie della Vita */
	int audio_target; /* frame audio in coda all'avvio (1..6) */
	int snap;        /* prova dei colori: registra i primi snap AU dal primo IDR (snap.h264/snap.idx) */
	void *restore_fb; /* framebuffer dell'app da rimettere sullo schermo alla fine */
} dwt_opts;

void dwt_stream(const dwt_opts *o, bool (*abort_cb)(void));

/* Prova dei colori: decodifica snap.h264 con cscCoefficient da 0 a max_csc e
 * una volta in NV12, e salva l'immagine numero frame (dal primo IDR) in
 * ux0:data/dreamware/csc<N>.rgba e yuv.nv12. */
void dwt_cscscan(unsigned frame, unsigned max_csc, void *restore_fb);

#endif
