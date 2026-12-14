/* SPDX-License-Identifier: AGPL-3.0-or-later
 * File sigillati (dw/sigillo.h). I file congelati di vectors_sigillo.h li ha fatti un altro programma (node:crypto): se
 * uno non si apre più, una versione già uscita ha scritto dati che questa non sa leggere. */
#include "dw/sigillo.h"
#include "dw/crypto.h"
#include "dw/regist.h"
#include "dwtest.h"
#include "vectors_sigillo.h"

#include <stdlib.h>

static dw_sig_fonte fonte(bool segreto)
{
	dw_sig_fonte f;
	memset(&f, 0, sizeof(f));
	f.numero_letto = true;
	memcpy(f.numero, SIGV_NUMERO, sizeof(f.numero));
	if (segreto) {
		f.segreto_stato = DW_SIG_SEG_BUONO;
		memcpy(f.segreto, SIGV_SEGRETO, sizeof(f.segreto));
	}
	return f;
}

/* esito di un'apertura; quando non riesce, in uscita non c'è niente */
static dw_sig_esito apri(const dw_sig_fonte *f, dw_sig_tipo tipo, const uint8_t *b, size_t n)
{
	static uint8_t out[DW_SIG_TESTO_MAX];
	size_t k = n > DW_SIG_EXTRA ? n - DW_SIG_EXTRA : 0, on = 99;
	k = k > sizeof(out) ? sizeof(out) : k;
	memset(out, 0, k);
	dw_sig_esito e = dw_sig_apri(f, tipo, b, n, out, sizeof(out), &on);
	if (e != DW_SIG_OK) {
		uint8_t o = 0;
		for (size_t i = 0; i < k; i++)
			o |= out[i];
		CHECK(on == 0 && o == 0);
	}
	return e;
}

static void congelato(const dw_sig_fonte *f, dw_sig_tipo tipo, const uint8_t *b, size_t n, const char *testo)
{
	uint8_t out[512];
	size_t on = 0;
	CHECK(dw_sig_apri(f, tipo, b, n, out, sizeof(out), &on) == DW_SIG_OK);
	CHECK(on == strlen(testo) && memcmp(out, testo, on) == 0);
}

TEST(test_sigillo_congelati)
{
	dw_sig_fonte solo = fonte(false), tutti = fonte(true);
	char s[DW_SIG_SEGNO_TESTO];
	CHECK(dw_sig_segno_testo(&solo, s) == DW_OK);
	CHECK_STR(s, SIGV_SEGNO);
	for (int i = 0; i < 2; i++) { /* con la ricetta 1 il segreto non conta */
		const dw_sig_fonte *f = i ? &tutti : &solo;
		congelato(f, DW_SIG_REGISTRAZIONE, SIGV_REG, sizeof(SIGV_REG), SIGV_REG_TESTO);
		congelato(f, DW_SIG_TOKEN, SIGV_TOKEN1, sizeof(SIGV_TOKEN1), SIGV_TOKEN_TESTO);
		congelato(f, DW_SIG_ACCOUNT, SIGV_ACCOUNT, sizeof(SIGV_ACCOUNT), SIGV_ACCOUNT_TESTO);
	}
	congelato(&tutti, DW_SIG_TOKEN, SIGV_TOKEN2, sizeof(SIGV_TOKEN2), SIGV_TOKEN_TESTO);
	/* formato 1, il testo in chiaro della 1.0: non è una busta, e si legge con la funzione di sempre */
	CHECK(!dw_sig_e_busta(SIGV_REG_TESTO, strlen(SIGV_REG_TESTO)) && !dw_sig_e_busta(SIGV_ACCOUNT_TESTO, 12));
	dw_registration r;
	CHECK(dw_registration_from_text(SIGV_REG_TESTO, strlen(SIGV_REG_TESTO), &r) == DW_OK && r.mac[0] == 0x02);
	/* una 1.0 rimessa sopra che trova un file sigillato lo scarta e basta */
	CHECK(dw_registration_from_text((const char *)SIGV_REG, sizeof(SIGV_REG), &r) != DW_OK);
}

