/* SPDX-License-Identifier: AGPL-3.0-or-later
 * Aggiornamenti OTA, tappa 4 (dw/ota_installa.h): formati, ordine, classificazione e soprattutto il motore su un
 * file system in memoria, interrotto dopo OGNI cambiamento del disco (più fitto di "dopo ogni operazione K": una
 * copia e un salvataggio hanno dentro anche i loro passi a metà) e di nuovo durante la ripresa. Le riprese
 * passano dalle stesse decisioni dei programmi veri (dw_oi_client_avvio, dw_oi_decidi_aggiorna): alla fine le due
 * app devono essere intere, o tutte com'erano (N) o tutte nuove (N+1). Per dwps e dwboot (tappa 5) c'è in più un modello
 * della console intera: accensioni, plugin in memoria, registro di dwboot, partite, riavvii.
 * Il client segna in ricorda.txt la versione tornata indietro, anche lui interrotto a ogni passo (tappa 6).
 * Piani: research_notes/Aggiornamenti OTA/piano_tappa4.md, 17.1, piano_tappa5.md, 13, e piano_tappa6.md, 11. */
#include "dwtest.h"

#include "dw/ota_installa.h"
#include "dw/ota_vista.h"
#include "dwboot_ota.h"

#include <setjmp.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ------------------------------------------------------------ contenuti (immutabili) */

#define ARENA_MAX (6u * 1024u * 1024u)
#define BLOB_MAX 24000

typedef struct {
	const char *d;
	size_t n;
	uint8_t sha[DW_SHA256_SIZE];
	bool ha_sha;
} blob;
static blob g_blob[BLOB_MAX];
static int g_n_blob;
static char *g_arena;
static size_t g_arena_n;

static int blob_nuovo(const void *d, size_t n)
{
	if (!g_arena)
		g_arena = (char *)malloc(ARENA_MAX);
	if (!g_arena || g_n_blob == BLOB_MAX || g_arena_n + n + 1 > ARENA_MAX) {
		fprintf(stderr, "prova: memoria dei contenuti finita\n");
		exit(2);
	}
	blob *b = &g_blob[g_n_blob];
	char *p = g_arena + g_arena_n;
	if (n)
		memcpy(p, d, n);
	p[n] = '\0';
	g_arena_n += n + 1;
	b->d = p;
	b->n = n;
	b->ha_sha = false;
	return g_n_blob++;
}

static const uint8_t *blob_sha(int i)
{
	if (!g_blob[i].ha_sha) {
		dw_sha256(g_blob[i].d, g_blob[i].n, g_blob[i].sha);
		g_blob[i].ha_sha = true;
	}
	return g_blob[i].sha;
}

/* ------------------------------------------------------------ disco */

#define NODI_MAX 96
typedef struct {
	char p[112];
	int b;      /* contenuto, -1 = cartella */
	bool letto; /* impronta calcolata dopo l'ultima modifica (R6) */
} nodo;
typedef struct {
	nodo f[NODI_MAX];
	int n;
} disco;

static disco D; /* il disco di adesso */

/* guasti */
static jmp_buf g_salto;
static unsigned g_mut;          /* cambiamenti del disco fatti */
static unsigned g_taglio;       /* la corrente manca prima del cambiamento numero ... (0 = mai) */
static unsigned g_pieno_da;     /* scheda piena dal cambiamento numero ... (0 = mai) */
static bool g_no_tra_cartelle;  /* rinomina fra cartelle diverse rifiutata (M1 e M2 fallite) */
static unsigned g_muori_k;      /* il programma muore dopo la sua operazione numero ... (0 = mai) */
static const char *g_non_letto; /* pezzo di percorso che dà errore di lettura */
static const char *g_non_cancella; /* pezzo di percorso di un file che non si cancella (plugin in memoria) */
/* regole controllate qui dentro */
static bool g_zona;
static unsigned g_viol_zona, g_viol_letto, g_viol_sopra, g_viol_percorso;
static unsigned g_interruzioni; /* interruzioni provate in tutto */

enum { SALTO_CORRENTE = 1, SALTO_CRASH = 2 };

static void passo(void)
{
	if (++g_mut == g_taglio)
		longjmp(g_salto, SALTO_CORRENTE);
}

static int nodo_cerca(const char *p)
{
	for (int i = 0; i < D.n; i++)
		if (strcmp(D.f[i].p, p) == 0)
			return i;
	return -1;
}

static void nodo_metti(const char *p, int b)
{
	int i = nodo_cerca(p);
	if (i < 0) {
		if (D.n == NODI_MAX || strlen(p) >= sizeof(D.f[0].p)) {
			fprintf(stderr, "prova: disco pieno di nodi (%s)\n", p);
			exit(2);
		}
		i = D.n++;
		snprintf(D.f[i].p, sizeof(D.f[i].p), "%s", p);
	}
	D.f[i].b = b;
	D.f[i].letto = false;
}

static void nodo_togli(int i) { D.f[i] = D.f[--D.n]; }

static void metti(const char *p, const char *testo) { nodo_metti(p, blob_nuovo(testo, strlen(testo))); }

static bool c_e(const char *p) { return nodo_cerca(p) >= 0; }

static bool padre_c_e(const char *p)
{
	char d[112];
	snprintf(d, sizeof(d), "%s", p);
	char *b = strrchr(d, '/');
	if (!b)
		return false;
	*b = '\0';
	return c_e(d);
}

static bool pieno(void) { return g_pieno_da && g_mut + 1 >= g_pieno_da; }
static bool in_app(const char *p) { return strncmp(p, "ux0:app/", 8) == 0; }
static bool e_part(const char *p)
{
	size_t l = strlen(p);
	return l > 5 && strcmp(p + l - 5, ".part") == 0;
}

static void entra(bool rinomina)
{
	if (g_zona && !rinomina)
		g_viol_zona++; /* R5: fra la cancellazione e la rinomina nient'altro */
	g_zona = false;
}

static int m_stat(void *ctx, const char *p, uint64_t *byte)
{
	(void)ctx;
	entra(false);
	int i = nodo_cerca(p);
	if (i < 0)
		return DW_OI_FS_ASSENTE;
	*byte = D.f[i].b < 0 ? 0 : g_blob[D.f[i].b].n;
	return 0;
}

static int m_sha(void *ctx, const char *p, uint64_t *byte, uint8_t sha[DW_SHA256_SIZE])
{
	(void)ctx;
	entra(false);
	if (g_non_letto && strstr(p, g_non_letto))
		return -5;
	int i = nodo_cerca(p);
	if (i < 0)
		return DW_OI_FS_ASSENTE;
	if (D.f[i].b < 0)
		return -1;
	*byte = g_blob[D.f[i].b].n;
	memcpy(sha, blob_sha(D.f[i].b), DW_SHA256_SIZE);
	D.f[i].letto = true;
	return 0;
}

#define OTA "ux0:data/dreamware-ota"
#define GIORNALE OTA "/giornale.txt"
#define RICHIESTA OTA "/richiesta.txt"
#define IN_PROVA OTA "/versione.in_prova"
#define IN_CORSO OTA "/aggiornamento.in_corso"
#define RIPRISTINA OTA "/ripristina.richiesta"
#define RICORDA OTA "/ricorda.txt"
#define SCARICO OTA "/scarico"
#define PRONTO SCARICO "/pronto.txt"
#define PREC OTA "/precedente"
#define PREC_N OTA "/precedente.nuova"
#define APP_D "ux0:app/DRMW00001"
#define APP_A "ux0:app/DRMW00002"

static const dw_oi_cartelle C = {
	.installata = {[DW_OTA_APP_DREAMWARE] = APP_D, [DW_OTA_APP_AGGIORNA] = APP_A},
	.scarico = SCARICO,
	.pronto = PRONTO,
	.precedente = PREC,
	.precedente_nuova = PREC_N,
	.elenco = PREC "/elenco.txt",
	.elenco_nuovo = PREC_N "/elenco.txt",
	.giornale = GIORNALE,
	.in_prova = IN_PROVA,
};

static int m_leggi(void *ctx, const char *p, char *buf, size_t cap, size_t *n)
{
	(void)ctx;
	entra(false);
	if (g_non_letto && strstr(p, g_non_letto))
		return -5;
	int i = nodo_cerca(p);
	if (i < 0 && !in_app(p)) { /* dwf_apri_lettura: manca il file, vale il .tmp */
		char t[120];
		snprintf(t, sizeof(t), "%s.tmp", p);
		i = nodo_cerca(t);
	}
	if (i < 0)
		return DW_OI_FS_ASSENTE;
	if (D.f[i].b < 0 || g_blob[D.f[i].b].n > cap)
		return -1;
	*n = g_blob[D.f[i].b].n;
	memcpy(buf, g_blob[D.f[i].b].d, *n);
	return 0;
}

static int m_copia(void *ctx, const char *da, const char *a)
{
	(void)ctx;
	entra(false);
	int i = nodo_cerca(da);
	if (i < 0 || D.f[i].b < 0 || !padre_c_e(a)) {
		g_viol_percorso++;
		return -2;
	}
	if (in_app(a) && !e_part(a))
		g_viol_sopra++; /* mai una copia direttamente sul nome installato */
	int b = D.f[i].b;
	if (pieno())
		return -28;
	passo();
	nodo_metti(a, blob_nuovo("", 0));
	passo();
	nodo_metti(a, blob_nuovo(g_blob[b].d, g_blob[b].n / 2));
	if (pieno())
		return -28;
	passo();
	nodo_metti(a, b);
	return 0;
}

static bool stessa_radice(const char *a, const char *b) { return in_app(a) == in_app(b); }

static int m_rinomina(void *ctx, const char *da, const char *a)
{
	(void)ctx;
	entra(true);
	int i = nodo_cerca(da);
	if (i < 0 || !padre_c_e(a)) {
		g_viol_percorso++;
		return -2;
	}
	if (c_e(a)) {
		g_viol_sopra++;
		return (int)0x80010011;
	}
	if (g_no_tra_cartelle && !stessa_radice(da, a))
		return (int)0x80010016;
	passo();
	nodo n = D.f[i];
	nodo_togli(i);
	nodo_metti(a, n.b);
	return 0;
}

static int m_cancella(void *ctx, const char *p)
{
	(void)ctx;
	entra(false);
	int i = nodo_cerca(p);
	if (i < 0)
		return 0;
	if (in_app(p) && !e_part(p) && !D.f[i].letto)
		g_viol_letto++; /* R6 */
	if (g_non_cancella && strstr(p, g_non_cancella))
		return (int)0x80010010;
	passo();
	nodo_togli(nodo_cerca(p));
	return 0;
}

static int m_mkdir(void *ctx, const char *p)
{
	(void)ctx;
	entra(false);
	if (c_e(p))
		return 0;
	if (!padre_c_e(p)) {
		g_viol_percorso++;
		return -2;
	}
	if (pieno())
		return -28;
	passo();
	nodo_metti(p, -1);
	return 0;
}

static int m_salva(void *ctx, const char *p, const void *d, size_t n)
{
	(void)ctx;
	entra(false);
	char t[120];
	snprintf(t, sizeof(t), "%s.tmp", p);
	if (!padre_c_e(p)) {
		g_viol_percorso++;
		return -2;
	}
	if (pieno())
		return -28;
	passo();
	nodo_metti(t, blob_nuovo(d, n / 2));
	if (pieno()) { /* dwf_salva toglie il .tmp scritto a metà */
		nodo_togli(nodo_cerca(t));
		return -28;
	}
	passo();
	nodo_metti(t, blob_nuovo(d, n));
	int i = nodo_cerca(p);
	if (i >= 0) {
		passo();
		nodo_togli(nodo_cerca(p));
	}
	passo();
	i = nodo_cerca(t);
	int b = D.f[i].b;
	nodo_togli(i);
	nodo_metti(p, b);
	return 0;
}

/* file lasciato da un computer: non è nell'elenco chiuso, quindi resta e tiene la sua cartella (come svuota() in
 * vita/common/ota_installa_vita.c) */
#define ESTRANEO ".DS_Store"
static const char *g_non_tolto; /* pezzo di percorso che la scheda non cancella svuotando una cartella */

static bool resta(const char *p) { return strstr(p, ESTRANEO) || (g_non_tolto && strstr(p, g_non_tolto)); }

static bool resta_in(const char *dir)
{
	size_t l = strlen(dir);
	for (int i = 0; i < D.n; i++)
		if (strncmp(D.f[i].p, dir, l) == 0 && D.f[i].p[l] == '/' && resta(D.f[i].p))
			return true;
	return false;
}

static int m_svuota(void *ctx, const char *dir)
{
	(void)ctx;
	entra(false);
	size_t l = strlen(dir);
	for (int giro = 0; giro < 3; giro++) /* i file delle sottocartelle, i file accanto, le cartelle */
		for (int i = D.n - 1; i >= 0; i--)
			if (i < D.n && strncmp(D.f[i].p, dir, l) == 0 && D.f[i].p[l] == '/' && !resta(D.f[i].p) &&
			    (giro == 2 ? !resta_in(D.f[i].p) : D.f[i].b >= 0 && (giro == 1 || strchr(D.f[i].p + l + 1, '/')))) {
				passo();
				nodo_togli(i);
				i = D.n; /* nodo_togli sposta l'ultimo: si riparte */
			}
	if (resta_in(dir))
		return -39; /* cartella non vuota: il codice preciso non conta */
	if (c_e(dir)) {
		passo();
		nodo_togli(nodo_cerca(dir));
	}
	return 0;
}

/* operazioni viste (per il confronto con dw_oi_passi) */
typedef struct {
	dw_oi_op_tipo tipo;
	bool zona;
	unsigned k;
	char da[112], a[112];
} op_vista;
static op_vista g_op[200];
static unsigned g_n_op;

static void op_segna(const dw_oi_op *op)
{
	if (g_n_op == 200)
		return;
	op_vista *o = &g_op[g_n_op++];
	o->tipo = op->tipo;
	o->zona = op->zona_critica;
	o->k = op->k;
	snprintf(o->da, sizeof(o->da), "%s", op->da);
	snprintf(o->a, sizeof(o->a), "%s", op->a ? op->a : "");
}

static void m_dopo_op(void *ctx, const dw_oi_op *op)
{
	(void)ctx;
	op_segna(op);
	g_zona = op->zona_critica;
	if (g_muori_k && op->k == g_muori_k)
		longjmp(g_salto, SALTO_CRASH);
}

static dw_oi_lavoro g_lavoro;
static dw_oi_fs F;
static dw_oi_giornale G; /* quello del programma in esecuzione */

static void programma_parte(void)
{
	memset(&F, 0, sizeof(F));
	F.stat = m_stat;
	F.sha = m_sha;
	F.leggi = m_leggi;
	F.copia = m_copia;
	F.rinomina = m_rinomina;
	F.cancella = m_cancella;
	F.mkdir = m_mkdir;
	F.salva = m_salva;
	F.svuota = m_svuota;
	F.dopo_op = m_dopo_op;
	F.lavoro = &g_lavoro;
	g_zona = false;
	memset(&G, 0xEE, sizeof(G)); /* chi legge un giornale non caricato si vede */
}

/* ------------------------------------------------------------ aggiornamenti di prova */

#define NUOVO 1
#define UGUALE 2
typedef struct {
	dw_ota_app app;
	const char *nome;
	int tipo; /* 0 = cambia, NUOVO, UGUALE (non cambia) */
} riga_prova;

/* 2 file: Dreamware Aggiornamento già N+1 (reinstallato a mano), cambia solo Dreamware */
static const riga_prova P2[] = {{DW_OTA_APP_DREAMWARE, "versione.txt", 0},
                                {DW_OTA_APP_DREAMWARE, "eboot.bin", 0},
                                {DW_OTA_APP_DREAMWARE, "fonts/A.ttf", UGUALE},
                                {DW_OTA_APP_AGGIORNA, "eboot.bin", UGUALE},
                                {DW_OTA_APP_AGGIORNA, "versione.txt", UGUALE}};
/* 5 file */
static const riga_prova P5[] = {{DW_OTA_APP_DREAMWARE, "versione.txt", 0}, {DW_OTA_APP_DREAMWARE, "eboot.bin", 0},
                                {DW_OTA_APP_DREAMWARE, "licenses/NUOVA.txt", NUOVO},
                                {DW_OTA_APP_DREAMWARE, "licenses/LICENSE.txt", UGUALE},
                                {DW_OTA_APP_AGGIORNA, "versione.txt", 0}, {DW_OTA_APP_AGGIORNA, "eboot.bin", 0}};
/* 10 file, con una sottocartella che non c'era (certs/) e file nuovi in tutte e due le app */
static const riga_prova P10[] = {
	{DW_OTA_APP_DREAMWARE, "eboot.bin", 0},           {DW_OTA_APP_DREAMWARE, "versione.txt", 0},
	{DW_OTA_APP_DREAMWARE, "otaprova.self", 0},       {DW_OTA_APP_DREAMWARE, "licenses/LICENSE.txt", 0},
	{DW_OTA_APP_DREAMWARE, "fonts/A.ttf", 0},         {DW_OTA_APP_DREAMWARE, "certs/ota-ca.pem", NUOVO},
	{DW_OTA_APP_DREAMWARE, "licenses/NUOVA.txt", NUOVO}, {DW_OTA_APP_DREAMWARE, "fonts/B.ttf", UGUALE},
	{DW_OTA_APP_AGGIORNA, "eboot.bin", 0},            {DW_OTA_APP_AGGIORNA, "versione.txt", 0},
	{DW_OTA_APP_AGGIORNA, "licenses/NUOVA.txt", NUOVO}};

/* tappa 5: cambiano tutti e due i plugin, o uno solo */
static const riga_prova PDUE[] = {{DW_OTA_APP_DREAMWARE, "versione.txt", 0}, {DW_OTA_APP_DREAMWARE, "dwboot.suprx", 0},
                                  {DW_OTA_APP_DREAMWARE, "dwps.skprx", 0},   {DW_OTA_APP_DREAMWARE, "eboot.bin", 0},
                                  {DW_OTA_APP_AGGIORNA, "versione.txt", 0},  {DW_OTA_APP_AGGIORNA, "eboot.bin", 0}};
static const riga_prova PDWPS[] = {{DW_OTA_APP_DREAMWARE, "versione.txt", 0}, {DW_OTA_APP_DREAMWARE, "dwboot.suprx", UGUALE},
                                   {DW_OTA_APP_DREAMWARE, "dwps.skprx", 0},   {DW_OTA_APP_DREAMWARE, "eboot.bin", 0},
                                   {DW_OTA_APP_AGGIORNA, "versione.txt", 0},  {DW_OTA_APP_AGGIORNA, "eboot.bin", 0}};
static const riga_prova PDWBOOT[] = {{DW_OTA_APP_DREAMWARE, "versione.txt", 0}, {DW_OTA_APP_DREAMWARE, "dwboot.suprx", 0},
                                     {DW_OTA_APP_DREAMWARE, "dwps.skprx", UGUALE}, {DW_OTA_APP_DREAMWARE, "eboot.bin", 0},
                                     {DW_OTA_APP_AGGIORNA, "versione.txt", 0},  {DW_OTA_APP_AGGIORNA, "eboot.bin", 0}};

typedef struct {
	const char *nome;
	const riga_prova *r;
	int n;
} caso;
enum { C_DUE = 3, C_DWPS, C_DWBOOT, C_N }; /* i casi con i plugin */
static const caso CASI[C_N] = {{"2 file", P2, DW_ARRAY_LEN(P2)},
                               {"5 file", P5, DW_ARRAY_LEN(P5)},
                               {"10 file", P10, DW_ARRAY_LEN(P10)},
                               [C_DUE] = {"dwps e dwboot", PDUE, DW_ARRAY_LEN(PDUE)},
                               [C_DWPS] = {"solo dwps", PDWPS, DW_ARRAY_LEN(PDWPS)},
                               [C_DWBOOT] = {"solo dwboot", PDWBOOT, DW_ARRAY_LEN(PDWBOOT)}};

#define SERIE_V 2
#define SERIE_N 5
static const dw_oi_versione VER_V = {"0.2", SERIE_V, 1}, VER_N = {"0.5", SERIE_N, 2};
/* Formato dei dati della versione nuova: di serie più alto di quello installato (da 1 a 2, come dalla 1.0 alla 1.1), così
 * ogni prova qui sotto, interruzioni e ritorni compresi, vale per il caso più difficile. Con 1 resta uguale. */
static uint32_t g_formato_n = 2;

/* contenuto del file nella serie (uguale nelle due se non cambia) */
static const char *contenuto(const riga_prova *r, int serie)
{
	static char t[96];
	int s = r->tipo == UGUALE ? SERIE_N : serie;
	if (strcmp(r->nome, "versione.txt") == 0)
		snprintf(t, sizeof(t), "versione=0.%d\nserie=%d\nformato_dati=%u\nbuild=sviluppo\n", s, s,
		         s == SERIE_N ? (unsigned)g_formato_n : 1u);
	else
		snprintf(t, sizeof(t), "%s %s serie %d", dw_ota_app_nome(r->app), r->nome, s);
	return t;
}

static dw_ota_manifesto MAN;
static uint8_t MAN_ID[DW_SHA256_SIZE];
static const caso *g_caso;
static bool g_vecchio; /* all'inizio c'è già un giornale OK con la sua versione precedente */
static char g_pending[DW_OI_DWPS_PENDING_TESTO + 8]; /* ux0:data/dreamware/dwps.pending, "" = non c'è */
static unsigned g_riavvii; /* riavvii voluti da DRMW00002 */

static void cartella(const char *p)
{
	if (!c_e(p))
		nodo_metti(p, -1);
}

static void con_cartelle(const char *base, const char *nome)
{
	char d[112];
	const char *b = strchr(nome, '/');
	cartella(base);
	if (b) {
		snprintf(d, sizeof(d), "%s/%.*s", base, (int)(b - nome), nome);
		cartella(d);
	}
}

static void copia_testa(dw_oi_giornale *g, const dw_oi_versione *da, const dw_oi_versione *a)
{
	memset(g, 0, sizeof(*g));
	g->canale = DW_OTA_CANALE_PROVA;
	snprintf(g->tag, sizeof(g->tag), "locale-%u", (unsigned)a->serie);
	g->da = *da;
	g->a = *a;
	dw_sha256("x", 1, g->id);
}

/* il disco prima dell'aggiornamento: due app N, scarico/ pronto; con_vecchio: un giornale OK (1 -> 2) */
static void prepara_disco(const caso *c, bool con_vecchio)
{
	g_caso = c;
	g_vecchio = con_vecchio;
	g_n_blob = 0;
	g_arena_n = 0;
	memset(&D, 0, sizeof(D));
	cartella("ux0:data");
	cartella(OTA);
	cartella("ux0:app");
	cartella(APP_D);
	cartella(APP_A);
	cartella(SCARICO);
	cartella(SCARICO "/dreamware");
	cartella(SCARICO "/aggiorna");
	metti(APP_D "/sce_sys", "mai toccata"); /* un file fuori dall'elenco chiuso */
	memset(&MAN, 0, sizeof(MAN));
	MAN.canale = DW_OTA_CANALE_PROVA;
	MAN.serie = SERIE_N;
	MAN.formato_dati = g_formato_n;
	snprintf(MAN.versione, sizeof(MAN.versione), "0.5");
	snprintf(MAN.tag, sizeof(MAN.tag), "locale-5");
	dw_ota_pronto pr;
	memset(&pr, 0, sizeof(pr));
	for (int i = 0; i < c->n; i++) {
		const riga_prova *r = &c->r[i];
		char p[112];
		const char *app = C.installata[r->app];
		if (r->tipo != NUOVO) {
			con_cartelle(app, r->nome);
			snprintf(p, sizeof(p), "%s/%s", app, r->nome);
			metti(p, contenuto(r, SERIE_V));
		}
		const char *t = contenuto(r, SERIE_N);
		dw_ota_file *f = &MAN.file[MAN.n_file++];
		f->app = r->app;
		snprintf(f->nome, sizeof(f->nome), "%s", r->nome);
		f->byte = (uint32_t)strlen(t);
		dw_sha256(t, strlen(t), f->sha256);
		if (r->tipo == UGUALE)
			continue;
		snprintf(p, sizeof(p), SCARICO "/%s", dw_ota_app_nome(r->app));
		con_cartelle(p, r->nome);
		snprintf(p, sizeof(p), SCARICO "/%s/%s", dw_ota_app_nome(r->app), r->nome);
		metti(p, t);
		pr.file++;
		pr.byte += strlen(t);
	}
	metti(SCARICO "/manifest.txt", "manifesto di prova della serie 5\n");
	metti(SCARICO "/manifest.sig", "firma");
	memcpy(MAN_ID, blob_sha(D.f[nodo_cerca(SCARICO "/manifest.txt")].b), sizeof(MAN_ID));
	memcpy(pr.manifesto, MAN_ID, sizeof(MAN_ID));
	pr.canale = DW_OTA_CANALE_PROVA;
	pr.serie = SERIE_N;
	snprintf(pr.tag, sizeof(pr.tag), "locale-5");
	char t[DW_OTA_PRONTO_TESTO_MAX + 1];
	CHECK(dw_ota_pronto_testo(&pr, t, sizeof(t)) > 0);
	metti(PRONTO, t);
	if (con_vecchio) {
		static dw_oi_giornale g;
		static char gt[DW_OI_GIORNALE_TESTO_MAX + 1];
		const dw_oi_versione uno = {"0.1", 1, 1};
		copia_testa(&g, &uno, &VER_V);
		g.n_voci = 1;
		g.voce[0].app = DW_OTA_APP_DREAMWARE;
		snprintf(g.voce[0].nome, sizeof(g.voce[0].nome), "eboot.bin");
		g.voce[0].byte_v = 7;
		dw_sha256("vecchio", 7, g.voce[0].sha_v);
		const char *e = g_blob[D.f[nodo_cerca(APP_D "/eboot.bin")].b].d;
		g.voce[0].byte_n = (uint32_t)strlen(e);
		dw_sha256(e, strlen(e), g.voce[0].sha_n);
		cartella(PREC);
		cartella(PREC "/dreamware");
		metti(PREC "/dreamware/eboot.bin", "vecchio");
		CHECK(dw_oi_giornale_testo(&g, gt, sizeof(gt)) > 0);
		metti(PREC "/elenco.txt", gt);
		g.fase = DW_OI_OK;
		CHECK(dw_oi_giornale_testo(&g, gt, sizeof(gt)) > 0);
		metti(GIORNALE, gt);
	}
	g_mut = g_taglio = g_pieno_da = g_muori_k = 0;
	g_no_tra_cartelle = false;
	g_non_letto = NULL;
	g_non_tolto = NULL;
	g_non_cancella = NULL;
	g_n_op = 0;
	g_pending[0] = '\0';
	g_riavvii = 0;
}

/* ------------------------------------------------------------ i due programmi (come faranno B e C) */

typedef enum {
	P_FERMO,   /* Dreamware aperto nel menu: stabile */
	P_PASSA,   /* passaggio a DRMW00002 con richiesta.txt */
	P_RIAPRI,  /* DRMW00002 riapre Dreamware */
	P_RIAVVIA, /* riavvio */
	P_MENU,    /* DRMW00002 nel menu di emergenza: stabile, aspetta l'utente */
	P_ASSENTE, /* eboot.bin che manca: bolla */
} prog;

static dw_oi_client_esito g_ce;
static dw_oi_uscita g_ult_uscita;
static dw_oi_messaggio g_messaggio; /* ultimo messaggio del client */
static bool g_finestra;
static bool g_conferma = true;  /* il client arriva ai 90 s di menu */
static bool g_agg_rotto;        /* la DRMW00002 N+1 esce senza leggere niente */
static int g_serie_client;      /* serie compilata forzata (VPK a mano), 0 = quella dell'eboot.bin */

/* serie dell'eboot.bin installato, 0 = non c'è */
static int serie_eboot(const char *app)
{
	char p[112];
	snprintf(p, sizeof(p), "%s/eboot.bin", app);
	int i = nodo_cerca(p);
	if (i < 0)
		return 0;
	const char *s = strstr(g_blob[D.f[i].b].d, "serie ");
	return s ? atoi(s + 6) : 99;
}

static bool leggi_testo(const char *p, char *buf, size_t cap)
{
	size_t n = 0;
	if (m_leggi(NULL, p, buf, cap - 1, &n) != 0)
		return false;
	buf[n] = '\0';
	return true;
}

static prog passa(dw_oi_modo modo, dw_oi_causa causa)
{
	dw_oi_richiesta r;
	memset(&r, 0, sizeof(r));
	r.modo = modo;
	r.causa = causa;
	memcpy(r.id, G.id, sizeof(r.id));
	r.rtc0 = 1000;
	char t[DW_OI_RICHIESTA_TESTO_MAX];
	size_t n = dw_oi_richiesta_testo(&r, t, sizeof(t));
	if (n == 0 || !dw_oi_salva_verificato(&F, RICHIESTA, t, n) || !dw_oi_salva_verificato(&F, IN_CORSO, "1\n", 2)) {
		dw_oi_togli_verificato(&F, RICHIESTA);
		dw_oi_togli_verificato(&F, IN_CORSO);
		g_messaggio = DW_OI_M_PIENA;
		return P_FERMO;
	}
	return P_PASSA;
}

