/* SPDX-License-Identifier: AGPL-3.0-or-later
 * Dreamware — TLS sulla Vita: CA dal VPK, ora della Vita, prova "tlscheck" (vedi tls_vita.h), che sta solo nella build
 * di sviluppo.
 *
 * Misure della prova (solo diagnosi, tutto nel log, niente dati dell'account né IP):
 * - tempi: DNS, TCP, TLS (handshake + verifica dei certificati) e processore usato dal
 *   thread (runClocks del kernel), per distinguere l'attesa della rete dal calcolo;
 * - memoria: heap di newlib in uso (mallinfo) prima, durante (a ogni invio, ricezione e
 *   certificato verificato: dw_https_set_probe) e dopo; altri thread possono allocare
 *   nello stesso momento, quindi i valori sono "circa";
 * - pila: il thread della prova riempie la sua pila libera con un motivo noto e alla
 *   fine guarda fin dove è stato sovrascritto (uso massimo).
 */
#include "tls_vita.h"

#include "dw/log.h"

#if DW_STRUMENTI /* solo per la prova */
#include "dw/net.h"
#include "dw/probe.h"
#include "dw/psn_connect.h"
#include "psn_oauth.h"

#include <psp2/kernel/threadmgr.h>
#include <psp2/power.h>

#include <malloc.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK_STACK (128 * 1024) /* più di DWTLS_STACK: la prova misura quanto serve */
#define CHECK_TIMEOUT_MS 15000
#define CHECK_ROUNDS_MAX 10
#define STACK_PAINT 0xA5
#endif

dw_https *dwtls_new(void)
{
	dw_https *h = dw_https_new(DWTLS_CA_PATH);
	if (!h)
		DW_LOGE("TLS: certificati CA non caricati da %s (manca il file nel VPK?)", DWTLS_CA_PATH);
	return h;
}

bool dwtls_clock_ok(void)
{
	int64_t now = dw_clock_now_unix();
	if (dw_clock_plausible(now, dw_build_date_unix(__DATE__)))
		return true;
	char shown[32];
	dw_format_utc(now, shown, sizeof(shown));
	DW_LOGE("ora della Vita sbagliata: risulta %s, prima di questa versione di Dreamware (%s)", shown,
	        __DATE__);
	return false;
}

#if DW_STRUMENTI
/* ------------------------------------------------------------ prova tlscheck */

static volatile int g_busy; /* 1 = prova in corso */
static char g_cmd[128];
static int g_rounds;
static int g_timeout_ms;
static char g_host[96]; /* host=NOME: un solo server al posto dei tre di PSN */

/* Prove OTA (prova 7), SOLO SVILUPPO: radici di prova dalla cartella di prova e server di
 * GitHub. Il controllo dei nomi è qui (dwvita non dipende dagli strumenti di vita/otaprova). */
#define DWTLS_PROVA_DIR "ux0:data/dreamware-ota-prova/"
static char g_ca[128];  /* ca=: file delle radici al posto di psn-ca.pem ("" = di serie) */
static char g_ca2[128]; /* riserva=: file di riserva ("" = nessuno) */
static int g_github;    /* host=github: i tre server di GitHub */

/* nome di un file di radici della cartella di prova: otaprova*.pem, solo [A-Za-z0-9._-],
 * da 13 a 48 caratteri, nessun ".." */
static bool prova_pem_ok(const char *n, size_t len)
{
	if (len < 13 || len > 48 || strncmp(n, "otaprova", 8) != 0 || strncmp(n + len - 4, ".pem", 4) != 0)
		return false;
	for (size_t i = 0; i < len; i++) {
		char c = n[i];
		bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '.' ||
		          c == '_' || c == '-';
		if (!ok || (c == '.' && i + 1 < len && n[i + 1] == '.'))
			return false;
	}
	return true;
}

