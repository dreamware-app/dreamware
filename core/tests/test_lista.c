/* SPDX-License-Identifier: AGPL-3.0-or-later
 * Il menu principale che si muove (dw/lista.h): posto delle voci, tempi, tasti, dito, tocchi e voci che cambiano. Tasti e
 * dito sono finti, un giro ogni 1/60 di secondo come sulla PSVITA. */
#include "dw/lista.h"
#include "dwtest.h"

#include <math.h>
#include <stdlib.h>

#define GIRO (1.0f / 60.0f)
#define WIFI_X 720
#define CERCA_X 730

static const float SOPRA[2] = {0.64f, 0.36f};

typedef struct {
	dw_lista l;
	dw_lista_giro g;
	float ms, dt;
	unsigned eventi;  /* tutti quelli dall'ultimo azzeramento */
	int aperte, suoni;
} prova;

static void voci(prova *p, int c, uint32_t base, int n)
{
	uint32_t k[DW_LISTA_MAX];
	for (int j = 0; j < n; j++)
		k[j] = base + (uint32_t)j;
	dw_lista_voci(&p->l, c, k, n);
}

static void apri(prova *p, int n)
{
	memset(p, 0, sizeof(*p));
	dw_lista_inizia(&p->l);
	for (int c = 0; c < DW_LISTA_CAT; c++)
		voci(p, c, 100u * (uint32_t)(c + 1), n);
	p->dt = GIRO;
	p->ms = 5000.0f;
	p->g.wifi_x = WIFI_X;
	p->g.cerca_x = CERCA_X;
}

/* regole che valgono sempre, qualunque cosa faccia l'utente */
static void regole(const prova *p)
{
	const dw_lista *l = &p->l;
	float quanto;
	const int c = dw_lista_cat_vista(l, &quanto);
	CHECK(l->cat >= 0 && l->cat < DW_LISTA_CAT && l->voce[l->cat] >= 0 && (l->n[l->cat] == 0 || l->voce[l->cat] < l->n[l->cat]));
	CHECK(fabsf(dw_molla_resistenza(1e6f, DW_XMB_MOLLA, 40.0f)) <= DW_XMB_MOLLA);
	for (int j = 0; j < l->n[c]; j++) {
		dw_lista_riga r;
		int base;
		if (dw_lista_posto(l, c, j, SOPRA, &r)) {
			CHECK(r.vede >= 0.0f && r.vede <= 1.0f && r.stretta >= 0.0f && r.stretta <= 1.0f);
			if (r.sopra)
				CHECK(r.base <= DW_XMB_FILA - 73 + 36); /* non arriva mai sul nome della categoria */
			else
				CHECK(r.base >= DW_XMB_RIGA - DW_XMB_MOLLA); /* fra la barra e le icone non si disegna niente */
		}
		if (dw_lista_in_barra(l, c, j, &base) && j == (int)lroundf(l->pos[c]) && fabsf(l->pos[c] - (float)j) < 0.01f)
			CHECK(abs(base - DW_XMB_RIGA) <= DW_XMB_MOLLA + 1); /* ferma: il nome non esce dalla barra */
	}
}

static unsigned giro(prova *p)
{
	p->g.ms = (uint32_t)p->ms;
	p->g.dt = p->dt;
	const unsigned e = dw_lista_comandi(&p->l, &p->g);
	dw_lista_muovi(&p->l, p->dt);
	regole(p);
	p->ms += p->dt * 1000.0f;
	p->g.frecce = p->g.nuove = 0;
	p->g.conferma = p->g.altro = false;
	p->eventi |= e;
	p->aperte += (e & DW_LISTA_E_APRI) != 0;
	p->suoni += (e & DW_LISTA_E_VOCE) != 0;
	return e;
}

static void azzera(prova *p)
{
	p->eventi = 0;
	p->aperte = p->suoni = 0;
}

static void aspetta(prova *p, float ms)
{
	for (float t = 0.0f; t < ms; t += p->dt * 1000.0f)
		giro(p);
}

static unsigned freccia(prova *p, unsigned quale)
{
	p->g.frecce = p->g.nuove = quale;
	return giro(p);
}

