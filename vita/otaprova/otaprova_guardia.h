/* SPDX-License-Identifier: AGPL-3.0-or-later
 * Dreamware — prove OTA (SOLO SVILUPPO): la guardia dei percorsi dei comandi "otaprova" del
 * client (vita/client/otaprova.c). In un file a parte, senza funzioni Sce, per provarla anche
 * sul PC (core/tests/test_otaprova.c).
 *
 * Si scrive solo nella cartella di prova (nomi "otaprova*", ota_nome_ok), nella cartella
 * dell'app solo cinque nomi fissi, via app0: solo app0:otaprova.new e nella cartella vera degli
 * aggiornamenti solo i tre segni esatti di dwboot_ota.h e lo stato della verifica dei manifesti
 * (serie_vista.txt, revocate.txt e i loro .tmp: "otaprova manifesto" e "otaprova scarica"; lo scrive
 * ota_stato_vita.c con sceIo diretto, dopo il controllo di questi percorsi esatti in otaprova.c, e solo
 * con salva=1) e, dalla tappa 3, la cartella di scarico ux0:data/dreamware-ota/scarico ("otaprova
 * scarica", ota_scarico_ok: solo manifest.txt, manifest.sig, pronto.txt, i loro .tmp e <app>/<nome> con
 * un nome dell'elenco chiuso dei manifesti, più "<nome>.part"); si legge in più un elenco fisso di file
 * di app0:, il registro di dwboot (non è un segreto) e, dalla tappa 3, i file installati delle due app
 * con un nome dell'elenco chiuso (ux0:app/DRMW00001/... e ux0:app/DRMW00002/..., ota_installato_ok:
 * solo lettura, per sapere quali file cambiano). Dalla tappa 4 si leggono anche il giornale, l'elenco, la
 * richiesta, ota.log e le copie di precedente/ ("otaprova ota-stato", ota_tappa4_lettura_ok): scriverli tocca
 * solo al codice vero (vita/common/ota_installa_vita.c, con la sua guardia in ota_percorsi.h). Nessun file della
 * cartella dei dati veri di Dreamware (segreti e impostazioni) passa mai.
 *
 * Le prove di Dreamware Aggiornamento (DRMW00002, vita/aggiorna/prove.c) hanno la loro guardia, più stretta
 * (ota_seconda_*): cartella di prova, otaprova.new e otaprova.dat nella cartella di Dreamware, i tre
 * segni; in lettura in più dwboot.log. Lo stato della verifica no. Sono percorsi in più, solo nella build di
 * sviluppo: quelli del percorso vero sono in vita/aggiorna/ag_percorsi.h.
 *
 * Flag di apertura: gli stessi valori di psp2common/kernel/iofilemgr.h del VitaSDK
 * (otaprova.c lo controlla con _Static_assert). SCE_O_RDONLY vale 1 e SCE_O_RDWR vale 3
 * (RDONLY | WRONLY): un'apertura scrive se c'è il bit WRONLY (RDWR compreso) o un flag che
 * crea o cambia il file (CREAT, TRUNC, APPEND); la sola lettura no.
 */
#ifndef DW_OTAPROVA_GUARDIA_H
#define DW_OTAPROVA_GUARDIA_H

#include "dwboot_ota.h" /* plugins/dwboot: i tre segni veri, lo stato e la cartella di scarico */
#include "ota_percorsi.h" /* vita/common: nomi dei file della tappa 4 (giornale, elenco, precedente/) */
#include "otaprova_comune.h"

#include "dw/ota_manifesto.h" /* elenco chiuso dei nomi (dw_ota_nome_ammesso) */
#include "dw/ota_piano.h"     /* suffisso .part della cartella di scarico */

#define OTA_IO_RDONLY 0x0001
#define OTA_IO_WRONLY 0x0002
#define OTA_IO_RDWR 0x0003
#define OTA_IO_APPEND 0x0100
#define OTA_IO_CREAT 0x0200
#define OTA_IO_TRUNC 0x0400

#define OTA_DWBOOT_LOG "ux0:data/dreamware/dwboot.log" /* sola lettura: non è un segreto */
#define OTA_APP0_NEW "app0:otaprova.new"                /* prova 2, passo h: app0: è scrivibile? */

