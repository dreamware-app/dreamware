/* SPDX-License-Identifier: AGPL-3.0-or-later
 * Dreamware — testi delle finestre sui dati salvati (vita/common/segreti.h), in italiano e in inglese come ota_testi.h, di cui usa
 * finestra e lingue. Niente Sce: si prova anche sul PC (core/tests/test_segreti_testi.c).
 *
 * I testi non dicono mai una causa che Dreamware non conosce, e "Togli i dati" sta sempre sul triangolo: il secondo pulsante vale
 * anche per lo standby e per la schermata di blocco.
 */
#ifndef DW_VITA_SEGRETI_TESTI_H
#define DW_VITA_SEGRETI_TESTI_H

#include "ota_testi.h"
#include "segreti.h"

enum {
	SGT_F_NON_ADESSO_PS5,
	SGT_F_NON_ADESSO_PSN,
	SGT_F_PIU_NUOVO,
	SGT_F_ALTRA_PSVITA,
	SGT_F_PS5_ROVINATA,
	SGT_F_PSN_ROVINATO,
	SGT_F_PSN_DA_RIFARE, /* la chiave nella memoria interna non c'è più */
	SGT_F_TOGLI,         /* seconda conferma di "Togli i dati" */
	SGT_F_CANCELLA,
	SGT_F_CANCELLATI,
	SGT_F_NON_TUTTI,
	SGT_F_N
};

typedef struct {
	const char *titolo, *riga1, *riga2, *x, *o, *triangolo; /* o NULL = un pulsante solo */
} sgt_finestra_testi;

static const sgt_finestra_testi SGT_FINESTRE[SGT_F_N][OTT_LINGUE] = {
	[SGT_F_NON_ADESSO_PS5] =
	    {{"Dati salvati non aperti", "Adesso non riesco a leggerli. Non ho toccato niente.",
	      "Riavvia la PSVITA: di solito basta.", "Ho capito", NULL, NULL},
	     {"Saved data not opened", "I can't read it right now. Nothing was changed.",
	      "Restart the PSVITA: that usually fixes it.", "OK", NULL, NULL}},
	[SGT_F_NON_ADESSO_PSN] =
	    {{"Accesso PSN non aperto", "Adesso non riesco a leggerlo. Non ho toccato niente.",
	      "Riavvia la PSVITA. Se non basta: Console > Account PSN.", "Ho capito", NULL, NULL},
	     {"PSN sign-in not opened", "I can't read it right now. Nothing was changed.",
	      "Restart the PSVITA. If that fails: Console > PSN account.", "OK", NULL, NULL}},
	[SGT_F_PIU_NUOVO] =
	    {{"Dati di una versione più nuova", "Li ha salvati una versione più nuova di Dreamware.",
	      "Aggiorna Dreamware e tornano. Non ho toccato niente.", "Ho capito", NULL, NULL},
	     {"Data from a newer version", "It was saved by a newer version of Dreamware.",
	      "Update Dreamware to get it back. Nothing was changed.", "OK", NULL, NULL}},
	[SGT_F_ALTRA_PSVITA] =
	    {{"Dati salvati che qui non si aprono", "Li ha salvati un'altra PSVITA, o questa prima di un ripristino.",
	      "Per giocare da qui registra la PS5. Quei dati restano.", "Ho capito", "Chiudi", "Togli i dati"},
	     {"Saved data that won't open here", "It was saved by another PSVITA, or by this one before a reset.",
	      "To play from here, register your PS5. That data stays.", "OK", "Close", "Remove data"}},
	[SGT_F_PS5_ROVINATA] =
	    {{"Una registrazione è rovinata", "I dati di una PS5 non si leggono più.",
	      "Con la PS5 accesa in casa, registrala di nuovo da Console.", "Ho capito", "Chiudi", "Togli i dati"},
	     {"A registration is damaged", "The data of one PS5 can't be read any more.",
	      "With the PS5 on at home, register it again from Console.", "OK", "Close", "Remove data"}},
	[SGT_F_PSN_ROVINATO] =
	    {{"Accesso PSN rovinato", "L'accesso salvato non si legge più.",
	      "Rifallo con il telefono. In casa si gioca come prima.", "Rifai l'accesso", "Più tardi", "Togli i dati"},
	     {"PSN sign-in damaged", "The saved sign-in can't be read any more.",
	      "Sign in again with your phone. Playing at home still works.", "Sign in again", "Later", "Remove data"}},
	[SGT_F_PSN_DA_RIFARE] =
	    {{"Accesso PSN da rifare", "L'accesso salvato non si apre più su questa PSVITA.",
	      "Rifallo con il telefono. In casa si gioca come prima.", "Rifai l'accesso", "Più tardi", "Togli i dati"},
	     {"Sign in to PSN again", "The saved sign-in no longer opens on this PSVITA.",
	      "Sign in again with your phone. Playing at home still works.", "Sign in again", "Later", "Remove data"}},
	[SGT_F_TOGLI] = {{"Togliere i dati che non si aprono?", "Gli altri dati restano.", "Non si può annullare.", "Togli", "Annulla", NULL},
	                 {"Remove the data that won't open?", "All other data stays.", "This can't be undone.", "Remove", "Cancel", NULL}},
	[SGT_F_CANCELLA] =
	    {{"Cancellare PS5 e account PSN?", "Toglie le PS5 registrate e l'accesso PSN, poi riavvia la PSVITA.",
	      "Le impostazioni restano. Non si può annullare.", "Cancella", "Annulla", NULL},
	     {"Delete PS5 and PSN account data?", "Removes PS5 consoles and the PSN sign-in, then restarts.",
	      "Your settings stay. This can't be undone.", "Delete", "Cancel", NULL}},
	[SGT_F_CANCELLATI] =
	    {{"Dati cancellati", "Se dai via la PSVITA, toglila anche dalle impostazioni della PS5", "e dai dispositivi del tuo account PSN.",
	      "Riavvia", NULL, NULL},
	     {"Data deleted", "If you're giving the PSVITA away, also remove it from your PS5", "and from your PSN account's devices.",
	      "Restart", NULL, NULL}},
	[SGT_F_NON_TUTTI] =
	    {{"Non ho cancellato tutto", "Qualche file non si è lasciato togliere.", "Dopo il riavvio riprova da Dreamware.", "Riavvia", NULL,
	      NULL},
	     {"Not everything was deleted", "Some files could not be removed.", "After the restart, try again from Dreamware.", "Restart",
	      NULL, NULL}},
};

