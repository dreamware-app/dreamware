/* SPDX-License-Identifier: AGPL-3.0-or-later */
#include "dw/gkcrypt.h"
#include "dw/crypto.h"

#include <mbedtls/ecdh.h>
#include <mbedtls/platform_util.h>
#include <mbedtls/sha256.h>

#include <string.h>

/* ------------------------------------------------------------ ECDH */

static int rng(void *ctx, unsigned char *out, size_t len)
{
	(void)ctx;
	return dw_random_bytes(out, len) == DW_OK ? 0 : -1;
}

static void ecdh_setup(dw_ecdh *e)
{
	mbedtls_ecp_group_init(&e->grp);
	mbedtls_mpi_init(&e->d);
	mbedtls_ecp_point_init(&e->q);
}

dw_err dw_ecdh_init(dw_ecdh *e)
{
	ecdh_setup(e);
	if (mbedtls_ecp_group_load(&e->grp, MBEDTLS_ECP_DP_SECP256K1) != 0 ||
	    mbedtls_ecp_gen_keypair(&e->grp, &e->d, &e->q, rng, NULL) != 0) {
		dw_ecdh_free(e);
		return DW_ERR_CRYPTO;
	}
	return DW_OK;
}

dw_err dw_ecdh_init_private(dw_ecdh *e, const uint8_t priv[32])
{
	ecdh_setup(e);
	if (mbedtls_ecp_group_load(&e->grp, MBEDTLS_ECP_DP_SECP256K1) != 0 ||
	    mbedtls_mpi_read_binary(&e->d, priv, 32) != 0 ||
	    mbedtls_ecp_check_privkey(&e->grp, &e->d) != 0 ||
	    mbedtls_ecp_mul(&e->grp, &e->q, &e->d, &e->grp.G, rng, NULL) != 0) {
		dw_ecdh_free(e);
		return DW_ERR_CRYPTO;
	}
	return DW_OK;
}

void dw_ecdh_free(dw_ecdh *e)
{
	mbedtls_ecp_point_free(&e->q);
	mbedtls_mpi_free(&e->d);
	mbedtls_ecp_group_free(&e->grp);
}

dw_err dw_ecdh_pub(const dw_ecdh *e, uint8_t out[DW_ECDH_PUB_SIZE])
{
	size_t olen = 0;
	if (mbedtls_ecp_point_write_binary(&e->grp, &e->q, MBEDTLS_ECP_PF_UNCOMPRESSED, &olen, out,
	                                   DW_ECDH_PUB_SIZE) != 0 ||
	    olen != DW_ECDH_PUB_SIZE)
		return DW_ERR_CRYPTO;
	return DW_OK;
}

dw_err dw_ecdh_sign(const uint8_t hk[DW_HANDSHAKE_KEY_SIZE], const uint8_t *pub, size_t pub_len,
                    uint8_t sig[32])
{
	return dw_hmac_sha256(hk, DW_HANDSHAKE_KEY_SIZE, pub, pub_len, sig);
}

dw_err dw_ecdh_derive(dw_ecdh *e, const uint8_t *remote_pub, size_t remote_pub_len,
                      const uint8_t hk[DW_HANDSHAKE_KEY_SIZE], const uint8_t *remote_sig,
                      size_t remote_sig_len, uint8_t secret[DW_ECDH_SECRET_SIZE])
{
	uint8_t expected[32];
	if (remote_sig_len != sizeof(expected) || dw_ecdh_sign(hk, remote_pub, remote_pub_len, expected) != DW_OK)
		return DW_ERR_CRYPTO;
	uint8_t diff = 0;
	for (size_t i = 0; i < sizeof(expected); i++)
		diff |= (uint8_t)(expected[i] ^ remote_sig[i]);
	if (diff != 0)
		return DW_ERR_CRYPTO;

	mbedtls_ecp_point qp;
	mbedtls_mpi z;
	mbedtls_ecp_point_init(&qp);
	mbedtls_mpi_init(&z);
	dw_err res = DW_ERR_CRYPTO;
	if (mbedtls_ecp_point_read_binary(&e->grp, &qp, remote_pub, remote_pub_len) == 0 &&
	    mbedtls_ecp_check_pubkey(&e->grp, &qp) == 0 &&
	    mbedtls_ecdh_compute_shared(&e->grp, &z, &qp, &e->d, rng, NULL) == 0 &&
	    mbedtls_mpi_write_binary(&z, secret, DW_ECDH_SECRET_SIZE) == 0)
		res = DW_OK;
	mbedtls_mpi_free(&z);
	mbedtls_ecp_point_free(&qp);
	return res;
}

