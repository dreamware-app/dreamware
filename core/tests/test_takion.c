/* SPDX-License-Identifier: AGPL-3.0-or-later */
#include "dw/gkcrypt.h"
#include "dw/proto.h"
#include "dw/rpcrypt.h"
#include "dw/stream.h"
#include "dw/takion.h"
#include "dwtest.h"
#include "vectors_chiaki.h"

#include <math.h>
#include <stdio.h>

static int hex(const char *s, uint8_t *out, size_t cap)
{
	return dw_hex_decode(s, strlen(s), out, cap);
}

/* Vettori dei test di chiaki-ng (test/gkcrypt.c) */
TEST(test_gkcrypt_vectors)
{
	/* ECDH: chiave pubblica, firma e segreto */
	dw_ecdh e;
	CHECK(dw_ecdh_init_private(&e, ecdh_local_private_key) == DW_OK);
	uint8_t pub[65], sig[32], secret[32];
	CHECK(dw_ecdh_pub(&e, pub) == DW_OK && memcmp(pub, ecdh_local_public_key, 65) == 0);
	CHECK(dw_ecdh_sign(ecdh_handshake_key, pub, 65, sig) == DW_OK && memcmp(sig, ecdh_local_public_key_sig, 32) == 0);
	CHECK(dw_ecdh_derive(&e, ecdh_remote_public_key, 65, ecdh_handshake_key, ecdh_remote_public_key_sig, 32,
	                     secret) == DW_OK);
	CHECK(memcmp(secret, ecdh_secret, 32) == 0);
	uint8_t bad_sig[32];
	memcpy(bad_sig, ecdh_remote_public_key_sig, 32);
	bad_sig[31] ^= 1;
	CHECK(dw_ecdh_derive(&e, ecdh_remote_public_key, 65, ecdh_handshake_key, bad_sig, 32, secret) == DW_ERR_CRYPTO);
	dw_ecdh_free(&e);

	/* derivazione di key/iv e keystream (anche oltre 2^32) */
	dw_gkcrypt g;
	uint8_t ks[32];
	CHECK(dw_gk_init(&g, 42, key_stream_handshake_key, key_stream_ecdh_secret) == DW_OK);
	CHECK(memcmp(g.key_base, key_stream_gkcrypt_key, 16) == 0 && memcmp(g.iv, key_stream_gkcrypt_iv, 16) == 0);
	CHECK(dw_gk_keystream(&g, 0x30, ks, sizeof(ks)) == DW_OK && memcmp(ks, key_stream_key_stream, 32) == 0);
	CHECK(dw_gk_keystream(&g, (1ull << 32) + 0x420, ks, sizeof(ks)) == DW_OK &&
	      memcmp(ks, key_stream_key_stream_high, 32) == 0);
	dw_gk_free(&g);

	/* cifratura a posizioni non allineate */
	uint8_t buf[sizeof(endecrypt_clear_data)];
	CHECK(dw_gk_init(&g, 42, endecrypt_handshake_key, endecrypt_ecdh_secret) == DW_OK);
	CHECK(memcmp(g.key_base, endecrypt_gkcrypt_key, 16) == 0 && memcmp(g.iv, endecrypt_gkcrypt_iv, 16) == 0);
	memcpy(buf, endecrypt_clear_data, sizeof(buf));
	CHECK(dw_gk_crypt(&g, 0x11, buf, sizeof(buf)) == DW_OK && memcmp(buf, endecrypt_enc_data, sizeof(buf)) == 0);
	memcpy(buf, endecrypt_clear_data, sizeof(buf));
	CHECK(dw_gk_crypt(&g, (1ull << 32) + 0x420, buf, sizeof(buf)) == DW_OK &&
	      memcmp(buf, endecrypt_enc_data_high, sizeof(buf)) == 0);
	dw_gk_free(&g);

	/* GMAC con chiave corrente nota e base a zero (come nei test di chiaki-ng) */
	static const uint8_t zero[16] = {0};
	uint8_t mac[4];
	CHECK(dw_gk_init_raw(&g, zero, gmac_gkcrypt_iv, zero, gmac_gkcrypt_key) == DW_OK);
	CHECK(dw_gk_gmac(&g, 0x69a0, gmac_buf, sizeof(gmac_buf), mac) == DW_OK && memcmp(mac, gmac_gmac_expected, 4) == 0);
	dw_gk_free(&g);
	CHECK(dw_gk_init_raw(&g, zero, gmac_gkcrypt_iv, zero, gmac_gkcrypt_key) == DW_OK);
	CHECK(dw_gk_gmac(&g, (1ull << 32) + 0x420, gmac_buf, sizeof(gmac_buf), mac) == DW_OK &&
	      memcmp(mac, gmac_gmac_expected_high, 4) == 0);
	dw_gk_free(&g);
	CHECK(dw_gk_init_raw(&g, zero, gmac_split_gkcrypt_iv, zero, gmac_split_gkcrypt_key) == DW_OK);
	CHECK(dw_gk_gmac(&g, 0xadf0, gmac_split_buf, sizeof(gmac_split_buf), mac) == DW_OK &&
	      memcmp(mac, gmac_split_gmac_expected, 4) == 0);
	dw_gk_free(&g);
	CHECK(dw_gk_init_raw(&g, zero, gmac_split_gkcrypt_iv, zero, gmac_split_gkcrypt_key) == DW_OK);
	CHECK(dw_gk_gmac(&g, (1ull << 32) + 0x420, gmac_split_buf, sizeof(gmac_split_buf), mac) == DW_OK &&
	      memcmp(mac, gmac_split_gmac_expected_high, 4) == 0);
	dw_gk_free(&g);

	/* rotazione della chiave GMAC */
	uint8_t key[16];
	dw_gk_gen_gmac_key(1, gen_gmac_key_key_initial, gen_gmac_key_iv, key);
	CHECK(memcmp(key, gen_gmac_key_key_result, 16) == 0);
	CHECK(dw_gk_init(&g, 3, gmac_multiple_of_key_refresh_handshake_key, gmac_multiple_of_key_refresh_ecdh_secret) ==
	      DW_OK);
	CHECK(dw_gk_gmac(&g, 0x6b1de0, gmac_multiple_of_key_refresh_data, sizeof(gmac_multiple_of_key_refresh_data),
	                 mac) == DW_OK &&
	      memcmp(mac, gmac_multiple_of_key_refresh_gmac_expected, 4) == 0);
	/* un pacchetto in ritardo con una chiave precedente usa un contesto temporaneo */
	CHECK(dw_gk_gmac(&g, 0x10, gmac_multiple_of_key_refresh_data, 4, mac) == DW_OK && g.gmac_index == 155);
	dw_gk_free(&g);
}