TEST(test_sigillo_copia)
{
	uint8_t s[DW_SIG_SEGRETO], b[DW_SIG_COPIA];
	CHECK(sizeof(SIGV_COPIA) == DW_SIG_COPIA && dw_sig_copia_leggi(SIGV_COPIA, sizeof(SIGV_COPIA), s));
	CHECK(memcmp(s, SIGV_SEGRETO, sizeof(s)) == 0);
	CHECK(dw_sig_copia_scrivi(SIGV_SEGRETO, b) == DW_OK);
	CHECK(memcmp(b, SIGV_COPIA, sizeof(b)) == 0);
	for (size_t i = 0; i < 8 * sizeof(b); i++) { /* ogni bit cambiato, ogni taglio: rovinata, e il segreto non esce */
		b[i / 8] ^= (uint8_t)(1u << (i % 8));
		CHECK(!dw_sig_copia_leggi(b, sizeof(b), s) && s[0] == 0 && memcmp(s, s + 1, sizeof(s) - 1) == 0);
		b[i / 8] ^= (uint8_t)(1u << (i % 8));
	}
	for (size_t n = 0; n < sizeof(b); n++)
		CHECK(!dw_sig_copia_leggi(b, n, s));
}

TEST(test_sigillo_giro)
{
	static uint8_t testo[20 * 1024], busta[sizeof(testo) + DW_SIG_EXTRA], due[sizeof(busta)], out[sizeof(testo)];
	static const size_t MISURE[] = {0, 1, 12, 15, 16, 17, 220, 602, 4096, sizeof(testo)};
	for (size_t i = 0; i < sizeof(testo); i++)
		testo[i] = (uint8_t)(i * 31 + 7);
	dw_sig_fonte f = fonte(true);
	for (int tipo = DW_SIG_REGISTRAZIONE; tipo <= DW_SIG_ACCOUNT; tipo++)
		for (int ric = DW_SIG_R_NUMERO; ric <= DW_SIG_R_SEGRETO; ric++)
			for (size_t m = 0; m < DW_ARRAY_LEN(MISURE); m++) {
				size_t n = 0, n2 = 0, on = 0, len = MISURE[m];
				CHECK(dw_sig_chiudi(&f, (dw_sig_ricetta)ric, (dw_sig_tipo)tipo, testo, len, busta, sizeof(busta), &n) == DW_OK);
				CHECK(n == len + DW_SIG_EXTRA && dw_sig_e_busta(busta, n) && dw_sig_ricetta_di(busta, n) == ric);
				CHECK(busta[4] == 2); /* il formato della busta non segue DW_FORMATO_DATI */
				CHECK(dw_sig_apri(&f, (dw_sig_tipo)tipo, busta, n, out, sizeof(out), &on) == DW_SIG_OK);
				CHECK(on == len && memcmp(out, testo, len) == 0);
				/* numero casuale nuovo ogni volta: stesso testo, busta diversa */
				CHECK(dw_sig_chiudi(&f, (dw_sig_ricetta)ric, (dw_sig_tipo)tipo, testo, len, due, sizeof(due), &n2) == DW_OK);
				CHECK(n2 == n && memcmp(busta + 28, due + 28, 12) != 0);
				/* un altro tipo non si apre, e il nome sbagliato non aiuta */
				CHECK(apri(&f, (dw_sig_tipo)(tipo % 3 + 1), busta, n) == DW_SIG_ROVINATO);
			}
}

