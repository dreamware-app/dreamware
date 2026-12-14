/* SPDX-License-Identifier: AGPL-3.0-or-later
 * Dreamware — Dreamware Update installata da Dreamware (vedi installa_update.h).
 */
#include "installa_update.h"

#include "dwboot_ota.h" /* DW_AGG_EBOOT, DW_OTA_DIR, titoli delle app */

#include "dw/crypto.h"
#include "dw/log.h"

#ifdef __vita__
#include <psp2/io/devctl.h>
#include <psp2/io/dirent.h>
#include <psp2/io/fcntl.h>
#include <psp2/io/stat.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/kernel/threadmgr.h>
#include <psp2/promoterutil.h>
#include <psp2/sysmodule.h>
#else
#include "finto_promoter.h" /* prove sul PC: core/tests */
#endif

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define COPIA "ux0:app/" DW_DREAMWARE_TITLEID "/update/dreamware-update"
#define COPIA_VPK COPIA ".vpk"
#define COPIA_ELENCO COPIA ".txt"
#define LAVORO DW_OTA_DIR "/installa-update" /* mai ux0:data/dreamware, dove ci sono i segreti */
#define PROVE DW_OTA_DIR "/installa-update.txt"

#define FILE_MANCA ((int)0x80010002) /* non c'è: ogni altro errore vuol dire "non si sa" */
#define FILE_C_E ((int)0x80010011)
#define SCHEDA_PIENA ((int)0x8001001C)
#ifndef APP_MANCA
#define APP_MANCA ((int)0x80101005) /* CheckExist di un'app che non c'è, misurato sulla Slim (3.65) con "appcheck" */
#endif
#define DIVERSO 1 /* di leggi: il file si legge, ma non è lungo quello che deve */

#define VPK_MAX (4u * 1024u * 1024u)          /* oggi circa 570 KB */
#define SPAZIO_MARGINE (8ull * 1024u * 1024u) /* oltre a due volte i file */
#define NOME_MAX 64
#define PROVA_MAX 31  /* 16 cifre dell'impronta e 14 della data, più il NUL */
#define PROVE_BYTE 47 /* il file dei tentativi */
#define PERCORSO_MAX 128
#define PEZZO (64u * 1024u)
#define ATTESA_MAX_US 60000000ull /* il sistema ci mette qualche secondo */
#define ATTESA_PASSO_US 500000ull /* uno standby nel mezzo non è tempo del sistema */

static bool g_in_volo; /* il sistema non ha risposto: i moduli restano caricati e i file dove sono */

/* ------------------------------------------------------------ file */

/* Il file intero in memoria, da liberare. 0, o DIVERSO, o il codice d'errore (FILE_MANCA se non c'è) con b NULL. */
static int leggi(const char *path, size_t max, uint8_t **b, size_t *n)
{
	*b = NULL;
	*n = 0;
	const SceUID fd = sceIoOpen(path, SCE_O_RDONLY, 0);
	if (fd < 0)
		return (int)fd;
	const SceOff lungo = sceIoLseek(fd, 0, SCE_SEEK_END);
	int r = lungo < 0 ? (int)lungo : lungo > (SceOff)max ? DIVERSO : (int)sceIoLseek(fd, 0, SCE_SEEK_SET);
	size_t letti = 0;
	if (r == 0 && (*b = (uint8_t *)malloc((size_t)lungo + 1)) == NULL)
		r = -1;
	if (r == 0) {
		/* si chiede un byte in più: se arriva, il file non è quello che diceva di essere */
		while (letti <= (size_t)lungo) {
			const size_t k = (size_t)lungo + 1 - letti;
			r = (int)sceIoRead(fd, *b + letti, (SceSize)(k > PEZZO ? PEZZO : k));
			if (r <= 0)
				break;
			letti += (size_t)r;
		}
		if (r >= 0)
			r = letti == (size_t)lungo ? 0 : DIVERSO;
	}
	sceIoClose(fd);
	if (r != 0) {
		DW_LOGW("update: %s non letto (0x%08x)", path, (unsigned)r);
		free(*b);
		*b = NULL;
		return r;
	}
	*n = letti;
	return 0;
}

