/* SPDX-License-Identifier: AGPL-3.0-or-later
 * Testi a schermo che vengono da fuori (il nome della rete Wi-Fi): ripuliti e tagliati alla
 * larghezza della riga con "…", mai a metà di un carattere (dw/uitext.h). */
#include "dw/uitext.h"
#include "dwtest.h"

/* misura finta: 10 px per carattere (i byte di continuazione UTF-8 non contano); conta le
 * chiamate per vedere che il taglio non misura all'infinito */
static int g_calls;

static int measure10(void *user, const char *t)
{
	(void)user;
	g_calls++;
	int w = 0;
	for (const unsigned char *p = (const unsigned char *)t; *p; p++)
		if ((*p & 0xC0) != 0x80)
			w += 10;
	return w;
}

TEST(test_text_printable)
{
	char out[40];
	dw_text_printable(out, sizeof(out), "Casa\x01Mia\x7f\t");
	CHECK_STR(out, "Casa?Mia??");
	dw_text_printable(out, sizeof(out), "Città più bella");
	CHECK_STR(out, "Città più bella"); /* l'UTF-8 resta */
	dw_text_printable(out, sizeof(out), NULL);
	CHECK_STR(out, "");
	/* out corto: mai a metà di "à" (due byte) */
	char s4[4];
	dw_text_printable(s4, sizeof(s4), "\xC3\xA0\xC3\xA0");
	CHECK_STR(s4, "\xC3\xA0");
	char s1[1];
	dw_text_printable(s1, sizeof(s1), "abc");
	CHECK_STR(s1, "");
	char s5[5];
	dw_text_printable(s5, sizeof(s5), "abcdef");
	CHECK_STR(s5, "abcd");
}

TEST(test_text_fit)
{
	char out[96];
	/* sta: intero, niente taglio */
	CHECK(!dw_text_fit(out, sizeof(out), "CasaMia", 100, measure10, NULL));
	CHECK_STR(out, "CasaMia");
	CHECK(!dw_text_fit(out, sizeof(out), "", 100, measure10, NULL));
	CHECK_STR(out, "");
	/* largo esattamente quanto la riga: intero */
	CHECK(!dw_text_fit(out, sizeof(out), "0123456789", 100, measure10, NULL));
	CHECK_STR(out, "0123456789");
	/* troppo largo: il prefisso più lungo che con "…" sta (9 caratteri + "…" = 100 px) */
	CHECK(dw_text_fit(out, sizeof(out), "Vodafone-A12345678", 100, measure10, NULL));
	CHECK_STR(out, "Vodafone-\xE2\x80\xA6");
	CHECK(measure10(NULL, out) <= 100);
	/* la riga del menu in gioco: l'etichetta resta, si taglia il nome */
	CHECK(dw_text_fit(out, sizeof(out), "Wi-Fi: Vodafone-A12345678", 160, measure10, NULL));
	CHECK_STR(out, "Wi-Fi: Vodafone\xE2\x80\xA6");
	/* niente spazi prima di "…" */
	CHECK(dw_text_fit(out, sizeof(out), "Ospiti di casa", 80, measure10, NULL));
	CHECK_STR(out, "Ospiti\xE2\x80\xA6");
	/* UTF-8: "à" (due byte) e un'emoji (quattro) restano interi */
	CHECK(dw_text_fit(out, sizeof(out), "Città più bella", 60, measure10, NULL));
	CHECK_STR(out, "Città\xE2\x80\xA6");
	CHECK(dw_text_fit(out, sizeof(out), "Casa\xF0\x9F\x98\x80Mia", 60, measure10, NULL));
	CHECK_STR(out, "Casa\xF0\x9F\x98\x80\xE2\x80\xA6");
	CHECK(dw_text_fit(out, sizeof(out), "Casa\xF0\x9F\x98\x80Mia", 50, measure10, NULL));
	CHECK_STR(out, "Casa\xE2\x80\xA6");
	/* nemmeno "…" ci sta: vuoto, ma tagliato */
	CHECK(dw_text_fit(out, sizeof(out), "CasaMia", 5, measure10, NULL));
	CHECK_STR(out, "");
	/* solo "…" */
	CHECK(dw_text_fit(out, sizeof(out), "CasaMia", 10, measure10, NULL));
	CHECK_STR(out, "\xE2\x80\xA6");
	/* sta nella riga ma non in out (8 byte): "Casa" + "…" (3 byte) + fine */
	char s8[8];
	CHECK(dw_text_fit(s8, sizeof(s8), "CasaMiaLunga", 1000, measure10, NULL));
	CHECK_STR(s8, "Casa\xE2\x80\xA6");
	/* out da 4 byte: solo "…" (3 byte) con la fine; da 3 nemmeno quello */
	char s4[4], s3[3];
	CHECK(dw_text_fit(s4, sizeof(s4), "CasaMia", 1000, measure10, NULL));
	CHECK_STR(s4, "\xE2\x80\xA6");
	CHECK(dw_text_fit(s3, sizeof(s3), "CasaMia", 1000, measure10, NULL));
	CHECK_STR(s3, "");
	/* nome di rete di 32 caratteri: poche misure (si ferma al primo prefisso che non sta) */
	g_calls = 0;
	CHECK(dw_text_fit(out, sizeof(out), "Wi-Fi: ABCDEFGHIJKLMNOPQRSTUVWXYZ012345", 120, measure10, NULL));
	CHECK_STR(out, "Wi-Fi: ABCD\xE2\x80\xA6");
	CHECK(g_calls <= 14);
	/* argomenti mancanti */
	CHECK(!dw_text_fit(out, sizeof(out), NULL, 100, measure10, NULL));
	CHECK_STR(out, "");
	CHECK(!dw_text_fit(out, sizeof(out), "abc", 100, NULL, NULL));
	CHECK_STR(out, "");
	CHECK(!dw_text_fit(out, 0, "abc", 100, measure10, NULL));
}
