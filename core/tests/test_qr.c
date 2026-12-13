/* SPDX-License-Identifier: AGPL-3.0-or-later
 * Codice QR (dw/qr.h): tabelle e vettori noti della norma, struttura del simbolo e un
 * piccolo lettore scritto qui a parte (pattern fissi propri, lettura a zig-zag, blocchi,
 * sindromi Reed-Solomon, modalità byte) che rilegge quello che l'encoder ha scritto.
 *
 * Con la variabile d'ambiente DW_QR_PGM=PREFISSO i simboli di prova finiscono anche in
 * file PGM (4 px per modulo, margine di 4 moduli) da rileggere con un lettore esterno,
 * per esempio: ffmpeg -i PREFISSO_m.pgm -vf quirc,metadata=mode=print -f null -
 * (verifica fatta il 2026-12-08 con libquirc: tutte le 160 combinazioni di versione e
 * livello piene di dati, l'indirizzo di accesso in M e in L, la seconda copia del formato;
 * docs/OSSERVAZIONI.md).
 */
#include "dwtest.h"
#include "dw/psn.h"
#include "dw/qr.h"
#include "psn_oauth.h"

#include <stdint.h>
#include <stdlib.h>

/* ------------------------------------------------------------ tabelle */

TEST(test_qr_tables)
{
	/* codeword totali (tabella 1 della norma) */
	CHECK(dw_qr_total_codewords(1) == 26);
	CHECK(dw_qr_total_codewords(2) == 44);
	CHECK(dw_qr_total_codewords(7) == 196);
	CHECK(dw_qr_total_codewords(10) == 346);
	CHECK(dw_qr_total_codewords(17) == 815);
	CHECK(dw_qr_total_codewords(19) == 991);
	CHECK(dw_qr_total_codewords(40) == 3706);
	CHECK(dw_qr_total_codewords(0) == 0 && dw_qr_total_codewords(41) == 0);
	/* capacità in byte (tabella 7; tutte le 160 combinazioni rilette giuste anche da libquirc,
	 * un lettore esterno, il 2026-12-08: vedi docs/OSSERVAZIONI.md) */
	static const struct {
		int v, l, m, q, h;
	} cap[] = {
		{1, 17, 14, 11, 7},      {2, 32, 26, 20, 14},     {5, 106, 84, 60, 44},    {10, 271, 213, 151, 119},
		{17, 644, 504, 364, 280}, {19, 792, 624, 442, 338}, {20, 858, 666, 482, 382}, {40, 2953, 2331, 1663, 1273},
	};
	for (size_t i = 0; i < sizeof(cap) / sizeof(cap[0]); i++) {
		CHECK(dw_qr_byte_capacity(cap[i].v, DW_QR_ECC_L) == cap[i].l);
		CHECK(dw_qr_byte_capacity(cap[i].v, DW_QR_ECC_M) == cap[i].m);
		CHECK(dw_qr_byte_capacity(cap[i].v, DW_QR_ECC_Q) == cap[i].q);
		CHECK(dw_qr_byte_capacity(cap[i].v, DW_QR_ECC_H) == cap[i].h);
	}
	/* ogni versione e livello: blocchi sensati e capacità crescente */
	for (int e = 0; e < 4; e++) {
		int prev = 0;
		for (int v = 1; v <= 40; v++) {
			int nb = dw_qr_blocks(v, (dw_qr_ecc)e), el = dw_qr_ecc_per_block(v, (dw_qr_ecc)e);
			int dcw = dw_qr_data_codewords(v, (dw_qr_ecc)e);
			CHECK(nb >= 1 && el >= 7 && el <= 30 && dcw > 0);
			CHECK(dcw / nb >= 1 && dcw % nb < nb);
			CHECK(dw_qr_byte_capacity(v, (dw_qr_ecc)e) > prev);
			prev = dw_qr_byte_capacity(v, (dw_qr_ecc)e);
		}
	}
	/* centri degli allineamenti (tabella E.1) */
	static const int a2[] = {6, 18}, a7[] = {6, 22, 38}, a14[] = {6, 26, 46, 66}, a17[] = {6, 30, 54, 78},
	                 a19[] = {6, 30, 58, 86}, a32[] = {6, 34, 60, 86, 112, 138}, a36[] = {6, 24, 50, 76, 102, 128, 154},
	                 a40[] = {6, 30, 58, 86, 114, 142, 170};
	static const struct {
		int v, n;
		const int *p;
	} al[] = {{2, 2, a2}, {7, 3, a7}, {14, 4, a14}, {17, 4, a17}, {19, 4, a19}, {32, 6, a32}, {36, 7, a36}, {40, 7, a40}};
	for (size_t i = 0; i < sizeof(al) / sizeof(al[0]); i++) {
		int p[7];
		CHECK(dw_qr_alignment_positions(al[i].v, p) == al[i].n);
		for (int k = 0; k < al[i].n; k++)
			CHECK(p[k] == al[i].p[k]);
	}
	int p[7];
	CHECK(dw_qr_alignment_positions(1, p) == 0);
}