/* ca=psn o ca=NOME -> percorso in out; false se il nome non è accettato */
static bool prova_ca_path(const char *v, size_t len, char *out, size_t cap)
{
	if (len == 3 && strncmp(v, "psn", 3) == 0) {
		dw_strlcpy(out, DWTLS_CA_PATH, cap);
		return true;
	}
	if (!prova_pem_ok(v, len) || strlen(DWTLS_PROVA_DIR) + len + 1 > cap)
		return false;
	snprintf(out, cap, "%s%.*s", DWTLS_PROVA_DIR, (int)len, v);
	return true;
}

/* nome del file (dopo l'ultimo '/' o ':') per il registro */
static const char *file_name(const char *path)
{
	const char *s = strrchr(path, '/'), *c = strrchr(path, ':');
	const char *b = s && (!c || s > c) ? s : c;
	return b ? b + 1 : path;
}

typedef struct {
	size_t peak; /* heap in uso, massimo visto */
	size_t last; /* ultimo valore: a handshake finito, connessione ancora aperta */
} mem_probe;

static size_t heap_used(void)
{
	struct mallinfo mi = mallinfo();
	return (size_t)mi.uordblks;
}

static void on_probe(void *ctx)
{
	mem_probe *p = (mem_probe *)ctx;
	size_t u = heap_used();
	if (u > p->peak)
		p->peak = u;
	p->last = u;
}

static uint8_t *g_stack_lo, *g_stack_hi; /* parte della pila riempita con STACK_PAINT */

/* Riempie la pila libera del thread (sotto la funzione, con 2 KiB di margine). */
static void __attribute__((noinline)) stack_paint(void)
{
	g_stack_lo = g_stack_hi = NULL;
	SceKernelThreadInfo ti;
	memset(&ti, 0, sizeof(ti));
	ti.size = sizeof(ti);
	if (sceKernelGetThreadInfo(sceKernelGetThreadId(), &ti) < 0 || !ti.stack || ti.stackSize <= 0)
		return;
	uintptr_t lo = (uintptr_t)ti.stack, hi = lo + (uintptr_t)ti.stackSize;
	uintptr_t sp = (uintptr_t)__builtin_frame_address(0);
	if (sp <= lo || sp >= hi) {
		DW_LOGW("tlscheck: pila del thread non dove atteso: niente misura della pila");
		return;
	}
	lo += 256; /* il fondo della pila non si tocca */
	uintptr_t end = sp - 2048;
	if (end <= lo)
		return;
	memset((void *)lo, STACK_PAINT, (size_t)(end - lo));
	g_stack_lo = (uint8_t *)lo;
	g_stack_hi = (uint8_t *)hi;
}

/* Uso massimo della pila dall'inizio del thread (0 = misura non disponibile). */
static size_t stack_peak(void)
{
	if (!g_stack_lo)
		return 0;
	const uint8_t *p = g_stack_lo;
	while (p < g_stack_hi && *p == STACK_PAINT)
		p++;
	return (size_t)(g_stack_hi - p);
}

/* Tempo di processore usato finora da questo thread, in µs. */
static uint64_t thread_cpu_us(void)
{
	SceKernelThreadInfo ti;
	memset(&ti, 0, sizeof(ti));
	ti.size = sizeof(ti);
	if (sceKernelGetThreadInfo(sceKernelGetThreadId(), &ti) < 0)
		return 0;
	return (uint64_t)ti.runClocks;
}

static long kib(size_t a, size_t b) /* (a - b) in KiB, con il segno */
{
	return a >= b ? (long)((a - b + 512) / 1024) : -(long)((b - a + 512) / 1024);
}

/* h2 (radici di riserva, solo prove OTA) si prova solo se il certificato è rifiutato con h
 * (DW_ERR_CRYPTO, da verify_failed): ora sbagliata ed errori di rete no. h_riserva: h è già
 * la riserva (le radici principali non si sono caricate). */
