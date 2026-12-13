/* SPDX-License-Identifier: AGPL-3.0-or-later
 * dwcli: ricevitore dello stream Takion, comune a 'stream' e 'play' (in casa) e a
 * 'psn-connect' (fuori casa): frame video ricostruiti (con FEC) in un file H.264 Annex-B
 * o verso ffplay, audio Opus in un file Ogg o verso ffplay.
 */
#ifndef DW_PC_STREAM_SINK_H
#define DW_PC_STREAM_SINK_H

#include "dw/audio.h"
#include "dw/stream.h"
#include "dw/video.h"
#include "live.h"
#include "ogg_opus.h"

#include <stdio.h>

typedef struct {
	dw_stream *st;
	dw_video video;
	dw_audio audio;
	FILE *out;
	dw_ogg ogg;
	bool ogg_open;
	bool ogg_tried;          /* apertura già tentata (al primo frame audio) */
	const char *ogg_path;    /* destinazione dell'audio: un file... */
	dw_child *aout;          /* ...oppure il ffplay dell'audio */
	dw_child *vout;          /* video verso ffplay (dal vivo) invece che in out */
	unsigned audio_frame_samples;
	bool started;
	uint32_t frames, idr_frames, frames_written, frames_dropped;
	uint64_t bytes_written;
	uint64_t first_frame_ms; /* dw_time_ms del primo frame ricostruito, 0 = nessuno */
	bool out_error; /* scrittura fallita (file, o finestra del video chiusa) */
} stream_ctx;

/* Prepara video (con FEC) e audio collegati a st; out, ogg_path, vout e aout si
 * impostano dopo. DW_OK, oppure l'errore di dw_video_init. */
dw_err dw_cli_sink_init(stream_ctx *c, dw_stream *st);
/* Da passare a dw_stream_start / dw_stream_start_on come callback dei pacchetti AV. */
void dw_cli_sink_on_av(void *user, const uint8_t *pkt, size_t len, size_t data_off, uint64_t key_pos);
void dw_cli_sink_free(stream_ctx *c);
/* Riepilogo di video, frame e audio (secs = durata della ricezione). */
void dw_cli_sink_report(const stream_ctx *c, const dw_stream *st, double secs);

#endif /* DW_PC_STREAM_SINK_H */
