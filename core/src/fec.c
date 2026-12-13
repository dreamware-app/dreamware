/* SPDX-License-Identifier: AGPL-3.0-or-later */
#include "dw/fec.h"

#include <string.h>

static uint8_t g_exp[512];
static uint8_t g_log[256];
static bool g_tables = false;

/* Tabelle di GF(2^8) con polinomio 0x11D e generatore 2. Una corsa tra thread
 * scriverebbe gli stessi valori, quindi è innocua. */
static void tables(void)
{
	if (g_tables)
		return;
	unsigned x = 1;
	for (unsigned i = 0; i < 255; i++) {
		g_exp[i] = (uint8_t)x;
		g_log[x] = (uint8_t)i;
		x <<= 1;
		if (x & 0x100)
			x ^= 0x11d;
	}
	for (unsigned i = 255; i < 512; i++)
		g_exp[i] = g_exp[i - 255];
	g_log[0] = 0;
	g_tables = true;
}

uint8_t dw_gf_mul(uint8_t a, uint8_t b)
{
	tables();
	if (!a || !b)
		return 0;
	return g_exp[g_log[a] + g_log[b]];
}

uint8_t dw_gf_inv(uint8_t a)
{
	tables();
	return a ? g_exp[255 - g_log[a]] : 0;
}

/* dst ^= c * src su n byte */
static void mul_add(uint8_t *dst, const uint8_t *src, uint8_t c, size_t n)
{
	if (c == 0)
		return;
	if (c == 1) {
		for (size_t i = 0; i < n; i++)
			dst[i] ^= src[i];
		return;
	}
	unsigned lc = g_log[c];
	for (size_t i = 0; i < n; i++) {
		uint8_t x = src[i];
		if (x)
			dst[i] ^= g_exp[g_log[x] + lc];
	}
}

dw_err dw_fec_encode(uint8_t *units, size_t unit_size, size_t stride, unsigned k, unsigned m)
{
	if (k + m > DW_FEC_MAX_UNITS)
		return DW_ERR_UNSUPPORTED;
	if (k == 0 || stride < unit_size)
		return DW_ERR_INVALID;
	tables();
	for (unsigned i = 0; i < m; i++) {
		uint8_t *p = units + (size_t)(k + i) * stride;
		memset(p, 0, unit_size);
		for (unsigned j = 0; j < k; j++)
			mul_add(p, units + (size_t)j * stride, dw_fec_cauchy(i, j, m), unit_size);
	}
	return DW_OK;
}

/* Inversione di Gauss-Jordan di una matrice n x n su GF(2^8). */
static bool invert(uint8_t a[DW_FEC_MAX_M][DW_FEC_MAX_M], uint8_t inv[DW_FEC_MAX_M][DW_FEC_MAX_M], unsigned n)
{
	for (unsigned r = 0; r < n; r++)
		for (unsigned c = 0; c < n; c++)
			inv[r][c] = r == c ? 1 : 0;
	for (unsigned col = 0; col < n; col++) {
		unsigned piv = col;
		while (piv < n && a[piv][col] == 0)
			piv++;
		if (piv == n)
			return false;
		if (piv != col) {
			for (unsigned c = 0; c < n; c++) {
				uint8_t t = a[col][c];
				a[col][c] = a[piv][c];
				a[piv][c] = t;
				t = inv[col][c];
				inv[col][c] = inv[piv][c];
				inv[piv][c] = t;
			}
		}
		uint8_t s = dw_gf_inv(a[col][col]);
		for (unsigned c = 0; c < n; c++) {
			a[col][c] = dw_gf_mul(a[col][c], s);
			inv[col][c] = dw_gf_mul(inv[col][c], s);
		}
		for (unsigned r = 0; r < n; r++) {
			uint8_t f = a[r][col];
			if (r == col || f == 0)
				continue;
			for (unsigned c = 0; c < n; c++) {
				a[r][c] ^= dw_gf_mul(f, a[col][c]);
				inv[r][c] ^= dw_gf_mul(f, inv[col][c]);
			}
		}
	}
	return true;
}

dw_err dw_fec_decode(uint8_t *units, size_t unit_size, size_t stride, unsigned k, unsigned m,
                     const unsigned *erasures, unsigned n_erasures)
{
	/* oltre 256 unità la matrice di Cauchy su GF(2^8) non esiste più (i ^ (m + j)
	 * non sta in 8 bit): meglio segnalare il frame perso che ricostruirlo male */
	if (k + m > DW_FEC_MAX_UNITS)
		return DW_ERR_UNSUPPORTED;
	if (k == 0 || n_erasures > m || stride < unit_size)
		return DW_ERR_INVALID;
	tables();
	bool lost[DW_FEC_MAX_UNITS];
	memset(lost, 0, sizeof(lost));
	for (unsigned i = 0; i < n_erasures; i++) {
		if (erasures[i] >= k + m)
			return DW_ERR_INVALID;
		lost[erasures[i]] = true;
	}
	/* sorgenti perse e altrettante parità ricevute */
	unsigned lsrc[DW_FEC_MAX_M], par[DW_FEC_MAX_M], e = 0, np = 0;
	for (unsigned j = 0; j < k; j++) {
		if (!lost[j])
			continue;
		if (e == DW_FEC_MAX_M)
			return DW_ERR_UNSUPPORTED; /* troppe sorgenti perse per il sistema da risolvere */
		lsrc[e++] = j;
	}
	if (e == 0)
		return DW_OK;
	for (unsigned i = 0; i < m && np < e; i++)
		if (!lost[k + i])
			par[np++] = i;
	if (np < e)
		return DW_ERR_INVALID; /* meno di k unità ricevute */

	/* Sindromi, calcolate sul posto nelle parità scelte:
	 * S_r = P_r XOR sum_{j ricevute} C[r][j] D_j = sum_{j perse} C[r][j] D_j */
	for (unsigned r = 0; r < e; r++) {
		uint8_t *s = units + (size_t)(k + par[r]) * stride;
		for (unsigned j = 0; j < k; j++)
			if (!lost[j])
				mul_add(s, units + (size_t)j * stride, dw_fec_cauchy(par[r], j, m), unit_size);
	}
	/* Sistema e x e: B[r][c] = C[par_r][lsrc_c]; D_perse = B^-1 S */
	/* 8 KB fuori dallo stack dei thread della Vita: la decodifica FEC avviene in
	 * un solo thread (quello del video) */
	static uint8_t b[DW_FEC_MAX_M][DW_FEC_MAX_M], binv[DW_FEC_MAX_M][DW_FEC_MAX_M];
	for (unsigned r = 0; r < e; r++)
		for (unsigned c = 0; c < e; c++)
			b[r][c] = dw_fec_cauchy(par[r], lsrc[c], m);
	if (!invert(b, binv, e))
		return DW_ERR_CRYPTO; /* impossibile con una matrice di Cauchy */
	for (unsigned c = 0; c < e; c++) {
		uint8_t *d = units + (size_t)lsrc[c] * stride;
		memset(d, 0, unit_size);
		for (unsigned r = 0; r < e; r++)
			mul_add(d, units + (size_t)(k + par[r]) * stride, binv[c][r], unit_size);
	}
	return DW_OK;
}
