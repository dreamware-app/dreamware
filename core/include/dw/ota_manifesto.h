/* SPDX-License-Identifier: AGPL-3.0-or-later
 * Dreamware — aggiornamenti OTA (strada B, tappa 2): manifesto firmato, chiavi fidate, stato salvato.
 * Specifica: research_notes/Aggiornamenti OTA/proposta.md (4.3, 5.2-5.7) e la specifica della tappa 2.
 *
 * Tutto puro, senza file né rete né registro: chi chiama legge manifest.txt, manifest.sig,
 * serie_vista.txt, revocate.txt e versione.txt, passa qui i byte e scrive i testi preparati qui.
 * Lo usano il client sulla PSVITA (DRMW00001), Dreamware Aggiornamento (DRMW00002, tappa 4), dwcli
 * (ota-manifesto, ota-verifica, ota-chiave) e i test: lo stesso codice, lo stesso ordine dei controlli.
 *
 * Ordine della verifica (dw_ota_verifica):
 *  a) dimensioni di manifesto (1..16384 byte) e firma (8..72 byte);
 *  b) SHA-256 dei byte grezzi del manifesto;
 *  c) firma ECDSA P-256 provata con ogni chiave fidata non revocata (compilate + revocate.txt);
 *  d) SOLO DOPO, analisi severa dello stesso buffer;
 *  e) chiave= uguale all'impronta della chiave che ha verificato;
 *  f) una chiave, un canale: principale e riserva solo stabile, prova solo prova;
 *  g) niente revoca della propria chiave; con la chiave di prova nessuna revoca;
 *  h) serie: più alta dell'installata, almeno uguale alla più alta vista per il canale, al massimo
 *     installata+1000; da_serie_minima non oltre l'installata; firmware con 3.65; modello se noto;
 *  i) serie installata fra le ritirate: avviso, non rifiuto.
 */
#ifndef DW_OTA_MANIFESTO_H
#define DW_OTA_MANIFESTO_H

#include "dw/common.h"
#include "dw/crypto.h"

