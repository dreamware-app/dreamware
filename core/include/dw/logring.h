/* SPDX-License-Identifier: AGPL-3.0-or-later
 * Dreamware — anello di testo del registro (parte pura, senza lock né file).
 *
 * Le righe del registro si scrivono in un anello di size byte (una potenza di 2, così
 * le posizioni restano giuste anche quando il contatore fa il giro dei 2^32). Le
 * posizioni contano i byte scritti dall'inizio. Chi legge tiene la sua posizione: se
 * resta indietro più di quanto l'anello contiene, la parte più vecchia è persa e la
 * lettura riparte dal byte più vecchio rimasto. Chi usa l'anello da più thread lo
 * protegge da sé (sulla Vita: vita/common/registro.c).
 */
#ifndef DW_LOGRING_H
#define DW_LOGRING_H

#include "dw/common.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
	char *buf;
	uint32_t size;
	uint32_t wr;  /* byte scritti dall'inizio (modulo 2^32) */
	uint32_t len; /* byte validi nell'anello (al massimo size) */
} dw_logring;

void dw_logring_init(dw_logring *r, char *buf, uint32_t size);
void dw_logring_put(dw_logring *r, const char *s, size_t n);
/* Posizione del byte più vecchio ancora nell'anello. */
uint32_t dw_logring_oldest(const dw_logring *r);
/* Copia in out fino a cap byte da *pos in avanti (da dw_logring_oldest se *pos è
 * rimasto indietro) e sposta *pos dopo l'ultimo copiato. Ritorna i byte copiati. */
uint32_t dw_logring_copy(const dw_logring *r, uint32_t *pos, char *out, uint32_t cap);

/* Registro di una partita iniziata alla posizione mark, di cui head_len byte dall'inizio
 * sono già stati copiati a parte (per le partite lunghe, che l'anello non tiene intere):
 * dall'anello va salvato da *tail_from alla fine; *gap = byte persi fra la copia
 * dell'inizio e *tail_from (0 se la partita è ancora tutta nell'anello o se la copia
 * dell'inizio arriva fino a dove comincia l'anello). */
void dw_logring_game_plan(const dw_logring *r, uint32_t mark, uint32_t head_len, uint32_t *tail_from,
                          uint32_t *gap);

#ifdef __cplusplus
}
#endif

#endif /* DW_LOGRING_H */
