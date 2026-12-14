/* SPDX-License-Identifier: AGPL-3.0-or-later
 * Dreamware — aggiornamenti OTA (strada B, tappe 4 e 5): installazione e ritorno indietro.
 * Specifica: research_notes/Aggiornamenti OTA/piano_tappa4.md (i numeri fra parentesi sono le sue sezioni) e, per
 * dwps e dwboot, piano_tappa5.md ("T5" e la sezione); per la pagina Aggiornamenti piano_tappa6.md ("T6").
 *
 * Qui c'è tutto quello che decide e tocca i file delle due app, su un file system astratto (dw_oi_fs): lo
 * stesso codice gira sulla PSVITA (vita/common/ota_installa_vita.c, usato dal client DRMW00001 e da Dreamware
 * Aggiornamento DRMW00002) e sul PC nei test, che lo interrompono dopo OGNI operazione. Fuori da qui restano
 * la verifica della firma (dw/ota_manifesto.h), lo schermo, i blocchi, i lanci e i riavvii.
 *
 * Chi usa cosa:
 *  - il client (vita/client/ota_installa.c): dw_oi_piano, dw_oi_prepara, dw_oi_client_avvio,
 *    dw_oi_client_chiudi, dw_oi_client_conferma, dw_oi_client_mostrato, dw_oi_client_conti,
 *    dw_oi_client_scarta_illeggibile; per i plugin dw_oi_cambia, dw_oi_plugin_da_provare, dw_oi_plugin_da_vedere,
 *    dw_oi_dwps_pending_testo, dw_oi_dwps_pending_di, dw_oi_registro_di_adesso;
 *  - Dreamware Aggiornamento (vita/aggiorna/installa.c): dw_oi_decidi_aggiorna, dw_oi_giornale_coerente,
 *    dw_oi_avanti, dw_oi_indietro, dw_oi_solo_segni, dw_oi_ferma, dw_oi_precedente, dw_oi_riavvio_dopo_ritorno;
 *  - tutti e due: i formati (giornale, richiesta, elenco), dw_oi_scarico_libero, dw_oi_dwboot_stato.
 *
 * Regole che il codice qui rispetta da solo (sezione 1):
 *  - R1: prima di un'azione automatica la scrittura che la precede è riletta (dw_oi_salva_verificato); per una
 *    cancellazione si controlla che il file non ci sia più (dw_oi_togli_verificato). Se non riesce, l'esito lo
 *    dice (DW_OI_U_MENU_PIENA, dw_oi_client_esito.piena) e non c'è nessun passaggio da fare.
 *  - R2: i contatori si alzano prima dell'azione e tornano a zero solo quando la fase cambia davvero (partite e
 *    partita_ok no: valgono da PROVA a OK).
 *  - R5: fra la cancellazione e la rinomina dello stesso file nessun'altra operazione (solo dopo_op con
 *    zona_critica = true: chi la riceve non deve toccare il disco).
 *  - R6: un file si cancella solo dopo averne ricalcolato l'impronta; un errore di lettura non cancella mai.
 * Restano a chi chiama: R3 (l'altra app chiusa prima di toccare la sua cartella), R4, R7, R8 e R10.
 *
 * Niente thread: un motore alla volta per processo. Niente memoria presa qui: il giornale (circa 10 KB, non
 * sullo stack di un thread piccolo) e lo spazio di lavoro (dw_oi_lavoro) li dà chi chiama.
 */
#ifndef DW_OTA_INSTALLA_H
#define DW_OTA_INSTALLA_H

#include "dw/common.h"
#include "dw/crypto.h"
#include "dw/ota_manifesto.h"
#include "dw/ota_piano.h"

#ifdef __cplusplus
extern "C" {
#endif

/* ------------------------------------------------------------ misure e freni */

#define DW_OI_GIORNALE_TESTO_MAX 16384u /* byte di giornale.txt e di elenco.txt */
#define DW_OI_RICHIESTA_TESTO_MAX 512u  /* byte di richiesta.txt */
#define DW_OI_MOTIVO_MAX 120u           /* byte di motivo= (UTF-8) */
#define DW_OI_PERCORSO_MAX 160u         /* percorso composto qui, NUL compreso */

/* freni (sezione 8) */
#define DW_OI_RIPRESE_AVANTI 2u     /* INSTALLA: passaggi automatici in avanti; poi uno all'indietro, poi fermo */
#define DW_OI_RIPRESE_RIPRISTINO 2u /* RIPRISTINO: passaggi automatici, poi fermo */
#define DW_OI_AVVII_MAX 2u          /* PROVA: avvii senza conferma; al successivo si torna indietro (D4) */
#define DW_OI_PARTITE_MAX 2u        /* PROVA e OK: partite con un plugin nuovo mai finite, poi si torna indietro */
#define DW_OI_TENTATIVI_AGG 2u      /* tentativi falliti del client sulla metà aggiorna, poi fermo (se la corrente
                                     * manca durante un tentativo ne vale uno in più) */

/* una richiesta del client vale 10 minuti sull'orologio (rtc), come quella delle prove */
#define DW_OI_RICHIESTA_MAX_US 600000000ULL

/* ------------------------------------------------------------ tipi */

/* Le due app sono dw_ota_app (DW_OTA_APP_DREAMWARE, DW_OTA_APP_AGGIORNA). "Metà aggiorna" = le voci di
 * DRMW00002, che installa e rimette il client; la metà dreamware la installa e la rimette DRMW00002. */

typedef enum {
	DW_OI_PREPARATO = 0,    /* copie fatte, metà aggiorna in corso o fatta; Dreamware ancora tutto N */
	DW_OI_INSTALLA = 1,     /* DRMW00002 sta installando Dreamware */
	DW_OI_PROVA = 2,        /* tutto installato, versione da confermare (90 s di menu) */
	DW_OI_OK = 3,           /* confermata; precedente/ resta per il ritorno indietro a mano */
	DW_OI_RIPRISTINO = 4,   /* DRMW00002 sta rimettendo Dreamware N */
	DW_OI_RIPRISTINATO = 5, /* Dreamware tutto N: al client resta la metà aggiorna */
	DW_OI_ANNULLATO = 6,    /* Dreamware mai toccato: al client resta la metà aggiorna */
} dw_oi_fase;
#define DW_OI_FASI 7

typedef enum {
	DW_OI_SOSTITUISCI = 0,  /* il file c'era: copia in precedente/ */
	DW_OI_NUOVO = 1,        /* il file non c'era: all'indietro si cancella */
} dw_oi_azione;

typedef enum {
	DW_OI_CAUSA_NESSUNA = 0,
	DW_OI_CAUSA_INTERROTTO,  /* preparazione interrotta o non riuscita nel client, batteria scesa: la versione si può
	                          * riprovare */
	DW_OI_CAUSA_NON_PARTE,   /* DRMW00002 N+1 non ha letto la richiesta */
	DW_OI_CAUSA_RIFIUTO,     /* pacchetto rifiutato da DRMW00002 (firma, regole) */
	DW_OI_CAUSA_CONTROLLO,   /* controllo sbagliato, rinomina rifiutata, avanti impossibile */
	DW_OI_CAUSA_RIPRESA,     /* riprese in avanti finite */
	DW_OI_CAUSA_DWBOOT,      /* ritorno chiesto da dwboot (regola b) */
	DW_OI_CAUSA_AVVII,       /* ritorno chiesto dal client (D4) */
	DW_OI_CAUSA_MANO,        /* scelto dall'utente */
	DW_OI_CAUSA_INCOERENTE,  /* file diversi da quelli del giornale, niente toccato */
	DW_OI_CAUSA_PLUGIN,      /* ritorno chiesto dal client: un plugin nuovo blocca la PSVITA (T5 5.2) */
	DW_OI_CAUSA_ALTRA,       /* parola di una versione successiva */
} dw_oi_causa;
#define DW_OI_CAUSE 12