static uint32_t bits_of(const char *s)
{
	uint32_t v = 0;
	for (; *s; s++)
		v = (v << 1) | (uint32_t)(*s == '1');
	return v;
}

TEST(test_qr_format_version)
{
	/* stringhe di formato della norma (tabella C.1), dal bit 14 al bit 0 */
	static const char *const l[8] = {"111011111000100", "111001011110011", "111110110101010", "111100010011101",
	                                 "110011000101111", "110001100011000", "110110001000001", "110100101110110"};
	static const char *const m[8] = {"101010000010010", "101000100100101", "101111001111100", "101101101001011",
	                                 "100010111111001", "100000011001110", "100111110010111", "100101010100000"};
	for (int i = 0; i < 8; i++) {
		CHECK(dw_qr_format_bits(DW_QR_ECC_L, i) == bits_of(l[i]));
		CHECK(dw_qr_format_bits(DW_QR_ECC_M, i) == bits_of(m[i]));
	}
	CHECK(dw_qr_format_bits(DW_QR_ECC_Q, 0) == bits_of("011010101011111"));
	CHECK(dw_qr_format_bits(DW_QR_ECC_H, 0) == bits_of("001011010001001"));
	/* informazione di versione (tabella D.1) */
	CHECK(dw_qr_version_bits(7) == bits_of("000111110010010100"));
	CHECK(dw_qr_version_bits(8) == bits_of("001000010110111100"));
	CHECK(dw_qr_version_bits(9) == bits_of("001001101010011001"));
	CHECK(dw_qr_version_bits(10) == bits_of("001010010011010011"));
	CHECK(dw_qr_version_bits(40) == bits_of("101000110001101001"));
	/* le 32 stringhe di formato sono a distanza di Hamming >= 7 fra loro */
	int min_d = 99;
	for (int a = 0; a < 32; a++)
		for (int b = a + 1; b < 32; b++) {
			uint32_t x = dw_qr_format_bits((dw_qr_ecc)(a >> 3), a & 7) ^ dw_qr_format_bits((dw_qr_ecc)(b >> 3), b & 7);
			int d = 0;
			for (; x; x &= x - 1)
				d++;
			min_d = d < min_d ? d : min_d;
		}
	CHECK(min_d >= 7);
}

TEST(test_qr_reed_solomon)
{
	/* "HELLO WORLD" in 1-M (esempio classico dei tutorial sulla norma): 16 codeword di dati, 10 di correzione */
	static const uint8_t data[16] = {32, 91, 11, 120, 209, 114, 220, 77, 67, 64, 236, 17, 236, 17, 236, 17};
	static const uint8_t want[10] = {196, 35, 39, 119, 235, 215, 231, 226, 93, 23};
	uint8_t ecc[10];
	dw_qr_reed_solomon(data, 16, 10, ecc);
	CHECK(memcmp(ecc, want, sizeof(want)) == 0);
}

/* ------------------------------------------------------------ lettore indipendente */

static uint8_t gf_exp[512], gf_log[256];

static void gf_init(void)
{
	unsigned x = 1;
	for (int i = 0; i < 255; i++) {
		gf_exp[i] = (uint8_t)x;
		gf_log[x] = (uint8_t)i;
		x <<= 1;
		if (x & 0x100)
			x ^= 0x11d;
	}
	for (int i = 255; i < 512; i++)
		gf_exp[i] = gf_exp[i - 255];
}

static uint8_t gmul(uint8_t a, uint8_t b) { return a && b ? gf_exp[gf_log[a] + gf_log[b]] : 0; }

/* sindromi di un blocco (dati + correzione): tutte nulle se il codice è giusto */
static bool rs_ok(const uint8_t *blk, int n, int el)
{
	for (int i = 0; i < el; i++) {
		uint8_t s = 0, a = gf_exp[i];
		for (int k = 0; k < n; k++)
			s = gmul(s, a) ^ blk[k];
		if (s)
			return false;
	}
	return true;
}

