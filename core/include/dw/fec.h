/* SPDX-License-Identifier: AGPL-3.0-or-later
 * Dreamware — FEC dei frame video: Reed-Solomon di Cauchy su GF(2^8).
 *
 * Campo: polinomio x^8+x^4+x^3+x^2+1 (0x11D), generatore 2.
 * Un frame ha k unità sorgente D_0..D_{k-1} e m unità di parità P_0..P_{m-1},
 * tutte di unit_size byte: P_i[b] = XOR_j C[i][j] * D_j[b], con la matrice di
 * Cauchy C[i][j] = 1 / (i XOR (m + j)). Con almeno k unità ricevute qualsiasi
 * si ricostruiscono le sorgenti perse (inversione di Gauss-Jordan).
 *
 * Specifica verificata sui casi reali di chiaki-ng (core/tests/vectors_fec.h).
 */
#ifndef DW_FEC_H
#define DW_FEC_H

#include "dw/common.h"

#ifdef __cplusplus
extern "C" {
#endif

#define DW_FEC_MAX_K 255
#define DW_FEC_MAX_M 64 /* sorgenti perse ricostruibili in un frame (dimensione del sistema) */
#define DW_FEC_MAX_UNITS 256 /* k + m: limite della matrice di Cauchy su GF(2^8) */

uint8_t dw_gf_mul(uint8_t a, uint8_t b);
uint8_t dw_gf_inv(uint8_t a); /* a != 0 */

/* Elemento della matrice di Cauchy. */
static inline uint8_t dw_fec_cauchy(unsigned i, unsigned j, unsigned m)
{
	return dw_gf_inv((uint8_t)(i ^ (m + j)));
}

/* Calcola le m parità (per i test e per simulare perdite). Unità a distanza
 * stride l'una dall'altra: le sorgenti in units[0..k), le parità in units[k..k+m). */
dw_err dw_fec_encode(uint8_t *units, size_t unit_size, size_t stride, unsigned k, unsigned m);

/* Ricostruisce in place le unità sorgente perse (non rientrante: un solo thread). erasures: indici (0..k+m-1)
 * delle unità mancanti, al massimo m. Le parità perse non vengono ricostruite e
 * quelle usate per la ricostruzione vengono sovrascritte (sindromi). */
dw_err dw_fec_decode(uint8_t *units, size_t unit_size, size_t stride, unsigned k, unsigned m,
                     const unsigned *erasures, unsigned n_erasures);

#ifdef __cplusplus
}
#endif

#endif /* DW_FEC_H */