static void premi(prova *p, int x, int y)
{
	p->g.giu = true;
	p->g.x = x;
	p->g.y = y;
	giro(p);
}

static void lascia(prova *p)
{
	p->g.giu = false;
	giro(p);
}

/* tocco di 60 ms */
static void tocca(prova *p, int x, int y)
{
	premi(p, x, y);
	aspetta(p, 50.0f);
	lascia(p);
}

/* dito da (x0,y0) a (x1,y1) in ms, poi fermo per fermo_ms, poi su */
static void trascina(prova *p, int x0, int y0, int x1, int y1, float ms, float fermo_ms)
{
	premi(p, x0, y0);
	const int n = (int)lroundf(ms / (p->dt * 1000.0f));
	for (int i = 1; i <= n; i++) {
		p->g.x = x0 + (x1 - x0) * i / n;
		p->g.y = y0 + (y1 - y0) * i / n;
		giro(p);
	}
	if (fermo_ms > 0.0f)
		aspetta(p, fermo_ms);
	lascia(p);
}

static int fra_prova(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }
static int scelta(const prova *p) { return p->l.voce[p->l.cat]; }
static bool arrivata(const prova *p) { return p->l.pos[p->l.cat] == (float)scelta(p); }

/* ------------------------------------------------------------ posto */

TEST(test_lista_posto)
{
	prova p;
	dw_lista_riga r;
	static const int QUANTE[] = {1, 2, 4, 8, 12, DW_LISTA_MAX};
	apri(&p, 0); /* categoria vuota: niente da disegnare, niente da toccare, niente da aprire */
	p.g.conferma = true;
	giro(&p);
	freccia(&p, DW_LISTA_GIU);
	tocca(&p, 400, 280);
	trascina(&p, 400, 400, 400, 200, 100.0f, 0.0f);
	aspetta(&p, 500.0f);
	CHECK(p.aperte == 0 && scelta(&p) == 0 && p.l.pos[0] == 0.0f && !dw_lista_posto(&p.l, 0, 0, SOPRA, &r));

	for (size_t q = 0; q < DW_ARRAY_LEN(QUANTE); q++) {
		const int n = QUANTE[q];
		apri(&p, n);
		for (int v = 0; v < n; v++) {
			dw_lista_vai(&p.l, 1, v);
			int sopra = 0, intere = 0, base;
			for (int j = 0; j < n; j++) {
				const bool si_vede = dw_lista_posto(&p.l, 1, j, SOPRA, &r);
				if (j == v) /* la voce scelta è sempre alla stessa altezza */
					CHECK(si_vede && r.base == DW_XMB_RIGA && r.vede == 1.0f && dw_lista_in_barra(&p.l, 1, j, &base) && base == DW_XMB_RIGA);
				else
					CHECK(!dw_lista_in_barra(&p.l, 1, j, &base) || abs(j - v) == 1);
				if (si_vede && r.sopra) {
					sopra++;
					CHECK(r.base == (v - j == 1 ? DW_XMB_PRIMA : DW_XMB_PRIMA2) && r.vede == SOPRA[v - j - 1] && r.stretta == (float)(v - j - 1));
				} else if (si_vede && j > v && r.vede == 1.0f) {
					intere++;
					CHECK(r.base == DW_XMB_RIGA + (j - v) * DW_XMB_PASSO && r.base + 24 <= DW_XMB_FASCIA);
				}
			}
			CHECK(sopra == (v < 2 ? v : 2) && intere == (n - 1 - v < 3 ? n - 1 - v : 3));
		}
	}

	/* ogni punto dello schermo ha al massimo una voce, e le zone stanno dove si vede la riga */
	apri(&p, 8);
	for (float pos = 0.0f; pos <= 7.0f; pos += 0.05f) {
		p.l.cat = 1;
		p.l.cat_pos = 1.0f;
		p.l.pos[1] = pos;
		for (int a = 0; a < 8; a++) {
			const dw_rett za = dw_lista_zona(&p.l, a, WIFI_X);
			if (!za.w)
				continue;
			CHECK(za.x >= DW_XMB_TOCCO_X && za.x + za.w <= DW_XMB_TOCCO_X + DW_XMB_TOCCO_W && za.y >= 0 && za.y + za.h <= DW_XMB_FASCIA);
			CHECK(za.y + za.h <= DW_XMB_CAT_SU || za.y >= DW_XMB_CAT_GIU); /* mai sulle categorie */
			CHECK(dw_lista_posto(&p.l, 1, a, SOPRA, &r) || fabsf((float)a - pos) <= 0.5f);
			for (int b = a + 1; b < 8; b++) {
				const dw_rett zb = dw_lista_zona(&p.l, b, WIFI_X);
				CHECK(!zb.w || za.y + za.h <= zb.y || zb.y + zb.h <= za.y);
			}
		}
	}
	/* ferma: sei voci da toccare a metà lista, tre sull'ultima; quella accanto all'ora si ferma prima del Wi-Fi */
	dw_lista_vai(&p.l, 1, 3);
	int si_toccano = 0;
	for (int j = 0; j < 8; j++)
		si_toccano += dw_lista_zona(&p.l, j, WIFI_X).w > 0;
	CHECK(si_toccano == 6);
	CHECK(dw_lista_alto_fine(500) == 484 && dw_lista_alto_fine(WIFI_X) == DW_XMB_TOCCO_X + DW_XMB_ALTO_W);
	CHECK(dw_lista_zona(&p.l, 1, 500).w == 500 - 16 - DW_XMB_TOCCO_X && dw_lista_zona(&p.l, 1, WIFI_X).w == DW_XMB_ALTO_W && !dw_lista_zona(&p.l, 1, 170).w);
	dw_lista_vai(&p.l, 1, 7);
	CHECK(dw_lista_voce_a(&p.l, 400, 280, WIFI_X, -1) == 7 && dw_lista_voce_a(&p.l, 400, 100, WIFI_X, -1) == 6 &&
	      dw_lista_voce_a(&p.l, 400, 30, WIFI_X, -1) == 5 && dw_lista_voce_a(&p.l, 400, 350, WIFI_X, -1) == -1);
}

