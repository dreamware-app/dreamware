/* SPDX-License-Identifier: AGPL-3.0-or-later
 * Dreamware > Apertura automatica (vita/client/avvio_auto.c) con i file finti di finto_sceio.h: quali config.txt si toccano,
 * e un guasto a ogni singola operazione. Dopo ogni guasto il testo di prima è ancora tutto lì, o l'esito dice che è rovinato e
 * la copia è buona; e rifacendo tutto senza guasti la riga c'è una volta sola. */
#include "dwtest.h"
#include "finto_sceio.h"

#include "../../vita/client/avvio_auto.c"

#define UX "ux0:tai/config.txt"
#define UR "ur0:tai/config.txt"
#define PRIMA "# taiHEN\n*KERNEL\nur0:tai/nonpdrm.skprx\n*main\nur0:tai/henkaku.suprx\n*NPXS10015\nur0:tai/henkaku.suprx"
#define AGGIUNTA "*main\n" DW_AVVIO_RIGA "\n"
#define DOPO PRIMA "\n" AGGIUNTA
#define AVVIO_KERNEL "load os0:kd/sysmem.skprx\n"

/* testo NULL = quel file non c'è */
static void inizio(const char *ux, const char *ur)
{
	memset(&FS, 0, sizeof(FS));
	FS.protetto = "/config.txt";
	g_rovinato = false; /* un altro avvio */
	if (ux)
		fs_metti(UX, ux, strlen(ux));
	if (ur)
		fs_metti(UR, ur, strlen(ur));
	fs_metti("ur0:tai/boot_config.txt", AVVIO_KERNEL, strlen(AVVIO_KERNEL));
}

static bool ha(const char *nome, const char *testo)
{
	const fs_file *f = fs_cerca(nome);
	return testo ? f && f->n == strlen(testo) && memcmp(f->b, testo, f->n) == 0 : !f;
}

/* Comincia con t? (dopo un'aggiunta a metà: quello che c'era più un pezzo) */
static bool comincia(const char *nome, const char *t)
{
	const fs_file *f = fs_cerca(nome);
	return f && f->n >= strlen(t) && memcmp(f->b, t, strlen(t)) == 0;
}

/* niente file che non c'entrano, boot_config.txt com'era, niente rimasto aperto, e mai un'operazione proibita su config.txt */
static void pulito(void)
{
	static const char *const AMMESSI[] = {UX, UR, UX COPIA, UR COPIA, UX COPIA ".tmp", UR COPIA ".tmp", "ur0:tai/boot_config.txt"};
	for (int i = 0; i < FS_N; i++) {
		bool si = !FS.f[i].nome[0];
		for (size_t k = 0; k < sizeof(AMMESSI) / sizeof(AMMESSI[0]); k++)
			si = si || strcmp(FS.f[i].nome, AMMESSI[k]) == 0;
		CHECK(si);
	}
	CHECK(ha("ur0:tai/boot_config.txt", AVVIO_KERNEL));
	for (int i = 0; i < 4; i++)
		CHECK(FS.aperto[i].f == NULL);
	CHECK(FS.proibite == 0);
}