static void check_one(dw_https *h, dw_https *h2, bool h_riserva, const char *ca_name, const char *ca2_name,
                      const char *host, mem_probe *mp, int *ok, int *riserva_ok)
{
	char shown[128];
	dw_host_for_log(host, shown, sizeof(shown));
	size_t before = heap_used();
	mp->peak = mp->last = before;
	uint64_t cpu0 = thread_cpu_us();
	dw_tls_info info;
	dw_err e = dw_https_handshake(h, host, 443, g_timeout_ms, &info);
	bool with_riserva = h_riserva;
	if (e == DW_ERR_CRYPTO && h2) {
		DW_LOGI("tlscheck: %s: provo le radici di riserva (%s)", shown, ca2_name);
		e = dw_https_handshake(h2, host, 443, g_timeout_ms, &info);
		with_riserva = e == DW_OK;
	}
	uint32_t cpu_ms = (uint32_t)((thread_cpu_us() - cpu0) / 1000);
	size_t after = heap_used();
	if (e != DW_OK) {
		DW_LOGE("tlscheck: %s: NON riuscito: %s%s", shown, dw_err_str(e),
		        e == DW_ERR_CLOCK ? " (ora della Vita sbagliata: correggila in Impostazioni > Data e ora)" : "");
		DW_LOGI("tlscheck:   tempi: DNS %u ms, TCP %u ms; processore %u ms", (unsigned)info.dns_ms,
		        (unsigned)info.tcp_ms, (unsigned)cpu_ms);
		return;
	}
	(*ok)++;
	if (with_riserva)
		(*riserva_ok)++;
	char chain[3 * 96 + 16];
	size_t cl = 0;
	chain[0] = '\0';
	for (int j = 0; j < info.chain_len && cl + 8 < sizeof(chain); j++)
		cl += (size_t)snprintf(chain + cl, sizeof(chain) - cl, "%s%s", j ? " <- " : "", info.chain[j]);
	uint32_t tls_ms = info.connect_ms >= info.tcp_ms ? info.connect_ms - info.tcp_ms : 0;
	if (with_riserva)
		DW_LOGI("tlscheck: %s: riuscito con le radici di riserva (%s), %s, %s", shown, ca2_name, info.tls_version,
		        info.ciphersuite);
	else
		DW_LOGI("tlscheck: %s: riuscito, %s, %s", shown, info.tls_version, info.ciphersuite);
	DW_LOGI("tlscheck:   certificato verificato con le CA di %s (catena del server: %s; "
	        "scade il %s)",
	        with_riserva ? ca2_name : ca_name, chain[0] ? chain : "?",
	        info.server_valid_to[0] ? info.server_valid_to : "?");
	DW_LOGI("tlscheck:   tempi: DNS %u ms, TCP %u ms, TLS %u ms, totale %u ms; processore %u ms",
	        (unsigned)info.dns_ms, (unsigned)info.tcp_ms, (unsigned)tls_ms,
	        (unsigned)(info.dns_ms + info.connect_ms), (unsigned)cpu_ms);
	DW_LOGI("tlscheck:   memoria: picco +%ld KiB, con la connessione aperta +%ld KiB, dopo la "
	        "chiusura %+ld KiB",
	        kib(mp->peak, before), kib(mp->last, before), kib(after, before));
}