/* ------------------------------------------------------------ GKCrypt */

#ifdef DW_OPENSSL_ARM
/* Vita: assembly di OpenSSL (third_party/openssl, Apache-2.0). Sul PC Mbed TLS. */
int AES_set_encrypt_key(const unsigned char *user_key, const int bits, dw_aes_key *key);
void AES_encrypt(const unsigned char *in, unsigned char *out, const dw_aes_key *key);
void gcm_init_neon(uint64_t htable[2], const uint64_t h[2]);
void gcm_gmult_neon(uint64_t xi[2], const uint64_t htable[2]);
void gcm_ghash_neon(uint64_t xi[2], const uint64_t htable[2], const uint8_t *inp, size_t len);
#endif

/* out = iv + v, con iv intero little endian a 128 bit */
static void counter_add(uint8_t out[16], const uint8_t iv[16], uint64_t v)
{
	unsigned carry = 0;
	for (int i = 0; i < 16; i++) {
		unsigned s = (unsigned)iv[i] + (unsigned)(v & 0xffu) + carry;
		out[i] = (uint8_t)s;
		carry = s >> 8;
		v >>= 8;
	}
}

/* ctr += 1 come intero little endian a 128 bit */
static void counter_inc(uint8_t ctr[16])
{
	for (int i = 0; i < 16 && ++ctr[i] == 0; i++) {
	}
}

static void fold_sha256(const uint8_t *data, size_t len, uint8_t out[16])
{
	uint8_t h[32];
	mbedtls_sha256(data, len, h, 0);
	for (int i = 0; i < 16; i++)
		out[i] = (uint8_t)(h[i] ^ h[16 + i]);
	mbedtls_platform_zeroize(h, sizeof(h));
}

void dw_gk_gen_gmac_key(uint64_t index, const uint8_t base[16], const uint8_t iv[16], uint8_t out[16])
{
	uint8_t data[32];
	memcpy(data, base, 16);
	counter_add(data + 16, iv, index * DW_GK_GMAC_REFRESH_IV_OFFSET);
	fold_sha256(data, sizeof(data), out);
	mbedtls_platform_zeroize(data, sizeof(data));
}

/* ---- primitive: AES di un blocco e GMAC con una chiave preparata ---- */

#ifdef DW_OPENSSL_ARM
static uint64_t rd_be64(const uint8_t *p)
{
	uint64_t v = 0;
	for (int i = 0; i < 8; i++)
		v = v << 8 | p[i];
	return v;
}

/* chiave GMAC: schedule AES e H = E_K(0) "twisted" per il GHASH NEON */
static dw_err gkey_set(dw_gmac_key *k, const uint8_t key[16])
{
	if (AES_set_encrypt_key(key, 128, &k->aes) != 0)
		return DW_ERR_CRYPTO;
	uint8_t zero[16] = {0}, h[16];
	AES_encrypt(zero, h, &k->aes);
	uint64_t hh[2] = {rd_be64(h), rd_be64(h + 8)}; /* H come due interi, come vuole gcm_init_neon */
	gcm_init_neon(k->h, hh);
	mbedtls_platform_zeroize(h, sizeof(h));
	mbedtls_platform_zeroize(hh, sizeof(hh));
	return DW_OK;
}

/* GCM con IV da 16 byte, dati autenticati = buf, niente testo: i primi 4 byte di
 * E_K(J0) ^ GHASH(buf || lunghezze), con J0 = GHASH(IV || 0^64 || [128]64). Lo stesso
 * risultato di mbedtls_gcm_crypt_and_tag (verificato bit a bit dal bench). */
static void gkey_tag(const dw_gmac_key *k, const uint8_t iv16[16], const uint8_t *buf, size_t len,
                     uint8_t out[DW_GK_GMAC_SIZE])
{
	uint64_t y[2] __attribute__((aligned(16))), x[2] __attribute__((aligned(16)));
	uint8_t *yb = (uint8_t *)y, *xb = (uint8_t *)x, ek0[16];
	memcpy(yb, iv16, 16);
	gcm_gmult_neon(y, k->h);
	yb[15] ^= 0x80; /* blocco delle lunghezze dell'IV: [0]64 || [16 * 8]64 */
	gcm_gmult_neon(y, k->h);
	AES_encrypt(yb, ek0, &k->aes);
	memset(x, 0, sizeof(x));
	size_t full = len & ~(size_t)15;
	if (full)
		gcm_ghash_neon(x, k->h, buf, full);
	if (len > full) {
		for (size_t i = 0; i < len - full; i++)
			xb[i] ^= buf[full + i];
		gcm_gmult_neon(x, k->h);
	}
	uint64_t bits = (uint64_t)len * 8; /* [len(A)]64 || [len(C) = 0]64 */
	for (int i = 0; i < 8; i++)
		xb[i] ^= (uint8_t)(bits >> (56 - 8 * i));
	gcm_gmult_neon(x, k->h);
	for (int i = 0; i < DW_GK_GMAC_SIZE; i++)
		out[i] = (uint8_t)(xb[i] ^ ek0[i]);
	/* GHASH e J0 lasciati sullo stack rivelerebbero H (e da lì l'IV della sessione) */
	mbedtls_platform_zeroize(ek0, sizeof(ek0));
	mbedtls_platform_zeroize(x, sizeof(x));
	mbedtls_platform_zeroize(y, sizeof(y));
}
#endif

