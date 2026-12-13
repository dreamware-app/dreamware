/* SPDX-License-Identifier: AGPL-3.0-or-later
 * Test degli aggiornamenti OTA, tappa 2 (core/src/ota_manifesto.c, ota_chiavi.c, crypto.c):
 * SHA-256, ECDSA P-256 con i controlli esatti, manifesto (tutte le regole della specifica),
 * verifica nell'ordine a)-i), stato salvato, versione.txt, chiavi compilate e PEM.
 * I vettori firmati vengono da scripts/gen-ota-vectors.js (vectors_ota.h); i casi negativi che non
 * hanno bisogno di una firma nuova sono creati qui, in C.
 */
#include "dw/crypto.h"
#include "dw/ota_manifesto.h"
#include "dwtest.h"
#include "ota_vettori_esegui.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define HEX_A "00112233445566778899aabbccddeeff00112233445566778899aabbccddeeff"
#define HEX_B "0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef"
#define HEX_C "fedcba9876543210fedcba9876543210fedcba9876543210fedcba9876543210"

/* Manifesto di base (valori finti, ordine canonico di dw_ota_manifesto_scrivi). */
static const char BASE[] = "formato=1\n"
                           "prodotto=dreamware\n"
                           "canale=stabile\n"
                           "serie=12\n"
                           "versione=0.3\n"
                           "formato_dati=1\n"
                           "data=2027-01-15\n"
                           "tag=v0.3\n"
                           "da_serie_minima=10\n"
                           "firmware=3.60,3.65\n"
                           "modelli=fat,slim\n"
                           "chiave=" HEX_A "\n"
                           "file=dreamware eboot.bin 1693333 " HEX_B "\n"
                           "file=dreamware dwps.skprx 9216 " HEX_B "\n"
                           "file=dreamware dwboot.suprx 13568 " HEX_B "\n"
                           "file=dreamware versione.txt 64 " HEX_B "\n"
                           "file=dreamware licenses/THIRD_PARTY.md 9120 " HEX_B "\n"
                           "file=aggiorna eboot.bin 421337 " HEX_B "\n"
                           "file=aggiorna versione.txt 64 " HEX_B "\n"
                           "nota_it=Tasto PS più reattivo.\n"
                           "nota_en=Faster PS button.\n"
                           "ritirate=11\n"
                           "revoca=" HEX_C "\n";

static dw_ota_manifesto M;
static char mot[256];
static char buf[24000];

/* BASE con la prima occorrenza di vecchio sostituita da nuovo, in buf; 0 se vecchio non c'è */
static size_t variante(const char *vecchio, const char *nuovo)
{
	const char *p = strstr(BASE, vecchio);
	buf[0] = '\0';
	if (!p)
		return 0;
	size_t a = (size_t)(p - BASE);
	memcpy(buf, BASE, a);
	snprintf(buf + a, sizeof(buf) - a, "%s%s", nuovo, p + strlen(vecchio));
	return strlen(buf);
}

static bool analizza(const char *t, size_t n, bool rigido)
{
	return dw_ota_manifesto_analizza((const uint8_t *)t, n, rigido, &M, mot, sizeof(mot));
}

/* la variante passa / è rifiutata (modo dwcli, chiavi sconosciute = errore) */
#define ACCETTA(v, n) CHECK(variante(v, n) > 0 && analizza(buf, strlen(buf), true))
#define RIFIUTA(v, n) CHECK(variante(v, n) > 0 && !analizza(buf, strlen(buf), true))

TEST(test_ota_sha256)
{
	static const char *ABC = "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad";
	static const char *VUOTO = "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855";
	uint8_t h[32], g[32];
	char hex[65];
	CHECK(dw_sha256("abc", 3, h) == DW_OK);
	dw_hex_encode(h, 32, hex, sizeof(hex));
	CHECK_STR(hex, ABC);
	CHECK(dw_sha256(NULL, 0, h) == DW_OK);
	dw_hex_encode(h, 32, hex, sizeof(hex));
	CHECK_STR(hex, VUOTO);
	/* a pezzi = in un colpo solo, con pezzi di misure strane */
	static uint8_t dati[5000];
	for (size_t i = 0; i < sizeof(dati); i++)
		dati[i] = (uint8_t)(i * 31 + 7);
	CHECK(dw_sha256(dati, sizeof(dati), h) == DW_OK);
	dw_sha256_ctx c;
	CHECK(dw_sha256_init(&c) == DW_OK);
	size_t pos = 0, passo = 1;
	while (pos < sizeof(dati)) {
		size_t n = sizeof(dati) - pos < passo ? sizeof(dati) - pos : passo;
		CHECK(dw_sha256_update(&c, dati + pos, n) == DW_OK);
		pos += n;
		passo = passo * 3 + 1;
	}
	CHECK(dw_sha256_finish(&c, g) == DW_OK);
	CHECK(memcmp(h, g, 32) == 0);
	CHECK(dw_sha256(NULL, 1, h) == DW_ERR_INVALID);
}

TEST(test_ota_ecdsa)
{
	const ota_v_firma *f = &ota_v_firme[0]; /* p256_valida */
	const ota_v_chiave *k = &ota_v_chiavi[OTA_V_PRINCIPALE];
	uint8_t h[32], sig[80], key[100];
	CHECK(strcmp(f->nome, "p256_valida") == 0);
	CHECK(dw_sha256(f->msg, f->msg_len, h) == DW_OK);
	CHECK(dw_ecdsa_p256_verify(k->der, k->len, h, f->firma, f->firma_len) == DW_OK);

	/* un bit cambiato nella firma, nell'impronta */
	memcpy(sig, f->firma, f->firma_len);
	sig[f->firma_len - 1] ^= 0x01;
	CHECK(dw_ecdsa_p256_verify(k->der, k->len, h, sig, f->firma_len) == DW_ERR_CRYPTO);
	h[0] ^= 0x80;
	CHECK(dw_ecdsa_p256_verify(k->der, k->len, h, f->firma, f->firma_len) == DW_ERR_CRYPTO);
	h[0] ^= 0x80;
	/* un byte in coda alla firma, firma troncata, lunghezza esterna sbagliata */
	memcpy(sig, f->firma, f->firma_len);
	sig[f->firma_len] = 0x00;
	CHECK(dw_ecdsa_p256_verify(k->der, k->len, h, sig, f->firma_len + 1) == DW_ERR_CRYPTO);
	CHECK(dw_ecdsa_p256_verify(k->der, k->len, h, f->firma, f->firma_len - 1) == DW_ERR_CRYPTO);
	sig[1] = (uint8_t)(sig[1] + 1);
	CHECK(dw_ecdsa_p256_verify(k->der, k->len, h, sig, f->firma_len + 1) == DW_ERR_CRYPTO);
	/* intero non minimo: uno zero in più davanti a r (stessa firma, altri byte) */
	{
		size_t lr = f->firma[3];
		size_t n = 0;
		sig[n++] = 0x30;
		sig[n++] = (uint8_t)(f->firma[1] + 1);
		sig[n++] = 0x02;
		sig[n++] = (uint8_t)(lr + 1);
		sig[n++] = 0x00;
		memcpy(sig + n, f->firma + 4, f->firma_len - 4);
		n += f->firma_len - 4;
		CHECK(n == f->firma_len + 1u);
		CHECK(dw_ecdsa_p256_verify(k->der, k->len, h, sig, n) == DW_ERR_CRYPTO);
	}
	/* misure fuori dai limiti */
	CHECK(dw_ecdsa_p256_verify(k->der, k->len, h, f->firma, 0) == DW_ERR_CRYPTO);
	CHECK(dw_ecdsa_p256_verify(k->der, k->len, h, NULL, 0) == DW_ERR_CRYPTO);
	memset(sig, 0, sizeof(sig));
	CHECK(dw_ecdsa_p256_verify(k->der, k->len, h, sig, 73) == DW_ERR_CRYPTO);

	/* chiave: un byte in coda, troncata, curva sbagliata (secp256k1), assente */
	memcpy(key, k->der, k->len);
	key[k->len] = 0x00;
	CHECK(dw_p256_spki_check(k->der, k->len) == DW_OK);
	CHECK(dw_p256_spki_check(key, k->len + 1) == DW_ERR_INVALID);
	CHECK(dw_p256_spki_check(k->der, k->len - 1) == DW_ERR_INVALID);
	CHECK(dw_ecdsa_p256_verify(key, k->len + 1, h, f->firma, f->firma_len) == DW_ERR_INVALID);
	CHECK(dw_p256_spki_check(ota_v_chiavi[OTA_V_K1].der, ota_v_chiavi[OTA_V_K1].len) == DW_ERR_INVALID);
	CHECK(dw_p256_spki_check(NULL, 91) == DW_ERR_INVALID);
	/* un punto cambiato: non sta sulla curva */
	memcpy(key, k->der, k->len);
	key[k->len - 1] ^= 0x01;
	CHECK(dw_p256_spki_check(key, k->len) == DW_ERR_INVALID);

	/* impronta = SHA-256 del DER, uguale a quella calcolata da node */
	uint8_t imp[32];
	char hex[65];
	CHECK(dw_spki_fingerprint(k->der, k->len, imp) == DW_OK);
	dw_hex_encode(imp, 32, hex, sizeof(hex));
	CHECK_STR(hex, k->impronta);
	CHECK(dw_spki_fingerprint(ota_v_chiavi[OTA_V_K1].der, ota_v_chiavi[OTA_V_K1].len, imp) == DW_ERR_INVALID);
}