/* Un file che cambia (riga file= del giornale). */
typedef struct {
	dw_ota_app app;
	dw_oi_azione azione;
	char nome[DW_OTA_NOME_MAX];    /* elenco chiuso dei manifesti, testo esatto */
	uint32_t byte_v;               /* installato prima (0 per DW_OI_NUOVO) */
	uint8_t sha_v[DW_SHA256_SIZE];
	uint32_t byte_n;               /* del manifesto */
	uint8_t sha_n[DW_SHA256_SIZE];
} dw_oi_voce;

typedef struct {
	char versione[6];              /* "0.2" */
	uint32_t serie;
	uint32_t formato_dati;
} dw_oi_versione;

/* giornale.txt (e precedente/elenco.txt, che è il giornale in fase PREPARATO, scritto una volta sola). */
typedef struct {
	dw_oi_fase fase;
	uint8_t id[DW_SHA256_SIZE];    /* SHA-256 di scarico/manifest.txt */
	dw_ota_canale canale;
	char tag[DW_OTA_TAG_MAX + 1];
	dw_oi_versione da, a;          /* N e N+1 (a.serie > da.serie) */
	uint32_t riprese;              /* passaggi automatici del client in questa fase */
	uint32_t avvii;                /* avvii in PROVA senza conferma né partita */
	uint32_t tentativi_agg;        /* tentativi del client sulla metà aggiorna in questa fase */
	bool fermo;                    /* nessuna azione automatica del client */
	dw_oi_causa causa;
	char motivo[DW_OI_MOTIVO_MAX + 1];
	bool mostrato;                 /* messaggio "aggiornato" già visto */
	/* Solo con dwps o dwboot fra le voci (T5 4). Non si azzerano ai cambi di fase: valgono da PROVA a OK */
	uint32_t partite;              /* partite cominciate con un plugin nuovo e mai tornate al menu */
	bool partita_ok;               /* i plugin nuovi hanno finito bene una partita, o nessuno chiede più il ritorno */
	dw_oi_voce voce[DW_OTA_FILE_MAX]; /* sempre nell'ordine d'installazione (dw_oi_ordina) */
	size_t n_voci;
} dw_oi_giornale;

/* modo= di richiesta.txt */
typedef enum { DW_OI_MODO_INSTALLA = 0, DW_OI_MODO_RIPRISTINA = 1, DW_OI_MODO_MENU = 2 } dw_oi_modo;
#define DW_OI_MODI 3

/* richiesta.txt: dal client a DRMW00002, subito prima del lancio */
typedef struct {
	dw_oi_modo modo;
	dw_oi_causa causa;
	uint8_t id[DW_SHA256_SIZE];    /* id del giornale (zeri se illeggibile, solo con modo=menu) */
	uint64_t t0a;                  /* µs dall'accensione */
	uint64_t rtc0;                 /* µs dell'orologio */
	uint32_t pid_client;
} dw_oi_richiesta;

const char *dw_oi_fase_nome(dw_oi_fase f);    /* "PREPARATO", ... "?" */
const char *dw_oi_causa_nome(dw_oi_causa c);  /* "", "interrotto", ... */
const char *dw_oi_modo_nome(dw_oi_modo m);    /* "installa", "ripristina", "menu" */

/* ------------------------------------------------------------ formati (sezione 3) */

/* Regole comuni: "formato=1" , a capo LF, chiavi conosciute obbligatorie e una volta sola, chiavi sconosciute
 * ignorate (una versione vecchia legge il giornale di una nuova), ultima riga "fine=1". Formato sconosciuto,
 * testo troncato o fuori regola = false, cioè "illeggibile". Nel giornale partite= e partita_ok= si scrivono sempre ma
 * sono facoltative in lettura (assenti = 0): la DRMW00002 nuova legge anche il giornale di un client di prima.
 *
 * Il giornale si scrive e si accetta solo se è coerente: a.serie > da.serie, almeno una voce, nomi ammessi per
 * il canale e mai ripetuti (neanche con altre maiuscole, né "X" con "X.part"), impronte vecchia e nuova
 * diverse. In lettura le voci finiscono sempre nell'ordine d'installazione. Una causa sconosciuta diventa
 * DW_OI_CAUSA_ALTRA, un motivo lungo si taglia; in scrittura i caratteri di controllo di motivo diventano '?'. */
size_t dw_oi_giornale_testo(const dw_oi_giornale *g, char *out, size_t cap); /* byte senza NUL, 0 = no */
bool dw_oi_giornale_leggi(const char *testo, size_t len, dw_oi_giornale *g);
size_t dw_oi_richiesta_testo(const dw_oi_richiesta *r, char *out, size_t cap);
bool dw_oi_richiesta_leggi(const char *testo, size_t len, dw_oi_richiesta *r);
/* La richiesta vale adesso? (rtc0 non nel futuro e di meno di 10 minuti fa) */
bool dw_oi_richiesta_fresca(const dw_oi_richiesta *r, uint64_t rtc_adesso);

/* Ordine d'installazione: prima le voci di aggiorna, poi quelle di dreamware; dentro un'app certs/, fonts/,
 * licenses/ (in ordine alfabetico), dwps.skprx, otaprova.self, eboot.bin, dwboot.suprx e per ultimo versione.txt. Il
 * ritorno indietro le percorre al contrario. dwboot dopo eboot.bin: una ripresa con la corrente mancata prima la
 * sorveglia ancora quello vecchio, e all'indietro è il secondo file rimesso (T5 5.1). */
void dw_oi_ordina(dw_oi_voce *voci, size_t n);

/* Voci di un'app nel giornale. */
size_t dw_oi_voci_app(const dw_oi_giornale *g, dw_ota_app app);
/* Byte delle copie da fare in precedente/ (le voci "sostituisci" delle due app): per lo spazio libero. */
uint64_t dw_oi_byte_copie(const dw_oi_giornale *g);

/* R8: scaricamento, stato della verifica e prove si possono toccare? Solo senza giornale o in fase OK. */
bool dw_oi_scarico_libero(const dw_oi_giornale *g, bool illeggibile);

/* ------------------------------------------------------------ plugin: dwps e dwboot (T5) */

#define DW_OI_DWPS "dwps.skprx"
#define DW_OI_DWBOOT "dwboot.suprx"

/* La voce di Dreamware con questo nome, NULL se il file non cambia (o g è NULL). */
const dw_oi_voce *dw_oi_cambia(const dw_oi_giornale *g, const char *nome);
/* R11: c'è dwps o dwboot fra le voci di Dreamware? Allora un ritorno indietro finito (DW_OI_U_RIPRISTINATO) chiude con
 * il riavvio, anche se in quel giro il plugin non è stato toccato: quello nuovo resta in memoria fino ad allora. */
