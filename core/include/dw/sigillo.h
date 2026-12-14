/* SPDX-License-Identifier: AGPL-3.0-or-later
 * Dreamware — file sigillati: registrazioni delle PS5, accesso PSN e ID account salvati cifrati e legati alla PSVITA
 * che li ha scritti (dalla 1.2, formato dei dati 2).
 *
 * Qui c'è solo la "busta": byte dentro, byte fuori, i nomi dei file. Niente scheda, niente chiamate della PSVITA: il
 * numero della console (OpenPSID) e il segreto della memoria interna arrivano da chi chiama, così tutto si prova sul PC.
 *
 * Da cosa protegge: una cartella o una scheda che finisce in mano ad altri, o in un'altra PSVITA. Non protegge da chi ha
 * in mano la console, né da un programma che ci gira sopra: Dreamware stesso deve poterli aprire senza password.
 *
 * LA BUSTA (numeri dal byte più basso al più alto)
 *    0-3   89 44 57 53: il primo byte non è testo, quindi un file in chiaro della 1.0 non si confonde
 *    4     formato della busta, 2 (il formato 1 è il testo in chiaro della 1.0). NON è DW_FORMATO_DATI
 *    5     ricetta della chiave (dw_sig_ricetta)
 *    6     tipo (dw_sig_tipo)
 *    7     zero
 *    8-11  lunghezza del testo
 *   12-19  segno della PSVITA, dal solo numero
 *   20-27  impronta della chiave: distingue "la chiave non è più quella" da "il file è rovinato"
 *   28-39  numero casuale, nuovo a ogni salvataggio
 *   40-    testo cifrato (AES-256-GCM), poi 16 byte di controllo che coprono anche i byte 0-39
 *
 * REGOLE PER SEMPRE: i byte 0-27 e il calcolo del segno non cambiano mai, neanche con una ricetta nuova, se no una
 * versione vecchia non sa più dire perché un file non si apre. Una versione legge tutti i formati e le ricette usciti
 * prima di lei; un testo più lungo di 24 KB (SGR_TESTO_MAX), o che la 1.2 non capirebbe, vuole un formato nuovo (i file congelati di core/tests/vectors_sigillo.h si devono aprire sempre), e una ricetta nuova conta come
 * formato dei dati nuovo (docs/FIRMA.md, 6.1).
 */
#ifndef DW_SIGILLO_H
#define DW_SIGILLO_H

#include "dw/common.h"

