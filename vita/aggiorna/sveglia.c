/* SPDX-License-Identifier: AGPL-3.0-or-later
 * Dreamware Aggiornamento (DRMW00002) — niente standby automatico durante un lavoro (vedi sveglia.h). I tre tick
 * sono quelli provati con la prova 5c (prove.c, agg_attendi): 240 s con lo standby automatico a 3 minuti, nessuna
 * pausa. Qui li dà un thread, perché durante un'impronta o una copia il thread principale non torna al suo ciclo.
 */
#include "sveglia.h"

#include "dw/log.h"

#include <psp2/kernel/processmgr.h>
#include <psp2/kernel/threadmgr.h>

static volatile bool g_acceso;

static int tick(void)
{
	int a = sceKernelPowerTick(SCE_KERNEL_POWER_TICK_DISABLE_AUTO_SUSPEND);
	int b = sceKernelPowerTick(SCE_KERNEL_POWER_TICK_DISABLE_OLED_OFF);
	int c = sceKernelPowerTick(SCE_KERNEL_POWER_TICK_DISABLE_OLED_DIMMING);
	return a < 0 ? a : b < 0 ? b : c;
}

static int thread_sveglia(SceSize args, void *argp)
{
	(void)args;
	(void)argp;
	for (;;) { /* vive quanto l'app: da spento dorme e basta */
		if (g_acceso)
			tick();
		sceKernelDelayThread(1000000);
	}
	return 0;
}

void ag_sveglia(bool on)
{
	static SceUID th = -1;
	if (on == g_acceso)
		return;
	g_acceso = on;
	if (!on)
		return;
	int r = tick(); /* il primo subito: il thread può essere a metà della sua pausa */
	if (th < 0) {
		th = sceKernelCreateThread("agg_sveglia", thread_sveglia, 0x60, 8 * 1024, 0, 0, NULL);
		int rt = th >= 0 ? sceKernelStartThread(th, 0, NULL) : th;
		if (rt < 0) {
			if (th >= 0)
				sceKernelDeleteThread(th);
			th = -1; /* si va avanti lo stesso: al peggio uno standby, e al risveglio il lavoro continua */
			DW_LOGE("aggiorna: tick contro lo standby non avviati (0x%08x)", (unsigned)rt);
			return;
		}
	}
	DW_LOGI("aggiorna: tick contro lo standby attivi (0x%08x)", (unsigned)r);
}