static void casi(void)
{
	avv_esito e;
	/* dwboot visto: non si legge neanche */
	inizio(NULL, PRIMA);
	CHECK(avv_guarda(true, &e) == AVV_ATTIVA && e == AVV_OK && FS.fatte == 0);

	/* solo ur0 (il caso di tutti) */
	CHECK(avv_guarda(false, &e) == AVV_DA_ATTIVARE && e == AVV_OK && ha(UR, PRIMA));
	CHECK(avv_attiva() == AVV_OK);
	CHECK(ha(UR, DOPO) && ha(UR COPIA, PRIMA) && ha(UX, NULL) && ha(UX COPIA, NULL) && ha(UR COPIA ".tmp", NULL));
	CHECK(avv_guarda(false, NULL) == AVV_DA_RIAVVIARE);
	CHECK(avv_attiva() == AVV_OK && ha(UR, DOPO) && ha(UR COPIA, PRIMA)); /* di nuovo: niente da fare, la copia resta quella */
	pulito();

	/* tutti e due; e solo dove manca */
	inizio(PRIMA, "*main\r\nur0:tai/henkaku.suprx\r\n");
	CHECK(avv_attiva() == AVV_OK && ha(UX, DOPO) && ha(UR, "*main\r\nur0:tai/henkaku.suprx\r\n" AGGIUNTA));
	pulito();
	inizio(AGGIUNTA, PRIMA);
	CHECK(avv_guarda(false, NULL) == AVV_DA_ATTIVARE);
	CHECK(avv_attiva() == AVV_OK && ha(UX, AGGIUNTA) && ha(UX COPIA, NULL) && ha(UR, DOPO));
	CHECK(avv_guarda(false, NULL) == AVV_DA_RIAVVIARE);
	pulito();
	inizio("", PRIMA); /* vuoto non è mai sano: i plugin che c'erano si sono persi */
	CHECK(avv_guarda(false, &e) == AVV_NON_SI_PUO && e == AVV_STRANO);
	CHECK(avv_attiva() == AVV_STRANO && ha(UX, "") && ha(UX COPIA, NULL) && ha(UR, PRIMA));
	pulito();

	/* nessuno: non si crea */
	inizio(NULL, NULL);
	CHECK(avv_guarda(false, &e) == AVV_NON_SI_PUO && e == AVV_MANCA);
	CHECK(avv_attiva() == AVV_MANCA && ha(UX, NULL) && ha(UR, NULL));
	pulito();

	/* uno strano: non si tocca neanche l'altro */
	inizio("*!main\nur0:tai/x.suprx\n", PRIMA);
	CHECK(avv_guarda(false, &e) == AVV_NON_SI_PUO && e == AVV_STRANO);
	CHECK(avv_attiva() == AVV_STRANO && ha(UR, PRIMA) && ha(UR COPIA, NULL));
	pulito();
	inizio(PRIMA, NULL);
	CHECK(fs_metti(UR, "*main\n\0\0", 8) && avv_attiva() == AVV_STRANO && ha(UX, PRIMA));
	inizio(PRIMA, NULL);
	fs_file *f = fs_metti(UR, "", 0);
	memset(f->b, '\n', f->n = DW_AVVIO_FILE_MAX + 1);
	CHECK(avv_guarda(false, &e) == AVV_NON_SI_PUO && e == AVV_STRANO && avv_attiva() == AVV_STRANO && ha(UX, PRIMA));

	/* una copia di un'altra volta, diversa, si cambia; un .tmp rimasto non dà fastidio */
	inizio(NULL, PRIMA);
	fs_metti(UR COPIA, "vecchia", 7);
	fs_metti(UR COPIA ".tmp", "a metà", 7);
	CHECK(avv_attiva() == AVV_OK && ha(UR, DOPO) && ha(UR COPIA, PRIMA) && ha(UR COPIA ".tmp", NULL));
	pulito();

	/* dopo "Attiva" config.txt perde la fine (corrente, scheda guasta), Dreamware si riapre e si preme X: la copia ha sempre
	 * tutto il testo di prima */
	for (size_t n = 0; n <= strlen(DOPO); n++) {
		inizio(NULL, PRIMA);
		CHECK(avv_attiva() == AVV_OK);
		fs_cerca(UR)->n = n;
		g_rovinato = false;
		CHECK(avv_attiva() == (n ? AVV_OK : AVV_STRANO) && comincia(UR COPIA, PRIMA));
		CHECK(n ? avv_guarda(false, NULL) == AVV_DA_RIAVVIARE : ha(UR, ""));
		pulito();
	}
}

static int rovinati; /* config.txt che un guasto ha lasciato rovinati: solo con FS_MUORE */

/* Il guasto g all'operazione numero n, con tutti e due i file; poi, passato il guasto, si riprova. false = le operazioni sono
 * finite prima: quel numero non c'è. */