/* main.c scrive dwps.pending */
static bool pending_scrivi(void *ctx, const char *testo)
{
	(void)ctx;
	if (pieno())
		return false;
	passo();
	snprintf(g_pending, sizeof(g_pending), "%s", testo);
	return true;
}

static bool g_dwboot_fermo; /* come lo calcola dwo_avvio: lo dice la console finta, più sotto */
static dw_oi_client_avvio_in client_in(bool richiesta)
{
	dw_oi_client_avvio_in in;
	memset(&in, 0, sizeof(in));
	in.serie = (uint32_t)(g_serie_client ? g_serie_client : serie_eboot(APP_D));
	in.richiesta_rimasta = richiesta;
	in.dwps_pending = g_pending[0] ? g_pending : NULL;
	in.dwps_salta = pending_scrivi;
	in.dwboot_fermo = g_dwboot_fermo;
	return in;
}

/* DRMW00002 ancora aperta (aggiorna_chiusa) */
static bool viva(void *ctx)
{
	(*(int *)ctx)++;
	return false;
}

/* ------------------------------------------------------------ versione tornata indietro (tappa 6, 6.2) */

static bool ricorda(dw_ota_ricorda *r)
{
	char t[DW_OTA_RICORDA_TESTO_MAX + 1];
	bool c = leggi_testo(RICORDA, t, sizeof(t));
	return dw_ota_ricorda_leggi(c ? t : NULL, c ? strlen(t) : 0, DW_OTA_CANALE_PROVA, r);
}

/* serie che la pagina non deve più proporre da sola, 0 = nessuna */
static uint32_t saltata(void)
{
	dw_ota_ricorda r;
	ricorda(&r);
	return r.saltata;
}

/* prendi_esito() di vita/client/ota_installa.c: la serie c'è se e solo se il giornale si è appena chiuso per una causa
 * che dice qualcosa della versione nuova, e finisce in ricorda.txt */
static void tornata(void)
{
	const bool chiuso = g_ce.giornale == 1 && !c_e(GIORNALE) && g_ce.azione != DW_OI_A_SCARTA,
	           sua = G.fase == DW_OI_RIPRISTINATO || (G.fase == DW_OI_ANNULLATO && G.causa != DW_OI_CAUSA_INTERROTTO);
	CHECK((g_ce.tornata != 0) == (chiuso && sua));
	if (!g_ce.tornata) {
		CHECK(!g_ce.tornata_versione[0] && !g_ce.tornata_mano);
		return;
	}
	CHECK(g_ce.tornata == G.a.serie && strcmp(g_ce.tornata_versione, G.a.versione) == 0);
	CHECK(g_ce.tornata_mano == (G.causa == DW_OI_CAUSA_MANO) && g_ce.seguito == DW_OI_CL_NIENTE);
	dw_ota_ricorda r;
	char t[DW_OTA_RICORDA_TESTO_MAX];
	ricorda(&r);
	dw_ota_ricorda_tornata(&r, g_ce.tornata, g_ce.tornata_versione, g_ce.tornata_mano);
	size_t n = dw_ota_ricorda_testo(&r, t, sizeof(t));
	CHECK(n > 0);
	dw_oi_salva_verificato(&F, RICORDA, t, n);
}

/* Dal disco di adesso: se si finisce tutto com'era, è la versione nuova a essere tornata indietro? No finché si era
 * ancora nella preparazione, sì da quando si passa a DRMW00002. */
static bool oltre_preparazione(void)
{
	static dw_oi_giornale g;
	static char t[DW_OI_GIORNALE_TESTO_MAX + 1];
	if (!leggi_testo(GIORNALE, t, sizeof(t)) || !dw_oi_giornale_leggi(t, strlen(t), &g) || g.a.serie != SERIE_N)
		return false;
	if (g.fase == DW_OI_PREPARATO)
		return c_e(RICHIESTA) || c_e(RICHIESTA ".tmp");
	return g.fase != DW_OI_ANNULLATO || g.causa != DW_OI_CAUSA_INTERROTTO;
}

/* Dreamware dall'apertura al menu */
static prog client(void)
{
	if (!serie_eboot(APP_D))
		return P_ASSENTE;
	programma_parte();
	bool rich = c_e(RICHIESTA) || c_e(RICHIESTA ".tmp");
	dw_oi_togli_verificato(&F, IN_CORSO);
	dw_oi_togli_verificato(&F, RIPRISTINA);
	dw_oi_togli_verificato(&F, RICHIESTA);
	dw_oi_client_avvio_in in = client_in(rich);
	dw_oi_client_avvio(&F, &C, &in, &G, &g_ce);
	tornata();
	if (g_ce.messaggio != DW_OI_M_NESSUNO)
		g_messaggio = g_ce.messaggio;
	g_finestra = g_ce.finestra;
	if (g_ce.seguito == DW_OI_CL_PASSA)
		return passa(g_ce.modo, g_ce.causa);
	for (int i = 0; i < 4 && g_ce.seguito == DW_OI_CL_DA_CHIUDERE; i++) {
		dw_oi_client_chiudi(&F, &C, &in, &G, &g_ce); /* dwo_passo_menu */
		tornata();
		if (g_ce.messaggio != DW_OI_M_NESSUNO)
			g_messaggio = g_ce.messaggio;
	}
	if (g_ce.seguito == DW_OI_CL_PROVA && g_conferma) {
		dw_oi_client_mostrato(&F, &C, &G);
		if (!dw_oi_client_conferma(&F, &C, &G))
			dw_oi_client_conferma(&F, &C, &G); /* dopo 10 s */
	}
	return P_FERMO;
}

/* dwo_installa() del client N */
static prog installa(void)
{
	programma_parte();
	dw_ota_pronto pr;
	char t[DW_OTA_PRONTO_TESTO_MAX + 1], mot[DW_OI_MOTIVO_MAX + 1];
	if (!leggi_testo(PRONTO, t, sizeof(t)) || !dw_ota_pronto_leggi(t, strlen(t), &pr))
		return P_FERMO;
	if (dw_oi_piano(&F, &C, &MAN, MAN_ID, &pr, &VER_V, &G, mot, sizeof(mot)) != DW_OI_PIANO_OK)
		return P_FERMO;
	dw_oi_rapporto r;
	if (dw_oi_prepara(&F, &C, &G, &r) != DW_OI_PREP_PRONTO)
		return P_FERMO;
	return passa(DW_OI_MODO_INSTALLA, DW_OI_CAUSA_NESSUNA);
}

static dw_oi_verificato riverifica(void)
{
	dw_oi_verificato v;
	memset(&v, 0, sizeof(v));
	uint8_t h[DW_SHA256_SIZE];
	uint64_t b;
	if (m_sha(NULL, SCARICO "/manifest.txt", &b, h) != 0 || memcmp(h, G.id, sizeof(h)) != 0 ||
	    !dw_oi_giornale_coerente(&G, &MAN, v.motivo, sizeof(v.motivo))) {
		v.stato = DW_OI_V_NO;
		v.causa = DW_OI_CAUSA_RIFIUTO;
		if (!v.motivo[0])
			snprintf(v.motivo, sizeof(v.motivo), "manifesto diverso");
	}
	return v;
}

static prog dopo(dw_oi_uscita u) /* concludi() di vita/aggiorna/installa.c */
{
	g_ult_uscita = u;
	return u == DW_OI_U_RIAVVIA || (u == DW_OI_U_RIPRISTINATO && dw_oi_riavvio_dopo_ritorno(&G)) ? P_RIAVVIA
	       : u == DW_OI_U_RIPRISTINATO || u == DW_OI_U_ANNULLATO || u == DW_OI_U_DREAMWARE ? P_RIAPRI
	                                                                                        : P_MENU;
}

/* DRMW00002; mano: l'utente ha scelto Continua (DW_OI_R_INSTALLA) o Ripristina (DW_OI_R_RIPRISTINA) nel menu */
static prog aggiornamento(dw_oi_da mano)
{
	int serie = serie_eboot(APP_A);
	if (!serie)
		return P_ASSENTE;
	if (g_agg_rotto && serie == SERIE_N)
		return P_RIAPRI; /* esce senza leggere niente */
	programma_parte();
	dw_oi_da da = DW_OI_R_NESSUNA;
	dw_oi_causa causa = DW_OI_CAUSA_MANO;
	char t[DW_OI_RICHIESTA_TESTO_MAX + 1];
	dw_oi_richiesta r;
	memset(&r, 0, sizeof(r));
	bool dwboot = c_e(RIPRISTINA), letta = leggi_testo(RICHIESTA, t, sizeof(t)) && dw_oi_richiesta_leggi(t, strlen(t), &r);
	bool tolte = dw_oi_togli_verificato(&F, RIPRISTINA) && dw_oi_togli_verificato(&F, RICHIESTA);
	F.k = 0; /* quella vera li toglie fuori dal motore: le operazioni si contano da qui, come in "elenco=1" */
	if (tolte && dwboot) {
		da = DW_OI_R_DWBOOT;
		causa = DW_OI_CAUSA_DWBOOT;
	} else if (tolte && letta) {
		da = r.modo == DW_OI_MODO_INSTALLA ? DW_OI_R_INSTALLA : r.modo == DW_OI_MODO_RIPRISTINA ? DW_OI_R_RIPRISTINA : DW_OI_R_MENU;
		causa = r.causa;
	}
	if (mano != DW_OI_R_NESSUNA) {
		da = mano;
		causa = DW_OI_CAUSA_MANO;
	}
	int gl = dw_oi_giornale_carica(&F, &C, &G);
	bool elenco = gl < 0 && dw_oi_elenco_carica(&F, &C, &G);
	dw_oi_rapporto rr;
	dw_oi_verificato v;
	bool a_mano = mano != DW_OI_R_NESSUNA;
	prog p;
	switch (dw_oi_decidi_aggiorna(gl == 1 ? &G : NULL, gl < 0, elenco, da, false)) {
	case DW_OI_G_AVANTI:
		v = riverifica();
		p = dopo(dw_oi_avanti(&F, &C, &G, &v, a_mano, &rr));
		break;
	case DW_OI_G_INDIETRO:
	case DW_OI_G_INDIETRO_ELENCO:
		p = dopo(dw_oi_indietro(&F, &C, &G, causa, a_mano, &rr));
		break;
	case DW_OI_G_SOLO_SEGNI:
		p = dopo(dw_oi_solo_segni(&F, &C, gl == 1 ? &G : NULL));
		break;
	case DW_OI_G_RIFIUTA:
		p = P_RIAPRI;
		break;
	default:
		return P_MENU;
	}
	dw_oi_togli_verificato(&F, IN_CORSO);
	return p;
}

/* Dall'accensione (o dalla riapertura di dwboot) a uno stato fermo: ritorna i passaggi automatici fatti, 99 se non si
 * ferma. *fine: dove ci si è fermati. */
static int gira(prog p, prog *fine)
{
	int passaggi = 0;
	while (passaggi < 12) {
		switch (p) {
		case P_PASSA:
			passaggi++;
			p = aggiornamento(DW_OI_R_NESSUNA);
			break;
		case P_RIAPRI:
		case P_RIAVVIA:
			g_riavvii += p == P_RIAVVIA ? 1u : 0u;
			p = client();
			break;
		default:
			*fine = p;
			return passaggi;
		}
	}
	*fine = p;
	return 99;
}

/* come gira, ma dove serve l'utente apre la bolla e sceglie Continua (poi, se non basta, Ripristina) */
static bool fino_in_fondo(prog p)
{
	for (int i = 0; i < 4; i++) {
		prog f;
		if (gira(p, &f) == 99)
			return false;
		if (f == P_FERMO && !g_finestra)
			return true;
		programma_parte();
		int gl = dw_oi_giornale_carica(&F, &C, &G);
		if (f == P_MENU && gl == 1 && !dw_oi_interrotto(&G)) {
			p = client(); /* "Apri Dreamware" */
			continue;
		}
		p = aggiornamento(i < 2 && gl == 1 ? DW_OI_R_INSTALLA : DW_OI_R_RIPRISTINA);
		if (p == P_MENU)
			p = client();
	}
	return false;
}

/* ------------------------------------------------------------ controlli sul disco */

/* app intera nella serie? (1 = sì; file giusti, nessuno in più) */
static bool intera(dw_ota_app app, int serie)
{
	int n = 0;
	char p[112];
	for (int i = 0; i < g_caso->n; i++) {
		const riga_prova *r = &g_caso->r[i];
		if (r->app != app)
			continue;
		snprintf(p, sizeof(p), "%s/%s", C.installata[app], r->nome);
		int k = nodo_cerca(p);
		if (r->tipo == NUOVO && serie == SERIE_V) {
			if (k >= 0)
				return false;
			continue;
		}
		if (k < 0 || strcmp(g_blob[D.f[k].b].d, contenuto(r, serie)) != 0)
			return false;
		n++;
	}
	if (app == DW_OTA_APP_DREAMWARE)
		n++; /* sce_sys */
	int trovati = 0;
	size_t l = strlen(C.installata[app]);
	for (int i = 0; i < D.n; i++)
		trovati += D.f[i].b >= 0 && strncmp(D.f[i].p, C.installata[app], l) == 0 && D.f[i].p[l] == '/' ? 1 : 0;
	return trovati == n;
}

static bool sotto(const char *dir)
{
	size_t l = strlen(dir);
	for (int i = 0; i < D.n; i++)
		if (strncmp(D.f[i].p, dir, l) == 0 && (D.f[i].p[l] == '/' || D.f[i].p[l] == '\0'))
			return true;
	return false;
}

/* pronto.txt, se c'è, dice la verità: ogni file cambiato è in scarico/ */
static bool pronto_vero(void)
{
	if (!c_e(PRONTO))
		return true;
	for (int i = 0; i < g_caso->n; i++) {
		const riga_prova *r = &g_caso->r[i];
		char p[112];
		if (r->tipo == UGUALE)
			continue;
		snprintf(p, sizeof(p), SCARICO "/%s/%s", dw_ota_app_nome(r->app), r->nome);
		if (!c_e(p))
			return false;
	}
	return true;
}

/* l'utente toglie l'app dalla LiveArea; con serie > 0 ne reinstalla il VPK */
static void vpk(dw_ota_app app, int serie)
{
	const char *base = C.installata[app];
	size_t l = strlen(base);
	for (int i = D.n - 1; i >= 0; i--)
		if (strncmp(D.f[i].p, base, l) == 0 && (D.f[i].p[l] == '/' || D.f[i].p[l] == '\0')) {
			nodo_togli(i);
			i = D.n; /* nodo_togli sposta l'ultimo: si riparte */
		}
	if (!serie)
		return;
	cartella(base);
	if (app == DW_OTA_APP_DREAMWARE)
		metti(APP_D "/sce_sys", "mai toccata");
	for (int i = 0; i < g_caso->n; i++) {
		const riga_prova *r = &g_caso->r[i];
		char p[112];
		if (r->app != app || (r->tipo == NUOVO && serie == SERIE_V))
			continue;
		con_cartelle(base, r->nome);
		snprintf(p, sizeof(p), "%s/%s", base, r->nome);
		metti(p, contenuto(r, serie));
	}
}

/* pronto.txt come lo riscrive un altro scaricamento dello stesso manifesto: conta solo i file che cambiano adesso,
 * anche se in scarico/ ce ne sono di più */
static void riscarica(void)
{
	dw_ota_pronto pr;
	char t[DW_OTA_PRONTO_TESTO_MAX + 1], p[112];
	memset(&pr, 0, sizeof(pr));
	memcpy(pr.manifesto, MAN_ID, sizeof(MAN_ID));
	pr.canale = DW_OTA_CANALE_PROVA;
	pr.serie = SERIE_N;
	snprintf(pr.tag, sizeof(pr.tag), "locale-5");
	for (int i = 0; i < g_caso->n; i++) {
		const riga_prova *r = &g_caso->r[i];
		const char *nuovo = contenuto(r, SERIE_N);
		snprintf(p, sizeof(p), "%s/%s", C.installata[r->app], r->nome);
		int k = nodo_cerca(p);
		if (k >= 0 && strcmp(g_blob[D.f[k].b].d, nuovo) == 0)
			continue;
		pr.file++;
		pr.byte += strlen(nuovo);
		snprintf(p, sizeof(p), SCARICO "/%s", dw_ota_app_nome(r->app));
		cartella(SCARICO);
		con_cartelle(p, r->nome);
		snprintf(p, sizeof(p), SCARICO "/%s/%s", dw_ota_app_nome(r->app), r->nome);
		metti(p, nuovo);
	}
	metti(SCARICO "/manifest.txt", "manifesto di prova della serie 5\n");
	metti(SCARICO "/manifest.sig", "firma");
	CHECK(dw_ota_pronto_testo(&pr, t, sizeof(t)) > 0);
	metti(PRONTO, t);
}

/* copie intere di precedente/ per le voci del giornale */
static bool copie_ok(const dw_oi_giornale *g)
{
	for (size_t i = 0; i < g->n_voci; i++) {
		char p[112];
		if (g->voce[i].azione != DW_OI_SOSTITUISCI)
			continue;
		snprintf(p, sizeof(p), PREC "/%s/%s", dw_ota_app_nome(g->voce[i].app), g->voce[i].nome);
		int k = nodo_cerca(p);
		if (k < 0 || memcmp(blob_sha(D.f[k].b), g->voce[i].sha_v, DW_SHA256_SIZE) != 0)
			return false;
	}
	return true;
}

/* scarico/ dopo la conferma: niente pronto.txt, niente manifesto e niente file delle app. Può restare la firma o una
 * cartella vuota, se la corrente manca proprio alla fine della pulizia: le riscrive lo scaricamento dopo. */
static bool scarico_pieno(void)
{
	for (int i = 0; i < D.n; i++)
		if (D.f[i].b >= 0 && strncmp(D.f[i].p, SCARICO "/", strlen(SCARICO) + 1) == 0 &&
		    strcmp(D.f[i].p, SCARICO "/manifest.sig") != 0)
			return true;
	return false;
}

/* Stato finale buono: 'N' = tutto com'era, '+' = tutto nuovo, 0 = rotto. */
static char finale(void)
{
	static dw_oi_giornale g;
	static char t[DW_OI_GIORNALE_TESTO_MAX + 1];
	bool ha = leggi_testo(GIORNALE, t, sizeof(t));
	if (ha && !dw_oi_giornale_leggi(t, strlen(t), &g))
		return 0;
	/* un .tmp accanto al giornale è una scrittura interrotta: innocuo, lo riscrive il prossimo salvataggio */
	if (c_e(IN_PROVA) || c_e(RICHIESTA) || c_e(IN_CORSO) || c_e(RIPRISTINA) || sotto(PREC_N) ||
	    (c_e(GIORNALE ".tmp") && !c_e(GIORNALE)))
		return 0;
	if (intera(DW_OTA_APP_DREAMWARE, SERIE_V) && intera(DW_OTA_APP_AGGIORNA, SERIE_V)) {
		if (!pronto_vero())
			return 0;
		if (!ha)
			return sotto(PREC) ? 0 : 'N';
		return g.fase == DW_OI_OK && g.a.serie == SERIE_V && copie_ok(&g) ? 'N' : 0;
	}
	if (intera(DW_OTA_APP_DREAMWARE, SERIE_N) && intera(DW_OTA_APP_AGGIORNA, SERIE_N))
		return ha && g.fase == DW_OI_OK && g.a.serie == SERIE_N && copie_ok(&g) && !scarico_pieno() ? '+' : 0;
	return 0;
}

static void stampa_disco(const char *cosa)
{
	fprintf(stderr, "  --- %s (caso %s%s)\n", cosa, g_caso->nome, g_vecchio ? ", con un giornale OK di prima" : "");
	for (int i = 0; i < D.n; i++)
		if (D.f[i].b >= 0)
			fprintf(stderr, "    %s: %.40s\n", D.f[i].p, strncmp(D.f[i].p, GIORNALE, strlen(GIORNALE)) == 0
			                                                ? strstr(g_blob[D.f[i].b].d, "fase") ? strstr(g_blob[D.f[i].b].d, "fase") : "?"
			                                                : g_blob[D.f[i].b].d);
}

/* un controllo solo per giro, con i dettagli se fallisce */
static bool controlla(char f, const char *cosa, unsigned k, unsigned k2)
{
	bool ok = (f == 'N' || f == '+') && g_riavvii <= 2;
	CHECK(ok);
	if (!ok) {
		char t[96];
		snprintf(t, sizeof(t), "%s, interrotto al cambiamento %u e poi al %u", cosa, k, k2);
		stampa_disco(t);
	}
	return ok;
}

static void violazioni(void)
{
	CHECK(g_viol_zona == 0);     /* R5 */
	CHECK(g_viol_letto == 0);    /* R6 */
	CHECK(g_viol_sopra == 0);    /* mai sopra un file che c'è */
	CHECK(g_viol_percorso == 0); /* mai una cartella che manca */
	g_viol_zona = g_viol_letto = g_viol_sopra = g_viol_percorso = 0;
}

/* ------------------------------------------------------------ il flusso intero */

static void guasti_via(void)
{
	g_taglio = g_pieno_da = g_muori_k = 0;
	g_non_letto = g_non_cancella = NULL;
	g_riavvii = 0;
}

/* Esegue fn fino in fondo (0) o fino al guasto armato in g_taglio o g_muori_k (SALTO_*), poi lo disarma. Da sola:
 * longjmp non rovina le variabili di chi chiama. */
static int protetto(void (*fn)(void))
{
	int r = setjmp(g_salto);
	if (r == 0)
		fn();
	else
		g_interruzioni++;
	g_taglio = g_muori_k = 0;
	g_zona = false;
	return r;
}

static prog g_fin;         /* dove si è fermato l'ultimo giro */
static dw_oi_da g_mano;    /* per f_agg */
static void f_installa(void) { gira(installa(), &g_fin); }
static void f_passa(void) { gira(P_PASSA, &g_fin); }
static void f_ripresa(void) { fino_in_fondo(client()); }
static void f_agg(void) { g_fin = aggiornamento(g_mano); }
static void f_agg_gira(void) { gira(aggiornamento(g_mano), &g_fin); }
static void f_scarta(void) { dw_oi_client_scarta_illeggibile(&F, &C, SERIE_V, &G); }

/* DRMW00002 aperta con questa scelta, che muore dopo la sua operazione k */
static int agg_muore(unsigned k, dw_oi_da mano)
{
	g_muori_k = k;
	g_mano = mano;
	int r = protetto(f_agg);
	g_mano = DW_OI_R_NESSUNA;
	return r;
}

/* il giornale di adesso in G, letto da un programma appena partito */
static bool fase(dw_oi_fase f)
{
	programma_parte();
	return dw_oi_giornale_carica(&F, &C, &G) == 1 && G.fase == f;
}

static void flusso(void)
{
	for (size_t i = 0; i < DW_ARRAY_LEN(CASI); i++)
		for (int vecchio = 0; vecchio < 2; vecchio++)
			for (int rip = 0; rip < 2; rip++) {
				prepara_disco(&CASI[i], vecchio);
				g_no_tra_cartelle = rip;
				prog f;
				int n = gira(installa(), &f);
				CHECK(n == 1 && f == P_FERMO && g_riavvii == 1);
				CHECK(finale() == '+' && saltata() == 0);
				if (finale() != '+')
					stampa_disco("flusso intero");
				/* ritorno indietro a mano, dopo la pulizia di scarico/ */
				f = P_MENU;
				n = gira(aggiornamento(DW_OI_R_RIPRISTINA), &f);
				CHECK(n == 0 && f == P_FERMO && g_ult_uscita == DW_OI_U_RIPRISTINATO);
				CHECK(g_riavvii == (i >= C_DUE ? 2u : 1u)); /* R11: riavvio solo se torna anche un plugin */
				if (i == 0) { /* DRMW00002 era già N+1 e resta così */
					CHECK(intera(DW_OTA_APP_DREAMWARE, SERIE_V) && intera(DW_OTA_APP_AGGIORNA, SERIE_N) && !c_e(GIORNALE) &&
					      !sotto(PREC));
				} else {
					CHECK(finale() == 'N');
				}
				CHECK(g_messaggio == DW_OI_M_TORNATO_MANO);
				CHECK(strcmp(g_ce.versione, "0.2") == 0);
				dw_ota_ricorda r;
				CHECK(ricorda(&r) && r.saltata == SERIE_N && r.saltata_mano && r.trovata == SERIE_N && strcmp(r.versione, "0.5") == 0);
			}
	violazioni();
}

/* versione.txt installato di Dreamware dichiara questo formato dei dati? */
static bool formato_installato(int formato)
{
	char t[128], riga[32];
	snprintf(riga, sizeof(riga), "\nformato_dati=%d\n", formato);
	return leggi_testo(APP_D "/versione.txt", t, sizeof(t)) && strstr(t, riga);
}

/* Il formato dei dati sale da 1 a 2 e torna a 1, a mano e da solo. Il formato più basso si rifiuta solo andando avanti */
static void formato_su_e_giu(void)
{
	char v[6];
	prog f;
	prepara_disco(&CASI[1], false);
	for (int giro = 0; giro < 2; giro++) { /* la seconda volta: tornati indietro, la stessa versione si rimette */
		CHECK(gira(installa(), &f) == 1 && f == P_FERMO && finale() == '+' && formato_installato(2));
		CHECK(fase(DW_OI_OK) && G.da.formato_dati == 1 && G.a.formato_dati == 2);
		CHECK(dw_oi_precedente(&F, &C, &G, false, v, sizeof(v)) && strcmp(v, "0.2") == 0); /* la pagina e il menu di emergenza */
		CHECK(gira(aggiornamento(DW_OI_R_RIPRISTINA), &f) == 0 && g_ult_uscita == DW_OI_U_RIPRISTINATO);
		CHECK(finale() == 'N' && formato_installato(1) && g_messaggio == DW_OI_M_TORNATO_MANO);
		riscarica();
	}
	/* da solo: mai confermata, al 3º avvio si torna */
	g_conferma = false;
	CHECK(gira(installa(), &f) == 1 && formato_installato(2) && client() == P_FERMO && formato_installato(2));
	CHECK(gira(client(), &f) == 1 && f == P_FERMO);
	CHECK(finale() == 'N' && formato_installato(1) && g_messaggio == DW_OI_M_TORNATO_GUASTO);
	g_conferma = true;
	/* da solo: DRMW00002 muore dopo il primo file, due riprese non arrivano in fondo e la terza torna indietro */
	prepara_disco(&CASI[1], false);
	CHECK(installa() == P_PASSA && agg_muore(DW_OI_K_AVANTI + 1, DW_OI_R_NESSUNA) == SALTO_CRASH);
	for (int i = 0; i < 2; i++)
		CHECK(client() == P_PASSA && g_ce.modo == DW_OI_MODO_INSTALLA && dw_oi_togli_verificato(&F, RICHIESTA));
	CHECK(gira(client(), &f) == 1 && g_ce.azione == DW_OI_A_CHIUDI && finale() == 'N' && formato_installato(1));
	/* un giornale che scende di formato non deve nascere; se ci fosse, DRMW00002 lo rifiuta prima di toccare Dreamware */
	prepara_disco(&CASI[1], false);
	CHECK(installa() == P_PASSA && fase(DW_OI_PREPARATO));
	G.da.formato_dati = 3;
	CHECK(dw_oi_giornale_salva(&F, &C, &G));
	CHECK(gira(P_PASSA, &f) == 1 && f == P_FERMO && g_ult_uscita == DW_OI_U_ANNULLATO);
	CHECK(finale() == 'N' && formato_installato(1) && g_messaggio == DW_OI_M_NON_VALIDO);
	violazioni();
}

TEST(test_oi_flusso)
{
	g_formato_n = 1;
	flusso();
	g_formato_n = 2;
	flusso();
	formato_su_e_giu();
}

/* Con "2 file" DRMW00002 è già N+1: le due app finali non hanno per forza la stessa versione. */
static char finale_caso(void)
{
	if (g_caso->r != P2)
		return finale();
	char f = finale();
	if (f)
		return f;
	/* tutto N per Dreamware */
	static dw_oi_giornale g;
	static char t[DW_OI_GIORNALE_TESTO_MAX + 1];
	if (c_e(IN_PROVA) || c_e(RICHIESTA) || sotto(PREC_N) || !pronto_vero() || !intera(DW_OTA_APP_DREAMWARE, SERIE_V) ||
	    !intera(DW_OTA_APP_AGGIORNA, SERIE_N))
		return 0;
	if (!leggi_testo(GIORNALE, t, sizeof(t)))
		return sotto(PREC) ? 0 : 'N';
	return dw_oi_giornale_leggi(t, strlen(t), &g) && g.fase == DW_OI_OK && g.a.serie == SERIE_V && copie_ok(&g) ? 'N' : 0;
}

