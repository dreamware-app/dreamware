/* SPDX-License-Identifier: AGPL-3.0-or-later
 * Il menu principale che si muove (dw/lista.h): posto delle voci, tasti, dito, corsa e fine corsa. */
#include "dw/lista.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#define PASSO 16.0f      /* 1/s: il 90% della strada in 150 ms, fermo in 300 */
#define FRENATA 7.0f     /* 1/s: la corsa dopo un lancio */
#define PASSO_CAT 11.0f  /* 1/s: da una categoria all'altra */
#define LANCIO 0.3f      /* px/ms: sotto, la lista lasciata va alla voce più vicina */
#define COLPO 380.0f     /* px/s: freccia contro la fine */
#define IN_CORSA 0.35f   /* voci: oltre, la lista sta ancora correndo e un tocco la ferma */
#define TRASCINA_CAT 90.0f /* px di dito per una categoria */
#define MOLLA_CAT 36.0f  /* px: fine corsa delle categorie */
#define VERSO_SU (-0.5f) /* da qui in su (in voci) una riga sta sopra la fila delle categorie */

static float fra(float v, float lo, float hi)
{
	return v < lo ? lo : v > hi ? hi : v;
}

static int fra_i(int v, int lo, int hi)
{
	return v < lo ? lo : v > hi ? hi : v;
}

/* ------------------------------------------------------------ molla */

void dw_molla_colpo(dw_molla *m, float v)
{
	m->v = fra(m->v + v, -900.0f, 900.0f);
}

void dw_molla_passo(dw_molla *m, float dt)
{
	if (m->tenuta) {
		m->v = 0.0f;
		return;
	}
	/* passi da al massimo 8 ms: la molla resta stabile anche con un fotogramma lento */
	for (float resto = dt; resto > 0.0f; resto -= 0.008f) {
		const float h = resto < 0.008f ? resto : 0.008f;
		m->v += (-320.0f * m->p - 26.0f * m->v) * h; /* ~18 rad/s, smorzamento 0,73: un rimbalzo appena */
		m->p += m->v * h;
	}
	if (fabsf(m->p) < 0.2f && fabsf(m->v) < 3.0f)
		m->p = m->v = 0.0f;
}

float dw_molla_resistenza(float d, float massimo, float k)
{
	const float a = massimo * (1.0f - expf(-fabsf(d) / k));
	return d < 0.0f ? -a : a;
}

/* ------------------------------------------------------------ dito */

int dw_dito_passo(dw_dito *d, bool giu, int x, int y)
{
	int e = DW_DITO_NIENTE;
	if (giu && !d->giu) {
		d->x0 = d->x = x;
		d->y0 = d->y = y;
		d->mosso = false;
		d->asse = 0;
		e = DW_DITO_GIU;
	} else if (giu && !d->ignora) {
		d->x = x;
		d->y = y;
		const int dx = x - d->x0, dy = y - d->y0;
		if (!d->mosso && dx * dx + dy * dy > DW_DITO_SOGLIA * DW_DITO_SOGLIA) {
			d->mosso = true;
			d->asse = abs(dx) > abs(dy) ? 'h' : 'v';
		}
		e = d->mosso ? DW_DITO_TRASCINA : DW_DITO_NIENTE;
	} else if (!giu && d->giu) {
		e = d->ignora ? DW_DITO_NIENTE : d->mosso ? DW_DITO_SU : DW_DITO_TOCCO;
		d->ignora = false;
	}
	d->giu = giu;
	return d->ignora ? DW_DITO_NIENTE : e;
}

void dw_dito_ignora(dw_dito *d, bool giu)
{
	d->giu = d->ignora = giu;
}

/* ------------------------------------------------------------ lista */

void dw_lista_inizia(dw_lista *l)
{
	memset(l, 0, sizeof(*l));
	l->premuta = -1;
	for (int c = 0; c < DW_LISTA_CAT; c++)
		l->passo[c] = PASSO;
}

static int sulla_barra(const dw_lista *l)
{
	const int n = l->n[l->cat];
	return fra_i((int)lroundf(l->pos[l->cat]), 0, n > 0 ? n - 1 : 0);
}

