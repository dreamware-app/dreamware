/* SPDX-License-Identifier: AGPL-3.0-or-later */
#include "wifi_vita.h"

#include "dw/log.h"

#include <psp2/kernel/threadmgr.h>

/* non dichiarate nelle intestazioni di VitaSDK; lo stub è quello "weak" di
 * SceWlanBt (libreria SceWlan 0x22821EA3): senza il modulo l'app parte lo stesso */
unsigned int sceWlanGetConfiguration(void);
int sceWlanSetConfiguration(int request);

#define BUSY_BITS (0x4u | 0x10u | 0x20u | 0x40u)

int dwwifi_get(void)
{
	return (int)sceWlanGetConfiguration();
}

void dwwifi_log(const char *when)
{
	int v = dwwifi_get();
	if (v < 0) {
		DW_LOGW("wifi: %s: stato non leggibile (0x%08x)", when, (unsigned)v);
		return;
	}
	unsigned u = (unsigned)v;
	DW_LOGI("wifi: %s: stato 0x%08x (acceso %s, interfaccia %s, risparmio energetico %s%s%s%s)", when, u,
	        u & 0x1 ? "sì" : "no", u & 0x8 ? "su" : "giù", u & DWWIFI_PS_BIT ? "ATTIVO" : "spento",
	        u & 0x2 ? ", modalità aereo" : "", u & 0x4 ? ", driver occupato" : "", u & 0x40 ? ", errore" : "");
}

bool dwwifi_powersave_on(void)
{
	int v = dwwifi_get();
	return v >= 0 && ((unsigned)v & DWWIFI_PS_BIT);
}

dwwifi_result dwwifi_set_powersave(bool on)
{
	int v = dwwifi_get();
	if (v < 0 || ((unsigned)v & BUSY_BITS)) {
		DW_LOGW("wifi: risparmio energetico non cambiato: stato 0x%08x (occupato, errore o non leggibile)",
		        (unsigned)v);
		return DWWIFI_SKIPPED;
	}
	int r = sceWlanSetConfiguration(on ? 7 : 6); /* solo 6 e 7: vedi wifi_vita.h */
	/* il cambio passa per lo stato 0x10 (in corso) e arriva in ~100 ms: si
	 * rilegge ogni 10 ms, al massimo per 500 ms */
	unsigned now = (unsigned)v;
	int ms = 0;
	bool ok = false;
	for (; ms <= 500; ms += 10) {
		now = (unsigned)dwwifi_get();
		ok = (int)now >= 0 && !(now & 0x10u) && ((now & DWWIFI_PS_BIT) != 0) == on;
		if (ok)
			break;
		sceKernelDelayThread(10000);
	}
	DW_LOGI("wifi: risparmio energetico %s: codice 0x%08x, stato 0x%08x -> 0x%08x in %d ms: %s", on ? "acceso" : "spento",
	        (unsigned)r, (unsigned)v, now, ms, ok ? "fatto" : "non confermato");
	return ok ? DWWIFI_DONE : DWWIFI_UNCONFIRMED;
}
