/* SPDX-License-Identifier: AGPL-3.0-or-later
 * Dreamware — plugin kernel dwps (vedi dwps.h).
 *
 * Il tasto PS non si legge nel contesto di un'app nemmeno dal kernel: lì vale
 * la maschera dei tasti delle app (la diagnosi del 2026-12-07 l'ha visto sempre
 * a 0). Lo vede invece un thread del kernel: il thread legge i tasti ogni 4 ms
 * mentre Dreamware li legge, quasi fermo (200 ms) quando non li legge; l'aggancio
 * a sceCtrlPeekBufferPositive aggiunge DW_CTRL_PS se l'ultimo campione del thread
 * è recente e ha il tasto PS.
 */
#include "dwps.h"

#include <psp2kern/ctrl.h>
#include <psp2kern/kernel/modulemgr.h>
#include <psp2kern/kernel/sysmem/data_transfers.h>
#include <psp2kern/kernel/sysroot.h>
#include <psp2kern/kernel/threadmgr/misc.h>
#include <psp2kern/kernel/threadmgr/thread.h>
#include <taihen.h>

#define SCECTRL_LIB_NID 0xD197E3C7u          /* libreria SceCtrl (chiamate dall'utente) */
#define PEEK_BUFFER_POSITIVE_NID 0xA9C3CED6u /* sceCtrlPeekBufferPositive */
#define POLL_ACTIVE_US 4000                  /* Dreamware legge i tasti */
#define POLL_IDLE_US 200000                  /* nessuno li chiede */
#define ACTIVE_WINDOW_US 1000000             /* "attivo" = una lettura di Dreamware nell'ultimo secondo */
#define SAMPLE_MAX_AGE_US 20000              /* campione più vecchio: non si usa (niente pressioni fantasma) */

static tai_hook_ref_t g_peek_ref;
static SceUID g_peek_hook = -1;
/* ultimo processo riconosciuto come Dreamware e ultimo riconosciuto come altro:
 * quasi sempre si risponde senza cercare l'ID (le letture sono 60-250 al
 * secondo per app). Una corsa fra due core può al massimo costare una ricerca. */
static volatile SceUID g_dw_pid = -1, g_other_pid = -1;

/* thread del kernel che legge i tasti fuori dal contesto delle app */
static volatile int g_run;
static volatile int g_ps_down;
static volatile SceUInt32 g_sample_t, g_dw_read_t;
static SceUID g_thread = -1;

static int poll_thread(SceSize args, void *argp)
{
	(void)args;
	(void)argp;
	while (g_run) {
		SceCtrlData k;
		if (ksceCtrlPeekBufferPositive(0, &k, 1) > 0) {
			g_ps_down = (k.buttons & SCE_CTRL_PSBUTTON) != 0;
			g_sample_t = ksceKernelGetSystemTimeLow();
		}
		SceUInt32 idle = ksceKernelGetSystemTimeLow() - g_dw_read_t;
		ksceKernelDelayThread(idle < ACTIVE_WINDOW_US ? POLL_ACTIVE_US : POLL_IDLE_US);
	}
	return 0;
}

/* L'app che sta leggendo i tasti è il client? (ID esatto DWPS_TITLEID: l'app di
 * prova DRMWPROBE resta fuori, i bit in più le confonderebbero i tasti) */
static int caller_is_dreamware(void)
{
	SceUID pid = ksceKernelGetProcessId();
	if (pid == g_dw_pid)
		return 1;
	if (pid == g_other_pid)
		return 0;
	static const char want[] = DWPS_TITLEID;
	char tid[16];
	for (int i = 0; i < (int)sizeof(tid); i++)
		tid[i] = 0;
	int dw = ksceKernelGetProcessTitleId(pid, tid, sizeof(tid)) >= 0;
	for (int i = 0; dw && i < (int)sizeof(want); i++) /* terminatore compreso */
		dw = tid[i] == want[i];
	if (dw)
		g_dw_pid = pid;
	else
		g_other_pid = pid;
	return dw;
}

static int peek_hook(int port, SceCtrlData *pad_data, int count)
{
	int ret = TAI_CONTINUE(int, g_peek_ref, port, pad_data, count);
	if (ret <= 0 || !pad_data || !caller_is_dreamware())
		return ret;
	SceUInt32 now = ksceKernelGetSystemTimeLow();
	g_dw_read_t = now; /* il thread passa a 4 ms */
	unsigned add = DW_CTRL_PLUGIN;
	if (g_ps_down && now - g_sample_t < SAMPLE_MAX_AGE_US)
		add |= DW_CTRL_PS;
	SceCtrlData u;
	if (ksceKernelCopyFromUser(&u, pad_data, sizeof(u)) < 0)
		return ret;
	u.buttons |= add; /* sul campione più recente (il primo) */
	u.reserved[0] = DWPS_VERSION;
	ksceKernelCopyToUser(pad_data, &u, sizeof(u));
	return ret;
}

int module_start(SceSize args, void *argp);
int _start(SceSize args, void *argp) __attribute__((weak, alias("module_start"))); /* punto d'ingresso del linker */

int module_start(SceSize args, void *argp)
{
	(void)args;
	(void)argp;
#if defined(DW_PROVA_DWPS_INATTIVO) || defined(DW_PROVA_DWPS_FERMO)
	/* varianti di prova: niente thread, niente aggancio. volatile: il codice qui sotto resta nel file con le sue
	 * importazioni (un modulo che non importa niente vita-elf-create lo rifiuta) */
	static volatile int prova = 1;
	if (prova) {
#ifdef DW_PROVA_DWPS_FERMO
		/* il caricamento resta fermo 5 minuti, non per sempre: se lo spegnimento non andasse si libera da solo */
		for (int i = 0; i < 300; i++)
			ksceKernelDelayThread(1000000);
#endif
		return SCE_KERNEL_START_FAILED;
	}
#endif
	/* prima il thread (senza avviarlo) e l'aggancio: se uno dei due manca il
	 * plugin non resta caricato a metà */
	g_thread = ksceKernelCreateThread("dwps_poll", poll_thread, 0x10000100, 0x1000, 0, 0, NULL);
	if (g_thread < 0)
		return SCE_KERNEL_START_FAILED;
	g_peek_hook = taiHookFunctionExportForKernel(KERNEL_PID, &g_peek_ref, "SceCtrl", SCECTRL_LIB_NID,
	                                             PEEK_BUFFER_POSITIVE_NID, peek_hook);
	if (g_peek_hook < 0) {
		ksceKernelDeleteThread(g_thread);
		g_thread = -1;
		return SCE_KERNEL_START_FAILED;
	}
	g_run = 1;
	if (ksceKernelStartThread(g_thread, 0, NULL) < 0) {
		g_run = 0;
		taiHookReleaseForKernel(g_peek_hook, g_peek_ref);
		ksceKernelDeleteThread(g_thread);
		g_peek_hook = g_thread = -1;
		return SCE_KERNEL_START_FAILED;
	}
	return SCE_KERNEL_START_SUCCESS;
}

int module_stop(SceSize args, void *argp)
{
	(void)args;
	(void)argp;
	if (g_peek_hook >= 0)
		taiHookReleaseForKernel(g_peek_hook, g_peek_ref);
	g_run = 0;
	if (g_thread >= 0) {
		SceUInt timeout = 500000;
		ksceKernelWaitThreadEnd(g_thread, NULL, &timeout);
		ksceKernelDeleteThread(g_thread);
	}
	return SCE_KERNEL_STOP_SUCCESS;
}
