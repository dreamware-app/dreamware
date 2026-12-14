/* SPDX-License-Identifier: AGPL-3.0-or-later
 * Dreamware Update installata da Dreamware (vita/client/installa_update.c), con i file finti di finto_sceio.h e il sistema
 * finto di finto_promoter.h: quando si fa e quando no, e un guasto o la corrente tolta a ogni singola operazione. Dopo ogni
 * guasto i file di Dreamware sono com'erano, "c'è" si dice solo se è vero, e riaprendo Dreamware si arriva in fondo. */
#include "dwtest.h"

#define FS_N 40
#define FS_BYTE 4096
#define FS_NOME 260
#define FS_CARTELLE 20
#define FS_CARTELLA 128
#include "finto_promoter.h"

#include "../../vita/client/installa_update.c"

typedef struct {
	const char *nome, *testo;
} voce;

static const voce APP[] = {
	{"sce_sys/param.sfo", "titolo DRMW00002"},
	{"eboot.bin", "SCE il programma, un po' piu' lungo degli altri file di questa copia finta"},
	{"versione.txt", "versione=1.2\nserie=12\n"},
	{"licenses/LICENSE-a.txt", "licenza a"},
	{"licenses/LICENSE-b.txt", ""},
	{"sce_sys/livearea/contents/template.xml", "<livearea/>"},
	{"sce_sys/package/head.bin", "\x7fPKG"},
};
#define APP_N (sizeof(APP) / sizeof(APP[0]))

#define SEGRETO "ux0:data/dreamware/casa.dwreg"
#define DREAMWARE "ux0:app/DRMW00001/eboot.bin"

static void m16(char *p, unsigned v) { p[0] = (char)v, p[1] = (char)(v >> 8); }
static void m32(char *p, unsigned v) { m16(p, v), m16(p + 2, v >> 16); }

/* uno zip senza compressione, come quello di scripts/copia-update.js */
static size_t fa_vpk(char *b, const voce *v, size_t n)
{
	size_t pos = 0, da[16];
	for (size_t i = 0; i < n; i++) {
		const size_t ln = strlen(v[i].nome), l = strlen(v[i].testo);
		memset(b + pos, 0, 30);
		m32(b + pos, 0x04034b50);
		m32(b + pos + 18, (unsigned)l), m32(b + pos + 22, (unsigned)l), m16(b + pos + 26, (unsigned)ln);
		memcpy(b + pos + 30, v[i].nome, ln);
		memcpy(b + pos + 30 + ln, v[i].testo, l);
		da[i] = pos;
		pos += 30 + ln + l;
	}
	const size_t elenco = pos;
	for (size_t i = 0; i < n; i++) {
		const size_t ln = strlen(v[i].nome), l = strlen(v[i].testo);
		memset(b + pos, 0, 46);
		m32(b + pos, 0x02014b50);
		m32(b + pos + 20, (unsigned)l), m32(b + pos + 24, (unsigned)l), m16(b + pos + 28, (unsigned)ln);
		m32(b + pos + 42, (unsigned)da[i]);
		memcpy(b + pos + 46, v[i].nome, ln);
		pos += 46 + ln;
	}
	memset(b + pos, 0, 22);
	m32(b + pos, 0x06054b50);
	m16(b + pos + 8, (unsigned)n), m16(b + pos + 10, (unsigned)n);
	m32(b + pos + 12, (unsigned)(pos - elenco)), m32(b + pos + 16, (unsigned)elenco);
	return pos + 22;
}

static void metti_copia(const voce *v, size_t n)
{
	char b[FS_BYTE], t[128];
	uint8_t h[DW_SHA256_SIZE];
	const size_t l = fa_vpk(b, v, n);
	CHECK(dw_sha256(b, l, h) == DW_OK);
	fs_metti(COPIA_VPK, b, l);
	int k = snprintf(t, sizeof(t), "formato=1\nbyte=%u\nsha256=", (unsigned)l);
	for (size_t i = 0; i < DW_SHA256_SIZE; i++)
		k += snprintf(t + k, sizeof(t) - (size_t)k, "%02x", h[i]);
	t[k++] = '\n';
	fs_metti(COPIA_ELENCO, t, (size_t)k);
}