static void riga_test(void *ctx, const char *gruppo, const char *nome, bool uguale, const char *dettaglio)
{
	(void)ctx;
	if (!uguale)
		fprintf(stderr, "  vettore %s %s: %s\n", gruppo, nome, dettaglio);
	CHECK(uguale);
}

TEST(test_ota_vettori)
{
	CHECK(ota_vettori_esegui(&M, riga_test, NULL, NULL) == 0);
}

TEST(test_ota_analisi)
{
	/* la base passa, con tutti i campi letti */
	CHECK(analizza(BASE, strlen(BASE), true));
	CHECK(M.canale == DW_OTA_CANALE_STABILE && M.serie == 12 && M.formato_dati == 1 && M.da_serie_minima == 10);
	CHECK_STR(M.versione, "0.3");
	CHECK_STR(M.data, "2027-01-15");
	CHECK_STR(M.tag, "v0.3");
	CHECK(M.n_firmware == 2 && M.firmware[0] == 360 && M.firmware[1] == 365);
	CHECK(M.modelli == (DW_OTA_MODELLO_FAT | DW_OTA_MODELLO_SLIM));
	CHECK(M.chiave[0] == 0x00 && M.chiave[1] == 0x11 && M.chiave[31] == 0xff);
	CHECK(M.n_file == 7 && M.byte_totali == 1693333u + 9216 + 13568 + 64 + 9120 + 421337 + 64);
	CHECK(M.file[4].app == DW_OTA_APP_DREAMWARE && strcmp(M.file[4].nome, "licenses/THIRD_PARTY.md") == 0);
	CHECK(M.file[5].app == DW_OTA_APP_AGGIORNA && M.file[5].byte == 421337 && M.file[5].sha256[0] == 0x01);
	CHECK(M.n_nota_it == 1 && strcmp(M.nota_it[0], "Tasto PS più reattivo.") == 0);
	CHECK(M.n_nota_en == 1 && strcmp(M.nota_en[0], "Faster PS button.") == 0);
	CHECK(M.ha_ritirate && M.n_ritirate == 1 && M.ritirate[0] == 11);
	CHECK(M.n_revoca == 1 && M.revoca[0][0] == 0xfe);
	CHECK(M.sconosciute == 0);
	CHECK(dw_ota_manifesto_file(&M, DW_OTA_APP_AGGIORNA, "versione.txt") != NULL);
	CHECK(dw_ota_manifesto_file(&M, DW_OTA_APP_AGGIORNA, "dwps.skprx") == NULL);

	/* tutto il file: misura, ultimo a capo, CR, BOM, NUL, TAB */
	CHECK(!analizza(BASE, 0, true));
	CHECK(!analizza(BASE, strlen(BASE) - 1, true));
	RIFIUTA("serie=12\n", "serie=12\r\n");
	snprintf(buf, sizeof(buf), "\xef\xbb\xbf%s", BASE);
	CHECK(!analizza(buf, strlen(buf), true));
	memcpy(buf, BASE, sizeof(BASE));
	buf[40] = '\0';
	CHECK(!analizza(buf, strlen(BASE), true));
	RIFIUTA("Faster PS button.", "Faster\tPS button.");
	{
		/* 16385 byte: troppo grande anche se ben fatto */
		/* righe "futuro=xxx" (ignorate sulla PSVITA) fino a 16384 byte esatti: righe da 100 byte, l'ultima
		 * da 100 a 199 */
		size_t n = variante("ritirate=11\n", "ritirate=11\n");
		while (DW_OTA_MANIFESTO_MAX - n >= 200) {
			memcpy(buf + n, "futuro=", 7);
			memset(buf + n + 7, 'x', 92);
			buf[n + 99] = '\n';
			n += 100;
		}
		size_t resto = DW_OTA_MANIFESTO_MAX - n;
		memcpy(buf + n, "futuro=", 7);
		memset(buf + n + 7, 'y', resto - 8);
		buf[n + resto - 1] = '\n';
		n += resto;
		buf[n] = '\0';
		CHECK(n == DW_OTA_MANIFESTO_MAX && analizza(buf, n, false));
		memcpy(buf + n - 1, "z\n", 2);
		CHECK(!analizza(buf, n + 1, false));
	}

	/* righe: vuote, senza '=', nome della chiave, prima riga */
	RIFIUTA("ritirate=11\n", "ritirate=11\n\n");
	RIFIUTA("ritirate=11\n", "ritirate=11\nriga senza uguale\n");
	RIFIUTA("serie=12\n", "Serie=12\n");
	RIFIUTA("serie=12\n", "se-rie=12\n");
	RIFIUTA("serie=12\n", "serie =12\n");
	RIFIUTA("ritirate=11\n", "ritirate=11\n=1\n");
	RIFIUTA("formato=1\nprodotto=dreamware\n", "prodotto=dreamware\nformato=1\n");
	RIFIUTA("formato=1\n", "formato=2\n");
	RIFIUTA("formato=1\n", "formato=01\n");
	/* nome di 24 caratteri sì, 25 no (anche sulla PSVITA) */
	CHECK(variante("ritirate=11\n", "ritirate=11\nabcdefghijklmnopqrstuvwx=1\n") && analizza(buf, strlen(buf), false));
	CHECK(variante("ritirate=11\n", "ritirate=11\nabcdefghijklmnopqrstuvwxy=1\n") && !analizza(buf, strlen(buf), false));
	/* riga di 512 byte sì, 513 no */
	{
		char lunga[600];
		memcpy(lunga, "ritirate=11\nfuturo=", 19);
		memset(lunga + 19, 'x', 505);
		strcpy(lunga + 19 + 505, "\n");
		CHECK(variante("ritirate=11\n", lunga) && analizza(buf, strlen(buf), false));
		memset(lunga + 19, 'x', 506);
		strcpy(lunga + 19 + 506, "\n");
		CHECK(variante("ritirate=11\n", lunga) && !analizza(buf, strlen(buf), false));
	}

	/* chiavi singole: ripetute, mancanti */
	RIFIUTA("serie=12\n", "serie=12\nserie=12\n");
	RIFIUTA("chiave=", "tag=v0.4\nchiave=");
	const char *singole[] = {"prodotto=dreamware\n", "canale=stabile\n", "serie=12\n", "versione=0.3\n",
	                         "formato_dati=1\n", "data=2027-01-15\n", "tag=v0.3\n", "da_serie_minima=10\n",
	                         "firmware=3.60,3.65\n", "modelli=fat,slim\n"};
	for (size_t i = 0; i < DW_ARRAY_LEN(singole); i++)
		RIFIUTA(singole[i], "");
	RIFIUTA("chiave=" HEX_A "\n", "");

	/* valori: numeri, spazi */
	RIFIUTA("serie=12\n", "serie=012\n");
	RIFIUTA("serie=12\n", "serie=+12\n");
	RIFIUTA("serie=12\n", "serie=-12\n");
	RIFIUTA("serie=12\n", "serie= 12\n");
	RIFIUTA("serie=12\n", "serie=12 \n");
	RIFIUTA("serie=12\n", "serie=0\n");
	RIFIUTA("serie=12\n", "serie=1000000000\n");
	RIFIUTA("serie=12\n", "serie=\n");
	RIFIUTA("serie=12\n", "serie=1e3\n");
	ACCETTA("serie=12\n", "serie=999999999\n");
	RIFIUTA("prodotto=dreamware\n", "prodotto=altro\n");
	RIFIUTA("prodotto=dreamware\n", "prodotto=Dreamware\n");
	RIFIUTA("canale=stabile\n", "canale=beta\n");
	RIFIUTA("canale=stabile\n", "canale=Stabile\n");
	/* versione */
	ACCETTA("versione=0.3\n", "versione=99.99\n");
	ACCETTA("versione=0.3\n", "versione=1.0\n");
	RIFIUTA("versione=0.3\n", "versione=0.03\n");
	RIFIUTA("versione=0.3\n", "versione=100.1\n");
	RIFIUTA("versione=0.3\n", "versione=1\n");
	RIFIUTA("versione=0.3\n", "versione=1.2.3\n");
	RIFIUTA("versione=0.3\n", "versione=.3\n");
	RIFIUTA("versione=0.3\n", "versione=v0.3\n");
	/* formato_dati */
	ACCETTA("formato_dati=1\n", "formato_dati=9999\n");
	RIFIUTA("formato_dati=1\n", "formato_dati=0\n");
	RIFIUTA("formato_dati=1\n", "formato_dati=10000\n");
	/* data */
	ACCETTA("data=2027-01-15\n", "data=2028-02-29\n");
	ACCETTA("data=2027-01-15\n", "data=2000-02-29\n");
	RIFIUTA("data=2027-01-15\n", "data=2027-02-29\n");
	RIFIUTA("data=2027-01-15\n", "data=2100-02-29\n");
	RIFIUTA("data=2027-01-15\n", "data=2027-04-31\n");
	RIFIUTA("data=2027-01-15\n", "data=2027-13-01\n");
	RIFIUTA("data=2027-01-15\n", "data=2027-00-10\n");
	RIFIUTA("data=2027-01-15\n", "data=2027-1-15\n");
	RIFIUTA("data=2027-01-15\n", "data=0000-01-01\n");
	RIFIUTA("data=2027-01-15\n", "data=2027/01/15\n");
	/* tag */
	ACCETTA("tag=v0.3\n", "tag=V0.3_rc-1\n");
	ACCETTA("tag=v0.3\n", "tag=0123456789abcdefghijklmnopqrstuv\n"); /* 32 */
	RIFIUTA("tag=v0.3\n", "tag=0123456789abcdefghijklmnopqrstuvw\n"); /* 33 */
	RIFIUTA("tag=v0.3\n", "tag=..x\n");
	RIFIUTA("tag=v0.3\n", "tag=.x\n");
	RIFIUTA("tag=v0.3\n", "tag=-x\n");
	RIFIUTA("tag=v0.3\n", "tag=v0..3\n");
	RIFIUTA("tag=v0.3\n", "tag=v0/3\n");
	RIFIUTA("tag=v0.3\n", "tag=v0%3\n");
	/* da_serie_minima */
	ACCETTA("da_serie_minima=10\n", "da_serie_minima=12\n");
	ACCETTA("da_serie_minima=10\n", "da_serie_minima=1\n");
	RIFIUTA("da_serie_minima=10\n", "da_serie_minima=13\n");
	RIFIUTA("da_serie_minima=10\n", "da_serie_minima=0\n");
	/* firmware */
	ACCETTA("firmware=3.60,3.65\n", "firmware=3.65\n");
	ACCETTA("firmware=3.60,3.65\n", "firmware=3.74,3.65,0.00\n");
	RIFIUTA("firmware=3.60,3.65\n", "firmware=3.60\n");
	RIFIUTA("firmware=3.60,3.65\n", "firmware=3.65,3.65\n");
	RIFIUTA("firmware=3.60,3.65\n", "firmware=3.6,3.65\n");
	RIFIUTA("firmware=3.60,3.65\n", "firmware=3.65,\n");
	RIFIUTA("firmware=3.60,3.65\n", "firmware=,3.65\n");
	RIFIUTA("firmware=3.60,3.65\n", "firmware=3.60,,3.65\n");
	RIFIUTA("firmware=3.60,3.65\n", "firmware=3.60, 3.65\n");
	RIFIUTA("firmware=3.60,3.65\n", "firmware=13.65\n");
	/* modelli */
	ACCETTA("modelli=fat,slim\n", "modelli=slim\n");
	ACCETTA("modelli=fat,slim\n", "modelli=slim,fat\n");
	RIFIUTA("modelli=fat,slim\n", "modelli=fat,fat\n");
	RIFIUTA("modelli=fat,slim\n", "modelli=\n");
	RIFIUTA("modelli=fat,slim\n", "modelli=vita\n");
	RIFIUTA("modelli=fat,slim\n", "modelli=fat,\n");
	RIFIUTA("modelli=fat,slim\n", "modelli=FAT\n");
	/* chiave */
	RIFIUTA("chiave=" HEX_A "\n", "chiave=00112233445566778899AABBCCDDEEFF00112233445566778899aabbccddeeff\n");
	RIFIUTA("chiave=" HEX_A "\n", "chiave=00112233445566778899aabbccddeeff00112233445566778899aabbccddeef\n");
	RIFIUTA("chiave=" HEX_A "\n", "chiave=00112233445566778899aabbccddeeff00112233445566778899aabbccddeeff0\n");

	/* file=: forma della riga */
	RIFIUTA("file=aggiorna eboot.bin 421337 " HEX_B "\n", "file=aggiorna  eboot.bin 421337 " HEX_B "\n");
	RIFIUTA("file=aggiorna eboot.bin 421337 " HEX_B "\n", "file=aggiorna eboot.bin 421337 " HEX_B " x\n");
	RIFIUTA("file=aggiorna eboot.bin 421337 " HEX_B "\n", "file=aggiorna eboot.bin 421337\n");
	RIFIUTA("file=aggiorna eboot.bin 421337 " HEX_B "\n", "file=Aggiorna eboot.bin 421337 " HEX_B "\n");
	RIFIUTA("file=aggiorna eboot.bin 421337 " HEX_B "\n", "file=DRMW00002 eboot.bin 421337 " HEX_B "\n");
	RIFIUTA("file=aggiorna eboot.bin 421337 " HEX_B "\n", "file=aggiorna eboot.bin 0 " HEX_B "\n");
	RIFIUTA("file=aggiorna eboot.bin 421337 " HEX_B "\n", "file=aggiorna eboot.bin 0421337 " HEX_B "\n");
	RIFIUTA("file=aggiorna eboot.bin 421337 " HEX_B "\n", "file=aggiorna eboot.bin 16777217 " HEX_B "\n");
	ACCETTA("file=aggiorna eboot.bin 421337 " HEX_B "\n", "file=aggiorna eboot.bin 16777216 " HEX_B "\n");
	RIFIUTA("file=aggiorna eboot.bin 421337 " HEX_B "\n",
	        "file=aggiorna eboot.bin 421337 0123456789ABCDEF0123456789abcdef0123456789abcdef0123456789abcdef\n");
	RIFIUTA("file=aggiorna eboot.bin 421337 " HEX_B "\n", "file=aggiorna eboot.bin 421337 0123456789abcdef\n");
	/* somma oltre 32 MiB */
	RIFIUTA("file=aggiorna eboot.bin 421337 " HEX_B "\n",
	        "file=aggiorna eboot.bin 16777216 " HEX_B "\nfile=aggiorna licenses/a 16777216 " HEX_B "\n");

	/* file=: elenco chiuso dei nomi, maiuscole, doppioni, obbligatori */
	const char *fuori[] = {"sce_sys/param.sfo", "sce_module/libc.suprx", "../eboot.bin", "/eboot.bin",
	                       "EBOOT.BIN",         "Eboot.bin",             "eboot.self",   "dreamware.self",
	                       "licenses/x.tmp",    "licenses/X.TMP",        "licenses/x.New", "licenses/x.old",
	                       "licenses/.x",       "licenses/-x",           "licenses/a..b", "licenses/a.",
	                       "licenses/",         "certs/sub/x",           "Licenses/x",   "licenses\\x",
	                       "licenses/a:b",      "licenses//x",           "lic/x",        "otaprova.self",
	                       "licenses/x y",      "fonts/../eboot.bin",    "certs",        "versione.txt.new"};
	for (size_t i = 0; i < DW_ARRAY_LEN(fuori); i++) {
		char r[200];
		snprintf(r, sizeof(r), "ritirate=11\nfile=dreamware %s 10 " HEX_B "\n", fuori[i]);
		RIFIUTA("ritirate=11\n", r);
		if (!(variante("ritirate=11\n", r) > 0 && !analizza(buf, strlen(buf), false)))
			fprintf(stderr, "  nome accettato per errore: %s\n", fuori[i]);
	}
	{
		char r[200];
		/* 48 caratteri dopo la barra sì, 49 no */
		snprintf(r, sizeof(r), "ritirate=11\nfile=dreamware licenses/%s 10 " HEX_B "\n",
		         "a23456789012345678901234567890123456789012345678");
		ACCETTA("ritirate=11\n", r);
		snprintf(r, sizeof(r), "ritirate=11\nfile=dreamware licenses/%s 10 " HEX_B "\n",
		         "a234567890123456789012345678901234567890123456789");
		RIFIUTA("ritirate=11\n", r);
	}
	ACCETTA("ritirate=11\n", "ritirate=11\nfile=dreamware fonts/Font-1_a.ttf 10 " HEX_B "\n");
	ACCETTA("ritirate=11\n", "ritirate=11\nfile=aggiorna certs/ca.pem 10 " HEX_B "\n");
	RIFIUTA("ritirate=11\n", "ritirate=11\nfile=aggiorna dwps.skprx 10 " HEX_B "\n");
	RIFIUTA("ritirate=11\n", "ritirate=11\nfile=aggiorna dwboot.suprx 10 " HEX_B "\n");
	RIFIUTA("ritirate=11\n", "ritirate=11\nfile=dreamware licenses/third_party.md 10 " HEX_B "\n");
	RIFIUTA("ritirate=11\n", "ritirate=11\nfile=dreamware eboot.bin 10 " HEX_B "\n");
	ACCETTA("ritirate=11\n", "ritirate=11\nfile=aggiorna licenses/THIRD_PARTY.md 10 " HEX_B "\n");
	/* i file veri dei due VPK della 1.0 ($vociAmmesse in scripts/build-vita.ps1): devono poter arrivare tutti con un
	 * aggiornamento, e deve restare posto per quelli di domani. sce_sys invece mai: icona, pagina e nome della bolla
	 * cambiano solo reinstallando il VPK */
	{
		static const char *const COMUNI[] = {
			"eboot.bin", "versione.txt", "licenses/LICENSE-Dreamware.txt", "licenses/THIRD_PARTY.md",
			"licenses/LICENSE-Apache-2.0.txt", "licenses/LICENSE-bzip2.txt", "licenses/LICENSE-FreeType.txt",
			"licenses/LICENSE-FreeType-bdf.txt", "licenses/LICENSE-FreeType-pcf.txt", "licenses/LICENSE-GCC-exception.txt",
			"licenses/LICENSE-LGPL-2.1.txt", "licenses/LICENSE-libpng.txt", "licenses/LICENSE-newlib.txt",
			"licenses/LICENSE-Opus.txt", "licenses/LICENSE-pthread-embedded-vita.txt", "licenses/LICENSE-taiHEN.txt",
			"licenses/LICENSE-vita2d.txt", "licenses/LICENSE-vita-headers.txt", "licenses/LICENSE-zlib.txt"};
		static const char *const DREAMWARE[] = {"dwps.skprx", "dwboot.suprx", "licenses/OFL-IBMPlexSans.txt",
		                                        "fonts/IBMPlexSans.ttf", "certs/psn-ca.pem", "certs/ota-ca.pem"};
		static const char *const BOLLA[] = {"sce_sys/param.sfo", "sce_sys/icon0.png", "sce_sys/pic0.png",
		                                    "sce_sys/livearea/contents/bg.png", "sce_sys/livearea/contents/startup.png",
		                                    "sce_sys/livearea/contents/template.xml"};
		char a[DW_OTA_ASSET_MAX];
		for (int app = 0; app < DW_OTA_APP_N; app++) {
			for (size_t i = 0; i < DW_ARRAY_LEN(COMUNI); i++)
				CHECK(dw_ota_nome_asset((dw_ota_app)app, DW_OTA_CANALE_STABILE, COMUNI[i], a, sizeof(a)));
			for (size_t i = 0; i < DW_ARRAY_LEN(BOLLA); i++)
				CHECK(!dw_ota_nome_ammesso((dw_ota_app)app, DW_OTA_CANALE_STABILE, BOLLA[i]) &&
				      !dw_ota_nome_ammesso((dw_ota_app)app, DW_OTA_CANALE_PROVA, BOLLA[i]));
		}
		for (size_t i = 0; i < DW_ARRAY_LEN(DREAMWARE); i++)
			CHECK(dw_ota_nome_asset(DW_OTA_APP_DREAMWARE, DW_OTA_CANALE_STABILE, DREAMWARE[i], a, sizeof(a)));
		CHECK(DW_ARRAY_LEN(COMUNI) + DW_ARRAY_LEN(DREAMWARE) + 1 <= DW_OTA_FILE_MAX_APP); /* +1: otaprova.self */
	}
	/* otaprova.self: solo nel canale prova */
	RIFIUTA("ritirate=11\n", "ritirate=11\nfile=dreamware otaprova.self 10 " HEX_B "\n");
	{
		char r[200];
		snprintf(r, sizeof(r), "ritirate=11\nfile=dreamware otaprova.self 10 " HEX_B "\n");
		CHECK(variante("ritirate=11\n", r) > 0);
		char *c = strstr(buf, "canale=stabile");
		CHECK(c != NULL);
		if (c) {
			memmove(c + 12, c + 14, strlen(c + 14) + 1);
			memcpy(c, "canale=prova", 12);
		}
		CHECK(analizza(buf, strlen(buf), true) && M.canale == DW_OTA_CANALE_PROVA);
	}
	RIFIUTA("file=dreamware dwboot.suprx 13568 " HEX_B "\n", "");
	RIFIUTA("file=dreamware dwps.skprx 9216 " HEX_B "\n", "");
	RIFIUTA("file=dreamware eboot.bin 1693333 " HEX_B "\n", "");
	RIFIUTA("file=aggiorna versione.txt 64 " HEX_B "\n", "");
	RIFIUTA("file=aggiorna eboot.bin 421337 " HEX_B "\n", "");
	{
		/* 32 file per app sì, 33 no */
		char r[8000];
		size_t n = (size_t)snprintf(r, sizeof(r), "ritirate=11\n");
		for (int i = 0; i < 27; i++)
			n += (size_t)snprintf(r + n, sizeof(r) - n, "file=dreamware licenses/f%d 10 " HEX_B "\n", i);
		ACCETTA("ritirate=11\n", r); /* 5 + 27 = 32 */
		snprintf(r + n, sizeof(r) - n, "file=dreamware licenses/g 10 " HEX_B "\n");
		RIFIUTA("ritirate=11\n", r);
	}

	/* note */
	ACCETTA("nota_en=Faster PS button.\n",
	        "nota_en=Faster PS button.\nnota_en=\xf0\x9f\x8e\xae ok\nnota_it=\xe2\x82\xac 5\n");
	RIFIUTA("nota_en=Faster PS button.\n", "nota_en=x\xc2\x85y\n");      /* C1 */
	RIFIUTA("nota_en=Faster PS button.\n", "nota_en=x\xc3\x28y\n");      /* UTF-8 rotto */
	RIFIUTA("nota_en=Faster PS button.\n", "nota_en=x\xc0\xafy\n");      /* forma lunga */
	RIFIUTA("nota_en=Faster PS button.\n", "nota_en=x\xe0\x80\xafy\n");  /* forma lunga a 3 byte */
	RIFIUTA("nota_en=Faster PS button.\n", "nota_en=x\xed\xa0\x80y\n");  /* surrogato */
	RIFIUTA("nota_en=Faster PS button.\n", "nota_en=x\xef\xbb\xbfy\n");  /* BOM */
	RIFIUTA("nota_en=Faster PS button.\n", "nota_en=x\xf4\x90\x80\x80\n"); /* oltre U+10FFFF */
	RIFIUTA("nota_en=Faster PS button.\n", "nota_en=x\x7fy\n");          /* DEL */
	RIFIUTA("nota_en=Faster PS button.\n", "nota_en=x\xc3\n");           /* troncato */
	RIFIUTA("nota_en=Faster PS button.\n", "nota_en=\n");
	RIFIUTA("nota_en=Faster PS button.\n", "nota_en= Faster\n");
	RIFIUTA("tag=v0.3\n", "tag=v\xc3\xa0\n"); /* non ASCII fuori dalle note */
	{
		char r[400];
		memcpy(r, "nota_en=", 8);
		memset(r + 8, 'n', 160);
		strcpy(r + 168, "\n");
		ACCETTA("nota_en=Faster PS button.\n", r);
		memset(r + 8, 'n', 161);
		strcpy(r + 169, "\n");
		RIFIUTA("nota_en=Faster PS button.\n", r);
		/* 6 righe sì, 7 no */
		size_t n = 0;
		for (int i = 0; i < 6; i++)
			n += (size_t)snprintf(r + n, sizeof(r) - n, "nota_it=riga %d\n", i);
		ACCETTA("nota_it=Tasto PS più reattivo.\n", r);
		snprintf(r + n, sizeof(r) - n, "nota_it=riga 6\n");
		RIFIUTA("nota_it=Tasto PS più reattivo.\n", r);
	}

	/* revoca= e ritirate= */
	RIFIUTA("revoca=" HEX_C "\n", "revoca=FEDCBA9876543210fedcba9876543210fedcba9876543210fedcba9876543210\n");
	RIFIUTA("revoca=" HEX_C "\n", "revoca=\n");
	{
		char r[2000];
		size_t n = 0;
		for (int i = 0; i < 16; i++)
			n += (size_t)snprintf(r + n, sizeof(r) - n, "revoca=" HEX_C "\n");
		ACCETTA("revoca=" HEX_C "\n", r);
		snprintf(r + n, sizeof(r) - n, "revoca=" HEX_C "\n");
		RIFIUTA("revoca=" HEX_C "\n", r);
	}
	ACCETTA("ritirate=11\n", "ritirate=\n");
	CHECK(variante("ritirate=11\n", "ritirate=\n") && analizza(buf, strlen(buf), true) && M.ha_ritirate &&
	      M.n_ritirate == 0);
	CHECK(variante("ritirate=11\n", "") && analizza(buf, strlen(buf), true) && !M.ha_ritirate);
	ACCETTA("ritirate=11\n", "ritirate=1,2,999999999\n");
	RIFIUTA("ritirate=11\n", "ritirate=11\nritirate=12\n");
	RIFIUTA("ritirate=11\n", "ritirate=0\n");
	RIFIUTA("ritirate=11\n", "ritirate=1,,2\n");
	RIFIUTA("ritirate=11\n", "ritirate=1,\n");
	RIFIUTA("ritirate=11\n", "ritirate=011\n");
	{
		char r[600];
		size_t n = (size_t)snprintf(r, sizeof(r), "ritirate=1");
		for (int i = 2; i <= 64; i++)
			n += (size_t)snprintf(r + n, sizeof(r) - n, ",%d", i);
		snprintf(r + n, sizeof(r) - n, "\n");
		ACCETTA("ritirate=11\n", r);
		snprintf(r + n, sizeof(r) - n, ",65\n");
		RIFIUTA("ritirate=11\n", r);
	}

	/* chiavi sconosciute: dwcli le rifiuta, la PSVITA le ignora e le conta */
	CHECK(variante("ritirate=11\n", "ritirate=11\nfuturo=1\naltro_ancora=\n") > 0);
	CHECK(!analizza(buf, strlen(buf), true));
	CHECK(analizza(buf, strlen(buf), false) && M.sconosciute == 2 && strcmp(M.sconosciuta, "futuro") == 0);
	CHECK(variante("ritirate=11\n", "ritirate=11\nfuturo=\xc3\xa0\n") > 0 && !analizza(buf, strlen(buf), false));
}