/* nomi scrivibili nella cartella dell'app (prove 2 e 14) */
static const char *const OTA_APP_NOMI[] = {"otaprova.dat", "otaprova.new", "otaprova_segno.old", "otaprova_segno.new",
                                           "otaprova_versione.txt"};
#define OTA_N_APP_NOMI (int)(sizeof(OTA_APP_NOMI) / sizeof(OTA_APP_NOMI[0]))

/* prova 2b (scrivibile): lo stesso file di prova nella cartella dell'app scritta con la barra e
 * nella cartella di dwprobe, un'altra app di Dreamware; percorsi esatti, nient'altro */
static const char *const OTA_ALTRI_SCRIVIBILI[] = {"ux0:/app/" DWPS_TITLEID "/otaprova.new",
                                                   "ux0:app/DRMWPROBE/otaprova.new"};
#define OTA_N_ALTRI_SCRIVIBILI (int)(sizeof(OTA_ALTRI_SCRIVIBILI) / sizeof(OTA_ALTRI_SCRIVIBILI[0]))

/* prova 6 (versioni): file di app0: letti per l'impronta, in sola lettura */
static const char *const OTA_APP0_LETTURE[] = {
	"app0:eboot.bin",
	"app0:otaprova.self",
	"app0:dwps.skprx",
	"app0:dwboot.suprx",
	"app0:certs/psn-ca.pem",
	"app0:fonts/IBMPlexSans.ttf",
	"app0:licenses/LICENSE-Dreamware.txt",
	"app0:licenses/THIRD_PARTY.md",
	"app0:licenses/LICENSE-Apache-2.0.txt",
	"app0:licenses/OFL-IBMPlexSans.txt",
	"app0:sce_sys/param.sfo",
};
#define OTA_N_APP0_LETTURE (int)(sizeof(OTA_APP0_LETTURE) / sizeof(OTA_APP0_LETTURE[0]))

/* strada B: i tre segni della cartella vera degli aggiornamenti, percorsi esatti (nessun prefisso) */
static const char *const OTA_SEGNI_VERI[] = {DW_OTA_IN_CORSO, DW_OTA_IN_PROVA, DW_OTA_RIPRISTINA};
#define OTA_N_SEGNI_VERI (int)(sizeof(OTA_SEGNI_VERI) / sizeof(OTA_SEGNI_VERI[0]))

static inline bool ota_segno_vero(const char *p)
{
	if (!p)
		return false;
	for (int i = 0; i < OTA_N_SEGNI_VERI; i++)
		if (strcmp(p, OTA_SEGNI_VERI[i]) == 0)
			return true;
	return false;
}

/* specifica OTA tappa 2: "otaprova manifesto" del client legge lo stato vero della verifica dei manifesti e,
 * con salva=1, lo aggiorna (serie_vista.txt, revocate.txt e i loro .tmp del salvataggio sicuro); percorsi
 * esatti, solo per il client (DRMW00002 no) */
static const char *const OTA_STATO_VERO[] = {DW_OTA_SERIE_VISTA, DW_OTA_SERIE_VISTA ".tmp", DW_OTA_REVOCATE,
                                             DW_OTA_REVOCATE ".tmp"};
#define OTA_N_STATO_VERO (int)(sizeof(OTA_STATO_VERO) / sizeof(OTA_STATO_VERO[0]))

static inline bool ota_stato_vero(const char *p)
{
	if (!p)
		return false;
	for (int i = 0; i < OTA_N_STATO_VERO; i++)
		if (strcmp(p, OTA_STATO_VERO[i]) == 0)
			return true;
	return false;
}

/* ---- specifica OTA tappa 3: "otaprova scarica" (solo il client, DRMW00002 no) ----
 * Nomi delle app come nel manifesto ("dreamware", "aggiorna"); nomi dei file solo dall'elenco chiuso dei
 * manifesti (dw_ota_nome_ammesso, testo esatto) del canale prova, il più largo (in più otaprova.self
 * nella radice di dreamware). */
