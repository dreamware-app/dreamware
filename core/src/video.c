/* SPDX-License-Identifier: AGPL-3.0-or-later */
#include "dw/video.h"
#include "dw/fec.h"
#include "dw/log.h"

#include <stdlib.h>
#include <string.h>

static uint16_t rd16(const uint8_t *p) { return (uint16_t)(p[0] << 8 | p[1]); }
static uint32_t rd32(const uint8_t *p)
{
	return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3];
}
static bool frame_lt(uint16_t a, uint16_t b) { return (int16_t)(a - b) < 0; }

dw_err dw_video_init(dw_video *v, dw_video_frame_cb on_frame, dw_video_corrupt_cb on_corrupt, void *user)
{
	memset(v, 0, sizeof(*v));
	v->units_cap = (size_t)DW_VIDEO_MAX_UNITS * DW_VIDEO_MAX_UNIT_SIZE;
	v->au_cap = v->units_cap;
	v->units = (uint8_t *)malloc(v->units_cap);
	v->au = (uint8_t *)malloc(v->au_cap);
	if (!v->units || !v->au) {
		dw_video_free(v);
		return DW_ERR_BUFFER;
	}
	(void)dw_gf_inv(1); /* tabelle di GF(2^8) pronte prima di eventuali altri thread */
	v->on_frame = on_frame;
	v->on_corrupt = on_corrupt;
	v->user = user;
	/* come chiaki-ng: si parte da "frame 0 completo", così se il frame 1 (IDR)
	 * va perso del tutto il primo frame visto fa partire CORRUPTFRAME{1, F-1} */
	v->have_last = true;
	v->last_complete = 0;
	return DW_OK;
}

void dw_video_free(dw_video *v)
{
	free(v->units);
	free(v->au);
	v->units = v->au = NULL;
}

static void report_corrupt(dw_video *v, uint16_t start, uint16_t end)
{
	if (v->on_corrupt)
		v->on_corrupt(v->user, start, end);
}

static void report_stats(dw_video *v)
{
	uint32_t lost = v->total > v->received ? v->total - v->received : 0;
	v->units_received += v->received;
	v->units_lost += lost;
	if (v->on_stats)
		v->on_stats(v->user, v->received, lost);
}

typedef enum { LOSS_FEC, LOSS_NEW_FRAME, LOSS_LAST_UNIT, LOSS_PADDING } loss_cause;

/* Frame corrente perso: lo si segnala insieme a quelli saltati prima. Una riga di
 * livello D per frame perso (rari): causa, k, m, unità arrivate e schema delle
 * mancanti (in coda e di fila = raffica, sparse = radio). */
static void fail_frame(dw_video *v, loss_cause cause)
{
	static const char *const names[] = {"FEC non riuscita", "chiuso dal frame nuovo", "ultima unità arrivata",
	                                    "padding non valido"};
	uint16_t start = v->have_last ? (uint16_t)(v->last_complete + 1) : v->frame;
	v->frames_lost++;
	v->failed = true;
	v->failed_last = cause == LOSS_LAST_UNIT;
	switch (cause) {
	case LOSS_FEC: v->lost_fec++; break;
	case LOSS_NEW_FRAME: v->lost_new_frame++; break;
	case LOSS_LAST_UNIT: v->lost_last_unit++; break;
	default: v->lost_padding++; break;
	}
	unsigned miss = 0, first = 0, last = 0, runs = 0;
	bool prev_have = true;
	for (unsigned i = 0; i < v->total && i < DW_VIDEO_MAX_UNITS; i++) {
		if (v->have[i]) {
			prev_have = true;
			continue;
		}
		if (!miss)
			first = i;
		last = i;
		miss++;
		runs += prev_have;
		prev_have = false;
	}
	DW_LOGD("video: frame %u perso (%s): k %u, m %u, arrivate %u di %u, mancanti %u (unità %u-%u, %u gruppi)", v->frame,
	        names[cause], v->k, v->m, v->received, v->total, miss, first, last, runs);
	report_corrupt(v, start, v->frame);
	/* da qui in poi "ultimo frame gestito": i frame segnalati non si ripetono */
	v->last_complete = v->frame;
	v->have_last = true;
	v->done = true;
}

static void deliver(dw_video *v, bool fec_used)
{
	size_t out = 0;
	for (unsigned j = 0; j < v->k; j++) {
		const uint8_t *u = v->units + (size_t)j * v->unit_size;
		size_t pad = rd16(u);
		if (pad + 2 > v->unit_size) {
			fail_frame(v, LOSS_PADDING);
			return;
		}
		size_t n = v->unit_size - 2 - pad;
		memcpy(v->au + out, u + 2, n);
		out += n;
	}
	v->frames_ok++;
	if (fec_used)
		v->frames_fec++;
	v->last_complete = v->frame;
	v->have_last = true;
	v->done = true;
	if (v->on_frame)
		v->on_frame(v->user, v->au, out, v->frame, fec_used);
}

static void try_complete(dw_video *v)
{
	if (v->done || v->received < v->k)
		return;
	unsigned erasures[DW_FEC_MAX_UNITS];
	unsigned ne = 0;
	bool source_missing = false;
	for (unsigned i = 0; i < v->total && i < DW_FEC_MAX_UNITS; i++) {
		if (v->have[i])
			continue;
		if (i < v->k)
			source_missing = true;
		erasures[ne++] = i;
	}
	/* frame oltre DW_FEC_MAX_UNITS: le sorgenti dopo la 256ª si guardano lo stesso, se no una mancante passava per
	 * arrivata con i dati del frame prima (controllo 1.0, A7). La FEC lì non ripara: frame perso */
	for (unsigned i = DW_FEC_MAX_UNITS; i < v->k && !source_missing; i++)
		source_missing = !v->have[i];
	if (!source_missing) {
		deliver(v, false);
		return;
	}
	if (v->total > DW_FEC_MAX_UNITS ||
	    dw_fec_decode(v->units, v->unit_size, v->unit_size, v->k, v->m, erasures, ne) != DW_OK) {
		fail_frame(v, LOSS_FEC);
		return;
	}
	deliver(v, true);
}

