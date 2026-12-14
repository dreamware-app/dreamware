/* SPDX-License-Identifier: AGPL-3.0-or-later
 * Dreamware — primitive crittografiche (involucro sottile su Mbed TLS).
 * Tenere qui ogni chiamata a Mbed TLS: in fase 4 alcune primitive potranno
 * passare al motore AES hardware della Vita senza toccare il resto.
 */
#ifndef DW_CRYPTO_H
#define DW_CRYPTO_H

#include "dw/common.h"

#ifdef __cplusplus
extern "C" {
#endif

#define DW_SHA256_SIZE 32
#define DW_SHA1_SIZE 20
#define DW_AES128_KEY_SIZE 16
#define DW_AES_BLOCK_SIZE 16

/* Byte casuali crittograficamente sicuri (BCryptGenRandom / getrandom /
 * sceKernelGetRandomNumber). */
dw_err dw_random_bytes(void *buf, size_t len);

/* SHA-1: solo per Sec-WebSocket-Accept (RFC 6455), non per la sicurezza. */
dw_err dw_sha1(const uint8_t *msg, size_t len, uint8_t out[DW_SHA1_SIZE]);

dw_err dw_hmac_sha256(const uint8_t *key, size_t key_len, const uint8_t *msg, size_t msg_len,
                      uint8_t out[DW_SHA256_SIZE]);

/* SHA-256 in un colpo solo (aggiornamenti OTA: manifesto, file, impronte delle chiavi). */
dw_err dw_sha256(const void *msg, size_t len, uint8_t out[DW_SHA256_SIZE]);

/* SHA-256 a pezzi, per i file letti a blocchi. Lo spazio è del contesto di Mbed TLS (crypto.c
 * controlla che ci stia); non c'è memoria da liberare, anche lasciandolo a metà.
 * Uso: dw_sha256_init, dw_sha256_update quante volte serve, dw_sha256_finish. */
typedef struct {
	uint64_t priv[16];
} dw_sha256_ctx;
dw_err dw_sha256_init(dw_sha256_ctx *c);
dw_err dw_sha256_update(dw_sha256_ctx *c, const void *data, size_t len);
dw_err dw_sha256_finish(dw_sha256_ctx *c, uint8_t out[DW_SHA256_SIZE]);

/* --- ECDSA P-256 + SHA-256: la firma dei manifesti OTA (proposta OTA 5.2, prova 15) ---
 * Chiave pubblica: DER SubjectPublicKeyInfo di una chiave EC sulla curva P-256 (secp256r1), 91 byte.
 * Firma: DER come la scrive "openssl dgst -sha256 -sign" (SEQUENCE di due INTEGER), da 8 a 72 byte. */
#define DW_P256_SPKI_SIZE 91
#define DW_ECDSA_P256_SIG_MIN 8
#define DW_ECDSA_P256_SIG_MAX 72

/* DW_OK se spki è una chiave pubblica EC P-256 in DER esatto: niente byte in coda, curva
 * MBEDTLS_ECP_DP_SECP256R1 controllata per nome (con 256 bit ci sono anche secp256k1 e brainpool,
 * attive in Mbed TLS), 91 byte. Altrimenti DW_ERR_INVALID. */
dw_err dw_p256_spki_check(const uint8_t *spki, size_t spki_len);

/* Verifica la firma sig dell'impronta hash (SHA-256 del messaggio) con la chiave spki.
 * DW_OK = firma valida; DW_ERR_INVALID = la chiave non passa dw_p256_spki_check; DW_ERR_CRYPTO =
 * firma non valida, compresa una firma che non è un DER esatto (lunghezze fuori misura, interi non
 * minimi o negativi, byte in coda, firma r||s grezza). */
dw_err dw_ecdsa_p256_verify(const uint8_t *spki, size_t spki_len, const uint8_t hash[DW_SHA256_SIZE],
                            const uint8_t *sig, size_t sig_len);

/* Impronta di una chiave pubblica: SHA-256 del suo DER SubjectPublicKeyInfo (dw_p256_spki_check
 * deve passare, altrimenti DW_ERR_INVALID). È il valore di chiave= e di revoca= nei manifesti. */
dw_err dw_spki_fingerprint(const uint8_t *spki, size_t spki_len, uint8_t out[DW_SHA256_SIZE]);

/* AES-128 in modalità CFB-128, senza padding (len qualsiasi). in e out possono coincidere. */
dw_err dw_aes128_cfb_encrypt(const uint8_t key[16], const uint8_t iv[16], const uint8_t *in,
                             uint8_t *out, size_t len);
dw_err dw_aes128_cfb_decrypt(const uint8_t key[16], const uint8_t iv[16], const uint8_t *in,
                             uint8_t *out, size_t len);

/* --- File sigillati (dw/sigillo.h) --- */

/* HKDF-SHA256 (RFC 5869), tutto in un colpo: out_len byte (al massimo 255*32) da ikm, con un sale e un nome d'uso. */
dw_err dw_hkdf_sha256(const void *salt, size_t salt_len, const uint8_t *ikm, size_t ikm_len, const void *info,
                      size_t info_len, uint8_t *out, size_t out_len);

#define DW_GCM_NONCE_SIZE 12
#define DW_GCM_TAG_SIZE 16

/* AES-256-GCM, nonce di 12 byte e controllo di 16. Il nonce non si ripete mai con la stessa chiave. aad = byte in
 * chiaro coperti dal controllo. in e out possono coincidere.
 * open: DW_ERR_CRYPTO se il controllo non torna, e allora out è tutto a zero: mai byte non verificati a chi chiama. */
dw_err dw_aes256_gcm_seal(const uint8_t key[32], const uint8_t nonce[DW_GCM_NONCE_SIZE], const void *aad, size_t aad_len,
                          const uint8_t *in, uint8_t *out, size_t len, uint8_t tag[DW_GCM_TAG_SIZE]);
dw_err dw_aes256_gcm_open(const uint8_t key[32], const uint8_t nonce[DW_GCM_NONCE_SIZE], const void *aad, size_t aad_len,
                          const uint8_t *in, uint8_t *out, size_t len, const uint8_t tag[DW_GCM_TAG_SIZE]);

#ifdef __cplusplus
}
#endif

#endif /* DW_CRYPTO_H */
