/* SPDX-License-Identifier: AGPL-3.0-or-later
 * Dreamware Aggiornamento (DRMW00002) — lingua dei testi (vedi lingua.h).
 */
#include "lingua.h"

#include "menu_logica.h"

#include "dw/log.h"

#include <psp2/apputil.h>
#include <psp2/system_param.h>

#include <string.h>

_Static_assert(AGM_LANG_ITALIANO == SCE_SYSTEM_PARAM_LANG_ITALIAN, "AGM_LANG_ITALIANO diverso dal VitaSDK");

int ag_lingua(void)
{
	static int lingua = -1;
	if (lingua >= 0)
		return lingua;
	SceAppUtilInitParam ip;
	SceAppUtilBootParam bp;
	memset(&ip, 0, sizeof(ip));
	memset(&bp, 0, sizeof(bp));
	int ri = sceAppUtilInit(&ip, &bp);
	int lang = -1;
	int rl = sceAppUtilSystemParamGetInt(SCE_SYSTEM_PARAM_ID_LANG, &lang);
	lingua = agm_lingua(rl >= 0, lang);
	if (rl < 0)
		DW_LOGW("aggiorna: lingua di sistema non letta (0x%08x, avvio 0x%08x): inglese", (unsigned)rl, (unsigned)ri);
	else
		DW_LOGI("aggiorna: lingua di sistema %d: %s", lang, lingua == AGM_IT ? "italiano" : "inglese");
	return lingua;
}