TEST(test_sigillo_ogni_bit)
{
	dw_sig_fonte f = fonte(true), solo = fonte(false);
	uint8_t b[sizeof(SIGV_TOKEN2) + 1];
	for (int r = 0; r < 2; r++) {
		const uint8_t *orig = r ? SIGV_TOKEN2 : SIGV_TOKEN1;
		const size_t n = sizeof(SIGV_TOKEN2);
		for (size_t bit = 0; bit < n * 8; bit++) {
			memcpy(b, orig, n);
			b[bit / 8] ^= (uint8_t)(1u << (bit % 8));
			dw_sig_esito e = apri(&f, DW_SIG_TOKEN, b, n);
			CHECK(e != DW_SIG_OK && e != DW_SIG_NON_ADESSO);
			/* "più nuovo" solo dai byte 4 e 5; "chiave persa" solo dai byte 20-27, o dal 5 che cambia ricetta */
			if (e == DW_SIG_PIU_NUOVO)
				CHECK(bit / 8 == 4 || bit / 8 == 5);
			if (e == DW_SIG_CHIAVE_PERSA)
				CHECK((r == 1 && bit / 8 >= 20 && bit / 8 < 28) || bit / 8 == 5);
		}
		for (size_t k = 0; k < n; k++) /* tagliato in ogni punto */
			CHECK(apri(&f, DW_SIG_TOKEN, orig, k) == DW_SIG_ROVINATO);
		memcpy(b, orig, n);
		b[n] = 0;
		CHECK(apri(&f, DW_SIG_TOKEN, b, n + 1) == DW_SIG_ROVINATO); /* e con un byte in più */
	}
	CHECK(apri(&solo, DW_SIG_TOKEN, SIGV_TOKEN2, sizeof(SIGV_TOKEN2)) == DW_SIG_CHIAVE_PERSA); /* il solo numero non basta */
}

