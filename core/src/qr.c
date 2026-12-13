/* SPDX-License-Identifier: AGPL-3.0-or-later
 * Codice QR (ISO/IEC 18004) scritto da zero dalla norma: modalità byte, correzione
 * Reed-Solomon a blocchi intercalati, pattern fissi, informazione di formato e di
 * versione, otto maschere con le quattro penalità. Vedi dw/qr.h.
 */
#include "dw/qr.h"

#include <stdlib.h>
#include <string.h>

#define TOTAL_CODEWORDS_MAX 3706 /* versione 40 */

/* Tabelle della norma (tabella 9): codeword di correzione per blocco e numero di blocchi,
 * per livello (L, M, Q, H) e versione (indice 0 non usato). */
static const uint8_t k_ecc_per_block[4][41] = {
	{0,  7,  10, 15, 20, 26, 18, 20, 24, 30, 18, 20, 24, 26, 30, 22, 24, 28, 30, 28, 28,
	 28, 28, 30, 30, 26, 28, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30},
	{0,  10, 16, 26, 18, 24, 16, 18, 22, 22, 26, 30, 22, 22, 24, 24, 28, 28, 26, 26, 26,
	 26, 28, 28, 28, 28, 28, 28, 28, 28, 28, 28, 28, 28, 28, 28, 28, 28, 28, 28, 28},
	{0,  13, 22, 18, 26, 18, 24, 18, 22, 20, 24, 28, 26, 24, 20, 30, 24, 28, 28, 26, 30,
	 28, 30, 30, 30, 30, 28, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30},
	{0,  17, 28, 22, 16, 22, 28, 26, 26, 24, 28, 24, 28, 22, 24, 24, 30, 28, 28, 26, 28,
	 30, 24, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30},
};
static const uint8_t k_blocks[4][41] = {
	{0, 1, 1, 1, 1, 1, 2, 2, 2, 2, 4, 4, 4, 4, 4, 6, 6, 6, 6, 7, 8,
	 8, 9, 9, 10, 12, 12, 12, 13, 14, 15, 16, 17, 18, 19, 19, 20, 21, 22, 24, 25},
	{0, 1, 1, 1, 2, 2, 4, 4, 4, 5, 5, 5, 8, 9, 9, 10, 10, 11, 13, 14, 16,
	 17, 17, 18, 20, 21, 23, 25, 26, 28, 29, 31, 33, 35, 37, 38, 40, 43, 45, 47, 49},
	{0, 1, 1, 2, 2, 4, 4, 6, 6, 8, 8, 8, 10, 12, 16, 12, 17, 16, 18, 21, 20,
	 23, 23, 25, 27, 29, 34, 34, 35, 38, 40, 43, 45, 48, 51, 53, 56, 59, 62, 65, 68},
	{0, 1, 1, 2, 4, 4, 4, 5, 6, 8, 8, 11, 11, 16, 16, 18, 16, 19, 21, 25, 25,
	 25, 34, 30, 32, 35, 37, 40, 42, 45, 48, 51, 54, 57, 60, 63, 66, 70, 74, 77, 81},
};

static bool version_ok(int v) { return v >= DW_QR_VERSION_MIN && v <= DW_QR_VERSION_MAX; }
static bool ecc_ok(int e) { return e >= DW_QR_ECC_L && e <= DW_QR_ECC_H; }

/* ------------------------------------------------------------ tabelle */

int dw_qr_alignment_positions(int version, int out[7])
{
	if (!version_ok(version) || version == 1)
		return 0;
	/* passo regolare dall'ultimo centro (size - 7) verso il primo (6): numero dei centri
	 * dalla versione, passo pari arrotondato per eccesso (la 32 ha il suo, 26) */
	int n = version / 7 + 2, size = DW_QR_SIZE(version);
	int step = version == 32 ? 26 : ((size - 13 + (2 * n - 3)) / (2 * n - 2)) * 2;
	out[0] = 6;
	for (int i = n - 1, p = size - 7; i >= 1; i--, p -= step)
		out[i] = p;
	return n;
}