static void inizio(void)
{
	static const char *const CI_SONO[] = {"ux0:app", "ux0:data", "ux0:data/dreamware", "ux0:app/DRMW00001", "ux0:app/DRMW00001/update"};
	memset(&FS, 0, sizeof(FS));
	memset(&PR, 0, sizeof(PR));
	g_in_volo = false;
	FS.cartelle_vere = FS.sottocartelle = true;
	FS.protetto = ".dwreg";
	for (size_t i = 0; i < sizeof(CI_SONO) / sizeof(CI_SONO[0]); i++)
		strcpy(FS.cartella[i], CI_SONO[i]);
	PR.libero = 100 << 20;
	fs_metti(SEGRETO, "chiavi", 6);
	fs_metti(DREAMWARE, "SCE Dreamware", 13);
	metti_copia(APP, APP_N);
}

static int giri, dorme; /* dorme: a quel giro la PSVITA va in standby per un'ora */
static void giro(void *ctx)
{
	CHECK(ctx == &giri);
	giri++;
	PR.tempo += giri == dorme ? 3600000000ull : 16667;
}

/* Un'apertura di Dreamware. serve: cosa ha detto iup_serve */
static iup_esito apri(bool *serve)
{
	const bool s = iup_serve();
	if (serve)
		*serve = s;
	giri = 0;
	return s ? iup_installa(giro, &giri) : IUP_OK;
}

static bool ha(const char *nome, const char *testo)
{
	const fs_file *f = fs_cerca(nome);
	return testo ? f && f->n == strlen(testo) && memcmp(f->b, testo, f->n) == 0 : !f;
}

/* file e cartelle sotto (o uguali a) una cartella */
static int quanti(const char *sotto)
{
	const size_t l = strlen(sotto);
	int n = 0;
	for (int i = 0; i < FS_N; i++)
		n += strncmp(FS.f[i].nome, sotto, l) == 0 && FS.f[i].nome[l] == '/';
	for (int i = 0; i < FS_CARTELLE; i++)
		n += strncmp(FS.cartella[i], sotto, l) == 0 && (FS.cartella[i][l] == '/' || FS.cartella[i][l] == '\0');
	return n;
}

/* Dreamware Update tutta e solo quella, con la bolla */
static bool intera(void)
{
	bool si = PR.bolla;
	char p[FS_NOME];
	for (size_t i = 0; i < APP_N; i++) {
		snprintf(p, sizeof(p), PR_APP "/%s", APP[i].nome);
		si = si && ha(p, APP[i].testo);
	}
	return si && quanti(PR_APP) == (int)APP_N + 6; /* DRMW00002, licenses, sce_sys, package, livearea, contents */
}

/* Quello che non si tocca mai è com'era, e non è rimasto niente di aperto o di caricato */
static void pulito(bool moduli)
{
	CHECK(ha(SEGRETO, "chiavi") && ha(DREAMWARE, "SCE Dreamware") && FS.proibite == 0 && PR.fuori_posto == 0);
	for (int i = 0; i < 4; i++)
		CHECK(!FS.aperto[i].f);
	if (moduli)
		CHECK(!PR.ora.paf && !PR.ora.util && !PR.ora.pronto && !PR.ora.passo);
	for (int i = 0; i < FS_N; i++) { /* file solo dove si può */
		const char *n = FS.f[i].nome;
		CHECK(!n[0] || strcmp(n, SEGRETO) == 0 || strcmp(n, DREAMWARE) == 0 || strncmp(n, COPIA ".", strlen(COPIA) + 1) == 0 ||
		      strncmp(n, PR_APP "/", strlen(PR_APP) + 1) == 0 || strncmp(n, LAVORO "/", strlen(LAVORO) + 1) == 0 ||
		      strcmp(n, PROVE) == 0);
	}
}