TEST(test_sigillo_perche)
{
	dw_sig_fonte f = fonte(true);
	uint8_t b[sizeof(SIGV_TOKEN2)], out[256];
	size_t on = 0;
	/* formato e ricetta di domani, anche con una testa diversa dopo i primi 28 byte */
	memcpy(b, SIGV_TOKEN2, sizeof(b));
	b[4] = 3;
	CHECK(apri(&f, DW_SIG_TOKEN, b, sizeof(b)) == DW_SIG_PIU_NUOVO && apri(&f, DW_SIG_TOKEN, b, 28) == DW_SIG_PIU_NUOVO);
	CHECK(dw_sig_ricetta_di(b, sizeof(b)) == 0);
	b[4] = 2;
	b[5] = 3;
	CHECK(apri(&f, DW_SIG_TOKEN, b, sizeof(b)) == DW_SIG_PIU_NUOVO && dw_sig_ricetta_di(b, sizeof(b)) == 0);
	b[4] = 1; /* mai esistito come busta */
	CHECK(apri(&f, DW_SIG_TOKEN, b, sizeof(b)) == DW_SIG_ROVINATO);
	CHECK(apri(&f, DW_SIG_TOKEN, (const uint8_t *)SIGV_TOKEN_TESTO, strlen(SIGV_TOKEN_TESTO)) == DW_SIG_ROVINATO);

	/* segreto: manca davvero, adesso non si legge, è un altro */
	f.segreto_stato = DW_SIG_SEG_MANCA;
	CHECK(apri(&f, DW_SIG_TOKEN, SIGV_TOKEN2, sizeof(SIGV_TOKEN2)) == DW_SIG_CHIAVE_PERSA);
	f.segreto_stato = DW_SIG_SEG_ERRORE;
	CHECK(apri(&f, DW_SIG_TOKEN, SIGV_TOKEN2, sizeof(SIGV_TOKEN2)) == DW_SIG_NON_ADESSO);
	CHECK(apri(&f, DW_SIG_TOKEN, SIGV_TOKEN1, sizeof(SIGV_TOKEN1)) == DW_SIG_OK); /* alla ricetta 1 non serve */
	f.segreto_stato = DW_SIG_SEG_BUONO;
	f.segreto[0] ^= 1;
	CHECK(apri(&f, DW_SIG_TOKEN, SIGV_TOKEN2, sizeof(SIGV_TOKEN2)) == DW_SIG_CHIAVE_PERSA);

	/* numero che non si legge, o che non vale: mai aprire e mai sigillare, neanche in chiaro */
	static const uint8_t RIEMPI[] = {0x00, 0xFF};
	for (int i = 0; i < 3; i++) {
		dw_sig_fonte g = fonte(true);
		size_t n = 99;
		char s[DW_SIG_SEGNO_TESTO] = "x";
		if (i < 2)
			memset(g.numero, RIEMPI[i], sizeof(g.numero));
		else
			g.numero_letto = false;
		CHECK(apri(&g, DW_SIG_TOKEN, SIGV_TOKEN1, sizeof(SIGV_TOKEN1)) == DW_SIG_NON_ADESSO);
		CHECK(dw_sig_chiudi(&g, DW_SIG_R_NUMERO, DW_SIG_ACCOUNT, "abc", 3, out, sizeof(out), &n) == DW_ERR_INVALID && n == 0);
		CHECK(dw_sig_segno_testo(&g, s) == DW_ERR_INVALID && s[0] == '\0');
	}
	/* un'altra PSVITA con il file rinominato */
	dw_sig_fonte altra = fonte(true);
	altra.numero[3] ^= 0x10;
	CHECK(apri(&altra, DW_SIG_TOKEN, SIGV_TOKEN1, sizeof(SIGV_TOKEN1)) == DW_SIG_ROVINATO);

	/* niente ripieghi: senza segreto la ricetta 2 non sigilla, e la misura si controlla */
	dw_sig_fonte solo = fonte(false);
	CHECK(dw_sig_chiudi(&solo, DW_SIG_R_SEGRETO, DW_SIG_TOKEN, "abc", 3, out, sizeof(out), &on) == DW_ERR_INVALID);
	CHECK(dw_sig_chiudi(&solo, (dw_sig_ricetta)3, DW_SIG_TOKEN, "abc", 3, out, sizeof(out), &on) == DW_ERR_INVALID);
	CHECK(dw_sig_chiudi(&solo, DW_SIG_R_NUMERO, (dw_sig_tipo)4, "abc", 3, out, sizeof(out), &on) == DW_ERR_INVALID);
	CHECK(dw_sig_chiudi(&solo, DW_SIG_R_NUMERO, DW_SIG_TOKEN, "abc", 3, out, 3 + DW_SIG_EXTRA - 1, &on) == DW_ERR_BUFFER);
	CHECK(dw_sig_chiudi(&solo, DW_SIG_R_NUMERO, DW_SIG_TOKEN, "abc", 3, out, 3 + DW_SIG_EXTRA, &on) == DW_OK && on == 59);
	CHECK(dw_sig_chiudi(&solo, DW_SIG_R_NUMERO, DW_SIG_TOKEN, out, DW_SIG_TESTO_MAX + 1, out, sizeof(out), &on) == DW_ERR_INVALID);
	CHECK(dw_sig_apri(&solo, DW_SIG_TOKEN, SIGV_TOKEN1, sizeof(SIGV_TOKEN1), out, 10, &on) == DW_SIG_ROVINATO && on == 0);
}

static bool nome(const char *t, dw_sig_tipo tipo, bool sig, bool tmp, const char *segno)
{
	dw_sig_nome_letto n;
	return dw_sig_nome_leggi(t, &n) && n.tipo == tipo && n.sigillato == sig && n.tmp == tmp && strcmp(n.segno, segno) == 0;
}

