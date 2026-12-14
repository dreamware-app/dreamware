/* SPDX-License-Identifier: AGPL-3.0-or-later
 * Dreamware: aggiornamenti OTA, tappa 6: la rete degli aggiornamenti (codice vero, anche nella build pubblica).
 * Specifica: research_notes/Aggiornamenti OTA/piano_tappa6.md, sezioni 3, 4, 5, 8 e 9.
 *
 * Un thread solo, un lavoro alla volta, con lo schema del rinnovo PSN (vita/common/psn_vita.c):
 *  - CERCA: manifest.txt e manifest.sig dell'ultima uscita in memoria, verifica con le chiavi e lo stato; CERCA_FILE
 *    confronta anche i file installati e dice quanto c'è da scaricare;
 *  - SCARICA: i file che cambiano in ux0:data/dreamware-ota/scarico, con la ripresa dal .part e i nuovi tentativi, poi
 *    pronto.txt. Usa il manifesto già verificato da CERCA_FILE: quello che si legge è quello che arriva.
 * Qui niente disegno e nessun testo per l'utente: solo codici. I messaggi li sceglie dwo_rete_avviso (dw/ota_vista.h).
 *
 * CHI CHIAMA. Tutte le funzioni di questo file vanno chiamate dal thread principale e mai in partita (R7, sezione 9);
 * il thread del lavoro è tutto qui dentro. Solo nella build di sviluppo "otaprova scarica" le chiama dal suo thread:
 * finché dwota_busy() main.c non avvia lavori, e prende (dwo_rete_prendi) solo l'esito di un lavoro suo.
 *
 * DOVE. In main.c il nome dwo_rete_avvia può comparire solo dentro il ciclo del menu di main(), in ota_auto_passo
 * (controllo automatico, chiamata solo da quel ciclo) e in ota_rete_finestra (il ciclo della finestra di S3 e S5);
 * menu_tick, le funzioni cb_* e i thread (*_thread), vivi anche durante la partita, non nominano niente di dwo_rete_, e
 * da lì e da play() non si arriva mai a un avvio. Lo controlla core/tests/test_ota_rete.c: se i nomi cambiano, cambiano
 * anche lì.
 *
 * PRIMA DI dwo_rete_avvia, a cura di chi chiama:
 *  - dwo_rete_possibile() (altrimenti è la schermata A) e Wi-Fi collegato (DW_OTA_AV_WIFI);
 *  - niente rinnovo né accesso PSN in corso (dwp_refresh_busy, dwp_login_busy), e quelli aspettano la fine di un
 *    lavoro: due TLS insieme non sono mai stati misurati;
 *  - R8, dwo_scarico_libero(): con un aggiornamento aperto o da confermare scarico/ e lo stato sono suoi;
 *  - per SCARICA le condizioni dell'installazione (batteria, Dreamware Aggiornamento, dwboot) e lo spazio: byte liberi
 *    almeno dwo_rete_esito.spazio dell'ultimo esito (CERCA_FILE, o la SCARICA da riprendere), così non si scarica per
 *    niente.
 *
 * GIRO TIPICO (finestra di S3 e S5):
 *	if (dwo_rete_avvia(DWO_RETE_CERCA_FILE))
 *		while (dwo_rete_occupata()) {            // a ogni fotogramma
 *			dwo_rete_stato(&a);                  // cosa disegnare
 *			if (annulla) dwo_rete_ferma();       // poi "Annullo..." finché a.ferma, e ancora il ciclo
 *		}
 *	if (dwo_rete_prendi(&e)) {                   // una volta sola
 *		if (dw_ota_ricorda_cercato(&r, e.verifica, e.serie, e.versione, dw_clock_now_unix()))
 *			dwo_ricorda_salva(&r);
 *		dw_ota_avviso av = dwo_rete_avviso(&e);  // DW_OTA_AV_NESSUNO = riuscito, o fermato dall'utente
 *	}
 *	... S4 con e.m, poi dwo_rete_avvia(DWO_RETE_SCARICA) e lo stesso ciclo; dopo "Download interrotto" X Riprendi
 *	la richiama così com'è, senza cercare di nuovo (e.spazio del suo esito non conta più quello che è già arrivato) ...
 *	dwo_rete_libera();                           // sempre, alla fine di tutto: e.m non vale più
 * Il controllo automatico fa lo stesso con DWO_RETE_CERCA senza aspettare: guarda dwo_rete_occupata a ogni giro.
 * Chi butta un esito (pagina aperta durante il controllo automatico, partita) non chiama dwo_rete_prendi ma solo
 * dwo_rete_libera: così la serie vista non cambia. SCARICA si avvia dopo aver preso l'esito di CERCA_FILE.
 *
 * PARTITA. play() chiama dwo_rete_ferma() per prima e, prima del primo pacchetto di rete, aspetta !dwo_rete_occupata()
 * (di solito 5 ms, fino a 0,3 s in un handshake, fino a 4 s se il DNS non risponde), poi dwo_rete_libera() e nel
 * registro dwo_rete_tenuti(), che deve essere 0. Non parte mai con un lavoro vivo. Uscita e spegnimento: ferma e al
 * massimo 1 s di attesa; a metà restano solo i .part.
 *
 * MEMORIA. Con un lavoro circa 230 KB (pila del thread, TLS, lettura dei file, manifesto); alla fine del lavoro resta
 * solo il manifesto, circa 30 KB, fino a dwo_rete_libera. Senza lavori: nessun thread e nessun byte.
 */
