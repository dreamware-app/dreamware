/* SPDX-License-Identifier: AGPL-3.0-or-later
 * Dreamware Aggiornamento (DRMW00002) — menu di emergenza, la parte senza funzioni della PSVITA: voci
 * visibili, selezione, riga e pulsante sotto il dito, gesti sullo schermo, ripetizione delle frecce,
 * indicatore della batteria (colore, riempimento, percentuale, posto e il comando "batt" dal PC), lingua,
 * versione letta da versione.txt, le finestre e la tabella dei testi in italiano e in inglese (anche quelli
 * delle schermate dell'installazione, installa.c). Solo funzioni inline, provate anche sul PC
 * (core/tests/test_agmenu.c e test_agmenu_tappa4.c), come plugins/dwboot/dwboot_ota.h. Il disegno, i tasti, il
 * tocco e la lettura della batteria veri sono in menu.c.
 *
 * Le misure sono in pixel dello schermo (960x544): le usano sia il disegno sia i tocchi, così la zona che
 * si tocca è sempre quella che si vede.
 */
#ifndef DW_AGGIORNA_MENU_LOGICA_H
#define DW_AGGIORNA_MENU_LOGICA_H

#include "ag_percorsi.h" /* ag_riga */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

/* Nome dell'app a schermo, uguale nelle due lingue: lo stesso della bolla (NAME in vita/CMakeLists.txt), che cambia solo
 * reinstallando il VPK. Nel codice, in ota.log e in dwboot.log resta il nome di prima, "Dreamware Aggiornamento": quello di
 * dwboot (DW_AGG_NOME) sta nei byte del plugin, e cambiarlo renderebbe delicato l'aggiornamento. */
#define AGM_NOME "Dreamware Update"

/* ------------------------------------------------------------ voci */

/* Voci nell'ordine in cui compaiono. "Continua l'aggiornamento" compare solo con un'installazione o un
 * ritorno indietro a metà: in cima, perché allora è la cosa da fare. */
enum { AGM_V_CONTINUA, AGM_V_APRI, AGM_V_RIPRISTINA, AGM_V_RIAVVIA, AGM_V_SPEGNI, AGM_V_N };

/* Come si esce dal menu (menu.c lo dice a main.c, che fa il resto). RIPRISTINA: ritorno alla versione
 * precedente, già confermato; CONTINUA: finire il lavoro a metà, nella direzione del giornale. */
enum { AGM_ESCI_APRI = 1, AGM_ESCI_RIAVVIA, AGM_ESCI_SPEGNI, AGM_ESCI_RIPRISTINA, AGM_ESCI_CONTINUA };

/* Voci visibili in voci[] (al massimo cap), nell'ordine: quante sono. */
static inline int agm_voci(bool continua, int *voci, int cap)
{
	int n = 0;
	for (int v = 0; v < AGM_V_N && n < cap; v++)
		if (v != AGM_V_CONTINUA || continua)
			voci[n++] = v;
	return n;
}

/* Selezione dopo un passo (-1 su, +1 giù) fra n voci: si ferma sulla prima e sull'ultima, senza giro
 * (come i menu del client). */
static inline int agm_muovi(int sel, int n, int passo)
{
	if (n <= 0)
		return 0;
	int s = sel + passo;
	return s < 0 ? 0 : s >= n ? n - 1 : s;
}

/* ------------------------------------------------------------ misure */

