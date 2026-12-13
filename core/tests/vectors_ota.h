/* SPDX-License-Identifier: AGPL-3.0-or-later
 * Vettori di prova degli aggiornamenti OTA (tappa 2), generati da scripts/gen-ota-vectors.js: non
 * modificare a mano, rigenerare. Le chiavi sono nate in memoria e non sono mai state salvate: qui solo
 * le pubbliche (DER SubjectPublicKeyInfo), i manifesti e le firme, ricontrollate con crypto.verify di
 * node (OpenSSL) prima di scriverle. Nessuna è una chiave vera di Dreamware.
 *
 * Li eseguono test_ota.c sul PC e "otaprova vettori" sulla PSVITA, tutti e due con
 * ota_vettori_esegui.h: gli esiti devono essere uguali (Mbed TLS 3.6.7 sul PC, 3.6.5 sulla PSVITA).
 * 6 vettori di firma, 34 vettori di manifesto (21 manifesti firmati diversi).
 */
#ifndef DW_VECTORS_OTA_H
#define DW_VECTORS_OTA_H

#include "dw/ota_manifesto.h"

/* chiavi: principale, riserva e prova fanno da chiavi fidate nei vettori di manifesto; estranea non è
 * mai fidata; k1 è una chiave secp256k1 (256 bit anche lei, ma la curva sbagliata) */
enum { OTA_V_PRINCIPALE, OTA_V_RISERVA, OTA_V_PROVA, OTA_V_ESTRANEA, OTA_V_K1, OTA_V_CHIAVI };

static const uint8_t ota_v_der_principale[91] = {
	0x30, 0x59, 0x30, 0x13, 0x06, 0x07, 0x2a, 0x86, 0x48, 0xce, 0x3d, 0x02,
	0x01, 0x06, 0x08, 0x2a, 0x86, 0x48, 0xce, 0x3d, 0x03, 0x01, 0x07, 0x03,
	0x42, 0x00, 0x04, 0x4f, 0x95, 0x89, 0x88, 0xa9, 0x09, 0x8d, 0x7c, 0x9c,
	0x4e, 0x60, 0x2b, 0x73, 0xb6, 0x26, 0x39, 0xe8, 0x34, 0xee, 0x54, 0xb8,
	0x7c, 0x6b, 0xc9, 0x92, 0x4b, 0x1c, 0x0a, 0x9f, 0xa4, 0x36, 0x16, 0x8a,
	0x7a, 0x29, 0x56, 0x55, 0xa3, 0xc1, 0x79, 0x2f, 0x7d, 0xd9, 0x65, 0x97,
	0x9c, 0x15, 0xc6, 0x61, 0xf0, 0xe2, 0xd7, 0x65, 0x39, 0xce, 0xb8, 0x62,
	0xbb, 0x5c, 0xc1, 0xa9, 0x89, 0xea, 0x7a};
static const uint8_t ota_v_der_riserva[91] = {
	0x30, 0x59, 0x30, 0x13, 0x06, 0x07, 0x2a, 0x86, 0x48, 0xce, 0x3d, 0x02,
	0x01, 0x06, 0x08, 0x2a, 0x86, 0x48, 0xce, 0x3d, 0x03, 0x01, 0x07, 0x03,
	0x42, 0x00, 0x04, 0x22, 0x1b, 0x6f, 0xf4, 0x20, 0x65, 0xe3, 0xb5, 0xb9,
	0xb0, 0x1c, 0x9d, 0x25, 0x82, 0x61, 0x10, 0x02, 0x31, 0x15, 0x25, 0x89,
	0x89, 0x29, 0x6a, 0xed, 0x1e, 0x0a, 0xe2, 0x12, 0x12, 0x79, 0xa8, 0x51,
	0x06, 0x5d, 0x0a, 0xcf, 0x2c, 0x8f, 0x9a, 0x23, 0x72, 0xbb, 0x91, 0xf1,
	0xee, 0xcd, 0x3c, 0x33, 0xdb, 0xee, 0x4a, 0xa8, 0xbb, 0xd6, 0x1e, 0x13,
	0x6c, 0x28, 0x95, 0x3d, 0x62, 0xb3, 0x83};
static const uint8_t ota_v_der_prova[91] = {
	0x30, 0x59, 0x30, 0x13, 0x06, 0x07, 0x2a, 0x86, 0x48, 0xce, 0x3d, 0x02,
	0x01, 0x06, 0x08, 0x2a, 0x86, 0x48, 0xce, 0x3d, 0x03, 0x01, 0x07, 0x03,
	0x42, 0x00, 0x04, 0x89, 0x6e, 0xdc, 0xb7, 0xc7, 0x07, 0xb8, 0xd6, 0xfa,
	0x7e, 0x03, 0x79, 0x39, 0x56, 0xc6, 0xe2, 0xc6, 0x45, 0xf0, 0x83, 0x83,
	0x62, 0xea, 0xa4, 0xbd, 0xff, 0x14, 0x6b, 0xc2, 0x34, 0x84, 0xf8, 0xdb,
	0x4b, 0x00, 0x52, 0x47, 0x6a, 0x98, 0x50, 0x85, 0x4e, 0xda, 0x47, 0xf2,
	0x08, 0xd3, 0x4c, 0x77, 0xcc, 0xa6, 0x75, 0x14, 0x07, 0x6f, 0x59, 0x6e,
	0xe0, 0x5b, 0xc5, 0x00, 0xb0, 0xbd, 0xa6};
static const uint8_t ota_v_der_estranea[91] = {
	0x30, 0x59, 0x30, 0x13, 0x06, 0x07, 0x2a, 0x86, 0x48, 0xce, 0x3d, 0x02,
	0x01, 0x06, 0x08, 0x2a, 0x86, 0x48, 0xce, 0x3d, 0x03, 0x01, 0x07, 0x03,
	0x42, 0x00, 0x04, 0xfe, 0x61, 0x79, 0x7f, 0xe3, 0x99, 0xf6, 0xa6, 0xf8,
	0x18, 0x5b, 0xfd, 0xcd, 0xd6, 0xbd, 0x7c, 0x91, 0xd9, 0x58, 0x20, 0x37,
	0xd1, 0x86, 0x47, 0x7b, 0x6d, 0x14, 0x60, 0x03, 0x75, 0x3e, 0x8f, 0x7a,
	0xe5, 0xfd, 0x1a, 0xc0, 0x6f, 0x3e, 0xf6, 0x7e, 0x6c, 0x65, 0xf7, 0x26,
	0x0e, 0x4f, 0x73, 0xce, 0xc8, 0xe8, 0x1d, 0x70, 0xb4, 0x10, 0x8d, 0x73,
	0xfc, 0xac, 0x06, 0x8e, 0x98, 0x29, 0xb0};
static const uint8_t ota_v_der_k1[88] = {
	0x30, 0x56, 0x30, 0x10, 0x06, 0x07, 0x2a, 0x86, 0x48, 0xce, 0x3d, 0x02,
	0x01, 0x06, 0x05, 0x2b, 0x81, 0x04, 0x00, 0x0a, 0x03, 0x42, 0x00, 0x04,
	0xb2, 0x83, 0xa0, 0x8f, 0x62, 0x67, 0xe6, 0x5d, 0x15, 0xc4, 0xdb, 0xd2,
	0x84, 0x3a, 0x61, 0xa3, 0xe2, 0xc5, 0x00, 0xf6, 0x9e, 0x50, 0x95, 0xad,
	0xfb, 0x70, 0xa4, 0x99, 0x58, 0x9e, 0x84, 0x26, 0xdb, 0x72, 0xef, 0x28,
	0x4a, 0xa5, 0xea, 0x76, 0xf3, 0xce, 0xa2, 0x9d, 0x58, 0x5d, 0x03, 0x96,
	0xb1, 0x6c, 0x7f, 0x5b, 0x73, 0x17, 0x40, 0x2b, 0x74, 0xe7, 0xe6, 0x68,
	0xb4, 0x1b, 0x92, 0xad};

typedef struct {
	const char *nome;
	const uint8_t *der;
	unsigned len;
	const char *impronta; /* SHA-256 del DER, calcolata da node */
} ota_v_chiave;

static const ota_v_chiave ota_v_chiavi[OTA_V_CHIAVI] = {
	{"principale", ota_v_der_principale, sizeof(ota_v_der_principale), "b957ef2f090c50ec20d57148392cd96e9031392cc3797ceb4037439749aa359e"},
	{"riserva", ota_v_der_riserva, sizeof(ota_v_der_riserva), "165dfc7e152c99eb414b546e19becb334ad0b20bfc30cc1fd53d06254b043ba0"},
	{"prova", ota_v_der_prova, sizeof(ota_v_der_prova), "1b612b5ce3e6c3e286c27be802db8bbe3eef339dd7565e0ee180e02e59155375"},
	{"estranea", ota_v_der_estranea, sizeof(ota_v_der_estranea), "f6aabe54a840abef4534c6790335aa29d09bde5aa22bdb5f8597c6e9fc2e8652"},
	{"k1", ota_v_der_k1, sizeof(ota_v_der_k1), "2879435ced34931e3f7ca958678da9e035d791f3923dd466fd1191b21b8733a2"},
};

/* --- firme: dw_ecdsa_p256_verify(chiave, SHA-256(msg), firma) deve dare "atteso" --- */
typedef struct {
	const char *nome;
	int chiave; /* OTA_V_* */
	const uint8_t *msg;
	unsigned msg_len;
	const uint8_t *firma;
	unsigned firma_len;
	dw_err atteso;
} ota_v_firma;

static const uint8_t ota_v_f0_msg[32] = {
	0x44, 0x72, 0x65, 0x61, 0x6d, 0x77, 0x61, 0x72, 0x65, 0x20, 0x4f, 0x54,
	0x41, 0x3a, 0x20, 0x76, 0x65, 0x74, 0x74, 0x6f, 0x72, 0x65, 0x20, 0x64,
	0x69, 0x20, 0x66, 0x69, 0x72, 0x6d, 0x61, 0x0a};
static const uint8_t ota_v_f0_firma[72] = {
	0x30, 0x46, 0x02, 0x21, 0x00, 0x86, 0xc0, 0xf1, 0xa6, 0x14, 0x72, 0x43,
	0xc9, 0xf8, 0x0e, 0x39, 0x82, 0xf1, 0x06, 0xf4, 0x43, 0xa0, 0xa8, 0xc8,
	0x4c, 0x55, 0x47, 0x20, 0x51, 0x91, 0x38, 0x37, 0x1c, 0x6b, 0xba, 0x5f,
	0x62, 0x02, 0x21, 0x00, 0xf0, 0x11, 0xbb, 0x0b, 0xdd, 0x1d, 0x84, 0x31,
	0x21, 0x88, 0x34, 0xaf, 0x70, 0x0d, 0xf8, 0x10, 0xce, 0x12, 0x6d, 0x67,
	0xd4, 0xe6, 0x19, 0x68, 0x2e, 0x18, 0x4a, 0x62, 0xca, 0xca, 0x4b, 0x47};
static const uint8_t ota_v_f1_msg[32] = {
	0x44, 0x72, 0x65, 0x61, 0x6d, 0x77, 0x61, 0x72, 0x65, 0x20, 0x4f, 0x54,
	0x41, 0x3a, 0x20, 0x76, 0x65, 0x74, 0x74, 0x6f, 0x72, 0x65, 0x20, 0x64,
	0x69, 0x20, 0x66, 0x69, 0x72, 0x6d, 0x61, 0x0a};
static const uint8_t ota_v_f1_firma[71] = {
	0x30, 0x45, 0x02, 0x21, 0x00, 0x86, 0xc0, 0xf1, 0xa6, 0x14, 0x72, 0x43,
	0xc9, 0xf8, 0x0e, 0x39, 0x82, 0xf1, 0x06, 0xf4, 0x43, 0xa0, 0xa8, 0xc8,
	0x4c, 0x55, 0x47, 0x20, 0x51, 0x91, 0x38, 0x37, 0x1c, 0x6b, 0xba, 0x5f,
	0x62, 0x02, 0x20, 0x0f, 0xee, 0x44, 0xf3, 0x22, 0xe2, 0x7b, 0xcf, 0xde,
	0x77, 0xcb, 0x50, 0x8f, 0xf2, 0x07, 0xee, 0xee, 0xd4, 0x8d, 0x45, 0xd2,
	0x31, 0x85, 0x1c, 0xc5, 0xa1, 0x80, 0x60, 0x31, 0x98, 0xda, 0x0a};
static const uint8_t ota_v_f2_msg[32] = {
	0x44, 0x72, 0x65, 0x60, 0x6d, 0x77, 0x61, 0x72, 0x65, 0x20, 0x4f, 0x54,
	0x41, 0x3a, 0x20, 0x76, 0x65, 0x74, 0x74, 0x6f, 0x72, 0x65, 0x20, 0x64,
	0x69, 0x20, 0x66, 0x69, 0x72, 0x6d, 0x61, 0x0a};