#ifndef DW_VITA_CLIENT_OTA_RETE_H
#define DW_VITA_CLIENT_OTA_RETE_H

#include "dw_versione.h" /* DW_BUILD_SVILUPPO */

#include "dw/log.h"
#include "dw/ota_manifesto.h"
#include "dw/ota_vista.h"
#include "dw/scarico.h"

#include <psp2/types.h>

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef enum {
	DWO_RETE_CERCA = 0,  /* manifesto e firma, verificati: basta al controllo automatico (circa 3 s) */
	DWO_RETE_CERCA_FILE, /* e il confronto con i file installati: "Cerca ora", "Aggiorna", "Riprendi" */
	DWO_RETE_SCARICA,    /* i file che cambiano; vuole prima una CERCA_FILE riuscita e non ancora liberata */
} dwo_rete_lavoro;

/* Com'è finito un lavoro: quali campi di dwo_rete_esito guardare. Di solito basta dwo_rete_avviso. */
typedef enum {
	DWO_RETE_FATTO = 0,
	DWO_RETE_FERMATO,    /* con dwo_rete_ferma; il .part resta */
	DWO_RETE_NON_ANDATO, /* rete, scheda o memoria: file, err, scarico, libero, mancano */
	DWO_RETE_VERIFICA,   /* manifesto non installabile da qui: verifica, serie, formato_ok */
	DWO_RETE_ROVINATO,   /* un file arrivato intero non torna con il manifesto, neanche da capo */
} dwo_rete_fine;