#define AGM_SCR_W 960
#define AGM_SCR_H 544
#define AGM_FASCIA_H 48 /* fascia in basso con i tasti */
#define AGM_FASCIA_Y (AGM_SCR_H - AGM_FASCIA_H)
#define AGM_TITOLO_Y 66   /* riga di base del titolo */
#define AGM_VERSIONE_Y 100 /* riga di base di "Versione installata" */
/* elenco: una barra alta 64 px ogni 72 px (8 px d'aria fra due voci) */
#define AGM_LISTA_X 48
#define AGM_LISTA_W (AGM_SCR_W - 2 * AGM_LISTA_X)
#define AGM_LISTA_Y 124
#define AGM_RIGA_H 64
#define AGM_RIGA_PASSO 72
#define AGM_RIGA_ARIA ((AGM_RIGA_PASSO - AGM_RIGA_H) / 2) /* metà dell'aria sopra e sotto conta per la riga */
#define AGM_TESTO_X (AGM_LISTA_X + 24) /* titolo, versione e voci allineati */
/* finestre: riquadro al centro dello spazio sopra la fascia, pulsanti alti 60 px */
#define AGM_FIN_W 760
#define AGM_FIN_H 250
#define AGM_FIN_X ((AGM_SCR_W - AGM_FIN_W) / 2)
#define AGM_FIN_Y ((AGM_FASCIA_Y - AGM_FIN_H) / 2)
#define AGM_PUL_W 260
#define AGM_PUL_H 60
#define AGM_PUL_Y (AGM_FIN_Y + AGM_FIN_H - AGM_PUL_H - 22)
#define AGM_PUL_X_SI (AGM_SCR_W / 2 - 12 - AGM_PUL_W) /* X, a sinistra */
#define AGM_PUL_X_NO (AGM_SCR_W / 2 + 12)             /* O, a destra */
#define AGM_PUL_X_UNO ((AGM_SCR_W - AGM_PUL_W) / 2)   /* un solo pulsante, al centro */
#define AGM_PUL_MARGINE 6 /* il tocco vale anche poco sopra e sotto il pulsante, come nel client */

_Static_assert(AGM_LISTA_Y + (AGM_V_N - 1) * AGM_RIGA_PASSO + AGM_RIGA_H <= AGM_FASCIA_Y - 8,
               "con tutte le voci l'elenco tocca la fascia in basso");
_Static_assert(AGM_RIGA_H >= 60 && AGM_PUL_H >= 60, "righe e pulsanti alti almeno 60 px (tocco)");

/* primo pixel in alto della barra della voce i */
static inline int agm_riga_y(int i)
{
	return AGM_LISTA_Y + i * AGM_RIGA_PASSO;
}

static inline bool agm_dentro(int x, int y, int rx, int ry, int rw, int rh)
{
	return x >= rx && x < rx + rw && y >= ry && y < ry + rh;
}

/* Voce sotto il punto (x, y) fra n voci, -1 = nessuna. Ogni riga copre la sua barra e metà dell'aria con
 * le vicine: fra due voci non c'è un punto morto. */
static inline int agm_riga_a(int x, int y, int n)
{
	int alto = AGM_LISTA_Y - AGM_RIGA_ARIA;
	if (x < AGM_LISTA_X || x >= AGM_LISTA_X + AGM_LISTA_W || y < alto)
		return -1;
	int r = (y - alto) / AGM_RIGA_PASSO;
	return r < n ? r : -1;
}

/* pulsanti delle finestre (come nel client: 1 = X, 2 = O) */
enum { AGM_P_NESSUNO, AGM_P_SI, AGM_P_NO };

/* Pulsante sotto il punto: con due pulsanti AGM_P_SI (X, a sinistra) o AGM_P_NO (O, a destra); con uno
 * solo (al centro) AGM_P_SI. */
static inline int agm_pulsante_a(int x, int y, int npuls)
{
	int py = AGM_PUL_Y - AGM_PUL_MARGINE, ph = AGM_PUL_H + 2 * AGM_PUL_MARGINE;
	if (npuls == 1)
		return agm_dentro(x, y, AGM_PUL_X_UNO, py, AGM_PUL_W, ph) ? AGM_P_SI : AGM_P_NESSUNO;
	if (agm_dentro(x, y, AGM_PUL_X_SI, py, AGM_PUL_W, ph))
		return AGM_P_SI;
	if (agm_dentro(x, y, AGM_PUL_X_NO, py, AGM_PUL_W, ph))
		return AGM_P_NO;
	return AGM_P_NESSUNO;
}

/* ------------------------------------------------------------ tocco e frecce */

/* Gesti sullo schermo anteriore, la stessa regola del client (touch_update in vita/client/main.c):
 * pressione, trascinamento (oltre 20 px dal punto d'appoggio) e tocco, che vale al sollevarsi del dito
 * (un trascinamento non è un tocco). */
#define AGM_TOCCO_MOSSO_PX 20
#define AGM_GIOVANE_MS 350 /* finestra appena aperta: niente risposte (doppio tocco o doppio X) */
enum { AGM_T_NIENTE, AGM_T_PREME, AGM_T_TRASCINA, AGM_T_TOCCO, AGM_T_FINE };

