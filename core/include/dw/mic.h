/* SPDX-License-Identifier: AGPL-3.0-or-later
 * Dreamware — microfono verso la PS5: pacchetto, coda dei frame, messaggi ctrl.
 *
 * Pacchetto AUDIO (tipo 3) dal client alla console: datagramma Takion "grezzo" (niente
 * TSN, niente ACK, niente ritrasmissione), 140 byte su PS5, uno ogni 10 ms:
 *   [0] 03  [1..2] indice del pacchetto n (+1 a ogni invio, 16 bit, poi torna a 0)
 *   [3..4] indice del frame n+1  [5..8] 00 02 28 21 (unità 0 di 3, unità da 0x28 = 40
 *   byte, 2 copie, 1 sorgente)  [9] 05 (Opus)  [10..13] GMAC  [14..17] key_pos (32 bit
 *   bassi)  [18] 00  [19] 00 (tipo di flusso, solo PS5)
 *   [20..59] il frame nuovo  [60..99] il frame di due passi prima  [100..139] il precedente.
 * Le due unità in più sono copie di riserva (la "FEC a copie" dell'audio che riceviamo,
 * dw/audio.h): se un pacchetto si perde, la PS5 prende il frame dal successivo. Con
 * frame_index = n+1 e 2 copie la regola del ricevitore dà proprio: unità 0 = frame n,
 * unità 1 = n-2, unità 2 = n-1. All'inizio la storia contiene due copie del primo frame,
 * così il primo frame parte subito. L'indice sale solo quando si spedisce: i silenzi (gate
 * chiuso, muto) lasciano buchi nel tempo, non nella numerazione.
 *
 * Cifratura: contesto locale (indice 2) e lo stesso key_pos di DATA, DATA_ACK, CONGESTION
 * e FEEDBACK. Si riserva K, si cifrano i 120 byte di dati col keystream da K+16, si scrive
 * K nei byte 14-17 e il GMAC copre tutti i 140 byte col key_pos dentro (dw_takion_sign);
 * il key_pos avanza di dw_takion_kp_advance(120 + 16) = 144 (DW_MIC_KP_ADVANCE).
 * Contesto e key_pos non hanno lock: riserva, cifratura, firma e invio li fa un solo
 * thread, quello dello stream (dw_stream_poll). Il thread del microfono consegna solo
 * frame Opus da 40 byte nella coda.
 *
 * Coda: un produttore (il thread del microfono) e un consumatore (il thread dello stream),
 * senza lock, contatori atomici. Solo frame Opus di 40 byte esatti (CBR 32 kbit/s a 10 ms:
 * chiaki-ng scarta quelli di altra misura, e coi frame più corti la voce si tagliava).
 *
 * Ctrl: MIC_CONNECT (0x30) "00 00" una volta per sessione, alla prima accensione, poi
 * MIC_TOGGLE (0x36) "00 01 XX 59" a ogni cambio, con XX = 0 attivo / 1 muto: è quello che
 * fanno chiaki-ng e VitaRPS5, ma il significato del byte non è certo, quindi il valore di
 * "attivo" si può scambiare per le prove (active_byte).
 *
 * Fonti (solo fatti, nessun codice): research_notes/Microfono/protocollo.md §2, §4, §6, §7
 * e revisione_critica.md §2-4.
 */
#ifndef DW_MIC_H
#define DW_MIC_H

#include "dw/gkcrypt.h"

