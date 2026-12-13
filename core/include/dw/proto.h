/* SPDX-License-Identifier: AGPL-3.0-or-later
 * Dreamware — protobuf minimo per i messaggi Takion (proto2).
 *
 * Solo ciò che serve: varint (wire type 0) e campi a lunghezza (wire type 2) in
 * scrittura; in lettura anche i campi fissi a 32/64 bit (float, double). Nessuna
 * allocazione: si scrive in un buffer del chiamante, i messaggi annidati si
 * scrivono prima in un buffer a parte.
 */
#ifndef DW_PROTO_H
#define DW_PROTO_H

#include "dw/common.h"

#include <string.h>

#ifdef __cplusplus
extern "C" {
#endif

enum { DW_PB_VARINT = 0, DW_PB_FIXED64 = 1, DW_PB_LEN = 2, DW_PB_FIXED32 = 5 };

typedef struct {
	uint8_t *buf;
	size_t cap;
	size_t len;
	bool overflow; /* almeno una scrittura non è entrata nel buffer */
} dw_pb_writer;

void dw_pbw_init(dw_pb_writer *w, uint8_t *buf, size_t cap);
void dw_pbw_varint(dw_pb_writer *w, uint32_t field, uint64_t value);
void dw_pbw_bytes(dw_pb_writer *w, uint32_t field, const void *data, size_t len);
static inline void dw_pbw_string(dw_pb_writer *w, uint32_t field, const char *s)
{
	dw_pbw_bytes(w, field, s, strlen(s));
}

typedef struct {
	const uint8_t *p;
	const uint8_t *end;
} dw_pb_reader;

typedef struct {
	uint32_t field;
	uint32_t wire;
	uint64_t varint;     /* DW_PB_VARINT; con DW_PB_FIXED32/64 i bit del valore (little-endian letto) */
	const uint8_t *data; /* DW_PB_LEN (e i 4/8 byte dei campi fissi) */
	size_t len;
} dw_pb_field;

void dw_pbr_init(dw_pb_reader *r, const uint8_t *buf, size_t len);
/* Ritorna 1 con il prossimo campo, 0 a fine messaggio, -1 se malformato. */
int dw_pbr_next(dw_pb_reader *r, dw_pb_field *f);

#ifdef __cplusplus
}
#endif

#endif /* DW_PROTO_H */
