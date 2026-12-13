/* SPDX-License-Identifier: AGPL-3.0-or-later
 * Dreamware — cifrario "RPCrypt" di registrazione e canale ctrl.
 *
 *  - chiave AES-128 ("bright") e seme dell'IV ("ambassador"), 16 byte ciascuno
 *  - IV(counter) = primi 16 byte di HMAC-SHA256(chiave HMAC del target,
 *                  ambassador || counter come uint64 big-endian)
 *  - cifratura: AES-128-CFB-128, ogni messaggio con un contatore nuovo
 *
 * Supportato solo PS5 (decisione D6).
 * Riferimento: reports/Ricerca client Remote Play Vita.md, "Il cifrario comune" e
 * "Il cifrario di sessione".
 */
#ifndef DW_RPCRYPT_H
#define DW_RPCRYPT_H

#include "dw/common.h"

#ifdef __cplusplus
extern "C" {
#endif

#define DW_RPCRYPT_KEY_SIZE 16

typedef struct {
	dw_target target;
	uint8_t bright[DW_RPCRYPT_KEY_SIZE];     /* chiave AES */
	uint8_t ambassador[DW_RPCRYPT_KEY_SIZE]; /* seme dell'IV */
} dw_rpcrypt;

/* Contesto della sessione (init/ctrl): da RP-Nonce (16 byte) e RP-Key ("morning",
 * 16 byte, ottenuta in registrazione). */
dw_err dw_rpcrypt_init_session(dw_rpcrypt *c, dw_target target, const uint8_t nonce[16],
                               const uint8_t morning[16]);

/* Contesto della registrazione: ambassador casuale, offset nella tabella (0..31)
 * e PIN a 8 cifre come intero. */
dw_err dw_rpcrypt_init_regist(dw_rpcrypt *c, dw_target target, const uint8_t ambassador[16],
                              size_t key_0_off, uint32_t pin);

/* Copia offuscata dell'ambassador che viaggia nel corpo della registrazione. */
dw_err dw_rpcrypt_aeropause(dw_target target, size_t key_1_off, const uint8_t ambassador[16],
                            uint8_t aeropause[16]);

/* Registrazione PSN senza PIN (gioco fuori casa, passo 5; note segnalazione_psn.md
 * par. 6): al posto del PIN la chiave usa E = RPCrypt(chiave data1, seme data2,
 * contatore 0) applicato a customData1, e bright[i] = tabella[i] XOR E[i].
 * custom_data1, data1 e data2 sono segreti di sessione: mai nei log. */
dw_err dw_rpcrypt_init_regist_psn(dw_rpcrypt *c, dw_target target, const uint8_t ambassador[16],
                                  size_t key_0_off, const uint8_t custom_data1[16],
                                  const uint8_t data1[16], const uint8_t data2[16]);
/* Variante PSN dell'ambassador offuscato: ((a[i] - i + 0x2B) mod 256) XOR tabella. */
dw_err dw_rpcrypt_aeropause_psn(dw_target target, size_t key_1_off, const uint8_t ambassador[16],
                                uint8_t aeropause[16]);

dw_err dw_rpcrypt_iv(const dw_rpcrypt *c, uint64_t counter, uint8_t iv[16]);
dw_err dw_rpcrypt_encrypt(const dw_rpcrypt *c, uint64_t counter, const uint8_t *in, uint8_t *out,
                          size_t len);
dw_err dw_rpcrypt_decrypt(const dw_rpcrypt *c, uint64_t counter, const uint8_t *in, uint8_t *out,
                          size_t len);

#ifdef __cplusplus
}
#endif

#endif /* DW_RPCRYPT_H */
