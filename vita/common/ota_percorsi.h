/* SPDX-License-Identifier: AGPL-3.0-or-later
 * Dreamware — aggiornamenti OTA, tappa 4: nomi dei file, tempi e guardia dei percorsi (codice vero, anche nella
 * build pubblica). Specifica: research_notes/Aggiornamenti OTA/piano_tappa4.md, sezioni 2, 12 e 19.
 *
 * Solo #define e funzioni inline senza funzioni Sce: le usano il client (DRMW00001), Dreamware Aggiornamento
 * (DRMW00002) e i test sul PC (core/tests/test_ota_percorsi.c).
 *
 * Guardia: ogni percorso passa di qui prima di una chiamata a sceIo o dwf_* (lo fa ota_installa_vita.c). Elenco
 * chiuso: percorsi esatti, oppure <cartella>/<nome> con un nome dell'elenco chiuso dei manifesti
 * (dw_ota_nome_ammesso). Mai ux0:data/dreamware (solo la lettura di dwboot.log), sce_sys/, ur0:, app0:, "..",
 * config.txt. La build pubblica ammette solo i nomi del canale stabile (niente otaprova.self).
 * Un'app non scrive mai nella propria cartella: il client tocca solo DRMW00002, DRMW00002 solo DRMW00001.
 *
 * Dalla tappa 6 il client scrive anche lo scaricamento e quello che ricorda (vita/client/ota_rete.c):
 * manifest.txt, manifest.sig, pronto.txt, serie_vista.txt, revocate.txt, ricorda.txt, lingua.txt e i .part di scarico/. Il nome
 * vero di un file scaricato non è scrivibile: nasce solo rinominando il suo .part, dopo dimensione e SHA-256.
 */
#ifndef DW_VITA_OTA_PERCORSI_H
#define DW_VITA_OTA_PERCORSI_H

#include "dwboot_ota.h" /* DW_OTA_DIR, i tre segni, scarico/, titoli delle app (plugins/dwboot) */

#include "dw/ota_installa.h" /* formati, freni (DW_OI_RIPRESE_AVANTI, DW_OI_AVVII_MAX, ...), dw_oi_cartelle */

#include <stdbool.h>
#include <stddef.h>
#include <string.h>

/* ------------------------------------------------------------ nomi (sezione 2) */

#define DW_OI_GIORNALE DW_OTA_DIR "/giornale.txt"
#define DW_OI_RICHIESTA DW_OTA_DIR "/richiesta.txt"
#define DW_OI_PRECEDENTE DW_OTA_DIR "/precedente"
#define DW_OI_PRECEDENTE_NUOVA DW_OTA_DIR "/precedente.nuova"
#define DW_OI_ELENCO DW_OI_PRECEDENTE "/elenco.txt"
#define DW_OI_ELENCO_NUOVO DW_OI_PRECEDENTE_NUOVA "/elenco.txt"
#define DW_OI_LOG DW_OTA_DIR "/ota.log"
#define DW_OI_LOG_1 DW_OI_LOG ".1"
#define DW_OI_RICORDA DW_OTA_DIR "/ricorda.txt" /* quello che ricorda la pagina Aggiornamenti (dw/ota_vista.h) */
#define DW_OI_LINGUA DW_OTA_DIR "/lingua.txt" /* lingua scelta nel menu: la scrive il client, la legge anche l'altra app */
#define DW_OI_APP_DREAMWARE "ux0:app/" DW_DREAMWARE_TITLEID
#define DW_OI_APP_AGGIORNA "ux0:app/" DW_AGG_TITLEID
#define DW_OI_DWBOOT_LOG "ux0:data/dreamware/dwboot.log" /* sola lettura: non è un segreto */

