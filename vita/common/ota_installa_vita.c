/* SPDX-License-Identifier: AGPL-3.0-or-later
 * Dreamware — installazione degli aggiornamenti OTA sulla PSVITA (vedi ota_installa_vita.h): sceIo dietro la
 * guardia di ota_percorsi.h, per il motore del core, e il registro ota.log.
 */
#include "ota_installa_vita.h"

#include "file_sicuro.h"

#include "dw/log.h"

#include <psp2/appmgr.h>
#include <psp2/ctrl.h>
#include <psp2/display.h>
#include <psp2/io/dirent.h>
#include <psp2/io/fcntl.h>
#include <psp2/io/stat.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/kernel/sysmem.h>
#include <psp2/kernel/threadmgr.h>
#include <psp2/rtc.h>

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define FILE_MANCA ((int)0x80010002)  /* non c'è */
#define FILE_ESISTE ((int)0x80010011) /* c'è già (mkdir) */
#define ERRORE_IO ((int)0x80010005)
#define PEZZO (64 * 1024) /* letture e copie */
#define VOCI_MAX 96       /* voci di una cartella da svuotare (32 file per app, più i .part e le cartelle) */
#define VOCE_MAX 80
#define CODA_MAX 2048        /* righe in sospeso nella zona critica */
#define RIGA_MAX 400
#define DWBOOT_TESTA 8192
#define DWBOOT_FINE 24576
#define DWBOOT_COPIA 2048

static dw_oi_chi g_chi = DW_OI_CLIENT;
static dw_oi_fs g_fs;
static uint8_t *g_buf;    /* PEZZO byte */
static uint32_t g_ult_us; /* durata dell'ultima operazione */
static dwi_gancio_op g_su_op;
static dwi_gancio_voce g_su_voce;
static void *g_gancio_ctx;
static char g_coda[CODA_MAX];
static size_t g_coda_n;
static char g_sono[96]; /* dwi_log_chi_sono */
static bool g_detto;    /* già scritta in questa apertura */

static uint64_t sys_us(void) { return (uint64_t)sceKernelGetSystemTimeWide(); }

static uint64_t rtc_us(void)
{
	SceRtcTick t;
	memset(&t, 0, sizeof(t));
	sceRtcGetCurrentTick(&t);
	return (uint64_t)t.tick;
}

/* ------------------------------------------------------------ registro ota.log */

/* "[s,d s] cliente|aggiorna <testo>\n" in r: lunghezza, 0 se non riesce */
static size_t riga_log(char *r, size_t cap, const char *testo)
{
	uint64_t up = sys_us();
	int n = snprintf(r, cap, "[%u,%u s] %s %s\n", (unsigned)(up / 1000000), (unsigned)(up / 100000 % 10),
	                 g_chi == DW_OI_AGGIORNA ? "aggiorna" : "cliente", testo);
	return n <= 0 ? 0 : (size_t)n < cap ? (size_t)n : cap - 1;
}

void dwi_log_chi_sono(const char *testo) { dw_strlcpy(g_sono, testo, sizeof(g_sono)); }

/* righe in coda in fondo a ota.log; oltre DW_OI_LOG_MAX il file diventa ota.log.1 */
void dwi_log_scrivi(void)
{
	if (g_coda_n == 0)
		return;
	size_t n = g_coda_n;
	g_coda_n = 0;
	SceIoStat st;
	bool nuovo = sceIoGetstat(DW_OI_LOG, &st) < 0;
	if (!nuovo && (uint64_t)st.st_size + n > DW_OI_LOG_MAX) {
		sceIoRemove(DW_OI_LOG_1);
		sceIoRename(DW_OI_LOG, DW_OI_LOG_1);
		nuovo = true;
	}
	SceUID fd = sceIoOpen(DW_OI_LOG, SCE_O_WRONLY | SCE_O_CREAT | SCE_O_APPEND, 0666);
	if (fd < 0) {
		sceIoMkdir(DW_OTA_DIR, 0777); /* la prima volta la cartella può mancare */
		fd = sceIoOpen(DW_OI_LOG, SCE_O_WRONLY | SCE_O_CREAT | SCE_O_APPEND, 0666);
	}
	if (fd < 0)
		return; /* scheda piena o non scrivibile: resta il registro di Dreamware */
	if (g_sono[0] && (nuovo || !g_detto)) {
		char r[sizeof(g_sono) + 48];
		sceIoWrite(fd, r, (SceSize)riga_log(r, sizeof(r), g_sono));
		g_detto = true;
	}
	sceIoWrite(fd, g_coda, (SceSize)n);
	sceIoSyncByFd(fd, 0);
	sceIoClose(fd);
}

