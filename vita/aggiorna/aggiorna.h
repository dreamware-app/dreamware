/* SPDX-License-Identifier: AGPL-3.0-or-later
 * Dreamware Aggiornamento (DRMW00002) — aiuti di main.c usati dall'installazione (installa.c), dal menu di
 * emergenza (menu.c) e dalle prove (prove.c, SOLO SVILUPPO): file con la guardia (ag_*), guardiano, blocchi, attese,
 * orologi e, nella build di sviluppo, rete e comandi del PC.
 *
 * I file si toccano solo da due parti: l'installazione vera da vita/common/ota_installa_vita.c (guardia di
 * ota_percorsi.h), tutto il resto dagli aiuti ag_* di main.c, che controllano il percorso con l'elenco chiuso di
 * ag_percorsi.h. Solo nella build di sviluppo valgono in più i percorsi delle prove (agg_percorso_ok in prove.h).
 */
#ifndef DW_AGGIORNA_H
#define DW_AGGIORNA_H

#include "schermo.h"

#include <psp2/io/stat.h>
#include <psp2/types.h>

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define AG_RIFIUTATO (-1)            /* percorso rifiutato dalla guardia */
#define AG_ASSENTE ((int)0x80010002) /* file che non c'è */

/* cosa si sta facendo, per il registro */
typedef struct {
	const char *modo;  /* "installa", "ripristina", "menu", "nessuno"; nelle prove il loro modo */
	const char *fonte; /* chi lo chiede: "dwboot", "client", "nessuna"; nelle prove "comando" */
	bool blocchi_base; /* blocchi di base presi (tasto PS, menu rapido, menu di spegnimento) */
} ag_stato;

extern ag_stato AG;
extern ags g_schermo;

/* ---- file (solo i percorsi ammessi; AG_RIFIUTATO altrimenti) ---- */
int ag_remove(const char *p);
int ag_stat(const char *p, SceIoStat *st);
/* legge al massimo cap - 1 byte con NUL finale: byte letti o codice d'errore */
int ag_read_small(const char *p, char *out, size_t cap);

/* ---- guardiano ---- */
/* critica = true: il file che si sta sostituendo può mancare dal suo posto finché non arriva false. Il guardiano,
 * se il tempo scade proprio adesso, aspetta fino a 60 s in più prima di chiudere l'app (R5). Se ha già deciso di
 * chiuderla, con true non si torna: il file resta com'è e l'app finisce. */
void ag_zona(bool critica);
#if DW_AGG_SVILUPPO
/* SOLO SVILUPPO, interruzioni "attendi" e "standby": il tempo del lavoro non scorre (il tetto assoluto sì) */
void ag_guardiano_ferma(bool ferma);
/* SOLO SVILUPPO, prova "attendi": s secondi di tempo attivo dall'avvio, senza il tetto assoluto */
void ag_guardiano_lungo(unsigned s);
#endif

/* ---- blocchi di base ---- */
/* Tasto PS, menu rapido e menu di spegnimento. ri e rl: codici di sceShellUtilInitEvents e del blocco; AG.blocchi_base
 * dice se ci sono. */
void ag_blocchi_prendi(int *ri, int *rl);
int ag_blocchi_togli(void);

/* ---- attese, rete e comandi del PC ---- */
/* Da chiamare spesso (ogni 50-100 ms): a ogni chiamata guarda se c'è stato uno standby, così il menu chiude la finestra
 * aperta prima di un altro tasto. Nella build di sviluppo riapre il registro dal PC al risveglio, ogni 500 ms lo avvia
 * appena c'è il Wi-Fi e risponde ai comandi: true = "fine" o "stop" dal PC (l'attesa in corso si chiude prima;
 * un'installazione vera non si ferma). Nella build pubblica niente rete e niente comandi: sempre false. Mai nella zona
 * critica: il comando "shot" scrive sulla scheda. */
bool ag_servizio(void);
/* Attesa di `secondi` con il conto alla rovescia (conto_fmt, con %d) sotto le righe date (al massimo 4); con x_chiude
 * anche X la chiude, e in sviluppo "fine" o "stop" dal PC. */
void ag_attesa_conto(const char *const *righe, int n, int secondi, const char *conto_fmt, bool x_chiude);
/* Fine del registro dal PC, prima di un riavvio o di aprire Dreamware: 200 ms, in tutte e due le build. */
void ag_registro_chiudi(void);
/* Risvegli dallo standby visti da ag_servizio (l'orologio è andato avanti di almeno 1 s più del tempo
 * del processo; conta anche un ritorno dalla LiveArea dopo più di 1 s). */
unsigned ag_risvegli(void);

/* comandi del PC per il menu di emergenza (SOLO SVILUPPO): "menu su", "menu giu", "menu ok",
 * "menu indietro" (come su, giù, X e O) */
enum { AGC_NESSUNO, AGC_SU, AGC_GIU, AGC_OK, AGC_INDIETRO };
#if DW_AGG_SVILUPPO
/* sceNet e sceNetCtl per il registro dal PC: codice di dw_net_init */
int ag_rete_avvia(void);
/* testo dello stato per il comando "stato" */
void ag_stato_testo(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
/* il menu di emergenza è aperto: solo allora ag_servizio accetta i comandi "menu ..." e "batt ..." (e
 * all'apertura e alla chiusura la batteria torna quella vera) */
void ag_menu_attivo(bool on);
/* prossimo comando del PC per il menu (AGC_NESSUNO se non ce n'è), tolto */
int ag_comando_menu(void);
/* batteria finta del menu per le catture (SOLO SVILUPPO): "batt 15", "batt 5", "batt carica 40", "batt" da
 * solo = di nuovo quella vera (agm_batt_comando in menu_logica.h). true = finta, in *pct e *carica; false =
 * quella vera. */
bool ag_batt_finta(int *pct, bool *carica);
#else
/* build pubblica: nessun PC, le stesse chiamate non fanno niente */
static inline void ag_stato_testo(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
static inline void ag_stato_testo(const char *fmt, ...) { (void)fmt; }
static inline void ag_menu_attivo(bool on) { (void)on; }
static inline int ag_comando_menu(void) { return AGC_NESSUNO; }
static inline bool ag_batt_finta(int *pct, bool *carica)
{
	(void)pct;
	(void)carica;
	return false;
}
#endif

/* ---- versione ---- */
/* versione di questa app letta all'avvio dal suo versione.txt (ux0:app/DRMW00002/versione.txt, mai
 * compilata nei byte, specifica OTA tappa 2, 7a): "0.2", oppure "" se non letta (sullo schermo allora
 * solo il nome dell'app) */
const char *ag_versione(void);

/* ---- orologi e formati ---- */
uint64_t sys_us(void);  /* µs dall'accensione, uguale in ogni processo e nella shell */
uint64_t rtc_us(void);  /* orologio: va avanti anche in standby */
uint64_t proc_us(void); /* tempo del processo */
const char *ms1(uint64_t us); /* "1234,5" (ms con un decimale), buffer a rotazione */
void stampabile(char *out, size_t cap, const char *in, size_t max);

#endif
