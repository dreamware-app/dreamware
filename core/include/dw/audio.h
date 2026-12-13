/* SPDX-License-Identifier: AGPL-3.0-or-later
 * Dreamware — ricezione dell'audio dai pacchetti AV.
 *
 * Intestazione audio (v12):
 *   [0] 03 (|0x10 con 3 B di NALU info)  [1..2] packet_index  [3..4] frame_index
 *   [5..8] d: unità = d>>24, totale = ((d>>16)&0xFF)+1, F = d&0xFFFF con
 *          dimensione dell'unità = F>>8, copie FEC = (F>>4)&0xF, sorgenti = F&0xF
 *   [9] codec (05 = Opus)  [10..13] GMAC  [14..17] key_pos  [0x12] sconosciuto
 *   [0x13] tipo in chiaro (0x16 con il flag): 02 = aptiche del DualSense
 *   dati da 0x14 (0x17 con il flag): (sorgenti + copie) unità da unit_size byte,
 *   già decifrate da dw_stream.
 * Ogni unità è un pacchetto Opus "raw" (48 kHz, stereo, 480 campioni = 10 ms).
 * La sorgente i è il frame frame_index+i; la copia FEC j è il frame
 * frame_index - copie + j (frame precedenti, per coprire le perdite).
 *
 * Il ricevitore consegna ogni frame una volta sola e in ordine: le copie dei
 * frame passati colmano i buchi lasciati da pacchetti persi; i frame che nessuna
 * copia può più recuperare si segnalano come persi (il decoder li maschera, PLC).
 * Oltre DW_AUDIO_MAX_CONCEAL frame persi di fila non si segnalano uno per uno:
 * si riparte dal frame ricevuto (resyncs).
 *
 * Flussi: l'audio di gioco è 0x00 sulla PS5; altrimenti il primo tipo valido non
 * aptico, finché non arriva un pacchetto 0x00 valido. Pacchetti di altri tipi si
 * contano in packets_other e non si mescolano, perché avrebbero una numerazione
 * propria (come le aptiche, tipo 0x02).
 *
 * Statistiche per la CONGESTION: per pacchetto di rete, come chiaki-ng. Un
 * pacchetto perso conta come perso anche se le copie FEC dei successivi ne
 * recuperano i frame; si dichiara perso solo quando esce dalla finestra di
 * riordino (DW_AUDIO_STATS_WINDOW frame), quindi uno in ritardo non conta come
 * perso.
 */
#ifndef DW_AUDIO_H
#define DW_AUDIO_H

#include "dw/common.h"

#ifdef __cplusplus
extern "C" {
#endif

#define DW_AUDIO_CODEC_OPUS 5
#define DW_AUDIO_TYPE_GAME 0x00
#define DW_AUDIO_TYPE_HAPTICS 0x02
/* Finestra di riordino delle statistiche, in frame (32 = 320 ms). */
#define DW_AUDIO_STATS_WINDOW 32u
/* Buco oltre il quale non si mascherano i frame uno per uno ma si riparte. */
#define DW_AUDIO_MAX_CONCEAL 25

/* Frame pronto: opus = pacchetto Opus raw, oppure NULL (len 0) per un frame
 * perso da mascherare. */
typedef void (*dw_audio_frame_cb)(void *user, const uint8_t *opus, size_t len, uint16_t frame_index, bool from_fec);
/* Pacchetti di rete ricevuti e persi (per la CONGESTION). */
typedef void (*dw_audio_stats_cb)(void *user, uint32_t received, uint32_t lost);

typedef struct {
	bool started;
	uint16_t next; /* prossimo frame da consegnare */
	uint32_t frames, frames_fec, frames_lost, resyncs, packets, packets_haptics, packets_bad;
	uint32_t packets_other, packets_old; /* altri flussi; pacchetti vecchi scartati */
	bool game_type_set;
	uint8_t game_type;       /* tipo del flusso di gioco (il primo non aptico) */
	uint8_t last_type;       /* byte di tipo dell'ultimo pacchetto di gioco */
	uint8_t last_other_type; /* byte di tipo dell'ultimo pacchetto di un altro flusso */
	/* statistiche per pacchetto */
	bool pk_started;
	uint16_t pk_next; /* primo frame sorgente atteso nel prossimo pacchetto */
	uint32_t pk_bits; /* bit k = frame pk_next-1-k arrivato */
	/* salto all'indietro della numerazione, in attesa di conferma */
	bool back_valid;
	uint16_t back_cand;
	dw_audio_frame_cb on_frame;
	dw_audio_stats_cb on_stats;
	void *user;
} dw_audio;

void dw_audio_init(dw_audio *a, dw_audio_frame_cb on_frame, void *user);
static inline void dw_audio_set_stats_cb(dw_audio *a, dw_audio_stats_cb cb) { a->on_stats = cb; }
/* Pacchetto audio verificato e decifrato (pkt[data_off..len) = dati). */
void dw_audio_packet(dw_audio *a, const uint8_t *pkt, size_t len, size_t data_off);

/* Header audio dello STREAMINFO (14 B). */
typedef struct {
	unsigned channels, bits, rate, frame_size;
} dw_audio_header;
dw_err dw_audio_header_parse(const uint8_t h[14], dw_audio_header *out);

#ifdef __cplusplus
}
#endif

#endif /* DW_AUDIO_H */