typedef struct {
	dwo_rete_lavoro lavoro;
	dwo_rete_fine fine;

	/* DWO_RETE_NON_ANDATO: gli argomenti di dw_ota_avviso_scarico */
	bool file;               /* durante un file dell'aggiornamento, non manifesto e firma */
	dw_err err;
	dw_scarico_fine scarico; /* DW_SCARICO_FATTO = errore senza scaricamento (radici TLS, memoria) */
	int64_t libero;          /* byte liberi su ux0 letti dopo un errore della scheda, -1 = non letti */
	uint64_t mancano;        /* byte ancora da scrivere */
	const char *cosa;        /* che cosa si scaricava, per ota.log: "manifest.txt", "manifest.sig", "un file" */
	int http;                /* ultimo codice HTTP arrivato, 0 = nessuna risposta */
	bool riprovato;          /* CERCA: è già il secondo tentativo (DWO_RETE_CERCA_MS) */

	/* CERCA e CERCA_FILE. verifica è DW_OTA_ERRORE se non ci si è arrivati: dw_ota_ricorda_cercato si può chiamare
	 * sempre, in quel caso dice di no da sola */
	dw_ota_esito verifica;
	uint32_t serie;          /* serie e nome della versione trovata, anche con DW_OTA_RIFIUTO_SERIE e */
	char versione[6];        /* DW_OTA_RIFIUTO_COMPATIBILE; 0 e "" se non si sanno */
	bool formato_ok;         /* il suo formato dei dati è quello di questa build o uno più alto */
	bool ritirata;           /* la versione installata è fra le ritirate: conviene aggiornare */
	const dw_ota_manifesto *m; /* con verifica DW_OTA_OK (note comprese), fino a dwo_rete_libera o a una nuova CERCA;
	                          * altrimenti NULL */

	/* CERCA_FILE riuscita */
	unsigned n_file;         /* quanti cambiano (0 non succede con un rilascio vero: versione.txt cambia sempre) */
	uint64_t byte;           /* da scaricare */
	uint64_t spazio;         /* byte liberi che servono: il più grande fra la regola dello scaricamento
	                          * (dw_ota_spazio_richiesto) e pacchetto + copie + 64 MB dell'installazione, dove il
	                          * pacchetto è solo quello che manca ancora in scarico/. Anche in ogni esito di SCARICA,
	                          * aggiornato: lo spazio libero è già sceso dei byte arrivati */
	bool plugin;             /* cambia dwps o dwboot: la riga in più di S4 */
	bool a_meta;             /* scarico/ ha già lo stesso manifesto: il download riprende ("Riprendi") */
} dwo_rete_esito;

/* Avvia un lavoro. false = niente di cominciato: ce n'è già uno, o SCARICA senza una CERCA_FILE riuscita. true = c'è un
 * esito da aspettare, anche quando non è partito il thread (memoria, scheda): allora dwo_rete_occupata è già false e
 * dwo_rete_prendi lo dà subito. Un esito di prima non preso si perde.
 * Sul thread principale restano le parti che sono sue (al massimo qualche decina di ms): CERCA legge serie_vista.txt e
 * revocate.txt; SCARICA toglie pronto.txt, svuota scarico/ se era di un altro manifesto e ci salva manifest.txt e
 * manifest.sig. Un manifest.txt o un file già arrivato che non si leggono non si toccano: "Errore della scheda". */
bool dwo_rete_avvia(dwo_rete_lavoro lavoro);
/* C'è un lavoro vivo? Quando il thread ha finito lo toglie (non aspetta): quindi a ogni giro, finché dice di no. */
bool dwo_rete_occupata(void);
/* L'esito dell'ultimo lavoro finito: true una volta sola. Dopo una CERCA con il manifesto accettato salva qui, sul thread
 * principale, revocate.txt e serie_vista.txt, se crescono; dopo una SCARICA riguarda scarico/ per spazio. Può essere
 * DWO_RETE_FATTO anche dopo dwo_rete_ferma, se il lavoro era già alla fine. */
bool dwo_rete_prendi(dwo_rete_esito *e);
/* Chiede la fermata e torna subito: il thread la vede entro 100 ms nelle attese di rete, a ogni pezzo ricevuto e ogni
 * 64 KB delle riletture; solo il DNS non si interrompe (fino a circa 4 s). Senza un lavoro non fa niente. */
void dwo_rete_ferma(void);
/* Restituisce il manifesto e l'esito non preso. false = c'è un lavoro vivo, niente di toccato. */
bool dwo_rete_libera(void);
/* Byte presi adesso, pila del thread compresa: 0 senza lavori dopo dwo_rete_libera. Per la riga del registro di play(). */
size_t dwo_rete_tenuti(void);

