/* SPDX-License-Identifier: AGPL-3.0-or-later
 * Prove OTA della tappa 4 (vita/otaprova/otaprova_tappa4.h e otaprova_guardia.h): lettura e scrittura delle opzioni di
 * interruzione, alterazione e guasto, nomi delle misure M1 e M2, e il numero K della prima operazione del client
 * sulla metà aggiorna, confrontato con il motore vero. Piano: piano_tappa4.md, 16 e 17.4. */
#include "dwtest.h"

#include "otaprova_guardia.h"
#include "otaprova_tappa4.h"

#include "dw/crypto.h"

/* ------------------------------------------------------------ K di "otaprova installa elenco=1" */

/* file system in memoria appena sufficiente per dw_oi_prepara senza guasti (quelli sono in test_ota_installa.c) */
typedef struct {
	char p[112];
	int b; /* contenuto, -1 = cartella */
} voce_fs;
static voce_fs g_f[96];
static int g_n;
static char g_testo[64][DW_OI_GIORNALE_TESTO_MAX];
static size_t g_len[64];
static int g_nt;

static int cerca(const char *p)
{
	for (int i = 0; i < g_n; i++)
		if (strcmp(g_f[i].p, p) == 0)
			return i;
	return -1;
}

static void crea(const char *p, const void *d, size_t n) /* d NULL = cartella */
{
	int i = cerca(p);
	if (i < 0 && g_n < (int)(sizeof(g_f) / sizeof(g_f[0])))
		i = g_n++;
	if (i < 0)
		return;
	snprintf(g_f[i].p, sizeof(g_f[i].p), "%s", p);
	g_f[i].b = -1;
	if (d && g_nt < (int)(sizeof(g_len) / sizeof(g_len[0])) && n <= sizeof(g_testo[0])) {
		memcpy(g_testo[g_nt], d, n);
		g_len[g_nt] = n;
		g_f[i].b = g_nt++;
	}
}

static int k_stat(void *c, const char *p, uint64_t *byte)
{
	(void)c;
	int i = cerca(p);
	if (i < 0)
		return DW_OI_FS_ASSENTE;
	*byte = g_f[i].b < 0 ? 0 : g_len[g_f[i].b];
	return 0;
}

static int k_sha(void *c, const char *p, uint64_t *byte, uint8_t sha[DW_SHA256_SIZE])
{
	int r = k_stat(c, p, byte);
	if (r == 0)
		dw_sha256(g_testo[g_f[cerca(p)].b], (size_t)*byte, sha);
	return r;
}

static int k_leggi(void *c, const char *p, char *buf, size_t cap, size_t *n)
{
	(void)c;
	int i = cerca(p);
	if (i < 0)
		return DW_OI_FS_ASSENTE;
	if (g_f[i].b < 0 || g_len[g_f[i].b] > cap)
		return -1;
	*n = g_len[g_f[i].b];
	memcpy(buf, g_testo[g_f[i].b], *n);
	return 0;
}

static int k_copia(void *c, const char *da, const char *a)
{
	(void)c;
	int i = cerca(da);
	if (i < 0)
		return -2;
	int b = g_f[i].b;
	crea(a, NULL, 0);
	g_f[cerca(a)].b = b;
	return 0;
}

static int k_rinomina(void *c, const char *da, const char *a)
{
	(void)c;
	int i = cerca(da);
	if (i < 0 || cerca(a) >= 0)
		return -2;
	snprintf(g_f[i].p, sizeof(g_f[i].p), "%s", a);
	return 0;
}

static int k_cancella(void *c, const char *p)
{
	(void)c;
	int i = cerca(p);
	if (i >= 0)
		g_f[i] = g_f[--g_n];
	return 0;
}

static int k_mkdir(void *c, const char *p)
{
	(void)c;
	crea(p, NULL, 0);
	return 0;
}

static int k_salva(void *c, const char *p, const void *d, size_t n)
{
	(void)c;
	crea(p, d, n);
	return 0;
}

static int k_svuota(void *c, const char *dir)
{
	(void)c;
	size_t l = strlen(dir);
	for (int i = g_n - 1; i >= 0; i--)
		if (strncmp(g_f[i].p, dir, l) == 0 && (g_f[i].p[l] == '/' || g_f[i].p[l] == '\0'))
			g_f[i] = g_f[--g_n];
	return 0;
}

static unsigned g_k_preparato, g_k_ultimo; /* operazione che salva il giornale PREPARATO, e l'ultima vista */

