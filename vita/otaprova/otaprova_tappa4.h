/* SPDX-License-Identifier: AGPL-3.0-or-later
 * Dreamware — prove OTA della tappa 4 (SOLO SVILUPPO, piano_tappa4.md sezioni 16, 18 e 19): file e formato delle
 * opzioni con cui il PC interrompe, rovina o rende guasta un'installazione vera, e i file delle misure M1 e M2.
 * Lo usano il client (vita/client/ota_installa.c e otaprova.c) e Dreamware Aggiornamento (vita/aggiorna); nessuna
 * funzione Sce: si prova anche sul PC (core/tests/test_ota_percorsi.c e test_otaprova_tappa4.c).
 *
 * Sulla PSVITA si include solo dentro "#if DW_BUILD_SVILUPPO" (client, dopo dw_versione.h) o "#if
 * DW_AGG_SVILUPPO" (DRMW00002, definita da vita/CMakeLists.txt): le sue parole non devono finire nella build
 * pubblica, e scripts/build-vita.ps1 -Pubblica lo controlla nei programmi compilati.
 *
 * Tutti i file stanno nella cartella di prova (OTA_DIR) con nomi "otaprova*": la guardia di sviluppo che c'è già
 * (ota_write_ok, ota_seconda_write_ok) li ammette.
 *
 * Come si usano:
 *  - OT4_INSTALLA_OPZIONI: lo scrive il client con "otaprova installa ..." e "otaprova ripristina ..." prima del
 *    passaggio; lo legge chi fa l'operazione (DRMW00002 per interrompi=, il client per interrompi_client=). Chi lo
 *    legge lo toglie subito, così vale una volta sola; con sempre=1 resta (anche per le riprese) finché non lo
 *    toglie il comando seguente o "otaprova ota-pulisci".
 *  - OT4_GUASTO: "otaprova guasto serie=N ..."; vale solo se DW_SERIE è N. L premuto nei 4 s prima del guasto lo toglie. volte=N: si scala
 *    prima di agire, a 0 si toglie; senza volte= vale sempre. modo=dwps (tappa 5) riavvia la PSVITA dopo dwps.pending,
 *    senza caricare dwps: la logica di un caricamento che non torna, senza toccare il kernel.
 *  - OT4_AGG_GUASTO: "otaprova agg-guasto serie=N avvio=esci"; la DRMW00002 di quella serie (versione.txt) esce
 *    appena parte, senza leggere richieste e senza riaprire niente.
 */
#ifndef DW_OTAPROVA_TAPPA4_H
#define DW_OTAPROVA_TAPPA4_H

#if defined(__vita__) && !(defined(DW_BUILD_SVILUPPO) && DW_BUILD_SVILUPPO) && !(defined(DW_AGG_SVILUPPO) && DW_AGG_SVILUPPO)
#error "otaprova_tappa4.h: solo nelle build di sviluppo"
#endif

#include "dwboot_ota.h"
#include "otaprova_comune.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#define OT4_INSTALLA_OPZIONI OTA_DIR "/otaprova_installa.opzioni"
#define OT4_GUASTO OTA_DIR "/otaprova_guasto.txt"
#define OT4_AGG_GUASTO OTA_DIR "/otaprova_agg_guasto.txt"
#define OT4_TESTO_MAX 256 /* byte di ognuno dei tre file */
#define OT4_K_MAX 999u

/* ------------------------------------------------------------ misure M1 e M2 */

/* M1: "otaprova seconda misura4" (DRMW00002 sulla cartella di Dreamware, solo file di prova) */
#define OT4_MODO_MISURA "misura4" /* modo= della richiesta della seconda app */
#define OT4_M1_NEW OTA_DIR "/otaprova_m1.new" /* sorgente delle rinomine */
#define OT4_M1_LICENZE "ux0:app/" DW_DREAMWARE_TITLEID "/licenses/otaprova_m1.txt"
#define OT4_M1_DIR "ux0:app/" DW_DREAMWARE_TITLEID "/otaprova_dir" /* da creare e togliere */
#define OT4_M1_DENTRO OT4_M1_DIR "/otaprova_m1.txt"
/* M2: "otaprova misura-agg" (client sulla cartella di DRMW00002, chiusa) */
#define OT4_M2_NEW OTA_DIR "/otaprova_m2.new"
#define OT4_M2_RADICE "ux0:app/" DW_AGG_TITLEID "/otaprova.new"
#define OT4_M2_LICENZE "ux0:app/" DW_AGG_TITLEID "/licenses/otaprova_m2.txt"