static int check_thread(SceSize args, void *argp)
{
	(void)args;
	(void)argp;
	stack_paint();
	const char *hosts[3] = {dw_psn_auth_host, dw_psn_web_host, dw_psn_push_host};
	int n_hosts = 3;
	if (g_github) { /* prove OTA: i server delle Release di GitHub */
		hosts[0] = "github.com";
		hosts[1] = "objects.githubusercontent.com";
		hosts[2] = "release-assets.githubusercontent.com";
	} else if (g_host[0]) {
		hosts[0] = g_host;
		n_hosts = 1;
	}
	int rounds = g_rounds;
	DW_LOGI("tlscheck: handshake TLS 1.2 con %s, %d %s, attesa massima %d ms; nessun dato dell'account",
	        n_hosts == 1 ? "un server" : g_github ? "i server di GitHub" : "i server PSN", rounds,
	        rounds == 1 ? "giro" : "giri", g_timeout_ms);
	char now[32];
	dw_format_utc(dw_clock_now_unix(), now, sizeof(now));
	DW_LOGI("tlscheck: ora della Vita %s; processore a %d MHz", now, scePowerGetArmClockFrequency());
	(void)dwtls_clock_ok(); /* con l'ora sbagliata la prova continua: deve uscire DW_ERR_CLOCK */

	struct mallinfo mi0 = mallinfo();
	size_t h0 = (size_t)mi0.uordblks;
	DW_LOGI("tlscheck: heap di newlib: %ld KiB in uso, %ld KiB liberi nell'area già presa",
	        kib((size_t)mi0.uordblks, 0), kib((size_t)mi0.fordblks, 0));
	const char *ca_path = g_ca[0] ? g_ca : DWTLS_CA_PATH;
	uint64_t t0 = dw_time_ms();
	dw_https *h = g_ca[0] ? dw_https_new(g_ca) : dwtls_new();
	uint32_t ca_ms = (uint32_t)(dw_time_ms() - t0);
	int ok = 0, total = 0, riserva_ok = 0;
	if (h)
		DW_LOGI("tlscheck: %d certificati CA da %s in %u ms, memoria +%ld KiB", dw_https_ca_count(h),
		        ca_path, (unsigned)ca_ms, kib(heap_used(), h0));
	else if (!g_ca2[0])
		DW_LOGE("tlscheck: radici principali non caricate da %s: nessuna prova", ca_path);
	dw_https *h2 = NULL;
	if (g_ca2[0]) {
		size_t hb = heap_used();
		t0 = dw_time_ms();
		h2 = dw_https_new(g_ca2);
		ca_ms = (uint32_t)(dw_time_ms() - t0);
		if (h2)
			DW_LOGI("tlscheck: %d certificati CA di riserva da %s in %u ms, memoria +%ld KiB",
			        dw_https_ca_count(h2), g_ca2, (unsigned)ca_ms, kib(heap_used(), hb));
		else
			DW_LOGW("tlscheck: radici di riserva non caricate da %s: %s", g_ca2,
			        h ? "proseguo senza" : "nemmeno le principali: nessuna prova");
	}
	/* prove OTA: un file di radici principale rovinato o vuoto non deve chiudere il canale */
	bool solo_riserva = false;
	if (!h && h2) {
		DW_LOGW("tlscheck: radici principali non caricate da %s: uso solo la riserva (%s)", file_name(ca_path),
		        file_name(g_ca2));
		h = h2;
		h2 = NULL;
		solo_riserva = true;
	}
	if (h) {
		mem_probe mp;
		memset(&mp, 0, sizeof(mp));
		dw_https_set_probe(h, on_probe, &mp);
		if (h2)
			dw_https_set_probe(h2, on_probe, &mp);
		const char *ca_name = solo_riserva ? file_name(g_ca2) : file_name(ca_path);
		const char *ca2_name = g_ca2[0] ? file_name(g_ca2) : "";
		for (int r = 0; r < rounds; r++) {
			if (rounds > 1)
				DW_LOGI("tlscheck: giro %d di %d", r + 1, rounds);
			for (int i = 0; i < n_hosts; i++, total++)
				check_one(h, h2, solo_riserva, ca_name, ca2_name, hosts[i], &mp, &ok, &riserva_ok);
		}
		dw_https_set_probe(h, NULL, NULL);
		dw_https_free(h);
		if (h2) {
			dw_https_set_probe(h2, NULL, NULL);
			dw_https_free(h2);
		}
	}
	size_t st = stack_peak();
	DW_LOGI("tlscheck: fine: %d di %d riusciti (%d con le radici di riserva); pila usata al massimo %u KiB su %u; "
	        "memoria dopo tutto %+ld KiB rispetto all'inizio",
	        ok, total, riserva_ok, (unsigned)((st + 1023) / 1024), (unsigned)(CHECK_STACK / 1024),
	        kib(heap_used(), h0));
	dw_clock_set_test_offset(0);
	DW_LOGI("%s%s", DW_PROBE_DONE, g_cmd);
	g_busy = 0;
	sceKernelExitDeleteThread(0);
	return 0;
}

