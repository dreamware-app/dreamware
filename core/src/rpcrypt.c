/* SPDX-License-Identifier: AGPL-3.0-or-later
 * RPCrypt, solo PS5 (decisione D6). */
#include "dw/rpcrypt.h"
#include "dw/crypto.h"
#include "dw/psn.h"

#include "rp_keys.h"

#include <string.h>

dw_err dw_rpcrypt_init_session(dw_rpcrypt *c, dw_target target, const uint8_t nonce[16],
                               const uint8_t morning[16])
{
	if (!c || !nonce || !morning || !dw_target_is_supported(target))
		return DW_ERR_UNSUPPORTED;
	const uint8_t *key_a = dw_rp_session_keys_a + (size_t)(nonce[0] >> 3) * DW_RP_SESSION_BLOCK_SIZE;
	const uint8_t *key_b = dw_rp_session_keys_b + (size_t)(nonce[7] >> 3) * DW_RP_SESSION_BLOCK_SIZE;

	c->target = target;
	for (unsigned i = 0; i < DW_RPCRYPT_KEY_SIZE; i++) {
		c->ambassador[i] = (uint8_t)((uint8_t)(nonce[i] - 0x2D - i) ^ key_a[i]);
		c->bright[i] = (uint8_t)((uint8_t)(morning[i] + 0x18 + i) ^ nonce[i] ^ key_b[i]);
	}
	return DW_OK;
}

dw_err dw_rpcrypt_init_regist(dw_rpcrypt *c, dw_target target, const uint8_t ambassador[16],
                              size_t key_0_off, uint32_t pin)
{
	if (!c || !ambassador || !dw_target_is_supported(target))
		return DW_ERR_UNSUPPORTED;
	if (key_0_off >= DW_RP_REGIST_STRIDE)
		return DW_ERR_INVALID;
	c->target = target;
	memcpy(c->ambassador, ambassador, DW_RPCRYPT_KEY_SIZE);
	for (unsigned i = 0; i < DW_RPCRYPT_KEY_SIZE; i++)
		c->bright[i] = dw_rp_regist_keys_0[i * DW_RP_REGIST_STRIDE + key_0_off];
	/* il PIN entra come uint32 big-endian negli ultimi 4 byte della chiave */
	c->bright[12] ^= (uint8_t)(pin >> 24);
	c->bright[13] ^= (uint8_t)(pin >> 16);
	c->bright[14] ^= (uint8_t)(pin >> 8);
	c->bright[15] ^= (uint8_t)pin;
	return DW_OK;
}

dw_err dw_rpcrypt_aeropause(dw_target target, size_t key_1_off, const uint8_t ambassador[16],
                            uint8_t aeropause[16])
{
	if (!ambassador || !aeropause || !dw_target_is_supported(target))
		return DW_ERR_UNSUPPORTED;
	if (key_1_off >= DW_RP_REGIST_STRIDE)
		return DW_ERR_INVALID;
	for (unsigned i = 0; i < DW_RPCRYPT_KEY_SIZE; i++)
		aeropause[i] = (uint8_t)((ambassador[i] ^ dw_rp_regist_keys_1[i * DW_RP_REGIST_STRIDE + key_1_off]) -
		                         0x2D + i);
	return DW_OK;
}

dw_err dw_rpcrypt_init_regist_psn(dw_rpcrypt *c, dw_target target, const uint8_t ambassador[16],
                                  size_t key_0_off, const uint8_t custom_data1[16],
                                  const uint8_t data1[16], const uint8_t data2[16])
{
	if (!c || !ambassador || !custom_data1 || !data1 || !data2 || !dw_target_is_supported(target))
		return DW_ERR_UNSUPPORTED;
	if (key_0_off >= DW_RP_REGIST_STRIDE)
		return DW_ERR_INVALID;
	/* customData1 cifrato con un contesto RPCrypt fatto da data1 (chiave) e data2 (seme
	 * dell'IV), contatore 0 */
	dw_rpcrypt cd;
	uint8_t e[DW_RPCRYPT_KEY_SIZE];
	cd.target = target;
	memcpy(cd.bright, data1, DW_RPCRYPT_KEY_SIZE);
	memcpy(cd.ambassador, data2, DW_RPCRYPT_KEY_SIZE);
	dw_err err = dw_rpcrypt_encrypt(&cd, 0, custom_data1, e, DW_RPCRYPT_KEY_SIZE);
	if (err == DW_OK) {
		c->target = target;
		memcpy(c->ambassador, ambassador, DW_RPCRYPT_KEY_SIZE);
		for (unsigned i = 0; i < DW_RPCRYPT_KEY_SIZE; i++)
			c->bright[i] = (uint8_t)(dw_rp_regist_keys_0[i * DW_RP_REGIST_STRIDE + key_0_off] ^ e[i]);
	}
	dw_psn_wipe(&cd, sizeof(cd));
	dw_psn_wipe(e, sizeof(e));
	return err;
}

dw_err dw_rpcrypt_aeropause_psn(dw_target target, size_t key_1_off, const uint8_t ambassador[16],
                                uint8_t aeropause[16])
{
	if (!ambassador || !aeropause || !dw_target_is_supported(target))
		return DW_ERR_UNSUPPORTED;
	if (key_1_off >= DW_RP_REGIST_STRIDE)
		return DW_ERR_INVALID;
	for (unsigned i = 0; i < DW_RPCRYPT_KEY_SIZE; i++)
		aeropause[i] = (uint8_t)((uint8_t)(ambassador[i] - i + 0x2B) ^
		                         dw_rp_regist_keys_1[i * DW_RP_REGIST_STRIDE + key_1_off]);
	return DW_OK;
}

dw_err dw_rpcrypt_iv(const dw_rpcrypt *c, uint64_t counter, uint8_t iv[16])
{
	if (!c || !dw_target_is_supported(c->target))
		return DW_ERR_UNSUPPORTED;
	uint8_t msg[DW_RPCRYPT_KEY_SIZE + 8];
	memcpy(msg, c->ambassador, DW_RPCRYPT_KEY_SIZE);
	for (int i = 0; i < 8; i++)
		msg[DW_RPCRYPT_KEY_SIZE + i] = (uint8_t)(counter >> (56 - 8 * i));
	uint8_t mac[DW_SHA256_SIZE];
	dw_err e = dw_hmac_sha256(dw_rp_hmac_key, DW_RP_HMAC_KEY_SIZE, msg, sizeof(msg), mac);
	if (e != DW_OK)
		return e;
	memcpy(iv, mac, 16);
	return DW_OK;
}

dw_err dw_rpcrypt_encrypt(const dw_rpcrypt *c, uint64_t counter, const uint8_t *in, uint8_t *out,
                          size_t len)
{
	uint8_t iv[16];
	dw_err e = dw_rpcrypt_iv(c, counter, iv);
	if (e != DW_OK)
		return e;
	return dw_aes128_cfb_encrypt(c->bright, iv, in, out, len);
}

dw_err dw_rpcrypt_decrypt(const dw_rpcrypt *c, uint64_t counter, const uint8_t *in, uint8_t *out,
                          size_t len)
{
	uint8_t iv[16];
	dw_err e = dw_rpcrypt_iv(c, counter, iv);
	if (e != DW_OK)
		return e;
	return dw_aes128_cfb_decrypt(c->bright, iv, in, out, len);
}