/* Guardia delle misure, oltre a quella di prova: percorsi esatti, scrittura, lettura, rinomina e rimozione. */
static inline bool ot4_m1_ok(const char *p) /* solo DRMW00002, solo con modo=misura4 */
{
	return p && (strcmp(p, OT4_M1_LICENZE) == 0 || strcmp(p, OT4_M1_DENTRO) == 0);
}
static inline bool ot4_m1_cartella_ok(const char *p) { return p && strcmp(p, OT4_M1_DIR) == 0; }
static inline bool ot4_m2_ok(const char *p) /* solo il client, solo con "misura-agg" */
{
	return p && (strcmp(p, OT4_M2_RADICE) == 0 || strcmp(p, OT4_M2_LICENZE) == 0);
}

/* ------------------------------------------------------------ parole */

/* Parole "chiave=valore" separate da spazi o da a capo: gli argomenti di un comando e i tre file hanno lo stesso
 * formato. false alla fine (o *male = true se una parola non è così o è troppo lunga). */
typedef struct {
	const char *p;
	char k[24], v[24];
	bool male;
} ot4_parole;

static inline bool ot4_parola(ot4_parole *w)
{
	const char *p = w->p;
	while (p && (*p == ' ' || *p == '\n' || *p == '\r'))
		p++;
	if (!p || !*p)
		return false;
	size_t n = strcspn(p, " \r\n");
	const char *u = (const char *)memchr(p, '=', n);
	w->p = p + n;
	if (!u || u == p || (size_t)(u - p) >= sizeof(w->k) || (size_t)(p + n - u) > sizeof(w->v)) {
		w->male = true;
		return false;
	}
	memcpy(w->k, p, (size_t)(u - p));
	w->k[u - p] = '\0';
	size_t l = (size_t)(p + n - u) - 1;
	memcpy(w->v, u + 1, l);
	w->v[l] = '\0';
	return true;
}

/* numero decimale min..max (al massimo 9 cifre) */
static inline bool ot4_numero(const char *v, unsigned min, unsigned max, unsigned *out)
{
	unsigned n = 0;
	size_t l = strlen(v);
	if (l == 0 || l > 9)
		return false;
	for (size_t i = 0; i < l; i++) {
		if (v[i] < '0' || v[i] > '9')
			return false;
		n = n * 10u + (unsigned)(v[i] - '0');
	}
	if (n < min || n > max)
		return false;
	*out = n;
	return true;
}

static inline int ot4_scelta(const char *v, const char *const *elenco, int n)
{
	for (int i = 0; i < n; i++)
		if (strcmp(v, elenco[i]) == 0)
			return i;
	return -1;
}

static inline bool ot4_bit(const char *v, bool *out)
{
	unsigned n;
	if (!ot4_numero(v, 0, 1, &n))
		return false;
	*out = n == 1;
	return true;
}

/* ------------------------------------------------------------ installa e ripristina */

/* come si interrompe dopo l'operazione K (op->k del motore) */
typedef enum {
	OT4_ESCI = 0, /* sceKernelExitProcess senza pulizia */
	OT4_CRASH,    /* crash voluto (messaggio di Sony) */
	OT4_RIAVVIA,  /* riavvio senza pulizia */
	OT4_ATTENDI,  /* ferma, con il tick: "PROVA: spegni ora tenendo premuto il tasto di accensione" */
	OT4_STANDBY,  /* ferma finché non passa uno standby, poi continua */
} ot4_modo;
static const char *const OT4_MODI[] = {"esci", "crash", "riavvia", "attendi", "standby"};
#define OT4_N_MODI 5

/* Cosa si rovina (un byte, lo cambia il client con le opzioni in memoria):
 *  - scarico: un file di scarico/dreamware prima di dw_oi_piano, con pronto.txt già scritto: deve rifiutare il
 *    client, senza toccare nessun file delle app (prova G3a);
 *  - firma, manifesto, pronto: quel file di scarico/ dopo dw_oi_prepara riuscita, subito prima del passaggio: deve
 *    rifiutare DRMW00002, con il giornale in ANNULLATO (prova G3b). */