/* Scrive il file e lo rilegge. 0 o il codice d'errore; una scrittura più corta vale SCHEDA_PIENA */
static int scrivi(const char *path, const uint8_t *d, size_t n)
{
	const SceUID fd = sceIoOpen(path, SCE_O_WRONLY | SCE_O_CREAT | SCE_O_TRUNC, 0777);
	int r = (int)fd;
	if (fd >= 0) {
		r = n > 0 ? (int)sceIoWrite(fd, d, (SceSize)n) : 0;
		if (r >= 0)
			r = r == (int)n ? 0 : SCHEDA_PIENA;
		const int s = sceIoSyncByFd(fd, 0), c = sceIoClose(fd);
		r = r < 0 ? r : s < 0 ? s : c < 0 ? c : 0;
	}
	if (r == 0) {
		uint8_t *t;
		size_t k;
		r = leggi(path, n, &t, &k);
		if (r == 0 && (k != n || memcmp(t, d, n) != 0))
			r = -1;
		free(t);
	}
	if (r != 0)
		DW_LOGW("update: %s non scritto (0x%08x)", path, (unsigned)r);
	return r;
}

/* Toglie la cartella di lavoro con tutto quello che c'è dentro, di qualunque copia sia. Una voce alla volta, sempre dalla cima:
 * niente ricorsione e mai più di una cartella aperta. true = non c'è più. */
static bool svuota_lavoro(void)
{
	char p[PERCORSO_MAX * 2] = LAVORO;
	int r = 0;
	for (int giri = 0; giri < 2000; giri++) {
		const SceUID d = sceIoDopen(p);
		if (d < 0) {
			r = (int)d;
			if (r == FILE_MANCA && strcmp(p, LAVORO) == 0)
				return true;
			break;
		}
		SceIoDirent v;
		do {
			memset(&v, 0, sizeof(v));
			r = sceIoDread(d, &v);
		} while (r > 0 && (strcmp(v.d_name, ".") == 0 || strcmp(v.d_name, "..") == 0));
		sceIoDclose(d);
		if (r < 0)
			break;
		const size_t l = strlen(p);
		if (r == 0) { /* vuota: via lei, poi quella sopra */
			r = sceIoRmdir(p);
			if (r < 0)
				break;
			if (strcmp(p, LAVORO) == 0)
				return true;
			*strrchr(p, '/') = '\0';
			continue;
		}
		if ((size_t)snprintf(p + l, sizeof(p) - l, "/%s", v.d_name) >= sizeof(p) - l) {
			r = -1;
			break;
		}
		if (SCE_S_ISDIR(v.d_stat.st_mode))
			continue;
		r = sceIoRemove(p);
		if (r < 0)
			break;
		p[l] = '\0';
	}
	DW_LOGW("update: cartella di lavoro non svuotata: %s (0x%08x)", p, (unsigned)r);
	return false;
}

static bool fa_cartella(const char *p)
{
	const int r = sceIoMkdir(p, 0777);
	return r >= 0 || r == FILE_C_E;
}

/* ------------------------------------------------------------ la copia: un VPK è uno zip, qui senza compressione */

typedef struct {
	const uint8_t *b;
	size_t n, pos;
	unsigned resta;
} vpk;

static uint32_t le16(const uint8_t *p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8; }
static uint32_t le32(const uint8_t *p) { return le16(p) | le16(p + 2) << 16; }

/* Dall'inizio dell'elenco in fondo allo zip */
static bool vpk_apri(vpk *z, const uint8_t *b, size_t n)
{
	if (n < 22 || le32(b + n - 22) != 0x06054b50u)
		return false;
	z->b = b;
	z->n = n;
	z->resta = le16(b + n - 12);
	z->pos = le32(b + n - 6);
	return z->resta > 0;
}

/* Solo nomi relativi, dentro la cartella: "sce_sys/param.sfo" */
static bool nome_ok(const char *s)
{
	char prima = '/';
	for (; *s; prima = *s++) {
		const bool car = (*s >= 'a' && *s <= 'z') || (*s >= 'A' && *s <= 'Z') || (*s >= '0' && *s <= '9') || *s == '_' || *s == '-';
		if (!car && (prima == '/' || (*s != '.' && *s != '/')))
			return false;
	}
	return prima != '/';
}

