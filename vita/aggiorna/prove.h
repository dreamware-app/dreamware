/* SPDX-License-Identifier: AGPL-3.0-or-later
 * Dreamware Aggiornamento (DRMW00002) — prove della strada B, SOLO SVILUPPO: prove.c si compila solo con
 * DW_SVILUPPO=ON, e main.c lo usa solo dentro "#if DW_AGG_SVILUPPO". Sono la 2d (file di prova nella cartella di
 * Dreamware chiuso), la 5 (protezioni durante l'aggiornamento), lo stub del ripristino (prova 4) e la misura M1.
 *
 * I file nella cartella di prova (esito, eventi, coda di dwboot.log, schermata) si scrivono solo quando a chiederlo è
 * un comando del PC ("otaprova seconda ..." o "shot"), mai in un lavoro vero né nel menu di emergenza.
 */
#ifndef DW_AGGIORNA_PROVE_H
#define DW_AGGIORNA_PROVE_H

#if !(defined(DW_AGG_SVILUPPO) && DW_AGG_SVILUPPO)
#error "prove.h: solo nella build di sviluppo"
#endif

#include <stdbool.h>
#include <stdint.h>

/* com'è partita l'app (per l'esito della prova) */
typedef struct {
	int argc;
	char **argv;
	uint64_t t1, rtc1; /* sys_us e rtc_us all'inizio di main */
	int guardiano;     /* codice dell'avvio del guardiano: negativo = non c'è, niente prova */
} agg_avvio;

/* C'è la richiesta di una prova ("otaprova seconda ...")? Solo se non ce n'è una vera. */
bool agg_prova_chiesta(void);
/* La prova intera: legge e toglie la richiesta, scrive l'esito, la fa, poi Dreamware riaperto o riavvio. Con una
 * richiesta vecchia o sconosciuta: "Nessuna richiesta" e Dreamware riaperto dopo 10 s (X: subito). */
void agg_prova(const agg_avvio *a) __attribute__((noreturn));
/* Dal guardiano, prima di chiudere l'app: una riga negli eventi e nell'esito, solo se è in corso una prova. */
void agg_prova_guardiano(const char *testo);

/* Percorsi delle prove, in più di quelli di ag_percorsi.h: lettura, oppure scrittura, cancellazione e rinomina
 * (otaprova_guardia.h e otaprova_tappa4.h). */
bool agg_percorso_ok(const char *p, bool scrive);

/* "shot" dal PC: la schermata attuale nella cartella di prova. con_percorso: il comando aveva un percorso (non vale). */
void agg_schermata(bool con_percorso);

/* "otaprova agg-guasto serie=N avvio=esci": questa app, se è della serie N, esce appena parte, senza leggere richieste e
 * senza riaprire niente. */
void agg_guasto(uint32_t serie);

#endif