bool dw_oi_riavvio_dopo_ritorno(const dw_oi_giornale *g);
/* In PROVA e in OK: c'è un plugin nuovo che non ha ancora finito bene una partita (partita_ok=0)? Finché è vero il
 * client conta le partite (dw_oi_client_conti) e all'avvio può chiedere il ritorno con causa=plugin. */
bool dw_oi_plugin_da_provare(const dw_oi_giornale *g);
/* I dati si possono già scrivere nel formato di questa versione (formato = DW_FORMATO_DATI)? letto: 1 = g è il giornale, 0 =
 * non c'è, -1 = non si legge. No finché la versione di prima può tornare da sola e usa un formato più basso: non
 * ritroverebbe i dati (docs/FIRMA.md, 6.1). */
bool dw_oi_dati_nuovi(int letto, const dw_oi_giornale *g, uint32_t formato);
/* Tornando a mano alla versione di prima, i dati salvati non si aprono più? Sì se usa un formato più basso e quelli di adesso sono
 * già nel formato nuovo: va detto prima di chiedere conferma, nelle due app. */
bool dw_oi_ritorno_perde(const dw_oi_giornale *g);
/* R12, in PROVA: prima di confermare (dw_oi_client_conferma) e prima di rimettere avvii a 0 il client deve aver visto
 * partire i plugin nuovi? Falso senza plugin fra le voci e quando indietro non si torna più da soli (partita_ok=1,
 * fermo=1, riprese finite): allora la versione si tiene. "Visto" lo decide il client (T5 5.3), tutti e due se ci sono
 * tutti e due:
 *  - dwps: attivo e con il numero compilato nel client (DWPS_VERSION);
 *  - dwboot: dw_oi_registro_di_adesso (margine 0) e dw_oi_dwboot_sorveglia(&s, DW_DWBOOT_NUMERO, 0).
 * Se a 15 s di menu ne manca uno: con avvii=1 il messaggio DW_OI_M_RIAVVIA, dopo la finestra "Aggiornamento non finito";
 * al terzo avvio ci pensa il contatore. */
bool dw_oi_plugin_da_vedere(const dw_oi_giornale *g);

/* dwps.pending: "sha256=<64 cifre>" del dwps.skprx che si sta per caricare, niente altro. Se all'avvio dopo c'è ancora,
 * quel caricamento non è mai tornato. Il testo davanti serve perché i client vecchi lo leggono con atoi. */
#define DW_OI_DWPS_PENDING_TESTO 72u /* "sha256=" + 64 + NUL */
void dw_oi_dwps_pending_testo(const uint8_t sha[DW_SHA256_SIZE], char out[DW_OI_DWPS_PENDING_TESTO]);
/* Il testo letto (NULL = il file non c'è) è di quel file? Confronto esatto: "", "3", "fatto" o altro = no. */
bool dw_oi_dwps_pending_di(const char *testo, const uint8_t sha[DW_SHA256_SIZE]);

/* ------------------------------------------------------------ classificazione (sezione 7) */

/* Cosa c'è in un posto: installato (ux0:app), precedente/ o scarico/. */
typedef enum {
	DW_OI_P_ASSENTE = 0,
	DW_OI_P_VECCHIO,     /* dimensione e SHA-256 di prima */
	DW_OI_P_NUOVO,       /* dimensione e SHA-256 del manifesto */
	DW_OI_P_ALTRO,       /* un altro file */
	DW_OI_P_ILLEGGIBILE, /* errore di lettura */
} dw_oi_posto;

typedef enum {
	DW_OI_C_FATTO = 0,
	DW_OI_C_DA_FARE,        /* cancella l'installato (se c'è) e rinomina la sorgente, oppure solo cancella */
	DW_OI_C_A_META,         /* l'installato manca, la sorgente c'è: solo la rinomina */
	DW_OI_C_COPIA_MANCANTE, /* in avanti: non c'è la copia del vecchio, niente da toccare */
	DW_OI_C_RESTA,          /* all'indietro: al posto di un "nuovo" c'è un altro file, si lascia */
	DW_OI_C_INCOERENTE,     /* combinazione che non può venire da noi: niente */
	DW_OI_C_SCONOSCIUTO,    /* un posto che decide non si legge: niente, si riprova */
} dw_oi_classe;

/* Tabella 7. Un posto illeggibile dà SCONOSCIUTO solo se il suo contenuto cambierebbe la classe. */
dw_oi_classe dw_oi_classifica(bool avanti, dw_oi_azione azione, dw_oi_posto inst, dw_oi_posto prec, dw_oi_posto scar);

const char *dw_oi_posto_nome(dw_oi_posto p);   /* "assente", "vecchio", ... */
const char *dw_oi_classe_nome(dw_oi_classe c); /* "fatto", "da fare", ... */

typedef struct {
	dw_oi_posto inst, prec, scar;
	dw_oi_classe classe;
} dw_oi_stato_voce;

/* ------------------------------------------------------------ file system astratto */

/* Ritorno delle funzioni: 0 = riuscito, DW_OI_FS_ASSENTE = il file non c'è, negativo = errore (il codice
 * della console, finisce nel registro). */
#define DW_OI_FS_ASSENTE 1

typedef enum {
	DW_OI_OP_COPIA = 0,
	DW_OI_OP_RINOMINA,
	DW_OI_OP_CANCELLA,
	DW_OI_OP_MKDIR,
	DW_OI_OP_SALVA,    /* giornale, elenco, versione.in_prova */
	DW_OI_OP_SVUOTA,   /* una cartella intera (precedente/, precedente.nuova/, scarico/) */
} dw_oi_op_tipo;

/* Un'operazione che ha (o avrebbe) cambiato il disco, appena finita. */
typedef struct {
	unsigned k;        /* numero in questo processo, da 1 */
	bool zona_critica; /* cancellato l'installato, rinomina ancora da fare: NIENTE I/O qui (R5) */
	dw_oi_op_tipo tipo;
	const char *da;    /* file o cartella */
	const char *a;     /* destinazione di copia e rinomina, NULL per le altre */
	int esito;         /* 0 o codice d'errore */
} dw_oi_op;

const char *dw_oi_op_nome(dw_oi_op_tipo t); /* "copia", "rinomina", ... */

/* Spazio di lavoro del motore: uno per processo, statico o da malloc, mai sullo stack. */
typedef struct {
	char testo[DW_OI_GIORNALE_TESTO_MAX + 1];
} dw_oi_lavoro;

