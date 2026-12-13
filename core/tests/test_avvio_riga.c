/* SPDX-License-Identifier: AGPL-3.0-or-later
 * La riga del plugin d'avvio nel config.txt di taiHEN (dw/avvio_riga.h): c'è, manca, o il file non si può toccare. Dopo ogni
 * aggiunta il file di prima è ancora lì, byte per byte, e taiHEN leggerebbe la nostra riga una volta sola: lo controlla una
 * lettura scritta a parte, con le regole del suo parser. */
#include "dw/avvio_riga.h"
#include "dw/common.h"
#include "dwtest.h"

#include <stdbool.h>
#include <stdlib.h>

#define RIGA DW_AVVIO_RIGA "\n"
#define AGGIUNTA "*main\n" RIGA

/* Quante volte la shell caricherebbe dwboot con questo file: le regole di taihen_config_lex e taihen_config_parse, riga per
 * riga, senza passare dal codice provato */
static int caricate(const char *t, size_t n)
{
	int volte = 0;
	bool registra = false, stop = false;
	for (size_t i = 0; i < n && t[i];) {
		size_t l = 0;
		while (i + l < n && t[i + l] && t[i + l] != '\r' && t[i + l] != '\n')
			l++;
		if (l >= 256)
			break;
		char r[256], *p = r;
		memcpy(r, t + i, l);
		r[l] = '\0';
		i += l + 1;
		p += strspn(p, " \t\v\f");
		for (size_t k = strlen(p); k > 0 && strchr(" \t\v\f", p[k - 1]); k--)
			p[k - 1] = '\0';
		if (*p == '\0' || *p == '#')
			continue;
		if (*p != '*') {
			volte += registra && strcmp(p, DW_AVVIO_RIGA) == 0;
			continue;
		}
		if (registra && stop)
			break;
		p += 1 + strspn(p + 1, " \t\v\f");
		stop = *p == '!';
		if (stop)
			p += 1 + strspn(p + 1, " \t\v\f");
		registra = strcmp(p, "main") == 0 || strcmp(p, "ALL") == 0;
	}
	return volte;
}

/* Il file n byte t: l'esito atteso e, se manca, l'aggiunta attesa; poi il file con l'aggiunta va bene a taiHEN e una seconda
 * volta non c'è più niente da aggiungere */
static void prova(const char *t, size_t n, dw_avvio_esito atteso, const char *aggiunta)
{
	char a[DW_AVVIO_AGGIUNTA_MAX];
	memset(a, 'x', sizeof(a));
	const int male = dwtest_failures;
	const dw_avvio_esito e = dw_avvio_guarda(t, n, a);
	CHECK(e == atteso);
	CHECK(memchr(a, '\0', sizeof(a)) != NULL);
	CHECK_STR(a, aggiunta);
	if (e == DW_AVVIO_MANCA) {
		const size_t l = strlen(a);
		char *dopo = (char *)malloc(n + l);
		char b[DW_AVVIO_AGGIUNTA_MAX];
		CHECK(dopo != NULL);
		if (!dopo)
			return;
		if (n)
			memcpy(dopo, t, n);
		memcpy(dopo + n, a, l);
		CHECK(caricate(t, n) == 0 && caricate(dopo, n + l) == 1);
		CHECK((n + l) % 4096 != 0 && n + l <= DW_AVVIO_FILE_MAX);
		CHECK(dw_avvio_guarda(dopo, n + l, b) == DW_AVVIO_ATTIVA && b[0] == '\0');
		free(dopo);
	}
	if (dwtest_failures != male)
		fprintf(stderr, "  config.txt di %u byte: \"%.80s\"\n", (unsigned)n, n ? t : "");
}

#define P(t, atteso, aggiunta) prova(t, sizeof(t) - 1, atteso, aggiunta)