/* ------------------------------------------------------------ tasti */

TEST(test_lista_tasti)
{
	prova p;
	apri(&p, 8);
	CHECK(freccia(&p, DW_LISTA_GIU) == DW_LISTA_E_VOCE && scelta(&p) == 1);
	/* 90% della strada in 130-160 ms, ferma in circa 300, e con la metà dei fotogrammi arriva allo stesso posto */
	for (int lenta = 0; lenta < 2; lenta++) {
		apri(&p, 8);
		p.dt = lenta ? 2.0f * GIRO : GIRO;
		const float t0 = p.ms;
		float t90 = 0.0f, tf = 0.0f;
		freccia(&p, DW_LISTA_GIU);
		for (int i = 0; i < 60; i++) {
			const float manca = fabsf(p.l.pos[0] - 1.0f);
			if (!t90 && manca <= 0.1f)
				t90 = p.ms - t0;
			if (!tf && manca * DW_XMB_PASSO < 0.5f)
				tf = p.ms - t0;
			giro(&p);
		}
		CHECK(t90 >= 130.0f && t90 <= (lenta ? 170.0f : 160.0f) && tf <= 335.0f && p.l.pos[0] == 1.0f);
	}
	/* un fotogramma da 100 ms non fa saltare niente */
	apri(&p, 8);
	p.dt = 0.1f;
	freccia(&p, DW_LISTA_GIU);
	CHECK(p.l.pos[0] > 0.5f && p.l.pos[0] < 1.0f);
	aspetta(&p, 1500.0f);
	CHECK(arrivata(&p));

	/* contro la fine: un colpetto, nessun suono, mai oltre 10 px neanche premendo di fila */
	apri(&p, 3);
	dw_lista_vai(&p.l, 0, 2);
	float largo = 0.0f;
	for (int i = 0; i < 40; i++) {
		freccia(&p, DW_LISTA_GIU);
		int base;
		CHECK(dw_lista_in_barra(&p.l, 0, 2, &base) && base <= DW_XMB_RIGA && base >= DW_XMB_RIGA - DW_XMB_MOLLA);
		largo = fmaxf(largo, fabsf((float)(base - DW_XMB_RIGA)));
	}
	CHECK(scelta(&p) == 2 && p.suoni == 0 && largo == (float)DW_XMB_MOLLA);
	aspetta(&p, 1000.0f);
	CHECK(p.l.my[0].p == 0.0f && p.l.my[0].v == 0.0f);
	p.g.frecce = DW_LISTA_GIU; /* tenuta: le ripetizioni non danno colpi */
	giro(&p);
	CHECK(p.l.my[0].v == 0.0f);

	/* categorie: una alla volta, ferme ai bordi, ognuna ricorda la sua voce */
	apri(&p, 5);
	freccia(&p, DW_LISTA_GIU);
	CHECK(freccia(&p, DW_LISTA_DESTRA) == DW_LISTA_E_CATEGORIA && p.l.cat == 1 && scelta(&p) == 0);
	CHECK(freccia(&p, DW_LISTA_SINISTRA) == DW_LISTA_E_CATEGORIA && p.l.cat == 0 && scelta(&p) == 1);
	CHECK(freccia(&p, DW_LISTA_SINISTRA) == 0 && p.l.cat == 0 && p.l.mx.v > 0.0f);
	for (int i = 0; i < 6; i++)
		freccia(&p, DW_LISTA_DESTRA);
	CHECK(p.l.cat == 3 && p.l.mx.v < 0.0f);
	aspetta(&p, 1500.0f);
	CHECK(p.l.cat_pos == 3.0f && p.l.mx.p == 0.0f);

	/* X apre la voce scelta anche se sta ancora andando al suo posto: giù e X premuti veloci */
	apri(&p, 8);
	freccia(&p, DW_LISTA_GIU);
	p.g.conferma = true;
	CHECK((giro(&p) & DW_LISTA_E_APRI) && scelta(&p) == 1);
}