typedef struct dw_oi_fs {
	void *ctx;
	/* c'è? (anche una cartella, con *byte = 0) */
	int (*stat)(void *ctx, const char *p, uint64_t *byte);
	/* dimensione e SHA-256 del file intero */
	int (*sha)(void *ctx, const char *p, uint64_t *byte, uint8_t sha[DW_SHA256_SIZE]);
	/* un testo piccolo intero in buf (al massimo cap byte, senza NUL). Per i file scritti con salva, se il file
	 * manca vale il suo .tmp (come dwf_apri_lettura_solo: senza rinominarlo). Più lungo di cap = errore */
	int (*leggi)(void *ctx, const char *p, char *buf, size_t cap, size_t *n);
	/* copia con sync; una destinazione che c'è già si riscrive */
	int (*copia)(void *ctx, const char *da, const char *a);
	/* la destinazione non c'è mai (sulla PSVITA sopra un file che c'è dà 0x80010011) */
	int (*rinomina)(void *ctx, const char *da, const char *a);
	int (*cancella)(void *ctx, const char *p);
	/* 0 anche se c'è già */
	int (*mkdir)(void *ctx, const char *p);
	/* scrittura intera e sicura: .tmp, sync, cancella, rinomina (dwf_salva) */
	int (*salva)(void *ctx, const char *p, const void *d, size_t n);
	/* toglie la cartella con tutto quello che contiene (solo i nomi ammessi), prima le sottocartelle e poi i file
	 * accanto (in scarico/ manifest.txt va per ultimo: finché c'è, la pulizia si riprende); 0 se alla fine non
	 * c'è più */
	int (*svuota)(void *ctx, const char *dir);
	/* dopo ogni operazione (può essere NULL): registro, schermo, guardiano, interruzioni delle prove */
	void (*dopo_op)(void *ctx, const dw_oi_op *op);
	/* prima di ogni voce di dw_oi_applica (può essere NULL): "File i di n", fuori dalla zona critica */
	void (*su_voce)(void *ctx, unsigned i, unsigned n, const dw_oi_voce *v, const dw_oi_stato_voce *s, bool avanti);

	dw_oi_lavoro *lavoro; /* obbligatorio */
	unsigned k;           /* operazioni fatte: lo tiene il motore, parte da 0 */
	/* ripiego (M1 o M2 fallite): copia in "<installato>.part", verifica e rinomina nella stessa cartella al
	 * posto della rinomina fra cartelle. Il motore lo accende da solo alla prima rinomina rifiutata */
	bool usa_copia;
} dw_oi_fs;

/* Percorsi, senza '/' finale. Sulla PSVITA: dw_oi_cartelle_psvita() in vita/common/ota_percorsi.h. */
typedef struct {
	const char *installata[DW_OTA_APP_N]; /* ux0:app/DRMW00001, ux0:app/DRMW00002 */
	const char *scarico;                  /* .../scarico, con <app>/<nome> */
	const char *pronto;                   /* .../scarico/pronto.txt */
	const char *precedente;               /* .../precedente, con <app>/<nome> */
	const char *precedente_nuova;         /* .../precedente.nuova */
	const char *elenco;                   /* .../precedente/elenco.txt */
	const char *elenco_nuovo;             /* .../precedente.nuova/elenco.txt */
	const char *giornale;                 /* .../giornale.txt */
	const char *in_prova;                 /* .../versione.in_prova */
} dw_oi_cartelle;

/* R1: salva e rilegge (dimensione e SHA-256 uguali). false = niente azione automatica dopo. */
bool dw_oi_salva_verificato(dw_oi_fs *fs, const char *p, const void *d, size_t n);
/* R1: toglie prima "<p>.tmp" (da solo verrebbe riletto come il file) e poi p; true se alla fine nessuno dei due
 * c'è più (anche se non c'erano). */
bool dw_oi_togli_verificato(dw_oi_fs *fs, const char *p);

/* Giornale: 1 = letto in *g, 0 = non c'è (o il suo primo salvataggio in PREPARATO non è mai finito), -1 = c'è ma
 * non si legge (illeggibile). Se c'è solo il .tmp intero finisce la rinomina. */
int dw_oi_giornale_carica(dw_oi_fs *fs, const dw_oi_cartelle *c, dw_oi_giornale *g);
/* Elenco di precedente/: true se c'è ed è buono (fase PREPARATO). */
bool dw_oi_elenco_carica(dw_oi_fs *fs, const dw_oi_cartelle *c, dw_oi_giornale *g);
/* Testo, salvataggio e rilettura del giornale (R1). */
bool dw_oi_giornale_salva(dw_oi_fs *fs, const dw_oi_cartelle *c, const dw_oi_giornale *g);
/* versione.in_prova ("serie=", "versione=", "da=") riletto: lo fa già dw_oi_avanti prima della prima rinomina. */
bool dw_oi_in_prova_salva(dw_oi_fs *fs, const dw_oi_cartelle *c, const dw_oi_giornale *g);

/* ------------------------------------------------------------ motore */

typedef enum {
	DW_OI_E_OK = 0,
	DW_OI_E_IMPOSSIBILE,  /* voce incoerente o senza copia: niente toccato da quella voce in poi */
	DW_OI_E_SCONOSCIUTO,  /* errore di lettura in un posto che decide */
	DW_OI_E_OPERAZIONE,   /* cancella, rinomina, copia o mkdir rifiutata */
	DW_OI_E_CONTROLLO,    /* controllo finale sbagliato */
	DW_OI_E_SCRITTURA,    /* giornale, elenco o segno non scritti o non riletti uguali (scheda piena) */
} dw_oi_esito;

const char *dw_oi_esito_nome(dw_oi_esito e);

typedef struct {
	dw_oi_esito esito;
	int voce;                /* indice in g->voce della voce che ha deciso, -1 = nessuna */
	dw_oi_stato_voce stato;  /* di quella voce */
	int codice;              /* codice dell'operazione rifiutata, 0 se non c'è */
	char motivo[DW_OI_MOTIVO_MAX + 1]; /* in italiano, per il registro e per motivo= */
} dw_oi_rapporto;

/* Giro a secco: classifica tutte le voci di un'app in una direzione, con le impronte complete, senza toccare. */
typedef struct {
	unsigned n;                       /* voci dell'app */
	unsigned classe[7];               /* per dw_oi_classe */
	unsigned vecchi, nuovi;           /* installato com'era prima (un "nuovo" assente conta) / com'è nel manifesto */
	unsigned altri, buchi;            /* installato diverso da tutti e due / "sostituisci" senza installato */
	int cattiva;                      /* prima voce INCOERENTE, COPIA_MANCANTE o SCONOSCIUTO, -1 = nessuna */
	dw_oi_stato_voce stato_cattiva;
} dw_oi_conto;
void dw_oi_giro(dw_oi_fs *fs, const dw_oi_cartelle *c, const dw_oi_giornale *g, dw_ota_app app, bool avanti,
                dw_oi_conto *conto);
/* niente da fare / si può fare tutto / c'è almeno un errore di lettura: non si tocca niente, si riprova */
bool dw_oi_conto_fatto(const dw_oi_conto *c);
bool dw_oi_conto_pulito(const dw_oi_conto *c);
bool dw_oi_conto_sconosciuto(const dw_oi_conto *c);

/* Porta le voci di un'app in avanti (tutte N+1) o all'indietro (tutte N). Ogni voce si riclassifica subito prima
 * di toccarla; si ferma alla prima che non si può fare e lascia tutto com'è (una seconda chiamata riprende da lì).
 * Non fa il giro a secco né il controllo finale e non tocca il giornale: chi chiama li fa intorno (dw_oi_avanti,
 * dw_oi_indietro e dw_oi_prepara lo fanno già). */
dw_oi_esito dw_oi_applica(dw_oi_fs *fs, const dw_oi_cartelle *c, const dw_oi_giornale *g, dw_ota_app app, bool avanti,
                          dw_oi_rapporto *r);

