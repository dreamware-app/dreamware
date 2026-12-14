/* SPDX-License-Identifier: AGPL-3.0-or-later
 * Dreamware Aggiornamento (DRMW00002) — menu di emergenza. Compare quando l'app si apre dalla bolla senza
 * nessuna richiesta valida, quando lo chiede il client e dopo un lavoro che ha
 * bisogno dell'utente (main.c: allora comincia con un avviso). In alto il titolo e la versione installata di
 * Dreamware (versione.txt) con accanto quella che si può rimettere, a destra del titolo la batteria, lo stesso
 * indicatore della barra in alto del client (percentuale, icona, fulmine in carica; nessuna ora), letta a ogni
 * giro come nel client (nascosta se non si legge; con "batt ..." dal PC, SOLO SVILUPPO, una finta per le
 * catture); le voci: Apri Dreamware, Ripristina la versione precedente (conferma, oppure l'avviso che non
 * c'è), Riavvia la PSVITA, Spegni la PSVITA, e in cima "Continua l'aggiornamento" solo con un'installazione o
 * un ritorno indietro a metà; in basso la fascia con i tasti e "Dreamware Update <versione>".
 *
 * Tasti: su e giù (tenuti si ripetono) e X; O nel menu non fa niente. Nelle finestre X conferma (o chiude
 * l'avviso) e O annulla (o chiude l'avviso).
 *
 * Tocco, la stessa regola del client (vita/client/main.c: menu in gioco e finestre), così l'utente trova
 * lo stesso comportamento: il dito appoggiato su una voce la sceglie subito, e il tocco (dito sollevato
 * senza essersi spostato) sulla stessa voce vale X; un pulsante delle finestre si accende sotto il dito e
 * vale se il dito si solleva sopra lo stesso pulsante su cui si era appoggiato (scivolando fuori si annulla
 * il gesto); per i primi 350 ms di una finestra niente risposte, né tasti né tocchi (un doppio tocco o un
 * doppio X sulla voce non conferma senza che la si sia letta); il dito già appoggiato quando si apre o si
 * chiude una finestra non conta finché non si solleva. Uno standby (o un ritorno dalla LiveArea) con una
 * finestra aperta la chiude come Annulla: al risveglio un X non spegne la PSVITA.
 *
 * Niente blocchi (il tasto PS resta libero: non è un'installazione), nessun file di Dreamware toccato: legge
 * ux0:app/DRMW00001/versione.txt e lo stato dell'aggiornamento (installa.c, agi_per_menu). Installare e tornare
 * indietro li fa main.c dopo l'uscita dal menu. Si ridisegna solo quando cambia qualcosa. Testi e finestre in
 * menu_logica.h, nella lingua di lingua.c.
 */
#include "menu.h"

#include "ag_percorsi.h" /* AG_VERSIONE_DREAMWARE */
#include "aggiorna.h"
#include "installa.h"
#include "lingua.h"
#include "schermo.h"

#include "dw/log.h"

#include <psp2/ctrl.h>
#include <psp2/kernel/threadmgr.h>
#include <psp2/power.h>
#include <psp2/touch.h>

#include <stdio.h>
#include <string.h>

/* tema Grafite, piatto, come il client (THEMES[0] in vita/client/main.c) */
#define C_FONDO GFX_RGB(52, 53, 56)
#define C_TESTO GFX_RGB(242, 240, 234)
#define C_VOCE GFX_RGB(200, 200, 196)  /* voci non scelte, righe delle finestre */
#define C_SOTTO GFX_RGB(160, 161, 158) /* sottotitoli, versione */
#define C_BARRA GFX_RGB(194, 194, 190) /* barra di selezione, opaca */
#define C_BARRA_TESTO GFX_RGB(42, 43, 45)
#define C_BARRA_SOTTO GFX_RGB(74, 76, 80)
#define C_TACCA GFX_RGB(226, 36, 60) /* tacca a sinistra della barra: il rosso del logo (categoria Dreamware) */
#define C_RIQUADRO GFX_RGB(66, 68, 72)
#define C_BORDO GFX_RGB(194, 194, 190)
#define C_PULSANTE GFX_RGB(88, 90, 95)
#define C_PREMUTO_TESTO GFX_RGB(30, 31, 33) /* testo scuro sul pulsante premuto, del colore del suo tasto */
#define C_VELO GFX_RGB(24, 25, 27)          /* scurimento dietro le finestre */
#define C_VELO_A 170
#define C_FASCIA GFX_RGB(40, 41, 44)
#define C_CROCE GFX_RGB(96, 136, 232)
#define C_CERCHIO GFX_RGB(234, 60, 72)
#define C_FULMINE GFX_RGB(243, 195, 0) /* batteria in carica: il giallo del logo (accent[2]) */

