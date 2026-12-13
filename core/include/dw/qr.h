/* SPDX-License-Identifier: AGPL-3.0-or-later
 * Dreamware — codice QR (ISO/IEC 18004), scritto da zero: modalità byte, livelli di
 * correzione L, M, Q e H, versioni da 1 a 40, maschera scelta con le penalità della
 * norma. Serve a mostrare sulla Vita l'indirizzo di accesso a PSN (591 caratteri oggi:
 * versione 17 con L, 19 con M) da inquadrare con il telefono.
 *
 * Funzioni pure, nessuna allocazione e nessuna dipendenza: dw_qr è grande (~62 KB),
 * va tenuto statico o nello heap.
 */
#ifndef DW_QR_H
#define DW_QR_H

#include "dw/common.h"

#ifdef __cplusplus
extern "C" {
#endif

#define DW_QR_VERSION_MIN 1
#define DW_QR_VERSION_MAX 40
#define DW_QR_SIZE(v) (17 + 4 * (v)) /* moduli per lato */
#define DW_QR_SIZE_MAX DW_QR_SIZE(DW_QR_VERSION_MAX)
#define DW_QR_QUIET 4 /* margine chiaro attorno al simbolo, in moduli (norma) */

typedef enum { DW_QR_ECC_L = 0, DW_QR_ECC_M, DW_QR_ECC_Q, DW_QR_ECC_H } dw_qr_ecc;

typedef struct {
	int version;   /* 1..40 */
	int size;      /* moduli per lato */
	dw_qr_ecc ecc;
	int mask;      /* 0..7 */
	int data_codewords, ecc_codewords; /* totali del simbolo */
	uint8_t mod[DW_QR_SIZE_MAX * DW_QR_SIZE_MAX]; /* riga per riga (y * size + x): 1 = scuro */
	uint8_t fn[DW_QR_SIZE_MAX * DW_QR_SIZE_MAX];  /* 1 = modulo di un pattern fisso */
} dw_qr;

/* Codifica len byte in modalità byte, con il livello ecc, nella versione più piccola fra
 * min_version e max_version che li contiene. mask: 0..7, oppure -1 = quella con meno
 * penalità. DW_ERR_BUFFER se i dati non stanno; DW_ERR_INVALID se gli argomenti non vanno. */
dw_err dw_qr_encode(const uint8_t *data, size_t len, dw_qr_ecc ecc, int min_version, int max_version, int mask,
                    dw_qr *out);

/* Modulo scuro? Fuori dal simbolo (margine) = chiaro. */
static inline bool dw_qr_dark(const dw_qr *q, int x, int y)
{
	return x >= 0 && y >= 0 && x < q->size && y < q->size && q->mod[y * q->size + x] != 0;
}

/* Tabelle della norma */
int dw_qr_total_codewords(int version);              /* codeword del simbolo (dati + correzione) */
int dw_qr_ecc_per_block(int version, dw_qr_ecc ecc);  /* codeword di correzione per blocco */
int dw_qr_blocks(int version, dw_qr_ecc ecc);         /* blocchi di correzione */
int dw_qr_data_codewords(int version, dw_qr_ecc ecc); /* codeword di dati */
int dw_qr_byte_capacity(int version, dw_qr_ecc ecc);  /* byte che stanno in modalità byte */
/* Centri dei pattern di allineamento (stessi valori per righe e colonne); ritorna quanti
 * (0 per la versione 1). */
int dw_qr_alignment_positions(int version, int out[7]);

/* 15 bit del formato (livello e maschera, BCH(15,5), XOR 0x5412): bit 14 = il primo
 * della stringa scritta nella norma. */
uint32_t dw_qr_format_bits(dw_qr_ecc ecc, int mask);
/* 18 bit della versione (BCH(18,6)), per le versioni >= 7. */
uint32_t dw_qr_version_bits(int version);
/* Maschera m (0..7) sul modulo in colonna x, riga y: true = da invertire. */
bool dw_qr_mask_bit(int m, int x, int y);
/* Reed-Solomon su GF(256) con il polinomio 0x11D: ecc_len codeword di correzione. */
void dw_qr_reed_solomon(const uint8_t *data, int len, int ecc_len, uint8_t *out);
/* Penalità della norma (paragrafo 7.8.3) del simbolo così com'è. */
int dw_qr_penalty(const dw_qr *q);

#ifdef __cplusplus
}
#endif

#endif /* DW_QR_H */