/* Controllo finale. In avanti: ogni installato uguale al manifesto, ogni copia uguale al vecchio, versione.txt
 * dell'app = a. All'indietro: ogni "sostituisci" com'era, nessun "nuovo" rimasto, versione.txt di Dreamware = da
 * (quella di DRMW00002 può essere diversa: non si confronta). */
dw_oi_esito dw_oi_controllo(dw_oi_fs *fs, const dw_oi_cartelle *c, const dw_oi_giornale *g, dw_ota_app app,
                            bool avanti, dw_oi_rapporto *r);

/* Le operazioni di dw_oi_applica, in ordine e numerate da k0 + 1, senza farle (otaprova installa elenco=1):
 * ne ritorna il numero. Vale per un giro intero da capo, senza ripiego: dw_oi_avanti da PREPARATO ha prima
 * DW_OI_K_AVANTI operazioni sue (versione.in_prova, giornale INSTALLA) e dopo il giornale PROVA; dw_oi_indietro
 * da PROVA o OK ne ha DW_OI_K_INDIETRO (giornale RIPRISTINO) e dopo toglie versione.in_prova, se c'è, e scrive
 * il giornale RIPRISTINATO. */
#define DW_OI_K_AVANTI 2u
#define DW_OI_K_INDIETRO 1u
typedef void (*dw_oi_passo_fn)(void *ctx, const dw_oi_op *op);
unsigned dw_oi_passi(dw_oi_fs *fs, const dw_oi_cartelle *c, const dw_oi_giornale *g, dw_ota_app app, bool avanti,
                     unsigned k0, dw_oi_passo_fn fn, void *ctx);

/* ------------------------------------------------------------ preparazione (client N, sezione 5.1) */

typedef enum {
	DW_OI_PIANO_OK = 0,
	DW_OI_PIANO_ROVINATO,    /* un file di scarico/ non è quello del manifesto: chi chiama toglie pronto.txt */
	DW_OI_PIANO_CAMBIATA,    /* file mancanti in scarico/ o numero diverso da pronto.txt ("cartella cambiata"):
	                          * chi chiama toglie pronto.txt, il prossimo scaricamento completa la cartella. Un file
	                          * di scarico/ già installato uguale (VPK messo dopo lo scaricamento) invece si salta */
	DW_OI_PIANO_NON_AMMESSO, /* formato dei dati più basso dell'installato (dw_ota_formato_ok), versione installata
	                          * diversa da quella compilata, nomi che si scontrano */
	DW_OI_PIANO_ERRORE,      /* errore di lettura: si può riprovare */
} dw_oi_piano_esito;

/* Passo 4 (e controlli del passo 3): il giornale in fase PREPARATO dal manifesto VERIFICATO m (id = SHA-256 dei
 * suoi byte), da pronto.txt e dai file installati e scaricati. da = versione, serie e formato dei dati compilati
 * nel client (confrontati con versione.txt di DRMW00001). Solo letture. */
dw_oi_piano_esito dw_oi_piano(dw_oi_fs *fs, const dw_oi_cartelle *c, const dw_ota_manifesto *m,
                              const uint8_t id[DW_SHA256_SIZE], const dw_ota_pronto *pronto, const dw_oi_versione *da,
                              dw_oi_giornale *g, char *motivo, size_t cap);

/* Passo 5: copie verificate in precedente.nuova/, elenco.txt, via il vecchio giornale e il vecchio precedente/,
 * poi precedente.nuova/ prende il suo posto. Se si ferma, i file delle app non sono mai stati toccati. Un file
 * estraneo nelle due cartelle (lasciato da un computer) non la ferma. */
dw_oi_esito dw_oi_prepara_precedente(dw_oi_fs *fs, const dw_oi_cartelle *c, dw_oi_giornale *g, dw_oi_rapporto *r);

typedef enum {
	DW_OI_PREP_PRONTO = 0,  /* PREPARATO e metà aggiorna N+1: adesso il passaggio con modo=installa */
	DW_OI_PREP_NIENTE,      /* copie o giornale non scritti: nessun file delle app toccato, nessun giornale nuovo
	                         * (*g non vale più) */
	DW_OI_PREP_ANNULLATO,   /* metà aggiorna rifiutata e rimessa com'era: tutto chiuso, niente è cambiato */
	DW_OI_PREP_DA_CHIUDERE, /* metà aggiorna rifiutata e non ancora rimessa: dw_oi_client_chiudi più tardi
	                         * (dwo_passo_menu) e a ogni avvio */
} dw_oi_prepara_esito;

/* Passi 5, 6 e 7: dw_oi_prepara_precedente, giornale PREPARATO, metà aggiorna in avanti con il suo controllo. Se
 * una rinomina è rifiutata o il controllo è sbagliato il giornale va in ANNULLATO (causa=interrotto: T6 6.2) e la metà
 * aggiorna torna indietro da sola; pronto.txt resta solo se da scarico/ non è uscito nessun file. R3: chi chiama
 * controlla prima che DRMW00002 sia chiusa. */
dw_oi_prepara_esito dw_oi_prepara(dw_oi_fs *fs, const dw_oi_cartelle *c, dw_oi_giornale *g, dw_oi_rapporto *r);

/* ------------------------------------------------------------ client: avvio, conferma, chiusura */

/* Testi della sezione 13: li scrive il client, qui solo quale. Le versioni sono g->da e g->a. */
typedef enum {
	DW_OI_M_NESSUNO = 0,
	DW_OI_M_AGGIORNATO,       /* "Dreamware aggiornato alla versione <a>." */
	DW_OI_M_TORNATO_GUASTO,   /* "Aggiornamento non riuscito: Dreamware è tornato alla versione <da>. ..." */
	DW_OI_M_TORNATO_MANO,     /* "Dreamware è tornato alla versione <da>." */
	DW_OI_M_RIMASTO,          /* "Aggiornamento non riuscito: Dreamware è rimasto alla versione <da>." */
	DW_OI_M_INTERROTTO,       /* "Aggiornamento interrotto: niente è cambiato." */
	DW_OI_M_NON_RIUSCITO,     /* "Aggiornamento non riuscito: niente è cambiato." */
	DW_OI_M_NON_VALIDO,       /* "Aggiornamento non valido: niente è stato cambiato." */
	DW_OI_M_PIENA,            /* "Scheda di memoria piena: aggiornamento fermo." */
	DW_OI_M_REINSTALLA,       /* "Reinstalla Dreamware Update (guida nel README)." */
	DW_OI_M_SENZA_RITORNO,    /* "Nessuna versione precedente. Se Dreamware dà problemi reinstalla il VPK ..." */
	DW_OI_M_RIAVVIA,          /* "Riavvia la PSVITA per completare l'aggiornamento." (lo sceglie il client, T5 5.3) */
} dw_oi_messaggio;
/* Messaggio di chiusura di un giornale RIPRISTINATO o ANNULLATO, secondo la causa. */
dw_oi_messaggio dw_oi_messaggio_chiusura(const dw_oi_giornale *g);