int dw_qr_total_codewords(int version)
{
	if (!version_ok(version))
		return 0;
	int size = DW_QR_SIZE(version);
	/* moduli dei dati = tutto meno i pattern fissi: tre finder con i separatori (8x8),
	 * formato (2 x 15) e modulo scuro, due timing, allineamenti (quelli sulla riga o sulla
	 * colonna 6 ne coprono 5 moduli), versione (2 x 18 dalla 7) */
	int fixed = 3 * 64 + 31 + 2 * (size - 16);
	if (version >= 2) {
		int n = version / 7 + 2;
		fixed += 25 * (n * n - 3) - 5 * 2 * (n - 2);
	}
	if (version >= 7)
		fixed += 36;
	return (size * size - fixed) / 8;
}

int dw_qr_ecc_per_block(int version, dw_qr_ecc ecc)
{
	return version_ok(version) && ecc_ok((int)ecc) ? k_ecc_per_block[ecc][version] : 0;
}

int dw_qr_blocks(int version, dw_qr_ecc ecc)
{
	return version_ok(version) && ecc_ok((int)ecc) ? k_blocks[ecc][version] : 0;
}

int dw_qr_data_codewords(int version, dw_qr_ecc ecc)
{
	if (!version_ok(version) || !ecc_ok((int)ecc))
		return 0;
	return dw_qr_total_codewords(version) - dw_qr_blocks(version, ecc) * dw_qr_ecc_per_block(version, ecc);
}

/* bit del contatore dei byte: 8 fino alla versione 9, poi 16 */
static int count_bits(int version) { return version <= 9 ? 8 : 16; }

int dw_qr_byte_capacity(int version, dw_qr_ecc ecc)
{
	int bits = dw_qr_data_codewords(version, ecc) * 8 - 4 - count_bits(version);
	return bits > 0 ? bits / 8 : 0;
}

/* ------------------------------------------------------------ BCH e Reed-Solomon */

/* resto della divisione polinomiale in GF(2) di value (già spostato) per poly di grado deg */
static uint32_t bch_remainder(uint32_t value, int top_bit, uint32_t poly, int deg)
{
	for (int i = top_bit; i >= deg; i--)
		if (value & (1u << i))
			value ^= poly << (i - deg);
	return value;
}

uint32_t dw_qr_format_bits(dw_qr_ecc ecc, int mask)
{
	static const uint32_t level_bits[4] = {1, 0, 3, 2}; /* L 01, M 00, Q 11, H 10 */
	uint32_t data = (level_bits[ecc & 3] << 3) | ((uint32_t)mask & 7);
	uint32_t rem = bch_remainder(data << 10, 14, 0x537, 10);
	return ((data << 10) | rem) ^ 0x5412;
}

uint32_t dw_qr_version_bits(int version)
{
	uint32_t v = (uint32_t)version & 0x3f;
	return (v << 12) | bch_remainder(v << 12, 17, 0x1f25, 12);
}

/* prodotto in GF(256) con il polinomio x^8 + x^4 + x^3 + x^2 + 1 (0x11D) */
static uint8_t gf_mul(uint8_t a, uint8_t b)
{
	unsigned r = 0, x = a;
	while (b) {
		if (b & 1)
			r ^= x;
		b >>= 1;
		x <<= 1;
		if (x & 0x100)
			x ^= 0x11d;
	}
	return (uint8_t)r;
}

void dw_qr_reed_solomon(const uint8_t *data, int len, int ecc_len, uint8_t *out)
{
	if (ecc_len <= 0 || ecc_len > 68)
		return;
	/* generatore: prodotto di (x - a^i) per i = 0..ecc_len-1, coefficienti dal grado più
	 * alto (g[0] = 1) */
	uint8_t g[69];
	memset(g, 0, sizeof(g));
	g[0] = 1;
	uint8_t root = 1;
	for (int i = 0; i < ecc_len; i++) {
		for (int j = i + 1; j >= 1; j--)
			g[j] ^= gf_mul(g[j - 1], root);
		root = gf_mul(root, 2);
	}
	/* resto di data(x) * x^ecc_len diviso g(x), a registro scorrevole */
	memset(out, 0, (size_t)ecc_len);
	for (int i = 0; i < len; i++) {
		uint8_t f = data[i] ^ out[0];
		memmove(out, out + 1, (size_t)(ecc_len - 1));
		out[ecc_len - 1] = 0;
		for (int j = 0; j < ecc_len; j++)
			out[j] ^= gf_mul(g[j + 1], f);
	}
}