#define OTA_SCARICO_PART DW_OTA_SUFFISSO_PART /* file che sta arrivando: scarico/<app>/<nome>.part */

/* file installati delle due app, solo lettura (quali file cambiano): ux0:app/DRMW00001/<nome> e
 * ux0:app/DRMW00002/<nome>, nome dell'elenco chiuso; mai sce_sys/ né altri nomi */
#define OTA_INSTALLATO_DREAMWARE "ux0:app/" DW_DREAMWARE_TITLEID "/"
#define OTA_INSTALLATO_AGGIORNA "ux0:app/" DW_AGG_TITLEID "/"

static inline bool ota_installato_ok(const char *p)
{
	if (!p)
		return false;
	size_t dl = strlen(OTA_INSTALLATO_DREAMWARE), al = strlen(OTA_INSTALLATO_AGGIORNA);
	if (strncmp(p, OTA_INSTALLATO_DREAMWARE, dl) == 0)
		return dw_ota_nome_ammesso(DW_OTA_APP_DREAMWARE, DW_OTA_CANALE_PROVA, p + dl);
	if (strncmp(p, OTA_INSTALLATO_AGGIORNA, al) == 0)
		return dw_ota_nome_ammesso(DW_OTA_APP_AGGIORNA, DW_OTA_CANALE_PROVA, p + al);
	return false;
}

/* file fissi della cartella di scarico, con i .tmp del salvataggio sicuro (vita/common/file_sicuro.c) */
static const char *const OTA_SCARICO_FISSI[] = {DW_OTA_SCARICO_MANIFESTO, DW_OTA_SCARICO_MANIFESTO ".tmp",
                                                DW_OTA_SCARICO_FIRMA,     DW_OTA_SCARICO_FIRMA ".tmp",
                                                DW_OTA_PRONTO,            DW_OTA_PRONTO ".tmp"};
#define OTA_N_SCARICO_FISSI (int)(sizeof(OTA_SCARICO_FISSI) / sizeof(OTA_SCARICO_FISSI[0]))

/* app della cartella scarico/<app>/... (e in *resto quello che segue la barra), -1 se p non è lì */
static inline int ota_scarico_app(const char *p, const char **resto)
{
	size_t sl = strlen(DW_OTA_SCARICO "/");
	if (!p || strncmp(p, DW_OTA_SCARICO "/", sl) != 0)
		return -1;
	const char *q = p + sl;
	for (int a = 0; a < DW_OTA_APP_N; a++) {
		const char *n = dw_ota_app_nome((dw_ota_app)a);
		size_t l = strlen(n);
		if (strncmp(q, n, l) == 0 && q[l] == '/') {
			*resto = q + l + 1;
			return a;
		}
	}
	return -1;
}

/* scarico/: i file fissi, scarico/<app>/<nome> e scarico/<app>/<nome>.part con nome dell'elenco chiuso */
static inline bool ota_scarico_ok(const char *p)
{
	if (!p)
		return false;
	for (int i = 0; i < OTA_N_SCARICO_FISSI; i++)
		if (strcmp(p, OTA_SCARICO_FISSI[i]) == 0)
			return true;
	const char *n = NULL;
	int a = ota_scarico_app(p, &n);
	if (a < 0)
		return false;
	if (dw_ota_nome_ammesso((dw_ota_app)a, DW_OTA_CANALE_PROVA, n))
		return true;
	size_t l = strlen(n), pl = strlen(OTA_SCARICO_PART);
	if (l <= pl || l - pl >= DW_OTA_NOME_MAX || strcmp(n + l - pl, OTA_SCARICO_PART) != 0)
		return false;
	char base[DW_OTA_NOME_MAX];
	memcpy(base, n, l - pl);
	base[l - pl] = '\0';
	return dw_ota_nome_ammesso((dw_ota_app)a, DW_OTA_CANALE_PROVA, base);
}

/* cartelle da creare o togliere: scarico, scarico/<app> e scarico/<app>/<sottocartella dell'elenco chiuso>
 * (certs, fonts, licenses: ammessa se lo è un file "<sottocartella>/a") */