/* Decisione pura dell'avvio del client (tabella della sezione 6). g NULL = nessun giornale letto. */
typedef enum {
	DW_OI_A_NIENTE = 0,    /* OK e niente da fare (o l, vedi dw_oi_client_avvio_in) */
	DW_OI_A_PULISCI,       /* nessun giornale: resti di precedente/ e versione.in_prova orfano */
	DW_OI_A_ILLEGGIBILE,   /* niente di automatico; finestra se l'elenco si legge */
	DW_OI_A_FINESTRA,      /* fermo=1: finestra nel menu */
	DW_OI_A_FERMA,         /* riprese finite: fermo=1 e finestra */
	DW_OI_A_ANNULLA,       /* PREPARATO interrotto: ANNULLATO con causa, poi come CHIUDI */
	DW_OI_A_PASSA,         /* riprese al nuovo valore e passaggio a DRMW00002 (modo, causa) */
	DW_OI_A_PROVA,         /* avvii al nuovo valore, conferma armata */
	DW_OI_A_CONFERMA,      /* la conferma era già cominciata: OK e pulizia */
	DW_OI_A_TOGLI_IN_PROVA, /* OK con il segno rimasto */
	DW_OI_A_CHIUDI,        /* RIPRISTINATO o ANNULLATO: metà aggiorna, messaggio, pulizia */
	DW_OI_A_SCARTA,        /* la serie compilata non torna: VPK o deploy a mano */
} dw_oi_avvio_azione;

typedef struct {
	dw_oi_avvio_azione azione;
	dw_oi_modo modo;       /* PASSA */
	dw_oi_causa causa;     /* PASSA e ANNULLA */
	uint32_t riprese;      /* PASSA: valore nuovo */
	uint32_t avvii;        /* PROVA: valore nuovo */
	bool finestra;         /* ILLEGGIBILE, FINESTRA, FERMA */
	bool tieni_plugin;     /* in più dell'azione: un plugin nuovo blocca la PSVITA, o in PROVA gli avvii sono finiti, ma
	                        * indietro non si può più (fermo=1 o riprese finite). dwps si salta (la sua impronta in
	                        * dwps.pending), poi partita_ok=1 */
} dw_oi_avvio;

/* dwps_pending: il testo di dwps.pending, NULL se non c'è. In PROVA e in OK, con un plugin da provare, la sua impronta
 * uguale a quella nuova di dwps.skprx o DW_OI_PARTITE_MAX partite mai finite, o in PROVA dwboot_fermo con dwboot nuovo
 * (dw_oi_client_avvio_in), valgono un PASSA con causa=plugin, prima
 * del controllo su avvii (T5 5.2). */
dw_oi_avvio dw_oi_decidi_avvio(const dw_oi_giornale *g, bool illeggibile, bool elenco, uint32_t serie_compilata, bool l,
                               bool in_prova, bool richiesta_rimasta, const char *dwps_pending, bool dwboot_fermo);

/* Cosa deve fare il client dopo dw_oi_client_avvio. */
typedef enum {
	DW_OI_CL_NIENTE = 0,
	DW_OI_CL_PASSA,        /* dwo_passa(modo, causa): il contatore è già salvato e riletto. Può arrivare anche con il
	                        * giornale in OK (causa=plugin) */
	DW_OI_CL_PROVA,        /* messaggio a 5 s (se !g.mostrato), dw_oi_client_conferma a 90 s */
	DW_OI_CL_DA_CHIUDERE,  /* dw_oi_client_chiudi da ripetere nel menu (DRMW00002 viva, o un tentativo non riuscito) */
} dw_oi_client_seguito;

typedef struct {
	dw_oi_client_seguito seguito;
	dw_oi_modo modo;
	dw_oi_causa causa;
	bool finestra;            /* "Aggiornamento non finito" alla prima occasione nel menu */
	bool scartabile;          /* giornale illeggibile e senza elenco, con le due app a posto: nel menu si chiede se
	                           * toglierlo (dw_oi_client_scarta_illeggibile) */
	bool piena;              /* una scrittura non è riuscita (messaggio DW_OI_M_PIENA) */
	bool plugin_da_provare;   /* dw_oi_plugin_da_provare dopo questo avvio: in OK *g non resta, e questo basta a sapere se
	                           * le partite vanno contate. Con DW_OI_CL_PROVA si ricalcola dopo la conferma */
	dw_oi_messaggio messaggio;
	char versione[6];         /* la versione del messaggio, "" se non serve */
	/* Serie e nome della versione nuova tornata indietro, 0 = nessuna: la pagina non la propone più da sola (T6 6.2,
	 * dw_ota_ricorda_tornata). Ci sono quando il giornale si chiude da RIPRISTINATO, con ogni causa, o da ANNULLATO per
	 * rifiuto, non_parte o incoerente; mai con interrotto né per uno scarto. Il giornale è già stato tolto: chi le riceve
	 * le salva subito. */
	uint32_t tornata;
	char tornata_versione[6];
	bool tornata_mano;        /* l'ha tolta l'utente */
	/* per il registro */
	int giornale;             /* dw_oi_giornale_carica: 1, 0, -1 */
	dw_oi_fase fase_prima;    /* valida con giornale = 1 */
	dw_oi_avvio_azione azione;
	dw_oi_rapporto rapporto;  /* metà aggiorna, se toccata */
} dw_oi_client_esito;

typedef struct {
	uint32_t serie;           /* DW_SERIE */
	bool l;                   /* ferma ogni azione. Sulla PSVITA sempre false: un tasto già premuto all'apertura non si
	                           * vede (dwi_attesa_l, prova B4); oggi lo usano solo i test */
	bool richiesta_rimasta;   /* richiesta.txt c'era ancora (già tolta da chi chiama) */
	bool tieni_in_prova;      /* prove di sviluppo: c'è il contatore della prova 4, un versione.in_prova senza
	                           * giornale non è orfano */
	/* R3: DRMW00002 è chiusa? Chiamata solo se c'è da toccare la sua cartella; NULL = sì */
	bool (*aggiorna_chiusa)(void *ctx);
	/* ux0:data/dreamware/dwps.pending sta fuori dal file system di qui (R4): il testo lo legge main.c (NULL = non c'è),
	 * e main.c scrive e rilegge quello nuovo quando lo chiede dwps_salta. Arriva solo se il ritorno indietro non si può
	 * più, prima di salvare partita_ok=1; false (o NULL) = non scritto, partita_ok resta 0 e si riprova all'avvio dopo */
	const char *dwps_pending;
	bool (*dwps_salta)(void *ctx, const char *testo);
	/* ux0:data/dreamware/boot_fail è a 3 e in questa accensione dwboot non ha aperto Dreamware: tre accensioni non sono
	 * arrivate in fondo. In PROVA, con dwboot fra i file cambiati, si torna indietro subito: fra 30 s il contatore riparte da
	 * zero, e un dwboot che blocca la shell lo rifarebbe altre tre volte (T5, sezione 9) */
	bool dwboot_fermo;
	void *ctx;
} dw_oi_client_avvio_in;

/* Tutta la tabella della sezione 6 (e T5 5.2) per il client: legge il giornale in *g, decide, scrive e pulisce. Da
 * chiamare subito dopo la riga della versione, prima di grafica, rete e dwps. *g vale dopo il ritorno solo con
 * DW_OI_CL_PASSA, DW_OI_CL_PROVA e DW_OI_CL_DA_CHIUDERE (altrimenti il giornale può non esserci più). Le altre
 * rimozioni della prima riga (aggiornamento.in_corso, ripristina.richiesta, autoboot.skip, settings.open,
 * richiesta.txt) le fa prima chi chiama. */
