/* SPDX-License-Identifier: AGPL-3.0-or-later
 * Le funzioni del sistema con cui vita/client/installa_update.c installa Dreamware Update, finte, sopra i file di
 * finto_sceio.h (test_installa_update.c). Ogni chiamata è un'operazione come le altre: può dare errore o restare senza
 * corrente. L'installazione finta va avanti un passo per ogni GetState: via l'app che c'era, i file al loro
 * posto, la bolla. L'ordine dei passi è quello peggiore per noi (i file ci sono e la bolla no): quello vero non è scritto da
 * nessuna parte. */
#ifndef DW_FINTO_PROMOTER_H
#define DW_FINTO_PROMOTER_H

#include "finto_sceio.h"

typedef struct {
	int flags;
	int *result;
	int unused[2];
} SceSysmoduleOpt;
typedef struct {
	int64_t max_size, free_size;
} SceIoDevInfo;
enum { SCE_SYSMODULE_INTERNAL_PAF = 8, SCE_SYSMODULE_INTERNAL_PROMOTER_UTIL = 0x24 };

#define PR_APP "ux0:app/DRMW00002"
#define PR_ERRORE ((int)0x80870004)
#define APP_MANCA ((int)0x80870077) /* quello di "non c'è": qui uno qualunque, diverso dagli altri errori */

static struct {
	bool bolla; /* il sistema conosce l'app: resta anche senza corrente */
	struct {    /* questo no: pr_riaccendi */
		bool paf, util, pronto;
		int passo; /* 0 = fermo, 1..3 al lavoro */
		char da[FS_NOME];
	} ora;
	int64_t libero;
	bool rifiuta, rifiuta_dopo; /* errore subito, o come risultato */
	bool confuso;               /* CheckExist risponde un errore che non dice se l'app c'è */
	bool muto;                  /* non finisce mai */
	bool blocca;                /* Dreamware si blocca qui dentro: da lì non fa più niente, come senza corrente */
	int lento;                  /* GetState a vuoto prima di ogni passo */
	int aspetta;
	uint64_t tempo;             /* µs; li fa passare chi disegna */
	int promozioni, controlli, fuori_posto;
} PR;

/* torna la corrente, o Dreamware si riapre: i file restano, i moduli e i file aperti no */
static void pr_riaccendi(void)
{
	memset(&PR.ora, 0, sizeof(PR.ora));
	memset(FS.aperto, 0, sizeof(FS.aperto));
	FS.morto = false;
	FS.lenta = 0;
	FS.quando = 0;
}

static bool pr_no(bool posto)
{
	PR.fuori_posto += !FS.morto && !posto; /* una chiamata che il sistema vero non si aspetta */
	return fs_no() || !posto;
}

static uint64_t sceKernelGetSystemTimeWide(void) { return PR.tempo += 100; }

static int sceIoDevctl(const char *dev, unsigned cmd, const void *in, int n_in, void *out, int n_out)
{
	(void)dev, (void)cmd, (void)in, (void)n_in, (void)n_out;
	if (fs_no())
		return FS_EIO;
	((SceIoDevInfo *)out)->free_size = PR.libero;
	return 0;
}

static int sceSysmoduleLoadModuleInternalWithArg(int id, SceSize n, void *arg, const SceSysmoduleOpt *o)
{
	if (pr_no(id == SCE_SYSMODULE_INTERNAL_PAF && n == 24 && arg && o && o->result && !PR.ora.paf))
		return PR_ERRORE;
	PR.ora.paf = true;
	FS.morto = FS.morto || PR.blocca;
	return 0;
}

static int sceSysmoduleLoadModuleInternal(int id)
{
	if (pr_no(id == SCE_SYSMODULE_INTERNAL_PROMOTER_UTIL && PR.ora.paf && !PR.ora.util))
		return PR_ERRORE;
	PR.ora.util = true;
	return 0;
}

/* scaricato anche se risponde errore, come un file che si chiude */
static int sceSysmoduleUnloadModuleInternal(int id)
{
	const bool no = pr_no(id == SCE_SYSMODULE_INTERNAL_PROMOTER_UTIL && PR.ora.util && !PR.ora.pronto && !PR.ora.passo);
	PR.ora.util = false;
	return no ? PR_ERRORE : 0;
}

