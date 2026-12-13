/* SPDX-License-Identifier: AGPL-3.0-or-later */
#include "ogg_opus.h"

#include <stdlib.h>
#include <string.h>
#include <time.h>

static uint32_t crc_table[256];

static void crc_init(void)
{
	if (crc_table[1])
		return;
	for (uint32_t i = 0; i < 256; i++) {
		uint32_t r = i << 24;
		for (int b = 0; b < 8; b++)
			r = (r & 0x80000000u) ? (r << 1) ^ 0x04c11db7u : r << 1;
		crc_table[i] = r;
	}
}

static uint32_t crc_update(uint32_t crc, const uint8_t *p, size_t n)
{
	for (size_t i = 0; i < n; i++)
		crc = (crc << 8) ^ crc_table[((crc >> 24) ^ p[i]) & 0xff];
	return crc;
}

static void le16(uint8_t *p, uint16_t v)
{
	p[0] = (uint8_t)v;
	p[1] = (uint8_t)(v >> 8);
}
static void le32(uint8_t *p, uint32_t v)
{
	for (int i = 0; i < 4; i++)
		p[i] = (uint8_t)(v >> (8 * i));
}
static void le64(uint8_t *p, uint64_t v)
{
	for (int i = 0; i < 8; i++)
		p[i] = (uint8_t)(v >> (8 * i));
}

/* Una pagina con un solo pacchetto. flags: 0x02 inizio, 0x04 fine del flusso.
 * Con un sink una pagina scartata non è un errore, salvo le intestazioni
 * (critical): senza di quelle il flusso non si può decodificare. */
static bool write_page(dw_ogg *o, uint8_t flags, const uint8_t *data, size_t len, bool critical)
{
	size_t nseg = len / 255 + 1;
	if (!o->ok || nseg > 255)
		return false;
	uint8_t hdr[27 + 255];
	memcpy(hdr, "OggS", 4);
	hdr[4] = 0;
	hdr[5] = flags;
	le64(hdr + 6, o->granule);
	le32(hdr + 14, o->serial);
	le32(hdr + 18, o->seq++);
	le32(hdr + 22, 0);
	hdr[26] = (uint8_t)nseg;
	for (size_t i = 0; i + 1 < nseg; i++)
		hdr[27 + i] = 255;
	hdr[27 + nseg - 1] = (uint8_t)(len % 255);
	uint32_t crc = crc_update(crc_update(0, hdr, 27 + nseg), data, len);
	le32(hdr + 22, crc);
	if (o->sink) {
		if (!o->sink(o->sink_ctx, hdr, 27 + nseg, data, len)) {
			if (critical)
				o->ok = false;
			else
				o->dropped++;
			return o->ok && !critical;
		}
		return true;
	}
	if (fwrite(hdr, 1, 27 + nseg, o->f) != 27 + nseg || (len && fwrite(data, 1, len, o->f) != len))
		o->ok = false;
	return o->ok;
}

static bool is_open(const dw_ogg *o)
{
	return o->f || o->sink;
}

static bool write_head(dw_ogg *o, unsigned channels, unsigned rate);

bool dw_ogg_open(dw_ogg *o, const char *path, unsigned channels, unsigned rate)
{
	memset(o, 0, sizeof(*o));
	crc_init();
	if (channels < 1 || channels > 2)
		return false;
	o->f = fopen(path, "wb");
	if (!o->f)
		return false;
	o->owns_file = true;
	if (!write_head(o, channels, rate)) {
		fclose(o->f);
		o->f = NULL;
		return false;
	}
	return true;
}

bool dw_ogg_open_sink(dw_ogg *o, dw_ogg_sink sink, void *ctx, unsigned channels, unsigned rate)
{
	memset(o, 0, sizeof(*o));
	crc_init();
	if (!sink || channels < 1 || channels > 2)
		return false;
	o->sink = sink;
	o->sink_ctx = ctx;
	if (!write_head(o, channels, rate)) {
		o->sink = NULL;
		return false;
	}
	return true;
}