static const uint8_t ota_v_f2_firma[72] = {
	0x30, 0x46, 0x02, 0x21, 0x00, 0x86, 0xc0, 0xf1, 0xa6, 0x14, 0x72, 0x43,
	0xc9, 0xf8, 0x0e, 0x39, 0x82, 0xf1, 0x06, 0xf4, 0x43, 0xa0, 0xa8, 0xc8,
	0x4c, 0x55, 0x47, 0x20, 0x51, 0x91, 0x38, 0x37, 0x1c, 0x6b, 0xba, 0x5f,
	0x62, 0x02, 0x21, 0x00, 0xf0, 0x11, 0xbb, 0x0b, 0xdd, 0x1d, 0x84, 0x31,
	0x21, 0x88, 0x34, 0xaf, 0x70, 0x0d, 0xf8, 0x10, 0xce, 0x12, 0x6d, 0x67,
	0xd4, 0xe6, 0x19, 0x68, 0x2e, 0x18, 0x4a, 0x62, 0xca, 0xca, 0x4b, 0x47};
static const uint8_t ota_v_f3_msg[32] = {
	0x44, 0x72, 0x65, 0x61, 0x6d, 0x77, 0x61, 0x72, 0x65, 0x20, 0x4f, 0x54,
	0x41, 0x3a, 0x20, 0x76, 0x65, 0x74, 0x74, 0x6f, 0x72, 0x65, 0x20, 0x64,
	0x69, 0x20, 0x66, 0x69, 0x72, 0x6d, 0x61, 0x0a};
static const uint8_t ota_v_f3_firma[72] = {
	0x30, 0x46, 0x02, 0x21, 0x00, 0x86, 0xc0, 0xf1, 0xa6, 0x14, 0x72, 0x43,
	0xc9, 0xf8, 0x0e, 0x39, 0x82, 0xf1, 0x06, 0xf4, 0x43, 0xa0, 0xa8, 0xc8,
	0x4c, 0x55, 0x47, 0x20, 0x51, 0x91, 0x38, 0x37, 0x1c, 0x6b, 0xba, 0x5f,
	0x62, 0x02, 0x21, 0x00, 0xf0, 0x11, 0xbb, 0x0b, 0xdd, 0x1d, 0x84, 0x31,
	0x21, 0x88, 0x34, 0xaf, 0x70, 0x0d, 0xf8, 0x10, 0xce, 0x12, 0x6d, 0x67,
	0xd4, 0xe6, 0x19, 0x68, 0x2e, 0x18, 0x4a, 0x62, 0xca, 0xca, 0x4b, 0x47};
static const uint8_t ota_v_f4_msg[32] = {
	0x44, 0x72, 0x65, 0x61, 0x6d, 0x77, 0x61, 0x72, 0x65, 0x20, 0x4f, 0x54,
	0x41, 0x3a, 0x20, 0x76, 0x65, 0x74, 0x74, 0x6f, 0x72, 0x65, 0x20, 0x64,
	0x69, 0x20, 0x66, 0x69, 0x72, 0x6d, 0x61, 0x0a};
static const uint8_t ota_v_f4_firma[64] = {
	0x0e, 0xfd, 0xab, 0xb3, 0x11, 0xa2, 0x3d, 0xb8, 0x77, 0xc0, 0xb7, 0xd9,
	0xfc, 0x67, 0xdc, 0x2b, 0x5e, 0x4a, 0xdb, 0xe3, 0x26, 0x29, 0xc9, 0xb8,
	0x2d, 0xf7, 0x31, 0x83, 0x62, 0xde, 0x76, 0xc7, 0xda, 0x88, 0xc4, 0xf9,
	0xd4, 0xf4, 0x7c, 0x65, 0x81, 0x76, 0x53, 0x40, 0xe1, 0x9a, 0xfe, 0x5d,
	0xe3, 0xd5, 0x03, 0xc8, 0x5e, 0xe4, 0x64, 0x22, 0x4f, 0x5f, 0x05, 0x72,
	0x6d, 0xbe, 0xfa, 0x3a};
static const uint8_t ota_v_f5_msg[32] = {
	0x44, 0x72, 0x65, 0x61, 0x6d, 0x77, 0x61, 0x72, 0x65, 0x20, 0x4f, 0x54,
	0x41, 0x3a, 0x20, 0x76, 0x65, 0x74, 0x74, 0x6f, 0x72, 0x65, 0x20, 0x64,
	0x69, 0x20, 0x66, 0x69, 0x72, 0x6d, 0x61, 0x0a};
static const uint8_t ota_v_f5_firma[70] = {
	0x30, 0x44, 0x02, 0x20, 0x57, 0x65, 0x9b, 0x45, 0x43, 0x4a, 0x0a, 0xf9,
	0x01, 0x42, 0x22, 0xa0, 0x7c, 0xb0, 0x1e, 0xcc, 0xbe, 0xce, 0x1f, 0x20,
	0x0c, 0x0b, 0x34, 0x63, 0x08, 0xed, 0x37, 0xb2, 0x9f, 0xb2, 0x60, 0x13,
	0x02, 0x20, 0x20, 0xea, 0x71, 0xa3, 0x5d, 0x87, 0x08, 0xbd, 0x93, 0x63,
	0xaf, 0xa1, 0x94, 0xd1, 0x96, 0x18, 0x38, 0x5c, 0x38, 0xb9, 0x34, 0x42,
	0xf8, 0x8f, 0xea, 0x4d, 0x33, 0x7e, 0x4a, 0x31, 0xd5, 0x4a};

static const ota_v_firma ota_v_firme[] = {
	{"p256_valida", OTA_V_PRINCIPALE, ota_v_f0_msg, sizeof(ota_v_f0_msg), ota_v_f0_firma, sizeof(ota_v_f0_firma), DW_OK},
	{"p256_s_alta_valida", OTA_V_PRINCIPALE, ota_v_f1_msg, sizeof(ota_v_f1_msg), ota_v_f1_firma, sizeof(ota_v_f1_firma), DW_OK},
	{"p256_messaggio_cambiato", OTA_V_PRINCIPALE, ota_v_f2_msg, sizeof(ota_v_f2_msg), ota_v_f2_firma, sizeof(ota_v_f2_firma), DW_ERR_CRYPTO},
	{"p256_chiave_sbagliata", OTA_V_RISERVA, ota_v_f3_msg, sizeof(ota_v_f3_msg), ota_v_f3_firma, sizeof(ota_v_f3_firma), DW_ERR_CRYPTO},
	{"p256_firma_rs_grezza", OTA_V_PRINCIPALE, ota_v_f4_msg, sizeof(ota_v_f4_msg), ota_v_f4_firma, sizeof(ota_v_f4_firma), DW_ERR_CRYPTO},
	{"k1_curva_sbagliata", OTA_V_K1, ota_v_f5_msg, sizeof(ota_v_f5_msg), ota_v_f5_firma, sizeof(ota_v_f5_firma), DW_ERR_INVALID},
};

/* --- manifesti: dw_ota_verifica con le chiavi fidate principale, riserva (e prova se sviluppo=1),
 * la serie installata, le serie viste, il modello e la chiave in revocate.txt del vettore --- */
typedef struct {
	const char *nome;
	const char *testo;
	unsigned len;
	const uint8_t *firma;
	unsigned firma_len;
	unsigned installata, vista_stabile, vista_prova;
	unsigned modello;   /* 0 non si sa, DW_OTA_MODELLO_FAT, DW_OTA_MODELLO_SLIM */
	int sviluppo;       /* 1: fidate principale, riserva, prova; 0: principale e riserva */
	int rigido;         /* 1: chiavi sconosciute = errore (dwcli) */
	int revocata;       /* -1, oppure OTA_V_* scritta in revocate.txt */
	dw_ota_esito esito;
	int usata;          /* con DW_OTA_OK: OTA_V_* della chiave che ha verificato, altrimenti -1 */
	int ritirata;       /* avviso atteso */
} ota_v_manifesto;

/* stabile_principale, stabile_principale_pubblica, serie_uguale_installata, serie_sotto_vista, serie_uguale_vista, vista_altro_canale, principale_revocata */
static const char ota_v_m0_testo[] =
	"formato=1\n"
	"prodotto=dreamware\n"
	"canale=stabile\n"
	"serie=12\n"
	"versione=0.3\n"
	"formato_dati=1\n"
	"data=2027-01-15\n"
	"tag=v0.3\n"
	"da_serie_minima=10\n"
	"firmware=3.60,3.65,3.68\n"
	"modelli=fat,slim\n"
	"chiave=b957ef2f090c50ec20d57148392cd96e9031392cc3797ceb4037439749aa359e\n"
	"file=dreamware eboot.bin 1693333 ec1336980e79beea0bf23c40dd3c8d6326b75e913886792f1200724b9e7a8fb2\n"
	"file=dreamware dwps.skprx 9216 ebfd07feb708e4a6fdf9d778c574190eea88e39fb76d578a722a72b25386a3a9\n"
	"file=dreamware dwboot.suprx 13568 cfffc0fbdde5e996feee99a6aa9b90c06cda40adacde9994f702f93292c7330a\n"
	"file=dreamware versione.txt 64 03370dd0297af4f939934c69e9e3fdfc26001018f85003be279d2c2b2a85d01c\n"
	"file=dreamware certs/psn-ca.pem 6011 4be64732938bc2796d54fbd4cc1324965f7e3a74fda4e0263c5bf808f3b50052\n"
	"file=dreamware fonts/IBMPlexSans.ttf 200284 7d8b8656ac20bd42b2d3c5e3f81d35d1b802e77aa0b6cda13cf0079c5bf622af\n"
	"file=dreamware licenses/THIRD_PARTY.md 9120 75936600a84e944085929ac9affe3fcb56070bd992c27d90d5336cfcdb7a4179\n"
	"file=dreamware licenses/LICENSE-Dreamware.txt 34523 e490d6cca0fcd38aa5282c5a4a2e8fe0891540057d1003bf5cb6f560bc231650\n"
	"file=aggiorna eboot.bin 421337 b78994c36ff4e12158fc0759bf1aede8f3a217d9c6144af9df5fa7cccad541d9\n"
	"file=aggiorna versione.txt 64 3529d1394e9959368f0b619df0f516ef787621a7aa183f2067979f622e8b9493\n"
	"file=aggiorna licenses/LICENSE-Dreamware.txt 34523 92a9acdf0b2a537de50c56b4798ddf2caba8dfaf981c2a93583f11ce142688dc\n"
	"nota_it=Tasto PS pi\303\271 reattivo.\n"
	"nota_en=Faster PS button.\n";
static const uint8_t ota_v_m0_firma[69] = {
	0x30, 0x43, 0x02, 0x1f, 0x41, 0xf7, 0x58, 0xcd, 0x83, 0xf9, 0x37, 0x2c,
	0xcb, 0xcd, 0xc8, 0x29, 0xd4, 0xe7, 0x39, 0xec, 0x62, 0x85, 0xa4, 0x53,
	0xb4, 0x84, 0x98, 0x75, 0x0c, 0x9a, 0x3a, 0xa7, 0x33, 0x79, 0x45, 0x02,
	0x20, 0x08, 0xb0, 0x2d, 0x27, 0x60, 0x5b, 0x3d, 0x6d, 0xda, 0x56, 0xbe,
	0xa6, 0xc3, 0x22, 0x22, 0x2e, 0xe2, 0x11, 0xd7, 0xd1, 0x74, 0x11, 0x01,
	0x31, 0x3d, 0x38, 0x8c, 0xa9, 0x2d, 0x5c, 0x0f, 0x2a};
/* stabile_riserva, riserva_con_principale_revocata */
static const char ota_v_m1_testo[] =
	"formato=1\n"
	"prodotto=dreamware\n"
	"canale=stabile\n"
	"serie=12\n"
	"versione=0.3\n"
	"formato_dati=1\n"
	"data=2027-01-15\n"
	"tag=v0.3\n"
	"da_serie_minima=10\n"
	"firmware=3.60,3.65,3.68\n"
	"modelli=fat,slim\n"
	"chiave=165dfc7e152c99eb414b546e19becb334ad0b20bfc30cc1fd53d06254b043ba0\n"
	"file=dreamware eboot.bin 1693333 ec1336980e79beea0bf23c40dd3c8d6326b75e913886792f1200724b9e7a8fb2\n"
	"file=dreamware dwps.skprx 9216 ebfd07feb708e4a6fdf9d778c574190eea88e39fb76d578a722a72b25386a3a9\n"
	"file=dreamware dwboot.suprx 13568 cfffc0fbdde5e996feee99a6aa9b90c06cda40adacde9994f702f93292c7330a\n"
	"file=dreamware versione.txt 64 03370dd0297af4f939934c69e9e3fdfc26001018f85003be279d2c2b2a85d01c\n"
	"file=dreamware certs/psn-ca.pem 6011 4be64732938bc2796d54fbd4cc1324965f7e3a74fda4e0263c5bf808f3b50052\n"
	"file=dreamware fonts/IBMPlexSans.ttf 200284 7d8b8656ac20bd42b2d3c5e3f81d35d1b802e77aa0b6cda13cf0079c5bf622af\n"
	"file=dreamware licenses/THIRD_PARTY.md 9120 75936600a84e944085929ac9affe3fcb56070bd992c27d90d5336cfcdb7a4179\n"
	"file=dreamware licenses/LICENSE-Dreamware.txt 34523 e490d6cca0fcd38aa5282c5a4a2e8fe0891540057d1003bf5cb6f560bc231650\n"
	"file=aggiorna eboot.bin 421337 b78994c36ff4e12158fc0759bf1aede8f3a217d9c6144af9df5fa7cccad541d9\n"
	"file=aggiorna versione.txt 64 3529d1394e9959368f0b619df0f516ef787621a7aa183f2067979f622e8b9493\n"
	"file=aggiorna licenses/LICENSE-Dreamware.txt 34523 92a9acdf0b2a537de50c56b4798ddf2caba8dfaf981c2a93583f11ce142688dc\n"
	"nota_it=Tasto PS pi\303\271 reattivo.\n"
	"nota_en=Faster PS button.\n";
