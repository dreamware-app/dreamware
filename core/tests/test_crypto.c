/* SPDX-License-Identifier: AGPL-3.0-or-later
 * Test delle primitive e di RPCrypt.
 * I vettori "rpcrypt_*" provengono dai test di chiaki-ng (test/rpcrypt.c, AGPL-3.0):
 * sono dati di riferimento, non codice.
 */
#include "dw/crypto.h"
#include "dw/rpcrypt.h"
#include "dwtest.h"

TEST(test_base64)
{
	char out[32];
	uint8_t bin[16];
	CHECK(dw_base64_encode((const uint8_t *)"Man", 3, out, sizeof(out)) == 4);
	CHECK_STR(out, "TWFu");
	CHECK(dw_base64_encode((const uint8_t *)"Ma", 2, out, sizeof(out)) == 4);
	CHECK_STR(out, "TWE=");
	CHECK(dw_base64_encode((const uint8_t *)"M", 1, out, sizeof(out)) == 4);
	CHECK_STR(out, "TQ==");
	const uint8_t id[8] = {0x01, 0x23, 0x45, 0x67, 0x89, 0xab, 0xcd, 0xef};
	CHECK(dw_base64_encode(id, 8, out, sizeof(out)) == 12);
	CHECK_STR(out, "ASNFZ4mrze8=");
	CHECK(dw_base64_decode("ASNFZ4mrze8=", 12, bin, sizeof(bin)) == 8);
	CHECK(memcmp(bin, id, 8) == 0);
	CHECK(dw_base64_decode("TQ==\r\n", 6, bin, sizeof(bin)) == 1 && bin[0] == 'M');
	CHECK(dw_base64_decode("TQ=", 3, bin, sizeof(bin)) == -1);   /* lunghezza */
	CHECK(dw_base64_decode("T=Q=", 4, bin, sizeof(bin)) == -1);  /* '=' in mezzo */
	CHECK(dw_base64_decode("TQ!!", 4, bin, sizeof(bin)) == -1);  /* carattere */
	CHECK(dw_base64_encode(id, 8, out, 12) == -1);                /* manca spazio per NUL */
}

TEST(test_hmac_sha256)
{
	/* RFC 4231, test case 2 */
	static const uint8_t exp[32] = {
		0x5b, 0xdc, 0xc1, 0x46, 0xbf, 0x60, 0x75, 0x4e, 0x6a, 0x04, 0x24, 0x26, 0x08, 0x95, 0x75, 0xc7,
		0x5a, 0x00, 0x3f, 0x08, 0x9d, 0x27, 0x39, 0x83, 0x9d, 0xec, 0x58, 0xb9, 0x64, 0xec, 0x38, 0x43};
	uint8_t out[32];
	CHECK(dw_hmac_sha256((const uint8_t *)"Jefe", 4, (const uint8_t *)"what do ya want for nothing?", 28,
	                     out) == DW_OK);
	CHECK(memcmp(out, exp, 32) == 0);
}

TEST(test_aes_cfb)
{
	/* NIST SP 800-38A F.3.13 CFB128-AES128.Encrypt, blocchi 1-2 */
	static const uint8_t key[16] = {0x2b, 0x7e, 0x15, 0x16, 0x28, 0xae, 0xd2, 0xa6,
	                                0xab, 0xf7, 0x15, 0x88, 0x09, 0xcf, 0x4f, 0x3c};
	static const uint8_t iv[16] = {0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07,
	                               0x08, 0x09, 0x0a, 0x0b, 0x0c, 0x0d, 0x0e, 0x0f};
	static const uint8_t pt[32] = {
		0x6b, 0xc1, 0xbe, 0xe2, 0x2e, 0x40, 0x9f, 0x96, 0xe9, 0x3d, 0x7e, 0x11, 0x73, 0x93, 0x17, 0x2a,
		0xae, 0x2d, 0x8a, 0x57, 0x1e, 0x03, 0xac, 0x9c, 0x9e, 0xb7, 0x6f, 0xac, 0x45, 0xaf, 0x8e, 0x51};
	static const uint8_t ct[32] = {
		0x3b, 0x3f, 0xd9, 0x2e, 0xb7, 0x2d, 0xad, 0x20, 0x33, 0x34, 0x49, 0xf8, 0xe8, 0x3c, 0xfb, 0x4a,
		0xc8, 0xa6, 0x45, 0x37, 0xa0, 0xb3, 0xa9, 0x3f, 0xcd, 0xe3, 0xcd, 0xad, 0x9f, 0x1c, 0xe5, 0x8b};
	uint8_t buf[32];
	CHECK(dw_aes128_cfb_encrypt(key, iv, pt, buf, 32) == DW_OK);
	CHECK(memcmp(buf, ct, 32) == 0);
	CHECK(dw_aes128_cfb_decrypt(key, iv, buf, buf, 32) == DW_OK); /* in place */
	CHECK(memcmp(buf, pt, 32) == 0);
	/* lunghezza non multipla di 16 */
	CHECK(dw_aes128_cfb_encrypt(key, iv, pt, buf, 21) == DW_OK);
	CHECK(memcmp(buf, ct, 21) == 0);
}

