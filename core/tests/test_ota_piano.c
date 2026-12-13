/* SPDX-License-Identifier: AGPL-3.0-or-later
 * Test del piano dello scaricamento OTA (dw/ota_piano.h, tappa 3): indirizzi dei canali (e che passino
 * le regole di dw/scarico.h), condizioni (batteria, caricatore, spazio 3 volte il pacchetto e almeno
 * 32 MB) e stato "pronto" scritto e riletto. Niente rete né file. */
#include "dw/ota_piano.h"
#include "dw/scarico.h"
#include "dwtest.h"

#include <stdint.h>
#include <stdio.h>
#include <string.h>

#define REPO "https://github.com/esempio/prova"

TEST(test_ota_piano_indirizzi)
{
	char u[DW_URL_MAX];
	dw_url x;
	/* canale prova: il repository di locale.txt, o nessun indirizzo se non c'è */
	const char *prova = dw_ota_canale_repo(DW_OTA_CANALE_PROVA);
	if (DW_TEST_REPO_PROVA[0]) {
		CHECK_STR(prova ? prova : "", "https://github.com/" DW_TEST_REPO_PROVA);
		CHECK(dw_ota_url_ultimo(prova, DW_OTA_NOME_MANIFESTO, u, sizeof(u)) && dw_scarico_url_ammesso(u, &x) == DW_URL_OK);
	} else {
		CHECK(prova == NULL);
	}
	/* canale stabile: un indirizzo solo, compilato. Chi ha la 1.0 cerca qui per sempre */
	const char *stabile = dw_ota_canale_repo(DW_OTA_CANALE_STABILE);
	CHECK_STR(stabile ? stabile : "", "https://github.com/dreamware-app/dreamware");
	CHECK(dw_ota_url_ultimo(stabile, DW_OTA_NOME_MANIFESTO, u, sizeof(u)) && dw_scarico_url_ammesso(u, &x) == DW_URL_OK);
	CHECK(dw_ota_canale_repo((dw_ota_canale)7) == NULL);

	/* ultima uscita: manifest.txt e manifest.sig */
	CHECK(dw_ota_url_ultimo(REPO, DW_OTA_NOME_MANIFESTO, u, sizeof(u)));
	CHECK_STR(u, REPO "/releases/latest/download/manifest.txt");
	CHECK(dw_scarico_url_ammesso(u, &x) == DW_URL_OK);
	CHECK_STR(x.host, "github.com");
	CHECK_STR(x.percorso, "/esempio/prova/releases/latest/download/manifest.txt");
	CHECK(dw_ota_url_ultimo(REPO, DW_OTA_NOME_FIRMA, u, sizeof(u)));
	CHECK_STR(u, REPO "/releases/latest/download/manifest.sig");

	/* file dal tag del manifesto, nome dell'asset dalla regola della tappa 2 */
	char a[DW_OTA_ASSET_MAX];
	CHECK(dw_ota_nome_asset(DW_OTA_APP_DREAMWARE, DW_OTA_CANALE_PROVA, "fonts/prova-grande.bin", a, sizeof(a)));
	CHECK(dw_ota_url_asset(REPO, "prova-4", a, u, sizeof(u)));
	CHECK_STR(u, REPO "/releases/download/prova-4/dreamware-fonts.prova-grande.bin");
	CHECK(dw_scarico_url_ammesso(u, &x) == DW_URL_OK);
	CHECK(dw_ota_nome_asset(DW_OTA_APP_AGGIORNA, DW_OTA_CANALE_PROVA, "eboot.bin", a, sizeof(a)));
	CHECK(dw_ota_url_asset(REPO, "v0.3", a, u, sizeof(u)));
	CHECK_STR(u, REPO "/releases/download/v0.3/aggiorna-eboot.bin");

	/* repository: solo https://github.com/<proprietario>/<repository> */
	static const char *const REPO_NO[] = {
		NULL,
		"",
		"http://github.com/esempio/prova",
		"https://github.com.evil.com/esempio/prova",
		"https://github.com@evil.com/esempio/prova",
		"https://evil.com/esempio/prova",
		"https://github.com/esempio/prova/",
		"https://github.com/esempio",
		"https://github.com/esempio/",
		"https://github.com//prova",
		"https://github.com/esempio/prova/releases",
		"https://github.com/esempio/prova ota",
		"https://github.com/esempio/x?y=1",
		"https://github.com/esempi%6F/x",
	};
	for (size_t i = 0; i < sizeof(REPO_NO) / sizeof(REPO_NO[0]); i++) {
		strcpy(u, "x");
		CHECK(!dw_ota_url_ultimo(REPO_NO[i], DW_OTA_NOME_MANIFESTO, u, sizeof(u)));
		CHECK_STR(u, "");
		CHECK(!dw_ota_url_asset(REPO_NO[i], "prova-4", "dreamware-eboot.bin", u, sizeof(u)));
	}
	/* nomi, tag e asset */
	static const char *const NOMI_NO[] = {NULL, "", "a/b", "a b", "manifest.txt?x", "%2e", "a@b", "a#b", "\xc3\xa8"};
	for (size_t i = 0; i < sizeof(NOMI_NO) / sizeof(NOMI_NO[0]); i++) {
		CHECK(!dw_ota_url_ultimo(REPO, NOMI_NO[i], u, sizeof(u)));
		CHECK(!dw_ota_url_asset(REPO, "prova-4", NOMI_NO[i], u, sizeof(u)));
	}
	static const char *const TAG_NO[] = {NULL, "", "..", "a..b", "a/b", "-a", ".a", "a b", "prova-4?x",
	                                     "123456789012345678901234567890123"};
	for (size_t i = 0; i < sizeof(TAG_NO) / sizeof(TAG_NO[0]); i++)
		CHECK(!dw_ota_url_asset(REPO, TAG_NO[i], "dreamware-eboot.bin", u, sizeof(u)));
	char lungo[DW_OTA_ASSET_MAX + 1];
	memset(lungo, 'a', sizeof(lungo) - 1);
	lungo[sizeof(lungo) - 1] = '\0';
	CHECK(!dw_ota_url_asset(REPO, "prova-4", lungo, u, sizeof(u)));
	/* spazio che non basta: niente indirizzo tagliato */
	char poco[40];
	strcpy(poco, "x");
	CHECK(!dw_ota_url_ultimo(REPO, DW_OTA_NOME_MANIFESTO, poco, sizeof(poco)));
	CHECK_STR(poco, "");
	size_t giusto = strlen(REPO "/releases/download/prova-4/dreamware-eboot.bin") + 1;
	CHECK(dw_ota_url_asset(REPO, "prova-4", "dreamware-eboot.bin", u, giusto));
	CHECK(!dw_ota_url_asset(REPO, "prova-4", "dreamware-eboot.bin", u, giusto - 1));
	CHECK_STR(u, "");
	CHECK(!dw_ota_url_ultimo(REPO, DW_OTA_NOME_MANIFESTO, NULL, 10));
	CHECK(!dw_ota_url_asset(REPO, "prova-4", "x", u, 0));
}

