/* SPDX-License-Identifier: AGPL-3.0-or-later
 * Dreamware — prova da banco del decoder asincrono (comando di sviluppo
 * "asynctest"). Riproduce la registrazione snap (ux0:data/dreamware/snap.h264 e
 * snap.idx, fatta con l'app di prova: "video 10 snap") alla cadenza di 59,94 Hz
 * attraverso il decoder, con il metodo asincrono (Nongameapp: invio e ritiro
 * separati) o con quello sincrono di oggi, e misura per ogni AU quanto tarda la
 * sua immagine. Non tocca il percorso del gioco; SetConfig e low-delay restano
 * attivi fino al riavvio dell'app: dopo la prova va riavviata prima di giocare.
 */
#ifndef DW_CLIENT_ASYNCTEST_H
#define DW_CLIENT_ASYNCTEST_H

typedef struct {
	int mode;   /* 1 = asincrono (Nongameapp), 0 = sincrono (sceAvcdecDecode) */
	int cfg;    /* 1 = sceVideodecSetConfig(HW_AVCDEC, 2) prima dell'init */
	int ld;     /* modo low-delay (0, 6...), -1 = nessuno */
	int sub;    /* timeout dell'invio (µs, se la taratura lo conferma) */
	int wait;   /* timeout del primo ritiro dopo l'invio */
	int poll;   /* timeout dei ritiri successivi */
	int period; /* µs fra un AU e l'altro (16683 = 59,94 Hz) */
	int cal;    /* 1 = taratura del timeout prima del primo invio */
	int mem;    /* 1 = memoria del decoder in CDRAM, 0 = RAM */
	int n;      /* AU da usare (0 = tutti) */
	int pull;   /* solo sincrono: un AU vuoto dopo ogni AU, come il gioco */
	int save;   /* AU la cui immagine si salva in DATA_DIR/at<save>_<modo>.rgba (0 = nessuna) */
} dwat_opts;

void dwat_defaults(dwat_opts *o);
/* Imposta un'opzione "chiave=valore"; false se la chiave non esiste. */
int dwat_set(dwat_opts *o, const char *key, int value);
void dwat_run(const dwat_opts *o);

#endif