static void finita(void)
{
	CHECK(intera() && quanti(LAVORO) == 0 && ha(PROVE, NULL));
	pulito(true);
}

static void casi(void)
{
	bool s;
	/* il caso vero: la prima apertura */
	inizio();
	CHECK(apri(&s) == IUP_OK && s && PR.promozioni == 1 && PR.controlli == 0 && giri > (int)APP_N);
	finita();
	/* c'è: due domande alla scheda e basta, anche senza la copia e con la scheda piena */
	for (int i = 0; i < 2; i++) {
		FS.fatte = 0;
		CHECK(!iup_serve() && FS.fatte == 2 && PR.promozioni == 1);
		PR.libero = 0;
		fs_cerca(COPIA_VPK)->nome[0] = '\0';
		fs_cerca(COPIA_ELENCO)->nome[0] = '\0';
		if (i == 0) { /* una più nuova e diversa resta com'è */
			fs_metti(PR_APP "/eboot.bin", "SCE piu' nuova", 14);
			CHECK(!iup_serve());
		} else {
			break;
		}
		metti_copia(APP, APP_N);
	}
	CHECK(ha(PR_APP "/eboot.bin", "SCE piu' nuova"));

	/* non si legge: non vuol dire che manca */
	inizio();
	FS.rotta = PR_APP;
	FS.no_leggi = true;
	CHECK(!iup_serve());
	CHECK(apri(NULL) == IUP_OK && PR.promozioni == 0 && quanti(LAVORO) == 0);
	CHECK(iup_installa(giro, &giri) == IUP_SCHEDA && PR.promozioni == 0); /* neanche se lo si chiede lo stesso */
	pulito(true);

	/* manca la copia (Dreamware aggiornata via rete dalla 1.1): niente a schermo, niente toccato */
	inizio();
	fs_cerca(COPIA_VPK)->nome[0] = '\0';
	fs_cerca(COPIA_ELENCO)->nome[0] = '\0';
	CHECK(apri(&s) == IUP_SENZA_COPIA && s && giri == 0 && !iup_da_dire(IUP_SENZA_COPIA) && PR.promozioni == 0);
	CHECK(quanti(DW_OTA_DIR) == 0);
	pulito(true);

	/* scheda piena: si vede prima di scrivere, e a spazio fatto si riprova */
	inizio();
	PR.libero = 8 << 20;
	CHECK(apri(NULL) == IUP_PIENA && giri == 0 && PR.promozioni == 0 && quanti(DW_OTA_DIR) == 0 && iup_da_dire(IUP_PIENA));
	pulito(true);
	PR.libero = 9 << 20;
	CHECK(apri(NULL) == IUP_OK);
	finita();

	/* cartella di lavoro sporca: roba di un'altra volta non finisce nell'app */
	inizio();
	static const char *const SPORCO[] = {DW_OTA_DIR, LAVORO, LAVORO "/sce_sys", LAVORO "/altra", LAVORO "/altra/ancora"};
	for (int i = 0; i < 5; i++)
		strcpy(FS.cartella[5 + i], SPORCO[i]);
	fs_metti(LAVORO "/eboot.bin", "vecchio", 7);
	fs_metti(LAVORO "/in_piu.txt", "x", 1);
	fs_metti(LAVORO "/altra/ancora/y.txt", "y", 1);
	CHECK(apri(NULL) == IUP_OK);
	finita();
}