/* "X" e "X.part" della stessa app finirebbero sullo stesso file della cartella di scarico */
static void file_nome(dw_ota_manifesto *m, dw_ota_app app, const char *nome)
{
	dw_ota_file *f = &m->file[m->n_file++];
	memset(f, 0, sizeof(*f));
	f->app = app;
	strcpy(f->nome, nome);
	f->byte = 1;
}

TEST(test_ota_piano_scontro)
{
	static dw_ota_manifesto m;
	memset(&m, 0, sizeof(m));
	size_t a = 99, b = 99;
	file_nome(&m, DW_OTA_APP_DREAMWARE, "eboot.bin");
	file_nome(&m, DW_OTA_APP_DREAMWARE, "fonts/a.bin");
	file_nome(&m, DW_OTA_APP_AGGIORNA, "fonts/a.bin.part"); /* altra app: niente scontro */
	file_nome(&m, DW_OTA_APP_DREAMWARE, "fonts/b.part");    /* "fonts/b" non c'è */
	CHECK(!dw_ota_scontro_part(&m, &a, &b));
	CHECK(a == 99 && b == 99);
	file_nome(&m, DW_OTA_APP_DREAMWARE, "fonts/A.BIN.Part"); /* ux0 confonde le maiuscole */
	CHECK(dw_ota_scontro_part(&m, &a, &b));
	CHECK(a == 1 && b == 4);
	m.n_file = 4;
	file_nome(&m, DW_OTA_APP_AGGIORNA, "fonts/a.bin");
	CHECK(dw_ota_scontro_part(&m, NULL, NULL));
	CHECK(!dw_ota_scontro_part(NULL, &a, &b));
}

