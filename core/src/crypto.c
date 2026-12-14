/* SPDX-License-Identifier: AGPL-3.0-or-later */
#include "dw/crypto.h"
#include "dw/log.h"

#include <mbedtls/aes.h>
#include <mbedtls/ecp.h>
#include <mbedtls/gcm.h>
#include <mbedtls/hkdf.h>
#include <mbedtls/md.h>
#include <mbedtls/pk.h>
#include <mbedtls/platform_util.h>
#include <mbedtls/sha256.h>
#include <stdlib.h>
#include <string.h>

#if defined(_WIN32)
#include <windows.h>
#include <bcrypt.h>
#elif defined(__vita__)
#include <psp2/kernel/rng.h>
#else
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#endif

dw_err dw_random_bytes(void *buf, size_t len)
{
#if defined(_WIN32)
	if (len > 0xFFFFFFFFu)
		return DW_ERR_INVALID;
	NTSTATUS st = BCryptGenRandom(NULL, (PUCHAR)buf, (ULONG)len, BCRYPT_USE_SYSTEM_PREFERRED_RNG);
	return st == 0 ? DW_OK : DW_ERR_CRYPTO;
#elif defined(__vita__)
	uint8_t *p = (uint8_t *)buf;
	while (len > 0) {
		size_t n = len > 64 ? 64 : len; /* limite per chiamata */
		if (sceKernelGetRandomNumber(p, (unsigned)n) < 0)
			return DW_ERR_CRYPTO;
		p += n;
		len -= n;
	}
	return DW_OK;
#else
	int fd = open("/dev/urandom", O_RDONLY);
	if (fd < 0)
		return DW_ERR_CRYPTO;
	uint8_t *p = (uint8_t *)buf;
	while (len > 0) {
		ssize_t r = read(fd, p, len);
		if (r < 0 && errno == EINTR)
			continue;
		if (r <= 0) {
			close(fd);
			return DW_ERR_CRYPTO;
		}
		p += r;
		len -= (size_t)r;
	}
	close(fd);
	return DW_OK;
#endif
}

dw_err dw_sha1(const uint8_t *msg, size_t len, uint8_t out[DW_SHA1_SIZE])
{
	const mbedtls_md_info_t *md = mbedtls_md_info_from_type(MBEDTLS_MD_SHA1);
	if (!md)
		return DW_ERR_CRYPTO;
	return mbedtls_md(md, msg, len, out) == 0 ? DW_OK : DW_ERR_CRYPTO;
}

dw_err dw_hmac_sha256(const uint8_t *key, size_t key_len, const uint8_t *msg, size_t msg_len,
                      uint8_t out[DW_SHA256_SIZE])
{
	const mbedtls_md_info_t *md = mbedtls_md_info_from_type(MBEDTLS_MD_SHA256);
	if (!md)
		return DW_ERR_CRYPTO;
	return mbedtls_md_hmac(md, key, key_len, msg, msg_len, out) == 0 ? DW_OK : DW_ERR_CRYPTO;
}

dw_err dw_sha256(const void *msg, size_t len, uint8_t out[DW_SHA256_SIZE])
{
	if ((!msg && len) || !out)
		return DW_ERR_INVALID;
	/* is224 = 0: SHA-256 */
	return mbedtls_sha256((const unsigned char *)msg, len, out, 0) == 0 ? DW_OK : DW_ERR_CRYPTO;
}

/* il contesto di Mbed TLS dentro lo spazio di dw_sha256_ctx (crypto.h) */
_Static_assert(sizeof(mbedtls_sha256_context) <= sizeof(((dw_sha256_ctx *)0)->priv),
               "dw_sha256_ctx troppo piccolo per mbedtls_sha256_context");

dw_err dw_sha256_init(dw_sha256_ctx *c)
{
	if (!c)
		return DW_ERR_INVALID;
	mbedtls_sha256_context *m = (mbedtls_sha256_context *)(void *)c->priv;
	mbedtls_sha256_init(m);
	return mbedtls_sha256_starts(m, 0) == 0 ? DW_OK : DW_ERR_CRYPTO;
}

dw_err dw_sha256_update(dw_sha256_ctx *c, const void *data, size_t len)
{
	if (!c || (!data && len))
		return DW_ERR_INVALID;
	mbedtls_sha256_context *m = (mbedtls_sha256_context *)(void *)c->priv;
	return mbedtls_sha256_update(m, (const unsigned char *)data, len) == 0 ? DW_OK : DW_ERR_CRYPTO;
}

dw_err dw_sha256_finish(dw_sha256_ctx *c, uint8_t out[DW_SHA256_SIZE])
{
	if (!c || !out)
		return DW_ERR_INVALID;
	mbedtls_sha256_context *m = (mbedtls_sha256_context *)(void *)c->priv;
	int r = mbedtls_sha256_finish(m, out);
	mbedtls_sha256_free(m);
	return r == 0 ? DW_OK : DW_ERR_CRYPTO;
}