TEST(test_random)
{
	uint8_t a[100], b[100];
	memset(a, 0, sizeof(a));
	memset(b, 0, sizeof(b));
	CHECK(dw_random_bytes(a, sizeof(a)) == DW_OK);
	CHECK(dw_random_bytes(b, sizeof(b)) == DW_OK);
	CHECK(memcmp(a, b, sizeof(a)) != 0);
}

/* Vettore di regressione PS5 per il cifrario di sessione (ingressi del vettore
 * chiaki-ng PS4_10). Valori validati in tre modi indipendenti: confronto
 * differenziale col codice chiaki-ng su 4000 casi casuali, e ricalcolo in
 * PowerShell con le formule di pyremoteplay (dicembre 2026). */
TEST(test_rpcrypt_session_ps5)
{
	static const uint8_t nonce[16] = {0xAE, 0x92, 0xE7, 0x64, 0x88, 0x26, 0x51, 0xEF,
	                                  0x89, 0x01, 0x8C, 0xFA, 0x69, 0x6C, 0x69, 0x38};
	static const uint8_t morning[16] = {0x74, 0xA5, 0x9C, 0x96, 0x93, 0xC2, 0x08, 0x3B,
	                                    0xA6, 0xA8, 0x4B, 0xA0, 0x50, 0xFA, 0x8E, 0x5A};
	static const uint8_t amb_exp[16] = {0x1c, 0xf1, 0x4b, 0xf3, 0x0a, 0x3f, 0x0c, 0xb3,
	                                    0x78, 0x82, 0xb4, 0x17, 0xa3, 0x55, 0x7c, 0x5f};
	static const uint8_t bright_exp[16] = {0x57, 0x1c, 0xae, 0x64, 0xdb, 0x16, 0x59, 0xb0,
	                                       0x47, 0xe0, 0xdc, 0x7d, 0x97, 0x39, 0xde, 0x5a};
	static const uint8_t iv_exp[16] = {0x7e, 0x7b, 0xd5, 0x1d, 0x22, 0x12, 0xe0, 0xbd,
	                                   0xb4, 0xcc, 0x82, 0x5c, 0xe3, 0xd2, 0x59, 0x4d};
	dw_rpcrypt c;
	uint8_t iv[16];
	CHECK(dw_rpcrypt_init_session(&c, DW_TARGET_PS5_1, nonce, morning) == DW_OK);
	CHECK(memcmp(c.ambassador, amb_exp, 16) == 0);
	CHECK(memcmp(c.bright, bright_exp, 16) == 0);
	CHECK(dw_rpcrypt_iv(&c, 0x0102030405060708ull, iv) == DW_OK);
	CHECK(memcmp(iv, iv_exp, 16) == 0);
	/* PS4 non supportata (D6) */
	CHECK(dw_rpcrypt_init_session(&c, DW_TARGET_PS4_10, nonce, morning) == DW_ERR_UNSUPPORTED);
}