/* la copia deve essere quella della build: se no non si tocca niente */
static void copia_rovinata(void)
{
	static const char X64[] = "sha256=0123456789012345678901234567890123456789012345678901234567890123\n";
	for (int c = 0; c < 12; c++) {
		inizio();
		fs_file *z = fs_cerca(COPIA_VPK), *e = fs_cerca(COPIA_ELENCO);
		char t[160];
		switch (c) {
		case 0: z->nome[0] = '\0'; break;      /* l'elenco c'è e il VPK no */
		case 1: z->b[z->n / 2] ^= 1; break;
		case 2: z->n--; break;
		case 3: z->b[z->n++] = 'x'; break;
		case 4: z->n = 0; break;
		case 5: e->n = 0; break;
		case 6: e->n -= 2; break;
		case 7: e->b[0] = 'F'; break;
		case 8: e->b[e->n++] = 'x'; break;
		case 9: snprintf(t, sizeof(t), "formato=1\nbyte=%u\n%s", (unsigned)z->n, X64); fs_metti(COPIA_ELENCO, t, strlen(t)); break;
		case 10: snprintf(t, sizeof(t), "formato=1\nbyte=99999999\n%s", X64); fs_metti(COPIA_ELENCO, t, strlen(t)); break;
		case 11: memset(e->b, 'a', 300), e->n = 300; break;
		}
		CHECK(apri(NULL) == IUP_ROVINATA && giri == 0 && PR.promozioni == 0 && quanti(DW_OTA_DIR) == 0);
		if (dwtest_failures)
			fprintf(stderr, "  copia rovinata, caso %d\n", c);
		pulito(true);
	}
	/* impronta giusta ma fuori formato: nomi che escono dalla cartella, file che servono e non ci sono */
	static const char *const NOMI[] = {"../eboot.bin", "/eboot.bin", "a//b", "a/../b", "a/", ".a", "a\\b", "ux0:a", "a b", "a/.b"};
	for (size_t i = 0; i < sizeof(NOMI) / sizeof(NOMI[0]); i++) {
		voce v[APP_N];
		memcpy(v, APP, sizeof(v));
		v[3].nome = NOMI[i];
		inizio();
		metti_copia(v, APP_N);
		CHECK(apri(NULL) == IUP_ROVINATA && giri == 0 && PR.promozioni == 0 && quanti(DW_OTA_DIR) == 0);
		pulito(true);
	}
	for (size_t n = 0; n < APP_N; n++) { /* manca almeno head.bin, l'ultimo */
		inizio();
		metti_copia(APP, n);
		CHECK(apri(NULL) == IUP_ROVINATA && PR.promozioni == 0);
	}
	/* qualunque byte cambiato nello zip, anche con l'impronta giusta: mai fuori dalla memoria, mai fuori dalla cartella */
	inizio();
	const size_t tutti = fs_cerca(COPIA_VPK)->n;
	for (size_t i = 0; i < tutti; i++)
		for (int k = 0; k < 2; k++) {
			inizio();
			uint8_t *b = (uint8_t *)malloc(tutti); /* di quella misura: chi legge oltre si vede */
			size_t eboot = 0;
			memcpy(b, fs_cerca(COPIA_VPK)->b, tutti);
			b[i] = k ? 0xFF : (uint8_t)(b[i] ^ 1);
			if (vpk_guarda(b, tutti, &eboot))
				prepara(b, tutti, giro, &giri);
			free(b);
			pulito(true);
		}
}