static uint32_t chiave_di(const dw_lista *l, int c, int j)
{
	return j >= 0 && j < l->n[c] ? l->chiave[c][j] : 0;
}

void dw_lista_voci(dw_lista *l, int c, const uint32_t *chiavi, int n)
{
	n = fra_i(n, 0, DW_LISTA_MAX);
	if (n == l->n[c] && memcmp(chiavi, l->chiave[c], (size_t)n * sizeof(*chiavi)) == 0)
		return;
	const int prima = l->voce[c];
	const uint32_t mia = l->mossa[c] || prima > 0 ? chiave_di(l, c, prima) : 0;
	int ora = -1;
	for (int j = 0; j < n && mia; j++)
		if (chiavi[j] == mia && (ora < 0 || abs(j - prima) < abs(ora - prima)))
			ora = j;
	memcpy(l->chiave[c], chiavi, (size_t)n * sizeof(*chiavi));
	l->n[c] = n;
	if (ora < 0) /* la prima volta, o la voce scelta non c'è più: quella che ne prende il posto */
		ora = fra_i(prima, 0, n > 0 ? n - 1 : 0);
	const float d = (float)(ora - prima);
	l->voce[c] = ora;
	/* la lista si sposta con la sua voce, senza che sullo schermo si muova niente sotto la barra */
	l->pos[c] = fra(l->pos[c] + d, 0.0f, n > 0 ? (float)(n - 1) : 0.0f);
	if (c == l->cat) {
		l->pos0 += d;
		l->vista = sulla_barra(l);
	}
}

void dw_lista_vai(dw_lista *l, int c, int voce)
{
	l->cat = fra_i(c, 0, DW_LISTA_CAT - 1);
	l->cat_pos = (float)l->cat;
	l->voce[l->cat] = fra_i(voce, 0, l->n[l->cat] > 0 ? l->n[l->cat] - 1 : 0);
	l->pos[l->cat] = (float)l->voce[l->cat];
	l->passo[l->cat] = PASSO;
	l->my[l->cat] = (dw_molla){0};
	l->mossa[l->cat] = true;
	l->trascina = false;
	l->vista = l->voce[l->cat];
}

/* Spostamento della fine corsa, in px: di più il nome uscirebbe dalla barra ferma */
static float elastico(const dw_lista *l, int c)
{
	return fra(l->my[c].p, -(float)DW_XMB_MOLLA, (float)DW_XMB_MOLLA);
}

/* La lista si ferma sulla voce che si vede: un tocco, o un tasto, durante la corsa */
static void ferma(dw_lista *l)
{
	l->voce[l->cat] = l->vista = sulla_barra(l);
	l->passo[l->cat] = PASSO;
	l->mossa[l->cat] = true;
}

static bool in_corsa(const dw_lista *l)
{
	return fabsf(l->pos[l->cat] - (float)l->voce[l->cat]) > IN_CORSA;
}

static void cambia_cat(dw_lista *l, int c)
{
	l->cat = c;
	l->vista = sulla_barra(l);
}

bool dw_lista_tocco_ripetuto(const dw_lista *l, uint32_t ms, int x, int y)
{
	const int dx = x - l->ultimo.x, dy = y - l->ultimo.y;
	return l->ultimo.c_e && ms - l->ultimo.ms < DW_LISTA_STESSO_MS && dx * dx + dy * dy < DW_LISTA_STESSO_PX * DW_LISTA_STESSO_PX;
}