static unsigned g_perse; /* corrente mancata fra la chiusura del giornale e ricorda.txt: un annuncio in più, previsto */

/* Dopo l'ultima interruzione: ricorda.txt dice la versione tornata indietro se e solo se è tornata indietro lei. gia e
 * oltre: saltata() e oltre_preparazione() appena mancata la corrente. */
static void controlla_saltata(char e, uint32_t gia, bool oltre, bool chiusa)
{
	CHECK(saltata() == (gia || (e == 'N' && oltre) ? (uint32_t)SERIE_N : 0u));
	g_perse += chiusa && !gia ? 1u : 0u;
}

/* Interruzione dopo ogni cambiamento del disco, poi la ripresa; con doppia, ogni seconda interruzione durante la
 * ripresa. passo_k2: 1 = tutte. */
static void taglia_tutto(const caso *cs, bool vecchio, bool ripiego, bool doppia, unsigned passo_k2)
{
	static disco prima, dopo_taglio;
	unsigned fine_n = 0, fine_piu = 0;
	prepara_disco(cs, vecchio);
	prima = D;
	int blob0 = g_n_blob;
	size_t arena0 = g_arena_n;
	for (unsigned k = 1;; k++) {
		D = prima;
		g_n_blob = blob0;
		g_arena_n = arena0;
		guasti_via();
		g_no_tra_cartelle = ripiego;
		g_mut = 0;
		g_taglio = k;
		if (protetto(f_installa) == 0) {
			CHECK(finale_caso() == '+');
			break; /* k oltre l'ultimo cambiamento: fatto tutto */
		}
		dopo_taglio = D;
		int blob1 = g_n_blob;
		size_t arena1 = g_arena_n;
		const unsigned riavvii1 = g_riavvii;
		g_mut = 0;
		const bool oltre1 = oltre_preparazione();
		CHECK(fino_in_fondo(client()));
		char e = finale_caso();
		if (!controlla(e, "una interruzione", k, 0))
			return;
		controlla_saltata(e, 0, oltre1, false);
		const bool una_n = e == 'N' && oltre1;
		fine_n += e == 'N' ? 1u : 0u;
		fine_piu += e == '+' ? 1u : 0u;
		unsigned ripresa = g_mut;
		for (unsigned k2 = 1 + (k % passo_k2); doppia && k2 <= ripresa; k2 += passo_k2) {
			D = dopo_taglio;
			g_n_blob = blob1;
			g_arena_n = arena1;
			g_riavvii = riavvii1;
			g_mut = 0;
			g_taglio = k2;
			CHECK(protetto(f_ripresa) == SALTO_CORRENTE);
			const uint32_t gia = saltata();
			const bool oltre2 = oltre_preparazione();
			const bool chiusa = una_n && !c_e(GIORNALE) && !c_e(GIORNALE ".tmp");
			CHECK(fino_in_fondo(client()));
			e = finale_caso();
			if (!controlla(e, "due interruzioni", k, k2))
				return;
			controlla_saltata(e, gia, oltre2, chiusa);
		}
	}
	CHECK(fine_n > 0 && fine_piu > 0); /* si vedono tutti e due i finali */
	guasti_via();
	violazioni();
}

TEST(test_oi_interruzioni_2)
{
	taglia_tutto(&CASI[0], false, false, true, 1);
	taglia_tutto(&CASI[0], true, false, true, 1);
	taglia_tutto(&CASI[0], true, true, true, 1);
}

TEST(test_oi_interruzioni_5)
{
	taglia_tutto(&CASI[1], false, false, true, 1);
	taglia_tutto(&CASI[1], true, false, true, 1);
	taglia_tutto(&CASI[1], false, true, true, 1);
	g_formato_n = 1; /* anche con lo stesso formato dei dati */
	taglia_tutto(&CASI[1], true, false, true, 1);
	g_formato_n = 2;
}

/* Plugin in memoria che non si fa cancellare: avanti, tutto N e riavvio; indietro, fermo finché non si riprova. Il
 * riavvio c'è anche se in quel giro il plugin era già a posto (R11), mai dopo un ANNULLATO. */
static void plugin_non_cancellato(void)
{
	static const char *const NOMI[] = {APP_D "/dwps.skprx", APP_D "/dwboot.suprx"};
	prog f = P_ASSENTE;
	for (int ci = C_DUE; ci < C_N; ci++)
		for (size_t i = 0; i < DW_ARRAY_LEN(NOMI); i++) {
			if ((ci == C_DWPS && i == 1) || (ci == C_DWBOOT && i == 0))
				continue; /* non cambia */
			prepara_disco(&CASI[ci], false);
			g_non_cancella = NOMI[i];
			CHECK(gira(installa(), &f) == 1 && f == P_FERMO && g_ult_uscita == DW_OI_U_RIPRISTINATO);
			CHECK(finale() == 'N' && g_riavvii == 1 && g_messaggio == DW_OI_M_RIMASTO);
			prepara_disco(&CASI[ci], false);
			CHECK(gira(installa(), &f) == 1 && finale() == '+');
			g_non_cancella = NOMI[i];
			CHECK(aggiornamento(DW_OI_R_RIPRISTINA) == P_MENU && g_ult_uscita == DW_OI_U_MENU_FERMO);
			CHECK(fase(DW_OI_RIPRISTINO) && G.fermo && strstr(G.motivo, strrchr(NOMI[i], '/') + 1));
			CHECK(client() == P_FERMO && g_finestra);
			g_non_cancella = NULL;
			CHECK(gira(aggiornamento(DW_OI_R_INSTALLA), &f) == 0 && finale() == 'N' && g_riavvii == 2);
		}
	/* ritorno interrotto dopo l'ultimo file: il giro che lo finisce non tocca nessun plugin, ma riavvia */
	prepara_disco(&CASI[C_DWBOOT], false);
	CHECK(gira(installa(), &f) == 1 && agg_muore(5, DW_OI_R_RIPRISTINA) == SALTO_CRASH && fase(DW_OI_RIPRISTINO));
	CHECK(strstr(g_blob[D.f[nodo_cerca(NOMI[1])].b].d, "serie 2") != NULL);
	CHECK(client() == P_PASSA && aggiornamento(DW_OI_R_NESSUNA) == P_RIAVVIA);
	/* scarico/ rovinato prima di cominciare: ANNULLATO, niente riavvio */
	prepara_disco(&CASI[C_DUE], false);
	CHECK(installa() == P_PASSA);
	metti(SCARICO "/dreamware/dwps.skprx", "altro");
	CHECK(gira(P_PASSA, &f) == 1 && g_ult_uscita == DW_OI_U_ANNULLATO && finale() == 'N' && g_riavvii == 0);
	violazioni();
}

/* Come sopra, con dwps e dwboot fra i file: insieme e da soli (la chiama test_oi_interruzioni_10). */
static void interruzioni_plugin(void)
{
	for (int ci = C_DUE; ci < C_N; ci++) {
		taglia_tutto(&CASI[ci], false, false, true, 1);
		taglia_tutto(&CASI[ci], true, true, true, 1);
	}
}

TEST(test_oi_interruzioni_10)
{
	taglia_tutto(&CASI[2], false, false, true, 1);
	taglia_tutto(&CASI[2], true, false, true, 1);
	taglia_tutto(&CASI[2], true, true, true, 1);
	plugin_non_cancellato();
	interruzioni_plugin();
}

/* Interruzioni dopo ogni cambiamento del ritorno indietro: a mano da OK, a mano da PROVA, dwboot da PROVA, a mano da OK
 * con il ripiego (copia al posto della rinomina fra cartelle). */
TEST(test_oi_interruzioni_ritorno)
{
	static disco prima, dopo_taglio;
	for (int ci = 1; ci < C_N; ci++)
		for (int modo = 0; modo < 4; modo++) {
			prepara_disco(&CASI[ci], false);
			g_no_tra_cartelle = modo == 3;
			g_conferma = modo == 0 || modo == 3;
			prog f;
			gira(installa(), &f);
			CHECK(f == P_FERMO && serie_eboot(APP_D) == SERIE_N);
			if (modo == 2)
				metti(RIPRISTINA, "dwboot\ns=10\n");
			prima = D;
			int blob0 = g_n_blob;
			size_t arena0 = g_arena_n;
			for (unsigned k = 1;; k++) {
				D = prima;
				g_n_blob = blob0;
				g_arena_n = arena0;
				g_riavvii = 1; /* quello dell'installazione */
				g_mut = 0;
				g_taglio = k;
				g_mano = modo == 2 ? DW_OI_R_NESSUNA : DW_OI_R_RIPRISTINA;
				int salto = protetto(f_agg_gira);
				g_mano = DW_OI_R_NESSUNA;
				if (salto == 0) {
					CHECK(finale() == 'N' && g_riavvii == (ci >= C_DUE ? 2u : 1u));
					CHECK(g_messaggio == (modo == 2 ? DW_OI_M_TORNATO_GUASTO : DW_OI_M_TORNATO_MANO));
					break;
				}
				dopo_taglio = D;
				const unsigned riavvii1 = g_riavvii;
				g_mut = 0;
				g_conferma = true;
				uint32_t gia = saltata();
				bool oltre = oltre_preparazione();
				CHECK(fino_in_fondo(client()));
				char e = finale();
				if (!controlla(e, "ritorno interrotto", k, 0))
					return;
				controlla_saltata(e, gia, oltre, !oltre);
				dw_ota_ricorda r;
				if (ricorda(&r)) /* la causa non si perde nelle riprese */
					CHECK(r.saltata_mano == (modo != 2));
				unsigned ripresa = g_mut;
				for (unsigned k2 = 1; k2 <= ripresa; k2++) {
					D = dopo_taglio;
					g_riavvii = riavvii1;
					g_mut = 0;
					g_taglio = k2;
					CHECK(protetto(f_ripresa) == SALTO_CORRENTE);
					gia = saltata();
					oltre = oltre_preparazione();
					CHECK(fino_in_fondo(client()));
					e = finale();
					if (!controlla(e, "ritorno interrotto due volte", k, k2))
						return;
					controlla_saltata(e, gia, oltre, !oltre);
				}
			}
			g_conferma = true;
		}
	g_no_tra_cartelle = false;
	CHECK(g_perse > 0); /* anche quel punto è stato provato */
	violazioni();
	printf("  interruzioni provate in tutto: %u\n", g_interruzioni);
}

/* Scheda piena dalla K-esima scrittura: fermo entro 3 aperture, niente passaggi senza richiesta riletta; liberato lo
 * spazio si arriva in fondo. */
TEST(test_oi_scheda_piena)
{
	static disco prima;
	for (int ci = 1; ci < 3; ci++)
		for (int vecchio = 0; vecchio < 2; vecchio++) {
			prepara_disco(&CASI[ci], vecchio);
			prima = D;
			int blob0 = g_n_blob;
			size_t arena0 = g_arena_n;
			unsigned tot = 0;
			for (unsigned k = 1; k == 1 || k <= tot + 1; k++) {
				D = prima;
				g_n_blob = blob0;
				g_arena_n = arena0;
				g_mut = g_riavvii = 0;
				g_pieno_da = k;
				prog f = P_FERMO, dove = installa();
				const bool preparata = dove == P_PASSA;
				int passaggi = gira(dove, &f);
				CHECK(passaggi <= 1);
				CHECK(f == P_FERMO || f == P_MENU);
				CHECK(serie_eboot(APP_D) != 0 && serie_eboot(APP_A) != 0);
				/* tre accensioni con la scheda ancora piena: mai un passaggio, niente cambia più */
				for (int i = 0; i < 3; i++) {
					passaggi = gira(client(), &f);
					CHECK(passaggi == 0 && (f == P_FERMO || f == P_MENU));
				}
				g_pieno_da = 0;
				CHECK(fino_in_fondo(client()));
				if (!controlla(finale(), "scheda piena", k, 0))
					return;
				if (!preparata) /* la scheda piena non dice niente della versione nuova */
					CHECK(finale() == 'N' && saltata() == 0);
				if (k == 1) { /* quanti cambiamenti in un giro buono */
					D = prima;
					g_mut = 0;
					gira(installa(), &f);
					tot = g_mut;
				}
			}
		}
	guasti_via();
	violazioni();
}

/* DRMW00002 che muore sempre dopo la sua operazione K (non manca la corrente: dwboot riapre Dreamware): al massimo 5
 * passaggi automatici dopo il primo (2 in avanti, 1 che chiede il ritorno, 2 nel ritorno), poi fermo; con una
 * DRMW00002 sana Continua arriva in fondo. */
TEST(test_oi_aggiornamento_muore)
{
	static disco prima;
	for (int ci = 0; ci < C_N; ci++) {
		prepara_disco(&CASI[ci], false);
		CHECK(installa() == P_PASSA);
		prima = D;
		unsigned peggio = 0;
		for (unsigned k = 1; k < 60; k++) {
			D = prima;
			guasti_via();
			g_mut = 0;
			unsigned aperture = 0;
			bool fermo = false, intero = false;
			prog p = P_PASSA;
			while (!fermo && aperture < 12) {
				if (p == P_PASSA) {
					aperture++;
					if (agg_muore(k, DW_OI_R_NESSUNA) == 0) {
						p = g_fin;
						intero = aperture == 1; /* non è arrivato a K */
					} else {
						p = P_RIAPRI; /* crash: dwboot riapre Dreamware */
					}
				} else if (p == P_RIAPRI || p == P_RIAVVIA) {
					p = client();
				} else {
					fermo = true;
				}
			}
			CHECK(fermo && aperture - 1 <= DW_OI_RIPRESE_AVANTI + 1 + DW_OI_RIPRESE_RIPRISTINO);
			peggio = aperture > peggio ? aperture : peggio;
			if (p == P_ASSENTE) /* senza eboot.bin: bolla */
				p = aggiornamento(DW_OI_R_INSTALLA);
			CHECK(fino_in_fondo(p == P_FERMO ? client() : p));
			if (!controlla(finale_caso(), "DRMW00002 muore", k, aperture))
				return;
			if (intero)
				break;
		}
		CHECK(peggio >= 1);
	}
	guasti_via();
	violazioni();
}

/* INSTALLA: 2 riprese in avanti, 1 all'indietro, poi fermo e finestra; RIPRISTINO: 2, poi fermo. */
TEST(test_oi_riprese_contate)
{
	prepara_disco(&CASI[2], false);
	CHECK(installa() == P_PASSA);
	/* muore appena entrata in INSTALLA; poi ogni volta legge la richiesta e muore prima di ogni operazione */
	CHECK(agg_muore(DW_OI_K_AVANTI, DW_OI_R_NESSUNA) == SALTO_CRASH && fase(DW_OI_INSTALLA));
	unsigned aperture = 1;
	static const dw_oi_modo MODO[] = {DW_OI_MODO_INSTALLA, DW_OI_MODO_INSTALLA, DW_OI_MODO_RIPRISTINA};
	for (; aperture < 10 && client() == P_PASSA; aperture++) {
		CHECK(aperture <= 3 && g_ce.modo == MODO[aperture - 1]);
		dw_oi_togli_verificato(&F, RICHIESTA);
	}
	CHECK(aperture == 4);
	CHECK(g_finestra && g_ce.azione == DW_OI_A_FERMA);
	CHECK(fase(DW_OI_INSTALLA) && G.fermo && G.riprese == 3);
	/* da qui solo la finestra, anche dopo altre accensioni */
	CHECK(client() == P_FERMO && g_finestra && g_ce.azione == DW_OI_A_FINESTRA);
	/* Continua: fermo torna a 0 e si finisce */
	prog f;
	gira(aggiornamento(DW_OI_R_INSTALLA), &f);
	CHECK(finale() == '+');
	/* RIPRISTINO interrotto (fra eboot.bin rimesso e il file dopo) */
	prepara_disco(&CASI[2], false);
	gira(installa(), &f);
	CHECK(agg_muore(5, DW_OI_R_RIPRISTINA) == SALTO_CRASH && fase(DW_OI_RIPRISTINO) && serie_eboot(APP_D) == SERIE_V);
	for (int i = 0; i < 2; i++) {
		CHECK(client() == P_PASSA && g_ce.modo == DW_OI_MODO_INSTALLA);
		dw_oi_togli_verificato(&F, RICHIESTA);
	}
	CHECK(client() == P_FERMO && g_finestra && g_ce.azione == DW_OI_A_FERMA);
	/* "Continua" segue il giornale, all'indietro; la causa resta quella di prima */
	gira(aggiornamento(DW_OI_R_INSTALLA), &f);
	CHECK(finale() == 'N' && g_messaggio == DW_OI_M_TORNATO_MANO);
	violazioni();
}

/* il giornale di adesso con un'altra causa */
static void cambia_causa(dw_oi_causa c)
{
	static char t[DW_OI_GIORNALE_TESTO_MAX + 1];
	programma_parte();
	CHECK(dw_oi_giornale_carica(&F, &C, &G) == 1);
	G.causa = c;
	CHECK(dw_oi_giornale_testo(&G, t, sizeof(t)) > 0);
	metti(GIORNALE, t);
}

/* La serie tornata indietro, causa per causa (T6 6.2), anche quando la chiusura è rimandata; la versione già nota non
 * cambia quello che c'era in ricorda.txt. */
static void tornata_per_causa(void)
{
	prog f;
	for (int c = DW_OI_CAUSA_NESSUNA + 1; c < DW_OI_CAUSE; c++) {
		dw_ota_ricorda r;
		prepara_disco(&CASI[1], false);
		gira(installa(), &f);
		CHECK(finale() == '+' && aggiornamento(DW_OI_R_RIPRISTINA) == P_RIAPRI);
		cambia_causa((dw_oi_causa)c);
		CHECK(client() == P_FERMO && g_ce.tornata == SERIE_N && finale() == 'N');
		CHECK(ricorda(&r) && r.saltata == SERIE_N && r.saltata_mano == (c == DW_OI_CAUSA_MANO));
		CHECK(client() == P_FERMO && g_ce.tornata == 0 && saltata() == SERIE_N); /* detta una volta sola */
	}
	static const dw_oi_causa ANN[] = {DW_OI_CAUSA_INTERROTTO, DW_OI_CAUSA_NON_PARTE, DW_OI_CAUSA_RIFIUTO, DW_OI_CAUSA_INCOERENTE};
	for (size_t i = 0; i < DW_ARRAY_LEN(ANN); i++) {
		prepara_disco(&CASI[1], false);
		CHECK(installa() == P_PASSA);
		metti(SCARICO "/dreamware/eboot.bin", "altro"); /* DRMW00002 annulla prima di toccare Dreamware */
		CHECK(aggiornamento(DW_OI_R_NESSUNA) == P_RIAPRI && fase(DW_OI_ANNULLATO) && G.causa == DW_OI_CAUSA_INCOERENTE);
		cambia_causa(ANN[i]);
		CHECK(client() == P_FERMO && finale() == 'N');
		CHECK(g_ce.tornata == (i == 0 ? 0u : (uint32_t)SERIE_N) && saltata() == g_ce.tornata && !g_ce.tornata_mano);
	}
	/* chiusura rimandata perché DRMW00002 è viva: la serie esce solo quando il giornale si chiude davvero */
	prepara_disco(&CASI[1], false);
	gira(installa(), &f);
	CHECK(aggiornamento(DW_OI_R_RIPRISTINA) == P_RIAPRI);
	programma_parte();
	dw_oi_client_avvio_in in = client_in(false);
	int volte = 0;
	in.aggiorna_chiusa = viva;
	in.ctx = &volte;
	dw_oi_client_avvio(&F, &C, &in, &G, &g_ce);
	tornata();
	CHECK(g_ce.seguito == DW_OI_CL_DA_CHIUDERE && g_ce.tornata == 0 && volte == 1);
	in.aggiorna_chiusa = NULL;
	dw_oi_client_chiudi(&F, &C, &in, &G, &g_ce);
	tornata();
	CHECK(g_ce.tornata == SERIE_N && g_ce.tornata_mano && finale() == 'N');
	/* VPK di un'altra serie messo a mano dopo il ritorno, prima di riaprire: il giornale si butta e decide il VPK */
	prepara_disco(&CASI[1], false);
	gira(installa(), &f);
	CHECK(aggiornamento(DW_OI_R_RIPRISTINA) == P_RIAPRI);
	g_serie_client = 9;
	CHECK(client() == P_FERMO && g_ce.azione == DW_OI_A_SCARTA && g_ce.tornata == 0 && saltata() == 0 && !c_e(GIORNALE));
	g_serie_client = 0;
	/* in ricorda.txt c'è già una versione più nuova: resta quella */
	prepara_disco(&CASI[1], false);
	gira(installa(), &f);
	dw_ota_ricorda r;
	char t[DW_OTA_RICORDA_TESTO_MAX];
	dw_ota_ricorda_iniziale(&r, DW_OTA_CANALE_PROVA);
	r.trovata = r.avvisata = 7;
	r.controllo = 1796900000;
	snprintf(r.versione, sizeof(r.versione), "0.7");
	CHECK(dw_ota_ricorda_testo(&r, t, sizeof(t)) > 0);
	metti(RICORDA, t);
	CHECK(gira(aggiornamento(DW_OI_R_RIPRISTINA), &f) == 0 && finale() == 'N' && ricorda(&r));
	CHECK(r.saltata == SERIE_N && r.trovata == 7 && strcmp(r.versione, "0.7") == 0 && r.controllo == 1796900000);
}

/* Preparazione che non riesce nel client: "interrotto", mai la serie tornata indietro, e il pacchetto resta pronto solo se
 * scarico/ è ancora intera. */
static void preparazione_non_riuscita(void)
{
	for (int modo = 0; modo < 3; modo++) {
		dw_ota_pronto pr;
		dw_oi_rapporto rr;
		char t[DW_OTA_PRONTO_TESTO_MAX + 1], mot[DW_OI_MOTIVO_MAX + 1];
		prepara_disco(&CASI[modo == 2 ? 1 : 2], false);
		programma_parte();
		CHECK(leggi_testo(PRONTO, t, sizeof(t)) && dw_ota_pronto_leggi(t, strlen(t), &pr));
		CHECK(dw_oi_piano(&F, &C, &MAN, MAN_ID, &pr, &VER_V, &G, mot, sizeof(mot)) == DW_OI_PIANO_OK);
		if (modo == 0)
			metti(SCARICO "/aggiorna/eboot.bin", "rovinato dopo il piano");
		else /* la scheda rifiuta dopo il primo file, o subito */
			g_non_cancella = modo == 1 ? APP_A "/eboot.bin" : APP_A;
		dw_oi_prepara_esito e = dw_oi_prepara(&F, &C, &G, &rr);
		CHECK(e == DW_OI_PREP_ANNULLATO || e == DW_OI_PREP_DA_CHIUDERE);
		CHECK(G.fase == DW_OI_ANNULLATO && G.causa == DW_OI_CAUSA_INTERROTTO && rr.motivo[0]);
		g_non_cancella = NULL;
		g_messaggio = DW_OI_M_NESSUNO;
		CHECK(client() == P_FERMO && saltata() == 0);
		CHECK(g_messaggio == (e == DW_OI_PREP_ANNULLATO ? DW_OI_M_NESSUNO : DW_OI_M_INTERROTTO));
		CHECK(finale() == 'N'); /* pronto.txt, se c'è, dice la verità */
		CHECK(c_e(PRONTO) == (modo == 2));
		if (modo == 2)
			CHECK(installa() == P_PASSA); /* e si riprova senza scaricare */
	}
}

/* La DRMW00002 N+1 esce senza leggere la richiesta: ANNULLATO (non_parte) e DRMW00002 N rimessa. */
TEST(test_oi_non_parte)
{
	tornata_per_causa();
	preparazione_non_riuscita();
	for (int vecchio = 0; vecchio < 2; vecchio++) {
		prepara_disco(&CASI[1], vecchio);
		g_agg_rotto = true;
		g_messaggio = DW_OI_M_NESSUNO;
		prog f;
		CHECK(gira(installa(), &f) == 1 && f == P_FERMO);
		CHECK(finale() == 'N');
		CHECK(g_messaggio == DW_OI_M_NON_RIUSCITO && strcmp(g_ce.versione, "0.2") == 0);
		CHECK(!c_e(PRONTO) && c_e(SCARICO "/dreamware/eboot.bin")); /* scarico/ non è più completo */
		g_agg_rotto = false;
	}
	/* preparazione interrotta: INTERROTTO */
	prepara_disco(&CASI[1], false);
	CHECK(installa() == P_PASSA);
	dw_oi_togli_verificato(&F, RICHIESTA);
	g_messaggio = DW_OI_M_NESSUNO;
	CHECK(client() == P_FERMO && g_messaggio == DW_OI_M_INTERROTTO && finale() == 'N');
	violazioni();
}

/* VPK di un'altra serie installato a mano in qualunque punto: giornale scartato, metà aggiorna intera. */
TEST(test_oi_scarto)
{
	static disco prima;
	prepara_disco(&CASI[2], false);
	prima = D;
	int blob0 = g_n_blob;
	size_t arena0 = g_arena_n;
	for (unsigned k = 1;; k++) {
		D = prima;
		g_n_blob = blob0;
		g_arena_n = arena0;
		g_mut = 0;
		g_taglio = k;
		int salto = protetto(f_installa);
		bool giornale = c_e(GIORNALE) || c_e(GIORNALE ".tmp");
		/* VPK della serie 9 di Dreamware: i file dell'elenco riscritti */
		for (int i = 0; i < CASI[2].n; i++) {
			const riga_prova *r = &CASI[2].r[i];
			char p[112], t[64];
			if (r->app != DW_OTA_APP_DREAMWARE)
				continue;
			con_cartelle(APP_D, r->nome);
			snprintf(p, sizeof(p), APP_D "/%s", r->nome);
			snprintf(t, sizeof(t), "VPK %s serie 9", r->nome);
			metti(p, t);
		}
		CHECK(client() == P_FERMO);
		if (giornale)
			CHECK(g_ce.azione == DW_OI_A_SCARTA || g_ce.azione == DW_OI_A_PULISCI);
		bool ok = !c_e(GIORNALE) && !c_e(GIORNALE ".tmp") && !c_e(IN_PROVA) && !sotto(PREC) && !sotto(PREC_N) &&
		          (intera(DW_OTA_APP_AGGIORNA, SERIE_V) || intera(DW_OTA_APP_AGGIORNA, SERIE_N)) &&
		          serie_eboot(APP_D) == 9;
		CHECK(ok);
		if (!ok) {
			stampa_disco("scarto");
			return;
		}
		if (salto == 0)
			break;
	}
	violazioni();
}