static inline bool ota_scarico_cartella_ok(const char *p)
{
	if (!p)
		return false;
	if (strcmp(p, DW_OTA_SCARICO) == 0)
		return true;
	size_t sl = strlen(DW_OTA_SCARICO "/");
	if (strncmp(p, DW_OTA_SCARICO "/", sl) != 0)
		return false;
	const char *q = p + sl;
	for (int a = 0; a < DW_OTA_APP_N; a++) {
		const char *n = dw_ota_app_nome((dw_ota_app)a);
		size_t l = strlen(n);
		if (strncmp(q, n, l) != 0 || (q[l] != '\0' && q[l] != '/'))
			continue;
		if (q[l] == '\0')
			return true;
		const char *s = q + l + 1;
		size_t ln = strlen(s);
		char prova[24];
		if (ln == 0 || ln + 3 > sizeof(prova) || strchr(s, '/'))
			return false;
		memcpy(prova, s, ln);
		memcpy(prova + ln, "/a", 3);
		return dw_ota_nome_ammesso((dw_ota_app)a, DW_OTA_CANALE_PROVA, prova);
	}
	return false;
}

/* ---- tappa 4: file dell'installazione vera, solo lettura ("otaprova ota-stato", solo il client) ----
 * giornale.txt, richiesta.txt, precedente/elenco.txt (con i loro .tmp: sono scritti con il salvataggio sicuro),
 * ota.log e ota.log.1, precedente/<app>/<nome> con un nome dell'elenco chiuso */
static const char *const OTA_TAPPA4_LETTURE[] = {DW_OI_GIORNALE,  DW_OI_GIORNALE ".tmp",  DW_OI_RICHIESTA,
                                                 DW_OI_RICHIESTA ".tmp", DW_OI_ELENCO, DW_OI_ELENCO ".tmp",
                                                 DW_OI_LOG,       DW_OI_LOG_1};
#define OTA_N_TAPPA4_LETTURE (int)(sizeof(OTA_TAPPA4_LETTURE) / sizeof(OTA_TAPPA4_LETTURE[0]))

static inline bool ota_tappa4_lettura_ok(const char *p)
{
	if (!p)
		return false;
	for (int i = 0; i < OTA_N_TAPPA4_LETTURE; i++)
		if (strcmp(p, OTA_TAPPA4_LETTURE[i]) == 0)
			return true;
	return dw_oi_nome_app_in(p, DW_OI_PRECEDENTE, -1, DW_OTA_CANALE_PROVA, false);
}

/* Operazioni di una preparazione senza intoppi (dw_oi_prepara: copie, giornale PREPARATO) prima della metà
 * aggiorna: con questo numero "otaprova installa elenco=1" dice a quale K corrisponde ogni operazione del client.
 * c_era_*: cosa c'è già (un precedente.nuova/ rimasto, il precedente/ e il giornale OK dell'aggiornamento di
 * prima). Lo stesso conto del motore, controllato in test_otaprova_tappa4.c. */
static inline unsigned ota_k_preparazione(const dw_oi_giornale *g, bool c_era_nuova, bool c_era_precedente,
                                          bool c_era_giornale)
{
	unsigned copie = 0, cartelle = 1; /* la cartella stessa, poi <app> e <app>/<sottocartella> una volta l'una */
	for (size_t i = 0; i < g->n_voci; i++) {
		const dw_oi_voce *v = &g->voce[i];
		if (v->azione != DW_OI_SOSTITUISCI)
			continue;
		copie++;
		const char *barra = strchr(v->nome, '/');
		bool app_vista = false, sotto_vista = !barra;
		for (size_t j = 0; j < i; j++) {
			const dw_oi_voce *w = &g->voce[j];
			if (w->azione != DW_OI_SOSTITUISCI || w->app != v->app)
				continue;
			app_vista = true;
			sotto_vista = sotto_vista || strncmp(w->nome, v->nome, (size_t)(barra - v->nome) + 1) == 0;
		}
		cartelle += (app_vista ? 0u : 1u) + (sotto_vista ? 0u : 1u);
	}
	/* precedente.nuova/: cartelle, copia e rinomina di ogni file, elenco.txt */
	unsigned k = (c_era_nuova ? 1u : 0u) + cartelle + 2u * copie + 1u;
	/* via il giornale e la versione di prima; precedente/: cartelle, rinomine, elenco.txt; via precedente.nuova/ */
	k += (c_era_giornale ? 1u : 0u) + (c_era_precedente ? 1u : 0u) + cartelle + copie + 1u + 1u;
	return k + 1u; /* giornale PREPARATO */
}