/* Carica in pk una chiave pubblica EC P-256 da DER SubjectPublicKeyInfo, con tutti i controlli di
 * dw_p256_spki_check. L'ordine conta per i test: prima la forma del DER, poi la lettura di Mbed TLS,
 * poi la curva per nome (una chiave secp256k1 da 88 byte deve cadere sulla curva, non sulla misura). */
static dw_err pk_load_p256(mbedtls_pk_context *pk, const uint8_t *spki, size_t len)
{
	if (!spki || len < 2 || len > 255)
		return DW_ERR_INVALID;
	/* DER esatto: una SEQUENCE con lunghezza in forma corta che occupa tutto il buffer. Mbed TLS
	 * non guarda i byte dopo la SEQUENCE esterna: qui niente byte in coda. */
	if (spki[0] != 0x30 || spki[1] >= 0x80 || (size_t)spki[1] + 2 != len)
		return DW_ERR_INVALID;
	if (mbedtls_pk_parse_public_key(pk, spki, len) != 0)
		return DW_ERR_INVALID;
	/* id-ecPublicKey (non ECDH), poi la curva esatta: secp256k1 e brainpoolP256r1 hanno 256 bit
	 * anche loro e sono attive sia in VitaSDK sia in MSYS2 */
	if (mbedtls_pk_get_type(pk) != MBEDTLS_PK_ECKEY)
		return DW_ERR_INVALID;
	const mbedtls_ecp_keypair *ec = mbedtls_pk_ec(*pk);
	if (!ec || mbedtls_ecp_keypair_get_group_id(ec) != MBEDTLS_ECP_DP_SECP256R1)
		return DW_ERR_INVALID;
	if (len != DW_P256_SPKI_SIZE)
		return DW_ERR_INVALID;
	return DW_OK;
}

dw_err dw_p256_spki_check(const uint8_t *spki, size_t spki_len)
{
	mbedtls_pk_context pk;
	mbedtls_pk_init(&pk);
	dw_err e = pk_load_p256(&pk, spki, spki_len);
	mbedtls_pk_free(&pk);
	return e;
}

/* Un INTEGER DER della firma (contenuto di len byte): positivo, codifica minima, al massimo 256 bit. */
static bool der_int_ok(const uint8_t *p, size_t len)
{
	if (len < 1 || len > 33)
		return false;
	if (p[0] & 0x80)
		return false; /* negativo */
	if (len > 1 && p[0] == 0x00 && !(p[1] & 0x80))
		return false; /* zero iniziale che non serve */
	if (len == 33 && p[0] != 0x00)
		return false; /* oltre 256 bit */
	return true;
}

/* Firma ECDSA in DER esatto: 30 L 02 Lr r 02 Ls s, lunghezze in forma corta, niente byte in coda.
 * Mbed TLS rifiuta già i byte in coda; il controllo qui rifiuta anche le codifiche non minime, così
 * dalla stessa firma non si ricavano varianti di byte diversi. */
static bool sig_der_exact(const uint8_t *s, size_t n)
{
	if (!s || n < DW_ECDSA_P256_SIG_MIN || n > DW_ECDSA_P256_SIG_MAX)
		return false;
	if (s[0] != 0x30 || s[1] != n - 2)
		return false;
	size_t i = 2;
	for (int k = 0; k < 2; k++) {
		if (n - i < 2 || s[i] != 0x02 || (s[i + 1] & 0x80))
			return false;
		size_t l = s[i + 1];
		i += 2;
		if (l > n - i || !der_int_ok(s + i, l))
			return false;
		i += l;
	}
	return i == n;
}

dw_err dw_ecdsa_p256_verify(const uint8_t *spki, size_t spki_len, const uint8_t hash[DW_SHA256_SIZE],
                            const uint8_t *sig, size_t sig_len)
{
	if (!hash)
		return DW_ERR_INVALID;
	mbedtls_pk_context pk;
	mbedtls_pk_init(&pk);
	dw_err e = pk_load_p256(&pk, spki, spki_len);
	if (e == DW_OK) {
		if (!sig_der_exact(sig, sig_len))
			e = DW_ERR_CRYPTO;
		else
			e = mbedtls_pk_verify(&pk, MBEDTLS_MD_SHA256, hash, DW_SHA256_SIZE, sig, sig_len) == 0
			        ? DW_OK
			        : DW_ERR_CRYPTO;
	}
	mbedtls_pk_free(&pk);
	return e;
}

dw_err dw_spki_fingerprint(const uint8_t *spki, size_t spki_len, uint8_t out[DW_SHA256_SIZE])
{
	dw_err e = dw_p256_spki_check(spki, spki_len);
	if (e != DW_OK)
		return e;
	return dw_sha256(spki, spki_len, out);
}