static void k_dopo(void *c, const dw_oi_op *op)
{
	(void)c;
	if (op->tipo == DW_OI_OP_SALVA && strcmp(op->da, DW_OI_GIORNALE) == 0 && !g_k_preparato)
		g_k_preparato = op->k;
	g_k_ultimo = op->k;
}

static void voce_prova(dw_oi_giornale *g, dw_ota_app app, const char *nome, dw_oi_azione az)
{
	const dw_oi_cartelle *c = dw_oi_cartelle_psvita();
	dw_oi_voce *v = &g->voce[g->n_voci++];
	char p[160], t[96];
	memset(v, 0, sizeof(*v));
	v->app = app;
	v->azione = az;
	snprintf(v->nome, sizeof(v->nome), "%s", nome);
	bool ver = strcmp(nome, "versione.txt") == 0;
	int n = ver ? snprintf(t, sizeof(t), "versione=0.2\nserie=2\nformato_dati=1\n") : snprintf(t, sizeof(t), "vecchio %s", nome);
	if (az == DW_OI_SOSTITUISCI) {
		v->byte_v = (uint32_t)n;
		dw_sha256(t, (size_t)n, v->sha_v);
		snprintf(p, sizeof(p), "%s/%s", c->installata[app], nome);
		crea(p, t, (size_t)n);
	}
	n = ver ? snprintf(t, sizeof(t), "versione=0.5\nserie=5\nformato_dati=1\n") : snprintf(t, sizeof(t), "nuovo %s", nome);
	v->byte_n = (uint32_t)n;
	dw_sha256(t, (size_t)n, v->sha_n);
	snprintf(p, sizeof(p), "%s/%s/%s", c->scarico, dw_ota_app_nome(app), nome);
	crea(p, t, (size_t)n);
}

/* resti: bit 0 precedente.nuova/, bit 1 precedente/ con il giornale (un aggiornamento di prima) */
static void k_prova(int quante, int resti)
{
	static dw_oi_lavoro lavoro;
	static dw_oi_giornale g;
	const dw_oi_cartelle *c = dw_oi_cartelle_psvita();
	dw_oi_fs fs;
	memset(&fs, 0, sizeof(fs));
	fs.stat = k_stat;
	fs.sha = k_sha;
	fs.leggi = k_leggi;
	fs.copia = k_copia;
	fs.rinomina = k_rinomina;
	fs.cancella = k_cancella;
	fs.mkdir = k_mkdir;
	fs.salva = k_salva;
	fs.svuota = k_svuota;
	fs.dopo_op = k_dopo;
	fs.lavoro = &lavoro;
	g_n = g_nt = 0;
	g_k_preparato = g_k_ultimo = 0;
	memset(&g, 0, sizeof(g));
	g.canale = DW_OTA_CANALE_PROVA;
	snprintf(g.tag, sizeof(g.tag), "locale-5");
	g.da = (dw_oi_versione){"0.2", 2, 1};
	g.a = (dw_oi_versione){"0.5", 5, 1};
	crea(c->installata[DW_OTA_APP_DREAMWARE], NULL, 0);
	crea(c->installata[DW_OTA_APP_AGGIORNA], NULL, 0);
	static const struct {
		dw_ota_app app;
		const char *nome;
		dw_oi_azione az;
	} V[] = {{DW_OTA_APP_AGGIORNA, "eboot.bin", DW_OI_SOSTITUISCI},
	         {DW_OTA_APP_AGGIORNA, "versione.txt", DW_OI_SOSTITUISCI},
	         {DW_OTA_APP_DREAMWARE, "eboot.bin", DW_OI_SOSTITUISCI},
	         {DW_OTA_APP_DREAMWARE, "versione.txt", DW_OI_SOSTITUISCI},
	         {DW_OTA_APP_AGGIORNA, "licenses/NUOVA.txt", DW_OI_NUOVO},
	         {DW_OTA_APP_DREAMWARE, "fonts/A.ttf", DW_OI_SOSTITUISCI},
	         {DW_OTA_APP_DREAMWARE, "fonts/B.ttf", DW_OI_SOSTITUISCI},
	         {DW_OTA_APP_DREAMWARE, "licenses/C.txt", DW_OI_SOSTITUISCI},
	         {DW_OTA_APP_DREAMWARE, "licenses/D.txt", DW_OI_NUOVO}};
	CHECK(quante <= (int)(sizeof(V) / sizeof(V[0])));
	for (int i = 0; i < quante; i++)
		voce_prova(&g, V[i].app, V[i].nome, V[i].az);
	dw_oi_ordina(g.voce, g.n_voci);
	if (resti & 1)
		crea(c->precedente_nuova, NULL, 0);
	if (resti & 2) {
		crea(c->precedente, NULL, 0);
		crea(c->giornale, "x", 1);
	}
	unsigned k = ota_k_preparazione(&g, (resti & 1) != 0, (resti & 2) != 0, (resti & 2) != 0);
	unsigned a = dw_oi_passi(&fs, c, &g, DW_OTA_APP_AGGIORNA, true, k, NULL, NULL);
	dw_oi_rapporto r;
	CHECK(dw_oi_prepara(&fs, c, &g, &r) == DW_OI_PREP_PRONTO);
	CHECK(g_k_preparato == k);
	CHECK(g_k_ultimo == k + a);
}

