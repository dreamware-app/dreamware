/* SPDX-License-Identifier: AGPL-3.0-or-later
 * dwcli — prova del microfono dal PC (passo 1 di research_notes/Microfono/proposta.md):
 * durante uno stream (play, stream, psn-connect) manda alla PS5 un file Ogg Opus
 * preparato sul PC (scripts/mic-file.ps1: frame da 10 ms, CBR 32 kbit/s, 40 byte),
 * un frame ogni 10 ms, col microfono del core (dw/mic.h). Il file ricomincia da capo
 * finché dura lo stream.
 *
 * Varianti per la prova: mono o stereo, 48 o 16 kHz (sono nel file: le sceglie lo
 * script), terzo byte di MIC_TOGGLE 0 o 1, i due "muto" iniziali di chiaki-ng, buchi
 * (tratti senza pacchetti, come farà il gate della Vita) e microfono che si alterna fra
 * attivo e muto (per vedere le notifiche della PS5).
 */
#ifndef DW_PC_MIC_CLI_H
#define DW_PC_MIC_CLI_H

#include "dw/stream.h"
#include "ogg_opus.h"

typedef struct {
	const char *path;     /* --mic FILE.opus (NULL = niente microfono) */
	int active_byte;      /* --mic-byte 0|1: terzo byte di MIC_TOGGLE per "attivo" */
	bool startup_mutes;   /* --mic-iniziali: due MIC_TOGGLE "muto" all'inizio */
	int gap_on_ms;        /* --mic-buchi ON:OFF: ON ms di pacchetti, poi OFF ms senza */
	int gap_off_ms;
	int toggle_s;         /* --mic-alterna S: attivo e muto a turno ogni S secondi (0 = no) */
} dw_mic_cli_opts;

typedef struct {
	dw_mic_cli_opts o;
	dw_ogg_in in;
	dw_stream *st;
	bool want;            /* stato chiesto al core */
	bool running;         /* il tempo del file è partito (microfono attivo la prima volta) */
	uint64_t t0;          /* istante del frame 0 */
	uint64_t k;           /* prossimo frame del tempo (uno ogni 10 ms) */
	uint64_t next_toggle;
	uint32_t pushed;      /* frame consegnati al core */
	uint32_t gap_skipped; /* frame non mandati per i buchi */
	uint32_t off_skipped; /* frame non mandati col microfono muto */
	uint32_t behind;      /* frame saltati perché il ciclo è rimasto indietro */
	uint32_t refused;     /* frame rifiutati dalla coda del core (piena) */
	uint32_t laps;        /* giri completi del file */
	uint32_t toggles;     /* cambi fatti con --mic-alterna */
} dw_mic_cli;

/* Legge e controlla il file (40 byte, CELT, 10 ms, un frame per pacchetto) e stampa
 * cosa contiene. false = file non adatto, motivo già stampato. */
bool dw_mic_cli_open(dw_mic_cli *m, const dw_mic_cli_opts *o);
/* Stream avviato: opzioni di prova nel core e microfono acceso. */
void dw_mic_cli_attach(dw_mic_cli *m, dw_stream *st);
/* Nel ciclo dello stream, a ogni giro (dopo dw_stream_poll con un'attesa di pochi ms). */
void dw_mic_cli_tick(dw_mic_cli *m);
/* Riepilogo (dopo lo stream; i contatori del core restano in st). */
void dw_mic_cli_report(const dw_mic_cli *m, const dw_stream *st);
void dw_mic_cli_close(dw_mic_cli *m);

#endif /* DW_PC_MIC_CLI_H */