TEST(test_avvio_riga)
{
	CHECK_STR(DW_AVVIO_RIGA, "ux0:app/DRMW00001/dwboot.suprx");

	/* vuoto: non è mai sano, e in fondo a niente mancherebbero i plugin di prima */
	prova(NULL, 0, DW_AVVIO_STRANO, "");
	P("", DW_AVVIO_STRANO, "");

	/* manca: si aggiunge in fondo, con un a capo prima solo se serve */
	P("*KERNEL\nur0:tai/nonpdrm.skprx\n*main\nur0:tai/henkaku.suprx\n", DW_AVVIO_MANCA, AGGIUNTA);
	P("*KERNEL\nur0:tai/nonpdrm.skprx\n*main\nur0:tai/henkaku.suprx", DW_AVVIO_MANCA, "\n" AGGIUNTA);
	P("*KERNEL\r\nur0:tai/nonpdrm.skprx\r\n*main\r\nur0:tai/henkaku.suprx\r\n", DW_AVVIO_MANCA, AGGIUNTA);
	P("*KERNEL\r\nur0:tai/nonpdrm.skprx\r\n*main\r\nur0:tai/henkaku.suprx", DW_AVVIO_MANCA, "\n" AGGIUNTA);
	P("*main\rur0:tai/henkaku.suprx\r", DW_AVVIO_MANCA, AGGIUNTA);
	P("\n", DW_AVVIO_MANCA, AGGIUNTA);
	P("# solo commenti\n", DW_AVVIO_MANCA, AGGIUNTA);
	P("\xEF\xBB\xBF*KERNEL\nur0:tai/nonpdrm.skprx\n", DW_AVVIO_MANCA, AGGIUNTA); /* BOM: rovina solo la prima riga */
	P("\xEF\xBB\xBF*main\n" RIGA, DW_AVVIO_MANCA, AGGIUNTA); /* la prima sezione con il BOM non si apre */
	P("*main\n#" RIGA, DW_AVVIO_MANCA, AGGIUNTA);
	P("*main\n  # " RIGA, DW_AVVIO_MANCA, AGGIUNTA);
	P(RIGA, DW_AVVIO_MANCA, AGGIUNTA); /* fuori da ogni sezione */

	/* sotto un'altra sezione non conta; i nomi delle sezioni guardano le maiuscole */
	P("*main\nur0:tai/henkaku.suprx\n*KERNEL\n" RIGA, DW_AVVIO_MANCA, AGGIUNTA);
	P("*main\n*NPXS10015\n" RIGA, DW_AVVIO_MANCA, AGGIUNTA);
	P("*DRMW00001\n" RIGA, DW_AVVIO_MANCA, AGGIUNTA);
	P("*MAIN\n" RIGA, DW_AVVIO_MANCA, AGGIUNTA);
	P("*all\n" RIGA, DW_AVVIO_MANCA, AGGIUNTA);
	P("*main # la shell\n" RIGA, DW_AVVIO_MANCA, AGGIUNTA); /* il commento in coda fa parte del nome */
	P("*\n" RIGA, DW_AVVIO_MANCA, AGGIUNTA);

	/* simile ma diversa */
	P("*main\nux0:app/DRMW00001/dwboot2.suprx\n", DW_AVVIO_MANCA, AGGIUNTA);
	P("*main\nux0:app/DRMW00001/dwboot.suprx2\n", DW_AVVIO_MANCA, AGGIUNTA);
	P("*main\nux0:app/DRMW00002/dwboot.suprx\n", DW_AVVIO_MANCA, AGGIUNTA);
	P("*main\nur0:app/DRMW00001/dwboot.suprx\n", DW_AVVIO_MANCA, AGGIUNTA);
	P("*main\nux0:app/DRMW00001/dwboot.suprx # avvio\n", DW_AVVIO_MANCA, AGGIUNTA);
	P("*main\nux0:app/DRMW00001/dwboot.supr", DW_AVVIO_MANCA, "\n" AGGIUNTA); /* scritta a metà */
	P("*main\nux0:\n", DW_AVVIO_MANCA, AGGIUNTA);

	/* c'è già */
	P(AGGIUNTA, DW_AVVIO_ATTIVA, "");
	P("*main\n" DW_AVVIO_RIGA, DW_AVVIO_ATTIVA, "");
	P("*main\r\nur0:tai/henkaku.suprx\r\n" DW_AVVIO_RIGA "\r\n*KERNEL\r\nur0:tai/x.skprx\r\n", DW_AVVIO_ATTIVA, "");
	P(" \t* main \t\n\n# avvio\n\t " DW_AVVIO_RIGA " \t\n", DW_AVVIO_ATTIVA, "");
	P("*main\nUX0:APP/drmw00001/DWBoot.suprx\n", DW_AVVIO_ATTIVA, ""); /* AutoPlugin2 riscrive in minuscolo */
	P("*main\nux0:/app/DRMW00001/dwboot.suprx\n", DW_AVVIO_ATTIVA, "");
	P("*ALL\n" RIGA, DW_AVVIO_ATTIVA, ""); /* vale anche per la shell: una seconda riga lo farebbe partire due volte */
	P("*!main\n" RIGA, DW_AVVIO_ATTIVA, "");
	P("*KERNEL\nur0:tai/x.skprx\n*main\nur0:tai/y.suprx\n*main\n" RIGA "*NPXS10015\nur0:tai/y.suprx\n", DW_AVVIO_ATTIVA, "");

	/* taiHEN smette di leggere prima della fine */
	P("*!main\nur0:tai/y.suprx\n", DW_AVVIO_FERMO, "");
	P("* ! ALL\n*KERNEL\nur0:tai/x.skprx\n", DW_AVVIO_FERMO, "");
	P("*!main\n*main\n" RIGA, DW_AVVIO_FERMO, "");
	P("*!VITASHELL\nur0:tai/y.suprx\n", DW_AVVIO_MANCA, AGGIUNTA); /* per un altro programma non cambia niente */
	P("*!KERNEL\n*main\n" RIGA, DW_AVVIO_ATTIVA, "");
	for (int capo = 0; capo < 2; capo++)
		for (size_t l = 254; l <= 257; l++) { /* righe lunghe, anche commenti; e la stessa riga in fondo senza a capo */
			char t[300];
			memset(t, '#', sizeof(t));
			t[l] = '\n';
			prova(t, l + (size_t)capo, l < 256 ? DW_AVVIO_MANCA : DW_AVVIO_FERMO, l >= 256 ? "" : capo ? AGGIUNTA : "\n" AGGIUNTA);
		}
	{ /* la riga c'è già sopra quella troppo lunga */
		char t[400];
		const int k = snprintf(t, sizeof(t), "%s", AGGIUNTA);
		memset(t + k, 'a', 300);
		prova(t, (size_t)k + 300, DW_AVVIO_ATTIVA, "");
		memmove(t + 300, AGGIUNTA, (size_t)k); /* sotto: non la legge nessuno */
		memset(t, 'a', 299);
		t[299] = '\n';
		prova(t, 300 + (size_t)k, DW_AVVIO_FERMO, "");
	}

	/* non è testo */
	P("*main\nur0:tai/henkaku.suprx\n\0", DW_AVVIO_STRANO, "");
	P("*main\n" RIGA "\0\0\0", DW_AVVIO_STRANO, "");
	P("\xFF\xFE*\0m\0a\0i\0n\0\n\0", DW_AVVIO_STRANO, ""); /* UTF-16 */
}

