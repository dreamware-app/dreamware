/* SPDX-License-Identifier: AGPL-3.0-or-later
 * Dreamware — un thread di servizio e i flag condivisi, uguali per PC e Vita.
 *
 * Uso attuale: il servizio del canale push PSN durante lo stream fuori casa
 * (psn_connect.c), perché le chiamate HTTPS bloccanti non fermino il ciclo dello stream.
 * Windows: _beginthreadex. Vita: sceKernelCreateThread sul core 0 (dove gira la rete
 * dello stream) a priorità più bassa del thread principale: prende il processore solo
 * quando la rete dorme. Altri sistemi: pthread.
 */
#ifndef DW_THREAD_H
#define DW_THREAD_H

#include "dw/common.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct dw_thread dw_thread;
typedef void (*dw_thread_fn)(void *arg);

/* Avvia fn(arg) in un thread nuovo con una pila di stack_bytes (0 = 64 KiB). name: solo
 * per la diagnosi (Vita). NULL se non si avvia (motivo nel log). */
dw_thread *dw_thread_start(const char *name, dw_thread_fn fn, void *arg, size_t stack_bytes);
/* Attende la fine del thread e libera. NULL: niente. */
void dw_thread_join(dw_thread *t);

/* Flag condivisi fra thread (lettura e scrittura atomiche, con le barriere giuste). */
static inline int dw_flag_get(const volatile int *f) { return __atomic_load_n(f, __ATOMIC_ACQUIRE); }
static inline void dw_flag_set(volatile int *f, int v) { __atomic_store_n(f, v, __ATOMIC_RELEASE); }

#ifdef __cplusplus
}
#endif

#endif /* DW_THREAD_H */
