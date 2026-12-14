/* SPDX-License-Identifier: AGPL-3.0-or-later
 * Dreamware: la lingua sullo schermo (vedi lingua_vita.h).
 */
#include "lingua_vita.h"

#include "dw/log.h"

#include <psp2/apputil.h>
#include <psp2/system_param.h>

#include <string.h>

_Static_assert(DWT_SISTEMA_ITALIANO == SCE_SYSTEM_PARAM_LANG_ITALIAN, "DWT_SISTEMA_ITALIANO diverso dal VitaSDK");

static int g_scelta = DWT_AUTO, g_sistema = -1;
static bool g_letta, g_dodici, g_mese_prima;
static volatile int g_lingua = DWT_EN; /* letta anche da altri thread (messaggi degli aggiornamenti) */

static void ricalcola(void)
{
	g_lingua = dwt_lingua(g_scelta, g_letta, g_sistema);
}

void lng_sistema_leggi(void)
{
	static bool pronta;
	int ri = 0, data = -1, ora = -1;
	if (!pronta) {
		SceAppUtilInitParam ip;
		SceAppUtilBootParam bp;
		memset(&ip, 0, sizeof(ip));
		memset(&bp, 0, sizeof(bp));
		ri = sceAppUtilInit(&ip, &bp);
		pronta = true;
	}
	int lang = -1;
	int rl = sceAppUtilSystemParamGetInt(SCE_SYSTEM_PARAM_ID_LANG, &lang);
	int rd = sceAppUtilSystemParamGetInt(SCE_SYSTEM_PARAM_ID_DATE_FORMAT, &data);
	int ro = sceAppUtilSystemParamGetInt(SCE_SYSTEM_PARAM_ID_TIME_FORMAT, &ora);
	if (rl >= 0) { /* se al ritorno dalle Impostazioni non si legge più, resta quella di prima */
		g_sistema = lang;
		g_letta = true;
	}
	if (rd >= 0)
		g_mese_prima = data == SCE_SYSTEM_PARAM_DATE_FORMAT_MMDDYYYY;
	if (ro >= 0)
		g_dodici = ora == SCE_SYSTEM_PARAM_TIME_FORMAT_12HR;
	ricalcola();
	if (rl < 0)
		DW_LOGW("lingua: quella della PSVITA non si legge (0x%08x, avvio 0x%08x): %s", (unsigned)rl, (unsigned)ri,
		        g_lingua == DWT_IT ? "italiano" : "inglese");
	else
		DW_LOGI("lingua: PSVITA %d, data %d, ora %d, scelta %d: %s", g_sistema, data, ora, g_scelta,
		        g_lingua == DWT_IT ? "italiano" : "inglese");
}

void lng_scegli(int scelta)
{
	g_scelta = scelta;
	ricalcola();
}

int lng_lingua(void) { return g_lingua; }
bool lng_dodici(void) { return g_lingua != DWT_IT && g_dodici; }
bool lng_mese_prima(void) { return g_lingua != DWT_IT && g_mese_prima; }