/* 1 = una voce, 0 = finite, -1 = non è uno zip dei nostri */
static int vpk_prossima(vpk *z, char nome[NOME_MAX], const uint8_t **d, size_t *l)
{
	if (z->resta == 0)
		return 0;
	if (z->pos > z->n || z->n - z->pos < 46)
		return -1;
	const uint8_t *c = z->b + z->pos;
	const size_t ln = le16(c + 28), da = le32(c + 42), byte = le32(c + 20);
	if (le32(c) != 0x02014b50u || le16(c + 10) != 0 || le32(c + 24) != byte || ln == 0 || ln >= NOME_MAX ||
	    z->n - z->pos - 46 < ln || da > z->n || z->n - da < 30 || le32(z->b + da) != 0x04034b50u)
		return -1;
	const size_t testa = 30 + (size_t)le16(z->b + da + 26) + le16(z->b + da + 28);
	if (z->n - da < testa || z->n - da - testa < byte)
		return -1;
	memcpy(nome, c + 46, ln);
	nome[ln] = '\0';
	*d = z->b + da + testa;
	*l = byte;
	z->pos += 46 + ln + le16(c + 30) + le16(c + 32);
	z->resta--;
	return strlen(nome) == ln && nome_ok(nome) ? 1 : -1;
}

/* Tutte le voci, prima di toccare il disco: quanti byte e l'eboot.bin. false = non è una app intera */
static bool vpk_guarda(const uint8_t *b, size_t n, size_t *eboot)
{
	static const char *const SERVONO[] = {"eboot.bin", "sce_sys/param.sfo", "sce_sys/package/head.bin"};
	vpk z;
	char nome[NOME_MAX];
	const uint8_t *d;
	size_t l;
	unsigned visti = 0;
	int r = vpk_apri(&z, b, n) ? 1 : -1;
	while (r > 0 && (r = vpk_prossima(&z, nome, &d, &l)) > 0)
		for (unsigned i = 0; i < 3; i++)
			if (strcmp(nome, SERVONO[i]) == 0) {
				visti |= 1u << i;
				if (i == 0)
					*eboot = l;
			}
	return r == 0 && visti == 7u;
}

/* La copia in memoria, se è quella dell'elenco. IUP_OK con b da liberare. prova: di che copia è il conto dei tentativi, le prime
 * cifre dell'impronta e quando è stata messa sulla scheda (la data la cambia solo una reinstallazione di dreamware.vpk) */
static iup_esito copia_leggi(uint8_t **b, size_t *n, char prova[PROVA_MAX])
{
	uint8_t *t;
	size_t k;
	*b = NULL;
	int r = leggi(COPIA_ELENCO, 256, &t, &k);
	if (r == FILE_MANCA)
		return IUP_SENZA_COPIA;
	if (r != 0)
		return r == DIVERSO ? IUP_ROVINATA : IUP_SCHEDA;
	char testo[257], sha[65] = "";
	unsigned byte = 0;
	int fine = 0;
	memcpy(testo, t, k);
	testo[k] = '\0';
	free(t);
	if (sscanf(testo, "formato=1\nbyte=%u\nsha256=%64[0-9a-f]\n%n", &byte, sha, &fine) != 2 || fine != (int)k ||
	    strlen(sha) != 64 || byte > VPK_MAX) {
		DW_LOGW("update: elenco della copia non riconosciuto");
		return IUP_ROVINATA;
	}
	SceIoStat st;
	memset(&st, 0, sizeof(st));
	sceIoGetstat(COPIA_ELENCO, &st); /* non letta: tutti zeri, vale solo l'impronta */
	const SceDateTime *q = &st.st_ctime;
	snprintf(prova, PROVA_MAX, "%.16s%04u%02u%02u%02u%02u%02u", sha, q->year % 10000u, q->month % 100u, q->day % 100u,
	         q->hour % 100u, q->minute % 100u, q->second % 100u);
	r = leggi(COPIA_VPK, byte, b, n);
	if (r != 0)
		return r == FILE_MANCA || r == DIVERSO ? IUP_ROVINATA : IUP_SCHEDA;
	uint8_t h[DW_SHA256_SIZE];
	char hex[2 * DW_SHA256_SIZE + 1] = "";
	if (dw_sha256(*b, *n, h) == DW_OK)
		for (size_t i = 0; i < DW_SHA256_SIZE; i++)
			snprintf(hex + 2 * i, 3, "%02x", h[i]);
	if (*n == byte && strcmp(hex, sha) == 0)
		return IUP_OK;
	DW_LOGW("update: la copia non è quella della build (%u byte su %u)", (unsigned)*n, byte);
	free(*b);
	*b = NULL;
	return IUP_ROVINATA;
}