typedef struct {
	bool giu, ignora, mosso;
	int x0, y0, x, y; /* punto d'appoggio e posizione attuale */
} agm_tocco;

/* il dito appoggiato adesso (giu) non conta finché non si solleva */
static inline void agm_tocco_ignora(agm_tocco *t, bool giu)
{
	t->giu = t->ignora = giu;
}

/* Un passo con lo stato del dito (giu, e dove): l'evento AGM_T_*. Al sollevarsi x e y restano quelli
 * dell'ultimo punto toccato. */
static inline int agm_tocco_passo(agm_tocco *t, bool giu, int x, int y)
{
	int ev = AGM_T_NIENTE;
	if (giu && !t->giu) {
		t->x0 = t->x = x;
		t->y0 = t->y = y;
		t->mosso = false;
		ev = AGM_T_PREME;
	} else if (giu && !t->ignora) {
		t->x = x;
		t->y = y;
		int dx = x - t->x0, dy = y - t->y0;
		if (!t->mosso && dx * dx + dy * dy > AGM_TOCCO_MOSSO_PX * AGM_TOCCO_MOSSO_PX)
			t->mosso = true;
		ev = t->mosso ? AGM_T_TRASCINA : AGM_T_NIENTE;
	} else if (!giu && t->giu) {
		ev = t->ignora ? AGM_T_NIENTE : t->mosso ? AGM_T_FINE : AGM_T_TOCCO;
		t->ignora = false;
	}
	t->giu = giu;
	if (t->ignora)
		ev = AGM_T_NIENTE;
	return ev;
}

/* Frecce tenute: un passo alla pressione, poi dopo 320 ms uno ogni 110 ms (come il menu in gioco). */
#define AGM_RIPETI_PRIMA_MS 320
#define AGM_RIPETI_MS 110

typedef struct {
	unsigned prec;        /* frecce tenute al passo prima */
	uint64_t prossima_ms; /* prossima ripetizione */
} agm_ripeti;

/* frecce = bit delle frecce tenute adesso: i bit del passo (pressione nuova o ripetizione) */
static inline unsigned agm_ripeti_passo(agm_ripeti *r, unsigned frecce, uint64_t ora_ms)
{
	unsigned passo = frecce & ~r->prec;
	if (passo) {
		r->prossima_ms = ora_ms + AGM_RIPETI_PRIMA_MS;
	} else if (frecce && ora_ms >= r->prossima_ms) {
		passo = frecce;
		r->prossima_ms = ora_ms + AGM_RIPETI_MS;
	}
	r->prec = frecce;
	return passo;
}

/* ------------------------------------------------------------ batteria */

/* Indicatore della batteria in alto a destra, sulla riga del titolo: lo stesso della barra in alto del client
 * (draw_top e draw_battery in vita/client/main.c), così l'utente lo riconosce. Da destra: la percentuale, a 7 px
 * l'icona (contorno, piolo e riempimento) e, in carica, il fulmine; nessuna ora. Misure, soglie e colori del
 * client: riempimento verde in carica, rosso fino al 10%, giallo fino al 20%, altrimenti del colore del testo. */
#define AGM_BATT_W 32 /* contorno: largo 32, alto 16, tratto di 2 px */
#define AGM_BATT_H 16
#define AGM_BATT_T 2
#define AGM_BATT_PIOLO 3           /* piolo a destra del contorno, largo 3 */
#define AGM_BATT_SPAZIO 7          /* fra l'icona (piolo compreso) e la percentuale */
#define AGM_BATT_ZERO_PCT 10       /* fino al 10%: rosso (danger del tema) */
#define AGM_BATT_AVVISO_PCT 20     /* fino al 20%: giallo (warn del tema) */
#define AGM_BATT_DESTRA (AGM_LISTA_X + AGM_LISTA_W) /* la percentuale finisce al margine destro della lista */
#define AGM_BATT_BASE AGM_TITOLO_Y /* riga di base della percentuale: quella del titolo */
#define AGM_BATT_ARIA_TITOLO 24    /* almeno 24 px dal titolo (lo spazio fra i gruppi della barra del client) */

