/* SPDX-License-Identifier: AGPL-3.0-or-later
 * Test di pc/ogg_opus.c: rilegge i file con un parser indipendente (CRC bit per
 * bit, lacing, flag, granule, numeri di sequenza). I file restano nella cartella
 * corrente (test_ogg_*.opus) per controllarli anche con ffprobe/ffmpeg. */
#include "ogg_opus.h"

#include <stdlib.h>
#include <string.h>

static int failures, checks;
#define CHECK(c)                                                                  \
	do {                                                                          \
		checks++;                                                                 \
		if (!(c)) {                                                               \
			failures++;                                                           \
			fprintf(stderr, "  FALLITO %s:%d: %s\n", __FILE__, __LINE__, #c);     \
		}                                                                         \
	} while (0)

typedef struct {
	uint8_t flags;
	uint64_t granule;
	uint32_t serial, seq;
	size_t plen; /* lunghezza del pacchetto (uno per pagina) */
	int nseg;
	uint8_t lacing[255];
	uint8_t first; /* primo byte del pacchetto */
	char magic[9];
	bool crc_ok;
} page;

static uint32_t crc_bitwise(const uint8_t *p, size_t n)
{
	uint32_t crc = 0;
	for (size_t i = 0; i < n; i++) {
		crc ^= (uint32_t)p[i] << 24;
		for (int b = 0; b < 8; b++)
			crc = (crc & 0x80000000u) ? (crc << 1) ^ 0x04c11db7u : crc << 1;
	}
	return crc;
}

static uint64_t rd_le(const uint8_t *p, int n)
{
	uint64_t v = 0;
	for (int i = n - 1; i >= 0; i--)
		v = v << 8 | p[i];
	return v;
}

/* Legge tutte le pagine del file; ritorna il numero di pagine (-1 se malformato). */
static int read_pages(const char *path, page *out, int max)
{
	FILE *f = fopen(path, "rb");
	if (!f)
		return -1;
	static uint8_t buf[1 << 16];
	size_t n = fread(buf, 1, sizeof(buf), f);
	fclose(f);
	size_t off = 0;
	int count = 0;
	while (off < n) {
		if (count >= max || off + 27 > n || memcmp(buf + off, "OggS", 4) != 0 || buf[off + 4] != 0)
			return -1;
		page *p = &out[count];
		memset(p, 0, sizeof(*p));
		p->flags = buf[off + 5];
		p->granule = rd_le(buf + off + 6, 8);
		p->serial = (uint32_t)rd_le(buf + off + 14, 4);
		p->seq = (uint32_t)rd_le(buf + off + 18, 4);
		uint32_t crc = (uint32_t)rd_le(buf + off + 22, 4);
		p->nseg = buf[off + 26];
		if (off + 27 + (size_t)p->nseg > n)
			return -1;
		memcpy(p->lacing, buf + off + 27, (size_t)p->nseg);
		for (int i = 0; i < p->nseg; i++)
			p->plen += p->lacing[i];
		size_t total = 27 + (size_t)p->nseg + p->plen;
		if (off + total > n)
			return -1;
		uint8_t tmp[27 + 255 + 65536];
		memcpy(tmp, buf + off, total);
		memset(tmp + 22, 0, 4);
		p->crc_ok = crc_bitwise(tmp, total) == crc;
		const uint8_t *data = buf + off + 27 + p->nseg;
		if (p->plen > 0)
			p->first = data[0];
		memcpy(p->magic, data, p->plen >= 8 ? 8 : p->plen);
		off += total;
		count++;
	}
	return count;
}

static void fill(uint8_t *p, size_t n, uint8_t toc)
{
	p[0] = toc;
	for (size_t i = 1; i < n; i++)
		p[i] = (uint8_t)(i * 7);
}

static void test_file_packets(void)
{
	const char *path = "test_ogg_pacchetti.opus";
	dw_ogg o;
	CHECK(dw_ogg_open(&o, path, 2, 48000));
	static const size_t sizes[] = {1, 254, 255, 256, 510, 600};
	uint8_t pkt[700];
	for (size_t i = 0; i < sizeof(sizes) / sizeof(sizes[0]); i++) {
		fill(pkt, sizes[i], 0xf5); /* CELT FB 10 ms stereo, codice 1 */
		CHECK(dw_ogg_packet(&o, pkt, sizes[i], 480));
	}
	CHECK(dw_ogg_lost(&o, 480));
	CHECK(dw_ogg_close(&o));
	CHECK(o.packets == 7 && o.lost == 1);

	page pg[16];
	int n = read_pages(path, pg, 16);
	CHECK(n == 9);
	if (n != 9)
		return;
	for (int i = 0; i < n; i++) {
		CHECK(pg[i].crc_ok);
		CHECK(pg[i].seq == (uint32_t)i);
		CHECK(pg[i].serial == pg[0].serial);
	}
	CHECK(pg[0].flags == 0x02 && memcmp(pg[0].magic, "OpusHead", 8) == 0 && pg[0].granule == 0);
	CHECK(pg[1].flags == 0x00 && memcmp(pg[1].magic, "OpusTags", 8) == 0 && pg[1].granule == 0);
	for (int i = 2; i < n; i++) {
		CHECK(pg[i].granule == (uint64_t)(i - 1) * 480);
		CHECK(pg[i].flags == (i == n - 1 ? 0x04 : 0x00));
	}
	/* lacing: 254 -> [254]; 255 -> [255, 0]; 256 -> [255, 1]; 510 -> [255, 255, 0] */
	CHECK(pg[3].nseg == 1 && pg[3].lacing[0] == 254);
	CHECK(pg[4].nseg == 2 && pg[4].lacing[0] == 255 && pg[4].lacing[1] == 0);
	CHECK(pg[5].nseg == 2 && pg[5].lacing[1] == 1);
	CHECK(pg[6].nseg == 3 && pg[6].lacing[2] == 0 && pg[6].plen == 510);
	CHECK(pg[7].plen == 600);
	/* frame perso: un solo byte, TOC dell'ultimo pacchetto con codice 0 */
	CHECK(pg[8].plen == 1 && pg[8].first == 0xf4);
}

static void test_file_empty(void)
{
	const char *path = "test_ogg_vuoto.opus";
	dw_ogg o;
	CHECK(dw_ogg_open(&o, path, 2, 48000));
	CHECK(!dw_ogg_lost(&o, 480)); /* prima del primo pacchetto non c'è un TOC */
	CHECK(dw_ogg_close(&o));
	page pg[4];
	int n = read_pages(path, pg, 4);
	/* senza audio il flusso termina sulla pagina OpusTags, con il flag di fine */
	CHECK(n == 2);
	if (n == 2)
		CHECK(pg[0].flags == 0x02 && pg[1].flags == 0x04 && memcmp(pg[1].magic, "OpusTags", 8) == 0 &&
		      pg[0].crc_ok && pg[1].crc_ok);
}

typedef struct {
	uint8_t buf[4096];
	size_t len;
	bool refuse;
} mem_sink;

static bool mem_write(void *ctx, const void *a, size_t na, const void *b, size_t nb)
{
	mem_sink *m = (mem_sink *)ctx;
	if (m->refuse || m->len + na + nb > sizeof(m->buf))
		return false;
	memcpy(m->buf + m->len, a, na);
	if (nb)
		memcpy(m->buf + m->len + na, b, nb);
	m->len += na + nb;
	return true;
}

static void test_reject_and_live(void)
{
	dw_ogg o;
	CHECK(!dw_ogg_open(&o, "test_ogg_canali.opus", 6, 48000)); /* mappatura 0: 1 o 2 canali */
	CHECK(!dw_ogg_open(&o, "test_ogg_canali.opus", 0, 48000));
	remove("test_ogg_canali.opus");

	/* dal vivo, verso un sink: niente pacchetto trattenuto; una pagina scartata
	 * (lettore indietro) non ferma il flusso e la linea del tempo continua */
	static mem_sink m;
	memset(&m, 0, sizeof(m));
	CHECK(dw_ogg_open_sink(&o, mem_write, &m, 2, 48000));
	uint8_t pkt[100];
	fill(pkt, sizeof(pkt), 0xf4);
	CHECK(dw_ogg_packet(&o, pkt, sizeof(pkt), 480)); /* OpusTags + pacchetto */
	CHECK(dw_ogg_packet(&o, pkt, sizeof(pkt), 480));
	m.refuse = true;
	CHECK(dw_ogg_packet(&o, pkt, sizeof(pkt), 480)); /* scartato, non è un errore */
	m.refuse = false;
	CHECK(dw_ogg_packet(&o, pkt, sizeof(pkt), 480));
	CHECK(o.packets == 3 && o.dropped == 1);
	CHECK(dw_ogg_close(&o));
	const char *path = "test_ogg_vivo.opus";
	FILE *f = fopen(path, "wb");
	CHECK(f != NULL);
	if (!f)
		return;
	fwrite(m.buf, 1, m.len, f);
	fclose(f);
	page pg[8];
	int n = read_pages(path, pg, 8);
	CHECK(n == 5);
	if (n == 5) {
		CHECK(pg[2].granule == 480 && pg[3].granule == 960 && pg[3].flags == 0 && pg[3].crc_ok);
		/* dopo la pagina scartata: granule e numero di pagina vanno avanti */
		CHECK(pg[4].granule == 1920 && pg[4].seq == 5 && pg[4].crc_ok);
	}

	/* intestazioni rifiutate: senza OpusHead il flusso non vale, apertura fallita */
	memset(&m, 0, sizeof(m));
	m.refuse = true;
	CHECK(!dw_ogg_open_sink(&o, mem_write, &m, 2, 48000));
	/* OpusTags rifiutata al primo pacchetto: errore, non una pagina scartata */
	memset(&m, 0, sizeof(m));
	CHECK(dw_ogg_open_sink(&o, mem_write, &m, 2, 48000));
	m.refuse = true;
	CHECK(!dw_ogg_packet(&o, pkt, sizeof(pkt), 480));
}

/* Pagina scritta a mano (per la lettura): segmenti di lacing già pronti, CRC giusto. */
static size_t make_page(uint8_t *out, uint8_t flags, uint32_t serial, uint32_t seq, const uint8_t *lacing, int nseg,
                        const uint8_t *data, size_t dlen)
{
	memcpy(out, "OggS", 4);
	out[4] = 0;
	out[5] = flags;
	memset(out + 6, 0, 8);
	for (int i = 0; i < 4; i++) {
		out[14 + i] = (uint8_t)(serial >> (8 * i));
		out[18 + i] = (uint8_t)(seq >> (8 * i));
		out[22 + i] = 0;
	}
	out[26] = (uint8_t)nseg;
	memcpy(out + 27, lacing, (size_t)nseg);
	memcpy(out + 27 + nseg, data, dlen);
	size_t total = 27 + (size_t)nseg + dlen;
	uint32_t crc = crc_bitwise(out, total);
	for (int i = 0; i < 4; i++)
		out[22 + i] = (uint8_t)(crc >> (8 * i));
	return total;
}

static void test_read_back(void)
{
	/* file del nostro scrittore: 300 pacchetti da 40 byte e uno da 600 (lacing 255, 255, 90) */
	const char *path = "test_ogg_lettura.opus";
	dw_ogg o;
	CHECK(dw_ogg_open(&o, path, 1, 16000));
	uint8_t pkt[700];
	for (int i = 0; i < 300; i++) {
		fill(pkt, 40, 0xb0); /* CELT banda larga, 10 ms, mono */
		pkt[1] = (uint8_t)i;
		CHECK(dw_ogg_packet(&o, pkt, 40, 480));
	}
	fill(pkt, 600, 0xf8);
	CHECK(dw_ogg_packet(&o, pkt, 600, 480));
	CHECK(dw_ogg_close(&o));
	dw_ogg_in in;
	CHECK(dw_ogg_in_load(&in, path));
	CHECK(in.channels == 1 && in.input_rate == 16000 && in.count == 301);
	bool same = in.count == 301;
	for (size_t i = 0; i < 300 && same; i++)
		same = in.len[i] == 40 && in.data[in.off[i]] == 0xb0 && in.data[in.off[i] + 1] == (uint8_t)i;
	CHECK(same);
	CHECK(in.count == 301 && in.len[300] == 600 && memcmp(in.data + in.off[300], pkt, 600) == 0);
	dw_ogg_in_free(&in);
	CHECK(!dw_ogg_in_load(&in, "test_ogg_non_esiste.opus") && in.err[0]);

	/* come ffmpeg: più pacchetti in una pagina, uno spezzato fra due pagine, un altro
	 * flusso in mezzo (ignorato) */
	static uint8_t buf[4096];
	size_t n = 0;
	uint8_t head[19] = {'O', 'p', 'u', 's', 'H', 'e', 'a', 'd', 1, 2, 0x38, 0x01, 0x80, 0xbb, 0, 0, 0, 0, 0};
	uint8_t l1[1] = {19};
	n += make_page(buf + n, 0x02, 77, 0, l1, 1, head, sizeof(head));
	uint8_t tags[16] = {'O', 'p', 'u', 's', 'T', 'a', 'g', 's', 0, 0, 0, 0, 0, 0, 0, 0};
	uint8_t l2[1] = {16};
	n += make_page(buf + n, 0, 77, 1, l2, 1, tags, sizeof(tags));
	/* pagina con due pacchetti da 40 e l'inizio (255 byte) di uno da 300 */
	uint8_t d3[40 + 40 + 255];
	fill(d3, 40, 0xfc);
	fill(d3 + 40, 40, 0xfc);
	d3[41] = 0x55;
	fill(d3 + 80, 255, 0xfc);
	uint8_t l3[3] = {40, 40, 255};
	n += make_page(buf + n, 0, 77, 2, l3, 3, d3, sizeof(d3));
	uint8_t other[5] = {1, 2, 3, 4, 5}, l4[1] = {5};
	n += make_page(buf + n, 0x02, 99, 0, l4, 1, other, sizeof(other));
	uint8_t d5[45];
	memset(d5, 0x33, sizeof(d5));
	uint8_t l5[1] = {45};
	n += make_page(buf + n, 0x01 | 0x04, 77, 3, l5, 1, d5, sizeof(d5));
	CHECK(dw_ogg_in_parse(&in, buf, n));
	CHECK(in.channels == 2 && in.input_rate == 48000 && in.pre_skip == 312 && in.count == 3);
	CHECK(in.count == 3 && in.len[0] == 40 && in.len[1] == 40 && in.data[in.off[1] + 1] == 0x55 && in.len[2] == 300);
	CHECK(in.count == 3 && in.data[in.off[2] + 255] == 0x33 && in.data[in.off[2] + 299] == 0x33);
	dw_ogg_in_free(&in);
	/* un byte cambiato: CRC sbagliato, file rifiutato */
	buf[60] ^= 1;
	CHECK(!dw_ogg_in_parse(&in, buf, n) && strstr(in.err, "CRC") != NULL);
	buf[60] ^= 1;
	/* senza OpusHead: non è un file Opus */
	CHECK(!dw_ogg_in_parse(&in, buf + 27 + 1 + 19, n - (27 + 1 + 19)));

	/* TOC: CELT piena 10 ms stereo (come chiaki-ng), CELT larga mono, SILK */
	dw_opus_toc t;
	dw_opus_toc_parse(0xf4, &t); /* config 30 */
	CHECK(t.mode == 2 && t.bandwidth == 4 && t.frame_us == 10000 && t.stereo && t.code == 0);
	dw_opus_toc_parse(0xb0, &t); /* config 22 */
	CHECK(t.mode == 2 && t.bandwidth == 2 && t.frame_us == 10000 && !t.stereo && t.code == 0);
	dw_opus_toc_parse(0x09, &t); /* config 1: SILK stretta 20 ms, codice 1 */
	CHECK(t.mode == 0 && t.bandwidth == 0 && t.frame_us == 20000 && t.code == 1);
	dw_opus_toc_parse(0x70, &t); /* config 14: ibrido piena 10 ms */
	CHECK(t.mode == 1 && t.bandwidth == 4 && t.frame_us == 10000);
}

int main(void)
{
	test_file_packets();
	test_file_empty();
	test_read_back();
	test_reject_and_live();
	printf("test_ogg: %d controlli, %d falliti\n", checks, failures);
	return failures ? 1 : 0;
}