bool dwtls_check_start(const char *cmd)
{
	if (g_busy) {
		DW_LOGW("tlscheck: una prova è già in corso");
		return false;
	}
	int rounds = 1, days = 0, wait_ms = CHECK_TIMEOUT_MS;
	g_host[0] = '\0';
	g_ca[0] = g_ca2[0] = '\0';
	g_github = 0;
	const char *q = cmd + strlen("tlscheck");
	while (*q) {
		while (*q == ' ')
			q++;
		size_t len = strcspn(q, " ");
		if (strncmp(q, "ora=", 4) == 0) {
			days = atoi(q + 4);
		} else if (strncmp(q, "attesa=", 7) == 0) {
			wait_ms = atoi(q + 7);
		} else if (strncmp(q, "ca=", 3) == 0) { /* prove OTA: radici di prova */
			if (!prova_ca_path(q + 3, len - 3, g_ca, sizeof(g_ca))) {
				DW_LOGW("tlscheck: ca=%.*s rifiutato (solo psn o un nome otaprova*.pem della cartella di prova)",
				        (int)(len - 3 < 60 ? len - 3 : 60), q + 3);
				return false;
			}
		} else if (strncmp(q, "riserva=", 8) == 0) { /* prove OTA: radici di riserva */
			if (!prova_ca_path(q + 8, len - 8, g_ca2, sizeof(g_ca2))) {
				DW_LOGW("tlscheck: riserva=%.*s rifiutato (solo psn o un nome otaprova*.pem della cartella di prova)",
				        (int)(len - 8 < 60 ? len - 8 : 60), q + 8);
				return false;
			}
		} else if (len == 11 && strncmp(q, "host=github", 11) == 0) { /* prove OTA: i server di GitHub */
			g_github = 1;
		} else if (strncmp(q, "host=", 5) == 0 && len > 5 && len - 5 < sizeof(g_host)) {
			memcpy(g_host, q + 5, len - 5);
			g_host[len - 5] = '\0';
		} else if (*q >= '0' && *q <= '9') {
			rounds = atoi(q);
		}
		q += len;
	}
	if (rounds < 1 || rounds > CHECK_ROUNDS_MAX)
		rounds = 1;
	if (wait_ms < 50 || wait_ms > 60000)
		wait_ms = CHECK_TIMEOUT_MS;
	if (days && dw_psnc_active() > 0) {
		/* revisione della tappa 1: l'ora finta vale per tutte le connessioni TLS del
		 * processo e farebbe fallire con DW_ERR_CLOCK anche quelle vere della partita */
		DW_LOGW("tlscheck: ora= rifiutata: c'è una connessione PSN in corso");
		return false;
	}
	g_rounds = rounds;
	g_timeout_ms = wait_ms;
	dw_strlcpy(g_cmd, cmd, sizeof(g_cmd));
	dw_clock_set_test_offset((int64_t)days * 86400);
	if (days)
		DW_LOGI("tlscheck: prova con l'ora finta: %+d giorni (solo per il controllo di Dreamware)", days);
	g_busy = 1;
	SceUID th = sceKernelCreateThread("dw_tlscheck", check_thread, 176, CHECK_STACK, 0,
	                                  SCE_KERNEL_CPU_MASK_USER_0, NULL);
	if (th < 0 || sceKernelStartThread(th, 0, NULL) < 0) {
		DW_LOGE("tlscheck: thread non avviato (0x%08x)", (unsigned)th);
		if (th >= 0)
			sceKernelDeleteThread(th);
		dw_clock_set_test_offset(0);
		g_busy = 0;
		return false;
	}
	return true;
}
#endif