static uint32_t new_serial(void)
{
	/* serial diversi fra catture, così due file concatenati restano validi */
	uint32_t s = (uint32_t)time(NULL) * 2654435761u ^ (uint32_t)clock() ^ (uint32_t)(uintptr_t)&s;
	return s ? s : 0x44574d52; /* "DWMR" */
}

static bool write_head(dw_ogg *o, unsigned channels, unsigned rate)
{
	o->ok = true;
	o->serial = new_serial();
	uint8_t head[19];
	memcpy(head, "OpusHead", 8);
	head[8] = 1;                  /* versione */
	head[9] = (uint8_t)channels;
	le16(head + 10, 0);           /* pre-skip */
	le32(head + 12, rate);        /* frequenza originale */
	le16(head + 16, 0);           /* guadagno */
	head[18] = 0;                 /* mappatura dei canali: mono/stereo */
	return write_page(o, 0x02, head, sizeof(head), true);
}

/* Pagina OpusTags: al primo pacchetto, oppure alla chiusura con il flag di fine
 * se non è mai arrivato audio (il flusso resta valido). */
static bool write_tags(dw_ogg *o, uint8_t flags)
{
	if (o->tags_written)
		return o->ok;
	o->tags_written = true;
	uint8_t tags[8 + 4 + 9 + 4];
	memcpy(tags, "OpusTags", 8);
	le32(tags + 8, 9);
	memcpy(tags + 12, "Dreamware", 9);
	le32(tags + 21, 0);
	return write_page(o, flags, tags, sizeof(tags), true);
}

static bool flush_held(dw_ogg *o, uint8_t flags)
{
	if (!o->held_len)
		return o->ok;
	o->granule += o->held_samples;
	bool r = write_page(o, flags, o->held, o->held_len, false);
	o->held_len = 0;
	if (r)
		o->packets++;
	return r;
}

bool dw_ogg_packet(dw_ogg *o, const uint8_t *pkt, size_t len, unsigned samples)
{
	if (!is_open(o) || len == 0 || len > sizeof(o->held))
		return false;
	if (!write_tags(o, 0))
		return false;
	o->last_toc = pkt[0];
	o->have_toc = true;
	if (o->sink) {
		/* dal vivo: niente pacchetto trattenuto, si scrive subito; il granule
		 * avanza anche se il sink scarta la pagina (la linea del tempo resta) */
		o->granule += samples;
		uint32_t dropped = o->dropped;
		if (!write_page(o, 0, pkt, len, false))
			return false;
		if (o->dropped == dropped)
			o->packets++;
		return true;
	}
	if (!flush_held(o, 0))
		return false;
	memcpy(o->held, pkt, len);
	o->held_len = len;
	o->held_samples = samples;
	return true;
}

bool dw_ogg_lost(dw_ogg *o, unsigned samples)
{
	if (!is_open(o) || !o->have_toc)
		return false;
	/* stessa configurazione e stessi canali dell'ultimo pacchetto, codice 0 */
	uint8_t toc = (uint8_t)(o->last_toc & 0xfc);
	if (!dw_ogg_packet(o, &toc, 1, samples))
		return false;
	o->last_toc = toc;
	o->lost++;
	return true;
}

bool dw_ogg_close(dw_ogg *o)
{
	if (!is_open(o))
		return false;
	bool ok = o->tags_written ? flush_held(o, 0x04) : write_tags(o, 0x04);
	if (o->owns_file && fclose(o->f) != 0)
		ok = false;
	o->f = NULL;
	o->sink = NULL;
	return ok && o->ok;
}

/* ------------------------------------------------------------ lettura */