/* Sessione inventata, calcolata con Node (crypto) e non con il nostro codice: dal punto della console alla firma, al segreto
 * e alle chiavi dei due versi dello stream. Le due chiavi private sono SHA-256 di "dreamware test: console" e "dreamware
 * test: client", la handshake key i primi 16 byte di SHA-256 di "dreamware test: handshake". Le stesse formule in Node
 * ridavano anche i valori di una PS5 vera (firmware 8.00), che stavano qui prima. */
TEST(test_gkcrypt_session)
{
	uint8_t hk[16], pub[65], sig[32], expect[32], priv[32], secret[32], v[32];
	CHECK(hex("8a7c42e247cadeaa792156d3ca9e6614", hk, sizeof(hk)) == 16);
	CHECK(hex("04e2b4f416d66ca18d1295ffee6fbb5ddb6c7bf9ebdb340ffc65e742e354d1ccff4feb12872686ae23f1f35d07afe0112db0"
	          "4a284201f2f366ba06daa0ed923dae",
	          pub, sizeof(pub)) == 65);
	CHECK(hex("fd9f24332a42444c408e1fd4bcf4e25b5ecbf358dad3f9ba74f5dc0024a0950e", sig, sizeof(sig)) == 32);
	CHECK(dw_ecdh_sign(hk, pub, 65, expect) == DW_OK && memcmp(expect, sig, 32) == 0);
	dw_ecdh e;
	CHECK(hex("03d7c946d8647efc86f13591af2d939360a8dac755950109db5ea64c741a04fb", priv, sizeof(priv)) == 32);
	CHECK(dw_ecdh_init_private(&e, priv) == DW_OK);
	CHECK(dw_ecdh_derive(&e, pub, 65, hk, sig, 32, secret) == DW_OK);
	CHECK(hex("c3cde90992ec67e02fe1ec1b17585d983907b07bca1b06a7960d34c24fd32a69", v, sizeof(v)) == 32 &&
	      memcmp(secret, v, 32) == 0);
	dw_ecdh_free(&e);
	dw_gkcrypt l, r;
	CHECK(dw_gk_init(&l, DW_GK_INDEX_LOCAL, hk, secret) == DW_OK);
	CHECK(dw_gk_init(&r, DW_GK_INDEX_REMOTE, hk, secret) == DW_OK);
	CHECK(hex("4d0b5904acf719bcc919ba5475b3b973", v, 16) == 16 && memcmp(l.key_base, v, 16) == 0);
	CHECK(hex("e8607f3cb74eeefb05b84d65508f69d8", v, 16) == 16 && memcmp(l.iv, v, 16) == 0);
	CHECK(hex("ee5a1032887b951a7ee88ae59a9389b1", v, 16) == 16 && memcmp(r.key_base, v, 16) == 0);
	CHECK(hex("96b27762c2866fb4ea8a30fa3cac48e8", v, 16) == 16 && memcmp(r.iv, v, 16) == 0);
	dw_gk_free(&l);
	dw_gk_free(&r);
}

