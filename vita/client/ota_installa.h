/* SPDX-License-Identifier: AGPL-3.0-or-later
 * Dreamware — installazione degli aggiornamenti OTA, parte del client DRMW00001 (codice vero, anche nella build
 * pubblica). Specifica: research_notes/Aggiornamenti OTA/piano_tappa4.md, sezioni 5.1, 5.2, 5.3, 5.6, 5.7, 6 e 13,
 * piano_tappa5.md ("T5") per dwps e dwboot e piano_tappa6.md ("T6") per la pagina Aggiornamenti.
 * Le decisioni e i file sono del core (dw/ota_installa.h) con il file system della PSVITA (ota_installa_vita.h,
 * dwi_fs(DW_OI_CLIENT)); qui ci sono la verifica del pacchetto, le condizioni (batteria, spazio, dwboot), i tempi e
 * il passaggio a Dreamware Aggiornamento. Messaggi, finestre e uscita sono di main.c.
 *
 * Solo dal thread principale e mai in partita. (Le funzioni dwo_stato_* e dwo_modello sono in ota_stato_vita.h.)
 *
 * PAGINA AGGIORNAMENTI (T6). Tutto dal ciclo del menu e senza un lavoro di ota_rete.h vivo (prima dwo_rete_ferma, la
 * fine e dwo_rete_libera). Quando si apre la voce, e di nuovo dopo ogni cosa fatta:
 *	dw_ota_ricorda r;
 *	dw_ota_disco d;
 *	char p[6];
 *	bool riavvio;
 *	dwo_ricorda_leggi(&r);                       // sempre dal disco: vedi sotto
 *	if (!dwo_situazione(&d, &r, true)) ...       // finestra DW_OTA_AV_MEMORIA e basta
 *	dw_ota_scelta s = dw_ota_scegli(&d);
 *	if (s.togli_pacchetto) dwo_pacchetto_togli();
 *	dwo_precedente(p, sizeof(p), &riavvio);      // P per ott_schermata e ott_ritorno; "" se s.triangolo non c'è
 * Poi, secondo s.schermata:
 *  - DW_OTA_SC_NON_FINITO (G) e DW_OTA_SC_ILLEGGIBILE (N): niente finestra di S2, subito dwo_continua(), che apre la sua
 *    (dwo_ganci.finestra). DW_OTA_SC_CHIUSURA_FERMA (I2): dwo_continua() con X. In tutti e tre i casi poi la pagina si
 *    chiude: il seguito lo fa dwo_passo_menu.
 *  - DW_OTA_SC_PRONTA (E), X: l'attesa di S6 (dwo_ganci.occupato(true) == NULL), due fotogrammi di "Preparo
 *    l'installazione", dwo_installa; true = subito dwo_passa(DW_OI_MODO_INSTALLA, DW_OI_CAUSA_NESSUNA).
 *  - triangolo: S7 (ott_ritorno con p e riavvio), la stessa attesa con occupato(false), dwo_ripristina; true = subito
 *    dwo_passa(DW_OI_MODO_RIPRISTINA, DW_OI_CAUSA_MANO).
 *  - prima di dwo_rete_avvia(DWO_RETE_SCARICA): dwo_condizioni(spazio dell'esito di CERCA_FILE).
 * Un false di dwo_installa, dwo_ripristina e dwo_condizioni lo spiega dwo_esito_ultimo():
 *	const dwo_esito *e = dwo_esito_ultimo();
 *	if (ott_avviso(&f, lng_lingua(), e->avviso, DW_VERSIONE, e->servono, e->liberi)) ... // false: niente da dire
 * e poi si rilegge lo stato da capo, perché su disco può essere cambiato. Se è dwo_passa a tornare false il messaggio lo
 * dà dwo_passo_menu.
 *
 * Voce, sottotitolo e pallino: lo stesso giro con dwo_situazione(&d, &r, false), che non verifica la firma, dopo
 * dwo_avvio e quando cambia dwo_cambi(), mai a ogni fotogramma. Con questo giro niente dwo_pacchetto_togli.
 *
 * RICORDA.TXT. Lo riscrive anche questo file (una versione tornata indietro, T6 6.2) dentro dwo_avvio e dwo_passo_menu.
 * Chi ne tiene una copia in memoria la rilegge quando cambia dwo_cambi(), e comunque prima di cambiarla e salvarla:
 * altrimenti la versione appena tolta tornerebbe a essere proposta.
 */
