/* SPDX-License-Identifier: AGPL-3.0-or-later
 * Dreamware — crittografia dello stream Takion.
 *
 * ECDH (secp256k1): ogni sessione genera una coppia di chiavi; la pubblica (65 B,
 * non compressa) viaggia nel BIG con la firma HMAC-SHA256(handshake_key, pub).
 * La console risponde nel BANG con la sua pubblica firmata allo stesso modo. Il
 * segreto condiviso è la coordinata X (32 B, big endian).
 *
 * GKCrypt (un contesto per direzione: indice 2 = invio, 3 = ricezione):
 *  - D = HMAC-SHA256(segreto, 01 idx 00 || handshake_key || 01 00);
 *    key_base = D[0..15], iv = D[16..31]
 *  - keystream: blocco n = AES-128-ECB(key_base, iv + n), dove iv è un intero
 *    little endian a 128 bit; il byte in posizione p è il byte p%16 del blocco p/16
 *    (non è il CTR standard)
 *  - GMAC: AES-128-GCM con IV di 16 B = iv + key_pos/16, AAD = datagramma, testo
 *    vuoto; si tengono 4 B del tag. Chiave: g_i con i = (key_pos-1)/45000
 *    (0 per key_pos 0); g_0 = fold(SHA256(key_base || iv)),
 *    g_i = fold(SHA256(g_0 || iv + i*44910)), fold(h) = h[0..15] XOR h[16..31].
 *
 * Specifica verificata su chiaki-ng (gkcrypt.c, ecdh.c, i suoi test) e su catture
 * reali di PS5. Vettori di test in core/tests/vectors_chiaki.h.
 */
#ifndef DW_GKCRYPT_H
#define DW_GKCRYPT_H

#include "dw/common.h"

#include <mbedtls/aes.h>
#include <mbedtls/ecp.h>
#include <mbedtls/gcm.h>

