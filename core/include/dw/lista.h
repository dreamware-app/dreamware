/* SPDX-License-Identifier: AGPL-3.0-or-later
 * Dreamware — il menu principale che si muove: categorie, voci e dito (parte pura, senza GPU né orologio).
 *
 * Come la PS3: la barra della voce scelta non si muove mai, scorrono le voci. Le ultime due passate stanno sopra la fila
 * delle categorie, in trasparenza. Le misure sono in dw/misure.h.
 *
 * - Ogni categoria ha la sua posizione, velocità e molla: cambiando categoria in corsa, la lista che esce finisce la sua
 *   corsa mentre sfuma.
 * - La scelta segue la voce, non il numero: se la ricerca aggiunge una PS5, resta scelta la voce di prima.
 * - La lista segue il dito pixel per pixel (dito in su = voci dopo), poi va alla voce più vicina. I primi 20 px decidono il
 *   verso, che resta quello fino al rilascio.
 * - Un tocco apre la voce che c'era quando il dito si è appoggiato, anche lontana. Se la lista correva, la ferma e basta.
 *
 * A ogni giro: dw_lista_voci per ogni categoria, poi dw_lista_comandi con tasti e dito (solo nel ciclo del menu), e
 * dw_lista_muovi a ogni fotogramma, anche dietro una finestra.
 */
#ifndef DW_LISTA_H
#define DW_LISTA_H

#include "dw/common.h"
#include "dw/misure.h"