#ifndef DW_VITA_CLIENT_OTA_INSTALLA_H
#define DW_VITA_CLIENT_OTA_INSTALLA_H

#include "dw_versione.h" /* DW_BUILD_SVILUPPO */
#include "ota_installa_vita.h"

#include "dw/ota_vista.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Quello che serve di main.c. Tutte obbligatorie; si danno una volta sola prima del ciclo del menu (dopo dwo_avvio:
 * lì grafica e rete non ci sono ancora e il passaggio non deve chiudere niente). */
typedef struct {
	/* messaggio breve in italiano; avviso = colore d'avviso */
	void (*messaggio)(bool avviso, const char *testo);
	/* finestra "Aggiornamento non finito" con Apri e Più tardi: true = Apri; con illeggibile = true "Aggiornamento
	 * non riconosciuto" con Togli e Più tardi: true = Togli */
	bool (*finestra)(bool illeggibile);
	/* perché adesso non si può passare all'altra app (partita, rinnovo PSN, registrazione, prova in corso) e, con
	 * installazione = true, nemmeno installare (Dreamware aperto da meno di 30 s): la frase per l'utente, NULL = si può */
	const char *(*occupato)(bool installazione);
	/* l'aggiornamento alla versione data cambia dwps, dwboot o tutti e due: si va avanti? Chiesto dentro dwo_installa dopo
	 * tutti i controlli, spazio compreso, e prima di toccare qualunque file; con false il pacchetto resta pronto
	 * (DWO_RIMANDATA). Qui sta la pagina "Aggiornamento delicato" (T6 6.3): può restare aperta quanto vuole, dopo un sì
	 * si ridisegna S6 perché la preparazione tiene fermo lo schermo */
	bool (*delicato)(bool dwps, bool dwboot, const char *versione);
	/* chiusura come all'uscita (sblocchi, Wi-Fi, grafica, registro), senza toccare boot_fail: subito prima del
	 * lancio di DRMW00002 */
	void (*chiudi)(const char *perche);
} dwo_ganci;
void dwo_imposta(const dwo_ganci *g);

/* ---- avvio ---- */
/* La prima cosa di main, subito dopo la riga della versione: prima di dwota_start_checks, dati, grafica, rete e dwps.
 * Toglie i segni della sezione 6 (aggiornamento.in_corso, ripristina.richiesta, richiesta.txt, autoboot.skip,
 * settings.open), poi dw_oi_client_avvio; una versione tornata indietro finisce in ricorda.txt. Con un passaggio da fare
 * aspetta la sorveglianza di dwboot (5.3), circa 3 s di schermo grigio, lancia DRMW00002 ed esce: allora non torna. Se il
 * lancio non riesce, o in quei 3 s l'utente preme L, torna e l'avvio continua normale con la finestra "Aggiornamento
 * non finito". L in PROVA e in OK vuol dire anche "tengo questa versione": nessun plugin chiede più il ritorno, e in OK
 * niente finestra (T5 5.2). Senza giornale costa qualche stat.
 *  - tieni_in_prova: c'è il contatore della prova 4 (dwota_tieni_in_prova): un versione.in_prova senza giornale è suo;
 *  - dwps_pending: il testo di dwps.pending, NULL se non c'è; dwps_salta: ci scrive e rilegge il testo dato (vedi
 *    dw_oi_client_avvio_in). ux0:data/dreamware è fuori dalla guardia: ci pensa main.c;
 *  - boot_fail: il contatore delle accensioni non finite, 0 se non c'è. */
void dwo_avvio(bool tieni_in_prova, const char *dwps_pending, bool (*dwps_salta)(void *ctx, const char *testo), int boot_fail);

