/* SPDX-License-Identifier: AGPL-3.0-or-later
 * Dreamware — comandi "otaprova" dal PC (SOLO SVILUPPO): le prove della sezione 7 di
 * research_notes/Aggiornamenti OTA (file nella cartella dell'app, secondo programma nello
 * stesso titolo, dwboot, blocchi, velocità di SHA-256 ed ECDSA, firma di prova, copia
 * interrotta, VPK a mano) e, solo nella build di sviluppo, quelle della tappa 2 (manifesto firmato
 * con il codice del core, vettori del PC, maiuscole nei nomi) e della tappa 3 ("scarica": manifesto e
 * file cambiati da una Release di prova). Tutto lavora in una cartella di prova a parte e su nomi
 * "otaprova*" (vita/otaprova/otaprova_comune.h); niente tocca i file veri di Dreamware, tranne i tre
 * segni, lo stato della verifica e la cartella di scarico in ux0:data/dreamware-ota (i file installati
 * delle app si leggono soltanto). Dalla tappa 4, solo nella build di sviluppo, "installa" e "ripristina"
 * chiamano il codice vero (ota_installa.h) con le interruzioni e i guasti di otaprova_tappa4.h.
 *
 * Nella build pubblica otaprova.c non si compila: in fondo ci sono le risposte "niente" per le cinque funzioni che il codice
 * vero chiama (DW_STRUMENTI = 0, vita/CMakeLists.txt).
 *
 * Solo dal menu (mai in gioco). aiuto, stato e ferma rispondono subito; "lancia" lo fa
 * main.c (chiude il client come all'uscita e passa ad app0:otaprova.self); "seconda" (prove 2d,
 * 5 e 4 della strada B) lo fa main.c con gli aiuti dwota_seconda_* (richiesta, segno
 * aggiornamento.in_corso, chiusura come all'uscita, apertura di Dreamware Aggiornamento,
 * DRMW00002); gli altri sottocomandi (anche "seconda-esito" e "crashavvio") girano in un thread a
 * parte (core 0, priorità bassa), uno alla volta, e scrivono "# fatto" alla fine. Una partita che
 * parte ferma la prova in corso (dwota_stop_for_game). All'avvio, dopo dwo_avvio (che toglie i segni
 * rimasti), dwota_start_checks fa i crash voluti della prova 4, solo con il suo contatore, il segno
 * versione.in_prova e nessun giornale di un aggiornamento vero.
 *
 * "otaprova diario" (diario_rete.h) accende il diario di rete su file: tre thread suoi, fuori dalle prove e mai in partita.
 *
 * R8 (tappa 4): con un aggiornamento aperto (giornale in una fase diversa da OK, o versione.in_prova) sono
 * rifiutati "scarica", "manifesto salva=1" e "seconda"; con un giornale qualsiasi "crashavvio".
 */
#ifndef DW_VITA_CLIENT_OTAPROVA_H
#define DW_VITA_CLIENT_OTAPROVA_H

#include "devlink.h"         /* DW_STRUMENTI */
#include "dw/ota_installa.h" /* dw_oi_modo, dw_oi_causa */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#if DW_STRUMENTI
/* All'avvio, dopo la riga "Dreamware <versione>": salva il tempo di main e, solo se ci sono
 * argomenti (argc > 1), riconosce il ritorno dal programma di prova. Senza argomenti (il
 * caso normale) non fa altro. */
void dwota_on_start(int argc, char *argv[], uint64_t t_main_us, const char *app_version);
/* Dopo uig_init riuscito: fa qualcosa solo dopo un ritorno dal programma di prova. */
void dwota_on_ui_ready(void);
/* "otaprova ..." tranne "lancia". true = "# fatto" lo scrive il thread della prova. */
bool dwota_command(const char *cmd);
bool dwota_busy(void);
/* In cima a play(): senza una prova in corso è la lettura di una variabile; con una prova
 * in corso la ferma e aspetta che il thread finisca (al massimo 2 s). false = la prova gira
 * ancora: la partita non deve partire (mai una prova durante il gioco). */
bool dwota_stop_for_game(void);
/* lancia: controlla modo e numeri, prepara la cartella di prova e il file degli argomenti,
 * riempie argv (stringhe statiche di otaprova.c, valide fino al LoadExec; senza t0).
 * Ritorna il numero di argomenti o -1 (motivo nel registro). */
