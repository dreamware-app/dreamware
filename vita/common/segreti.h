/* SPDX-License-Identifier: AGPL-3.0-or-later
 * Dreamware — i dati segreti sulla PSVITA: registrazioni delle PS5, accesso PSN e ID account. Dalla 1.2 si salvano sigillati
 * (dw/sigillo.h); la 1.0 e la 1.1 li salvano in chiaro. Questo è l'unico posto che legge il numero della PSVITA e il segreto nella memoria
 * interna, e che legge, scrive, converte e toglie quei file. Regole e perché: research_notes/Sigillatura dei segreti/piano.md.
 *
 * QUALE FILE VALE. Per ogni cosa ci possono essere quattro file: in chiaro, il suo .tmp, sigillato, il suo .tmp. Vale, nell'ordine:
 *   1. quello in chiaro che si legge (o il suo .tmp, se lui manca);
 *   2. il .tmp sigillato che si apre;
 *   3. quello sigillato.
 * Non si guardano le date: chi sigilla toglie il gemello in chiaro per ultimo e sempre, quindi se ce n'è ancora uno è più nuovo (lo
 * ha scritto la 1.0, o un aggiornamento ancora in prova) oppure il salvataggio non era finito.
 *
 * QUANDO SI SIGILLA. Finché la 1.0 può tornare da sola (dwo_dati_nuovi dice no) i file restano come sono, se no non li
 * ritroverebbe: sgr_modo(false). Con sgr_modo(true) ogni salvataggio è sigillato, e sgr_sistema converte quelli rimasti.
 *
 * Un file che non si apre non si tocca mai da qui: lo sostituisce solo un salvataggio nuovo, o lo toglie chi lo chiede.
 *
 * SICUREZZA. Numero, segreto, chiavi e testi aperti stanno solo nello heap o nel blocco isolato di segreti.c, mai sulla pila (finisce
 * intera nel file che la PSVITA salva dopo un blocco), e si azzerano con dw_psn_wipe. Nel registro mai contenuti, nomi o MAC.
 * Tutte le funzioni si possono chiamare da più thread. Durante una partita si legge e si salva solo l'accesso PSN, e la memoria
 * interna (ur0:) non si tocca.
 */
#ifndef DW_VITA_SEGRETI_H
#define DW_VITA_SEGRETI_H

#include "dw/regist.h"
#include "dw/sigillo.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define SGR_TESTO_MAX (24u * 1024u) /* il testo più lungo, quello dell'accesso PSN, NUL compreso */
#define SGR_PS5_MAX 32              /* PS5 diverse che si guardano in una cartella */
#define SGR_STRANI_MAX 8
#define SGR_STRANO_NOME 64

typedef enum {
	SGR_OK = 0,
	SGR_MANCA,        /* non c'è niente, e lo si sa */
	SGR_NON_ADESSO,   /* la scheda o la PSVITA adesso non rispondono: il file può essere buono */
	SGR_PIU_NUOVO,    /* scritto da una versione più nuova */
	SGR_CHIAVE_PERSA, /* sano, ma il segreto della memoria interna non c'è più */
	SGR_ROVINATO,
} sgr_esito;
const char *sgr_esito_nome(sgr_esito e);

/* Una volta, all'apertura, prima di tutto il resto: legge il numero e il segreto. Se una sola delle due copie del segreto è buona
 * rimette a posto l'altra. Parte con sgr_modo(false). */
void sgr_avvio(void);
/* Il numero della PSVITA si legge? (se prima no, riprova) */
bool sgr_pronto(void);
/* Su questa PSVITA la cifratura funziona? Chiude e riapre un testo in memoria, senza toccare la scheda. Va chiesto prima di
 * sgr_modo(true): se dice no i file restano in chiaro, come nella 1.1, perché una versione già confermata che non riesce a salvare
 * lascerebbe senza PIN e senza accesso chi prima giocava. */