TEST(test_ota_nomi)
{
	char a[DW_OTA_ASSET_MAX];
	CHECK(dw_ota_nome_ammesso(DW_OTA_APP_DREAMWARE, DW_OTA_CANALE_STABILE, "eboot.bin"));
	CHECK(dw_ota_nome_ammesso(DW_OTA_APP_DREAMWARE, DW_OTA_CANALE_STABILE, "dwps.skprx"));
	CHECK(dw_ota_nome_ammesso(DW_OTA_APP_DREAMWARE, DW_OTA_CANALE_STABILE, "dwboot.suprx"));
	CHECK(dw_ota_nome_ammesso(DW_OTA_APP_DREAMWARE, DW_OTA_CANALE_STABILE, "versione.txt"));
	CHECK(!dw_ota_nome_ammesso(DW_OTA_APP_DREAMWARE, DW_OTA_CANALE_STABILE, "otaprova.self"));
	CHECK(dw_ota_nome_ammesso(DW_OTA_APP_DREAMWARE, DW_OTA_CANALE_PROVA, "otaprova.self"));
	CHECK(!dw_ota_nome_ammesso(DW_OTA_APP_AGGIORNA, DW_OTA_CANALE_PROVA, "otaprova.self"));
	CHECK(dw_ota_nome_ammesso(DW_OTA_APP_AGGIORNA, DW_OTA_CANALE_STABILE, "eboot.bin"));
	CHECK(!dw_ota_nome_ammesso(DW_OTA_APP_AGGIORNA, DW_OTA_CANALE_STABILE, "dwps.skprx"));
	CHECK(dw_ota_nome_ammesso(DW_OTA_APP_AGGIORNA, DW_OTA_CANALE_STABILE, "fonts/a.ttf"));
	CHECK(!dw_ota_nome_ammesso((dw_ota_app)7, DW_OTA_CANALE_STABILE, "eboot.bin"));
	CHECK(!dw_ota_nome_ammesso(DW_OTA_APP_DREAMWARE, DW_OTA_CANALE_STABILE, NULL));
	CHECK(dw_ota_nome_asset(DW_OTA_APP_DREAMWARE, DW_OTA_CANALE_STABILE, "licenses/THIRD_PARTY.md", a, sizeof(a)));
	CHECK_STR(a, "dreamware-licenses.THIRD_PARTY.md");
	CHECK(dw_ota_nome_asset(DW_OTA_APP_AGGIORNA, DW_OTA_CANALE_STABILE, "eboot.bin", a, sizeof(a)));
	CHECK_STR(a, "aggiorna-eboot.bin");
	CHECK(!dw_ota_nome_asset(DW_OTA_APP_AGGIORNA, DW_OTA_CANALE_STABILE, "sce_sys/icon0.png", a, sizeof(a)));
	CHECK_STR(a, "");
	CHECK(!dw_ota_nome_asset(DW_OTA_APP_DREAMWARE, DW_OTA_CANALE_STABILE, "eboot.bin", a, 10));
	CHECK_STR(dw_ota_app_titleid(DW_OTA_APP_DREAMWARE), "DRMW00001");
	CHECK_STR(dw_ota_app_titleid(DW_OTA_APP_AGGIORNA), "DRMW00002");
	CHECK_STR(dw_ota_esito_nome(DW_OTA_RIFIUTO_SERIE), "serie");
	/* data= e tag= per dwcli: le stesse regole dell'analisi */
	CHECK(dw_ota_data_ok("2027-01-15") && dw_ota_data_ok("2028-02-29"));
	CHECK(!dw_ota_data_ok("2026-02-30") && !dw_ota_data_ok("2027-02-29") && !dw_ota_data_ok("2027-1-15"));
	CHECK(!dw_ota_data_ok("0000-01-01") && !dw_ota_data_ok(NULL));
	CHECK(dw_ota_tag_ok("v0.3") && dw_ota_tag_ok("0.3-prova_1"));
	CHECK(!dw_ota_tag_ok("v0 2") && !dw_ota_tag_ok(".v0") && !dw_ota_tag_ok("v0..3") && !dw_ota_tag_ok(""));
	CHECK(!dw_ota_tag_ok("v123456789012345678901234567890123") && !dw_ota_tag_ok(NULL));
}

