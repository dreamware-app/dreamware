/* SPDX-License-Identifier: AGPL-3.0-or-later */
#include "dw/thread.h"
#include "dw/log.h"

#include <stdlib.h>

#if defined(_WIN32)
#include <process.h>
#include <windows.h>
#elif defined(__vita__)
#include <psp2/kernel/threadmgr.h>
#else
#include <limits.h>
#include <pthread.h>
#endif

#define DW_THREAD_DEFAULT_STACK (64 * 1024)
#if defined(__vita__)
/* sotto il thread principale (160) e il server del log (150): sul core 0 la rete dello
 * stream ha sempre la precedenza */
#define DW_THREAD_VITA_PRIO 190
#endif

struct dw_thread {
	dw_thread_fn fn;
	void *arg;
#if defined(_WIN32)
	HANDLE h;
#elif defined(__vita__)
	SceUID uid;
#else
	pthread_t th;
#endif
};

#if defined(_WIN32)
static unsigned __stdcall entry(void *p)
{
	dw_thread *t = (dw_thread *)p;
	t->fn(t->arg);
	return 0;
}
#elif defined(__vita__)
static int entry(SceSize args, void *argp)
{
	(void)args;
	dw_thread *t = *(dw_thread **)argp; /* argp è una copia del puntatore */
	t->fn(t->arg);
	return 0; /* il thread resta fermo: lo cancella dw_thread_join */
}
#else
static void *entry(void *p)
{
	dw_thread *t = (dw_thread *)p;
	t->fn(t->arg);
	return NULL;
}
#endif

dw_thread *dw_thread_start(const char *name, dw_thread_fn fn, void *arg, size_t stack_bytes)
{
	if (!fn)
		return NULL;
	dw_thread *t = (dw_thread *)calloc(1, sizeof(*t));
	if (!t)
		return NULL;
	t->fn = fn;
	t->arg = arg;
	size_t stack = stack_bytes ? stack_bytes : DW_THREAD_DEFAULT_STACK;
#if defined(_WIN32)
	(void)name;
	uintptr_t h = _beginthreadex(NULL, (unsigned)stack, entry, t, STACK_SIZE_PARAM_IS_A_RESERVATION, NULL);
	if (h == 0) {
		DW_LOGE("thread %s non avviato", name ? name : "?");
		free(t);
		return NULL;
	}
	t->h = (HANDLE)h;
#elif defined(__vita__)
	t->uid = sceKernelCreateThread(name ? name : "dw_thread", entry, DW_THREAD_VITA_PRIO, (SceSize)stack, 0,
	                               SCE_KERNEL_CPU_MASK_USER_0, NULL);
	if (t->uid < 0 || sceKernelStartThread(t->uid, sizeof(t), &t) < 0) {
		DW_LOGE("thread %s non avviato: 0x%08x", name ? name : "?", (unsigned)t->uid);
		if (t->uid >= 0)
			sceKernelDeleteThread(t->uid);
		free(t);
		return NULL;
	}
#else
	pthread_attr_t a;
	pthread_attr_init(&a);
	if (stack < PTHREAD_STACK_MIN)
		stack = PTHREAD_STACK_MIN;
	pthread_attr_setstacksize(&a, stack);
	int r = pthread_create(&t->th, &a, entry, t);
	pthread_attr_destroy(&a);
	if (r != 0) {
		DW_LOGE("thread %s non avviato (%d)", name ? name : "?", r);
		free(t);
		return NULL;
	}
#endif
	return t;
}

void dw_thread_join(dw_thread *t)
{
	if (!t)
		return;
#if defined(_WIN32)
	WaitForSingleObject(t->h, INFINITE);
	CloseHandle(t->h);
#elif defined(__vita__)
	sceKernelWaitThreadEnd(t->uid, NULL, NULL);
	sceKernelDeleteThread(t->uid);
#else
	pthread_join(t->th, NULL);
#endif
	free(t);
}
