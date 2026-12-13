/* SPDX-License-Identifier: AGPL-3.0-or-later */
#include "dw/audio.h"
#include "dw/log.h"

#include <string.h>

static uint16_t rd16(const uint8_t *p) { return (uint16_t)(p[0] << 8 | p[1]); }
static uint32_t rd32(const uint8_t *p)
{
	return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3];
}
static bool seq_lt(uint16_t a, uint16_t b) { return (int16_t)(a - b) < 0; }

void dw_audio_init(dw_audio *a, dw_audio_frame_cb on_frame, void *user)
{
	memset(a, 0, sizeof(*a));
	a->on_frame = on_frame;
	a->user = user;
}

dw_err dw_audio_header_parse(const uint8_t h[14], dw_audio_header *out)
{
	out->channels = h[0];
	out->bits = h[1];
	out->rate = rd32(h + 2);
	out->frame_size = rd32(h + 6);
	if (out->channels < 1 || out->channels > 8 || out->bits != 16 || out->rate == 0 || out->frame_size == 0)
		return DW_ERR_PARSE;
	return DW_OK;
}

/* Propone il frame f al flusso ordinato: lo consegna se è il prossimo atteso,
 * dopo aver segnalato come persi quelli saltati. */
static void offer(dw_audio *a, uint16_t f, const uint8_t *unit, size_t n, bool from_fec)
{
	if (!a->started) {
		if (from_fec)
			return; /* si parte dalla prima sorgente ricevuta */
		a->started = true;
		a->next = f;
	}
	if (seq_lt(f, a->next))
		return; /* già consegnato (da una copia o da un pacchetto precedente) */
	if (f != a->next) {
		uint16_t gap = (uint16_t)(f - a->next);
		a->frames_lost += gap;
		if (gap > DW_AUDIO_MAX_CONCEAL) {
			a->resyncs++;
			DW_LOGD("audio: buco di %u frame, riparto dal frame %u", gap, f);
		} else if (a->on_frame) {
			for (uint16_t g = a->next; g != f; g++)
				a->on_frame(a->user, NULL, 0, g, false);
		}
	}
	a->frames++;
	if (from_fec)
		a->frames_fec++;
	if (a->on_frame)
		a->on_frame(a->user, unit, n, f, from_fec);
	a->next = (uint16_t)(f + 1);
}

static unsigned popcount32(uint32_t v)
{
	unsigned n = 0;
	for (; v; v &= v - 1)
		n++;
	return n;
}

/* Statistiche per pacchetto di rete (src frame sorgente a partire da frame).
 * Un frame mancante si dichiara perso solo quando esce dalla finestra di
 * riordino (DW_AUDIO_STATS_WINDOW frame) senza essere arrivato: un pacchetto in
 * ritardo dentro la finestra annulla la perdita, come la finestra di chiaki-ng.
 * Bit k di pk_bits = frame pk_next-1-k arrivato. */
static void packet_stats(dw_audio *a, uint16_t frame, unsigned src)
{
	uint32_t lost = 0;
	if (!a->pk_started) {
		a->pk_started = true;
		a->pk_next = frame;
		a->pk_bits = 0xffffffffu; /* prima dell'avvio non si conta niente */
	}
	int16_t d = (int16_t)(frame - a->pk_next);
	if (d >= 0) {
		/* la finestra avanza fino a frame+src-1: i frame che ne escono senza
		 * essere arrivati sono persi */
		uint32_t shift = (uint32_t)d + src;
		if (shift >= DW_AUDIO_STATS_WINDOW) {
			lost = (DW_AUDIO_STATS_WINDOW - popcount32(a->pk_bits)) + (shift - DW_AUDIO_STATS_WINDOW);
			a->pk_bits = 0;
		} else {
			lost = shift - popcount32(a->pk_bits >> (DW_AUDIO_STATS_WINDOW - shift));
			a->pk_bits <<= shift;
		}
		a->pk_bits |= (1u << src) - 1; /* src <= 15 */
		a->pk_next = (uint16_t)(frame + src);
	} else {
		/* in ritardo: se è ancora nella finestra si segna arrivato */
		for (unsigned i = 0; i < src; i++) {
			int k = (int16_t)(uint16_t)(a->pk_next - 1 - (uint16_t)(frame + i));
			if (k >= 0 && k < (int)DW_AUDIO_STATS_WINDOW)
				a->pk_bits |= 1u << k;
		}
	}
	lost = (lost + src - 1) / src; /* frame -> pacchetti */
	if (a->on_stats)
		a->on_stats(a->user, 1, lost);
}