/* ------------------------------------------------------------ pattern fissi */

static void set_fn(dw_qr *q, int x, int y, bool dark)
{
	if (x < 0 || y < 0 || x >= q->size || y >= q->size)
		return;
	q->mod[y * q->size + x] = dark ? 1 : 0;
	q->fn[y * q->size + x] = 1;
}

/* finder 7x7 con il separatore chiaro attorno (centro in cx, cy) */
static void draw_finder(dw_qr *q, int cx, int cy)
{
	for (int dy = -4; dy <= 4; dy++)
		for (int dx = -4; dx <= 4; dx++) {
			int d = abs(dx) > abs(dy) ? abs(dx) : abs(dy); /* distanza a quadrati concentrici */
			set_fn(q, cx + dx, cy + dy, d != 2 && d != 4);
		}
}

static void draw_alignment(dw_qr *q, int cx, int cy)
{
	for (int dy = -2; dy <= 2; dy++)
		for (int dx = -2; dx <= 2; dx++) {
			int d = abs(dx) > abs(dy) ? abs(dx) : abs(dy);
			set_fn(q, cx + dx, cy + dy, d != 1);
		}
}

/* formato: prima copia attorno al finder in alto a sinistra, seconda divisa fra quello
 * in alto a destra (bit 0-7) e quello in basso a sinistra (bit 8-14); bit i = (bits >> i) & 1 */
static void draw_format(dw_qr *q, uint32_t bits)
{
	int n = q->size;
	for (int i = 0; i < 15; i++) {
		bool b = (bits >> i) & 1;
		/* prima copia: colonna 8 dall'alto (saltando la riga 6), poi riga 8 verso sinistra
		 * (saltando la colonna 6) */
		if (i <= 5)
			set_fn(q, 8, i, b);
		else if (i == 6)
			set_fn(q, 8, 7, b);
		else if (i == 7)
			set_fn(q, 8, 8, b);
		else if (i == 8)
			set_fn(q, 7, 8, b);
		else
			set_fn(q, 14 - i, 8, b);
		/* seconda copia */
		if (i <= 7)
			set_fn(q, n - 1 - i, 8, b);
		else
			set_fn(q, 8, n - 15 + i, b);
	}
	set_fn(q, 8, n - 8, true); /* modulo sempre scuro */
}

static void draw_version(dw_qr *q)
{
	if (q->version < 7)
		return;
	uint32_t bits = dw_qr_version_bits(q->version);
	for (int i = 0; i < 18; i++) {
		bool b = (bits >> i) & 1;
		int a = q->size - 11 + i % 3, c = i / 3;
		set_fn(q, a, c, b); /* in alto a destra */
		set_fn(q, c, a, b); /* in basso a sinistra */
	}
}

static void draw_function_patterns(dw_qr *q)
{
	int n = q->size;
	memset(q->mod, 0, sizeof(q->mod));
	memset(q->fn, 0, sizeof(q->fn));
	for (int i = 0; i < n; i++) { /* timing: scuri sulle posizioni pari */
		set_fn(q, 6, i, i % 2 == 0);
		set_fn(q, i, 6, i % 2 == 0);
	}
	draw_finder(q, 3, 3);
	draw_finder(q, n - 4, 3);
	draw_finder(q, 3, n - 4);
	int pos[7], na = dw_qr_alignment_positions(q->version, pos);
	for (int i = 0; i < na; i++)
		for (int j = 0; j < na; j++) {
			bool corner = (i == 0 && j == 0) || (i == 0 && j == na - 1) || (i == na - 1 && j == 0);
			if (!corner)
				draw_alignment(q, pos[i], pos[j]);
		}
	draw_format(q, 0); /* posti riservati: i bit veri dopo la scelta della maschera */
	draw_version(q);
}

/* ------------------------------------------------------------ dati */

typedef struct {
	uint8_t *buf;
	int cap_bits, bits;
} bit_writer;

static void put_bits(bit_writer *w, uint32_t value, int n)
{
	for (int i = n - 1; i >= 0; i--) {
		if (w->bits >= w->cap_bits)
			return;
		if ((value >> i) & 1)
			w->buf[w->bits >> 3] |= (uint8_t)(0x80 >> (w->bits & 7));
		w->bits++;
	}
}