#ifdef __cplusplus
extern "C" {
#endif

#define DW_ECDH_PUB_SIZE 65
#define DW_ECDH_SECRET_SIZE 32
#define DW_HANDSHAKE_KEY_SIZE 16
#define DW_GK_BLOCK 16
#define DW_GK_GMAC_SIZE 4
#define DW_GK_GMAC_REFRESH_KEY_POS 45000u
#define DW_GK_GMAC_REFRESH_IV_OFFSET 44910u
#define DW_GK_INDEX_LOCAL 2
#define DW_GK_INDEX_REMOTE 3

/* --- ECDH --- */

typedef struct {
	mbedtls_ecp_group grp;
	mbedtls_mpi d;
	mbedtls_ecp_point q;
} dw_ecdh;

/* Nuova coppia di chiavi casuale. */
dw_err dw_ecdh_init(dw_ecdh *e);
/* Coppia da una chiave privata nota (32 B, per i test). */
dw_err dw_ecdh_init_private(dw_ecdh *e, const uint8_t priv[32]);
void dw_ecdh_free(dw_ecdh *e);

dw_err dw_ecdh_pub(const dw_ecdh *e, uint8_t out[DW_ECDH_PUB_SIZE]);
/* firma = HMAC-SHA256(handshake_key, pub) */
dw_err dw_ecdh_sign(const uint8_t hk[DW_HANDSHAKE_KEY_SIZE], const uint8_t *pub, size_t pub_len,
                    uint8_t sig[32]);
/* Verifica la firma della console (in tempo costante) e calcola il segreto.
 * DW_ERR_CRYPTO se la firma o la chiave pubblica non sono valide. */
dw_err dw_ecdh_derive(dw_ecdh *e, const uint8_t *remote_pub, size_t remote_pub_len,
                      const uint8_t hk[DW_HANDSHAKE_KEY_SIZE], const uint8_t *remote_sig,
                      size_t remote_sig_len, uint8_t secret[DW_ECDH_SECRET_SIZE]);

/* --- GKCrypt --- */

#ifdef DW_OPENSSL_ARM
/* Solo Vita: AES e GHASH in assembly di OpenSSL (third_party/openssl).
 * Chiave AES nel formato AES_KEY di OpenSSL: 60 parole + numero di round. */
typedef struct {
	uint32_t rd_key[60];
	int rounds;
} dw_aes_key;
/* chiave GMAC: AES per E_K(J0) e H "twisted" per gcm_ghash_neon */
typedef struct {
	dw_aes_key aes;
	uint64_t h[2] __attribute__((aligned(16)));
} dw_gmac_key;
#endif

typedef struct {
	uint8_t key_base[16];
	uint8_t iv[16];
	uint8_t gmac_base[16];    /* g_0 */
	uint8_t gmac_current[16]; /* g_i della chiave in uso */
	uint64_t gmac_index;      /* i della chiave in uso */
#ifdef DW_OPENSSL_ARM
	dw_aes_key akey;  /* key_base, per il keystream */
	dw_gmac_key gkey; /* gmac_current */
#else
	mbedtls_aes_context aes;  /* key_base, per il keystream */
	mbedtls_gcm_context gcm;  /* gmac_current */
#endif
	bool ready;
} dw_gkcrypt;

dw_err dw_gk_init(dw_gkcrypt *g, uint8_t index, const uint8_t hk[DW_HANDSHAKE_KEY_SIZE],
                  const uint8_t secret[DW_ECDH_SECRET_SIZE]);
/* Contesto da valori noti (test): chiave GMAC corrente con indice 0. */
dw_err dw_gk_init_raw(dw_gkcrypt *g, const uint8_t key_base[16], const uint8_t iv[16],
                      const uint8_t gmac_base[16], const uint8_t gmac_current[16]);
/* Libera i contesti e azzera le chiavi. */
void dw_gk_free(dw_gkcrypt *g);

/* len byte di keystream a partire dalla posizione key_pos. */
dw_err dw_gk_keystream(dw_gkcrypt *g, uint64_t key_pos, uint8_t *out, size_t len);
/* buf ^= keystream(key_pos): cifra e decifra. */
dw_err dw_gk_crypt(dw_gkcrypt *g, uint64_t key_pos, uint8_t *buf, size_t len);

/* Chiave GMAC di indice index (> 0) dalla base. */
void dw_gk_gen_gmac_key(uint64_t index, const uint8_t base[16], const uint8_t iv[16], uint8_t out[16]);
/* GMAC di 4 B del buffer così com'è (il chiamante azzera i campi dovuti).
 * dw_gk_gmac (uscita) passa alla chiave dell'indice di key_pos se è più avanti;
 * dw_gk_gmac_peek (verifica in ingresso) non cambia mai lo stato: un pacchetto
 * falso con un key_pos lontano non sposta la chiave corrente. Dopo un GMAC valido
 * il chiamante conferma con dw_gk_gmac_commit. */
dw_err dw_gk_gmac(dw_gkcrypt *g, uint64_t key_pos, const uint8_t *buf, size_t len,
                  uint8_t out[DW_GK_GMAC_SIZE]);
dw_err dw_gk_gmac_peek(dw_gkcrypt *g, uint64_t key_pos, const uint8_t *buf, size_t len,
                       uint8_t out[DW_GK_GMAC_SIZE]);
dw_err dw_gk_gmac_commit(dw_gkcrypt *g, uint64_t key_pos);
/* Prove: lo stesso GMAC di dw_gk_gmac_peek e lo stesso keystream di dw_gk_crypt
 * calcolati sempre con Mbed TLS, per confrontare bit a bit la versione veloce
 * della Vita (bench dell'app di prova). */
dw_err dw_gk_gmac_reference(const dw_gkcrypt *g, uint64_t key_pos, const uint8_t *buf, size_t len,
                            uint8_t out[DW_GK_GMAC_SIZE]);
dw_err dw_gk_crypt_reference(const dw_gkcrypt *g, uint64_t key_pos, uint8_t *buf, size_t len);

#ifdef __cplusplus
}
#endif

#endif /* DW_GKCRYPT_H */