/* chiave dei vettori come chiave fidata con un ruolo */
static dw_ota_chiave chiave_v(int i, dw_ota_ruolo ruolo)
{
	dw_ota_chiave c;
	CHECK(dw_ota_chiave_da_der(ruolo, ota_v_chiavi[i].der, ota_v_chiavi[i].len, &c) == DW_OK);
	return c;
}

static const ota_v_manifesto *vettore(const char *nome)
{
	for (size_t i = 0; i < DW_ARRAY_LEN(ota_v_manifesti); i++)
		if (strcmp(ota_v_manifesti[i].nome, nome) == 0)
			return &ota_v_manifesti[i];
	return NULL;
}

TEST(test_ota_verifica)
{
	dw_ota_chiave fid[3] = {chiave_v(OTA_V_PRINCIPALE, DW_OTA_RUOLO_PRINCIPALE),
	                        chiave_v(OTA_V_RISERVA, DW_OTA_RUOLO_RISERVA), chiave_v(OTA_V_PROVA, DW_OTA_RUOLO_PROVA)};
	const ota_v_manifesto *v = vettore("stabile_principale");
	CHECK(v != NULL);
	if (!v)
		return;
	dw_ota_verifica_in in;
	dw_ota_verifica_out out;
	memset(&in, 0, sizeof(in));
	in.chiavi = fid;
	in.n_chiavi = 3;
	in.serie_installata = 10;
	in.sviluppo = true;
	const uint8_t *t = (const uint8_t *)v->testo;

	/* stato NULL = file mancanti; impronta e SHA-256 del manifesto in uscita */
	CHECK(dw_ota_verifica(t, v->len, v->firma, v->firma_len, &in, &M, &out) == DW_OTA_OK);
	CHECK(out.chiave == 0 && memcmp(out.impronta, fid[0].impronta, 32) == 0 && out.modello_ignoto && !out.ritirata);
	uint8_t h[32];
	CHECK(dw_sha256(t, v->len, h) == DW_OK && memcmp(out.sha256, h, 32) == 0);
	CHECK(out.firme_provate == 1 && out.motivo[0] == '\0');
	CHECK(M.serie == 12 && M.n_file == 11);

	/* un bit cambiato nel manifesto o nella firma: firma */
	memcpy(buf, v->testo, v->len);
	buf[100] ^= 0x01;
	CHECK(dw_ota_verifica((const uint8_t *)buf, v->len, v->firma, v->firma_len, &in, &M, &out) ==
	      DW_OTA_RIFIUTO_FIRMA);
	CHECK(out.chiave == -1 && out.firme_provate == 3);
	uint8_t sig[80];
	memcpy(sig, v->firma, v->firma_len);
	sig[10] ^= 0x04;
	CHECK(dw_ota_verifica(t, v->len, sig, v->firma_len, &in, &M, &out) == DW_OTA_RIFIUTO_FIRMA);
	/* firma con un byte in coda, troncata */
	memcpy(sig, v->firma, v->firma_len);
	sig[v->firma_len] = 0;
	CHECK(dw_ota_verifica(t, v->len, sig, v->firma_len + 1, &in, &M, &out) ==
	      (v->firma_len + 1 <= DW_OTA_FIRMA_MAX ? DW_OTA_RIFIUTO_FIRMA : DW_OTA_RIFIUTO_DIMENSIONI));
	CHECK(dw_ota_verifica(t, v->len, sig, v->firma_len - 1, &in, &M, &out) == DW_OTA_RIFIUTO_FIRMA);
	/* a) dimensioni prima di tutto: nessuna verifica ECDSA fatta */
	CHECK(dw_ota_verifica(t, v->len, sig, 7, &in, &M, &out) == DW_OTA_RIFIUTO_DIMENSIONI && out.firme_provate == 0);
	CHECK(dw_ota_verifica(t, v->len, sig, 73, &in, &M, &out) == DW_OTA_RIFIUTO_DIMENSIONI);
	CHECK(dw_ota_verifica(t, 0, v->firma, v->firma_len, &in, &M, &out) == DW_OTA_RIFIUTO_DIMENSIONI);
	{
		static uint8_t grande[DW_OTA_MANIFESTO_MAX + 1];
		memset(grande, 'a', sizeof(grande));
		CHECK(dw_ota_verifica(grande, sizeof(grande), v->firma, v->firma_len, &in, &M, &out) ==
		      DW_OTA_RIFIUTO_DIMENSIONI);
	}
	/* nessuna chiave, parametri */
	in.n_chiavi = 0;
	CHECK(dw_ota_verifica(t, v->len, v->firma, v->firma_len, &in, &M, &out) == DW_OTA_RIFIUTO_FIRMA);
	in.n_chiavi = 4;
	CHECK(dw_ota_verifica(t, v->len, v->firma, v->firma_len, &in, &M, &out) == DW_OTA_ERRORE);
	in.n_chiavi = 3;
	CHECK(dw_ota_verifica(t, v->len, v->firma, v->firma_len, NULL, &M, &out) == DW_OTA_ERRORE);
	CHECK(dw_ota_verifica(t, v->len, v->firma, v->firma_len, &in, NULL, &out) == DW_OTA_ERRORE);
	CHECK(dw_ota_verifica(t, v->len, v->firma, v->firma_len, &in, &M, NULL) == DW_OTA_ERRORE);

	/* canale sbagliato per la chiave: la stessa chiave come "prova" non firma il canale stabile */
	dw_ota_chiave sbagliata[1] = {chiave_v(OTA_V_PRINCIPALE, DW_OTA_RUOLO_PROVA)};
	in.chiavi = sbagliata;
	in.n_chiavi = 1;
	CHECK(dw_ota_verifica(t, v->len, v->firma, v->firma_len, &in, &M, &out) == DW_OTA_RIFIUTO_CANALE);
	/* due chiavi fidate uguali (la chiave di prova copiata come principale, o principale uguale a riserva):
	 * errore prima di qualunque verifica, anche se la firma è buona */
	dw_ota_chiave doppie[2] = {chiave_v(OTA_V_PRINCIPALE, DW_OTA_RUOLO_PRINCIPALE),
	                           chiave_v(OTA_V_PRINCIPALE, DW_OTA_RUOLO_PROVA)};
	in.chiavi = doppie;
	in.n_chiavi = 2;
	CHECK(dw_ota_verifica(t, v->len, v->firma, v->firma_len, &in, &M, &out) == DW_OTA_ERRORE);
	CHECK(out.firme_provate == 0 && strstr(out.motivo, "ripetute") != NULL);
	doppie[1].ruolo = DW_OTA_RUOLO_RISERVA;
	CHECK(dw_ota_verifica(t, v->len, v->firma, v->firma_len, &in, &M, &out) == DW_OTA_ERRORE);
	in.chiavi = fid;
	in.n_chiavi = 3;

	/* serie: tetto ai salti anche con una serie vista enorme (letta e ricondotta a installata+1000) */
	dw_ota_stato st;
	dw_ota_stato_iniziale(&st, 10);
	CHECK(dw_ota_serie_vista_leggi(&st, "stabile=999999\n", 15, 10) == 0);
	CHECK(st.vista[DW_OTA_CANALE_STABILE] == 1010 && st.vista[DW_OTA_CANALE_PROVA] == 10);
	in.stato = &st;
	CHECK(dw_ota_verifica(t, v->len, v->firma, v->firma_len, &in, &M, &out) == DW_OTA_RIFIUTO_SERIE);
	/* lo stesso stato non ricondotto (chi chiama ha sbagliato): la verifica lo riconduce da sé */
	st.vista[DW_OTA_CANALE_STABILE] = 5;
	CHECK(dw_ota_verifica(t, v->len, v->firma, v->firma_len, &in, &M, &out) == DW_OTA_OK);

	/* chiave revocata in revocate.txt: firma della principale rifiutata, con il motivo giusto */
	char riga[100], hex[65];
	dw_hex_encode(fid[0].impronta, 32, hex, sizeof(hex));
	snprintf(riga, sizeof(riga), "revoca=%s\n", hex);
	dw_ota_stato_iniziale(&st, 10);
	CHECK(dw_ota_revocate_leggi(&st, riga, strlen(riga)) == 0 && st.n_revocate == 1);
	CHECK(dw_ota_verifica(t, v->len, v->firma, v->firma_len, &in, &M, &out) == DW_OTA_RIFIUTO_REVOCA);
	CHECK(strstr(out.motivo, "revocata") != NULL && out.firme_provate == 3);
	in.stato = NULL;

	/* modello: manifesto per fat e slim, PSVITA nota */
	in.modello = DW_OTA_MODELLO_SLIM;
	CHECK(dw_ota_verifica(t, v->len, v->firma, v->firma_len, &in, &M, &out) == DW_OTA_OK && !out.modello_ignoto);
	in.modello = 0;

	/* serie e versione restano leggibili quando il no arriva solo da h): "hai già la più recente", "a mano" */
	in.serie_installata = 12;
	CHECK(dw_ota_verifica(t, v->len, v->firma, v->firma_len, &in, &M, &out) == DW_OTA_RIFIUTO_SERIE);
	CHECK(M.serie == 12);
	CHECK_STR(M.versione, "0.3");
	in.serie_installata = 9; /* da_serie_minima=10 */
	CHECK(dw_ota_verifica(t, v->len, v->firma, v->firma_len, &in, &M, &out) == DW_OTA_RIFIUTO_COMPATIBILE);
	CHECK(M.serie == 12);
	CHECK_STR(M.versione, "0.3");
}

