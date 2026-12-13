/* SPDX-License-Identifier: AGPL-3.0-or-later
 * Dreamware — ricostruzione dei frame video dai pacchetti AV.
 *
 * Intestazione video (v12, uguale alla v9):
 *   [0] 02 (|0x10 se ci sono 3 B di NALU info)  [1..2] packet_index
 *   [3..4] frame_index  [5..8] d: unità = d>>21, totale = ((d>>10)&0x7FF)+1,
 *   parità = d&0x3FF, sorgenti k = totale - parità  [9] codec
 *   [10..13] GMAC  [14..17] key_pos  [0x14] adaptive_stream_index nei bit 7..5
 *   dati da 0x15 (0x18 con il flag), già decifrati da dw_stream.
 * Unità sorgente: [padding u16 BE][dati]; gli ultimi `padding` byte (zeri) non
 * viaggiano. Tutte le unità del frame sono lunghe unit_size (sorgente = dati +
 * padding, parità = dati). Un frame si consegna appena arrivano k unità
 * qualsiasi: con sorgenti mancanti si usa la FEC. Access unit = concatenazione
 * delle sorgenti senza i 2 byte iniziali e senza il padding: è già Annex-B.
 *
 * Nessuna allocazione durante lo stream: i buffer si allocano in dw_video_init.
 */
#ifndef DW_VIDEO_H
#define DW_VIDEO_H

#include "dw/common.h"

#ifdef __cplusplus
extern "C" {
#endif

#define DW_VIDEO_MAX_UNITS 1024
#define DW_VIDEO_MAX_UNIT_SIZE 1500

/* Frame pronto: au = access unit H.264 Annex-B. */
typedef void (*dw_video_frame_cb)(void *user, const uint8_t *au, size_t len, uint16_t frame_index, bool fec_used);
/* Frame persi da start a end compresi: va mandato CORRUPTFRAME alla console. */
typedef void (*dw_video_corrupt_cb)(void *user, uint16_t start, uint16_t end);
/* Alla chiusura di ogni frame: unità ricevute e perse (per la CONGESTION). */
typedef void (*dw_video_stats_cb)(void *user, uint32_t received, uint32_t lost);

typedef struct {
	uint8_t *units; /* DW_VIDEO_MAX_UNITS unità al massimo, a passo unit_size */
	size_t units_cap;
	uint8_t *au;
	size_t au_cap;
	bool active;     /* frame in costruzione */
	bool done;       /* frame corrente già consegnato (o scartato) */
	uint16_t frame;
	unsigned k, m, total, received;
	size_t unit_size;
	bool have[DW_VIDEO_MAX_UNITS];
	bool have_last;
	uint16_t last_complete; /* ultimo frame consegnato o già segnalato come perso */
	bool failed;     /* frame corrente dato per perso */
	bool failed_last; /* ... perché è arrivata l'ultima unità senza poterlo ricostruire */
	/* statistiche */
	uint32_t frames_ok, frames_fec, frames_lost, packets, packets_late, packets_bad;
	/* unità dei frame chiusi (le stesse della CONGESTION): arrivate e perse, grezze
	 * (anche quelle che poi la FEC ha riparato) */
	uint32_t units_received, units_lost;
	/* frame persi per causa (frames_lost = la somma): FEC non riuscita con almeno k
	 * unità, chiuso dall'arrivo del frame nuovo, ultima unità arrivata e frame non
	 * ricostruibile, padding non valido, mai arrivati (nessun pacchetto) */
	uint32_t lost_fec, lost_new_frame, lost_last_unit, lost_padding, lost_skipped;
	/* unità arrivate dopo che il loro frame era già dato per perso (riordino: con
	 * "ultima unità arrivata" dicono se le mancanti sono arrivate subito dopo) */
	uint32_t units_after_fail;
	/* frame persi per "ultima unità arrivata" che alla chiusura (primo pacchetto del frame
	 * dopo) avevano almeno k unità: le mancanti erano solo in ritardo (riordino) e la FEC
	 * li avrebbe ricostruiti aspettandole. Solo misura: l'attesa non si fa (aggiungerebbe
	 * ritardo, regola dell'utente). */
	uint32_t lost_reordered;
	dw_video_frame_cb on_frame;
	dw_video_corrupt_cb on_corrupt;
	dw_video_stats_cb on_stats;
	void *user;
} dw_video;

dw_err dw_video_init(dw_video *v, dw_video_frame_cb on_frame, dw_video_corrupt_cb on_corrupt, void *user);
void dw_video_free(dw_video *v);
static inline void dw_video_set_stats_cb(dw_video *v, dw_video_stats_cb cb) { v->on_stats = cb; }

/* Pacchetto video verificato e decifrato (pkt[data_off..len) = dati). */
void dw_video_packet(dw_video *v, const uint8_t *pkt, size_t len, size_t data_off);
/* Cosa serve di un pacchetto video, dalla sola intestazione in chiaro (frame,
 * unità, totale), prima di verificarlo:
 *  DW_VIDEO_USE          da verificare, decifrare e passare a dw_video_packet;
 *  DW_VIDEO_DROP         da buttare (frame vecchio, unità doppia): ne fa qui il
 *                        conto, che resta locale, e non va né verificato né decifrato;
 *  DW_VIDEO_HEADER_ONLY  unità che arriva dopo la consegna del frame (di solito FEC):
 *                        conta per le statistiche mandate alla console, quindi va
 *                        verificata, ma i dati non servono: niente decifratura, poi
 *                        dw_video_packet (che ne legge solo l'intestazione). Qui non
 *                        cambia niente: un pacchetto falso non deve toccare quei conti. */
typedef enum { DW_VIDEO_USE = 0, DW_VIDEO_DROP = 1, DW_VIDEO_HEADER_ONLY = 2 } dw_video_need;
dw_video_need dw_video_need_of(dw_video *v, const uint8_t *pkt, size_t len);

#ifdef __cplusplus
}
#endif

#endif /* DW_VIDEO_H */