typedef enum { OT4_ALTERA_NIENTE = 0, OT4_ALTERA_SCARICO, OT4_ALTERA_FIRMA, OT4_ALTERA_MANIFESTO, OT4_ALTERA_PRONTO } ot4_altera;
static const char *const OT4_ALTERE[] = {"niente", "scarico", "firma", "manifesto", "pronto"};
#define OT4_N_ALTERE 5

typedef struct {
	unsigned interrompi;        /* DRMW00002: dopo l'operazione K, 0 = mai */
	unsigned interrompi_client; /* client (copie e metà aggiorna), 0 = mai */
	ot4_modo modo;
	bool sempre;                /* vale anche per le riprese */
	ot4_altera altera;
	bool elenco;                /* stampa le operazioni numerate e non installa */
	bool forza;                 /* anche con un dwboot più vecchio di DW_OI_DWBOOT_MINIMO */
} ot4_opzioni;

/* Opzioni dalle parole (argomenti di "installa" o "ripristina", o il file). Con file=true serve "fine=1" (file
 * intero). false = qualcosa non torna (*o non vale). */
static inline bool ot4_opzioni_leggi(const char *testo, bool file, ot4_opzioni *o)
{
	ot4_parole w = {testo, "", "", false};
	bool fine = false, modo = false;
	memset(o, 0, sizeof(*o));
	while (ot4_parola(&w)) {
		bool ok;
		int s;
		if (strcmp(w.k, "interrompi") == 0) {
			ok = ot4_numero(w.v, 0, OT4_K_MAX, &o->interrompi);
		} else if (strcmp(w.k, "interrompi_client") == 0) {
			ok = ot4_numero(w.v, 0, OT4_K_MAX, &o->interrompi_client);
		} else if (strcmp(w.k, "modo") == 0) {
			s = ot4_scelta(w.v, OT4_MODI, OT4_N_MODI);
			ok = modo = s >= 0;
			o->modo = ok ? (ot4_modo)s : OT4_ESCI;
		} else if (strcmp(w.k, "sempre") == 0) {
			ok = ot4_bit(w.v, &o->sempre);
		} else if (strcmp(w.k, "altera") == 0) {
			s = ot4_scelta(w.v, OT4_ALTERE, OT4_N_ALTERE);
			ok = s >= 0;
			o->altera = ok ? (ot4_altera)s : OT4_ALTERA_NIENTE;
		} else if (strcmp(w.k, "elenco") == 0) {
			ok = ot4_bit(w.v, &o->elenco);
		} else if (strcmp(w.k, "forza") == 0) {
			ok = ot4_bit(w.v, &o->forza);
		} else {
			ok = file && (strcmp(w.k, "formato") == 0 || strcmp(w.k, "fine") == 0) && strcmp(w.v, "1") == 0;
			fine = fine || strcmp(w.k, "fine") == 0;
		}
		if (!ok)
			return false;
	}
	if (w.male || (file && !fine))
		return false;
	return modo || (!o->interrompi && !o->interrompi_client); /* un punto senza il modo: meglio dirlo */
}

/* Testo di OT4_INSTALLA_OPZIONI: byte senza NUL, 0 se cap non basta. */
static inline size_t ot4_opzioni_testo(const ot4_opzioni *o, char *out, size_t cap)
{
	int n = snprintf(out, cap,
	                 "formato=1\ninterrompi=%u\ninterrompi_client=%u\nmodo=%s\nsempre=%d\naltera=%s\nelenco=%d\nforza=%d\nfine=1\n",
	                 o->interrompi, o->interrompi_client, OT4_MODI[o->modo], o->sempre ? 1 : 0, OT4_ALTERE[o->altera],
	                 o->elenco ? 1 : 0, o->forza ? 1 : 0);
	return n > 0 && (size_t)n < cap ? (size_t)n : 0;
}

/* Interrompere dopo questa operazione? (da chiamare nel gancio di dwi_aggancio, anche nella zona critica) */
static inline bool ot4_interrompi(const ot4_opzioni *o, bool client, unsigned k)
{
	unsigned dopo = client ? o->interrompi_client : o->interrompi;
	return dopo > 0 && k == dopo;
}

/* ------------------------------------------------------------ guasti della versione nuova */