TEST(test_ota_stato)
{
	dw_ota_stato s, n;
	char t[DW_OTA_REVOCATE_TESTO_MAX];
	bool rc, sc;
	/* file mancanti: serie installata, nessuna revoca */
	dw_ota_stato_iniziale(&s, 7);
	CHECK(dw_ota_serie_vista_leggi(&s, NULL, 0, 7) == 0 && s.vista[0] == 7 && s.vista[1] == 7);
	CHECK(dw_ota_revocate_leggi(&s, NULL, 0) == 0 && s.n_revocate == 0);
	/* lettura tollerante: righe non valide contate e ignorate, CRLF ammesso, massimo per canale */
	const char *sv = "stabile=9\r\nprova=300\nstabile=8\nstabile=09\nprova=x\nboh\n\nstabile=12";
	CHECK(dw_ota_serie_vista_leggi(&s, sv, strlen(sv), 7) == 4);
	CHECK(s.vista[DW_OTA_CANALE_STABILE] == 12 && s.vista[DW_OTA_CANALE_PROVA] == 300);
	/* mai sotto l'installata, mai oltre installata+1000 */
	dw_ota_stato_iniziale(&s, 50);
	CHECK(dw_ota_serie_vista_leggi(&s, "stabile=3\nprova=2000\n", 21, 50) == 0);
	CHECK(s.vista[DW_OTA_CANALE_STABILE] == 50 && s.vista[DW_OTA_CANALE_PROVA] == 1050);
	CHECK(dw_ota_serie_vista_testo(&s, t, sizeof(t)) == strlen("stabile=50\nprova=1050\n"));
	CHECK_STR(t, "stabile=50\nprova=1050\n");
	CHECK(dw_ota_serie_vista_testo(&s, t, 5) == 0);

	/* revocate.txt: doppioni uniti, righe sbagliate ignorate, al massimo 64 */
	const char *rv = "revoca=" HEX_A "\nrevoca=" HEX_A "\nrevoca=" HEX_B "\r\nrevoca=AB\nREVOCA=" HEX_C "\n";
	dw_ota_stato_iniziale(&s, 10);
	CHECK(dw_ota_revocate_leggi(&s, rv, strlen(rv)) == 2 && s.n_revocate == 2);
	uint8_t ia[32], ib[32], ic[32];
	CHECK(dw_hex_decode(HEX_A, 64, ia, 32) == 32 && dw_hex_decode(HEX_B, 64, ib, 32) == 32 &&
	      dw_hex_decode(HEX_C, 64, ic, 32) == 32);
	CHECK(dw_ota_revocata(&s, ia) && dw_ota_revocata(&s, ib) && !dw_ota_revocata(&s, ic));
	CHECK(!dw_ota_revocata(NULL, ic) && !dw_ota_revocata_compilata(ic));
	CHECK(dw_ota_revocate_testo(&s, t, sizeof(t)) > 0);
	CHECK_STR(t, "revoca=" HEX_A "\nrevoca=" HEX_B "\n");
	{
		static char tante[80 * 70];
		size_t l = 0;
		for (int i = 0; i < 70; i++)
			l += (size_t)snprintf(tante + l, sizeof(tante) - l,
			                      "revoca=%064x\n", i + 1); /* 64 cifre, minuscole */
		dw_ota_stato_iniziale(&s, 10);
		CHECK(dw_ota_revocate_leggi(&s, tante, l) == 6 && s.n_revocate == 64);
		CHECK(dw_ota_revocate_testo(&s, t, sizeof(t)) == 64u * 72u);
	}

	/* dopo un manifesto accettato: unione delle revoche, serie che cresce soltanto */
	CHECK(analizza(BASE, strlen(BASE), true)); /* serie 12, revoca HEX_C, canale stabile */
	dw_ota_stato_iniziale(&s, 10);
	CHECK(dw_ota_revocate_leggi(&s, "revoca=" HEX_A "\n", 72) == 0);
	CHECK(dw_ota_stato_dopo(&s, &M, &n, &rc, &sc) && rc && sc);
	CHECK(n.n_revocate == 2 && n.vista[DW_OTA_CANALE_STABILE] == 12 && n.vista[DW_OTA_CANALE_PROVA] == 10);
	CHECK(s.n_revocate == 1 && s.vista[DW_OTA_CANALE_STABILE] == 10); /* s non cambia */
	CHECK(dw_ota_revocate_testo(&n, t, sizeof(t)) == 144);
	CHECK_STR(t, "revoca=" HEX_A "\nrevoca=" HEX_C "\n");
	/* di nuovo lo stesso: niente da riscrivere */
	CHECK(dw_ota_stato_dopo(&n, &M, &n, &rc, &sc) && !rc && !sc);
	/* serie vista più alta di quella del manifesto: resta */
	dw_ota_stato_iniziale(&s, 10);
	s.vista[DW_OTA_CANALE_STABILE] = 20;
	CHECK(dw_ota_stato_dopo(&s, &M, &n, &rc, &sc) && rc && !sc && n.vista[DW_OTA_CANALE_STABILE] == 20);
	/* revoche che non ci stanno più */
	dw_ota_stato_iniziale(&s, 10);
	for (int i = 0; i < 64; i++) {
		memset(s.revocate[i], 0, 32);
		s.revocate[i][0] = (uint8_t)(i + 1);
	}
	s.n_revocate = 64;
	CHECK(!dw_ota_stato_dopo(&s, &M, &n, &rc, &sc) && !rc && !sc);

	/* ciclo completo con i vettori: la riserva revoca la principale, lo stato si salva e si rilegge,
	 * poi un manifesto della principale è rifiutato */
	dw_ota_chiave fid[3] = {chiave_v(OTA_V_PRINCIPALE, DW_OTA_RUOLO_PRINCIPALE),
	                        chiave_v(OTA_V_RISERVA, DW_OTA_RUOLO_RISERVA), chiave_v(OTA_V_PROVA, DW_OTA_RUOLO_PROVA)};
	const ota_v_manifesto *rev = vettore("riserva_revoca_principale");
	const ota_v_manifesto *pri = vettore("stabile_principale");
	CHECK(rev && pri);
	if (!rev || !pri)
		return;
	dw_ota_verifica_in in;
	dw_ota_verifica_out out;
	memset(&in, 0, sizeof(in));
	in.chiavi = fid;
	in.n_chiavi = 3;
	in.serie_installata = 10;
	in.sviluppo = true;
	dw_ota_stato_iniziale(&s, 10);
	in.stato = &s;
	CHECK(dw_ota_verifica((const uint8_t *)pri->testo, pri->len, pri->firma, pri->firma_len, &in, &M, &out) ==
	      DW_OTA_OK);
	CHECK(dw_ota_verifica((const uint8_t *)rev->testo, rev->len, rev->firma, rev->firma_len, &in, &M, &out) ==
	      DW_OTA_OK);
	CHECK(dw_ota_stato_dopo(&s, &M, &n, &rc, &sc) && rc && sc);
	char tr[DW_OTA_REVOCATE_TESTO_MAX], ts[DW_OTA_SERIE_VISTA_TESTO_MAX];
	size_t lr = dw_ota_revocate_testo(&n, tr, sizeof(tr)), ls = dw_ota_serie_vista_testo(&n, ts, sizeof(ts));
	CHECK(lr == 72 && ls > 0);
	dw_ota_stato riletto;
	dw_ota_stato_iniziale(&riletto, 10);
	CHECK(dw_ota_serie_vista_leggi(&riletto, ts, ls, 10) == 0 && dw_ota_revocate_leggi(&riletto, tr, lr) == 0);
	CHECK(riletto.vista[DW_OTA_CANALE_STABILE] == 12 && riletto.n_revocate == 1);
	in.stato = &riletto;
	CHECK(dw_ota_verifica((const uint8_t *)pri->testo, pri->len, pri->firma, pri->firma_len, &in, &M, &out) ==
	      DW_OTA_RIFIUTO_REVOCA);
	/* e lo stesso manifesto della riserva è ancora accettato (serie uguale alla vista) */
	CHECK(dw_ota_verifica((const uint8_t *)rev->testo, rev->len, rev->firma, rev->firma_len, &in, &M, &out) ==
	      DW_OTA_OK);
}