/* codeword finali: dati in blocchi (i primi più corti di uno), correzione di ogni
 * blocco, poi intercalati: il codeword i di ogni blocco a turno, prima i dati */
static void make_codewords(const uint8_t *data, int version, dw_qr_ecc ecc, uint8_t *out)
{
	int nb = dw_qr_blocks(version, ecc), el = dw_qr_ecc_per_block(version, ecc);
	int total = dw_qr_total_codewords(version), dcw = total - nb * el;
	int short_len = dcw / nb, n_long = dcw % nb, n_short = nb - n_long;
	uint8_t ecc_buf[68];
	int pos = 0;
	/* dati intercalati */
	for (int i = 0; i <= short_len; i++) {
		int off = 0;
		for (int b = 0; b < nb; b++) {
			int bl = short_len + (b >= n_short ? 1 : 0);
			if (i < bl)
				out[pos++] = data[off + i];
			off += bl;
		}
	}
	/* correzione intercalata: si calcola blocco per blocco e si mette al suo posto */
	int off = 0;
	for (int b = 0; b < nb; b++) {
		int bl = short_len + (b >= n_short ? 1 : 0);
		dw_qr_reed_solomon(data + off, bl, el, ecc_buf);
		for (int i = 0; i < el; i++)
			out[dcw + i * nb + b] = ecc_buf[i];
		off += bl;
	}
}

/* bit dei codeword nei moduli liberi: coppie di colonne da destra, a zig-zag (la prima
 * coppia sale), saltando la colonna 6 del timing; i bit di resto restano chiari */
static void place_data(dw_qr *q, const uint8_t *cw, int n_cw)
{
	int n = q->size, bit = 0, total_bits = n_cw * 8;
	bool up = true;
	for (int right = n - 1; right >= 1; right -= 2) {
		if (right == 6)
			right = 5;
		for (int k = 0; k < n; k++) {
			int y = up ? n - 1 - k : k;
			for (int j = 0; j < 2; j++) {
				int x = right - j;
				if (q->fn[y * n + x])
					continue;
				bool dark = bit < total_bits && ((cw[bit >> 3] >> (7 - (bit & 7))) & 1);
				q->mod[y * n + x] = dark ? 1 : 0;
				bit++;
			}
		}
		up = !up;
	}
}

bool dw_qr_mask_bit(int m, int x, int y)
{
	switch (m) {
	case 0: return (x + y) % 2 == 0;
	case 1: return y % 2 == 0;
	case 2: return x % 3 == 0;
	case 3: return (x + y) % 3 == 0;
	case 4: return (x / 3 + y / 2) % 2 == 0;
	case 5: return (x * y) % 2 + (x * y) % 3 == 0;
	case 6: return ((x * y) % 2 + (x * y) % 3) % 2 == 0;
	case 7: return ((x + y) % 2 + (x * y) % 3) % 2 == 0;
	default: return false;
	}
}

static void apply_mask(dw_qr *q, int m)
{
	int n = q->size;
	for (int y = 0; y < n; y++)
		for (int x = 0; x < n; x++)
			if (!q->fn[y * n + x] && dw_qr_mask_bit(m, x, y))
				q->mod[y * n + x] ^= 1;
}

/* ------------------------------------------------------------ penalità */

/* modulo in riga (horizontal) o colonna; fuori dal simbolo = chiaro */
static int at(const dw_qr *q, bool horizontal, int line, int i)
{
	return horizontal ? dw_qr_dark(q, i, line) : dw_qr_dark(q, line, i);
}