/* GMAC con Mbed TLS (PC, e riferimento per le prove sulla Vita) */
static dw_err gmac_mbed(const uint8_t key[16], const uint8_t iv16[16], const uint8_t *buf, size_t len,
                        uint8_t out[DW_GK_GMAC_SIZE])
{
	mbedtls_gcm_context ctx;
	mbedtls_gcm_init(&ctx);
	uint8_t tag[DW_GK_GMAC_SIZE];
	dw_err e = mbedtls_gcm_setkey(&ctx, MBEDTLS_CIPHER_ID_AES, key, 128) == 0 &&
	                   mbedtls_gcm_crypt_and_tag(&ctx, MBEDTLS_GCM_ENCRYPT, 0, iv16, 16, buf, len, NULL, NULL,
	                                             sizeof(tag), tag) == 0
	               ? DW_OK
	               : DW_ERR_CRYPTO;
	if (e == DW_OK)
		memcpy(out, tag, sizeof(tag));
	mbedtls_gcm_free(&ctx);
	return e;
}

/* ---- contesto ---- */

static dw_err gk_setup(dw_gkcrypt *g)
{
	g->ready = true;
#ifdef DW_OPENSSL_ARM
	if (AES_set_encrypt_key(g->key_base, 128, &g->akey) != 0 || gkey_set(&g->gkey, g->gmac_current) != DW_OK) {
		dw_gk_free(g);
		return DW_ERR_CRYPTO;
	}
#else
	mbedtls_aes_init(&g->aes);
	mbedtls_gcm_init(&g->gcm);
	if (mbedtls_aes_setkey_enc(&g->aes, g->key_base, 128) != 0 ||
	    mbedtls_gcm_setkey(&g->gcm, MBEDTLS_CIPHER_ID_AES, g->gmac_current, 128) != 0) {
		dw_gk_free(g);
		return DW_ERR_CRYPTO;
	}
#endif
	return DW_OK;
}

dw_err dw_gk_init(dw_gkcrypt *g, uint8_t index, const uint8_t hk[DW_HANDSHAKE_KEY_SIZE],
                  const uint8_t secret[DW_ECDH_SECRET_SIZE])
{
	memset(g, 0, sizeof(*g));
	uint8_t msg[3 + DW_HANDSHAKE_KEY_SIZE + 2];
	msg[0] = 0x01;
	msg[1] = index;
	msg[2] = 0x00;
	memcpy(msg + 3, hk, DW_HANDSHAKE_KEY_SIZE);
	msg[3 + DW_HANDSHAKE_KEY_SIZE] = 0x01;
	msg[4 + DW_HANDSHAKE_KEY_SIZE] = 0x00;
	uint8_t d[32];
	if (dw_hmac_sha256(secret, DW_ECDH_SECRET_SIZE, msg, sizeof(msg), d) != DW_OK) {
		mbedtls_platform_zeroize(msg, sizeof(msg));
		return DW_ERR_CRYPTO;
	}
	memcpy(g->key_base, d, 16);
	memcpy(g->iv, d + 16, 16);
	uint8_t kv[32];
	memcpy(kv, g->key_base, 16);
	memcpy(kv + 16, g->iv, 16);
	fold_sha256(kv, sizeof(kv), g->gmac_base);
	memcpy(g->gmac_current, g->gmac_base, 16);
	g->gmac_index = 0;
	mbedtls_platform_zeroize(msg, sizeof(msg));
	mbedtls_platform_zeroize(d, sizeof(d));
	mbedtls_platform_zeroize(kv, sizeof(kv));
	return gk_setup(g);
}