static const uint8_t ota_v_m1_firma[72] = {
	0x30, 0x46, 0x02, 0x21, 0x00, 0x94, 0x77, 0x3c, 0xc7, 0x04, 0xf8, 0x10,
	0x4a, 0xd3, 0x91, 0xce, 0x23, 0x68, 0xc1, 0xe5, 0x09, 0x01, 0xd5, 0xc8,
	0x5b, 0xf8, 0x5f, 0xe6, 0x75, 0xbb, 0x41, 0xe6, 0xa0, 0xd5, 0xc0, 0xeb,
	0x4a, 0x02, 0x21, 0x00, 0xb6, 0x29, 0x72, 0xa1, 0xa9, 0xfa, 0x70, 0x1b,
	0xfc, 0x99, 0x90, 0x86, 0xc1, 0xb1, 0x2a, 0x3e, 0x3d, 0x69, 0x6d, 0xce,
	0x88, 0x9a, 0xb8, 0xff, 0xe9, 0x19, 0xee, 0x5f, 0x0f, 0x07, 0x8c, 0x58};
/* salto_oltre_tetto, salto_al_tetto */
static const char ota_v_m2_testo[] =
	"formato=1\n"
	"prodotto=dreamware\n"
	"canale=stabile\n"
	"serie=1005\n"
	"versione=0.3\n"
	"formato_dati=1\n"
	"data=2027-01-15\n"
	"tag=v0.3\n"
	"da_serie_minima=1\n"
	"firmware=3.60,3.65,3.68\n"
	"modelli=fat,slim\n"
	"chiave=b957ef2f090c50ec20d57148392cd96e9031392cc3797ceb4037439749aa359e\n"
	"file=dreamware eboot.bin 1693333 ec1336980e79beea0bf23c40dd3c8d6326b75e913886792f1200724b9e7a8fb2\n"
	"file=dreamware dwps.skprx 9216 ebfd07feb708e4a6fdf9d778c574190eea88e39fb76d578a722a72b25386a3a9\n"
	"file=dreamware dwboot.suprx 13568 cfffc0fbdde5e996feee99a6aa9b90c06cda40adacde9994f702f93292c7330a\n"
	"file=dreamware versione.txt 64 03370dd0297af4f939934c69e9e3fdfc26001018f85003be279d2c2b2a85d01c\n"
	"file=dreamware certs/psn-ca.pem 6011 4be64732938bc2796d54fbd4cc1324965f7e3a74fda4e0263c5bf808f3b50052\n"
	"file=dreamware fonts/IBMPlexSans.ttf 200284 7d8b8656ac20bd42b2d3c5e3f81d35d1b802e77aa0b6cda13cf0079c5bf622af\n"
	"file=dreamware licenses/THIRD_PARTY.md 9120 75936600a84e944085929ac9affe3fcb56070bd992c27d90d5336cfcdb7a4179\n"
	"file=dreamware licenses/LICENSE-Dreamware.txt 34523 e490d6cca0fcd38aa5282c5a4a2e8fe0891540057d1003bf5cb6f560bc231650\n"
	"file=aggiorna eboot.bin 421337 b78994c36ff4e12158fc0759bf1aede8f3a217d9c6144af9df5fa7cccad541d9\n"
	"file=aggiorna versione.txt 64 3529d1394e9959368f0b619df0f516ef787621a7aa183f2067979f622e8b9493\n"
	"file=aggiorna licenses/LICENSE-Dreamware.txt 34523 92a9acdf0b2a537de50c56b4798ddf2caba8dfaf981c2a93583f11ce142688dc\n"
	"nota_it=Tasto PS pi\303\271 reattivo.\n"
	"nota_en=Faster PS button.\n";
static const uint8_t ota_v_m2_firma[70] = {
	0x30, 0x44, 0x02, 0x20, 0x19, 0xd6, 0x59, 0xc9, 0xce, 0xf5, 0x69, 0xf4,
	0x56, 0xd5, 0xe7, 0x5d, 0x82, 0x9a, 0xcd, 0x74, 0xd2, 0x54, 0x16, 0xfb,
	0xa6, 0xef, 0xa1, 0x58, 0xcc, 0x09, 0xc5, 0xbe, 0x5e, 0x70, 0xb7, 0x5d,
	0x02, 0x20, 0x10, 0x0c, 0x50, 0x37, 0xb7, 0x55, 0xb4, 0xda, 0x7d, 0x68,
	0xb4, 0x5f, 0xd6, 0x42, 0xcc, 0x7b, 0xf5, 0x2e, 0xc9, 0x87, 0x73, 0xc2,
	0x5c, 0xe7, 0x16, 0xdc, 0xba, 0xea, 0x2e, 0xd8, 0x55, 0xae};
/* da_serie_minima_oltre */
static const char ota_v_m3_testo[] =
	"formato=1\n"
	"prodotto=dreamware\n"
	"canale=stabile\n"
	"serie=12\n"
	"versione=0.3\n"
	"formato_dati=1\n"
	"data=2027-01-15\n"
	"tag=v0.3\n"
	"da_serie_minima=11\n"
	"firmware=3.60,3.65,3.68\n"
	"modelli=fat,slim\n"
	"chiave=b957ef2f090c50ec20d57148392cd96e9031392cc3797ceb4037439749aa359e\n"
	"file=dreamware eboot.bin 1693333 ec1336980e79beea0bf23c40dd3c8d6326b75e913886792f1200724b9e7a8fb2\n"
	"file=dreamware dwps.skprx 9216 ebfd07feb708e4a6fdf9d778c574190eea88e39fb76d578a722a72b25386a3a9\n"
	"file=dreamware dwboot.suprx 13568 cfffc0fbdde5e996feee99a6aa9b90c06cda40adacde9994f702f93292c7330a\n"
	"file=dreamware versione.txt 64 03370dd0297af4f939934c69e9e3fdfc26001018f85003be279d2c2b2a85d01c\n"
	"file=dreamware certs/psn-ca.pem 6011 4be64732938bc2796d54fbd4cc1324965f7e3a74fda4e0263c5bf808f3b50052\n"
	"file=dreamware fonts/IBMPlexSans.ttf 200284 7d8b8656ac20bd42b2d3c5e3f81d35d1b802e77aa0b6cda13cf0079c5bf622af\n"
	"file=dreamware licenses/THIRD_PARTY.md 9120 75936600a84e944085929ac9affe3fcb56070bd992c27d90d5336cfcdb7a4179\n"
	"file=dreamware licenses/LICENSE-Dreamware.txt 34523 e490d6cca0fcd38aa5282c5a4a2e8fe0891540057d1003bf5cb6f560bc231650\n"
	"file=aggiorna eboot.bin 421337 b78994c36ff4e12158fc0759bf1aede8f3a217d9c6144af9df5fa7cccad541d9\n"
	"file=aggiorna versione.txt 64 3529d1394e9959368f0b619df0f516ef787621a7aa183f2067979f622e8b9493\n"
	"file=aggiorna licenses/LICENSE-Dreamware.txt 34523 92a9acdf0b2a537de50c56b4798ddf2caba8dfaf981c2a93583f11ce142688dc\n"
	"nota_it=Tasto PS pi\303\271 reattivo.\n"
	"nota_en=Faster PS button.\n";
static const uint8_t ota_v_m3_firma[71] = {
	0x30, 0x45, 0x02, 0x20, 0x5f, 0xb8, 0x44, 0xac, 0x5a, 0x96, 0xc1, 0x00,
	0x36, 0xfe, 0xb8, 0x9b, 0x2b, 0x16, 0x61, 0x9a, 0x77, 0xf8, 0x84, 0x22,
	0xe1, 0x23, 0x49, 0xe6, 0xa8, 0x5c, 0xda, 0xc5, 0xe1, 0x58, 0xdf, 0xa4,
	0x02, 0x21, 0x00, 0xd0, 0x62, 0xb9, 0xf2, 0x18, 0x6f, 0xf1, 0x58, 0xa3,
	0x9a, 0x14, 0x9a, 0x41, 0x3b, 0x36, 0xf9, 0xfb, 0xa6, 0x8b, 0xea, 0xfe,
	0x15, 0x9c, 0x38, 0x88, 0x58, 0x81, 0xf5, 0xfe, 0x83, 0x3c, 0xed};
/* modello_slim_escluso, modello_fat, modello_ignoto */
static const char ota_v_m4_testo[] =
	"formato=1\n"
	"prodotto=dreamware\n"
	"canale=stabile\n"
	"serie=12\n"
	"versione=0.3\n"
	"formato_dati=1\n"
	"data=2027-01-15\n"
	"tag=v0.3\n"
	"da_serie_minima=10\n"
	"firmware=3.60,3.65,3.68\n"
	"modelli=fat\n"
	"chiave=b957ef2f090c50ec20d57148392cd96e9031392cc3797ceb4037439749aa359e\n"
	"file=dreamware eboot.bin 1693333 ec1336980e79beea0bf23c40dd3c8d6326b75e913886792f1200724b9e7a8fb2\n"
	"file=dreamware dwps.skprx 9216 ebfd07feb708e4a6fdf9d778c574190eea88e39fb76d578a722a72b25386a3a9\n"
	"file=dreamware dwboot.suprx 13568 cfffc0fbdde5e996feee99a6aa9b90c06cda40adacde9994f702f93292c7330a\n"
	"file=dreamware versione.txt 64 03370dd0297af4f939934c69e9e3fdfc26001018f85003be279d2c2b2a85d01c\n"
	"file=dreamware certs/psn-ca.pem 6011 4be64732938bc2796d54fbd4cc1324965f7e3a74fda4e0263c5bf808f3b50052\n"
	"file=dreamware fonts/IBMPlexSans.ttf 200284 7d8b8656ac20bd42b2d3c5e3f81d35d1b802e77aa0b6cda13cf0079c5bf622af\n"
	"file=dreamware licenses/THIRD_PARTY.md 9120 75936600a84e944085929ac9affe3fcb56070bd992c27d90d5336cfcdb7a4179\n"
	"file=dreamware licenses/LICENSE-Dreamware.txt 34523 e490d6cca0fcd38aa5282c5a4a2e8fe0891540057d1003bf5cb6f560bc231650\n"
	"file=aggiorna eboot.bin 421337 b78994c36ff4e12158fc0759bf1aede8f3a217d9c6144af9df5fa7cccad541d9\n"
	"file=aggiorna versione.txt 64 3529d1394e9959368f0b619df0f516ef787621a7aa183f2067979f622e8b9493\n"
	"file=aggiorna licenses/LICENSE-Dreamware.txt 34523 92a9acdf0b2a537de50c56b4798ddf2caba8dfaf981c2a93583f11ce142688dc\n"
	"nota_it=Tasto PS pi\303\271 reattivo.\n"
	"nota_en=Faster PS button.\n";
static const uint8_t ota_v_m4_firma[72] = {
	0x30, 0x46, 0x02, 0x21, 0x00, 0x9b, 0x42, 0xcc, 0x33, 0xf9, 0x30, 0x66,
	0x27, 0x62, 0x30, 0xa9, 0x76, 0x69, 0x82, 0xd1, 0x30, 0xfc, 0xe8, 0xdd,
	0xac, 0xc8, 0xd3, 0x94, 0x24, 0x18, 0x77, 0x47, 0x82, 0x8d, 0x14, 0x91,
	0xaf, 0x02, 0x21, 0x00, 0xd9, 0xbb, 0xec, 0x6a, 0xc0, 0xa8, 0x9b, 0x14,
	0x1d, 0x07, 0xcd, 0xb7, 0xda, 0x0f, 0xab, 0xfa, 0xf8, 0xd1, 0x73, 0x5f,
	0x6a, 0xec, 0x14, 0x63, 0x24, 0xc1, 0xc2, 0xee, 0xd1, 0xae, 0xe1, 0xb4};
/* installata_ritirata, installata_non_ritirata */
static const char ota_v_m5_testo[] =
	"formato=1\n"
	"prodotto=dreamware\n"
	"canale=stabile\n"
	"serie=12\n"
	"versione=0.3\n"
	"formato_dati=1\n"
	"data=2027-01-15\n"
	"tag=v0.3\n"
	"da_serie_minima=10\n"
	"firmware=3.60,3.65,3.68\n"
	"modelli=fat,slim\n"
	"chiave=b957ef2f090c50ec20d57148392cd96e9031392cc3797ceb4037439749aa359e\n"
	"file=dreamware eboot.bin 1693333 ec1336980e79beea0bf23c40dd3c8d6326b75e913886792f1200724b9e7a8fb2\n"
	"file=dreamware dwps.skprx 9216 ebfd07feb708e4a6fdf9d778c574190eea88e39fb76d578a722a72b25386a3a9\n"
	"file=dreamware dwboot.suprx 13568 cfffc0fbdde5e996feee99a6aa9b90c06cda40adacde9994f702f93292c7330a\n"
	"file=dreamware versione.txt 64 03370dd0297af4f939934c69e9e3fdfc26001018f85003be279d2c2b2a85d01c\n"
	"file=dreamware certs/psn-ca.pem 6011 4be64732938bc2796d54fbd4cc1324965f7e3a74fda4e0263c5bf808f3b50052\n"
	"file=dreamware fonts/IBMPlexSans.ttf 200284 7d8b8656ac20bd42b2d3c5e3f81d35d1b802e77aa0b6cda13cf0079c5bf622af\n"
	"file=dreamware licenses/THIRD_PARTY.md 9120 75936600a84e944085929ac9affe3fcb56070bd992c27d90d5336cfcdb7a4179\n"
	"file=dreamware licenses/LICENSE-Dreamware.txt 34523 e490d6cca0fcd38aa5282c5a4a2e8fe0891540057d1003bf5cb6f560bc231650\n"
	"file=aggiorna eboot.bin 421337 b78994c36ff4e12158fc0759bf1aede8f3a217d9c6144af9df5fa7cccad541d9\n"
	"file=aggiorna versione.txt 64 3529d1394e9959368f0b619df0f516ef787621a7aa183f2067979f622e8b9493\n"
	"file=aggiorna licenses/LICENSE-Dreamware.txt 34523 92a9acdf0b2a537de50c56b4798ddf2caba8dfaf981c2a93583f11ce142688dc\n"
	"nota_it=Tasto PS pi\303\271 reattivo.\n"
	"nota_en=Faster PS button.\n"
	"ritirate=9,10\n";
