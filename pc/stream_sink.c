/* SPDX-License-Identifier: AGPL-3.0-or-later
 * dwcli: ricevitore dello stream (spostato da main.c per usarlo anche fuori casa).
 */
#include "stream_sink.h"
#include "dw/common.h"

#include <string.h>

/* true se l'access unit contiene una slice IDR (NAL di tipo 5) */
static bool au_has_idr(const uint8_t *au, size_t len)
{
	for (size_t i = 0; i + 3 < len; i++)
		if (au[i] == 0 && au[i + 1] == 0 && au[i + 2] == 1 && (au[i + 3] & 0x1f) == 5)
			return true;
	return false;
}

void dw_cli_sink_on_av(void *user, const uint8_t *pkt, size_t len, size_t data_off, uint64_t key_pos)
{
	(void)key_pos;
	stream_ctx *c = (stream_ctx *)user;
	if ((pkt[0] & 0x0f) == DW_TAKION_PKT_VIDEO)
		dw_video_packet(&c->video, pkt, len, data_off);
	else
		dw_audio_packet(&c->audio, pkt, len, data_off);
}

static void stream_on_frame(void *user, const uint8_t *au, size_t len, uint16_t frame, bool fec_used)
{
	(void)fec_used;
	stream_ctx *c = (stream_ctx *)user;
	bool idr = au_has_idr(au, len);
	if (c->frames++ == 0)
		c->first_frame_ms = dw_time_ms();
	c->idr_frames += idr ? 1 : 0;
	if (!c->out && !c->vout)
		return;
	/* si parte dal primo IDR, preceduto da SPS e PPS */
	if (!c->started && !idr)
		return;
	const uint8_t *hdr = c->started ? NULL : c->st->video_header;
	size_t hdr_len = c->started ? 0 : c->st->video_header_len;
	if (c->vout) {
		/* dal vivo: mai bloccare il ciclo dello stream. Se ffplay è indietro e
		 * l'anello è pieno il frame si scarta e si segnala alla console come
		 * corrotto, come una perdita di rete (la console smette di usarlo come
		 * riferimento) */
		if (!dw_child_write(c->vout, hdr ? hdr : au, hdr ? hdr_len : len, hdr ? au : NULL, hdr ? len : 0)) {
			if (dw_child_broken(c->vout)) {
				c->out_error = true;
			} else if (c->started) {
				c->frames_dropped++;
				dw_stream_send_corrupt(c->st, frame, frame);
			}
			return;
		}
	} else if ((hdr && fwrite(hdr, 1, hdr_len, c->out) != hdr_len) || fwrite(au, 1, len, c->out) != len) {
		c->out_error = true; /* disco pieno o simili: segnalato alla fine */
		return;
	}
	c->started = true;
	c->frames_written++;
	c->bytes_written += len;
}

static void stream_on_corrupt(void *user, uint16_t start, uint16_t end)
{
	stream_ctx *c = (stream_ctx *)user;
	dw_stream_send_corrupt(c->st, start, end);
}

/* unità video e frame audio ricevuti/persi: alimentano la CONGESTION */
static void stream_on_units(void *user, uint32_t received, uint32_t lost)
{
	stream_ctx *c = (stream_ctx *)user;
	dw_stream_report_units(c->st, received, lost);
}

static bool child_sink(void *ctx, const void *a, size_t na, const void *b, size_t nb)
{
	return dw_child_write((dw_child *)ctx, a, na, b, nb);
}

/* Apre l'Ogg al primo frame audio: l'header dello STREAMINFO è già copiato, e
 * così non si perdono i frame consegnati mentre dw_stream_start è ancora in
 * corso. L'Ogg Opus con mappatura 0 vuole 1 o 2 canali, e i campioni per
 * pacchetto vanno contati a 48 kHz. */
static void open_audio_out(stream_ctx *c)
{
	c->ogg_tried = true;
	if (!c->ogg_path && !c->aout)
		return;
	dw_audio_header ah;
	bool ok = dw_audio_header_parse(c->st->audio_header, &ah) == DW_OK;
	if (!ok || ah.channels > 2 || ah.rate != 48000) {
		fprintf(stderr, "\nAudio non supportato (%u canali, %u Hz): niente uscita audio\n", ok ? ah.channels : 0u,
		        ok ? ah.rate : 0u);
		return;
	}
	c->audio_frame_samples = ah.frame_size;
	c->ogg_open = c->aout ? dw_ogg_open_sink(&c->ogg, child_sink, c->aout, ah.channels, ah.rate)
	                      : dw_ogg_open(&c->ogg, c->ogg_path, ah.channels, ah.rate);
	if (!c->ogg_open)
		fprintf(stderr, "\nImpossibile scrivere l'audio%s%s\n", c->ogg_path ? " in " : "",
		        c->ogg_path ? c->ogg_path : "");
}

static void stream_on_audio(void *user, const uint8_t *opus, size_t len, uint16_t frame, bool from_fec)
{
	(void)frame;
	(void)from_fec;
	stream_ctx *c = (stream_ctx *)user;
	if (!c->ogg_tried)
		open_audio_out(c);
	if (!c->ogg_open)
		return;
	if (opus)
		dw_ogg_packet(&c->ogg, opus, len, c->audio_frame_samples);
	else
		dw_ogg_lost(&c->ogg, c->audio_frame_samples); /* libopus lo maschera (PLC) */
}

dw_err dw_cli_sink_init(stream_ctx *c, dw_stream *st)
{
	memset(c, 0, sizeof(*c));
	c->st = st;
	dw_err e = dw_video_init(&c->video, stream_on_frame, stream_on_corrupt, c);
	if (e != DW_OK)
		return e;
	dw_audio_init(&c->audio, stream_on_audio, c);
	dw_video_set_stats_cb(&c->video, stream_on_units);
	dw_audio_set_stats_cb(&c->audio, stream_on_units);
	return DW_OK;
}

void dw_cli_sink_free(stream_ctx *c)
{
	dw_video_free(&c->video);
}

void dw_cli_sink_report(const stream_ctx *c, const dw_stream *st, double secs)
{
	printf("Video: %u pacchetti, %.1f Mbit/s; audio: %u pacchetti; GMAC errati: %u; vecchi: %u; altri: %u; "
	       "invii falliti: %u\n",
	       st->video_packets, secs > 0 ? st->video_bytes * 8.0 / secs / 1e6 : 0.0, st->audio_packets,
	       st->gmac_failures, st->stale_packets, st->other_packets, st->send_errors);
	printf("Frame: %u ricostruiti (%.1f fps, %u IDR, %u con FEC), %u persi, pacchetti scartati %u, in ritardo %u\n",
	       c->video.frames_ok, secs > 0 ? c->video.frames_ok / secs : 0.0, c->idr_frames, c->video.frames_fec,
	       c->video.frames_lost, c->video.packets_bad, c->video.packets_late);
	printf("Audio: %u frame (%u dalle copie FEC), %u persi, %u ripartenze, %u pacchetti aptici, %u scartati, "
	       "%u di altri flussi, tipo 0x%02x\n",
	       c->audio.frames, c->audio.frames_fec, c->audio.frames_lost, c->audio.resyncs, c->audio.packets_haptics,
	       c->audio.packets_bad, c->audio.packets_other, c->audio.last_type);
}
