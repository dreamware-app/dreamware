/* SPDX-License-Identifier: AGPL-3.0-or-later
 * Dreamware — le misure dell'interfaccia, in pixel dello schermo (960x544): dove stanno voci, finestre e pulsanti, e
 * dove risponde il dito. Parte pura, senza GPU.
 *
 * Sono in un posto solo perché le usano il disegno, il tocco e le prove sul PC: una zona da toccare non può finire
 * altrove rispetto a quello che si vede. Le larghezze dei testi (core/tests/testi_posti.h) vengono da qui.
 *
 * Lo schermo è di 5 pollici: 8,69 px per millimetro. Una zona comoda per un dito è alta almeno 7 mm (61 px), e fra due
 * zone vicine di una finestra ci sono almeno 2 mm (17 px).
 */
#ifndef DW_MISURE_H
#define DW_MISURE_H

#include "dw/common.h"

#ifdef __cplusplus
extern "C" {
#endif

#define DW_SCHERMO_W 960
#define DW_SCHERMO_H 544

typedef struct {
	int x, y, w, h; /* w = 0: non c'è */
} dw_rett;

static inline bool dw_dentro(dw_rett r, int x, int y)
{
	return x >= r.x && x < r.x + r.w && y >= r.y && y < r.y + r.h;
}

/* Angoli arrotondati (richiesta dell'utente, 2026-12-15: "farei tutto piu stondato"), raggi in px. La forma resta piatta, del colore
 * del tema. */
#define DW_R_FIN 20   /* finestre e pannelli */
#define DW_R_PULS 18  /* pulsanti, zone del touch posteriore */
#define DW_R_BARRA 18 /* barra della voce scelta, riga premuta, messaggi */
#define DW_R_SEG 6    /* segmenti delle barre */
#define DW_R_QUAD 3   /* quadratini e piccoli segni */

/* ------------------------------------------------------------ menu principale
 * Come la PS3: la fila delle categorie sta a un terzo dello schermo, la voce scelta resta ferma subito sotto, le altre
 * scorrono, e le ultime due passate stanno sopra la fila in trasparenza. In altezza tutto si conta da DW_XMB_FILA. */

#define DW_XMB_FILA 172      /* centro delle icone delle categorie: arrivano da 134 a 213 */
#define DW_XMB_CAT_X 250     /* categoria scelta */
#define DW_XMB_CAT_PASSO 170
#define DW_XMB_ICONA 96
#define DW_XMB_NOME (DW_XMB_FILA + 64) /* riga di base del nome della categoria; la tacca del suo colore 8 px sotto, alta 4 */
#define DW_XMB_FASCIA (DW_SCHERMO_H - 44) /* dove comincia la fascia dei suggerimenti */

/* Le righe. DW_XMB_COLONNA = 24 mette le icone delle voci in colonna sotto quella della categoria; con 0 restano 24 px
 * più a sinistra, come fino alla 1.4. */
#define DW_XMB_COLONNA 24
#define DW_XMB_X (DW_XMB_CAT_X - DW_XMB_ICONA / 2 + 6 + DW_XMB_COLONNA) /* icona della voce: il suo centro è 18 px più a destra */
#define DW_XMB_TESTO_X (DW_XMB_X + 52)
#define DW_XMB_PASSO 62
#define DW_XMB_RIGA (DW_XMB_FILA + 114) /* riga di base della voce scelta: il nome 6 px sopra, il sottotitolo 16 sotto */
#define DW_XMB_SU 35                    /* dalla riga di base al bordo alto della barra */
#define DW_XMB_BARRA_X (DW_XMB_X - 22)
#define DW_XMB_BARRA_Y (DW_XMB_RIGA - DW_XMB_SU)
#define DW_XMB_BARRA_W 600
#define DW_XMB_BARRA_H 58
#define DW_XMB_TESTO_W (DW_XMB_BARRA_W - 22 - 52 - 20) /* nome e sottotitolo: 20 px d'aria prima della fine della barra */
#define DW_XMB_PRIMA (DW_XMB_FILA - 73) /* riga di base della voce prima, sopra la fila */
#define DW_XMB_PRIMA2 39                /* quella prima ancora, solo il nome: alla riga dell'ora */
#define DW_XMB_MOLLA 10                 /* fine corsa: le righe escono dalla barra al massimo di tanto */

/* Dove risponde il dito. Ai lati restano fuori 18 mm a sinistra e 9 a destra: lì stanno i pollici di chi tiene la PSVITA,
 * e alcune voci cambiano e salvano senza chiedere. */
#define DW_XMB_TOCCO_X 160
#define DW_XMB_TOCCO_W 720
#define DW_XMB_CAT_SU (DW_XMB_FILA - 40) /* le categorie: da qui... */
#define DW_XMB_CAT_GIU (DW_XMB_FILA + 77) /* ...a qui */
#define DW_XMB_ALTO 64       /* sopra, la voce accanto all'ora; sotto, fino alle categorie, la voce prima */
#define DW_XMB_ALTO_W 480    /* la voce accanto all'ora, se il Wi-Fi non comincia prima */
#define DW_XMB_ARIA_WIFI 16  /* la voce accanto all'ora finisce tanto prima del Wi-Fi */
#define DW_XMB_CERCA_H 62    /* "cerca le PS5", nell'angolo in basso a destra */
#define DW_XMB_RETE_W 170    /* nome della rete accanto alle tacche, nel carattere dell'ora: di più si taglia con "…" */
#define DW_XMB_RETE_ARIA 8   /* fra il nome della rete e le tacche: a vista come fra la batteria e il numero (utente, 2026-12-15) */
/* In alto, a vista 41 px da tutti e due i bordi (scelta dell'utente sulla Slim, 2026-12-15): i quattro quadratini a sinistra (48 fino
 * alla 1.4) e la fine del "%" della batteria, che ha 2 px d'aria suoi */
#define DW_XMB_SINISTRA 41
#define DW_XMB_DESTRA 39
/* La fascia dei suggerimenti in basso, a vista negli stessi margini della barra in alto (richiesta dell'utente, 2026-12-16): il
 * primo simbolo parte dove partono i quadratini (il simbolo ha 2 px d'aria a sinistra nel suo posto), l'ultimo testo finisce
 * dove finisce la "%" della batteria. Fino alla 1.5: 48 px da sinistra e il "cerca le PS5" più largo a 48 da destra */
#define DW_XMB_FASCIA_X (DW_XMB_SINISTRA - 2)
#define DW_XMB_FASCIA_FINE (DW_SCHERMO_W - DW_XMB_DESTRA)
#define DW_XMB_GRUPPI 10     /* in alto a destra, fra i gruppi Wi-Fi, ora e batteria (24 fino alla 1.4; l'utente: più vicini) */

/* Messaggio degli aggiornamenti: prende il posto di una voce intera (la seconda sotto la barra) o di due (le prime due).
 * largo = il testo. zona = dove un tocco lo chiude: larga come le righe, così accanto non si apre una voce che non si
 * vede. */
#define DW_MSG_PAD 76
#define DW_MSG_MAX_W 760
dw_rett dw_msg_rett(int righe, int largo);
dw_rett dw_msg_zona(dw_rett messaggio);

/* ------------------------------------------------------------ finestre */

enum {
	DW_FIN_NORMALE,  /* titolo, una o due righe, da 0 a 3 pulsanti */
	DW_FIN_CASELLA,  /* con la casella al posto della seconda riga */
	DW_FIN_BARRA,    /* luminosità, soglia del microfono, scaricamento */
	DW_FIN_ATTESA,   /* connessione in casa e attese, con Annulla */
	DW_FIN_INTERNET, /* connessione via Internet, con le quattro fasi */
	DW_FIN_PAGINA,   /* testo lungo: novità, aggiornamento delicato, licenza */
	DW_FIN_ZONE,     /* zone del touch posteriore */
	DW_FIN_QR,       /* accesso PSN: i pulsanti uno sotto l'altro, nella colonna di destra */
	DW_FIN_N
};

/* Altezze contate dal bordo alto della finestra; 0 = non c'è */
typedef struct {
	short w, h;
	short titolo, riga1, riga2; /* righe di base */
	short pulsanti;             /* bordo alto dei pulsanti */
} dw_fin_mis;
extern const dw_fin_mis DW_FIN[DW_FIN_N];

#define DW_PULS_W 250
#define DW_PULS_W3 186  /* quando sono tre */
#define DW_PULS_H 60
#define DW_PULS_PAD 8   /* la zona da toccare sporge di tanto sopra e sotto il pulsante */
#define DW_PULS_ARIA 24 /* fra due pulsanti vicini */
#define DW_PULS_ARIA3 18
#define DW_PULS_TESTO 46 /* del pulsante, quanto non è scritta: simbolo (18), spazio (10) e margini (9 per lato) */
#define DW_FIN_MARGINE 24 /* fra una riga di testo e il bordo della finestra */

/* casella "metti anche la PS5 in riposo" */
#define DW_CASELLA_Y 112
#define DW_CASELLA_H 62
#define DW_CASELLA_RIGA 149
/* barra a 10 livelli, o piena a poco a poco: altezza, zona del dito, riga sotto */
#define DW_BARRA_SEG 36
#define DW_BARRA_SPAZIO 6
#define DW_BARRA_W (10 * DW_BARRA_SEG + 9 * DW_BARRA_SPAZIO)
#define DW_BARRA_Y 112
#define DW_BARRA_H 20
#define DW_BARRA_SOTTO 161
/* fasi della connessione via Internet */
#define DW_FASI_Y 140
#define DW_FASI_PASSO 34
/* pagina di testo: prima riga (con o senza la riga sotto il titolo) e ultima possibile */
#define DW_PAGINA_MARGINE 35
#define DW_PAGINA_TESTO 108
#define DW_PAGINA_TESTO_SOLO 78
#define DW_PAGINA_FINE 436
#define DW_PAGINA_PASSO 22
#define DW_PAGINA_PASSO_MIN 18
/* zone del touch posteriore: il pannello disegnato e la riga sotto */
#define DW_ZONE_PAN_X 180
#define DW_ZONE_PAN_Y 136
#define DW_ZONE_PAN_W 600
#define DW_ZONE_PAN_H 244
#define DW_ZONE_STATO 406
/* finestra del QR: lato del quadrato, colonna di destra, righe e pulsanti */
#define DW_QR_LATO 508
#define DW_QR_COL_X 548 /* dal bordo sinistro della finestra */
#define DW_QR_COL_W 356
#define DW_QR_TESTO 124
#define DW_QR_PASSO 26
#define DW_QR_PASSO2 23
#define DW_QR_STACCO 10
#define DW_QR_PULS_W 300
#define DW_QR_PULS2 444 /* il secondo pulsante; il primo è DW_FIN[DW_FIN_QR].pulsanti */

dw_rett dw_fin_rett(int fin);
/* Il pulsante i (da sinistra, o dall'alto nel QR) di n: quello che si disegna */
dw_rett dw_fin_pulsante(int fin, int n, int i);
/* La sua zona da toccare */
dw_rett dw_fin_pulsante_zona(int fin, int n, int i);
/* Quale degli n pulsanti è sotto il punto (-1 = nessuno) */
int dw_fin_pulsante_a(int fin, int n, int x, int y);
/* Casella e barra: zone da toccare, già sullo schermo */
dw_rett dw_fin_casella(void);
dw_rett dw_fin_barra_zona(void);
/* Livello della barra (1..10) sotto la x del dito */
int dw_fin_barra_livello(int x);

/* ------------------------------------------------------------ menu in gioco */

#define DW_GIOCO_VOCI 7
#define DW_GIOCO_X 56
#define DW_GIOCO_Y 5
#define DW_GIOCO_W 470
#define DW_GIOCO_H 534
#define DW_GIOCO_TITOLO (DW_GIOCO_Y + 46)
#define DW_GIOCO_RIGA (DW_GIOCO_Y + 96) /* riga di base della prima voce */
#define DW_GIOCO_PASSO 60
#define DW_GIOCO_SU 32
#define DW_GIOCO_BARRA_X (DW_GIOCO_X + 36) /* 10 segmenti da 20 px + 4 */
#define DW_GIOCO_SEG 24
#define DW_GIOCO_BARRA_H 10
#define DW_GIOCO_FILO (DW_GIOCO_H - 44) /* separa i suggerimenti dalle voci */
#define DW_GIOCO_STAT_X 560
#define DW_GIOCO_STAT_W 344

dw_rett dw_gioco_riga(int i);
/* Zona dei segmenti di una riga con la barra: il livello va sotto il dito. La scritta resta fuori: toccare "Volume" sceglie
 * soltanto la riga, se no il volume cambierebbe di colpo, anche verso il massimo con le cuffie. */
dw_rett dw_gioco_barra(int i);
int dw_gioco_riga_a(int x, int y); /* -1 = nessuna */

#ifdef __cplusplus
}
#endif

#endif /* DW_MISURE_H */