void dw_oi_client_avvio(dw_oi_fs *fs, const dw_oi_cartelle *c, const dw_oi_client_avvio_in *in, dw_oi_giornale *g,
                        dw_oi_client_esito *e);

/* Chiusura di RIPRISTINATO e ANNULLATO (o di un giornale da scartare): metà aggiorna resa intera, poi pulizia
 * con il giornale per ultimo. Alza tentativi_agg prima di toccare; dopo DW_OI_TENTATIVI_AGG tentativi non
 * riusciti fermo=1 e messaggio DW_OI_M_REINSTALLA. Un file di DRMW00002 che non è né N né N+1 vuol dire che
 * l'app è stata reinstallata a mano: non si tocca niente e si chiude. Si chiude anche con fermo=1 e DRMW00002
 * tutta N+1 (il VPK dell'ultima uscita): è intera e si tiene. Con seguito = DW_OI_CL_DA_CHIUDERE si
 * richiama più tardi nel menu; con DW_OI_CL_NIENTE è finita (il messaggio va mostrato una volta). */
void dw_oi_client_chiudi(dw_oi_fs *fs, const dw_oi_cartelle *c, const dw_oi_client_avvio_in *in, dw_oi_giornale *g,
                         dw_oi_client_esito *e);

/* Giornale illeggibile senza un elenco buono (formato di una versione successiva, o file rovinati): niente di
 * automatico (R6), ma l'utente deve poterne uscire, altrimenti installazione e scaricamento restano rifiutati per
 * sempre. Si può buttare solo se tutti e due i file si leggono dalla scheda senza errori e il contenuto non si
 * riconosce, e le due app dicono in versione.txt la serie del client che gira (serie = DW_SERIE).
 * dw_oi_client_scarta_illeggibile ricontrolla e toglie tutto, il giornale per ultimo: solo dopo un sì dell'utente.
 * g è solo spazio di lavoro. */
bool dw_oi_client_scartabile(dw_oi_fs *fs, const dw_oi_cartelle *c, uint32_t serie, dw_oi_giornale *g);
bool dw_oi_client_scarta_illeggibile(dw_oi_fs *fs, const dw_oi_cartelle *c, uint32_t serie, dw_oi_giornale *g);

/* Conferma a 90 s di menu (PROVA -> OK): via versione.in_prova, giornale OK, via scarico/ (prima pronto.txt). Se si
 * interrompe la finisce dw_oi_client_avvio all'avvio dopo, anche la sola pulizia di scarico/. Con dw_oi_plugin_da_vedere
 * vero il client la chiama solo dopo aver visto i plugin nuovi (R12).
 * false = una scrittura non è riuscita: si richiama dopo 10 s (si può ripetere senza danni). */
bool dw_oi_client_conferma(dw_oi_fs *fs, const dw_oi_cartelle *c, dw_oi_giornale *g);
/* mostrato=1 dopo il messaggio "aggiornato" (solo in PROVA e solo se serve). true = fatto o non serviva. */
bool dw_oi_client_mostrato(dw_oi_fs *fs, const dw_oi_cartelle *c, dw_oi_giornale *g);

/* I conti che il client cambia fuori dall'avvio. */
typedef struct {
	uint32_t avvii, partite;
	bool partita_ok;
} dw_oi_conti;
/* Li salva tutti insieme, una scrittura sola, in PROVA e in OK e solo se qualcosa cambia (altrimenti non scrive e torna
 * true). false = non salvati: *g è come prima, si va avanti lo stesso. Chi chiama parte da quelli di *g e cambia
 * (T5 5.2, 5.3; "visti" = !dw_oi_plugin_da_vedere(g), oppure i plugin nuovi visti):
 *  - uscita voluta: avvii=0, solo se visti;
 *  - prima della connessione: avvii=0 se visti, e partite+1 con dw_oi_plugin_da_provare;
 *  - a partita finita, se era stata contata: buona = partite=0 e, se visti, partita_ok=1; altrimenti avvii e partite
 *    com'erano prima (un tentativo di collegarsi non fa valere l'avvio). Buona = flusso arrivato, almeno 60 s e, con
 *    dwps fra le voci, dwps nuovo attivo. Se manca solo dwboot le interruzioni di prima non contano più, ma partita_ok
 *    resta 0: un dwboot che non è partito non ha retto niente;
 *  - L prima di un passaggio chiesto in PROVA o in OK: avvii=0 e partita_ok=1. */
bool dw_oi_client_conti(dw_oi_fs *fs, const dw_oi_cartelle *c, dw_oi_giornale *g, const dw_oi_conti *conti);

/* ------------------------------------------------------------ Dreamware Aggiornamento */

/* Da dove arriva la richiesta. Nel menu di emergenza: Continua = DW_OI_R_INSTALLA (segue la direzione del
 * giornale), Ripristina = DW_OI_R_RIPRISTINA con causa=mano. */
typedef enum { DW_OI_R_NESSUNA = 0, DW_OI_R_DWBOOT, DW_OI_R_INSTALLA, DW_OI_R_RIPRISTINA, DW_OI_R_MENU } dw_oi_da;

typedef enum {
	DW_OI_G_MENU = 0,        /* menu di emergenza */
	DW_OI_G_AVANTI,          /* riverifica e dw_oi_avanti */
	DW_OI_G_INDIETRO,        /* dw_oi_indietro */
	DW_OI_G_INDIETRO_ELENCO, /* giornale illeggibile: dw_oi_elenco_carica, poi dw_oi_indietro */
	DW_OI_G_SOLO_SEGNI,      /* dw_oi_solo_segni e Dreamware riaperto: non c'è niente da rimettere */
	DW_OI_G_RIFIUTA,         /* richiesta fuori posto: Dreamware riaperto senza toccare niente */
} dw_oi_aggiorna_azione;

/* Tabella della sezione 6 per DRMW00002. g NULL = nessun giornale letto (illeggibile dice quale dei due casi).
 * l: sempre false sulla PSVITA, come in dw_oi_client_avvio_in. */
dw_oi_aggiorna_azione dw_oi_decidi_aggiorna(const dw_oi_giornale *g, bool illeggibile, bool elenco, dw_oi_da richiesta,
                                            bool l);

/* Regole della riverifica dopo dw_ota_verifica (sezione 10): stessi canale, tag, versione, serie e formato dei dati
 * del manifesto; ogni voce nel manifesto con la stessa dimensione e impronta; formato dei dati mai più basso di quello
 * di prima (dw_ota_formato_ok). L'uguaglianza fra g->id e lo SHA-256 di manifest.txt (e, in PREPARATO, pronto.manifesto)
 * la guarda chi ha letto i file. Solo per andare avanti: dw_oi_indietro non passa di qui. */
bool dw_oi_giornale_coerente(const dw_oi_giornale *g, const dw_ota_manifesto *m, char *motivo, size_t cap);