/* classe del colore del riempimento */
enum { AGM_BATT_NORMALE, AGM_BATT_AVVISO, AGM_BATT_ZERO, AGM_BATT_CARICA, AGM_BATT_CLASSI };

/* percentuale valida (scePowerGetBatteryLifePercent: 0..100, negativa se non letta) */
static inline bool agm_batt_valida(int pct)
{
	return pct >= 0 && pct <= 100;
}

/* classe del colore: in carica sempre verde, poi le soglie del client (fino al 10% e fino al 20%) */
static inline int agm_batt_classe(int pct, bool carica)
{
	return carica ? AGM_BATT_CARICA
	       : pct <= AGM_BATT_ZERO_PCT ? AGM_BATT_ZERO
	       : pct <= AGM_BATT_AVVISO_PCT ? AGM_BATT_AVVISO
	                                    : AGM_BATT_NORMALE;
}

/* larghezza del riempimento: 26 px al 100%, arrotondata in giù come nel client */
static inline int agm_batt_pieno(int pct)
{
	pct = pct < 0 ? 0 : pct > 100 ? 100 : pct;
	return (AGM_BATT_W - 2 * AGM_BATT_T - 2) * pct / 100;
}

/* testo della percentuale, "57%" */
static inline void agm_batt_testo(int pct, char *out, size_t cap)
{
	if (out && cap)
		snprintf(out, cap, "%d%%", pct < 0 ? 0 : pct > 100 ? 100 : pct);
}

/* Posto dei pezzi, in pixel dello schermo, dalla larghezza della percentuale (testo_w) come in draw_top del
 * client: icona in alto a sinistra (icona_x, icona_y), centro del fulmine da 30 px (alto 24, largo 13) e bordo
 * sinistro del gruppo (sinistra: l'icona, o il fulmine in carica). */
typedef struct {
	int testo_x, icona_x, icona_y, fulmine_cx, fulmine_cy, sinistra;
} agm_batt_posto;

static inline agm_batt_posto agm_batt_misure(int testo_w, bool carica)
{
	agm_batt_posto p;
	p.testo_x = AGM_BATT_DESTRA - testo_w;
	p.icona_x = p.testo_x - AGM_BATT_SPAZIO - (AGM_BATT_W + AGM_BATT_PIOLO);
	p.icona_y = AGM_BATT_BASE - AGM_BATT_H; /* il fondo dell'icona sulla riga di base */
	p.fulmine_cx = p.icona_x - 12;
	p.fulmine_cy = AGM_BATT_BASE - 8; /* centrato sull'icona */
	p.sinistra = carica ? p.icona_x - 20 : p.icona_x;
	return p;
}

/* Argomenti del comando "batt" dal PC (SOLO SVILUPPO: batteria finta per le catture del menu), parole separate
 * da spazi: nessuna o "vera" = di nuovo quella vera (0); un numero da 0 a 100 = finta a quella percentuale (1),
 * in carica con "carica" (o "c", come "batt N c" del client), prima o dopo il numero. -1 se non è così (*pct e
 * *carica non toccati). */
static inline int agm_batt_comando(const char *a, int *pct, bool *carica)
{
	int n = -1, parole = 0;
	bool c = false, vera = false;
	while (a && *a) {
		if (*a == ' ') {
			a++;
			continue;
		}
		const char *p = a;
		while (*a && *a != ' ')
			a++;
		size_t l = (size_t)(a - p);
		parole++;
		bool cifre = l <= 3;
		for (size_t i = 0; i < l && cifre; i++)
			cifre = p[i] >= '0' && p[i] <= '9';
		if ((l == 6 && strncmp(p, "carica", 6) == 0) || (l == 1 && p[0] == 'c')) {
			c = true;
		} else if (l == 4 && strncmp(p, "vera", 4) == 0) {
			vera = true;
		} else if (cifre && n < 0) {
			n = 0;
			for (size_t i = 0; i < l; i++)
				n = n * 10 + (p[i] - '0');
			if (n > 100)
				return -1;
		} else {
			return -1; /* parola sconosciuta o secondo numero */
		}
	}
	if (vera)
		return parole == 1 ? 0 : -1;
	if (parole == 0)
		return 0;
	if (n < 0)
		return -1; /* "carica" senza percentuale */
	*pct = n;
	*carica = c;
	return 1;
}

/* ------------------------------------------------------------ lingua e versione */