TEST(test_takion_formats)
{
	uint8_t p[64];
	uint8_t exp[64];
	CHECK(dw_takion_build_init(p, 0x1a2b3c4d, DW_TAKION_A_RWND) == 33);
	CHECK(hex("00" "00000000" "00000000" "00000000" "01" "00" "0014" "1a2b3c4d" "00019000" "0064" "0064" "1a2b3c4d", exp,
	          sizeof(exp)) == 33);
	CHECK(memcmp(p, exp, 33) == 0);

	/* INIT_ACK sintetico: intestazione + corpo da 48 B */
	uint8_t ia[65];
	memset(ia, 0, sizeof(ia));
	ia[0] = 0;
	dw_wr32(ia + 1, 0x1a2b3c4d);
	ia[13] = DW_TAKION_CHUNK_INIT_ACK;
	dw_wr16(ia + 15, 52);
	dw_wr32(ia + 17, 0x10b4b308);
	dw_wr32(ia + 21, 0x19000);
	dw_wr16(ia + 25, 100);
	dw_wr16(ia + 27, 100);
	dw_wr32(ia + 29, 0x10b4b308);
	for (int i = 0; i < 32; i++)
		ia[33 + i] = (uint8_t)(0xc0 + i);
	dw_takion_ctrl c;
	uint32_t tag = 0, arwnd = 0, tsn = 0;
	uint8_t cookie[32];
	CHECK(dw_takion_parse_ctrl(ia, sizeof(ia), &c) == DW_OK && c.tag == 0x1a2b3c4d);
	CHECK(dw_takion_parse_init_ack(&c, &tag, &arwnd, &tsn, cookie) == DW_OK);
	CHECK(tag == 0x10b4b308 && arwnd == 0x19000 && tsn == 0x10b4b308 && cookie[31] == 0xdf);
	CHECK(dw_takion_parse_ctrl(ia, sizeof(ia) - 1, &c) == DW_ERR_PARSE); /* lunghezza incoerente */

	CHECK(dw_takion_build_cookie(p, 0x10b4b308, cookie) == 49);
	CHECK(p[0] == 0 && dw_rd32(p + 1) == 0x10b4b308 && p[13] == 0x0a && dw_rd16(p + 15) == 0x24 && p[48] == 0xdf);

	/* DATA_ACK sul BANG (TSN = tag della console) */
	CHECK(dw_takion_build_data_ack(p, 0x10b4b308, 0x10b4b308, DW_TAKION_A_RWND) == 29);
	CHECK(hex("0010b4b308" "0000000000000000" "03000010" "10b4b308" "00019000" "0000" "0000", exp, sizeof(exp)) == 29);
	CHECK(memcmp(p, exp, 29) == 0);
	CHECK(dw_takion_parse_ctrl(p, 29, &c) == DW_OK && dw_takion_parse_data_ack(&c, &tsn) == DW_OK && tsn == 0x10b4b308);

	/* DATA e DATA_CONT */
	static const uint8_t hb[] = {0x08, 0x03};
	CHECK(dw_takion_build_data(p, sizeof(p), 0x10b4b308, 1, 0x4824, 1, 0, hb, 2) == 28);
	dw_takion_data d;
	CHECK(dw_takion_parse_ctrl(p, 28, &c) == DW_OK && dw_takion_parse_data(&c, &d) == DW_OK);
	CHECK(d.tsn == 0x4824 && d.channel == 1 && d.type_byte == 0 && d.len == 2 && d.data[1] == 0x03);
	CHECK(dw_takion_build_data(p, sizeof(p), 0x10b4b308, 1, 0x4825, 1, -1, hb, 2) == 27 && dw_rd16(p + 15) == 14);

	/* key_pos a 64 bit */
	CHECK(dw_takion_kp_extend(0, 0x100) == 0x100);
	CHECK(dw_takion_kp_extend(0xfffff000ull, 0x00000100) == 0x100000100ull);
	CHECK(dw_takion_kp_extend(0x100000100ull, 0xfffff000) == 0xfffff000ull);
	CHECK(dw_takion_kp_advance(29) == 42 && dw_takion_kp_advance(2) == 4 && dw_takion_kp_advance(15) == 30 &&
	      dw_takion_kp_advance(44) == 56);

	/* frammentazione con mtu 1454 (datagrammi <= 1404 B) */
	size_t sz[8];
	CHECK(dw_takion_fragment_plan(1347, 1454, sz, 8) == 1 && sz[0] == 1347);
	CHECK(dw_takion_fragment_plan(1400, 1454, sz, 8) == 2 && sz[0] == 1378 && sz[1] == 22);
	CHECK(dw_takion_fragment_plan(1405, 1454, sz, 8) == 2 && sz[1] == 27);
	/* caso limite in cui chiaki-ng non manda il pezzo finale con flag 1 */
	CHECK(dw_takion_fragment_plan(1378 + 1379, 1454, sz, 8) == 2 && sz[1] == 1379);
	CHECK(dw_takion_fragment_plan(1378 + 1380, 1454, sz, 8) == 3 && sz[1] == 1379 && sz[2] == 1);
}

