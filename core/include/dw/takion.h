/* SPDX-License-Identifier: AGPL-3.0-or-later
 * Dreamware — formati del trasporto Takion (UDP 9296, versione 12 per PS5).
 *
 * Byte 0: nibble basso = tipo (0 CONTROL, 1 FEEDBACK_HISTORY, 2 VIDEO, 3 AUDIO,
 * 5 CONGESTION, 6 FEEDBACK_STATE). Campi multi-byte big endian.
 *
 * CONTROL, 17 B di intestazione + un solo chunk:
 *   [0]=00 [1..4] tag del destinatario [5..8] GMAC [9..12] key_pos
 *   [13] tipo di chunk [14] flag [15..16] lunghezza del chunk (dati + 4)
 * Chunk: DATA 0, INIT 1, INIT_ACK 2, DATA_ACK 3, COOKIE 0x0A, COOKIE_ACK 0x0B.
 * Handshake: INIT (33 B) -> INIT_ACK (65 B) -> COOKIE (49 B) -> COOKIE_ACK (17 B).
 * DATA: TSN u32, canale u16, 00 00, tipo di dato u8 (0 = protobuf), dati.
 * DATA_CONT (frammenti successivi): come DATA ma senza byte di tipo.
 * DATA_ACK: TSN cumulativo, a_rwnd, 0, 0 (corpo di 12 B).
 *
 * GMAC (4 B) e key_pos (32 bit bassi) per tipo: CONTROL 5/9, CONGESTION 7/11,
 * AV 10/14, FEEDBACK 8/4. Nel calcolo del GMAC si azzera il campo GMAC e, per
 * CONTROL e CONGESTION, anche il key_pos.
 *
 * Specifica: chiaki-ng takion.c, verificata su log di PS5 reali.
 */
#ifndef DW_TAKION_H
#define DW_TAKION_H

#include "dw/gkcrypt.h"