/* le stesse di testi.h (DWT_IT, DWT_EN), dove sta anche la regola della scelta: ag_lingua in lingua.c */
enum { AGM_IT, AGM_EN, AGM_LINGUE };

#define AGM_VERSIONE_MAX 15 /* caratteri della versione mostrata */

/* Versione da un testo "chiave=valore" come versione.txt ("versione=0.2", research_notes/Aggiornamenti
 * OTA/proposta.md, 4.6): solo cifre e punti, prima e ultima una cifra, mai due punti di fila, al massimo
 * AGM_VERSIONE_MAX caratteri (e meno di cap). Un BOM all'inizio del file si salta. false (out vuoto) se
 * manca o non è così: il menu scrive "sconosciuta". */
static inline bool agm_versione_da_testo(const char *testo, char *out, size_t cap)
{
	if (out && cap)
		out[0] = '\0';
	if (!testo || !out || cap == 0)
		return false;
	if ((unsigned char)testo[0] == 0xEF && (unsigned char)testo[1] == 0xBB && (unsigned char)testo[2] == 0xBF)
		testo += 3;
	char v[32];
	if (!ag_riga(testo, "versione", v, sizeof(v)))
		return false;
	size_t n = strlen(v);
	if (n == 0 || n > AGM_VERSIONE_MAX || n >= cap)
		return false;
	for (size_t i = 0; i < n; i++) {
		char c = v[i];
		if (c == '.') {
			if (i == 0 || i + 1 == n || v[i + 1] == '.')
				return false;
		} else if (c < '0' || c > '9') {
			return false;
		}
	}
	memcpy(out, v, n + 1);
	return true;
}

/* ------------------------------------------------------------ testi */

/* Tutti i testi a schermo del menu e dell'installazione, in una tabella sola. La console si chiama "PSVITA" in
 * tutte e due le lingue. Nella fascia in basso {X}, {O} e {+} diventano i simboli dei tasti. Quelli con %s o %d si
 * scrivono con agm_componi. */
enum {
	AGM_T_APP, /* nome dell'app (la bolla), seguito dalla versione: uguale nelle due lingue */
	AGM_T_TITOLO,
	AGM_T_VERSIONE, /* seguito dalla versione */
	AGM_T_SCONOSCIUTA,
	AGM_T_CONTINUA,
	AGM_T_CONTINUA_SOTTO,
	AGM_T_APRI,
	AGM_T_APRI_SOTTO,
	AGM_T_RIPRISTINA,
	AGM_T_RIPRISTINA_SOTTO,
	AGM_T_RIAVVIA,
	AGM_T_RIAVVIA_SOTTO,
	AGM_T_SPEGNI,
	AGM_T_SPEGNI_SOTTO,
	AGM_T_RIAVVIA_DOMANDA,
	AGM_T_RIAVVIA_RIGA,
	AGM_T_SPEGNI_DOMANDA,
	AGM_T_SPEGNI_RIGA,
	AGM_T_NESSUNA_PRECEDENTE,
	AGM_T_REINSTALLA,
	AGM_T_ANCHE_PRECEDENTE,  /* %s: la versione precedente; segue AGM_T_VERSIONE */
	AGM_T_TORNARE_DOMANDA,   /* %s */
	AGM_T_TORNARE_RIGA,
	AGM_T_TORNARE_PERDE,     /* al suo posto, se quella versione non legge i dati cifrati */
	AGM_T_SI,
	AGM_T_ANNULLA,
	AGM_T_OK,
	/* installazione e ritorno indietro (installa.c) */
	AGM_T_INSTALLAZIONE,
	AGM_T_RIPRISTINO,
	AGM_T_FILE,              /* %d di %d */
	AGM_T_NON_SPEGNERE,
	AGM_T_INSTALLATO,        /* %d secondi */
	AGM_T_RIPRISTINATA,      /* %s, %d secondi */
	AGM_T_RIPRISTINATA_RIAVVIO, /* %s, %d secondi: il ritorno rimette anche un plugin */
	AGM_T_NON_VALIDO,
	AGM_T_NON_RIUSCITO,
	AGM_T_INTERVENTO,        /* anche avviso del menu */
	AGM_T_PIENA,             /* anche avviso del menu */
	AGM_T_BATTERIA,          /* annullato perché la batteria è scesa sotto il minimo nel passaggio dal client */
	/* senza lavoro né menu (main.c, fine) */
	AGM_T_NESSUNA_RICHIESTA,
	AGM_T_NIENTE_TIMER,
	AGM_T_RIAPRO,            /* %d secondi */
	AGM_T_FASCIA_MENU,          /* da qui la fascia in basso, con i simboli dei tasti */
	AGM_T_FASCIA_CONFERMA,
	AGM_T_FASCIA_RIAVVIA,
	AGM_T_FASCIA_AVVISO,
	AGM_T_N
};