/* CONGESTION formattata e firmata (vettore di chiaki-ng test/takion.c) */
TEST(test_takion_congestion)
{
	dw_gkcrypt g;
	CHECK(dw_gk_init(&g, 2, takion_format_congestion_handshake_key, takion_format_congestion_ecdh_secret) == DW_OK);
	uint8_t p[15];
	CHECK(dw_takion_build_congestion(p, 0x42, 26, 10) == 15);
	uint8_t unsigned_exp[15];
	memcpy(unsigned_exp, takion_format_congestion_buf_expected, 15);
	memset(unsigned_exp + 11, 0, 4); /* key_pos lo scrive la firma */
	CHECK(memcmp(p, unsigned_exp, 15) == 0);
	CHECK(dw_takion_sign(&g, p, 15, 0x1e5) == DW_OK);
	CHECK(memcmp(p, takion_format_congestion_buf_expected_mac, 15) == 0);
	CHECK(dw_takion_verify(&g, p, 15, 0x1e5) == DW_OK);
	p[3] ^= 1;
	CHECK(dw_takion_verify(&g, p, 15, 0x1e5) == DW_ERR_CRYPTO);
	dw_gk_free(&g);
}

/* Esempi sintetici dello studio (contesto locale dal vettore ECDH di chiaki-ng):
 * regressione di firma dei DATA e del FEEDBACK_STATE. */