/* Il registro di dwboot è di questa accensione, senza margine (dwi_dwboot_di_adesso)? Guardato una volta in dwo_avvio:
 * dopo uno standby il conto non tornerebbe più. */
bool dwo_dwboot_acceso(void);

/* Com'è andata con dwps all'avvio (T5 5.2). "Visto" è solo ATTIVO. */
typedef enum {
	DWO_DWPS_NON_ATTIVO = 0, /* il caricamento è tornato, ma il bit non arriva */
	DWO_DWPS_SALTATO,        /* non caricato: il caricamento di prima non è mai tornato, impronta non letta o segno non
	                          * scritto */
	DWO_DWPS_VECCHIO,        /* attivo con un altro numero: caricato prima dell'aggiornamento, manca il riavvio */
	DWO_DWPS_ATTIVO,         /* attivo con il numero compilato qui (DWPS_VERSION) */
} dwo_dwps_esito;
/* Alla fine di ps_plugin_load, sempre (restituisce anche la memoria presa da dwi_sha_file). codice: numero del plugin
 * attivo, o codice d'errore; solo per il registro. */
void dwo_dwps(dwo_dwps_esito esito, int codice);

/* ---- ciclo del menu ---- */
/* A ogni giro del ciclo principale (senza niente in sospeso è un confronto in memoria): messaggio dell'avvio,
 * finestra "Aggiornamento non finito" fuori dalla schermata di blocco, "Dreamware aggiornato" a 5 s, conferma a 90 s
 * dall'avvio o dall'ultimo risveglio, metà aggiorna rimandata perché DRMW00002 era viva. Con dwps o dwboot nuovi
 * messaggio e conferma arrivano solo se si sono visti partire; a 15 s senza, "Riavvia la PSVITA..." alla prima apertura e
 * la finestra dalla seconda (T5 5.3).
 *  - ora_us: dw_time_us(); menu_da_us: V.t0; risvegli: g_resume_n; bloccato: schermata di blocco su, in arrivo o
 *    appena tolta, o un altro popup in attesa o in vista, che un messaggio di qui sostituirebbe senza lasciarlo
 *    leggere (messaggi e finestre si rimandano, la conferma no). */
void dwo_passo_menu(uint64_t ora_us, uint64_t menu_da_us, unsigned risvegli, bool bloccato);
/* Sta per uscire un messaggio di dwo_passo_menu (anche il "Dreamware aggiornato...")? Chi vuole mostrarne
 * un altro nello stesso momento aspetta che questo sia uscito e che il suo popup sia sparito. */
bool dwo_messaggio_in_arrivo(void);

/* In play(), superati i controlli e la ricerca in casa, subito prima della connessione, in una scrittura sola: in PROVA
 * avvii=0 (un avvio arrivato a una partita è riuscito, se i plugin nuovi si sono visti) e, con un plugin nuovo mai
 * provato in partita, anche in OK, partite+1 (T5 5.2). Negli altri casi è la lettura di una variabile. Se non si scrive
 * la partita parte lo stesso. */
void dwo_prima_di_giocare(void);
/* A partita finita, prima delle finestre e dello spegnimento. buona = flusso arrivato e almeno 60 s, anche se è caduta
 * la rete: con il dwps nuovo attivo (se è fra le voci) le partite interrotte prima non contano più e, se si è visto
 * anche dwboot, da qui i plugin nuovi non chiedono più il ritorno. Altrimenti avvii e partite tornano com'erano. Con
 * quella di prima è l'unica scrittura vicina a una partita (R7), e solo se dwo_prima_di_giocare l'ha contata. */
void dwo_dopo_partita(bool buona);
/* Spegni, Riavvia e uscita alla LiveArea, accanto alla cancellazione di boot_fail: in PROVA avvii=0, se i plugin nuovi
 * si sono visti. */
void dwo_uscita_pulita(void);