static const char *const AGM_TESTI[AGM_T_N][AGM_LINGUE] = {
	[AGM_T_APP] = {AGM_NOME, AGM_NOME},
	[AGM_T_TITOLO] = {"Dreamware: menu di emergenza", "Dreamware: emergency menu"},
	[AGM_T_VERSIONE] = {"Versione installata: ", "Installed version: "},
	[AGM_T_SCONOSCIUTA] = {"sconosciuta", "unknown"},
	[AGM_T_CONTINUA] = {"Continua l'aggiornamento", "Continue the update"},
	[AGM_T_CONTINUA_SOTTO] = {"Finisce l'aggiornamento interrotto", "Finishes the interrupted update"},
	[AGM_T_APRI] = {"Apri Dreamware", "Open Dreamware"},
	[AGM_T_APRI_SOTTO] = {"Riapre Dreamware così com'è", "Reopens Dreamware as it is"},
	[AGM_T_RIPRISTINA] = {"Ripristina la versione precedente", "Restore the previous version"},
	[AGM_T_RIPRISTINA_SOTTO] = {"Se dopo un aggiornamento qualcosa non va", "If something is wrong after an update"},
	[AGM_T_RIAVVIA] = {"Riavvia la PSVITA", "Restart the PSVITA"},
	[AGM_T_RIAVVIA_SOTTO] = {"Si spegne e si riaccende", "Turns off and on again"},
	[AGM_T_SPEGNI] = {"Spegni la PSVITA", "Turn off the PSVITA"},
	[AGM_T_SPEGNI_SOTTO] = {"Si spegne del tutto", "Turns off completely"},
	[AGM_T_RIAVVIA_DOMANDA] = {"Riavviare la PSVITA?", "Restart the PSVITA?"},
	[AGM_T_RIAVVIA_RIGA] = {"La PSVITA si spegne e si riaccende.", "The PSVITA turns off and on again."},
	[AGM_T_SPEGNI_DOMANDA] = {"Spegnere la PSVITA?", "Turn off the PSVITA?"},
	[AGM_T_SPEGNI_RIGA] = {"La PSVITA si spegne del tutto.", "The PSVITA turns off completely."},
	[AGM_T_NESSUNA_PRECEDENTE] = {"Nessuna versione precedente sulla scheda di memoria.",
	                              "No previous version on the memory card."},
	[AGM_T_REINSTALLA] = {"Per riparare Dreamware reinstalla il VPK (guida nel README).",
	                      "To repair Dreamware, reinstall the VPK (see the README)."},
	[AGM_T_ANCHE_PRECEDENTE] = {"(sulla scheda c'è anche la %s)", "(the card also has %s)"},
	[AGM_T_TORNARE_DOMANDA] = {"Tornare alla versione %s?", "Go back to version %s?"},
	[AGM_T_TORNARE_RIGA] = {"I tuoi dati e le PS5 registrate restano.", "Your data and registered PS5 consoles stay."},
	[AGM_T_TORNARE_PERDE] = {"Dovrai registrare di nuovo le PS5 e rifare l'accesso PSN.",
	                         "You'll have to register your PS5 and sign in to PSN again."},
	[AGM_T_SI] = {"Sì", "Yes"},
	[AGM_T_ANNULLA] = {"Annulla", "Cancel"},
	[AGM_T_OK] = {"OK", "OK"},
	[AGM_T_INSTALLAZIONE] = {"Installazione dell'aggiornamento", "Installing the update"},
	[AGM_T_RIPRISTINO] = {"Ripristino della versione precedente", "Restoring the previous version"},
	[AGM_T_FILE] = {"File %d di %d", "File %d of %d"},
	[AGM_T_NON_SPEGNERE] = {"Non spegnere la PSVITA e non togliere la scheda di memoria.",
	                        "Do not turn off the PSVITA or remove the memory card."},
	[AGM_T_INSTALLATO] = {"Aggiornamento installato. Riavvio tra %d s.", "Update installed. Restarting in %d s."},
	[AGM_T_RIPRISTINATA] = {"Versione %s ripristinata. Riapro Dreamware tra %d s.",
	                        "Version %s restored. Reopening Dreamware in %d s."},
	[AGM_T_RIPRISTINATA_RIAVVIO] = {"Versione %s ripristinata. Riavvio tra %d s.",
	                                "Version %s restored. Restarting in %d s."},
	[AGM_T_NON_VALIDO] = {"Aggiornamento non valido: niente è stato cambiato.", "Invalid update: nothing was changed."},
	[AGM_T_NON_RIUSCITO] = {"Aggiornamento non riuscito: niente è cambiato.", "Update failed: nothing has changed."},
	[AGM_T_INTERVENTO] = {"Aggiornamento non riuscito: serve il tuo intervento.",
	                      "Update failed: your action is needed."},
	[AGM_T_PIENA] = {"Scheda di memoria piena: libera spazio e riprova.",
	                 "Memory card full: free some space and try again."},
	[AGM_T_BATTERIA] = {"Batteria scarica: collega il caricatore. Niente è cambiato.",
	                    "Low battery: connect the charger. Nothing has changed."},
	[AGM_T_NESSUNA_RICHIESTA] = {"Non c'è niente da fare.", "There's nothing to do."},
	[AGM_T_NIENTE_TIMER] = {"Timer di sicurezza non avviato: non è stato fatto niente.", "Safety timer not started: nothing was done."},
	[AGM_T_RIAPRO] = {"Riapro Dreamware tra %d s (X: subito).", "Reopening Dreamware in %d s (X: now)."},
	[AGM_T_FASCIA_MENU] = {"{+} muovi     {X} o tocco: scegli", "{+} move     {X} or tap: select"},
	[AGM_T_FASCIA_CONFERMA] = {"{X} sì     {O} annulla", "{X} yes     {O} cancel"},
	[AGM_T_FASCIA_RIAVVIA] = {"{X} riavvia ora", "{X} restart now"},
	[AGM_T_FASCIA_AVVISO] = {"{X} o {O} chiudi", "{X} or {O} close"}, /* simbolo e parola, come "{X} sì" */
};