static const uint8_t ota_v_m5_firma[70] = {
	0x30, 0x44, 0x02, 0x20, 0x37, 0x33, 0xb9, 0xbe, 0xab, 0xeb, 0x0f, 0x0d,
	0x82, 0x34, 0xf1, 0x5c, 0xd5, 0xe9, 0x0d, 0x6d, 0xec, 0xf2, 0x9f, 0xb4,
	0x6a, 0x6a, 0x56, 0x9f, 0x2c, 0xb2, 0x7f, 0xac, 0x83, 0xa2, 0x41, 0xe2,
	0x02, 0x20, 0x5f, 0x0c, 0x1f, 0xce, 0xb1, 0x19, 0x06, 0x7b, 0x7a, 0x1c,
	0xa4, 0x02, 0xfe, 0xe9, 0x59, 0x0b, 0xe7, 0x55, 0x98, 0x12, 0x07, 0x9e,
	0x96, 0x4f, 0xd7, 0xec, 0x8e, 0xbd, 0xc8, 0xbd, 0xc7, 0xb1};
/* chiave_diversa */
static const char ota_v_m6_testo[] =
	"formato=1\n"
	"prodotto=dreamware\n"
	"canale=stabile\n"
	"serie=12\n"
	"versione=0.3\n"
	"formato_dati=1\n"
	"data=2027-01-15\n"
	"tag=v0.3\n"
	"da_serie_minima=10\n"
	"firmware=3.60,3.65,3.68\n"
	"modelli=fat,slim\n"
	"chiave=165dfc7e152c99eb414b546e19becb334ad0b20bfc30cc1fd53d06254b043ba0\n"
	"file=dreamware eboot.bin 1693333 ec1336980e79beea0bf23c40dd3c8d6326b75e913886792f1200724b9e7a8fb2\n"
	"file=dreamware dwps.skprx 9216 ebfd07feb708e4a6fdf9d778c574190eea88e39fb76d578a722a72b25386a3a9\n"
	"file=dreamware dwboot.suprx 13568 cfffc0fbdde5e996feee99a6aa9b90c06cda40adacde9994f702f93292c7330a\n"
	"file=dreamware versione.txt 64 03370dd0297af4f939934c69e9e3fdfc26001018f85003be279d2c2b2a85d01c\n"
	"file=dreamware certs/psn-ca.pem 6011 4be64732938bc2796d54fbd4cc1324965f7e3a74fda4e0263c5bf808f3b50052\n"
	"file=dreamware fonts/IBMPlexSans.ttf 200284 7d8b8656ac20bd42b2d3c5e3f81d35d1b802e77aa0b6cda13cf0079c5bf622af\n"
	"file=dreamware licenses/THIRD_PARTY.md 9120 75936600a84e944085929ac9affe3fcb56070bd992c27d90d5336cfcdb7a4179\n"
	"file=dreamware licenses/LICENSE-Dreamware.txt 34523 e490d6cca0fcd38aa5282c5a4a2e8fe0891540057d1003bf5cb6f560bc231650\n"
	"file=aggiorna eboot.bin 421337 b78994c36ff4e12158fc0759bf1aede8f3a217d9c6144af9df5fa7cccad541d9\n"
	"file=aggiorna versione.txt 64 3529d1394e9959368f0b619df0f516ef787621a7aa183f2067979f622e8b9493\n"
	"file=aggiorna licenses/LICENSE-Dreamware.txt 34523 92a9acdf0b2a537de50c56b4798ddf2caba8dfaf981c2a93583f11ce142688dc\n"
	"nota_it=Tasto PS pi\303\271 reattivo.\n"
	"nota_en=Faster PS button.\n";
static const uint8_t ota_v_m6_firma[71] = {
	0x30, 0x45, 0x02, 0x21, 0x00, 0xff, 0x46, 0x22, 0x57, 0xdd, 0x2e, 0x33,
	0xd8, 0x8a, 0x3c, 0xe9, 0x18, 0x9e, 0xc6, 0x1b, 0x8b, 0x3a, 0x23, 0x93,
	0x7a, 0xdf, 0xb4, 0xae, 0x85, 0x9f, 0x2a, 0xc8, 0x2a, 0x00, 0x20, 0x9d,
	0x06, 0x02, 0x20, 0x31, 0x29, 0xae, 0xf5, 0x30, 0x03, 0x0e, 0x58, 0xbc,
	0x7c, 0x4c, 0x70, 0xad, 0xd0, 0x6a, 0x53, 0xe6, 0x59, 0x92, 0x40, 0x8c,
	0xa9, 0x8e, 0xbb, 0x8d, 0x68, 0xd8, 0x60, 0xff, 0x18, 0x86, 0xfa};
/* stabile_con_chiave_prova */
static const char ota_v_m7_testo[] =
	"formato=1\n"
	"prodotto=dreamware\n"
	"canale=stabile\n"
	"serie=12\n"
	"versione=0.3\n"
	"formato_dati=1\n"
	"data=2027-01-15\n"
	"tag=v0.3\n"
	"da_serie_minima=10\n"
	"firmware=3.60,3.65,3.68\n"
	"modelli=fat,slim\n"
	"chiave=1b612b5ce3e6c3e286c27be802db8bbe3eef339dd7565e0ee180e02e59155375\n"
	"file=dreamware eboot.bin 1693333 ec1336980e79beea0bf23c40dd3c8d6326b75e913886792f1200724b9e7a8fb2\n"
	"file=dreamware dwps.skprx 9216 ebfd07feb708e4a6fdf9d778c574190eea88e39fb76d578a722a72b25386a3a9\n"
	"file=dreamware dwboot.suprx 13568 cfffc0fbdde5e996feee99a6aa9b90c06cda40adacde9994f702f93292c7330a\n"
	"file=dreamware versione.txt 64 03370dd0297af4f939934c69e9e3fdfc26001018f85003be279d2c2b2a85d01c\n"
	"file=dreamware certs/psn-ca.pem 6011 4be64732938bc2796d54fbd4cc1324965f7e3a74fda4e0263c5bf808f3b50052\n"
	"file=dreamware fonts/IBMPlexSans.ttf 200284 7d8b8656ac20bd42b2d3c5e3f81d35d1b802e77aa0b6cda13cf0079c5bf622af\n"
	"file=dreamware licenses/THIRD_PARTY.md 9120 75936600a84e944085929ac9affe3fcb56070bd992c27d90d5336cfcdb7a4179\n"
	"file=dreamware licenses/LICENSE-Dreamware.txt 34523 e490d6cca0fcd38aa5282c5a4a2e8fe0891540057d1003bf5cb6f560bc231650\n"
	"file=aggiorna eboot.bin 421337 b78994c36ff4e12158fc0759bf1aede8f3a217d9c6144af9df5fa7cccad541d9\n"
	"file=aggiorna versione.txt 64 3529d1394e9959368f0b619df0f516ef787621a7aa183f2067979f622e8b9493\n"
	"file=aggiorna licenses/LICENSE-Dreamware.txt 34523 92a9acdf0b2a537de50c56b4798ddf2caba8dfaf981c2a93583f11ce142688dc\n"
	"nota_it=Tasto PS pi\303\271 reattivo.\n"
	"nota_en=Faster PS button.\n";
static const uint8_t ota_v_m7_firma[71] = {
	0x30, 0x45, 0x02, 0x20, 0x08, 0x45, 0x60, 0xa6, 0x4d, 0x45, 0x92, 0x67,
	0x7d, 0xc7, 0x3f, 0x29, 0x83, 0x77, 0x78, 0x15, 0x99, 0xf0, 0xa7, 0x52,
	0x50, 0x9b, 0x30, 0xe1, 0x44, 0x8b, 0x25, 0x99, 0x90, 0xc2, 0x9d, 0xc0,
	0x02, 0x21, 0x00, 0x88, 0x13, 0x05, 0x67, 0xa9, 0x7d, 0xc5, 0x41, 0x9f,
	0x99, 0xea, 0xc0, 0xc7, 0x96, 0xd1, 0x78, 0x57, 0x3b, 0xd5, 0x35, 0x18,
	0xf2, 0xa0, 0x49, 0x0f, 0x20, 0x20, 0xe6, 0x7c, 0x48, 0x11, 0xcd};
/* prova_con_principale */
static const char ota_v_m8_testo[] =
	"formato=1\n"
	"prodotto=dreamware\n"
	"canale=prova\n"
	"serie=12\n"
	"versione=0.3\n"
	"formato_dati=1\n"
	"data=2027-01-15\n"
	"tag=v0.3\n"
	"da_serie_minima=10\n"
	"firmware=3.60,3.65,3.68\n"
	"modelli=fat,slim\n"
	"chiave=b957ef2f090c50ec20d57148392cd96e9031392cc3797ceb4037439749aa359e\n"
	"file=dreamware eboot.bin 1693333 ec1336980e79beea0bf23c40dd3c8d6326b75e913886792f1200724b9e7a8fb2\n"
	"file=dreamware dwps.skprx 9216 ebfd07feb708e4a6fdf9d778c574190eea88e39fb76d578a722a72b25386a3a9\n"
	"file=dreamware dwboot.suprx 13568 cfffc0fbdde5e996feee99a6aa9b90c06cda40adacde9994f702f93292c7330a\n"
	"file=dreamware versione.txt 64 03370dd0297af4f939934c69e9e3fdfc26001018f85003be279d2c2b2a85d01c\n"
	"file=dreamware certs/psn-ca.pem 6011 4be64732938bc2796d54fbd4cc1324965f7e3a74fda4e0263c5bf808f3b50052\n"
	"file=dreamware fonts/IBMPlexSans.ttf 200284 7d8b8656ac20bd42b2d3c5e3f81d35d1b802e77aa0b6cda13cf0079c5bf622af\n"
	"file=dreamware licenses/THIRD_PARTY.md 9120 75936600a84e944085929ac9affe3fcb56070bd992c27d90d5336cfcdb7a4179\n"
	"file=dreamware licenses/LICENSE-Dreamware.txt 34523 e490d6cca0fcd38aa5282c5a4a2e8fe0891540057d1003bf5cb6f560bc231650\n"
	"file=aggiorna eboot.bin 421337 b78994c36ff4e12158fc0759bf1aede8f3a217d9c6144af9df5fa7cccad541d9\n"
	"file=aggiorna versione.txt 64 3529d1394e9959368f0b619df0f516ef787621a7aa183f2067979f622e8b9493\n"
	"file=aggiorna licenses/LICENSE-Dreamware.txt 34523 92a9acdf0b2a537de50c56b4798ddf2caba8dfaf981c2a93583f11ce142688dc\n"
	"file=dreamware otaprova.self 301234 22fb594f2dfea6936325f77a176d4bd4f110bd2e6b786aec02ba538d148e19e3\n"
	"nota_it=Tasto PS pi\303\271 reattivo.\n"
	"nota_en=Faster PS button.\n";
static const uint8_t ota_v_m8_firma[71] = {
	0x30, 0x45, 0x02, 0x20, 0x68, 0x4b, 0x3e, 0xa0, 0x8f, 0x60, 0xb9, 0x0d,
	0x60, 0xa5, 0x7e, 0xec, 0x1f, 0x03, 0x30, 0xee, 0x2b, 0xa4, 0x5f, 0xaf,
	0x4a, 0x5a, 0x88, 0x35, 0xe8, 0xe0, 0xa7, 0x28, 0xc5, 0x42, 0xb0, 0x60,
	0x02, 0x21, 0x00, 0xaf, 0xfd, 0x43, 0x2f, 0x52, 0x30, 0x3c, 0x33, 0xbb,
	0xc9, 0x13, 0x28, 0xba, 0x96, 0x64, 0x45, 0x70, 0xf9, 0x73, 0x20, 0x29,
	0x61, 0xad, 0x64, 0x06, 0x6e, 0x94, 0xb7, 0x65, 0x21, 0x80, 0xbb};