static unsigned tasti(dw_lista *l, const dw_lista_giro *g)
{
	unsigned e = 0;
	/* le frecce laterali no: cambiando categoria la lista che esce finisce la sua corsa */
	const bool lanciata = l->passo[l->cat] == FRENATA && in_corsa(l);
	if (lanciata && ((g->frecce & (DW_LISTA_SU | DW_LISTA_GIU)) || g->conferma || g->altro)) {
		ferma(l);
		if (g->conferma) /* X ferma la corsa, come un tocco: non apre una voce che non si era scelta */
			return 0;
	}
	const int cat = l->cat;
	if ((g->frecce & DW_LISTA_DESTRA) && l->cat + 1 < DW_LISTA_CAT)
		cambia_cat(l, l->cat + 1);
	if ((g->frecce & DW_LISTA_SINISTRA) && l->cat > 0)
		cambia_cat(l, l->cat - 1);
	if (l->cat != cat) {
		e |= DW_LISTA_E_CATEGORIA;
		/* il dito appoggiato tirava la lista di prima, non questa */
		if (l->dito.giu)
			l->dito.ignora = true;
		l->trascina = false;
	}
	const int c = l->cat, n = l->n[c], prima = l->voce[c];
	if (g->frecce & (DW_LISTA_SU | DW_LISTA_GIU)) {
		if (l->trascina) { /* una freccia con il dito che tira: comanda la freccia */
			l->trascina = false;
			l->dito.ignora = true;
			ferma(l);
		}
		if ((g->frecce & DW_LISTA_GIU) && l->voce[c] + 1 < n)
			l->voce[c]++;
		if ((g->frecce & DW_LISTA_SU) && l->voce[c] > 0)
			l->voce[c]--;
		l->passo[c] = PASSO;
		l->mossa[c] = true;
		if (l->voce[c] != prima)
			e |= DW_LISTA_E_VOCE;
		l->vista = l->voce[c];
	}
	/* contro la fine un colpetto, alla pressione e non nelle ripetizioni: giù fa salire la lista */
	if ((g->nuove & DW_LISTA_DESTRA) && cat == DW_LISTA_CAT - 1)
		dw_molla_colpo(&l->mx, -COLPO);
	if ((g->nuove & DW_LISTA_SINISTRA) && cat == 0)
		dw_molla_colpo(&l->mx, COLPO);
	if (c == cat && (g->nuove & DW_LISTA_GIU) && n > 0 && prima == n - 1)
		dw_molla_colpo(&l->my[c], -COLPO);
	if (c == cat && (g->nuove & DW_LISTA_SU) && prima == 0)
		dw_molla_colpo(&l->my[c], COLPO);
	if (g->conferma && n > 0) {
		if (l->trascina) { /* X con il dito che tira: si apre la voce sulla barra, e dietro la finestra la lista va al suo posto */
			l->trascina = false;
			l->dito.ignora = true;
			ferma(l);
		}
		e |= DW_LISTA_E_APRI;
	}
	return e;
}

/* Il dito veloce accelera il passaggio fra le categorie: fattore 1 fino a 0,5 px/ms, poi fino a 2 */
static float svelto(float v)
{
	return fra(1.0f + (v - 0.5f) / 1.5f, 1.0f, 2.0f);
}

static void premuto(dw_lista *l, const dw_lista_giro *g)
{
	dw_dito *d = &l->dito;
	const int c = l->cat;
	/* subito dopo un tocco che ha spostato la lista un altro tocco non conta: un doppio tocco apre una voce sola */
	if (l->ultimo.c_e && l->ultimo.lontana && g->ms - l->ultimo.ms < DW_LISTA_PAUSA_MS) {
		d->ignora = true;
		return;
	}
	l->sul_messaggio = g->messaggio.w > 0 && dw_dentro(g->messaggio, d->x0, d->y0);
	l->base_x = d->x0;
	l->vx0 = d->x0;
	l->vy0 = d->y0;
	l->vx = l->vy = l->v_ms = 0.0f;
	l->ferma = in_corsa(l);
	if (l->ferma)
		ferma(l);
	/* la voce si decide adesso, quando il dito si appoggia */
	const int j = dw_lista_voce_a(l, d->x0, d->y0, g->wifi_x, g->cerca_x);
	l->toccata = chiave_di(l, c, j);
	l->stessa = !l->ferma && dw_lista_tocco_ripetuto(l, g->ms, d->x0, d->y0) && l->ultimo.cat == c &&
	            l->ultimo.chiave == chiave_di(l, c, l->voce[c]);
	if (l->stessa) /* la voce toccata è andata sulla barra, ma qui il dito intende ancora lei */
		l->toccata = l->ultimo.chiave;
}