/* percorsi veri per il motore del core */
static inline const dw_oi_cartelle *dw_oi_cartelle_psvita(void)
{
	static const dw_oi_cartelle C = {
		.installata = {[DW_OTA_APP_DREAMWARE] = DW_OI_APP_DREAMWARE, [DW_OTA_APP_AGGIORNA] = DW_OI_APP_AGGIORNA},
		.scarico = DW_OTA_SCARICO,
		.pronto = DW_OTA_PRONTO,
		.precedente = DW_OI_PRECEDENTE,
		.precedente_nuova = DW_OI_PRECEDENTE_NUOVA,
		.elenco = DW_OI_ELENCO,
		.elenco_nuovo = DW_OI_ELENCO_NUOVO,
		.giornale = DW_OI_GIORNALE,
		.in_prova = DW_OTA_IN_PROVA,
	};
	return &C;
}

/* ------------------------------------------------------------ tempi e misure (sezione 19) */

/* i freni contati nel giornale sono in dw/ota_installa.h: DW_OI_RIPRESE_AVANTI, DW_OI_RIPRESE_RIPRISTINO,
 * DW_OI_AVVII_MAX, DW_OI_TENTATIVI_AGG */
#define DW_OI_MESSAGGIO_US 5000000ULL        /* messaggio "aggiornato": in pratica appena tolto il blocco */
#define DW_OI_CONFERMA_US 90000000ULL        /* conferma: menu aperto da tanto, dall'avvio o dall'ultimo risveglio */
#define DW_OI_ATTESA_MIN_US 3000000ULL       /* passaggio automatico all'avvio: età minima del processo */
#define DW_OI_SORVEGLIANZA_ETA_US 2000000ULL /* "sorveglianza attiva" di dwboot scritta da almeno tanto */
#define DW_OI_ATTESA_MAX_US 10000000ULL      /* oltre (età del processo) si passa lo stesso */
#define DW_OI_GUARDIANO_S 300u               /* DRMW00002: tempo attivo massimo di un lavoro */
#define DW_OI_TETTO_S 2000u                  /* DRMW00002: tempo massimo dall'avvio, menu compreso (dwboot ~2400) */
#define DW_OI_MARGINE_MENU_S 360u            /* dal menu: sotto tanto al tetto non si comincia un lavoro */
#define DW_OI_SPAZIO_MARGINE (64ull * 1024u * 1024u) /* spazio libero oltre ai byte delle copie */
#define DW_OI_DWBOOT_MINIMO 15               /* numero di dwboot nel registro di questa accensione */
#define DW_OI_LOG_MAX (128u * 1024u)         /* ota.log, poi ota.log.1 */

_Static_assert(DW_OI_GUARDIANO_S < DW_OI_MARGINE_MENU_S, "il margine del menu deve coprire un lavoro intero");
_Static_assert(DW_OI_TETTO_S < DW_OTA_ATTESA_MAX_SCANS, "DRMW00002 deve finire prima che dwboot smetta di aspettare");

/* ------------------------------------------------------------ guardia (sezione 12) */

typedef enum {
	DW_OI_CLIENT = 0,   /* Dreamware (DRMW00001) */
	DW_OI_AGGIORNA = 1, /* Dreamware Aggiornamento (DRMW00002) */
} dw_oi_chi;

/* Nomi ammessi da questa build: quelli del canale prova solo dove c'è la sua chiave (build di sviluppo e PC). */
static inline dw_ota_canale dw_oi_canale_nomi(void)
{
	return dw_ota_chiave_prova_compilata() ? DW_OTA_CANALE_PROVA : DW_OTA_CANALE_STABILE;
}