void dw_audio_packet(dw_audio *a, const uint8_t *pkt, size_t len, size_t data_off)
{
	a->packets++;
	if (len < 0x14 || data_off < 0x14 || len <= data_off) {
		a->packets_bad++;
		return;
	}
	uint8_t type = pkt[data_off - 1];
	if (type == DW_AUDIO_TYPE_HAPTICS) {
		a->packets_haptics++;
		return;
	}
	uint16_t frame = rd16(pkt + 3);
	uint32_t d = rd32(pkt + 5);
	unsigned total = ((d >> 16) & 0xff) + 1;
	unsigned unit_size = (d >> 8) & 0xff;
	unsigned fec = (d >> 4) & 0xf;
	unsigned src = d & 0xf;
	size_t dlen = len - data_off;
	if (pkt[9] != DW_AUDIO_CODEC_OPUS || unit_size == 0 || src == 0 || src + fec != total ||
	    dlen != (size_t)unit_size * total) {
		a->packets_bad++;
		return;
	}
	/* Flusso di gioco: 0x00 sulla PS5, altrimenti il primo tipo valido non
	 * aptico; se dopo arriva un pacchetto 0x00 valido si passa a quello. Gli
	 * altri tipi non si mescolano (avrebbero una numerazione propria). */
	if (!a->game_type_set || (a->game_type != DW_AUDIO_TYPE_GAME && type == DW_AUDIO_TYPE_GAME)) {
		if (a->game_type_set) { /* cambio di flusso: si riparte da capo */
			a->started = false;
			a->pk_started = false;
			a->back_valid = false;
			a->resyncs++;
		}
		a->game_type_set = true;
		a->game_type = type;
	} else if (type != a->game_type) {
		a->packets_other++;
		a->last_other_type = type;
		return;
	}
	a->last_type = type;
	/* Salto all'indietro ben oltre qualunque riordino: o un pacchetto molto vecchio
	 * (da scartare) o la numerazione ripartita. Si riparte solo se il pacchetto
	 * seguente lo conferma, continuando la nuova numerazione. */
	if (a->started && (int16_t)(frame - a->next) < -(int)DW_AUDIO_MAX_CONCEAL) {
		if (a->back_valid && frame == a->back_cand) {
			a->back_valid = false;
			a->resyncs++;
			a->next = frame;
			a->pk_next = frame; /* le statistiche ripartono con la nuova numerazione */
			a->pk_bits = 0xffffffffu;
			DW_LOGD("audio: numerazione ripartita dal frame %u", frame);
		} else {
			a->back_valid = true;
			a->back_cand = (uint16_t)(frame + src);
			a->packets_old++;
			if (a->on_stats)
				a->on_stats(a->user, 1, 0); /* arrivato, anche se inutile */
			return;
		}
	} else {
		a->back_valid = false;
	}
	packet_stats(a, frame, src);
	const uint8_t *data = pkt + data_off;
	/* prima le copie (frame passati, in ordine), poi le sorgenti */
	for (unsigned j = 0; j < fec; j++)
		offer(a, (uint16_t)(frame - fec + j), data + (size_t)(src + j) * unit_size, unit_size, true);
	for (unsigned i = 0; i < src; i++)
		offer(a, (uint16_t)(frame + i), data + (size_t)i * unit_size, unit_size, false);
}
