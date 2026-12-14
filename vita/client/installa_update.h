/* SPDX-License-Identifier: AGPL-3.0-or-later
 * Dreamware — Dreamware Update (DRMW00002) installata da Dreamware: dalla 1.2 l'utente installa un file solo, dreamware.vpk.
 * Le finestre sono in main.c (update_prepara), i testi in ota_testi.h (ott_update).
 *
 * La copia. Dentro dreamware.vpk ci sono update/dreamware-update.vpk (l'app intera, con head.bin già pronto e senza
 * compressione) e update/dreamware-update.txt (quanti byte e che SHA-256). Le fa scripts/copia-update.js nella build. Gli
 * aggiornamenti via rete non le toccano: dopo un aggiornamento la copia resta vecchia, e chi viene dalla 1.1 non ce l'ha. Va
 * bene: serve solo se Dreamware Update manca, e poi quella la aggiorna il primo aggiornamento, come sempre.
 *
 * Quando. Solo se ux0:app/DRMW00002/eboot.bin non c'è: un errore di lettura non vuol dire che manca. Mai sopra una che c'è,
 * tranne quella che abbiamo lasciato a metà noi (corrente mancata mentre il sistema la metteva al suo posto): lo dice il
 * segno dei tentativi, e allora si chiede al sistema se l'app esiste.
 *
 * Come. I file si scrivono e si rileggono in una cartella di lavoro, poi li mette a posto il sistema (ScePromoterUtil), come
 * quando installa VitaShell. I moduli del sistema si caricano solo per questo e poi si tolgono. Prima di chiamarli si conta un
 * tentativo: se Dreamware si blocca lì dentro, dopo IUP_PROVE_MAX aperture non ci si prova più. Il conto vale per quella copia e per
 * quell'installazione: chi reinstalla dreamware.vpk riparte da zero.
 *
 * Solo dal thread principale, nel menu, senza un aggiornamento aperto (dwo_scarico_libero) e una volta per apertura. Si prova
 * anche sul PC, con le funzioni Sce finte e i guasti (core/tests/test_installa_update.c).
 */
#ifndef DW_VITA_CLIENT_INSTALLA_UPDATE_H
#define DW_VITA_CLIENT_INSTALLA_UPDATE_H

#include <stdbool.h>

#define IUP_PROVE_MAX 3 /* volte che si chiama il sistema con la stessa copia senza arrivare in fondo */

typedef enum {
	IUP_OK = 0,      /* Dreamware Update c'è */
	IUP_SENZA_COPIA, /* manca, e qui non c'è la copia (Dreamware aggiornata via rete) */
	IUP_BASTA,       /* IUP_PROVE_MAX tentativi non riusciti con questa copia: non si prova più */
	/* da qui in poi si dice all'utente (iup_da_dire); all'apertura dopo si riprova */
	IUP_ROVINATA,    /* la copia non è quella fatta nella build */
	IUP_PIENA,       /* spazio sulla scheda di memoria */
	IUP_SCHEDA,      /* lettura o scrittura non riuscita, o memoria */
	IUP_RIFIUTATA,   /* il sistema non la installa */
	IUP_TEMPO,       /* il sistema non risponde: può darsi che stia ancora lavorando, fino all'uscita non si tocca più niente */
	IUP_ESITI
} iup_esito;

/* C'è qualcosa da fare? Di solito due sceIoGetstat e no. */
bool iup_serve(void);
/* Installa. giro: un fotogramma dell'attesa, chiamato fra un file e l'altro e mentre il sistema lavora; con un esito che non si
 * dice all'utente può non essere chiamato mai. */
iup_esito iup_installa(void (*giro)(void *ctx), void *ctx);
static inline bool iup_da_dire(iup_esito e) { return e >= IUP_ROVINATA; }
/* Il sistema non ha risposto (IUP_TEMPO) e può star ancora scrivendo: fino all'uscita niente riavvii proposti da soli. */
bool iup_in_volo(void);
#if DW_STRUMENTI
void iup_chiedi(const char *titolo); /* "appcheck TITOLO" dal PC: il codice del sistema, per APP_MANCA */
#endif

#endif
