/* SPDX-License-Identifier: AGPL-3.0-or-later
 * Dreamware Aggiornamento (DRMW00002) — lingua dei testi: quella di sistema, per il menu di emergenza e per le
 * schermate dell'installazione (piano_tappa4.md, sezione 13).
 */
#ifndef DW_AGGIORNA_LINGUA_H
#define DW_AGGIORNA_LINGUA_H

/* AGM_IT o AGM_EN (menu_logica.h): italiano solo se la lingua di sistema è l'italiano, inglese per tutto il resto e
 * se non si legge. Letta alla prima chiamata, poi sempre la stessa. Solo dal thread principale. */
int ag_lingua(void);

#endif