static void sistema(void)
{
	/* il sistema dice di no, subito o alla fine: si riprova alle aperture dopo, poi basta; con una copia nuova si ricomincia */
	for (int dopo = 0; dopo < 2; dopo++) {
		inizio();
		PR.rifiuta = !dopo;
		PR.rifiuta_dopo = dopo;
		for (int i = 1; i <= IUP_PROVE_MAX + 2; i++) {
			const iup_esito e = apri(NULL);
			CHECK(e == (i <= IUP_PROVE_MAX ? IUP_RIFIUTATA : IUP_BASTA) && iup_da_dire(e) == (i <= IUP_PROVE_MAX));
			CHECK(PR.promozioni == (i < IUP_PROVE_MAX ? i : IUP_PROVE_MAX) && quanti(PR_APP) == 0 && quanti(LAVORO) == 0);
			pulito(true);
		}
		voce v[APP_N];
		memcpy(v, APP, sizeof(v));
		PR.rifiuta = PR.rifiuta_dopo = false;
		v[3].testo = "licenza nuova";
		metti_copia(v, APP_N);
		CHECK(apri(NULL) == IUP_OK && PR.bolla && ha(PROVE, NULL) && ha(PR_APP "/licenses/LICENSE-a.txt", "licenza nuova"));
	}

	/* non risponde: dopo un minuto si lascia tutto com'è (può star lavorando) e fino all'uscita non ci si torna */
	inizio();
	PR.muto = true;
	CHECK(apri(NULL) == IUP_TEMPO && PR.tempo > ATTESA_MAX_US && PR.tempo < ATTESA_MAX_US + 2000000 && PR.ora.paf);
	CHECK(quanti(LAVORO) > (int)APP_N);
	FS.fatte = 0;
	CHECK(iup_installa(giro, &giri) == IUP_TEMPO && FS.fatte == 0 && PR.promozioni == 1);
	pulito(false);
	pr_riaccendi();
	g_in_volo = false;
	PR.muto = false;
	CHECK(apri(NULL) == IUP_OK);
	finita();

	/* lento, con uno standby di un'ora in mezzo: non è tempo suo */
	inizio();
	PR.lento = 700; /* quattro volte: 47 s */
	dorme = 2000;
	CHECK(apri(NULL) == IUP_OK && giri > dorme);
	dorme = 0;
	finita();

	/* Dreamware si blocca ogni volta che carica i moduli del sistema: dopo IUP_PROVE_MAX aperture non ci prova più */
	inizio();
	PR.blocca = true;
	for (int i = 0; i < IUP_PROVE_MAX; i++) {
		apri(NULL);
		CHECK(FS.morto && PR.promozioni == 0);
		pr_riaccendi();
		pulito(true);
	}
	CHECK(apri(NULL) == IUP_BASTA && !FS.morto && giri == 0 && quanti(LAVORO) == 0);
	pulito(true);

	/* dopo troppi no, reinstallando dreamware.vpk (la stessa copia, con un'altra data) si riparte da zero */
	inizio();
	PR.rifiuta = true;
	for (int i = 0; i < IUP_PROVE_MAX; i++)
		apri(NULL);
	CHECK(apri(NULL) == IUP_BASTA && PR.promozioni == IUP_PROVE_MAX);
	FS.anno = 2027;
	PR.rifiuta = false;
	CHECK(apri(NULL) == IUP_OK && PR.promozioni == IUP_PROVE_MAX + 1);
	FS.anno = 0;
	finita();

	/* dopo un no l'utente la installa a mano: il segno si toglie e l'app non si tocca. La stessa versione, o un'altra */
	for (int altra = 0; altra < 2; altra++) {
		inizio();
		PR.rifiuta = true;
		CHECK(apri(NULL) == IUP_RIFIUTATA);
		strcpy(FS.cartella[15], PR_APP);
		fs_metti(PR_APP "/eboot.bin", altra ? "SCE 1.3" : APP[1].testo, altra ? 7 : strlen(APP[1].testo));
		PR.bolla = true;
		CHECK(apri(NULL) == IUP_OK && PR.promozioni == 1 && PR.controlli == 1 && ha(PROVE, NULL) && quanti(PR_APP) == 2);
		CHECK(!iup_serve());
		pulito(true);
	}
	/* corrente mancata mentre il sistema copiava eboot.bin: per lui l'app non c'è, e si rifà tutta */
	inizio();
	PR.rifiuta = true;
	CHECK(apri(NULL) == IUP_RIFIUTATA);
	PR.rifiuta = false;
	strcpy(FS.cartella[15], PR_APP);
	fs_metti(PR_APP "/eboot.bin", APP[1].testo, 10);
	CHECK(apri(NULL) == IUP_OK && PR.controlli == 1 && PR.promozioni == 2);
	finita();
	/* i file ci sono, ma il sistema dà un errore che non dice se l'app c'è: non si tocca, e si richiede all'apertura dopo */
	inizio();
	PR.rifiuta = true;
	CHECK(apri(NULL) == IUP_RIFIUTATA);
	PR.rifiuta = false;
	PR.bolla = PR.confuso = true;
	strcpy(FS.cartella[15], PR_APP);
	fs_metti(PR_APP "/eboot.bin", "SCE 1.3", 7);
	CHECK(apri(NULL) == IUP_OK && PR.controlli == 1 && PR.promozioni == 1 && ha(PR_APP "/eboot.bin", "SCE 1.3"));
	CHECK(iup_serve());
	PR.confuso = false;
	CHECK(apri(NULL) == IUP_OK && PR.controlli == 2 && PR.promozioni == 1 && !iup_serve());
	pulito(true);
}