/* ------------------------------------------------------------ dito */

TEST(test_lista_dito)
{
	prova p;
	/* dito in su = voci dopo; la lista segue pixel per pixel, dal punto in cui si capisce il verso */
	apri(&p, 12);
	premi(&p, 400, 420);
	p.g.y = 420 - 24;
	giro(&p);
	CHECK(p.l.trascina && p.l.pos[0] == 0.0f);
	p.g.y = 420 - 24 - 93;
	giro(&p);
	CHECK(fabsf(p.l.pos[0] - 1.5f) < 0.001f);
	p.g.x = 700; /* il verso resta quello: di lato non succede niente */
	giro(&p);
	CHECK(p.l.cat == 0 && fabsf(p.l.pos[0] - 1.5f) < 0.001f);
	aspetta(&p, 300.0f); /* dito fermo: lista ferma */
	CHECK(fabsf(p.l.pos[0] - 1.5f) < 0.001f);
	p.g.y -= 20;
	giro(&p);
	aspetta(&p, 300.0f);
	lascia(&p); /* lasciata da ferma: alla voce più vicina, senza aprirla */
	CHECK(scelta(&p) == 2);
	aspetta(&p, 600.0f);
	CHECK(arrivata(&p) && p.aperte == 0 && p.suoni == 1);

	/* oltre la fine segue con resistenza, al massimo 10 px, e torna */
	apri(&p, 4);
	trascina(&p, 400, 200, 400, 480, 300.0f, 100.0f);
	CHECK(scelta(&p) == 0 && p.l.my[0].p > 0.0f && p.l.my[0].p <= (float)DW_XMB_MOLLA);
	aspetta(&p, 800.0f);
	CHECK(p.l.my[0].p == 0.0f && arrivata(&p));

	/* lanci: l'arrivo è sempre giusto su una voce, più veloce = più lontano, mai oltre la fine */
	int prima = 0;
	for (int px = 60; px <= 300; px += 40) {
		apri(&p, DW_LISTA_MAX);
		trascina(&p, 400, 460, 400, 460 - px, 100.0f, 0.0f);
		const int meta = scelta(&p);
		CHECK(meta >= prima && meta > 0);
		prima = meta;
		aspetta(&p, 2000.0f);
		CHECK(arrivata(&p) && scelta(&p) == meta && p.suoni == meta);
	}
	CHECK(prima >= 8);
	apri(&p, 3);
	trascina(&p, 400, 460, 400, 100, 80.0f, 0.0f);
	CHECK(scelta(&p) == 2);
	aspetta(&p, 1500.0f);
	CHECK(arrivata(&p));

	/* un tocco durante la corsa la ferma sulla voce che si vede, e basta */
	apri(&p, DW_LISTA_MAX);
	trascina(&p, 400, 460, 400, 260, 80.0f, 0.0f);
	const int lontana = scelta(&p);
	aspetta(&p, 100.0f);
	const int vista = (int)lroundf(p.l.pos[0]);
	CHECK(lontana - vista >= 1);
	tocca(&p, 400, 400);
	CHECK(scelta(&p) == vista && p.aperte == 0);
	aspetta(&p, 600.0f);
	CHECK(arrivata(&p));
	/* X in corsa: uguale, non apre una voce che non si era scelta; la seconda volta sì */
	trascina(&p, 400, 460, 400, 260, 80.0f, 0.0f);
	aspetta(&p, 60.0f);
	p.g.conferma = true;
	CHECK(!(giro(&p) & DW_LISTA_E_APRI));
	p.g.conferma = true;
	CHECK(giro(&p) & DW_LISTA_E_APRI);

	/* di lato: una categoria ogni tanti px, verso sinistra quella dopo; ai bordi le icone seguono con resistenza */
	apri(&p, 6);
	trascina(&p, 700, 300, 590, 305, 400.0f, 60.0f);
	CHECK(p.l.cat == 1 && p.aperte == 0);
	trascina(&p, 300, 300, 700, 305, 600.0f, 60.0f);
	CHECK(p.l.cat == 0);
	premi(&p, 300, 300);
	p.g.x = 400;
	giro(&p);
	CHECK(p.l.cat == 0 && p.l.mx.p > 0.0f && p.l.mx.p <= 36.0f);
	lascia(&p);
	aspetta(&p, 1000.0f);
	CHECK(p.l.mx.p == 0.0f);

	/* categoria cambiata in corsa: la lista che esce va avanti da sola senza salti, e l'altra non si muove */
	apri(&p, DW_LISTA_MAX);
	trascina(&p, 400, 460, 400, 260, 80.0f, 0.0f);
	const int meta = scelta(&p);
	float pos = p.l.pos[0];
	freccia(&p, DW_LISTA_DESTRA);
	for (int i = 0; i < 120; i++) {
		CHECK(p.l.pos[0] >= pos && p.l.pos[0] - pos < 1.0f && p.l.pos[1] == 0.0f);
		pos = p.l.pos[0];
		giro(&p);
	}
	CHECK(p.l.pos[0] == (float)meta);

	/* freccia di lato con il dito che tira: quel dito non trascina la lista nuova */
	apri(&p, 8);
	premi(&p, 400, 420);
	p.g.y = 380;
	giro(&p);
	p.g.y = 300;
	giro(&p);
	freccia(&p, DW_LISTA_DESTRA);
	p.g.y = 180;
	giro(&p);
	aspetta(&p, 200.0f);
	CHECK(p.l.cat == 1 && p.l.pos[1] == 0.0f);
	lascia(&p);
	aspetta(&p, 600.0f);
	CHECK(scelta(&p) == 0 && p.aperte == 0 && p.l.pos[0] == (float)p.l.voce[0]);

	/* X con il dito che tira: apre la voce sulla barra, e dietro la finestra (senza comandi) la lista va al suo posto */
	apri(&p, 8);
	premi(&p, 400, 420);
	p.g.y = 396;
	giro(&p);
	p.g.y = 396 - 87;
	giro(&p);
	CHECK(fabsf(p.l.pos[0] - 1.4f) < 0.01f);
	p.g.conferma = true;
	CHECK((giro(&p) & DW_LISTA_E_APRI) && scelta(&p) == 1);
	for (int i = 0; i < 60; i++)
		dw_lista_muovi(&p.l, GIRO);
	CHECK(arrivata(&p));

	/* blocco o standby con il dito giù: non vale più niente finché non si solleva */
	apri(&p, 8);
	premi(&p, 400, 420);
	p.g.y = 330;
	giro(&p);
	p.g.senza_dito = true;
	giro(&p);
	p.g.senza_dito = false;
	p.g.y = 100;
	aspetta(&p, 100.0f);
	lascia(&p);
	aspetta(&p, 500.0f);
	CHECK(p.aperte == 0 && arrivata(&p));
}