TEST(test_ota_scrivi)
{
	static char t[DW_OTA_MANIFESTO_TESTO_MAX];
	CHECK(analizza(BASE, strlen(BASE), true));
	size_t n = dw_ota_manifesto_scrivi(&M, t, sizeof(t));
	CHECK(n == strlen(BASE));
	CHECK_STR(t, BASE);
	CHECK(dw_ota_manifesto_scrivi(&M, t, 100) == 0 && t[0] == '\0');
	/* ritirate= vuota e assente, un solo modello */
	CHECK(variante("ritirate=11\n", "ritirate=\n") && analizza(buf, strlen(buf), true));
	CHECK(dw_ota_manifesto_scrivi(&M, t, sizeof(t)) == strlen(buf) && strcmp(t, buf) == 0);
	CHECK(variante("ritirate=11\n", "") && analizza(buf, strlen(buf), true));
	CHECK(dw_ota_manifesto_scrivi(&M, t, sizeof(t)) == strlen(buf) && strcmp(t, buf) == 0);
	CHECK(variante("modelli=fat,slim\n", "modelli=slim\n") && analizza(buf, strlen(buf), true));
	CHECK(dw_ota_manifesto_scrivi(&M, t, sizeof(t)) == strlen(buf) && strcmp(t, buf) == 0);
	/* i manifesti dei vettori (ordine canonico anche lì) */
	const ota_v_manifesto *v = vettore("prova_sviluppo");
	CHECK(v && analizza(v->testo, v->len, true));
	CHECK(v && dw_ota_manifesto_scrivi(&M, t, sizeof(t)) == v->len && memcmp(t, v->testo, v->len) == 0);
}

