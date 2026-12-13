/* SPDX-License-Identifier: AGPL-3.0-or-later
 * Dreamware — comandi "otaprova" dal PC (SOLO SVILUPPO, vedi otaprova.h): le prove della
 * sezione 7 di research_notes/Aggiornamenti OTA sulla PSVITA di sviluppo.
 *
 * Sicurezza:
 * - ogni accesso ai file passa dalla guardia dei percorsi qui sotto (ota_open, ota_remove,
 *   ota_rename, ota_mkdir): si scrive solo nella cartella di prova (nomi "otaprova*"),
 *   nella cartella dell'app solo cinque nomi fissi e nella cartella vera degli aggiornamenti
 *   (ux0:data/dreamware-ota) solo i tre segni di dwboot_ota.h; si legge in più un elenco fisso
 *   di file di app0: e il registro di dwboot (non è un segreto);
 * - eccezioni, solo nella build di sviluppo: lo stato vero della verifica dei manifesti
 *   (serie_vista.txt, revocate.txt e i loro .tmp in ux0:data/dreamware-ota) lo legge e lo scrive
 *   vita/common/ota_stato_vita.c con sceIo diretto, chiamato solo da "otaprova manifesto" e
 *   "otaprova scarica" dopo il controllo dei percorsi esatti con la guardia (lettura; scrittura solo
 *   con salva=1, e solo dopo un manifesto che passa tutti i controlli); "pulisci" lo lascia. Dalla
 *   tappa 6 "otaprova scarica" chiama il codice vero (ota_rete.c, con la guardia di ota_percorsi.h), dal thread
 *   della prova: scrive nella cartella di scarico (ux0:data/dreamware-ota/scarico: solo manifest.txt,
 *   manifest.sig, pronto.txt e <app>/<nome> con i nomi dell'elenco chiuso, più .part) e legge, senza mai
 *   scriverli, i file installati delle due app con quei nomi. Dalla tappa 4
 *   "installa" e "ripristina" chiamano il codice vero (ota_installa.c, con la guardia di ota_percorsi.h), dal
 *   thread principale; "misura-agg" scrive due nomi di prova esatti nella cartella di DRMW00002 (ot4_m2_ok);
 *   "ota-pulisci conferma=1" toglie giornale, copie, scarico e segni con le funzioni vere (dwi_*);
 * - nessun file della cartella dei dati veri di Dreamware si apre mai (né segreti né
 *   impostazioni);
 * - niente in gioco: solo il dispatcher del menu chiama questi comandi; una partita che
 *   parte ferma la prova (dwota_stop_for_game) e, se la prova non si ferma in 2 s, non
 *   parte; il thread sta sul core 0, a priorità
 *   bassa, e controlla l'arresto almeno ogni 256 KiB di impronta, a ogni blocco di copia,
 *   ogni 50 ms delle pause, prima di ogni caso di "vettori" e, negli scaricamenti di "scarica",
 *   ogni 100 ms delle attese di rete (anche con i byte a gocce), dopo ogni pezzo ricevuto e ogni
 *   32 KiB della rilettura di un .part da riprendere (dw_scarico_tls_annulla; il DNS no, fino a
 *   ~4 s: una partita che parte in quel momento aspetta 2 s e poi non parte, come sempre).
 *
 * Tempi nel registro in ms con un decimale; istanti come "[s,d s]" dall'accensione (lo
 * stesso orologio del registro di dwboot).
 */
#include "otaprova.h"

#include "dwboot_ota.h" /* segni degli aggiornamenti (plugins/dwboot) */
#include "otaprova_comune.h"
#include "otaprova_guardia.h"

#include "devlink.h"
#include "dw/common.h"
#include "dw/crypto.h"
#include "dw/log.h"
#include "dw/ota_manifesto.h"
#include "dw/probe.h"
#include "dw_versione.h"    /* DW_SERIE e DW_BUILD_SVILUPPO (generato da CMake) */
#include "ota_installa.h"   /* tappa 4: installazione vera, R8 (dwo_scarico_libero) */
#include "ota_rete.h"       /* tappa 6: ricerca e scaricamento veri ("otaprova scarica"), impronte dei file */
#include "ota_stato_vita.h" /* stato OTA in ux0:data/dreamware-ota (tappa 2) */
#if DW_BUILD_SVILUPPO
#include "diario_rete.h"        /* "otaprova diario" */
#include "otaprova_diario.h"    /* nomi dei suoi file, per "pulisci" */
#include "otaprova_tappa4.h"    /* tappa 4: interruzioni, guasti, misure M1 e M2 */
#include "dw/ota_piano.h"       /* tappa 3: indirizzi dei canali, condizioni, stato "pronto" */
#include "ota_condizioni.h"     /* tappa 3: Wi-Fi, batteria, spazio */
#include "ota_vettori_esegui.h" /* core/tests: i vettori dei test sul PC ("otaprova vettori") */
#include "tls_vita.h"           /* DWTLS_OTA_CA_PATH, ora della PSVITA */
#endif

#include <mbedtls/ctr_drbg.h>
#include <mbedtls/ecp.h>
#include <mbedtls/error.h>
#include <mbedtls/pk.h>
#include <mbedtls/sha256.h>
#include <mbedtls/version.h>
#include <psa/crypto.h>

#include <psp2/appmgr.h>
#include <psp2/ctrl.h>
#include <psp2/io/devctl.h>
#include <psp2/io/dirent.h>
#include <psp2/io/fcntl.h>
#include <psp2/io/stat.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/kernel/threadmgr.h>
#include <psp2/power.h>
#include <psp2/rtc.h>

#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define KIB 1024u
#define MIB (1024u * 1024u)
#define HASH_PIECE (64 * KIB)      /* lettura a pezzi per le impronte dei file */
#define MEM_HASH_PIECE (256 * KIB) /* impronta in memoria: arresto controllato fra i pezzi */
#define OTA_RIFIUTATO (-1)         /* percorso rifiutato dalla guardia */
#define OTA_TROPPO_GRANDE (-2)     /* file più grande del limite */

/* ------------------------------------------------------------ stato */

static volatile int g_busy, g_cancel;
static char g_cmd[128], g_sub[16] = "otaprova", g_args[128];
static volatile uint32_t g_t_start_ms;
static char g_progress[96], g_last_esito[320];
static SceKernelLwMutexWork g_mtx;
static bool g_mtx_ok;
static uint64_t g_t_main, g_t4, g_ret_t2;
static bool g_returned, g_has_t2;
static const char *g_version = "?";

/* solo dal thread principale (comandi e avvio), prima di qualunque thread delle prove */
static void ota_mutex_init(void)
{
	if (!g_mtx_ok)
		g_mtx_ok = sceKernelCreateLwMutex(&g_mtx, "dw_otaprova", 0, 0, NULL) >= 0;
}

static void ota_lock(void)
{
	if (g_mtx_ok)
		sceKernelLockLwMutex(&g_mtx, 1, NULL);
}

static void ota_unlock(void)
{
	if (g_mtx_ok)
		sceKernelUnlockLwMutex(&g_mtx, 1);
}

/* ------------------------------------------------------------ registro */

static void ota_logv(int level, const char *fmt, va_list ap)
{
	char body[920];
	vsnprintf(body, sizeof(body), fmt, ap);
	dw_log((dw_log_level)level, "otaprova: %s: %s", g_sub, body);
}

