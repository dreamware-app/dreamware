/* SPDX-License-Identifier: AGPL-3.0-or-later */
#include "registro.h"

#include "dw/log.h"
#include "dw/logring.h"
#include "dw/net.h"

#include <psp2/kernel/threadmgr.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define RING_SIZE (256 * 1024) /* potenza di 2 (dw/logring.h) */
#define HEAD_SIZE (64 * 1024)  /* inizio della partita tenuto a parte per il file */

/* protegge l'anello del log, il registro della partita e, in sviluppo, la casella dei comandi (devlink.c) */
static SceKernelLwMutexWork g_mtx;
static bool g_mtx_ok;
static char g_ring_buf[RING_SIZE];
static dw_logring g_ring;
static uint64_t g_t0;

/* registro dell'ultima partita (dwl_game_*) */
static bool g_game_on;
static uint32_t g_game_mark;
static char g_head[HEAD_SIZE];
static uint32_t g_head_len;

static void lock(void)
{
	if (g_mtx_ok)
		sceKernelLockLwMutex(&g_mtx, 1, NULL);
}

static void unlock(void)
{
	if (g_mtx_ok)
		sceKernelUnlockLwMutex(&g_mtx, 1);
}

static void log_cb(dw_log_level level, const char *msg, void *user)
{
	static const char tags[] = "EWIDV";
	(void)user;
	char line[1200];
	uint64_t t = dw_time_us() - g_t0;
	int n = snprintf(line, sizeof(line), "[%5u.%03u %c] %s\n", (unsigned)(t / 1000000u), (unsigned)((t / 1000u) % 1000u),
	                 tags[level], msg);
	if (n <= 0)
		return;
	if (n >= (int)sizeof(line)) {
		n = (int)sizeof(line) - 1;
		line[n - 1] = '\n';
	}
	lock();
	dw_logring_put(&g_ring, line, (size_t)n);
	unlock();
}

void dwl_init_log(void)
{
	g_t0 = dw_time_us();
	dw_logring_init(&g_ring, g_ring_buf, RING_SIZE);
	g_mtx_ok = sceKernelCreateLwMutex(&g_mtx, "dw_log", 0, 0, NULL) >= 0;
	dw_log_set_callback(log_cb, NULL);
	dw_log_set_level(DW_STRUMENTI ? DW_LOG_DEBUG : DW_LOG_INFO);
	dw_log_set_riservato(!DW_STRUMENTI);
}

/* ------------------------------------------------------------ lettura dell'anello (solo sviluppo) */

#if DW_STRUMENTI
void dwl_lock(void) { lock(); }
void dwl_unlock(void) { unlock(); }

uint64_t dwl_log_us(void) { return dw_time_us() - g_t0; }

uint32_t dwl_log_pos(void)
{
	lock();
	uint32_t p = g_ring.wr;
	unlock();
	return p;
}

uint32_t dwl_log_leggi(uint32_t *pos, char *out, uint32_t cap)
{
	lock();
	uint32_t n = dw_logring_copy(&g_ring, pos, out, cap);
	unlock();
	return n;
}

uint32_t dwl_log_vecchia(uint32_t *ultima)
{
	lock();
	uint32_t p = dw_logring_oldest(&g_ring);
	*ultima = g_ring.wr;
	unlock();
	return p;
}

uint32_t dwl_log_scritti(void) { return g_ring.wr; }

uint32_t dwl_log_pieno(uint32_t *grande)
{
	lock();
	uint32_t n = g_ring.len;
	unlock();
	*grande = RING_SIZE;
	return n;
}
#endif

/* ------------------------------------------------------------ registro della partita */

void dwl_game_begin(void)
{
	lock();
	g_game_mark = g_ring.wr;
	g_head_len = 0;
	g_game_on = true;
	unlock();
}

void dwl_game_keep_head(void)
{
	lock();
	if (g_game_on && g_ring.wr - g_game_mark <= g_ring.len) {
		uint32_t pos = g_game_mark;
		g_head_len = dw_logring_copy(&g_ring, &pos, g_head, HEAD_SIZE);
	}
	unlock();
}

int dwl_game_save(const char *path, const char *prima)
{
	if (!g_game_on)
		return -1;
	uint64_t t0 = dw_time_us();
	char *tail = (char *)malloc(RING_SIZE);
	if (!tail) {
		DW_LOGW("registro della partita: memoria non disponibile, file non scritto");
		return -1;
	}
	uint32_t from = 0, gap = 0;
	lock();
	dw_logring_game_plan(&g_ring, g_game_mark, g_head_len, &from, &gap);
	bool with_head = from != g_game_mark; /* l'inizio non è più nell'anello */
	uint32_t n = dw_logring_copy(&g_ring, &from, tail, RING_SIZE);
	g_game_on = false;
	unlock();
	FILE *f = fopen(path, "wb");
	if (!f) {
		free(tail);
		DW_LOGW("registro della partita: %s non scrivibile", path);
		return -1;
	}
	size_t written = fwrite(prima, 1, strlen(prima), f), skip = 0;
	if (with_head) {
		written += fwrite(g_head, 1, g_head_len, f);
		if (gap) {
			char note[112];
			int k = snprintf(note, sizeof(note), "\n# ... qui mancano %u KB di registro (partita più lunga dell'anello) ...\n",
			                 (unsigned)((gap + 1023) / 1024));
			written += fwrite(note, 1, (size_t)k, f);
			while (skip < n && tail[skip] != '\n') /* la prima riga dell'anello è a metà */
				skip++;
			if (skip < n)
				skip++;
		}
	}
	written += fwrite(tail + skip, 1, n - skip, f);
	bool ok = fclose(f) == 0;
	free(tail);
	DW_LOGI("registro della partita salvato in %s: %u KB in %u ms%s", path, (unsigned)((written + 1023) / 1024),
	        (unsigned)((dw_time_us() - t0) / 1000), gap ? " (una parte in mezzo è persa)" : "");
	return ok ? (int)written : -1;
}