/* Giornale illeggibile con l'elenco buono: il client non tocca niente, si può solo tornare indietro. */
TEST(test_oi_giornale_illeggibile)
{
	static disco prima;
	prepara_disco(&CASI[2], false);
	CHECK(installa() == P_PASSA);
	prima = D;
	unsigned provati = 0;
	for (unsigned k = 1;; k++) {
		D = prima;
		g_mut = g_riavvii = 0;
		g_taglio = k;
		prog f = P_FERMO;
		int salto = protetto(f_passa);
		programma_parte();
		dw_oi_togli_verificato(&F, RICHIESTA);
		dw_oi_togli_verificato(&F, IN_CORSO);
		if (!c_e(GIORNALE) && !c_e(GIORNALE ".tmp"))
			continue;
		if (!c_e(GIORNALE))
			nodo_togli(nodo_cerca(GIORNALE ".tmp"));
		metti(GIORNALE, "formato=2\nfase=INSTALLA\n");
		provati++;
		disco fermo = D;
		if (serie_eboot(APP_D)) {
			CHECK(client() == P_FERMO && g_ce.azione == DW_OI_A_ILLEGGIBILE && g_finestra);
			bool uguale = fermo.n == D.n;
			CHECK(uguale); /* niente cancellato */
		}
		/* in avanti mai */
		CHECK(aggiornamento(DW_OI_R_INSTALLA) == P_RIAPRI || !serie_eboot(APP_D));
		/* ritorno indietro con l'elenco, chiesto a mano o da dwboot */
		if (k % 2)
			metti(RIPRISTINA, "dwboot\ns=1\n");
		gira(aggiornamento(k % 2 ? DW_OI_R_NESSUNA : DW_OI_R_RIPRISTINA), &f);
		if (!controlla(finale() == 'N' ? 'N' : 0, "giornale illeggibile", k, 0))
			return;
		if (salto == 0)
			break;
	}
	CHECK(provati > 20);
	/* senza elenco: solo i segni */
	prepara_disco(&CASI[1], false);
	metti(GIORNALE, "niente");
	metti(IN_PROVA, "serie=5\n");
	CHECK(client() == P_FERMO && g_ce.azione == DW_OI_A_ILLEGGIBILE && !g_finestra && c_e(IN_PROVA));
	metti(RIPRISTINA, "dwboot\n");
	CHECK(aggiornamento(DW_OI_R_NESSUNA) == P_RIAPRI && !c_e(IN_PROVA) && c_e(GIORNALE));

	/* senza elenco buono l'uscita è una scelta dell'utente: giornale ed elenco di una versione successiva, poi i VPK di
	 * tutte e due le app di adesso */
	static char lungo[DW_OI_GIORNALE_TESTO_MAX + 2];
	memset(lungo, 'x', sizeof(lungo) - 1);
	for (int i = 0; i < 7; i++) {
		prepara_disco(&CASI[1], true);
		metti(GIORNALE, i == 1 ? lungo : "formato=2\nfase=OK\nfine=1\n");
		metti(PREC "/elenco.txt", "formato=2\nfase=PREPARATO\nfine=1\n");
		metti(IN_PROVA, "serie=5\n");
		uint32_t serie = SERIE_V;
		if (i == 1) /* elenco perso del tutto */
			nodo_togli(nodo_cerca(PREC "/elenco.txt"));
		else if (i == 2) /* le due app non sono della stessa versione: forse è a metà */
			vpk(DW_OTA_APP_AGGIORNA, SERIE_N);
		else if (i == 3) /* errori di lettura veri: niente azioni (R6) */
			g_non_letto = "giornale.txt";
		else if (i == 4)
			g_non_letto = "elenco.txt";
		else if (i == 5)
			g_non_letto = "DRMW00002/versione.txt";
		else if (i == 6) /* l'eboot.bin che gira è di un'altra serie di versione.txt */
			g_serie_client = (int)(serie = SERIE_N);
		const bool si = i < 2;
		unsigned mut = g_mut;
		CHECK(client() == P_FERMO && g_ce.azione == DW_OI_A_ILLEGGIBILE && !g_finestra && g_ce.scartabile == si);
		CHECK(g_ce.messaggio == DW_OI_M_NESSUNO && g_mut == mut); /* da solo non tocca niente */
		CHECK(dw_oi_client_scarta_illeggibile(&F, &C, serie, &G) == si);
		if (si) {
			CHECK(!c_e(GIORNALE) && !sotto(PREC) && !c_e(IN_PROVA) && !c_e(PRONTO) && !sotto(SCARICO));
			CHECK(intera(DW_OTA_APP_DREAMWARE, SERIE_V) && intera(DW_OTA_APP_AGGIORNA, SERIE_V));
			prog f;
			riscarica();
			CHECK(gira(installa(), &f) == 1 && finale() == '+');
		} else {
			CHECK(g_mut == mut && c_e(GIORNALE) && c_e(IN_PROVA));
		}
		g_non_letto = NULL;
		g_serie_client = 0;
	}
	/* con l'elenco buono resta la finestra di sempre (si può tornare indietro) */
	prepara_disco(&CASI[1], true);
	metti(GIORNALE, "formato=2\nfase=OK\nfine=1\n");
	CHECK(client() == P_FERMO && g_finestra && !g_ce.scartabile);
	CHECK(!dw_oi_client_scarta_illeggibile(&F, &C, SERIE_V, &G) && c_e(GIORNALE));
	/* interrotto mentre toglie: il giornale è l'ultimo, la domanda torna */
	static disco intero;
	prepara_disco(&CASI[1], true);
	metti(GIORNALE, "rovinato");
	metti(PREC "/elenco.txt", "rovinato");
	intero = D;
	for (unsigned k = 1;; k++) {
		D = intero;
		g_mut = 0;
		g_taglio = k;
		programma_parte();
		if (protetto(f_scarta) == 0)
			break;
		CHECK(client() == P_FERMO && g_ce.scartabile && !g_finestra);
		programma_parte();
		CHECK(dw_oi_client_scarta_illeggibile(&F, &C, SERIE_V, &G) && !c_e(GIORNALE));
		CHECK(intera(DW_OTA_APP_DREAMWARE, SERIE_V) && intera(DW_OTA_APP_AGGIORNA, SERIE_V));
	}
	violazioni();
}

/* Copie rovinate con file già toccati. */
TEST(test_oi_copia_rovinata)
{
	/* la copia di un file non ancora toccato: si torna indietro (RIPRISTINO, causa controllo) */
	prepara_disco(&CASI[2], false);
	CHECK(installa() == P_PASSA);
	CHECK(agg_muore(7, DW_OI_R_NESSUNA) == SALTO_CRASH && fase(DW_OI_INSTALLA));
	metti(PREC "/dreamware/eboot.bin", "rovinata");
	prog f;
	g_messaggio = DW_OI_M_NESSUNO;
	gira(client(), &f);
	CHECK(f == P_FERMO && finale() == 'N' && g_messaggio == DW_OI_M_RIMASTO);

	/* la copia di un file già sostituito: avanti finito ma senza ritorno. In PROVA non ci si va: fermo e menu */
	prepara_disco(&CASI[2], false);
	CHECK(installa() == P_PASSA);
	CHECK(agg_muore(10, DW_OI_R_NESSUNA) == SALTO_CRASH);
	CHECK(c_e(PREC "/dreamware/fonts/A.ttf"));
	metti(PREC "/dreamware/fonts/A.ttf", "rovinata");
	gira(client(), &f);
	CHECK(f == P_MENU && g_ult_uscita == DW_OI_U_MENU_NESSUNA && !c_e(IN_PROVA));
	CHECK(fase(DW_OI_INSTALLA) && G.fermo && G.motivo[0]);
	CHECK(intera(DW_OTA_APP_DREAMWARE, SERIE_N) && intera(DW_OTA_APP_AGGIORNA, SERIE_N));
	/* le due app sono intere e nuove e indietro non si può: all'apertura seguente il giornale non serve più */
	CHECK(client() == P_FERMO && !g_finestra && g_ce.azione == DW_OI_A_SCARTA && !c_e(GIORNALE));
	CHECK(intera(DW_OTA_APP_DREAMWARE, SERIE_N) && intera(DW_OTA_APP_AGGIORNA, SERIE_N));

	/* errore di lettura: niente tocchi, si riapre Dreamware (R6) */
	prepara_disco(&CASI[2], false);
	CHECK(installa() == P_PASSA);
	disco prima = D;
	g_non_letto = "DRMW00001/eboot.bin";
	CHECK(aggiornamento(DW_OI_R_NESSUNA) == P_RIAPRI && g_ult_uscita == DW_OI_U_DREAMWARE);
	CHECK(fase(DW_OI_PREPARATO) && !c_e(IN_PROVA));
	CHECK(D.n == prima.n - 2); /* solo richiesta e segno tolti */
	g_non_letto = NULL;

	/* scarico/ rovinato dopo PREPARATO: ANNULLATO, niente toccato */
	prepara_disco(&CASI[2], false);
	CHECK(installa() == P_PASSA);
	metti(SCARICO "/dreamware/eboot.bin", "altro");
	g_messaggio = DW_OI_M_NESSUNO;
	CHECK(gira(P_PASSA, &f) == 1 && f == P_FERMO && finale() == 'N' && g_messaggio == DW_OI_M_NON_RIUSCITO);
	/* manifesto cambiato: rifiutato */
	prepara_disco(&CASI[2], false);
	CHECK(installa() == P_PASSA);
	metti(SCARICO "/manifest.txt", "altro");
	CHECK(gira(P_PASSA, &f) == 1 && f == P_FERMO && finale() == 'N' && g_messaggio == DW_OI_M_NON_VALIDO);
	CHECK(!c_e(PRONTO));
	violazioni();
}

/* Metà aggiorna che non si può rimettere: 2 tentativi, poi fermo e "reinstalla"; un VPK a mano chiude tutto. */
TEST(test_oi_tentativi_agg)
{
	prepara_disco(&CASI[1], false);
	prog f;
	gira(installa(), &f);
	CHECK(finale() == '+');
	CHECK(aggiornamento(DW_OI_R_RIPRISTINA) == P_RIAPRI); /* Dreamware tornato N */
	/* a metà: versione.txt già rimesso, la copia di eboot.bin persa */
	nodo_togli(nodo_cerca(PREC "/aggiorna/eboot.bin"));
	metti(APP_A "/versione.txt", contenuto(&P5[4], SERIE_V));
	g_messaggio = DW_OI_M_NESSUNO;
	CHECK(client() == P_FERMO);
	CHECK(g_messaggio == DW_OI_M_REINSTALLA);
	CHECK(fase(DW_OI_RIPRISTINATO) && G.fermo && G.tentativi_agg == 2);
	unsigned mut = g_mut;
	CHECK(client() == P_FERMO && g_messaggio == DW_OI_M_REINSTALLA && g_mut == mut); /* niente più tocchi */
	disco fermo = D;
	/* reinstallata la N: tutto si chiude da solo */
	vpk(DW_OTA_APP_AGGIORNA, SERIE_V);
	CHECK(client() == P_FERMO && finale() == 'N' && g_messaggio == DW_OI_M_TORNATO_MANO);
	/* reinstallata l'ultima uscita (N+1), quella che l'utente trova: si chiude lo stesso, e si può riscaricare */
	D = fermo;
	vpk(DW_OTA_APP_AGGIORNA, SERIE_N);
	CHECK(client() == P_FERMO && g_messaggio == DW_OI_M_TORNATO_MANO && !c_e(GIORNALE) && !sotto(PREC) && !c_e(PRONTO));
	CHECK(intera(DW_OTA_APP_DREAMWARE, SERIE_V) && intera(DW_OTA_APP_AGGIORNA, SERIE_N));
	riscarica();
	CHECK(gira(installa(), &f) == 1 && f == P_FERMO && finale() == '+');

	/* app tolta dalla LiveArea prima del ritorno, copie buone: i due tentativi non riescono; poi il VPK della N+1 */
	prepara_disco(&CASI[1], false);
	gira(installa(), &f);
	CHECK(aggiornamento(DW_OI_R_RIPRISTINA) == P_RIAPRI);
	vpk(DW_OTA_APP_AGGIORNA, 0);
	CHECK(client() == P_FERMO && g_messaggio == DW_OI_M_REINSTALLA && fase(DW_OI_RIPRISTINATO) && G.fermo);
	g_viol_percorso = 0; /* la cartella dell'app non c'è: le rinomine rifiutate sono volute */
	CHECK(client() == P_FERMO && g_messaggio == DW_OI_M_REINSTALLA && c_e(GIORNALE));
	vpk(DW_OTA_APP_AGGIORNA, SERIE_N);
	CHECK(client() == P_FERMO && g_messaggio == DW_OI_M_TORNATO_MANO && !c_e(GIORNALE));

	/* la N+1 che non parte e la copia persa: resta la N+1 e il messaggio chiede ancora di reinstallarla, ma il
	 * giornale si chiude (un aggiornamento seguente la può riparare) */
	prepara_disco(&CASI[1], false);
	CHECK(installa() == P_PASSA);
	nodo_togli(nodo_cerca(PREC "/aggiorna/eboot.bin"));
	CHECK(client() == P_FERMO && g_messaggio == DW_OI_M_REINSTALLA && fase(DW_OI_ANNULLATO) && G.fermo);
	CHECK(G.causa == DW_OI_CAUSA_NON_PARTE);
	g_messaggio = DW_OI_M_NESSUNO;
	CHECK(client() == P_FERMO && g_messaggio == DW_OI_M_REINSTALLA && !c_e(GIORNALE) && !c_e(PRONTO));
	CHECK(intera(DW_OTA_APP_DREAMWARE, SERIE_V) && intera(DW_OTA_APP_AGGIORNA, SERIE_N));
	violazioni();
}

/* DRMW00002 reinstallata dal VPK della N+1 fra lo scaricamento e l'installazione: i suoi file sono ancora in scarico/
 * ma non c'è niente da cambiare. pronto.txt può contarli (di prima) o no (riscritto da un altro scaricamento, che i
 * file in più non li toglie). */
TEST(test_oi_gia_installato)
{
	for (int ci = 1; ci < 3; ci++)
		for (int giro = 0; giro < 2; giro++) {
			prepara_disco(&CASI[ci], false);
			vpk(DW_OTA_APP_AGGIORNA, SERIE_N);
			if (giro)
				riscarica();
			CHECK(c_e(SCARICO "/aggiorna/eboot.bin"));
			prog f = P_ASSENTE;
			CHECK(gira(installa(), &f) == 1 && f == P_FERMO);
			CHECK(finale() == '+');
			/* e si torna indietro: DRMW00002 era già N+1 e resta così */
			CHECK(gira(aggiornamento(DW_OI_R_RIPRISTINA), &f) == 0 && g_messaggio == DW_OI_M_TORNATO_MANO);
			CHECK(intera(DW_OTA_APP_DREAMWARE, SERIE_V) && intera(DW_OTA_APP_AGGIORNA, SERIE_N) && !c_e(GIORNALE));
		}
	violazioni();
}

/* DRMW00002 già N+1 (giornale senza voci "aggiorna") e installazione fermata prima del primo file, poi "Apri
 * Dreamware": i file sono ancora tutti N, ma non li ha rimessi nessuno. Deve restare la finestra, non lo scarto muto. */
TEST(test_oi_fermo_prima_del_primo_file)
{
	for (size_t ci = 0; ci < DW_ARRAY_LEN(CASI); ci++) {
		prepara_disco(&CASI[ci], false);
		vpk(DW_OTA_APP_AGGIORNA, SERIE_N);
		CHECK(installa() == P_PASSA);
		CHECK(agg_muore(DW_OI_K_AVANTI, DW_OI_R_NESSUNA) == SALTO_CRASH && fase(DW_OI_INSTALLA));
		bool senza_aggiorna = true;
		for (size_t i = 0; i < G.n_voci; i++)
			senza_aggiorna &= G.voce[i].app != DW_OTA_APP_AGGIORNA;
		CHECK(senza_aggiorna && dw_oi_ferma(&F, &C, &G) && G.fermo);
		dw_oi_togli_verificato(&F, RICHIESTA);
		CHECK(client() == P_FERMO && g_finestra && fase(DW_OI_INSTALLA));
		/* Continua arriva in fondo */
		prog f = P_ASSENTE;
		gira(aggiornamento(DW_OI_R_INSTALLA), &f);
		CHECK(finale() == '+');
		/* fermata dopo il primo file, poi il VPK di N rimesso a mano: qui il giornale non serve più e si scarta */
		prepara_disco(&CASI[ci], false);
		vpk(DW_OTA_APP_AGGIORNA, SERIE_N);
		CHECK(installa() == P_PASSA);
		CHECK(agg_muore(DW_OI_K_AVANTI + 2, DW_OI_R_NESSUNA) == SALTO_CRASH && fase(DW_OI_INSTALLA));
		CHECK(dw_oi_ferma(&F, &C, &G) && G.fermo);
		dw_oi_togli_verificato(&F, RICHIESTA);
		vpk(DW_OTA_APP_DREAMWARE, SERIE_V);
		CHECK(client() == P_FERMO && !g_finestra && !c_e(GIORNALE) && intera(DW_OTA_APP_DREAMWARE, SERIE_V));
	}
	violazioni();
}

/* File estranei (un computer collegato via USB ne lascia anche solo guardando) nelle cartelle delle copie: non si
 * tolgono, ma non devono fermare gli aggiornamenti né togliere il ritorno indietro. */
TEST(test_oi_file_estranei)
{
	static const char *const DOVE[] = {PREC, PREC "/dreamware", PREC "/dreamware/licenses", PREC_N, PREC_N "/dreamware",
	                                   SCARICO, SCARICO "/dreamware"};
	for (int rip = 0; rip < 2; rip++)
		for (size_t i = 0; i < DW_ARRAY_LEN(DOVE); i++) {
			char p[112];
			prog f = P_ASSENTE;
			prepara_disco(&CASI[2], true);
			g_no_tra_cartelle = rip;
			if (strncmp(DOVE[i], PREC_N, strlen(PREC_N)) == 0)
				cartella(PREC_N);
			cartella(DOVE[i]);
			snprintf(p, sizeof(p), "%s/" ESTRANEO, DOVE[i]);
			metti(p, "di un altro computer");
			CHECK(gira(installa(), &f) == 1 && f == P_FERMO);
			static dw_oi_giornale g;
			static char t[DW_OI_GIORNALE_TESTO_MAX + 1];
			bool ok = leggi_testo(GIORNALE, t, sizeof(t)) && dw_oi_giornale_leggi(t, strlen(t), &g) && g.fase == DW_OI_OK &&
			          g.a.serie == SERIE_N && copie_ok(&g) && intera(DW_OTA_APP_DREAMWARE, SERIE_N) &&
			          intera(DW_OTA_APP_AGGIORNA, SERIE_N);
			CHECK(ok);
			if (!ok) {
				stampa_disco(p);
				break;
			}
			/* e il ritorno indietro funziona, con l'estraneo ancora lì */
			CHECK(gira(aggiornamento(DW_OI_R_RIPRISTINA), &f) == 0 && f == P_FERMO && c_e(p));
			CHECK(intera(DW_OTA_APP_DREAMWARE, SERIE_V) && intera(DW_OTA_APP_AGGIORNA, SERIE_V) && !c_e(GIORNALE));
			CHECK(client() == P_FERMO && !g_finestra);
		}
	/* un file che serve e che la scheda non cancella invece ferma tutto, senza rinomine sopra e senza toccare le app */
	static const char *const SERVE[] = {PREC "/dreamware/eboot.bin", PREC_N "/dreamware/eboot.bin"};
	for (size_t i = 0; i < DW_ARRAY_LEN(SERVE); i++) {
		prepara_disco(&CASI[2], true);
		if (i == 1) {
			cartella(PREC_N);
			cartella(PREC_N "/dreamware");
			metti(SERVE[i], "resto di prima");
		}
		g_non_tolto = SERVE[i];
		CHECK(installa() == P_FERMO);
		CHECK(intera(DW_OTA_APP_DREAMWARE, SERIE_V) && intera(DW_OTA_APP_AGGIORNA, SERIE_V));
		CHECK(c_e(GIORNALE) == (i == 1)); /* in precedente.nuova/ non si arriva a togliere la versione di prima */
		g_non_tolto = NULL;
		prog f = P_ASSENTE;
		CHECK(client() == P_FERMO && gira(installa(), &f) == 1 && finale() == '+');
	}
	violazioni();
}

TEST(test_oi_app_viva)
{
	prepara_disco(&CASI[1], false);
	CHECK(installa() == P_PASSA);
	programma_parte();
	dw_oi_client_avvio_in in = client_in(false);
	int volte = 0;
	in.aggiorna_chiusa = viva;
	in.ctx = &volte;
	dw_oi_client_esito e;
	dw_oi_client_avvio(&F, &C, &in, &G, &e);
	CHECK(e.seguito == DW_OI_CL_DA_CHIUDERE && volte == 1 && G.fase == DW_OI_ANNULLATO && G.tentativi_agg == 0);
	CHECK(e.messaggio == DW_OI_M_NESSUNO);
	in.aggiorna_chiusa = NULL;
	dw_oi_client_chiudi(&F, &C, &in, &G, &e);
	CHECK(e.seguito == DW_OI_CL_NIENTE && e.messaggio == DW_OI_M_INTERROTTO && strcmp(e.versione, "0.2") == 0);
	dw_oi_togli_verificato(&F, RICHIESTA);
	dw_oi_togli_verificato(&F, IN_CORSO);
	CHECK(finale() == 'N');
	/* L tenuto: niente di niente */
	prepara_disco(&CASI[1], false);
	CHECK(installa() == P_PASSA);
	programma_parte();
	in = client_in(false);
	in.l = true;
	unsigned mut = g_mut;
	dw_oi_client_avvio(&F, &C, &in, &G, &e);
	CHECK(e.azione == DW_OI_A_NIENTE && g_mut == mut && !e.finestra);
}

/* D4: 3º avvio senza conferma né partita, ritorno indietro; una partita o un'uscita pulita azzerano. */
TEST(test_oi_prova_avvii)
{
	prepara_disco(&CASI[1], false);
	g_conferma = false;
	prog f;
	CHECK(gira(installa(), &f) == 1 && g_ce.seguito == DW_OI_CL_PROVA && G.avvii == 1);
	CHECK(client() == P_FERMO && G.avvii == 2);
	const dw_oi_conti zero = {0, 0, false};
	CHECK(dw_oi_client_conti(&F, &C, &G, &zero) && G.avvii == 0);
	unsigned mut = g_mut;
	CHECK(dw_oi_client_conti(&F, &C, &G, &zero) && g_mut == mut); /* niente da cambiare: niente scrittura */
	CHECK(client() == P_FERMO && G.avvii == 1 && client() == P_FERMO && G.avvii == 2);
	CHECK(dw_oi_client_mostrato(&F, &C, &G) && G.mostrato && G.avvii == 2);
	g_messaggio = DW_OI_M_NESSUNO;
	CHECK(gira(client(), &f) == 1 && f == P_FERMO);
	CHECK(finale() == 'N' && g_messaggio == DW_OI_M_TORNATO_GUASTO);
	/* 3º avvio con la scheda piena: niente passaggio, ma la versione funziona e si può confermare in questa sessione */
	prepara_disco(&CASI[1], false);
	CHECK(gira(installa(), &f) == 1 && client() == P_FERMO && G.avvii == 2);
	g_pieno_da = g_mut + 1;
	CHECK(client() == P_FERMO && g_ce.piena && g_ce.seguito == DW_OI_CL_PROVA && G.avvii == 2 && G.riprese == 0);
	g_pieno_da = 0;
	CHECK(fase(DW_OI_PROVA) && G.avvii == 2 && G.riprese == 0 && c_e(IN_PROVA));
	CHECK(dw_oi_client_conferma(&F, &C, &G));
	CHECK(client() == P_FERMO && finale() == '+');
	/* conferma interrotta fra "via in_prova" e "OK": all'avvio dopo è confermata */
	prepara_disco(&CASI[1], false);
	gira(installa(), &f);
	CHECK(fase(DW_OI_PROVA));
	CHECK(dw_oi_togli_verificato(&F, IN_PROVA));
	CHECK(client() == P_FERMO && g_ce.azione == DW_OI_A_CONFERMA && finale() == '+');
	/* OK con il segno rimasto: solo via il segno */
	metti(IN_PROVA, "x");
	CHECK(client() == P_FERMO && g_ce.azione == DW_OI_A_TOGLI_IN_PROVA && finale() == '+');
	/* 3º avvio senza conferma ma con una copia rovinata: il ritorno è impossibile e l'utente lo legge nel menu di
	 * emergenza. Riaperto Dreamware la versione si tiene (indietro non si può), ma il client lo dice */
	prepara_disco(&CASI[1], false);
	CHECK(gira(installa(), &f) == 1 && client() == P_FERMO && G.avvii == 2);
	metti(PREC "/dreamware/eboot.bin", "rovinata");
	CHECK(gira(client(), &f) == 1 && f == P_MENU && g_ult_uscita == DW_OI_U_MENU_NESSUNA && !c_e(IN_PROVA));
	CHECK(fase(DW_OI_PROVA) && G.fermo && strstr(G.motivo, "eboot.bin"));
	g_messaggio = DW_OI_M_NESSUNO;
	CHECK(client() == P_FERMO && g_ce.azione == DW_OI_A_CONFERMA && !g_finestra);
	CHECK(g_messaggio != DW_OI_M_NESSUNO);
	CHECK(fase(DW_OI_OK) && !G.fermo && dw_oi_scarico_libero(&G, false) && !scarico_pieno());
	g_messaggio = DW_OI_M_NESSUNO;
	CHECK(client() == P_FERMO && g_messaggio == DW_OI_M_NESSUNO); /* detto una volta sola */
	g_conferma = true;
	violazioni();
}

/* dw_oi_passi dice le stesse operazioni che il motore fa davvero, con gli stessi numeri. */
typedef struct {
	op_vista v[200];
	unsigned n;
} passi_visti;
static void passo_visto(void *ctx, const dw_oi_op *op)
{
	passi_visti *p = (passi_visti *)ctx;
	op_vista *o = &p->v[p->n++];
	memset(o, 0, sizeof(*o));
	o->tipo = op->tipo;
	o->zona = op->zona_critica;
	o->k = op->k;
	snprintf(o->da, sizeof(o->da), "%s", op->da);
	snprintf(o->a, sizeof(o->a), "%s", op->a ? op->a : "");
}

/* I numeri K con tutti e due i plugin (piano_tappa5.md, 5.1): quelli delle prove S2 e S3 sulla PSVITA. */
static void passi_plugin(void)
{
	static const char *const K_AVANTI[] = {"versione.in_prova", "giornale.txt", "dwps.skprx", "dwps.skprx",
	                                       "eboot.bin", "eboot.bin", "dwboot.suprx", "dwboot.suprx",
	                                       "versione.txt", "versione.txt", "giornale.txt"};
	static const char *const K_INDIETRO[] = {"giornale.txt", "versione.txt", "versione.txt", "dwboot.suprx",
	                                         "dwboot.suprx", "eboot.bin", "eboot.bin", "dwps.skprx",
	                                         "dwps.skprx", "versione.in_prova", "giornale.txt"};
	prepara_disco(&CASI[C_DUE], false);
	g_conferma = false;
	CHECK(installa() == P_PASSA);
	for (int giro = 0; giro < 2; giro++) {
		const char *const *k = giro ? K_INDIETRO : K_AVANTI;
		g_n_op = 0;
		CHECK(aggiornamento(giro ? DW_OI_R_RIPRISTINA : DW_OI_R_NESSUNA) == P_RIAVVIA);
		unsigned da = 0;
		for (unsigned i = 0; i < g_n_op; i++)
			da = g_op[i].k == 1 ? i : da; /* prima c'è richiesta.txt, tolta fuori dal conto */
		CHECK(g_n_op >= da + DW_ARRAY_LEN(K_AVANTI));
		for (unsigned i = 0; i < DW_ARRAY_LEN(K_AVANTI); i++) {
			CHECK(g_op[da + i].k == i + 1);
			CHECK_STR(strrchr(g_op[da + i].da, '/') + 1, k[i]);
		}
	}
	g_conferma = true;
	/* eboot.bin prima di dwboot: con la corrente mancata fra i due la ripresa la sorveglia ancora quello vecchio */
	prepara_disco(&CASI[C_DUE], false);
	CHECK(installa() == P_PASSA && agg_muore(6, DW_OI_R_NESSUNA) == SALTO_CRASH);
	CHECK(serie_eboot(APP_D) == SERIE_N && strstr(g_blob[D.f[nodo_cerca(APP_D "/dwboot.suprx")].b].d, "serie 2"));
	violazioni();
}

TEST(test_oi_passi)
{
	static passi_visti P;
	passi_plugin();
	for (int ci = 0; ci < C_N; ci++) {
		prepara_disco(&CASI[ci], false);
		CHECK(installa() == P_PASSA);
		memset(&P, 0, sizeof(P));
		CHECK(dw_oi_passi(&F, &C, &G, DW_OTA_APP_DREAMWARE, true, DW_OI_K_AVANTI, passo_visto, &P) == P.n && P.n > 2);
		/* le operazioni di DRMW00002: prima toglie la richiesta, qui si conta da dw_oi_avanti */
		programma_parte();
		CHECK(dw_oi_giornale_carica(&F, &C, &G) == 1);
		dw_oi_verificato v = riverifica();
		g_n_op = 0;
		CHECK(dw_oi_avanti(&F, &C, &G, &v, false, NULL) == DW_OI_U_RIAVVIA);
		CHECK(g_n_op == DW_OI_K_AVANTI + P.n + 1);
		for (unsigned i = 0; i < P.n && DW_OI_K_AVANTI + i < g_n_op; i++) {
			const op_vista *a = &P.v[i], *b = &g_op[DW_OI_K_AVANTI + i];
			CHECK(a->tipo == b->tipo && a->zona == b->zona && a->k == b->k);
			CHECK_STR(a->da, b->da);
			CHECK_STR(a->a, b->a);
		}
		/* indietro */
		memset(&P, 0, sizeof(P));
		programma_parte();
		CHECK(dw_oi_giornale_carica(&F, &C, &G) == 1);
		dw_oi_passi(&F, &C, &G, DW_OTA_APP_DREAMWARE, false, DW_OI_K_INDIETRO, passo_visto, &P);
		g_n_op = 0;
		CHECK(dw_oi_indietro(&F, &C, &G, DW_OI_CAUSA_MANO, true, NULL) == DW_OI_U_RIPRISTINATO);
		CHECK(g_n_op == DW_OI_K_INDIETRO + P.n + 2);
		for (unsigned i = 0; i < P.n && DW_OI_K_INDIETRO + i < g_n_op; i++) {
			const op_vista *a = &P.v[i], *b = &g_op[DW_OI_K_INDIETRO + i];
			CHECK(a->tipo == b->tipo && a->zona == b->zona && a->k == b->k);
			CHECK_STR(a->da, b->da);
			CHECK_STR(a->a, b->a);
		}
	}
	violazioni();
}

