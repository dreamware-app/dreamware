/* SPDX-License-Identifier: AGPL-3.0-or-later */
#include "dw/mic.h"
#include "dw/takion.h"

#include <string.h>

/* ------------------------------------------------------------ pacchetto */

void dw_mic_tx_init(dw_mic_tx *t)
{
	memset(t, 0, sizeof(*t));
}

size_t dw_mic_build_packet(dw_mic_tx *t, dw_gkcrypt *gk, uint64_t key_pos, const uint8_t frame[DW_MIC_UNIT],
                           uint8_t out[DW_MIC_PKT_SIZE])
{
	/* all'inizio la storia contiene due copie del primo frame: parte subito */
	const uint8_t *older = t->primed ? t->older : frame;
	const uint8_t *prev = t->primed ? t->prev : frame;
	out[0] = DW_TAKION_PKT_AUDIO; /* senza il bit 0x10: niente "NALU info" */
	dw_wr16(out + 1, t->index);
	dw_wr16(out + 3, (uint16_t)(t->index + 1));
	out[5] = 0;                  /* indice dell'unità */
	out[6] = DW_MIC_UNITS - 1;   /* unità totali - 1 */
	out[7] = DW_MIC_UNIT;        /* 0x28: misura dell'unità */
	out[8] = 0x21;               /* 2 copie, 1 sorgente */
	out[9] = DW_MIC_CODEC_OPUS;
	memset(out + 10, 0, 8);      /* GMAC e key_pos: li scrive dw_takion_sign */
	out[18] = 0;
	out[19] = 0;                 /* tipo di flusso (nell'audio della console 0x02 = aptiche) */
	memcpy(out + DW_MIC_HDR, frame, DW_MIC_UNIT);
	memcpy(out + DW_MIC_HDR + DW_MIC_UNIT, older, DW_MIC_UNIT);
	memcpy(out + DW_MIC_HDR + 2 * DW_MIC_UNIT, prev, DW_MIC_UNIT);
	if (dw_gk_crypt(gk, key_pos + 16, out + DW_MIC_HDR, DW_MIC_UNITS * DW_MIC_UNIT) != DW_OK ||
	    dw_takion_sign(gk, out, DW_MIC_PKT_SIZE, key_pos) != DW_OK)
		return 0;
	/* storia: il precedente diventa quello di due passi prima, il nuovo il precedente */
	if (t->primed)
		memcpy(t->older, t->prev, DW_MIC_UNIT);
	else
		memcpy(t->older, frame, DW_MIC_UNIT);
	memcpy(t->prev, frame, DW_MIC_UNIT);
	t->primed = true;
	t->index++;
	return DW_MIC_PKT_SIZE;
}

/* ------------------------------------------------------------ coda */

static uint32_t ld(const uint32_t *p) { return __atomic_load_n(p, __ATOMIC_ACQUIRE); }
static void st32(uint32_t *p, uint32_t v) { __atomic_store_n(p, v, __ATOMIC_RELEASE); }

void dw_mic_queue_init(dw_mic_queue *q)
{
	memset(q, 0, sizeof(*q));
}

bool dw_mic_queue_push(dw_mic_queue *q, const uint8_t *opus, size_t len)
{
	if (!opus || len != DW_MIC_UNIT) {
		q->bad_size++;
		return false;
	}
	uint32_t h = q->head; /* solo il produttore lo scrive */
	if (h - ld(&q->tail) >= DW_MIC_QUEUE_SLOTS) {
		q->full++;
		return false;
	}
	memcpy(q->frame[h % DW_MIC_QUEUE_SLOTS], opus, DW_MIC_UNIT);
	st32(&q->head, h + 1); /* il frame è scritto prima che il consumatore lo veda */
	q->pushed++;
	return true;
}

unsigned dw_mic_queue_count(const dw_mic_queue *q)
{
	uint32_t t = ld(&q->tail);
	uint32_t h = ld(&q->head);
	uint32_t n = h - t;
	return n > DW_MIC_QUEUE_SLOTS ? DW_MIC_QUEUE_SLOTS : (unsigned)n;
}

bool dw_mic_queue_pop(dw_mic_queue *q, uint8_t out[DW_MIC_UNIT])
{
	uint32_t t = q->tail; /* solo il consumatore lo scrive */
	if (ld(&q->head) == t)
		return false;
	memcpy(out, q->frame[t % DW_MIC_QUEUE_SLOTS], DW_MIC_UNIT);
	st32(&q->tail, t + 1); /* il posto si libera dopo la copia */
	return true;
}

unsigned dw_mic_queue_trim(dw_mic_queue *q, unsigned keep)
{
	uint32_t t = q->tail;
	uint32_t n = ld(&q->head) - t;
	if (n <= keep)
		return 0;
	st32(&q->tail, t + (n - keep));
	return (unsigned)(n - keep);
}

/* ------------------------------------------------------------ ctrl */

const uint8_t dw_mic_connect_payload[2] = {0x00, 0x00};

void dw_mic_toggle_payload(bool active, uint8_t active_byte, uint8_t out[4])
{
	uint8_t a = active_byte ? 1 : 0;
	out[0] = 0x00;
	out[1] = 0x01;
	out[2] = active ? a : (uint8_t)(1 - a);
	out[3] = 0x59; /* fisso in chiaki-ng; significato sconosciuto */
}

const char *dw_mic_state_name(dw_mic_state s)
{
	switch (s) {
	case DW_MIC_OFF: return "spento";
	case DW_MIC_WAITING: return "in attesa dell'audio";
	case DW_MIC_ACTIVE: return "attivo";
	case DW_MIC_FAILED: return "guasto";
	default: return "?";
	}
}
