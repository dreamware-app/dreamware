/* SPDX-License-Identifier: AGPL-3.0-or-later */
#include "dw/logring.h"

#include <string.h>

void dw_logring_init(dw_logring *r, char *buf, uint32_t size)
{
	r->buf = buf;
	r->size = buf ? size : 0;
	r->wr = 0;
	r->len = 0;
}

void dw_logring_put(dw_logring *r, const char *s, size_t n)
{
	if (!r->size || !s || !n)
		return;
	if (n > r->size) { /* più lungo dell'anello: resta la fine */
		r->wr += (uint32_t)(n - r->size);
		s += n - r->size;
		n = r->size;
	}
	uint32_t at = r->wr % r->size;
	size_t first = r->size - at < n ? r->size - at : n;
	memcpy(r->buf + at, s, first);
	memcpy(r->buf, s + first, n - first);
	r->wr += (uint32_t)n;
	r->len = r->len + (uint32_t)n > r->size ? r->size : r->len + (uint32_t)n;
}

uint32_t dw_logring_oldest(const dw_logring *r)
{
	return r->wr - r->len;
}

uint32_t dw_logring_copy(const dw_logring *r, uint32_t *pos, char *out, uint32_t cap)
{
	if (!r->size)
		return 0;
	if (r->wr - *pos > r->len) /* rimasto indietro (o una posizione non valida) */
		*pos = dw_logring_oldest(r);
	uint32_t n = r->wr - *pos;
	if (n > cap)
		n = cap;
	uint32_t at = *pos % r->size;
	uint32_t first = r->size - at < n ? r->size - at : n;
	memcpy(out, r->buf + at, first);
	memcpy(out + first, r->buf, n - first);
	*pos += n;
	return n;
}

void dw_logring_game_plan(const dw_logring *r, uint32_t mark, uint32_t head_len, uint32_t *tail_from,
                          uint32_t *gap)
{
	uint32_t oldest = dw_logring_oldest(r);
	uint32_t len = r->wr - mark;
	*gap = 0;
	if (len <= r->len) { /* tutta nell'anello: la copia dell'inizio non serve */
		*tail_from = mark;
		return;
	}
	if (head_len > len)
		head_len = len;
	uint32_t head_end = mark + head_len;
	if (head_end - oldest <= r->len) {
		*tail_from = head_end; /* la copia dell'inizio arriva dentro l'anello: si continua da lì */
		return;
	}
	*tail_from = oldest;
	*gap = oldest - head_end;
}