typedef enum {
	DWO_RETE_F_CERCO = 0,  /* "Cerco una versione nuova..." */
	DWO_RETE_F_CONTROLLO,  /* "Controllo i file...": si rileggono quelli arrivati in un giro di prima */
	DWO_RETE_F_SCARICO,    /* sotto la barra il tempo stimato */
	DWO_RETE_F_RIPROVO,    /* "Connessione persa: riprovo (riprova di DWO_RETE_RIPROVE)" */
} dwo_rete_fase;

/* Nuovi tentativi dello stesso file quando cade la rete, ognuno dopo aver aspettato il Wi-Fi al massimo DWO_RETE_WIFI_MS;
 * se non torna il tentativo è consumato senza toccare la rete */
#define DWO_RETE_RIPROVE 3u
#define DWO_RETE_WIFI_MS 20000u

/* CERCA: dopo una risposta inattesa o una connessione caduta si riprova da soli una volta, dopo tanto. Nei primi minuti dopo
 * un'uscita il server può rispondere male per un attimo (visto con la 1.2). */
#define DWO_RETE_CERCA_MS 5000u

typedef struct {
	dwo_rete_lavoro lavoro;
	dwo_rete_fase fase;
	bool ferma;            /* fermata chiesta: "Annullo..." e pulsante spento, finché dwo_rete_occupata */
	unsigned file, n_file; /* "file 2 di 4", da 1; 0 = non ancora cominciati */
	uint64_t byte, byte_tutti; /* arrivati davvero, anche in un giro di prima: "1,2 di 2,2 MB" */
	uint32_t barra;        /* 0..DW_OTA_BARRA_PIENA, pesata (dw_ota_barra): mai indietro, mai una percentuale da scrivere */
	uint32_t secondi;      /* dw_ota_tempo; 0 = riga vuota. Solo con DWO_RETE_F_SCARICO */
	unsigned riprova;      /* con DWO_RETE_F_RIPROVO: 1..DWO_RETE_RIPROVE */
} dwo_rete_avanti;

/* Copia coerente di dove è arrivato il lavoro, per il disegno: si può chiamare a ogni fotogramma, anche senza lavori
 * (allora tutto a zero). */
void dwo_rete_stato(dwo_rete_avanti *a);

/* Da un esito alla riga della tabella dei messaggi (sezione 7). DW_OTA_AV_NESSUNO con FATTO e FERMATO. */
dw_ota_avviso dwo_rete_avviso(const dwo_rete_esito *e);

/* ---- canale ---- */
/* Build pubblica = stabile, di sviluppo = prova. */
dw_ota_canale dwo_rete_canale(void);
/* Indirizzo e chiave di quel canale ci sono? (dw_ota_disco.canale e dw_ota_auto_in.canale) Oggi la build pubblica dice di
 * no: il repository stabile non esiste ancora. Non cambia mentre Dreamware è aperto. */
bool dwo_rete_possibile(void);

/* ---- ricorda.txt (sezione 3) ---- */
/* Solo dal thread principale, nel menu o all'avvio, come settings.txt. Le regole sono in dw/ota_vista.h. */
/* false = si riparte da zero (manca, è rovinato o di un altro canale): *r è comunque valido. */
bool dwo_ricorda_leggi(dw_ota_ricorda *r);
bool dwo_ricorda_salva(const dw_ota_ricorda *r);
/* lingua.txt: la lingua scelta nel menu (DWT_*), per Dreamware Aggiornamento, che settings.txt non lo può leggere. Solo quando
 * non dice già la stessa cosa si scrive, o si toglie (Automatica). All'avvio e a ogni cambio. */
void dwo_lingua_accorda(int scelta);