static void k_preparazione(void)
{
	static const int QUANTE[] = {4, 5, 7, 9};
	for (size_t i = 0; i < sizeof(QUANTE) / sizeof(QUANTE[0]); i++)
		for (int resti = 0; resti < 4; resti++)
			k_prova(QUANTE[i], resti);
}

/* ------------------------------------------------------------ opzioni */

/* scritte dal client, rilette da DRMW00002: uguali, e un file troncato non vale */
static void opzioni_file(void)
{
	for (int m = 0; m < OT4_N_MODI; m++)
		for (int s = 0; s < 2; s++) {
			ot4_opzioni a, b;
			memset(&a, 0, sizeof(a));
			a.interrompi = 12;
			a.modo = (ot4_modo)m;
			a.sempre = s == 1;
			a.altera = (ot4_altera)(m % OT4_N_ALTERE);
			char t[OT4_TESTO_MAX];
			size_t n = ot4_opzioni_testo(&a, t, sizeof(t));
			CHECK(n > 0 && n + 1 < sizeof(t) && strlen(t) == n);
			CHECK(ot4_opzioni_leggi(t, true, &b) && b.interrompi == 12 && b.modo == a.modo && b.sempre == a.sempre &&
			      b.altera == a.altera && !b.elenco && !b.forza && b.interrompi_client == 0);
			CHECK(ot4_interrompi(&b, false, 12) && !ot4_interrompi(&b, false, 11) && !ot4_interrompi(&b, true, 12));
			t[n - 3] = '\0'; /* manca "fine=1" intero */
			CHECK(!ot4_opzioni_leggi(t, true, &b));
		}
	ot4_opzioni o;
	/* il comando vuoto è un'installazione normale; le chiavi del file non valgono sulla riga di comando */
	CHECK(ot4_opzioni_leggi("", false, &o) && !o.interrompi && !o.interrompi_client && o.altera == OT4_ALTERA_NIENTE);
	CHECK(!ot4_opzioni_leggi("", true, &o) && !ot4_opzioni_leggi("fine=1", false, &o));
	CHECK(!ot4_interrompi(&o, true, 0) && !ot4_interrompi(&o, false, 0));
	char t[OT4_TESTO_MAX];
	volatile size_t poco = 16; /* volatile: il compilatore vedrebbe il testo tagliato e avviserebbe */
	memset(&o, 0, sizeof(o));
	CHECK(ot4_opzioni_testo(&o, t, poco) == 0);
}

TEST(test_ot4_opzioni)
{
	ot4_opzioni o;
	for (int i = 0; i < OT4_N_MODI; i++) {
		char t[64];
		snprintf(t, sizeof(t), "interrompi=3 modo=%s", OT4_MODI[i]);
		CHECK(ot4_opzioni_leggi(t, false, &o) && (int)o.modo == i && o.interrompi == 3);
	}
	for (int i = 0; i < OT4_N_ALTERE; i++) {
		char t[64];
		snprintf(t, sizeof(t), "altera=%s", OT4_ALTERE[i]);
		CHECK(ot4_opzioni_leggi(t, false, &o) && (int)o.altera == i);
	}
	CHECK(ot4_opzioni_leggi("  elenco=1   forza=1 ", false, &o) && o.elenco && o.forza);
	CHECK(ot4_opzioni_leggi("interrompi_client=7 modo=riavvia", false, &o) && ot4_interrompi(&o, true, 7) &&
	      !ot4_interrompi(&o, false, 7));
	static const char *const NO[] = {"interrompi=3", "interrompi_client=3", "interrompi=x modo=esci", "interrompi=1000 modo=esci",
	                                 "modo=altro", "modo=", "altera=tutto", "sempre=2", "elenco", "=1", "forza=1 boh=1",
	                                 "interrompi=-1 modo=esci", "una_chiave_piu_lunga_di_23=1"};
	for (size_t i = 0; i < sizeof(NO) / sizeof(NO[0]); i++)
		CHECK(!ot4_opzioni_leggi(NO[i], false, &o));
	opzioni_file();
	k_preparazione();
}