TEST(test_takion_examples)
{
	dw_gkcrypt l;
	CHECK(dw_gk_init(&l, DW_GK_INDEX_LOCAL, ecdh_handshake_key, ecdh_secret) == DW_OK);
	static const uint8_t hb[] = {0x08, 0x03};
	uint8_t p[64], exp[64];
	CHECK(dw_takion_build_data(p, sizeof(p), 0x10b4b308, 1, 0x4824, 1, 0, hb, 2) == 28);
	CHECK(dw_takion_sign(&l, p, 28, 0) == DW_OK);
	CHECK(hex("0010b4b308" "1778951c" "00000000" "0001000f" "00004824" "00010000" "00" "0803", exp, sizeof(exp)) == 28);
	CHECK(memcmp(p, exp, 28) == 0);
	CHECK(dw_takion_build_data(p, sizeof(p), 0x10b4b308, 1, 0x4825, 1, 0, hb, 2) == 28);
	CHECK(dw_takion_sign(&l, p, 28, 4) == DW_OK);
	CHECK(hex("0010b4b308" "3efdc3fd" "00000004" "0001000f" "00004825" "00010000" "00" "0803", exp, sizeof(exp)) == 28);
	CHECK(memcmp(p, exp, 28) == 0);

	static const uint8_t zero28[28] = {0};
	uint8_t fb[40];
	CHECK(dw_stream_build_feedback_state(&l, 0x40, 5, zero28, fb) == 40);
	CHECK(hex("06000500" "00000040" "07792421" "88ffcdcc181c86cfdfad171e446586d148f275b4447b246873bf1222", exp,
	          sizeof(exp)) == 40);
	CHECK(memcmp(fb, exp, 40) == 0);
	dw_gk_free(&l);
}

TEST(test_proto)
{
	uint8_t buf[64];
	dw_pb_writer w;
	dw_pbw_init(&w, buf, sizeof(buf));
	dw_pbw_varint(&w, 1, 0);
	dw_pbw_varint(&w, 2, 300);
	dw_pbw_string(&w, 3, "ab");
	CHECK(!w.overflow && w.len == 2 + 3 + 4);
	CHECK(memcmp(buf, "\x08\x00\x10\xac\x02\x1a\x02" "ab", 9) == 0);
	dw_pb_reader r;
	dw_pb_field f;
	dw_pbr_init(&r, buf, w.len);
	CHECK(dw_pbr_next(&r, &f) == 1 && f.field == 1 && f.wire == DW_PB_VARINT && f.varint == 0);
	CHECK(dw_pbr_next(&r, &f) == 1 && f.field == 2 && f.varint == 300);
	CHECK(dw_pbr_next(&r, &f) == 1 && f.field == 3 && f.wire == DW_PB_LEN && f.len == 2 && f.data[1] == 'b');
	CHECK(dw_pbr_next(&r, &f) == 0);
	/* campo a lunghezza che sfora: malformato */
	static const uint8_t bad[] = {0x1a, 0x05, 'a'};
	dw_pbr_init(&r, bad, sizeof(bad));
	CHECK(dw_pbr_next(&r, &f) == -1);
	/* overflow in scrittura */
	dw_pbw_init(&w, buf, 4);
	dw_pbw_string(&w, 1, "abcdef");
	CHECK(w.overflow);
	/* campi fissi saltati */
	static const uint8_t fixed[] = {0x0d, 1, 2, 3, 4, 0x11, 1, 2, 3, 4, 5, 6, 7, 8, 0x18, 0x07};
	dw_pbr_init(&r, fixed, sizeof(fixed));
	CHECK(dw_pbr_next(&r, &f) == 1 && f.wire == DW_PB_FIXED32 && f.len == 4 && f.varint == 0x04030201u &&
	      f.data == fixed + 1);
	CHECK(dw_pbr_next(&r, &f) == 1 && f.wire == DW_PB_FIXED64 && f.len == 8 && f.varint == 0x0807060504030201ull);
	CHECK(dw_pbr_next(&r, &f) == 1 && f.field == 3 && f.varint == 7);
	/* campo fisso troncato: malformato */
	static const uint8_t short64[] = {0x11, 1, 2, 3};
	dw_pbr_init(&r, short64, sizeof(short64));
	CHECK(dw_pbr_next(&r, &f) == -1);
}