/* ---- pezzi in comune con "otaprova scarica locale" ---- */
/* Solo senza un lavoro vivo. Le righe del registro le scrivono loro. */
#define DWO_RETE_PEZZO (64u * 1024u) /* buffer di lettura da dare in buf */
/* SHA-256 di un file già aperto, letto a pezzi, con la fermata fra un pezzo e l'altro; lo chiude. fd < 0 = errore
 * dell'apertura, che torna com'è. 0 = fatto, < 0 = errore, 1 = fermato. */
int dwo_rete_sha(SceUID fd, uint8_t out[DW_SHA256_SIZE], uint64_t *byte, uint8_t *buf, bool (*ferma)(void));
/* Verifica di manifesto e firma con le chiavi di questa build e lo stato st; non scrive niente. */
dw_ota_esito dwo_rete_verifica(const uint8_t *testo, size_t testo_n, const uint8_t *firma, size_t firma_n,
                               dw_ota_canale canale, const dw_ota_stato *st, dw_ota_manifesto *m, dw_ota_verifica_out *v);
/* Quali file cambiano rispetto agli installati (dimensione, poi SHA-256): cambia[i], quanti sono, i loro byte e quelli
 * delle versioni installate che l'installazione dovrà copiare. 0 = fatto, 1 = fermato, -1 = percorso rifiutato. */
int dwo_rete_piano(const dw_ota_manifesto *m, bool *cambia, unsigned *n, uint64_t *byte, uint64_t *copie, uint8_t *buf);
/* scarico/<app>/<nome><suffisso> */
void dwo_rete_percorso(char *out, size_t cap, const dw_ota_file *f, const char *suffisso);
/* pronto.txt: n file di questo manifesto, interi, sono in scarico/ */
bool dwo_rete_pronto(const dw_ota_manifesto *m, const uint8_t sha[DW_SHA256_SIZE], unsigned n, uint64_t byte);

#if DW_BUILD_SVILUPPO
/* ---- prove (solo sviluppo, otaprova.c) ---- */
typedef struct {
	dw_ota_canale canale;
	bool salva;         /* false: lo stato della verifica si legge soltanto */
	uint64_t stop;      /* SCARICA si ferma apposta dopo tanti byte, 0 = mai */
	bool (*ferma)(void); /* in più di dwo_rete_ferma, anche dal thread del lavoro */
	void (*riga)(dw_log_level livello, const char *testo); /* al posto delle righe "ota: ..." del registro */
	bool (*svuota)(void); /* al posto di dwi_svuota(scarico/), che è solo del thread principale */
} dwo_rete_prove;
/* Da qui in poi p, che deve restare in memoria; NULL = come nella build pubblica. false = niente di cambiato: c'è un
 * lavoro vivo, o (con p) qualcuno tiene ancora il manifesto di una CERCA. */
bool dwo_rete_prova_imposta(const dwo_rete_prove *p);
/* "aggfinto dnslento": la prossima ricerca non usa la rete, aspetta la fermata (al massimo 60 s) e resta viva ancora ms,
 * come quando il DNS non risponde; finisce DWO_RETE_FERMATO. Vale una volta sola; 0 = si torna indietro. */
void dwo_rete_prova_lento(uint32_t ms);

/* I numeri dell'ultimo lavoro per la riga ESITO. */
typedef struct {
	const dw_ota_verifica_out *v; /* fino a dwo_rete_libera; NULL = nessuna CERCA */
	bool revocate, serie;         /* riscritti da dwo_rete_prendi */
	bool apposta;                 /* fermato da stop */
	unsigned pronti, gia;         /* file interi, e di questi quanti c'erano già */
	uint64_t ricevuti;
	uint32_t ms;                  /* dei soli file */
} dwo_rete_numeri;
void dwo_rete_prova_numeri(dwo_rete_numeri *n);
/* Byte del file in corso, per il diario di rete: una lettura sola, senza blocco, da qualunque thread. */
uint32_t dwo_rete_prova_byte(void);
#endif

#endif