static uint32_t rd_le32(const uint8_t *p)
{
	return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

static bool in_fail(dw_ogg_in *in, const char *msg)
{
	snprintf(in->err, sizeof(in->err), "%s", msg);
	return false;
}

/* un pacchetto completo: intestazioni o audio */
static bool in_packet(dw_ogg_in *in, size_t nth, const uint8_t *p, size_t n)
{
	if (nth == 0) {
		if (n < 19 || memcmp(p, "OpusHead", 8) != 0)
			return in_fail(in, "il primo pacchetto non è OpusHead: non è un file Opus");
		in->channels = p[9];
		in->pre_skip = (unsigned)(p[10] | p[11] << 8);
		in->input_rate = rd_le32(p + 12);
		return true;
	}
	if (nth == 1) {
		if (n < 8 || memcmp(p, "OpusTags", 8) != 0)
			return in_fail(in, "il secondo pacchetto non è OpusTags");
		return true;
	}
	if (n == 0 || n > 0xFFFF)
		return in_fail(in, "pacchetto audio vuoto o troppo lungo");
	if (in->count == in->cap) {
		size_t nc = in->cap ? in->cap * 2 : 1024;
		uint32_t *no = (uint32_t *)realloc(in->off, nc * sizeof(*no));
		if (!no)
			return in_fail(in, "memoria esaurita");
		in->off = no;
		uint16_t *nl = (uint16_t *)realloc(in->len, nc * sizeof(*nl));
		if (!nl)
			return in_fail(in, "memoria esaurita");
		in->len = nl;
		in->cap = nc;
	}
	if (in->data_len + n > in->data_cap) {
		size_t nc = in->data_cap ? in->data_cap * 2 : 64 * 1024;
		while (nc < in->data_len + n)
			nc *= 2;
		uint8_t *nd = (uint8_t *)realloc(in->data, nc);
		if (!nd)
			return in_fail(in, "memoria esaurita");
		in->data = nd;
		in->data_cap = nc;
	}
	memcpy(in->data + in->data_len, p, n);
	in->off[in->count] = (uint32_t)in->data_len;
	in->len[in->count] = (uint16_t)n;
	in->count++;
	in->data_len += n;
	return true;
}

bool dw_ogg_in_parse(dw_ogg_in *in, const uint8_t *buf, size_t n)
{
	memset(in, 0, sizeof(*in));
	crc_init();
	uint8_t *pk = NULL; /* pacchetto in costruzione (può continuare nella pagina dopo) */
	size_t pk_len = 0, pk_cap = 0, nth = 0, pos = 0;
	uint32_t serial = 0;
	bool have_serial = false, ok = true;
	while (ok && pos < n) {
		if (n - pos < 27 || memcmp(buf + pos, "OggS", 4) != 0 || buf[pos + 4] != 0) {
			ok = in_fail(in, "pagina Ogg non valida");
			break;
		}
		const uint8_t *h = buf + pos;
		size_t nseg = h[26], hlen = 27 + nseg;
		if (n - pos < hlen) {
			ok = in_fail(in, "file tagliato (intestazione di pagina)");
			break;
		}
		size_t body = 0;
		for (size_t i = 0; i < nseg; i++)
			body += h[27 + i];
		if (n - pos - hlen < body) {
			ok = in_fail(in, "file tagliato (dati di pagina)");
			break;
		}
		/* CRC calcolato col suo campo a zero */
		static const uint8_t zero4[4] = {0, 0, 0, 0};
		uint32_t crc = crc_update(crc_update(crc_update(0, h, 22), zero4, 4), h + 26, hlen - 26);
		crc = crc_update(crc, h + hlen, body);
		if (crc != rd_le32(h + 22)) {
			ok = in_fail(in, "CRC di una pagina sbagliato: file rovinato");
			break;
		}
		uint32_t s = rd_le32(h + 14);
		if (!have_serial) {
			serial = s;
			have_serial = true;
		}
		if (s == serial) {
			const uint8_t *d = h + hlen;
			for (size_t i = 0; i < nseg && ok; i++) {
				size_t seg = h[27 + i];
				if (pk_len + seg > pk_cap) {
					size_t nc = pk_cap ? pk_cap * 2 : 4096;
					while (nc < pk_len + seg)
						nc *= 2;
					uint8_t *np = (uint8_t *)realloc(pk, nc);
					if (!np) {
						ok = in_fail(in, "memoria esaurita");
						break;
					}
					pk = np;
					pk_cap = nc;
				}
				memcpy(pk + pk_len, d, seg);
				pk_len += seg;
				d += seg;
				if (seg < 255) { /* fine del pacchetto */
					ok = in_packet(in, nth++, pk, pk_len);
					pk_len = 0;
				}
			}
		}
		pos += hlen + body;
	}
	free(pk);
	if (ok && in->count == 0)
		ok = in_fail(in, nth < 2 ? "intestazioni Opus mancanti" : "nessun pacchetto audio");
	if (!ok) {
		char keep[sizeof(in->err)];
		memcpy(keep, in->err, sizeof(keep));
		dw_ogg_in_free(in);
		memcpy(in->err, keep, sizeof(keep));
	}
	return ok;
}

bool dw_ogg_in_load(dw_ogg_in *in, const char *path)
{
	memset(in, 0, sizeof(*in));
	FILE *f = fopen(path, "rb");
	if (!f)
		return in_fail(in, "file non trovato o non leggibile");
	uint8_t *buf = NULL;
	size_t len = 0, cap = 0;
	bool ok = true;
	while (ok) {
		if (len == cap) {
			size_t nc = cap ? cap * 2 : 256 * 1024;
			if (nc > 64u * 1024 * 1024) {
				ok = in_fail(in, "file troppo grande (oltre 64 MB)");
				break;
			}
			uint8_t *nb = (uint8_t *)realloc(buf, nc);
			if (!nb) {
				ok = in_fail(in, "memoria esaurita");
				break;
			}
			buf = nb;
			cap = nc;
		}
		size_t r = fread(buf + len, 1, cap - len, f);
		len += r;
		if (r == 0)
			break;
	}
	fclose(f);
	if (ok)
		ok = dw_ogg_in_parse(in, buf, len);
	free(buf);
	return ok;
}

void dw_ogg_in_free(dw_ogg_in *in)
{
	free(in->data);
	free(in->off);
	free(in->len);
	memset(in, 0, sizeof(*in));
}

void dw_opus_toc_parse(uint8_t toc, dw_opus_toc *t)
{
	unsigned config = toc >> 3;
	static const unsigned silk_us[4] = {10000, 20000, 40000, 60000};
	static const unsigned celt_us[4] = {2500, 5000, 10000, 20000};
	if (config < 12) { /* SILK: stretta, media, larga */
		t->mode = 0;
		t->bandwidth = (int)(config / 4);
		t->frame_us = silk_us[config % 4];
	} else if (config < 16) { /* ibrido: superlarga, piena */
		t->mode = 1;
		t->bandwidth = config < 14 ? 3 : 4;
		t->frame_us = config % 2 ? 20000 : 10000;
	} else { /* CELT: stretta, larga, superlarga, piena */
		static const int bw[4] = {0, 2, 3, 4};
		t->mode = 2;
		t->bandwidth = bw[(config - 16) / 4];
		t->frame_us = celt_us[config % 4];
	}
	t->stereo = (toc >> 2) & 1;
	t->code = toc & 3;
}

const char *dw_opus_mode_name(int mode)
{
	return mode == 0 ? "SILK" : mode == 1 ? "ibrido" : "CELT";
}

const char *dw_opus_bw_name(int bandwidth)
{
	static const char *const n[5] = {"banda stretta (4 kHz)", "banda media (6 kHz)", "banda larga (8 kHz)",
	                                 "banda superlarga (12 kHz)", "banda piena (20 kHz)"};
	return bandwidth >= 0 && bandwidth < 5 ? n[bandwidth] : "?";
}