TEST(test_sigillo_nomi)
{
	static const uint8_t MAC[6] = {0x02, 0x00, 0x5e, 0x10, 0x20, 0x3f};
	char t[DW_SIG_NOME_MAX];
	CHECK(dw_sig_nome(DW_SIG_REGISTRAZIONE, MAC, NULL, t, sizeof(t)));
	CHECK_STR(t, "02005e10203f.dwreg");
	CHECK(dw_sig_nome(DW_SIG_REGISTRAZIONE, MAC, "25c25bee", t, sizeof(t)));
	CHECK_STR(t, "02005e10203f-25c25bee.dwreg");
	CHECK(dw_sig_nome(DW_SIG_TOKEN, NULL, NULL, t, sizeof(t)));
	CHECK_STR(t, "psn-token.dat");
	CHECK(dw_sig_nome(DW_SIG_TOKEN, NULL, "25c25bee", t, sizeof(t)));
	CHECK_STR(t, "psn-token-25c25bee.dat");
	CHECK(dw_sig_nome(DW_SIG_ACCOUNT, NULL, "", t, sizeof(t)));
	CHECK_STR(t, "account.txt");
	CHECK(dw_sig_nome(DW_SIG_ACCOUNT, NULL, "25c25bee", t, sizeof(t)));
	CHECK_STR(t, "account-25c25bee.dat");
	CHECK(!dw_sig_nome(DW_SIG_ACCOUNT, NULL, "25c25bee", t, 20) && t[0] == '\0'); /* non ci sta il NUL */
	CHECK(!dw_sig_nome(DW_SIG_REGISTRAZIONE, NULL, NULL, t, sizeof(t)));

	CHECK(nome("02005e10203f.dwreg", DW_SIG_REGISTRAZIONE, false, false, ""));
	CHECK(nome("02005E10203F.DWREG.tmp", DW_SIG_REGISTRAZIONE, false, true, ""));
	CHECK(nome("02005e10203f-25C25BEE.dwreg", DW_SIG_REGISTRAZIONE, true, false, "25c25bee"));
	CHECK(nome("02005e10203f-25c25bee.dwreg.tmp", DW_SIG_REGISTRAZIONE, true, true, "25c25bee"));
	CHECK(nome("psn-token.dat", DW_SIG_TOKEN, false, false, "") && nome("psn-token.dat.tmp", DW_SIG_TOKEN, false, true, ""));
	CHECK(nome("psn-token-00000001.dat.tmp", DW_SIG_TOKEN, true, true, "00000001"));
	CHECK(nome("account.txt", DW_SIG_ACCOUNT, false, false, "") && nome("account-abcdef01.dat", DW_SIG_ACCOUNT, true, false, "abcdef01"));
	dw_sig_nome_letto n;
	CHECK(dw_sig_nome_leggi("02005e10203f-25c25bee.dwreg", &n) && memcmp(n.mac, MAC, 6) == 0);

	static const char *const ALTRI[] = {"", ".tmp", "settings.txt", "settings.txt.tmp", "ultima_partita.log", "dwps.pending", ".dwreg",
	                                    "copia.dwreg", "02005e10203.dwreg", "02005e10203g.dwreg", "02005e10203f.dwreg.bak",
	                                    "02005e10203f-25c25be.dwreg", "02005e10203f-25c25beef.dwreg", "02005e10203f-.dwreg",
	                                    "02005e10203f-25c25bee.dat", "account.dat", "account-25c25bee.txt", "psn-token-25c25bex.dat",
	                                    "psn-token", "psn-token-", "02005e10203f-25c25bee.dwreg.tmp.tmp", "regist-02005e10203f.bin"};
	for (size_t i = 0; i < DW_ARRAY_LEN(ALTRI); i++)
		CHECK(!dw_sig_nome_leggi(ALTRI[i], &n) && n.tipo == 0 && n.segno[0] == '\0');
	CHECK(!dw_sig_nome_leggi(NULL, &n));
	for (int e = DW_SIG_OK; e <= DW_SIG_ROVINATO; e++)
		CHECK(dw_sig_esito_nome((dw_sig_esito)e)[0] != '?');
	CHECK_STR(dw_sig_esito_nome((dw_sig_esito)99), "?");
}