bool sgr_prova(void);
/* Prima di Console > Account PSN: se il segreto prima non si leggeva, riprova. */
void sgr_segreto_riprova(void);
void sgr_modo(bool sigilla);

/* Il testo che vale, con il NUL in fondo. out vuoto se l'esito non è SGR_OK. mac solo per le registrazioni. cap: SGR_TESTO_MAX
 * basta sempre. Non scrive niente. */
sgr_esito sgr_leggi(dw_sig_tipo tipo, const uint8_t mac[6], char *out, size_t cap, size_t *len);
/* nuovo: nato adesso con l'utente davanti (accesso con il QR), non un rinnovo: può far nascere il segreto nella memoria interna. Un
 * rinnovo riusa sempre la ricetta di prima. true = scritto, riletto e al suo posto, e nessuna copia più vecchia può tornare. */
bool sgr_salva(dw_sig_tipo tipo, const uint8_t mac[6], const char *testo, size_t len, bool nuovo);
/* Toglie tutte le copie di questa PSVITA. false = ne resta almeno una (quella che valeva). */
bool sgr_togli(dw_sig_tipo tipo, const uint8_t mac[6]);
/* L'accesso PSN salvato è in chiaro, o protetto dal solo numero? (la memoria interna non ha accettato il segreto) */
bool sgr_protezione_ridotta(void);

/* Cosa c'è nella cartella */
typedef struct {
	bool intero;  /* letta fino in fondo: se no non si sa cosa manca, e non si converte né si propone di togliere niente */
	bool token, account;
	int n;        /* PS5 con almeno un file di questa PSVITA */
	uint8_t mac[SGR_PS5_MAX][6];
	int strani;   /* .dwreg in chiaro con un nome qualunque (copiati dal PC): si leggono e non si convertono */
	char strano[SGR_STRANI_MAX][SGR_STRANO_NOME];
	int altri;    /* file sigillati di un'altra PSVITA (o, senza numero, di chissà chi) */
} sgr_elenco;
void sgr_guarda(sgr_elenco *e);
/* Un .dwreg di quelli "strani" */
sgr_esito sgr_leggi_strano(const char *nome, char *out, size_t cap, size_t *len);

typedef struct {
	int convertiti; /* da in chiaro a sigillati */
	int ricetta;    /* accesso PSN passato alla protezione piena */
	int restano;    /* da convertire, ma non adesso */
} sgr_conto;
/* Solo con sgr_modo(true), all'apertura o nel menu, mai in partita: finisce i salvataggi interrotti, converte i file in chiaro e
 * porta l'accesso PSN alla protezione piena. Da ripetere alla prossima apertura se restano > 0. */
sgr_conto sgr_sistema(void);

/* "Cancella i miei dati": prima il segreto (da lì ogni copia dell'accesso PSN, su qualunque scheda, non si apre più), poi tutti i
 * file di questa PSVITA e quelli in chiaro. Quelli di un'altra PSVITA restano. false = qualcosa non si è tolto. Svuota anche i
 * posti di sgr_posto; chi chiama ferma prima i rinnovi e poi riavvia. */
bool sgr_cancella_tutto(void);
/* Toglie un file che non si apre (esito = quello mostrato all'utente, SGR_ROVINATO o SGR_CHIAVE_PERSA): lo rilegge, e non tocca
 * niente se l'esito è cambiato. */
bool sgr_togli_se(dw_sig_tipo tipo, const uint8_t mac[6], sgr_esito esito);
/* "Togli i dati" di un'altra PSVITA: tutti i file sigillati che non sono di questa. Solo con un elenco intero. */
bool sgr_togli_altri(void);

/* Le registrazioni aperte, per tutto il tempo che servono: in un blocco solo, lontano dalle altre variabili. Chi le usa da più
 * thread si protegge da sé. */
#define SGR_POSTI 12
dw_registration *sgr_posto(int i);

#endif