TEST(test_ota_piano_condizioni)
{
	const uint64_t MB = 1024u * 1024u;
	CHECK(dw_ota_spazio_richiesto(0) == 32 * MB);
	CHECK(dw_ota_spazio_richiesto(10 * MB) == 32 * MB);
	CHECK(dw_ota_spazio_richiesto(11 * MB) == 33 * MB);
	CHECK(dw_ota_spazio_richiesto(6 * MB + 1) == 32 * MB);
	CHECK(dw_ota_spazio_richiesto(100 * MB) == 300 * MB);
	CHECK(dw_ota_spazio_richiesto(UINT64_MAX / 2) == UINT64_MAX); /* niente traboccamento */
	CHECK(dw_ota_spazio_richiesto(UINT64_MAX) == UINT64_MAX);

	dw_ota_condizioni c = {true, 80, false, (int64_t)(64 * MB), 10 * MB};
	dw_ota_condizioni_esito e = dw_ota_condizioni_valuta(&c);
	CHECK(e.wifi && e.batteria && e.spazio && e.tutte);
	CHECK(e.spazio_richiesto == 32 * MB);
	/* Wi-Fi */
	c.wifi = false;
	e = dw_ota_condizioni_valuta(&c);
	CHECK(!e.wifi && e.batteria && e.spazio && !e.tutte);
	c.wifi = true;
	/* batteria: almeno 50% o caricatore */
	c.batteria = 50;
	CHECK(dw_ota_condizioni_valuta(&c).batteria);
	c.batteria = 49;
	e = dw_ota_condizioni_valuta(&c);
	CHECK(!e.batteria && !e.tutte);
	c.alimentatore = true;
	CHECK(dw_ota_condizioni_valuta(&c).tutte);
	c.batteria = -1; /* non letta: basta il caricatore */
	CHECK(dw_ota_condizioni_valuta(&c).batteria);
	c.alimentatore = false;
	CHECK(!dw_ota_condizioni_valuta(&c).batteria);
	c.batteria = 101; /* fuori scala: non vale */
	CHECK(!dw_ota_condizioni_valuta(&c).batteria);
	c.batteria = 100;
	CHECK(dw_ota_condizioni_valuta(&c).batteria);
	/* spazio: 3 volte il pacchetto, almeno 32 MB */
	c.pacchetto = 20 * MB;
	c.libero = (int64_t)(60 * MB);
	e = dw_ota_condizioni_valuta(&c);
	CHECK(e.spazio && e.spazio_richiesto == 60 * MB);
	c.libero = (int64_t)(60 * MB) - 1;
	e = dw_ota_condizioni_valuta(&c);
	CHECK(!e.spazio && !e.tutte);
	c.pacchetto = 0;
	c.libero = (int64_t)(32 * MB);
	CHECK(dw_ota_condizioni_valuta(&c).spazio);
	c.libero = (int64_t)(32 * MB) - 1;
	CHECK(!dw_ota_condizioni_valuta(&c).spazio);
	c.libero = -1; /* non letto */
	CHECK(!dw_ota_condizioni_valuta(&c).spazio);
	c.libero = INT64_MAX;
	c.pacchetto = UINT64_MAX;
	CHECK(!dw_ota_condizioni_valuta(&c).spazio);
	e = dw_ota_condizioni_valuta(NULL);
	CHECK(!e.tutte && !e.wifi && !e.batteria && !e.spazio);
}