/* riempimento della batteria per classe (AGM_BATT_*): testo, warn, danger, ok del tema */
static const uint32_t C_BATT[AGM_BATT_CLASSI] = {C_TESTO, GFX_RGB(243, 195, 0), GFX_RGB(234, 60, 72),
                                                 GFX_RGB(0, 196, 140)};
#define BATT_A 230 /* contorno, piolo e percentuale un po' trasparenti, come nel client */

#define TACCA_W 6
#define BORDO_W 2
#define FASCIA_BASE (AGM_SCR_H - 18) /* riga di base dei testi della fascia */
#define PASSO_US 16000               /* un giro ogni ~16 ms: tasti e tocchi a 60 Hz */

static const char *const NOMI_VOCI[AGM_V_N] = {"Continua l'aggiornamento", "Apri Dreamware",
                                                "Ripristina la versione precedente", "Riavvia la PSVITA",
                                                "Spegni la PSVITA"}; /* per il registro */
static const char *const NOMI_BATT[AGM_BATT_CLASSI] = {"bianco", "giallo (20% o meno)", "rosso (10% o meno)",
                                                       "verde (in carica)"}; /* per il registro */

typedef struct {
	int lingua;
	char versione[AGM_VERSIONE_MAX + 1]; /* "" = sconosciuta */
	agi_stato_menu stato; /* aggiornamento a metà, versione precedente */
	int voci[AGM_V_N], n, sel;
	int finestra;       /* AGM_F_* */
	int premuto;        /* pulsante della finestra sotto il dito (AGM_P_*) */
	uint64_t aperta_ms; /* apertura della finestra (tempo del processo) */
	unsigned risvegli0; /* risvegli dallo standby all'apertura della finestra */
	/* batteria a schermo: batt_ok = letta e mostrata; batt_errore = lettura fallita già scritta nel registro */
	bool batt_ok, batt_carica, batt_errore;
	int batt_pct;
} vista;

static const char *T(const vista *v, int id)
{
	return agm_testo(v->lingua, id);
}

/* ------------------------------------------------------------ dati */

/* versione installata di Dreamware da ux0:app/DRMW00001/versione.txt ("" = sconosciuta) */
static void versione_installata(char *out, size_t cap)
{
	char b[256];
	int n = ag_read_small(AG_VERSIONE_DREAMWARE, b, sizeof(b));
	if (n > 0 && agm_versione_da_testo(b, out, cap)) {
		DW_LOGI("aggiorna: menu: versione installata di Dreamware %s", out);
		return;
	}
	out[0] = '\0';
	if (n < 0)
		DW_LOGW("aggiorna: menu: %s non letto (0x%08x): versione sconosciuta", AG_VERSIONE_DREAMWARE, (unsigned)n);
	else
		DW_LOGW("aggiorna: menu: %s vuoto o senza una versione valida: versione sconosciuta", AG_VERSIONE_DREAMWARE);
}

/* Batteria come la legge il client (draw_top in vita/client/main.c), o quella finta di "batt ..." dal PC
 * (SOLO SVILUPPO). true = cambia qualcosa a schermo: comparsa, percentuale o carica (e con loro il colore).
 * Una percentuale non valida nasconde l'indicatore (una riga nel registro, la prima volta); nel registro
 * anche la prima lettura e ogni cambio di colore. */