dw_err dw_gk_init_raw(dw_gkcrypt *g, const uint8_t key_base[16], const uint8_t iv[16],
                      const uint8_t gmac_base[16], const uint8_t gmac_current[16])
{
	memset(g, 0, sizeof(*g));
	memcpy(g->key_base, key_base, 16);
	memcpy(g->iv, iv, 16);
	memcpy(g->gmac_base, gmac_base, 16);
	memcpy(g->gmac_current, gmac_current, 16);
	g->gmac_index = 0;
	return gk_setup(g);
}

void dw_gk_free(dw_gkcrypt *g)
{
#ifndef DW_OPENSSL_ARM
	if (g->ready) {
		mbedtls_gcm_free(&g->gcm);
		mbedtls_aes_free(&g->aes);
	}
#endif
	mbedtls_platform_zeroize(g, sizeof(*g)); /* chiavi della sessione */
}

/* ---- keystream ---- */

/* un blocco di keystream: AES(key_base, ctr) */
static dw_err ks_block(dw_gkcrypt *g, const uint8_t ctr[16], uint8_t ks[16])
{
#ifdef DW_OPENSSL_ARM
	AES_encrypt(ctr, ks, &g->akey);
	return DW_OK;
#else
	return mbedtls_aes_crypt_ecb(&g->aes, MBEDTLS_AES_ENCRYPT, ctr, ks) == 0 ? DW_OK : DW_ERR_CRYPTO;
#endif
}

dw_err dw_gk_keystream(dw_gkcrypt *g, uint64_t key_pos, uint8_t *out, size_t len)
{
	uint64_t block = key_pos / DW_GK_BLOCK;
	size_t off = (size_t)(key_pos % DW_GK_BLOCK);
	uint8_t ctr[16], ks[16];
	while (len > 0) {
		counter_add(ctr, g->iv, block++);
		if (ks_block(g, ctr, ks) != DW_OK)
			return DW_ERR_CRYPTO;
		size_t n = DW_GK_BLOCK - off < len ? DW_GK_BLOCK - off : len;
		memcpy(out, ks + off, n);
		out += n;
		len -= n;
		off = 0;
	}
	return DW_OK;
}

dw_err dw_gk_crypt(dw_gkcrypt *g, uint64_t key_pos, uint8_t *buf, size_t len)
{
	size_t off = (size_t)(key_pos % DW_GK_BLOCK);
	uint8_t ctr[16], ks[16] __attribute__((aligned(4)));
	counter_add(ctr, g->iv, key_pos / DW_GK_BLOCK);
	bool first = true;
	while (len > 0) {
		if (!first)
			counter_inc(ctr);
		first = false;
		if (ks_block(g, ctr, ks) != DW_OK)
			return DW_ERR_CRYPTO;
		if (off == 0 && len >= DW_GK_BLOCK) {
			/* blocco intero: XOR a parole di 32 bit (memcpy: buf può non essere allineato) */
			for (int w = 0; w < 4; w++) {
				uint32_t a, k;
				memcpy(&a, buf + 4 * w, 4);
				memcpy(&k, ks + 4 * w, 4);
				a ^= k;
				memcpy(buf + 4 * w, &a, 4);
			}
			buf += DW_GK_BLOCK;
			len -= DW_GK_BLOCK;
			continue;
		}
		size_t n = DW_GK_BLOCK - off < len ? DW_GK_BLOCK - off : len;
		for (size_t i = 0; i < n; i++)
			buf[i] ^= ks[off + i];
		buf += n;
		len -= n;
		off = 0;
	}
	mbedtls_platform_zeroize(ks, sizeof(ks));
	return DW_OK;
}

/* ---- GMAC ---- */

static uint64_t gmac_index_of(uint64_t key_pos)
{
	return key_pos ? (key_pos - 1) / DW_GK_GMAC_REFRESH_KEY_POS : 0;
}

/* chiave GMAC dell'indice index */
static void gmac_key_of(const dw_gkcrypt *g, uint64_t index, uint8_t key[16])
{
	if (index == 0)
		memcpy(key, g->gmac_base, 16);
	else
		dw_gk_gen_gmac_key(index, g->gmac_base, g->iv, key);
}

/* GMAC con la chiave di indice index senza toccare quella corrente. */
static dw_err gmac_tmp_key(dw_gkcrypt *g, uint64_t index, const uint8_t iv16[16], const uint8_t *buf, size_t len,
                           uint8_t out[DW_GK_GMAC_SIZE])
{
	uint8_t key[16];
	gmac_key_of(g, index, key);
#ifdef DW_OPENSSL_ARM
	dw_gmac_key tmp;
	dw_err e = gkey_set(&tmp, key);
	if (e == DW_OK)
		gkey_tag(&tmp, iv16, buf, len, out);
	mbedtls_platform_zeroize(&tmp, sizeof(tmp));
#else
	dw_err e = gmac_mbed(key, iv16, buf, len, out);
#endif
	mbedtls_platform_zeroize(key, sizeof(key));
	return e;
}