/* ------------------------------------------------------------ tocco */

#define Y_SCELTA 280
#define Y_SOTTO(k) (DW_XMB_RIGA + (k) * DW_XMB_PASSO)

TEST(test_lista_tocco)
{
	prova p;
	/* un tocco apre subito, anche lontano: la voce va sulla barra intanto */
	apri(&p, 8);
	tocca(&p, 400, Y_SCELTA);
	CHECK(p.aperte == 1 && scelta(&p) == 0);
	tocca(&p, 400, Y_SOTTO(2));
	CHECK(p.aperte == 2 && scelta(&p) == 2 && p.suoni == 0);
	aspetta(&p, 2000.0f);
	azzera(&p);
	tocca(&p, 400, 98); /* sopra la fila, in trasparenza: si aprono anche quelle */
	CHECK(p.aperte == 1 && scelta(&p) == 1);
	aspetta(&p, 2000.0f);
	freccia(&p, DW_LISTA_GIU);
	aspetta(&p, 500.0f);
	tocca(&p, 400, 30);
	CHECK(p.aperte == 2 && scelta(&p) == 0);
	aspetta(&p, 2000.0f);

	/* dove non c'è niente: sopra la prima voce, ai bordi (i pollici di chi tiene la PSVITA), sulla fascia, sul Wi-Fi */
	azzera(&p);
	static const int VUOTI[][2] = {{400, 98}, {400, 30}, {12, 280}, {150, 340}, {948, 280}, {885, 400}, {400, 520}};
	for (size_t i = 0; i < DW_ARRAY_LEN(VUOTI); i++)
		tocca(&p, VUOTI[i][0], VUOTI[i][1]);
	CHECK(p.eventi == 0);
	dw_lista_vai(&p.l, 1, 4);
	p.g.wifi_x = 480;
	tocca(&p, 470, 30);
	CHECK(p.eventi == 0 && scelta(&p) == 4);
	tocca(&p, 460, 30);
	CHECK(p.aperte == 1 && scelta(&p) == 2);

	/* due tocchi veloci su una voce lontana = una sola azione */
	apri(&p, 8);
	tocca(&p, 400, Y_SOTTO(2));
	aspetta(&p, 100.0f);
	tocca(&p, 400, Y_SOTTO(2));
	CHECK(p.aperte == 1 && scelta(&p) == 2);
	/* nello stesso punto a 450 e 800 ms: ancora la stessa voce (un'impostazione cambiata e rimessa com'era) */
	static const float ATTESE[] = {390.0f, 740.0f};
	for (size_t i = 0; i < DW_ARRAY_LEN(ATTESE); i++) {
		apri(&p, 8);
		tocca(&p, 400, Y_SOTTO(2));
		aspetta(&p, ATTESE[i]);
		tocca(&p, 410, Y_SOTTO(2) + 8);
		CHECK(p.aperte == 2 && scelta(&p) == 2);
		aspetta(&p, ATTESE[i]); /* e ancora: il tempo riparte da ogni tocco */
		tocca(&p, 400, Y_SOTTO(2));
		CHECK(p.aperte == 3 && scelta(&p) == 2);
	}
	/* dopo 1,5 s, o in un altro punto, vale la voce che si vede */
	apri(&p, 8);
	tocca(&p, 400, Y_SOTTO(2));
	aspetta(&p, 1500.0f);
	tocca(&p, 400, Y_SOTTO(2));
	CHECK(p.aperte == 2 && scelta(&p) == 4);
	apri(&p, 8);
	tocca(&p, 400, Y_SOTTO(2));
	aspetta(&p, 600.0f);
	tocca(&p, 400, Y_SOTTO(1));
	CHECK(p.aperte == 2 && scelta(&p) == 3);
	/* sulla voce già scelta i tocchi veloci valgono tutti: le 20 pressioni su Crediti */
	apri(&p, 8);
	for (int i = 0; i < 20; i++) {
		tocca(&p, 400, Y_SCELTA);
		aspetta(&p, 60.0f);
	}
	CHECK(p.aperte == 20);

	/* nella finestra appena aperta un altro tocco lì non preme un pulsante, fino a 1,2 s */
	apri(&p, 4);
	tocca(&p, 400, Y_SOTTO(1));
	const uint32_t ora = (uint32_t)p.ms;
	CHECK(dw_lista_tocco_ripetuto(&p.l, ora + 500, 405, Y_SOTTO(1)) && !dw_lista_tocco_ripetuto(&p.l, ora + 1300, 405, Y_SOTTO(1)) &&
	      !dw_lista_tocco_ripetuto(&p.l, ora + 500, 450, Y_SOTTO(1)));

	/* categorie, "cerca le PS5" solo nella prima, messaggio */
	apri(&p, 8);
	tocca(&p, 250 + 340, 170);
	CHECK(p.eventi == DW_LISTA_E_CATEGORIA && p.l.cat == 2);
	aspetta(&p, 1000.0f);
	azzera(&p);
	tocca(&p, 250, 170); /* quella già scelta: niente */
	CHECK(p.eventi == 0);
	tocca(&p, 80, 170);
	CHECK(p.l.cat == 1);
	aspetta(&p, 1000.0f);
	azzera(&p);
	tocca(&p, 800, 500);
	CHECK(p.eventi == 0);
	tocca(&p, 80, 170);
	aspetta(&p, 1000.0f);
	azzera(&p);
	tocca(&p, 800, 490);
	CHECK(p.eventi == DW_LISTA_E_CERCA);
	tocca(&p, 700, 490); /* accanto: la terza voce sotto */
	CHECK(p.aperte == 1 && scelta(&p) == 3);
	apri(&p, 8);
	p.g.messaggio = dw_msg_zona(dw_msg_rett(1, 300));
	tocca(&p, 170, 400); /* accanto al messaggio: si chiude, non si apre la voce coperta */
	CHECK(p.eventi == DW_LISTA_E_MESSAGGIO);
	/* premuto sul messaggio che intanto se ne va: non si apre niente lo stesso */
	azzera(&p);
	premi(&p, 400, 400);
	p.g.messaggio.w = 0;
	lascia(&p);
	CHECK(p.aperte == 0);

	/* sotto il dito la riga è accesa solo se non è quella scelta; spostando il dito non è più un tocco */
	apri(&p, 8);
	premi(&p, 400, Y_SOTTO(1));
	CHECK(p.l.premuta == 1);
	p.g.y += 25;
	giro(&p);
	CHECK(p.l.premuta == -1);
	lascia(&p);
	CHECK(p.aperte == 0);
}