#ifdef __cplusplus
extern "C" {
#endif

#define DW_MIC_UNIT 40  /* byte di un frame Opus (CBR 32 kbit/s, 10 ms) */
#define DW_MIC_UNITS 3  /* frame nuovo + 2 copie */
#define DW_MIC_HDR 20   /* intestazione su PS5 */
#define DW_MIC_PKT_SIZE (DW_MIC_HDR + DW_MIC_UNITS * DW_MIC_UNIT) /* 140 */
/* avanzamento del key_pos locale per un pacchetto: dati (120) + 16, più il resto modulo 16 */
#define DW_MIC_KP_ADVANCE 144u
#define DW_MIC_QUEUE_SLOTS 8 /* 80 ms di frame; potenza di 2 */
/* frame in attesa oltre i quali il thread dello stream scarta i più vecchi: se è rimasto
 * fermo, meglio perdere un pezzetto di voce che mandarla in ritardo */
#define DW_MIC_BACKLOG_MAX 4
#define DW_MIC_CODEC_OPUS 5

/* --- pacchetto --- */

typedef struct {
	uint16_t index;              /* prossimo indice di pacchetto */
	bool primed;                 /* storia già riempita col primo frame */
	uint8_t older[DW_MIC_UNIT];  /* frame di due passi prima */
	uint8_t prev[DW_MIC_UNIT];   /* frame precedente */
} dw_mic_tx;

void dw_mic_tx_init(dw_mic_tx *t);
/* Pacchetto completo per il frame nuovo, cifrato e firmato con gk a key_pos (il
 * chiamante fa avanzare il suo key_pos di DW_MIC_KP_ADVANCE). Aggiorna storia e indice.
 * Ritorna DW_MIC_PKT_SIZE, 0 se la crittografia fallisce (storia e indice invariati). */
size_t dw_mic_build_packet(dw_mic_tx *t, dw_gkcrypt *gk, uint64_t key_pos, const uint8_t frame[DW_MIC_UNIT],
                           uint8_t out[DW_MIC_PKT_SIZE]);

/* --- coda (un produttore, un consumatore) --- */

typedef struct {
	uint8_t frame[DW_MIC_QUEUE_SLOTS][DW_MIC_UNIT];
	uint32_t head;     /* frame scritti (solo il produttore) */
	uint32_t tail;     /* frame letti o scartati (solo il consumatore) */
	uint32_t pushed;   /* produttore: frame accodati */
	uint32_t full;     /* produttore: frame scartati perché la coda era piena */
	uint32_t bad_size; /* produttore: frame scartati perché non di 40 byte */
} dw_mic_queue;

void dw_mic_queue_init(dw_mic_queue *q);
/* Produttore: accoda un frame (false = scartato: misura diversa da 40 o coda piena). */
bool dw_mic_queue_push(dw_mic_queue *q, const uint8_t *opus, size_t len);
/* Frame in attesa (da qualunque thread: valore indicativo per il produttore). */
unsigned dw_mic_queue_count(const dw_mic_queue *q);
/* Consumatore: il frame più vecchio (false = coda vuota). */
bool dw_mic_queue_pop(dw_mic_queue *q, uint8_t out[DW_MIC_UNIT]);
/* Consumatore: scarta i frame più vecchi e ne lascia al massimo keep. Ritorna gli scartati. */
unsigned dw_mic_queue_trim(dw_mic_queue *q, unsigned keep);

/* --- ctrl --- */

/* Payload di MIC_CONNECT (2 byte). */
extern const uint8_t dw_mic_connect_payload[2];
/* Payload di MIC_TOGGLE: 00 01 XX 59, con XX = active_byte se active, altrimenti l'altro
 * valore (active_byte 0: 0 attivo, 1 muto, come chiaki-ng). */
void dw_mic_toggle_payload(bool active, uint8_t active_byte, uint8_t out[4]);

/* --- stato per l'interfaccia (dw_stream_mic_state) --- */
typedef enum {
	DW_MIC_OFF = 0,     /* l'utente non lo vuole: la PS5 non sa niente (o sa che è muto) */
	DW_MIC_WAITING,     /* voluto, in attesa del primo audio della partita */
	DW_MIC_ACTIVE,      /* la PS5 sa che è attivo: i frame partono */
	DW_MIC_FAILED,      /* un messaggio ctrl non è partito: fermo per questa sessione */
} dw_mic_state;

const char *dw_mic_state_name(dw_mic_state s);

#ifdef __cplusplus
}
#endif

#endif /* DW_MIC_H */