/* ------------------------------------------------------------ guasti e nomi */

static void guasti_file(void)
{
	for (int m = 0; m < OT4_N_GUASTI; m++) {
		ot4_guasto a = {5, (ot4_guasto_modo)m, m == OT4_G_TARDI ? 40u : 0u, 3}, b;
		char t[OT4_TESTO_MAX];
		size_t n = ot4_guasto_testo(&a, t, sizeof(t));
		CHECK(n > 0 && ot4_guasto_leggi(t, true, &b) && b.serie == 5 && b.modo == a.modo && b.secondi == a.secondi &&
		      b.volte == 3);
		t[n - 3] = '\0';
		CHECK(!ot4_guasto_leggi(t, true, &b)); /* troncato: nessun guasto */
	}
	char t[OT4_TESTO_MAX];
	CHECK(ot4_agg_guasto_testo(5, t, sizeof(t)) > 0 && ot4_agg_guasto_leggi(t, true) == 5);
	/* come li scrive chi legge il piano: modo=tardi=S */
	ot4_guasto g;
	CHECK(ot4_guasto_leggi("serie=5 modo=tardi=120", false, &g) && g.modo == OT4_G_TARDI && g.secondi == 120);
	CHECK(!ot4_guasto_leggi("togli", false, &g) && ot4_agg_guasto_leggi("togli", false) == 0);
}

/* i file delle opzioni stanno nella cartella di prova; quelli delle misure sono due percorsi esatti per parte */
static void nomi_tappa4(void)
{
	static const char *const PROVA[] = {OT4_INSTALLA_OPZIONI, OT4_GUASTO, OT4_AGG_GUASTO, OT4_M1_NEW, OT4_M2_NEW};
	for (size_t i = 0; i < sizeof(PROVA) / sizeof(PROVA[0]); i++)
		CHECK(ota_in_cartella_prova(PROVA[i]) && ota_write_ok(PROVA[i]) && ota_seconda_write_ok(PROVA[i]));
	static const char *const M2[] = {OT4_M2_RADICE, OT4_M2_LICENZE}, *const M1[] = {OT4_M1_LICENZE, OT4_M1_DENTRO};
	for (int i = 0; i < 2; i++) {
		CHECK(ot4_m2_ok(M2[i]) && !ot4_m1_ok(M2[i]) && ot4_m1_ok(M1[i]) && !ot4_m2_ok(M1[i]));
		CHECK(!dw_oi_scrittura_ok(DW_OI_AGGIORNA, M2[i]) && !dw_oi_scrittura_ok(DW_OI_CLIENT, M1[i]));
	}
	CHECK(!ot4_m2_ok(NULL) && !ot4_m2_ok("ux0:app/DRMW00002/eboot.bin") && !ot4_m2_ok("ux0:app/DRMW00001/otaprova.new"));
}

TEST(test_ot4_guasti)
{
	ot4_guasto g;
	CHECK(ot4_guasto_leggi("serie=5 modo=avvio", false, &g) && g.modo == OT4_G_AVVIO && g.volte == 0);
	CHECK(ot4_guasto_leggi("serie=5 modo=prima volte=3", false, &g) && g.modo == OT4_G_PRIMA && g.volte == 3);
	CHECK(ot4_guasto_leggi("serie=5 modo=tardi secondi=40", false, &g) && g.modo == OT4_G_TARDI && g.secondi == 40);
	CHECK(ot4_guasto_leggi("tardi=40 serie=5", false, &g) && g.modo == OT4_G_TARDI && g.secondi == 40);
	static const char *const NO[] = {"", "serie=5", "modo=avvio", "serie=0 modo=avvio", "serie=5 modo=tardi", "serie=5 modo=tardi=0",
	                                 "serie=5 modo=boh", "serie=5 modo=avvio volte=100"};
	for (size_t i = 0; i < sizeof(NO) / sizeof(NO[0]); i++)
		CHECK(!ot4_guasto_leggi(NO[i], false, &g));
	CHECK(ot4_agg_guasto_leggi("serie=5 avvio=esci", false) == 5);
	CHECK(ot4_agg_guasto_leggi("serie=5", false) == 0 && ot4_agg_guasto_leggi("serie=5 avvio=crash", false) == 0 &&
	      ot4_agg_guasto_leggi("serie=5 avvio=esci", true) == 0);
	guasti_file();
	nomi_tappa4();
}