static bool batteria_leggi(vista *v)
{
	int pct = -1;
	bool carica = false, finta = ag_batt_finta(&pct, &carica);
	if (!finta) {
		pct = scePowerGetBatteryLifePercent();
		carica = scePowerIsBatteryCharging() != 0;
	}
	if (!agm_batt_valida(pct)) {
		if (!v->batt_errore)
			DW_LOGW("aggiorna: menu: batteria non letta (0x%08x): indicatore nascosto", (unsigned)pct);
		v->batt_errore = true;
		bool c = v->batt_ok;
		v->batt_ok = false;
		return c;
	}
	if (v->batt_ok && pct == v->batt_pct && carica == v->batt_carica)
		return false;
	int classe = agm_batt_classe(pct, carica);
	if (!v->batt_ok || classe != agm_batt_classe(v->batt_pct, v->batt_carica))
		DW_LOGI("aggiorna: menu: batteria%s %d%%, indicatore %s", finta ? " finta" : "", pct, NOMI_BATT[classe]);
	v->batt_ok = true;
	v->batt_pct = pct;
	v->batt_carica = carica;
	return true;
}

/* ------------------------------------------------------------ disegno */

static int centro_x(fnt_face *f, const char *t)
{
	return (AGM_SCR_W - fnt_measure(f, t)) / 2;
}

/* Batteria in alto a destra (posto e colori in menu_logica.h), disegnata come draw_battery e draw_top del
 * client: contorno di quattro rettangoli e piolo un po' trasparenti, riempimento pieno, percentuale nel font
 * di sistema da 21 px, fulmine giallo a sinistra in carica. */
static void disegna_batteria(ags *s, const vista *v)
{
	gfx_surface *r = &s->ram;
	char t[8];
	agm_batt_testo(v->batt_pct, t, sizeof(t));
	agm_batt_posto p = agm_batt_misure(fnt_measure(s->stato, t), v->batt_carica);
	fnt_draw(r, s->stato, p.testo_x, AGM_BATT_BASE, t, C_TESTO, BATT_A);
	const int x = p.icona_x, y = p.icona_y, w = AGM_BATT_W, h = AGM_BATT_H, k = AGM_BATT_T;
	gfx_fill_blend(r, x, y, w, k, C_TESTO, BATT_A);
	gfx_fill_blend(r, x, y + h - k, w, k, C_TESTO, BATT_A);
	gfx_fill_blend(r, x, y, k, h, C_TESTO, BATT_A);
	gfx_fill_blend(r, x + w - k, y, k, h, C_TESTO, BATT_A);
	gfx_fill_blend(r, x + w, y + 5, AGM_BATT_PIOLO, h - 10, C_TESTO, BATT_A); /* piolo */
	int fw = agm_batt_pieno(v->batt_pct);
	if (fw > 0)
		gfx_fill(r, x + k + 1, y + k + 1, fw, h - 2 * k - 2, C_BATT[agm_batt_classe(v->batt_pct, v->batt_carica)]);
	if (v->batt_carica)
		ags_fulmine(s, p.fulmine_cx, p.fulmine_cy, C_FULMINE);
}

/* All'apertura, nel registro: dove sta la batteria nel caso più largo (100% in carica) e dove finisce il
 * titolo nelle due lingue; un avviso se starebbero a meno di AGM_BATT_ARIA_TITOLO px. */
static void batteria_controlla_posto(ags *s)
{
	if (!s->ram.px || !s->font)
		return;
	char t[8];
	agm_batt_testo(100, t, sizeof(t));
	agm_batt_posto p = agm_batt_misure(fnt_measure(s->stato, t), true);
	int it = AGM_TESTO_X + fnt_measure(s->title, agm_testo(AGM_IT, AGM_T_TITOLO));
	int en = AGM_TESTO_X + fnt_measure(s->title, agm_testo(AGM_EN, AGM_T_TITOLO));
	int fine = it > en ? it : en;
	if (fine + AGM_BATT_ARIA_TITOLO > p.sinistra)
		DW_LOGW("aggiorna: menu: batteria da x=%d troppo vicina al titolo (fino a x=%d in italiano, %d in inglese)",
		        p.sinistra, it, en);
	else
		DW_LOGI("aggiorna: menu: batteria da x=%d a %d (100%% in carica), titolo fino a x=%d in italiano e %d in "
		        "inglese",
		        p.sinistra, AGM_BATT_DESTRA, it, en);
}

