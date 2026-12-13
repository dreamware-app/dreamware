/* SPDX-License-Identifier: AGPL-3.0-or-later
 * Pagine delle Impostazioni di Sony: controllo del suffisso dell'URI (dw/sysuri.h). */
#include "dw/sysuri.h"

#include <stdio.h>
#include <string.h>

/* pagine che formattano, inizializzano, ripristinano, aggiornano il sistema o lo mandano in crash */
static const char *const k_forbidden[] = {"reset", "debug", "format", "init", "update",
                                          "erase", "delete", "restore", "factory", "wipe"};

/* le sole pagine che si aprono: la principale e quelle provate per l'elenco delle reti Wi-Fi
 * (comando impuri). Per provarne un'altra si aggiunge qui; le parole vietate valgono anche per
 * queste. Le dieci dopo "wifi::wps" erano ipotesi (nessuna fonte pubblica nomina l'elenco), dallo
 * schema dei nomi delle Impostazioni (system_settings.xml di HENkaku: link con id
 * "network_settings", liste radice con lo stesso id del link). Provate tutte sulla PSVITA (3.65,
 * 2026-12-10, con l'utente): "wifi", "network" e le dieci aprono la pagina principale (codice 0),
 * "wifi::manual" il modulo manuale, "wifi::wps" il WPS; l'elenco delle reti non si apre con
 * nessuna, quindi la voce PSVITA > Wi-Fi è stata tolta (resta Impostazioni della PSVITA). */
static const char *const k_probe_pages[] = {
	"",
	"wifi",
	"network",
	"wifi::manual",
	"wifi::wps",
	"wifi::wifi_settings",
	"network_settings",
	"network_settings::wifi_settings",
	"wifi::",
	"network::wifi_settings",
	"wifi::access_points",
	"network::network_settings",
	"wifi::top",
	"wifi::main",
	"wifi::list",
};

dw_settings_uri_result dw_settings_uri(const char *suffix, char *out, size_t cap)
{
	if (out && cap)
		out[0] = '\0';
	if (!suffix)
		suffix = "";
	size_t n = strlen(suffix);
	if (n > DW_SETTINGS_SUFFIX_MAX)
		return DW_SETTINGS_URI_TOO_LONG;
	/* parole vietate cercate anche senza i separatori: "re_set" o "de:bug" non passano */
	char squeezed[DW_SETTINGS_SUFFIX_MAX + 1];
	size_t k = 0;
	for (size_t i = 0; i < n; i++) {
		char c = suffix[i];
		bool ok = (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == ':' || c == '_';
		if (!ok)
			return DW_SETTINGS_URI_BAD_CHAR;
		if (c != ':' && c != '_')
			squeezed[k++] = c;
	}
	squeezed[k] = '\0';
	for (size_t i = 0; i < DW_ARRAY_LEN(k_forbidden); i++)
		if (strstr(squeezed, k_forbidden[i]))
			return DW_SETTINGS_URI_FORBIDDEN;
	bool listed = false;
	for (size_t i = 0; i < DW_ARRAY_LEN(k_probe_pages); i++)
		listed = listed || strcmp(suffix, k_probe_pages[i]) == 0;
	if (!listed)
		return DW_SETTINGS_URI_NOT_LISTED;
	if (!out || cap < sizeof(DW_SETTINGS_URI_PREFIX) + n)
		return DW_SETTINGS_URI_TOO_LONG;
	snprintf(out, cap, "%s%s", DW_SETTINGS_URI_PREFIX, suffix);
	return DW_SETTINGS_URI_OK;
}

const char *dw_settings_uri_result_str(dw_settings_uri_result r)
{
	switch (r) {
	case DW_SETTINGS_URI_OK:
		return "valido";
	case DW_SETTINGS_URI_TOO_LONG:
		return "troppo lungo";
	case DW_SETTINGS_URI_BAD_CHAR:
		return "solo minuscole, cifre, ':' e '_'";
	case DW_SETTINGS_URI_FORBIDDEN:
		return "contiene una parola vietata (reset, debug, format, init, update, erase, delete, restore, factory, "
		       "wipe)";
	case DW_SETTINGS_URI_NOT_LISTED:
		return "non è fra le pagine dell'elenco (elenco chiuso in core/src/sysuri.c: nessun suffisso, wifi, "
		       "network, wifi::manual, wifi::wps e dieci nomi già provati per l'elenco delle reti)";
	}
	return "?";
}