/* I dati segreti si possono già salvare nel formato di questa versione? (dw_oi_dati_nuovi) No finché la versione di prima può
 * tornare da sola senza saperli leggere. Legge il giornale: all'apertura dopo dwo_avvio, poi solo quando cambia dwo_cambi(). */
bool dwo_dati_nuovi(void);

/* ---- pagina Aggiornamenti ---- */
/* Lo stato su disco per dw_ota_scegli (righe 1-12 della sezione 3 di T6), più quello che sa già il client: d si può
 * passare così com'è, con r (può essere NULL) che deve restare in memoria. verifica = true: il pacchetto pronto passa di
 * nuovo la verifica della firma (circa 50 ms più le letture) e si guarda quale manifesto ha un download a metà; serve
 * aprendo la finestra. false: solo pronto.txt, basta per il sottotitolo. Non cancella niente; può finire la rinomina di un
 * salvataggio interrotto del giornale. false = memoria insufficiente, d non vale. */
bool dwo_situazione(dw_ota_disco *d, const dw_ota_ricorda *r, bool verifica);
/* Cresce quando può essere cambiato quello che leggono dwo_situazione o dwo_ricorda_leggi per opera di questo file. Non
 * conta quello che fa chi chiama: i lavori di ota_rete.h, dwo_ricorda_salva, dwo_pacchetto_togli. */
unsigned dwo_cambi(void);
/* Solo con dw_ota_scelta.togli_pacchetto (riga 11): via pronto.txt e manifest.txt, in silenzio. Con un aggiornamento
 * aperto non fa niente (R8). */
void dwo_pacchetto_togli(void);
/* C'è una versione precedente a cui tornare? Il suo nome, "" se non c'è, e se il ritorno finisce con un riavvio
 * (dw_oi_riavvio_dopo_ritorno). perde: quella versione non sa leggere i dati cifrati (dw_oi_ritorno_perde), si registra e si
 * accede di nuovo. I puntatori possono essere NULL. Legge il giornale. */
bool dwo_precedente(char *versione, size_t cap, bool *riavvio, bool *perde);
/* Schermate G, N e I2 (T6 6.2), decise qui rileggendo lo stato. G e N: apre subito la finestra di dwo_ganci.finestra, che
 * dopo "Più tardi" non tornerebbe fino all'avvio dopo; con Apri il passaggio lo fa dwo_passo_menu appena Dreamware è
 * libero, con Togli si butta il giornale adesso. I2: fra 5 s dwo_passo_menu rifà il giro dell'avvio, che chiude il
 * giornale (con il suo messaggio) o dice "Scheda di memoria piena"; intanto la schermata è I. Negli altri stati niente. */
void dwo_continua(void);

/* ---- installazione ---- */
/* Com'è finita una dwo_installa o una dwo_ripristina (T6 6.1) */
typedef enum {
	DWO_PRONTA = 0,   /* dwo_passa adesso */
	DWO_RIMANDATA,    /* "Più tardi" nell'avviso delicato: niente da dire, il pacchetto resta pronto */
	DWO_NON_ADESSO,   /* Dreamware occupato, batteria, plugin d'avvio, spazio, lettura, memoria...: niente di toccato, il
	                   * pacchetto resta pronto. Anche ogni no di dwo_ripristina e di dwo_condizioni */
	DWO_NON_RIUSCITA, /* preparazione fallita a metà: Dreamware com'era, ma al pacchetto può mancare qualche file (allora
	                   * pronto.txt non c'è più) */
	DWO_RISCARICA,    /* pacchetto rovinato, rifiutato o che manca: tolti pronto.txt e manifest.txt (un manifest.txt senza
	                   * pronto.txt resta: è un download a metà). X "Scarica di nuovo" riparte dalla ricerca */
	DWO_A_MANO,       /* formato dei dati più basso, serie minima, manifesto con regole nuove, versione.txt che non torna, un
	                   * programma che non comincia con SCE: scarico/ svuotata, serve il VPK */
} dwo_tipo;

