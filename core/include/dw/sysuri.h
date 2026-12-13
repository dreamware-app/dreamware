/* SPDX-License-Identifier: AGPL-3.0-or-later
 * Dreamware — pagine delle Impostazioni di Sony aperte con un URI "settings_dlg:..." (comando
 * di prova impuri; la voce Impostazioni della PSVITA apre la pagina principale, senza
 * suffisso): il controllo del suffisso prima di passarlo al sistema.
 *
 * Gli URI delle pagine non sono documentati e alcuni sono pericolosi: le fonti pubbliche
 * citano "settings_dlg:reset::format_mc_for_promote" (formatta subito la memory card) e
 * "settings_dlg:debug::crash_test" (manda in crash il sistema); un aggiornamento del sistema
 * toglierebbe Ensō. Si accettano solo minuscole, cifre, ':' e '_', al più
 * DW_SETTINGS_SUFFIX_MAX caratteri, mai un suffisso che contiene, anche tolti ':' e '_', una
 * delle parole vietate (reset, debug, format, init, update, erase, delete, restore, factory,
 * wipe) e, per ultimo, solo le pagine dell'elenco in sysuri.c: la principale ("") e quelle
 * provate per l'elenco delle reti Wi-Fi ("wifi", "network", "wifi::manual", "wifi::wps" e dieci
 * nomi ipotizzati, da "wifi::wifi_settings" a "wifi::list"; nessuna apre l'elenco delle reti,
 * prova del 2026-12-10, e la voce PSVITA > Wi-Fi è stata tolta). Così non passa nemmeno una
 * pagina distruttiva con un nome che nessuna parola vietata copre. Per provarne un'altra si
 * aggiunge all'elenco in sysuri.c: i controlli di prima valgono anche per l'elenco.
 */
#ifndef DW_SYSURI_H
#define DW_SYSURI_H

#include "dw/common.h"

#ifdef __cplusplus
extern "C" {
#endif

#define DW_SETTINGS_URI_PREFIX "settings_dlg:" /* da solo: la pagina principale */
#define DW_SETTINGS_SUFFIX_MAX 48

typedef enum {
	DW_SETTINGS_URI_OK = 0,
	DW_SETTINGS_URI_TOO_LONG,  /* oltre DW_SETTINGS_SUFFIX_MAX, o non sta in out */
	DW_SETTINGS_URI_BAD_CHAR,  /* caratteri fuori da a-z 0-9 : _ */
	DW_SETTINGS_URI_FORBIDDEN, /* contiene una parola vietata */
	DW_SETTINGS_URI_NOT_LISTED, /* non è fra le pagine dell'elenco */
} dw_settings_uri_result;

/* Controlla suffix (NULL o "" = pagina principale) e, se va bene, scrive in out
 * "settings_dlg:" + suffix. Con un errore out resta vuoto. */
dw_settings_uri_result dw_settings_uri(const char *suffix, char *out, size_t cap);
/* L'esito in poche parole, per il registro. */
const char *dw_settings_uri_result_str(dw_settings_uri_result r);

#ifdef __cplusplus
}
#endif

#endif /* DW_SYSURI_H */