/* prova_sviluppo, prova_build_pubblica */
static const char ota_v_m9_testo[] =
	"formato=1\n"
	"prodotto=dreamware\n"
	"canale=prova\n"
	"serie=12\n"
	"versione=0.3\n"
	"formato_dati=1\n"
	"data=2027-01-15\n"
	"tag=v0.3\n"
	"da_serie_minima=10\n"
	"firmware=3.60,3.65,3.68\n"
	"modelli=fat,slim\n"
	"chiave=1b612b5ce3e6c3e286c27be802db8bbe3eef339dd7565e0ee180e02e59155375\n"
	"file=dreamware eboot.bin 1693333 ec1336980e79beea0bf23c40dd3c8d6326b75e913886792f1200724b9e7a8fb2\n"
	"file=dreamware dwps.skprx 9216 ebfd07feb708e4a6fdf9d778c574190eea88e39fb76d578a722a72b25386a3a9\n"
	"file=dreamware dwboot.suprx 13568 cfffc0fbdde5e996feee99a6aa9b90c06cda40adacde9994f702f93292c7330a\n"
	"file=dreamware versione.txt 64 03370dd0297af4f939934c69e9e3fdfc26001018f85003be279d2c2b2a85d01c\n"
	"file=dreamware certs/psn-ca.pem 6011 4be64732938bc2796d54fbd4cc1324965f7e3a74fda4e0263c5bf808f3b50052\n"
	"file=dreamware fonts/IBMPlexSans.ttf 200284 7d8b8656ac20bd42b2d3c5e3f81d35d1b802e77aa0b6cda13cf0079c5bf622af\n"
	"file=dreamware licenses/THIRD_PARTY.md 9120 75936600a84e944085929ac9affe3fcb56070bd992c27d90d5336cfcdb7a4179\n"
	"file=dreamware licenses/LICENSE-Dreamware.txt 34523 e490d6cca0fcd38aa5282c5a4a2e8fe0891540057d1003bf5cb6f560bc231650\n"
	"file=aggiorna eboot.bin 421337 b78994c36ff4e12158fc0759bf1aede8f3a217d9c6144af9df5fa7cccad541d9\n"
	"file=aggiorna versione.txt 64 3529d1394e9959368f0b619df0f516ef787621a7aa183f2067979f622e8b9493\n"
	"file=aggiorna licenses/LICENSE-Dreamware.txt 34523 92a9acdf0b2a537de50c56b4798ddf2caba8dfaf981c2a93583f11ce142688dc\n"
	"file=dreamware otaprova.self 301234 22fb594f2dfea6936325f77a176d4bd4f110bd2e6b786aec02ba538d148e19e3\n"
	"nota_it=Tasto PS pi\303\271 reattivo.\n"
	"nota_en=Faster PS button.\n";
static const uint8_t ota_v_m9_firma[70] = {
	0x30, 0x44, 0x02, 0x20, 0x39, 0xd2, 0xbe, 0x46, 0x29, 0x4b, 0x86, 0x5e,
	0xe0, 0xd6, 0x5d, 0xfb, 0xb0, 0x21, 0x91, 0x71, 0xd5, 0x88, 0x2e, 0x5f,
	0x19, 0x86, 0xee, 0xd3, 0x9a, 0x43, 0xd1, 0x72, 0xa8, 0xa1, 0xdc, 0xb0,
	0x02, 0x20, 0x09, 0x86, 0xad, 0xc4, 0x71, 0xc3, 0x36, 0x64, 0x5b, 0xe6,
	0x71, 0xbf, 0xe0, 0x6c, 0xe6, 0xdb, 0xbd, 0xe7, 0x4e, 0xb8, 0x1e, 0x4d,
	0xbe, 0x9b, 0x1e, 0x52, 0x5c, 0x0a, 0x72, 0xfc, 0xa2, 0x7a};
/* revoca_propria */
static const char ota_v_m10_testo[] =
	"formato=1\n"
	"prodotto=dreamware\n"
	"canale=stabile\n"
	"serie=12\n"
	"versione=0.3\n"
	"formato_dati=1\n"
	"data=2027-01-15\n"
	"tag=v0.3\n"
	"da_serie_minima=10\n"
	"firmware=3.60,3.65,3.68\n"
	"modelli=fat,slim\n"
	"chiave=b957ef2f090c50ec20d57148392cd96e9031392cc3797ceb4037439749aa359e\n"
	"file=dreamware eboot.bin 1693333 ec1336980e79beea0bf23c40dd3c8d6326b75e913886792f1200724b9e7a8fb2\n"
	"file=dreamware dwps.skprx 9216 ebfd07feb708e4a6fdf9d778c574190eea88e39fb76d578a722a72b25386a3a9\n"
	"file=dreamware dwboot.suprx 13568 cfffc0fbdde5e996feee99a6aa9b90c06cda40adacde9994f702f93292c7330a\n"
	"file=dreamware versione.txt 64 03370dd0297af4f939934c69e9e3fdfc26001018f85003be279d2c2b2a85d01c\n"
	"file=dreamware certs/psn-ca.pem 6011 4be64732938bc2796d54fbd4cc1324965f7e3a74fda4e0263c5bf808f3b50052\n"
	"file=dreamware fonts/IBMPlexSans.ttf 200284 7d8b8656ac20bd42b2d3c5e3f81d35d1b802e77aa0b6cda13cf0079c5bf622af\n"
	"file=dreamware licenses/THIRD_PARTY.md 9120 75936600a84e944085929ac9affe3fcb56070bd992c27d90d5336cfcdb7a4179\n"
	"file=dreamware licenses/LICENSE-Dreamware.txt 34523 e490d6cca0fcd38aa5282c5a4a2e8fe0891540057d1003bf5cb6f560bc231650\n"
	"file=aggiorna eboot.bin 421337 b78994c36ff4e12158fc0759bf1aede8f3a217d9c6144af9df5fa7cccad541d9\n"
	"file=aggiorna versione.txt 64 3529d1394e9959368f0b619df0f516ef787621a7aa183f2067979f622e8b9493\n"
	"file=aggiorna licenses/LICENSE-Dreamware.txt 34523 92a9acdf0b2a537de50c56b4798ddf2caba8dfaf981c2a93583f11ce142688dc\n"
	"nota_it=Tasto PS pi\303\271 reattivo.\n"
	"nota_en=Faster PS button.\n"
	"revoca=b957ef2f090c50ec20d57148392cd96e9031392cc3797ceb4037439749aa359e\n";
static const uint8_t ota_v_m10_firma[71] = {
	0x30, 0x45, 0x02, 0x20, 0x53, 0xe4, 0xa1, 0x74, 0x2e, 0x11, 0xc5, 0xc3,
	0x20, 0xe5, 0x7c, 0x77, 0x77, 0xa8, 0x70, 0x07, 0xd5, 0xfa, 0x6d, 0x3c,
	0xa7, 0xe1, 0x56, 0x81, 0x9e, 0x4f, 0x22, 0x7e, 0x84, 0xde, 0xa6, 0x08,
	0x02, 0x21, 0x00, 0xc1, 0xfa, 0x9f, 0xa2, 0xb1, 0x0d, 0x8c, 0x52, 0xbc,
	0xf6, 0xc3, 0x2e, 0x9a, 0x3a, 0x78, 0x57, 0x31, 0x6d, 0x67, 0x4a, 0x3a,
	0x57, 0x00, 0x94, 0x94, 0xe3, 0xd0, 0x20, 0x82, 0xfe, 0x21, 0x93};
/* prova_con_revoca */
static const char ota_v_m11_testo[] =
	"formato=1\n"
	"prodotto=dreamware\n"
	"canale=prova\n"
	"serie=12\n"
	"versione=0.3\n"
	"formato_dati=1\n"
	"data=2027-01-15\n"
	"tag=v0.3\n"
	"da_serie_minima=10\n"
	"firmware=3.60,3.65,3.68\n"
	"modelli=fat,slim\n"
	"chiave=1b612b5ce3e6c3e286c27be802db8bbe3eef339dd7565e0ee180e02e59155375\n"
	"file=dreamware eboot.bin 1693333 ec1336980e79beea0bf23c40dd3c8d6326b75e913886792f1200724b9e7a8fb2\n"
	"file=dreamware dwps.skprx 9216 ebfd07feb708e4a6fdf9d778c574190eea88e39fb76d578a722a72b25386a3a9\n"
	"file=dreamware dwboot.suprx 13568 cfffc0fbdde5e996feee99a6aa9b90c06cda40adacde9994f702f93292c7330a\n"
	"file=dreamware versione.txt 64 03370dd0297af4f939934c69e9e3fdfc26001018f85003be279d2c2b2a85d01c\n"
	"file=dreamware certs/psn-ca.pem 6011 4be64732938bc2796d54fbd4cc1324965f7e3a74fda4e0263c5bf808f3b50052\n"
	"file=dreamware fonts/IBMPlexSans.ttf 200284 7d8b8656ac20bd42b2d3c5e3f81d35d1b802e77aa0b6cda13cf0079c5bf622af\n"
	"file=dreamware licenses/THIRD_PARTY.md 9120 75936600a84e944085929ac9affe3fcb56070bd992c27d90d5336cfcdb7a4179\n"
	"file=dreamware licenses/LICENSE-Dreamware.txt 34523 e490d6cca0fcd38aa5282c5a4a2e8fe0891540057d1003bf5cb6f560bc231650\n"
	"file=aggiorna eboot.bin 421337 b78994c36ff4e12158fc0759bf1aede8f3a217d9c6144af9df5fa7cccad541d9\n"
	"file=aggiorna versione.txt 64 3529d1394e9959368f0b619df0f516ef787621a7aa183f2067979f622e8b9493\n"
	"file=aggiorna licenses/LICENSE-Dreamware.txt 34523 92a9acdf0b2a537de50c56b4798ddf2caba8dfaf981c2a93583f11ce142688dc\n"
	"file=dreamware otaprova.self 301234 22fb594f2dfea6936325f77a176d4bd4f110bd2e6b786aec02ba538d148e19e3\n"
	"nota_it=Tasto PS pi\303\271 reattivo.\n"
	"nota_en=Faster PS button.\n"
	"revoca=f6aabe54a840abef4534c6790335aa29d09bde5aa22bdb5f8597c6e9fc2e8652\n";
static const uint8_t ota_v_m11_firma[70] = {
	0x30, 0x44, 0x02, 0x20, 0x2a, 0x82, 0x61, 0x46, 0x62, 0x34, 0xd1, 0x59,
	0x75, 0x43, 0x57, 0xa4, 0xaa, 0xbc, 0xad, 0xc9, 0x28, 0xb9, 0x30, 0xaf,
	0x63, 0xb3, 0x00, 0xee, 0xb8, 0x76, 0x42, 0x27, 0xc2, 0xe3, 0xdb, 0x9a,
	0x02, 0x20, 0x22, 0x48, 0x7d, 0xd2, 0xf5, 0xa5, 0xbb, 0xb4, 0xcb, 0xa8,
	0xb0, 0x21, 0xdc, 0x6a, 0xd9, 0x33, 0xf2, 0x67, 0xa1, 0xd4, 0xb7, 0xb5,
	0x89, 0x60, 0x48, 0x32, 0xad, 0x2f, 0x5d, 0x47, 0x66, 0x3f};
/* riserva_revoca_principale */
static const char ota_v_m12_testo[] =
	"formato=1\n"
	"prodotto=dreamware\n"
	"canale=stabile\n"
	"serie=12\n"
	"versione=0.3\n"
	"formato_dati=1\n"
	"data=2027-01-15\n"
	"tag=v0.3\n"
	"da_serie_minima=10\n"
	"firmware=3.60,3.65,3.68\n"
	"modelli=fat,slim\n"
	"chiave=165dfc7e152c99eb414b546e19becb334ad0b20bfc30cc1fd53d06254b043ba0\n"
	"file=dreamware eboot.bin 1693333 ec1336980e79beea0bf23c40dd3c8d6326b75e913886792f1200724b9e7a8fb2\n"
	"file=dreamware dwps.skprx 9216 ebfd07feb708e4a6fdf9d778c574190eea88e39fb76d578a722a72b25386a3a9\n"
	"file=dreamware dwboot.suprx 13568 cfffc0fbdde5e996feee99a6aa9b90c06cda40adacde9994f702f93292c7330a\n"
	"file=dreamware versione.txt 64 03370dd0297af4f939934c69e9e3fdfc26001018f85003be279d2c2b2a85d01c\n"
	"file=dreamware certs/psn-ca.pem 6011 4be64732938bc2796d54fbd4cc1324965f7e3a74fda4e0263c5bf808f3b50052\n"
	"file=dreamware fonts/IBMPlexSans.ttf 200284 7d8b8656ac20bd42b2d3c5e3f81d35d1b802e77aa0b6cda13cf0079c5bf622af\n"
	"file=dreamware licenses/THIRD_PARTY.md 9120 75936600a84e944085929ac9affe3fcb56070bd992c27d90d5336cfcdb7a4179\n"
	"file=dreamware licenses/LICENSE-Dreamware.txt 34523 e490d6cca0fcd38aa5282c5a4a2e8fe0891540057d1003bf5cb6f560bc231650\n"
	"file=aggiorna eboot.bin 421337 b78994c36ff4e12158fc0759bf1aede8f3a217d9c6144af9df5fa7cccad541d9\n"
	"file=aggiorna versione.txt 64 3529d1394e9959368f0b619df0f516ef787621a7aa183f2067979f622e8b9493\n"
	"file=aggiorna licenses/LICENSE-Dreamware.txt 34523 92a9acdf0b2a537de50c56b4798ddf2caba8dfaf981c2a93583f11ce142688dc\n"
	"nota_it=Tasto PS pi\303\271 reattivo.\n"
	"nota_en=Faster PS button.\n"
	"revoca=b957ef2f090c50ec20d57148392cd96e9031392cc3797ceb4037439749aa359e\n";
