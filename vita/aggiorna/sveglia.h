/* SPDX-License-Identifier: AGPL-3.0-or-later
 * Dreamware Aggiornamento (DRMW00002) — niente standby automatico né schermo spento durante un lavoro
 * (piano_tappa4.md, sezione 5.4 punto 3). Non ferma lo standby chiesto con il tasto di accensione: quello congela il
 * processo e al risveglio il lavoro continua da dove era.
 */
#ifndef DW_AGGIORNA_SVEGLIA_H
#define DW_AGGIORNA_SVEGLIA_H

#include <stdbool.h>

/* true: da adesso un thread dà ogni secondo i tick contro lo standby automatico, lo schermo spento e la luminosità
 * attenuata; false: niente più tick. Si può ripetere. Solo dal thread principale. Mai acceso nel menu di
 * emergenza. */
void ag_sveglia(bool on);

#endif
