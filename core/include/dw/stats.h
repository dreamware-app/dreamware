/* SPDX-License-Identifier: AGPL-3.0-or-later
 * Dreamware — statistiche sui campioni di latenza (regola latenza n.5: ogni stadio
 * misurato). Percentili col metodo "nearest-rank": il p-esimo percentile di N
 * campioni ordinati è il campione di indice ceil(p/100 * N) - 1.
 */
#ifndef DW_STATS_H
#define DW_STATS_H

#include "dw/common.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
	int total;    /* campioni esaminati */
	int count;    /* campioni validi (diversi da 0 se skip_zero) */
	uint32_t min, max, mean, median, p95, p99, stddev;
} dw_stats;

/* Calcola le statistiche di n campioni (unità qualsiasi, es. µs). Con skip_zero
 * il valore 0 indica un campione mancante (es. pacchetto perso) e viene escluso.
 * work: buffer di appoggio di almeno n elementi, usato per l'ordinamento; può
 * coincidere con samples se si accetta che venga riordinato. Senza campioni
 * validi tutti i campi tranne total valgono 0. */
void dw_stats_compute(const uint32_t *samples, int n, bool skip_zero, uint32_t *work, dw_stats *out);

#ifdef __cplusplus
}
#endif

#endif /* DW_STATS_H */