/* ------------------------------------------------------------ tentativi: "<quanti> <di che copia>" (copia_leggi) */

static int prove_leggi(const char *prova)
{
	uint8_t *t;
	size_t k;
	char s[PROVA_MAX] = "", testo[PROVE_BYTE + 1];
	int q = 0;
	if (leggi(PROVE, PROVE_BYTE, &t, &k) != 0)
		return 0;
	memcpy(testo, t, k);
	testo[k] = '\0';
	free(t);
	/* con un'altra copia, o reinstallata, si ricomincia da capo */
	return sscanf(testo, "%d %30[0-9a-f]", &q, s) == 2 && strcmp(s, prova) == 0 && q > 0 ? q : 0;
}

static bool prove_scrivi(int q, const char *prova)
{
	char t[PROVE_BYTE + 1];
	const int l = snprintf(t, sizeof(t), "%d %s\n", q, prova);
	return l > 0 && (size_t)l < sizeof(t) && scrivi(PROVE, (const uint8_t *)t, (size_t)l) == 0;
}

/* ------------------------------------------------------------ il sistema */

static void paf_scarica(void)
{
	SceSysmoduleOpt o;
	memset(&o, 0, sizeof(o));
	const int r = sceSysmoduleUnloadModuleInternalWithArg(SCE_SYSMODULE_INTERNAL_PAF, 0, NULL, &o);
	if (r < 0)
		DW_LOGW("update: ScePaf non scaricato (0x%08x)", (unsigned)r);
}

/* ScePromoterUtil vuole ScePaf, con i suoi argomenti (0x180000: la memoria che può prendere). 0 o il codice d'errore, e allora
 * non resta caricato niente. */
static int sistema_apri(void)
{
	static uint32_t arg[6] = {0x180000, 0xFFFFFFFFu, 0xFFFFFFFFu, 1, 0xFFFFFFFFu, 0xFFFFFFFFu};
	int avvio = -1;
	SceSysmoduleOpt o;
	o.flags = (int)sizeof(o);
	o.result = &avvio;
	o.unused[0] = o.unused[1] = -1;
	int r = sceSysmoduleLoadModuleInternalWithArg(SCE_SYSMODULE_INTERNAL_PAF, sizeof(arg), arg, &o);
	if (r < 0) {
		DW_LOGE("update: ScePaf non caricato (0x%08x, avvio 0x%08x)", (unsigned)r, (unsigned)avvio);
		return r;
	}
	r = sceSysmoduleLoadModuleInternal(SCE_SYSMODULE_INTERNAL_PROMOTER_UTIL);
	if (r >= 0) {
		r = scePromoterUtilityInit();
		if (r >= 0)
			return 0;
		sceSysmoduleUnloadModuleInternal(SCE_SYSMODULE_INTERNAL_PROMOTER_UTIL);
	}
	DW_LOGE("update: ScePromoterUtil non pronto (0x%08x)", (unsigned)r);
	paf_scarica();
	return r;
}

static void sistema_chiudi(void)
{
	const int e = scePromoterUtilityExit(), s = sceSysmoduleUnloadModuleInternal(SCE_SYSMODULE_INTERNAL_PROMOTER_UTIL);
	if (e < 0 || s < 0)
		DW_LOGW("update: chiusura di ScePromoterUtil 0x%08x, 0x%08x", (unsigned)e, (unsigned)s);
	paf_scarica();
}