typedef enum {
	OT4_G_PRIMA = 0, /* crash prima di dwo_avvio (lo vede solo dwboot) */
	OT4_G_AVVIO,     /* crash dopo dwo_avvio */
	OT4_G_TARDI,     /* crash dopo "secondi" di menu */
	OT4_G_ESCI,      /* uscita dopo dwo_avvio */
	OT4_G_BLOCCO,    /* ciclo fermo dopo dwo_avvio */
	OT4_G_DWPS,      /* riavvio fra la scrittura di dwps.pending e il caricamento di dwps */
} ot4_guasto_modo;
static const char *const OT4_GUASTI[] = {"prima", "avvio", "tardi", "esci", "blocco", "dwps"};
#define OT4_N_GUASTI 6

typedef struct {
	unsigned serie;       /* vale solo per questa serie compilata */
	ot4_guasto_modo modo;
	unsigned secondi;     /* OT4_G_TARDI: 1..600 */
	unsigned volte;       /* quante volte ancora, 0 = sempre */
} ot4_guasto;

/* "serie=N modo=prima|avvio|esci|blocco|dwps|tardi [secondi=S] [volte=N]"; anche "modo=tardi=S" e "tardi=S". */
static inline bool ot4_guasto_leggi(const char *testo, bool file, ot4_guasto *g)
{
	ot4_parole w = {testo, "", "", false};
	bool fine = false, modo = false;
	memset(g, 0, sizeof(*g));
	while (ot4_parola(&w)) {
		bool ok;
		const char *tardi = strcmp(w.k, "tardi") == 0                                     ? w.v
		                    : strcmp(w.k, "modo") == 0 && strncmp(w.v, "tardi=", 6) == 0 ? w.v + 6
		                                                                                  : NULL;
		if (tardi) {
			ok = modo = ot4_numero(tardi, 1, 600, &g->secondi);
			g->modo = OT4_G_TARDI;
		} else if (strcmp(w.k, "serie") == 0) {
			ok = ot4_numero(w.v, 1, 999999999u, &g->serie);
		} else if (strcmp(w.k, "modo") == 0) {
			int s = ot4_scelta(w.v, OT4_GUASTI, OT4_N_GUASTI);
			ok = modo = s >= 0;
			g->modo = ok ? (ot4_guasto_modo)s : OT4_G_PRIMA;
		} else if (strcmp(w.k, "secondi") == 0) {
			ok = ot4_numero(w.v, 0, 600, &g->secondi);
		} else if (strcmp(w.k, "volte") == 0) {
			ok = ot4_numero(w.v, 0, 99, &g->volte);
		} else {
			ok = file && (strcmp(w.k, "formato") == 0 || strcmp(w.k, "fine") == 0) && strcmp(w.v, "1") == 0;
			fine = fine || strcmp(w.k, "fine") == 0;
		}
		if (!ok)
			return false;
	}
	return !w.male && (!file || fine) && modo && g->serie > 0 && (g->modo != OT4_G_TARDI || g->secondi > 0);
}

static inline size_t ot4_guasto_testo(const ot4_guasto *g, char *out, size_t cap)
{
	int n = snprintf(out, cap, "formato=1\nserie=%u\nmodo=%s\nsecondi=%u\nvolte=%u\nfine=1\n", g->serie,
	                 OT4_GUASTI[g->modo], g->secondi, g->volte);
	return n > 0 && (size_t)n < cap ? (size_t)n : 0;
}

/* "serie=N avvio=esci": la serie, 0 se non è così. */
static inline unsigned ot4_agg_guasto_leggi(const char *testo, bool file)
{
	ot4_parole w = {testo, "", "", false};
	bool fine = false, esci = false;
	unsigned serie = 0;
	while (ot4_parola(&w)) {
		bool ok;
		if (strcmp(w.k, "serie") == 0) {
			ok = ot4_numero(w.v, 1, 999999999u, &serie);
		} else if (strcmp(w.k, "avvio") == 0) {
			ok = esci = strcmp(w.v, "esci") == 0;
		} else {
			ok = file && (strcmp(w.k, "formato") == 0 || strcmp(w.k, "fine") == 0) && strcmp(w.v, "1") == 0;
			fine = fine || strcmp(w.k, "fine") == 0;
		}
		if (!ok)
			return 0;
	}
	return !w.male && (!file || fine) && esci ? serie : 0;
}

static inline size_t ot4_agg_guasto_testo(unsigned serie, char *out, size_t cap)
{
	int n = snprintf(out, cap, "formato=1\nserie=%u\navvio=esci\nfine=1\n", serie);
	return n > 0 && (size_t)n < cap ? (size_t)n : 0;
}

#endif