/* CONNECTIONQUALITY (tipo 16, campo 17) costruito a mano con i tipi di takion.proto */
static size_t build_conn_quality(uint8_t *out, size_t cap, bool wrong_wire)
{
	uint8_t in[80];
	size_t n = 0;
	in[n++] = 0x08; /* 1 target_bitrate = 7500 */
	in[n++] = 0xcc;
	in[n++] = 0x3a;
	in[n++] = 0x10; /* 2 upstream_bitrate = 300 */
	in[n++] = 0xac;
	in[n++] = 0x02;
	in[n++] = 0x1d; /* 3 upstream_loss = 0.25f (0x3e800000), little-endian */
	in[n++] = 0x00;
	in[n++] = 0x00;
	in[n++] = 0x80;
	in[n++] = 0x3e;
	in[n++] = 0x20; /* 4 disable_upstream_audio = 1 */
	in[n++] = 0x01;
	double rtt = 0.0035;
	uint64_t rb;
	memcpy(&rb, &rtt, sizeof(rb));
	in[n++] = 0x29; /* 5 rtt (double) */
	for (int i = 0; i < 8; i++)
		in[n++] = (uint8_t)(rb >> (8 * i));
	in[n++] = 0x30; /* 6 loss = 12 */
	in[n++] = 0x0c;
	double f7 = 0.5;
	memcpy(&rb, &f7, sizeof(rb));
	in[n++] = 0x39; /* 7 perdita % (double, fuori da takion.proto) */
	for (int i = 0; i < 8; i++)
		in[n++] = (uint8_t)(rb >> (8 * i));
	in[n++] = 0x40; /* 8 unità (varint, fuori da takion.proto) = 324, come in un messaggio vero */
	in[n++] = 0xc4;
	in[n++] = 0x02;
	in[n++] = 0x48; /* 9 sconosciuto = 5 */
	in[n++] = 0x05;
	if (wrong_wire) { /* 1 come campo a lunghezza: non è il tipo atteso */
		in[n++] = 0x0a;
		in[n++] = 0x01;
		in[n++] = 0x00;
	}
	dw_pb_writer w;
	dw_pbw_init(&w, out, cap);
	dw_pbw_varint(&w, 1, 16);
	dw_pbw_bytes(&w, 17, in, n);
	return w.overflow ? 0 : w.len;
}

TEST(test_conn_quality)
{
	uint8_t m[96];
	size_t n = build_conn_quality(m, sizeof(m), false);
	CHECK(n > 0 && m[2] == 0x8a && m[3] == 0x01); /* chiave del campo 17, a lunghezza */
	dw_conn_quality q;
	CHECK(dw_stream_parse_conn_quality(m, n, &q) == DW_OK);
	CHECK(q.present == 0x1fe && q.other == (1u << 9));
	CHECK(q.target_bitrate == 7500 && q.upstream_bitrate == 300 && q.loss == 12);
	CHECK(q.loss_pct == 0.5 && q.units == 324);
	CHECK(q.upstream_loss == 0.25f && q.disable_upstream_audio);
	CHECK(q.rtt == 0.0035 && dw_micro(q.rtt) == 3500 && dw_micro((double)q.upstream_loss) == 250000);
	/* campo 1 ripetuto con un tipo diverso: segnato in other, il valore buono resta */
	n = build_conn_quality(m, sizeof(m), true);
	CHECK(dw_stream_parse_conn_quality(m, n, &q) == DW_OK && q.target_bitrate == 7500 &&
	      (q.other & (1u << 1)) && (q.present & (1u << 1)));
	/* un altro tipo di messaggio, troncato, vuoto */
	static const uint8_t hb[] = {0x08, 0x03};
	CHECK(dw_stream_parse_conn_quality(hb, sizeof(hb), &q) == DW_ERR_PARSE);
	n = build_conn_quality(m, sizeof(m), false);
	CHECK(dw_stream_parse_conn_quality(m, n - 3, &q) == DW_ERR_PARSE);
	static const uint8_t empty[] = {0x08, 0x10};
	CHECK(dw_stream_parse_conn_quality(empty, sizeof(empty), &q) == DW_OK && q.present == 0);
	/* NaN e valori enormi: nel registro 0, niente conversione indefinita */
	CHECK(dw_micro((double)NAN) == 0 && dw_micro(1e300) == 0 && dw_micro(-0.5) == -500000);
}