static const uint8_t ota_v_m12_firma[71] = {
	0x30, 0x45, 0x02, 0x21, 0x00, 0xda, 0x37, 0x40, 0x9f, 0xba, 0x69, 0x81,
	0xd8, 0xc8, 0x18, 0x94, 0xc5, 0x0b, 0x48, 0x02, 0xd7, 0xa7, 0x30, 0x11,
	0x97, 0x67, 0xb4, 0x21, 0x44, 0x82, 0xa7, 0x93, 0xfd, 0x9b, 0xea, 0x01,
	0xbe, 0x02, 0x20, 0x34, 0xcd, 0xb8, 0x45, 0x83, 0x5a, 0x7a, 0x5b, 0x6c,
	0xd7, 0x47, 0x06, 0x99, 0x4e, 0xcb, 0x6b, 0x7c, 0xff, 0x29, 0x6b, 0xcf,
	0x62, 0xc9, 0x9f, 0x79, 0x34, 0xe1, 0x13, 0x74, 0x4b, 0xf9, 0x2d};
/* chiave_estranea */
static const char ota_v_m13_testo[] =
	"formato=1\n"
	"prodotto=dreamware\n"
	"canale=stabile\n"
	"serie=12\n"
	"versione=0.3\n"
	"formato_dati=1\n"
	"data=2027-01-15\n"
	"tag=v0.3\n"
	"da_serie_minima=10\n"
	"firmware=3.60,3.65,3.68\n"
	"modelli=fat,slim\n"
	"chiave=f6aabe54a840abef4534c6790335aa29d09bde5aa22bdb5f8597c6e9fc2e8652\n"
	"file=dreamware eboot.bin 1693333 ec1336980e79beea0bf23c40dd3c8d6326b75e913886792f1200724b9e7a8fb2\n"
	"file=dreamware dwps.skprx 9216 ebfd07feb708e4a6fdf9d778c574190eea88e39fb76d578a722a72b25386a3a9\n"
	"file=dreamware dwboot.suprx 13568 cfffc0fbdde5e996feee99a6aa9b90c06cda40adacde9994f702f93292c7330a\n"
	"file=dreamware versione.txt 64 03370dd0297af4f939934c69e9e3fdfc26001018f85003be279d2c2b2a85d01c\n"
	"file=dreamware certs/psn-ca.pem 6011 4be64732938bc2796d54fbd4cc1324965f7e3a74fda4e0263c5bf808f3b50052\n"
	"file=dreamware fonts/IBMPlexSans.ttf 200284 7d8b8656ac20bd42b2d3c5e3f81d35d1b802e77aa0b6cda13cf0079c5bf622af\n"
	"file=dreamware licenses/THIRD_PARTY.md 9120 75936600a84e944085929ac9affe3fcb56070bd992c27d90d5336cfcdb7a4179\n"
	"file=dreamware licenses/LICENSE-Dreamware.txt 34523 e490d6cca0fcd38aa5282c5a4a2e8fe0891540057d1003bf5cb6f560bc231650\n"
	"file=aggiorna eboot.bin 421337 b78994c36ff4e12158fc0759bf1aede8f3a217d9c6144af9df5fa7cccad541d9\n"
	"file=aggiorna versione.txt 64 3529d1394e9959368f0b619df0f516ef787621a7aa183f2067979f622e8b9493\n"
	"file=aggiorna licenses/LICENSE-Dreamware.txt 34523 92a9acdf0b2a537de50c56b4798ddf2caba8dfaf981c2a93583f11ce142688dc\n"
	"nota_it=Tasto PS pi\303\271 reattivo.\n"
	"nota_en=Faster PS button.\n";
static const uint8_t ota_v_m13_firma[71] = {
	0x30, 0x45, 0x02, 0x20, 0x75, 0x80, 0xc0, 0x9b, 0x8c, 0x92, 0x2c, 0x2c,
	0x9a, 0x29, 0x2a, 0x22, 0x81, 0x94, 0x21, 0x76, 0x54, 0xa6, 0x07, 0x28,
	0x02, 0x30, 0x28, 0x4c, 0x82, 0xd1, 0x97, 0x27, 0x98, 0x0a, 0x07, 0xa3,
	0x02, 0x21, 0x00, 0xe6, 0x7e, 0xb5, 0x64, 0x7c, 0x19, 0x2c, 0x5e, 0xd9,
	0x88, 0xb6, 0xb1, 0x66, 0x4f, 0x1f, 0xb2, 0xbd, 0xa2, 0xcc, 0x4f, 0xe3,
	0xa4, 0x2a, 0x37, 0xa8, 0x3a, 0x25, 0xe1, 0x98, 0xdf, 0x41, 0xf4};
/* firma_rs_grezza */
static const char ota_v_m14_testo[] =
	"formato=1\n"
	"prodotto=dreamware\n"
	"canale=stabile\n"
	"serie=12\n"
	"versione=0.3\n"
	"formato_dati=1\n"
	"data=2027-01-15\n"
	"tag=v0.3\n"
	"da_serie_minima=10\n"
	"firmware=3.60,3.65,3.68\n"
	"modelli=fat,slim\n"
	"chiave=b957ef2f090c50ec20d57148392cd96e9031392cc3797ceb4037439749aa359e\n"
	"file=dreamware eboot.bin 1693333 ec1336980e79beea0bf23c40dd3c8d6326b75e913886792f1200724b9e7a8fb2\n"
	"file=dreamware dwps.skprx 9216 ebfd07feb708e4a6fdf9d778c574190eea88e39fb76d578a722a72b25386a3a9\n"
	"file=dreamware dwboot.suprx 13568 cfffc0fbdde5e996feee99a6aa9b90c06cda40adacde9994f702f93292c7330a\n"
	"file=dreamware versione.txt 64 03370dd0297af4f939934c69e9e3fdfc26001018f85003be279d2c2b2a85d01c\n"
	"file=dreamware certs/psn-ca.pem 6011 4be64732938bc2796d54fbd4cc1324965f7e3a74fda4e0263c5bf808f3b50052\n"
	"file=dreamware fonts/IBMPlexSans.ttf 200284 7d8b8656ac20bd42b2d3c5e3f81d35d1b802e77aa0b6cda13cf0079c5bf622af\n"
	"file=dreamware licenses/THIRD_PARTY.md 9120 75936600a84e944085929ac9affe3fcb56070bd992c27d90d5336cfcdb7a4179\n"
	"file=dreamware licenses/LICENSE-Dreamware.txt 34523 e490d6cca0fcd38aa5282c5a4a2e8fe0891540057d1003bf5cb6f560bc231650\n"
	"file=aggiorna eboot.bin 421337 b78994c36ff4e12158fc0759bf1aede8f3a217d9c6144af9df5fa7cccad541d9\n"
	"file=aggiorna versione.txt 64 3529d1394e9959368f0b619df0f516ef787621a7aa183f2067979f622e8b9493\n"
	"file=aggiorna licenses/LICENSE-Dreamware.txt 34523 92a9acdf0b2a537de50c56b4798ddf2caba8dfaf981c2a93583f11ce142688dc\n"
	"nota_it=Tasto PS pi\303\271 reattivo.\n"
	"nota_en=Faster PS button.\n";
static const uint8_t ota_v_m14_firma[64] = {
	0x29, 0x6e, 0xd7, 0x93, 0x46, 0xe4, 0xc7, 0xf7, 0x3a, 0xc5, 0xc5, 0xce,
	0x52, 0x14, 0x37, 0x67, 0x0e, 0x86, 0xf5, 0x86, 0x9c, 0x00, 0x93, 0x07,
	0xd8, 0x1d, 0x01, 0xb5, 0x77, 0x88, 0x76, 0xae, 0xef, 0xbf, 0x00, 0xde,
	0x49, 0x45, 0x21, 0x0a, 0x60, 0x6d, 0x65, 0x14, 0xfd, 0x4a, 0x2b, 0x6d,
	0x1c, 0x02, 0x9e, 0xb6, 0x7b, 0x9e, 0x3f, 0xce, 0xd4, 0x43, 0x22, 0x66,
	0x9a, 0x9f, 0x71, 0x20};
/* otaprova_nel_canale_stabile */
static const char ota_v_m15_testo[] =
	"formato=1\n"
	"prodotto=dreamware\n"
	"canale=stabile\n"
	"serie=12\n"
	"versione=0.3\n"
	"formato_dati=1\n"
	"data=2027-01-15\n"
	"tag=v0.3\n"
	"da_serie_minima=10\n"
	"firmware=3.60,3.65,3.68\n"
	"modelli=fat,slim\n"
	"chiave=b957ef2f090c50ec20d57148392cd96e9031392cc3797ceb4037439749aa359e\n"
	"file=dreamware eboot.bin 1693333 ec1336980e79beea0bf23c40dd3c8d6326b75e913886792f1200724b9e7a8fb2\n"
	"file=dreamware dwps.skprx 9216 ebfd07feb708e4a6fdf9d778c574190eea88e39fb76d578a722a72b25386a3a9\n"
	"file=dreamware dwboot.suprx 13568 cfffc0fbdde5e996feee99a6aa9b90c06cda40adacde9994f702f93292c7330a\n"
	"file=dreamware versione.txt 64 03370dd0297af4f939934c69e9e3fdfc26001018f85003be279d2c2b2a85d01c\n"
	"file=dreamware certs/psn-ca.pem 6011 4be64732938bc2796d54fbd4cc1324965f7e3a74fda4e0263c5bf808f3b50052\n"
	"file=dreamware fonts/IBMPlexSans.ttf 200284 7d8b8656ac20bd42b2d3c5e3f81d35d1b802e77aa0b6cda13cf0079c5bf622af\n"
	"file=dreamware licenses/THIRD_PARTY.md 9120 75936600a84e944085929ac9affe3fcb56070bd992c27d90d5336cfcdb7a4179\n"
	"file=dreamware licenses/LICENSE-Dreamware.txt 34523 e490d6cca0fcd38aa5282c5a4a2e8fe0891540057d1003bf5cb6f560bc231650\n"
	"file=aggiorna eboot.bin 421337 b78994c36ff4e12158fc0759bf1aede8f3a217d9c6144af9df5fa7cccad541d9\n"
	"file=aggiorna versione.txt 64 3529d1394e9959368f0b619df0f516ef787621a7aa183f2067979f622e8b9493\n"
	"file=aggiorna licenses/LICENSE-Dreamware.txt 34523 92a9acdf0b2a537de50c56b4798ddf2caba8dfaf981c2a93583f11ce142688dc\n"
	"file=dreamware otaprova.self 301234 22fb594f2dfea6936325f77a176d4bd4f110bd2e6b786aec02ba538d148e19e3\n"
	"nota_it=Tasto PS pi\303\271 reattivo.\n"
	"nota_en=Faster PS button.\n";
static const uint8_t ota_v_m15_firma[71] = {
	0x30, 0x45, 0x02, 0x21, 0x00, 0xd0, 0x62, 0xe0, 0xa0, 0x5d, 0x5e, 0x92,
	0x78, 0x9a, 0x4a, 0x43, 0x79, 0xaf, 0xe8, 0x0b, 0x36, 0x3d, 0x46, 0x2f,
	0x07, 0x03, 0x63, 0xdd, 0x49, 0xd1, 0xaa, 0xce, 0x4c, 0x9a, 0xfb, 0x6c,
	0xc6, 0x02, 0x20, 0x7e, 0x3b, 0x78, 0x9e, 0xa7, 0xbc, 0x26, 0x8a, 0x22,
	0xf4, 0x7c, 0x02, 0x12, 0x0b, 0x00, 0x61, 0xd4, 0x6a, 0xc4, 0xbb, 0x35,
	0x83, 0x75, 0x60, 0xa4, 0xcb, 0xd1, 0xad, 0x06, 0x83, 0xcd, 0x26};
/* sconosciuta_psvita, sconosciuta_dwcli */
static const char ota_v_m16_testo[] =
	"formato=1\n"
	"prodotto=dreamware\n"
	"canale=stabile\n"
	"serie=12\n"
	"versione=0.3\n"
	"formato_dati=1\n"
	"data=2027-01-15\n"
	"tag=v0.3\n"
	"da_serie_minima=10\n"
	"firmware=3.60,3.65,3.68\n"
	"modelli=fat,slim\n"
	"chiave=b957ef2f090c50ec20d57148392cd96e9031392cc3797ceb4037439749aa359e\n"
	"file=dreamware eboot.bin 1693333 ec1336980e79beea0bf23c40dd3c8d6326b75e913886792f1200724b9e7a8fb2\n"
	"file=dreamware dwps.skprx 9216 ebfd07feb708e4a6fdf9d778c574190eea88e39fb76d578a722a72b25386a3a9\n"
	"file=dreamware dwboot.suprx 13568 cfffc0fbdde5e996feee99a6aa9b90c06cda40adacde9994f702f93292c7330a\n"
	"file=dreamware versione.txt 64 03370dd0297af4f939934c69e9e3fdfc26001018f85003be279d2c2b2a85d01c\n"
	"file=dreamware certs/psn-ca.pem 6011 4be64732938bc2796d54fbd4cc1324965f7e3a74fda4e0263c5bf808f3b50052\n"
	"file=dreamware fonts/IBMPlexSans.ttf 200284 7d8b8656ac20bd42b2d3c5e3f81d35d1b802e77aa0b6cda13cf0079c5bf622af\n"
	"file=dreamware licenses/THIRD_PARTY.md 9120 75936600a84e944085929ac9affe3fcb56070bd992c27d90d5336cfcdb7a4179\n"
	"file=dreamware licenses/LICENSE-Dreamware.txt 34523 e490d6cca0fcd38aa5282c5a4a2e8fe0891540057d1003bf5cb6f560bc231650\n"
	"file=aggiorna eboot.bin 421337 b78994c36ff4e12158fc0759bf1aede8f3a217d9c6144af9df5fa7cccad541d9\n"
	"file=aggiorna versione.txt 64 3529d1394e9959368f0b619df0f516ef787621a7aa183f2067979f622e8b9493\n"
	"file=aggiorna licenses/LICENSE-Dreamware.txt 34523 92a9acdf0b2a537de50c56b4798ddf2caba8dfaf981c2a93583f11ce142688dc\n"
	"nota_it=Tasto PS pi\303\271 reattivo.\n"
	"nota_en=Faster PS button.\n"
	"futuro=1\n";