static void log_v(bool adesso, const char *fmt, va_list ap)
{
	char t[RIGA_MAX], r[RIGA_MAX + 48];
	vsnprintf(t, sizeof(t), fmt, ap);
	DW_LOGI("ota: %s", t);
	size_t l = riga_log(r, sizeof(r), t);
	if (l == 0)
		return;
	if (g_coda_n + l > sizeof(g_coda)) {
		if (!adesso)
			return; /* zona critica: meglio perdere una riga che scrivere */
		dwi_log_scrivi();
	}
	memcpy(g_coda + g_coda_n, r, l);
	g_coda_n += l;
	if (adesso)
		dwi_log_scrivi();
}

void dwi_log(const char *fmt, ...)
{
	va_list ap;
	va_start(ap, fmt);
	log_v(true, fmt, ap);
	va_end(ap);
}

static void log_dopo(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
static void log_dopo(const char *fmt, ...) /* zona critica: solo in memoria */
{
	va_list ap;
	va_start(ap, fmt);
	log_v(false, fmt, ap);
	va_end(ap);
}

/* percorso senza la parte uguale per tutti */
static const char *corto(const char *p)
{
	size_t l = strlen(DW_OTA_DIR "/");
	return !p ? "" : strncmp(p, DW_OTA_DIR "/", l) == 0 ? p + l : p;
}

static int rifiuta(const char *cosa, const char *p)
{
	dwi_log("RIFIUTATO dalla guardia: %s %.200s", cosa, p ? p : "(nessuno)");
	return DWI_RIFIUTATO;
}

/* ------------------------------------------------------------ file */

static int leggi_stat(const char *p, uint64_t *byte, bool *cartella)
{
	SceIoStat st;
	memset(&st, 0, sizeof(st));
	int r = sceIoGetstat(p, &st);
	if (r == FILE_MANCA)
		return DW_OI_FS_ASSENTE;
	if (r < 0)
		return r;
	bool d = SCE_S_ISDIR(st.st_mode);
	if (byte)
		*byte = d ? 0 : (uint64_t)st.st_size;
	if (cartella)
		*cartella = d;
	return 0;
}

static int fs_stat(void *ctx, const char *p, uint64_t *byte)
{
	(void)ctx;
	if (!dw_oi_lettura_ok(g_chi, p) && !dw_oi_cartella_ok(g_chi, p))
		return rifiuta("stat", p);
	return leggi_stat(p, byte, NULL);
}

static int fs_sha(void *ctx, const char *p, uint64_t *byte, uint8_t sha[DW_SHA256_SIZE])
{
	(void)ctx;
	if (!dw_oi_lettura_ok(g_chi, p))
		return rifiuta("impronta", p);
	if (!g_buf)
		return -1;
	SceUID fd = sceIoOpen(p, SCE_O_RDONLY, 0);
	if (fd < 0)
		return fd == FILE_MANCA ? DW_OI_FS_ASSENTE : fd;
	dw_sha256_ctx c;
	uint64_t tot = 0;
	int r = dw_sha256_init(&c) == DW_OK ? 0 : -1;
	while (r == 0) {
		int n = sceIoRead(fd, g_buf, PEZZO);
		if (n < 0)
			r = n;
		if (n <= 0)
			break;
		if (dw_sha256_update(&c, g_buf, (size_t)n) != DW_OK)
			r = -1;
		tot += (uint64_t)n;
	}
	sceIoClose(fd);
	if (r == 0 && dw_sha256_finish(&c, sha) != DW_OK)
		r = -1;
	if (byte)
		*byte = tot;
	return r;
}

/* i file scritti con dwf_salva: se mancano vale il loro .tmp */
static bool salvato(const char *p)
{
	static const char *const S[] = {DW_OI_GIORNALE, DW_OI_RICHIESTA,          DW_OI_ELENCO,        DW_OI_ELENCO_NUOVO,
	                                DW_OTA_IN_PROVA, DW_OTA_SCARICO_MANIFESTO, DW_OTA_SCARICO_FIRMA, DW_OTA_PRONTO};
	for (size_t i = 0; i < sizeof(S) / sizeof(S[0]); i++)
		if (strcmp(p, S[i]) == 0)
			return true;
	return false;
}

static int fs_leggi(void *ctx, const char *p, char *buf, size_t cap, size_t *n)
{
	(void)ctx;
	*n = 0;
	if (!dw_oi_lettura_ok(g_chi, p))
		return rifiuta("lettura", p);
	char tmp[DWF_PERCORSO_MAX];
	if (salvato(p) && leggi_stat(p, NULL, NULL) == DW_OI_FS_ASSENTE) {
		if ((size_t)snprintf(tmp, sizeof(tmp), "%s.tmp", p) >= sizeof(tmp))
			return DWI_RIFIUTATO;
		p = tmp; /* qui non si rinomina: per il giornale lo fa il motore, se il testo è buono */
	}
	SceUID fd = sceIoOpen(p, SCE_O_RDONLY, 0);
	if (fd < 0)
		return fd == FILE_MANCA ? DW_OI_FS_ASSENTE : fd;
	size_t tot = 0;
	int r = 0;
	for (;;) {
		char di_piu;
		bool pieno = tot == cap;
		int k = sceIoRead(fd, pieno ? &di_piu : buf + tot, pieno ? 1 : (SceSize)(cap - tot));
		if (k < 0)
			r = k;
		else if (k > 0 && pieno)
			r = ERRORE_IO; /* più lungo del massimo */
		if (k <= 0 || pieno)
			break;
		tot += (size_t)k;
	}
	sceIoClose(fd);
	if (r == 0)
		*n = tot;
	return r;
}

static int fs_copia(void *ctx, const char *da, const char *a)
{
	(void)ctx;
	uint64_t t0 = sys_us();
	int r = 0;
	if (!dw_oi_lettura_ok(g_chi, da))
		return rifiuta("copia da", da);
	if (!dw_oi_scrittura_ok(g_chi, a))
		return rifiuta("copia in", a);
	if (!g_buf)
		return -1;
	SceUID fi = sceIoOpen(da, SCE_O_RDONLY, 0);
	if (fi < 0)
		return fi;
	SceUID fo = sceIoOpen(a, SCE_O_WRONLY | SCE_O_CREAT | SCE_O_TRUNC, 0666);
	if (fo < 0) {
		sceIoClose(fi);
		return fo;
	}
	for (;;) {
		int n = sceIoRead(fi, g_buf, PEZZO);
		if (n < 0)
			r = n;
		if (n <= 0)
			break;
		int f = 0;
		while (f < n) {
			int w = sceIoWrite(fo, g_buf + f, (SceSize)(n - f));
			if (w <= 0) {
				r = w < 0 ? w : ERRORE_IO; /* scheda piena */
				break;
			}
			f += w;
		}
		if (r != 0)
			break;
	}
	int s = sceIoSyncByFd(fo, 0), cl = sceIoClose(fo);
	sceIoClose(fi);
	g_ult_us = (uint32_t)(sys_us() - t0);
	return r != 0 ? r : s < 0 ? s : cl < 0 ? cl : 0;
}

static int fs_rinomina(void *ctx, const char *da, const char *a)
{
	(void)ctx;
	if (!dw_oi_sorgente_ok(g_chi, da))
		return rifiuta("rinomina di", da);
	if (!dw_oi_scrittura_ok(g_chi, a))
		return rifiuta("rinomina in", a);
	uint64_t t0 = sys_us();
	int r = sceIoRename(da, a);
	g_ult_us = (uint32_t)(sys_us() - t0);
	return r < 0 ? r : 0;
}

static int fs_cancella(void *ctx, const char *p)
{
	(void)ctx;
	if (!dw_oi_rimozione_ok(g_chi, p))
		return rifiuta("cancellazione di", p);
	uint64_t t0 = sys_us();
	int r = sceIoRemove(p);
	g_ult_us = (uint32_t)(sys_us() - t0);
	return r < 0 && r != FILE_MANCA ? r : 0;
}

static int fs_mkdir(void *ctx, const char *p)
{
	(void)ctx;
	if (!dw_oi_cartella_ok(g_chi, p))
		return rifiuta("cartella", p);
	uint64_t t0 = sys_us();
	int r = sceIoMkdir(p, 0777);
	g_ult_us = (uint32_t)(sys_us() - t0);
	return r < 0 && r != FILE_ESISTE ? r : 0;
}

/* toglie il contenuto di dir (solo i nomi ammessi) e poi dir; prof: sottocartelle ancora permesse */
static int svuota(const char *dir, int prof)
{
	char(*nomi)[VOCE_MAX] = (char(*)[VOCE_MAX])malloc(VOCI_MAX * VOCE_MAX);
	bool *cartella = (bool *)malloc(VOCI_MAX * sizeof(bool));
	SceUID d = nomi && cartella ? sceIoDopen(dir) : -1;
	if (d < 0) {
		free(nomi);
		free(cartella);
		return d == FILE_MANCA ? 0 : d;
	}
	/* prima tutti i nomi, poi le cancellazioni (mai mentre la cartella si legge) */
	int n = 0;
	SceIoDirent de;
	memset(&de, 0, sizeof(de));
	while (sceIoDread(d, &de) > 0) {
		size_t l = strlen(de.d_name);
		if (n < VOCI_MAX && l > 0 && l < VOCE_MAX) {
			memcpy(nomi[n], de.d_name, l + 1);
			cartella[n] = SCE_S_ISDIR(de.d_stat.st_mode);
			n++;
		}
		memset(&de, 0, sizeof(de));
	}
	sceIoDclose(d);
	for (int giro = 0; giro < 2; giro++) /* prima le sottocartelle, poi i file accanto */
		for (int i = 0; i < n; i++) {
			char p[DWF_PERCORSO_MAX];
			bool ok = (size_t)snprintf(p, sizeof(p), "%s/%s", dir, nomi[i]) < sizeof(p);
			if (cartella[i] != (giro == 0))
				continue;
			if (ok && cartella[i] && prof > 0 && dw_oi_cartella_ok(g_chi, p))
				svuota(p, prof - 1);
			else if (ok && !cartella[i] && dw_oi_rimozione_ok(g_chi, p))
				sceIoRemove(p);
			else
				dwi_log("%s: una voce fuori dall'elenco chiuso resta dov'è", corto(dir));
		}
	free(nomi);
	free(cartella);
	int r = sceIoRmdir(dir);
	return r < 0 && r != FILE_MANCA ? r : 0;
}

static int fs_svuota(void *ctx, const char *dir)
{
	(void)ctx;
	/* solo i tre alberi di ux0:data/dreamware-ota, mai una cartella delle app */
	if (strcmp(dir, DW_OTA_SCARICO) != 0 && strcmp(dir, DW_OI_PRECEDENTE) != 0 && strcmp(dir, DW_OI_PRECEDENTE_NUOVA) != 0)
		return rifiuta("svuota", dir);
	if (!dw_oi_cartella_ok(g_chi, dir))
		return rifiuta("svuota", dir);
	uint64_t t0 = sys_us();
	int r = svuota(dir, 2);
	g_ult_us = (uint32_t)(sys_us() - t0);
	return r;
}

static int fs_salva(void *ctx, const char *p, const void *d, size_t n)
{
	(void)ctx;
	char tmp[DWF_PERCORSO_MAX];
	if ((size_t)snprintf(tmp, sizeof(tmp), "%s.tmp", p) >= sizeof(tmp) || !dw_oi_scrittura_ok(g_chi, p) ||
	    !dw_oi_scrittura_ok(g_chi, tmp))
		return rifiuta("salvataggio", p);
	uint64_t t0 = sys_us();
	bool ok = dwf_salva(p, d, n);
	g_ult_us = (uint32_t)(sys_us() - t0);
	return ok ? 0 : ERRORE_IO;
}

static void fs_dopo_op(void *ctx, const dw_oi_op *op)
{
	(void)ctx;
	char a[DW_OI_PERCORSO_MAX + 8] = "";
	if (op->a)
		snprintf(a, sizeof(a), " -> %s", corto(op->a));
	log_dopo("op %u: %s %s%s = 0x%x (%u,%u ms)", op->k, dw_oi_op_nome(op->tipo), corto(op->da), a, (unsigned)op->esito,
	         (unsigned)(g_ult_us / 1000), (unsigned)(g_ult_us / 100 % 10));
	if (!op->zona_critica)
		dwi_log_scrivi();
	if (g_su_op)
		g_su_op(g_gancio_ctx, op, g_ult_us);
}

static void fs_su_voce(void *ctx, unsigned i, unsigned n, const dw_oi_voce *v, const dw_oi_stato_voce *s, bool avanti)
{
	(void)ctx;
	dwi_log("file %u/%u %s %s%s: %s (%s, %s, %s)", i, n, dw_ota_app_nome(v->app), v->nome, avanti ? "" : " (ritorno)",
	        dw_oi_classe_nome(s->classe), dw_oi_posto_nome(s->inst), dw_oi_posto_nome(s->prec),
	        dw_oi_posto_nome(s->scar));
	if (g_su_voce)
		g_su_voce(g_gancio_ctx, i, n, v, s, avanti);
}

/* ------------------------------------------------------------ motore */

dw_oi_fs *dwi_fs(dw_oi_chi chi)
{
	g_chi = chi;
	if (!g_fs.lavoro)
		g_fs.lavoro = (dw_oi_lavoro *)malloc(sizeof(dw_oi_lavoro));
	if (!g_buf)
		g_buf = (uint8_t *)malloc(PEZZO);
	if (!g_fs.lavoro || !g_buf) {
		dwi_log("memoria insufficiente per l'aggiornamento");
		dwi_libera();
		return NULL;
	}
	if (!g_fs.stat) {
		g_fs.stat = fs_stat;
		g_fs.sha = fs_sha;
		g_fs.leggi = fs_leggi;
		g_fs.copia = fs_copia;
		g_fs.rinomina = fs_rinomina;
		g_fs.cancella = fs_cancella;
		g_fs.mkdir = fs_mkdir;
		g_fs.salva = fs_salva;
		g_fs.svuota = fs_svuota;
		g_fs.dopo_op = fs_dopo_op;
		g_fs.su_voce = fs_su_voce;
		sceIoMkdir(DW_OTA_DIR, 0777); /* se c'è già l'errore è innocuo */
	}
	return &g_fs;
}

void dwi_libera(void)
{
	dwi_log_scrivi();
	free(g_fs.lavoro);
	g_fs.lavoro = NULL;
	free(g_buf);
	g_buf = NULL;
}

void dwi_aggancio(dwi_gancio_op su_op, dwi_gancio_voce su_voce, void *ctx)
{
	g_su_op = su_op;
	g_su_voce = su_voce;
	g_gancio_ctx = ctx;
}

/* il motore con l'identità già scelta */
static dw_oi_fs *fs(void) { return dwi_fs(g_chi); }

/* ------------------------------------------------------------ file piccoli */

int dwi_giornale_leggi(dw_oi_giornale *g)
{
	dw_oi_fs *f = fs();
	return f ? dw_oi_giornale_carica(f, dw_oi_cartelle_psvita(), g) : -1;
}

bool dwi_giornale_salva(const dw_oi_giornale *g)
{
	dw_oi_fs *f = fs();
	return f && dw_oi_giornale_salva(f, dw_oi_cartelle_psvita(), g);
}

bool dwi_elenco_leggi(dw_oi_giornale *g)
{
	dw_oi_fs *f = fs();
	return f && dw_oi_elenco_carica(f, dw_oi_cartelle_psvita(), g);
}

int dwi_leggi_file(const char *p, void *buf, size_t cap, size_t *n)
{
	size_t qui = 0;
	return fs_leggi(NULL, p, (char *)buf, cap, n ? n : &qui);
}

bool dwi_salva_verificato(const char *p, const void *d, size_t n)
{
	dw_oi_fs *f = fs();
	return f && dw_oi_salva_verificato(f, p, d, n);
}

bool dwi_togli_verificato(const char *p)
{
	dw_oi_fs *f = fs();
	return f && dw_oi_togli_verificato(f, p);
}

bool dwi_svuota(const char *dir)
{
	return leggi_stat(dir, NULL, NULL) == DW_OI_FS_ASSENTE || fs_svuota(NULL, dir) == 0;
}

bool dwi_esiste(const char *p) { return fs_stat(NULL, p, NULL) != DW_OI_FS_ASSENTE; }

int dwi_sha_file(const char *p, uint64_t *byte, uint8_t sha[DW_SHA256_SIZE])
{
	return fs() ? fs_sha(NULL, p, byte, sha) : -1;
}

/* ------------------------------------------------------------ passaggio */

bool dwi_richiesta_scrivi(dw_oi_modo modo, dw_oi_causa causa, const uint8_t id[DW_SHA256_SIZE])
{
	dw_oi_richiesta r;
	memset(&r, 0, sizeof(r));
	r.modo = modo;
	r.causa = causa;
	if (id)
		memcpy(r.id, id, sizeof(r.id));
	r.t0a = sys_us();
	r.rtc0 = rtc_us();
	r.pid_client = (uint32_t)sceKernelGetProcessId();
	char t[DW_OI_RICHIESTA_TESTO_MAX];
	size_t n = dw_oi_richiesta_testo(&r, t, sizeof(t));
	return n > 0 && dwi_salva_verificato(DW_OI_RICHIESTA, t, n);
}

/* Il segno lo legge dwboot mentre Dreamware è aperto: scritto direttamente (dwboot non conosce i .tmp) e riletto. */
bool dwi_segno_scrivi(const char *da)
{
	char t[160], l[160];
	if (!dw_oi_scrittura_ok(g_chi, DW_OTA_IN_CORSO))
		return false;
	int n = snprintf(t, sizeof(t), "%llu\nrtc=%llu\nda=%.80s\n", (unsigned long long)sys_us(), (unsigned long long)rtc_us(),
	                 da ? da : "");
	if (n <= 0 || (size_t)n >= sizeof(t))
		return false;
	SceUID fd = sceIoOpen(DW_OTA_IN_CORSO, SCE_O_WRONLY | SCE_O_CREAT | SCE_O_TRUNC, 0666);
	if (fd < 0)
		return false;
	int w = sceIoWrite(fd, t, (SceSize)n), s = sceIoSyncByFd(fd, 0), c = sceIoClose(fd);
	size_t letti = 0;
	return w == n && s >= 0 && c >= 0 && fs_leggi(NULL, DW_OTA_IN_CORSO, l, sizeof(l), &letti) == 0 &&
	       letti == (size_t)n && memcmp(t, l, letti) == 0;
}

dwi_richiesta_esito dwi_richiesta_prendi(dw_oi_richiesta *r)
{
	char t[DW_OI_RICHIESTA_TESTO_MAX];
	size_t n = 0;
	int l = fs_leggi(NULL, DW_OI_RICHIESTA, t, sizeof(t), &n);
	if (l == DW_OI_FS_ASSENTE)
		return DWI_RICHIESTA_NESSUNA;
	bool buona = l == 0 && dw_oi_richiesta_leggi(t, n, r);
	/* prima via il .tmp: da solo verrebbe riletto come una richiesta nuova */
	fs_cancella(NULL, DW_OI_RICHIESTA ".tmp");
	fs_cancella(NULL, DW_OI_RICHIESTA);
	if (leggi_stat(DW_OI_RICHIESTA, NULL, NULL) != DW_OI_FS_ASSENTE ||
	    leggi_stat(DW_OI_RICHIESTA ".tmp", NULL, NULL) != DW_OI_FS_ASSENTE)
		return DWI_RICHIESTA_NON_TOLTA;
	if (!buona)
		return DWI_RICHIESTA_ILLEGGIBILE;
	return dw_oi_richiesta_fresca(r, rtc_us()) ? DWI_RICHIESTA_BUONA : DWI_RICHIESTA_VECCHIA;
}

bool dwi_in_prova_scrivi(const dw_oi_giornale *g)
{
	dw_oi_fs *f = fs();
	return f && dw_oi_in_prova_salva(f, dw_oi_cartelle_psvita(), g);
}

bool dwi_in_prova_togli(void) { return dwi_togli_verificato(DW_OTA_IN_PROVA); }

bool dwi_app_chiusa(const char *titleid, unsigned attesa_ms)
{
	for (unsigned ms = 0;; ms += 100) {
		SceUID pid = 0;
		int r = sceAppMgrGetIdByName(&pid, titleid);
		if (r == DW_APPMGR_NON_TROVATA)
			return true;
		if (ms >= attesa_ms) {
			dwi_log("%s ancora aperta dopo %u ms (0x%08x, pid 0x%08x)", titleid, ms, (unsigned)r, (unsigned)pid);
			return false;
		}
		sceKernelDelayThread(100 * 1000);
	}
}

/* ------------------------------------------------------------ registro di dwboot */

/* fino a testa byte dall'inizio e fine byte dalla fine, uniti da un a capo se in mezzo manca qualcosa; byte messi
 * in b (grande testa + 1 + fine) o errore */
static int dwboot_testo(char *b, size_t testa, size_t fine)
{
	if (!dw_oi_lettura_ok(g_chi, DW_OI_DWBOOT_LOG))
		return DWI_RIFIUTATO;
	SceIoStat st;
	memset(&st, 0, sizeof(st));
	int r = sceIoGetstat(DW_OI_DWBOOT_LOG, &st);
	SceUID fd = r < 0 ? r : sceIoOpen(DW_OI_DWBOOT_LOG, SCE_O_RDONLY, 0);
	if (fd < 0)
		return fd;
	uint64_t size = (uint64_t)st.st_size;
	size_t n = 0, meta = size > testa + fine ? testa : testa + fine;
	for (int giro = 0; giro < 2; giro++) {
		while (n < meta) {
			int k = sceIoRead(fd, b + n, (SceSize)(meta - n));
			if (k <= 0)
				break;
			n += (size_t)k;
		}
		if (size <= testa + fine || giro == 1)
			break;
		if (testa)
			b[n++] = '\n';
		sceIoLseek(fd, (SceOff)(size - fine), SCE_SEEK_SET);
		meta = n + fine;
	}
	sceIoClose(fd);
	return (int)n;
}

bool dwi_dwboot_leggi(dw_oi_dwboot *s)
{
	memset(s, 0, sizeof(*s));
	char *b = (char *)malloc(DWBOOT_TESTA + 1 + DWBOOT_FINE);
	if (!b)
		return false;
	int n = dwboot_testo(b, DWBOOT_TESTA, DWBOOT_FINE);
	/* l'ora si prende dopo la lettura: una riga appena scritta non deve sembrare del futuro */
	bool ok = n > 0 && dw_oi_dwboot_stato(b, (size_t)n, sys_us(), s);
	free(b);
	return ok;
}

bool dwi_dwboot_manca(void)
{
	SceIoStat st;
	return dw_oi_lettura_ok(g_chi, DW_OI_DWBOOT_LOG) && sceIoGetstat(DW_OI_DWBOOT_LOG, &st) == FILE_MANCA;
}

bool dwi_dwboot_di_adesso(uint64_t margine)
{
	SceIoStat st;
	SceDateTime adesso;
	SceRtcTick data, ora;
	if (!dw_oi_lettura_ok(g_chi, DW_OI_DWBOOT_LOG) || sceIoGetstat(DW_OI_DWBOOT_LOG, &st) < 0 ||
	    sceRtcGetTick(&st.st_mtime, &data) < 0)
		return false;
	/* le date dei file sono in UTC (misura M1 della tappa 5) */
	if (sceRtcGetCurrentClock(&adesso, 0) < 0 || sceRtcGetTick(&adesso, &ora) < 0)
		return false;
	return dw_oi_registro_di_adesso((uint64_t)data.tick, (uint64_t)ora.tick, sys_us(), margine);
}

void dwi_log_dwboot(void)
{
	char b[DWBOOT_COPIA + 1];
	int n = dwboot_testo(b, 0, DWBOOT_COPIA);
	if (n <= 0) {
		dwi_log("dwboot.log non letto (0x%08x)", (unsigned)n);
		return;
	}
	b[n] = '\0';
	dwi_log("fine di dwboot.log:");
	for (char *p = b, *e; p && *p; p = e ? e + 1 : NULL) {
		e = strchr(p, '\n');
		if (e)
			*e = '\0';
		if (*p == '[') /* la prima può essere tagliata */
			dwi_log("  %.300s", p);
	}
}

/* ------------------------------------------------------------ apertura dell'altra app */

#define LANCIO_FLAG DW_LANCIO_FLAG_RIPIEGO /* 0xFFFFF due volte, come VitaShell: senza un'immagine sullo schermo
                                            * si può ancora perdere (M3: 2 su 11), con dwi_fondo mai (0 su 8) */

bool dwi_apri_app(const char *uri, int *r1, int *r2)
{
	sceKernelDelayThread(10000);
	*r1 = sceAppMgrLaunchAppByUri(LANCIO_FLAG, (char *)uri);
	sceKernelDelayThread(10000);
	*r2 = sceAppMgrLaunchAppByUri(LANCIO_FLAG, (char *)uri);
	return *r1 >= 0 || *r2 >= 0;
}

#define FONDO_W 960
#define FONDO_H 544
#define FONDO_BYTE (2 * 1024 * 1024)
#define FONDO_COLORE 0xFF383534u /* RGB 52, 53, 56: COL_BG di vita/aggiorna/schermo.c */

void dwi_fondo(bool si)
{
	static SceUID blk = -1;
	if (!si) {
		if (blk < 0)
			return;
		sceDisplaySetFrameBuf(NULL, SCE_DISPLAY_SETBUF_NEXTFRAME);
		sceDisplayWaitVblankStart();
		sceDisplayWaitVblankStart();
		sceKernelFreeMemBlock(blk);
		blk = -1;
		return;
	}
	if (blk >= 0)
		return;
	void *base = NULL;
	blk = sceKernelAllocMemBlock("ota_fondo", SCE_KERNEL_MEMBLOCK_TYPE_USER_CDRAM_RW, FONDO_BYTE, NULL);
	if (blk < 0)
		return;
	if (sceKernelGetMemBlockBase(blk, &base) < 0) {
		sceKernelFreeMemBlock(blk);
		blk = -1;
		return;
	}
	for (int i = 0; i < FONDO_W * FONDO_H; i++)
		((uint32_t *)base)[i] = FONDO_COLORE;
	SceDisplayFrameBuf fb;
	memset(&fb, 0, sizeof(fb));
	fb.size = sizeof(fb);
	fb.base = base;
	fb.pitch = fb.width = FONDO_W;
	fb.height = FONDO_H;
	fb.pixelformat = SCE_DISPLAY_PIXELFORMAT_A8B8G8R8;
	sceDisplaySetFrameBuf(&fb, SCE_DISPLAY_SETBUF_NEXTFRAME);
}

/* ------------------------------------------------------------ tasti */

bool dwi_attesa_l(uint32_t ms)
{
	for (uint64_t fine = sceKernelGetProcessTimeWide() + ms * 1000ull;;) {
		SceCtrlData pad;
		memset(&pad, 0, sizeof(pad));
		if (sceCtrlPeekBufferPositive(0, &pad, 1) > 0 && (pad.buttons & SCE_CTRL_LTRIGGER))
			return true;
		if (sceKernelGetProcessTimeWide() >= fine)
			return false;
		sceKernelDelayThread(20000);
	}
}