int dw_qr_penalty(const dw_qr *q)
{
	int n = q->size, score = 0;
	for (int pass = 0; pass < 2; pass++) {
		bool h = pass == 0;
		for (int line = 0; line < n; line++) {
			/* regola 1: cinque o più moduli uguali di fila: 3 + quanti oltre i cinque */
			int run = 1;
			for (int i = 1; i <= n; i++) {
				if (i < n && at(q, h, line, i) == at(q, h, line, i - 1)) {
					run++;
					continue;
				}
				if (run >= 5)
					score += 3 + (run - 5);
				run = 1;
			}
			/* regola 3: 1:1:3:1:1 (scuro, chiaro, tre scuri, chiaro, scuro) con quattro chiari
			 * da una parte; fuori dal simbolo è chiaro (il margine) */
			static const int pat[7] = {1, 0, 1, 1, 1, 0, 1};
			for (int i = -4; i + 7 <= n + 4; i++) {
				bool core = true;
				for (int k = 0; k < 7 && core; k++)
					core = at(q, h, line, i + k) == pat[k];
				if (!core)
					continue;
				bool before = true, after = true;
				for (int k = 1; k <= 4; k++) {
					before = before && !at(q, h, line, i - k);
					after = after && !at(q, h, line, i + 6 + k);
				}
				if (before)
					score += 40;
				if (after)
					score += 40;
			}
		}
	}
	/* regola 2: quadrati 2x2 dello stesso colore */
	for (int y = 0; y + 1 < n; y++)
		for (int x = 0; x + 1 < n; x++) {
			int c = q->mod[y * n + x];
			if (c == q->mod[y * n + x + 1] && c == q->mod[(y + 1) * n + x] && c == q->mod[(y + 1) * n + x + 1])
				score += 3;
		}
	/* regola 4: lontananza dal 50% di scuri, a passi del 5% */
	int dark = 0;
	for (int i = 0; i < n * n; i++)
		dark += q->mod[i];
	int pct = (int)((int64_t)dark * 100 / (n * n));
	score += 10 * (abs(pct - 50) / 5);
	return score;
}

/* ------------------------------------------------------------ codifica */

dw_err dw_qr_encode(const uint8_t *data, size_t len, dw_qr_ecc ecc, int min_version, int max_version, int mask,
                    dw_qr *q)
{
	if (!q || (!data && len) || !ecc_ok((int)ecc) || !version_ok(min_version) || !version_ok(max_version) ||
	    min_version > max_version || mask < -1 || mask > 7)
		return DW_ERR_INVALID;
	int v = min_version;
	while (v <= max_version && len > (size_t)dw_qr_byte_capacity(v, ecc))
		v++;
	if (v > max_version)
		return DW_ERR_BUFFER;

	/* flusso di bit: modalità byte (0100), contatore, byte, fine (fino a 4 zeri), poi
	 * allineamento al byte e riempimento con 0xEC 0x11 alternati */
	static const uint8_t pad[2] = {0xec, 0x11};
	uint8_t dbuf[TOTAL_CODEWORDS_MAX], cw[TOTAL_CODEWORDS_MAX];
	int dcw = dw_qr_data_codewords(v, ecc), total = dw_qr_total_codewords(v);
	memset(dbuf, 0, sizeof(dbuf));
	bit_writer w = {dbuf, dcw * 8, 0};
	put_bits(&w, 0x4, 4);
	put_bits(&w, (uint32_t)len, count_bits(v));
	for (size_t i = 0; i < len; i++)
		put_bits(&w, data[i], 8);
	int left = w.cap_bits - w.bits;
	put_bits(&w, 0, left < 4 ? left : 4);
	w.bits = (w.bits + 7) & ~7;
	for (int i = 0; w.bits < w.cap_bits; i++)
		put_bits(&w, pad[i & 1], 8);
	make_codewords(dbuf, v, ecc, cw);

	q->version = v;
	q->size = DW_QR_SIZE(v);
	q->ecc = ecc;
	q->data_codewords = dcw;
	q->ecc_codewords = total - dcw;
	draw_function_patterns(q);
	place_data(q, cw, total);

	int best = mask;
	if (best < 0) {
		int best_score = 0;
		for (int m = 0; m < 8; m++) {
			apply_mask(q, m);
			draw_format(q, dw_qr_format_bits(ecc, m));
			int s = dw_qr_penalty(q);
			if (best < 0 || s < best_score) {
				best = m;
				best_score = s;
			}
			apply_mask(q, m); /* la maschera è uno XOR: la seconda volta la toglie */
		}
	}
	apply_mask(q, best);
	draw_format(q, dw_qr_format_bits(ecc, best));
	q->mask = best;
	memset(dbuf, 0, sizeof(dbuf)); /* il testo può essere riservato */
	memset(cw, 0, sizeof(cw));
	return DW_OK;
}