static const uint8_t ota_v_m16_firma[71] = {
	0x30, 0x45, 0x02, 0x20, 0x5a, 0x41, 0x0a, 0x91, 0x59, 0x00, 0x7d, 0x19,
	0xc2, 0x63, 0x3a, 0x33, 0x67, 0xfe, 0x98, 0x7f, 0x06, 0xbb, 0x31, 0x4f,
	0xe7, 0x51, 0x0e, 0x0d, 0x5b, 0x87, 0xc5, 0x79, 0xd8, 0x7f, 0x31, 0xce,
	0x02, 0x21, 0x00, 0xac, 0xe6, 0x90, 0xaf, 0x16, 0x58, 0xf9, 0xe8, 0xfb,
	0x47, 0x8e, 0x5d, 0x01, 0xb9, 0x63, 0xfc, 0x40, 0x83, 0x9e, 0x47, 0x93,
	0x48, 0x05, 0x71, 0x2f, 0xfb, 0xc3, 0x15, 0x90, 0x49, 0x33, 0x7a};
/* riga_doppia_firmata */
static const char ota_v_m17_testo[] =
	"formato=1\n"
	"prodotto=dreamware\n"
	"canale=stabile\n"
	"serie=12\n"
	"versione=0.3\n"
	"formato_dati=1\n"
	"data=2027-01-15\n"
	"tag=v0.3\n"
	"da_serie_minima=10\n"
	"firmware=3.60,3.65,3.68\n"
	"modelli=fat,slim\n"
	"chiave=b957ef2f090c50ec20d57148392cd96e9031392cc3797ceb4037439749aa359e\n"
	"file=dreamware eboot.bin 1693333 ec1336980e79beea0bf23c40dd3c8d6326b75e913886792f1200724b9e7a8fb2\n"
	"file=dreamware dwps.skprx 9216 ebfd07feb708e4a6fdf9d778c574190eea88e39fb76d578a722a72b25386a3a9\n"
	"file=dreamware dwboot.suprx 13568 cfffc0fbdde5e996feee99a6aa9b90c06cda40adacde9994f702f93292c7330a\n"
	"file=dreamware versione.txt 64 03370dd0297af4f939934c69e9e3fdfc26001018f85003be279d2c2b2a85d01c\n"
	"file=dreamware certs/psn-ca.pem 6011 4be64732938bc2796d54fbd4cc1324965f7e3a74fda4e0263c5bf808f3b50052\n"
	"file=dreamware fonts/IBMPlexSans.ttf 200284 7d8b8656ac20bd42b2d3c5e3f81d35d1b802e77aa0b6cda13cf0079c5bf622af\n"
	"file=dreamware licenses/THIRD_PARTY.md 9120 75936600a84e944085929ac9affe3fcb56070bd992c27d90d5336cfcdb7a4179\n"
	"file=dreamware licenses/LICENSE-Dreamware.txt 34523 e490d6cca0fcd38aa5282c5a4a2e8fe0891540057d1003bf5cb6f560bc231650\n"
	"file=aggiorna eboot.bin 421337 b78994c36ff4e12158fc0759bf1aede8f3a217d9c6144af9df5fa7cccad541d9\n"
	"file=aggiorna versione.txt 64 3529d1394e9959368f0b619df0f516ef787621a7aa183f2067979f622e8b9493\n"
	"file=aggiorna licenses/LICENSE-Dreamware.txt 34523 92a9acdf0b2a537de50c56b4798ddf2caba8dfaf981c2a93583f11ce142688dc\n"
	"nota_it=Tasto PS pi\303\271 reattivo.\n"
	"nota_en=Faster PS button.\n"
	"serie=12\n";
static const uint8_t ota_v_m17_firma[72] = {
	0x30, 0x46, 0x02, 0x21, 0x00, 0xe8, 0xfd, 0x9c, 0x38, 0x37, 0xde, 0x82,
	0xe3, 0x8d, 0x7a, 0x2b, 0xf4, 0x63, 0xa7, 0xd1, 0xab, 0xd3, 0xe2, 0xc5,
	0x16, 0x12, 0x4c, 0xd2, 0xf4, 0x43, 0x07, 0xb0, 0xda, 0xac, 0x68, 0x74,
	0x53, 0x02, 0x21, 0x00, 0xe5, 0x5c, 0x0d, 0xfa, 0x0a, 0x2e, 0xca, 0x21,
	0x46, 0x11, 0xa4, 0x9e, 0xa2, 0x2b, 0x68, 0x95, 0x3d, 0x2f, 0xac, 0xe8,
	0x6f, 0xac, 0x11, 0xae, 0xb5, 0xd1, 0x94, 0x03, 0x63, 0xac, 0x20, 0x57};
/* crlf_firmato */
static const char ota_v_m18_testo[] =
	"formato=1\r\n"
	"prodotto=dreamware\r\n"
	"canale=stabile\r\n"
	"serie=12\r\n"
	"versione=0.3\r\n"
	"formato_dati=1\r\n"
	"data=2027-01-15\r\n"
	"tag=v0.3\r\n"
	"da_serie_minima=10\r\n"
	"firmware=3.60,3.65,3.68\r\n"
	"modelli=fat,slim\r\n"
	"chiave=b957ef2f090c50ec20d57148392cd96e9031392cc3797ceb4037439749aa359e\r\n"
	"file=dreamware eboot.bin 1693333 ec1336980e79beea0bf23c40dd3c8d6326b75e913886792f1200724b9e7a8fb2\r\n"
	"file=dreamware dwps.skprx 9216 ebfd07feb708e4a6fdf9d778c574190eea88e39fb76d578a722a72b25386a3a9\r\n"
	"file=dreamware dwboot.suprx 13568 cfffc0fbdde5e996feee99a6aa9b90c06cda40adacde9994f702f93292c7330a\r\n"
	"file=dreamware versione.txt 64 03370dd0297af4f939934c69e9e3fdfc26001018f85003be279d2c2b2a85d01c\r\n"
	"file=dreamware certs/psn-ca.pem 6011 4be64732938bc2796d54fbd4cc1324965f7e3a74fda4e0263c5bf808f3b50052\r\n"
	"file=dreamware fonts/IBMPlexSans.ttf 200284 7d8b8656ac20bd42b2d3c5e3f81d35d1b802e77aa0b6cda13cf0079c5bf622af\r\n"
	"file=dreamware licenses/THIRD_PARTY.md 9120 75936600a84e944085929ac9affe3fcb56070bd992c27d90d5336cfcdb7a4179\r\n"
	"file=dreamware licenses/LICENSE-Dreamware.txt 34523 e490d6cca0fcd38aa5282c5a4a2e8fe0891540057d1003bf5cb6f560bc231650\r\n"
	"file=aggiorna eboot.bin 421337 b78994c36ff4e12158fc0759bf1aede8f3a217d9c6144af9df5fa7cccad541d9\r\n"
	"file=aggiorna versione.txt 64 3529d1394e9959368f0b619df0f516ef787621a7aa183f2067979f622e8b9493\r\n"
	"file=aggiorna licenses/LICENSE-Dreamware.txt 34523 92a9acdf0b2a537de50c56b4798ddf2caba8dfaf981c2a93583f11ce142688dc\r\n"
	"nota_it=Tasto PS pi\303\271 reattivo.\r\n"
	"nota_en=Faster PS button.\r\n";
static const uint8_t ota_v_m18_firma[70] = {
	0x30, 0x44, 0x02, 0x20, 0x1b, 0xa2, 0x8d, 0xcf, 0xd2, 0xb1, 0xaa, 0x35,
	0xa2, 0x74, 0xec, 0x60, 0x08, 0x40, 0x95, 0x27, 0xc7, 0x53, 0x87, 0x9e,
	0x9e, 0x3a, 0x53, 0xfc, 0x6a, 0x68, 0xbb, 0x90, 0x2b, 0x36, 0xaf, 0x19,
	0x02, 0x20, 0x4e, 0xdc, 0xd3, 0x9c, 0x2a, 0x82, 0x99, 0x1a, 0x6c, 0x4f,
	0x30, 0x81, 0x07, 0x1f, 0xaa, 0x9e, 0x52, 0xde, 0xb3, 0xb0, 0xfc, 0x7b,
	0xa0, 0xbc, 0xee, 0x10, 0x32, 0x3d, 0xf2, 0x86, 0xe5, 0x70};
/* firmware_senza_365 */
static const char ota_v_m19_testo[] =
	"formato=1\n"
	"prodotto=dreamware\n"
	"canale=stabile\n"
	"serie=12\n"
	"versione=0.3\n"
	"formato_dati=1\n"
	"data=2027-01-15\n"
	"tag=v0.3\n"
	"da_serie_minima=10\n"
	"firmware=3.60,3.68\n"
	"modelli=fat,slim\n"
	"chiave=b957ef2f090c50ec20d57148392cd96e9031392cc3797ceb4037439749aa359e\n"
	"file=dreamware eboot.bin 1693333 ec1336980e79beea0bf23c40dd3c8d6326b75e913886792f1200724b9e7a8fb2\n"
	"file=dreamware dwps.skprx 9216 ebfd07feb708e4a6fdf9d778c574190eea88e39fb76d578a722a72b25386a3a9\n"
	"file=dreamware dwboot.suprx 13568 cfffc0fbdde5e996feee99a6aa9b90c06cda40adacde9994f702f93292c7330a\n"
	"file=dreamware versione.txt 64 03370dd0297af4f939934c69e9e3fdfc26001018f85003be279d2c2b2a85d01c\n"
	"file=dreamware certs/psn-ca.pem 6011 4be64732938bc2796d54fbd4cc1324965f7e3a74fda4e0263c5bf808f3b50052\n"
	"file=dreamware fonts/IBMPlexSans.ttf 200284 7d8b8656ac20bd42b2d3c5e3f81d35d1b802e77aa0b6cda13cf0079c5bf622af\n"
	"file=dreamware licenses/THIRD_PARTY.md 9120 75936600a84e944085929ac9affe3fcb56070bd992c27d90d5336cfcdb7a4179\n"
	"file=dreamware licenses/LICENSE-Dreamware.txt 34523 e490d6cca0fcd38aa5282c5a4a2e8fe0891540057d1003bf5cb6f560bc231650\n"
	"file=aggiorna eboot.bin 421337 b78994c36ff4e12158fc0759bf1aede8f3a217d9c6144af9df5fa7cccad541d9\n"
	"file=aggiorna versione.txt 64 3529d1394e9959368f0b619df0f516ef787621a7aa183f2067979f622e8b9493\n"
	"file=aggiorna licenses/LICENSE-Dreamware.txt 34523 92a9acdf0b2a537de50c56b4798ddf2caba8dfaf981c2a93583f11ce142688dc\n"
	"nota_it=Tasto PS pi\303\271 reattivo.\n"
	"nota_en=Faster PS button.\n";
static const uint8_t ota_v_m19_firma[70] = {
	0x30, 0x44, 0x02, 0x20, 0x1d, 0x13, 0xfc, 0x00, 0x05, 0x16, 0x7b, 0x84,
	0x88, 0xf8, 0x95, 0xbb, 0xba, 0x88, 0x36, 0x2a, 0x43, 0xf1, 0xd9, 0x22,
	0xc8, 0xfa, 0xb1, 0x3f, 0x8e, 0xbb, 0x2e, 0x3a, 0x2d, 0x50, 0xa2, 0x00,
	0x02, 0x20, 0x7b, 0xba, 0xee, 0x85, 0x32, 0xa0, 0x48, 0x3c, 0xf5, 0xcb,
	0x56, 0x57, 0xc6, 0x52, 0x30, 0x96, 0x1b, 0x44, 0x56, 0x0f, 0x30, 0x7f,
	0x73, 0x81, 0xbf, 0xfe, 0xd4, 0xa2, 0x9e, 0x83, 0x86, 0xb6};