/* moduli fissi calcolati qui, con i centri degli allineamenti scritti a mano */
static void own_function_map(int v, int n, uint8_t *fn)
{
	memset(fn, 0, (size_t)(n * n));
	for (int y = 0; y < n; y++)
		for (int x = 0; x < n; x++) {
			bool f = (x < 9 && y < 9) || (x >= n - 8 && y < 9) || (x < 9 && y >= n - 8) || x == 6 || y == 6;
			if (v >= 7 && ((x >= n - 11 && x < n - 8 && y < 6) || (y >= n - 11 && y < n - 8 && x < 6)))
				f = true;
			fn[y * n + x] = f;
		}
	static const int a[41][8] = {[2] = {6, 18}, [7] = {6, 22, 38}, [17] = {6, 30, 54, 78}, [19] = {6, 30, 58, 86},
	                             [40] = {6, 30, 58, 86, 114, 142, 170}};
	int na = 0;
	while (na < 8 && a[v][na])
		na++;
	for (int i = 0; i < na; i++)
		for (int j = 0; j < na; j++) {
			int cx = a[v][i], cy = a[v][j];
			if ((cx < 9 && cy < 9) || (cx > n - 9 && cy < 9) || (cx < 9 && cy > n - 9))
				continue;
			for (int dy = -2; dy <= 2; dy++)
				for (int dx = -2; dx <= 2; dx++)
					fn[(cy + dy) * n + cx + dx] = 1;
		}
}

/* formato letto dalla prima copia: (livello, maschera) con la distanza minima */
static int read_format(const dw_qr *q, uint32_t *raw)
{
	uint32_t b = 0;
	for (int i = 0; i < 15; i++) {
		int x, y;
		if (i <= 5) {
			x = 8;
			y = i;
		} else if (i == 6) {
			x = 8;
			y = 7;
		} else if (i == 7) {
			x = 8;
			y = 8;
		} else if (i == 8) {
			x = 7;
			y = 8;
		} else {
			x = 14 - i;
			y = 8;
		}
		b |= (uint32_t)dw_qr_dark(q, x, y) << i;
	}
	*raw = b;
	int best = -1, best_d = 99;
	for (int k = 0; k < 32; k++) {
		uint32_t x = b ^ dw_qr_format_bits((dw_qr_ecc)(k >> 3), k & 7);
		int d = 0;
		for (; x; x &= x - 1)
			d++;
		if (d < best_d) {
			best_d = d;
			best = k;
		}
	}
	return best_d == 0 ? best : -1;
}

static uint32_t read_format_copy2(const dw_qr *q)
{
	int n = q->size;
	uint32_t b = 0;
	for (int i = 0; i < 15; i++)
		b |= (uint32_t)(i <= 7 ? dw_qr_dark(q, n - 1 - i, 8) : dw_qr_dark(q, 8, n - 15 + i)) << i;
	return b;
}

/* rilegge il simbolo: true se i dati sono quelli attesi */
static bool decode_check(const dw_qr *q, const uint8_t *want, size_t want_len)
{
	int n = q->size, v = (n - 17) / 4;
	if (n < 21 || (n - 17) % 4 || v != q->version)
		return false;
	uint32_t raw;
	int fm = read_format(q, &raw);
	if (fm < 0 || read_format_copy2(q) != raw)
		return false;
	dw_qr_ecc ecc = (dw_qr_ecc)(fm >> 3);
	int mask = fm & 7;
	if (ecc != q->ecc || mask != q->mask)
		return false;
	static uint8_t fn[DW_QR_SIZE_MAX * DW_QR_SIZE_MAX];
	own_function_map(v, n, fn);
	if (memcmp(fn, q->fn, (size_t)(n * n)) != 0)
		return false; /* i pattern fissi dell'encoder non sono quelli attesi */
	/* bit a zig-zag, smascherati */
	static uint8_t cw[4000];
	memset(cw, 0, sizeof(cw));
	int total = dw_qr_total_codewords(v), bit = 0;
	for (int pair = 0, right = n - 1; right >= 1; right -= 2, pair++) {
		if (right == 6)
			right--;
		bool up = (pair % 2) == 0;
		for (int k = 0; k < n; k++) {
			int y = up ? n - 1 - k : k;
			for (int j = 0; j < 2; j++) {
				int x = right - j;
				if (fn[y * n + x])
					continue;
				int d = dw_qr_dark(q, x, y) ^ dw_qr_mask_bit(mask, x, y);
				if (bit < total * 8 && d)
					cw[bit >> 3] |= (uint8_t)(0x80 >> (bit & 7));
				bit++;
			}
		}
	}
	if (bit < total * 8 || bit - total * 8 > 7)
		return false;
	/* blocchi: dati intercalati, poi correzione intercalata */
	int nb = dw_qr_blocks(v, ecc), el = dw_qr_ecc_per_block(v, ecc), dcw = total - nb * el;
	int sl = dcw / nb, n_short = nb - dcw % nb;
	static uint8_t data[4000];
	uint8_t blk[256];
	int doff = 0;
	for (int b = 0; b < nb; b++) {
		int bl = sl + (b >= n_short);
		for (int i = 0; i < bl; i++) {
			/* posizione del codeword i del blocco b nel flusso intercalato */
			int pos = i < sl ? i * nb + b : sl * nb + (b - n_short);
			blk[i] = cw[pos];
		}
		for (int i = 0; i < el; i++)
			blk[bl + i] = cw[dcw + i * nb + b];
		if (!rs_ok(blk, bl + el, el))
			return false;
		memcpy(data + doff, blk, (size_t)bl);
		doff += bl;
	}
	/* modalità byte */
	if ((data[0] >> 4) != 4)
		return false;
	int cbits = v <= 9 ? 8 : 16;
	uint32_t acc = 0;
	int pos = 4;
	for (int i = 0; i < cbits; i++, pos++)
		acc = (acc << 1) | ((data[pos >> 3] >> (7 - (pos & 7))) & 1);
	if (acc != want_len)
		return false;
	for (size_t k = 0; k < want_len; k++) {
		uint32_t by = 0;
		for (int i = 0; i < 8; i++, pos++)
			by = (by << 1) | ((data[pos >> 3] >> (7 - (pos & 7))) & 1);
		if (by != want[k])
			return false;
	}
	return true;
}