TEST(test_ota_versione)
{
	dw_ota_versione_txt v;
	CHECK(dw_ota_versione_analizza("versione=0.3\nserie=12\nformato_dati=1\nbuild=pubblica\n", 52, &v, mot,
	                               sizeof(mot)));
	CHECK_STR(v.versione, "0.3");
	CHECK(v.serie == 12 && v.formato_dati == 1 && v.build == 0);
	const char *dev = "versione=0.3\r\nserie=12\r\nformato_dati=1\r\nbuild=sviluppo";
	CHECK(dw_ota_versione_analizza(dev, strlen(dev), &v, mot, sizeof(mot)) && v.build == 1);
	const char *vecchia = "versione=0.2\nserie=2\nformato_dati=1\n"; /* prima della tappa 2 */
	CHECK(dw_ota_versione_analizza(vecchia, strlen(vecchia), &v, mot, sizeof(mot)) && v.build == -1);
	const char *no[] = {"serie=12\nformato_dati=1\n", "versione=0.3\nserie=12\nformato_dati=1\nbuild=altro\n",
	                    "versione=0.3\nversione=0.3\nserie=12\nformato_dati=1\n", "versione=0.03\nserie=12\nformato_dati=1\n",
	                    "versione=0.3\nserie=012\nformato_dati=1\n", ""};
	for (size_t i = 0; i < DW_ARRAY_LEN(no); i++)
		CHECK(!dw_ota_versione_analizza(no[i], strlen(no[i]), &v, mot, sizeof(mot)));

	/* coerenza con il manifesto (BASE: canale stabile, serie 12, versione 0.3, formato_dati 1) */
	CHECK(analizza(BASE, strlen(BASE), true));
	dw_ota_versione_txt p = {"0.3", 12, 1, 0};
	CHECK(dw_ota_versione_coerente(&M, DW_OTA_APP_DREAMWARE, &p, true, mot, sizeof(mot)));
	dw_ota_versione_txt x = p;
	x.build = 1; /* stabile con una build di sviluppo: mai */
	CHECK(!dw_ota_versione_coerente(&M, DW_OTA_APP_AGGIORNA, &x, false, mot, sizeof(mot)));
	x = p;
	x.build = -1;
	CHECK(!dw_ota_versione_coerente(&M, DW_OTA_APP_DREAMWARE, &x, false, mot, sizeof(mot)));
	x = p;
	x.serie = 11;
	CHECK(!dw_ota_versione_coerente(&M, DW_OTA_APP_DREAMWARE, &x, false, mot, sizeof(mot)));
	x = p;
	strcpy(x.versione, "0.4");
	CHECK(!dw_ota_versione_coerente(&M, DW_OTA_APP_DREAMWARE, &x, false, mot, sizeof(mot)));
	x = p;
	x.formato_dati = 2;
	CHECK(!dw_ota_versione_coerente(&M, DW_OTA_APP_DREAMWARE, &x, false, mot, sizeof(mot)));
	/* la regola fra due versioni diverse è un'altra: uguale o più alto sì, più basso mai */
	CHECK(dw_ota_formato_ok(1, 1) && dw_ota_formato_ok(2, 1) && dw_ota_formato_ok(9999, 1) && dw_ota_formato_ok(9999, 9999));
	CHECK(!dw_ota_formato_ok(1, 2) && !dw_ota_formato_ok(9998, 9999));
	/* canale prova: sviluppo e pubblica tutte e due, ma --pubblica rifiuta lo sviluppo */
	M.canale = DW_OTA_CANALE_PROVA;
	x = p;
	x.build = 1;
	CHECK(dw_ota_versione_coerente(&M, DW_OTA_APP_DREAMWARE, &x, false, mot, sizeof(mot)));
	CHECK(!dw_ota_versione_coerente(&M, DW_OTA_APP_DREAMWARE, &x, true, mot, sizeof(mot)));
	CHECK(dw_ota_versione_coerente(&M, DW_OTA_APP_DREAMWARE, &p, false, mot, sizeof(mot)));
}