static void oi(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
static void oi(const char *fmt, ...)
{
	va_list ap;
	va_start(ap, fmt);
	ota_logv(DW_LOG_INFO, fmt, ap);
	va_end(ap);
}

static void ow(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
static void ow(const char *fmt, ...)
{
	va_list ap;
	va_start(ap, fmt);
	ota_logv(DW_LOG_WARN, fmt, ap);
	va_end(ap);
}

static void oe(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
static void oe(const char *fmt, ...)
{
	va_list ap;
	va_start(ap, fmt);
	ota_logv(DW_LOG_ERROR, fmt, ap);
	va_end(ap);
}

/* Riga finale "otaprova: <sub>: ESITO ..."; con store la copia va in g_last_esito (stato). */
static void ota_esito_v(bool store, const char *fmt, va_list ap)
{
	char body[880];
	vsnprintf(body, sizeof(body), fmt, ap);
	DW_LOGI("otaprova: %s: ESITO %s", g_sub, body);
	if (store) {
		ota_lock();
		int n = snprintf(g_last_esito, sizeof(g_last_esito), "otaprova: %s: ESITO ", g_sub);
		if (n > 0 && (size_t)n < sizeof(g_last_esito))
			dw_strlcpy(g_last_esito + n, body, sizeof(g_last_esito) - (size_t)n); /* troncata se lunga */
		ota_unlock();
	}
}

static void ota_esito(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
static void ota_esito(const char *fmt, ...)
{
	va_list ap;
	va_start(ap, fmt);
	ota_esito_v(true, fmt, ap);
	va_end(ap);
}

static void ota_esito_nostore(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
static void ota_esito_nostore(const char *fmt, ...)
{
	va_list ap;
	va_start(ap, fmt);
	ota_esito_v(false, fmt, ap);
	va_end(ap);
}

static void ota_progress(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
static void ota_progress(const char *fmt, ...)
{
	char t[sizeof(g_progress)];
	va_list ap;
	va_start(ap, fmt);
	vsnprintf(t, sizeof(t), fmt, ap);
	va_end(ap);
	ota_lock();
	memcpy(g_progress, t, sizeof(g_progress));
	ota_unlock();
}

static void ota_interrotta(void)
{
	ota_esito("interrotta (ferma, stop dal PC o partita)");
}

/* ------------------------------------------------------------ orologi e formati */

static uint64_t sys_us(void) /* µs dall'accensione, uguale in ogni processo e nella shell */
{
	return (uint64_t)sceKernelGetSystemTimeWide();
}

static uint64_t rtc_us(void) /* orologio: va avanti anche in standby */
{
	SceRtcTick t;
	memset(&t, 0, sizeof(t));
	sceRtcGetCurrentTick(&t);
	return (uint64_t)t.tick;
}

static uint64_t proc_us(void)
{
	return (uint64_t)sceKernelGetProcessTimeWide();
}

static uint64_t cpu_us(void) /* processore usato da questo thread (come in tls_vita.c) */
{
	SceKernelThreadInfo ti;
	memset(&ti, 0, sizeof(ti));
	ti.size = sizeof(ti);
	if (sceKernelGetThreadInfo(sceKernelGetThreadId(), &ti) < 0)
		return 0;
	return (uint64_t)ti.runClocks;
}

/* buffer a rotazione per i numeri formattati: solo dal thread delle prove o all'avvio */
#define FMT_N 16
#define FMT_W 64
static char g_fmt[FMT_N][FMT_W];
static unsigned g_fmt_i;

static char *fmt_buf(void)
{
	return g_fmt[g_fmt_i++ % FMT_N];
}

/* µs -> "1234,5" (ms con un decimale) */
static const char *ms1(uint64_t us)
{
	char *b = fmt_buf();
	uint64_t t = (us + 50) / 100;
	snprintf(b, FMT_W, "%llu,%u", (unsigned long long)(t / 10), (unsigned)(t % 10));
	return b;
}

/* µs -> "12,3" (s con un decimale) */
static const char *s1(uint64_t us)
{
	char *b = fmt_buf();
	uint64_t t = (us + 50000) / 100000;
	snprintf(b, FMT_W, "%llu,%u", (unsigned long long)(t / 10), (unsigned)(t % 10));
	return b;
}

/* µs dall'accensione -> "[s,d s]" come in dwboot.log */
static const char *at1(uint64_t us)
{
	char *b = fmt_buf();
	snprintf(b, FMT_W, "[%u,%u s]", (unsigned)(us / 1000000), (unsigned)(us / 100000 % 10));
	return b;
}

static const char *date1(const SceDateTime *d)
{
	char *b = fmt_buf();
	snprintf(b, FMT_W, "%04u-%02u-%02u %02u:%02u:%02u", d->year, d->month, d->day, d->hour, d->minute, d->second);
	return b;
}

static const char *sino(bool b)
{
	return b ? "sì" : "NO";
}

static const char *sino_l(bool b) /* "no" minuscolo dove il no non è un guasto */
{
	return b ? "sì" : "no";
}

static void hex32(const uint8_t h[32], char out[65])
{
	static const char X[] = "0123456789abcdef";
	for (int i = 0; i < 32; i++) {
		out[2 * i] = X[h[i] >> 4];
		out[2 * i + 1] = X[h[i] & 15];
	}
	out[64] = '\0';
}

/* copia stampabile: i caratteri non stampabili (e i caratteri oltre ASCII) diventano '?' */
static void stampabile(char *out, size_t cap, const char *in, size_t max)
{
	size_t n = 0;
	for (; in && in[n] && n < max && n + 1 < cap; n++) {
		unsigned char c = (unsigned char)in[n];
		out[n] = c >= 0x20 && c < 0x7f ? (char)c : '?';
	}
	out[n] = '\0';
}

static SceUID ota_pid(void)
{
	return sceKernelGetProcessId();
}

/* ------------------------------------------------------------ guardia dei percorsi */
/* Ogni apertura, cancellazione, rinomina e cartella di questo file passa da qui. Gli elenchi
 * e i controlli sono in otaprova_guardia.h (provati anche sul PC, core/tests/test_otaprova.c). */

_Static_assert(OTA_IO_RDONLY == SCE_O_RDONLY && OTA_IO_WRONLY == SCE_O_WRONLY && OTA_IO_RDWR == SCE_O_RDWR &&
                   OTA_IO_APPEND == SCE_O_APPEND && OTA_IO_CREAT == SCE_O_CREAT && OTA_IO_TRUNC == SCE_O_TRUNC,
               "flag di apertura di otaprova_guardia.h diversi da quelli del VitaSDK");

static SceUID ota_open(const char *p, int flags, int mode)
{
	if (!ota_open_ok(p, flags)) {
		DW_LOGE("otaprova: percorso rifiutato: %s", p ? p : "(nessuno)");
		return OTA_RIFIUTATO;
	}
	return sceIoOpen(p, flags, (SceMode)mode);
}

static int ota_remove(const char *p)
{
	if (!ota_write_ok(p)) {
		DW_LOGE("otaprova: percorso rifiutato: %s", p ? p : "(nessuno)");
		return OTA_RIFIUTATO;
	}
	return sceIoRemove(p);
}

static int ota_rename(const char *da, const char *a)
{
	if (!ota_write_ok(da) || !ota_write_ok(a)) {
		DW_LOGE("otaprova: percorso rifiutato: %s -> %s", da ? da : "(nessuno)", a ? a : "(nessuno)");
		return OTA_RIFIUTATO;
	}
	return sceIoRename(da, a);
}

static int ota_mkdir(void) /* solo la cartella di prova; se c'è già l'errore è innocuo */
{
	return sceIoMkdir(OTA_DIR, 0777);
}

static int ota_mkdir_vera(void) /* solo la cartella vera dei segni (ux0:data/dreamware-ota) */
{
	return sceIoMkdir(DW_OTA_DIR, 0777);
}

/* ------------------------------------------------------------ file */

/* Scrive da capo (open, write, sync, close); il codice del primo errore, o i byte scritti. */
static int ota_write_file_code(const char *p, const void *d, size_t n)
{
	SceUID fd = ota_open(p, SCE_O_WRONLY | SCE_O_CREAT | SCE_O_TRUNC, 0666);
	if (fd < 0)
		return fd;
	int w = sceIoWrite(fd, d, (SceSize)n);
	int s = sceIoSyncByFd(fd, 0);
	sceIoClose(fd);
	if (w < 0)
		return w;
	if (s < 0)
		return s;
	return (size_t)w == n ? w : (int)0x80010005; /* scrittura incompleta: errore di I/O */
}

static bool ota_write_file(const char *p, const void *d, size_t n)
{
	return ota_write_file_code(p, d, n) >= 0;
}

static bool ota_append_line(const char *p, const char *line)
{
	SceUID fd = ota_open(p, SCE_O_WRONLY | SCE_O_CREAT | SCE_O_APPEND, 0666);
	if (fd < 0)
		return false;
	int n = (int)strlen(line);
	int w = sceIoWrite(fd, line, (SceSize)n);
	sceIoSyncByFd(fd, 0);
	sceIoClose(fd);
	return w == n;
}

static bool exists(const char *p, SceIoStat *out)
{
	SceIoStat st;
	if (sceIoGetstat(p, &st) < 0)
		return false;
	if (out)
		*out = st;
	return true;
}

/* Legge al massimo cap - 1 byte con NUL finale; i byte letti o il codice d'errore. */
static int read_small(const char *p, char *out, size_t cap)
{
	out[0] = '\0';
	SceUID fd = ota_open(p, SCE_O_RDONLY, 0);
	if (fd < 0)
		return fd;
	int n = sceIoRead(fd, out, (SceSize)(cap - 1));
	sceIoClose(fd);
	out[n > 0 ? n : 0] = '\0';
	return n;
}

/* Contenuto breve per il registro: prima riga, stampabile. */
static const char *first_line(const char *p, char *out, size_t cap)
{
	char raw[128];
	int n = read_small(p, raw, sizeof(raw));
	if (n < 0) {
		snprintf(out, cap, "illeggibile 0x%08x", (unsigned)n);
		return out;
	}
	raw[strcspn(raw, "\r\n")] = '\0';
	stampabile(out, cap, raw, cap - 1);
	return out;
}

/* Legge tutto il file (al massimo max byte) in un buffer nuovo con NUL finale. */
static int read_whole(const char *p, size_t max, char **out, size_t *len)
{
	*out = NULL;
	*len = 0;
	SceIoStat st;
	if (sceIoGetstat(p, &st) < 0) {
		SceUID fd = ota_open(p, SCE_O_RDONLY, 0); /* per il codice d'errore (e la guardia) */
		if (fd >= 0) {
			sceIoClose(fd);
			return (int)0x80010002;
		}
		return fd;
	}
	if (st.st_size < 0 || (uint64_t)st.st_size > max)
		return OTA_TROPPO_GRANDE;
	char *b = (char *)malloc((size_t)st.st_size + 1);
	if (!b)
		return (int)0x80020001; /* memoria */
	SceUID fd = ota_open(p, SCE_O_RDONLY, 0);
	if (fd < 0) {
		free(b);
		return fd;
	}
	size_t got = 0;
	while (got < (size_t)st.st_size) {
		int n = sceIoRead(fd, b + got, (SceSize)((size_t)st.st_size - got));
		if (n <= 0)
			break;
		got += (size_t)n;
	}
	sceIoClose(fd);
	b[got] = '\0';
	*out = b;
	*len = got;
	return (int)got;
}

static const char *pjoin(char *out, size_t cap, const char *dir, const char *name)
{
	snprintf(out, cap, "%s/%s", dir, name);
	return out;
}

/* ------------------------------------------------------------ arresto e pause */

/* ferma, partita che parte o "stop" dal PC (che qui si consuma) */
static bool ota_should_stop(void)
{
	if (g_cancel)
		return true;
	if (dwl_stop_requested()) {
		dwl_clear_stop();
		g_cancel = 1;
		return true;
	}
	return false;
}

/* Pausa a passi di 50 ms; false se fermata. */
static bool ota_sleep_ms(int ms)
{
	for (int done = 0; done < ms; done += 50) {
		if (ota_should_stop())
			return false;
		int step = ms - done < 50 ? ms - done : 50;
		sceKernelDelayThread((SceUInt)step * 1000);
	}
	return !ota_should_stop();
}

/* ------------------------------------------------------------ opzioni chiave=valore */

static const char *opt_find(const char *args, const char *key, size_t *vlen)
{
	size_t kl = strlen(key);
	for (const char *p = args; p && *p;) {
		while (*p == ' ')
			p++;
		size_t tl = strcspn(p, " ");
		if (tl > kl && strncmp(p, key, kl) == 0 && p[kl] == '=') {
			*vlen = tl - kl - 1;
			return p + kl + 1;
		}
		p += tl;
	}
	return NULL;
}

static int ota_opt_int(const char *args, const char *key, int def, int min, int max)
{
	size_t vl = 0;
	const char *v = opt_find(args, key, &vl);
	if (!v)
		return def;
	char t[16];
	bool ok = vl > 0 && vl < sizeof(t);
	long n = 0;
	if (ok) {
		memcpy(t, v, vl);
		t[vl] = '\0';
		char *end = NULL;
		n = strtol(t, &end, 10);
		ok = end && *end == '\0' && n >= min && n <= max;
	}
	if (!ok) {
		ow("%s=%.*s fuori intervallo (%d-%d): uso %d", key, (int)(vl < 24 ? vl : 24), v, min, max, def);
		return def;
	}
	return (int)n;
}

/* Nome di un file della cartella di prova; false (e il motivo nel registro) se rifiutato. */
static bool ota_opt_name(const char *args, const char *key, const char *def, char *out, size_t cap)
{
	size_t vl = 0;
	const char *v = opt_find(args, key, &vl);
	if (!v) {
		dw_strlcpy(out, def, cap);
		return true;
	}
	if (!ota_nome_ok(v, vl) || vl >= cap) {
		oe("%s=%.*s rifiutato (solo nomi otaprova* della cartella di prova, [A-Za-z0-9._-], fino a %d caratteri)", key,
		   (int)(vl < 60 ? vl : 60), v, OTA_NOME_MAX);
		return false;
	}
	memcpy(out, v, vl);
	out[vl] = '\0';
	return true;
}

/* Avviso per ogni opzione non prevista (le parole senza '=' le controlla chi le usa). */
static void ota_opts_check(const char *args, const char *const *known, int n, int skip_words)
{
	int words = 0;
	for (const char *p = args; p && *p;) {
		while (*p == ' ')
			p++;
		size_t tl = strcspn(p, " ");
		if (tl == 0)
			break;
		const char *eq = memchr(p, '=', tl);
		bool ok = false;
		if (!eq) {
			ok = words++ < skip_words;
		} else {
			for (int i = 0; i < n && !ok; i++)
				ok = strlen(known[i]) == (size_t)(eq - p) && strncmp(p, known[i], (size_t)(eq - p)) == 0;
		}
		if (!ok)
			ow("opzione sconosciuta \"%.*s\" (ignorata)", (int)(tl < 60 ? tl : 60), p);
		p += tl;
	}
}

/* ------------------------------------------------------------ impronte e motivo di prova */

/* SHA-256 di un file letto a pezzi di 64 KiB (buf grande HASH_PIECE), arresto fra i pezzi.
 * 0 = fatto, < 0 = errore, 1 = fermata. */
static int sha_file(const char *p, uint8_t out[32], uint64_t *size, uint8_t *buf)
{
	_Static_assert(HASH_PIECE >= DWO_RETE_PEZZO, "buf troppo piccolo per dwo_rete_sha");
	return dwo_rete_sha(ota_open(p, SCE_O_RDONLY, 0), out, size, buf, ota_should_stop);
}

/* Motivo deterministico della copia di prova: la parola di 32 bit di indice w (offset / 4)
 * vale (w * 2654435761) ^ 0xA5C3F00F, little-endian. offset e len multipli di 4. */
static void ota_fill(void *buf, uint64_t offset, size_t len)
{
	uint8_t *p = (uint8_t *)buf;
	uint32_t w = (uint32_t)(offset / 4);
	for (size_t i = 0; i + 4 <= len; i += 4, w++) {
		uint32_t v = (uint32_t)(w * 2654435761u) ^ 0xA5C3F00Fu;
		p[i] = (uint8_t)v;
		p[i + 1] = (uint8_t)(v >> 8);
		p[i + 2] = (uint8_t)(v >> 16);
		p[i + 3] = (uint8_t)(v >> 24);
	}
}

/* ------------------------------------------------------------ rinomina (prova 2) */

typedef struct {
	int st;   /* -1 non provato, 0 no, 1 sì */
	int code; /* codice della chiamata */
} tri;

typedef struct {
	tri scrittura, rinomina, sopra, sopra_aperto, app0_scrittura;
	int ripiego;       /* -1 non provato, 0 no, 1 sì, 2 non servito */
	int aperto_canc;   /* -1 non provato, 0 no, 1 sì */
	int app0_uguale;   /* -1 non provato, 0 no, 1 sì */
} rin_res;

static const char *tri_s(const tri *t)
{
	char *b = fmt_buf();
	if (t->st < 0)
		snprintf(b, FMT_W, "non provato");
	else
		snprintf(b, FMT_W, "%s (0x%08x)", sino(t->st == 1), (unsigned)t->code);
	return b;
}

static bool is_nuovo(const char *p)
{
	char c[64];
	return strcmp(first_line(p, c, sizeof(c)), "nuovo") == 0;
}

static void rinomina_dir(bool app, rin_res *res)
{
	const char *dir = app ? OTA_APP_DIR : OTA_DIR, *tag = app ? "app" : "prova";
	char dat[96], nw[96], c[64];
	pjoin(dat, sizeof(dat), dir, "otaprova.dat");
	pjoin(nw, sizeof(nw), dir, "otaprova.new");
	memset(res, 0xff, sizeof(*res)); /* tutto "non provato" */
	if (!app)
		ota_mkdir();
	/* a. pulizia iniziale */
	uint64_t t = sys_us();
	int r = ota_remove(dat), r2 = ota_remove(nw);
	oi("%s: pulizia iniziale: 0x%08x, 0x%08x (assente = normale), %s ms", tag, (unsigned)r, (unsigned)r2,
	   ms1(sys_us() - t));
	ota_progress("rinomina: %s, scrittura", tag);
	/* b. scrittura del .new */
	t = sys_us();
	r = ota_write_file_code(nw, "nuovo\n", 6);
	oi("%s: scrittura del .new: 0x%08x, %s ms", tag, (unsigned)r, ms1(sys_us() - t));
	res->scrittura = (tri){r >= 0, r};
	if (r < 0 || ota_should_stop())
		goto pulizia;
	/* c. rinomina senza destinazione: la rinomina funziona in questa cartella? */
	t = sys_us();
	r = ota_rename(nw, dat);
	uint64_t d = sys_us() - t;
	oi("%s: rinomina senza destinazione: 0x%08x, contenuto \"%s\", %s ms", tag, (unsigned)r,
	   first_line(dat, c, sizeof(c)), ms1(d));
	res->rinomina = (tri){r >= 0 && strcmp(c, "nuovo") == 0, r};
	if (ota_should_stop())
		goto pulizia;
	/* d. preparazione */
	ota_progress("rinomina: %s, sopra un file esistente", tag);
	t = sys_us();
	r = ota_write_file_code(dat, "vecchio\n", 8);
	r2 = ota_write_file_code(nw, "nuovo\n", 6);
	oi("%s: preparazione (vecchio, nuovo): 0x%08x, 0x%08x, %s ms", tag, (unsigned)r, (unsigned)r2, ms1(sys_us() - t));
	/* e. rinomina sopra un file esistente */
	t = sys_us();
	r = ota_rename(nw, dat);
	d = sys_us() - t;
	bool rimasto = exists(nw, NULL);
	oi("%s: rinomina sopra un file esistente: 0x%08x, contenuto \"%s\", .new rimasto %s, %s ms", tag, (unsigned)r,
	   first_line(dat, c, sizeof(c)), sino_l(rimasto), ms1(d));
	res->sopra = (tri){r >= 0 && strcmp(c, "nuovo") == 0 && !rimasto, r};
	/* f. ripiego di oggi (psn_vita.c, save_registration): cancella, poi rinomina */
	if (res->sopra.st != 1) {
		t = sys_us();
		int rr = ota_remove(dat);
		int rn = ota_rename(nw, dat);
		d = sys_us() - t;
		oi("%s: ripiego cancella+rinomina: 0x%08x, 0x%08x, contenuto \"%s\", %s ms", tag, (unsigned)rr, (unsigned)rn,
		   first_line(dat, c, sizeof(c)), ms1(d));
		res->ripiego = rr >= 0 && rn >= 0 && strcmp(c, "nuovo") == 0;
	} else {
		res->ripiego = 2;
	}
	if (ota_should_stop())
		goto pulizia;
	/* g. destinazione aperta in lettura */
	ota_progress("rinomina: %s, sopra un file aperto", tag);
	ota_write_file_code(dat, "vecchio\n", 8);
	ota_write_file_code(nw, "nuovo\n", 6);
	SceUID fd = ota_open(dat, SCE_O_RDONLY, 0);
	t = sys_us();
	r = ota_rename(nw, dat);
	oi("%s: rinomina sopra un file aperto (aperto: 0x%08x): 0x%08x, %s ms", tag, (unsigned)fd, (unsigned)r,
	   ms1(sys_us() - t));
	if (r < 0) {
		t = sys_us();
		int rr = ota_remove(dat);
		oi("%s: cancellazione del file ancora aperto: 0x%08x, %s ms", tag, (unsigned)rr, ms1(sys_us() - t));
		res->aperto_canc = rr >= 0;
		if (rr >= 0) {
			t = sys_us();
			int rn = ota_rename(nw, dat);
			oi("%s: rinomina dopo la cancellazione: 0x%08x, %s ms", tag, (unsigned)rn, ms1(sys_us() - t));
		}
	}
	if (fd >= 0)
		sceIoClose(fd);
	bool nuovo = is_nuovo(dat);
	oi("%s: dopo la chiusura: contenuto \"%s\", .new rimasto %s", tag, first_line(dat, c, sizeof(c)),
	   sino_l(exists(nw, NULL)));
	res->sopra_aperto = (tri){r >= 0 && nuovo, r};
	if (ota_should_stop())
		goto pulizia;
	/* h. solo per la cartella dell'app: app0: è scrivibile, ed è proprio ux0:app/DRMW00001? */
	if (app) {
		ota_progress("rinomina: app, scrittura via app0:");
		ota_remove(nw);
		t = sys_us();
		fd = ota_open(OTA_APP0_NEW, SCE_O_WRONLY | SCE_O_CREAT | SCE_O_TRUNC, 0666);
		if (fd >= 0) {
			sceIoWrite(fd, "x", 1);
			sceIoSyncByFd(fd, 0);
			sceIoClose(fd);
		}
		d = sys_us() - t;
		res->app0_scrittura = (tri){fd >= 0, fd};
		if (fd >= 0)
			res->app0_uguale = exists(nw, NULL);
		oi("app: scrittura di %s: 0x%08x, %s ms; visto come %s: %s", OTA_APP0_NEW, (unsigned)fd, ms1(d), nw,
		   fd >= 0 ? sino_l(res->app0_uguale == 1) : "non provato");
		ota_remove(nw);
		if (fd >= 0) /* se app0: non è la cartella dell'app, il file scritto via app0: resta lì */
			oi("app: cancellazione di %s: 0x%08x (assente = già tolto come %s)", OTA_APP0_NEW,
			   (unsigned)ota_remove(OTA_APP0_NEW), nw);
	}
pulizia:
	/* i. pulizia: sempre, anche dopo un arresto o un errore a metà (cancellazioni veloci) */
	ota_remove(dat);
	ota_remove(nw);
	if (app)
		ota_remove(OTA_APP0_NEW);
	SceIoStat st;
	if (exists(dat, &st))
		ow("%s non cancellato (0x%08x)", dat, (unsigned)ota_remove(dat));
	if (exists(nw, &st))
		ow("%s non cancellato (0x%08x)", nw, (unsigned)ota_remove(nw));
	if (app && exists(OTA_APP0_NEW, &st))
		ow("%s non cancellato (0x%08x)", OTA_APP0_NEW, (unsigned)ota_remove(OTA_APP0_NEW));
}

static const char *ripiego_s(int v)
{
	return v < 0 ? "non provato" : v == 2 ? "non servito" : sino(v == 1);
}

static void job_rinomina(const char *args)
{
	ota_opts_check(args, NULL, 0, 0);
	rin_res ra, rp;
	rinomina_dir(true, &ra);
	if (ota_should_stop()) {
		ota_interrotta();
		return;
	}
	rinomina_dir(false, &rp);
	if (ota_should_stop()) {
		ota_interrotta();
		return;
	}
	ota_esito("app: scrittura %s, rinomina %s, sopra un file esistente %s, ripiego cancella+rinomina %s, sopra un "
	          "file aperto %s, file aperto cancellabile %s, scrittura via app0: %s, app0: = ux0:app/%s %s",
	          tri_s(&ra.scrittura), tri_s(&ra.rinomina), tri_s(&ra.sopra), ripiego_s(ra.ripiego),
	          tri_s(&ra.sopra_aperto), ra.aperto_canc < 0 ? "non provato" : sino(ra.aperto_canc == 1),
	          tri_s(&ra.app0_scrittura), DWPS_TITLEID,
	          ra.app0_uguale < 0 ? "non provato" : sino_l(ra.app0_uguale == 1));
	ota_esito_nostore("prova: scrittura %s, rinomina %s, sopra un file esistente %s, ripiego cancella+rinomina %s, "
	                  "sopra un file aperto %s, file aperto cancellabile %s",
	                  tri_s(&rp.scrittura), tri_s(&rp.rinomina), tri_s(&rp.sopra), ripiego_s(rp.ripiego),
	                  tri_s(&rp.sopra_aperto), rp.aperto_canc < 0 ? "non provato" : sino(rp.aperto_canc == 1));
}

/* ------------------------------------------------------------ scrivibile (prova 2b) */

/* Dove può scrivere Dreamware aperto? Nella prova 2 ux0:app/DRMW00001 ha risposto 0x8001000d
 * già alla cancellazione: qui un file di prova si crea, si controlla e si cancella in quattro
 * posti, uno dopo l'altro, senza fermarsi al primo errore. */
static void job_scrivibile(const char *args)
{
	ota_opts_check(args, NULL, 0, 0);
	ota_mkdir();
	static const struct {
		const char *path, *nome;
	} POSTI[] = {
		{OTA_DIR "/otaprova.new", "cartella di prova"},
		{OTA_APP0_NEW, "app0:"},
		{"ux0:/app/" DWPS_TITLEID "/otaprova.new", "cartella dell'app con la barra"},
		{"ux0:app/DRMWPROBE/otaprova.new", "cartella di dwprobe"},
	};
	char riass[480];
	size_t o = 0;
	riass[0] = '\0';
	for (size_t i = 0; i < sizeof(POSTI) / sizeof(POSTI[0]); i++) {
		if (ota_should_stop()) {
			ota_interrotta();
			return;
		}
		const char *p = POSTI[i].path;
		uint64_t t = sys_us();
		int w = ota_write_file_code(p, "x\n", 2);
		uint64_t d = sys_us() - t;
		bool visto = w >= 0 && exists(p, NULL);
		/* scritto via app0:, il file compare proprio in ux0:app/DRMW00001? */
		bool in_app = i == 1 && w >= 0 && exists(OTA_APP_DIR "/otaprova.new", NULL);
		int rm = w >= 0 ? ota_remove(p) : 0;
		bool resta = exists(p, NULL);
		oi("%s (%s): scrittura 0x%08x in %s ms, visto %s%s, cancellazione 0x%08x, rimasto %s", POSTI[i].nome, p,
		   (unsigned)w, ms1(d), sino_l(visto), i == 1 && w >= 0 ? (in_app ? ", anche in ux0:app/" DWPS_TITLEID : ", NON in ux0:app/" DWPS_TITLEID) : "",
		   (unsigned)rm, sino_l(resta));
		if (resta)
			ow("%s non cancellato: da togliere a mano", p);
		if (o < sizeof(riass)) {
			int n;
			if (w >= 0)
				n = snprintf(riass + o, sizeof(riass) - o, "%s%s sì", i ? "; " : "", POSTI[i].nome);
			else
				n = snprintf(riass + o, sizeof(riass) - o, "%s%s NO (0x%08x)", i ? "; " : "", POSTI[i].nome,
				             (unsigned)w);
			if (n > 0)
				o += (size_t)n;
		}
	}
	ota_esito("scrittura con Dreamware aperto: %s", riass);
}

/* ------------------------------------------------------------ versioni (prova 6) */

/* dwps attivo e versione (stessa logica di ps_plugin_active di main.c) */
static bool dwps_version(unsigned *version)
{
	SceCtrlData pad;
	memset(&pad, 0, sizeof(pad));
	bool on = sceCtrlPeekBufferPositive(0, &pad, 1) >= 0 && (pad.buttons & DW_CTRL_PLUGIN);
	*version = on ? (pad.reserved[0] ? pad.reserved[0] : 1) : 0; /* la prima versione non lo scriveva */
	return on;
}

/* "8" da una riga "[0,8 s] dwboot 8: partito, ..." (i dwboot 15 della tappa 1 finivano la riga con
 * "(Dreamware 0.2)": il numero resta comunque all'inizio) */
static void dwboot_number(const char *line, char *out, size_t cap)
{
	const char *p = strstr(line, "dwboot ");
	dw_strlcpy(out, "?", cap);
	if (!p)
		return;
	p += 7;
	size_t n = strspn(p, "0123456789");
	if (n > 0 && n < cap) {
		memcpy(out, p, n);
		out[n] = '\0';
	}
}

#if DW_BUILD_SVILUPPO
static void riga_plugin(void); /* tappa 5: più sotto, con il giornale */
#endif

static void job_versioni(const char *args)
{
	ota_opts_check(args, NULL, 0, 0);
	uint8_t *buf = (uint8_t *)malloc(HASH_PIECE);
	if (!buf) {
		ota_esito("ERRORE memoria insufficiente (%u KiB)", (unsigned)(HASH_PIECE / KIB));
		return;
	}
	int letti = 0, assenti = 0;
	for (int i = 0; i < OTA_N_APP0_LETTURE; i++) {
		const char *p = OTA_APP0_LETTURE[i];
		ota_progress("versioni: %d di %d, %s", i + 1, OTA_N_APP0_LETTURE, p);
		SceIoStat st;
		int rs = sceIoGetstat(p, &st);
		if (rs < 0) {
			oi("%s: assente (0x%08x)", p, (unsigned)rs);
			assenti++;
			continue;
		}
		uint8_t h[32];
		char hx[65];
		uint64_t sz = 0;
		int r = sha_file(p, h, &sz, buf);
		if (r == 1) {
			free(buf);
			ota_interrotta();
			return;
		}
		if (r < 0) {
			oi("%s: %llu byte, illeggibile (0x%08x), cambiato il %s", p, (unsigned long long)st.st_size, (unsigned)r,
			   date1(&st.st_mtime));
			assenti++;
			continue;
		}
		hex32(h, hx);
		oi("%s: %llu byte, SHA-256 %s, cambiato il %s", p, (unsigned long long)sz, hx, date1(&st.st_mtime));
		letti++;
	}
	free(buf);
	unsigned ver = 0;
	bool on = dwps_version(&ver);
	oi("dwps attivo %s, versione %u (nel client compilata: %d)", sino_l(on), ver, DWPS_VERSION);
	char head[256], line[200], num[16] = "?";
	SceIoStat st;
	int r = read_small(OTA_DWBOOT_LOG, head, sizeof(head));
	if (r < 0) {
		oi("dwboot.log: non aperto (0x%08x)", (unsigned)r);
	} else {
		head[strcspn(head, "\r\n")] = '\0';
		stampabile(line, sizeof(line), head, sizeof(line) - 1);
		dwboot_number(line, num, sizeof(num));
		bool ok = exists(OTA_DWBOOT_LOG, &st);
		oi("dwboot.log: \"%s\" (scritto il %s)", line, ok ? date1(&st.st_mtime) : "?");
	}
#if DW_BUILD_SVILUPPO
	riga_plugin();
#endif
	oi("client %s", g_version);
	ota_esito("%d file letti, %d assenti; dwps versione %u%s (nel client compilata: %d), dwboot \"%s\"", letti, assenti,
	          ver, on ? "" : " (non attivo)", DWPS_VERSION, num);
}

/* ------------------------------------------------------------ velocita (prova 9) */

static int ota_entropy(void *ctx, unsigned char *out, size_t len)
{
	(void)ctx;
	return dw_random_bytes(out, len) == DW_OK ? 0 : MBEDTLS_ERR_CTR_DRBG_ENTROPY_SOURCE_FAILED;
}

static void mbed_err(int r, char *out, size_t cap)
{
	mbedtls_strerror(r, out, cap);
}

static uint64_t median3(const uint64_t v[3])
{
	uint64_t a = v[0], b = v[1], c = v[2];
	if (a > b) {
		uint64_t t = a;
		a = b;
		b = t;
	}
	if (b > c)
		b = c;
	return a > b ? a : b;
}

/* SHA-256 di un buffer in memoria a pezzi di 256 KiB; false se fermata. */
static bool sha_mem(const uint8_t *p, size_t n, uint8_t out[32])
{
	mbedtls_sha256_context c;
	mbedtls_sha256_init(&c);
	mbedtls_sha256_starts(&c, 0);
	for (size_t off = 0; off < n; off += MEM_HASH_PIECE) {
		if (ota_should_stop()) {
			mbedtls_sha256_free(&c);
			return false;
		}
		size_t k = n - off < MEM_HASH_PIECE ? n - off : MEM_HASH_PIECE;
		mbedtls_sha256_update(&c, p + off, k);
	}
	mbedtls_sha256_finish(&c, out);
	mbedtls_sha256_free(&c);
	return true;
}

typedef struct {
	unsigned char sig[MBEDTLS_PK_SIGNATURE_MAX_SIZE];
	char err[160];
} ec_work;

static void job_velocita(const char *args)
{
	static const char *const known[] = {"mb"};
	ota_opts_check(args, known, 1, 0);
	int mb = ota_opt_int(args, "mb", 2, 1, 8);
	if (psa_crypto_init() != PSA_SUCCESS)
		ow("psa_crypto_init non riuscito (proseguo con l'API classica)");
	oi("processore a %d MHz, bus %d MHz", scePowerGetArmClockFrequency(), scePowerGetBusClockFrequency());
	size_t size = (size_t)mb * MIB;
	uint8_t *big = (uint8_t *)malloc(size), *rb = (uint8_t *)malloc(HASH_PIECE);
	ec_work *w = (ec_work *)malloc(sizeof(ec_work));
	mbedtls_ctr_drbg_context drbg;
	mbedtls_pk_context pk;
	mbedtls_ctr_drbg_init(&drbg);
	mbedtls_pk_init(&pk);
	char path[96];
	pjoin(path, sizeof(path), OTA_DIR, "otaprova_velocita.bin");
	if (!big || !rb || !w) {
		ota_esito("ERRORE memoria insufficiente (%u KiB)",
		          (unsigned)((size + HASH_PIECE + sizeof(ec_work) + KIB - 1) / KIB));
		goto out;
	}
	/* SHA-256 in memoria, 3 giri */
	ota_progress("velocita: SHA-256 in memoria");
	ota_fill(big, 0, size);
	uint8_t hm[32], hf[32];
	uint64_t tm[3], tc[3];
	for (int i = 0; i < 3; i++) {
		uint64_t t = sys_us(), c = cpu_us();
		if (!sha_mem(big, size, hm))
			goto stopped;
		tm[i] = sys_us() - t;
		tc[i] = cpu_us() - c;
	}
	oi("SHA-256 di %d MB in memoria: %s ms, %s ms, %s ms (processore del thread %s, %s, %s ms)", mb, ms1(tm[0]),
	   ms1(tm[1]), ms1(tm[2]), ms1(tc[0]), ms1(tc[1]), ms1(tc[2]));
	/* su file */
	ota_progress("velocita: scrittura su file");
	ota_mkdir();
	uint64_t t = sys_us();
	SceUID fd = ota_open(path, SCE_O_WRONLY | SCE_O_CREAT | SCE_O_TRUNC, 0666);
	int werr = fd < 0 ? fd : 0;
	if (fd >= 0) {
		for (size_t off = 0; off < size && werr == 0; off += MEM_HASH_PIECE) {
			if (ota_should_stop()) {
				sceIoClose(fd);
				goto stopped;
			}
			size_t k = size - off < MEM_HASH_PIECE ? size - off : MEM_HASH_PIECE;
			int n = sceIoWrite(fd, big + off, (SceSize)k);
			if (n != (int)k)
				werr = n < 0 ? n : (int)0x80010005;
		}
		int s = sceIoSyncByFd(fd, 0);
		if (werr == 0 && s < 0)
			werr = s;
		sceIoClose(fd);
	}
	uint64_t tw = sys_us() - t;
	uint64_t tr = 0, tro = 0;
	bool same = false;
	if (werr < 0) {
		oe("scrittura di %s non riuscita: 0x%08x", path, (unsigned)werr);
	} else {
		oi("scrittura di %d MB (con sync): %s ms (%llu KB/s)", mb, ms1(tw),
		   (unsigned long long)(tw ? (uint64_t)size * 1000000ULL / KIB / tw : 0));
		ota_progress("velocita: lettura da file");
		t = sys_us();
		uint64_t sz = 0;
		int r = sha_file(path, hf, &sz, rb);
		tr = sys_us() - t;
		if (r == 1)
			goto stopped;
		t = sys_us();
		fd = ota_open(path, SCE_O_RDONLY, 0);
		if (fd >= 0) {
			while (sceIoRead(fd, rb, HASH_PIECE) > 0)
				if (ota_should_stop()) {
					sceIoClose(fd);
					goto stopped;
				}
			sceIoClose(fd);
		}
		tro = sys_us() - t;
		same = r == 0 && sz == size && memcmp(hf, hm, 32) == 0;
		oi("lettura + SHA-256 da file: %s ms (solo lettura %s ms); impronta uguale a quella in memoria %s", ms1(tr),
		   ms1(tro), sino(same));
	}
	ota_remove(path);
	/* ECDSA P-256 (API classica di Mbed TLS, come la verifica del manifesto) */
	ota_progress("velocita: ECDSA P-256");
	static const unsigned char pers[] = "dreamware-otaprova";
	int r = mbedtls_ctr_drbg_seed(&drbg, ota_entropy, NULL, pers, sizeof(pers) - 1);
	if (r == 0)
		r = mbedtls_pk_setup(&pk, mbedtls_pk_info_from_type(MBEDTLS_PK_ECKEY));
	if (r != 0) {
		mbed_err(r, w->err, sizeof(w->err));
		ota_esito("ERRORE preparazione ECDSA: %s (-0x%04x)", w->err, (unsigned)-r);
		goto out;
	}
	t = sys_us();
	r = mbedtls_ecp_gen_key(MBEDTLS_ECP_DP_SECP256R1, mbedtls_pk_ec(pk), mbedtls_ctr_drbg_random, &drbg);
	uint64_t tk = sys_us() - t;
	uint8_t h[32];
	static const char msg[] = "Dreamware otaprova";
	mbedtls_sha256((const unsigned char *)msg, sizeof(msg) - 1, h, 0);
	size_t siglen = 0;
	uint64_t ts = 0;
	if (r == 0) {
		t = sys_us();
		r = mbedtls_pk_sign(&pk, MBEDTLS_MD_SHA256, h, 32, w->sig, sizeof(w->sig), &siglen, mbedtls_ctr_drbg_random,
		                    &drbg);
		ts = sys_us() - t;
	}
	if (r != 0) {
		mbed_err(r, w->err, sizeof(w->err));
		ota_esito("ERRORE chiave o firma ECDSA: %s (-0x%04x)", w->err, (unsigned)-r);
		goto out;
	}
	oi("chiave P-256 creata in %s ms, firma in %s ms (%u byte)", ms1(tk), ms1(ts), (unsigned)siglen);
	if (ota_should_stop())
		goto stopped;
	uint64_t tv[3];
	int rv = 0;
	for (int i = 0; i < 3; i++) {
		t = sys_us();
		int x = mbedtls_pk_verify(&pk, MBEDTLS_MD_SHA256, h, 32, w->sig, siglen);
		tv[i] = sys_us() - t;
		if (x != 0)
			rv = x;
	}
	h[0] ^= 1;
	int rbad = mbedtls_pk_verify(&pk, MBEDTLS_MD_SHA256, h, 32, w->sig, siglen);
	if (rv != 0) {
		mbed_err(rv, w->err, sizeof(w->err));
		oe("verifica della firma giusta NON riuscita: %s (-0x%04x)", w->err, (unsigned)-rv);
	}
	oi("verifica ECDSA P-256: %s ms, %s ms, %s ms; impronta sbagliata rifiutata %s (-0x%04x)", ms1(tv[0]), ms1(tv[1]),
	   ms1(tv[2]), sino(rbad != 0), (unsigned)-rbad);
	ota_esito("SHA-256 %d MB: %s ms in memoria, %s ms da file; verifica ECDSA: %s ms (stima della proposta: 1-2 s per "
	          "2 MB, meno di 0,5 s la firma)",
	          mb, ms1(median3(tm)), werr < 0 ? "?" : ms1(tr), ms1(median3(tv)));
	goto out;
stopped:
	ota_remove(path);
	ota_interrotta();
out:
	mbedtls_pk_free(&pk);
	mbedtls_ctr_drbg_free(&drbg);
	free(w);
	free(rb);
	free(big);
}

/* ------------------------------------------------------------ firma (prova 15) */

#define FIRMA_MANIFESTO_MAX (16 * KIB)
#define FIRMA_SIG_MAX 512
#define FIRMA_CHIAVE_MAX (4 * KIB)

static int load_named(const char *name, size_t max, char **out, size_t *len, const char *what)
{
	char path[96];
	pjoin(path, sizeof(path), OTA_DIR, name);
	int r = read_whole(path, max, out, len);
	if (r == OTA_TROPPO_GRANDE)
		oe("%s %s più grande di %u byte", what, name, (unsigned)max);
	else if (r < 0)
		oe("%s %s non letto (0x%08x)", what, name, (unsigned)r);
	return r;
}

/* verifica di un manifesto: 1 valida, 0 non valida, -1 non letto */
static int firma_uno(mbedtls_pk_context *pk, const char *name, const unsigned char *sig, size_t siglen)
{
	char *m = NULL;
	size_t ml = 0;
	if (load_named(name, FIRMA_MANIFESTO_MAX, &m, &ml, "manifesto") < 0)
		return -1;
	uint8_t h[32];
	char hx[65], err[160];
	mbedtls_sha256((const unsigned char *)m, ml, h, 0); /* gli stessi byte che si verificano, senza il NUL */
	hex32(h, hx);
	oi("%s: %u byte, SHA-256 %s", name, (unsigned)ml, hx);
	uint64_t t = sys_us();
	int r = mbedtls_pk_verify(pk, MBEDTLS_MD_SHA256, h, 32, sig, siglen);
	uint64_t d = sys_us() - t;
	free(m);
	if (r == 0) {
		oi("%s: FIRMA VALIDA (%s ms)", name, ms1(d));
		return 1;
	}
	mbed_err(r, err, sizeof(err));
	oi("%s: FIRMA NON VALIDA: %s (-0x%04x)", name, err, (unsigned)-r);
	return 0;
}

static void job_firma(const char *args)
{
	static const char *const known[] = {"manifesto", "alterato", "firma", "chiave"};
	ota_opts_check(args, known, 4, 0);
	char nm[OTA_NOME_MAX + 1], na[OTA_NOME_MAX + 1], nf[OTA_NOME_MAX + 1], nk[OTA_NOME_MAX + 1];
	if (!ota_opt_name(args, "manifesto", "otaprova_manifesto.txt", nm, sizeof(nm)) ||
	    !ota_opt_name(args, "alterato", "otaprova_manifesto_alterato.txt", na, sizeof(na)) ||
	    !ota_opt_name(args, "firma", "otaprova_manifesto.sig", nf, sizeof(nf)) ||
	    !ota_opt_name(args, "chiave", "otaprova_chiave_prova.pem", nk, sizeof(nk))) {
		ota_esito("ERRORE nome di file rifiutato");
		return;
	}
	char *key = NULL, *sig = NULL, err[160];
	size_t kl = 0, sl = 0;
	mbedtls_pk_context pk;
	mbedtls_pk_init(&pk);
	if (load_named(nk, FIRMA_CHIAVE_MAX, &key, &kl, "chiave") < 0 ||
	    load_named(nf, FIRMA_SIG_MAX, &sig, &sl, "firma") < 0) {
		ota_esito("ERRORE file della chiave o della firma non letto");
		goto out;
	}
	if (strstr(key, "PRIVATE KEY")) {
		oe("il file della chiave contiene una chiave PRIVATA: rifiutato (caricare solo la pubblica)");
		ota_esito("ERRORE chiave privata rifiutata");
		goto out;
	}
	int r = mbedtls_pk_parse_public_key(&pk, (const unsigned char *)key, kl + 1); /* PEM, NUL compreso */
	if (r != 0) {
		mbed_err(r, err, sizeof(err));
		oe("chiave di prova non letta da %s: %s (-0x%04x)", nk, err, (unsigned)-r);
		ota_esito("ERRORE chiave non valida");
		goto out;
	}
	if (!mbedtls_pk_can_do(&pk, MBEDTLS_PK_ECDSA) || mbedtls_pk_get_bitlen(&pk) != 256) {
		oe("la chiave di %s non è EC P-256 (%u bit)", nk, (unsigned)mbedtls_pk_get_bitlen(&pk));
		ota_esito("ERRORE chiave non EC P-256");
		goto out;
	}
	oi("chiave di prova EC P-256 (256 bit) letta da %s", nk);
	ota_progress("firma: manifesto giusto");
	int giusto = firma_uno(&pk, nm, (const unsigned char *)sig, sl);
	ota_progress("firma: manifesto alterato");
	int alterato = firma_uno(&pk, na, (const unsigned char *)sig, sl);
	bool ok = giusto == 1 && alterato == 0;
	ota_esito("giusto accettato %s, alterato rifiutato %s -> formato della firma (DER ECDSA su SHA-256) %s",
	          giusto < 0 ? "non letto" : sino(giusto == 1), alterato < 0 ? "non letto" : sino(alterato == 0),
	          ok ? "confermato" : "NON confermato");
out:
	mbedtls_pk_free(&pk);
	free(key);
	free(sig);
}

/* ------------------------------------------------------------ esito (prove 3, 4 e 5) */

typedef struct {
	const char *es, *ar;
	uint64_t now;
	bool prev_boot; /* il risultato è di un'accensione precedente */
} esito_ctx;

static bool kvu(const esito_ctx *x, const char *key, uint64_t *v)
{
	return ota_kv_u64(x->es, key, v) || (x->ar && ota_kv_u64(x->ar, key, v));
}

/* "X ms ([a] -> [b])", oppure il motivo per cui non si misura */
static const char *span(const esito_ctx *x, const char *ka, const char *kb, bool cross)
{
	char *b = fmt_buf();
	uint64_t a = 0, c = 0;
	bool ha = strcmp(ka, "t3") == 0 ? (a = g_t_main, true) : kvu(x, ka, &a);
	bool hb = strcmp(kb, "t3") == 0   ? (c = g_t_main, true)
	          : strcmp(kb, "t4") == 0 ? (c = g_t4, g_t4 != 0)
	                                  : kvu(x, kb, &c);
	if (!ha)
		snprintf(b, FMT_W, "manca %s", ka);
	else if (!hb)
		snprintf(b, FMT_W, "manca %s", kb);
	else if (cross && x->prev_boot)
		snprintf(b, FMT_W, "non confrontabile");
	else if (c < a)
		snprintf(b, FMT_W, "non misurabile");
	else {
		/* copie locali: ms1 e at1 usano altri buffer della stessa rotazione */
		char m[24], pa[24], pb[24];
		dw_strlcpy(m, ms1(c - a), sizeof(m));
		dw_strlcpy(pa, at1(a), sizeof(pa));
		dw_strlcpy(pb, at1(c), sizeof(pb));
		char t[96];
		snprintf(t, sizeof(t), "%s ms (%s -> %s)", m, pa, pb);
		dw_strlcpy(b, t, FMT_W);
	}
	return b;
}

static uint64_t span_us(const esito_ctx *x, const char *ka, const char *kb, bool *ok)
{
	uint64_t a = 0, c = 0;
	bool ha = strcmp(ka, "t3") == 0 ? (a = g_t_main, true) : kvu(x, ka, &a);
	bool hb = strcmp(kb, "t3") == 0 ? (c = g_t_main, true) : kvu(x, kb, &c);
	*ok = ha && hb && c >= a && !(x->prev_boot && (strcmp(ka, "t3") == 0 || strcmp(kb, "t3") == 0));
	return *ok ? c - a : 0;
}

static const char *span_ms(const esito_ctx *x, const char *ka, const char *kb)
{
	bool ok;
	uint64_t v = span_us(x, ka, kb, &ok);
	if (!ok) {
		char *b = fmt_buf();
		snprintf(b, FMT_W, "?");
		return b;
	}
	return ms1(v);
}

/* Righe scritte quando sceAppMgrLoadExec è tornato: un errore, oppure (con lancio_tornato o
 * ritorno_tornato) un ritorno senza errore dopo il quale il processo non è stato sostituito. */
static void loadexec_righe(const char *es)
{
	char s[64];
	bool lt = ota_kv_find(es, OTA_K_LAN_TORNATO, NULL) != NULL, rt = ota_kv_find(es, OTA_K_RIT_TORNATO, NULL) != NULL;
	bool le = ota_kv_str(es, OTA_K_ERR_LANCIO, s, sizeof(s));
	if (lt)
		oi("lancio: LoadExec è tornato senza errore (%s) ma dopo 5 s il processo non era stato sostituito",
		   le ? s : "codici ?");
	else if (le)
		oi("lancio NON riuscito: %s (app0:, app0:/)", s);
	bool re = ota_kv_str(es, OTA_K_ERR_RITORNO, s, sizeof(s));
	if (rt)
		oi("ritorno: LoadExec è tornato senza errore (%s) ma dopo 5 s il processo non era stato sostituito",
		   re ? s : "codici ?");
	else if (re)
		oi("ritorno NON riuscito: %s (app0:eboot.bin, app0:/eboot.bin)", s);
}

/* Riepilogo del file dell'esito: full = tutto (comando esito), altrimenti solo tempi,
 * errori ed ESITO (all'avvio dopo un ritorno). */
static void esito_report(bool full)
{
	char *es = NULL, *ar = NULL, *ev = NULL;
	size_t el = 0, al = 0, vl = 0;
	int re = read_whole(OTA_ESITO, OTA_ESITO_MAX, &es, &el);
	if (full) {
		read_whole(OTA_ARGOMENTI, 1024, &ar, &al);
		read_whole(OTA_EVENTI, 32 * KIB, &ev, &vl);
	}
	if (re < 0 || !es) {
		ota_esito("nessun file dell'esito (il programma di prova non è partito?)%s",
		          re == OTA_TROPPO_GRANDE ? " (file troppo grande)" : "");
		goto out;
	}
	esito_ctx x = {es, ar, sys_us(), false};
	uint64_t v = 0;
	char s[128], s2[128];
	bool has_fmt = ota_kv_find(es, OTA_K_FORMATO, NULL) != NULL;
	uint64_t t1 = 0;
	bool h_t1 = ota_kv_u64(es, OTA_K_T1, &t1);
	x.prev_boot = h_t1 && t1 > x.now;
	if (full) {
		uint64_t rr = 0, rnow = rtc_us();
		if (ota_kv_u64(es, OTA_K_RTCFINE, &rr) || ota_kv_u64(es, OTA_K_RTC1, &rr))
			oi("risultato scritto %s s fa (RTC)%s", rnow >= rr ? s1(rnow - rr) : "?",
			   x.prev_boot ? "; di un'accensione precedente: i tempi di sistema non sono confrontabili" : "");
		else
			oi("risultato senza ora dell'orologio (manca rtc1)");
	}
	if (!has_fmt) {
		/* solo le righe scritte dal client: il programma di prova non è partito */
		loadexec_righe(es);
		ota_esito("nessun risultato del programma di prova (non è partito?)%s",
		          ota_kv_find(es, OTA_K_LAN_TORNATO, NULL)  ? ": LoadExec tornato senza errore, processo non sostituito"
		          : ota_kv_find(es, OTA_K_ERR_LANCIO, NULL) ? ": lancio non riuscito"
		                                                    : "");
		goto out;
	}
	char modo[24] = "?", fonte[16] = "?";
	ota_kv_str(es, OTA_K_MODO, modo, sizeof(modo));
	ota_kv_str(es, OTA_K_FONTE, fonte, sizeof(fonte));
	bool argv_ok = strcmp(fonte, "argv") == 0;
	if (full) {
		uint64_t pid = 0, pc = 0;
		bool hp = ota_kv_u64(es, OTA_K_PID, &pid), hc = ar && ota_kv_u64(ar, OTA_K_PID_CLIENT, &pc);
		SceUID now_pid = ota_pid();
		ota_kv_str(es, OTA_K_NOME, s, sizeof(s));
		char pcs[16] = "?";
		if (hc)
			snprintf(pcs, sizeof(pcs), "0x%08x", (unsigned)pc);
		oi("programma di prova: pid 0x%08x (client prima %s, adesso 0x%08x): stesso pid in andata %s, al ritorno %s; "
		   "nome per AppMgr %s",
		   (unsigned)pid, pcs, (unsigned)now_pid, hp && hc ? sino_l(pid == pc) : "?",
		   hp ? sino_l(pid == (uint64_t)(uint32_t)now_pid) : "?", s);
		/* argomenti visti dal programma di prova */
		char list[720];
		size_t ll = 0;
		list[0] = '\0';
		for (int i = 0; i < 10; i++) {
			char k[8];
			snprintf(k, sizeof(k), "arg%d", i);
			if (!ota_kv_str(es, k, s, sizeof(s)))
				continue;
			int n = snprintf(list + ll, sizeof(list) - ll, "%s[\"%s\"]", ll ? " " : "", s);
			if (n > 0 && (size_t)n < sizeof(list) - ll)
				ll += (size_t)n;
		}
		ota_kv_str(es, OTA_K_ARGC, s2, sizeof(s2));
		ota_kv_u64(es, OTA_K_PRIMO, &v);
		oi("argomenti visti dal programma di prova: argc %s: %s; primo elemento \"otaprova\" arrivato %s (fonte: %s)", s2,
		   list, sino_l(v == 1), fonte);
		if (ota_kv_str(es, OTA_K_APPPARAM, s, sizeof(s)))
			oi("parametro dell'app nel programma di prova: %s", s);
		v = 0;
		bool hd = ota_kv_u64(es, OTA_K_DWPS, &v);
		if (hd && v > 0)
			oi("dwps visto dal programma di prova: sì, versione %u", (unsigned)v);
		else
			oi("dwps visto dal programma di prova: %s", hd ? "no" : "?");
	}
	/* tempi */
	bool fallback = ota_kv_find(es, OTA_K_T0, NULL) == NULL;
	oi("tempi:");
	oi("  chiusura del client (t0 - t0a): %s", fallback ? "manca t0 (ripiego con il file)" : span(&x, "t0a", "t0", false));
	oi("  client -> programma di prova (%s): %s", fallback ? "t1 - t0a, ripiego: comprende la chiusura" : "t1 - t0",
	   span(&x, fallback ? "t0a" : "t0", "t1", false));
	oi("  nel programma di prova (tfine - t1): %s", span(&x, "t1", "tfine", false));
	uint64_t tf = 0;
	bool h_tf = ota_kv_u64(es, OTA_K_TFINE, &tf);
	if (h_tf && !x.prev_boot && g_t_main < tf)
		oi("  programma di prova -> client, fino a main (t3 - tfine): non misurabile (questo Dreamware è partito prima "
		   "della fine del programma di prova)");
	else
		oi("  programma di prova -> client, fino a main (t3 - tfine): %s", span(&x, "tfine", "t3", true));
	if (g_t4)
		oi("  fino all'interfaccia pronta (t4 - tfine): %s", span(&x, "tfine", "t4", true));
	else
		oi("  fino all'interfaccia pronta (t4 - tfine): %s",
		   g_returned ? "dopo, nella riga \"interfaccia pronta\"" : "manca t4 (questo Dreamware non è partito dal ritorno)");
	oi("  totale (t3 - t0a): %s", span(&x, "t0a", "t3", true));
	if (full) {
		uint64_t r1 = 0, rf = 0, sf = 0;
		if (ota_kv_u64(es, OTA_K_RTC1, &r1) && ota_kv_u64(es, OTA_K_RTCFINE, &rf) && h_t1 && h_tf && rf >= r1 &&
		    tf >= t1) {
			uint64_t dr = rf - r1, ds = tf - t1;
			sf = dr > ds ? dr - ds : ds - dr;
			oi("orologio RTC del programma di prova (rtcfine - rtc1) contro sistema (tfine - t1): d'accordo %s "
			   "(differenza %s ms%s)",
			   sino_l(sf < 500000), ms1(sf), sf < 500000 ? "" : ": standby?");
		} else {
			oi("orologio RTC del programma di prova contro sistema: non confrontabile (manca rtcfine o tfine)");
		}
		oi("ritorno con argomenti: %s", g_returned ? "sì" : "no (questo Dreamware è partito senza \"otaprova-ritorno\")");
	}
	bool attendi = strcmp(modo, "attendi") == 0;
	uint64_t nev = 0, npause = 0;
	bool h_nev = ota_kv_u64(es, OTA_K_EVENTI, &nev), h_np = ota_kv_u64(es, OTA_K_PAUSE, &npause);
	if (full && attendi) {
		int shown = 0, total = 0;
		if (ev) {
			for (char *p = ev; *p;) {
				size_t n = strcspn(p, "\r\n");
				if (n > 0) {
					if (shown < 60) {
						char line[200];
						stampabile(line, sizeof(line), p, n < sizeof(line) - 1 ? n : sizeof(line) - 1);
						oi("evento: %s", line);
						shown++;
					}
					total++;
				}
				p += n;
				while (*p == '\r' || *p == '\n')
					p++;
			}
		}
		if (total > shown)
			oi("... altre %d righe", total - shown);
		if (!ev)
			oi("nessun file degli eventi");
		char bi[16] = "-", bl[16] = "-", sb[16] = "-", pm[24] = "?", ri[16] = "?", tk[16] = "?", fo[8] = "?";
		ota_kv_str(es, OTA_K_BLOCCO_INIT, bi, sizeof(bi));
		ota_kv_str(es, OTA_K_BLOCCO, bl, sizeof(bl));
		ota_kv_str(es, OTA_K_SBLOCCO, sb, sizeof(sb));
		ota_kv_str(es, OTA_K_PAUSA_MAX, pm, sizeof(pm));
		ota_kv_str(es, OTA_K_RICHIAMI, ri, sizeof(ri));
		ota_kv_str(es, OTA_K_TICK, tk, sizeof(tk));
		ota_kv_str(es, OTA_K_FONT, fo, sizeof(fo));
		char ne[24] = "?", np[24] = "?";
		if (h_nev)
			snprintf(ne, sizeof(ne), "%llu", (unsigned long long)nev);
		if (h_np)
			snprintf(np, sizeof(np), "%llu", (unsigned long long)npause);
		oi("blocchi init %s, blocco %s, sblocco %s; eventi %s, pause %s (massima %s ms), segnali di alimentazione %s, "
		   "tick contro lo standby %s, font %s",
		   bi, bl, sb, ne, np, pm, ri, tk, strcmp(fo, "1") == 0 ? "sì" : strcmp(fo, "0") == 0 ? "no" : "?");
	}
	loadexec_righe(es);
	/* ESITO */
	if (strcmp(modo, "crash") == 0 || strcmp(modo, "esci") == 0) {
		bool ok = false;
		uint64_t dt = span_us(&x, "tfine", "t3", &ok);
		bool crash = strcmp(modo, "crash") == 0;
		ota_esito("lancia %s: programma di prova partito a %s (argomenti %s), fermo a %s; questo Dreamware partito a %s, "
		          "%s ms dopo: riaperto da dwboot? (otaprova dwbootlog)%s",
		          modo, h_t1 ? at1(t1) : "?", sino_l(argv_ok), h_tf ? at1(tf) : "?", at1(g_t_main), ok ? ms1(dt) : "?",
		          crash ? "; il sistema salva un core dump ux0:data/psp2core-*.psp2dmp: da cancellare a mano" : "");
	} else {
		char extra[160] = "";
		if (attendi) {
			uint64_t bl = 0, blk = 0;
			bool asked = ota_kv_u64(es, OTA_K_BLOCCHI, &blk) && blk == 1;
			bool locked = asked && ota_kv_u64(es, OTA_K_BLOCCO, &bl) && (int32_t)(uint32_t)bl >= 0;
			char ne[24] = "?", np[24] = "?";
			if (h_nev)
				snprintf(ne, sizeof(ne), "%llu", (unsigned long long)nev);
			if (h_np)
				snprintf(np, sizeof(np), "%llu", (unsigned long long)npause);
			snprintf(extra, sizeof(extra), "; eventi %s, pause %s, blocchi %s", ne, np,
			         asked ? sino_l(locked) : "no (non chiesti)");
		}
		ota_esito("lancia %s: argomenti all'andata %s (%s), al ritorno %s; client -> prova %s ms, prova -> client %s ms, "
		          "totale %s ms%s",
		          modo, sino_l(argv_ok), fonte, sino_l(g_returned), span_ms(&x, fallback ? "t0a" : "t0", "t1"),
		          span_ms(&x, "tfine", "t3"), span_ms(&x, "t0a", "t3"), extra);
	}
out:
	free(es);
	free(ar);
	free(ev);
}

static void job_esito(const char *args)
{
	ota_opts_check(args, NULL, 0, 0);
	esito_report(true);
}

/* ------------------------------------------------------------ dwbootlog (prova 4) */

/* dwboot.log di un'accensione: con le righe di misura di dwboot 12 (al massimo 150 di alimentazione e 400
 * dei controlli, di solito ~300 byte l'una) sta sotto i 256 KiB; dwboot 13 ne scrive molte meno (righe solo
 * ai cambi di stato) */
#define DWBOOT_READ_MAX (256 * KIB)
#define DWBOOT_LINES_MAX 2000
#define DWBOOT_LINE_MAX 560 /* una riga mostrata (le righe di misura di dwboot arrivano a ~525 byte) */
#define DWBOOT_SHOW_DEF 60  /* righe mostrate senza l'opzione righe= */

static void job_dwbootlog(const char *args)
{
	static const char *const known[] = {"righe", "misura"};
	ota_opts_check(args, known, 2, 0);
	int show_max = ota_opt_int(args, "righe", DWBOOT_SHOW_DEF, 1, DWBOOT_LINES_MAX);
	bool show_misura = ota_opt_int(args, "misura", 1, 0, 1) == 1;
	SceIoStat st;
	bool have_st = exists(OTA_DWBOOT_LOG, &st);
	SceUID fd = ota_open(OTA_DWBOOT_LOG, SCE_O_RDONLY, 0);
	if (fd < 0) {
		ota_esito("dwboot.log non aperto (0x%08x)%s", (unsigned)fd, have_st ? "" : ": il file non c'è");
		return;
	}
	char *buf = (char *)malloc(DWBOOT_READ_MAX + 1);
	const char **lines = (const char **)malloc(DWBOOT_LINES_MAX * sizeof(char *));
	char head[200];
	if (!buf || !lines) {
		sceIoClose(fd);
		free(buf);
		free(lines);
		ota_esito("ERRORE memoria insufficiente (%u KiB)", (unsigned)(DWBOOT_READ_MAX / KIB + 5));
		return;
	}
	/* prima riga (versione), poi fino agli ultimi DWBOOT_READ_MAX byte */
	int n = sceIoRead(fd, head, sizeof(head) - 1);
	head[n > 0 ? n : 0] = '\0';
	head[strcspn(head, "\r\n")] = '\0';
	uint64_t size = have_st && st.st_size > 0 ? (uint64_t)st.st_size : 0;
	bool whole = size <= DWBOOT_READ_MAX;
	sceIoLseek(fd, whole ? 0 : (SceOff)(size - DWBOOT_READ_MAX), SCE_SEEK_SET);
	size_t got = 0;
	while (got < DWBOOT_READ_MAX) {
		int k = sceIoRead(fd, buf + got, (SceSize)(DWBOOT_READ_MAX - got));
		if (k <= 0)
			break;
		got += (size_t)k;
	}
	sceIoClose(fd);
	buf[got] = '\0';
	if (!have_st)
		size = got;
	/* righe; se si è partiti a metà file la prima riga è incompleta e si salta */
	int nl = 0;
	char *p = buf;
	if (!whole) {
		char *e = strchr(p, '\n');
		p = e ? e + 1 : p + strlen(p);
	}
	while (*p && nl < DWBOOT_LINES_MAX) {
		char *e = p + strcspn(p, "\r\n");
		bool end = *e == '\0';
		*e = '\0';
		if (*p)
			lines[nl++] = p;
		if (end)
			break;
		p = e + 1;
		while (*p == '\r' || *p == '\n')
			p++;
	}
	char line[DWBOOT_LINE_MAX];
	int first = 0;
	ota_testo_utf8(line, sizeof(line), head, sizeof(line) - 1);
	DW_LOGI("otaprova: dwboot.log: %s", line);
	if (whole && nl > 0)
		first = 1; /* la prima riga è già scritta */
	if (!whole)
		DW_LOGI("otaprova: dwboot.log: ... (file più lungo di %u KiB: solo la parte finale)",
		        (unsigned)(DWBOOT_READ_MAX / KIB));
	/* le ultime show_max righe da mostrare (senza le righe di misura con misura=0) */
	int from = nl, shown = 0;
	while (from > first && shown < show_max) {
		from--;
		if (show_misura || !dw_riga_misura(lines[from]))
			shown++;
	}
	int skipped = 0;
	for (int i = first; i < from; i++)
		if (show_misura || !dw_riga_misura(lines[i]))
			skipped++;
	if (skipped > 0)
		DW_LOGI("otaprova: dwboot.log: ... (%d righe saltate, righe=N per vederne di più)", skipped);
	for (int i = from; i < nl; i++) {
		if (!show_misura && dw_riga_misura(lines[i]))
			continue;
		ota_testo_utf8(line, sizeof(line), lines[i], sizeof(line) - 1);
		DW_LOGI("otaprova: dwboot.log: %s", line);
	}
	int relaunch = 0, refused = 0, livearea = 0;
	int upd_wait = 0, upd_absent = 0, rollback = 0, rollback_ko = 0, rollback_no = 0; /* dwboot 10 e 11 */
	int seg_ignored = 0, upd_long = 0;
	int mis_alim = 0, mis_app = 0, mis_lancio = 0, mis_altre = 0; /* righe di misura (dwboot 12) */
	/* dwboot 13: Dreamware vivo fuori dall'elenco e rete di sicurezza, crash col messaggio di Sony, messaggio
	 * chiuso con riapertura o con il ripristino, chiuso prima di comparire in elenco, aperture perse riprovate,
	 * rimandate, abbandonate dopo i tentativi e senza tentativo, DRMW00002 fuori dall'elenco ma viva o chiusa,
	 * fine senza il segno */
	int dw_vivo = 0, rete = 0, crash = 0, crash_riapro = 0, crash_troppe = 0, chiuso_prima = 0, riprova = 0,
	    rimanda = 0, riprova_basta = 0, riprova_no = 0, upd_vivo = 0, upd_chiuso = 0, upd_finito = 0;
	bool watch = false, ps = false, stopped = false;
	char ps_at[24] = "?"; /* "[123,4 s]" della riga del tasto PS */
	static const char RIAP[] = "Dreamware chiuso: apertura di Dreamware 0x";
	static const char RIPR[] = "per il ripristino 0x";
	for (int i = 0; i < nl; i++) {
		const char *l = lines[i];
		if (dw_riga_misura(l)) {
			/* solo osservazione: contate a parte, mai nei conteggi delle decisioni qui sotto */
			if (strstr(l, DW_MISURA "alimentazione"))
				mis_alim++;
			else if (strstr(l, DW_MISURA "app lista"))
				mis_app++;
			else if (strstr(l, DW_MISURA "lancio di"))
				mis_lancio++;
			else
				mis_altre++;
			continue;
		}
		if (strstr(l, "aggiornamento in corso: niente riapertura"))
			upd_wait++;
		if (strstr(l, "Dreamware Aggiornamento in elenco: no"))
			upd_absent++;
		if (strstr(l, "ripristino non possibile"))
			rollback_no++;
		if (strstr(l, "ignorato: Dreamware Aggiornamento mai comparso"))
			seg_ignored++;
		if (strstr(l, "aggiornamento troppo lungo"))
			upd_long++;
		if (strstr(l, "fuori dall'elenco ma vivo"))
			dw_vivo++;
		if (strstr(l, "rete di sicurezza"))
			rete++;
		if (strstr(l, "Dreamware in crash ("))
			crash++;
		if (strstr(l, "messaggio di crash chiuso: riapro"))
			crash_riapro++;
		if (strstr(l, "messaggio di crash chiuso, ma troppe"))
			crash_troppe++;
		if (strstr(l, "chiuso prima di comparire in elenco"))
			chiuso_prima++;
		/* un nuovo tentativo dopo un'apertura persa non è un ripristino né una riapertura in più */
		bool riprovo = strstr(l, "riprovo (") != NULL;
		if (riprovo)
			riprova++;
		if (strstr(l, "rimando il nuovo tentativo"))
			rimanda++;
		if (strstr(l, "non comparso neanche dopo"))
			riprova_basta++;
		if (strstr(l, "niente nuovo tentativo ("))
			riprova_no++;
		if (strstr(l, "Dreamware Aggiornamento in elenco: no, ma vivo"))
			upd_vivo++;
		if (strstr(l, "Dreamware Aggiornamento in elenco: no, chiuso"))
			upd_chiuso++;
		if (strstr(l, "aggiornamento finito, apro Dreamware senza aspettare il segno"))
			upd_finito++;
		const char *qr = strstr(l, RIPR);
		if (qr && !riprovo) {
			rollback++;
			if (strtoul(qr + sizeof(RIPR) - 1, NULL, 16) & 0x80000000ul)
				rollback_ko++;
		}
		if (strstr(l, "sorveglianza attiva"))
			watch = true;
		if (strstr(l, "tasto PS visto dalla shell")) {
			ps = true;
			size_t al = l[0] == '[' ? strcspn(l, "]") : 0;
			if (al > 0 && l[al] == ']' && al + 1 < sizeof(ps_at))
				stampabile(ps_at, sizeof(ps_at), l, al + 1);
		}
		if (strstr(l, "mi fermo"))
			stopped = true;
		if (strstr(l, "Dreamware chiuso per uscire alla LiveArea"))
			livearea++;
		const char *q = strstr(l, RIAP);
		if (q) {
			relaunch++;
			unsigned long code = strtoul(q + sizeof(RIAP) - 1, NULL, 16);
			if (code & 0x80000000ul)
				refused++;
		}
	}
	DW_LOGI("otaprova: dwbootlog: file di %llu byte, cambiato il %s", (unsigned long long)size,
	        have_st ? date1(&st.st_mtime) : "?");
	char ps_s[64] = "no";
	if (ps)
		snprintf(ps_s, sizeof(ps_s), "sì a %s", ps_at);
	/* righe di misura: solo in un registro di dwboot 12 */
	char mis_s[160] = "";
	int mis = mis_alim + mis_app + mis_lancio + mis_altre;
	if (mis > 0)
		snprintf(mis_s, sizeof(mis_s),
		         "; righe di misura (dwboot 12, non contate sopra) %d: alimentazione %d, controlli %d, aperture %d, "
		         "altre %d",
		         mis, mis_alim, mis_app, mis_lancio, mis_altre);
	ota_esito("sorveglianza attiva %s; riaperture %d (\"Dreamware chiuso: apertura\"), di cui rifiutate %d (codice < 0); "
	          "uscite alla LiveArea %d; fermo %s (\"mi fermo\"); tasto PS visto dalla shell %s (solo la prima pressione "
	          "dall'accensione; non dice niente dei blocchi della prova 5); Dreamware fuori dall'elenco ma vivo %d volte "
	          "(rete di sicurezza %d), crash col messaggio di Sony %d (messaggio chiuso e riapertura %d, messaggio chiuso "
	          "e troppe riaperture %d), chiuso prima di comparire in elenco %d; aperture perse: nuovi tentativi %d, "
	          "rimandati per il messaggio di crash %d, abbandonate dopo i tentativi %d, senza nuovo tentativo %d; "
	          "aggiornamenti: attese senza riapertura %d, Dreamware Aggiornamento fuori dall'elenco %d volte (ma vivo %d, "
	          "chiuso %d), finiti senza aspettare il segno %d, segni ignorati (app mai comparsa) %d, attese troppo lunghe "
	          "%d, ripristini aperti %d (rifiutati %d), ripristino non possibile %d%s",
	          sino_l(watch), relaunch, refused, livearea, sino_l(stopped), ps_s, dw_vivo, rete, crash, crash_riapro,
	          crash_troppe, chiuso_prima, riprova, rimanda, riprova_basta, riprova_no, upd_wait, upd_absent, upd_vivo,
	          upd_chiuso, upd_finito, seg_ignored, upd_long, rollback, rollback_ko, rollback_no, mis_s);
	free(lines);
	free(buf);
}

/* ------------------------------------------------------------ copia interrotta (prova 11) */

#define G_SORG OTA_DIR "/otaprova_sorgente.bin"
#define G_PART OTA_DIR "/otaprova_copia.bin.part"
#define G_COPIA OTA_DIR "/otaprova_copia.bin"
#define G_TXT OTA_DIR "/otaprova_giornale.txt"
#define G_TMP OTA_DIR "/otaprova_giornale.tmp"
#define COPIA_BLOCCO_MAX (1024 * KIB)

typedef struct {
	uint64_t size;
	uint32_t block, blocks, done;
	uint8_t sha[32];
	char sha_hex[65];
} giornale;

static uint32_t blk_len(const giornale *g, uint32_t k)
{
	uint64_t off = (uint64_t)k * g->block;
	return off >= g->size ? 0 : (uint32_t)(g->size - off < g->block ? g->size - off : g->block);
}

static int giornale_scrivi(const giornale *g, uint32_t fatti, int *strada)
{
	char t[320];
	int n = snprintf(t, sizeof(t),
	                 "formato=1\ndimensione=%llu\nblocco=%u\nblocchi=%u\nfatti=%u\nsha256=%s\nrtc=%llu\nfine=1\n",
	                 (unsigned long long)g->size, (unsigned)g->block, (unsigned)g->blocks, (unsigned)fatti, g->sha_hex,
	                 (unsigned long long)rtc_us());
	int r = ota_write_file_code(G_TMP, t, (size_t)n);
	if (r < 0)
		return r;
	bool existed = exists(G_TXT, NULL);
	int way = 1;
	r = ota_rename(G_TMP, G_TXT);
	if (r < 0) {
		ota_remove(G_TXT);
		r = ota_rename(G_TMP, G_TXT);
		way = 2;
	}
	if (r >= 0 && existed && *strada == 0) {
		*strada = way;
		oi("giornale aggiornato con %s", way == 1 ? "rinomina sopra" : "cancella+rinomina");
	}
	return r;
}

/* Testo del giornale -> struttura; false se illeggibile o incoerente. */
static bool giornale_parse(const char *t, giornale *g)
{
	uint64_t f = 0, sz = 0, bl = 0, nb = 0, done = 0;
	char hx[80];
	memset(g, 0, sizeof(*g));
	if (!ota_kv_u64(t, "formato", &f) || f != 1 || !ota_kv_u64(t, "dimensione", &sz) || !ota_kv_u64(t, "blocco", &bl) ||
	    !ota_kv_u64(t, "blocchi", &nb) || !ota_kv_u64(t, "fatti", &done) || !ota_kv_str(t, "sha256", hx, sizeof(hx)) ||
	    strlen(hx) != 64)
		return false;
	if (bl == 0 || bl > COPIA_BLOCCO_MAX || sz == 0 || sz > 256ull * MIB || nb != (sz + bl - 1) / bl || done > nb)
		return false;
	g->size = sz;
	g->block = (uint32_t)bl;
	g->blocks = (uint32_t)nb;
	g->done = (uint32_t)done;
	memcpy(g->sha_hex, hx, 65);
	for (int i = 0; i < 32; i++) {
		unsigned x = 0;
		if (sscanf(hx + 2 * i, "%2x", &x) != 1)
			return false;
		g->sha[i] = (uint8_t)x;
	}
	return true;
}

/* Copia i blocchi da k0 alla fine (sorgente -> .part), sync e giornale a ogni blocco.
 * 0 = finiti, 1 = fermata, < 0 = errore (già nel registro; *k_err = blocco, base 1). */
static int copia_blocchi(const giornale *g, uint32_t k0, int pausa_ms, bool trunc, uint8_t *buf, unsigned *long_pauses,
                         uint32_t *k_err)
{
	SceUID src = ota_open(G_SORG, SCE_O_RDONLY, 0);
	if (src < 0) {
		oe("errore apertura della sorgente 0x%08x al blocco %u", (unsigned)src, (unsigned)k0 + 1);
		*k_err = k0 + 1;
		return src;
	}
	SceUID part = ota_open(G_PART, SCE_O_WRONLY | SCE_O_CREAT | (trunc ? SCE_O_TRUNC : 0), 0666);
	if (part < 0) {
		sceIoClose(src);
		oe("errore apertura del file parziale 0x%08x al blocco %u", (unsigned)part, (unsigned)k0 + 1);
		*k_err = k0 + 1;
		return part;
	}
	int strada = 0, ret = 0;
	/* pause lunghe (standby?) con l'orologio, che va avanti anche in standby: tutto il giro è
	 * coperto, fra un blocco e l'altro (pausa compresa) e durante il lavoro sul blocco (lettura,
	 * scrittura, sync, giornale) */
	uint64_t r_prev = rtc_us(), s_prev = sys_us(), p_prev = proc_us();
	for (uint32_t k = k0; k < g->blocks; k++) {
		if (ota_should_stop()) {
			ret = 1;
			break;
		}
		uint64_t rn = rtc_us(), sn = sys_us(), pn = proc_us();
		if (k > k0 && rn >= r_prev && rn - r_prev > (uint64_t)pausa_ms * 1000 + 3000000ULL) {
			(*long_pauses)++;
			oi("pausa lunga prima del blocco %u: orologio +%s s, sistema +%s ms, processo +%s ms (standby?)",
			   (unsigned)k + 1, s1(rn - r_prev), ms1(sn - s_prev), ms1(pn - p_prev));
		}
		uint64_t off = (uint64_t)k * g->block;
		uint32_t len = blk_len(g, k);
		const char *op = NULL;
		int code = 0;
		uint64_t t = sys_us();
		SceOff so = sceIoLseek(src, (SceOff)off, SCE_SEEK_SET);
		int n = so == (SceOff)off ? sceIoRead(src, buf, len) : (int)so;
		if (n != (int)len) {
			op = "di lettura";
			code = n < 0 ? n : (int)0x80010005;
		}
		if (!op) {
			so = sceIoLseek(part, (SceOff)off, SCE_SEEK_SET);
			n = so == (SceOff)off ? sceIoWrite(part, buf, len) : (int)so;
			if (n != (int)len) {
				op = "di scrittura";
				code = n < 0 ? n : (int)0x80010005;
			}
		}
		if (!op && (code = sceIoSyncByFd(part, 0)) < 0)
			op = "di sync";
		if (!op && (code = giornale_scrivi(g, k + 1, &strada)) < 0)
			op = "del giornale";
		uint64_t re = rtc_us(), se = sys_us(), pe = proc_us();
		if (re >= rn && re - rn > 3000000ULL) {
			(*long_pauses)++;
			oi("pausa lunga durante il blocco %u: orologio +%s s, sistema +%s ms, processo +%s ms (standby?)",
			   (unsigned)k + 1, s1(re - rn), ms1(se - sn), ms1(pe - pn));
		}
		if (op) {
			oe("errore %s 0x%08x al blocco %u", op, (unsigned)code, (unsigned)k + 1);
			*k_err = k + 1;
			ret = code < 0 ? code : -1;
			break;
		}
		oi("blocco %u di %u salvato (giornale aggiornato), +%s ms", (unsigned)k + 1, (unsigned)g->blocks, ms1(se - t));
		ota_progress("blocco %u di %u", (unsigned)k + 1, (unsigned)g->blocks);
		r_prev = re;
		s_prev = se;
		p_prev = pe;
		if (k + 1 < g->blocks && !ota_sleep_ms(pausa_ms)) {
			ret = 1;
			break;
		}
	}
	sceIoClose(part);
	sceIoClose(src);
	return ret;
}

/* Fine della copia: impronta del .part riletto, rinomina in otaprova_copia.bin, giornale tolto.
 * 1 = fermata, 0 = fatto (*same: impronta uguale). */
static int copia_fine(const giornale *g, uint8_t *buf, bool *same)
{
	uint8_t h[32];
	uint64_t sz = 0;
	ota_progress("impronta della copia");
	int r = sha_file(G_PART, h, &sz, buf);
	if (r == 1)
		return 1;
	*same = r == 0 && sz == g->size && memcmp(h, g->sha, 32) == 0;
	ota_remove(G_COPIA);
	int rn = ota_rename(G_PART, G_COPIA);
	if (rn < 0)
		ow("rinomina del file parziale in otaprova_copia.bin non riuscita (0x%08x)", (unsigned)rn);
	ota_remove(G_TXT);
	ota_remove(G_TMP);
	return 0;
}

static void job_copia(const char *args)
{
	static const char *const known[] = {"mb", "blocco", "pausa"};
	ota_opts_check(args, known, 3, 0);
	int mb = ota_opt_int(args, "mb", 64, 1, 256);
	int bk = ota_opt_int(args, "blocco", 1024, 64, 1024);
	if (bk % 64) {
		ow("blocco=%d non è un multiplo di 64: uso 1024", bk);
		bk = 1024;
	}
	int pausa = ota_opt_int(args, "pausa", 250, 0, 2000);
	if (exists(G_TXT, NULL) || exists(G_TMP, NULL)) {
		oi("c'è il giornale di una copia precedente: otaprova giornale / riprendi / pulisci");
		ota_esito("non cominciata: c'è già un giornale");
		return;
	}
	ota_mkdir();
	SceIoDevInfo info;
	memset(&info, 0, sizeof(info));
	int rd = sceIoDevctl("ux0:", 0x3001, NULL, 0, &info, sizeof(info));
	uint64_t need = (uint64_t)(2 * mb + 64) * MIB;
	if (rd < 0)
		ow("spazio libero non letto (0x%08x): proseguo", (unsigned)rd);
	else if ((uint64_t)info.free_size < need) {
		ota_esito("spazio insufficiente (liberi %llu MB, servono %llu MB)",
		          (unsigned long long)((uint64_t)info.free_size / MIB), (unsigned long long)(need / MIB));
		return;
	} else
		oi("spazio libero su ux0: %llu MB (servono %llu MB)", (unsigned long long)((uint64_t)info.free_size / MIB),
		   (unsigned long long)(need / MIB));
	giornale g;
	memset(&g, 0, sizeof(g));
	g.size = (uint64_t)mb * MIB;
	g.block = (uint32_t)bk * KIB;
	g.blocks = (uint32_t)((g.size + g.block - 1) / g.block);
	uint8_t *buf = (uint8_t *)malloc(g.block);
	if (!buf) {
		ota_esito("ERRORE memoria insufficiente (%u KiB)", (unsigned)(g.block / KIB));
		return;
	}
	uint64_t t0 = sys_us(), rt0 = rtc_us();
	/* sorgente: si crea solo se manca o ha un'altra dimensione */
	ota_remove(G_COPIA);
	SceIoStat st;
	bool have = exists(G_SORG, &st) && (uint64_t)st.st_size == g.size;
	uint64_t t = sys_us();
	if (!have) {
		ota_progress("sorgente: scrittura");
		SceUID fd = ota_open(G_SORG, SCE_O_WRONLY | SCE_O_CREAT | SCE_O_TRUNC, 0666);
		if (fd < 0) {
			ota_esito("ERRORE sorgente non creata (0x%08x)", (unsigned)fd);
			goto out;
		}
		mbedtls_sha256_context c;
		mbedtls_sha256_init(&c);
		mbedtls_sha256_starts(&c, 0);
		int err = 0;
		for (uint32_t k = 0; k < g.blocks && err == 0; k++) {
			if (ota_should_stop()) {
				err = 1;
				break;
			}
			uint32_t len = blk_len(&g, k);
			ota_fill(buf, (uint64_t)k * g.block, len);
			mbedtls_sha256_update(&c, buf, len);
			int n = sceIoWrite(fd, buf, len);
			if (n != (int)len)
				err = n < 0 ? n : (int)0x80010005;
		}
		int s = sceIoSyncByFd(fd, 0);
		sceIoClose(fd);
		if (err == 0 && s < 0)
			err = s;
		if (err == 0)
			mbedtls_sha256_finish(&c, g.sha);
		mbedtls_sha256_free(&c);
		if (err == 1) {
			ota_interrotta();
			goto out;
		}
		if (err < 0) {
			ota_esito("ERRORE scrittura della sorgente (0x%08x)", (unsigned)err);
			goto out;
		}
	} else {
		ota_progress("sorgente: impronta");
		uint64_t sz = 0;
		uint8_t *hb = (uint8_t *)malloc(HASH_PIECE);
		int r = hb ? sha_file(G_SORG, g.sha, &sz, hb) : (int)0x80020001;
		free(hb);
		if (r == 1) {
			ota_interrotta();
			goto out;
		}
		if (r < 0) {
			ota_esito("ERRORE sorgente illeggibile (0x%08x)", (unsigned)r);
			goto out;
		}
	}
	hex32(g.sha, g.sha_hex);
	oi("sorgente pronta: %d MB, SHA-256 %s, %s ms%s", mb, g.sha_hex, ms1(sys_us() - t), have ? " (c'era già)" : "");
	unsigned long_pauses = 0;
	uint32_t k_err = 0;
	int r = copia_blocchi(&g, 0, pausa, true, buf, &long_pauses, &k_err);
	if (r == 1) {
		ota_interrotta();
		goto out;
	}
	if (r < 0) {
		char gt[320];
		giornale gg;
		uint32_t gd = read_small(G_TXT, gt, sizeof(gt)) > 0 && giornale_parse(gt, &gg) ? gg.done : 0;
		ota_esito("fermata al blocco %u per un errore (0x%08x): il giornale dice %u blocchi; otaprova giornale per il "
		          "controllo, otaprova riprendi per continuare",
		          (unsigned)k_err, (unsigned)r, (unsigned)gd);
		goto out;
	}
	bool same = false;
	uint8_t *hb = (uint8_t *)malloc(HASH_PIECE);
	r = hb ? copia_fine(&g, hb, &same) : 0;
	free(hb);
	if (r == 1) {
		ota_interrotta();
		goto out;
	}
	uint64_t rt1 = rtc_us();
	ota_esito("completata, SHA-256 uguale %s, durata %s s (orologio %s s), pause lunghe %u", sino(same), s1(sys_us() - t0),
	          rt1 >= rt0 ? s1(rt1 - rt0) : "?", long_pauses);
out:
	free(buf);
}

typedef struct {
	int fonte;          /* 0 nessuna, 1 giornale, 2 temporaneo */
	int txt_st, tmp_st; /* 0 assente, 1 intero, 2 troncato */
	bool g_ok;
	giornale g;
	bool part, copia;
	uint64_t part_size;
	uint32_t good;
	int64_t first_bad; /* -1 nessuno */
	const char *next;
	int src; /* 0 intatta, 1 ROVINATA, 2 assente */
	bool coerente;
} controllo;

/* stato di un file del giornale: 0 assente, 1 intero (fine=1 e leggibile), 2 troncato */
static int giornale_leggi(const char *path, giornale *g)
{
	char t[320];
	int n = read_small(path, t, sizeof(t));
	if (n < 0 && !exists(path, NULL))
		return 0;
	if (n > 0 && ota_kv_find(t, "fine", NULL) && giornale_parse(t, g))
		return 1;
	return 2;
}

/* blocco k del file parziale giusto? (letto a pezzi di 64 KiB e confrontato con il motivo) */
static int blocco_giusto(SceUID fd, const giornale *g, uint32_t k, uint8_t *b1, uint8_t *b2)
{
	uint64_t off = (uint64_t)k * g->block;
	uint32_t len = blk_len(g, k);
	if (sceIoLseek(fd, (SceOff)off, SCE_SEEK_SET) != (SceOff)off)
		return 0;
	for (uint32_t o = 0; o < len; o += HASH_PIECE) {
		uint32_t n = len - o < HASH_PIECE ? len - o : HASH_PIECE;
		int got = sceIoRead(fd, b1, n);
		if (got != (int)n)
			return 0;
		ota_fill(b2, off + o, n);
		if (memcmp(b1, b2, n) != 0)
			return 0;
	}
	return 1;
}

/* Controllo del giornale (giornale e riprendi): nessuna scrittura. 0 = fatto, 1 = fermata. */
static int giornale_controlla(controllo *c, uint8_t *b1, uint8_t *b2)
{
	memset(c, 0, sizeof(*c));
	c->first_bad = -1;
	c->next = "?";
	giornale gt, gp;
	c->txt_st = giornale_leggi(G_TXT, &gt);
	c->tmp_st = giornale_leggi(G_TMP, &gp);
	static const char *const ST[] = {"assente", "intero", "troncato"};
	if (c->txt_st == 1) {
		c->fonte = 1;
		c->g = gt;
	} else if (c->tmp_st == 1) {
		c->fonte = 2;
		c->g = gp;
	}
	c->g_ok = c->fonte != 0;
	oi("fonte %s; giornale %s; temporaneo %s", c->fonte == 1 ? "giornale" : c->fonte == 2 ? "temporaneo" : "nessuna",
	   ST[c->txt_st], ST[c->tmp_st]);
	SceIoStat st;
	c->part = exists(G_PART, &st);
	c->part_size = c->part && st.st_size > 0 ? (uint64_t)st.st_size : 0;
	c->copia = exists(G_COPIA, NULL);
	char ps[40] = "assente";
	if (c->part)
		snprintf(ps, sizeof(ps), "%llu byte", (unsigned long long)c->part_size);
	oi("file parziale %s; otaprova_copia.bin presente %s", ps, sino_l(c->copia));
	if (!c->g_ok)
		return 0;
	const giornale *g = &c->g;
	/* blocchi annotati */
	SceUID fd = c->part ? ota_open(G_PART, SCE_O_RDONLY, 0) : -1;
	for (uint32_t k = 0; k < g->done; k++) {
		if (ota_should_stop()) {
			if (fd >= 0)
				sceIoClose(fd);
			return 1;
		}
		if ((k & 7) == 0)
			ota_progress("controllo del blocco %u di %u", (unsigned)k + 1, (unsigned)g->done);
		if (fd >= 0 && blocco_giusto(fd, g, k, b1, b2))
			c->good++;
		else if (c->first_bad < 0)
			c->first_bad = k;
	}
	if (c->first_bad >= 0)
		oi("blocchi annotati giusti %u di %u; primo sbagliato %lld", (unsigned)c->good, (unsigned)g->done,
		   (long long)c->first_bad + 1);
	else
		oi("blocchi annotati giusti %u di %u; primo sbagliato nessuno", (unsigned)c->good, (unsigned)g->done);
	/* il blocco dopo l'ultimo annotato */
	if (g->done >= g->blocks) {
		c->next = "nessuno (tutti annotati)";
	} else {
		uint64_t off = (uint64_t)g->done * g->block;
		uint32_t len = blk_len(g, g->done);
		if (!c->part || c->part_size <= off)
			c->next = "assente";
		else if (c->part_size < off + len)
			c->next = "scritto in parte";
		else if (fd >= 0 && blocco_giusto(fd, g, g->done, b1, b2))
			c->next = "intero e giusto ma non annotato";
		else
			c->next = "sbagliato";
	}
	if (fd >= 0)
		sceIoClose(fd);
	oi("blocco successivo (%u): %s", (unsigned)g->done + 1, c->next);
	/* sorgente */
	SceIoStat ss;
	if (!exists(G_SORG, &ss)) {
		c->src = 2;
	} else {
		uint8_t h[32];
		uint64_t sz = 0;
		int r = sha_file(G_SORG, h, &sz, b1);
		if (r == 1)
			return 1;
		c->src = r == 0 && sz == g->size && memcmp(h, g->sha, 32) == 0 ? 0 : 1;
	}
	oi("sorgente %s (attese %llu byte, SHA-256 %s)", c->src == 0 ? "intatta" : c->src == 1 ? "ROVINATA" : "assente",
	   (unsigned long long)g->size, g->sha_hex);
	c->coerente = c->good == g->done && c->src == 0;
	return 0;
}

static void job_giornale(const char *args)
{
	ota_opts_check(args, NULL, 0, 0);
	uint8_t *b1 = (uint8_t *)malloc(HASH_PIECE), *b2 = (uint8_t *)malloc(HASH_PIECE);
	controllo c;
	if (!b1 || !b2) {
		ota_esito("ERRORE memoria insufficiente (%u KiB)", (unsigned)(2 * HASH_PIECE / KIB));
		goto out;
	}
	if (giornale_controlla(&c, b1, b2) == 1) {
		ota_interrotta();
		goto out;
	}
	if (!c.g_ok) {
		ota_esito("coerente NO; nessun giornale leggibile; file parziale %s; otaprova_copia.bin presente %s",
		          c.part ? "presente" : "assente", sino_l(c.copia));
		goto out;
	}
	ota_esito("coerente %s; giornale %u di %u blocchi (%s); file parziale %llu byte; blocchi annotati giusti %u di %u; "
	          "blocco successivo %s; sorgente %s",
	          sino(c.coerente), (unsigned)c.g.done, (unsigned)c.g.blocks, c.fonte == 1 ? "giornale" : "temporaneo",
	          (unsigned long long)c.part_size, (unsigned)c.good, (unsigned)c.g.done, c.next,
	          c.src == 0 ? "intatta" : c.src == 1 ? "ROVINATA" : "assente");
out:
	free(b1);
	free(b2);
}

static void job_riprendi(const char *args)
{
	static const char *const known[] = {"pausa"};
	ota_opts_check(args, known, 1, 0);
	int pausa = ota_opt_int(args, "pausa", 250, 0, 2000);
	uint8_t *b1 = (uint8_t *)malloc(HASH_PIECE), *b2 = (uint8_t *)malloc(HASH_PIECE), *buf = NULL;
	controllo c;
	if (!b1 || !b2) {
		ota_esito("ERRORE memoria insufficiente (%u KiB)", (unsigned)(2 * HASH_PIECE / KIB));
		goto out;
	}
	if (giornale_controlla(&c, b1, b2) == 1) {
		ota_interrotta();
		goto out;
	}
	if (c.fonte == 0) {
		if (c.part) {
			ota_esito("c'è il file parziale ma nessun giornale (spento prima del primo blocco?): otaprova pulisci e "
			          "ricomincia");
		} else if (c.copia) {
			/* solo la copia finita: confronto con l'impronta ricalcolata della sorgente */
			uint8_t hc[32], hs[32];
			uint64_t zc = 0, zs = 0;
			int rc = sha_file(G_COPIA, hc, &zc, b1);
			int rs = rc == 0 ? sha_file(G_SORG, hs, &zs, b1) : 0;
			if (rc == 1 || rs == 1) {
				ota_interrotta();
				goto out;
			}
			ota_esito("niente da riprendere: c'è solo otaprova_copia.bin (%llu byte); SHA-256 uguale a quella della "
			          "sorgente %s",
			          (unsigned long long)zc, rc == 0 && rs == 0 ? sino(zc == zs && memcmp(hc, hs, 32) == 0) : "illeggibile");
		} else {
			ota_esito("nessun giornale (otaprova copia per cominciare)");
		}
		goto out;
	}
	oi("controllo: coerente %s; giornale %u di %u blocchi; blocchi annotati giusti %u di %u; blocco successivo %s",
	   sino(c.coerente), (unsigned)c.g.done, (unsigned)c.g.blocks, (unsigned)c.good, (unsigned)c.g.done, c.next);
	if (c.src != 0) {
		ota_esito("non ripresa: sorgente %s (otaprova pulisci e ricomincia)", c.src == 1 ? "ROVINATA" : "assente");
		goto out;
	}
	uint32_t k0 = c.first_bad >= 0 && (uint32_t)c.first_bad < c.g.done ? (uint32_t)c.first_bad : c.g.done;
	buf = (uint8_t *)malloc(c.g.block);
	if (!buf) {
		ota_esito("ERRORE memoria insufficiente (%u KiB)", (unsigned)(c.g.block / KIB));
		goto out;
	}
	oi("riprendo dal blocco %u di %u", (unsigned)k0 + 1, (unsigned)c.g.blocks);
	uint64_t t0 = sys_us(), rt0 = rtc_us();
	unsigned long_pauses = 0;
	uint32_t k_err = 0;
	int r = k0 < c.g.blocks ? copia_blocchi(&c.g, k0, pausa, false, buf, &long_pauses, &k_err) : 0;
	if (r == 1) {
		ota_interrotta();
		goto out;
	}
	if (r < 0) {
		ota_esito("fermata al blocco %u per un errore (0x%08x): otaprova giornale per il controllo, otaprova riprendi "
		          "per continuare",
		          (unsigned)k_err, (unsigned)r);
		goto out;
	}
	bool same = false;
	if (copia_fine(&c.g, b1, &same) == 1) {
		ota_interrotta();
		goto out;
	}
	uint64_t rt1 = rtc_us();
	ota_esito("copia finita dal blocco %u, SHA-256 uguale %s, durata %s s (orologio %s s), pause lunghe %u",
	          (unsigned)k0 + 1, sino(same), s1(sys_us() - t0), rt1 >= rt0 ? s1(rt1 - rt0) : "?", long_pauses);
out:
	free(buf);
	free(b1);
	free(b2);
}

/* ------------------------------------------------------------ VPK a mano (prova 14) */

static const char *const SEGNI[] = {"otaprova_segno.old", "otaprova_segno.new", "otaprova_versione.txt"};

static void job_segni(const char *args)
{
	ota_opts_check(args, NULL, 0, 0);
	int ok = 0, codes[3];
	for (int i = 0; i < 3; i++) {
		char path[96], text[96];
		pjoin(path, sizeof(path), OTA_APP_DIR, SEGNI[i]);
		int n = snprintf(text, sizeof(text), "otaprova: segno di prova, rtc=%llu\n", (unsigned long long)rtc_us());
		codes[i] = ota_write_file_code(path, text, (size_t)n);
		oi("%s: 0x%08x", path, (unsigned)codes[i]);
		if (codes[i] >= 0)
			ok++;
	}
	ota_esito("creati %d di 3 (codici 0x%08x, 0x%08x, 0x%08x)", ok, (unsigned)codes[0], (unsigned)codes[1],
	          (unsigned)codes[2]);
}

static void job_segnicontrolla(const char *args)
{
	ota_opts_check(args, NULL, 0, 0);
	int left = 0;
	for (int i = 0; i < 3; i++) {
		char path[96], fl[100];
		pjoin(path, sizeof(path), OTA_APP_DIR, SEGNI[i]);
		SceIoStat st;
		int rs = sceIoGetstat(path, &st);
		if (rs < 0) {
			oi("%s: presente no (0x%08x)", path, (unsigned)rs);
			continue;
		}
		left++;
		oi("%s: presente sì, %llu byte, \"%s\"", path, (unsigned long long)st.st_size, first_line(path, fl, sizeof(fl)));
	}
	static const char *const CTX[] = {"app0:eboot.bin", "app0:otaprova.self", "app0:dwps.skprx", "app0:dwboot.suprx"};
	for (int i = 0; i < 4; i++) {
		SceIoStat st;
		int rs = sceIoGetstat(CTX[i], &st);
		if (rs < 0)
			oi("%s: assente (0x%08x)", CTX[i], (unsigned)rs);
		else
			oi("%s: %llu byte, cambiato il %s", CTX[i], (unsigned long long)st.st_size, date1(&st.st_mtime));
	}
	ota_esito("rimasti %d di 3 -> %s", left,
	          left == 3   ? "con il VPK a mano la cartella dell'app non viene rifatta (3)"
	          : left == 0 ? "con il VPK a mano la cartella dell'app viene rifatta (0)"
	                      : "in parte");
}

/* ------------------------------------------------------------ pulisci */

#if DW_BUILD_SVILUPPO
/* file della tappa 4 nella cartella di prova ("pulisci" e "ota-pulisci") */
static const char *const T4_FILE[] = {OT4_INSTALLA_OPZIONI, OT4_GUASTO, OT4_AGG_GUASTO, OT4_M1_NEW, OT4_M2_NEW,
                                      OTA_M2_AVVIO};
#endif

static void pulisci_uno(const char *path, int *removed)
{
	if (!exists(path, NULL))
		return;
	int r = ota_remove(path);
	oi("%s: c'era, %s (0x%08x)", path, r >= 0 ? "tolto" : "NON tolto", (unsigned)r);
	if (r >= 0)
		(*removed)++;
}

static void job_pulisci(const char *args)
{
	ota_opts_check(args, NULL, 0, 0);
	static const char *const PROVA[] = {"otaprova_esito.txt",      "otaprova_eventi.txt",   "otaprova_argomenti.txt",
	                                    "otaprova_sorgente.bin",   "otaprova_copia.bin.part", "otaprova_copia.bin",
	                                    "otaprova_giornale.txt",   "otaprova_giornale.tmp", "otaprova_velocita.bin",
	                                    "otaprova.dat",            "otaprova.new",
	                                    /* strada B: seconda app e crash voluti */
	                                    "otaprova_seconda.richiesta", "otaprova_seconda_esito.txt",
	                                    "otaprova_seconda_eventi.txt", "otaprova_seconda_lancio.txt",
	                                    "otaprova_seconda_dwboot.txt", "otaprova_crashavvio.txt",
	                                    "otaprova_crashavvio.log", "otaprova_sposta.new",
	                                    /* tappa 1: cattura del menu di emergenza ("shot" di DRMW00002) */
	                                    "otaprova_menu.rgba",
	                                    /* tappa 2: "maiuscole" interrotta fra la scrittura e la cancellazione */
	                                    "otaprova_Maiuscole.txt", "otaprova_maiuscole.txt"};
	int removed = 0;
	for (int pass = 0; pass < 2; pass++) {
		int n = pass == 0 ? OTA_N_APP_NOMI : (int)(sizeof(PROVA) / sizeof(PROVA[0]));
		for (int i = 0; i < n; i++) {
			char path[96];
			pjoin(path, sizeof(path), pass == 0 ? OTA_APP_DIR : OTA_DIR, pass == 0 ? OTA_APP_NOMI[i] : PROVA[i]);
			pulisci_uno(path, &removed);
		}
	}
	pulisci_uno(OTA_APP0_NEW, &removed); /* prova 2, passo h, se app0: non è la cartella dell'app */
	for (int i = 0; i < OTA_N_ALTRI_SCRIVIBILI; i++) /* prova 2b */
		pulisci_uno(OTA_ALTRI_SCRIVIBILI[i], &removed);
	for (int i = 0; i < OTA_N_SEGNI_VERI; i++) /* strada B: i tre segni di ux0:data/dreamware-ota */
		pulisci_uno(OTA_SEGNI_VERI[i], &removed);
#if DW_BUILD_SVILUPPO
	for (size_t i = 0; i < sizeof(T4_FILE) / sizeof(T4_FILE[0]); i++) /* tappa 4: opzioni, guasti, misure */
		pulisci_uno(T4_FILE[i], &removed);
	static const char *const DIARIO[] = {DIA_FILE, DIA_FILE_PRIMA, DIA_SEGNO};
	if (dwdia_acceso()) /* può essere l'unica traccia di un blocco */
		oi("diario di rete acceso: i suoi file restano (otaprova diario togli)");
	else
		for (size_t i = 0; i < sizeof(DIARIO) / sizeof(DIARIO[0]); i++)
			pulisci_uno(DIARIO[i], &removed);
#endif
	ota_esito("tolti %d file (i file caricati e le cartelle restano; i core dump ux0:data/psp2core-*.psp2dmp delle "
	          "prove con crash si cancellano a mano)",
	          removed);
}

/* ------------------------------------------------------------ strada B: aiuti comuni */

/* Ultimi max byte di un file (tutto se più corto) in un buffer nuovo con NUL finale; byte letti o
 * codice d'errore. */
static int read_tail(const char *p, size_t max, char **out)
{
	*out = NULL;
	SceIoStat st;
	bool have = exists(p, &st);
	SceUID fd = ota_open(p, SCE_O_RDONLY, 0);
	if (fd < 0)
		return fd;
	char *b = (char *)malloc(max + 1);
	if (!b) {
		sceIoClose(fd);
		return (int)0x80020001; /* memoria */
	}
	uint64_t size = have && st.st_size > 0 ? (uint64_t)st.st_size : 0;
	if (size > max)
		sceIoLseek(fd, (SceOff)(size - max), SCE_SEEK_SET);
	size_t got = 0;
	while (got < max) {
		int k = sceIoRead(fd, b + got, (SceSize)(max - got));
		if (k <= 0)
			break;
		got += (size_t)k;
	}
	sceIoClose(fd);
	b[got] = '\0';
	*out = b;
	return (int)got;
}

/* Stato di dwboot dal suo registro: numero della prima riga e, sugli ultimi DWBOOT_READ_MAX byte come
 * dwbootlog (tutto il registro di un'accensione, anche con le righe di misura di dwboot 12),
 * sorveglianza attiva e "mi fermo". */
typedef struct {
	int rc;        /* lettura della prima riga: byte letti o codice d'errore */
	char num[12];  /* "10", "?" */
	int n;         /* numero (0 se "?") */
	bool sorveglia; /* "sorveglianza attiva" */
	bool fermo;     /* "mi fermo" */
} dwboot_stato;

static void dwboot_leggi(dwboot_stato *d)
{
	char head[200];
	memset(d, 0, sizeof(*d));
	d->rc = read_small(OTA_DWBOOT_LOG, head, sizeof(head));
	if (d->rc < 0)
		head[0] = '\0';
	head[strcspn(head, "\r\n")] = '\0';
	dwboot_number(head, d->num, sizeof(d->num));
	d->n = strcmp(d->num, "?") == 0 ? 0 : atoi(d->num);
	char *tail = NULL;
	if (read_tail(OTA_DWBOOT_LOG, DWBOOT_READ_MAX, &tail) >= 0 && tail) {
		d->sorveglia = strstr(tail, "sorveglianza attiva") != NULL;
		d->fermo = strstr(tail, "mi fermo") != NULL;
	}
	free(tail);
}

/* Avviso se nel registro c'è un dwboot più vecchio di questa build (uno nuovo conta solo dopo un riavvio): con
 * dwboot 13 o 14 manca la rifinitura di 15 (prima apertura dopo l'OK al messaggio di crash alla 3ª assenza,
 * come una chiusura normale; a 13 anche quella di 14, sullo stesso punto), con 11 e 12 anche le correzioni di
 * 13. Da rivedere con un dwboot nuovo (test_dwboot_riga_misura controlla il numero). */
static void dwboot_avviso_vecchio(const dwboot_stato *d)
{
	if (d->n >= DW_DWBOOT_NUMERO)
		return;
	if (d->n >= 13)
		ow("nel registro c'è dwboot %s: la rifinitura di dwboot %d (apertura dopo l'OK al messaggio di crash) "
		   "arriva solo dopo un riavvio",
		   d->num, DW_DWBOOT_NUMERO);
	else
		ow("nel registro c'è dwboot %s: le correzioni di dwboot 13 (app sospesa, crash, aperture perse) e la "
		   "rifinitura di dwboot %d (apertura dopo l'OK al messaggio di crash) arrivano solo dopo un riavvio",
		   d->num, DW_DWBOOT_NUMERO);
}

/* Righe di un testo nel registro con un prefisso, al massimo max; ritorna quante righe non vuote ci
 * sono in tutto. UTF-8 valido passa (i file sono in italiano), i caratteri di controllo no. */
static int righe_registro(const char *t, int max, const char *pref)
{
	int shown = 0, total = 0;
	for (const char *p = t; p && *p;) {
		size_t n = strcspn(p, "\r\n");
		if (n > 0) {
			if (shown < max) {
				char line[DWBOOT_LINE_MAX];
				ota_testo_utf8(line, sizeof(line), p, n);
				oi("%s%s", pref, line);
				shown++;
			}
			total++;
		}
		p += n;
		while (*p == '\r' || *p == '\n')
			p++;
	}
	if (total > shown)
		oi("%s... altre %d righe", pref, total - shown);
	return total;
}

/* Segno vero: "presente \"<prima riga>\"" o "assente" in out. */
static const char *segno_ora(const char *path, char *out, size_t cap)
{
	SceIoStat st;
	if (!exists(path, &st)) {
		snprintf(out, cap, "assente");
		return out;
	}
	char fl[64];
	first_line(path, fl, sizeof(fl));
	snprintf(out, cap, "presente \"%s\"", fl);
	return out;
}

/* c'è il giornale di un aggiornamento vero, in qualunque fase? (solo stat) */
static bool giornale_c_e(void)
{
	return exists(DW_OI_GIORNALE, NULL) || exists(DW_OI_GIORNALE ".tmp", NULL);
}

/* ------------------------------------------------------------ crashavvio (prova 4) */

static void job_crashavvio(const char *args)
{
	static const char *const known[] = {"forza", "ritardo"};
	ota_opts_check(args, known, 2, 1);
	char *end = NULL;
	long n = strtol(args, &end, 10);
	if (end == args || (*end != ' ' && *end != '\0') || n < 1 || n > OTA_CRASH_MAX) {
		ota_esito("rifiutato: serve N da 1 a %d (otaprova crashavvio N [ritardo=0-%d] [forza=1])", OTA_CRASH_MAX,
		          OTA_CRASH_RITARDO_MAX_MS);
		return;
	}
	int forza = ota_opt_int(end, "forza", 0, 0, 1);
	int ritardo = ota_opt_int(end, "ritardo", OTA_CRASH_RITARDO_MAX_MS, 0, OTA_CRASH_RITARDO_MAX_MS);
	if (giornale_c_e()) { /* con un giornale versione.in_prova è quello vero: all'avvio dopo non si tocca */
		ota_esito("rifiutato: c'è il giornale di un aggiornamento (otaprova ota-stato; per le prove di crash di una "
		          "versione nuova: otaprova guasto)");
		return;
	}
	if (forza != 1) {
		dwboot_stato d;
		dwboot_leggi(&d);
		char why[160] = "";
		if (d.rc < 0)
			snprintf(why, sizeof(why), "dwboot.log non letto (0x%08x)", (unsigned)d.rc);
		else if (d.n < DW_DWBOOT_MINIMO)
			snprintf(why, sizeof(why),
			         "nel registro c'è dwboot %s: serve almeno dwboot %d (dopo il deploy riavvia la PSVITA)", d.num,
			         DW_DWBOOT_MINIMO);
		else if (!d.sorveglia)
			snprintf(why, sizeof(why), "dwboot non sorveglia (manca \"sorveglianza attiva\"): nessuno riaprirebbe "
			                           "Dreamware");
		else if (d.fermo)
			snprintf(why, sizeof(why), "dwboot si è fermato (\"mi fermo\"): nessuno riaprirebbe Dreamware");
		else if (!exists(DW_AGG_EBOOT, NULL))
			snprintf(why, sizeof(why), "Dreamware Aggiornamento (DRMW00002) non installato: il ripristino non "
			                           "partirebbe");
		if (why[0]) {
			ota_esito("rifiutato: %s (forza=1 per scavalcare)", why);
			return;
		}
		dwboot_avviso_vecchio(&d);
	}
	ota_mkdir();
	ota_mkdir_vera();
	/* risultati delle prove precedenti (2d, 5, crash di prima): seconda-esito deve mostrare solo
	 * questa corsa */
	static const char *const VECCHI[] = {OTA_CRASH_REGISTRO, OTA_SECONDA_ESITO, OTA_SECONDA_EVENTI,
	                                     OTA_SECONDA_LANCIO, OTA_SECONDA_DWBOOT, OTA_SECONDA_RICHIESTA};
	int tolti = 0;
	for (size_t i = 0; i < sizeof(VECCHI) / sizeof(VECCHI[0]); i++)
		if (ota_remove(VECCHI[i]) >= 0)
			tolti++;
	char t[24];
	int k = snprintf(t, sizeof(t), "%ld\nr=%d\n", n, ritardo);
	int rc = ota_write_file_code(OTA_CRASH_CONTATORE, t, (size_t)k);
	if (rc < 0) {
		ota_esito("contatore non scritto (0x%08x): niente crash", (unsigned)rc);
		return;
	}
	char s[96];
	k = snprintf(s, sizeof(s), "%llu\nda=otaprova crashavvio %ld\n", (unsigned long long)sys_us(), n);
	int rs = ota_write_file_code(DW_OTA_IN_PROVA, s, (size_t)k);
	if (rs < 0) {
		int rr = ota_remove(OTA_CRASH_CONTATORE);
		ota_esito("segno versione.in_prova non scritto (0x%08x): contatore tolto (0x%08x), niente crash", (unsigned)rs,
		          (unsigned)rr);
		return;
	}
	ota_esito("contatore %ld scritto (0x%08x), segno versione.in_prova (0x%08x), %d file di prove precedenti tolti: al "
	          "prossimo avvio di Dreamware %ld crash voluti, ciascuno %d ms dopo l'apertura%s (per cominciare: riavvia "
	          "la PSVITA oppure exit; L tenuto all'apertura li annulla). Per il ripristino servono almeno 4 crash dopo "
	          "un riavvio, 3 dopo exit; 6 va bene in tutti e due i casi",
	          n, (unsigned)rc, (unsigned)rs, tolti, n, ritardo,
	          ritardo < 1000 ? ", prima che dwboot veda Dreamware fra le app (da dwboot 13)" : "");
}

/* ------------------------------------------------------------ seconda-esito (prove 2d, 5 e 4) */

/* Solo l'esito delle prove "otaprova seconda ...": un lavoro vero, il menu di emergenza e il ritorno chiesto da dwboot
 * (anche dopo "otaprova crashavvio") non scrivono più niente nella cartella di prova, si leggono in ota.log. */

/* "X" ms fra due chiavi (b - a), "?" se manca una delle due o il tempo va indietro */
static const char *kv_span_ms(bool ha, uint64_t a, bool hb, uint64_t b)
{
	if (!ha || !hb || b < a) {
		char *o = fmt_buf();
		snprintf(o, FMT_W, "?");
		return o;
	}
	return ms1(b - a);
}

static void job_seconda_esito(const char *args)
{
	ota_opts_check(args, NULL, 0, 0);
	char *es = NULL, *lan = NULL, *ev = NULL, *dwb = NULL, *crl = NULL;
	size_t el = 0, ll = 0, vl = 0, dl = 0, cl = 0;
	/* (a) richiesta rimasta? */
	oi("richiesta: %s", exists(OTA_SECONDA_RICHIESTA, NULL) ? "rimasta (la seconda app non l'ha letta)"
	                                                        : "non c'è (letta e tolta, o mai scritta)");
	/* (b) esito della seconda app */
	int re = read_whole(OTA_SECONDA_ESITO, 8 * KIB, &es, &el);
	if (re < 0 || !es)
		oi("nessun file dell'esito (0x%08x): lo scrivono solo le prove \"otaprova seconda ...\"; un'installazione o un "
		   "ritorno indietro veri e il menu di emergenza sono in ota.log (otaprova ota-stato)",
		   (unsigned)re);
	else
		righe_registro(es, 200, "");
	read_whole(OTA_SECONDA_LANCIO, 4 * KIB, &lan, &ll);
	/* (c) tempi */
	char modo[24] = "?", fonte[16] = "?", esito_s[64] = "?", fine_s[24] = "?";
	if (es) {
		ota_kv_str(es, OTA_K_FONTE, fonte, sizeof(fonte));
		uint64_t t0a = 0, t1 = 0, tl = 0, ts = 0, tf = 0;
		bool h0 = ota_kv_u64(es, OTA_K_T0A, &t0a), h1 = ota_kv_u64(es, OTA_K_T1, &t1),
		     hl = ota_kv_u64(es, OTA_K_TLANCIO, &tl) || (lan && ota_kv_u64(lan, OTA_K_TLANCIO, &tl)),
		     hs = ota_kv_u64(es, OTA_K_TSCHERMO, &ts), hf = ota_kv_u64(es, OTA_K_TFINE, &tf);
		oi("tempi: comando -> main della seconda app %s ms, lancio -> main %s ms, main -> schermata %s ms, main -> fine "
		   "%s ms",
		   kv_span_ms(h0, t0a, h1, t1), kv_span_ms(hl, tl, h1, t1), kv_span_ms(h1, t1, hs, ts),
		   kv_span_ms(h1, t1, hf, tf));
		ota_kv_str(es, OTA_K_MODO, modo, sizeof(modo));
		ota_kv_str(es, OTA_K_ESITO_S, esito_s, sizeof(esito_s));
		if (!ota_kv_str(es, OTA_K_FINE, fine_s, sizeof(fine_s)))
			snprintf(fine_s, sizeof(fine_s), "assente");
		/* (d) riavvio: dalla richiesta di riavvio alla nuova accensione */
		uint64_t rf = 0;
		if (strcmp(fine_s, "riavvio") == 0 && ota_kv_u64(es, OTA_K_RTCFINE, &rf)) {
			uint64_t rnow = rtc_us(), snow = sys_us();
			uint64_t boot_rtc = rnow > snow ? rnow - snow : 0; /* inizio di questa accensione sull'orologio */
			if (rf < boot_rtc)
				oi("riavvio: dalla richiesta alla nuova accensione circa %s s; Dreamware aperto %s s dopo l'accensione",
				   s1(boot_rtc - rf), s1(g_t_main));
			else
				oi("riavvio: la richiesta di riavvio è di questa stessa accensione (la PSVITA non si è riavviata?)");
		}
	}
	/* (e) file del lancio scritto dal client */
	if (lan) {
		righe_registro(lan, 30, "lancio: ");
		if (!ota_kv_find(lan, "lancio_1", NULL) && strstr(lan, "lancio=in_corso"))
			oi("lancio: c'è solo \"lancio=in_corso\" senza codici: il sistema ha chiuso il client subito al lancio");
	} else {
		oi("lancio: nessun file del lancio");
	}
	/* (f) eventi */
	if (read_whole(OTA_SECONDA_EVENTI, 64 * KIB, &ev, &vl) >= 0 && ev) {
		int tot = 0;
		for (const char *p = ev; *p; p++)
			if (*p == '\n')
				tot++;
		oi("eventi: %d righe nel file", tot);
		righe_registro(ev, 60, "evento: ");
	} else {
		oi("eventi: nessun file degli eventi");
	}
	/* (g) fine di dwboot.log copiata dalla seconda app */
	if (read_whole(OTA_SECONDA_DWBOOT, 8 * KIB, &dwb, &dl) >= 0 && dwb)
		righe_registro(dwb, 60, "dwboot.log (copia): ");
	else
		oi("dwboot.log (copia): nessuna copia");
	/* (h) segni e contatore adesso */
	char s_corso[96], s_prova[96], s_ripr[96], cont[24] = "assente", cb[16];
	segno_ora(DW_OTA_IN_CORSO, s_corso, sizeof(s_corso));
	segno_ora(DW_OTA_IN_PROVA, s_prova, sizeof(s_prova));
	segno_ora(DW_OTA_RIPRISTINA, s_ripr, sizeof(s_ripr));
	if (read_small(OTA_CRASH_CONTATORE, cb, sizeof(cb)) >= 0) {
		size_t n = strspn(cb, "0123456789");
		if (n > 0 && n < sizeof(cont)) {
			memcpy(cont, cb, n);
			cont[n] = '\0';
		} else {
			snprintf(cont, sizeof(cont), "illeggibile");
		}
	}
	if (read_whole(OTA_CRASH_REGISTRO, 8 * KIB, &crl, &cl) >= 0 && crl)
		righe_registro(crl, 60, "crash: ");
	ota_esito("seconda app: modo %s, fonte %s, esito %s, fine %s; segni ora: in_corso %s, in_prova %s, ripristina %s; "
	          "contatore %s",
	          modo, fonte, esito_s, fine_s, s_corso, s_prova, s_ripr, cont);
	free(es);
	free(lan);
	free(ev);
	free(dwb);
	free(crl);
}

/* ------------------------------------------------------------ tappa 2: manifesto, vettori, maiuscole */
/* Solo nelle build di sviluppo (DW_BUILD_SVILUPPO): nella build pubblica questi comandi non esistono. */
#if DW_BUILD_SVILUPPO

#define MANIFESTO_PROVA "otaprova_manifest.txt"
#define MANIFESTO_PROVA_SIG "otaprova_manifest.sig"
#define MANIFESTO_LETTURA_MAX (64 * KIB) /* oltre DW_OTA_MANIFESTO_MAX: le dimensioni le controlla il core (a) */
#define FIRMA_LETTURA_MAX 4096

static const char *stato_salvato(int salva, bool salvato, bool rs, bool ss, char *out, size_t cap)
{
	if (!salva)
		return "stato non toccato (salva=0)";
	if (!salvato)
		return "stato NON salvato (vedi registro)";
	if (!rs && !ss)
		return "stato invariato";
	snprintf(out, cap, "stato salvato: revocate.txt %s, serie_vista.txt %s", rs ? "sì" : "no", ss ? "sì" : "no");
	return out;
}

/* "otaprova manifesto [salva=0|1] [modello=fat|slim]": verifica otaprova_manifest.txt e otaprova_manifest.sig
 * della cartella di prova con il codice del core, come farà il controllo degli aggiornamenti (tappa 3): le
 * chiavi di questa build, lo stato di ux0:data/dreamware-ota, la serie installata DW_SERIE, le chiavi
 * sconosciute ignorate. salva=1 (di serie 0): se il manifesto passa aggiorna lo stato, prima revocate.txt e
 * poi serie_vista.txt. modello= solo per provare la regola dei modelli (di serie quello di dwo_modello). */
static void job_manifesto(const char *args)
{
	static const char *const known[] = {"salva", "modello"};
	ota_opts_check(args, known, 2, 0);
	int salva = ota_opt_int(args, "salva", 0, 0, 1);
	unsigned modello = dwo_modello();
	size_t vl = 0;
	const char *mv = opt_find(args, "modello", &vl);
	if (mv) {
		if (vl == 3 && strncmp(mv, "fat", 3) == 0)
			modello = DW_OTA_MODELLO_FAT;
		else if (vl == 4 && strncmp(mv, "slim", 4) == 0)
			modello = DW_OTA_MODELLO_SLIM;
		else
			ow("modello=%.*s non valido (fat, slim): uso quello di questa PSVITA", (int)(vl < 16 ? vl : 16), mv);
	}
	/* lo stato vero lo legge e lo scrive ota_stato_vita.c: prima la guardia sui percorsi esatti */
	for (int i = 0; i < OTA_N_STATO_VERO; i++) {
		if (!ota_read_ok(OTA_STATO_VERO[i]) || (salva && !ota_write_ok(OTA_STATO_VERO[i]))) {
			oe("percorso dello stato rifiutato dalla guardia: %s", OTA_STATO_VERO[i]);
			ota_esito("ERRORE percorso dello stato rifiutato");
			return;
		}
	}
	char *mt = NULL, *sg = NULL, kh[65], mh[65], sv[96];
	size_t ml = 0, sl = 0;
	dw_ota_manifesto *m = (dw_ota_manifesto *)malloc(sizeof(*m));
	dw_ota_stato *st = (dw_ota_stato *)malloc(sizeof(*st));
	if (!m || !st) {
		ota_esito("ERRORE memoria");
		goto out;
	}
	if (load_named(MANIFESTO_PROVA, MANIFESTO_LETTURA_MAX, &mt, &ml, "manifesto") < 0 ||
	    load_named(MANIFESTO_PROVA_SIG, FIRMA_LETTURA_MAX, &sg, &sl, "firma") < 0) {
		ota_esito("ERRORE %s o %s non letto (da caricare in %s)", MANIFESTO_PROVA, MANIFESTO_PROVA_SIG, OTA_DIR);
		goto out;
	}
	dw_ota_chiave ch[DW_OTA_CHIAVI_MAX];
	size_t nch = 0;
	dw_err ek = dw_ota_chiavi_compilate(DW_BUILD_SVILUPPO != 0, ch, &nch);
	if (ek != DW_OK)
		ow("chiavi compilate non valide (errore %d, chiavi ripetute?): nessuna chiave fidata", (int)ek);
	for (size_t i = 0; i < nch; i++) {
		hex32(ch[i].impronta, kh);
		oi("chiave fidata %s: %s", dw_ota_ruolo_nome(ch[i].ruolo), kh);
	}
	if (nch == 0)
		ow("nessuna chiave fidata in questa build");
	oi("serie installata %d, build di sviluppo, modello %s", DW_SERIE,
	   modello == DW_OTA_MODELLO_FAT ? "fat" : modello == DW_OTA_MODELLO_SLIM ? "slim" : "non noto");
	uint64_t t0 = sys_us();
	/* con salva=0 la lettura non scrive niente (un .tmp rimasto non si rinomina): la guardia ha permesso
	 * solo la lettura */
	if (!dwo_stato_leggi(st, DW_SERIE, salva != 0)) {
		ota_esito("ERRORE stato non letto: niente verifica (vedi registro)");
		goto out;
	}
	uint64_t t1 = sys_us();
	dw_ota_verifica_in in;
	memset(&in, 0, sizeof(in));
	in.chiavi = ch;
	in.n_chiavi = nch;
	in.stato = st;
	in.serie_installata = DW_SERIE;
	in.modello = modello;
	in.sviluppo = DW_BUILD_SVILUPPO != 0;
	in.sconosciute_rifiuto = false; /* sulla PSVITA le chiavi sconosciute si ignorano */
	dw_ota_verifica_out out;
	dw_ota_esito e = dw_ota_verifica((const uint8_t *)mt, ml, (const uint8_t *)sg, sl, &in, m, &out);
	uint64_t t2 = sys_us();
	hex32(out.sha256, mh);
	oi("%s: %u byte, SHA-256 %s; firma %u byte", MANIFESTO_PROVA, (unsigned)ml, mh, (unsigned)sl);
	oi("tempi: stato letto in %s ms, verifica in %s ms (%u verifiche ECDSA)", ms1(t1 - t0), ms1(t2 - t1),
	   out.firme_provate);
	kh[0] = '\0';
	if (out.chiave >= 0)
		hex32(out.impronta, kh);
	if (e != DW_OTA_OK) {
		ota_esito("RIFIUTATO (%s): %s; chiave %s; stato non toccato", dw_ota_esito_nome(e), out.motivo,
		          kh[0] ? kh : "nessuna");
		goto out;
	}
	oi("manifesto: canale %s, serie %u, versione %s, formato_dati %u, data %s, tag %s, da_serie_minima %u, %u file "
	   "(%llu byte), note %u+%u, revoche %u, ritirate %u",
	   dw_ota_canale_nome(m->canale), (unsigned)m->serie, m->versione, (unsigned)m->formato_dati, m->data, m->tag,
	   (unsigned)m->da_serie_minima, (unsigned)m->n_file, (unsigned long long)m->byte_totali, (unsigned)m->n_nota_it,
	   (unsigned)m->n_nota_en, (unsigned)m->n_revoca, (unsigned)m->n_ritirate);
	if (m->sconosciute)
		ow("%u chiavi sconosciute ignorate (la prima: \"%s\")", m->sconosciute, m->sconosciuta);
	if (out.modello_ignoto)
		oi("modello di questa PSVITA non noto: modelli= non controllato");
	if (out.ritirata)
		ow("AVVISO: la serie installata (%d) è fra le ritirate", DW_SERIE);
	bool rs = false, ss = false, salvato = true;
	if (salva) {
		salvato = dwo_stato_salva(st, m, &rs, &ss);
		/* riletto dalla memory card: la riga "ota: stato:" nel registro dice cosa c'è davvero */
		dw_ota_stato *dopo = salvato && (rs || ss) ? (dw_ota_stato *)malloc(sizeof(*dopo)) : NULL;
		if (dopo) {
			if (!dwo_stato_leggi(dopo, DW_SERIE, true))
				ow("stato salvato ma non riletto (vedi registro)");
			free(dopo);
		}
	}
	ota_esito("ACCETTATO con la chiave %s (impronta %s), canale %s, serie %u%s; %s",
	          dw_ota_ruolo_nome(ch[out.chiave].ruolo), kh, dw_ota_canale_nome(m->canale), (unsigned)m->serie,
	          out.ritirata ? ", serie installata RITIRATA" : "", stato_salvato(salva, salvato, rs, ss, sv, sizeof(sv)));
out:
	free(mt);
	free(sg);
	free(st);
	free(m);
}

typedef struct {
	unsigned n, uguali;
} vettori_ctx;

static void vettori_riga(void *ctx, const char *gruppo, const char *nome, bool uguale, const char *dettaglio)
{
	vettori_ctx *c = (vettori_ctx *)ctx;
	c->n++;
	if (uguale) {
		c->uguali++;
		oi("%s %s: uguale (%s)", gruppo, nome, dettaglio);
	} else {
		ow("%s %s: DIVERSO: %s", gruppo, nome, dettaglio);
	}
}

/* prima di ogni caso: ferma, stop dal PC o partita che parte (circa 50 ms per una verifica ECDSA) */
static bool vettori_fermati(void *ctx)
{
	(void)ctx;
	return ota_should_stop();
}

/* "otaprova vettori": gli stessi vettori dei test sul PC (core/tests/vectors_ota.h) con il codice del core e
 * Mbed TLS della PSVITA; gli esiti devono essere uguali a quelli attesi (e a quelli del PC) */
static void job_vettori(const char *args)
{
	ota_opts_check(args, NULL, 0, 0);
	dw_ota_manifesto *m = (dw_ota_manifesto *)malloc(sizeof(*m));
	if (!m) {
		ota_esito("ERRORE memoria");
		return;
	}
	vettori_ctx c = {0, 0};
	uint64_t t0 = sys_us();
	unsigned diversi = ota_vettori_esegui(m, vettori_riga, &c, vettori_fermati);
	uint64_t t1 = sys_us();
	free(m);
	if (ota_should_stop()) {
		ota_interrotta();
		return;
	}
	if (diversi == 0)
		ota_esito("%u casi in %s ms con Mbed TLS %s: tutti uguali agli esiti attesi (gli stessi dei test sul PC)", c.n,
		          ms1(t1 - t0), MBEDTLS_VERSION_STRING);
	else
		ota_esito("%u casi in %s ms con Mbed TLS %s: %u DIVERSI dagli esiti attesi (righe DIVERSO nel registro)", c.n,
		          ms1(t1 - t0), MBEDTLS_VERSION_STRING, diversi);
}

static bool uguale_ci(const char *a, const char *b) /* uguali, maiuscole a parte (solo ASCII) */
{
	for (; *a && *b; a++, b++) {
		char x = *a >= 'A' && *a <= 'Z' ? (char)(*a + 32) : *a, y = *b >= 'A' && *b <= 'Z' ? (char)(*b + 32) : *b;
		if (x != y)
			return false;
	}
	return *a == *b;
}

/* "otaprova maiuscole": crea otaprova_Maiuscole.txt nella cartella di prova, cerca otaprova_maiuscole.txt e
 * dice se il file system confonde maiuscole e minuscole (e con che nome ha tenuto il file); poi lo toglie.
 * Serve all'elenco chiuso dei nomi: un nome ripetuto con maiuscole diverse è già rifiutato dal core. */
static void job_maiuscole(const char *args)
{
	static const char MAI[] = OTA_DIR "/otaprova_Maiuscole.txt", MIN[] = OTA_DIR "/otaprova_maiuscole.txt";
	static const char TESTO[] = "otaprova maiuscole\n";
	ota_opts_check(args, NULL, 0, 0);
	ota_mkdir();
	if (exists(MAI, NULL) || exists(MIN, NULL)) {
		ow("resti di una prova di prima: li tolgo");
		ota_remove(MAI);
		ota_remove(MIN);
		if (exists(MAI, NULL) || exists(MIN, NULL)) {
			ota_esito("ERRORE resti di una prova di prima non tolti");
			return;
		}
	}
	int w = ota_write_file_code(MAI, TESTO, sizeof(TESTO) - 1);
	if (w < 0) {
		ota_esito("ERRORE %s non scritto (0x%08x)", MAI, (unsigned)w);
		return;
	}
	bool trovato = exists(MIN, NULL);
	char t[64];
	int n = read_small(MIN, t, sizeof(t));
	bool stesso = n == (int)sizeof(TESTO) - 1 && memcmp(t, TESTO, sizeof(TESTO) - 1) == 0;
	/* nome con cui la cartella tiene il file */
	char tenuto[64] = "?";
	int quanti = 0;
	SceUID d = sceIoDopen(OTA_DIR);
	if (d >= 0) {
		SceIoDirent de;
		memset(&de, 0, sizeof(de));
		while (sceIoDread(d, &de) > 0) {
			if (uguale_ci(de.d_name, "otaprova_maiuscole.txt")) {
				if (quanti++ == 0)
					stampabile(tenuto, sizeof(tenuto), de.d_name, sizeof(tenuto) - 1);
			}
			memset(&de, 0, sizeof(de));
		}
		sceIoDclose(d);
	} else {
		ow("cartella di prova non elencata (0x%08x)", (unsigned)d);
	}
	oi("scritto %s; cercando %s: stat %s, lettura %d byte, contenuto %s; nella cartella %d nomi così, il primo "
	   "\"%s\"",
	   MAI, MIN, trovato ? "trovato" : "non trovato", n, stesso ? "uguale" : "diverso", quanti, tenuto);
	int r = ota_remove(MAI);
	if (exists(MIN, NULL))
		ota_remove(MIN);
	bool resta = exists(MAI, NULL) || exists(MIN, NULL);
	ota_esito("il file system %s maiuscole e minuscole (otaprova_maiuscole.txt %s); nome tenuto \"%s\"; file "
	          "di prova %s (0x%08x)",
	          trovato && stesso ? "CONFONDE" : "distingue", trovato && stesso ? "trovato" : "non trovato", tenuto,
	          resta ? "NON tolto" : "tolto", (unsigned)r);
}

/* ------------------------------------------------------------ tappa 3: scarica */
/* "otaprova scarica [canale=prova] [solo=manifesto] [stop=N] [forza=1] [salva=0|1]" e "otaprova scarica
 * pulisci" (specifica OTA tappa 3, punto 4). Dalla tappa 6 il giro è quello vero (ota_rete.c, con la guardia di
 * ota_percorsi.h): qui restano le opzioni della prova, le condizioni e la riga ESITO, senza installare niente. Le
 * funzioni dwo_rete_* le chiama il thread della prova al posto di quello principale. */

#define SCARICO_VOCI_MAX 128 /* voci lette al massimo da una cartella di scarico ("pulisci") */
#define SCARICO_VOCE_MAX 80  /* nome di una voce, NUL compreso (i nomi ammessi ne hanno al massimo 53) */
#define SCARICO_PERCORSO 192

static int scarico_rmdir(const char *p)
{
	if (!ota_scarico_cartella_ok(p)) {
		DW_LOGE("otaprova: cartella rifiutata: %s", p ? p : "(nessuna)");
		return OTA_RIFIUTATO;
	}
	return sceIoRmdir(p);
}

/* Toglie il contenuto di una cartella di scarico (prof 0 = scarico, 1 = <app>, 2 = sottocartella): solo i
 * file e le cartelle che la guardia ammette; il resto si lascia e si conta. */
static void scarico_svuota(const char *dir, int prof, int *tolti, int *rimasti)
{
	char(*nomi)[SCARICO_VOCE_MAX] = (char(*)[SCARICO_VOCE_MAX])malloc(SCARICO_VOCI_MAX * SCARICO_VOCE_MAX);
	bool *cartella = (bool *)malloc(SCARICO_VOCI_MAX);
	SceUID d = nomi && cartella ? sceIoDopen(dir) : -1;
	if (d < 0) {
		if (nomi && cartella && (unsigned)d != 0x80010002u) /* cartella che manca: niente da togliere */
			ow("%s non elencata (0x%08x)", dir, (unsigned)d);
		free(nomi);
		free(cartella);
		return;
	}
	/* prima tutti i nomi, poi le cancellazioni (mai mentre la cartella si legge) */
	int n = 0;
	SceIoDirent de;
	memset(&de, 0, sizeof(de));
	while (sceIoDread(d, &de) > 0) {
		size_t l = strlen(de.d_name);
		if (n < SCARICO_VOCI_MAX && l > 0 && l < SCARICO_VOCE_MAX) {
			memcpy(nomi[n], de.d_name, l + 1);
			cartella[n] = SCE_S_ISDIR(de.d_stat.st_mode);
			n++;
		} else {
			char shown[48];
			stampabile(shown, sizeof(shown), de.d_name, sizeof(shown) - 1);
			ow("%s: \"%s\" non toccato (nome troppo lungo o troppe voci)", dir, shown);
			(*rimasti)++;
		}
		memset(&de, 0, sizeof(de));
	}
	sceIoDclose(d);
	for (int i = 0; i < n; i++) {
		char p[SCARICO_PERCORSO], shown[SCARICO_VOCE_MAX];
		stampabile(shown, sizeof(shown), nomi[i], sizeof(shown) - 1);
		snprintf(p, sizeof(p), "%s/%s", dir, nomi[i]);
		if (cartella[i]) {
			if (prof < 2 && ota_scarico_cartella_ok(p)) {
				scarico_svuota(p, prof + 1, tolti, rimasti);
				int r = scarico_rmdir(p);
				if (r < 0)
					ow("%s/%s: cartella non tolta (0x%08x)", dir, shown, (unsigned)r);
			} else {
				ow("%s/%s: cartella non toccata (fuori dalla guardia)", dir, shown);
				(*rimasti)++;
			}
		} else if (!ota_scarico_ok(p)) {
			ow("%s/%s: non toccato (nome fuori dall'elenco chiuso)", dir, shown);
			(*rimasti)++;
		} else {
			int r = ota_remove(p);
			if (r >= 0)
				(*tolti)++;
			else {
				ow("%s/%s: non tolto (0x%08x)", dir, shown, (unsigned)r);
				(*rimasti)++;
			}
		}
	}
	free(nomi);
	free(cartella);
}

/* "otaprova scarica pulisci": toglie scarico/ (file scaricati, .part, manifesto, firma, pronto.txt); lo
 * stato della verifica (serie_vista.txt, revocate.txt) resta */
static void scarica_pulisci(void)
{
	int tolti = 0, rimasti = 0;
	scarico_svuota(DW_OTA_SCARICO, 0, &tolti, &rimasti);
	int r = scarico_rmdir(DW_OTA_SCARICO);
	bool c = exists(DW_OTA_SCARICO, NULL);
	ota_esito("%s: tolti %d file, %d rimasti; cartella %s%s (stato della verifica non toccato)", DW_OTA_SCARICO, tolti,
	          rimasti, c ? "NON tolta" : "tolta", c && r < 0 ? " (vedi registro)" : "");
}

/* Lo stato vero e i file fissi di scarico li scrivono ota_stato_vita.c e file_sicuro.c con sceIo diretto: prima
 * la guardia sui percorsi esatti. false = rifiutato (ESITO già scritto). */
static bool scarica_guardia(bool salva)
{
	for (int i = 0; i < OTA_N_STATO_VERO; i++) {
		if (!ota_read_ok(OTA_STATO_VERO[i]) || (salva && !ota_write_ok(OTA_STATO_VERO[i]))) {
			oe("percorso dello stato rifiutato dalla guardia: %s", OTA_STATO_VERO[i]);
			ota_esito("ERRORE percorso dello stato rifiutato");
			return false;
		}
	}
	for (int i = 0; i < OTA_N_SCARICO_FISSI; i++) {
		if (!ota_write_ok(OTA_SCARICO_FISSI[i])) {
			oe("percorso di scarico rifiutato dalla guardia: %s", OTA_SCARICO_FISSI[i]);
			ota_esito("ERRORE percorso di scarico rifiutato");
			return false;
		}
	}
	return true;
}

/* dwo_rete_prove.svuota: dwi_svuota è solo del thread principale */
static bool scarica_svuota(void)
{
	int tolti = 0, rimasti = 0;
	scarico_svuota(DW_OTA_SCARICO, 0, &tolti, &rimasti);
	if (tolti || rimasti)
		oi("%s: %d file tolti, %d rimasti", DW_OTA_SCARICO, tolti, rimasti);
	return rimasti == 0;
}

/* le righe di ota_rete.c, con il nome della prova davanti */
static void scarica_riga(dw_log_level livello, const char *testo) { dw_log(livello, "otaprova: %s: %s", g_sub, testo); }

/* ota_rete.c con le opzioni di questa prova, fino a dwo_rete_prova_imposta(NULL). false = la sta usando Dreamware (ESITO
 * scritto). */
static bool scarica_prepara(dwo_rete_prove *p, dw_ota_canale canale, bool salva, uint64_t stop)
{
	memset(p, 0, sizeof(*p));
	p->canale = canale;
	p->salva = salva;
	p->stop = stop;
	p->ferma = ota_should_stop;
	p->riga = scarica_riga;
	p->svuota = scarica_svuota;
	if (dwo_rete_prova_imposta(p))
		return true;
	ota_esito("ERRORE Dreamware sta cercando, mostrando o scaricando un aggiornamento: chiudi la pagina e riprova");
	return false;
}

/* Aspetta la fine del lavoro (ferma, stop e partita li vede il suo thread); intanto "otaprova stato" dice dov'è. */
static bool scarica_aspetta(dwo_rete_esito *e)
{
	while (dwo_rete_occupata()) {
		dwo_rete_avanti a;
		dwo_rete_stato(&a);
		if (a.n_file)
			ota_progress("%s %u di %u, %llu di %llu byte, barra %u su %u, mancano circa %u s",
			             a.fase == DWO_RETE_F_RIPROVO      ? "riprovo il file"
			             : a.fase == DWO_RETE_F_CONTROLLO ? "controllo il file"
			                                               : "scarico il file",
			             a.file, a.n_file, (unsigned long long)a.byte, (unsigned long long)a.byte_tutti, (unsigned)a.barra,
			             DW_OTA_BARRA_PIENA, (unsigned)a.secondi);
		sceKernelDelayThread(10000);
	}
	return dwo_rete_prendi(e);
}

/* "otaprova scarica locale [salva=0|1]" (tappa 4): il pacchetto l'ha caricato il PC in scarico/ (prova-locale.ps1
 * -Carica), senza rete né condizioni: manifesto verificato, esattamente i file che cambiano, tutti interi, poi
 * pronto.txt. Da qui "otaprova installa" trova quello che troverebbe dopo uno scaricamento vero. */
static void scarica_locale(const char *args)
{
	static const char *const known[] = {"salva"};
	ota_opts_check(args, known, 1, 1);
	bool salva = ota_opt_int(args, "salva", 0, 0, 1) != 0;
	dwo_rete_prove prove;
	if (!scarica_guardia(salva) || !scarica_prepara(&prove, DW_OTA_CANALE_PROVA, salva, 0))
		return;
	uint64_t t0 = sys_us();
	char *mt = NULL, *sg = NULL;
	size_t ml = 0, sl = 0;
	uint8_t *buf = (uint8_t *)malloc(HASH_PIECE);
	dw_ota_manifesto *m = (dw_ota_manifesto *)malloc(sizeof(*m));
	dw_ota_stato *st = (dw_ota_stato *)malloc(sizeof(*st));
	bool *cambia = (bool *)calloc(DW_OTA_FILE_MAX, sizeof(bool));
	if (!buf || !m || !st || !cambia) {
		ota_esito("ERRORE memoria");
		goto out;
	}
	/* un pronto.txt di prima non vale più: si riscrive solo se tutto torna */
	ota_remove(DW_OTA_PRONTO ".tmp");
	ota_remove(DW_OTA_PRONTO);
	int rm = read_whole(DW_OTA_SCARICO_MANIFESTO, MANIFESTO_LETTURA_MAX, &mt, &ml),
	    rf = read_whole(DW_OTA_SCARICO_FIRMA, FIRMA_LETTURA_MAX, &sg, &sl);
	if (rm < 0 || rf < 0) {
		ota_esito("ERRORE manifest.txt o manifest.sig non letti in %s (0x%08x, 0x%08x): prima prova-locale.ps1 -Carica",
		          DW_OTA_SCARICO, (unsigned)rm, (unsigned)rf);
		goto out;
	}
	dw_ota_verifica_out vo;
	bool rs = false, ss = false;
	if (!dwo_stato_leggi(st, DW_SERIE, salva)) {
		ota_esito("ERRORE stato non letto: niente verifica (vedi registro)");
		goto out;
	}
	dw_ota_esito ve = dwo_rete_verifica((const uint8_t *)mt, ml, (const uint8_t *)sg, sl, DW_OTA_CANALE_PROVA, st, m, &vo);
	if (ve != DW_OTA_OK) {
		ota_esito("RIFIUTATO (%s): %s; niente scaricato, stato non toccato", dw_ota_esito_nome(ve), vo.motivo);
		goto out;
	}
	if (!salva)
		oi("stato non toccato (salva=0)");
	else if (!dwo_stato_salva(st, m, &rs, &ss))
		ow("stato NON salvato (vedi registro): vado avanti");
	uint64_t pacchetto = 0, copie = 0;
	unsigned n_cambia = 0, male = 0;
	int pr = dwo_rete_piano(m, cambia, &n_cambia, &pacchetto, &copie, buf);
	if (pr != 0) {
		if (pr == 1)
			ota_interrotta();
		else
			ota_esito("ERRORE percorso dell'installato rifiutato");
		goto out;
	}
	for (size_t i = 0; i < m->n_file; i++) {
		const dw_ota_file *f = &m->file[i];
		char p[SCARICO_PERCORSO];
		dwo_rete_percorso(p, sizeof(p), f, "");
		if (!cambia[i]) {
			if (exists(p, NULL)) {
				oe("%s: in più (uguale all'installato): la base di prova-locale.ps1 non è la versione installata?", p);
				male++;
			}
			continue;
		}
		uint8_t h[32];
		uint64_t sz = 0;
		int r = sha_file(p, h, &sz, buf);
		if (r == 1) {
			ota_interrotta();
			goto out;
		}
		if (r < 0) {
			oe("%s: manca o non si legge (0x%08x)", p, (unsigned)r);
			male++;
		} else if (sz != f->byte || memcmp(h, f->sha256, 32) != 0) {
			oe("%s: NON torna con il manifesto (%llu byte, attesi %u)", p, (unsigned long long)sz, (unsigned)f->byte);
			male++;
		}
	}
	if (male || n_cambia == 0) {
		ota_esito(n_cambia == 0 ? "niente da installare: tutti i file sono uguali agli installati (%u)"
		                        : "ERRORE pacchetto non giusto: %u file sbagliati (righe sopra); pronto.txt non scritto",
		          male);
		goto out;
	}
	if (!dwo_rete_pronto(m, vo.sha256, n_cambia, pacchetto)) {
		ota_esito("ERRORE %s non salvato", DW_OTA_PRONTO);
		goto out;
	}
	ota_esito("PRONTO (pacchetto locale): canale %s, serie %u, versione %s, tag %s; %u file cambiati (%llu byte), %u uguali "
	          "agli installati; stato %s; in %s s. Adesso: otaprova installa",
	          dw_ota_canale_nome(m->canale), (unsigned)m->serie, m->versione, m->tag, n_cambia,
	          (unsigned long long)pacchetto, (unsigned)m->n_file - n_cambia,
	          salva ? (rs || ss ? "aggiornato" : "invariato") : "non toccato", s1(sys_us() - t0));
out:
	dwo_rete_prova_imposta(NULL);
	free(mt);
	free(sg);
	free(buf);
	free(m);
	free(st);
	free(cambia);
}

/* Condizioni per un pacchetto di tanti byte (0 = non si sa ancora). false = si smette qui (ESITO scritto). */
static bool scarica_condizioni(uint64_t pacchetto, bool forza)
{
	if (!dwo_condizioni_controlla(pacchetto, NULL, pacchetto ? "prima dei file" : "prima del manifesto").tutte) {
		if (!forza && pacchetto)
			ota_esito("NON scaricato: condizioni non a posto per %llu byte (riga \"ota: condizioni\"; forza=1 va avanti "
			          "lo stesso, solo per le prove)",
			          (unsigned long long)pacchetto);
		else if (!forza)
			ota_esito("NON cominciato: condizioni non a posto (riga \"ota: condizioni\"; forza=1 va avanti lo stesso, "
			          "solo per le prove)");
		if (!forza)
			return false;
		ow("condizioni non a posto: vado avanti lo stesso (forza=1, solo per le prove)");
	}
	return true;
}

/* Un lavoro di ota_rete.c finito senza dare quello che doveva: la riga ESITO. n_file = quelli da scaricare, 0 = era la
 * ricerca. */
static void scarica_non_fatto(const dwo_rete_esito *e, unsigned n_file)
{
	const bool cerca = n_file == 0;
	dwo_rete_numeri n;
	dwo_rete_prova_numeri(&n);
	if (e->fine == DWO_RETE_FERMATO)
		ota_interrotta();
	else if (e->fine == DWO_RETE_VERIFICA && e->verifica == DW_OTA_OK)
		ota_esito("RIFIUTATO: formato dei dati più basso di quello di questa versione (%d): da installare a mano; niente "
		          "scaricato",
		          DW_FORMATO_DATI);
	else if (e->fine == DWO_RETE_VERIFICA)
		ota_esito("RIFIUTATO (%s): %s; niente scaricato, stato non toccato", dw_ota_esito_nome(e->verifica),
		          n.v ? n.v->motivo : "");
	else if (e->err == DW_ERR_BUFFER && e->scarico == DW_SCARICO_FATTO)
		ota_esito("ERRORE memoria");
	else if (e->err == DW_ERR_CRYPTO && e->scarico == DW_SCARICO_FATTO)
		ota_esito("ERRORE nessuna radice TLS (né %s né quelle di riserva)", DWTLS_OTA_CA_PATH);
	else if (cerca && e->err == DW_ERR_UNKNOWN && e->scarico == DW_SCARICO_FATTO)
		ota_esito("ERRORE stato non letto: niente verifica (vedi registro)");
	else if (cerca && e->verifica == DW_OTA_OK)
		ota_esito("ERRORE percorso dell'installato rifiutato");
	else if (cerca)
		ota_esito("ERRORE manifesto o firma non scaricati (%s; righe sopra)",
		          e->err == DW_ERR_REFUSED ? "rifiutato" : dw_err_str(e->err));
	else
		ota_esito("ERRORE scaricamento non finito: %u file su %u pronti, %llu byte ricevuti (righe sopra; il .part "
		          "resta per la ripresa)",
		          n.pronti, n_file, (unsigned long long)n.ricevuti);
}

/* CERCA e SCARICA come li farà la pagina Aggiornamenti, con le opzioni della prova */
static void scarica_lavori(bool solo_manifesto, bool forza, bool salva, int stop)
{
	uint64_t t0 = sys_us();
	dwo_rete_esito c, e;
	dwo_rete_numeri n;
	/* b) manifesto e firma in memoria, verifica della tappa 2 con lo stato; c) quali file cambiano */
	if (!dwo_rete_avvia(DWO_RETE_CERCA_FILE) || !scarica_aspetta(&c)) {
		ota_esito("ERRORE ricerca non cominciata");
		return;
	}
	if (c.fine != DWO_RETE_FATTO) {
		scarica_non_fatto(&c, 0);
		return;
	}
	dwo_rete_prova_numeri(&n);
	if (solo_manifesto) {
		ota_esito("MANIFESTO ACCETTATO (solo=manifesto): serie %u, tag %s, %u file cambiano (%llu byte); niente "
		          "scaricato%s",
		          (unsigned)c.serie, c.m->tag, c.n_file, (unsigned long long)c.byte,
		          salva ? (n.revocate || n.serie ? ", stato aggiornato" : ", stato invariato") : ", stato non toccato");
		return;
	}
	if (c.n_file == 0) {
		ota_esito("niente da scaricare: tutti i file sono uguali agli installati (serie %u)", (unsigned)c.serie);
		return;
	}
	if (!scarica_condizioni(c.byte, forza))
		return;

	/* d) cartella di scarico e file cambiati; e) pronto.txt con l'impronta del manifesto salvato accanto */
	if (!dwo_rete_avvia(DWO_RETE_SCARICA) || !scarica_aspetta(&e)) {
		ota_esito("ERRORE scaricamento non cominciato");
		return;
	}
	dwo_rete_prova_numeri(&n);
	if (e.fine == DWO_RETE_FERMATO && n.apposta) {
		ota_esito("FERMATO apposta dopo %llu byte (stop=%d): %u file su %u pronti; rilancia \"otaprova scarica\" per "
		          "riprendere dal .part",
		          (unsigned long long)n.ricevuti, stop, n.pronti, c.n_file);
		return;
	}
	if (e.fine != DWO_RETE_FATTO) {
		scarica_non_fatto(&e, c.n_file);
		return;
	}
	ota_esito("PRONTO: canale %s, serie %u, tag %s; %u file cambiati (%llu byte): %u scaricati ora, %u già lì; "
	          "%llu byte ricevuti in %s s (%llu KB/s); %u uguali agli installati saltati; in tutto %s s; manifesto, firma e "
	          "pronto.txt in %s (niente installato)",
	          dw_ota_canale_nome(c.m->canale), (unsigned)c.serie, c.m->tag, c.n_file, (unsigned long long)c.byte,
	          n.pronti - n.gia, n.gia, (unsigned long long)n.ricevuti, s1(n.ms * 1000ull),
	          (unsigned long long)(n.ms ? n.ricevuti * 1000u / n.ms / 1024u : 0), (unsigned)c.m->n_file - c.n_file,
	          s1(sys_us() - t0), DW_OTA_SCARICO);
}

/* "otaprova scarica ...": vedi sopra e otaprova aiuto */
static void job_scarica(const char *args)
{
	size_t w0 = strcspn(args, " ");
	if (w0 == 6 && strncmp(args, "locale", 6) == 0) {
		scarica_locale(args);
		return;
	}
	static const char *const known[] = {"canale", "solo", "stop", "forza", "salva"};
	ota_opts_check(args, known, 5, 1);
	if (w0 > 0 && !memchr(args, '=', w0)) {
		if (w0 == 7 && strncmp(args, "pulisci", 7) == 0) {
			scarica_pulisci();
			return;
		}
		ota_esito("ERRORE \"%.*s\" sconosciuto (otaprova scarica [canale=prova] [solo=manifesto] [stop=N] [forza=1] "
		          "[salva=0|1] | otaprova scarica locale [salva=1] | otaprova scarica pulisci)",
		          (int)(w0 < 24 ? w0 : 24), args);
		return;
	}
	int forza = ota_opt_int(args, "forza", 0, 0, 1);
	int salva = ota_opt_int(args, "salva", 1, 0, 1);
	int stop = ota_opt_int(args, "stop", 0, 0, 0x7fffffff);
	size_t vl = 0;
	bool solo_manifesto = false;
	const char *v = opt_find(args, "solo", &vl);
	if (v) {
		if (vl == 9 && strncmp(v, "manifesto", 9) == 0)
			solo_manifesto = true;
		else
			ow("solo=%.*s non valido (solo=manifesto): scarico anche i file", (int)(vl < 16 ? vl : 16), v);
	}
	dw_ota_canale canale = DW_OTA_CANALE_PROVA;
	v = opt_find(args, "canale", &vl);
	if (v) {
		if (vl == 7 && strncmp(v, "stabile", 7) == 0)
			canale = DW_OTA_CANALE_STABILE;
		else if (!(vl == 5 && strncmp(v, "prova", 5) == 0)) {
			ota_esito("ERRORE canale=%.*s non valido (prova, stabile)", (int)(vl < 16 ? vl : 16), v);
			return;
		}
	}
	const char *repo = dw_ota_canale_repo(canale);
	if (!repo) {
		oi("canale %s: nessun indirizzo in questa build (%s)", dw_ota_canale_nome(canale),
		   canale == DW_OTA_CANALE_PROVA ? "manca repo_prova in locale.txt, sul PC che l'ha compilata"
		                                 : "il repository dei rilasci stabili non esiste ancora");
		ota_esito("niente da fare: nessuna ricerca degli aggiornamenti del canale %s", dw_ota_canale_nome(canale));
		return;
	}
	if (!scarica_guardia(salva != 0))
		return;
	oi("canale %s, serie installata %d, %s", dw_ota_canale_nome(canale), DW_SERIE,
	   solo_manifesto ? "solo il manifesto" : "manifesto e file cambiati");

	/* a) condizioni prima della rete (lo spazio con il minimo: il pacchetto non si sa ancora) */
	if (!scarica_condizioni(0, forza != 0))
		return;
	if (!dwtls_clock_ok())
		ow("ora della PSVITA non credibile: i certificati saranno rifiutati");

	dwo_rete_prove prove;
	if (!scarica_prepara(&prove, canale, salva != 0, (uint64_t)stop))
		return;
	scarica_lavori(solo_manifesto, forza != 0, salva != 0, stop);
	dwo_rete_libera();
	oi("memoria ancora tenuta da ota_rete.c: %u byte", (unsigned)dwo_rete_tenuti());
	dwo_rete_prova_imposta(NULL);
}

/* ------------------------------------------------------------ tappa 4: installa e ripristina */
/* Dal thread principale (il codice vero non ha thread): le opzioni di otaprova_tappa4.h intorno a dwo_installa e
 * dwo_ripristina. Le righe del codice vero sono "ota: ..." (dwi_log) e restano anche in ota.log. */

#define T4_US_STANDBY 3000000u /* l'orologio corre più del processo di almeno tanto: c'è stato uno standby */

static ot4_opzioni g_opz4; /* quelle del comando in corso */

/* interrompi_client=K, nel richiamo dopo ogni operazione della preparazione: nella zona critica niente ota.log (R5) */
static void t4_su_op(void *ctx, const dw_oi_op *op, uint32_t us)
{
	(void)ctx;
	(void)us;
	if (!ot4_interrompi(&g_opz4, true, op->k))
		return;
	const char *modo = OT4_MODI[g_opz4.modo];
	if (op->zona_critica)
		DW_LOGW("otaprova: installa: PROVA: interruzione del client dopo l'operazione %u (%s), nella zona critica", op->k,
		        modo);
	else
		dwi_log("PROVA: interruzione del client adesso, dopo l'operazione %u (%s)", op->k, modo);
	switch (g_opz4.modo) {
	case OT4_ESCI:
		sceKernelExitProcess(0);
		break;
	case OT4_CRASH:
		sceKernelDelayThread(200000);     /* il registro dal PC */
		*(volatile uint32_t *)0 = 0xDEAD; /* crash voluto, come in otaprova.self */
		break;
	case OT4_RIAVVIA:
		scePowerRequestColdReset();
		sceKernelDelayThread(30000000);
		sceKernelExitProcess(0);
		break;
	case OT4_ATTENDI:
		DW_LOGW("otaprova: installa: PROVA: spegni ora tenendo premuto il tasto di accensione (lo schermo resta fermo)");
		for (;;) {
			sceKernelPowerTick(SCE_KERNEL_POWER_TICK_DISABLE_AUTO_SUSPEND);
			sceKernelDelayThread(1000000);
		}
	default: { /* OT4_STANDBY */
		DW_LOGW("otaprova: installa: PROVA: premi brevemente il tasto di accensione (lo schermo resta fermo)");
		uint64_t r0 = rtc_us(), p0 = proc_us();
		while (rtc_us() - r0 < proc_us() - p0 + T4_US_STANDBY)
			sceKernelDelayThread(100000);
		DW_LOGI("otaprova: installa: PROVA: risveglio, continuo");
		break;
	}
	}
}

/* Cambia il byte di mezzo di un file di scarico/ (niente salvataggio sicuro: deve restare rovinato). */
static bool t4_altera(const char *p)
{
	SceIoStat st;
	uint8_t b = 0;
	if (!exists(p, &st) || st.st_size <= 0)
		return false;
	SceUID fd = ota_open(p, SCE_O_RDWR, 0);
	if (fd < 0)
		return false;
	SceOff meta = st.st_size / 2;
	bool ok = sceIoLseek(fd, meta, SCE_SEEK_SET) == meta && sceIoRead(fd, &b, 1) == 1;
	b ^= 1;
	ok = ok && sceIoLseek(fd, meta, SCE_SEEK_SET) == meta && sceIoWrite(fd, &b, 1) == 1 && sceIoSyncByFd(fd, 0) >= 0;
	ok = sceIoClose(fd) >= 0 && ok;
	dwi_log("PROVA: altera: byte %llu di %s %s", (unsigned long long)meta, p, ok ? "cambiato" : "NON cambiato");
	return ok;
}

/* altera=scarico: un file di Dreamware già verificato da "scarica locale", prima del piano (G3a) */
static void t4_altera_scarico(void)
{
	static const char *const NOMI[] = {"eboot.bin", "versione.txt", "otaprova.self"};
	for (size_t i = 0; i < sizeof(NOMI) / sizeof(NOMI[0]); i++) {
		char p[SCARICO_PERCORSO];
		snprintf(p, sizeof(p), "%s/%s/%s", DW_OTA_SCARICO, dw_ota_app_nome(DW_OTA_APP_DREAMWARE), NOMI[i]);
		if (t4_altera(p))
			return;
	}
	oe("altera=scarico: nessun file cambiato");
}

/* altera=firma|manifesto|pronto: a preparazione finita, deve accorgersene DRMW00002 (G3b) */
static void t4_altera_pacchetto(void)
{
	if (!t4_altera(g_opz4.altera == OT4_ALTERA_FIRMA       ? DW_OTA_SCARICO_FIRMA
	               : g_opz4.altera == OT4_ALTERA_MANIFESTO ? DW_OTA_SCARICO_MANIFESTO
	                                                     : DW_OTA_PRONTO))
		oe("altera=%s: file non cambiato, l'installazione andrà avanti", OT4_ALTERE[g_opz4.altera]);
}

/* ---- elenco=1 */
static void t4_passo(void *ctx, const dw_oi_op *op)
{
	oi("%s=%u: %s %s%s%s%s", (const char *)ctx, op->k, dw_oi_op_nome(op->tipo), op->da, op->a ? " -> " : "",
	   op->a ? op->a : "", op->zona_critica ? " (zona critica: qui il file manca)" : "");
}

static void t4_elenco_installa(dw_oi_fs *fs, const dw_oi_cartelle *c, const dw_oi_giornale *g)
{
	/* il giornale OK di prima e il suo precedente/ se ne vanno durante la preparazione */
	unsigned k = ota_k_preparazione(g, dwi_esiste(c->precedente_nuova), dwi_esiste(c->precedente), dwi_esiste(c->giornale)) +
	             (dwi_esiste(DW_OI_GIORNALE ".tmp") ? 1u : 0u);
	oi("client, interrompi_client da 1 a %u: copie in precedente/, %u = giornale PREPARATO", k, k);
	unsigned a = dw_oi_passi(fs, c, g, DW_OTA_APP_AGGIORNA, true, k, t4_passo, "client, interrompi_client");
	oi("DRMW00002, interrompi=1: salva versione.in_prova; interrompi=2: salva giornale INSTALLA");
	unsigned d = dw_oi_passi(fs, c, g, DW_OTA_APP_DREAMWARE, true, DW_OI_K_AVANTI, t4_passo, "DRMW00002, interrompi");
	oi("DRMW00002, interrompi=%u: salva giornale PROVA", DW_OI_K_AVANTI + d + 1);
	ota_esito("elenco: %u file, interrompi_client da 1 a %u, interrompi da 1 a %u; niente installato", (unsigned)g->n_voci,
	          k + a, DW_OI_K_AVANTI + d + 1);
}

static void t4_elenco_ripristina(void)
{
	dw_oi_giornale *g = (dw_oi_giornale *)malloc(sizeof(*g));
	dw_oi_fs *fs = g ? dwi_fs(DW_OI_CLIENT) : NULL;
	if (!fs) {
		ota_esito("ERRORE memoria");
	} else if (dwi_giornale_leggi(g) != 1 || (g->fase != DW_OI_PROVA && g->fase != DW_OI_OK)) {
		ota_esito("elenco: nessun aggiornamento installato da cui tornare indietro (otaprova ota-stato)");
	} else {
		oi("DRMW00002, interrompi=1: salva giornale RIPRISTINO");
		unsigned d = dw_oi_passi(fs, dw_oi_cartelle_psvita(), g, DW_OTA_APP_DREAMWARE, false, DW_OI_K_INDIETRO, t4_passo,
		                         "DRMW00002, interrompi");
		oi("DRMW00002, poi: %ssalva giornale RIPRISTINATO", dwi_esiste(DW_OTA_IN_PROVA) ? "toglie versione.in_prova, " : "");
		ota_esito("elenco: interrompi da 1 a %u; niente toccato", DW_OI_K_INDIETRO + d);
	}
	dwi_libera(); /* se serve ancora il codice vero la riprende da solo */
	free(g);
}

bool dwota_installa(const char *args, bool indietro, dw_oi_modo *modo, dw_oi_causa *causa, char *perche, size_t cap)
{
	uint64_t t0 = sys_us();
	perche[0] = '\0';
	ota_mutex_init();
	if (g_busy) {
		DW_LOGW("otaprova: %s: una prova è già in corso (%s): otaprova ferma per fermarla", indietro ? "ripristina" : "installa",
		        g_cmd);
		return false;
	}
	dw_strlcpy(g_sub, indietro ? "ripristina" : "installa", sizeof(g_sub));
	if (!ot4_opzioni_leggi(args, false, &g_opz4) || (indietro && (g_opz4.interrompi_client || g_opz4.altera || g_opz4.forza))) {
		ota_esito("ERRORE opzioni non valide: %s",
		          indietro ? "otaprova ripristina [interrompi=K modo=esci|crash|riavvia|attendi|standby] [sempre=1] [elenco=1]"
		                   : "otaprova installa [interrompi=K modo=esci|crash|riavvia|attendi|standby] [interrompi_client=K] "
		                     "[sempre=1] [altera=scarico|firma|manifesto|pronto] [elenco=1] [forza=1]");
		return false;
	}
	ota_mkdir();
	ota_remove(OT4_INSTALLA_OPZIONI); /* quelle di un comando di prima non valgono più */
	if (indietro && g_opz4.elenco) {
		t4_elenco_ripristina();
		return false;
	}
	/* prima di cominciare: se non si scrivono la prova non sarebbe quella chiesta */
	if (g_opz4.interrompi && !g_opz4.elenco) {
		char t[OT4_TESTO_MAX], l[OT4_TESTO_MAX];
		size_t n = ot4_opzioni_testo(&g_opz4, t, sizeof(t));
		if (n == 0 || !ota_write_file(OT4_INSTALLA_OPZIONI, t, n) ||
		    read_small(OT4_INSTALLA_OPZIONI, l, sizeof(l)) != (int)n || memcmp(t, l, n) != 0) {
			ota_remove(OT4_INSTALLA_OPZIONI);
			ota_esito("ERRORE opzioni non scritte: niente cominciato");
			return false;
		}
	}
	static dwo_prove pr;
	memset(&pr, 0, sizeof(pr));
	pr.forza = g_opz4.forza;
	pr.solo_elenco = g_opz4.elenco ? t4_elenco_installa : NULL;
	pr.prima_del_piano = g_opz4.altera == OT4_ALTERA_SCARICO && !g_opz4.elenco ? t4_altera_scarico : NULL;
	pr.su_op = g_opz4.interrompi_client ? t4_su_op : NULL;
	pr.pronta = g_opz4.altera > OT4_ALTERA_SCARICO ? t4_altera_pacchetto : NULL;
	dwo_prova_imposta(&pr);
	bool ok = indietro ? dwo_ripristina(perche, cap) : dwo_installa(perche, cap);
	dwo_prova_imposta(NULL);
	if (!ok) {
		ota_remove(OT4_INSTALLA_OPZIONI);
		if (perche[0])
			ota_esito("NON fatto in %s ms: %s", ms1(sys_us() - t0), perche);
		return false;
	}
	*modo = indietro ? DW_OI_MODO_RIPRISTINA : DW_OI_MODO_INSTALLA;
	*causa = indietro ? DW_OI_CAUSA_MANO : DW_OI_CAUSA_NESSUNA;
	char in[64] = "";
	if (g_opz4.interrompi)
		snprintf(in, sizeof(in), "; interruzione a %u (%s)%s", g_opz4.interrompi, OT4_MODI[g_opz4.modo],
		         g_opz4.sempre ? ", sempre" : "");
	ota_esito("pronto in %s ms: adesso si apre Dreamware Aggiornamento%s", ms1(sys_us() - t0), in);
	return true;
}

void dwota_installa_fermata(void)
{
	ota_remove(OT4_INSTALLA_OPZIONI);
	ota_esito("passaggio a Dreamware Aggiornamento NON riuscito (righe \"ota:\" sopra)");
}

/* ------------------------------------------------------------ tappa 4: guasti */

/* "guasto" e "agg-guasto" senza argomenti mostrano, con "togli" tolgono. true = fatto */
static bool t4_guasto_file(const char *args, const char *file, char *t, size_t cap)
{
	if (strcmp(args, "togli") == 0) {
		bool c = exists(file, NULL);
		ota_remove(file);
		ota_esito("%s", exists(file, NULL) ? "NON tolto" : c ? "tolto" : "non c'era");
		return true;
	}
	if (args[0])
		return false;
	int n = read_small(file, t, cap);
	if (n <= 0)
		ota_esito("nessuno");
	else
		for (char *p = t; *p; p++)
			*p = *p == '\n' ? ' ' : *p;
	if (n > 0)
		ota_esito("c'è: %s", t);
	return true;
}

static void t4_guasto(const char *args)
{
	char t[OT4_TESTO_MAX];
	ot4_guasto g;
	if (t4_guasto_file(args, OT4_GUASTO, t, sizeof(t)))
		return;
	if (!ot4_guasto_leggi(args, false, &g)) {
		ota_esito("ERRORE: otaprova guasto [serie=N modo=prima|avvio|tardi=S|esci|blocco|dwps [secondi=S] [volte=N]] | togli");
		return;
	}
	if (g.serie < DW_SERIE || (g.serie == DW_SERIE && g.volte == 0)) {
		/* senza un numero di volte la versione installata non si aprirebbe più (solo con L) */
		ota_esito("rifiutato: qui gira la serie %d; per questa serve volte=N, di solito si rompe quella nuova", DW_SERIE);
		return;
	}
	ota_mkdir();
	size_t n = ot4_guasto_testo(&g, t, sizeof(t));
	bool ok = n > 0 && ota_write_file(OT4_GUASTO, t, n);
	ota_esito("%s: la serie %u si rompe così: %s%s, %s (L premuto nei secondi prima del guasto lo toglie)", ok ? "scritto" : "ERRORE non scritto",
	          g.serie, OT4_GUASTI[g.modo], g.modo == OT4_G_TARDI ? " nel menu" : "",
	          g.volte ? "un numero di volte" : "sempre");
}

static void t4_agg_guasto(const char *args)
{
	char t[OT4_TESTO_MAX];
	if (t4_guasto_file(args, OT4_AGG_GUASTO, t, sizeof(t)))
		return;
	unsigned serie = ot4_agg_guasto_leggi(args, false);
	if (!serie) {
		ota_esito("ERRORE: otaprova agg-guasto [serie=N avvio=esci] | togli");
		return;
	}
	ota_mkdir();
	size_t n = ot4_agg_guasto_testo(serie, t, sizeof(t));
	bool ok = n > 0 && ota_write_file(OT4_AGG_GUASTO, t, n);
	ota_esito("%s: Dreamware Aggiornamento della serie %u esce appena parte, finché resta questo file",
	          ok ? "scritto" : "ERRORE non scritto", serie);
}

void dwota_guasto(dwota_punto punto, uint64_t menu_us)
{
	static ot4_guasto g; /* serie 0 = nessun guasto: il caso normale, a ogni giro del menu solo questo controllo */
	if (punto == DWOTA_PRIMA) {
		char t[OT4_TESTO_MAX];
		if (read_small(OT4_GUASTO, t, sizeof(t)) <= 0)
			return;
		if (!ot4_guasto_leggi(t, true, &g) || g.serie != DW_SERIE) {
			g.serie = 0;
			return;
		}
	}
	if (g.serie == 0)
		return;
	dwota_punto quando = g.modo == OT4_G_PRIMA   ? DWOTA_PRIMA
	                     : g.modo == OT4_G_TARDI ? DWOTA_MENU
	                     : g.modo == OT4_G_DWPS  ? DWOTA_DWPS
	                                             : DWOTA_DOPO;
	if (punto != quando || (punto == DWOTA_MENU && menu_us < (uint64_t)g.secondi * 1000000u))
		return;
	if (g.volte > 0) { /* scalato e riletto prima di agire, come i crash della prova 4 */
		char t[OT4_TESTO_MAX], l[OT4_TESTO_MAX];
		ot4_guasto dopo = g;
		dopo.volte--;
		size_t n = dopo.volte ? ot4_guasto_testo(&dopo, t, sizeof(t)) : 0;
		bool ok = n > 0 ? ota_write_file(OT4_GUASTO, t, n) && read_small(OT4_GUASTO, l, sizeof(l)) == (int)n &&
		                      memcmp(t, l, n) == 0
		                : (ota_remove(OT4_GUASTO), !exists(OT4_GUASTO, NULL));
		if (!ok) {
			dwi_log("PROVA: guasto non scalato sulla scheda: niente guasto");
			g.serie = 0;
			return;
		}
	}
	/* come nella prova 4: dopo 4 s dwboot ha visto Dreamware fra le app aperte (secondi=S cambia l'attesa) */
	unsigned ms = punto == DWOTA_MENU || punto == DWOTA_DWPS ? 0 : g.secondi ? g.secondi * 1000u : OTA_CRASH_RITARDO_MAX_MS;
	dwi_log("PROVA: guasto voluto della serie %u fra %u ms: %s, ancora %s", g.serie, ms, OT4_GUASTI[g.modo],
	        g.volte == 0 ? "sempre" : g.volte == 1 ? "0 volte" : "altre volte");
	if (dwi_attesa_l(ms + 1)) {
		ota_remove(OT4_GUASTO);
		dwi_log("PROVA: guasto di questa versione: L premuto, tolto");
		g.serie = 0;
		return;
	}
	if (g.modo == OT4_G_ESCI)
		sceKernelExitProcess(0);
	if (g.modo == OT4_G_DWPS) { /* dwps.pending scritto, dwps mai caricato: come un caricamento che non torna */
		scePowerRequestColdReset();
		sceKernelDelayThread(30000000);
		sceKernelExitProcess(0);
	}
	while (g.modo == OT4_G_BLOCCO) /* ciclo fermo: ne esce solo lo spegnimento forzato */
		sceKernelDelayThread(1000000);
	*(volatile uint32_t *)0 = 0xDEAD; /* crash voluto, come in otaprova.self */
}

/* ------------------------------------------------------------ tappa 4: ota-stato */

/* Cosa c'è in un posto per una voce del giornale (come fa il motore, con la lettura di questo file). */
static dw_oi_posto t4_posto(const char *p, const dw_oi_voce *v, uint8_t *buf, bool *fermata)
{
	uint8_t h[32];
	uint64_t b = 0;
	if (!exists(p, NULL))
		return DW_OI_P_ASSENTE;
	int r = sha_file(p, h, &b, buf);
	*fermata = *fermata || r == 1;
	if (r != 0)
		return DW_OI_P_ILLEGGIBILE;
	if (b == v->byte_n && memcmp(h, v->sha_n, sizeof(h)) == 0)
		return DW_OI_P_NUOVO;
	return v->azione == DW_OI_SOSTITUISCI && b == v->byte_v && memcmp(h, v->sha_v, sizeof(h)) == 0 ? DW_OI_P_VECCHIO
	                                                                                             : DW_OI_P_ALTRO;
}

/* giornale.txt o elenco.txt, o il suo .tmp se manca (come il motore, senza rinominarlo): 1, 0, -1 */
static int t4_giornale(const char *p, dw_oi_giornale *g)
{
	char tmp[96], *t = NULL;
	size_t n = 0;
	snprintf(tmp, sizeof(tmp), "%s.tmp", p);
	bool c = exists(p, NULL);
	if (!c && !exists(tmp, NULL))
		return 0;
	bool ok = read_whole(c ? p : tmp, DW_OI_GIORNALE_TESTO_MAX, &t, &n) >= 0 && dw_oi_giornale_leggi(t, n, g);
	free(t);
	if (!c)
		ow("%s manca, c'è il suo .tmp", p);
	return ok ? 1 : -1;
}

/* versione.txt installato di un'app: "0.5 (serie 5, build sviluppo)" */
static const char *t4_versione(dw_ota_app app, char *out, size_t cap)
{
	char p[64], t[512], mot[8];
	dw_ota_versione_txt v;
	snprintf(p, sizeof(p), "%sversione.txt", app == DW_OTA_APP_DREAMWARE ? OTA_INSTALLATO_DREAMWARE : OTA_INSTALLATO_AGGIORNA);
	int n = read_small(p, t, sizeof(t));
	if (n < 0)
		snprintf(out, cap, "versione.txt non letto (0x%08x)", (unsigned)n);
	else if (!dw_ota_versione_analizza(t, (size_t)n, &v, mot, sizeof(mot)))
		snprintf(out, cap, "versione.txt non valido");
	else
		snprintf(out, cap, "%s (serie %u%s)", v.versione, (unsigned)v.serie,
		         v.build == 1 ? ", sviluppo" : v.build == 0 ? ", pubblica" : "");
	return out;
}

/* Plugin (tappa 5, 5.3): quello che Dreamware guarda prima di confermare, con i secondi fra l'accensione e la data di
 * dwboot.log nei due orologi (la data è in UTC, misura M1; in standby il tempo acceso si ferma e il conto non torna). */
static void riga_plugin(void)
{
	unsigned ver = 0;
	bool on = dwps_version(&ver);
	dw_oi_dwboot s;
	dwi_dwboot_leggi(&s);
	char dopo[2][16] = {"?", "?"}, conti[64] = "nessun giornale";
	SceIoStat st;
	SceRtcTick data, ora;
	if (exists(OTA_DWBOOT_LOG, &st) && sceRtcGetTick(&st.st_mtime, &data) >= 0)
		for (int i = 0; i < 2; i++) {
			SceDateTime d;
			int r = i == 0 ? sceRtcGetCurrentClock(&d, 0) : sceRtcGetCurrentClockLocalTime(&d);
			if (r >= 0 && sceRtcGetTick(&d, &ora) >= 0)
				snprintf(dopo[i], sizeof(dopo[i]), "%lld", (long long)((int64_t)(data.tick + sys_us() - ora.tick) / 1000000));
		}
	dw_oi_giornale *g = (dw_oi_giornale *)malloc(sizeof(*g));
	int l = g ? t4_giornale(DW_OI_GIORNALE, g) : -1;
	if (l == 1)
		snprintf(conti, sizeof(conti), "partite %u, partita_ok %d", (unsigned)g->partite, g->partita_ok ? 1 : 0);
	else if (l < 0)
		snprintf(conti, sizeof(conti), "giornale non letto");
	free(g);
	oi("plugin: dwps attivo %s, %u (atteso %d); dwboot %d (atteso %d) %s, registro di %s; data del registro %s s dopo "
	   "l'accensione in UTC, %s s con l'ora locale; %s",
	   sino_l(on), ver, DWPS_VERSION, s.numero, DW_DWBOOT_NUMERO,
	   dwo_dwboot_acceso() && dw_oi_dwboot_sorveglia(&s, DW_DWBOOT_NUMERO, 0) ? "visto" : "NON visto",
	   dwo_dwboot_acceso() ? "questa accensione" : "un'altra accensione", dopo[0], dopo[1], conti);
}

static void job_ota_stato(const char *args)
{
	static const char *const known[] = {"righe"};
	ota_opts_check(args, known, 1, 0);
	int righe = ota_opt_int(args, "righe", 20, 0, 200);
	uint8_t *buf = (uint8_t *)malloc(HASH_PIECE);
	dw_oi_giornale *g = (dw_oi_giornale *)malloc(sizeof(*g));
	char vd[64], va[64], s1t[96], s2t[96], s3t[96], *t = NULL;
	bool fermata = false;
	if (!buf || !g) {
		ota_esito("ERRORE memoria");
		goto out;
	}
	oi("installate: Dreamware %s, Dreamware Aggiornamento %s; qui gira la %s (serie %d)",
	   t4_versione(DW_OTA_APP_DREAMWARE, vd, sizeof(vd)), t4_versione(DW_OTA_APP_AGGIORNA, va, sizeof(va)), DW_VERSIONE,
	   DW_SERIE);
	segno_ora(DW_OTA_IN_CORSO, s1t, sizeof(s1t));
	segno_ora(DW_OTA_IN_PROVA, s2t, sizeof(s2t));
	segno_ora(DW_OTA_RIPRISTINA, s3t, sizeof(s3t));
	oi("segni: in_corso %s, in_prova %s, ripristina %s, richiesta.txt %s", s1t, s2t, s3t,
	   exists(DW_OI_RICHIESTA, NULL) ? "presente" : "assente");
	SceUID pid = 0;
	int ra = sceAppMgrGetIdByName(&pid, DW_AGG_TITLEID);
	dwboot_stato d;
	dwboot_leggi(&d);
	oi("DRMW00002 %s (0x%08x); dwboot %s: sorveglianza %s%s", ra == DW_APPMGR_NON_TROVATA ? "chiusa" : "APERTA", (unsigned)ra,
	   d.num, sino(d.sorveglia), d.fermo ? ", \"mi fermo\" nel registro" : "");
	riga_plugin();
	for (size_t i = 0; i < sizeof(T4_FILE) / sizeof(T4_FILE[0]); i++)
		if (exists(T4_FILE[i], NULL))
			oi("file di prova: %s", T4_FILE[i]);
	bool pr = exists(DW_OTA_PRONTO, NULL), man = exists(DW_OTA_SCARICO_MANIFESTO, NULL), pre = exists(DW_OI_PRECEDENTE, NULL);
	oi("scarico/: manifesto %s, pronto.txt %s; precedente/ %s%s", sino_l(man), sino_l(pr), sino_l(pre),
	   exists(DW_OI_PRECEDENTE_NUOVA, NULL) ? "; precedente.nuova/ rimasta" : "");
	if (pre) {
		int e = t4_giornale(DW_OI_ELENCO, g);
		oi("precedente/elenco.txt: %s%s%s", e == 1 ? "versione " : e == 0 ? "ASSENTE" : "ILLEGGIBILE", e == 1 ? g->da.versione : "",
		   e == 1 ? " da rimettere" : "");
	}
	int l = t4_giornale(DW_OI_GIORNALE, g);
	bool libero = dw_oi_scarico_libero(l == 1 ? g : NULL, l < 0) && !exists(DW_OTA_IN_PROVA, NULL);
	unsigned conto[DW_OTA_APP_N][5];
	memset(conto, 0, sizeof(conto));
	if (l == 1) {
		char id[65];
		hex32(g->id, id);
		id[8] = '\0';
		oi("giornale: fase %s, %s (%u) -> %s (%u), canale %s, tag %s, id %s, %u file", dw_oi_fase_nome(g->fase), g->da.versione,
		   (unsigned)g->da.serie, g->a.versione, (unsigned)g->a.serie, dw_ota_canale_nome(g->canale), g->tag, id,
		   (unsigned)g->n_voci);
		oi("giornale: riprese %u, avvii %u, tentativi_agg %u, fermo %d, mostrato %d, causa %s%s%s", (unsigned)g->riprese,
		   (unsigned)g->avvii, (unsigned)g->tentativi_agg, g->fermo ? 1 : 0, g->mostrato ? 1 : 0,
		   g->causa != DW_OI_CAUSA_NESSUNA ? dw_oi_causa_nome(g->causa) : "nessuna", g->motivo[0] ? ", motivo: " : "", g->motivo);
		bool avanti = g->fase != DW_OI_RIPRISTINO && g->fase != DW_OI_RIPRISTINATO && g->fase != DW_OI_ANNULLATO;
		for (size_t i = 0; i < g->n_voci && !fermata; i++) {
			const dw_oi_voce *v = &g->voce[i];
			const char *app = dw_ota_app_nome(v->app);
			char p[SCARICO_PERCORSO];
			ota_progress("ota-stato: file %u di %u", (unsigned)i + 1, (unsigned)g->n_voci);
			snprintf(p, sizeof(p), "%s%s", v->app == DW_OTA_APP_DREAMWARE ? OTA_INSTALLATO_DREAMWARE : OTA_INSTALLATO_AGGIORNA,
			         v->nome);
			dw_oi_posto inst = t4_posto(p, v, buf, &fermata);
			snprintf(p, sizeof(p), "%s/%s/%s", DW_OI_PRECEDENTE, app, v->nome);
			dw_oi_posto prec = t4_posto(p, v, buf, &fermata);
			snprintf(p, sizeof(p), "%s/%s/%s", DW_OTA_SCARICO, app, v->nome);
			dw_oi_posto scar = t4_posto(p, v, buf, &fermata);
			if (fermata)
				break;
			conto[v->app][inst]++;
			oi("file %s/%s (%s): installato %s, precedente %s, scarico %s; %s: %s", app, v->nome,
			   v->azione == DW_OI_SOSTITUISCI ? "sostituisci" : "nuovo", dw_oi_posto_nome(inst), dw_oi_posto_nome(prec),
			   dw_oi_posto_nome(scar), avanti ? "in avanti" : "indietro",
			   dw_oi_classe_nome(dw_oi_classifica(avanti, v->azione, inst, prec, scar)));
		}
	} else {
		oi("giornale: %s", l == 0 ? "assente" : "ILLEGGIBILE");
	}
	if (righe > 0 && read_tail(DW_OI_LOG, 16 * KIB, &t) >= 0 && t) {
		/* le ultime N righe intere */
		char *p = t + strlen(t);
		for (int n = 0; p > t; p--)
			if (p[-1] == '\n' && p[0] && ++n == righe)
				break;
		righe_registro(p, righe, "ota.log: ");
	}
	if (fermata) {
		ota_interrotta();
		goto out;
	}
	const unsigned *cd = conto[DW_OTA_APP_DREAMWARE], *ca = conto[DW_OTA_APP_AGGIORNA];
	ota_esito("fase %s%s%s; installati: dreamware %u nuovi %u vecchi %u altri %u assenti, aggiorna %u nuovi %u vecchi %u altri "
	          "%u assenti; in_prova %s; scarico/ %s; scaricamento %s",
	          l == 1 ? dw_oi_fase_nome(g->fase) : l == 0 ? "nessuna" : "ILLEGGIBILE", l == 1 ? " verso " : "",
	          l == 1 ? g->a.versione : "", cd[DW_OI_P_NUOVO], cd[DW_OI_P_VECCHIO], cd[DW_OI_P_ALTRO] + cd[DW_OI_P_ILLEGGIBILE],
	          cd[DW_OI_P_ASSENTE], ca[DW_OI_P_NUOVO], ca[DW_OI_P_VECCHIO], ca[DW_OI_P_ALTRO] + ca[DW_OI_P_ILLEGGIBILE],
	          ca[DW_OI_P_ASSENTE], sino_l(exists(DW_OTA_IN_PROVA, NULL)), pr ? "pronta" : man ? "non pronta" : "vuota",
	          libero ? "libero" : "BLOCCATO (R8)");
out:
	free(buf);
	free(g);
	free(t);
}

/* ------------------------------------------------------------ tappa 4: ota-pulisci */

/* Toglie tutto quello che lascia un aggiornamento (giornale per primo: senza, all'avvio non c'è niente di automatico).
 * Dal thread principale, con le funzioni vere. Solo con il permesso dell'utente: perciò serve conferma=1. */
static void t4_ota_pulisci(const char *args)
{
	static const char *const known[] = {"conferma", "forza"};
	static const char *const NOMI[] = {DW_OI_GIORNALE, DW_OI_RICHIESTA, DW_OTA_IN_PROVA, DW_OTA_IN_CORSO, DW_OTA_RIPRISTINA};
	static const char *const CARTELLE[] = {DW_OI_PRECEDENTE, DW_OI_PRECEDENTE_NUOVA, DW_OTA_SCARICO};
	ota_opts_check(args, known, 2, 0);
	bool conferma = ota_opt_int(args, "conferma", 0, 0, 1) == 1, forza = ota_opt_int(args, "forza", 0, 0, 1) == 1;
	unsigned ci = 0, rimasti = 0;
	for (size_t i = 0; i < sizeof(NOMI) / sizeof(NOMI[0]); i++)
		if (dwi_esiste(NOMI[i])) {
			oi("c'è: %s", NOMI[i]);
			ci++;
		}
	for (size_t i = 0; i < sizeof(CARTELLE) / sizeof(CARTELLE[0]); i++)
		if (dwi_esiste(CARTELLE[i])) {
			oi("c'è: %s/", CARTELLE[i]);
			ci++;
		}
	for (size_t i = 0; i < sizeof(T4_FILE) / sizeof(T4_FILE[0]); i++)
		if (exists(T4_FILE[i], NULL)) {
			oi("c'è: %s", T4_FILE[i]);
			ci++;
		}
	dw_oi_giornale *g = (dw_oi_giornale *)malloc(sizeof(*g));
	int l = g ? dwi_giornale_leggi(g) : -1;
	bool chiuso = l == 0 || (l == 1 && (g->fase == DW_OI_OK || g->fase == DW_OI_PROVA));
	const char *fase = l == 1 ? dw_oi_fase_nome(g->fase) : l == 0 ? "nessuna" : "ILLEGGIBILE";
	if (!conferma) {
		ota_esito("%u cose da togliere, fase %s; niente toccato: con il permesso dell'utente \"otaprova ota-pulisci "
		          "conferma=1%s\"",
		          ci, fase, chiuso ? "" : " forza=1");
	} else if (!chiuso && !forza) {
		/* le due app possono essere miste: senza giornale e precedente/ si rimettono solo con il deploy */
		ota_esito("rifiutato: fase %s, i file delle app possono essere misti; prima finiscilo (o forza=1 e poi il deploy delle "
		          "due app)",
		          fase);
	} else {
		dwi_log("ota-pulisci dal PC (fase %s)", fase);
		for (size_t i = 0; i < sizeof(NOMI) / sizeof(NOMI[0]); i++)
			if (!dwi_togli_verificato(NOMI[i])) {
				oe("%s NON tolto", NOMI[i]);
				rimasti++;
			}
		for (size_t i = 0; i < sizeof(CARTELLE) / sizeof(CARTELLE[0]); i++)
			if (!dwi_svuota(CARTELLE[i])) {
				oe("%s/ NON tolta tutta", CARTELLE[i]);
				rimasti++;
			}
		for (size_t i = 0; i < sizeof(T4_FILE) / sizeof(T4_FILE[0]); i++)
			if (exists(T4_FILE[i], NULL) && ota_remove(T4_FILE[i]) < 0)
				rimasti++;
		dwo_prova_dimentica();
		ota_esito("%s: %u cose tolte, %u rimaste; restano ota.log e lo stato della verifica",
		          rimasti ? "NON tutto" : "fatto", ci > rimasti ? ci - rimasti : 0, rimasti);
	}
	free(g);
	dwi_libera();
}

/* ------------------------------------------------------------ tappa 4: misura M2 */

#define T4_M2_BYTE (64 * KIB)

/* Solo i due nomi di ot4_m2_ok nella cartella di DRMW00002 e la sorgente della cartella di prova. */
static int t4_m2_togli(const char *p)
{
	return ot4_m2_ok(p) ? sceIoRemove(p) : OTA_RIFIUTATO;
}

static int t4_m2_sposta(const char *a)
{
	return ot4_m2_ok(a) && ota_write_ok(OT4_M2_NEW) ? sceIoRename(OT4_M2_NEW, a) : OTA_RIFIUTATO;
}

static bool t4_m2_intero(const char *p, uint8_t *b1, uint8_t *b2)
{
	SceUID fd = ot4_m2_ok(p) ? sceIoOpen(p, SCE_O_RDONLY, 0) : -1;
	if (fd < 0)
		return false;
	int n = sceIoRead(fd, b1, T4_M2_BYTE);
	sceIoClose(fd);
	ota_fill(b2, 0, T4_M2_BYTE);
	return n == (int)T4_M2_BYTE && memcmp(b1, b2, T4_M2_BYTE) == 0;
}

/* Un passo: sorgente nuova in ux0:data, (se togli) cancella la destinazione, rinomina. Ritorna il codice della rinomina. */
static int t4_m2_passo(const char *nome, const char *dest, bool togli, uint8_t *b1, uint8_t *b2, bool *intero)
{
	ota_fill(b1, 0, T4_M2_BYTE);
	int w = ota_write_file_code(OT4_M2_NEW, b1, T4_M2_BYTE), c = 0;
	uint64_t t = sys_us(), dc = 0;
	if (togli) {
		c = t4_m2_togli(dest);
		dc = sys_us() - t;
	}
	t = sys_us();
	int r = t4_m2_sposta(dest);
	uint64_t dr = sys_us() - t;
	*intero = w >= 0 && c >= 0 && r >= 0 && !exists(OT4_M2_NEW, NULL) && t4_m2_intero(dest, b1, b2);
	oi("%s: scrittura 0x%08x, cancella 0x%08x in %s ms, rinomina 0x%08x in %s ms, file arrivato intero %s", nome, (unsigned)w,
	   (unsigned)c, ms1(dc), (unsigned)r, ms1(dr), sino_l(*intero));
	return r;
}

static void t4_m2_pulisci(void)
{
	ota_remove(OT4_M2_NEW);
	t4_m2_togli(OT4_M2_RADICE);
	t4_m2_togli(OT4_M2_LICENZE);
}

/* M2 (sezione 16): il client può sostituire i file di DRMW00002 chiusa? E dopo quanto risulta chiusa (R3)? */
static void t4_m2(void)
{
	uint8_t *b1 = (uint8_t *)malloc(T4_M2_BYTE), *b2 = (uint8_t *)malloc(T4_M2_BYTE);
	uint64_t eta = proc_us(), t0 = sys_us();
	int r = 0;
	bool chiusa = false, a = false, b = false, d = false, x = false;
	if (!b1 || !b2) {
		ota_esito("ERRORE memoria");
		goto out;
	}
	if (!exists(DW_AGG_EBOOT, NULL)) {
		ota_esito("ERRORE Dreamware Aggiornamento non installato");
		goto out;
	}
	do {
		SceUID pid = 0;
		r = sceAppMgrGetIdByName(&pid, DW_AGG_TITLEID);
		chiusa = r == DW_APPMGR_NON_TROVATA;
	} while (!chiusa && sys_us() - t0 < 10000000u && ota_sleep_ms(50));
	uint64_t attesa = sys_us() - t0;
	oi("R3: DRMW00002 %s dopo %s ms (0x%08x); Dreamware aperto da %s ms al primo controllo", chiusa ? "chiusa" : "ANCORA APERTA",
	   ms1(attesa), (unsigned)r, ms1(eta));
	if (!chiusa) {
		ota_esito("NON fatta: Dreamware Aggiornamento ancora aperta dopo %s ms", ms1(attesa));
		goto out;
	}
	ota_mkdir();
	t4_m2_pulisci();
	t4_m2_passo("radice", OT4_M2_RADICE, false, b1, b2, &a);
	t4_m2_passo("licenses/", OT4_M2_LICENZE, false, b1, b2, &b);
	int sopra = t4_m2_passo("sopra un file che c'è (atteso 0x80010011)", OT4_M2_RADICE, false, b1, b2, &x);
	t4_m2_passo("cancella e rinomina", OT4_M2_RADICE, true, b1, b2, &d);
	t4_m2_pulisci();
	bool rimasti = exists(OT4_M2_NEW, NULL) || exists(OT4_M2_RADICE, NULL) || exists(OT4_M2_LICENZE, NULL);
	ota_esito("M2 %s: radice %s, licenses/ %s, cancella e rinomina %s, sopra 0x%08x%s, DRMW00002 chiusa dopo %s ms, file di prova "
	          "%s",
	          a && b && d && !rimasti ? "ok" : "NO", sino(a), sino(b), sino(d), (unsigned)sopra,
	          (unsigned)sopra == 0x80010011u ? "" : " (DIVERSO da 0x80010011)", ms1(attesa), rimasti ? "RIMASTI" : "tolti");
out:
	free(b1);
	free(b2);
}

static void job_misura_agg(const char *args)
{
	static const char *const known[] = {"avvio"};
	ota_opts_check(args, known, 1, 0);
	if (ota_opt_int(args, "avvio", 0, 0, 1) == 1) {
		ota_mkdir();
		ota_esito("%s", ota_write_file(OTA_M2_AVVIO, "1\n", 2)
		                    ? "al prossimo avvio la misura si rifà subito (adesso: otaprova seconda misura4, che riapre Dreamware)"
		                    : "ERRORE segno non scritto");
		return;
	}
	t4_m2();
}

#endif /* DW_BUILD_SVILUPPO */

/* ------------------------------------------------------------ thread e comandi */

typedef void (*ota_job)(const char *args);

static const struct {
	const char *name;
	ota_job fn;
} JOBS[] = {
	{"rinomina", job_rinomina},   {"scrivibile", job_scrivibile}, {"versioni", job_versioni},
	{"velocita", job_velocita},
	{"firma", job_firma},         {"esito", job_esito},           {"dwbootlog", job_dwbootlog},
	{"copia", job_copia},         {"giornale", job_giornale},     {"riprendi", job_riprendi},
	{"segni", job_segni},         {"segnicontrolla", job_segnicontrolla}, {"pulisci", job_pulisci},
	{"crashavvio", job_crashavvio}, {"seconda-esito", job_seconda_esito},
#if DW_BUILD_SVILUPPO
	{"manifesto", job_manifesto}, {"vettori", job_vettori},       {"maiuscole", job_maiuscole},
	{"scarica", job_scarica},
	{"ota-stato", job_ota_stato}, {"misura-agg", job_misura_agg},
#endif
};

static ota_job g_job;

static int ota_thread(SceSize args, void *argp)
{
	(void)args;
	(void)argp;
	g_job(g_args);
	DW_LOGI("%s%s", DW_PROBE_DONE, g_cmd);
	g_busy = 0;
	sceKernelExitDeleteThread(0);
	return 0;
}

static void ota_help(void)
{
	static const char *const H[] = {
		"otaprova aiuto | stato | ferma",
		"otaprova rinomina  (prova 2: rinomina nella cartella dell'app e in quella di prova)",
		"otaprova scrivibile  (prova 2b: un file di prova in app0:, ux0:/app/... e nella cartella di dwprobe)",
		"otaprova versioni  (prova 6: impronte dei file dell'app, versioni di dwps e dwboot; tappa 5: se Dreamware li ha "
		"visti partire in questa accensione, partite e partita_ok)",
		"otaprova velocita [mb=2]  (prova 9: SHA-256 da 1 a 8 MB, ECDSA P-256)",
		"otaprova firma [manifesto=NOME] [alterato=NOME] [firma=NOME] [chiave=NOME]  (prova 15)",
		"otaprova lancia ritorno | attendi SECONDI [blocchi=0|1] | crash | esci  (prove 3, 4 e 5; con crash il sistema "
		"salva un core dump ux0:data/psp2core-*.psp2dmp: da cancellare a mano)",
		"otaprova esito  (riepilogo dell'ultimo lancia)",
		"otaprova dwbootlog [righe=60] [misura=1]  (prova 4: registro di dwboot, sola lettura; le ultime N righe, "
		"misura=0 nasconde le righe \"misura: \" di dwboot 12, che non entrano mai nei conteggi)",
		"otaprova copia [mb=64] [blocco=1024] [pausa=250] | giornale | riprendi [pausa=250]  (prova 11)",
		"otaprova segni | segnicontrolla  (prova 14)",
		"otaprova seconda prova2d [riavvio=0|1] [kb=1024] [pausa=5] [flag=20000|fffff] [attesa=0] [forza=1] | attendi "
		"SECONDI [blocchi=0|1] [divieto=0|1] [flag=..] [attesa=0] [forza=1] | ripristina [pausa=5] [flag=..] [attesa=0] "
		"[forza=1]  (prove 2d, 5 e 4 della strada B: apre Dreamware Aggiornamento e chiude Dreamware; attendi da 5 a "
		"1900 s, con blocchi=0 al massimo 90 s; flag=fffff apre l'app come 20000)",
		"otaprova seconda-esito  (esito della seconda app, segni e contatore dei crash)",
		"otaprova crashavvio N [ritardo=4000] [forza=1]  (prova 4: da 1 a 6 crash voluti, ritardo ms dopo l'apertura "
		"(da 0 a 4000; 0 = prima che Dreamware compaia fra le app), con il segno versione.in_prova; per il ripristino "
		"servono almeno 4 crash dopo un riavvio, 3 dopo exit, 6 va bene in tutti e due i casi; L tenuto all'apertura li "
		"annulla)",
		"otaprova pulisci  (toglie i file creati dalle prove, anche quelli della seconda app, i tre segni di "
		"ux0:data/dreamware-ota e il contatore dei crash; quelli caricati restano, e anche lo stato della verifica "
		"serie_vista.txt e revocate.txt e la cartella scarico/ della tappa 3)",
#if DW_BUILD_SVILUPPO
		"otaprova manifesto [salva=0|1] [modello=fat|slim]  (tappa 2: verifica otaprova_manifest.txt e "
		"otaprova_manifest.sig della cartella di prova con il codice del core, le chiavi di questa build e lo stato "
		"di ux0:data/dreamware-ota; salva=1 aggiorna lo stato se il manifesto passa)",
		"otaprova vettori  (tappa 2: i vettori di prova dei test sul PC con Mbed TLS della PSVITA)",
		"otaprova maiuscole  (tappa 2: il file system confonde maiuscole e minuscole?)",
		"otaprova scarica [canale=prova] [solo=manifesto] [stop=N] [forza=1] [salva=0|1]  (tappa 3: condizioni "
		"(Wi-Fi, batteria 50% o caricatore, spazio 3 volte il pacchetto e almeno 32 MB; forza=1 va avanti lo stesso), "
		"manifest.txt e manifest.sig dell'ultima Release del canale in memoria, verifica con lo stato (salva=1, di "
		"serie, aggiorna la serie vista come farà Dreamware), file che cambiano rispetto agli installati, poi solo "
		"quelli in ux0:data/dreamware-ota/scarico/<app>/<nome> passando da un .part con la ripresa, dimensione e "
		"SHA-256, manifest.txt, manifest.sig e pronto.txt accanto; stop=N si ferma apposta dopo N byte, il giro dopo "
		"riprende; niente installato)",
		"otaprova scarica pulisci  (tappa 3: toglie ux0:data/dreamware-ota/scarico; lo stato della verifica resta)",
		"otaprova scarica locale [salva=0|1]  (tappa 4: il pacchetto caricato in scarico/ da prova-locale.ps1 -Carica: "
		"verifica, esattamente i file che cambiano e tutti interi, poi pronto.txt; salva=1 aggiorna la serie vista)",
		"otaprova installa [interrompi=K modo=esci|crash|riavvia|attendi|standby] [interrompi_client=K] [sempre=1] "
		"[altera=scarico|firma|manifesto|pronto] [elenco=1] [forza=1]  (tappa 4: l'installazione vera del pacchetto "
		"pronto; interrompi=K dopo l'operazione K di Dreamware Aggiornamento, interrompi_client=K dopo quella di "
		"Dreamware; elenco=1 le stampa numerate e non installa; forza=1 anche con un dwboot vecchio)",
		"otaprova ripristina [interrompi=K modo=...] [sempre=1] [elenco=1]  (tappa 4: ritorno vero alla versione di prima)",
		"otaprova ota-stato [righe=20]  (tappa 4, sola lettura: versioni, segni, plugin, giornale, ogni file nei tre posti, "
		"fine di ota.log)",
		"otaprova guasto [serie=N modo=prima|avvio|tardi=S|esci|blocco|dwps [volte=N]] | togli  (tappa 4: la versione di "
		"serie N si rompe apposta; prima e avvio dopo 4 s come crashavvio; L premuto in quei 4 s lo toglie; dwps (tappa 5) "
		"riavvia la PSVITA fra dwps.pending e il caricamento, alla prima apertura dopo un'accensione; da solo lo mostra)",
		"otaprova agg-guasto [serie=N avvio=esci] | togli  (tappa 4: Dreamware Aggiornamento di serie N esce appena parte)",
		"otaprova ota-pulisci [conferma=1] [forza=1]  (tappa 4, solo con il permesso dell'utente: toglie giornale, "
		"precedente/, scarico/, segni e opzioni delle prove; senza conferma=1 dice solo cosa c'è)",
		"otaprova misura-agg [avvio=1]  (misura M2: file di prova nella cartella di Dreamware Aggiornamento chiusa; avvio=1 "
		"la rifà al prossimo avvio, per sapere dopo quanto risulta chiusa)",
		"otaprova seconda misura4  (misura M1: file di prova nella cartella di Dreamware, da Dreamware Aggiornamento)",
		"otaprova diario on | off | stato | segna TESTO | togli  (diario di rete su file, per il blocco del Wi-Fi: stato del "
		"Wi-Fi 4 volte al secondo e passi della rete in otaprova_diario.log, anche dopo uno spegnimento forzato; on resta "
		"acceso alle prossime aperture; segna ci scrive una riga; togli lo spegne e cancella i suoi file; mai in partita)",
#endif
	};
	for (size_t i = 0; i < sizeof(H) / sizeof(H[0]); i++)
		DW_LOGI("otaprova: aiuto: %s", H[i]);
	DW_LOGI("otaprova: aiuto: cartella di prova %s (solo strumenti di sviluppo)", OTA_DIR);
}

bool dwota_busy(void)
{
	return g_busy != 0;
}

bool dwota_command(const char *cmd)
{
	ota_mutex_init();
	const char *p = cmd + 8; /* dopo "otaprova" */
	while (*p == ' ')
		p++;
	size_t sl = strcspn(p, " ");
	const char *args = p + sl;
	while (*args == ' ')
		args++;
	char sub[24];
	if (sl >= sizeof(sub))
		sl = sizeof(sub) - 1;
	memcpy(sub, p, sl);
	sub[sl] = '\0';
	if (sl == 0 || strcmp(sub, "aiuto") == 0) {
		ota_help();
		return false;
	}
	if (strcmp(sub, "ferma") == 0) {
		if (g_busy) {
			g_cancel = 1;
			DW_LOGI("otaprova: ferma: chiesto l'arresto di %s", g_cmd);
		} else {
			DW_LOGI("otaprova: ferma: nessuna prova in corso");
		}
		return false;
	}
	if (strcmp(sub, "stato") == 0) {
		char prog[sizeof(g_progress)], last[sizeof(g_last_esito)];
		ota_lock();
		memcpy(prog, g_progress, sizeof(prog));
		memcpy(last, g_last_esito, sizeof(last));
		ota_unlock();
		if (g_busy) {
			uint32_t now = (uint32_t)(sys_us() / 1000);
			DW_LOGI("otaprova: stato: in corso \"%s\" da %u s; %s", g_cmd, (unsigned)((now - g_t_start_ms) / 1000),
			        prog[0] ? prog : "appena partita");
		} else {
			DW_LOGI("otaprova: stato: nessuna prova in corso");
		}
		DW_LOGI("otaprova: stato: ultimo ESITO: %s", last[0] ? last : "nessuno");
		return false;
	}
	if (strcmp(sub, "lancia") == 0) {
		DW_LOGW("otaprova: lancia: sintassi: otaprova lancia ritorno | attendi SECONDI [blocchi=0|1] | crash | esci");
		return false;
	}
	if (strcmp(sub, "seconda") == 0) { /* lo fa main.c (ota_seconda): qui solo l'avviso di sintassi */
		DW_LOGW("otaprova: seconda: sintassi: otaprova seconda prova2d [opzioni] | attendi SECONDI [opzioni] | ripristina "
		        "[opzioni] (otaprova aiuto)");
		return false;
	}
#if DW_BUILD_SVILUPPO
	if (strcmp(sub, "diario") == 0) { /* anche con una prova in corso: non la tocca */
		dwdia_comando(args);
		return false;
	}
	/* tappa 4, dal thread principale come il codice vero (installa e ripristina li fa main.c, ota_installa_cmd) */
	static const struct {
		const char *nome;
		void (*fn)(const char *args);
	} SUBITO[] = {{"guasto", t4_guasto}, {"agg-guasto", t4_agg_guasto}, {"ota-pulisci", t4_ota_pulisci}};
	for (size_t i = 0; i < sizeof(SUBITO) / sizeof(SUBITO[0]); i++)
		if (strcmp(sub, SUBITO[i].nome) == 0 && !g_busy) {
			dw_strlcpy(g_sub, sub, sizeof(g_sub));
			SUBITO[i].fn(args);
			return false;
		} else if (strcmp(sub, SUBITO[i].nome) == 0) {
			DW_LOGW("otaprova: %s: una prova è già in corso (%s): otaprova ferma per fermarla", sub, g_cmd);
			return false;
		}
#endif
	ota_job fn = NULL;
	for (size_t i = 0; i < sizeof(JOBS) / sizeof(JOBS[0]); i++)
		if (strcmp(sub, JOBS[i].name) == 0)
			fn = JOBS[i].fn;
	if (!fn) {
		char shown[32];
		stampabile(shown, sizeof(shown), sub, sizeof(shown) - 1);
		DW_LOGW("otaprova: sottocomando sconosciuto \"%s\" (otaprova aiuto)", shown);
		return false;
	}
	if (g_busy) {
		DW_LOGW("otaprova: una prova è già in corso (%s): otaprova ferma per fermarla, otaprova stato per vederla",
		        g_cmd);
		return false;
	}
	/* R8: con un aggiornamento aperto o da confermare scarico/, lo stato della verifica e i segni sono suoi */
	bool r8 = strcmp(sub, "pulisci") == 0 && giornale_c_e(); /* senza giornale toglie i segni della prova 4 */
#if DW_BUILD_SVILUPPO
	r8 = r8 || fn == job_scarica || fn == job_misura_agg || (fn == job_manifesto && ota_opt_int(args, "salva", 0, 0, 1) == 1);
#endif
	if (r8 && !dwo_scarico_libero()) {
		dw_strlcpy(g_sub, sub, sizeof(g_sub));
		ota_esito("rifiutato (R8): c'è un aggiornamento aperto o da confermare (otaprova ota-stato)");
		return false;
	}
	g_busy = 1;
	g_cancel = 0;
	dwl_clear_stop(); /* uno "stop" rimasto da prima non ferma la prova appena partita */
	dw_strlcpy(g_cmd, cmd, sizeof(g_cmd));
	dw_strlcpy(g_sub, sub, sizeof(g_sub));
	dw_strlcpy(g_args, args, sizeof(g_args));
	g_job = fn;
	g_t_start_ms = (uint32_t)(sys_us() / 1000);
	ota_lock();
	g_progress[0] = '\0';
	ota_unlock();
	SceUID th = sceKernelCreateThread("dw_otaprova", ota_thread, 180, 64 * 1024, 0, SCE_KERNEL_CPU_MASK_USER_0, NULL);
	int rs = th >= 0 ? sceKernelStartThread(th, 0, NULL) : th;
	if (rs < 0) {
		DW_LOGE("otaprova: thread non avviato (0x%08x)", (unsigned)rs);
		if (th >= 0)
			sceKernelDeleteThread(th);
		g_busy = 0;
		return false;
	}
	return true;
}

bool dwota_stop_for_game(void)
{
	if (!g_busy)
		return true;
	g_cancel = 1;
	DW_LOGI("otaprova: parte una partita: fermo la prova in corso (%s)", g_cmd);
	for (int i = 0; i < 200 && g_busy; i++)
		sceKernelDelayThread(10000);
	if (!g_busy)
		return true;
	DW_LOGW("otaprova: la prova non si è fermata in 2 s: la partita NON parte (si ferma da sola fra poco)");
	return false;
}

/* ------------------------------------------------------------ avvio e ritorno */

void dwota_on_start(int argc, char *argv[], uint64_t t_main_us, const char *app_version)
{
	g_t_main = t_main_us;
	g_version = app_version;
	if (argc < 2)
		return; /* il caso normale: aperto dalla bolla o da dwboot */
	bool ret = false, primo = false;
	for (int i = 1; i < argc; i++) {
		if (!argv[i])
			continue;
		if (strcmp(argv[i], OTA_RET_ARG) == 0)
			ret = true;
		if (strcmp(argv[i], OTA_ARG0) == 0)
			primo = true;
	}
	if (!ret) {
		char a[48];
		stampabile(a, sizeof(a), argv[1], 40);
		DW_LOGI("otaprova: avvio con %d argomenti (non del programma di prova): primo \"%.40s\"", argc, a);
		return;
	}
	g_returned = true;
	ota_mutex_init();
	char list[700];
	size_t ll = 0;
	list[0] = '\0';
	for (int i = 0; i < argc && i < 8; i++) {
		char a[72];
		stampabile(a, sizeof(a), argv[i] ? argv[i] : "(NULL)", 64);
		int n = snprintf(list + ll, sizeof(list) - ll, "%s[\"%s\"]", ll ? " " : "", a);
		if (n > 0 && (size_t)n < sizeof(list) - ll)
			ll += (size_t)n;
		if (argv[i] && strncmp(argv[i], "t2=", 3) == 0) {
			g_ret_t2 = strtoull(argv[i] + 3, NULL, 10);
			g_has_t2 = true;
		}
	}
	DW_LOGI("otaprova: ritorno dal programma di prova: argomenti al ritorno %d: %s; primo elemento \"otaprova\" "
	        "arrivato %s",
	        argc, list, sino_l(primo));
	DW_LOGI("otaprova: ritorno: pid del client 0x%08x", (unsigned)ota_pid());
	dw_strlcpy(g_sub, "ritorno", sizeof(g_sub));
	esito_report(false);
	DW_LOGI("otaprova: ritorno: fine");
}

void dwota_on_ui_ready(void)
{
	if (!g_returned)
		return;
	g_t4 = sys_us();
	if (!g_has_t2) {
		DW_LOGI("otaprova: ritorno: interfaccia pronta a %s (manca t2 negli argomenti: vedi otaprova esito)", at1(g_t4));
		return;
	}
	DW_LOGI("otaprova: ritorno: interfaccia pronta %s ms dopo la richiesta di ritorno del programma di prova",
	        g_t4 >= g_ret_t2 ? ms1(g_t4 - g_ret_t2) : "?");
}

/* ------------------------------------------------------------ lancia (aiuto per main.c) */

int dwota_launch_prepare(const char *args, char *argv[], int max, uint64_t t0a_us)
{
	static char s_a0[] = OTA_ARG0, s_modo[32], s_sec[24], s_blk[24], s_t0a[32];
	const char *p = args ? args : "";
	while (*p == ' ')
		p++;
	size_t ml = strcspn(p, " ");
	char modo[16];
	if (ml == 0 || ml >= sizeof(modo)) {
		DW_LOGW("otaprova: lancia rifiutato: manca il modo (ritorno | attendi SECONDI [blocchi=0|1] | crash | esci)");
		return -1;
	}
	memcpy(modo, p, ml);
	modo[ml] = '\0';
	const char *rest = p + ml;
	while (*rest == ' ')
		rest++;
	long secondi = 0;
	int blocchi = 1;
	dw_strlcpy(g_sub, "lancia", sizeof(g_sub));
	if (strcmp(modo, "attendi") == 0) {
		char *end = NULL;
		secondi = strtol(rest, &end, 10);
		if (end == rest || (*end != ' ' && *end != '\0') || secondi < 1 || secondi > 900) {
			DW_LOGW("otaprova: lancia rifiutato: attendi vuole i SECONDI (da 1 a 900)");
			return -1;
		}
		rest = end;
		static const char *const known[] = {"blocchi"};
		ota_opts_check(rest, known, 1, 0);
		blocchi = ota_opt_int(rest, "blocchi", 1, 0, 1);
	} else if (strcmp(modo, "ritorno") == 0 || strcmp(modo, "crash") == 0 || strcmp(modo, "esci") == 0) {
		ota_opts_check(rest, NULL, 0, 0);
	} else {
		char shown[24];
		stampabile(shown, sizeof(shown), modo, sizeof(shown) - 1);
		DW_LOGW("otaprova: lancia rifiutato: modo \"%s\" sconosciuto (ritorno | attendi SECONDI [blocchi=0|1] | crash | "
		        "esci)",
		        shown);
		return -1;
	}
	if (max < 5)
		return -1;
	SceIoStat st;
	if (sceIoGetstat(OTA_SELF, &st) < 0) {
		DW_LOGE("otaprova: lancia: manca %s (VPK senza il programma di prova?)", OTA_SELF);
		return -1;
	}
	ota_mkdir();
	ota_remove(OTA_ESITO);
	ota_remove(OTA_EVENTI);
	/* ripiego dell'andata, se LoadExec non passasse gli argomenti */
	char txt[200];
	int n = snprintf(txt, sizeof(txt),
	                 OTA_K_MODO "=%s\n" OTA_K_SECONDI "=%ld\n" OTA_K_BLOCCHI "=%d\n" OTA_K_T0A "=%llu\n" OTA_K_PID_CLIENT
	                            "=0x%08x\n",
	                 modo, secondi, blocchi, (unsigned long long)t0a_us, (unsigned)ota_pid());
	if (!ota_write_file(OTA_ARGOMENTI, txt, (size_t)n))
		DW_LOGW("otaprova: lancia: file degli argomenti non scritto: conta solo argv");
	snprintf(s_modo, sizeof(s_modo), "modo=%s", modo);
	snprintf(s_sec, sizeof(s_sec), "secondi=%ld", secondi);
	snprintf(s_blk, sizeof(s_blk), "blocchi=%d", blocchi);
	snprintf(s_t0a, sizeof(s_t0a), "t0a=%llu", (unsigned long long)t0a_us);
	argv[0] = s_a0;
	argv[1] = s_modo;
	argv[2] = s_sec;
	argv[3] = s_blk;
	argv[4] = s_t0a;
	return 5;
}

const char *dwota_launch_t0(uint64_t t0_us)
{
	static char s_t0[32];
	snprintf(s_t0, sizeof(s_t0), "t0=%llu", (unsigned long long)t0_us);
	return s_t0;
}

void dwota_launch_failed(int r1, int r2)
{
	char line[64];
	snprintf(line, sizeof(line), OTA_K_ERR_LANCIO "=0x%08x,0x%08x\n", (unsigned)r1, (unsigned)r2);
	ota_append_line(OTA_ESITO, line);
}

void dwota_launch_returned(int r1, int r2)
{
	char line[80];
	snprintf(line, sizeof(line), OTA_K_ERR_LANCIO "=0x%08x,0x%08x\n" OTA_K_LAN_TORNATO "=1\n", (unsigned)r1,
	         (unsigned)r2);
	ota_append_line(OTA_ESITO, line); /* una sola scrittura, come nel programma di prova */
}

/* ------------------------------------------------------------ seconda (aiuti per main.c) */

int dwota_seconda_prepare(const char *args, uint64_t t0a_us, int *flag, int *attesa)
{
	dw_strlcpy(g_sub, "seconda", sizeof(g_sub));
	const char *p = args ? args : "";
	while (*p == ' ')
		p++;
	size_t ml = strcspn(p, " ");
	char modo[16];
	if (ml == 0) {
		DW_LOGW("otaprova: seconda rifiutato: manca il modo (prova2d | attendi SECONDI | ripristina)");
		return -1;
	}
	stampabile(modo, sizeof(modo), p, ml < sizeof(modo) - 1 ? ml : sizeof(modo) - 1);
	const char *rest = p + ml;
	while (*rest == ' ')
		rest++;
	bool p2d = ml == 7 && strncmp(p, "prova2d", 7) == 0, att = ml == 7 && strncmp(p, "attendi", 7) == 0,
	     rip = ml == 10 && strncmp(p, "ripristina", 10) == 0, mis = false;
#if DW_BUILD_SVILUPPO
	mis = strcmp(modo, OT4_MODO_MISURA) == 0; /* misura M1 della tappa 4 */
#endif
	if (!p2d && !att && !rip && !mis) {
		DW_LOGW("otaprova: seconda rifiutato: modo \"%s\" sconosciuto (prova2d | attendi SECONDI | ripristina)", modo);
		return -1;
	}
	if (!dwo_scarico_libero()) { /* R8: il segno, la richiesta e le due app sono di un aggiornamento vero */
		ota_esito("rifiutato (R8): c'è un aggiornamento aperto o da confermare (otaprova ota-stato)");
		return -1;
	}
	long secondi = 0;
	if (att) {
		char *end = NULL;
		secondi = strtol(rest, &end, 10);
		if (end == rest || (*end != ' ' && *end != '\0') || secondi < 5 || secondi > 1900) {
			DW_LOGW("otaprova: seconda rifiutato: attendi vuole i SECONDI (da 5 a 1900)");
			return -1;
		}
		rest = end;
		while (*rest == ' ')
			rest++;
	}
	/* opzioni per modo, con gli intervalli della seconda app */
	static const char *const K_P2D[] = {"riavvio", "kb", "pausa", "flag", "attesa", "forza"};
	static const char *const K_ATT[] = {"blocchi", "divieto", "flag", "attesa", "forza"};
	static const char *const K_RIP[] = {"pausa", "flag", "attesa", "forza"};
	if (p2d)
		ota_opts_check(rest, K_P2D, (int)(sizeof(K_P2D) / sizeof(K_P2D[0])), 0);
	else if (att)
		ota_opts_check(rest, K_ATT, (int)(sizeof(K_ATT) / sizeof(K_ATT[0])), 0);
	else if (mis) /* come ripristina, senza la pausa */
		ota_opts_check(rest, K_RIP + 1, (int)(sizeof(K_RIP) / sizeof(K_RIP[0])) - 1, 0);
	else
		ota_opts_check(rest, K_RIP, (int)(sizeof(K_RIP) / sizeof(K_RIP[0])), 0);
	int riavvio = p2d ? ota_opt_int(rest, "riavvio", 1, 0, 1) : 1;
	int kb = p2d ? ota_opt_int(rest, "kb", 1024, 1, 8192) : 1024;
	int pausa = p2d || rip ? ota_opt_int(rest, "pausa", 5, 0, 30) : 5;
	int blocchi = att ? ota_opt_int(rest, "blocchi", 1, 0, 1) : 1;
	if (att && blocchi == 0 && secondi > OTA_SECONDA_SENZA_BLOCCHI_MAX_S) {
		/* senza blocchi il tasto PS sospende la seconda app; se una app sospesa sparisce dall'elenco, dwboot 11
		 * e 12 aspettano solo finché il segno è recente (2 minuti dal comando) e poi riaprono Dreamware a metà
		 * prova (dwboot 13 la riconosce viva e aspetta comunque, ma il client accetta ancora dwboot 11) */
		DW_LOGW("otaprova: seconda rifiutato: con blocchi=0 la prova deve stare nei 2 minuti del segno (attendi al "
		        "massimo %d s)",
		        OTA_SECONDA_SENZA_BLOCCHI_MAX_S);
		return -1;
	}
	int divieto = att ? ota_opt_int(rest, "divieto", 0, 0, 1) : 0;
	int att_ms = ota_opt_int(rest, "attesa", 0, 0, 3000);
	int forza = ota_opt_int(rest, "forza", 0, 0, 1);
	int fl = DW_LANCIO_FLAG;
	size_t vl = 0;
	const char *fv = opt_find(rest, "flag", &vl);
	if (fv) {
		if (vl == 5 && strncmp(fv, "20000", 5) == 0) {
			fl = DW_LANCIO_FLAG;
		} else if (vl == 5 && (strncmp(fv, "fffff", 5) == 0 || strncmp(fv, "FFFFF", 5) == 0)) {
			fl = DW_LANCIO_FLAG_RIPIEGO;
		} else {
			DW_LOGW("otaprova: seconda rifiutato: flag=%.*s non accettato (20000 | fffff)", (int)(vl < 16 ? vl : 16), fv);
			return -1;
		}
	}
	/* Dreamware Aggiornamento installata? */
	SceIoStat st;
	if (sceIoGetstat(DW_AGG_EBOOT, &st) < 0) {
		DW_LOGW("otaprova: seconda rifiutato: Dreamware Aggiornamento (DRMW00002) non installato: la prima volta si "
		        "installa a mano con VitaShell (docs/DA_FARE.md)");
		return -1;
	}
	/* almeno dwboot 11 (DW_DWBOOT_MINIMO; 12 ha le stesse regole più la misura, 13 le corregge per app sospese,
	 * crash e aperture perse, 14 rifinisce l'apertura dopo un crash): altrimenti riaprirebbe Dreamware dopo
	 * ~3 s chiudendo la seconda app, o avrebbe le regole di prima della revisione */
	dwboot_stato d;
	dwboot_leggi(&d);
	if (d.rc < 0) {
		if (forza != 1) {
			DW_LOGW("otaprova: seconda rifiutato: dwboot.log non letto (0x%08x): serve almeno dwboot %d nel registro "
			        "(dopo il deploy riavvia la PSVITA) oppure forza=1",
			        (unsigned)d.rc, DW_DWBOOT_MINIMO);
			return -1;
		}
		oi("dwboot.log non letto (0x%08x): nessuno riapre Dreamware se Dreamware Aggiornamento non lo fa, procedo",
		   (unsigned)d.rc);
	} else if (d.n < DW_DWBOOT_MINIMO && forza != 1) {
		DW_LOGW("otaprova: seconda rifiutato: nel registro c'è dwboot %s: serve almeno dwboot %d (dopo il deploy "
		        "riavvia la PSVITA) oppure forza=1",
		        d.num, DW_DWBOOT_MINIMO);
		return -1;
	}
	if (d.rc >= 0) {
		if (d.sorveglia && !d.fermo)
			oi("dwboot %s nel registro, sorveglianza attiva: ok", d.num);
		else
			ow("dwboot non sorveglia (%s): se Dreamware Aggiornamento non riapre Dreamware, si riapre dalla bolla",
			   !d.sorveglia ? "manca \"sorveglianza attiva\"" : "\"mi fermo\" nel registro");
		dwboot_avviso_vecchio(&d);
	}
	/* cartelle, risultati vecchi, richiesta e segno; una richiesta di ripristino di dwboot rimasta
	 * trasformerebbe questa prova in un ripristino (Dreamware è aperto: nessun ripristino in attesa) */
	ota_mkdir();
	ota_mkdir_vera();
	ota_remove(OTA_SECONDA_ESITO);
	ota_remove(OTA_SECONDA_EVENTI);
	ota_remove(OTA_SECONDA_LANCIO);
	ota_remove(OTA_SECONDA_DWBOOT);
	if (ota_remove(DW_OTA_RIPRISTINA) >= 0)
		oi("richiesta di ripristino di dwboot rimasta: tolta");
	char req[400];
	int n = snprintf(req, sizeof(req),
	                 OTA_K_FORMATO "=1\n" OTA_K_MODO "=%s\n" OTA_K_SECONDI "=%ld\n" OTA_K_RIAVVIO "=%d\n" OTA_K_KB
	                               "=%d\n" OTA_K_PAUSA "=%d\n" OTA_K_BLOCCHI "=%d\n" OTA_K_DIVIETO "=%d\n" OTA_K_FLAG
	                               "=0x%x\n" OTA_K_ATTESA "=%d\n" OTA_K_T0A "=%llu\n" OTA_K_RTC0 "=%llu\n" OTA_K_PID_CLIENT
	                               "=0x%08x\n",
	                 modo, secondi, riavvio, kb, pausa, blocchi, divieto, (unsigned)fl, att_ms, (unsigned long long)t0a_us,
	                 (unsigned long long)rtc_us(), (unsigned)ota_pid());
	int rq = ota_write_file_code(OTA_SECONDA_RICHIESTA, req, (size_t)n);
	if (rq < 0) {
		DW_LOGW("otaprova: seconda rifiutato: richiesta non scritta (0x%08x)", (unsigned)rq);
		return -1;
	}
	char seg[128];
	n = snprintf(seg, sizeof(seg), "%llu\nrtc=%llu\nda=otaprova seconda %s\n", (unsigned long long)sys_us(),
	             (unsigned long long)rtc_us(), modo);
	int rs = ota_write_file_code(DW_OTA_IN_CORSO, seg, (size_t)n);
	if (rs < 0) {
		int rr = ota_remove(OTA_SECONDA_RICHIESTA);
		DW_LOGW("otaprova: seconda rifiutato: segno non scritto (0x%08x); richiesta tolta (0x%08x)", (unsigned)rs,
		        (unsigned)rr);
		return -1;
	}
	char opz[160];
	if (p2d)
		snprintf(opz, sizeof(opz), "riavvio=%d kb=%d pausa=%d flag=0x%x attesa=%d", riavvio, kb, pausa, (unsigned)fl,
		         att_ms);
	else if (att)
		snprintf(opz, sizeof(opz), "%ld s, blocchi=%d divieto=%d flag=0x%x attesa=%d", secondi, blocchi, divieto,
		         (unsigned)fl, att_ms);
	else
		snprintf(opz, sizeof(opz), "pausa=%d flag=0x%x attesa=%d", pausa, (unsigned)fl, att_ms);
	DW_LOGI("otaprova: seconda: modo %s (%s): richiesta 0x%08x, segno aggiornamento.in_corso 0x%08x, preparazione %s ms",
	        modo, opz, (unsigned)rq, (unsigned)rs, ms1(sys_us() - t0a_us));
	*flag = fl;
	*attesa = att_ms;
	return 0;
}

void dwota_seconda_before_launch(uint64_t t_us, int flag)
{
	char t[96];
	int n = snprintf(t, sizeof(t), OTA_K_TLANCIO "=%llu\n" OTA_K_FLAG "=0x%x\nlancio=in_corso\n", (unsigned long long)t_us,
	                 (unsigned)flag);
	ota_write_file_code(OTA_SECONDA_LANCIO, t, (size_t)n);
}

bool dwota_seconda_after_launch(int r1, int r2, bool tried2)
{
	uint64_t tr = sys_us();
	bool ok = r1 >= 0 || (tried2 && r2 >= 0);
	char line[200];
	int n = snprintf(line, sizeof(line), "lancio_1=0x%08x\n", (unsigned)r1);
	if (tried2)
		n += snprintf(line + n, sizeof(line) - (size_t)n, "lancio_2=0x%08x\n", (unsigned)r2);
	n += snprintf(line + n, sizeof(line) - (size_t)n, "tritorno=%llu\n", (unsigned long long)tr);
	if (!ok) {
		/* nessun lancio: richiesta e segno tolti, dwboot riapre Dreamware come oggi */
		int rq = ota_remove(OTA_SECONDA_RICHIESTA), rs = ota_remove(DW_OTA_IN_CORSO);
		snprintf(line + n, sizeof(line) - (size_t)n, "richiesta_tolta=0x%08x\nsegno_tolto=0x%08x\n", (unsigned)rq,
		         (unsigned)rs);
	}
	ota_append_line(OTA_SECONDA_LANCIO, line); /* una scrittura */
	return ok;
}

void dwota_seconda_alive(int waited_ms)
{
	SceUID pid = 0;
	int r = sceAppMgrGetIdByName(&pid, DW_AGG_TITLEID);
	char line[96];
	snprintf(line, sizeof(line), "ancora_vivo=1 dopo %d ms\nseconda_vista=0x%08x\n", waited_ms, (unsigned)r);
	ota_append_line(OTA_SECONDA_LANCIO, line);
}

/* ------------------------------------------------------------ controllo all'avvio */

/* Prova 4 finita senza ripristino (contatore a 0 o illeggibile): segno versione.in_prova e contatore
 * tolti, così la regola b) di dwboot non resta armata per le prove seguenti. Mai con il giornale di un
 * aggiornamento vero: allora il segno è suo (dwota_start_checks lo guarda prima). Un segno senza contatore
 * e senza giornale lo toglie dwo_avvio. Riga anche nel registro dei crash (il registro dal PC a questo punto
 * non è ancora partito). */
static void crash_finiti(const char *perche)
{
	int rs = ota_remove(DW_OTA_IN_PROVA), rc = ota_remove(OTA_CRASH_CONTATORE);
	DW_LOGI("otaprova: avvio: prova 4 finita (%s): segno versione.in_prova e contatore tolti (0x%08x, 0x%08x)", perche,
	        (unsigned)rs, (unsigned)rc);
	uint64_t up = sys_us();
	char line[160];
	snprintf(line, sizeof(line), "[%u,%u s] crash finiti senza ripristino (%s): segno e contatore tolti (0x%08x, 0x%08x)\n",
	         (unsigned)(up / 1000000), (unsigned)(up / 100000 % 10), perche, (unsigned)rs, (unsigned)rc);
	ota_append_line(OTA_CRASH_REGISTRO, line);
}

bool dwota_tieni_in_prova(void) { return exists(OTA_CRASH_CONTATORE, NULL); }

void dwota_start_checks(void)
{
#if DW_BUILD_SVILUPPO
	/* 1. misura M2 chiesta con avvio=1: appena aperto, di solito da DRMW00002 che si sta chiudendo (R3) */
	if (exists(OTA_M2_AVVIO, NULL)) {
		ota_mutex_init();
		dw_strlcpy(g_sub, "misura-agg", sizeof(g_sub));
		ota_remove(OTA_M2_AVVIO);
		if (exists(OTA_M2_AVVIO, NULL) || !dwo_scarico_libero())
			ota_esito("all'avvio: NON fatta (segno non tolto, o un aggiornamento aperto)");
		else
			t4_m2();
	}
#endif
	/* 2. contatore dei crash della prova 4: nel caso normale non c'è. I segni rimasti li ha già tolti
	 * dwo_avvio; un versione.in_prova senza contatore non è della prova 4 */
	char b[16];
	int n = read_small(OTA_CRASH_CONTATORE, b, sizeof(b));
	if (n == (int)0x80010002)
		return;
	if (giornale_c_e()) { /* un aggiornamento vero: il segno versione.in_prova è suo, nessun crash */
		int rc = ota_remove(OTA_CRASH_CONTATORE);
		DW_LOGW("otaprova: avvio: contatore della prova 4 con il giornale di un aggiornamento: tolto (0x%08x), nessun crash",
		        (unsigned)rc);
		return;
	}
	bool in_prova = exists(DW_OTA_IN_PROVA, NULL);
	if (n < 0) {
		if (in_prova)
			crash_finiti("contatore illeggibile");
		return;
	}
	/* 3. crash solo con il segno versione.in_prova (togliere uno dei due basta a fermare tutto) */
	if (!in_prova) {
		DW_LOGI("otaprova: avvio: contatore dei crash senza segno versione.in_prova: nessun crash");
		return;
	}
	/* 4. L tenuto all'apertura: crash annullati, senza PC */
	SceCtrlData pad;
	memset(&pad, 0, sizeof(pad));
	if (sceCtrlPeekBufferPositive(0, &pad, 1) >= 0 && (pad.buttons & SCE_CTRL_LTRIGGER)) {
		int rc = ota_remove(OTA_CRASH_CONTATORE), rs = ota_remove(DW_OTA_IN_PROVA);
		DW_LOGI("otaprova: avvio: L tenuto: crash voluti annullati (contatore 0x%08x, segno 0x%08x)", (unsigned)rc,
		        (unsigned)rs);
		return;
	}
	/* 5. valore */
	int v = 0;
	size_t digits = strspn(b, "0123456789");
	for (size_t i = 0; i < digits && i < 4; i++)
		v = v * 10 + (b[i] - '0');
	if (digits == 0 || digits > 3 || v <= 0 || v > OTA_CRASH_MAX) {
		/* contatore a 0 (con N da 1 a 3 dopo un riavvio dwboot non arriva al ripristino) o fuori
		 * intervallo: nessun crash, e la prova è finita */
		crash_finiti(digits > 0 && digits <= 3 && v == 0 ? "contatore a 0" : "contatore illeggibile o fuori intervallo");
		return;
	}
	/* ritardo del crash (riga "r=MS", da crashavvio ritardo=): mancante o fuori intervallo = 4 s come sempre */
	int ritardo = OTA_CRASH_RITARDO_MAX_MS;
	const char *rp = strstr(b, "\nr=");
	if (rp) {
		char *re = NULL;
		long r = strtol(rp + 3, &re, 10);
		if (re != rp + 3 && (*re == '\n' || *re == '\r' || *re == '\0') && r >= 0 && r <= OTA_CRASH_RITARDO_MAX_MS)
			ritardo = (int)r;
	}
	/* 6. contatore scalato su disco e riletto prima del crash: al massimo N crash */
	char t[16], back[16];
	int k = snprintf(t, sizeof(t), "%d\nr=%d\n", v - 1, ritardo);
	int w = ota_write_file_code(OTA_CRASH_CONTATORE, t, (size_t)k);
	int rb = w >= 0 ? read_small(OTA_CRASH_CONTATORE, back, sizeof(back)) : w;
	if (w < 0 || rb != k || strcmp(back, t) != 0) {
		DW_LOGW("otaprova: avvio: contatore dei crash non aggiornato (0x%08x): nessun crash",
		        (unsigned)(w < 0 ? w : rb));
		return;
	}
	/* 7. registro dei crash (sopravvive al crash) */
	uint64_t up = sys_us();
	char line[96];
	snprintf(line, sizeof(line), "[%u,%u s] crash voluto fra %d ms: contatore %d -> %d\n", (unsigned)(up / 1000000),
	         (unsigned)(up / 100000 % 10), ritardo, v, v - 1);
	ota_append_line(OTA_CRASH_REGISTRO, line);
	DW_LOGW("otaprova: avvio: crash voluto fra %d ms (contatore %d -> %d, prova 4)", ritardo, v, v - 1);
	/* 8. con 4 s dwboot (che guarda le app ogni secondo) vede Dreamware in elenco; con ritardo=0 il crash arriva
	 * prima: dwboot 13 deve riconoscerlo dal processo trovato per nome e dal core dump (da misurare) */
	if (ritardo > 0)
		sceKernelDelayThread((SceUInt)ritardo * 1000u);
	*(volatile uint32_t *)0 = 0xDEAD; /* crash voluto, come in otaprova.self */
}