/* ------------------------------------------------------------ piano */

TEST(test_oi_piano)
{
	char mot[DW_OI_MOTIVO_MAX + 1], t[DW_OTA_PRONTO_TESTO_MAX + 1];
	dw_ota_pronto pr;
	prepara_disco(&CASI[2], false);
	programma_parte();
	CHECK(leggi_testo(PRONTO, t, sizeof(t)) && dw_ota_pronto_leggi(t, strlen(t), &pr));
	unsigned mut = g_mut;
#define PIANO() dw_oi_piano(&F, &C, &MAN, MAN_ID, &pr, &VER_V, &G, mot, sizeof(mot))
	CHECK(PIANO() == DW_OI_PIANO_OK && G.n_voci == 10 && G.fase == DW_OI_PREPARATO);
	CHECK(G.da.serie == SERIE_V && G.a.serie == SERIE_N && strcmp(G.tag, "locale-5") == 0);
	CHECK(dw_oi_voci_app(&G, DW_OTA_APP_AGGIORNA) == 3 && dw_oi_voci_app(&G, DW_OTA_APP_DREAMWARE) == 7);
	CHECK(dw_oi_giornale_coerente(&G, &MAN, mot, sizeof(mot)) && !mot[0]);
	uint64_t copie = 0;
	for (size_t i = 0; i < G.n_voci; i++)
		copie += G.voce[i].azione == DW_OI_SOSTITUISCI ? G.voce[i].byte_v : 0;
	CHECK(dw_oi_byte_copie(&G) == copie && copie > 0);
	/* file scaricato rovinato, anche con la stessa lunghezza */
	disco buono = D;
	int i = nodo_cerca(SCARICO "/dreamware/eboot.bin");
	char x[96];
	snprintf(x, sizeof(x), "%s", g_blob[D.f[i].b].d);
	x[0] ^= 1;
	metti(SCARICO "/dreamware/eboot.bin", x);
	CHECK(PIANO() == DW_OI_PIANO_ROVINATO && strstr(mot, "eboot.bin"));
	/* file che cambia ma non è stato scaricato */
	D = buono;
	nodo_togli(nodo_cerca(SCARICO "/aggiorna/eboot.bin"));
	CHECK(PIANO() == DW_OI_PIANO_CAMBIATA);
	/* installato nel frattempo quello nuovo, e c'è ancora in scarico/: si salta, che pronto.txt lo conti o no */
	D = buono;
	metti(APP_D "/eboot.bin", g_blob[D.f[nodo_cerca(SCARICO "/dreamware/eboot.bin")].b].d);
	CHECK(PIANO() == DW_OI_PIANO_OK && G.n_voci == 9);
	pr.file--;
	CHECK(PIANO() == DW_OI_PIANO_OK && G.n_voci == 9);
	pr.file--;
	CHECK(PIANO() == DW_OI_PIANO_CAMBIATA);
	pr.file += 2;
	/* numero di file diverso */
	D = buono;
	pr.file++;
	CHECK(PIANO() == DW_OI_PIANO_CAMBIATA);
	pr.file--;
	pr.manifesto[0] ^= 1;
	CHECK(PIANO() == DW_OI_PIANO_CAMBIATA);
	pr.manifesto[0] ^= 1;
	/* versione installata diversa da quella compilata */
	metti(APP_D "/versione.txt", "versione=0.1\nserie=1\nformato_dati=1\n");
	CHECK(PIANO() == DW_OI_PIANO_NON_AMMESSO);
	D = buono;
	/* formato dei dati: uguale e più alto si installano, più basso mai. Le stesse risposte dalla riverifica */
	for (uint32_t inst = 1; inst <= 3; inst++)
		for (uint32_t nuovo = 1; nuovo <= 3; nuovo++) {
			dw_oi_versione da = VER_V;
			da.formato_dati = inst;
			snprintf(t, sizeof(t), "versione=0.2\nserie=2\nformato_dati=%u\nbuild=sviluppo\n", (unsigned)inst);
			D = buono;
			metti(APP_D "/versione.txt", t);
			MAN.formato_dati = nuovo;
			const dw_oi_piano_esito e = dw_oi_piano(&F, &C, &MAN, MAN_ID, &pr, &da, &G, mot, sizeof(mot));
			CHECK(e == (nuovo >= inst ? DW_OI_PIANO_OK : DW_OI_PIANO_NON_AMMESSO));
			if (e == DW_OI_PIANO_OK) {
				CHECK(G.da.formato_dati == inst && G.a.formato_dati == nuovo && !mot[0]);
				CHECK(dw_oi_giornale_coerente(&G, &MAN, mot, sizeof(mot)) && !mot[0]);
			} else {
				CHECK(strstr(mot, "più basso") != NULL && G.n_voci == 0);
			}
		}
	D = buono;
	MAN.formato_dati = g_formato_n;
	static const char *const PLUGIN[] = {DW_OI_DWPS, DW_OI_DWBOOT};
	for (size_t k = 0; k < DW_ARRAY_LEN(PLUGIN); k++) {
		char inst[64], scar[64];
		snprintf(inst, sizeof(inst), APP_D "/%s", PLUGIN[k]);
		snprintf(scar, sizeof(scar), SCARICO "/dreamware/%s", PLUGIN[k]);
		dw_ota_file *f = &MAN.file[MAN.n_file++];
		memset(f, 0, sizeof(*f));
		f->app = DW_OTA_APP_DREAMWARE;
		snprintf(f->nome, sizeof(f->nome), "%s", PLUGIN[k]);
		f->byte = 3;
		dw_sha256("bbb", 3, f->sha256);
		metti(inst, "bbb");
		CHECK(PIANO() == DW_OI_PIANO_OK && !dw_oi_cambia(&G, PLUGIN[k])); /* uguale: non cambia */
		metti(inst, "aaa");
		metti(scar, "bbb");
		pr.file++;
		/* cambia: si installa come gli altri, e la riverifica di DRMW00002 è d'accordo */
		CHECK(PIANO() == DW_OI_PIANO_OK && G.n_voci == 11 && !mot[0]);
		CHECK(dw_oi_cambia(&G, PLUGIN[k]) && dw_oi_cambia(&G, PLUGIN[k])->azione == DW_OI_SOSTITUISCI);
		CHECK(dw_oi_riavvio_dopo_ritorno(&G) && G.partite == 0 && !G.partita_ok);
		CHECK(dw_oi_giornale_coerente(&G, &MAN, mot, sizeof(mot)) && !mot[0]);
		f->sha256[0] ^= 1;
		CHECK(!dw_oi_giornale_coerente(&G, &MAN, mot, sizeof(mot)) && strstr(mot, PLUGIN[k]));
		f->sha256[0] ^= 1;
		pr.file--;
		MAN.n_file--;
		D = buono;
	}
	/* errore di lettura: si riprova, non è un pacchetto rovinato */
	g_non_letto = "aggiorna/eboot.bin";
	CHECK(PIANO() == DW_OI_PIANO_ERRORE);
	g_non_letto = NULL;
	CHECK(PIANO() == DW_OI_PIANO_OK);
	CHECK(g_mut == mut); /* solo letture */
	/* coerenza col manifesto (riverifica di DRMW00002) */
	MAN.serie = 6;
	CHECK(!dw_oi_giornale_coerente(&G, &MAN, mot, sizeof(mot)));
	MAN.serie = SERIE_N;
	MAN.file[0].sha256[3] ^= 1;
	CHECK(!dw_oi_giornale_coerente(&G, &MAN, mot, sizeof(mot)) && strstr(mot, "eboot.bin"));
	MAN.file[0].sha256[3] ^= 1;
	/* il formato: quello del giornale e quello del manifesto sono la stessa versione, quindi uguali */
	MAN.formato_dati = 3;
	CHECK(!dw_oi_giornale_coerente(&G, &MAN, mot, sizeof(mot)) && strstr(mot, "versioni diverse"));
	MAN.formato_dati = g_formato_n;
	G.da.formato_dati = 2; /* prima e dopo uguali */
	CHECK(dw_oi_giornale_coerente(&G, &MAN, mot, sizeof(mot)) && !mot[0]);
	G.da.formato_dati = 3; /* scende */
	CHECK(!dw_oi_giornale_coerente(&G, &MAN, mot, sizeof(mot)) && strstr(mot, "più basso"));
#undef PIANO
}

/* ------------------------------------------------------------ formati */

static char T[DW_OI_GIORNALE_TESTO_MAX + 2048];
static dw_oi_giornale GA, GB;

static void giornale_di_prova(dw_oi_giornale *g)
{
	copia_testa(g, &VER_V, &VER_N);
	g->fase = DW_OI_INSTALLA;
	g->riprese = 2;
	g->avvii = 1;
	g->tentativi_agg = 1;
	g->fermo = true;
	g->causa = DW_OI_CAUSA_CONTROLLO;
	snprintf(g->motivo, sizeof(g->motivo), "perché sì");
	static const struct {
		dw_ota_app app;
		dw_oi_azione az;
		const char *nome;
	} V[] = {{DW_OTA_APP_DREAMWARE, DW_OI_SOSTITUISCI, "versione.txt"},
	         {DW_OTA_APP_DREAMWARE, DW_OI_SOSTITUISCI, "eboot.bin"},
	         {DW_OTA_APP_AGGIORNA, DW_OI_SOSTITUISCI, "versione.txt"},
	         {DW_OTA_APP_DREAMWARE, DW_OI_NUOVO, "licenses/X.txt"},
	         {DW_OTA_APP_DREAMWARE, DW_OI_SOSTITUISCI, "otaprova.self"},
	         {DW_OTA_APP_AGGIORNA, DW_OI_SOSTITUISCI, "eboot.bin"},
	         {DW_OTA_APP_DREAMWARE, DW_OI_SOSTITUISCI, "fonts/B.ttf"},
	         {DW_OTA_APP_DREAMWARE, DW_OI_NUOVO, "fonts/A.ttf"},
	         {DW_OTA_APP_DREAMWARE, DW_OI_SOSTITUISCI, "dwps.skprx"},
	         {DW_OTA_APP_DREAMWARE, DW_OI_SOSTITUISCI, "dwboot.suprx"},
	         {DW_OTA_APP_DREAMWARE, DW_OI_SOSTITUISCI, "certs/psn-ca.pem"},
	         {DW_OTA_APP_AGGIORNA, DW_OI_NUOVO, "licenses/A.txt"}};
	for (size_t i = 0; i < DW_ARRAY_LEN(V); i++) {
		dw_oi_voce *v = &g->voce[g->n_voci++];
		v->app = V[i].app;
		v->azione = V[i].az;
		snprintf(v->nome, sizeof(v->nome), "%s", V[i].nome);
		v->byte_n = 10 + (uint32_t)i;
		memset(v->sha_n, (int)(i + 1), sizeof(v->sha_n));
		if (v->azione == DW_OI_SOSTITUISCI) {
			v->byte_v = (uint32_t)i; /* anche 0 byte: un file installato vuoto */
			memset(v->sha_v, (int)(0xF0 + i), sizeof(v->sha_v));
		}
	}
}

/* il testo T con la prima volta di cosa sostituita da con; si legge? */
static bool con(const char *cosa, const char *con_che)
{
	static char t[sizeof(T)];
	char *p = strstr(T, cosa);
	if (!p) {
		fprintf(stderr, "  prova: \"%s\" non c'è nel testo\n", cosa);
		return true; /* fa fallire il CHECK(!...) */
	}
	size_t a = (size_t)(p - T);
	memcpy(t, T, a);
	snprintf(t + a, sizeof(t) - a, "%s%s", con_che, p + strlen(cosa));
	return dw_oi_giornale_leggi(t, strlen(t), &GB);
}

/* Il giornale come lo scrive la 1.0 quando passa a una versione con un formato dei dati più alto, copiato lettera per
 * lettera. Non si cambia più: chi installa è già la DRMW00002 nuova, e dopo un ritorno indietro lo rilegge di nuovo la 1.0.
 * Se una prova qui fallisce si è rotto il passaggio da una versione già uscita. */
#define H16(c) c c c c c c c c c c c c c c c c
static const char GIORNALE_1_0[] =
	"formato=1\nfase=PREPARATO\nid=" H16("ab12") "\ncanale=stabile\ntag=v1.1\n"
	"da_versione=1.0\nda_serie=10\nda_formato_dati=1\n"
	"a_versione=1.1\na_serie=11\na_formato_dati=2\n"
	"riprese=0\navvii=0\ntentativi_agg=0\nfermo=0\ncausa=\nmotivo=\nmostrato=0\npartite=0\npartita_ok=0\n"
	"file=aggiorna sostituisci eboot.bin 900000 " H16("0a1b") " 900100 " H16("2c3d") "\n"
	"file=aggiorna sostituisci versione.txt 52 " H16("4e5f") " 52 " H16("6071") "\n"
	"file=dreamware nuovo licenses/NUOVA.txt - - 1200 " H16("8293") "\n"
	"file=dreamware sostituisci eboot.bin 3000000 " H16("a4b5") " 3000200 " H16("c6d7") "\n"
	"file=dreamware sostituisci versione.txt 52 " H16("e8f9") " 52 " H16("0123") "\n"
	"fine=1\n";

static void giornale_della_1_0(void)
{
	static dw_ota_manifesto m;
	char mot[DW_OI_MOTIVO_MAX + 1];
	CHECK(dw_oi_giornale_leggi(GIORNALE_1_0, strlen(GIORNALE_1_0), &GB));
	CHECK(GB.da.serie == 10 && GB.da.formato_dati == 1 && GB.a.serie == 11 && GB.a.formato_dati == 2 && GB.n_voci == 5);
	CHECK(dw_oi_giornale_testo(&GB, T, sizeof(T)) == strlen(GIORNALE_1_0) && strcmp(T, GIORNALE_1_0) == 0);
	/* la riverifica di chi installa, con il manifesto della 1.1 */
	memset(&m, 0, sizeof(m));
	m.canale = DW_OTA_CANALE_STABILE;
	m.serie = 11;
	m.formato_dati = 2;
	snprintf(m.versione, sizeof(m.versione), "1.1");
	snprintf(m.tag, sizeof(m.tag), "v1.1");
	for (size_t i = 0; i < GB.n_voci; i++) {
		dw_ota_file *f = &m.file[m.n_file++];
		f->app = GB.voce[i].app;
		snprintf(f->nome, sizeof(f->nome), "%s", GB.voce[i].nome);
		f->byte = GB.voce[i].byte_n;
		memcpy(f->sha256, GB.voce[i].sha_n, DW_SHA256_SIZE);
	}
	CHECK(dw_oi_giornale_coerente(&GB, &m, mot, sizeof(mot)) && !mot[0]);
	CHECK(dw_oi_decidi_aggiorna(&GB, false, false, DW_OI_R_INSTALLA, false) == DW_OI_G_AVANTI);
	/* e il ritorno, chiesto dal client, da dwboot o dall'utente: la fase decide, il formato no */
	static const dw_oi_fase FASE[] = {DW_OI_INSTALLA, DW_OI_PROVA, DW_OI_OK, DW_OI_RIPRISTINO};
	for (size_t i = 0; i < DW_ARRAY_LEN(FASE); i++) {
		GB.fase = FASE[i];
		CHECK(dw_oi_decidi_aggiorna(&GB, false, false, DW_OI_R_RIPRISTINA, false) == DW_OI_G_INDIETRO);
		CHECK(dw_oi_decidi_aggiorna(&GB, false, false, DW_OI_R_DWBOOT, false) ==
		      (FASE[i] == DW_OI_OK ? DW_OI_G_SOLO_SEGNI : DW_OI_G_INDIETRO));
	}
}

TEST(test_oi_giornale)
{
	giornale_di_prova(&GA);
	size_t n = dw_oi_giornale_testo(&GA, T, sizeof(T));
	CHECK(n > 0 && n == strlen(T) && strcmp(T + n - 7, "fine=1\n") == 0);
	CHECK(dw_oi_giornale_leggi(T, n, &GB));
	CHECK(GB.fase == DW_OI_INSTALLA && GB.riprese == 2 && GB.avvii == 1 && GB.tentativi_agg == 1 && GB.fermo &&
	      !GB.mostrato && GB.causa == DW_OI_CAUSA_CONTROLLO && GB.n_voci == 12);
	CHECK_STR(GB.motivo, "perché sì");
	CHECK_STR(GB.tag, "locale-5");
	CHECK(memcmp(&GB.da, &VER_V, sizeof(VER_V)) == 0 || (GB.da.serie == 2 && strcmp(GB.da.versione, "0.2") == 0));
	/* ordine d'installazione */
	static const char *const ORDINE[] = {"licenses/A.txt",   "eboot.bin",   "versione.txt",   "certs/psn-ca.pem",
	                                     "fonts/A.ttf",      "fonts/B.ttf", "licenses/X.txt", "dwps.skprx",
	                                     "otaprova.self",    "eboot.bin",   "dwboot.suprx",   "versione.txt"};
	for (size_t i = 0; i < GB.n_voci && i < DW_ARRAY_LEN(ORDINE); i++) {
		CHECK_STR(GB.voce[i].nome, ORDINE[i]);
		CHECK(GB.voce[i].app == (i < 3 ? DW_OTA_APP_AGGIORNA : DW_OTA_APP_DREAMWARE));
	}
	/* andata e ritorno identici */
	static char T2[sizeof(T)];
	dw_oi_ordina(GA.voce, GA.n_voci);
	n = dw_oi_giornale_testo(&GA, T, sizeof(T));
	CHECK(dw_oi_giornale_leggi(T, n, &GB) && dw_oi_giornale_testo(&GB, T2, sizeof(T2)) == n && strcmp(T, T2) == 0);
	/* tutte le fasi e tutte le cause */
	for (int i = 0; i < DW_OI_FASI; i++)
		for (int k = 0; k < DW_OI_CAUSE; k++) {
			GA.fase = (dw_oi_fase)i;
			GA.causa = (dw_oi_causa)k;
			size_t m = dw_oi_giornale_testo(&GA, T2, sizeof(T2));
			CHECK(m && dw_oi_giornale_leggi(T2, m, &GB) && GB.fase == GA.fase && GB.causa == GA.causa);
		}
	/* tabella delle cause della tappa 4, copiata: Dreamware N dopo un ritorno indietro legge il giornale della N+1. Una
	 * parola che non c'è deve avere la forma che lì vale "altra" (solo a-z e _, al massimo 24), se no è illeggibile */
	static const char *const CAUSE_4[] = {"",       "interrotto", "non_parte", "rifiuto",    "controllo", "ripresa",
	                                      "dwboot", "avvii",      "mano",      "incoerente", "altra"};
	for (int k = 0; k < DW_OI_CAUSE; k++) {
		const char *nome = dw_oi_causa_nome((dw_oi_causa)k);
		size_t v = 0;
		while (v < DW_ARRAY_LEN(CAUSE_4) && strcmp(CAUSE_4[v], nome) != 0)
			v++;
		CHECK(v < DW_ARRAY_LEN(CAUSE_4) ? (k == DW_OI_CAUSA_ALTRA || v == (size_t)k)
		                                : strlen(nome) <= 24 && strspn(nome, "abcdefghijklmnopqrstuvwxyz_") == strlen(nome));
		CHECK((v == DW_ARRAY_LEN(CAUSE_4)) == (k == DW_OI_CAUSA_PLUGIN));
	}
	GA.fase = DW_OI_INSTALLA;
	GA.causa = DW_OI_CAUSA_NESSUNA;
	GA.motivo[0] = '\0';
	GA.partite = 7;
	GA.partita_ok = true;
	n = dw_oi_giornale_testo(&GA, T, sizeof(T));
	CHECK(dw_oi_giornale_leggi(T, n, &GB) && GB.partite == 7 && GB.partita_ok);
	GA.partite = 0;
	GA.partita_ok = false;
	n = dw_oi_giornale_testo(&GA, T, sizeof(T));
	CHECK(dw_oi_giornale_leggi(T, n, &GB) && GB.causa == DW_OI_CAUSA_NESSUNA && !GB.motivo[0]);
	/* scritte sempre, ma un giornale di prima della tappa 5 non le ha: vale lo stesso, con zero */
	CHECK(strstr(T, "\npartite=0\npartita_ok=0\n") != NULL);
	CHECK(con("partite=0\npartita_ok=0\n", "") && GB.partite == 0 && !GB.partita_ok);
	CHECK(con("partite=0\n", "") && con("partita_ok=0\n", ""));
	CHECK(con("partite=0\n", "partite=2\n") && GB.partite == 2 && con("partita_ok=0\n", "partita_ok=1\n") && GB.partita_ok);
	CHECK(!con("partite=0\n", "partite=1000000\n") && !con("partite=0\n", "partite=\n") && !con("partite=0\n", "partite=0\npartite=0\n"));
	CHECK(!con("partita_ok=0\n", "partita_ok=2\n"));
	/* troncato in qualunque punto: illeggibile */
	bool uno = false;
	for (size_t i = 0; i < n; i++)
		uno = uno || dw_oi_giornale_leggi(T, i, &GB);
	CHECK(!uno);
	/* chiavi sconosciute: ignorate (giornale di una versione successiva), anche prima di fine */
	CHECK(con("riprese=", "novita_2=qualunque cosa\nriprese="));
	CHECK(con("fine=1\n", "altro=\nfine=1\n"));
	CHECK(con("causa=\n", "causa=parola_nuova\n") && GB.causa == DW_OI_CAUSA_ALTRA);
	/* motivo troppo lungo: tagliato su un carattere intero */
	char lungo[300] = "motivo=";
	for (int i = 0; i < 100; i++)
		strcat(lungo, "è");
	strcat(lungo, "x\n");
	CHECK(con("motivo=\n", lungo) && strlen(GB.motivo) == DW_OI_MOTIVO_MAX && (unsigned char)GB.motivo[119] == 0xA8);
	lungo[7] = 'a'; /* adesso il taglio cadrebbe a metà: "a\xA8" non è valido ma la lunghezza conta */
	lungo[8] = 'b';
	memmove(lungo + 8, lungo + 9, strlen(lungo + 9) + 1);
	CHECK(con("motivo=\n", lungo) && strlen(GB.motivo) == DW_OI_MOTIVO_MAX - 1);
	/* rifiuti */
	CHECK(!con("formato=1", "formato=2"));
	CHECK(!con("formato=1\n", ""));
	CHECK(!con("formato=1\n", "formato=1\nformato=1\n"));
	CHECK(!con("fase=INSTALLA", "fase=ALTRO"));
	CHECK(!con("fase=INSTALLA", "fase="));
	CHECK(!con("canale=prova", "canale=altro"));
	CHECK(!con("canale=prova", "canale=stabile")); /* otaprova.self solo nel canale prova */
	CHECK(!con("tag=locale-5", "tag=loc ale"));
	CHECK(!con("da_serie=2", "da_serie=02"));
	CHECK(!con("da_serie=2", "da_serie=5")); /* non cresce */
	CHECK(!con("da_serie=2", "da_serie=0"));
	CHECK(!con("a_versione=0.5", "a_versione=0.5.1"));
	CHECK(!con("a_formato_dati=2", "a_formato_dati=x") && !con("a_formato_dati=2", "a_formato_dati=0"));
	/* se scende resta leggibile: lo rifiuta la riverifica, ma chi torna indietro lo deve poter usare */
	CHECK(con("da_formato_dati=1", "da_formato_dati=3") && GB.da.formato_dati == 3 && GB.a.formato_dati == 2);
	CHECK(!con("riprese=2", "riprese=-1"));
	CHECK(!con("riprese=2", "riprese=1000000"));
	CHECK(!con("fermo=1", "fermo=2"));
	CHECK(!con("mostrato=0\n", ""));
	CHECK(!con("causa=\n", "causa=Parola\n"));
	CHECK(!con("motivo=\n", "motivo=a\tb\n"));
	CHECK(!con("motivo=\n", "motivo=\r\n"));
	CHECK(!con("fine=1\n", "fine=1\nriga=2\n"));
	CHECK(!con("fine=1\n", "fine=0\n"));
	CHECK(!con("fine=1\n", "\nfine=1\n"));
	CHECK(!con("riprese=2", "Riprese=2"));
	CHECK(!con("riprese=2", "una_chiave_troppo_lunga_davvero=2\nriprese=2"));
	/* voci */
	CHECK(!con("file=aggiorna nuovo licenses/A.txt", "file=aggiorna nuovo sce_sys/param.sfo"));
	CHECK(!con("file=aggiorna nuovo licenses/A.txt", "file=aggiorna nuovo licenses/../A.txt"));
	CHECK(!con("file=aggiorna nuovo licenses/A.txt", "file=altra nuovo licenses/A.txt"));
	CHECK(!con("file=aggiorna nuovo licenses/A.txt", "file=aggiorna togli licenses/A.txt"));
	CHECK(!con("file=aggiorna nuovo licenses/A.txt", "file=aggiorna sostituisci licenses/A.txt"));
	CHECK(!con("file=aggiorna nuovo licenses/A.txt", "file=aggiorna  nuovo licenses/A.txt"));
	CHECK(!con("fonts/A.ttf", "fonts/b.ttf"));      /* doppione a parte le maiuscole */
	CHECK(!con("fonts/A.ttf", "fonts/B.ttf.part")); /* le copie passano da X.part */
	CHECK(con("fonts/A.ttf", "fonts/C.ttf"));
	/* in scrittura le stesse regole */
	giornale_di_prova(&GA);
	GA.a.serie = 2;
	CHECK(dw_oi_giornale_testo(&GA, T, sizeof(T)) == 0 && T[0] == '\0');
	GA.a.serie = 5;
	GA.n_voci = 0;
	CHECK(dw_oi_giornale_testo(&GA, T, sizeof(T)) == 0);
	giornale_di_prova(&GA);
	GA.voce[1].byte_v = GA.voce[1].byte_n;
	memcpy(GA.voce[1].sha_v, GA.voce[1].sha_n, DW_SHA256_SIZE); /* non cambia */
	CHECK(dw_oi_giornale_testo(&GA, T, sizeof(T)) == 0);
	giornale_di_prova(&GA);
	CHECK(dw_oi_giornale_testo(&GA, T, 200) == 0 && T[0] == '\0');
	snprintf(GA.motivo, sizeof(GA.motivo), "due\nrighe");
	CHECK(dw_oi_giornale_testo(&GA, T, sizeof(T)) > 0 && strstr(T, "motivo=due?righe\n"));
	/* il più lungo possibile sta in DW_OI_GIORNALE_TESTO_MAX */
	copia_testa(&GA, &VER_V, &VER_N);
	for (int i = 0; i < (int)DW_OTA_FILE_MAX; i++) {
		dw_oi_voce *v = &GA.voce[GA.n_voci++];
		v->app = i < 32 ? DW_OTA_APP_DREAMWARE : DW_OTA_APP_AGGIORNA;
		snprintf(v->nome, sizeof(v->nome), "licenses/%048d", i);
		v->byte_v = v->byte_n = DW_OTA_FILE_BYTE_MAX;
		v->sha_n[0] = 1;
	}
	memset(GA.motivo, 'm', DW_OI_MOTIVO_MAX);
	n = dw_oi_giornale_testo(&GA, T, sizeof(T));
	CHECK(n > 13000 && n <= DW_OI_GIORNALE_TESTO_MAX && dw_oi_giornale_leggi(T, n, &GB) && GB.n_voci == DW_OTA_FILE_MAX);
	giornale_della_1_0();
}

TEST(test_oi_richiesta)
{
	dw_oi_richiesta r, q;
	memset(&r, 0, sizeof(r));
	r.modo = DW_OI_MODO_RIPRISTINA;
	r.causa = DW_OI_CAUSA_AVVII;
	memset(r.id, 0xAB, sizeof(r.id));
	r.t0a = 123456789012ull;
	r.rtc0 = 63900000000000000ull;
	r.pid_client = 0x1234ABCD;
	size_t n = dw_oi_richiesta_testo(&r, T, sizeof(T));
	CHECK(n > 0 && n <= DW_OI_RICHIESTA_TESTO_MAX && strncmp(T, "formato=1\nmodo=ripristina\ncausa=avvii\nid=abab", 44) == 0);
	CHECK(dw_oi_richiesta_leggi(T, n, &q));
	CHECK(q.modo == r.modo && q.causa == r.causa && q.t0a == r.t0a && q.rtc0 == r.rtc0 && q.pid_client == r.pid_client &&
	      memcmp(q.id, r.id, sizeof(q.id)) == 0);
	bool uno = false;
	for (size_t i = 0; i < n; i++)
		uno = uno || dw_oi_richiesta_leggi(T, i, &q);
	CHECK(!uno);
	for (int i = 0; i < DW_OI_MODI; i++) {
		r.modo = (dw_oi_modo)i;
		n = dw_oi_richiesta_testo(&r, T, sizeof(T));
		CHECK(dw_oi_richiesta_leggi(T, n, &q) && q.modo == r.modo);
	}
	CHECK(dw_oi_richiesta_testo(&r, T, 100) == 0);
	CHECK(!dw_oi_richiesta_leggi("formato=2\n", 10, &q));
	/* vale 10 minuti, mai dal futuro */
	CHECK(dw_oi_richiesta_fresca(&r, r.rtc0) && dw_oi_richiesta_fresca(&r, r.rtc0 + DW_OI_RICHIESTA_MAX_US - 1));
	CHECK(!dw_oi_richiesta_fresca(&r, r.rtc0 + DW_OI_RICHIESTA_MAX_US) && !dw_oi_richiesta_fresca(&r, r.rtc0 - 1));
}