int dwota_launch_prepare(const char *args, char *argv[], int max, uint64_t t0a_us);
/* "t0=<µs>" in un buffer statico. */
const char *dwota_launch_t0(uint64_t t0_us);
/* LoadExec è tornato con un errore: aggiunge "errore_lancio=0x..,0x.." al file dell'esito,
 * con sync. Dopo un LoadExec riuscito non si scrive niente subito (la scrittura cadrebbe nel
 * tempo misurato client -> programma di prova). */
void dwota_launch_failed(int r1, int r2);
/* LoadExec è tornato senza errore ma dopo 5 s il processo c'è ancora: "errore_lancio=0x..,0x.."
 * e "lancio_tornato=1" in una sola scrittura. */
void dwota_launch_returned(int r1, int r2);

/* ---- strada B, prove 2d, 5 e 4: Dreamware Aggiornamento (DRMW00002) ---- */
/* "otaprova seconda <modo>" (thread principale, nessuna prova in corso): controlla modo e opzioni,
 * DRMW00002 installata e almeno dwboot 11 (DW_DWBOOT_MINIMO) nel registro (o forza=1), poi scrive la
 * richiesta e il segno aggiornamento.in_corso. 0 = pronto (flag e attesa del lancio in *flag e *attesa); -1 = rifiutato
 * (motivo nel registro; niente è stato toccato o è stato tolto). */
int dwota_seconda_prepare(const char *args, uint64_t t0a_us, int *flag, int *attesa);
/* Subito prima del lancio: il file del lancio da capo (tlancio, flag, lancio=in_corso), con sync. Se
 * il sistema chiude il client al lancio è l'unico segno rimasto. */
void dwota_seconda_before_launch(uint64_t t_us, int flag);
/* Dopo il lancio: codici e tritorno nel file del lancio (una scrittura). Se tutti e due i lanci sono
 * falliti toglie richiesta e segno (dwboot riapre Dreamware come oggi). true = un lancio riuscito. */
bool dwota_seconda_after_launch(int r1, int r2, bool tried2);
/* Con attesa > 0, se dopo l'attesa il client c'è ancora: "ancora_vivo=1 dopo N ms" e
 * "seconda_vista=0x.." (le due app convivono?) in una scrittura. */
void dwota_seconda_alive(int waited_ms);
/* All'avvio, dopo dwo_avvio e prima di dati, interfaccia e rete: con il contatore della prova 4 e il segno
 * versione.in_prova (e senza L tenuto) scala il contatore e fa un crash voluto dopo 4 s. Con il giornale
 * di un aggiornamento vero toglie solo il contatore: il segno è suo. Nel caso normale è un'apertura che
 * fallisce subito. */
void dwota_start_checks(void);
/* C'è il contatore della prova 4: un versione.in_prova senza giornale è suo, dwo_avvio non lo toglie. */
bool dwota_tieni_in_prova(void);

/* ---- tappa 4: installazione vera con interruzioni e guasti (otaprova_tappa4.h) ---- */
/* "otaprova installa ..." (indietro = false) e "otaprova ripristina ..." (true), dal thread principale: legge le
 * opzioni, chiama dwo_installa o dwo_ripristina. true = preparato: chi chiama fa dwo_passa(*modo, *causa). false =
 * rifiutato, o solo l'elenco: in perche la frase per lo schermo ("" = niente da dire), i dettagli nel registro. */
bool dwota_installa(const char *args, bool indietro, dw_oi_modo *modo, dw_oi_causa *causa, char *perche, size_t cap);
/* dwo_passa è tornata: nessun passaggio, le opzioni per DRMW00002 non devono valere per un altro. */
void dwota_installa_fermata(void);

/* "otaprova guasto serie=N modo=...": la versione di serie N si rompe apposta. Da chiamare prima di dwo_avvio, subito
 * dopo, fra dwps.pending e il caricamento di dwps, e a ogni giro del menu (menu_us: da quanto è aperto). L premuto nei
 * 4 s prima del guasto lo toglie. */
typedef enum { DWOTA_PRIMA = 0, DWOTA_DOPO, DWOTA_DWPS, DWOTA_MENU } dwota_punto;
void dwota_guasto(dwota_punto punto, uint64_t menu_us);

#else /* build pubblica: nessuna prova, mai */
static inline void dwota_on_start(int argc, char *argv[], uint64_t t_main_us, const char *app_version)
{
	(void)argc, (void)argv, (void)t_main_us, (void)app_version;
}
static inline void dwota_on_ui_ready(void) {}
static inline bool dwota_busy(void) { return false; }
static inline void dwota_start_checks(void) {}
static inline bool dwota_tieni_in_prova(void) { return false; }
#endif

#endif
