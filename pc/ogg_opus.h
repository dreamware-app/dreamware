/* SPDX-License-Identifier: AGPL-3.0-or-later
 * dwcli — scrittura di pacchetti Opus raw in un file Ogg Opus (RFC 7845), per
 * ascoltare e verificare l'audio dello stream con ffmpeg/ffplay. Solo PC.
 *
 * Un pacchetto per pagina. La pagina OpusTags si scrive al primo pacchetto, così
 * un flusso senza audio può chiudersi con il flag di fine proprio su di essa.
 * Pre-skip a 0: il file parte da metà del flusso del codificatore e i primi
 * millisecondi decodificati possono contenere un transitorio, ma un pre-skip
 * sposterebbe l'audio rispetto al video quando li si unisce.
 */
#ifndef DW_OGG_OPUS_H
#define DW_OGG_OPUS_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

/* Destinazione delle pagine (es. il thread scrittore della pipe di ffplay): due
 * pezzi da scrivere insieme, tutto o niente. false = pagina scartata. */
typedef bool (*dw_ogg_sink)(void *ctx, const void *a, size_t na, const void *b, size_t nb);

typedef struct {
	FILE *f;
	dw_ogg_sink sink;
	void *sink_ctx;
	uint32_t serial;
	uint32_t seq;
	uint64_t granule;
	uint8_t held[2048]; /* l'ultimo pacchetto va scritto con il flag di fine flusso */
	size_t held_len;
	unsigned held_samples;
	uint8_t last_toc; /* TOC dell'ultimo pacchetto vero, per i frame persi */
	bool have_toc;
	bool tags_written;
	uint32_t packets; /* pacchetti scritti davvero nel file */
	uint32_t lost;    /* frame persi scritti come pacchetti di solo TOC */
	uint32_t dropped; /* pagine scartate dal sink (lettore indietro) */
	bool ok;
	bool owns_file;  /* dw_ogg_close chiude il file */
} dw_ogg;

/* channels: 1 o 2 (mappatura 0); rate: frequenza originale, solo informativa. */
bool dw_ogg_open(dw_ogg *o, const char *path, unsigned channels, unsigned rate);
/* Verso un sink (dal vivo): nessun pacchetto trattenuto, e una pagina scartata
 * dal sink non è un errore (si conta in dropped) salvo per le intestazioni. */
bool dw_ogg_open_sink(dw_ogg *o, dw_ogg_sink sink, void *ctx, unsigned channels, unsigned rate);
/* Un pacchetto Opus di `samples` campioni (a 48 kHz) per pagina. */
bool dw_ogg_packet(dw_ogg *o, const uint8_t *pkt, size_t len, unsigned samples);
/* Frame perso: pacchetto di solo TOC (codice 0, frame di 0 byte), che mantiene la
 * linea del tempo. libopus lo maschera (PLC, ffplay -acodec libopus); il decoder
 * Opus interno di ffmpeg invece lo rende come silenzio. Ignorato prima del primo
 * pacchetto vero. */
bool dw_ogg_lost(dw_ogg *o, unsigned samples);
bool dw_ogg_close(dw_ogg *o);

/* --- Lettura (prova del microfono: un file Ogg Opus preparato con ffmpeg) ---
 * Tutto il file in memoria: pagine con il CRC controllato, più pacchetti per pagina e
 * pacchetti spezzati fra due pagine, solo il primo flusso logico. Il primo pacchetto
 * deve essere OpusHead, il secondo OpusTags; gli altri sono i pacchetti audio. */
typedef struct {
	unsigned channels;   /* da OpusHead */
	unsigned input_rate; /* frequenza originale dichiarata (informativa) */
	unsigned pre_skip;
	size_t count;        /* pacchetti audio */
	uint8_t *data;       /* i pacchetti uno dopo l'altro */
	uint32_t *off;       /* inizio di ogni pacchetto in data */
	uint16_t *len;       /* lunghezza di ogni pacchetto */
	size_t cap, data_len, data_cap;
	char err[128];       /* motivo, se la lettura fallisce */
} dw_ogg_in;

bool dw_ogg_in_parse(dw_ogg_in *in, const uint8_t *buf, size_t n);
bool dw_ogg_in_load(dw_ogg_in *in, const char *path);
void dw_ogg_in_free(dw_ogg_in *in);

/* Byte TOC di un pacchetto Opus (RFC 6716 par. 3.1). */
typedef struct {
	int mode;          /* 0 SILK, 1 ibrido, 2 CELT */
	int bandwidth;     /* 0 banda stretta, 1 media, 2 larga, 3 superlarga, 4 piena */
	unsigned frame_us; /* durata di un frame */
	bool stereo;
	int code;          /* 0 = un frame nel pacchetto */
} dw_opus_toc;

void dw_opus_toc_parse(uint8_t toc, dw_opus_toc *t);
const char *dw_opus_mode_name(int mode);
const char *dw_opus_bw_name(int bandwidth);

#endif
