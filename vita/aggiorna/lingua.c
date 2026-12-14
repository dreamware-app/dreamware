/* SPDX-License-Identifier: AGPL-3.0-or-later
 * Dreamware Aggiornamento (DRMW00002) — lingua dei testi (vedi lingua.h).
 */
#include "lingua.h"

#include "aggiorna.h"
#include "lingua_vita.h"
#include "menu_logica.h"

_Static_assert((int)AGM_IT == (int)DWT_IT && (int)AGM_EN == (int)DWT_EN, "le lingue di menu_logica.h sono quelle di testi.h");

int ag_lingua(void)
{
	static bool letta;
	if (!letta) {
		letta = true;
		char t[32] = "";
		ag_read_small(AG_LINGUA, t, sizeof(t)); /* di solito non c'è: Automatica */
		lng_scegli(dwt_file_lingua(t));
		lng_sistema_leggi();
	}
	return lng_lingua();
}