/* legge un file di testo intero (NULL se manca) */
static char *leggi_file(const char *percorso, size_t *len)
{
	FILE *f = fopen(percorso, "rb");
	if (!f)
		return NULL;
	static char dati[8192];
	*len = fread(dati, 1, sizeof(dati) - 1, f);
	fclose(f);
	dati[*len] = '\0';
	return dati;
}

TEST(test_ota_chiavi_compilate)
{
	dw_ota_chiave k[DW_OTA_CHIAVI_MAX];
	size_t n_pub = 99, n_dev = 99;
	CHECK(dw_ota_chiavi_compilate(false, k, &n_pub) == DW_OK);
	/* senza sviluppo: mai la chiave di prova */
	for (size_t i = 0; i < n_pub; i++)
		CHECK(k[i].ruolo != DW_OTA_RUOLO_PROVA);
	/* sul PC la chiave di prova c'è sempre (dwcli e test scelgono a runtime) */
	CHECK(dw_ota_chiave_prova_compilata());
	CHECK(dw_ota_chiavi_compilate(true, k, &n_dev) == DW_OK);
	CHECK(n_dev == n_pub + 1 && k[n_dev - 1].ruolo == DW_OTA_RUOLO_PROVA);
	const dw_ota_chiave prova = k[n_dev - 1];
	CHECK(prova.der_len == DW_P256_SPKI_SIZE && dw_p256_spki_check(prova.der, prova.der_len) == DW_OK);
	/* e la tabella senza sviluppo non ha nemmeno la sua impronta */
	CHECK(dw_ota_chiavi_compilate(false, k, &n_pub) == DW_OK);
	for (size_t i = 0; i < n_pub; i++)
		CHECK(memcmp(k[i].impronta, prova.impronta, 32) != 0);
	/* oggi principale e riserva mancano: una per ogni file che c'è in chiavi/ */
	size_t attese = 0, l;
	char percorso[1024];
	const char *nomi[] = {"ota-principale.pub.pem", "ota-riserva.pub.pem"};
	for (size_t i = 0; i < 2; i++) {
		snprintf(percorso, sizeof(percorso), "%s/%s", DW_TEST_CHIAVI_DIR, nomi[i]);
		attese += leggi_file(percorso, &l) != NULL;
	}
	CHECK(n_pub == attese);

	/* la chiave di prova compilata è quella di chiavi/ota-prova.pub.pem (conversione di CMake contro
	 * quella del core, due strade diverse) */
	snprintf(percorso, sizeof(percorso), "%s/ota-prova.pub.pem", DW_TEST_CHIAVI_DIR);
	char *pem = leggi_file(percorso, &l);
	CHECK(pem != NULL);
	uint8_t der[DW_P256_SPKI_SIZE];
	CHECK(pem && dw_ota_pem_pubblica(pem, l, der) == DW_OK && memcmp(der, prova.der, sizeof(der)) == 0);
	CHECK(pem && strstr(pem, "PRIVATE") == NULL);
	CHECK(!dw_ota_revocata_compilata(prova.impronta));
}

TEST(test_ota_pem)
{
	char pem[600], b64[200];
	uint8_t der[DW_P256_SPKI_SIZE];
	const ota_v_chiave *k = &ota_v_chiavi[OTA_V_RISERVA];
	CHECK(dw_base64_encode(k->der, k->len, b64, sizeof(b64)) > 0);
	/* 64 caratteri per riga, CRLF */
	snprintf(pem, sizeof(pem), "-----BEGIN PUBLIC KEY-----\r\n%.64s\r\n%s\r\n-----END PUBLIC KEY-----\r\n", b64,
	         b64 + 64);
	CHECK(dw_ota_pem_pubblica(pem, strlen(pem), der) == DW_OK && memcmp(der, k->der, k->len) == 0);
	/* con il NUL finale compreso nella lunghezza */
	CHECK(dw_ota_pem_pubblica(pem, strlen(pem) + 1, der) == DW_OK);
	/* qualunque "PRIVATE": rifiutato prima di tutto (intestazione spezzata nel sorgente, così chi cerca
	 * le chiavi private nel repository non trova questo test) */
	snprintf(pem, sizeof(pem), "-----BEGIN PRIV" "ATE KEY-----\n%s\n-----END PRIV" "ATE KEY-----\n", b64);
	CHECK(dw_ota_pem_pubblica(pem, strlen(pem), der) == DW_ERR_REFUSED);
	snprintf(pem, sizeof(pem), "-----BEGIN PUBLIC KEY-----\n%s\n-----END PUBLIC KEY-----\n# PRIVATE\n", b64);
	CHECK(dw_ota_pem_pubblica(pem, strlen(pem), der) == DW_ERR_REFUSED);
	/* testo intorno, due blocchi, base64 rotto, niente fine */
	snprintf(pem, sizeof(pem), "chiave:\n-----BEGIN PUBLIC KEY-----\n%s\n-----END PUBLIC KEY-----\n", b64);
	CHECK(dw_ota_pem_pubblica(pem, strlen(pem), der) == DW_ERR_INVALID);
	snprintf(pem, sizeof(pem), "-----BEGIN PUBLIC KEY-----\n%s\n-----END PUBLIC KEY-----\n-----BEGIN PUBLIC KEY-----\n",
	         b64);
	CHECK(dw_ota_pem_pubblica(pem, strlen(pem), der) == DW_ERR_INVALID);
	snprintf(pem, sizeof(pem), "-----BEGIN PUBLIC KEY-----\n%s!\n-----END PUBLIC KEY-----\n", b64);
	CHECK(dw_ota_pem_pubblica(pem, strlen(pem), der) == DW_ERR_INVALID);
	snprintf(pem, sizeof(pem), "-----BEGIN PUBLIC KEY-----\n%s\n", b64);
	CHECK(dw_ota_pem_pubblica(pem, strlen(pem), der) == DW_ERR_INVALID);
	/* chiave secp256k1: rifiutata */
	CHECK(dw_base64_encode(ota_v_chiavi[OTA_V_K1].der, ota_v_chiavi[OTA_V_K1].len, b64, sizeof(b64)) > 0);
	snprintf(pem, sizeof(pem), "-----BEGIN PUBLIC KEY-----\n%s\n-----END PUBLIC KEY-----\n", b64);
	CHECK(dw_ota_pem_pubblica(pem, strlen(pem), der) == DW_ERR_INVALID);
	CHECK(dw_ota_pem_pubblica(NULL, 10, der) == DW_ERR_INVALID);
}