/* p è "<cartella>/<nome ammesso>"? con part anche "<nome ammesso>.part" */
static inline bool dw_oi_nome_in(const char *p, const char *cartella, dw_ota_app app, dw_ota_canale canale, bool part)
{
	size_t l = strlen(cartella), lp = strlen(DW_OTA_SUFFISSO_PART);
	if (strncmp(p, cartella, l) != 0 || p[l] != '/')
		return false;
	const char *n = p + l + 1;
	if (dw_ota_nome_ammesso(app, canale, n))
		return true;
	size_t ln = strlen(n);
	if (!part || ln <= lp || ln - lp >= DW_OTA_NOME_MAX || strcmp(n + ln - lp, DW_OTA_SUFFISSO_PART) != 0)
		return false;
	char base[DW_OTA_NOME_MAX];
	memcpy(base, n, ln - lp);
	base[ln - lp] = '\0';
	return dw_ota_nome_ammesso(app, canale, base);
}

/* lo stesso per "<cartella>/<app>/<nome>" con una delle due app (o solo con quella data: sola >= 0) */
static inline bool dw_oi_nome_app_in(const char *p, const char *cartella, int sola, dw_ota_canale canale, bool part)
{
	size_t l = strlen(cartella);
	if (strncmp(p, cartella, l) != 0 || p[l] != '/')
		return false;
	for (int a = 0; a < DW_OTA_APP_N; a++) {
		const char *n = dw_ota_app_nome((dw_ota_app)a);
		size_t ln = strlen(n);
		char base[96];
		if ((sola >= 0 && a != sola) || strncmp(p + l + 1, n, ln) != 0 || p[l + 1 + ln] != '/' || l + 1 + ln >= sizeof(base))
			continue;
		memcpy(base, p, l + 1 + ln);
		base[l + 1 + ln] = '\0';
		return dw_oi_nome_in(p, base, (dw_ota_app)a, canale, part);
	}
	return false;
}

/* percorso esatto, anche con ".tmp" (salvataggio sicuro) se tmp */
static inline bool dw_oi_esatto(const char *p, const char *file, bool tmp)
{
	size_t l = strlen(file);
	return strncmp(p, file, l) == 0 && (p[l] == '\0' || (tmp && strcmp(p + l, ".tmp") == 0));
}

/* file che sta arrivando: scarico/<app>/<nome ammesso>.part, mai il nome vero (c'è anche chi si chiama "X.part") */
static inline bool dw_oi_scarico_part(const char *p, dw_ota_canale canale)
{
	size_t l = strlen(p), lp = strlen(DW_OTA_SUFFISSO_PART);
	char base[128];
	if (l <= lp || l - lp >= sizeof(base) || strcmp(p + l - lp, DW_OTA_SUFFISSO_PART) != 0)
		return false;
	memcpy(base, p, l - lp);
	base[l - lp] = '\0';
	return dw_oi_nome_app_in(base, DW_OTA_SCARICO, -1, canale, false);
}

/* Scrivere, creare, destinazione di una copia o di una rinomina. */
static inline bool dw_oi_scrittura_ok_c(dw_oi_chi chi, dw_ota_canale canale, const char *p)
{
	if (!p)
		return false;
	if (dw_oi_esatto(p, DW_OI_GIORNALE, true) || dw_oi_esatto(p, DW_OI_LOG, false) || dw_oi_esatto(p, DW_OI_LOG_1, false))
		return true;
	if (chi == DW_OI_AGGIORNA)
		return dw_oi_esatto(p, DW_OTA_IN_PROVA, true) ||
		       dw_oi_nome_in(p, DW_OI_APP_DREAMWARE, DW_OTA_APP_DREAMWARE, canale, true);
	return dw_oi_esatto(p, DW_OI_RICHIESTA, true) || dw_oi_esatto(p, DW_OTA_IN_CORSO, false) ||
	       dw_oi_esatto(p, DW_OI_ELENCO, true) || dw_oi_esatto(p, DW_OI_ELENCO_NUOVO, true) ||
	       dw_oi_nome_in(p, DW_OI_APP_AGGIORNA, DW_OTA_APP_AGGIORNA, canale, true) ||
	       dw_oi_nome_app_in(p, DW_OI_PRECEDENTE, -1, canale, false) ||
	       dw_oi_nome_app_in(p, DW_OI_PRECEDENTE_NUOVA, -1, canale, true) ||
	       /* scaricamento e ricordi (ota_rete.c) */
	       dw_oi_esatto(p, DW_OTA_SCARICO_MANIFESTO, true) || dw_oi_esatto(p, DW_OTA_SCARICO_FIRMA, true) ||
	       dw_oi_esatto(p, DW_OTA_PRONTO, true) || dw_oi_esatto(p, DW_OTA_SERIE_VISTA, true) ||
	       dw_oi_esatto(p, DW_OTA_REVOCATE, true) || dw_oi_esatto(p, DW_OI_RICORDA, true) ||
	       dw_oi_esatto(p, DW_OI_LINGUA, true) || dw_oi_scarico_part(p, canale);
}