static bool guasto(fs_guasto g, int n, size_t parte)
{
	static const char VECCHIA[] = "copia di un'altra volta";
	const int male = dwtest_failures;
	inizio(PRIMA, PRIMA);
	fs_metti(UX COPIA, VECCHIA, sizeof(VECCHIA) - 1);
	FS.guasto = g;
	FS.quando = n;
	FS.parte = parte;
	const avv_esito e = avv_attiva();
	const bool preso = FS.fatte >= n;
	static const char *const FILE_TAI[] = {UX, UR}, *const COPIE[] = {UX COPIA, UR COPIA}, *const NUOVE[] = {UX COPIA ".tmp", UR COPIA ".tmp"};
	for (int i = 0; i < 2; i++) {
		const bool aggiunto = ha(FILE_TAI[i], DOPO), com_era = ha(FILE_TAI[i], PRIMA);
		/* AVV_OK si dice solo se è vero; e negli altri casi, se il file non è a posto, lo si dice */
		if (e == AVV_OK)
			CHECK(aggiunto && ha(COPIE[i], PRIMA) && !FS.sync_no);
		else if (e == AVV_COPIA) /* "non l'ho toccato": vale per tutti e due */
			CHECK(com_era);
		else if (e != AVV_ROVINATO && !FS.morto)
			CHECK(aggiunto || com_era);
		/* il testo di prima c'è sempre; dove la scheda l'ha rovinato lo si dice e c'è la copia buona */
		CHECK(comincia(FILE_TAI[i], PRIMA) || (!FS.morto && g == FS_MUORE && e == AVV_ROVINATO && ha(COPIE[i], PRIMA)));
		rovinati += !comincia(FILE_TAI[i], PRIMA);
		/* la copia è quella di prima, o la nuova intera, o la nuova già controllata che aspetta il suo nome */
		CHECK(ha(COPIE[i], PRIMA) || ha(COPIE[i], i == 0 ? VECCHIA : NULL) || ha(NUOVE[i], PRIMA));
		/* e prima di scrivere in config.txt c'è già */
		CHECK(com_era || ha(COPIE[i], PRIMA));
	}
	CHECK(FS.proibite == 0);
	CHECK(g != FS_LENTA || e != AVV_ROVINATO); /* aspettando si vede che il file è sano */
	/* senza corrente i file aperti spariscono con lei */
	const bool morto = FS.morto;
	if (morto) {
		memset(FS.aperto, 0, sizeof(FS.aperto));
		g_rovinato = false;
	}
	FS.morto = false;
	FS.lenta = 0;
	FS.quando = 0;
	if (morto || e != AVV_ROVINATO) {
		CHECK(avv_attiva() == AVV_OK && avv_guarda(false, NULL) == AVV_DA_RIAVVIARE);
		for (int i = 0; i < 2; i++) {
			const fs_file *f = fs_cerca(FILE_TAI[i]);
			char a[DW_AVVIO_AGGIUNTA_MAX];
			CHECK(comincia(FILE_TAI[i], PRIMA) && f && dw_avvio_guarda(f->b, f->n, a) == DW_AVVIO_ATTIVA);
			/* intera una volta sola: quella a metà, se c'è, resta sopra e non vale */
			CHECK(f && f->n < sizeof(DOPO) + sizeof(AGGIUNTA));
		}
	}
	if (!morto && e == AVV_ROVINATO) { /* X un'altra volta: la copia buona resta quella */
		avv_esito perche;
		CHECK(avv_guarda(false, &perche) == AVV_NON_SI_PUO && perche == AVV_ROVINATO && avv_attiva() == AVV_ROVINATO);
		for (int i = 0; i < 2; i++)
			CHECK(comincia(FILE_TAI[i], PRIMA) || ha(COPIE[i], PRIMA));
	}
	pulito();
	if (dwtest_failures != male)
		fprintf(stderr, "  guasto %d all'operazione %d, %u byte: esito %d\n", (int)g, n, (unsigned)parte, (int)e);
	return preso;
}

static void guasti(void)
{
	static const fs_guasto SECCHI[] = {FS_ERRORE, FS_ROVINA, FS_MUORE, FS_MUTA, FS_LENTA};
	int quante = 0;
	for (size_t i = 0; i < sizeof(SECCHI) / sizeof(SECCHI[0]); i++)
		for (int n = 1; guasto(SECCHI[i], n, 0); n++)
			quante++;
	for (size_t parte = 0; parte <= sizeof(DOPO); parte++)
		for (int n = 1; guasto(FS_CORRENTE, n, parte); n++)
			quante++;
	for (size_t parte = 0; parte < sizeof(AGGIUNTA); parte++)
		for (int n = 1; guasto(FS_PIENA, n, parte); n++)
			quante++;
	CHECK(quante > 1000 && rovinati == 2); /* i guasti ci sono stati davvero; l'ultimo della scala, uno per file */

	/* scheda piena proprio all'aggiunta: il pezzo scritto si toglie e il file è com'era */
	inizio(NULL, PRIMA);
	CHECK(avv_attiva() == AVV_OK);
	const int tutte = FS.fatte;
	bool scrittura = false, copia_no = false;
	for (int n = 1; n <= tutte; n++) {
		inizio(NULL, PRIMA);
		FS.guasto = FS_PIENA;
		FS.quando = n;
		FS.parte = 10;
		const avv_esito e = avv_attiva();
		scrittura = scrittura || e == AVV_SCRITTURA;
		copia_no = copia_no || e == AVV_COPIA;
		CHECK(e == AVV_OK ? ha(UR, DOPO) : ha(UR, PRIMA));
	}
	CHECK(scrittura && copia_no);
}

static void zitto(dw_log_level l, const char *t, void *u)
{
	(void)l;
	(void)t;
	(void)u;
}

TEST(test_avvio_auto)
{
	dw_log_set_callback(zitto, NULL); /* ogni guasto scriverebbe le sue righe */
	casi();
	guasti();
	dw_log_set_callback(NULL, NULL);
}