/* pulsante pieno con il simbolo del tasto e la scritta; premuto: del colore del suo tasto, testo scuro */
static void disegna_pulsante(ags *s, int x, char tasto, const char *testo, bool premuto)
{
	uint32_t ct = tasto == 'X' ? C_CROCE : C_CERCHIO;
	gfx_fill(&s->ram, x, AGM_PUL_Y, AGM_PUL_W, AGM_PUL_H, premuto ? ct : C_PULSANTE);
	const int kw = 20, gap = 10; /* posto del simbolo, spazio fra simbolo e scritta */
	int lw = fnt_measure(s->body, testo);
	int tx = x + (AGM_PUL_W - kw - gap - lw) / 2, cy = AGM_PUL_Y + AGM_PUL_H / 2;
	ags_simbolo(s, tasto, tx + kw / 2, cy, premuto ? C_PREMUTO_TESTO : ct);
	fnt_draw(&s->ram, s->body, tx + kw + gap, cy + 8, testo, premuto ? C_PREMUTO_TESTO : C_TESTO, 255);
}

static void disegna_finestra(ags *s, const vista *v)
{
	gfx_surface *r = &s->ram;
	const agm_finestra *f = &AGM_FINESTRE[v->finestra];
	char titolo[64];
	agm_componi(titolo, sizeof(titolo), v->lingua, f->titolo, v->stato.versione, 0, 0);
	const bool perde = f->riga1 == AGM_T_TORNARE_RIGA && v->stato.perde;
	const char *r1 = T(v, perde ? AGM_T_TORNARE_PERDE : f->riga1), *r2 = f->riga2 >= 0 ? T(v, f->riga2) : NULL;
	gfx_fill_blend(r, 0, 0, AGM_SCR_W, AGM_FASCIA_Y, C_VELO, C_VELO_A);
	gfx_fill(r, AGM_FIN_X, AGM_FIN_Y, AGM_FIN_W, AGM_FIN_H, C_BORDO);
	gfx_fill(r, AGM_FIN_X + BORDO_W, AGM_FIN_Y + BORDO_W, AGM_FIN_W - 2 * BORDO_W, AGM_FIN_H - 2 * BORDO_W, C_RIQUADRO);
	fnt_draw(r, s->title, centro_x(s->title, titolo), AGM_FIN_Y + 58, titolo, C_TESTO, 255);
	fnt_draw(r, s->body, centro_x(s->body, r1), AGM_FIN_Y + 102, r1, C_VOCE, 255);
	if (r2)
		fnt_draw(r, s->body, centro_x(s->body, r2), AGM_FIN_Y + 134, r2, C_VOCE, 255);
	if (f->npuls == 1) {
		disegna_pulsante(s, AGM_PUL_X_UNO, 'X', T(v, AGM_T_OK), v->premuto == AGM_P_SI);
	} else {
		disegna_pulsante(s, AGM_PUL_X_SI, 'X', T(v, AGM_T_SI), v->premuto == AGM_P_SI);
		disegna_pulsante(s, AGM_PUL_X_NO, 'O', T(v, AGM_T_ANNULLA), v->premuto == AGM_P_NO);
	}
}