/* ------------------------------------------------------------ classificazione */

TEST(test_oi_classifica)
{
	enum { A = DW_OI_P_ASSENTE, V = DW_OI_P_VECCHIO, N = DW_OI_P_NUOVO, X = DW_OI_P_ALTRO, I = DW_OI_P_ILLEGGIBILE };
	static const struct {
		bool avanti;
		dw_oi_azione az;
		int inst, prec, scar; /* -1 = qualunque */
		dw_oi_classe c;
	} T7[] = {
		{true, DW_OI_SOSTITUISCI, N, -1, -1, DW_OI_C_FATTO}, /* anche con lo scarico NUOVO (ripiego con la copia) */
		{true, DW_OI_SOSTITUISCI, V, V, N, DW_OI_C_DA_FARE},
		{true, DW_OI_SOSTITUISCI, A, V, N, DW_OI_C_A_META},
		{true, DW_OI_SOSTITUISCI, V, A, -1, DW_OI_C_COPIA_MANCANTE},
		{true, DW_OI_SOSTITUISCI, V, X, -1, DW_OI_C_COPIA_MANCANTE},
		{true, DW_OI_SOSTITUISCI, V, V, A, DW_OI_C_INCOERENTE},
		{true, DW_OI_SOSTITUISCI, V, V, X, DW_OI_C_INCOERENTE},
		{true, DW_OI_SOSTITUISCI, X, -1, -1, DW_OI_C_INCOERENTE},
		{true, DW_OI_SOSTITUISCI, A, A, -1, DW_OI_C_INCOERENTE},
		{true, DW_OI_SOSTITUISCI, A, V, A, DW_OI_C_INCOERENTE},
		{true, DW_OI_NUOVO, N, -1, -1, DW_OI_C_FATTO},
		{true, DW_OI_NUOVO, A, -1, N, DW_OI_C_DA_FARE},
		{true, DW_OI_NUOVO, A, -1, A, DW_OI_C_INCOERENTE},
		{true, DW_OI_NUOVO, X, -1, -1, DW_OI_C_INCOERENTE},
		{false, DW_OI_SOSTITUISCI, V, -1, -1, DW_OI_C_FATTO},
		{false, DW_OI_SOSTITUISCI, N, V, -1, DW_OI_C_DA_FARE},
		{false, DW_OI_SOSTITUISCI, A, V, -1, DW_OI_C_A_META},
		{false, DW_OI_SOSTITUISCI, N, A, -1, DW_OI_C_INCOERENTE},
		{false, DW_OI_SOSTITUISCI, N, X, -1, DW_OI_C_INCOERENTE},
		{false, DW_OI_SOSTITUISCI, A, X, -1, DW_OI_C_INCOERENTE},
		{false, DW_OI_SOSTITUISCI, X, -1, -1, DW_OI_C_INCOERENTE},
		{false, DW_OI_NUOVO, N, -1, -1, DW_OI_C_DA_FARE},
		{false, DW_OI_NUOVO, A, -1, -1, DW_OI_C_FATTO},
		{false, DW_OI_NUOVO, X, -1, -1, DW_OI_C_RESTA},
		/* illeggibili: contano solo se decidono */
		{true, DW_OI_SOSTITUISCI, I, V, N, DW_OI_C_SCONOSCIUTO},
		{true, DW_OI_SOSTITUISCI, V, I, N, DW_OI_C_SCONOSCIUTO},
		{true, DW_OI_SOSTITUISCI, V, V, I, DW_OI_C_SCONOSCIUTO},
		{true, DW_OI_SOSTITUISCI, N, I, I, DW_OI_C_FATTO},
		{true, DW_OI_SOSTITUISCI, V, A, I, DW_OI_C_COPIA_MANCANTE},
		{true, DW_OI_NUOVO, I, A, N, DW_OI_C_SCONOSCIUTO},
		{true, DW_OI_NUOVO, A, I, I, DW_OI_C_SCONOSCIUTO},
		{false, DW_OI_SOSTITUISCI, N, I, A, DW_OI_C_SCONOSCIUTO},
		{false, DW_OI_SOSTITUISCI, N, V, I, DW_OI_C_DA_FARE},
		{false, DW_OI_NUOVO, I, A, A, DW_OI_C_SCONOSCIUTO},
		{false, DW_OI_NUOVO, N, I, I, DW_OI_C_DA_FARE},
	};
	for (size_t i = 0; i < DW_ARRAY_LEN(T7); i++)
		for (int p = 0; p < 4; p++)
			for (int s = 0; s < 4; s++) {
				dw_oi_posto pp = (dw_oi_posto)(T7[i].prec < 0 ? p : T7[i].prec);
				dw_oi_posto ss = (dw_oi_posto)(T7[i].scar < 0 ? s : T7[i].scar);
				CHECK(dw_oi_classifica(T7[i].avanti, T7[i].az, (dw_oi_posto)T7[i].inst, pp, ss) == T7[i].c);
			}
	/* mai un tocco con qualcosa di illeggibile nel posto da cancellare o in quello da spostare */
	CHECK(strcmp(dw_oi_classe_nome(DW_OI_C_A_META), "a metà") == 0 && strcmp(dw_oi_posto_nome(DW_OI_P_NUOVO), "nuovo") == 0);
}

/* ------------------------------------------------------------ decisioni */

/* un giornale con queste voci di Dreamware, oltre a eboot.bin */
static void giornale_plugin(dw_oi_giornale *g, dw_oi_fase fase, bool dwps, bool dwboot)
{
	const char *const N[] = {"eboot.bin", dwps ? DW_OI_DWPS : NULL, dwboot ? DW_OI_DWBOOT : NULL};
	copia_testa(g, &VER_V, &VER_N);
	g->fase = fase;
	for (size_t i = 0; i < DW_ARRAY_LEN(N); i++) {
		if (!N[i])
			continue;
		dw_oi_voce *v = &g->voce[g->n_voci++];
		v->app = DW_OTA_APP_DREAMWARE;
		snprintf(v->nome, sizeof(v->nome), "%s", N[i]);
		v->byte_v = v->byte_n = 100;
		memset(v->sha_v, 0x10 + (int)i, sizeof(v->sha_v));
		memset(v->sha_n, 0xA0 + (int)i, sizeof(v->sha_n));
	}
}

/* Decisione dell'avvio con dwps.pending e partite (piano_tappa5.md, 5.2 e 7): il ritorno si chiede solo in PROVA e in
 * OK, con un plugin fra le voci e partita_ok=0, e mai senza dire come se ne esce quando non si può. */
static void decidi_plugin(void)
{
	char suo[DW_OI_DWPS_PENDING_TESTO], vecchio[DW_OI_DWPS_PENDING_TESTO], di_dwboot[DW_OI_DWPS_PENDING_TESTO];
	uint8_t sha[DW_SHA256_SIZE];
	memset(sha, 0xA1, sizeof(sha));
	dw_oi_dwps_pending_testo(sha, suo);
	CHECK(strlen(suo) == 71 && strncmp(suo, "sha256=a1a1", 11) == 0);
	memset(sha, 0x11, sizeof(sha));
	dw_oi_dwps_pending_testo(sha, vecchio); /* il dwps di prima, rimesso da un ritorno */
	memset(sha, 0xA2, sizeof(sha));
	dw_oi_dwps_pending_testo(sha, di_dwboot);
	char lungo[96], corto[8];
	snprintf(lungo, sizeof(lungo), "%s\n", suo);
	snprintf(corto, sizeof(corto), "%.7s", suo);
	const char *const PENDING[] = {suo, NULL, "", "3", "fatto", vecchio, di_dwboot, lungo, corto, suo + 7};
	for (size_t p = 0; p < DW_ARRAY_LEN(PENDING); p++)
		for (int quali = 0; quali < 4; quali++)
			for (int f = 0; f < DW_OI_FASI; f++)
				for (uint32_t partite = 0; partite <= 3; partite++)
					for (int b = 0; b < 32; b++) {
						const bool dwps = quali & 1, dwboot = quali & 2, ok = b & 1, fermo = b & 2, prova = b & 4;
						const uint32_t riprese = (b & 8) ? 2u : (b & 16) ? 1u : 0u, avvii = (b & 16) ? 2u : 0u;
						giornale_plugin(&GA, (dw_oi_fase)f, dwps, dwboot);
						GA.partite = partite;
						GA.partita_ok = ok;
						GA.fermo = fermo;
						GA.riprese = riprese;
						GA.avvii = avvii;
						const bool vale = (f == DW_OI_PROVA || f == DW_OI_OK) && (dwps || dwboot) && !ok;
						const bool guasto = vale && ((p == 0 && dwps) || partite >= 2);
						const uint32_t serie = f == DW_OI_PROVA || f == DW_OI_OK ? SERIE_N : SERIE_V;
						dw_oi_avvio d = dw_oi_decidi_avvio(&GA, false, false, serie, false, prova, false, PENDING[p], false);
						/* senza il guasto di un plugin: la decisione di sempre, qualunque cosa ci sia nei campi nuovi */
						GA.partite = 0;
						GA.partita_ok = true;
						dw_oi_avvio sempre = dw_oi_decidi_avvio(&GA, false, false, serie, false, prova, false, NULL, false);
						CHECK(sempre.causa != DW_OI_CAUSA_PLUGIN && !sempre.tieni_plugin);
						if (guasto && !fermo && riprese < 2)
							CHECK(d.azione == DW_OI_A_PASSA && d.modo == DW_OI_MODO_RIPRISTINA && d.causa == DW_OI_CAUSA_PLUGIN &&
							      d.riprese == riprese + 1 && !d.tieni_plugin); /* anche con avvii = 2: viene prima */
						else
							CHECK(d.azione == sempre.azione && d.modo == sempre.modo && d.causa == sempre.causa &&
							      d.riprese == sempre.riprese && d.avvii == sempre.avvii && d.finestra == sempre.finestra &&
							      d.tieni_plugin == (guasto || (vale && f == DW_OI_PROVA && avvii == 2 && (fermo || riprese == 2))));
						CHECK(dw_oi_decidi_avvio(&GA, false, false, serie, true, prova, false, PENDING[p], false).azione == DW_OI_A_NIENTE);
						CHECK(dw_oi_decidi_avvio(&GA, false, false, 9, false, prova, false, PENDING[p], false).azione == DW_OI_A_SCARTA);
						GA.partita_ok = ok;
						CHECK(dw_oi_plugin_da_provare(&GA) == vale);
						CHECK(dw_oi_plugin_da_vedere(&GA) == (vale && f == DW_OI_PROVA && !fermo && riprese < 2)); /* R12 */
						CHECK(dw_oi_riavvio_dopo_ritorno(&GA) == (dwps || dwboot));                              /* R11 */
					}
	/* dwboot_fermo: solo in PROVA, solo con dwboot fra i file cambiati, e finché il ritorno da solo è ancora possibile */
	for (int quali = 0; quali < 4; quali++)
		for (int f = 0; f < DW_OI_FASI; f++)
			for (int b = 0; b < 8; b++) {
				giornale_plugin(&GA, (dw_oi_fase)f, quali & 1, quali & 2);
				GA.partita_ok = b & 1;
				GA.fermo = b & 2;
				GA.riprese = b & 4 ? DW_OI_RIPRESE_AVANTI : 0;
				const uint32_t serie = f == DW_OI_PROVA || f == DW_OI_OK ? SERIE_N : SERIE_V;
				const dw_oi_avvio no = dw_oi_decidi_avvio(&GA, false, false, serie, false, true, false, NULL, false);
				const dw_oi_avvio si = dw_oi_decidi_avvio(&GA, false, false, serie, false, true, false, NULL, true);
				const bool vale = f == DW_OI_PROVA && (quali & 2) && !(b & 1);
				CHECK((si.azione == DW_OI_A_PASSA && si.causa == DW_OI_CAUSA_PLUGIN) == (vale && !(b & 6)));
				CHECK(si.tieni_plugin == (no.tieni_plugin || (vale && (b & 6))));
				if (!vale)
					CHECK(memcmp(&no, &si, sizeof(no)) == 0);
			}
	/* dw_oi_cambia: solo le voci di Dreamware, nome esatto */
	giornale_plugin(&GA, DW_OI_PROVA, true, false);
	CHECK(dw_oi_cambia(&GA, DW_OI_DWPS) == &GA.voce[1] && !dw_oi_cambia(&GA, DW_OI_DWBOOT) && !dw_oi_cambia(NULL, DW_OI_DWPS));
	GA.voce[1].app = DW_OTA_APP_AGGIORNA;
	CHECK(!dw_oi_cambia(&GA, DW_OI_DWPS) && !dw_oi_riavvio_dopo_ritorno(&GA) && !dw_oi_riavvio_dopo_ritorno(NULL));
	CHECK(!dw_oi_plugin_da_provare(NULL) && !dw_oi_plugin_da_vedere(NULL));
}

/* Quando si possono scrivere i dati nel formato nuovo: mai finché la versione di prima, con un formato più basso, può tornare da
 * sola; sempre se il formato di prima è lo stesso o se non c'è un aggiornamento di mezzo. */
static void dati_nuovi(void)
{
	CHECK(dw_oi_dati_nuovi(0, NULL, 2) && !dw_oi_dati_nuovi(-1, NULL, 2) && !dw_oi_dati_nuovi(-1, NULL, 1));
	for (int f = 0; f < DW_OI_FASI; f++)
		for (int plugin = 0; plugin < 2; plugin++)
			for (int ok = 0; ok < 2; ok++) {
				giornale_plugin(&GA, (dw_oi_fase)f, false, plugin != 0);
				GA.partita_ok = ok != 0;
				GA.da.formato_dati = 1;
				CHECK(dw_oi_dati_nuovi(1, &GA, 2) == (f == DW_OI_OK && (!plugin || ok)));
				CHECK(dw_oi_dati_nuovi(1, &GA, 1));
				GA.a.formato_dati = 2; /* si avvisa solo se tornando i dati sono già cifrati */
				CHECK(dw_oi_ritorno_perde(&GA) == (f == DW_OI_OK && (!plugin || ok)));
				GA.a.formato_dati = 1;
				CHECK(!dw_oi_ritorno_perde(&GA));
				GA.da.formato_dati = GA.a.formato_dati = 2;
				CHECK(!dw_oi_ritorno_perde(&GA));
				CHECK(dw_oi_dati_nuovi(1, &GA, 2) && !dw_oi_dati_nuovi(1, &GA, 3) == !(f == DW_OI_OK && (!plugin || ok)));
			}
}

/* Registro di dwboot "di questa accensione" (piano_tappa5.md, 5.3). */
static void registro_di_adesso(void)
{
	const uint64_t S = 1000000ull, MIN = 60 * S, ora = 63900000000ull * S; /* un istante qualunque di SceRtcTick */
	/* PSVITA accesa da 40 s, dwboot nuovo partito a 12 s e ultima riga a 25 s */
	CHECK(dw_oi_registro_di_adesso(ora - 15 * S, ora, 40 * S, 0));
	CHECK(dw_oi_registro_di_adesso(ora - 40 * S, ora, 40 * S, 0) && dw_oi_registro_di_adesso(ora, ora, 40 * S, 0));
	/* di un'accensione precedente, anche finito un momento prima; o del futuro (orologio cambiato): no */
	CHECK(!dw_oi_registro_di_adesso(ora - 41 * S, ora, 40 * S, 0) && !dw_oi_registro_di_adesso(ora - 90 * MIN, ora, 40 * S, 0));
	CHECK(!dw_oi_registro_di_adesso(ora + S, ora, 40 * S, 0));
	/* data non letta, anche con tutto il margine che si vuole */
	CHECK(!dw_oi_registro_di_adesso(0, ora, 40 * S, 0) && !dw_oi_registro_di_adesso(0, ora, ora, ora));
	/* dwboot_check: 15 minuti */
	CHECK(dw_oi_registro_di_adesso(ora - 14 * MIN, ora, 40 * S, 15 * MIN) && dw_oi_registro_di_adesso(ora + 14 * MIN, ora, 0, 15 * MIN));
	CHECK(!dw_oi_registro_di_adesso(ora - 16 * MIN, ora, 40 * S, 15 * MIN) && !dw_oi_registro_di_adesso(ora + 16 * MIN, ora, 0, 15 * MIN));

	/* "visto" = di adesso e con la riga giusta. Il testo da solo non basta: il registro intero del dwboot nuovo di
	 * un'accensione prima, con Dreamware aperto a mano dopo, non ha nessun istante nel futuro */
	static const struct {
		const char *t;
		uint64_t data; /* s fa */
		bool visto;
	} R[] = {
		{"[12,3 s] dwboot 16: partito, apertura attiva\n[25,0 s] sorveglianza attiva (x)\n", 15, true},
		{"[12,3 s] dwboot 16: partito, apertura attiva\n[25,0 s] sorveglianza attiva (x)\n", 300, false},
		{"[12,3 s] dwboot 15: partito, apertura attiva\n[25,0 s] sorveglianza attiva (x)\n", 15, false},
		{"[12,3 s] dwboot 16: partito, apertura attiva\n[20,0 s] apertura di Dreamware: 0x00000000\n", 20, false},
		{"[12,3 s] dwboot 16: partito, apertura attiva\n[25,0 s] sorveglianza attiva (x)\n[30,0 s] troppe: mi fermo\n", 10, false},
	};
	for (size_t i = 0; i < DW_ARRAY_LEN(R); i++) {
		dw_oi_dwboot s;
		bool testo = dw_oi_dwboot_stato(R[i].t, strlen(R[i].t), 40 * S, &s) && dw_oi_dwboot_sorveglia(&s, 16, 0);
		CHECK((testo && dw_oi_registro_di_adesso(ora - R[i].data * S, ora, 40 * S, 0)) == R[i].visto);
		CHECK(i != 1 || testo);
	}
}

TEST(test_oi_decidi_avvio)
{
	giornale_di_prova(&GA);
	GA.fermo = false;
	GA.riprese = GA.avvii = 0;
#define DEC(serie, prova, rich) dw_oi_decidi_avvio(&GA, false, false, serie, false, prova, rich, NULL, false)
	/* nessun giornale, illeggibile, L */
	CHECK(dw_oi_decidi_avvio(NULL, false, false, 2, false, true, false, NULL, false).azione == DW_OI_A_PULISCI);
	dw_oi_avvio d = dw_oi_decidi_avvio(NULL, true, true, 2, false, true, false, NULL, false);
	CHECK(d.azione == DW_OI_A_ILLEGGIBILE && d.finestra);
	CHECK(!dw_oi_decidi_avvio(NULL, true, false, 2, false, true, false, NULL, false).finestra);
	for (int f = 0; f < DW_OI_FASI; f++) {
		GA.fase = (dw_oi_fase)f;
		CHECK(dw_oi_decidi_avvio(&GA, false, false, 2, true, true, true, NULL, false).azione == DW_OI_A_NIENTE);
		CHECK(DEC(9, true, false).azione == DW_OI_A_SCARTA); /* un'altra serie: sempre scarto */
	}
	CHECK(dw_oi_decidi_avvio(NULL, true, true, 2, true, true, true, NULL, false).azione == DW_OI_A_NIENTE);
	GA.fase = DW_OI_PREPARATO;
	CHECK(DEC(2, false, false).azione == DW_OI_A_ANNULLA && DEC(2, false, false).causa == DW_OI_CAUSA_INTERROTTO);
	CHECK(DEC(2, false, true).causa == DW_OI_CAUSA_NON_PARTE);
	CHECK(DEC(5, false, false).azione == DW_OI_A_SCARTA);
	/* INSTALLA: eboot.bin vecchio o nuovo */
	GA.fase = DW_OI_INSTALLA;
	for (uint32_t s = 2; s <= 5; s += 3) {
		static const struct {
			uint32_t riprese;
			dw_oi_avvio_azione a;
			dw_oi_modo m;
		} R[] = {{0, DW_OI_A_PASSA, DW_OI_MODO_INSTALLA},
		         {1, DW_OI_A_PASSA, DW_OI_MODO_INSTALLA},
		         {2, DW_OI_A_PASSA, DW_OI_MODO_RIPRISTINA},
		         {3, DW_OI_A_FERMA, DW_OI_MODO_MENU},
		         {9, DW_OI_A_FERMA, DW_OI_MODO_MENU}};
		for (size_t i = 0; i < DW_ARRAY_LEN(R); i++) {
			GA.riprese = R[i].riprese;
			d = DEC(s, true, false);
			CHECK(d.azione == R[i].a && d.modo == R[i].m && d.finestra == (R[i].a == DW_OI_A_FERMA));
			if (d.azione == DW_OI_A_PASSA)
				CHECK(d.riprese == R[i].riprese + 1);
		}
	}
	GA.riprese = 2;
	CHECK(DEC(2, true, false).causa == DW_OI_CAUSA_RIPRESA);
	GA.riprese = 0;
	GA.fermo = true;
	CHECK(DEC(2, true, false).azione == DW_OI_A_FINESTRA && DEC(2, true, false).finestra);
	GA.fermo = false;
	GA.fase = DW_OI_RIPRISTINO;
	CHECK(DEC(2, true, false).azione == DW_OI_A_PASSA && DEC(5, true, false).modo == DW_OI_MODO_INSTALLA);
	GA.riprese = 2;
	CHECK(DEC(2, true, false).azione == DW_OI_A_FERMA);
	GA.riprese = 0;
	/* PROVA */
	GA.fase = DW_OI_PROVA;
	CHECK(DEC(2, true, false).azione == DW_OI_A_SCARTA);
	CHECK(DEC(5, false, false).azione == DW_OI_A_CONFERMA);
	CHECK(DEC(5, true, false).azione == DW_OI_A_PROVA && DEC(5, true, false).avvii == 1);
	GA.avvii = 1;
	CHECK(DEC(5, true, false).avvii == 2);
	GA.avvii = 2;
	d = DEC(5, true, false);
	CHECK(d.azione == DW_OI_A_PASSA && d.modo == DW_OI_MODO_RIPRISTINA && d.causa == DW_OI_CAUSA_AVVII && d.riprese == 1);
	GA.riprese = 2; /* ritorno chiesto due volte e mai partito: non si insiste */
	CHECK(DEC(5, true, false).azione == DW_OI_A_PROVA && DEC(5, true, false).avvii == 3);
	GA.riprese = GA.avvii = 0;
	GA.fase = DW_OI_OK;
	CHECK(DEC(5, false, false).azione == DW_OI_A_NIENTE && DEC(5, true, false).azione == DW_OI_A_TOGLI_IN_PROVA);
	CHECK(DEC(2, false, false).azione == DW_OI_A_SCARTA);
	GA.fase = DW_OI_RIPRISTINATO;
	CHECK(DEC(2, false, false).azione == DW_OI_A_CHIUDI && DEC(5, false, false).azione == DW_OI_A_SCARTA);
	GA.fase = DW_OI_ANNULLATO;
	CHECK(DEC(2, false, false).azione == DW_OI_A_CHIUDI && DEC(5, false, false).azione == DW_OI_A_SCARTA);
#undef DEC
	/* scaricamento e stato bloccati (R8) */
	CHECK(dw_oi_scarico_libero(NULL, false) && !dw_oi_scarico_libero(NULL, true));
	for (int f = 0; f < DW_OI_FASI; f++) {
		GA.fase = (dw_oi_fase)f;
		CHECK(dw_oi_scarico_libero(&GA, false) == (f == DW_OI_OK) && !dw_oi_scarico_libero(&GA, true));
		CHECK(dw_oi_interrotto(&GA) == (f == DW_OI_INSTALLA || f == DW_OI_RIPRISTINO));
		/* i plugin si provano da PROVA a OK */
		CHECK(dw_oi_riavvio_dopo_ritorno(&GA) && dw_oi_plugin_da_provare(&GA) == (f == DW_OI_PROVA || f == DW_OI_OK));
		CHECK(dw_oi_plugin_da_vedere(&GA) == (f == DW_OI_PROVA));
	}
	CHECK(!dw_oi_interrotto(NULL));
	/* messaggi di chiusura */
	static const struct {
		dw_oi_fase f;
		dw_oi_causa c;
		dw_oi_messaggio m;
	} M[] = {{DW_OI_ANNULLATO, DW_OI_CAUSA_INTERROTTO, DW_OI_M_INTERROTTO},
	         {DW_OI_ANNULLATO, DW_OI_CAUSA_NON_PARTE, DW_OI_M_NON_RIUSCITO},
	         {DW_OI_ANNULLATO, DW_OI_CAUSA_INCOERENTE, DW_OI_M_NON_RIUSCITO},
	         {DW_OI_ANNULLATO, DW_OI_CAUSA_RIFIUTO, DW_OI_M_NON_VALIDO},
	         {DW_OI_RIPRISTINATO, DW_OI_CAUSA_DWBOOT, DW_OI_M_TORNATO_GUASTO},
	         {DW_OI_RIPRISTINATO, DW_OI_CAUSA_AVVII, DW_OI_M_TORNATO_GUASTO},
	         {DW_OI_RIPRISTINATO, DW_OI_CAUSA_PLUGIN, DW_OI_M_TORNATO_GUASTO},
	         {DW_OI_RIPRISTINATO, DW_OI_CAUSA_ALTRA, DW_OI_M_TORNATO_GUASTO}, /* "plugin" letta da una versione vecchia */
	         {DW_OI_RIPRISTINATO, DW_OI_CAUSA_MANO, DW_OI_M_TORNATO_MANO},
	         {DW_OI_RIPRISTINATO, DW_OI_CAUSA_CONTROLLO, DW_OI_M_RIMASTO},
	         {DW_OI_RIPRISTINATO, DW_OI_CAUSA_RIPRESA, DW_OI_M_RIMASTO},
	         {DW_OI_PROVA, DW_OI_CAUSA_MANO, DW_OI_M_NESSUNO}};
	for (size_t i = 0; i < DW_ARRAY_LEN(M); i++) {
		GA.fase = M[i].f;
		GA.causa = M[i].c;
		CHECK(dw_oi_messaggio_chiusura(&GA) == M[i].m);
	}
	decidi_plugin();
	registro_di_adesso();
	dati_nuovi();
}

TEST(test_oi_decidi_aggiorna)
{
	/* righe: fase; colonne: dwboot, installa, ripristina */
	enum { AV = DW_OI_G_AVANTI, IN = DW_OI_G_INDIETRO, SG = DW_OI_G_SOLO_SEGNI, RF = DW_OI_G_RIFIUTA };
	static const int T6[DW_OI_FASI][3] = {
		[DW_OI_PREPARATO] = {SG, AV, SG},    [DW_OI_INSTALLA] = {IN, AV, IN},     [DW_OI_PROVA] = {IN, RF, IN},
		[DW_OI_OK] = {SG, RF, IN},           [DW_OI_RIPRISTINO] = {IN, IN, IN},   [DW_OI_RIPRISTINATO] = {SG, RF, SG},
		[DW_OI_ANNULLATO] = {SG, RF, SG},
	};
	static const dw_oi_da R[3] = {DW_OI_R_DWBOOT, DW_OI_R_INSTALLA, DW_OI_R_RIPRISTINA};
	giornale_di_prova(&GA);
	for (int f = 0; f < DW_OI_FASI; f++) {
		GA.fase = (dw_oi_fase)f;
		for (int k = 0; k < 3; k++) {
			CHECK((int)dw_oi_decidi_aggiorna(&GA, false, false, R[k], false) == T6[f][k]);
			CHECK(dw_oi_decidi_aggiorna(&GA, false, false, R[k], true) == DW_OI_G_MENU); /* L */
		}
		CHECK(dw_oi_decidi_aggiorna(&GA, false, false, DW_OI_R_MENU, false) == DW_OI_G_MENU);
		CHECK(dw_oi_decidi_aggiorna(&GA, false, false, DW_OI_R_NESSUNA, false) == DW_OI_G_MENU);
	}
	CHECK(dw_oi_decidi_aggiorna(NULL, false, false, DW_OI_R_DWBOOT, false) == DW_OI_G_SOLO_SEGNI);
	CHECK(dw_oi_decidi_aggiorna(NULL, false, false, DW_OI_R_INSTALLA, false) == DW_OI_G_RIFIUTA);
	CHECK(dw_oi_decidi_aggiorna(NULL, true, true, DW_OI_R_INSTALLA, false) == DW_OI_G_RIFIUTA); /* mai avanti */
	CHECK(dw_oi_decidi_aggiorna(NULL, true, true, DW_OI_R_DWBOOT, false) == DW_OI_G_INDIETRO_ELENCO);
	CHECK(dw_oi_decidi_aggiorna(NULL, true, true, DW_OI_R_RIPRISTINA, false) == DW_OI_G_INDIETRO_ELENCO);
	CHECK(dw_oi_decidi_aggiorna(NULL, true, false, DW_OI_R_DWBOOT, false) == DW_OI_G_SOLO_SEGNI);
}