/* Sorgente di una rinomina (il file se ne va da lì). */
static inline bool dw_oi_sorgente_ok_c(dw_oi_chi chi, dw_ota_canale canale, const char *p)
{
	if (!p)
		return false;
	int app = chi == DW_OI_AGGIORNA ? DW_OTA_APP_DREAMWARE : DW_OTA_APP_AGGIORNA;
	if (dw_oi_nome_app_in(p, DW_OTA_SCARICO, app, canale, false) || dw_oi_nome_app_in(p, DW_OI_PRECEDENTE, app, canale, false))
		return true;
	/* il .tmp del salvataggio sicuro, ota.log verso ota.log.1, "X.part" del ripiego */
	if (dw_oi_esatto(p, DW_OI_LOG, false) || strcmp(p, DW_OI_GIORNALE ".tmp") == 0)
		return true;
	if (chi == DW_OI_AGGIORNA)
		return strcmp(p, DW_OTA_IN_PROVA ".tmp") == 0 ||
		       dw_oi_nome_in(p, DW_OI_APP_DREAMWARE, DW_OTA_APP_DREAMWARE, canale, true);
	return strcmp(p, DW_OI_RICHIESTA ".tmp") == 0 || dw_oi_esatto(p, DW_OI_ELENCO_NUOVO, true) ||
	       strcmp(p, DW_OI_ELENCO ".tmp") == 0 || dw_oi_nome_in(p, DW_OI_APP_AGGIORNA, DW_OTA_APP_AGGIORNA, canale, true) ||
	       dw_oi_nome_app_in(p, DW_OI_PRECEDENTE_NUOVA, -1, canale, true) || dw_oi_scarico_part(p, canale);
}

/* Cancellare un file. I segni anche con ".tmp": dw_oi_togli_verificato controlla sempre tutti e due i nomi. */
static inline bool dw_oi_rimozione_ok_c(dw_oi_chi chi, dw_ota_canale canale, const char *p)
{
	if (!p)
		return false;
	if (dw_oi_scrittura_ok_c(chi, canale, p) || dw_oi_esatto(p, DW_OTA_IN_CORSO, true) ||
	    dw_oi_esatto(p, DW_OI_RICHIESTA, true) || dw_oi_esatto(p, DW_OTA_RIPRISTINA, true) ||
	    dw_oi_esatto(p, DW_OTA_IN_PROVA, true))
		return true;
	if (chi == DW_OI_AGGIORNA)
		return false;
	/* il client svuota scarico/ (i file fissi sono già fra quelli che scrive) */
	return dw_oi_nome_app_in(p, DW_OTA_SCARICO, -1, canale, true);
}