dw_err dw_gk_gmac_commit(dw_gkcrypt *g, uint64_t key_pos)
{
	uint64_t index = gmac_index_of(key_pos);
	if (index <= g->gmac_index)
		return DW_OK;
	dw_gk_gen_gmac_key(index, g->gmac_base, g->iv, g->gmac_current);
#ifdef DW_OPENSSL_ARM
	if (gkey_set(&g->gkey, g->gmac_current) != DW_OK)
		return DW_ERR_CRYPTO;
#else
	if (mbedtls_gcm_setkey(&g->gcm, MBEDTLS_CIPHER_ID_AES, g->gmac_current, 128) != 0)
		return DW_ERR_CRYPTO;
#endif
	g->gmac_index = index;
	return DW_OK;
}

dw_err dw_gk_gmac_peek(dw_gkcrypt *g, uint64_t key_pos, const uint8_t *buf, size_t len,
                       uint8_t out[DW_GK_GMAC_SIZE])
{
	uint64_t index = gmac_index_of(key_pos);
	uint8_t iv16[16];
	counter_add(iv16, g->iv, key_pos / DW_GK_BLOCK);
	if (index != g->gmac_index)
		return gmac_tmp_key(g, index, iv16, buf, len, out);
#ifdef DW_OPENSSL_ARM
	gkey_tag(&g->gkey, iv16, buf, len, out);
	return DW_OK;
#else
	uint8_t tag[DW_GK_GMAC_SIZE];
	if (mbedtls_gcm_crypt_and_tag(&g->gcm, MBEDTLS_GCM_ENCRYPT, 0, iv16, 16, buf, len, NULL, NULL, sizeof(tag),
	                              tag) != 0)
		return DW_ERR_CRYPTO;
	memcpy(out, tag, sizeof(tag));
	return DW_OK;
#endif
}

dw_err dw_gk_gmac(dw_gkcrypt *g, uint64_t key_pos, const uint8_t *buf, size_t len,
                  uint8_t out[DW_GK_GMAC_SIZE])
{
	/* chiave nuova: diventa quella corrente (in uscita il key_pos cresce sempre) */
	dw_err e = dw_gk_gmac_commit(g, key_pos);
	return e != DW_OK ? e : dw_gk_gmac_peek(g, key_pos, buf, len, out);
}

/* ---- riferimenti con Mbed TLS (prove) ---- */

dw_err dw_gk_gmac_reference(const dw_gkcrypt *g, uint64_t key_pos, const uint8_t *buf, size_t len,
                            uint8_t out[DW_GK_GMAC_SIZE])
{
	uint8_t key[16], iv16[16];
	gmac_key_of(g, gmac_index_of(key_pos), key);
	counter_add(iv16, g->iv, key_pos / DW_GK_BLOCK);
	dw_err e = gmac_mbed(key, iv16, buf, len, out);
	mbedtls_platform_zeroize(key, sizeof(key));
	return e;
}

dw_err dw_gk_crypt_reference(const dw_gkcrypt *g, uint64_t key_pos, uint8_t *buf, size_t len)
{
	mbedtls_aes_context aes;
	mbedtls_aes_init(&aes);
	dw_err e = mbedtls_aes_setkey_enc(&aes, g->key_base, 128) == 0 ? DW_OK : DW_ERR_CRYPTO;
	size_t off = (size_t)(key_pos % DW_GK_BLOCK);
	uint8_t ctr[16], ks[16];
	counter_add(ctr, g->iv, key_pos / DW_GK_BLOCK);
	bool first = true;
	while (e == DW_OK && len > 0) {
		if (!first)
			counter_inc(ctr);
		first = false;
		if (mbedtls_aes_crypt_ecb(&aes, MBEDTLS_AES_ENCRYPT, ctr, ks) != 0) {
			e = DW_ERR_CRYPTO;
			break;
		}
		size_t n = DW_GK_BLOCK - off < len ? DW_GK_BLOCK - off : len;
		for (size_t i = 0; i < n; i++)
			buf[i] ^= ks[off + i];
		buf += n;
		len -= n;
		off = 0;
	}
	mbedtls_aes_free(&aes);
	mbedtls_platform_zeroize(ks, sizeof(ks));
	return e;
}