/* maiuscole_firmato */
static const char ota_v_m20_testo[] =
	"formato=1\n"
	"prodotto=dreamware\n"
	"canale=stabile\n"
	"serie=12\n"
	"versione=0.3\n"
	"formato_dati=1\n"
	"data=2027-01-15\n"
	"tag=v0.3\n"
	"da_serie_minima=10\n"
	"firmware=3.60,3.65,3.68\n"
	"modelli=fat,slim\n"
	"chiave=b957ef2f090c50ec20d57148392cd96e9031392cc3797ceb4037439749aa359e\n"
	"file=dreamware eboot.bin 1693333 ec1336980e79beea0bf23c40dd3c8d6326b75e913886792f1200724b9e7a8fb2\n"
	"file=dreamware dwps.skprx 9216 ebfd07feb708e4a6fdf9d778c574190eea88e39fb76d578a722a72b25386a3a9\n"
	"file=dreamware dwboot.suprx 13568 cfffc0fbdde5e996feee99a6aa9b90c06cda40adacde9994f702f93292c7330a\n"
	"file=dreamware versione.txt 64 03370dd0297af4f939934c69e9e3fdfc26001018f85003be279d2c2b2a85d01c\n"
	"file=dreamware certs/psn-ca.pem 6011 4be64732938bc2796d54fbd4cc1324965f7e3a74fda4e0263c5bf808f3b50052\n"
	"file=dreamware fonts/IBMPlexSans.ttf 200284 7d8b8656ac20bd42b2d3c5e3f81d35d1b802e77aa0b6cda13cf0079c5bf622af\n"
	"file=dreamware licenses/THIRD_PARTY.md 9120 75936600a84e944085929ac9affe3fcb56070bd992c27d90d5336cfcdb7a4179\n"
	"file=dreamware licenses/LICENSE-Dreamware.txt 34523 e490d6cca0fcd38aa5282c5a4a2e8fe0891540057d1003bf5cb6f560bc231650\n"
	"file=aggiorna eboot.bin 421337 b78994c36ff4e12158fc0759bf1aede8f3a217d9c6144af9df5fa7cccad541d9\n"
	"file=aggiorna versione.txt 64 3529d1394e9959368f0b619df0f516ef787621a7aa183f2067979f622e8b9493\n"
	"file=aggiorna licenses/LICENSE-Dreamware.txt 34523 92a9acdf0b2a537de50c56b4798ddf2caba8dfaf981c2a93583f11ce142688dc\n"
	"file=dreamware EBOOT.BIN 10 5852207679764e58c330c8450d8b38bc2ab6b565cf0a64343d108aafb931d19c\n"
	"nota_it=Tasto PS pi\303\271 reattivo.\n"
	"nota_en=Faster PS button.\n";
static const uint8_t ota_v_m20_firma[71] = {
	0x30, 0x45, 0x02, 0x20, 0x2c, 0x1b, 0x59, 0x4c, 0x27, 0x02, 0xaf, 0xac,
	0xe5, 0x6b, 0x1e, 0xf4, 0x8d, 0x16, 0x38, 0xba, 0x42, 0x74, 0xb2, 0x46,
	0x5d, 0xad, 0xbb, 0x76, 0xe1, 0x8d, 0x6b, 0x52, 0x28, 0xa2, 0x87, 0x6f,
	0x02, 0x21, 0x00, 0xdb, 0x45, 0x4d, 0x91, 0xc3, 0xe2, 0x79, 0xd1, 0xb5,
	0xcf, 0x3c, 0xb6, 0x5d, 0x7f, 0x4c, 0x67, 0x48, 0x9f, 0x73, 0x3d, 0xb7,
	0x22, 0x84, 0xc4, 0x52, 0x0a, 0xd9, 0xe2, 0xe3, 0x14, 0xe1, 0xdd};

static const ota_v_manifesto ota_v_manifesti[] = {
	{"stabile_principale", ota_v_m0_testo, sizeof(ota_v_m0_testo) - 1, ota_v_m0_firma, sizeof(ota_v_m0_firma),
	 10, 10, 10, 0, 1, 0, -1, DW_OTA_OK, OTA_V_PRINCIPALE, 0},
	{"stabile_principale_pubblica", ota_v_m0_testo, sizeof(ota_v_m0_testo) - 1, ota_v_m0_firma, sizeof(ota_v_m0_firma),
	 10, 10, 10, 0, 0, 0, -1, DW_OTA_OK, OTA_V_PRINCIPALE, 0},
	{"stabile_riserva", ota_v_m1_testo, sizeof(ota_v_m1_testo) - 1, ota_v_m1_firma, sizeof(ota_v_m1_firma),
	 10, 10, 10, 0, 1, 0, -1, DW_OTA_OK, OTA_V_RISERVA, 0},
	{"serie_uguale_installata", ota_v_m0_testo, sizeof(ota_v_m0_testo) - 1, ota_v_m0_firma, sizeof(ota_v_m0_firma),
	 12, 10, 10, 0, 1, 0, -1, DW_OTA_RIFIUTO_SERIE, -1, 0},
	{"serie_sotto_vista", ota_v_m0_testo, sizeof(ota_v_m0_testo) - 1, ota_v_m0_firma, sizeof(ota_v_m0_firma),
	 10, 13, 10, 0, 1, 0, -1, DW_OTA_RIFIUTO_SERIE, -1, 0},
	{"serie_uguale_vista", ota_v_m0_testo, sizeof(ota_v_m0_testo) - 1, ota_v_m0_firma, sizeof(ota_v_m0_firma),
	 10, 12, 10, 0, 1, 0, -1, DW_OTA_OK, OTA_V_PRINCIPALE, 0},
	{"vista_altro_canale", ota_v_m0_testo, sizeof(ota_v_m0_testo) - 1, ota_v_m0_firma, sizeof(ota_v_m0_firma),
	 10, 10, 500, 0, 1, 0, -1, DW_OTA_OK, OTA_V_PRINCIPALE, 0},
	{"salto_oltre_tetto", ota_v_m2_testo, sizeof(ota_v_m2_testo) - 1, ota_v_m2_firma, sizeof(ota_v_m2_firma),
	 4, 4, 4, 0, 1, 0, -1, DW_OTA_RIFIUTO_SERIE, -1, 0},
	{"salto_al_tetto", ota_v_m2_testo, sizeof(ota_v_m2_testo) - 1, ota_v_m2_firma, sizeof(ota_v_m2_firma),
	 5, 5, 5, 0, 1, 0, -1, DW_OTA_OK, OTA_V_PRINCIPALE, 0},
	{"da_serie_minima_oltre", ota_v_m3_testo, sizeof(ota_v_m3_testo) - 1, ota_v_m3_firma, sizeof(ota_v_m3_firma),
	 10, 10, 10, 0, 1, 0, -1, DW_OTA_RIFIUTO_COMPATIBILE, -1, 0},
	{"modello_slim_escluso", ota_v_m4_testo, sizeof(ota_v_m4_testo) - 1, ota_v_m4_firma, sizeof(ota_v_m4_firma),
	 10, 10, 10, 2, 1, 0, -1, DW_OTA_RIFIUTO_COMPATIBILE, -1, 0},
	{"modello_fat", ota_v_m4_testo, sizeof(ota_v_m4_testo) - 1, ota_v_m4_firma, sizeof(ota_v_m4_firma),
	 10, 10, 10, 1, 1, 0, -1, DW_OTA_OK, OTA_V_PRINCIPALE, 0},
	{"modello_ignoto", ota_v_m4_testo, sizeof(ota_v_m4_testo) - 1, ota_v_m4_firma, sizeof(ota_v_m4_firma),
	 10, 10, 10, 0, 1, 0, -1, DW_OTA_OK, OTA_V_PRINCIPALE, 0},
	{"installata_ritirata", ota_v_m5_testo, sizeof(ota_v_m5_testo) - 1, ota_v_m5_firma, sizeof(ota_v_m5_firma),
	 10, 10, 10, 0, 1, 0, -1, DW_OTA_OK, OTA_V_PRINCIPALE, 1},
	{"installata_non_ritirata", ota_v_m5_testo, sizeof(ota_v_m5_testo) - 1, ota_v_m5_firma, sizeof(ota_v_m5_firma),
	 11, 11, 11, 0, 1, 0, -1, DW_OTA_OK, OTA_V_PRINCIPALE, 0},
	{"chiave_diversa", ota_v_m6_testo, sizeof(ota_v_m6_testo) - 1, ota_v_m6_firma, sizeof(ota_v_m6_firma),
	 10, 10, 10, 0, 1, 0, -1, DW_OTA_RIFIUTO_CHIAVE, -1, 0},
	{"stabile_con_chiave_prova", ota_v_m7_testo, sizeof(ota_v_m7_testo) - 1, ota_v_m7_firma, sizeof(ota_v_m7_firma),
	 10, 10, 10, 0, 1, 0, -1, DW_OTA_RIFIUTO_CANALE, -1, 0},
	{"prova_con_principale", ota_v_m8_testo, sizeof(ota_v_m8_testo) - 1, ota_v_m8_firma, sizeof(ota_v_m8_firma),
	 10, 10, 10, 0, 1, 0, -1, DW_OTA_RIFIUTO_CANALE, -1, 0},
	{"prova_sviluppo", ota_v_m9_testo, sizeof(ota_v_m9_testo) - 1, ota_v_m9_firma, sizeof(ota_v_m9_firma),
	 10, 10, 10, 0, 1, 0, -1, DW_OTA_OK, OTA_V_PROVA, 0},
	{"prova_build_pubblica", ota_v_m9_testo, sizeof(ota_v_m9_testo) - 1, ota_v_m9_firma, sizeof(ota_v_m9_firma),
	 10, 10, 10, 0, 0, 0, -1, DW_OTA_RIFIUTO_FIRMA, -1, 0},
	{"revoca_propria", ota_v_m10_testo, sizeof(ota_v_m10_testo) - 1, ota_v_m10_firma, sizeof(ota_v_m10_firma),
	 10, 10, 10, 0, 1, 0, -1, DW_OTA_RIFIUTO_REVOCA, -1, 0},
	{"prova_con_revoca", ota_v_m11_testo, sizeof(ota_v_m11_testo) - 1, ota_v_m11_firma, sizeof(ota_v_m11_firma),
	 10, 10, 10, 0, 1, 0, -1, DW_OTA_RIFIUTO_REVOCA, -1, 0},
	{"riserva_revoca_principale", ota_v_m12_testo, sizeof(ota_v_m12_testo) - 1, ota_v_m12_firma, sizeof(ota_v_m12_firma),
	 10, 10, 10, 0, 1, 0, -1, DW_OTA_OK, OTA_V_RISERVA, 0},
	{"principale_revocata", ota_v_m0_testo, sizeof(ota_v_m0_testo) - 1, ota_v_m0_firma, sizeof(ota_v_m0_firma),
	 10, 10, 10, 0, 1, 0, OTA_V_PRINCIPALE, DW_OTA_RIFIUTO_REVOCA, -1, 0},
	{"riserva_con_principale_revocata", ota_v_m1_testo, sizeof(ota_v_m1_testo) - 1, ota_v_m1_firma, sizeof(ota_v_m1_firma),
	 10, 10, 10, 0, 1, 0, OTA_V_PRINCIPALE, DW_OTA_OK, OTA_V_RISERVA, 0},
	{"chiave_estranea", ota_v_m13_testo, sizeof(ota_v_m13_testo) - 1, ota_v_m13_firma, sizeof(ota_v_m13_firma),
	 10, 10, 10, 0, 1, 0, -1, DW_OTA_RIFIUTO_FIRMA, -1, 0},
	{"firma_rs_grezza", ota_v_m14_testo, sizeof(ota_v_m14_testo) - 1, ota_v_m14_firma, sizeof(ota_v_m14_firma),
	 10, 10, 10, 0, 1, 0, -1, DW_OTA_RIFIUTO_FIRMA, -1, 0},
	{"otaprova_nel_canale_stabile", ota_v_m15_testo, sizeof(ota_v_m15_testo) - 1, ota_v_m15_firma, sizeof(ota_v_m15_firma),
	 10, 10, 10, 0, 1, 0, -1, DW_OTA_RIFIUTO_FORMATO, -1, 0},
	{"sconosciuta_psvita", ota_v_m16_testo, sizeof(ota_v_m16_testo) - 1, ota_v_m16_firma, sizeof(ota_v_m16_firma),
	 10, 10, 10, 0, 1, 0, -1, DW_OTA_OK, OTA_V_PRINCIPALE, 0},
	{"sconosciuta_dwcli", ota_v_m16_testo, sizeof(ota_v_m16_testo) - 1, ota_v_m16_firma, sizeof(ota_v_m16_firma),
	 10, 10, 10, 0, 1, 1, -1, DW_OTA_RIFIUTO_FORMATO, -1, 0},
	{"riga_doppia_firmata", ota_v_m17_testo, sizeof(ota_v_m17_testo) - 1, ota_v_m17_firma, sizeof(ota_v_m17_firma),
	 10, 10, 10, 0, 1, 0, -1, DW_OTA_RIFIUTO_FORMATO, -1, 0},
	{"crlf_firmato", ota_v_m18_testo, sizeof(ota_v_m18_testo) - 1, ota_v_m18_firma, sizeof(ota_v_m18_firma),
	 10, 10, 10, 0, 1, 0, -1, DW_OTA_RIFIUTO_FORMATO, -1, 0},
	{"firmware_senza_365", ota_v_m19_testo, sizeof(ota_v_m19_testo) - 1, ota_v_m19_firma, sizeof(ota_v_m19_firma),
	 10, 10, 10, 0, 1, 0, -1, DW_OTA_RIFIUTO_FORMATO, -1, 0},
	{"maiuscole_firmato", ota_v_m20_testo, sizeof(ota_v_m20_testo) - 1, ota_v_m20_firma, sizeof(ota_v_m20_firma),
	 10, 10, 10, 0, 1, 0, -1, DW_OTA_RIFIUTO_FORMATO, -1, 0},
};

#endif /* DW_VECTORS_OTA_H */