/* Esito della riverifica fatta da chi chiama, per dw_oi_avanti. */
typedef struct {
	enum { DW_OI_V_OK = 0, DW_OI_V_NO, DW_OI_V_ILLEGGIBILE } stato; /* ILLEGGIBILE: errore di lettura, non si tocca
	                                                                  * niente e si riprova alla prossima entrata */
	dw_oi_causa causa;                 /* con DW_OI_V_NO in PREPARATO: RIFIUTO (firma, regole) o INTERROTTO (batteria) */
	char motivo[DW_OI_MOTIVO_MAX + 1];
} dw_oi_verificato;

/* Come finisce il lavoro di DRMW00002: cosa fare dopo. */
typedef enum {
	DW_OI_U_RIAVVIA = 0,    /* giornale PROVA: "Aggiornamento installato", riavvio */
	DW_OI_U_RIPRISTINATO,   /* "Versione <da> ripristinata", Dreamware riaperto o riavvio (dw_oi_riavvio_dopo_ritorno) */
	DW_OI_U_ANNULLATO,      /* niente toccato, giornale ANNULLATO: messaggio (g->causa) e Dreamware riaperto */
	DW_OI_U_DREAMWARE,      /* niente toccato (errore di lettura, o solo i segni): Dreamware riaperto */
	DW_OI_U_MENU_PIENA,     /* R1: "Scheda di memoria piena", menu di emergenza, nessuna azione automatica */
	DW_OI_U_MENU_FERMO,     /* "serve il tuo intervento", menu di emergenza (fermo=1) */
	DW_OI_U_MENU_NESSUNA,   /* ritorno impossibile, niente toccato: nessuna versione precedente, reinstallare */
} dw_oi_uscita;

const char *dw_oi_uscita_nome(dw_oi_uscita u);

/* In avanti (sezione 5.4, punti da a) a i) tranne riavvio e schermo) con il giornale g in PREPARATO o INSTALLA.
 * a_mano: "Continua" del menu (fermo torna a 0). Se l'avanti è impossibile in INSTALLA passa da solo al ritorno
 * indietro (causa=controllo). Il controllo di versione.txt di DRMW00001 (serie = da, in PREPARATO) è qui. */
dw_oi_uscita dw_oi_avanti(dw_oi_fs *fs, const dw_oi_cartelle *c, dw_oi_giornale *g, const dw_oi_verificato *v,
                          bool a_mano, dw_oi_rapporto *r);
/* All'indietro (5.5, punti da 2 a 6). Con un giornale illeggibile g è quello dell'elenco. causa: DWBOOT, AVVII, PLUGIN,
 * RIPRESA, MANO; se il giornale è già in RIPRISTINO (una ripresa) resta quella di prima. a_mano: scelto nel menu
 * (Continua o Ripristina), fermo torna a 0. Non serve scarico/. */
dw_oi_uscita dw_oi_indietro(dw_oi_fs *fs, const dw_oi_cartelle *c, dw_oi_giornale *g, dw_oi_causa causa, bool a_mano,
                            dw_oi_rapporto *r);
/* 5.5 punto 1: via versione.in_prova; PREPARATO diventa ANNULLATO (interrotto). g NULL = nessun giornale. */
dw_oi_uscita dw_oi_solo_segni(dw_oi_fs *fs, const dw_oi_cartelle *c, dw_oi_giornale *g);
/* "Apri Dreamware" dal menu con il giornale in INSTALLA o RIPRISTINO: fermo=1 (negli altri casi niente). */
bool dw_oi_ferma(dw_oi_fs *fs, const dw_oi_cartelle *c, dw_oi_giornale *g);

/* C'è una versione precedente da proporre? Controllo veloce (sezione 5.8: fase, dimensioni, versione.txt in {da, a});
 * g può essere quello dell'elenco. true con la versione in out. */
bool dw_oi_precedente(dw_oi_fs *fs, const dw_oi_cartelle *c, const dw_oi_giornale *g, bool da_elenco, char *out,
                      size_t cap);
/* Aggiornamento interrotto: voce "Continua l'aggiornamento" nel menu (INSTALLA e RIPRISTINO). */
bool dw_oi_interrotto(const dw_oi_giornale *g);

/* ------------------------------------------------------------ registro di dwboot */

/* Stato di dwboot dal suo registro (dwboot.log), letto adesso (now_us = µs dall'accensione). */
typedef struct {
	int numero;          /* dalla prima riga "dwboot N: partito", 0 se non c'è */
	bool futuro;         /* un istante oltre l'ora attuale: il registro è di un'accensione precedente */
	bool sorveglia;      /* c'è "sorveglianza attiva" */
	uint64_t eta_us;     /* da quanto (0 se !sorveglia o futuro) */
	bool fermo;          /* "mi fermo": fino al riavvio dwboot non riapre niente */
	bool rinuncia;       /* DW_RIGA_RINUNCIA: boot_fail a 3, in questa accensione non ha aperto Dreamware */
} dw_oi_dwboot;
/* testo: il registro intero, oppure l'inizio e la fine uniti da un a capo. false se non c'è la prima riga. */
bool dw_oi_dwboot_stato(const char *testo, size_t n, uint64_t now_us, dw_oi_dwboot *s);
/* Prima del passaggio automatico (5.3): sorveglianza di questa accensione, almeno dwboot minimo, attiva da almeno
 * eta_min_us e non ferma. */
bool dw_oi_dwboot_sorveglia(const dw_oi_dwboot *s, int minimo, uint64_t eta_min_us);
/* Si può aggiornare con questo dwboot? Se no, cosa deve fare l'utente. */
typedef enum {
	DW_OI_DWBOOT_PRONTO = 0, /* partito in questa accensione, almeno dwboot minimo */
	DW_OI_DWBOOT_RIAVVIA,    /* non in questa accensione (accesa con L), troppo vecchio, o non si sa: si riavvia e si riprova */
	DW_OI_DWBOOT_MAI,        /* mai partito su questa PSVITA: manca la riga in config.txt, riavviare non serve */
} dw_oi_dwboot_esito;
/* Il segno certo di "mai" è che dwboot.log non c'è: dwboot lo crea appena parte, a ogni accensione, e nessuno lo toglie.
 * manca = la PSVITA ha risposto proprio "non c'è": ogni altro errore vuol dire "non si sa", e allora si dice di riavviare.
 * s = NULL se il registro non si è letto o non comincia come deve. */
dw_oi_dwboot_esito dw_oi_dwboot_valuta(const dw_oi_dwboot *s, bool manca, int minimo);
/* Il registro è di questa accensione? (T5 5.3) "Nessun istante nel futuro" non basta: riaccendendo con L quello di prima
 * resta lì, e se Dreamware si apre più tardi sembrerebbe di adesso. Tutto in µs e data e ora sullo stesso orologio (le
 * date dei file sono in UTC): data = ultima modifica di dwboot.log, 0 se non letta; ora = adesso; acceso = da quanto la
 * PSVITA è accesa. Vero se la data non è prima dell'accensione né dopo adesso, con il margine dato (0 per sapere se il
 * plugin nuovo è partito: la prima riga arriva oltre 4 s dopo l'accensione). Si guarda una volta, all'avvio di Dreamware:
 * in standby il tempo di accensione si ferma, e dopo il conto direbbe no. */
bool dw_oi_registro_di_adesso(uint64_t data, uint64_t ora, uint64_t acceso, uint64_t margine);

#ifdef __cplusplus
}
#endif

#endif /* DW_OTA_INSTALLA_H */