#ifdef __cplusplus
extern "C" {
#endif

/* --- misure (specifica della tappa 2, punto 1) --- */
#define DW_OTA_MANIFESTO_MAX 16384u   /* byte di manifest.txt */
#define DW_OTA_FIRMA_MIN DW_ECDSA_P256_SIG_MIN
#define DW_OTA_FIRMA_MAX DW_ECDSA_P256_SIG_MAX
#define DW_OTA_RIGA_MAX 512u          /* byte di una riga, senza l'a capo */
#define DW_OTA_CHIAVE_NOME_MAX 24u    /* nome prima di '=': [a-z_]{1,24} */
#define DW_OTA_FILE_MIN 2u
#define DW_OTA_FILE_MAX 64u           /* righe file= in tutto */
#define DW_OTA_FILE_MAX_APP 32u       /* righe file= per app */
#define DW_OTA_FILE_BYTE_MAX 16777216u
#define DW_OTA_TOTALE_BYTE_MAX 33554432u
#define DW_OTA_NOTE_MAX 6u            /* righe nota_it, e altrettante nota_en */
#define DW_OTA_NOTA_BYTE_MAX 160u
#define DW_OTA_REVOCA_MAX 16u         /* righe revoca= in un manifesto */
#define DW_OTA_RITIRATE_MAX 64u
#define DW_OTA_FIRMWARE_MAX 100u      /* quanti X.YY stanno in una riga da 512 byte */
#define DW_OTA_SERIE_MAX 999999999u
#define DW_OTA_SALTO_MAX 1000u        /* tetto ai salti di serie (proposta 5.5) */
#define DW_OTA_REVOCATE_MAX 64u       /* righe di revocate.txt */
#define DW_OTA_CHIAVI_MAX 3u          /* principale, riserva, prova */
#define DW_OTA_SOTTONOME_MAX 48u      /* nome dopo certs/, fonts/, licenses/ */
#define DW_OTA_NOME_MAX 64u           /* nome di un file con la sottocartella, NUL compreso */
#define DW_OTA_ASSET_MAX 80u          /* nome dell'asset nella Release, NUL compreso */
#define DW_OTA_TAG_MAX 32u
#define DW_OTA_FIRMWARE_RICHIESTO 365 /* 3.65, come X*100+YY */
/* testo di serie_vista.txt e di revocate.txt: spazio che basta sempre */
#define DW_OTA_SERIE_VISTA_TESTO_MAX 64u
#define DW_OTA_REVOCATE_TESTO_MAX (DW_OTA_REVOCATE_MAX * 72u + 1u)
/* manifesto scritto da dw_ota_manifesto_scrivi: il massimo ammesso più il NUL */
#define DW_OTA_MANIFESTO_TESTO_MAX (DW_OTA_MANIFESTO_MAX + 1u)

/* Le due app. Nel manifesto "dreamware" e "aggiorna", sulla PSVITA DRMW00001 e DRMW00002. */
typedef enum {
	DW_OTA_APP_DREAMWARE = 0,
	DW_OTA_APP_AGGIORNA = 1,
} dw_ota_app;
#define DW_OTA_APP_N 2

typedef enum {
	DW_OTA_CANALE_STABILE = 0,
	DW_OTA_CANALE_PROVA = 1,
} dw_ota_canale;
#define DW_OTA_CANALI 2

/* modelli=: bit, il modello di questa PSVITA è uno dei due oppure 0 (non si sa) */
#define DW_OTA_MODELLO_FAT 1u
#define DW_OTA_MODELLO_SLIM 2u

/* ruolo di una chiave fidata: principale e riserva firmano solo il canale stabile, prova solo il
 * canale prova (e mai revoche) */
typedef enum {
	DW_OTA_RUOLO_PRINCIPALE = 0,
	DW_OTA_RUOLO_RISERVA = 1,
	DW_OTA_RUOLO_PROVA = 2,
} dw_ota_ruolo;

/* Esito di dw_ota_verifica. Ogni rifiuto ha anche un motivo in italiano (dw_ota_verifica_out.motivo). */
typedef enum {
	DW_OTA_OK = 0,
	DW_OTA_RIFIUTO_DIMENSIONI = 1,  /* a) manifesto o firma fuori misura */
	DW_OTA_RIFIUTO_FIRMA = 2,       /* c) nessuna chiave fidata e non revocata verifica la firma */
	DW_OTA_RIFIUTO_FORMATO = 3,     /* d) manifesto malformato o fuori regola (un errore = rifiuto) */
	DW_OTA_RIFIUTO_CHIAVE = 4,      /* e) chiave= non è l'impronta della chiave che ha verificato */
	DW_OTA_RIFIUTO_CANALE = 5,      /* f) chiave usata fuori dal suo canale, canale prova in una build pubblica */
	DW_OTA_RIFIUTO_REVOCA = 6,      /* g) revoca della propria chiave, revoca con la chiave di prova, firma di
	                                 *    una chiave revocata, più di DW_OTA_REVOCATE_MAX revoche in tutto */
	DW_OTA_RIFIUTO_SERIE = 7,       /* h) serie non più alta dell'installata, sotto la più alta vista, oltre il tetto */
	DW_OTA_RIFIUTO_COMPATIBILE = 8, /* h) da_serie_minima oltre l'installata, firmware, modello */
	DW_OTA_ERRORE = 9,              /* parametri sbagliati o errore interno (Mbed TLS) */
} dw_ota_esito;

typedef struct {
	dw_ota_app app;
	char nome[DW_OTA_NOME_MAX];      /* "eboot.bin", "licenses/THIRD_PARTY.md": testo esatto */
	uint32_t byte;
	uint8_t sha256[DW_SHA256_SIZE];
} dw_ota_file;

/* Un manifesto analizzato (formato=1). Circa 10 KB: non sullo stack di un thread piccolo. */
typedef struct {
	dw_ota_canale canale;
	uint32_t serie;
	char versione[6];                /* "maggiore.minore", come DW_VERSIONE */
	uint32_t formato_dati;
	char data[11];                   /* AAAA-MM-GG */
	char tag[DW_OTA_TAG_MAX + 1];
	uint32_t da_serie_minima;
	uint16_t firmware[DW_OTA_FIRMWARE_MAX]; /* X.YY come X*100+YY, nell'ordine del manifesto */
	size_t n_firmware;
	unsigned modelli;                /* DW_OTA_MODELLO_FAT | DW_OTA_MODELLO_SLIM */
	uint8_t chiave[DW_SHA256_SIZE];  /* impronta della chiave che firma */
	dw_ota_file file[DW_OTA_FILE_MAX];
	size_t n_file;
	uint64_t byte_totali;
	char nota_it[DW_OTA_NOTE_MAX][DW_OTA_NOTA_BYTE_MAX + 1]; /* UTF-8 */
	size_t n_nota_it;
	char nota_en[DW_OTA_NOTE_MAX][DW_OTA_NOTA_BYTE_MAX + 1];
	size_t n_nota_en;
	uint8_t revoca[DW_OTA_REVOCA_MAX][DW_SHA256_SIZE];
	size_t n_revoca;
	bool ha_ritirate;                /* c'è la riga ritirate= (anche vuota) */
	uint32_t ritirate[DW_OTA_RITIRATE_MAX];
	size_t n_ritirate;
	/* chiavi sconosciute con un nome valido, ignorate (solo se l'analisi non le rifiuta):
	 * quante e la prima, per una riga nel registro */
	unsigned sconosciute;
	char sconosciuta[DW_OTA_CHIAVE_NOME_MAX + 1];
} dw_ota_manifesto;

/* Una chiave pubblica fidata. */
typedef struct {
	dw_ota_ruolo ruolo;
	const uint8_t *der;              /* DER SubjectPublicKeyInfo P-256 (DW_P256_SPKI_SIZE byte) */
	size_t der_len;
	uint8_t impronta[DW_SHA256_SIZE]; /* SHA-256 del DER */
} dw_ota_chiave;

/* Stato salvato sulla PSVITA in ux0:data/dreamware-ota/ (serie_vista.txt e revocate.txt). */
typedef struct {
	uint32_t vista[DW_OTA_CANALI];   /* serie più alta vista per canale: mai sotto l'installata, mai
	                                  * oltre installata+1000 (dw_ota_serie_vista_leggi) */
	uint8_t revocate[DW_OTA_REVOCATE_MAX][DW_SHA256_SIZE]; /* revocate.txt (le compilate a parte) */
	size_t n_revocate;
} dw_ota_stato;

/* Ingressi della verifica. */
typedef struct {
	const dw_ota_chiave *chiavi;     /* chiavi fidate di questa build (dw_ota_chiavi_compilate), al massimo 3,
	                                  * tutte diverse (due impronte uguali: DW_OTA_ERRORE) */
	size_t n_chiavi;
	const dw_ota_stato *stato;       /* serie viste e revocate.txt già letti; NULL = file mancanti */
	uint32_t serie_installata;       /* DW_SERIE */
	unsigned modello;                /* DW_OTA_MODELLO_FAT o _SLIM, 0 = non si sa */
	bool sviluppo;                   /* false: build pubblica, il canale prova è rifiutato */
	bool sconosciute_rifiuto;        /* dwcli: chiavi sconosciute = errore; PSVITA: ignorate */
} dw_ota_verifica_in;

typedef struct {
	dw_ota_esito esito;
	char motivo[200];                /* italiano; "" se OK */
	int chiave;                      /* indice in chiavi[] della chiave che ha verificato, -1 = nessuna */
	uint8_t impronta[DW_SHA256_SIZE]; /* impronta di quella chiave (zeri se nessuna) */
	uint8_t sha256[DW_SHA256_SIZE];  /* SHA-256 del manifesto (dopo il passo b) */
	bool ritirata;                   /* i) la serie installata è fra le ritirate: avviso */
	bool modello_ignoto;             /* modello non noto: modelli= non controllato (riga nel registro) */
	unsigned firme_provate;          /* verifiche ECDSA fatte (circa 50 ms l'una sulla PSVITA) */
} dw_ota_verifica_out;

/* --- nomi --- */
const char *dw_ota_app_nome(dw_ota_app app);         /* "dreamware", "aggiorna" */
const char *dw_ota_app_titleid(dw_ota_app app);      /* "DRMW00001", "DRMW00002" */
const char *dw_ota_canale_nome(dw_ota_canale c);     /* "stabile", "prova" */
const char *dw_ota_ruolo_nome(dw_ota_ruolo r);       /* "principale", "riserva", "prova" */
const char *dw_ota_esito_nome(dw_ota_esito e);       /* "ok", "dimensioni", "firma", ... */

/* Elenco chiuso dei nomi (testo esatto, maiuscole comprese). Nella radice: per dreamware eboot.bin,
 * dwps.skprx, dwboot.suprx, versione.txt e otaprova.self (solo canale prova); per aggiorna eboot.bin e
 * versione.txt. Per tutte e due certs/, fonts/, licenses/ più un nome di [A-Za-z0-9._-], 1..48
 * caratteri, primo lettera o cifra, senza "..", non finisce con '.', né con .new/.old/.tmp. */
bool dw_ota_nome_ammesso(dw_ota_app app, dw_ota_canale canale, const char *nome);
/* Nome dell'asset nella Release: "<app>-<nome con / sostituita da .>"
 * (dreamware-licenses.THIRD_PARTY.md). false se il nome non è ammesso o cap non basta. */
bool dw_ota_nome_asset(dw_ota_app app, dw_ota_canale canale, const char *nome, char *out, size_t cap);
/* Valori di data= e tag= come li vuole l'analisi del manifesto (dwcli li controlla prima di leggere i
 * file): data AAAA-MM-GG vera del calendario; tag [A-Za-z0-9._-]{1,32}, primo lettera o cifra, niente "..". */
bool dw_ota_data_ok(const char *s);
bool dw_ota_tag_ok(const char *s);

/* --- chiavi (core/src/ota_chiavi.c, dal file generato da cmake/ota_chiavi.cmake) ---
 * Chiavi compilate in questo programma, in ordine principale, riserva, prova (quelle che ci sono).
 * sviluppo=false: solo principale e riserva; sviluppo=true: anche la chiave di prova, se compilata
 * (sul PC sempre; sulla PSVITA solo nelle build con DW_SVILUPPO). Oggi principale e riserva mancano:
 * nessun aggiornamento stabile possibile. Due chiavi compilate uguali (cmake/ota_chiavi.cmake le ferma
 * già): DW_ERR_INVALID e nessuna chiave (*n = 0). */
dw_err dw_ota_chiavi_compilate(bool sviluppo, dw_ota_chiave out[DW_OTA_CHIAVI_MAX], size_t *n);
/* true se la chiave di prova è nel binario (mai in una build pubblica per la PSVITA) */
bool dw_ota_chiave_prova_compilata(void);
/* Chiave da un DER qualunque (dwcli --chiave-pub, test): controlla P-256 e calcola l'impronta.
 * der deve restare valido finché si usa la chiave. */
dw_err dw_ota_chiave_da_der(dw_ota_ruolo ruolo, const uint8_t *der, size_t len, dw_ota_chiave *out);
/* DER SubjectPublicKeyInfo P-256 da un file PEM "PUBLIC KEY" (un solo blocco, a capo LF o CRLF).
 * Rifiuta qualunque testo che contenga "PRIVATE" (DW_ERR_REFUSED), il resto fuori forma o una
 * chiave non P-256 (DW_ERR_INVALID). */
dw_err dw_ota_pem_pubblica(const char *pem, size_t len, uint8_t der[DW_P256_SPKI_SIZE]);
/* true se l'impronta è fra le chiavi revocate compilate nel programma (oggi nessuna) */
bool dw_ota_revocata_compilata(const uint8_t impronta[DW_SHA256_SIZE]);

/* --- manifesto --- */
/* Analisi severa di manifest.txt (formato=1): true se tutto è in regola, altrimenti false e il motivo
 * (con il numero di riga). sconosciute_rifiuto: true per dwcli (chiave sconosciuta = errore), false
 * sulla PSVITA (ignorate, contate in m->sconosciute). Non guarda firma, serie installata né modello. */
bool dw_ota_manifesto_analizza(const uint8_t *buf, size_t len, bool sconosciute_rifiuto, dw_ota_manifesto *m,
                               char *motivo, size_t motivo_cap);
/* Testo di manifest.txt da m, nell'ordine canonico (formato, prodotto, canale, serie, versione,
 * formato_dati, data, tag, da_serie_minima, firmware, modelli, chiave, file, nota_it, nota_en,
 * ritirate, revoca), a capo LF. Ritorna i byte scritti (senza il NUL) o 0 se cap non basta.
 * Non controlla le regole: chi scrive ripassa il testo a dw_ota_manifesto_analizza (dwcli lo fa). */
size_t dw_ota_manifesto_scrivi(const dw_ota_manifesto *m, char *out, size_t cap);
/* Riga file= di un'app e di un nome (testo esatto), NULL se non c'è. */
const dw_ota_file *dw_ota_manifesto_file(const dw_ota_manifesto *m, dw_ota_app app, const char *nome);

/* Verifica completa nell'ordine a)-i). m riceve il manifesto analizzato (valido solo con DW_OTA_OK; serie e versione
 * anche con DW_OTA_RIFIUTO_SERIE e DW_OTA_RIFIUTO_COMPATIBILE: firma e canale sono già controllati).
 * Non scrive niente: se l'esito è DW_OTA_OK chi chiama aggiorna lo stato con dw_ota_stato_dopo,
 * prima revocate.txt e poi serie_vista.txt. */
dw_ota_esito dw_ota_verifica(const uint8_t *manifesto, size_t len, const uint8_t *firma, size_t firma_len,
                             const dw_ota_verifica_in *in, dw_ota_manifesto *m, dw_ota_verifica_out *out);

/* --- stato in ux0:data/dreamware-ota/ --- */
/* Stato dei file mancanti: serie vista = installata per i due canali, nessuna revoca letta. */
void dw_ota_stato_iniziale(dw_ota_stato *s, uint32_t serie_installata);
/* serie_vista.txt ("stabile=N" e "prova=N"; testo NULL = file mancante). Tollerante: le righe non
 * valide si ignorano e si contano (ritorno: righe ignorate, per una riga nel registro). Il valore
 * letto si porta fra l'installata e installata+1000. Chiamare dopo dw_ota_stato_iniziale. */
unsigned dw_ota_serie_vista_leggi(dw_ota_stato *s, const char *testo, size_t len, uint32_t serie_installata);
/* revocate.txt ("revoca=<64 esadecimali minuscole>", al massimo 64; testo NULL = file mancante).
 * Tollerante come sopra; i doppioni si uniscono senza contarli. Ritorna le righe ignorate. */
unsigned dw_ota_revocate_leggi(dw_ota_stato *s, const char *testo, size_t len);
/* true se l'impronta è revocata: compilate nel programma oppure in s (s può essere NULL) */
bool dw_ota_revocata(const dw_ota_stato *s, const uint8_t impronta[DW_SHA256_SIZE]);
/* Stato dopo un manifesto che ha passato TUTTI i controlli: revocate = unione (cresce soltanto),
 * vista[canale] = massimo fra la vecchia e la serie del manifesto. revocate_cresciute e serie_cresciuta
 * dicono quali file riscrivere (interi, con il salvataggio sicuro). false solo se le revoche non ci
 * stanno (dw_ota_verifica lo esclude già). nuovo può coincidere con s. */
bool dw_ota_stato_dopo(const dw_ota_stato *s, const dw_ota_manifesto *m, dw_ota_stato *nuovo,
                       bool *revocate_cresciute, bool *serie_cresciuta);
/* Testi da scrivere: ritornano i byte (senza NUL) o 0 se cap non basta. revocate.txt vuoto (nessuna
 * revoca) ritorna 0 con out = "". */
size_t dw_ota_serie_vista_testo(const dw_ota_stato *s, char *out, size_t cap);
size_t dw_ota_revocate_testo(const dw_ota_stato *s, char *out, size_t cap);

/* --- versione.txt nella radice delle due app (vita/versione.txt.in) --- */
typedef struct {
	char versione[6];                /* "maggiore.minore" */
	uint32_t serie;
	uint32_t formato_dati;
	int build;                       /* 1 = build=sviluppo, 0 = build=pubblica, -1 = riga assente */
} dw_ota_versione_txt;
/* Analisi di versione.txt: versione, serie e formato_dati obbligatori e nella forma del manifesto,
 * build= facoltativa (le versioni prima della tappa 2 non l'hanno); a capo LF, righe sconosciute
 * ignorate, chiavi ripetute rifiutate. */
bool dw_ota_versione_analizza(const char *testo, size_t len, dw_ota_versione_txt *v, char *motivo, size_t cap);
/* versione.txt di un'app coerente con il manifesto: stessa serie, versione e formato_dati; build=
 * presente; canale stabile = build pubblica; pubblica=true (dwcli --pubblica) rifiuta build=sviluppo. */
bool dw_ota_versione_coerente(const dw_ota_manifesto *m, dw_ota_app app, const dw_ota_versione_txt *v,
                              bool pubblica, char *motivo, size_t cap);

/* --- formato dei dati --- */
/* Una versione con il formato nuovo si può installare via rete sopra una con il formato installato? Uguale o più alto
 * sì: una versione sa leggere anche i formati di prima (docs/FIRMA.md, 6.1). Più basso mai: non leggerebbe i dati che
 * trova. Vale solo andando avanti: il ritorno alla versione di prima può scendere di formato e non passa di qui. */
bool dw_ota_formato_ok(uint32_t nuovo, uint32_t installato);

#ifdef __cplusplus
}
#endif

#endif /* DW_OTA_MANIFESTO_H */
