/* SPDX-License-Identifier: AGPL-3.0-or-later
 * Dreamware — condizioni dello scaricamento degli aggiornamenti OTA (vedi ota_condizioni.h): letture
 * della console, regola del core.
 */
#include "ota_condizioni.h"

#include "dw/log.h"

#include <psp2/io/devctl.h>
#include <psp2/net/netctl.h>
#include <psp2/power.h>

#include <stdio.h>
#include <string.h>

#define MIB (1024u * 1024u)

/* MB arrotondati per eccesso (lo spazio che serve non si mostra mai più piccolo) */
static unsigned long long mb_su(uint64_t b)
{
	return (unsigned long long)(b / MIB + (b % MIB ? 1 : 0));
}

void dwo_batteria_leggi(dw_ota_condizioni *c)
{
	int pct = scePowerGetBatteryLifePercent();
	c->batteria = pct >= 0 && pct <= 100 ? pct : -1;
	c->alimentatore = scePowerIsPowerOnline() != 0 || scePowerIsBatteryCharging() != 0;
}

dw_ota_condizioni_esito dwo_condizioni_controlla(uint64_t pacchetto, dw_ota_condizioni *c, const char *chi)
{
	dw_ota_condizioni l;
	if (!c)
		c = &l;
	memset(c, 0, sizeof(*c));
	c->pacchetto = pacchetto;
	int st = -1;
	c->wifi = sceNetCtlInetGetState(&st) >= 0 && st == SCE_NETCTL_STATE_CONNECTED;
	dwo_batteria_leggi(c);
	SceIoDevInfo info;
	memset(&info, 0, sizeof(info));
	int rd = sceIoDevctl("ux0:", 0x3001, NULL, 0, &info, sizeof(info)); /* spazio di ux0 (come VitaShell) */
	c->libero = rd >= 0 && (int64_t)info.free_size >= 0 ? (int64_t)info.free_size : -1;
	dw_ota_condizioni_esito e = dw_ota_condizioni_valuta(c);
	if (chi) {
		char bat[24], lib[32];
		if (c->batteria >= 0)
			snprintf(bat, sizeof(bat), "%d%%", c->batteria);
		else
			snprintf(bat, sizeof(bat), "non letta");
		if (c->libero >= 0)
			snprintf(lib, sizeof(lib), "%llu MB", (unsigned long long)((uint64_t)c->libero / MIB));
		else
			snprintf(lib, sizeof(lib), "non letto (0x%08x)", (unsigned)rd);
		DW_LOGI("ota: condizioni (%s): Wi-Fi collegato %s (stato %d); batteria %s, caricatore %s: %s; spazio "
		        "libero su ux0 %s, ne servono %llu MB (%s): %s; %s",
		        chi, e.wifi ? "sì" : "NO", st, bat, c->alimentatore ? "sì" : "no",
		        e.batteria ? "va bene" : "NO (serve almeno il 50% o il caricatore)", lib,
		        mb_su(e.spazio_richiesto),
		        pacchetto ? "3 volte il pacchetto, almeno 32 MB" : "pacchetto non ancora noto: il minimo di 32 MB",
		        e.spazio ? "va bene" : "NO", e.tutte ? "tutte a posto" : "NON tutte a posto");
	}
	return e;
}