#ifdef __cplusplus
extern "C" {
#endif

#define DW_SIG_FORMATO 2u
#define DW_SIG_TESTA 40u
#define DW_SIG_EXTRA 56u                    /* testa e controllo: byte in più rispetto al testo */
#define DW_SIG_TESTO_MAX (64u * 1024u)      /* oltre, la lunghezza scritta nella busta è sbagliata per forza */
#define DW_SIG_NUMERO 16u                   /* byte dell'OpenPSID */
#define DW_SIG_SEGRETO 32u
#define DW_SIG_SEGNO 8u
#define DW_SIG_SEGNO_TESTO 9u               /* nei nomi dei file: i primi 4 byte, 8 cifre, più il NUL */
#define DW_SIG_NOME_MAX 40u                 /* "<MAC>-<SEGNO>.dwreg.tmp" e gli altri nomi, NUL compreso */

typedef enum {
	DW_SIG_REGISTRAZIONE = 1, /* una PS5 registrata */
	DW_SIG_TOKEN = 2,         /* accesso PSN */
	DW_SIG_ACCOUNT = 3,       /* ID account */
} dw_sig_tipo;

typedef enum {
	DW_SIG_R_NUMERO = 1,  /* chiave dal solo numero della PSVITA */
	DW_SIG_R_SEGRETO = 2, /* dal numero e dal segreto della memoria interna */
} dw_sig_ricetta;

typedef enum {
	DW_SIG_SEG_MANCA = 0, /* non c'è, e lo si sa con certezza */
	DW_SIG_SEG_ERRORE,    /* adesso non si legge: non vuol dire che non ci sia */
	DW_SIG_SEG_BUONO,
} dw_sig_segreto_stato;

/* Da dove nascono le chiavi. SICUREZZA: mai sulla pila (finisce nei file dei blocchi), mai nel registro; dw_psn_wipe
 * quando non serve più. */
typedef struct {
	bool numero_letto;
	uint8_t numero[DW_SIG_NUMERO];
	dw_sig_segreto_stato segreto_stato;
	uint8_t segreto[DW_SIG_SEGRETO]; /* vale con DW_SIG_SEG_BUONO */
} dw_sig_fonte;

typedef enum {
	DW_SIG_OK = 0,
	DW_SIG_NON_ADESSO,    /* numero o segreto che adesso non si leggono, o memoria finita: il file può essere buono */
	DW_SIG_PIU_NUOVO,     /* scritto da una versione più nuova di Dreamware */
	DW_SIG_CHIAVE_PERSA,  /* il file è sano, ma il segreto con cui è nato non c'è più */
	DW_SIG_ROVINATO,
} dw_sig_esito;
const char *dw_sig_esito_nome(dw_sig_esito e); /* "ok", "non adesso"...: per il registro */

/* Il numero si può usare? No se è tutto 00 o tutto FF. */
bool dw_sig_numero_valido(const uint8_t numero[DW_SIG_NUMERO]);

/* Il segno della PSVITA: pubblico, dal segno il numero non si ricava. DW_ERR_INVALID se il numero non c'è o non vale. */
dw_err dw_sig_segno(const dw_sig_fonte *f, uint8_t segno[DW_SIG_SEGNO]);
dw_err dw_sig_segno_testo(const dw_sig_fonte *f, char out[DW_SIG_SEGNO_TESTO]);

/* Il file comincia come una busta? (4 byte bastano) Se no è testo in chiaro della 1.0, o è rovinato. */
bool dw_sig_e_busta(const void *file, size_t len);
/* La ricetta scritta nella busta, 0 se non è una busta di questo formato: chi risalva tiene la stessa. */
int dw_sig_ricetta_di(const void *file, size_t len);

/* Sigilla testo in out (cap almeno len + DW_SIG_EXTRA), con un numero casuale nuovo. *out_len = byte da scrivere.
 * DW_ERR_INVALID se il numero, o il segreto per la ricetta 2, non c'è: mai un ripiego in chiaro o con un'altra ricetta. */
dw_err dw_sig_chiudi(const dw_sig_fonte *f, dw_sig_ricetta ricetta, dw_sig_tipo tipo, const void *testo, size_t len,
                     uint8_t *out, size_t cap, size_t *out_len);

/* Apre una busta di quel tipo in out (cap almeno len - DW_SIG_EXTRA). DW_SIG_OK = *out_len byte di testo, verificati. In
 * ogni altro caso out non contiene niente del file e *out_len è 0. Controlli, nell'ordine: inizio, formato e ricetta,
 * forma, numero e segno, segreto, impronta, contenuto. */
dw_sig_esito dw_sig_apri(const dw_sig_fonte *f, dw_sig_tipo tipo, const void *file, size_t len, uint8_t *out, size_t cap,
                         size_t *out_len);

/* --- il segreto della memoria interna ---
 * Due copie uguali, ur0:data/dreamware/chiave-1.dat e chiave-2.dat. Percorsi e formato non cambiano mai:
 *   0-3 89 44 57 4B, 4 versione (1), 5-7 zero, 8-39 segreto, 40-55 inizio dello SHA-256 dei primi 40 byte. */
#define DW_SIG_COPIA 56u
dw_err dw_sig_copia_scrivi(const uint8_t segreto[DW_SIG_SEGRETO], uint8_t out[DW_SIG_COPIA]);
bool dw_sig_copia_leggi(const void *file, size_t len, uint8_t segreto[DW_SIG_SEGRETO]); /* false = rovinata, segreto a zero */
/* È una copia con un numero di versione che qui non si conosce? Allora non è rovinata: è di una versione più nuova. */
bool dw_sig_copia_altra(const void *file, size_t len);

/* --- nomi dei file in ux0:data/dreamware ---
 *              1.0 e 1.1 (chiaro)  dalla 1.2 (SEGNO = dw_sig_segno_testo)
 * registrazione  <MAC>.dwreg         <MAC>-SEGNO.dwreg
 * accesso PSN    psn-token.dat       psn-token-SEGNO.dat
 * ID account     account.txt         account-SEGNO.dat
 * Il segno nel nome: due PSVITA con la stessa scheda non si cancellano i dati a vicenda, e una 1.0 rimessa sopra non copre
 * un file sigillato. MAC e SEGNO in cifre esadecimali; il confronto non guarda le maiuscole, come la scheda. */

/* segno NULL o "" = il nome in chiaro della 1.0. mac (6 byte) serve solo alle registrazioni. false = non sta in cap. */
bool dw_sig_nome(dw_sig_tipo tipo, const uint8_t mac[6], const char *segno, char *out, size_t cap);

typedef struct {
	dw_sig_tipo tipo;
	bool sigillato;                  /* il nome ha un segno */
	bool tmp;                        /* finisce con ".tmp": salvataggio interrotto */
	uint8_t mac[6];                  /* solo registrazioni */
	char segno[DW_SIG_SEGNO_TESTO];  /* minuscolo; "" se in chiaro */
} dw_sig_nome_letto;

/* Riconosce un nome di quelli qui sopra. false = non è un file di segreti. */
bool dw_sig_nome_leggi(const char *nome, dw_sig_nome_letto *n);

#ifdef __cplusplus
}
#endif

#endif /* DW_SIGILLO_H */