static inline void sgt_finestra(ott_finestra *f, int lingua, int quale)
{
	const sgt_finestra_testi *t = &SGT_FINESTRE[quale][lingua];
	memset(f, 0, sizeof(*f));
	snprintf(f->titolo, sizeof(f->titolo), "%s", t->titolo);
	snprintf(f->riga1, sizeof(f->riga1), "%s", t->riga1);
	snprintf(f->riga2, sizeof(f->riga2), "%s", t->riga2);
	snprintf(f->x, sizeof(f->x), "%s", t->x);
	snprintf(f->o, sizeof(f->o), "%s", t->o ? t->o : "");
	snprintf(f->triangolo, sizeof(f->triangolo), "%s", t->triangolo ? t->triangolo : "");
}

/* La finestra per le registrazioni che non si aprono, dal caso peggiore; -1 = nessuna. Un accesso con la chiave persa fra le PS5 non
 * esiste (ricetta 1): se un giorno capitasse vale "rovinata". */
static inline int sgt_per_ps5(sgr_esito e)
{
	switch (e) {
	case SGR_OK:
	case SGR_MANCA: return -1;
	case SGR_NON_ADESSO: return SGT_F_NON_ADESSO_PS5;
	case SGR_PIU_NUOVO: return SGT_F_PIU_NUOVO;
	case SGR_CHIAVE_PERSA:
	case SGR_ROVINATO: break;
	}
	return SGT_F_PS5_ROVINATA;
}

static inline int sgt_per_psn(sgr_esito e)
{
	switch (e) {
	case SGR_OK:
	case SGR_MANCA: return -1;
	case SGR_NON_ADESSO: return SGT_F_NON_ADESSO_PSN;
	case SGR_PIU_NUOVO: return SGT_F_PIU_NUOVO;
	case SGR_CHIAVE_PERSA: return SGT_F_PSN_DA_RIFARE;
	case SGR_ROVINATO: break;
	}
	return SGT_F_PSN_ROVINATO;
}

/* Parole sole, per la voce del menu e per Console > Account PSN */
enum { SGT_VOCE, SGT_VOCE_SOTTO, SGT_PSN_CHIUSO, SGT_PSN_DA_RIFARE, SGT_RIDOTTA, SGT_CANCELLO, SGT_NON_SCOLLEGATO, SGT_NON_TOLTI, SGT_TOLTI, SGT_N };
static const char *const SGT_TESTI[SGT_N][OTT_LINGUE] = {
	[SGT_VOCE] = {"Cancella i miei dati", "Delete my data"},
	[SGT_VOCE_SOTTO] = {"Toglie le PS5 registrate e l'accesso PSN", "Removes registered PS5 consoles and the PSN sign-in"},
	[SGT_PSN_CHIUSO] = {"Accesso salvato, ma adesso non si apre", "Sign-in saved, but it won't open right now"},
	[SGT_PSN_DA_RIFARE] = {"Accesso da rifare: {X} per rifarlo con il telefono", "Sign in again: {X} to do it with your phone"},
	[SGT_RIDOTTA] = {"Protezione ridotta: se perdi la scheda, esci da tutti i dispositivi.",
	                 "Reduced protection: if you lose the card, sign out of all devices."},
	[SGT_CANCELLO] = {"Cancello i dati", "Deleting the data"},
	[SGT_NON_SCOLLEGATO] = {"Non sono riuscito a scollegarlo: riavvia la PSVITA e riprova", "Couldn't unlink it: restart the PSVITA and try again"},
	[SGT_NON_TOLTI] = {"Non sono riuscito a togliere i dati: riavvia la PSVITA e riprova", "Couldn't remove the data: restart the PSVITA and try again"},
	[SGT_TOLTI] = {"Dati che non si aprivano tolti", "Data that wouldn't open removed"},
};

#endif