/* La cartella di lavoro diventa l'app. 0 o il codice d'errore; con *tempo non ha risposto e può essere ancora al lavoro. */
static int promuovi(void (*giro)(void *), void *ctx, bool *tempo)
{
	int r = scePromoterUtilityPromotePkgWithRif(LAVORO, 0);
	*tempo = false;
	if (r < 0)
		return r;
	uint64_t prima = (uint64_t)sceKernelGetSystemTimeWide(), attesa = 0;
	for (;;) {
		int stato = 1;
		r = scePromoterUtilityGetState(&stato);
		if (r >= 0 && stato == 0)
			break;
		giro(ctx);
		sceKernelDelayThread(20 * 1000);
		const uint64_t ora = (uint64_t)sceKernelGetSystemTimeWide();
		attesa += ora - prima < ATTESA_PASSO_US ? ora - prima : ATTESA_PASSO_US;
		prima = ora;
		if (attesa > ATTESA_MAX_US) {
			*tempo = true;
			return r < 0 ? r : -1;
		}
	}
	int esito = 0;
	r = scePromoterUtilityGetResult(&esito);
	return r < 0 ? r : esito < 0 ? esito : 0;
}

/* ------------------------------------------------------------ tutto insieme */

/* I file della copia nella cartella di lavoro, che si svuota prima. Il sistema li vuole tutti lì, in una cartella scrivibile. */
static iup_esito prepara(const uint8_t *b, size_t n, void (*giro)(void *), void *ctx)
{
	if (!svuota_lavoro() || !fa_cartella(DW_OTA_DIR) || !fa_cartella(LAVORO))
		return IUP_SCHEDA;
	vpk z;
	char nome[NOME_MAX];
	const uint8_t *d;
	size_t l;
	int r = vpk_apri(&z, b, n) ? 1 : -1;
	while (r > 0 && (r = vpk_prossima(&z, nome, &d, &l)) > 0) {
		char p[PERCORSO_MAX];
		const size_t base = (size_t)snprintf(p, sizeof(p), "%s/%s", LAVORO, nome) - strlen(nome);
		for (char *s = strchr(p + base, '/'); s; s = strchr(s + 1, '/')) {
			*s = '\0';
			const bool ok = fa_cartella(p);
			*s = '/';
			if (!ok)
				return IUP_SCHEDA;
		}
		const int w = scrivi(p, d, l);
		if (w != 0)
			return w == SCHEDA_PIENA ? IUP_PIENA : IUP_SCHEDA;
		giro(ctx);
	}
	return r == 0 ? IUP_OK : IUP_ROVINATA;
}

/* eboot.bin di Dreamware Update: i suoi byte, FILE_MANCA o un altro errore */
static int64_t eboot_byte(void)
{
	SceIoStat st;
	memset(&st, 0, sizeof(st));
	const int r = sceIoGetstat(DW_AGG_EBOOT, &st);
	return r < 0 ? r : (int64_t)st.st_size;
}

bool iup_serve(void)
{
	const int64_t e = eboot_byte();
	if (e >= 0)
		return sceIoGetstat(PROVE, &(SceIoStat){0}) >= 0; /* il segno c'è ancora: l'altra volta non siamo arrivati in fondo */
	if (e != FILE_MANCA)
		DW_LOGW("update: non so se Dreamware Update c'è (0x%08x): lascio stare", (unsigned)e);
	return e == FILE_MANCA;
}

/* eboot.bin c'è ma il segno dei tentativi anche. O è stata installata a mano (anche un'altra versione: non si tocca), o la
 * corrente è mancata mentre il sistema lavorava, e allora i file possono esserci senza la bolla, o a metà: lo sa il sistema.
 * 1 = c'è davvero, 0 = no, -1 = non lo dice */
static int c_e_davvero(void)
{
	int x = 0;
	if (sistema_apri() < 0)
		return -1;
	const int r = scePromoterUtilityCheckExist(DW_AGG_TITLEID, &x);
	sistema_chiudi();
	DW_LOGI("update: Dreamware Update ha i file; per il sistema %s (0x%08x)",
	        r >= 0 ? "c'è" : r == APP_MANCA ? "non c'è" : "non si sa", (unsigned)r);
	return r >= 0 ? 1 : r == APP_MANCA ? 0 : -1;
}

bool iup_in_volo(void) { return g_in_volo; }