static int sceSysmoduleUnloadModuleInternalWithArg(int id, SceSize n, void *arg, const SceSysmoduleOpt *o)
{
	(void)n, (void)arg;
	const bool no = pr_no(id == SCE_SYSMODULE_INTERNAL_PAF && o && PR.ora.paf && !PR.ora.util);
	PR.ora.paf = false;
	return no ? PR_ERRORE : 0;
}

static int scePromoterUtilityInit(void)
{
	if (pr_no(PR.ora.util && !PR.ora.pronto))
		return PR_ERRORE;
	PR.ora.pronto = true;
	return 0;
}

static int scePromoterUtilityExit(void)
{
	const bool no = pr_no(PR.ora.pronto && !PR.ora.passo);
	PR.ora.pronto = false;
	return no ? PR_ERRORE : 0;
}

static int scePromoterUtilityCheckExist(const char *titolo, int *x)
{
	if (pr_no(PR.ora.pronto && strcmp(titolo, "DRMW00002") == 0))
		return PR_ERRORE;
	PR.controlli++;
	*x = 0;
	return PR.confuso ? PR_ERRORE : PR.bolla ? 0 : APP_MANCA;
}

static int scePromoterUtilityPromotePkgWithRif(const char *da, int insieme)
{
	static const char *const VUOLE[] = {"/eboot.bin", "/sce_sys/param.sfo", "/sce_sys/package/head.bin"};
	bool intera = true;
	for (int i = 0; i < 3; i++) {
		char p[FS_NOME];
		snprintf(p, sizeof(p), "%s%s", da, VUOLE[i]);
		intera = intera && fs_cerca(p);
	}
	if (pr_no(PR.ora.pronto && !PR.ora.passo && insieme == 0 && intera))
		return PR_ERRORE;
	PR.promozioni++;
	if (PR.rifiuta)
		return PR_ERRORE;
	snprintf(PR.ora.da, sizeof(PR.ora.da), "%s", da);
	PR.ora.passo = 1;
	PR.aspetta = PR.lento;
	return 0;
}

/* tutto quello che sta sotto una cartella: via, o sotto un'altra */
static void pr_sposta(const char *da, const char *a)
{
	const size_t l = strlen(da);
	char p[FS_NOME * 2];
	for (int i = 0; i < FS_N + FS_CARTELLE; i++) {
		char *n = i < FS_N ? FS.f[i].nome : FS.cartella[i - FS_N];
		const size_t cap = i < FS_N ? FS_NOME : FS_CARTELLA;
		if (strncmp(n, da, l) != 0 || (n[l] != '/' && n[l] != '\0'))
			continue;
		snprintf(p, sizeof(p), "%s%s", a ? a : "", a ? n + l : "");
		snprintf(n, cap, "%.*s", (int)cap - 1, p);
	}
}

static int scePromoterUtilityGetState(int *stato)
{
	if (pr_no(PR.ora.pronto))
		return PR_ERRORE;
	*stato = 1;
	if (PR.muto || PR.aspetta-- > 0)
		return 0;
	PR.aspetta = PR.lento;
	switch (PR.ora.passo) {
	case 1:
		if (PR.rifiuta_dopo) {
			PR.ora.passo = 0;
			break;
		}
		pr_sposta(PR_APP, NULL);
		PR.bolla = false;
		PR.ora.passo = 2;
		break;
	case 2:
		pr_sposta(PR.ora.da, PR_APP);
		PR.ora.passo = 3;
		break;
	case 3:
		PR.bolla = true;
		PR.ora.passo = 0;
		break;
	default:
		*stato = 0;
	}
	return 0;
}

static int scePromoterUtilityGetResult(int *esito)
{
	if (pr_no(PR.ora.pronto && !PR.ora.passo))
		return PR_ERRORE;
	*esito = PR.rifiuta_dopo ? PR_ERRORE : 0;
	return 0;
}

#endif