TEST(test_stream_big)
{
	dw_stream_config cfg;
	dw_stream_config_default(&cfg);
	uint8_t hk[16];
	for (int i = 0; i < 16; i++)
		hk[i] = (uint8_t)i;
	char json[1400];
	int jl = dw_stream_launch_spec(json, sizeof(json), &cfg, hk);
	CHECK(jl == 907); /* lunghezza attesa dalla specifica per 960x540@60, 6000 kbps, mtu 1454 */
	CHECK(jl > 0 && strncmp(json, "{\"sessionId\":\"sessionId4321\"", 28) == 0);
	CHECK(jl > 0 && strstr(json, "\"width\":960,\"height\":540") && strstr(json, "\"videoCodec\":\"avc\""));

	/* cifratura: 908 B -> 1212 caratteri base64, e ritorno */
	static const uint8_t nonce[16] = {1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16};
	static const uint8_t morning[16] = {16, 15, 14, 13, 12, 11, 10, 9, 8, 7, 6, 5, 4, 3, 2, 1};
	dw_rpcrypt rc;
	CHECK(dw_rpcrypt_init_session(&rc, DW_TARGET_PS5_1, nonce, morning) == DW_OK);
	char ls[2000];
	int ll = dw_stream_launch_spec_encode(&rc, json, (size_t)jl, ls, sizeof(ls));
	CHECK(ll == 1212);
	static uint8_t raw[1000], ks[1000];
	int rl = dw_base64_decode(ls, (size_t)ll, raw, sizeof(raw));
	CHECK(rl == 908);
	memset(ks, 0, sizeof(ks));
	CHECK(dw_rpcrypt_encrypt(&rc, 0, ks, ks, 908) == DW_OK);
	for (int i = 0; i < 908; i++)
		raw[i] ^= ks[i];
	CHECK(memcmp(raw, json, 907) == 0 && raw[907] == 0);

	/* BIG con ID di 73 caratteri e launch spec di 1212: 1404 B come il BIG reale di
	 * pyremoteplay#22, con gli stessi offset dei campi */
	char sid[74];
	memset(sid, 'A', 73);
	sid[73] = '\0';
	uint8_t pub[65] = {0x04}, sig[32] = {0}, big[2048];
	size_t bl = dw_stream_build_big(big, sizeof(big), sid, ls, pub, sig);
	CHECK(bl == 1404);
	CHECK(memcmp(big, "\x08\x00\x12\xf7\x0a\x08\x0c\x12\x49", 9) == 0);
	CHECK(memcmp(big + 82, "\x1a\xbc\x09", 3) == 0);
	CHECK(memcmp(big + 1297, "\x22\x04\x00\x00\x00\x00", 6) == 0);
	CHECK(memcmp(big + 1303, "\x2a\x41\x04", 3) == 0);
	CHECK(memcmp(big + 1370, "\x32\x20", 2) == 0);
	CHECK(dw_stream_build_big(big, 100, sid, ls, pub, sig) == 0);
}

/* Prova "mtu N": valori accettati, MTU scelto per percorso, MTU della configurazione nel
 * JSON della launch spec, frammentazione di ogni BIG possibile con gli MTU accettati */