/* Testo id nella lingua (AGM_IT o AGM_EN; ogni altro valore vale inglese); "" per un id sconosciuto. */
static inline const char *agm_testo(int lingua, int id)
{
	if (id < 0 || id >= AGM_T_N)
		return "";
	const char *t = AGM_TESTI[id][lingua == AGM_IT ? AGM_IT : AGM_EN];
	return t ? t : "";
}

/* Testo id con i suoi valori (ver per %s, a e b per i %d, nell'ordine); gli altri testi così come sono. Qui sta
 * l'unico posto che sa quanti valori vuole ogni testo (il test li conta nella tabella). */
static inline void agm_componi(char *out, size_t cap, int lingua, int id, const char *ver, int a, int b)
{
	const char *t = agm_testo(lingua, id);
	if (!out || cap == 0)
		return;
	switch (id) {
	case AGM_T_FILE:
		snprintf(out, cap, t, a, b);
		break;
	case AGM_T_INSTALLATO:
	case AGM_T_RIAPRO:
		snprintf(out, cap, t, a);
		break;
	case AGM_T_RIPRISTINATA:
	case AGM_T_RIPRISTINATA_RIAVVIO:
		snprintf(out, cap, t, ver ? ver : "", a);
		break;
	case AGM_T_ANCHE_PRECEDENTE:
	case AGM_T_TORNARE_DOMANDA:
		snprintf(out, cap, t, ver ? ver : "");
		break;
	default:
		snprintf(out, cap, "%s", t);
		break;
	}
}

/* Riga sotto il titolo: "Versione installata: 0.5 (sulla scheda c'è anche la 0.2)". installata "" = sconosciuta;
 * precedente "" (o uguale all'installata, a metà di un lavoro) = niente parentesi. */