static void disegna(const vista *v)
{
	ags *s = &g_schermo;
	gfx_surface *r = &s->ram;
	if (!r->px)
		return;
	gfx_fill(r, 0, 0, AGM_SCR_W, AGM_SCR_H, C_FONDO);
	fnt_draw(r, s->title, AGM_TESTO_X, AGM_TITOLO_Y, T(v, AGM_T_TITOLO), C_TESTO, 255);
	if (v->batt_ok)
		disegna_batteria(s, v);
	char riga[128];
	agm_riga_versione(riga, sizeof(riga), v->lingua, v->versione, v->stato.versione);
	fnt_draw(r, s->body, AGM_TESTO_X, AGM_VERSIONE_Y, riga, C_SOTTO, 255);
	for (int i = 0; i < v->n; i++) {
		int y = agm_riga_y(i);
		bool scelta = i == v->sel;
		if (scelta) {
			gfx_fill(r, AGM_LISTA_X, y, AGM_LISTA_W, AGM_RIGA_H, C_BARRA);
			gfx_fill(r, AGM_LISTA_X, y, TACCA_W, AGM_RIGA_H, C_TACCA);
		}
		fnt_draw(r, scelta ? s->body_bold : s->body, AGM_TESTO_X, y + 29, T(v, agm_voce_titolo(v->voci[i])),
		         scelta ? C_BARRA_TESTO : C_VOCE, 255);
		fnt_draw(r, s->small, AGM_TESTO_X, y + 53, T(v, agm_voce_sotto(v->voci[i])), scelta ? C_BARRA_SOTTO : C_SOTTO,
		         255);
	}
	int fascia = AGM_T_FASCIA_MENU;
	if (v->finestra != AGM_F_NESSUNA) {
		disegna_finestra(s, v);
		fascia = AGM_FINESTRE[v->finestra].npuls == 1 ? AGM_T_FASCIA_AVVISO : AGM_T_FASCIA_CONFERMA;
	}
	/* fascia in basso (mai scurita: dice i tasti della finestra aperta) */
	gfx_fill(r, 0, AGM_FASCIA_Y, AGM_SCR_W, AGM_FASCIA_H, C_FASCIA);
	ags_testo_tasti(s, s->small, AGS_PX_PICCOLO, AGM_LISTA_X, FASCIA_BASE, T(v, fascia), C_TESTO, 230, C_CROCE,
	                C_CERCHIO, true);
	char nome[64];
	const char *ver = ag_versione(); /* dal suo versione.txt; sconosciuta: solo il nome */
	snprintf(nome, sizeof(nome), "%s%s%s", T(v, AGM_T_APP), ver[0] ? " " : "", ver);
	fnt_draw(r, s->small, AGM_LISTA_X + AGM_LISTA_W - fnt_measure(s->small, nome), FASCIA_BASE, nome, C_SOTTO, 255);
	ags_presenta(s);
}

/* ------------------------------------------------------------ tasti e tocco */

static bool tocco_leggi(int *x, int *y)
{
	SceTouchData td;
	memset(&td, 0, sizeof(td));
	if (sceTouchPeek(SCE_TOUCH_PORT_FRONT, &td, 1) <= 0 || td.reportNum == 0)
		return false;
	*x = td.report[0].x / 2; /* il pannello è 1920x1088 */
	*y = td.report[0].y / 2;
	return true;
}

static uint64_t ora_ms(void)
{
	return proc_us() / 1000;
}

/* "stato" dal PC: dove si è nel menu */
static void stato_menu(const vista *v)
{
	ag_stato_testo("menu di emergenza: voce %d di %d (%s), finestra %s", v->sel + 1, v->n, NOMI_VOCI[v->voci[v->sel]],
	               AGM_FINESTRE[v->finestra].nome);
}

static void apri_finestra(vista *v, agm_tocco *t, int f)
{
	v->finestra = f;
	v->premuto = AGM_P_NESSUNO;
	v->aperta_ms = ora_ms();
	v->risvegli0 = ag_risvegli();
	int x = 0, y = 0;
	agm_tocco_ignora(t, tocco_leggi(&x, &y)); /* il dito della voce non conta per i pulsanti */
	DW_LOGI("aggiorna: menu: finestra \"%s\"", AGM_FINESTRE[f].nome);
}

static void chiudi_finestra(vista *v, agm_tocco *t, const char *come)
{
	DW_LOGI("aggiorna: menu: finestra \"%s\" chiusa (%s)", AGM_FINESTRE[v->finestra].nome, come);
	v->finestra = AGM_F_NESSUNA;
	v->premuto = AGM_P_NESSUNO;
	int x = 0, y = 0;
	agm_tocco_ignora(t, tocco_leggi(&x, &y)); /* né il dito del pulsante per le voci */
}