/* L'apertura con questi flag scrive (o crea, tronca, aggiunge)? */
static inline bool ota_apertura_scrive(int flags)
{
	return (flags & (OTA_IO_WRONLY | OTA_IO_CREAT | OTA_IO_TRUNC | OTA_IO_APPEND)) != 0;
}

/* nome "otaprova*" nella cartella di prova (nessuna sottocartella) */
static inline bool ota_in_cartella_prova(const char *p)
{
	size_t dl = strlen(OTA_DIR);
	if (!p || strncmp(p, OTA_DIR "/", dl + 1) != 0)
		return false;
	const char *n = p + dl + 1;
	return ota_nome_ok(n, strlen(n));
}

static inline bool ota_write_ok(const char *p)
{
	if (!p)
		return false;
	if (ota_segno_vero(p) || ota_stato_vero(p) || ota_scarico_ok(p))
		return true;
	size_t dl = strlen(OTA_DIR);
	if (strncmp(p, OTA_DIR "/", dl + 1) == 0) {
		const char *n = p + dl + 1;
		return ota_nome_ok(n, strlen(n));
	}
	size_t al = strlen(OTA_APP_DIR);
	if (strncmp(p, OTA_APP_DIR "/", al + 1) == 0) {
		for (int i = 0; i < OTA_N_APP_NOMI; i++)
			if (strcmp(p + al + 1, OTA_APP_NOMI[i]) == 0)
				return true;
		return false;
	}
	for (int i = 0; i < OTA_N_ALTRI_SCRIVIBILI; i++)
		if (strcmp(p, OTA_ALTRI_SCRIVIBILI[i]) == 0)
			return true;
	return strcmp(p, OTA_APP0_NEW) == 0;
}

static inline bool ota_read_ok(const char *p)
{
	if (!p)
		return false;
	if (ota_write_ok(p) || ota_installato_ok(p) || ota_tappa4_lettura_ok(p))
		return true;
	for (int i = 0; i < OTA_N_APP0_LETTURE; i++)
		if (strcmp(p, OTA_APP0_LETTURE[i]) == 0)
			return true;
	return strcmp(p, OTA_DWBOOT_LOG) == 0;
}

/* La guardia di un'apertura: in scrittura solo i percorsi scrivibili, in lettura anche quelli
 * da leggere. */
static inline bool ota_open_ok(const char *p, int flags)
{
	return ota_apertura_scrive(flags) ? ota_write_ok(p) : ota_read_ok(p);
}

/* ---- prove di Dreamware Aggiornamento (DRMW00002, prove.c): elenco chiuso, più stretto di quello del client ----
 * Scrivono solo i nomi "otaprova*" della cartella di prova, otaprova.new e otaprova.dat nella cartella
 * di Dreamware (con il percorso esatto ux0:app/DRMW00001/...) e i tre segni; leggono in più dwboot.log. Niente
 * cartella di dwprobe, niente "ux0:/app/...", niente app0:. I versione.txt delle due app li legge il percorso vero
 * (vita/aggiorna/ag_percorsi.h). */
static inline bool ota_seconda_write_ok(const char *p)
{
	if (!p)
		return false;
	return ota_in_cartella_prova(p) || strcmp(p, OTA_APP_NEW) == 0 || strcmp(p, OTA_APP_DAT) == 0 ||
	       ota_segno_vero(p);
}

static inline bool ota_seconda_read_ok(const char *p)
{
	if (!p)
		return false;
	return ota_seconda_write_ok(p) || strcmp(p, OTA_DWBOOT_LOG) == 0;
}

static inline bool ota_seconda_open_ok(const char *p, int flags)
{
	return ota_apertura_scrive(flags) ? ota_seconda_write_ok(p) : ota_seconda_read_ok(p);
}

#endif
