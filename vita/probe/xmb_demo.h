/* SPDX-License-Identifier: AGPL-3.0-or-later
 * Dreamware — schermata dimostrativa dell'interfaccia (navigazione a categorie
 * orizzontali e voci verticali) disegnata dal processore, con le misure dei
 * tempi. Serve a decidere se l'interfaccia del client si fa senza GPU.
 * Croce direzionale per navigare, Select per l'indicatore dei tempi, Start per
 * uscire; senza input per qualche secondo naviga da sola.
 */
#ifndef DW_PROBE_XMB_DEMO_H
#define DW_PROBE_XMB_DEMO_H

#include <stdbool.h>

void xmb_demo_run(int seconds, void *restore_fb, bool (*abort_cb)(void));
/* La stessa schermata disegnata dalla GPU con vita2d, con lo sfondo animato. */
void xmb_gpu_run(int seconds, void *restore_fb, bool (*abort_cb)(void));
/* Prova minima di vita2d con cattura. */
void xmb_gpu_test(void *restore_fb);
/* Misura le singole operazioni di disegno (RAM, CDRAM con e senza cache). */
void xmb_bench(void);

#endif