/* ------------------------------------------------------------ menu */

int agm_menu(int avviso)
{
	static vista v;
	memset(&v, 0, sizeof(v));
	v.lingua = ag_lingua();
	versione_installata(v.versione, sizeof(v.versione));
	agi_per_menu(&v.stato);
	ags_menu_init(&g_schermo);
	batteria_controlla_posto(&g_schermo);
	int rt = sceTouchSetSamplingState(SCE_TOUCH_PORT_FRONT, SCE_TOUCH_SAMPLING_STATE_START);
	if (rt < 0)
		DW_LOGW("aggiorna: menu: tocco non avviato (0x%08x): solo i tasti", (unsigned)rt);
	v.n = agm_voci(v.stato.interrotto, v.voci, AGM_V_N);
	v.sel = 0;
	v.finestra = AGM_F_NESSUNA;
	/* giornale, Continua e versione precedente li ha già scritti agi_per_menu */
	dwi_log("menu di emergenza aperto: versione installata %s, testi in %s", v.versione[0] ? v.versione : "sconosciuta",
	        v.lingua == AGM_IT ? "italiano" : "inglese");
	ag_menu_attivo(true);

	/* tasti e dito già tenuti all'apertura (X della bolla, dito sulla LiveArea) non contano */
	SceCtrlData pad;
	memset(&pad, 0, sizeof(pad));
	sceCtrlPeekBufferPositive(0, &pad, 1);
	unsigned prec = pad.buttons;
	agm_ripeti rip;
	rip.prec = prec & (SCE_CTRL_UP | SCE_CTRL_DOWN);
	rip.prossima_ms = UINT64_MAX; /* una freccia tenuta dall'apertura non si ripete finché non si rilascia */
	agm_tocco t;
	memset(&t, 0, sizeof(t));
	int tx = 0, ty = 0;
	agm_tocco_ignora(&t, tocco_leggi(&tx, &ty));
	int riga_premuta = -1; /* voce sotto il dito all'appoggio */
	bool sporco = true;
	int fa = agm_finestra_avviso(avviso); /* com'è finito il lavoro appena fatto */
	if (fa != AGM_F_NESSUNA)
		apri_finestra(&v, &t, fa);

	for (;;) {
		bool pc = ag_servizio(); /* serve in tutte e due le build: vede i risvegli */
#if DW_AGG_SVILUPPO
		if (pc)
			DW_LOGI("aggiorna: menu: fine e stop dal PC non chiudono il menu (\"menu ok\" su Apri Dreamware)");
#else
		(void)pc; /* sempre false: niente PC */
#endif
		int cmd = ag_comando_menu();
		uint64_t ora = ora_ms();
		/* batteria a ogni giro, come il client a ogni frame (anche al ritorno da uno standby o dalla LiveArea,
		 * e subito dopo un "batt ..." dal PC); ridisegno solo se cambia */
		if (batteria_leggi(&v))
			sporco = true;
		memset(&pad, 0, sizeof(pad));
		unsigned b = sceCtrlPeekBufferPositive(0, &pad, 1) >= 0 ? pad.buttons : 0;
		unsigned premuti = b & ~prec;
		prec = b;
		unsigned passo = agm_ripeti_passo(&rip, b & (SCE_CTRL_UP | SCE_CTRL_DOWN), ora);
		bool giu = tocco_leggi(&tx, &ty);
		int ev = agm_tocco_passo(&t, giu, tx, ty);

		if (v.finestra != AGM_F_NESSUNA) {
			if (ag_risvegli() != v.risvegli0) {
				/* standby (o ritorno dalla LiveArea) con la finestra aperta: come Annulla, prima dei tasti */
				chiudi_finestra(&v, &t, "come Annulla: risveglio");
				sporco = true;
			} else {
				bool giovane = ora - v.aperta_ms < AGM_GIOVANE_MS;
				if (giovane)
					premuti = 0;
				if (ev == AGM_T_PREME && giovane) {
					t.ignora = true; /* tutto il gesto */
					ev = AGM_T_NIENTE;
				}
				const agm_finestra *f = &AGM_FINESTRE[v.finestra];
				int np = f->npuls;
				int sotto = t.giu && !t.ignora ? agm_pulsante_a(t.x, t.y, np) : AGM_P_NESSUNO;
				if (sotto != v.premuto) {
					v.premuto = sotto;
					sporco = true;
				}
				if (ev == AGM_T_TOCCO || ev == AGM_T_FINE) {
					int bt = agm_pulsante_a(t.x, t.y, np);
					if (bt != AGM_P_NESSUNO && bt == agm_pulsante_a(t.x0, t.y0, np))
						premuti |= bt == AGM_P_SI ? SCE_CTRL_CROSS : SCE_CTRL_CIRCLE;
				}
				if (cmd == AGC_OK)
					premuti |= SCE_CTRL_CROSS;
				else if (cmd == AGC_INDIETRO)
					premuti |= SCE_CTRL_CIRCLE;
				if (np == 1) {
					if (premuti & (SCE_CTRL_CROSS | SCE_CTRL_CIRCLE)) {
						chiudi_finestra(&v, &t, (premuti & SCE_CTRL_CROSS) ? "X" : "O");
						sporco = true;
					}
				} else if (premuti & SCE_CTRL_CROSS) {
					DW_LOGI("aggiorna: menu: \"%s\" confermato", f->nome);
					ag_menu_attivo(false);
					return f->esci;
				} else if (premuti & SCE_CTRL_CIRCLE) {
					chiudi_finestra(&v, &t, "Annulla");
					sporco = true;
				}
			}
		} else {
			if (cmd == AGC_SU)
				passo |= SCE_CTRL_UP;
			else if (cmd == AGC_GIU)
				passo |= SCE_CTRL_DOWN;
			else if (cmd == AGC_OK)
				premuti |= SCE_CTRL_CROSS;
			else if (cmd == AGC_INDIETRO)
				premuti |= SCE_CTRL_CIRCLE;
			int prima = v.sel;
			if (passo & SCE_CTRL_DOWN)
				v.sel = agm_muovi(v.sel, v.n, 1);
			if (passo & SCE_CTRL_UP)
				v.sel = agm_muovi(v.sel, v.n, -1);
			/* il dito sceglie la voce subito; il tocco sulla stessa voce vale X */
			if (ev == AGM_T_PREME) {
				riga_premuta = agm_riga_a(t.x0, t.y0, v.n);
				if (riga_premuta >= 0)
					v.sel = riga_premuta;
			}
			if (ev == AGM_T_TOCCO && riga_premuta >= 0 && agm_riga_a(t.x, t.y, v.n) == riga_premuta)
				premuti |= SCE_CTRL_CROSS;
			if (v.sel != prima)
				sporco = true;
			if ((premuti & SCE_CTRL_CIRCLE) && cmd == AGC_INDIETRO)
				DW_LOGI("aggiorna: menu: O nel menu non fa niente");
			if (premuti & SCE_CTRL_CROSS) {
				int voce = v.voci[v.sel];
				DW_LOGI("aggiorna: menu: scelta \"%s\"", NOMI_VOCI[voce]);
				switch (voce) {
				case AGM_V_APRI:
					ag_menu_attivo(false);
					return AGM_ESCI_APRI;
				case AGM_V_RIPRISTINA:
					apri_finestra(&v, &t, v.stato.precedente ? AGM_F_RIPRISTINA_CONFERMA : AGM_F_PRECEDENTE);
					break;
				case AGM_V_RIAVVIA:
					apri_finestra(&v, &t, AGM_F_RIAVVIA);
					break;
				case AGM_V_SPEGNI:
					apri_finestra(&v, &t, AGM_F_SPEGNI);
					break;
				default: /* AGM_V_CONTINUA: niente conferma, finisce un lavoro già cominciato */
					ag_menu_attivo(false);
					return AGM_ESCI_CONTINUA;
				}
				sporco = true;
			}
		}

		if (sporco) {
			disegna(&v);
			stato_menu(&v);
			sporco = false;
		}
		sceKernelDelayThread(PASSO_US);
	}
}
