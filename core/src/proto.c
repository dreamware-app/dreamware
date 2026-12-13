/* SPDX-License-Identifier: AGPL-3.0-or-later */
#include "dw/proto.h"

#include <string.h>

void dw_pbw_init(dw_pb_writer *w, uint8_t *buf, size_t cap)
{
	w->buf = buf;
	w->cap = cap;
	w->len = 0;
	w->overflow = false;
}

static void put(dw_pb_writer *w, uint8_t b)
{
	if (w->len < w->cap)
		w->buf[w->len++] = b;
	else
		w->overflow = true;
}

static void put_varint(dw_pb_writer *w, uint64_t v)
{
	do {
		uint8_t b = (uint8_t)(v & 0x7f);
		v >>= 7;
		put(w, v ? (uint8_t)(b | 0x80) : b);
	} while (v);
}

void dw_pbw_varint(dw_pb_writer *w, uint32_t field, uint64_t value)
{
	put_varint(w, ((uint64_t)field << 3) | DW_PB_VARINT);
	put_varint(w, value);
}

void dw_pbw_bytes(dw_pb_writer *w, uint32_t field, const void *data, size_t len)
{
	put_varint(w, ((uint64_t)field << 3) | DW_PB_LEN);
	put_varint(w, len);
	if (len > w->cap - w->len) { /* w->len <= w->cap sempre */
		w->overflow = true;
		w->len = w->cap;
		return;
	}
	if (len)
		memcpy(w->buf + w->len, data, len);
	w->len += len;
}

void dw_pbr_init(dw_pb_reader *r, const uint8_t *buf, size_t len)
{
	r->p = buf;
	r->end = buf + len;
}

static bool get_varint(dw_pb_reader *r, uint64_t *out)
{
	uint64_t v = 0;
	for (int shift = 0; shift < 64; shift += 7) {
		if (r->p >= r->end)
			return false;
		uint8_t b = *r->p++;
		v |= (uint64_t)(b & 0x7f) << shift;
		if (!(b & 0x80)) {
			*out = v;
			return true;
		}
	}
	return false; /* più di 10 byte */
}

int dw_pbr_next(dw_pb_reader *r, dw_pb_field *f)
{
	if (r->p >= r->end)
		return 0;
	uint64_t key;
	if (!get_varint(r, &key) || (key >> 3) == 0 || (key >> 3) > 0x1fffffff)
		return -1;
	memset(f, 0, sizeof(*f));
	f->field = (uint32_t)(key >> 3);
	f->wire = (uint32_t)(key & 7);
	switch (f->wire) {
	case DW_PB_VARINT:
		return get_varint(r, &f->varint) ? 1 : -1;
	case DW_PB_LEN: {
		uint64_t len;
		if (!get_varint(r, &len) || len > (uint64_t)(r->end - r->p))
			return -1;
		f->data = r->p;
		f->len = (size_t)len;
		r->p += len;
		return 1;
	}
	case DW_PB_FIXED64:
	case DW_PB_FIXED32: {
		size_t n = f->wire == DW_PB_FIXED64 ? 8 : 4;
		if ((size_t)(r->end - r->p) < n)
			return -1;
		f->data = r->p;
		f->len = n;
		for (size_t i = 0; i < n; i++) /* little-endian, come vuole protobuf */
			f->varint |= (uint64_t)r->p[i] << (8 * i);
		r->p += n;
		return 1;
	}
	default:
		return -1; /* gruppi (3, 4) non usati */
	}
}