static unsigned trascina(dw_lista *l)
{
	const dw_dito *d = &l->dito;
	const int c = l->cat, n = l->n[c];
	unsigned e = 0;
	if (d->asse == 'v') { /* la lista segue il dito: dito in su, voci dopo */
		if (!l->trascina) {
			l->trascina = true;
			l->pos0 = l->pos[c];
			l->y0 = d->y;
			l->mossa[c] = true;
		}
		const float fine = n > 0 ? (float)(n - 1) : 0.0f;
		float p = l->pos0 - (float)(d->y - l->y0) / DW_XMB_PASSO;
		const float oltre = p < 0.0f ? -p : p > fine ? fine - p : 0.0f;
		l->my[c].tenuta = oltre != 0.0f;
		l->my[c].p = dw_molla_resistenza(oltre * DW_XMB_PASSO, DW_XMB_MOLLA, 40.0f);
		l->pos[c] = fra(p, 0.0f, fine);
		l->voce[c] = sulla_barra(l);
		return 0;
	}
	const int dx = d->x - l->base_x;
	const int nc = c + (dx < 0 ? 1 : -1); /* dito verso sinistra: la categoria dopo, come le icone */
	l->mx.tenuta = dx != 0 && (nc < 0 || nc >= DW_LISTA_CAT);
	if (l->mx.tenuta) {
		l->mx.p = dw_molla_resistenza((float)dx, MOLLA_CAT, 90.0f);
	} else if ((float)abs(dx) >= TRASCINA_CAT / svelto(fabsf(l->vx))) {
		cambia_cat(l, nc);
		l->base_x = d->x;
		e = DW_LISTA_E_CATEGORIA;
	}
	return e;
}

/* Dito sollevato dopo aver tirato la lista: alla voce più vicina, o avanti da sola se lanciata, sempre fino a una voce */
static void lasciata(dw_lista *l)
{
	const int c = l->cat, n = l->n[c], ultima = n > 0 ? n - 1 : 0;
	l->trascina = false;
	const bool lancio = fabsf(l->vy) > LANCIO;
	const float meta = l->pos[c] - (lancio ? l->vy * 1000.0f / FRENATA / DW_XMB_PASSO : 0.0f);
	const int m = (int)lroundf(fra(meta, -100.0f, 100.0f));
	l->voce[c] = fra_i(m, 0, ultima);
	l->passo[c] = lancio && l->voce[c] == m ? FRENATA : PASSO;
	if (lancio && l->voce[c] != m) { /* la corsa sbatte contro la fine */
		const float verso = l->vy > 0.0f ? 1.0f : -1.0f;
		if (l->my[c].p * verso < DW_XMB_MOLLA / 2)
			dw_molla_colpo(&l->my[c], verso * fra(fabsf(l->vy) * 250.0f, 0.0f, COLPO));
	}
}

static unsigned toccato(dw_lista *l, const dw_lista_giro *g)
{
	const dw_dito *d = &l->dito;
	const int c = l->cat;
	if (l->sul_messaggio)
		return DW_LISTA_E_MESSAGGIO;
	if (l->ferma)
		return 0;
	if (l->toccata) {
		/* c'è ancora la stessa voce? Se la lista è cambiata sotto il dito non si apre niente */
		const int j = l->stessa ? l->voce[c] : dw_lista_voce_a(l, d->x0, d->y0, g->wifi_x, g->cerca_x);
		if (j < 0 || chiave_di(l, c, j) != l->toccata)
			return 0;
		l->ultimo.c_e = true;
		l->ultimo.lontana = j != l->voce[c];
		l->ultimo.ms = g->ms;
		l->ultimo.chiave = l->toccata;
		l->ultimo.cat = c;
		l->ultimo.x = d->x0;
		l->ultimo.y = d->y0;
		l->voce[c] = l->vista = j;
		l->passo[c] = PASSO;
		l->mossa[c] = true;
		return DW_LISTA_E_APRI;
	}
	if (c == 0 && g->cerca_x >= 0 && d->x0 >= g->cerca_x && d->y0 >= DW_SCHERMO_H - DW_XMB_CERCA_H)
		return DW_LISTA_E_CERCA;
	if (d->y0 >= DW_XMB_CAT_SU && d->y0 < DW_XMB_CAT_GIU) {
		const int i = (int)lroundf(l->cat_pos + (float)(d->x0 - DW_XMB_CAT_X) / DW_XMB_CAT_PASSO);
		if (i >= 0 && i < DW_LISTA_CAT && i != c) {
			cambia_cat(l, i);
			return DW_LISTA_E_CATEGORIA;
		}
	}
	return 0;
}