TEST(test_stream_mtu)
{
	dw_stream_config cfg;
	dw_stream_config_default(&cfg);
	CHECK(cfg.mtu == DW_STREAM_MTU_HOME && DW_STREAM_MTU_HOME == 1454 && DW_STREAM_MTU_REMOTE == 1400);
	/* intervallo accettato: 576..1454; 0 = nessuna prova */
	CHECK(!dw_stream_mtu_test_ok(0) && !dw_stream_mtu_test_ok(-1) && !dw_stream_mtu_test_ok(575));
	CHECK(dw_stream_mtu_test_ok(576) && dw_stream_mtu_test_ok(1400) && dw_stream_mtu_test_ok(1454));
	CHECK(!dw_stream_mtu_test_ok(1455) && !dw_stream_mtu_test_ok(1500) && !dw_stream_mtu_test_ok(65535));
	/* scelta: senza prova (0) o con un valore non accettato resta quello di serie del percorso */
	CHECK(dw_stream_mtu_pick(DW_STREAM_MTU_HOME, 0) == 1454 && dw_stream_mtu_pick(DW_STREAM_MTU_REMOTE, 0) == 1400);
	CHECK(dw_stream_mtu_pick(DW_STREAM_MTU_HOME, 1400) == 1400 && dw_stream_mtu_pick(DW_STREAM_MTU_REMOTE, 1454) == 1454);
	CHECK(dw_stream_mtu_pick(DW_STREAM_MTU_HOME, 575) == 1454 && dw_stream_mtu_pick(DW_STREAM_MTU_REMOTE, 1455) == 1400);
	CHECK(dw_stream_mtu_pick(DW_STREAM_MTU_REMOTE, -1400) == 1400 && dw_stream_mtu_pick(DW_STREAM_MTU_HOME, 576) == 576);

	uint8_t hk[16] = {0};
	char json[1400], want[96];
	static const int mtus[] = {DW_STREAM_MTU_TEST_MIN, DW_STREAM_MTU_REMOTE, DW_STREAM_MTU_HOME};
	/* il BIG più grande che stream_start può costruire (st->boot.big) */
	const size_t big_max = sizeof(((dw_stream *)0)->boot.big);
	CHECK(big_max == 2600);
	for (size_t i = 0; i < sizeof(mtus) / sizeof(mtus[0]); i++) {
		const int mtu = mtus[i];
		/* l'MTU della configurazione arriva nel campo "mtu" della launch spec */
		cfg.mtu = mtu;
		int jl = dw_stream_launch_spec(json, sizeof(json), &cfg, hk);
		snprintf(want, sizeof(want), "\"network\":{\"bwKbpsSent\":6000,\"bwLoss\":0.001000,\"mtu\":%d,", mtu);
		CHECK(jl > 0 && strstr(json, want) != NULL);
		/* ogni BIG da 1 a big_max byte si divide in al massimo 8 pezzi, tutti i datagrammi
		 * (17 B di intestazione CONTROL + 9 B del primo DATA o 8 dei DATA_CONT + dati) stanno
		 * entro mtu - 50 e dentro DW_TAKION_MAX_PKT, e i pezzi rifanno il messaggio intero */
		bool ok = true;
		for (size_t n = 1; n <= big_max && ok; n++) {
			size_t sz[8], sum = 0;
			int k = dw_takion_fragment_plan(n, mtu, sz, 8);
			ok = k >= 1 && k <= 8;
			for (int j = 0; ok && j < k; j++) {
				size_t dgram = DW_TAKION_CTRL_HDR + (j == 0 ? 9 : 8) + sz[j];
				ok = sz[j] > 0 && dgram <= (size_t)mtu - 50 && dgram <= DW_TAKION_MAX_PKT;
				sum += sz[j];
			}
			ok = ok && sum == n;
		}
		CHECK(ok);
	}
	/* il BIG reale (1404 B, test_stream_big): 2 pezzi con 1454 e 1400, 3 con 576 */
	size_t sz[8];
	CHECK(dw_takion_fragment_plan(1404, 1454, sz, 8) == 2 && sz[0] == 1378);
	CHECK(dw_takion_fragment_plan(1404, 1400, sz, 8) == 2 && sz[0] == 1324 && sz[1] == 80);
	CHECK(dw_takion_fragment_plan(1404, 576, sz, 8) == 3 && sz[0] == 500 && sz[1] == 501 && sz[2] == 403);
	/* limite vero del piano con 8 pezzi: il BIG più grande ci sta da MTU 401 in su */
	CHECK(dw_takion_fragment_plan(big_max, 400, sz, 8) < 0 && dw_takion_fragment_plan(big_max, 401, sz, 8) == 8);
}