#ifdef __cplusplus
extern "C" {
#endif

/* ------------------------------------------------------------ molla
 * Fine corsa elastico: spingendo oltre la fine ci si sposta un poco e si torna al proprio posto con un rimbalzo appena. */
typedef struct {
	float p, v;  /* spostamento (px) e velocità (px/s) */
	bool tenuta; /* il dito la tiene spostata */
} dw_molla;

void dw_molla_colpo(dw_molla *m, float v);
void dw_molla_passo(dw_molla *m, float dt);
/* Spostamento con resistenza per d px di dito oltre la fine: mai più di massimo */
float dw_molla_resistenza(float d, float massimo, float k);

/* ------------------------------------------------------------ dito */

enum { DW_DITO_NIENTE, DW_DITO_GIU, DW_DITO_TRASCINA, DW_DITO_TOCCO, DW_DITO_SU };
#define DW_DITO_SOGLIA 20 /* px: oltre, non è più un tocco */

typedef struct {
	bool giu, ignora; /* ignora: non conta finché non si solleva */
	bool mosso;
	char asse;        /* 'h' o 'v' dopo la soglia */
	int x0, y0, x, y; /* dove si è appoggiato, e dov'è */
} dw_dito;

/* giu, x, y: il dito adesso. Ritorna DW_DITO_*: il tocco vale al sollevarsi; un trascinamento finisce con DW_DITO_SU. */
int dw_dito_passo(dw_dito *d, bool giu, int x, int y);
/* Il dito appoggiato adesso (giu) non conta finché non si solleva */
void dw_dito_ignora(dw_dito *d, bool giu);

/* ------------------------------------------------------------ lista */

#define DW_LISTA_CAT 4
#define DW_LISTA_MAX 16

/* frecce */
#define DW_LISTA_SU 1u
#define DW_LISTA_GIU 2u
#define DW_LISTA_SINISTRA 4u
#define DW_LISTA_DESTRA 8u

/* cosa è successo in un giro */
#define DW_LISTA_E_VOCE 1u      /* un'altra voce sulla barra: suono */
#define DW_LISTA_E_CATEGORIA 2u /* un'altra categoria: suono */
#define DW_LISTA_E_APRI 4u      /* la voce scelta si apre, con X o col dito */
#define DW_LISTA_E_CERCA 8u     /* toccata la scritta "cerca le PS5" */
#define DW_LISTA_E_MESSAGGIO 16u /* toccato il messaggio: si chiude */

#define DW_LISTA_PAUSA_MS 350  /* dopo un tocco che sposta la lista, un altro tocco non conta */
#define DW_LISTA_STESSO_MS 1200 /* fino a qui, un tocco nello stesso punto vale ancora per la stessa voce */
#define DW_LISTA_STESSO_PX 40

typedef struct {
	/* scelta e posizione: si leggono da fuori, si cambiano con le funzioni */
	int cat, voce[DW_LISTA_CAT];
	float cat_pos, pos[DW_LISTA_CAT];
	dw_molla mx, my[DW_LISTA_CAT]; /* fine corsa delle categorie e di ogni lista */
	int premuta;                   /* voce sotto il dito, non ancora aperta (-1 = nessuna) */
	dw_dito dito;

	/* il resto è solo di lista.c */
	int n[DW_LISTA_CAT];
	uint32_t chiave[DW_LISTA_CAT][DW_LISTA_MAX];
	bool mossa[DW_LISTA_CAT]; /* qui l'utente ha già scelto qualcosa */
	float passo[DW_LISTA_CAT]; /* velocità con cui la lista va al suo posto (1/s) */
	int vista;                 /* ultima voce passata sulla barra, per il suono */
	bool trascina, ferma, sul_messaggio, stessa;
	uint32_t toccata;          /* chiave della voce sotto il dito quando si è appoggiato (0 = nessuna) */
	float pos0;
	int y0, base_x;
	float vx, vy;              /* velocità del dito, px/ms */
	int vx0, vy0;
	float v_ms;
	struct {
		bool c_e, lontana;
		uint32_t ms, chiave;
		int cat, x, y;
	} ultimo; /* ultimo tocco su una voce */
} dw_lista;

void dw_lista_inizia(dw_lista *l);

/* Le voci della categoria c, dall'alto: una chiave per voce, diversa da 0 e dalle altre, sempre la stessa per la stessa
 * cosa (una PS5 tiene la sua anche quando viene registrata). La scelta segue la chiave. Se l'utente non ha ancora scelto
 * niente in quella categoria resta scelta la prima: chi apre Dreamware trova subito la PS5 appena vista. */
void dw_lista_voci(dw_lista *l, int c, const uint32_t *chiavi, int n);

/* Scelta messa da fuori (PS5 appena registrata, comandi dal PC), subito al suo posto */
void dw_lista_vai(dw_lista *l, int c, int voce);

typedef struct {
	uint32_t ms;         /* orologio */
	float dt;            /* secondi dal giro prima */
	unsigned frecce;     /* DW_LISTA_*, ripetizioni comprese */
	unsigned nuove;      /* solo quelle appena premute */
	bool conferma;       /* X appena premuto */
	bool altro;          /* un altro tasto appena premuto: ferma la corsa */
	bool giu;            /* dito sullo schermo */
	int x, y;
	bool senza_dito;     /* blocco, o appena sbloccato: il dito appoggiato non conta */
	int wifi_x;          /* dove comincia il gruppo del Wi-Fi, in alto */
	int cerca_x;         /* dove comincia la zona di "cerca le PS5" (-1 = adesso non si tocca) */
	dw_rett messaggio;   /* zona del messaggio (w = 0: non c'è) */
} dw_lista_giro;

/* Tasti e dito di questo giro. Ritorna DW_LISTA_E_*. */
unsigned dw_lista_comandi(dw_lista *l, const dw_lista_giro *g);
/* Fa avanzare animazioni e molle */
void dw_lista_muovi(dw_lista *l, float dt);

/* Il dito appoggiato adesso (giu) non vale finché non si solleva; se tirava la lista, la lista va alla voce più vicina. Dopo
 * una finestra, uno sblocco, un tasto che apre qualcosa. */
void dw_lista_dito_via(dw_lista *l, bool giu);

/* Un altro tocco nel punto dove un tocco ha appena aperto una voce: nelle finestre non preme il pulsante finito lì sotto */
bool dw_lista_tocco_ripetuto(const dw_lista *l, uint32_t ms, int x, int y);

/* ------------------------------------------------------------ disegno */

typedef struct {
	int base;    /* riga di base */
	float vede;  /* trasparenza, 0..1 */
	float stretta; /* 0 = nome e sottotitolo .. 1 = solo il nome, 9 px più in basso */
	bool sopra;  /* sopra la fila delle categorie: il ritaglio della lista non la riguarda */
} dw_lista_riga;

/* Categoria di cui si vedono le voci, e quanto (1 = piena; meno durante il passaggio da una all'altra) */
int dw_lista_cat_vista(const dw_lista *l, float *quanto);
/* Posto della voce j. sopra[2] = trasparenza, nel tema, della voce prima e di quella prima ancora. false = non si vede. */
bool dw_lista_posto(const dw_lista *l, int c, int j, const float sopra[2], dw_lista_riga *r);
/* Riga di base della voce j dentro la barra, per il disegno nei colori della barra. false = fuori dalla barra. */
bool dw_lista_in_barra(const dw_lista *l, int c, int j, int *base);
/* Dove finisce a destra la voce accanto all'ora: zona da toccare, nome e riga premuta (prima del Wi-Fi, mai oltre DW_XMB_ALTO_W) */
int dw_lista_alto_fine(int wifi_x);
/* Zona da toccare della voce j della categoria scelta (w = 0: adesso non si tocca) */
dw_rett dw_lista_zona(const dw_lista *l, int j, int wifi_x);
/* Voce sotto il punto (-1 = nessuna) */
int dw_lista_voce_a(const dw_lista *l, int x, int y, int wifi_x, int cerca_x);

#ifdef __cplusplus
}
#endif

#endif /* DW_LISTA_H */