/* Leggere un file (stat compresa). */
static inline bool dw_oi_lettura_ok_c(dw_oi_chi chi, dw_ota_canale canale, const char *p)
{
	if (!p)
		return false;
	return dw_oi_rimozione_ok_c(chi, canale, p) || dw_oi_sorgente_ok_c(chi, canale, p) ||
	       dw_oi_esatto(p, DW_OTA_SCARICO_MANIFESTO, true) || dw_oi_esatto(p, DW_OTA_SCARICO_FIRMA, true) ||
	       dw_oi_esatto(p, DW_OTA_PRONTO, true) || dw_oi_esatto(p, DW_OTA_SERIE_VISTA, true) ||
	       dw_oi_esatto(p, DW_OTA_REVOCATE, true) || dw_oi_esatto(p, DW_OI_ELENCO, true) ||
	       dw_oi_esatto(p, DW_OI_DWBOOT_LOG, false) ||
	       dw_oi_nome_in(p, DW_OI_APP_DREAMWARE, DW_OTA_APP_DREAMWARE, canale, false) ||
	       dw_oi_nome_in(p, DW_OI_APP_AGGIORNA, DW_OTA_APP_AGGIORNA, canale, false) ||
	       dw_oi_nome_app_in(p, DW_OTA_SCARICO, -1, canale, true) || dw_oi_nome_app_in(p, DW_OI_PRECEDENTE, -1, canale, false);
}

/* "<base>" oppure "<base>/<certs|fonts|licenses>" */
static inline bool dw_oi_cartella_in(const char *p, const char *base, bool anche_base)
{
	static const char *const SOTTO[] = {"/certs", "/fonts", "/licenses"};
	size_t l = strlen(base);
	if (strncmp(p, base, l) != 0)
		return false;
	if (p[l] == '\0')
		return anche_base;
	for (size_t i = 0; i < sizeof(SOTTO) / sizeof(SOTTO[0]); i++)
		if (strcmp(p + l, SOTTO[i]) == 0)
			return true;
	return false;
}

/* Creare, elencare o togliere una cartella. Le cartelle delle app esistono già: solo le loro sottocartelle. */
static inline bool dw_oi_cartella_ok(dw_oi_chi chi, const char *p)
{
	if (!p)
		return false;
	if (strcmp(p, DW_OTA_DIR) == 0)
		return true;
	if (chi == DW_OI_AGGIORNA)
		return dw_oi_cartella_in(p, DW_OI_APP_DREAMWARE, false);
	if (dw_oi_cartella_in(p, DW_OI_APP_AGGIORNA, false))
		return true;
	static const char *const ALBERI[] = {DW_OTA_SCARICO, DW_OI_PRECEDENTE, DW_OI_PRECEDENTE_NUOVA};
	for (size_t i = 0; i < sizeof(ALBERI) / sizeof(ALBERI[0]); i++) {
		if (strcmp(p, ALBERI[i]) == 0)
			return true;
		for (int a = 0; a < DW_OTA_APP_N; a++) {
			char base[96];
			size_t l = strlen(ALBERI[i]), n = strlen(dw_ota_app_nome((dw_ota_app)a));
			if (l + 1 + n >= sizeof(base))
				continue;
			memcpy(base, ALBERI[i], l);
			base[l] = '/';
			memcpy(base + l + 1, dw_ota_app_nome((dw_ota_app)a), n + 1);
			if (dw_oi_cartella_in(p, base, true))
				return true;
		}
	}
	return false;
}

/* le stesse, con i nomi ammessi da questa build */
static inline bool dw_oi_scrittura_ok(dw_oi_chi chi, const char *p)
{
	return dw_oi_scrittura_ok_c(chi, dw_oi_canale_nomi(), p);
}
static inline bool dw_oi_sorgente_ok(dw_oi_chi chi, const char *p)
{
	return dw_oi_sorgente_ok_c(chi, dw_oi_canale_nomi(), p);
}
static inline bool dw_oi_rimozione_ok(dw_oi_chi chi, const char *p)
{
	return dw_oi_rimozione_ok_c(chi, dw_oi_canale_nomi(), p);
}
static inline bool dw_oi_lettura_ok(dw_oi_chi chi, const char *p)
{
	return dw_oi_lettura_ok_c(chi, dw_oi_canale_nomi(), p);
}

#endif