TEST(test_ota_piano_pronto)
{
	dw_ota_pronto p, q;
	memset(&p, 0, sizeof(p));
	for (int i = 0; i < DW_SHA256_SIZE; i++)
		p.manifesto[i] = (uint8_t)(i * 7 + 1);
	p.canale = DW_OTA_CANALE_PROVA;
	p.serie = 4;
	strcpy(p.tag, "prova-4");
	p.file = 7;
	p.byte = 6291821;
	char t[DW_OTA_PRONTO_TESTO_MAX];
	size_t n = dw_ota_pronto_testo(&p, t, sizeof(t));
	CHECK(n > 0 && n == strlen(t));
	CHECK_STR(t, "formato=1\n"
	             "manifesto=01080f161d242b323940474e555c636a71787f868d949ba2a9b0b7bec5ccd3da\n"
	             "canale=prova\nserie=4\ntag=prova-4\nfile=7\nbyte=6291821\n");
	CHECK(dw_ota_pronto_leggi(t, n, &q));
	CHECK(memcmp(q.manifesto, p.manifesto, DW_SHA256_SIZE) == 0);
	CHECK(q.canale == DW_OTA_CANALE_PROVA && q.serie == 4 && q.file == 7 && q.byte == 6291821);
	CHECK_STR(q.tag, "prova-4");
	/* i valori più grandi stanno nel testo */
	p.canale = DW_OTA_CANALE_STABILE;
	p.serie = DW_OTA_SERIE_MAX;
	memset(p.tag, 'a', DW_OTA_TAG_MAX);
	p.tag[DW_OTA_TAG_MAX] = '\0';
	p.file = DW_OTA_FILE_MAX;
	p.byte = DW_OTA_TOTALE_BYTE_MAX;
	n = dw_ota_pronto_testo(&p, t, sizeof(t));
	CHECK(n > 0 && dw_ota_pronto_leggi(t, n, &q) && q.canale == DW_OTA_CANALE_STABILE && q.serie == DW_OTA_SERIE_MAX);
	CHECK(dw_ota_pronto_testo(&p, t, n) == 0); /* manca il posto del NUL */
	CHECK_STR(t, "");
	/* valori fuori regola: niente testo */
	dw_ota_pronto r = p;
	r.serie = 0;
	CHECK(dw_ota_pronto_testo(&r, t, sizeof(t)) == 0);
	r = p;
	r.file = DW_OTA_FILE_MAX + 1;
	CHECK(dw_ota_pronto_testo(&r, t, sizeof(t)) == 0);
	r = p;
	r.byte = (uint64_t)DW_OTA_TOTALE_BYTE_MAX + 1;
	CHECK(dw_ota_pronto_testo(&r, t, sizeof(t)) == 0);
	r = p;
	strcpy(r.tag, "a..b");
	CHECK(dw_ota_pronto_testo(&r, t, sizeof(t)) == 0);
	r = p;
	r.canale = (dw_ota_canale)2;
	CHECK(dw_ota_pronto_testo(&r, t, sizeof(t)) == 0);
	CHECK(dw_ota_pronto_testo(NULL, t, sizeof(t)) == 0);

	/* lettura severa */
#define H64 "0000000000000000000000000000000000000000000000000000000000000000"
#define BUONO "formato=1\nmanifesto=" H64 "\ncanale=prova\nserie=4\ntag=prova-4\nfile=0\nbyte=0\n"
	CHECK(dw_ota_pronto_leggi(BUONO, strlen(BUONO), &q) && q.file == 0 && q.byte == 0);
	static const char *const SI[] = {
		/* ordine diverso e una chiave di una versione successiva */
		"tag=prova-4\nserie=4\ncanale=prova\nformato=1\nnuova_chiave=xyz\nmanifesto=" H64 "\nfile=0\nbyte=0\n",
		"formato=1\nmanifesto=" H64 "\ncanale=prova\nserie=4\ntag=prova-4\nfile=0\nbyte=0\naltro=\n",
	};
	for (size_t i = 0; i < sizeof(SI) / sizeof(SI[0]); i++)
		CHECK(dw_ota_pronto_leggi(SI[i], strlen(SI[i]), &q));
	static const char *const NO[] = {
		"",
		"formato=1\nmanifesto=" H64 "\ncanale=prova\nserie=4\ntag=prova-4\nfile=0\nbyte=0", /* senza LF finale */
		"formato=1\nmanifesto=" H64 "\ncanale=prova\nserie=4\ntag=prova-4\nfile=0\n",       /* manca byte */
		"formato=2\nmanifesto=" H64 "\ncanale=prova\nserie=4\ntag=prova-4\nfile=0\nbyte=0\n",
		"formato=1\nformato=1\nmanifesto=" H64 "\ncanale=prova\nserie=4\ntag=prova-4\nfile=0\nbyte=0\n",
		"formato=1\r\nmanifesto=" H64 "\ncanale=prova\nserie=4\ntag=prova-4\nfile=0\nbyte=0\n",
		"formato=1\n\nmanifesto=" H64 "\ncanale=prova\nserie=4\ntag=prova-4\nfile=0\nbyte=0\n",
		"formato=1\nmanifesto=" H64 "\ncanale=Prova\nserie=4\ntag=prova-4\nfile=0\nbyte=0\n",
		"formato=1\nmanifesto=" H64 "\ncanale=prova\nserie=04\ntag=prova-4\nfile=0\nbyte=0\n",
		"formato=1\nmanifesto=" H64 "\ncanale=prova\nserie=0\ntag=prova-4\nfile=0\nbyte=0\n",
		"formato=1\nmanifesto=" H64 "\ncanale=prova\nserie=1000000000\ntag=prova-4\nfile=0\nbyte=0\n",
		"formato=1\nmanifesto=" H64 "\ncanale=prova\nserie=4\ntag=a..b\nfile=0\nbyte=0\n",
		"formato=1\nmanifesto=" H64 "\ncanale=prova\nserie=4\ntag=\nfile=0\nbyte=0\n",
		"formato=1\nmanifesto=" H64 "\ncanale=prova\nserie=4\ntag=prova-4\nfile=65\nbyte=0\n",
		"formato=1\nmanifesto=" H64 "\ncanale=prova\nserie=4\ntag=prova-4\nfile=0\nbyte=33554433\n",
		"formato=1\nmanifesto=" H64 "\ncanale=prova\nserie=4\ntag=prova-4\nfile=-1\nbyte=0\n",
		"formato=1\nmanifesto=" H64 "\ncanale=prova\nserie=4\ntag=prova 4\nfile=0\nbyte=0\n",
		"formato=1\nmanifesto=00\ncanale=prova\nserie=4\ntag=prova-4\nfile=0\nbyte=0\n",
		"formato=1\nmanifesto=" "000000000000000000000000000000000000000000000000000000000000000A"
		"\ncanale=prova\nserie=4\ntag=prova-4\nfile=0\nbyte=0\n",
		"Formato=1\nmanifesto=" H64 "\ncanale=prova\nserie=4\ntag=prova-4\nfile=0\nbyte=0\n",
		"formato\nmanifesto=" H64 "\ncanale=prova\nserie=4\ntag=prova-4\nfile=0\nbyte=0\n",
		"=1\nformato=1\nmanifesto=" H64 "\ncanale=prova\nserie=4\ntag=prova-4\nfile=0\nbyte=0\n",
		"formato=1\nmanifesto=" H64 "\ncanale=prova\nserie=4\ntag=prova-4\nfile=0\nbyte=0\nx=\x01\n",
	};
	for (size_t i = 0; i < sizeof(NO) / sizeof(NO[0]); i++) {
		bool letto = dw_ota_pronto_leggi(NO[i], strlen(NO[i]), &q);
		CHECK(!letto);
		if (letto)
			fprintf(stderr, "  pronto accettato per sbaglio: caso %u\n", (unsigned)i);
	}
	/* un NUL dentro, troppo lungo, NULL */
	static const char CON_NUL[] = "formato=1\nmanifesto=" H64 "\ncanale=prova\0\nserie=4\ntag=prova-4\nfile=0\nbyte=0\n";
	CHECK(!dw_ota_pronto_leggi(CON_NUL, sizeof(CON_NUL) - 1, &q));
	/* lungo proprio il massimo (una chiave sconosciuta in fondo) sì, un byte in più no */
	char tanto[DW_OTA_PRONTO_TESTO_MAX + 2];
	n = strlen(BUONO);
	memcpy(tanto, BUONO, n);
	tanto[n++] = 'z';
	tanto[n++] = '=';
	while (n < DW_OTA_PRONTO_TESTO_MAX - 1)
		tanto[n++] = 'x';
	tanto[n++] = '\n';
	CHECK(n == DW_OTA_PRONTO_TESTO_MAX);
	CHECK(dw_ota_pronto_leggi(tanto, n, &q));
	tanto[n - 1] = 'x';
	tanto[n++] = '\n';
	CHECK(!dw_ota_pronto_leggi(tanto, n, &q)); /* oltre il massimo */
	CHECK(!dw_ota_pronto_leggi(NULL, 10, &q));
	CHECK(!dw_ota_pronto_leggi(BUONO, strlen(BUONO), NULL));
#undef BUONO
#undef H64
}