/* "Ripristina la versione precedente" e le scelte del menu */
TEST(test_oi_menu)
{
	char v[8];
	prog f;
	prepara_disco(&CASI[2], false);
	CHECK(installa() == P_PASSA);
	CHECK(!dw_oi_precedente(&F, &C, &G, false, v, sizeof(v)) && !v[0]); /* PREPARATO: Dreamware è già N */
	CHECK(gira(P_PASSA, &f) == 1);
	programma_parte();
	CHECK(dw_oi_giornale_carica(&F, &C, &G) == 1 && G.fase == DW_OI_OK);
	CHECK(dw_oi_precedente(&F, &C, &G, false, v, sizeof(v)) && strcmp(v, "0.2") == 0);
	metti(APP_D "/versione.txt", "versione=0.9\nserie=9\nformato_dati=1\n");
	CHECK(!dw_oi_precedente(&F, &C, &G, false, v, sizeof(v))); /* VPK a mano */
	nodo_togli(nodo_cerca(APP_D "/versione.txt"));
	CHECK(!dw_oi_precedente(&F, &C, &G, false, v, sizeof(v)));
	G.fase = DW_OI_INSTALLA;
	CHECK(dw_oi_precedente(&F, &C, &G, false, v, sizeof(v))); /* a metà può mancare */
	nodo_togli(nodo_cerca(PREC "/dreamware/eboot.bin"));
	CHECK(dw_oi_precedente(&F, &C, &G, false, v, sizeof(v))); /* guarda solo le dimensioni: decide il giro a secco */
	metti(APP_D "/eboot.bin", "un'altra lunghezza");
	CHECK(!dw_oi_precedente(&F, &C, &G, false, v, sizeof(v)));
	CHECK(!dw_oi_precedente(&F, &C, NULL, false, v, sizeof(v)));
	/* "Apri Dreamware" a giornale interrotto: fermo=1; Ripristina poi lo toglie */
	prepara_disco(&CASI[2], false);
	CHECK(installa() == P_PASSA);
	CHECK(agg_muore(8, DW_OI_R_NESSUNA) == SALTO_CRASH);
	CHECK(fase(DW_OI_INSTALLA) && dw_oi_ferma(&F, &C, &G) && G.fermo);
	CHECK(client() == P_FERMO && g_finestra);
	gira(aggiornamento(DW_OI_R_RIPRISTINA), &f);
	CHECK(f == P_FERMO && finale() == 'N' && g_messaggio == DW_OI_M_TORNATO_MANO);
	/* in OK "Apri Dreamware" non cambia niente */
	prepara_disco(&CASI[1], false);
	gira(installa(), &f);
	programma_parte();
	CHECK(dw_oi_giornale_carica(&F, &C, &G) == 1);
	unsigned mut = g_mut;
	CHECK(dw_oi_ferma(&F, &C, &G) && !G.fermo && g_mut == mut);
	violazioni();
}

/* ------------------------------------------------------------ dwboot */

/* Modello di dwboot 15: dw_ota_attesa, dw_riaperture_prima, dw_assenze e dw_riapri sono quelle vere
 * (plugins/dwboot/dwboot_ota.h); il resto è una copia APPROSSIMATA di watch_loop in plugins/dwboot/main.c (righe
 * 675-678, 832 e 920-996): un controllo al secondo, niente aperture perse né messaggi di Sony lasciati su (l'utente
 * preme OK 2 s dopo il crash). Gli effetti dei programmi sul disco valgono tutti alla loro apertura. */
typedef struct {
	bool aperto;
	unsigned da, dura; /* secondi dall'apertura e quanto resta aperto (0 = sempre) */
	int poi;           /* alla fine: 0 uscita, 1 crash */
	prog esce;
} proc_finto;

typedef struct {
	unsigned aperture_agg, riaperture_dw, sopra; /* sopra: Dreamware aperto con DRMW00002 viva (mai) */
	bool ripristino, fermo, stabile;
} esito_dwboot;

/* scenario: come si comporta il client N+1 e la DRMW00002 */
typedef struct {
	int crash_dopo;     /* s: il client N+1 va in crash dopo ... (0 = no) */
	bool prima;         /* ... prima di dwo_avvio (guasto modo=prima): il giornale non si muove */
	unsigned agg_muore; /* operazione K a cui la DRMW00002 muore sempre (0 = mai) */
	unsigned relaunches;
} scenario;

static void apri_client(proc_finto *dw, const scenario *s)
{
	int serie = serie_eboot(APP_D);
	if (!serie)
		return; /* apertura accettata senza processo (o rifiutata): resta chiuso */
	dw->aperto = true;
	dw->da = 0;
	dw->poi = 0;
	dw->dura = 0;
	dw->esce = P_FERMO;
	if (serie == SERIE_N && s->crash_dopo) {
		dw->dura = (unsigned)s->crash_dopo;
		dw->poi = 1;
		if (s->prima)
			return;
		g_conferma = s->crash_dopo > 90;
	}
	prog p = client();
	g_conferma = true;
	if (p == P_PASSA) { /* il passaggio aspetta almeno 3 s */
		dw->dura = 3;
		dw->poi = 0;
	}
	dw->esce = p;
}

static void apri_agg(proc_finto *ag, const scenario *s)
{
	ag->aperto = true;
	ag->da = 0;
	ag->poi = 0;
	ag->dura = 4;
	if (agg_muore(s->agg_muore, DW_OI_R_NESSUNA) == 0) {
		ag->esce = g_fin;
		if (ag->esce == P_MENU)
			ag->dura = 0;
	} else {
		ag->poi = 1;
		ag->esce = P_FERMO;
	}
}

static esito_dwboot modello(const scenario *s, unsigned secondi)
{
	esito_dwboot e;
	memset(&e, 0, sizeof(e));
	proc_finto dw, ag;
	memset(&dw, 0, sizeof(dw));
	memset(&ag, 0, sizeof(ag));
	unsigned relaunches = s->relaunches, up = 0, upd_absent = 1000, upd_chiusa = 0, hold = 0, gone = 0;
	int absent = 0;
	bool was = true, crash_pend = false, upd_seen = false, rollback_done = false, crash_su = false;
	unsigned ok_tra = 0, sei_minuti = 0;
	bool segno = false;
	unsigned segno_eta = 0;
	apri_client(&dw, s);
	for (unsigned t = 0; t < secondi; t++) {
		/* i programmi */
		if (crash_su && --ok_tra == 0)
			crash_su = false; /* l'utente preme OK */
		if (dw.aperto && dw.dura && ++dw.da >= dw.dura) {
			dw.aperto = false;
			if (dw.poi == 1) {
				crash_su = true;
				ok_tra = 2;
				crash_pend = true;
				relaunches++;
				was = true;
			} else if (dw.esce == P_PASSA) {
				segno = true;
				segno_eta = 0;
				apri_agg(&ag, s);
				e.aperture_agg++;
			}
		}
		if (ag.aperto && ag.dura && ++ag.da >= ag.dura) {
			ag.aperto = false;
			if (ag.poi == 0) {
				segno = false;
				if (ag.esce == P_RIAVVIA) { /* riavvio: dwboot riparte da zero */
					relaunches = 0;
					rollback_done = false;
					was = true;
					absent = 0;
					gone = 0;
					upd_absent = 1000;
					upd_chiusa = 0;
					upd_seen = false;
				}
				apri_client(&dw, s);
			}
		}
		segno_eta += segno ? 1u : 0u;
		/* dwboot */
		int st_dw = dw.aperto || crash_su ? DW_APP_VIVA : DW_APP_CHIUSA;
		int st_ag = ag.aperto ? DW_APP_VIVA : DW_APP_CHIUSA;
		if (dw.aperto && ag.aperto)
			e.sopra++;
		absent = dw_assenze(absent, st_dw);
		if (dw.aperto) {
			was = true;
			crash_pend = false;
			if (++up >= 60)
				relaunches = 0;
		} else {
			up = 0;
		}
		upd_absent = st_ag == DW_APP_VIVA ? 0 : upd_absent < 1000 ? upd_absent + 1 : 1000;
		upd_chiusa = st_ag == DW_APP_CHIUSA ? upd_chiusa + 1 : 0;
		if (st_dw == DW_APP_VIVA) {
			gone = 0;
			upd_seen = false;
		} else {
			gone++;
			upd_seen = upd_seen || st_ag == DW_APP_VIVA;
		}
		if (st_ag == DW_APP_VIVA)
			hold = 0;
		else if (hold)
			hold--;
		sei_minuti = dw.aperto && !dw.dura ? sei_minuti + 1 : 0;
		if (sei_minuti > 100 || (ag.aperto && !ag.dura)) {
			e.stabile = true;
			return e;
		}
		if (e.fermo || !was || !dw_riapri(absent))
			continue;
		int att = dw_ota_attesa(st_ag, upd_absent, upd_chiusa, hold, segno && segno_eta < 120, upd_seen, gone);
		if (att == DW_OTA_ATTESA_SI) {
			absent = 0;
			continue;
		}
		unsigned prima = dw_riaperture_prima(relaunches, crash_pend);
		if (prima >= DW_RIAPERTURE_MAX) {
			if (c_e(IN_PROVA) && !rollback_done && serie_eboot(APP_A)) {
				metti(RIPRISTINA, "dwboot\ns=1\n");
				rollback_done = true;
				e.ripristino = true;
				relaunches = 0;
				absent = 0;
				crash_pend = false;
				hold = DW_RIPRISTINO_ATTESA_SCANS;
				upd_seen = false;
				upd_chiusa = 0;
				apri_agg(&ag, s);
				e.aperture_agg++;
				continue;
			}
			e.fermo = true; /* "mi fermo" */
			return e;
		}
		e.riaperture_dw++;
		apri_client(&dw, s);
		if (!crash_pend)
			relaunches++;
		crash_pend = false;
		was = dw.aperto; /* non comparso: niente altre aperture (bolla) */
		if (!dw.aperto)
			return e;
	}
	return e;
}

/* ------------------------------------------------------------ la console intera (tappa 5) */

/* Modello a sequenze di piano_tappa5.md (5.2, 5.3, 6 e 7): accensioni con e senza L, plugin in memoria fino al riavvio,
 * registro di dwboot con la sua data, dwps.pending, boot_fail, menu e partite. Decisioni, conti, file e "visto" sono
 * quelli veri; qui sono rifatte solo le mosse del client (ps_plugin_load, play, dwo_passo_menu), com'è scritto nel
 * contratto di dw/ota_installa.h, e quello che fa dwboot all'accensione. */

typedef enum {
	GU_SANO = 0,
	GU_BLOCCA,   /* dwps: il caricamento non torna */
	GU_INATTIVO, /* dwps: caricato, ma il bit non arriva mai */
	GU_PARTITA,  /* dwps o dwboot: la PSVITA si blocca in partita */
	GU_MENU,     /* dwps o dwboot: la PSVITA si blocca circa un minuto dopo l'apertura, anche in partita */
	GU_MUTO,     /* dwboot: non parte e non scrive il registro */
	GU_CADE,     /* dwboot: la shell cade pochi secondi dopo aver aperto Dreamware */
	GU_SUBITO,   /* dwboot: la shell cade prima di aprirlo, finché dwboot prova ad aprire */
} guasto_plugin;

#define SEC 1000000ull
#define NUMERO_V 15 /* numeri di dwboot, vecchio e nuovo */
#define NUMERO_N 16

typedef struct {
	/* la versione nuova e quello che va storto */
	guasto_plugin dwps_n, dwboot_n;
	unsigned cade_k;        /* GU_CADE durante un passaggio: DRMW00002 muore dopo questa operazione, 0 = non parte */
	unsigned riavvii_persi; /* i prossimi riavvii chiesti da DRMW00002 che non partono */
	bool l_riavvio;         /* L tenuto al prossimo riavvio */
	bool l_passaggio;       /* L nei 3 s grigi del prossimo passaggio */
	/* la PSVITA */
	enum { SPENTA = 0, ACCESA, NEL_MENU } stato;
	uint64_t ora, accesa_da;
	int dwps, dwboot;       /* serie dei plugin in memoria, 0 = nessuno */
	bool cadra;             /* GU_CADE, in questa accensione */
	int boot_fail;
	char registro[192];     /* dwboot.log */
	uint64_t registro_data;
	/* variabili del client */
	bool prova, da_provare, detto;
	/* cosa si è visto */
	unsigned riavvii, passaggi, blocchi;
	bool l_usato;
	char detti[24]; /* A "aggiornato", R "riavvia", F finestra "Aggiornamento non finito" */
} console;
static console PS;

/* serie del plugin installato, 0 se manca; se l'aggiornamento non lo cambia è sempre quello vecchio */
static int plugin_scheda(const char *nome)
{
	char p[64];
	snprintf(p, sizeof(p), APP_D "/%s", nome);
	int i = nodo_cerca(p);
	for (int k = 0; k < g_caso->n && i >= 0; k++)
		if (strcmp(g_caso->r[k].nome, nome) == 0 && g_caso->r[k].tipo == UGUALE)
			return SERIE_V;
	return i < 0 ? 0 : atoi(strstr(g_blob[D.f[i].b].d, "serie ") + 6);
}

static void accendi(bool l)
{
	PS.ora += 60 * SEC;
	PS.accesa_da = PS.ora;
	PS.ora += 90 * SEC;
	PS.stato = ACCESA;
	PS.dwps = 0;
	PS.cadra = false;
	const unsigned blocchi = PS.blocchi;
	PS.dwboot = l ? 0 : plugin_scheda(DW_OI_DWBOOT);
	const bool nuovo = PS.dwboot == SERIE_N;
	if (nuovo && PS.dwboot_n == GU_MUTO)
		PS.dwboot = 0;
	if (!PS.dwboot)
		return; /* LiveArea: Dreamware lo apre l'utente, e il registro resta quello di prima */
	const bool apre = PS.boot_fail < 3 && serie_eboot(APP_D);
	const bool subito = apre && nuovo && PS.dwboot_n == GU_SUBITO;
	snprintf(PS.registro, sizeof(PS.registro), "[12,0 s] dwboot %d: partito, apertura attiva\n%s",
	         nuovo ? NUMERO_N : NUMERO_V,
	         subito ? "" : apre ? "[25,0 s] sorveglianza attiva (x)\n" : "[13,0 s] contatore boot_fail >= 3: " DW_RIGA_RINUNCIA "\n");
	PS.registro_data = PS.accesa_da + (apre ? 25 : 13) * SEC;
	PS.boot_fail += apre ? 1 : 0;
	PS.cadra = apre && nuovo && PS.dwboot_n == GU_CADE;
	if (subito) { /* dwboot 16 ha già alzato boot_fail (dw_conta_prima): la 15 no, e non si sarebbe mai fermata */
		PS.blocchi = blocchi + 1;
		PS.stato = SPENTA;
	}
}

/* dwo_avvio: boot_fail a 3 e dwboot non è partito, o ha rinunciato */
static bool dwboot_fermo(void)
{
	dw_oi_dwboot s;
	const uint64_t acceso = PS.ora - PS.accesa_da;
	return PS.boot_fail >= DW_BOOT_FAIL_MAX &&
	       (!dw_oi_registro_di_adesso(PS.registro_data, PS.ora, acceso, 0) ||
	        !dw_oi_dwboot_stato(PS.registro, strlen(PS.registro), acceso, &s) || s.rinuncia);
}

static bool visti(void)
{
	dw_oi_dwboot s;
	const uint64_t acceso = PS.ora - PS.accesa_da;
	if (dw_oi_cambia(&G, DW_OI_DWPS) && PS.dwps != SERIE_N)
		return false;
	return !dw_oi_cambia(&G, DW_OI_DWBOOT) ||
	       (dw_oi_dwboot_stato(PS.registro, strlen(PS.registro), acceso, &s) && dw_oi_dwboot_sorveglia(&s, NUMERO_N, 0) &&
	        dw_oi_registro_di_adesso(PS.registro_data, PS.ora, acceso, 0));
}

static bool rileggi(void)
{
	programma_parte();
	return dw_oi_giornale_carica(&F, &C, &G) == 1;
}

static void conti(uint32_t avvii, uint32_t partite, bool ok)
{
	const dw_oi_conti k = {avvii, partite, ok};
	CHECK(dw_oi_client_conti(&F, &C, &G, &k));
}

/* ps_plugin_load: false = la PSVITA si è bloccata */
static bool carica_dwps(void)
{
	int i = nodo_cerca(APP_D "/dwps.skprx");
	if (PS.dwps || i < 0 || dw_oi_dwps_pending_di(g_pending, blob_sha(D.f[i].b)))
		return true; /* già attivo (anche quello vecchio), o saltato */
	dw_oi_dwps_pending_testo(blob_sha(D.f[i].b), g_pending);
	const int serie = plugin_scheda(DW_OI_DWPS);
	if (serie == SERIE_N && PS.dwps_n == GU_BLOCCA)
		return false;
	if (serie != SERIE_N || PS.dwps_n != GU_INATTIVO)
		PS.dwps = serie;
	snprintf(g_pending, sizeof(g_pending), "fatto");
	return true;
}

/* DRMW00002 ha chiesto il riavvio; se non parte riapre Dreamware */
static void riavvia(void)
{
	if (PS.riavvii_persi) {
		PS.riavvii_persi--;
		return;
	}
	PS.riavvii++;
	accendi(PS.l_riavvio);
	PS.l_riavvio = false;
}

/* Dreamware si apre e arriva al menu, con i passaggi e i riavvii che servono. false = bloccata o spenta da sola. */
static bool apri(void)
{
	for (int giro = 0; giro < 12; giro++) {
		if (PS.stato == SPENTA)
			return false; /* GU_SUBITO dopo un riavvio chiesto da DRMW00002 */
		g_dwboot_fermo = dwboot_fermo();
		prog p = client();
		g_dwboot_fermo = false;
		PS.prova = g_ce.seguito == DW_OI_CL_PROVA;
		PS.da_provare = g_ce.plugin_da_provare;
		if (p == P_PASSA && PS.l_passaggio && (G.fase == DW_OI_PROVA || G.fase == DW_OI_OK)) {
			dw_oi_togli_verificato(&F, RICHIESTA); /* quello vero si ferma prima di scriverla */
			dw_oi_togli_verificato(&F, IN_CORSO);
			conti(0, G.partite, true);
			PS.prova = G.fase == DW_OI_PROVA;
			PS.da_provare = PS.l_passaggio = false;
			PS.l_usato = true;
			p = P_FERMO;
		}
		if (p == P_FERMO) {
			const bool bloccata = !carica_dwps();
			if (bloccata || PS.cadra) {
				PS.blocchi++;
				PS.stato = SPENTA;
				return false;
			}
			PS.stato = NEL_MENU;
			PS.detto = false;
			return true;
		}
		if (p == P_PASSA) {
			PS.passaggi++;
			if (PS.cadra && (PS.cade_k == 0 || agg_muore(PS.cade_k, DW_OI_R_NESSUNA) != 0)) {
				PS.blocchi++;
				PS.stato = SPENTA;
				return false;
			}
			p = PS.cadra ? g_fin : aggiornamento(DW_OI_R_NESSUNA);
			PS.cadra = false;
		} else { /* senza eboot.bin: la bolla, Continua */
			p = aggiornamento(DW_OI_R_INSTALLA);
		}
		if (p == P_RIAVVIA)
			riavvia();
		/* P_MENU, "Nessuna versione precedente": l'utente sceglie "Apri Dreamware" */
	}
	CHECK(!"Dreamware e DRMW00002 si passano la mano per sempre");
	return false;
}

static void uscita_voluta(void)
{
	PS.boot_fail = 0;
	if (PS.prova && rileggi() && (!dw_oi_plugin_da_vedere(&G) || visti()))
		conti(0, G.partite, G.partita_ok);
	PS.stato = SPENTA;
}

/* un plugin nuovo con questo guasto è in memoria? */
static bool guasto_in_memoria(guasto_plugin gu)
{
	return (PS.dwps == SERIE_N && PS.dwps_n == gu) || (PS.dwboot == SERIE_N && PS.dwboot_n == gu);
}

/* g = almeno un minuto di gioco, i = la PSVITA si spegne in partita, p = PS5 spenta */
static void partita(char e)
{
	bool contata = false, si = false;
	uint32_t avvii = 0, prima = 0;
	if ((PS.prova || PS.da_provare) && rileggi()) { /* dwo_prima_di_giocare */
		si = visti();
		contata = dw_oi_plugin_da_provare(&G);
		avvii = G.avvii;
		prima = G.partite;
		conti(dw_oi_plugin_da_vedere(&G) && !si ? G.avvii : 0, prima + (contata ? 1u : 0u), G.partita_ok);
	}
	PS.boot_fail = 0;
	PS.ora += 600 * SEC;
	const bool bloccata = e != 'p' && (guasto_in_memoria(GU_PARTITA) || guasto_in_memoria(GU_MENU));
	PS.blocchi += bloccata ? 1u : 0u;
	if (bloccata || e == 'i') {
		PS.stato = SPENTA;
		return;
	}
	if (contata && rileggi()) { /* dwo_dopo_partita */
		if (e == 'g' && (!dw_oi_cambia(&G, DW_OI_DWPS) || PS.dwps == SERIE_N))
			conti(G.avvii, 0, si);
		else
			conti(avvii, prima, false);
		PS.da_provare = dw_oi_plugin_da_provare(&G);
	}
}

/* Un gesto dell'utente; se la PSVITA è spenta prima la accende e apre Dreamware.
 * m = 90 s di menu, s = Spegni, c = si spegne da sola nel menu prima dei 90 s, g i p = partite, L = Spegni e riaccende
 * tenendo L, l = L nei 3 s grigi del prossimo passaggio */
static void gesto(char e)
{
	if (e == 'l') {
		PS.l_passaggio = true;
		return;
	}
	if (e == 'L') {
		if (PS.stato == NEL_MENU)
			uscita_voluta();
		accendi(true);
	} else if (PS.stato == SPENTA) {
		accendi(false);
		if (PS.stato == SPENTA)
			return;
	}
	if ((PS.stato != NEL_MENU && !apri()) || e == 'L')
		return;
	if (e == 's') {
		uscita_voluta();
	} else if (e == 'c') {
		PS.stato = SPENTA;
	} else if (e != 'm') {
		partita(e);
	} else if (guasto_in_memoria(GU_MENU)) {
		PS.blocchi++;
		PS.stato = SPENTA;
	} else {
		char d[2] = "";
		PS.boot_fail = 0;
		PS.ora += 95 * SEC;
		if (PS.prova && rileggi()) { /* dwo_passo_menu */
			if (!dw_oi_plugin_da_vedere(&G) || visti()) {
				d[0] = 'A';
				CHECK(dw_oi_client_conferma(&F, &C, &G));
				PS.prova = false;
				PS.da_provare = dw_oi_plugin_da_provare(&G);
			} else if (!PS.detto) {
				d[0] = G.avvii <= 1 ? 'R' : 'F';
				PS.detto = true;
			}
		}
		if (strlen(PS.detti) + 2 < sizeof(PS.detti))
			strcat(PS.detti, d);
	}
}

/* N = tutto com'era e chiuso, + = versione nuova in OK, P = ancora in PROVA, 0 = rotto. Lascia il giornale in G. */
static char esito_console(void)
{
	if (intera(DW_OTA_APP_DREAMWARE, SERIE_V) && intera(DW_OTA_APP_AGGIORNA, SERIE_V))
		return finale() == 'N' && !rileggi() ? 'N' : 0;
	if (!intera(DW_OTA_APP_DREAMWARE, SERIE_N) || !intera(DW_OTA_APP_AGGIORNA, SERIE_N) || !rileggi())
		return 0;
	return G.fase == DW_OI_OK ? '+' : G.fase == DW_OI_PROVA ? 'P' : 0;
}

/* cosa va storto oltre ai plugin */
enum { X_NIENTE = 0, X_L_RIAVVIO = 1, X_INSTALLA_PERSO = 2, X_RITORNO_PERSO = 4, X_ROVINATA = 8, X_AGG_ROTTO = 16 };

/* la 0.2 accesa con i suoi plugin, poi l'aggiornamento fino al riavvio: Dreamware N+1 è da aprire */
static void console_installa(int ci, guasto_plugin dwps, guasto_plugin dwboot, int x)
{
	prepara_disco(&CASI[ci], false);
	memset(&PS, 0, sizeof(PS));
	PS.dwps_n = dwps;
	PS.dwboot_n = dwboot;
	PS.ora = 63900000000ull * SEC;
	accendi(false);
	PS.boot_fail = 0;
	PS.dwps = SERIE_V;
	snprintf(g_pending, sizeof(g_pending), "fatto");
	g_conferma = g_agg_rotto = false;
	g_messaggio = DW_OI_M_NESSUNO;
	CHECK(installa() == P_PASSA && aggiornamento(DW_OI_R_NESSUNA) == P_RIAVVIA);
	PS.l_riavvio = x & X_L_RIAVVIO;
	PS.riavvii_persi = x & X_INSTALLA_PERSO ? 1 : 0;
	riavvia();
	PS.riavvii_persi = x & X_RITORNO_PERSO ? 1 : 0;
	if (x & X_ROVINATA)
		metti(PREC "/dreamware/eboot.bin", "rovinata");
	g_agg_rotto = x & X_AGG_ROTTO;
}