#ifdef __cplusplus
extern "C" {
#endif

#define DW_TAKION_PORT 9296
#define DW_TAKION_VERSION 12
#define DW_TAKION_A_RWND 0x19000u
#define DW_TAKION_COOKIE_SIZE 32
#define DW_TAKION_CTRL_HDR 17
#define DW_TAKION_MAX_PKT 1500

enum {
	DW_TAKION_PKT_CONTROL = 0,
	DW_TAKION_PKT_FEEDBACK_HISTORY = 1,
	DW_TAKION_PKT_VIDEO = 2,
	DW_TAKION_PKT_AUDIO = 3,
	DW_TAKION_PKT_CONGESTION = 5,
	DW_TAKION_PKT_FEEDBACK_STATE = 6,
};

enum {
	DW_TAKION_CHUNK_DATA = 0x00,
	DW_TAKION_CHUNK_INIT = 0x01,
	DW_TAKION_CHUNK_INIT_ACK = 0x02,
	DW_TAKION_CHUNK_DATA_ACK = 0x03,
	DW_TAKION_CHUNK_COOKIE = 0x0A,
	DW_TAKION_CHUNK_COOKIE_ACK = 0x0B,
};

typedef struct {
	uint32_t tag;
	uint32_t key_pos;
	uint8_t chunk_type;
	uint8_t chunk_flags;
	const uint8_t *body;
	size_t body_len;
} dw_takion_ctrl;

/* Intestazione CONTROL: tipo 0, lunghezza = chunk + 13 (un solo chunk). */
dw_err dw_takion_parse_ctrl(const uint8_t *pkt, size_t len, dw_takion_ctrl *out);

size_t dw_takion_build_init(uint8_t out[33], uint32_t tag_local, uint32_t a_rwnd);
dw_err dw_takion_parse_init_ack(const dw_takion_ctrl *c, uint32_t *tag_remote, uint32_t *a_rwnd,
                                uint32_t *tsn, uint8_t cookie[DW_TAKION_COOKIE_SIZE]);
size_t dw_takion_build_cookie(uint8_t out[49], uint32_t tag_remote,
                              const uint8_t cookie[DW_TAKION_COOKIE_SIZE]);

/* DATA (type_byte 0..255) o DATA_CONT (type_byte < 0). GMAC e key_pos a zero.
 * Ritorna i byte scritti, 0 se non ci stanno. */
size_t dw_takion_build_data(uint8_t *out, size_t cap, uint32_t tag_remote, uint8_t flags, uint32_t tsn,
                            uint16_t channel, int type_byte, const uint8_t *data, size_t len);

typedef struct {
	uint32_t tsn;
	uint16_t channel;
	uint8_t type_byte;
	const uint8_t *data;
	size_t len;
} dw_takion_data;

dw_err dw_takion_parse_data(const dw_takion_ctrl *c, dw_takion_data *out);
size_t dw_takion_build_data_ack(uint8_t out[29], uint32_t tag_remote, uint32_t tsn, uint32_t a_rwnd);
dw_err dw_takion_parse_data_ack(const dw_takion_ctrl *c, uint32_t *tsn);

/* Piano di frammentazione di un messaggio di n byte con datagrammi <= mtu-50
 * (regola di chiaki-ng, con la condizione di fine corretta): primo pezzo DATA di
 * mtu-76 byte, intermedi DATA_CONT di mtu-75 finché il resto supera mtu-75, poi
 * l'ultimo. Ritorna il numero di pezzi (sizes[i] = byte di dati) o -1. */
int dw_takion_fragment_plan(size_t n, int mtu, size_t *sizes, int max);

/* CONGESTION (15 B): 05, word0, received, lost, GMAC e key_pos a zero. */
size_t dw_takion_build_congestion(uint8_t out[15], uint16_t word0, uint16_t received, uint16_t lost);

/* Firma in uscita di CONTROL e CONGESTION: GMAC calcolato con GMAC e key_pos a
 * zero, poi scritti entrambi. */
dw_err dw_takion_sign(dw_gkcrypt *gk, uint8_t *pkt, size_t len, uint64_t key_pos);
/* Verifica il GMAC di un pacchetto in ingresso (CONTROL, CONGESTION o AV) con il
 * key_pos a 64 bit già esteso. Azzera i campi sul posto e li ripristina (niente
 * copia del pacchetto); non cambia lo stato di gk (vedi dw_gk_gmac_peek).
 * DW_ERR_CRYPTO se non corrisponde. */
dw_err dw_takion_verify(dw_gkcrypt *gk, uint8_t *pkt, size_t len, uint64_t key_pos);

/* Avanzamento del key_pos locale per un messaggio di dimensione size (regola di
 * chiaki-ng): DATA = lunghezza del protobuf, DATA_ACK = 29, CONGESTION = 15,
 * feedback = payload + 16. */
static inline uint64_t dw_takion_kp_advance(size_t size) { return (uint64_t)size + size % 16; }
/* Estende un key_pos a 32 bit al valore a 64 bit più vicino a last. */
uint64_t dw_takion_kp_extend(uint64_t last, uint32_t kp32);

static inline uint32_t dw_rd32(const uint8_t *p)
{
	return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3];
}
static inline uint16_t dw_rd16(const uint8_t *p) { return (uint16_t)(p[0] << 8 | p[1]); }
static inline void dw_wr32(uint8_t *p, uint32_t v)
{
	p[0] = (uint8_t)(v >> 24);
	p[1] = (uint8_t)(v >> 16);
	p[2] = (uint8_t)(v >> 8);
	p[3] = (uint8_t)v;
}
static inline void dw_wr16(uint8_t *p, uint16_t v)
{
	p[0] = (uint8_t)(v >> 8);
	p[1] = (uint8_t)v;
}

#ifdef __cplusplus
}
#endif

#endif /* DW_TAKION_H */
