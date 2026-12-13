/* SPDX-License-Identifier: AGPL-3.0-or-later
 * Dreamware — audio sulla Vita: Opus (libopus) verso sceAudioOut.
 *
 * Modello a prelievo: il thread di rete accoda i frame Opus (dwa_push, senza
 * attese); un thread audio sul core 2 tiene pieno il dispositivo a blocchi da
 * 4 ms. Coda, decisioni (frame già mascherati, raffica, deriva, silenzio),
 * dissolvenze e contatori sono nel core (dw/aplay.h, provati sul PC); qui restano
 * libopus, la porta audio, il thread e il lock della coda.
 *
 * Modo (comando di prova "audiomodo 0|1", di serie 1): 0 = come fino al
 * 2026-12-10, 1 = niente frame tenuti dopo le pause (solo col ritardo cronico),
 * mai dietro al modo 0, dissolvenze sugli scarti, silenzi morbidi. Vale dal
 * frame successivo anche a partita in corso e resta per le partite dopo, fino
 * al riavvio di Dreamware (non si salva).
 */
#ifndef DW_PROBE_AUDIO_VITA_H
#define DW_PROBE_AUDIO_VITA_H

#include "dw/aplay.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct {
	dw_aplay_stats p; /* coda, decisioni, raccordi, età al prelievo (core) */
	uint32_t gen;     /* cambia a ogni dwa_start: le differenze non attraversano due partite */
	uint32_t xruns;   /* blocchi preparati in ritardo: il dispositivo è rimasto senza campioni */
	uint32_t outputs;
	uint32_t out_errors; /* sceAudioOutOutput fallita */
	int out_last_error;
	uint32_t opus_ops; /* chiamate a libopus (decodifiche, anche anticipate, e PLC), per la media */
	uint64_t decode_us_total, decode_us_max;
} dwa_stats;

/* channels/rate/frame_samples dall'intestazione audio dello STREAMINFO;
 * target: frame in coda all'avvio (2 = 20 ms con i frame da 10 ms). */
bool dwa_start(unsigned channels, unsigned rate, unsigned frame_samples, unsigned target);
/* Un frame Opus con il suo indice (opus NULL = frame perso, da mascherare). */
void dwa_push(const uint8_t *opus, size_t len, uint16_t seq);
void dwa_stop(void);
dwa_stats dwa_get_stats(void);
/* Comando di prova: 0 = comportamento di prima, 1 = nuovo (di serie). Da qualunque thread,
 * senza attese: il thread audio lo legge a ogni blocco e lo usa dal prelievo successivo. */
void dwa_set_mode(int mode);
int dwa_get_mode(void);
const char *dwa_mode_name(int mode);

#endif