/* ------------------------------------------------------------ struttura */

static bool finder_ok(const dw_qr *q, int x0, int y0)
{
	for (int dy = -1; dy <= 7; dy++)
		for (int dx = -1; dx <= 7; dx++) {
			int x = x0 + dx, y = y0 + dy;
			if (x < 0 || y < 0 || x >= q->size || y >= q->size)
				continue;
			bool ring1 = dx >= 0 && dx <= 6 && dy >= 0 && dy <= 6 && (dx == 0 || dx == 6 || dy == 0 || dy == 6);
			bool core = dx >= 2 && dx <= 4 && dy >= 2 && dy <= 4;
			if (dw_qr_dark(q, x, y) != (ring1 || core))
				return false;
		}
	return true;
}

static void fake_login_url(char *url, size_t cap)
{
	char duid[DW_PSN_DUID_LEN + 1];
	snprintf(duid, sizeof(duid), "%s0123456789abcdef0123456789abcdef", dw_psn_duid_prefix);
	if (dw_psn_authorize_url(duid, url, cap) < 0)
		url[0] = '\0';
}

static void write_pgm(const dw_qr *q, const char *suffix)
{
	const char *pre = getenv("DW_QR_PGM");
	if (!pre || !pre[0])
		return;
	char path[512];
	snprintf(path, sizeof(path), "%s_%s.pgm", pre, suffix);
	FILE *f = fopen(path, "wb");
	if (!f)
		return;
	int px = 4, side = (q->size + 2 * DW_QR_QUIET) * px;
	fprintf(f, "P5\n%d %d\n255\n", side, side);
	for (int y = 0; y < side; y++)
		for (int x = 0; x < side; x++)
			fputc(dw_qr_dark(q, x / px - DW_QR_QUIET, y / px - DW_QR_QUIET) ? 0 : 255, f);
	fclose(f);
}