static int a_meta; /* volte che la corrente ha lasciato i file senza la bolla */

/* Il guasto g all'operazione n di un'apertura, poi altre aperture senza guasti. false = le operazioni sono finite prima.
 * da_meta: si parte con i file al loro posto e senza bolla, come dopo una corrente mancata */
static bool guasto(fs_guasto g, int n, size_t parte, bool da_meta)
{
	const int male = dwtest_failures;
	inizio();
	if (da_meta) {
		CHECK(apri(NULL) == IUP_OK);
		PR.bolla = false;
		uint8_t *b;
		size_t k;
		char prova[PROVA_MAX];
		CHECK(copia_leggi(&b, &k, prova) == IUP_OK && prove_scrivi(1, prova));
		free(b);
		FS.fatte = 0;
	}
	FS.guasto = g;
	FS.quando = n;
	FS.parte = parte;
	const iup_esito e = apri(NULL);
	const bool preso = FS.fatte >= n, morto = FS.morto;
	if (!morto) {
		/* "c'è" solo se è vero (n 1 è la prima domanda di iup_serve; partendo da metà si può restare così fino all'apertura
		 * dopo), e chi non riesce non lascia niente a metà al suo posto */
		CHECK(e != IUP_OK || intera() || n == 1 || da_meta);
		CHECK(intera() || quanti(PR_APP) == 0 || da_meta);
		pulito(e != IUP_TEMPO);
	}
	a_meta += morto && !PR.bolla && fs_cerca(PR_APP "/eboot.bin");
	pr_riaccendi();
	g_in_volo = false;
	pulito(true);
	/* si riapre: alla prima, o alla seconda se il segno dei tentativi è rimasto indietro */
	apri(NULL);
	CHECK(intera());
	CHECK(apri(NULL) == IUP_OK && !iup_serve());
	CHECK(quanti(LAVORO) == 0 || morto || g == FS_LENTA || g == FS_ERRORE);
	CHECK(intera() && ha(PROVE, NULL));
	pulito(true);
	if (dwtest_failures != male)
		fprintf(stderr, "  guasto %d all'operazione %d, %u byte%s: esito %d\n", (int)g, n, (unsigned)parte,
		        da_meta ? ", da meta'" : "", (int)e);
	return preso;
}

static void guasti(void)
{
	static const fs_guasto TUTTI[] = {FS_ERRORE, FS_ROVINA, FS_MUTA, FS_LENTA};
	static const size_t PARTI[] = {0, 1, 10, 50};
	int quante = 0;
	for (int da_meta = 0; da_meta < 2; da_meta++) {
		for (size_t i = 0; i < sizeof(TUTTI) / sizeof(TUTTI[0]); i++)
			for (int n = 1; guasto(TUTTI[i], n, 0, da_meta); n++)
				quante++;
		for (size_t i = 0; i < sizeof(PARTI) / sizeof(PARTI[0]); i++) {
			for (int n = 1; guasto(FS_CORRENTE, n, PARTI[i], da_meta); n++)
				quante++;
			for (int n = 1; guasto(FS_PIENA, n, PARTI[i], da_meta); n++)
				quante++;
		}
	}
	CHECK(quante > 1500 && a_meta > 0); /* i guasti ci sono stati davvero, anche quello più brutto */
}

static void zitto(dw_log_level l, const char *t, void *u)
{
	(void)l;
	(void)t;
	(void)u;
}

TEST(test_installa_update)
{
	dw_log_set_callback(zitto, NULL); /* ogni guasto scriverebbe le sue righe */
	casi();
	copia_rovinata();
	sistema();
	guasti();
	dw_log_set_callback(NULL, NULL);
}
