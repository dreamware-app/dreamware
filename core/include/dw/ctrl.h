/* SPDX-License-Identifier: AGPL-3.0-or-later
 * Dreamware — frame del canale ctrl (la connessione TCP 9295 che resta aperta
 * dopo la richiesta /sie/ps5/rp/sess/ctrl).
 *
 * Frame: intestazione di 8 byte in chiaro
 *   byte 0-3  lunghezza del payload, uint32 big endian (intestazione esclusa)
 *   byte 4-5  tipo, uint16 big endian
 *   byte 6-7  00 00
 * poi il payload cifrato con RPCrypt (contesto della sessione). Ogni payload non
 * vuoto usa un contatore nuovo: in invio il contatore locale, in ricezione quello
 * remoto, che avanzano in modo indipendente. I frame vuoti non si cifrano e non
 * consumano contatori. In ricezione un payload si decifra SEMPRE (anche di tipo
 * sconosciuto), altrimenti i contatori si disallineano.
 * Un recv può contenere più frame o frame spezzati: si riassembla dalla lunghezza.
 *
 * Specifica ricavata da chiaki-ng (ctrl.c) e da log reali di PS5, vedi
 * docs/OSSERVAZIONI.md e reports/.
 */
#ifndef DW_CTRL_H
#define DW_CTRL_H

#include "dw/rpcrypt.h"

#ifdef __cplusplus
extern "C" {
#endif

#define DW_CTRL_HEADER_SIZE 8
#define DW_CTRL_RX_SIZE 4096
#define DW_CTRL_MAX_PAYLOAD (DW_CTRL_RX_SIZE - DW_CTRL_HEADER_SIZE)

/* Tipi di messaggio usati (u16). */
enum {
	DW_CTRL_DISPLAYA = 0x0001,
	DW_CTRL_LOGIN_PIN_REQ = 0x0004,
	DW_CTRL_LOGIN = 0x0005,
	DW_CTRL_GO_HOME = 0x0014,
	DW_CTRL_DISPLAYB = 0x0016,
	DW_CTRL_MIC_CONNECT = 0x0030,
	DW_CTRL_SESSION_ID = 0x0033,
	DW_CTRL_SWITCH_TO_STREAM = 0x0034, /* fuori casa: conferma di "passa allo stream" (payload vuoto) */
	DW_CTRL_MIC_TOGGLE = 0x0036,
	DW_CTRL_GOTO_BED = 0x0050,
	DW_CTRL_HEARTBEAT_REQ = 0x00FE,
	DW_CTRL_HEARTBEAT_REP = 0x01FE,
	DW_CTRL_DISPLAY_DEVICES = 0x0910,
	DW_CTRL_LOGIN_PIN_REP = 0x8004,
	/* risposta della console al GOTO_BED: vista sulla Vita in casa (TCP) e via PSN (RUDP),
	 * ~20 ms dopo, 4 byte a zero (OSSERVAZIONI 2026-12-09) */
	DW_CTRL_GOTO_BED_REP = 0x8050,
};

/* ID di sessione: byte 0 del payload = lunghezza, poi l'ID in ASCII. Di norma 74
 * caratteri (10 cifre di tempo Unix + 64 base32); validi da 24 a 78 alfanumerici. */
#define DW_SESSION_ID_MIN 24
#define DW_SESSION_ID_MAX 78

typedef struct {
	dw_rpcrypt crypt;
	uint64_t local;  /* prossimo contatore per l'invio */
	uint64_t remote; /* prossimo contatore per la ricezione */
	uint8_t rx[DW_CTRL_RX_SIZE];
	size_t rx_len;
} dw_ctrl;

/* Dopo la richiesta ctrl: local = 5, remote = 1 se RP-Server-Type era valido. */
void dw_ctrl_init(dw_ctrl *c, const dw_rpcrypt *crypt, uint64_t local, uint64_t remote);

/* Accoda byte ricevuti. DW_ERR_BUFFER se non c'è spazio. */
dw_err dw_ctrl_feed(dw_ctrl *c, const uint8_t *data, size_t len);

/* Estrae il prossimo frame completo e ne decifra il payload in out (cap >=
 * DW_CTRL_MAX_PAYLOAD per accettare qualsiasi frame). Ritorna 1 se ha estratto un
 * frame, 0 se servono altri byte, un dw_err negativo se il frame dichiara una
 * lunghezza oltre il buffer (connessione da chiudere). */
int dw_ctrl_next(dw_ctrl *c, uint16_t *type, uint8_t *out, size_t cap, size_t *len);

/* Costruisce un frame da inviare: cifra il payload con il contatore locale (che
 * avanza solo se len > 0). Ritorna i byte scritti in out, 0 se non c'è spazio. */
size_t dw_ctrl_build(dw_ctrl *c, uint16_t type, const uint8_t *payload, size_t len, uint8_t *out,
                     size_t cap);

/* Valida il payload di SESSION_ID e copia l'ID (con NUL) in out. */
dw_err dw_ctrl_parse_session_id(const uint8_t *payload, size_t len, char *out, size_t cap);

/* ID di ripiego quando la console manda un ID non valido (es. "InvalidSessionId")
 * o non lo manda: secondi del tempo monotono + base64 di 48 byte casuali, come
 * chiaki-ng (con cui lo stream parte comunque). */
dw_err dw_ctrl_fallback_session_id(char *out, size_t cap);

const char *dw_ctrl_type_name(uint16_t type);

#ifdef __cplusplus
}
#endif

#endif /* DW_CTRL_H */