TEST(test_rpcrypt_regist_iv)
{
	static const uint8_t amb[16] = {0x3e, 0x7e, 0x7a, 0x82, 0x59, 0x73, 0xad, 0xab,
	                                0x2f, 0x69, 0x43, 0x46, 0xbd, 0x44, 0xda, 0xb5};
	static const uint8_t iv_ps5[16] = {0x90, 0x44, 0x40, 0x82, 0x73, 0xf8, 0x04, 0x4d,
	                                   0xca, 0x76, 0x7b, 0x5a, 0x16, 0x39, 0x4d, 0x64};
	dw_rpcrypt c;
	uint8_t iv[16];
	CHECK(dw_rpcrypt_init_regist(&c, DW_TARGET_PS4_10, amb, 0, 0) == DW_ERR_UNSUPPORTED);
	CHECK(dw_rpcrypt_init_regist(&c, DW_TARGET_PS5_1, amb, 0, 0) == DW_OK);
	CHECK(dw_rpcrypt_iv(&c, 0, iv) == DW_OK);
	CHECK(memcmp(iv, iv_ps5, 16) == 0);
	CHECK(dw_rpcrypt_init_regist(&c, DW_TARGET_PS5_1, amb, 0x20, 0) == DW_ERR_INVALID);
}

TEST(test_rpcrypt_regist_bright)
{
	static const uint8_t amb[16] = {0xdc, 0xa1, 0xc8, 0x4d, 0xfe, 0x50, 0xd6, 0x57,
	                                0x22, 0xda, 0x09, 0x65, 0x42, 0x31, 0xe7, 0xc2};
	static const uint8_t ps5[16] = {0xe2, 0x9d, 0x64, 0x4c, 0x14, 0x1b, 0x9d, 0x61,
	                                0x74, 0x31, 0xa5, 0x6d, 0x34, 0xcf, 0xc1, 0x7f};
	dw_rpcrypt c;
	CHECK(dw_rpcrypt_init_regist(&c, DW_TARGET_PS5_1, amb, 0x1e, 78703893) == DW_OK);
	CHECK(memcmp(c.bright, ps5, 16) == 0);

	/* Colonna usata davvero sul filo (key_0_off = 'A' & 0x1F = 1), vettore di
	 * regressione validato come sopra (differenziale + ricalcolo indipendente). */
	static const uint8_t amb2[16] = {0x10, 0x21, 0x32, 0x43, 0x54, 0x65, 0x76, 0x87,
	                                 0x98, 0xa9, 0xba, 0xcb, 0xdc, 0xed, 0xfe, 0x0f};
	static const uint8_t wire[16] = {0xd8, 0x60, 0xe1, 0x46, 0xbd, 0xb0, 0xbd, 0x94,
	                                 0xb4, 0x60, 0x07, 0x0b, 0xb1, 0xf3, 0x86, 0x6d};
	CHECK(dw_rpcrypt_init_regist(&c, DW_TARGET_PS5_1, amb2, 1, 12345678) == DW_OK);
	CHECK(memcmp(c.bright, wire, 16) == 0);
}

TEST(test_rpcrypt_roundtrip)
{
	static const uint8_t amb[16] = {1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16};
	dw_rpcrypt c;
	CHECK(dw_rpcrypt_init_regist(&c, DW_TARGET_PS5_1, amb, 1, 12345678) == DW_OK);
	uint8_t msg[37], enc[37], dec[37];
	for (int i = 0; i < 37; i++)
		msg[i] = (uint8_t)(i * 7);
	CHECK(dw_rpcrypt_encrypt(&c, 5, msg, enc, sizeof(msg)) == DW_OK);
	CHECK(memcmp(enc, msg, sizeof(msg)) != 0);
	CHECK(dw_rpcrypt_decrypt(&c, 5, enc, dec, sizeof(msg)) == DW_OK);
	CHECK(memcmp(dec, msg, sizeof(msg)) == 0);
	CHECK(dw_rpcrypt_decrypt(&c, 6, enc, dec, sizeof(msg)) == DW_OK); /* contatore sbagliato */
	CHECK(memcmp(dec, msg, sizeof(msg)) != 0);
}

static size_t hx(const char *t, uint8_t *out, size_t cap)
{
	int n = dw_hex_decode(t, strlen(t), out, cap);
	return n < 0 ? 0 : (size_t)n;
}