typedef struct {
	dwo_tipo tipo;
	dw_ota_avviso avviso;     /* la finestra da mostrare (ott_avviso); DW_OTA_AV_NESSUNO con PRONTA e RIMANDATA,
	                           * DW_OTA_AV_REINSTALLA ha i testi della schermata L */
	uint64_t servono, liberi; /* byte su ux0, solo con DW_OTA_AV_SPAZIO */
} dwo_esito;
/* L'esito dell'ultima dwo_installa, dwo_ripristina o dwo_condizioni; vale fino alla prossima. */
const dwo_esito *dwo_esito_ultimo(void);

/* "Installa ora", dal ciclo del menu: condizioni, verifica, piano, spazio, avviso delicato, copie, PREPARATO e metà
 * aggiorna (1-3 s, sincrona). true = pronto: chi chiama fa subito dwo_passa(DW_OI_MODO_INSTALLA, NESSUNA). false = non
 * si è fatto niente o tutto è stato rimesso com'era. perche (può essere NULL) = la frase breve in italiano per
 * "otaprova installa", vuota se ha detto di no l'utente: la pagina usa dwo_esito_ultimo. */
bool dwo_installa(char *perche, size_t cap);
/* "Torna alla P": controlla che ci sia una versione precedente; true = chi chiama fa subito
 * dwo_passa(DW_OI_MODO_RIPRISTINA, DW_OI_CAUSA_MANO). perche come sopra. */
bool dwo_ripristina(char *perche, size_t cap);
/* Le condizioni di dwo_installa prima di scaricare, per non farlo per niente: nessun aggiornamento aperto (R8), Dreamware
 * Aggiornamento installata e chiusa, plugin d'avvio, batteria, e serve byte liberi (dwo_rete_esito.spazio; 0 = non si
 * guarda). Non guarda il Wi-Fi né dwo_ganci.occupato. false = perché no in dwo_esito_ultimo. Al massimo mezzo secondo. */
bool dwo_condizioni(uint64_t serve);

/* Passaggio a Dreamware Aggiornamento: richiesta.txt e segno riletti (R1), chiusura, un'immagine sullo schermo
 * (dwi_fondo; all'avvio c'è già) e due lanci con 0xFFFFF a 10 ms (dwi_apri_app, che dice anche perché), uscita. Se le
 * scritture non riescono le toglie e torna false con Dreamware ancora aperto (il messaggio lo dà dwo_passo_menu); se i
 * due lanci sono rifiutati tutti e due toglie richiesta e segno ed esce (dwboot riapre Dreamware; all'avvio, prima del
 * menu, torna false). Con un lancio accettato non torna. Senza DRMW00002 (tolta dalla LiveArea) non
 * scrive e non chiude niente: torna false e il messaggio è "Reinstalla Dreamware Update". */
bool dwo_passa(dw_oi_modo modo, dw_oi_causa causa);

/* R8: scaricamento, cartella scarico/, stato della verifica e prove si possono toccare? (nessun giornale o OK, e
 * nessun versione.in_prova). Legge il giornale: non chiamarla a ogni fotogramma. */
bool dwo_scarico_libero(void);

#if DW_BUILD_SVILUPPO
/* ---- prove (solo sviluppo, otaprova.c) ---- */
/* Cosa aggiungono le prove a dwo_installa; NULL = niente. */
typedef struct {
	bool forza; /* anche con un dwboot più vecchio di DW_OI_DWBOOT_MINIMO */
	/* dopo il piano: se c'è lo mostra e dwo_installa si ferma lì, senza toccare niente */
	void (*solo_elenco)(dw_oi_fs *fs, const dw_oi_cartelle *c, const dw_oi_giornale *g);
	void (*prima_del_piano)(void); /* pacchetto verificato, piano ancora da fare */
	dwi_gancio_op su_op;           /* dopo ogni operazione della preparazione (op->k parte da 1) */
	void (*pronta)(void);          /* preparazione riuscita, prima del passaggio */
} dwo_prove;
void dwo_prova_imposta(const dwo_prove *p);
/* Il giornale è stato tolto dal PC ("ota-pulisci"): niente più in sospeso. */
void dwo_prova_dimentica(void);
#endif

#endif