/* Ogni lunghezza attorno ai multipli di 4096 e al limite: mai una lunghezza finale multipla di 4096 (sarebbe senza zero in
 * fondo), mai oltre DW_AVVIO_FILE_MAX */
TEST(test_avvio_riga_lunghezze)
{
	static char t[DW_AVVIO_FILE_MAX + 128];
	char a[DW_AVVIO_AGGIUNTA_MAX];
	for (size_t i = 0; i < sizeof(t); i++)
		t[i] = i % 64 == 63 ? '\n' : 'a';
	const size_t l = strlen(AGGIUNTA);
	for (size_t multiplo = 4096; multiplo <= DW_AVVIO_FILE_MAX; multiplo += 4096)
		for (size_t n = multiplo - 100; n <= multiplo + 100; n++) {
			const bool capo = t[n - 1] != '\n';
			const size_t giusta = l + capo, finale = n + giusta + ((n + giusta) % 4096 == 0);
			const dw_avvio_esito e = dw_avvio_guarda(t, n, a);
			if (finale > DW_AVVIO_FILE_MAX) {
				CHECK(e == DW_AVVIO_STRANO && a[0] == '\0');
				continue;
			}
			CHECK(e == DW_AVVIO_MANCA && n + strlen(a) == finale);
			CHECK(strncmp(a, capo ? "\n" AGGIUNTA : AGGIUNTA, giusta) == 0);
			CHECK(strlen(a) == giusta || (strlen(a) == giusta + 1 && a[giusta] == '\n'));
		}
	prova(t, 4096 - l, DW_AVVIO_MANCA, t[4096 - l - 1] == '\n' ? AGGIUNTA "\n" : "\n" AGGIUNTA);
	t[4096 - l - 1] = '\n';
	prova(t, 4096 - l, DW_AVVIO_MANCA, AGGIUNTA "\n");
	CHECK(dw_avvio_guarda(t, DW_AVVIO_FILE_MAX + 1, a) == DW_AVVIO_STRANO);
	/* pieno fino al limite, ma con la riga già lì: va bene com'è */
	memcpy(t, AGGIUNTA, l);
	CHECK(dw_avvio_guarda(t, DW_AVVIO_FILE_MAX, a) == DW_AVVIO_ATTIVA);
}