TEST(test_hkdf_sha256)
{
	/* RFC 5869, caso 1 */
	uint8_t ikm[22], sale[13], info[10], atteso[42], okm[42];
	memset(ikm, 0x0b, sizeof(ikm));
	CHECK(hx("000102030405060708090a0b0c", sale, sizeof(sale)) == 13);
	CHECK(hx("f0f1f2f3f4f5f6f7f8f9", info, sizeof(info)) == 10);
	CHECK(hx("3cb25f25faacd57a90434f64d0362f2a2d2d0a90cf1a5a4c5db02d56ecc4c5bf34007208d5b887185865", atteso, sizeof(atteso)) == 42);
	CHECK(dw_hkdf_sha256(sale, 13, ikm, 22, info, 10, okm, 42) == DW_OK && memcmp(okm, atteso, 42) == 0);
	CHECK(dw_hkdf_sha256(sale, 13, ikm, 0, info, 10, okm, 42) == DW_ERR_INVALID);
	CHECK(dw_hkdf_sha256(sale, 13, ikm, 22, info, 10, okm, 0) == DW_ERR_INVALID);
}

TEST(test_aes256_gcm)
{
	/* McGrew e Viega, "The Galois/Counter Mode of Operation", caso 16 (AES-256, aad, testo non multiplo di 16) */
	uint8_t k[32], iv[12], aad[20], pt[60], ct[60], tag[16], b[60], t[16];
	CHECK(hx("feffe9928665731c6d6a8f9467308308feffe9928665731c6d6a8f9467308308", k, sizeof(k)) == 32);
	CHECK(hx("cafebabefacedbaddecaf888", iv, sizeof(iv)) == 12);
	CHECK(hx("feedfacedeadbeeffeedfacedeadbeefabaddad2", aad, sizeof(aad)) == 20);
	CHECK(hx("d9313225f88406e5a55909c5aff5269a86a7a9531534f7da2e4c303d8a318a721c3c0c95956809532fcf0e2449a6b525b16aedf5aa0de657ba637b39",
	         pt, sizeof(pt)) == 60);
	CHECK(hx("522dc1f099567d07f47f37a32a84427d643a8cdcbfe5c0c97598a2bd2555d1aa8cb08e48590dbb3da7b08b1056828838c5f61e6393ba7a0abcc9f662",
	         ct, sizeof(ct)) == 60);
	CHECK(hx("76fc6ece0f4e1768cddf8853bb2d551b", tag, sizeof(tag)) == 16);
	CHECK(dw_aes256_gcm_seal(k, iv, aad, 20, pt, b, 60, t) == DW_OK);
	CHECK(memcmp(b, ct, 60) == 0 && memcmp(t, tag, 16) == 0);
	CHECK(dw_aes256_gcm_open(k, iv, aad, 20, b, b, 60, t) == DW_OK && memcmp(b, pt, 60) == 0); /* sul posto */
	/* controllo, testo o aad diversi: niente esce, neanche un byte */
	static const uint8_t zeri[60];
	t[15] ^= 1;
	memset(b, 0xAA, sizeof(b));
	CHECK(dw_aes256_gcm_open(k, iv, aad, 20, ct, b, 60, t) == DW_ERR_CRYPTO && memcmp(b, zeri, 60) == 0);
	aad[0] ^= 1;
	memset(b, 0xAA, sizeof(b));
	CHECK(dw_aes256_gcm_open(k, iv, aad, 20, ct, b, 60, tag) == DW_ERR_CRYPTO && memcmp(b, zeri, 60) == 0);
	aad[0] ^= 1;
	CHECK(dw_aes256_gcm_seal(k, iv, aad, 20, NULL, NULL, 0, t) == DW_OK); /* testo vuoto: solo il controllo */
	CHECK(dw_aes256_gcm_open(k, iv, aad, 20, NULL, NULL, 0, t) == DW_OK);
	CHECK(dw_aes256_gcm_seal(NULL, iv, aad, 20, pt, b, 60, t) == DW_ERR_INVALID);
}