static inline void agm_riga_versione(char *out, size_t cap, int lingua, const char *installata, const char *precedente)
{
	char anche[64] = "";
	if (precedente && precedente[0] && strcmp(precedente, installata) != 0)
		agm_componi(anche, sizeof(anche), lingua, AGM_T_ANCHE_PRECEDENTE, precedente, 0, 0);
	snprintf(out, cap, "%s%s%s%s", agm_testo(lingua, AGM_T_VERSIONE),
	         installata[0] ? installata : agm_testo(lingua, AGM_T_SCONOSCIUTA), anche[0] ? " " : "", anche);
}

/* titolo e sottotitolo di una voce (AGM_T_*), -1 per una voce sconosciuta */
static inline int agm_voce_titolo(int voce)
{
	switch (voce) {
	case AGM_V_CONTINUA:
		return AGM_T_CONTINUA;
	case AGM_V_APRI:
		return AGM_T_APRI;
	case AGM_V_RIPRISTINA:
		return AGM_T_RIPRISTINA;
	case AGM_V_RIAVVIA:
		return AGM_T_RIAVVIA;
	case AGM_V_SPEGNI:
		return AGM_T_SPEGNI;
	default:
		return -1;
	}
}

static inline int agm_voce_sotto(int voce)
{
	int t = agm_voce_titolo(voce);
	return t < 0 ? -1 : t + 1; /* nella tabella il sottotitolo segue il titolo */
}

/* ------------------------------------------------------------ finestre */

/* F_PRECEDENTE, F_PIENA e F_INTERVENTO sono avvisi (un pulsante); le altre domande (X = sì, O = annulla). */
enum {
	AGM_F_NESSUNA,
	AGM_F_RIAVVIA,
	AGM_F_SPEGNI,
	AGM_F_PRECEDENTE,
	AGM_F_RIPRISTINA_CONFERMA,
	AGM_F_PIENA,
	AGM_F_INTERVENTO,
	AGM_F_N
};

typedef struct {
	const char *nome;          /* per il registro */
	int titolo, riga1, riga2;  /* AGM_T_*, -1 = niente; nel titolo di F_RIPRISTINA_CONFERMA la versione */
	int npuls;                 /* 1 = avviso, 2 = domanda */
	int esci;                  /* AGM_ESCI_* con X, 0 = si chiude soltanto */
} agm_finestra;

static const agm_finestra AGM_FINESTRE[AGM_F_N] = {
	[AGM_F_NESSUNA] = {"nessuna", -1, -1, -1, 1, 0},
	[AGM_F_RIAVVIA] = {"Riavviare la PSVITA?", AGM_T_RIAVVIA_DOMANDA, AGM_T_RIAVVIA_RIGA, -1, 2, AGM_ESCI_RIAVVIA},
	[AGM_F_SPEGNI] = {"Spegnere la PSVITA?", AGM_T_SPEGNI_DOMANDA, AGM_T_SPEGNI_RIGA, -1, 2, AGM_ESCI_SPEGNI},
	[AGM_F_PRECEDENTE] = {"nessuna versione precedente", AGM_T_RIPRISTINA, AGM_T_NESSUNA_PRECEDENTE, AGM_T_REINSTALLA, 1, 0},
	[AGM_F_RIPRISTINA_CONFERMA] = {"Tornare alla versione precedente?", AGM_T_TORNARE_DOMANDA, AGM_T_TORNARE_RIGA, -1, 2,
	                               AGM_ESCI_RIPRISTINA},
	[AGM_F_PIENA] = {"scheda di memoria piena", AGM_T_APP, AGM_T_PIENA, -1, 1, 0},
	[AGM_F_INTERVENTO] = {"serve il tuo intervento", AGM_T_APP, AGM_T_INTERVENTO, -1, 1, 0},
};

/* Finestra da aprire subito con il menu per un avviso di installa.c (AGM_T_*); AGM_F_NESSUNA per tutto il resto
 * (anche -1 = nessun avviso). */
static inline int agm_finestra_avviso(int testo)
{
	for (int f = AGM_F_NESSUNA + 1; f < AGM_F_N; f++)
		if (AGM_FINESTRE[f].npuls == 1 && AGM_FINESTRE[f].riga1 == testo)
			return f;
	return AGM_F_NESSUNA;
}

#endif