#if DW_STRUMENTI
void iup_chiedi(const char *titolo)
{
	int x = 0;
	if (g_in_volo || sistema_apri() < 0)
		return;
	const int r = scePromoterUtilityCheckExist(titolo, &x);
	sistema_chiudi();
	DW_LOGI("update: CheckExist di %.9s: 0x%08x (%d)", titolo, (unsigned)r, x);
}
#endif

static iup_esito installa(const uint8_t *b, size_t n, size_t eboot, int prove, const char *prova, void (*giro)(void *), void *ctx)
{
	SceIoDevInfo info;
	memset(&info, 0, sizeof(info));
	const int rd = sceIoDevctl("ux0:", 0x3001, NULL, 0, &info, sizeof(info)); /* spazio di ux0 (come VitaShell) */
	if (rd >= 0 && (uint64_t)info.free_size < 2u * (uint64_t)n + SPAZIO_MARGINE) {
		DW_LOGW("update: spazio libero %u KB", (unsigned)((uint64_t)info.free_size / 1024u));
		return IUP_PIENA;
	}
	const iup_esito e = prepara(b, n, giro, ctx);
	if (e != IUP_OK)
		return e;
	if (!prove_scrivi(prove + 1, prova)) /* senza il segno un blocco si ripeterebbe a ogni apertura */
		return IUP_SCHEDA;
	if (sistema_apri() < 0)
		return IUP_RIFIUTATA;
	const uint64_t t0 = (uint64_t)sceKernelGetSystemTimeWide();
	const int r = promuovi(giro, ctx, &g_in_volo);
	DW_LOGI("update: il sistema ha finito in %u ms: 0x%08x%s", (unsigned)(((uint64_t)sceKernelGetSystemTimeWide() - t0) / 1000u),
	        (unsigned)r, g_in_volo ? ", non risponde" : "");
	if (g_in_volo)
		return IUP_TEMPO;
	sistema_chiudi();
	return r == 0 && eboot_byte() == (int64_t)eboot ? IUP_OK : IUP_RIFIUTATA;
}

iup_esito iup_installa(void (*giro)(void *ctx), void *ctx)
{
	static const char *const NOMI[IUP_ESITI] = {"c'è",          "manca la copia",  "troppi tentativi", "copia rovinata",
	                                            "scheda piena", "errore di scheda", "rifiutata",        "nessuna risposta"};
	uint8_t *b;
	size_t n = 0, eboot = 0;
	char prova[PROVA_MAX];
	if (g_in_volo)
		return IUP_TEMPO;
	iup_esito e = copia_leggi(&b, &n, prova);
	if (e == IUP_OK && !vpk_guarda(b, n, &eboot))
		e = IUP_ROVINATA;
	const int64_t adesso = eboot_byte();
	const bool ha_i_file = adesso >= 0;
	bool finito = false; /* c'è e non c'è altro da guardare: via il segno dei tentativi */
	if (ha_i_file && e != IUP_OK) {
		/* senza la copia non si può né controllare né rifare; dopo un errore di lettura si riguarda all'apertura dopo */
		finito = e != IUP_SCHEDA;
		e = IUP_OK;
	} else if (!ha_i_file && adesso != FILE_MANCA) {
		e = IUP_SCHEDA;
	} else if (e == IUP_OK) {
		const int prove = prove_leggi(prova);
		if (prove >= IUP_PROVE_MAX) {
			finito = ha_i_file;
			e = ha_i_file ? IUP_OK : IUP_BASTA;
		} else {
			const int c = !ha_i_file ? 0 : prove_scrivi(prove + 1, prova) ? c_e_davvero() : -1;
			if (c == 0)
				e = installa(b, n, eboot, prove, prova, giro, ctx); /* il tentativo contato è sempre quello */
			finito = e == IUP_OK && c >= 0;
		}
		if (e != IUP_TEMPO) /* il sistema può star usando i file */
			svuota_lavoro();
	}
	if (finito) /* per ultimo: se la corrente manca prima, la volta dopo si ripassa di qui */
		sceIoRemove(PROVE);
	free(b);
	DW_LOGI("update: Dreamware Update: %s", NOMI[e]);
	return e;
}