dw_video_need dw_video_need_of(dw_video *v, const uint8_t *pkt, size_t len)
{
	/* data_off come in dw_stream (video: 0x15, +3 con il flag NALU): un pacchetto
	 * senza dati lo conta dw_video_packet come anomalo, dopo la verifica */
	size_t data_off = 0x15 + ((pkt[0] & 0x10) ? 3 : 0);
	if (!v->active || len < 9 || len <= data_off)
		return DW_VIDEO_USE;
	uint16_t frame = rd16(pkt + 3);
	uint32_t d = rd32(pkt + 5);
	unsigned unit = d >> 21, total = ((d >> 10) & 0x7ff) + 1, fec = d & 0x3ff;
	if (fec >= total || unit >= total || total > DW_VIDEO_MAX_UNITS)
		return DW_VIDEO_USE; /* pacchetto anomalo: lo conta dw_video_packet, dopo la verifica */
	unsigned k = total - fec;
	/* stessi casi di dw_video_packet, senza i dati */
	if (frame != v->frame) {
		if (!frame_lt(frame, v->frame))
			return DW_VIDEO_USE; /* frame nuovo */
		v->packets++; /* conti solo locali */
		v->packets_late++;
		return DW_VIDEO_DROP;
	}
	if (v->done) {
		if (total == v->total && k == v->k && !v->have[unit])
			return DW_VIDEO_HEADER_ONLY; /* conta per la console: prima la verifica */
		v->packets++;
		return DW_VIDEO_DROP;
	}
	if (total == v->total && k == v->k && v->have[unit]) {
		v->packets++; /* doppione */
		return DW_VIDEO_DROP;
	}
	return DW_VIDEO_USE;
}

void dw_video_packet(dw_video *v, const uint8_t *pkt, size_t len, size_t data_off)
{
	v->packets++;
	if (len < 9 || len <= data_off) {
		v->packets_bad++;
		return;
	}
	uint16_t frame = rd16(pkt + 3);
	uint32_t d = rd32(pkt + 5);
	unsigned unit = d >> 21, total = ((d >> 10) & 0x7ff) + 1, fec = d & 0x3ff;
	if (fec >= total || unit >= total || total > DW_VIDEO_MAX_UNITS) {
		v->packets_bad++;
		return;
	}
	unsigned k = total - fec;
	const uint8_t *data = pkt + data_off;
	size_t dlen = len - data_off;

	if (!v->active || frame != v->frame) {
		if (v->active && frame_lt(frame, v->frame)) {
			v->packets_late++;
			return;
		}
		if (v->active && !v->done)
			fail_frame(v, LOSS_NEW_FRAME); /* è iniziato un frame nuovo prima che il corrente fosse completo */
		/* Statistiche del frame che si chiude: solo ora, come chiaki-ng, perché le
		 * unità FEC arrivano dopo la consegna e non vanno contate come perse. */
		if (v->active) {
			if (v->failed && v->failed_last && v->received >= v->k)
				v->lost_reordered++; /* le mancanti sono arrivate dopo l'ultima unità */
			report_stats(v);
		}
		if (v->have_last) {
			uint16_t expect = (uint16_t)(v->last_complete + 1);
			if (frame != expect && frame_lt(expect, frame)) {
				v->frames_lost += (uint16_t)(frame - expect); /* frame saltati del tutto */
				v->lost_skipped += (uint16_t)(frame - expect);
				DW_LOGD("video: frame %u..%u mai arrivati", expect, (unsigned)(uint16_t)(frame - 1));
				report_corrupt(v, expect, (uint16_t)(frame - 1));
			}
		}
		v->active = true;
		v->done = false;
		v->failed = v->failed_last = false;
		v->frame = frame;
		v->k = k;
		v->m = fec;
		v->total = total;
		v->received = 0;
		v->unit_size = 0;
		memset(v->have, 0, total * sizeof(v->have[0]));
	} else if (v->done) {
		/* unità arrivata dopo la consegna (di solito FEC): non serve, ma va contata */
		if (total == v->total && k == v->k && !v->have[unit]) {
			v->have[unit] = true;
			v->received++;
			if (v->failed)
				v->units_after_fail++; /* il frame era già dato per perso */
		}
		return;
	}
	if (total != v->total || k != v->k) {
		v->packets_bad++;
		return;
	}
	if (v->have[unit])
		return;
	if (v->unit_size == 0) {
		/* la dimensione delle unità si fissa sul primo pacchetto del frame */
		size_t usz = unit < k ? (dlen >= 2 ? dlen + rd16(data) : 0) : dlen;
		if (usz < 2 || usz > DW_VIDEO_MAX_UNIT_SIZE || (size_t)total * usz > v->units_cap) {
			v->packets_bad++;
			return;
		}
		v->unit_size = usz;
	}
	if (dlen > v->unit_size) {
		v->packets_bad++;
		return;
	}
	uint8_t *u = v->units + (size_t)unit * v->unit_size;
	memcpy(u, data, dlen);
	memset(u + dlen, 0, v->unit_size - dlen);
	v->have[unit] = true;
	v->received++;
	try_complete(v);
	/* ultima unità del frame arrivata ma frame non ricostruibile: come chiaki-ng
	 * lo si segnala subito, senza aspettare il frame successivo */
	if (!v->done && unit == v->total - 1)
		fail_frame(v, LOSS_LAST_UNIT);
}