TEST(test_qr_structure)
{
	gf_init();
	char url[2048];
	fake_login_url(url, sizeof(url));
	size_t len = strlen(url);
	CHECK(len > 500 && len < 700);
	dw_qr *q = (dw_qr *)malloc(sizeof(*q));
	CHECK(q != NULL);
	if (!q)
		return;
	/* l'indirizzo di accesso: versione 19 con M, 17 con L; sta nello schermo della Vita
	 * (544 px di altezza) con moduli da 5 px e il margine di 4 moduli */
	CHECK(dw_qr_encode((const uint8_t *)url, len, DW_QR_ECC_M, 1, 40, -1, q) == DW_OK);
	CHECK(q->version == 19 && q->size == 93 && q->ecc == DW_QR_ECC_M && q->mask >= 0 && q->mask <= 7);
	CHECK((q->size + 2 * DW_QR_QUIET) * 5 <= 544);
	CHECK(finder_ok(q, 0, 0) && finder_ok(q, q->size - 7, 0) && finder_ok(q, 0, q->size - 7));
	for (int i = 8; i < q->size - 8; i++) /* timing */
		CHECK(dw_qr_dark(q, i, 6) == (i % 2 == 0) && dw_qr_dark(q, 6, i) == (i % 2 == 0));
	CHECK(dw_qr_dark(q, 8, q->size - 8)); /* modulo scuro */
	/* informazione di versione nei due blocchi */
	uint32_t vb1 = 0, vb2 = 0;
	for (int i = 0; i < 18; i++) {
		vb1 |= (uint32_t)dw_qr_dark(q, q->size - 11 + i % 3, i / 3) << i;
		vb2 |= (uint32_t)dw_qr_dark(q, i / 3, q->size - 11 + i % 3) << i;
	}
	CHECK(vb1 == dw_qr_version_bits(19) && vb2 == vb1);
	/* allineamento in (30, 30): centro scuro, anello chiaro, bordo scuro */
	CHECK(dw_qr_dark(q, 30, 30) && !dw_qr_dark(q, 31, 30) && dw_qr_dark(q, 32, 30));
	/* la maschera scelta è quella con meno penalità */
	int chosen = dw_qr_penalty(q);
	for (int m = 0; m < 8; m++) {
		static dw_qr other;
		CHECK(dw_qr_encode((const uint8_t *)url, len, DW_QR_ECC_M, 1, 40, m, &other) == DW_OK);
		CHECK(dw_qr_penalty(&other) >= chosen);
	}
	CHECK(decode_check(q, (const uint8_t *)url, len));
	write_pgm(q, "m");
	/* lo stesso con L: versione 17 */
	CHECK(dw_qr_encode((const uint8_t *)url, len, DW_QR_ECC_L, 1, 40, -1, q) == DW_OK);
	CHECK(q->version == 17 && q->size == 85);
	CHECK(decode_check(q, (const uint8_t *)url, len));
	write_pgm(q, "l");
	/* non sta: errore; argomenti sbagliati: errore */
	CHECK(dw_qr_encode((const uint8_t *)url, len, DW_QR_ECC_M, 1, 18, -1, q) == DW_ERR_BUFFER);
	CHECK(dw_qr_encode((const uint8_t *)url, len, DW_QR_ECC_M, 0, 40, -1, q) == DW_ERR_INVALID);
	CHECK(dw_qr_encode((const uint8_t *)url, len, DW_QR_ECC_M, 1, 40, 8, q) == DW_ERR_INVALID);
	free(q);
}

TEST(test_qr_roundtrip)
{
	gf_init();
	dw_qr *q = (dw_qr *)malloc(sizeof(*q));
	CHECK(q != NULL);
	if (!q)
		return;
	/* testi corti e lunghi, tutti i livelli, tutte le maschere, versioni con e senza
	 * informazione di versione e con blocchi di lunghezze diverse */
	uint8_t buf[2953];
	for (size_t i = 0; i < sizeof(buf); i++)
		buf[i] = (uint8_t)(i * 37 + 11);
	static const struct {
		size_t len;
		int v;
	} cases[] = {{1, 1}, {17, 1}, {20, 2}, {100, 7}, {600, 17}, {600, 19}, {2000, 40}};
	for (size_t c = 0; c < sizeof(cases) / sizeof(cases[0]); c++)
		for (int e = 0; e < 4; e++)
			for (int m = 0; m < 8; m++) {
				if (cases[c].len > (size_t)dw_qr_byte_capacity(cases[c].v, (dw_qr_ecc)e))
					continue;
				dw_err r = dw_qr_encode(buf, cases[c].len, (dw_qr_ecc)e, cases[c].v, cases[c].v, m, q);
				CHECK(r == DW_OK);
				if (r != DW_OK)
					continue;
				bool ok = decode_check(q, buf, cases[c].len);
				CHECK(ok);
				if (!ok)
					fprintf(stderr, "  QR: rilettura fallita: %u byte, versione %d, livello %d, maschera %d\n",
					        (unsigned)cases[c].len, cases[c].v, e, m);
			}
	/* versione più piccola possibile, scelta da sola */
	CHECK(dw_qr_encode(buf, 17, DW_QR_ECC_L, 1, 40, -1, q) == DW_OK && q->version == 1);
	CHECK(dw_qr_encode(buf, 18, DW_QR_ECC_L, 1, 40, -1, q) == DW_OK && q->version == 2);
	CHECK(dw_qr_encode(buf, 2953, DW_QR_ECC_L, 1, 40, -1, q) == DW_OK && q->version == 40);
	CHECK(decode_check(q, buf, 2953));
	write_pgm(q, "v40");
	CHECK(dw_qr_encode(buf, 2954, DW_QR_ECC_L, 1, 40, -1, q) == DW_ERR_BUFFER);
	free(q);
}
