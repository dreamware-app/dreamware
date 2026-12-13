/* SPDX-License-Identifier: AGPL-3.0-or-later
 * Dreamware: aggiornamenti OTA, tappa 6: cosa mostra la pagina Aggiornamenti, tutto puro (niente disegno,
 * file, rete né testi a schermo: si torna un valore, le frasi sono in vita/client/ota_testi.h).
 * Specifica: research_notes/Aggiornamenti OTA/piano_tappa6.md (i numeri fra parentesi sono le sue sezioni;
 * le lettere delle schermate, A, B, B2..., sono quelle della tabella S2).
 *
 *  - ricorda.txt: quello che la pagina deve ricordare fra un avvio e l'altro (3);
 *  - dw_ota_scegli: dallo stato su disco a schermata, sottotitolo, pulsanti e pallino (3, S1, S2);
 *  - barra pesata e tempo stimato del download (5);
 *  - quando parte il controllo automatico e cosa si annuncia (4);
 *  - da un codice d'errore alla riga della tabella dei messaggi (7).
 */
#ifndef DW_OTA_VISTA_H
#define DW_OTA_VISTA_H

#include "dw/common.h"
#include "dw/ota_installa.h"
#include "dw/ota_manifesto.h"
#include "dw/scarico.h"

#ifdef __cplusplus
extern "C" {
#endif

/* ------------------------------------------------------------ ricorda.txt (3) */

/* ricorda.txt, a capo LF, una chiave per riga, in quest'ordine:
 *   formato=1
 *   canale=stabile|prova
 *   controllo=N      (ultimo controllo riuscito, secondi UTC; 0 = mai)
 *   trovata=N        (serie dell'ultima versione trovata; 0 = niente di nuovo)
 *   versione=X.Y     (il suo nome; vuoto solo con trovata=0)
 *   avvisata=N       (serie già annunciata con il messaggio al centro)
 *   saltata=N        (serie tornata indietro)
 *   saltata_mano=0|1 (1 = l'ha tolta l'utente)
 *   fine=1
 * In lettura l'ordine non conta (tranne fine=1, ultima: senza, il file è tagliato) e le chiavi sconosciute si
 * ignorano (versioni successive). */
#define DW_OTA_RICORDA_TESTO_MAX 512u

typedef struct {
	dw_ota_canale canale;
	int64_t controllo;
	uint32_t trovata;
	char versione[6];
	uint32_t avvisata;
	uint32_t saltata;
	bool saltata_mano;
} dw_ota_ricorda;

/* Niente da ricordare (primo uso). */
void dw_ota_ricorda_iniziale(dw_ota_ricorda *r, dw_ota_canale canale);
/* true = letto. false = si riparte da zero, con *r già iniziale: file mancante (testo NULL), tagliato, rovinato, di
 * un formato sconosciuto o di un altro canale. Al peggio è un annuncio in più. */
bool dw_ota_ricorda_leggi(const char *testo, size_t len, dw_ota_canale canale, dw_ota_ricorda *r);
/* Testo da salvare: byte scritti (senza NUL) o 0 se r non è valido o cap non basta. */
size_t dw_ota_ricorda_testo(const dw_ota_ricorda *r, char *out, size_t cap);

/* Dopo un controllo arrivato fino alla verifica (dw_ota_verifica: e, con serie e versione del manifesto). true = il
 * controllo è riuscito e r va salvato: trovata diventa la serie letta se si può installare, anche solo a mano, e 0
 * se è rifiutata per la serie (così una Release tolta da GitHub non resta "disponibile" per sempre). false =
 * manifesto non autentico o errore: r non cambia. */
bool dw_ota_ricorda_cercato(dw_ota_ricorda *r, dw_ota_esito e, uint32_t serie, const char *versione, int64_t ora);
/* La versione serie è tornata indietro (mano: l'ha tolta l'utente). Se trovata è più bassa sale anche lei, così la
 * schermata ha sempre un nome da mostrare. */
void dw_ota_ricorda_tornata(dw_ota_ricorda *r, uint32_t serie, const char *versione, bool mano);

/* ------------------------------------------------------------ schermata (3, S1, S2) */

typedef enum {
	DW_OTA_SC_SENZA_CANALE = 0,   /* A */
	DW_OTA_SC_RIPOSO,             /* B */
	DW_OTA_SC_AGGIORNATA,         /* B2: cercato da poco, niente di nuovo */
	DW_OTA_SC_DISPONIBILE,        /* C */
	DW_OTA_SC_A_META,             /* D: download da riprendere */
	DW_OTA_SC_PRONTA,             /* E */
	DW_OTA_SC_IN_PROVA,           /* F */
	DW_OTA_SC_IN_PROVA_RIAVVIA,   /* F con un plugin nuovo non ancora visto (tappa 5, 5.3): cambia la riga 1 */
	DW_OTA_SC_NON_FINITO,         /* G: finestra "Aggiornamento non finito" */
	DW_OTA_SC_SI_CHIUDE,          /* I */
	DW_OTA_SC_CHIUSURA_FERMA,     /* I2 */
	DW_OTA_SC_RIAVVIA,            /* riga 6 con Dreamware Aggiornamento ancora aperta: DW_OTA_AV_AGG_APERTA */
	DW_OTA_SC_REINSTALLA,         /* L: Dreamware Aggiornamento manca o è rovinata */
	DW_OTA_SC_TORNATA_GUASTO,     /* M */
	DW_OTA_SC_TORNATA_MANO,       /* M2 */
	DW_OTA_SC_ILLEGGIBILE,        /* N: finestra "Aggiornamento non riconosciuto" */
	DW_OTA_SC_ILLEGGIBILE_FERMO,  /* N2: illeggibile e non si può togliere */
} dw_ota_schermata;
#define DW_OTA_SCHERMATE 17

/* Sottotitolo della voce Aggiornamenti: "Versione 0.2" più... (X.Y = dw_ota_scelta.versione) */
typedef enum {
	DW_OTA_ST_VERSIONE = 0,  /* niente altro */
	DW_OTA_ST_CERCA,         /* "cerca la versione nuova" */
	DW_OTA_ST_RECENTE,       /* "è la più recente" */
	DW_OTA_ST_DISPONIBILE,   /* "disponibile la X.Y" */
	DW_OTA_ST_PRONTA,        /* "la X.Y è pronta da installare" */
	DW_OTA_ST_IN_PROVA,      /* "installata da poco" */
	DW_OTA_ST_NON_FINITO,    /* "aggiornamento non finito" */
	DW_OTA_ST_INTERVENTO,    /* "serve il tuo intervento" */
	DW_OTA_ST_TOLTA,         /* "la X.Y è stata tolta" */
} dw_ota_sottotitolo;
#define DW_OTA_SOTTOTITOLI 9

/* Scritta di un pulsante. Cosa fa lo dice la schermata: "Riprova" in M cerca, in I2 riprova la chiusura. */
typedef enum {
	DW_OTA_P_NIENTE = 0,  /* il pulsante non c'è; se ne resta uno solo, X e O lo premono tutti e due */
	DW_OTA_P_HO_CAPITO,
	DW_OTA_P_CERCA,       /* "Cerca ora" */
	DW_OTA_P_AGGIORNA,
	DW_OTA_P_RIPRENDI,
	DW_OTA_P_INSTALLA,    /* "Installa ora" */
	DW_OTA_P_RIPROVA,
	DW_OTA_P_RIMETTI,
	DW_OTA_P_APRI,
	DW_OTA_P_TOGLI,
	DW_OTA_P_TORNA,       /* "Torna alla P": solo sul triangolo */
	DW_OTA_P_CHIUDI,
	DW_OTA_P_PIU_TARDI,
} dw_ota_pulsante;

/* Il pacchetto pronto in scarico/ (pronto.txt con manifest.txt e manifest.sig accanto). */
typedef enum {
	DW_OTA_PK_ASSENTE = 0,     /* pronto.txt non c'è (un manifest.txt da solo è un download a metà) */
	DW_OTA_PK_DA_VERIFICARE,   /* pronto.txt letto, firma non ancora guardata: basta per il sottotitolo, ma niente
	                            * "Installa ora" (aprendo la finestra si verifica e si richiama) */
	DW_OTA_PK_BUONO,           /* passa la verifica adesso */
	DW_OTA_PK_RIFIUTATO,       /* la verifica dice no, o accanto a pronto.txt manca davvero manifest.txt o manifest.sig */
	DW_OTA_PK_NON_LETTO,       /* errore della scheda o memoria su uno dei file o sullo stato della verifica (R6) */
} dw_ota_pacchetto;
#define DW_OTA_PACCHETTI 5

/* Lo stato su disco, letto da chi chiama all'apertura e quando qualcosa cambia, mai a ogni fotogramma. */
typedef struct {
	/* il giornale (righe 1-8) */
	int giornale;              /* dw_oi_giornale_carica: 1 = letto, 0 = non c'è, -1 = illeggibile */
	bool elenco;               /* con -1: precedente/elenco.txt si legge */
	bool scartabile;           /* con -1: dw_oi_client_scartabile */
	dw_oi_fase fase;           /* con 1, come fermo e avvii */
	bool fermo;
	uint32_t avvii;
	bool plugin_non_visti;     /* in PROVA: dw_oi_plugin_da_vedere, e passati i 15 s non si sono visti (tappa 5, 5.3) */
	bool al_lavoro;            /* il client sta chiudendo l'aggiornamento di prima (nel menu, ogni 5 s) */
	bool aggiorna_aperta;      /* Dreamware Aggiornamento è ancora aperta */
	bool in_prova;             /* c'è versione.in_prova */
	bool aggiorna_installata;  /* c'è ux0:app/DRMW00002/eboot.bin */
	bool precedente;           /* dw_oi_precedente: c'è la versione P sulla scheda */
	/* scarico/ (righe 10-14) */
	dw_ota_pacchetto pacchetto;
	uint32_t pacchetto_serie;  /* di pronto.txt; con BUONO e DA_VERIFICARE */
	char pacchetto_versione[6]; /* del manifesto accanto, "" se non si sa: allora vale ricorda.txt */
	uint32_t manifesto_serie;  /* di scarico/manifest.txt, 0 = non c'è o non si capisce */
	/* il resto */
	uint32_t serie_installata; /* DW_SERIE */
	bool canale;               /* indirizzo e chiave del canale di questa build ci sono */
	int64_t ora;               /* secondi UTC */
	const dw_ota_ricorda *ricorda; /* NULL = niente da ricordare */
} dw_ota_disco;

typedef struct {
	dw_ota_schermata schermata;
	dw_ota_sottotitolo sottotitolo;
	dw_ota_pulsante x, triangolo, o;
	bool pallino;              /* giallo, sulla voce e sull'icona della categoria */
	bool togli_pacchetto;      /* riga 11: chi chiama toglie in silenzio pronto.txt e poi manifest.txt. Solo con
	                            * BUONO (superato) o RIFIUTATO, mai dopo un errore di lettura */
	uint32_t serie;            /* della versione X.Y di cui si parla (C, D, E, M, M2), 0 nelle altre */
	char versione[6];          /* il suo nome; "" nelle altre schermate, o con DA_VERIFICARE se non si sa ancora */
} dw_ota_scelta;

/* La tabella della sezione 3 dall'alto: vale la prima riga che torna. */
dw_ota_scelta dw_ota_scegli(const dw_ota_disco *d);

/* ------------------------------------------------------------ barra e tempo del download (5) */

/* Ogni file pesa i suoi byte più questi, che valgono il tempo dei rimandi (0,6-1,1 s): con i soli byte la barra
 * starebbe ferma e poi salterebbe. */
#define DW_OTA_BARRA_FISSO (512u * 1024u)
#define DW_OTA_BARRA_PIENA 1000u

typedef struct {
	uint64_t byte;        /* di tutti i file da scaricare */
	uint32_t file;        /* quanti sono */
	uint64_t byte_fatti;  /* dei file già interi */
	uint32_t file_fatti;
	uint64_t byte_ora;    /* arrivati del file in corso, compresi quelli di un giro prima; 0 = ancora nei rimandi */
} dw_ota_avanzamento;

/* Barra da 0 a DW_OTA_BARRA_PIENA. prima = il valore dell'ultima volta (0 all'inizio): non torna mai indietro,
 * neanche se un file ricomincia. Non è una percentuale da scrivere: i MB accanto sono quelli veri. */
uint32_t dw_ota_barra(const dw_ota_avanzamento *a, uint32_t prima);

/* Secondi che mancano, già arrotondati per il testo: da 5 a 90 a passi di 5 ("circa 10 secondi"), poi 120, 180...
 * ("circa 2 minuti"). 0 = riga vuota: meno di 2 s passati, meno di 5 s al termine o niente ancora arrivato.
 * inizio = la barra quando il download è cominciato, con i byte di un giro prima già contati. */
uint32_t dw_ota_tempo(uint32_t inizio, uint32_t barra, uint64_t passati_ms);

/* ------------------------------------------------------------ controllo automatico (4) */

#define DW_OTA_AUTO_OGNI_S 86400          /* 24 ore dall'ultimo controllo riuscito */
#define DW_OTA_AUTO_ATTESA_US 60000000u   /* menu e Wi-Fi di fila */
#define DW_OTA_AUTO_BUCO_US 2000000u      /* fra due giri del ciclo: oltre, l'attesa riparte */

/* Cercato da meno di 24 ore? Mai (0) e nel futuro (orologio corretto all'indietro) = no. */
bool dw_ota_controllo_recente(int64_t ora, int64_t controllo);

/* Fra un giro e l'altro; tutto a zero all'avvio. */
typedef struct {
	bool conta;         /* l'attesa è cominciata */
	uint64_t da_us, giro_us;
	unsigned risvegli;
	bool fallito;       /* lo mette chi chiama quando il controllo non riesce: basta fino al prossimo risveglio */
} dw_ota_auto;

typedef struct {
	uint64_t ora_us;    /* dw_time_us */
	unsigned risvegli;  /* g_resume_n */
	bool acceso;        /* interruttore "Controllo automatico" */
	bool canale;        /* indirizzo e chiave del canale ci sono */
	bool wifi;          /* collegato */
	bool avviato;       /* passati i primi 30 s dell'avvio */
	bool ora_ok;        /* ora credibile: dw_clock_plausible (dwtls_clock_ok scrive una riga a ogni chiamata) */
	bool occupato;      /* accesso o rinnovo PSN in corso o in attesa, o un altro lavoro di rete degli aggiornamenti */
	int64_t ora;        /* secondi UTC */
	int64_t controllo;  /* ricorda.txt */
} dw_ota_auto_in;

/* A ogni giro del ciclo del menu, e solo lì: partite, finestre, Impostazioni e standby lasciano un buco e l'attesa
 * riparte da sola. true = è il momento: chi chiama guarda R8 (dwo_scarico_libero legge il giornale, quindi non a
 * ogni giro) e fa partire il lavoro. Dopo un true l'attesa riparte, quindi con R8 occupato si riguarda dopo 60 s. */
bool dw_ota_auto_giro(dw_ota_auto *a, const dw_ota_auto_in *in);

/* C'è da annunciare la versione trovata? Una volta sola per serie, mai una tornata indietro. Quando il messaggio esce
 * davvero chi chiama mette avvisata = trovata e salva. r può essere NULL. */
bool dw_ota_da_annunciare(const dw_ota_ricorda *r, uint32_t serie_installata);

/* ------------------------------------------------------------ messaggi (7) */

/* Una voce per ogni riga della tabella. */
typedef enum {
	DW_OTA_AV_NESSUNO = 0,       /* riuscito, o fermato dall'utente: niente da dire */
	DW_OTA_AV_WIFI,              /* "Wi-Fi non collegato" */
	DW_OTA_AV_ORA,               /* "L'ora della PSVITA non è giusta" */
	DW_OTA_AV_SERVER,            /* "Server non verificato" */
	DW_OTA_AV_CONNESSIONE,       /* "Connessione non riuscita" */
	DW_OTA_AV_RISPOSTA,          /* "Risposta inattesa del server" */
	DW_OTA_AV_NON_AUTENTICO,     /* "Aggiornamento non autentico" */
	DW_OTA_AV_GIA_RECENTE,       /* schermata B2 */
	DW_OTA_AV_NIENTE_DI_NUOVO,   /* "Nessuna versione nuova" */
	DW_OTA_AV_A_MANO,            /* "Da installare a mano": serie minima, firmware o modello, oppure un manifesto firmato
	                              * bene con regole che questa versione non conosce (un nome di file nuovo, più file...).
	                              * Per il formato dei dati solo se è più basso, cioè un rilascio sbagliato: uno più alto
	                              * si installa da qui */
	DW_OTA_AV_BATTERIA,          /* "Batteria scarica" */
	DW_OTA_AV_SPAZIO,            /* "Spazio insufficiente" */
	DW_OTA_AV_SCHEDA_PIENA,      /* "Scheda di memoria piena" */
	DW_OTA_AV_SCHEDA_ERRORE,     /* "Errore della scheda di memoria" */
	DW_OTA_AV_INTERROTTO,        /* "Download interrotto" */
	DW_OTA_AV_FILE_ROVINATO,     /* "File scaricato rovinato" */
	DW_OTA_AV_RISCARICA,         /* "Da scaricare di nuovo" */
	DW_OTA_AV_REINSTALLA,        /* schermata L */
	DW_OTA_AV_AGG_APERTA,        /* "Riavvia la PSVITA": Dreamware Aggiornamento rimasta aperta */
	DW_OTA_AV_DWBOOT,            /* "Riavvia la PSVITA": plugin d'avvio non pronto */
	DW_OTA_AV_DWBOOT_MAI,        /* "Installazione da finire": plugin d'avvio mai partito, manca la riga in config.txt */
	DW_OTA_AV_MEMORIA,           /* "Riavvia la PSVITA": memoria insufficiente */
	DW_OTA_AV_NON_RIUSCITO,      /* "Aggiornamento non riuscito" */
	DW_OTA_AV_OCCUPATO,          /* "Dreamware è occupato" */
	DW_OTA_AV_SENZA_PRECEDENTE,  /* "Nessuna versione precedente" */
} dw_ota_avviso;
#define DW_OTA_AVVISI 25

/* Da uno scaricamento (dw_https_scarica) alla sua riga. file = false per manifesto e firma, true per i file
 * dell'aggiornamento: lì la rete che cade è DW_OTA_AV_INTERROTTO, ed è il solo caso in cui vale la pena riprovare lo
 * stesso file da soli. Un errore senza scaricamento (radici TLS, indirizzo) si passa con DW_SCARICO_FATTO.
 * "Scheda piena" ed "errore della scheda" hanno lo stesso codice: libero = byte liberi letti dopo l'errore (-1 = non
 * letti), mancano = byte ancora da scrivere; con meno di mancano + 1 MB è piena. */
dw_ota_avviso dw_ota_avviso_scarico(bool file, dw_err e, dw_scarico_fine fine, int64_t libero, uint64_t mancano);
/* Dalla verifica del manifesto alla sua riga. serie (del manifesto) distingue i due rifiuti per la serie;
 * formato_ok: dw_ota_formato_ok fra il suo formato dei dati e quello di questa build. Un DW_OTA_AV_NON_AUTENTICO può
 * essere una Release uscita fra manifesto e firma: si riscarica la coppia una volta prima di dirlo. */
dw_ota_avviso dw_ota_avviso_verifica(dw_ota_esito e, uint32_t serie, uint32_t serie_installata, bool formato_ok);

#ifdef __cplusplus
}
#endif

#endif /* DW_OTA_VISTA_H */