/* ------------------------------------------------------------ voci che cambiano */

TEST(test_lista_voci)
{
	prova p;
	/* la ricerca aggiunge una PS5 sopra la voce scelta: resta scelta la stessa, e sulla barra non si muove niente */
	static const uint32_t UNA[] = {1, 90, 91}, DUE[] = {1, 2, 90, 91}, SENZA[] = {1, 90}, TRE[] = {1, 2, 3, 90, 91};
	apri(&p, 0);
	dw_lista_voci(&p.l, 0, UNA, 3);
	freccia(&p, DW_LISTA_GIU);
	aspetta(&p, 600.0f);
	CHECK(scelta(&p) == 1);
	dw_lista_voci(&p.l, 0, DUE, 4);
	CHECK(scelta(&p) == 2 && p.l.pos[0] == 2.0f);
	giro(&p);
	CHECK(p.l.pos[0] == 2.0f && !(p.eventi & DW_LISTA_E_APRI));
	/* la voce scelta sparisce: quella che ne prende il posto */
	freccia(&p, DW_LISTA_GIU);
	aspetta(&p, 600.0f);
	dw_lista_voci(&p.l, 0, SENZA, 2);
	CHECK(scelta(&p) == 1);
	aspetta(&p, 600.0f);
	CHECK(arrivata(&p));

	/* prima di scegliere qualcosa resta scelta la prima: la PS5 appena trovata, non "Aggiungi una PS5" */
	static const uint32_t VUOTA[] = {90, 91};
	apri(&p, 0);
	dw_lista_voci(&p.l, 0, VUOTA, 2);
	dw_lista_voci(&p.l, 0, UNA, 3);
	CHECK(scelta(&p) == 0);
	/* e tornando sulla prima dopo aver scelto, la si segue */
	freccia(&p, DW_LISTA_GIU);
	freccia(&p, DW_LISTA_SU);
	static const uint32_t SOPRA_TUTTE[] = {7, 1, 90, 91};
	dw_lista_voci(&p.l, 0, SOPRA_TUTTE, 4);
	CHECK(scelta(&p) == 1);

	/* elenco che cambia fra quando il dito si appoggia e quando si solleva: sotto il dito c'è un'altra voce, niente */
	apri(&p, 0);
	dw_lista_voci(&p.l, 0, UNA, 3);
	premi(&p, 400, Y_SOTTO(1)); /* la 90 */
	dw_lista_voci(&p.l, 0, DUE, 4);
	lascia(&p);
	CHECK(p.aperte == 0 && scelta(&p) == 0);
	tocca(&p, 400, Y_SOTTO(1)); /* adesso lì c'è la 2 */
	CHECK(p.aperte == 1 && scelta(&p) == 1);

	/* con il dito che tira: la lista non salta */
	apri(&p, 0);
	dw_lista_voci(&p.l, 0, DUE, 4);
	premi(&p, 400, 420);
	p.g.y = 396;
	giro(&p);
	p.g.y = 396 - 2 * DW_XMB_PASSO - 10;
	giro(&p);
	CHECK(scelta(&p) == 2);
	const float prima = p.l.pos[0];
	dw_lista_voci(&p.l, 0, TRE, 5);
	giro(&p);
	CHECK(scelta(&p) == 3 && fabsf(p.l.pos[0] - prima - 1.0f) < 0.001f);
	dw_lista_voci(&p.l, 0, SENZA, 2); /* più corta, sempre col dito giù */
	aspetta(&p, 100.0f);
	lascia(&p);
	aspetta(&p, 800.0f);
	CHECK(scelta(&p) < 2 && arrivata(&p));

	/* troppe voci, o scelte fuori dall'elenco: si resta dentro */
	uint32_t tante[DW_LISTA_MAX + 4];
	for (int i = 0; i < DW_LISTA_MAX + 4; i++)
		tante[i] = 1000u + (uint32_t)i;
	dw_lista_voci(&p.l, 2, tante, DW_LISTA_MAX + 4);
	dw_lista_vai(&p.l, 2, 99);
	CHECK(p.l.cat == 2 && scelta(&p) == DW_LISTA_MAX - 1);
	dw_lista_vai(&p.l, 9, -3);
	CHECK(p.l.cat == 3 && scelta(&p) == 0);

	/* dita e tasti a caso per un bel po': le regole valgono sempre (giro le controlla tutte) */
	apri(&p, 9);
	unsigned seme = 12345;
	for (int i = 0; i < 20000; i++) {
		seme = seme * 1103515245u + 12345u;
		const unsigned r = seme >> 16;
		if (r % 23 == 0)
			p.g.giu = !p.g.giu;
		p.g.x = fra_prova(p.g.x + (int)(r % 81) - 40, 0, 959);
		p.g.y = fra_prova(p.g.y + (int)((r >> 3) % 121) - 60, 0, 543);
		if (r % 11 == 0)
			p.g.frecce = p.g.nuove = 1u << (r / 11 % 4);
		p.g.conferma = r % 37 == 0;
		p.g.senza_dito = r % 301 < 3;
		p.dt = r % 97 == 0 ? 0.1f : GIRO;
		if (r % 211 == 0)
			voci(&p, (int)(r / 211 % 4), 100u + r % 5, (int)(r % 13));
		giro(&p);
	}
}