void dw_lista_dito_via(dw_lista *l, bool giu)
{
	dw_dito_ignora(&l->dito, giu);
	l->premuta = -1;
	if (l->trascina) {
		l->trascina = false;
		ferma(l);
	}
}

unsigned dw_lista_comandi(dw_lista *l, const dw_lista_giro *g)
{
	unsigned e = tasti(l, g);
	if (g->senza_dito) {
		dw_lista_dito_via(l, g->giu); /* standby con il dito che tira: la lista va alla voce più vicina */
	} else {
		switch (dw_dito_passo(&l->dito, g->giu, g->x, g->y)) {
		case DW_DITO_GIU:
			premuto(l, g);
			break;
		case DW_DITO_TRASCINA:
			e |= trascina(l);
			break;
		case DW_DITO_SU:
			if (l->trascina)
				lasciata(l);
			break;
		case DW_DITO_TOCCO:
			e |= toccato(l, g);
			break;
		}
	}
	dw_dito *d = &l->dito;
	if (d->giu && !d->ignora) { /* velocità del dito, media mobile */
		l->v_ms += g->dt * 1000.0f;
		if (l->v_ms >= 4.0f) {
			l->vx = 0.5f * l->vx + 0.5f * (float)(d->x - l->vx0) / l->v_ms;
			l->vy = 0.5f * l->vy + 0.5f * (float)(d->y - l->vy0) / l->v_ms;
			l->vx0 = d->x;
			l->vy0 = d->y;
			l->v_ms = 0.0f;
		}
	} else {
		l->mx.tenuta = false; /* dito sollevato: le molle riportano tutto a posto */
		for (int c = 0; c < DW_LISTA_CAT; c++)
			l->my[c].tenuta = false;
	}
	l->premuta = -1;
	if (d->giu && !d->ignora && !d->mosso && !l->ferma && !l->sul_messaggio && l->toccata)
		for (int j = 0; j < l->n[l->cat]; j++)
			if (l->chiave[l->cat][j] == l->toccata && j != l->voce[l->cat])
				l->premuta = j;
	if (l->vista != sulla_barra(l) && (l->trascina || l->passo[l->cat] == FRENATA)) {
		l->vista = sulla_barra(l); /* un suono per ogni voce che passa sulla barra, col dito o in corsa */
		e |= DW_LISTA_E_VOCE;
	}
	return e;
}

void dw_lista_muovi(dw_lista *l, float dt)
{
	dw_molla_passo(&l->mx, dt);
	l->cat_pos += ((float)l->cat - l->cat_pos) * (1.0f - expf(-dt * PASSO_CAT));
	if (fabsf(l->cat_pos - (float)l->cat) < 0.001f)
		l->cat_pos = (float)l->cat;
	for (int c = 0; c < DW_LISTA_CAT; c++) {
		dw_molla_passo(&l->my[c], dt);
		if (c == l->cat && l->trascina)
			continue; /* la tiene il dito */
		const float meta = (float)l->voce[c];
		l->pos[c] += (meta - l->pos[c]) * (1.0f - expf(-dt * l->passo[c]));
		if (fabsf(l->pos[c] - meta) < 0.001f) {
			l->pos[c] = meta;
			l->passo[c] = PASSO;
		}
	}
}

/* ------------------------------------------------------------ disegno */

int dw_lista_cat_vista(const dw_lista *l, float *quanto)
{
	const int c = fra_i((int)lroundf(l->cat_pos), 0, DW_LISTA_CAT - 1);
	*quanto = fra(1.0f - fabsf(l->cat_pos - (float)c) * 2.0f, 0.0f, 1.0f);
	return c;
}

/* Riga di base di una voce sotto la fila, a d voci dalla barra */
static float sotto(const dw_lista *l, int c, float d)
{
	return (float)DW_XMB_RIGA + d * DW_XMB_PASSO + elastico(l, c);
}