static dw_err aes_cfb(int mode, const uint8_t key[16], const uint8_t iv[16], const uint8_t *in,
                      uint8_t *out, size_t len)
{
	mbedtls_aes_context ctx;
	uint8_t iv_copy[16];
	size_t iv_off = 0;
	memcpy(iv_copy, iv, 16);
	mbedtls_aes_init(&ctx);
	/* CFB usa la cifratura del blocco in entrambe le direzioni */
	int r = mbedtls_aes_setkey_enc(&ctx, key, 128);
	if (r == 0)
		r = mbedtls_aes_crypt_cfb128(&ctx, mode, len, &iv_off, iv_copy, in, out);
	mbedtls_aes_free(&ctx);
	return r == 0 ? DW_OK : DW_ERR_CRYPTO;
}

dw_err dw_aes128_cfb_encrypt(const uint8_t key[16], const uint8_t iv[16], const uint8_t *in,
                             uint8_t *out, size_t len)
{
	return aes_cfb(MBEDTLS_AES_ENCRYPT, key, iv, in, out, len);
}

dw_err dw_aes128_cfb_decrypt(const uint8_t key[16], const uint8_t iv[16], const uint8_t *in,
                             uint8_t *out, size_t len)
{
	return aes_cfb(MBEDTLS_AES_DECRYPT, key, iv, in, out, len);
}

/* ------------------------------------------------------------ file sigillati */

dw_err dw_hkdf_sha256(const void *salt, size_t salt_len, const uint8_t *ikm, size_t ikm_len, const void *info,
                      size_t info_len, uint8_t *out, size_t out_len)
{
	const mbedtls_md_info_t *md = mbedtls_md_info_from_type(MBEDTLS_MD_SHA256);
	if (!md || !ikm || !ikm_len || !out || !out_len)
		return DW_ERR_INVALID;
	/* Mbed TLS azzera da sé la chiave intermedia sulla pila */
	return mbedtls_hkdf(md, (const unsigned char *)salt, salt_len, ikm, ikm_len, (const unsigned char *)info, info_len, out,
	                    out_len) == 0
	           ? DW_OK
	           : DW_ERR_CRYPTO;
}

/* Il contesto (tabelle ricavate dalla chiave) sta nello heap, mai sulla pila: la pila finisce intera nel file che la
 * PSVITA salva dopo un blocco. mbedtls_gcm_free lo azzera. */
static mbedtls_gcm_context *gcm_nuovo(const uint8_t key[32])
{
	mbedtls_gcm_context *g = (mbedtls_gcm_context *)malloc(sizeof(*g));
	if (!g)
		return NULL;
	mbedtls_gcm_init(g);
	if (mbedtls_gcm_setkey(g, MBEDTLS_CIPHER_ID_AES, key, 256) == 0)
		return g;
	mbedtls_gcm_free(g);
	free(g);
	return NULL;
}

dw_err dw_aes256_gcm_seal(const uint8_t key[32], const uint8_t nonce[DW_GCM_NONCE_SIZE], const void *aad, size_t aad_len,
                          const uint8_t *in, uint8_t *out, size_t len, uint8_t tag[DW_GCM_TAG_SIZE])
{
	if (!key || !nonce || !tag || (len && (!in || !out)))
		return DW_ERR_INVALID;
	mbedtls_gcm_context *g = gcm_nuovo(key);
	if (!g)
		return DW_ERR_CRYPTO;
	int r = mbedtls_gcm_crypt_and_tag(g, MBEDTLS_GCM_ENCRYPT, len, nonce, DW_GCM_NONCE_SIZE, (const unsigned char *)aad,
	                                  aad_len, in, out, DW_GCM_TAG_SIZE, tag);
	mbedtls_gcm_free(g);
	free(g);
	return r == 0 ? DW_OK : DW_ERR_CRYPTO;
}

dw_err dw_aes256_gcm_open(const uint8_t key[32], const uint8_t nonce[DW_GCM_NONCE_SIZE], const void *aad, size_t aad_len,
                          const uint8_t *in, uint8_t *out, size_t len, const uint8_t tag[DW_GCM_TAG_SIZE])
{
	if (!key || !nonce || !tag || (len && (!in || !out)))
		return DW_ERR_INVALID;
	mbedtls_gcm_context *g = gcm_nuovo(key);
	if (!g) {
		if (len)
			mbedtls_platform_zeroize(out, len);
		return DW_ERR_BUFFER; /* memoria finita: del contenuto non si sa niente */
	}
	int r = mbedtls_gcm_auth_decrypt(g, len, nonce, DW_GCM_NONCE_SIZE, (const unsigned char *)aad, aad_len, tag, DW_GCM_TAG_SIZE, in, out);
	mbedtls_gcm_free(g);
	free(g);
	if (r != 0 && len)
		mbedtls_platform_zeroize(out, len);
	return r == 0 ? DW_OK : r == MBEDTLS_ERR_GCM_AUTH_FAILED ? DW_ERR_CRYPTO : DW_ERR_BUFFER;
}