/* Le righe della sezione 6 e dei flussi 5.2-5.5, una per una. */
static void console_scene(void)
{
	static const struct {
		const char *cosa;
		int ci;
		guasto_plugin dwps, dwboot;
		int x;
		const char *gesti;
		char fine;
		bool ok; /* partita_ok (con fine = + o P) */
		unsigned riavvii, passaggi, blocchi;
		const char *detti;
		dw_oi_messaggio msg;
	} SC[] = {
		/* dwps non torna dal caricamento: alla riapertura si torna indietro, senza ricaricarlo */
		{"dwps blocca", C_DUE, GU_BLOCCA, GU_SANO, 0, "mm", 'N', 0, 2, 1, 1, "", DW_OI_M_TORNATO_GUASTO},
		{"dwps blocca", C_DWPS, GU_BLOCCA, GU_SANO, 0, "mmgmsgm", 'N', 0, 2, 1, 1, "", DW_OI_M_TORNATO_GUASTO},
		{"dwps blocca, riavvio del ritorno perso", C_DWPS, GU_BLOCCA, GU_SANO, X_RITORNO_PERSO, "mmg", 'N', 0, 1, 1, 1, "",
		 DW_OI_M_TORNATO_GUASTO},
		/* dwps inattivo: riavvia, finestra, ritorno; giocare con Start+Select non lo fa valere */
		{"dwps inattivo", C_DUE, GU_INATTIVO, GU_SANO, 0, "m", 'P', 0, 1, 0, 0, "R", DW_OI_M_NESSUNO},
		{"dwps inattivo", C_DUE, GU_INATTIVO, GU_SANO, 0, "msmsm", 'N', 0, 2, 1, 0, "RF", DW_OI_M_TORNATO_GUASTO},
		{"dwps inattivo, si gioca", C_DWPS, GU_INATTIVO, GU_SANO, 0, "mgsmgpsm", 'N', 0, 2, 1, 0, "RF", DW_OI_M_TORNATO_GUASTO},
		/* due partite bloccate, prima e dopo i 90 s, anche con il solo dwboot */
		{"blocco in partita, dwps", C_DUE, GU_PARTITA, GU_SANO, 0, "ggm", 'N', 0, 2, 1, 2, "", DW_OI_M_TORNATO_GUASTO},
		{"blocco in partita, dwps, in OK", C_DWPS, GU_PARTITA, GU_SANO, 0, "mgmgm", 'N', 0, 2, 1, 2, "A", DW_OI_M_TORNATO_GUASTO},
		{"blocco in partita, dwboot", C_DWBOOT, GU_SANO, GU_PARTITA, 0, "ggm", 'N', 0, 2, 1, 2, "", DW_OI_M_TORNATO_GUASTO},
		{"blocco in partita, dwboot, in OK", C_DWBOOT, GU_SANO, GU_PARTITA, 0, "mggm", 'N', 0, 2, 1, 2, "A",
		 DW_OI_M_TORNATO_GUASTO},
		/* una sola: la versione resta e si può ancora tornare indietro da soli */
		{"una partita bloccata", C_DUE, GU_PARTITA, GU_SANO, 0, "mgm", '+', 0, 1, 0, 1, "A", DW_OI_M_NESSUNO},
		/* blocco nel menu prima dei 90 s: lo contano gli avvii, e un tentativo di collegarsi che non riesce non li azzera */
		{"blocco nel menu, dwps", C_DWPS, GU_MENU, GU_SANO, 0, "mmm", 'N', 0, 2, 1, 2, "", DW_OI_M_TORNATO_GUASTO},
		{"blocco nel menu, dwps, PS5 spenta", C_DUE, GU_MENU, GU_SANO, 0, "pmpmpm", 'N', 0, 2, 1, 2, "", DW_OI_M_TORNATO_GUASTO},
		{"blocco nel menu, dwboot, PS5 spenta", C_DWBOOT, GU_SANO, GU_MENU, 0, "pmppmpm", 'N', 0, 2, 1, 2, "",
		 DW_OI_M_TORNATO_GUASTO},
		/* PS5 spenta: non conta né come buona né come interrotta */
		{"PS5 spenta", C_DUE, GU_SANO, GU_SANO, 0, "mpppppm", '+', 0, 1, 0, 0, "A", DW_OI_M_NESSUNO},
		{"PS5 spenta prima dei 90 s", C_DUE, GU_SANO, GU_SANO, 0, "pppm", '+', 0, 1, 0, 0, "A", DW_OI_M_NESSUNO},
		{"PS5 spenta fra due interruzioni", C_DUE, GU_SANO, GU_SANO, 0, "mipppm", '+', 0, 1, 0, 0, "A", DW_OI_M_NESSUNO},
		{"PS5 spenta fra due interruzioni", C_DUE, GU_SANO, GU_SANO, 0, "mipppim", 'N', 0, 2, 1, 0, "A", DW_OI_M_TORNATO_GUASTO},
		/* partita buona: da lì in poi nessuna interruzione riporta indietro */
		{"partita buona, poi interruzioni", C_DUE, GU_SANO, GU_SANO, 0, "mgiiiiim", '+', 1, 1, 0, 0, "A", DW_OI_M_NESSUNO},
		{"partita buona prima dei 90 s", C_DUE, GU_SANO, GU_SANO, 0, "giiim", '+', 1, 1, 0, 0, "A", DW_OI_M_NESSUNO},
		{"partita buona dopo un'interruzione", C_DWPS, GU_SANO, GU_SANO, 0, "migiiim", '+', 1, 1, 0, 0, "A", DW_OI_M_NESSUNO},
		/* batteria finita in partita due volte, ma lontane: le partite buone in mezzo cancellano la prima anche se il dwboot
		 * nuovo non si è visto (L all'accensione, Dreamware riaperto dopo uno standby) e quindi resta da provare */
		{"due interruzioni lontane", C_DUE, GU_SANO, GU_SANO, 0, "miLgggim", '+', 0, 1, 0, 0, "A", DW_OI_M_NESSUNO},
		{"due interruzioni lontane", C_DWBOOT, GU_SANO, GU_SANO, 0, "iLggim", '+', 0, 1, 0, 0, "A", DW_OI_M_NESSUNO},
		/* dwboot muto: niente conferma nemmeno giocando, poi la versione di prima si apre da sola */
		{"dwboot muto", C_DWBOOT, GU_SANO, GU_MUTO, 0, "msmsm", 'N', 0, 2, 1, 0, "RF", DW_OI_M_TORNATO_GUASTO},
		{"dwboot muto, si gioca", C_DUE, GU_SANO, GU_MUTO, 0, "mgmsgmsm", 'N', 0, 2, 1, 0, "RF", DW_OI_M_TORNATO_GUASTO},
		/* la shell cade a ogni accensione prima di aprire Dreamware (la prima volta nel riavvio dell'installazione): alla quarta dwboot
		 * rinuncia, l'utente apre Dreamware dalla bolla e si torna indietro subito, non dopo altre tre cadute. Lo stesso accendendo
		 * prima con L */
		{"dwboot che fa cadere la shell", C_DWBOOT, GU_SANO, GU_SUBITO, 0, "mmm", 'N', 0, 2, 1, 3, "", DW_OI_M_TORNATO_GUASTO},
		{"dwboot che fa cadere la shell", C_DUE, GU_SANO, GU_SUBITO, 0, "mmmsmg", 'N', 0, 2, 1, 3, "", DW_OI_M_TORNATO_GUASTO},
		{"dwboot che fa cadere la shell, poi L", C_DWBOOT, GU_SANO, GU_SUBITO, 0, "mmLm", 'N', 0, 2, 1, 3, "", DW_OI_M_TORNATO_GUASTO},
		/* L alla prima accensione: dwboot non c'è, niente conferma; alla prima normale tutto a posto. Alla seconda il
		 * registro intero del dwboot nuovo c'è già, ma è di un'altra accensione */
		{"L alla prima accensione", C_DUE, GU_SANO, GU_SANO, X_L_RIAVVIO, "m", 'P', 0, 1, 0, 0, "R", DW_OI_M_NESSUNO},
		{"L alla prima accensione", C_DUE, GU_SANO, GU_SANO, X_L_RIAVVIO, "msmg", '+', 1, 1, 0, 0, "RA", DW_OI_M_NESSUNO},
		{"L alla seconda accensione", C_DUE, GU_SANO, GU_SANO, 0, "sLm", 'P', 0, 1, 0, 0, "R", DW_OI_M_NESSUNO},
		{"L alla seconda accensione", C_DWBOOT, GU_SANO, GU_SANO, 0, "sLmsm", '+', 0, 1, 0, 0, "RA", DW_OI_M_NESSUNO},
		/* una partita finita bene mentre il dwboot nuovo non girava non dice niente di lui */
		{"partita con L, dwboot che blocca", C_DWBOOT, GU_SANO, GU_PARTITA, 0, "mLgsggm", 'N', 0, 2, 1, 2, "A",
		 DW_OI_M_TORNATO_GUASTO},
		/* riavvio dell'installazione non partito: N+1 con i plugin vecchi in memoria, niente conferma */
		{"riavvio non partito", C_DUE, GU_SANO, GU_SANO, X_INSTALLA_PERSO, "mg", 'P', 0, 0, 0, 0, "R", DW_OI_M_NESSUNO},
		{"riavvio non partito", C_DWPS, GU_SANO, GU_SANO, X_INSTALLA_PERSO, "msm", '+', 0, 0, 0, 0, "RA", DW_OI_M_NESSUNO},
		{"riavvio non partito", C_DWBOOT, GU_SANO, GU_SANO, X_INSTALLA_PERSO, "msm", '+', 0, 0, 0, 0, "RA", DW_OI_M_NESSUNO},
		/* ritorno impossibile: la versione si tiene, e un dwps che blocca non si carica più */
		{"impossibile, dwps blocca", C_DUE, GU_BLOCCA, GU_SANO, X_ROVINATA, "mmgsgsgm", '+', 1, 1, 1, 1, "", DW_OI_M_SENZA_RITORNO},
		{"impossibile, dwps in partita", C_DUE, GU_PARTITA, GU_SANO, X_ROVINATA, "mggmgsgsgm", '+', 1, 1, 1, 2, "A",
		 DW_OI_M_NESSUNO},
		{"impossibile, dwps blocca nel menu", C_DUE, GU_MENU, GU_SANO, X_ROVINATA, "mmmgsgsm", '+', 1, 1, 1, 2, "",
		 DW_OI_M_SENZA_RITORNO},
		{"impossibile, dwps inattivo", C_DWPS, GU_INATTIVO, GU_SANO, X_ROVINATA, "msmsmsmsm", '+', 1, 1, 1, 0, "RF",
		 DW_OI_M_SENZA_RITORNO},
		{"impossibile, dwboot in partita", C_DWBOOT, GU_SANO, GU_PARTITA, X_ROVINATA, "mggmggm", '+', 1, 1, 1, 4, "A",
		 DW_OI_M_NESSUNO},
		/* DRMW00002 che non parte mai: due passaggi in ogni fase, poi si tiene la versione senza dwps */
		{"DRMW00002 rotta, in PROVA", C_DWPS, GU_BLOCCA, GU_SANO, X_AGG_ROTTO, "mmgsgm", '+', 1, 1, 2, 1, "A", DW_OI_M_NESSUNO},
		{"DRMW00002 rotta, dwps blocca nel menu", C_DWPS, GU_MENU, GU_SANO, X_AGG_ROTTO, "mmmgsgm", '+', 1, 1, 2, 2, "A",
		 DW_OI_M_NESSUNO},
		{"DRMW00002 rotta, in OK", C_DUE, GU_PARTITA, GU_SANO, X_AGG_ROTTO, "mggmgsgm", '+', 1, 1, 2, 2, "A", DW_OI_M_NESSUNO},
		/* L nei 3 s grigi: l'utente tiene la versione, nessun plugin chiede più il ritorno */
		{"L prima del passaggio, in OK", C_DUE, GU_PARTITA, GU_SANO, 0, "mgglmggggm", '+', 1, 1, 0, 6, "A", DW_OI_M_NESSUNO},
		{"L prima del passaggio, dwps blocca", C_DUE, GU_BLOCCA, GU_SANO, 0, "mlmgsgsm", '+', 1, 1, 0, 1, "A", DW_OI_M_NESSUNO},
		{"L prima del passaggio, avvii", C_DWPS, GU_INATTIVO, GU_SANO, 0, "msmslmsmsmsm", '+', 1, 1, 0, 0, "RFA", DW_OI_M_NESSUNO},
	};
	for (size_t i = 0; i < DW_ARRAY_LEN(SC); i++) {
		console_installa(SC[i].ci, SC[i].dwps, SC[i].dwboot, SC[i].x);
		for (const char *g = SC[i].gesti; *g; g++)
			gesto(*g);
		const char e = esito_console();
		const bool ok = e == SC[i].fine && (e == 'N' || G.partita_ok == SC[i].ok) && PS.riavvii == SC[i].riavvii &&
		                PS.passaggi == SC[i].passaggi && PS.blocchi == SC[i].blocchi && strcmp(PS.detti, SC[i].detti) == 0 &&
		                g_messaggio == SC[i].msg;
		CHECK(ok);
		if (!ok)
			fprintf(stderr, "  %s (%s, \"%s\"): fine %c, partita_ok %d, riavvii %u, passaggi %u, blocchi %u, detti \"%s\", messaggio %d\n",
			        SC[i].cosa, g_caso->nome, SC[i].gesti, e ? e : '0', e != 'N' && G.partita_ok, PS.riavvii, PS.passaggi,
			        PS.blocchi, PS.detti, (int)g_messaggio);
	}
	g_agg_rotto = false;

	/* la shell cade pochi secondi dopo l'apertura: il passaggio arriva alla 3ª, e se la caduta lo interrompe, in
	 * qualunque punto, alla 4ª accensione dwboot non apre più niente e il ritorno finisce */
	for (int ci = C_DUE; ci < C_N; ci += C_DWBOOT - C_DUE)
		for (unsigned k = 0; k < 16; k++) {
			console_installa(ci, GU_SANO, GU_CADE, 0);
			PS.cade_k = k;
			for (int i = 0; i < 6; i++)
				gesto('m');
			const char e = esito_console();
			/* caduta dopo RIPRISTINATO: la riaccensione vale come il riavvio */
			const bool ok = e == 'N' && PS.riavvii >= 1 && PS.riavvii <= 2 && PS.blocchi <= 3 && PS.passaggi <= 2 &&
			                g_messaggio == DW_OI_M_TORNATO_GUASTO;
			CHECK(ok);
			if (!ok)
				fprintf(stderr, "  shell che cade, operazione %u: fine %c, riavvii %u, passaggi %u, blocchi %u, messaggio %d\n", k,
				        e ? e : '0', PS.riavvii, PS.passaggi, PS.blocchi, (int)g_messaggio);
			gesto('s');
			gesto('m');
			CHECK(PS.boot_fail == 0 && PS.dwboot == SERIE_V); /* l'apertura automatica è tornata */
		}
}

/* Tutte le sequenze di gesti: qualunque cosa faccia l'utente, usando poi la PSVITA come sempre si arriva a uno stato
 * che non cambia più, con al massimo 2 riavvii nostri. Un plugin guasto resta solo se l'ha deciso L o se indietro non
 * si può; uno sano se ne va solo dopo abbastanza spegnimenti bruschi (rischio 3 del piano). */
typedef struct {
	disco d;
	console ps;
	char pending[sizeof(g_pending)];
	int blob;
	size_t arena;
} foto;

static void foto_fai(foto *f)
{
	f->d = D;
	f->ps = PS;
	memcpy(f->pending, g_pending, sizeof(g_pending));
	f->blob = g_n_blob;
	f->arena = g_arena_n;
}

static void foto_rimetti(const foto *f)
{
	D = f->d;
	PS = f->ps;
	memcpy(g_pending, f->pending, sizeof(g_pending));
	g_n_blob = f->blob;
	g_arena_n = f->arena;
}

#define GESTI_MAX 4
static unsigned g_sequenze;
static char g_gesti[GESTI_MAX + 1];

/* l'uso di sempre, finché lo stato non cambia più */
static bool coda(bool rovinata)
{
	char e = 0;
	const bool nel_menu = (g_caso->r != PDWBOOT && PS.dwps_n == GU_MENU) || (g_caso->r != PDWPS && PS.dwboot_n == GU_MENU);
	for (int i = 0; i < 8; i++) {
		gesto('m');
		gesto('g');
		gesto('s');
		e = esito_console();
		if (e == 'N' || (e == '+' && G.partita_ok))
			break;
	}
	const bool dwps = g_caso->r != PDWBOOT && PS.dwps_n != GU_SANO, dwboot = g_caso->r != PDWPS && PS.dwboot_n != GU_SANO;
	unsigned bruschi = 0;
	for (const char *g = g_gesti; *g; g++)
		bruschi += *g == 'c' || *g == 'i' || *g == 'L' ? 1u : 0u;
	bool ok = e == 'N' || e == '+';
	if (nel_menu && PS.l_usato)
		ok = e != 0; /* tenuta con L una versione che non arriva mai ai 90 s: può restare in PROVA */
	else if (rovinata)
		ok = e == '+';
	else if ((dwps || dwboot) && !PS.l_usato)
		ok = e == 'N';
	else if (!dwps && !dwboot && bruschi < 2) /* due aperture finite male e la terza torna indietro */
		ok = e == '+' && G.partita_ok;
	/* fermo davvero: altri giri non muovono niente */
	const unsigned passaggi = PS.passaggi, riavvii = PS.riavvii;
	for (int i = 0; i < 2; i++) {
		gesto('m');
		gesto('g');
		gesto('s');
	}
	const char dopo_e = esito_console();
	/* tolto il dwps guasto (o indietro o saltato), la PSVITA non si blocca più per colpa sua */
	const unsigned blocchi = PS.blocchi;
	gesto('m');
	gesto('g');
	return ok && (dopo_e == e || rovinata || PS.l_usato) && PS.riavvii == riavvii && PS.riavvii <= 2 &&
	       (PS.passaggi == passaggi || rovinata || PS.l_usato) && (PS.blocchi == blocchi || rovinata || PS.l_usato);
}

static bool esplora(int giu, bool rovinata)
{
	static foto F_PRIMA[GESTI_MAX + 1], F_CODA;
	foto_fai(&F_CODA);
	bool ok = coda(rovinata) && PS.passaggi <= 2 * DW_OI_RIPRESE_AVANTI + DW_OI_RIPRESE_RIPRISTINO;
	foto_rimetti(&F_CODA);
	g_sequenze++;
	CHECK(ok);
	if (!ok) {
		fprintf(stderr, "  sequenza \"%s\" (%s, dwps %d, dwboot %d%s)\n", g_gesti, g_caso->nome, (int)PS.dwps_n, (int)PS.dwboot_n,
		        rovinata ? ", copia rovinata" : "");
		return false;
	}
	if (giu == 0)
		return true;
	const size_t l = strlen(g_gesti);
	foto *f = &F_PRIMA[l];
	foto_fai(f);
	for (const char *g = "mscgipLl"; *g; g++) {
		g_gesti[l] = *g;
		g_gesti[l + 1] = '\0';
		gesto(*g);
		/* nel menu le due app sono intere e il giornale torna; spenta a metà di un passaggio può non esserlo */
		CHECK(PS.stato != NEL_MENU || esito_console() != 0);
		ok = esplora(giu - 1, rovinata) && ok;
		foto_rimetti(f);
		g_gesti[l] = '\0';
		if (!ok)
			return false; /* basta la prima */
	}
	return true;
}

static void console_sequenze(void)
{
	static const guasto_plugin DWPS[] = {GU_SANO, GU_BLOCCA, GU_INATTIVO, GU_PARTITA, GU_MENU};
	static const guasto_plugin DWBOOT[] = {GU_SANO, GU_MUTO, GU_CADE, GU_PARTITA, GU_MENU};
	g_sequenze = 0;
	for (int rovinata = 0; rovinata < 2; rovinata++)
		for (size_t a = 0; a < DW_ARRAY_LEN(DWPS); a++)
			for (size_t b = 0; b < DW_ARRAY_LEN(DWBOOT); b++) {
				const int ci = a && b ? C_DUE : b ? C_DWBOOT : C_DWPS;
				console_installa(ci, DWPS[a], DWBOOT[b], rovinata ? X_ROVINATA : 0);
				PS.cade_k = 4;
				g_gesti[0] = '\0';
				esplora(a && b ? 3 : rovinata ? 3 : 4, rovinata);
			}
	printf("  sequenze della console provate: %u\n", g_sequenze);
}

/* Ritorno impossibile con un dwps che blocca, in partita (anche in OK) o nel menu: con la corrente mancata, o la scheda
 * piena, in qualunque punto dell'apertura che lo mette da parte, mai partita_ok=1 senza la sua impronta in
 * dwps.pending, e all'apertura dopo si finisce. */
static void f_client(void) { g_fin = client(); }
static void console_tieni(void)
{
	static foto prima;
	char suo[DW_OI_DWPS_PENDING_TESTO];
	static const struct {
		guasto_plugin dwps;
		const char *gesti;
		dw_oi_causa causa;
		uint32_t avvii, partite;
	} K[] = {{GU_MENU, "mm", DW_OI_CAUSA_AVVII, 2, 0},
	         {GU_PARTITA, "gg", DW_OI_CAUSA_PLUGIN, 0, 2},
	         {GU_PARTITA, "mgg", DW_OI_CAUSA_PLUGIN, 0, 2}};
	for (size_t i = 0; i < DW_ARRAY_LEN(K); i++) {
		console_installa(C_DUE, K[i].dwps, GU_SANO, X_ROVINATA);
		for (const char *g = K[i].gesti; *g; g++)
			gesto(*g);
		dw_oi_dwps_pending_testo(blob_sha(D.f[nodo_cerca(APP_D "/dwps.skprx")].b), suo);
		CHECK(client() == P_PASSA && g_ce.causa == K[i].causa && aggiornamento(DW_OI_R_NESSUNA) == P_MENU);
		CHECK(rileggi() && G.fermo && G.avvii == K[i].avvii && G.partite == K[i].partite && strcmp(g_pending, "fatto") == 0);
		foto_fai(&prima);
		bool visto_a_meta = false;
		for (int piena = 0; piena < 2; piena++)
			for (unsigned k = 1;; k++) {
				foto_rimetti(&prima);
				g_mut = 0;
				*(piena ? &g_pieno_da : &g_taglio) = k;
				const int salto = protetto(f_client);
				const bool cambiata = g_mut + 1 >= k; /* si è arrivati alla k? */
				g_pieno_da = 0;
				CHECK(rileggi());
				CHECK(!G.partita_ok || strcmp(g_pending, suo) == 0);
				visto_a_meta |= !G.partita_ok && strcmp(g_pending, suo) == 0;
				/* l'apertura dopo finisce il lavoro, senza altri passaggi */
				CHECK(client() == P_FERMO && rileggi() && G.fase == DW_OI_OK && G.partita_ok && strcmp(g_pending, suo) == 0);
				CHECK(!g_ce.piena && !g_ce.plugin_da_provare);
				if (piena ? !cambiata : salto == 0)
					break;
			}
		CHECK(visto_a_meta);
		/* senza nessuno che scriva dwps.pending non si promette niente, e i conti restano per l'apertura dopo */
		foto_rimetti(&prima);
		programma_parte();
		dw_oi_client_avvio_in in = client_in(false);
		in.dwps_salta = NULL;
		dw_oi_client_avvio(&F, &C, &in, &G, &g_ce);
		CHECK(g_ce.piena && g_ce.plugin_da_provare && rileggi() && !G.partita_ok);
		CHECK(client() == P_FERMO && rileggi() && G.fase == DW_OI_OK && G.partita_ok && strcmp(g_pending, suo) == 0);
	}

	/* conti che non si salvano: il giornale in memoria torna com'era, e sulla scheda non cambia niente */
	console_installa(C_DUE, GU_SANO, GU_SANO, 0);
	CHECK(client() == P_FERMO && rileggi() && G.avvii == 1 && G.partite == 0 && !G.partita_ok);
	const dw_oi_conti k = {0, 1, true}, tanti = {0, 5000000, true};
	g_pieno_da = g_mut + 1;
	CHECK(!dw_oi_client_conti(&F, &C, &G, &k) && G.avvii == 1 && G.partite == 0 && !G.partita_ok);
	g_pieno_da = 0;
	CHECK(rileggi() && G.avvii == 1 && G.partite == 0 && !G.partita_ok);
	/* il numero si ferma dove il giornale è ancora valido; la conferma azzera avvii, non le partite (R2) */
	CHECK(dw_oi_client_conti(&F, &C, &G, &tanti) && rileggi() && G.avvii == 0 && G.partite == 999999 && G.partita_ok);
	CHECK(dw_oi_client_conti(&F, &C, &G, &(dw_oi_conti){2, 1, false}) && dw_oi_client_conferma(&F, &C, &G));
	CHECK(rileggi() && G.fase == DW_OI_OK && G.avvii == 0 && G.partite == 1 && !G.partita_ok);
	CHECK(dw_oi_client_conti(&F, &C, &G, &k) && rileggi() && G.partita_ok); /* anche in OK */
	/* nelle altre fasi no */
	G.fase = DW_OI_RIPRISTINATO;
	unsigned mut = g_mut;
	CHECK(dw_oi_client_conti(&F, &C, &G, &tanti) && g_mut == mut && G.partite == 1);
}

/* la chiama test_oi_dwboot_modello */
static void console_plugin(void)
{
	console_scene();
	console_sequenze();
	console_tieni();
	g_conferma = true;
	violazioni();
}

TEST(test_oi_dwboot_modello)
{
	static disco prima;
	for (unsigned rel = 0; rel < 2; rel++) {
		/* versione nuova che va in crash dopo l'avvio: 3º avvio senza conferma, ritorno (D4) o regola b) */
		static const struct {
			int dopo;
			bool prima;
		} K[] = {{1, false}, {5, false}, {30, false}, {70, false}, {1, true}, {8, true}, {70, true}};
		for (size_t i = 0; i < DW_ARRAY_LEN(K); i++) {
			prepara_disco(&CASI[1], false);
			prog f;
			g_conferma = false;
			CHECK(installa() == P_PASSA);
			CHECK(aggiornamento(DW_OI_R_NESSUNA) == P_RIAVVIA);
			g_conferma = true;
			scenario s = {K[i].dopo, K[i].prima, 0, rel};
			esito_dwboot e = modello(&s, 2000);
			CHECK(e.sopra == 0);
			if (K[i].prima && K[i].dopo >= 60) {
				/* sta su più di un minuto e va in crash prima di arrivare al giornale: limite noto (dwboot non la
				 * conta), resta il menu di emergenza */
				CHECK(!e.stabile);
				gira(aggiornamento(DW_OI_R_RIPRISTINA), &f);
			} else {
				CHECK(e.stabile && !e.fermo && e.aperture_agg == 1);
				CHECK(e.ripristino == K[i].prima);
				CHECK(g_messaggio == DW_OI_M_TORNATO_GUASTO);
			}
			CHECK(finale() == 'N');
		}
		/* DRMW00002 che muore sempre all'operazione K: mai Dreamware sopra; al massimo i 5 passaggi del client e, una
		 * volta per accensione, quello di dwboot (regola b) */
		prepara_disco(&CASI[2], false);
		CHECK(installa() == P_PASSA);
		CHECK(agg_muore(7, DW_OI_R_NESSUNA) == SALTO_CRASH); /* si parte da INSTALLA a metà */
		prima = D;
		for (unsigned k = 1; k < 30; k++) {
			D = prima;
			scenario s = {0, false, k, rel};
			esito_dwboot e = modello(&s, 2000);
			if (e.aperture_agg > 6)
				fprintf(stderr, "  k %u, riaperture iniziali %u: DRMW00002 aperta %u volte (dwboot: %d)\n", k, rel,
				        e.aperture_agg, e.ripristino);
			CHECK(e.sopra == 0 && e.aperture_agg <= 6);
			CHECK(e.stabile || !serie_eboot(APP_D) || e.fermo);
			prog p = serie_eboot(APP_D) ? client() : aggiornamento(DW_OI_R_INSTALLA);
			CHECK(fino_in_fondo(p));
			if (!controlla(finale(), "dwboot, DRMW00002 muore", k, rel))
				return;
		}
	}
	violazioni();
	console_plugin();
}

/* Prove G4 e B4 sulla PSVITA (piano_tappa4.md, sezione 25) con i file in più di prova-locale.ps1 -Extra: qui si
 * controlla che le K scritte nel piano portino davvero dove dice. */
static const riga_prova PG4[] = {
	{DW_OTA_APP_DREAMWARE, "eboot.bin", 0},
	{DW_OTA_APP_DREAMWARE, "versione.txt", 0},
	{DW_OTA_APP_AGGIORNA, "eboot.bin", 0},
	{DW_OTA_APP_AGGIORNA, "versione.txt", 0},
	{DW_OTA_APP_AGGIORNA, "licenses/prova-locale-1.txt", NUOVO},
	{DW_OTA_APP_DREAMWARE, "licenses/prova-locale-1.txt", NUOVO},
	{DW_OTA_APP_DREAMWARE, "licenses/prova-locale-2.txt", NUOVO},
	{DW_OTA_APP_DREAMWARE, "licenses/prova-locale-3.txt", NUOVO},
	{DW_OTA_APP_DREAMWARE, "licenses/prova-locale-4.txt", NUOVO},
	{DW_OTA_APP_DREAMWARE, "licenses/prova-locale-5.txt", NUOVO},
	{DW_OTA_APP_DREAMWARE, "licenses/prova-locale-6.txt", NUOVO},
	{DW_OTA_APP_DREAMWARE, "licenses/prova-locale-7.txt", NUOVO}};

/* disco pronto e prima interruzione dopo l'operazione k */
static void prova_g4(int extra, unsigned k)
{
	static caso cg;
	cg = (caso){"prove G4 e B4", PG4, 5 + extra};
	prepara_disco(&cg, false);
	cartella(APP_D "/licenses"); /* sulla PSVITA c'è sempre: niente mkdir in più nel conto di K */
	cartella(APP_A "/licenses");
	CHECK(installa() == P_PASSA && agg_muore(k, DW_OI_R_NESSUNA) == SALTO_CRASH);
}

TEST(test_oi_sempre_interrotto)
{
	/* G4, interrompi=K modo=esci sempre=1: 2 riprese in avanti, poi all'indietro; alla 4ª riapertura dwboot chiede il
	 * ritorno e l'ultimo giro lo finisce. Con relaunches = 1 la prima riapertura di dwboot è già contata */
	for (unsigned k = 2; k <= 4; k++) {
		prova_g4(7, k);
		scenario s = {0, false, k, 1};
		g_messaggio = DW_OI_M_NESSUNO;
		esito_dwboot e = modello(&s, 2000);
		CHECK(e.stabile && !e.fermo && e.ripristino && e.sopra == 0 && e.aperture_agg <= 6);
		CHECK(finale() == 'N' && g_messaggio == DW_OI_M_RIMASTO && !g_finestra);
	}
	/* una K sbagliata si ferma fra la cancellazione e la rinomina di eboot.bin: lì serve la bolla (come nella B2) */
	prova_g4(7, 10);
	CHECK(!serie_eboot(APP_D));
	prog f;
	CHECK(gira(aggiornamento(DW_OI_R_INSTALLA), &f) == 0 && finale() == '+');
	/* B4: una sola interruzione a metà dei file (K=5); L durante la ripresa = menu, "Apri Dreamware" = fermo=1, poi
	 * la finestra del client e Continua */
	prova_g4(7, 5);
	CHECK(serie_eboot(APP_D) == SERIE_V && client() == P_PASSA && fase(DW_OI_INSTALLA) && dw_oi_ferma(&F, &C, &G));
	CHECK(client() == P_FERMO && g_finestra && fase(DW_OI_INSTALLA) && G.fermo);
	CHECK(gira(aggiornamento(DW_OI_R_INSTALLA), &f) == 0 && f == P_FERMO && finale() == '+');
	violazioni();
}