bool dw_lista_posto(const dw_lista *l, int c, int j, const float sopra[2], dw_lista_riga *r)
{
	const float d = (float)j - l->pos[c];
	if (j < 0 || j >= l->n[c])
		return false;
	r->stretta = 0.0f;
	r->sopra = d <= VERSO_SU;
	float base;
	if (!r->sopra) {
		/* quella che sta salendo si vede solo dentro la barra; in basso si spegne entrando nella fascia */
		base = sotto(l, c, d);
		r->vede = d < 0.0f ? 0.0f : fra(((float)(DW_XMB_FASCIA + DW_XMB_SU) - base) / DW_XMB_BARRA_H, 0.0f, 1.0f);
	} else {
		if (d > -1.0f) { /* sbuca da dietro la fila e si accende salendo */
			base = (float)DW_XMB_PRIMA + (d + 1.0f) * DW_XMB_PASSO;
			r->vede = sopra[0] * fra((-d - 0.5f) / 0.5f, 0.0f, 1.0f);
		} else if (d > -2.0f) { /* dalla riga sopra la fila a quella dell'ora, lasciando il sottotitolo */
			const float k = -1.0f - d;
			base = (float)DW_XMB_PRIMA + (float)(DW_XMB_PRIMA2 - DW_XMB_PRIMA) * k;
			r->vede = sopra[0] + (sopra[1] - sopra[0]) * k;
			r->stretta = k;
		} else {
			base = (float)DW_XMB_PRIMA2 + (d + 2.0f) * DW_XMB_PASSO;
			r->vede = sopra[1] * fra(1.0f - (-2.0f - d) * 2.0f, 0.0f, 1.0f);
			r->stretta = 1.0f;
		}
		base += elastico(l, c) / 2.0f;
	}
	r->base = (int)lroundf(base);
	return r->vede > 0.01f;
}

bool dw_lista_in_barra(const dw_lista *l, int c, int j, int *base)
{
	const float d = (float)j - l->pos[c];
	*base = (int)lroundf(sotto(l, c, d));
	return j >= 0 && j < l->n[c] && fabsf(d) < 1.3f;
}

int dw_lista_alto_fine(int wifi_x)
{
	const int fine = wifi_x - DW_XMB_ARIA_WIFI;
	return fine < DW_XMB_TOCCO_X + DW_XMB_ALTO_W ? fine : DW_XMB_TOCCO_X + DW_XMB_ALTO_W;
}

dw_rett dw_lista_zona(const dw_lista *l, int j, int wifi_x)
{
	const dw_rett niente = {0, 0, 0, 0};
	const int c = l->cat;
	if (j < 0 || j >= l->n[c] || (int)lroundf(l->cat_pos) != c)
		return niente;
	const float d = (float)j - l->pos[c];
	if (d <= VERSO_SU) { /* le due voci sopra la fila; a metà del passaggio non si toccano */
		if (d > -0.75f || d < -2.25f)
			return niente;
		if (d > -1.5f)
			return (dw_rett){DW_XMB_TOCCO_X, DW_XMB_ALTO, DW_XMB_TOCCO_W, DW_XMB_CAT_SU - DW_XMB_ALTO};
		const int w = dw_lista_alto_fine(wifi_x) - DW_XMB_TOCCO_X;
		return w <= 0 ? niente : (dw_rett){DW_XMB_TOCCO_X, 0, w, DW_XMB_ALTO};
	}
	const int y = (int)lroundf(sotto(l, c, d)) - DW_XMB_SU - 2;
	if (y > DW_XMB_FASCIA - 20)
		return niente; /* ne spunta troppo poco */
	const int su = y < DW_XMB_CAT_GIU ? DW_XMB_CAT_GIU : y, giu = y + DW_XMB_PASSO < DW_XMB_FASCIA ? y + DW_XMB_PASSO : DW_XMB_FASCIA;
	return giu <= su ? niente : (dw_rett){DW_XMB_TOCCO_X, su, DW_XMB_TOCCO_W, giu - su};
}

int dw_lista_voce_a(const dw_lista *l, int x, int y, int wifi_x, int cerca_x)
{
	if (l->cat == 0 && cerca_x >= 0 && x >= cerca_x && y >= DW_SCHERMO_H - DW_XMB_CERCA_H)
		return -1; /* l'angolo di "cerca le PS5" */
	for (int j = 0; j < l->n[l->cat]; j++)
		if (dw_dentro(dw_lista_zona(l, j, wifi_x), x, y))
			return j;
	return -1;
}
