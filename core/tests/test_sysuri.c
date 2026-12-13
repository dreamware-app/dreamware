/* SPDX-License-Identifier: AGPL-3.0-or-later
 * Pagine delle Impostazioni di Sony (comando di prova impuri): passano solo i suffissi fatti di
 * minuscole, cifre, ':' e '_', senza parole vietate e fra le pagine dell'elenco (dw/sysuri.h). */
#include "dw/sysuri.h"
#include "dwtest.h"

static dw_settings_uri_result try_uri(const char *suffix, char *out, size_t cap)
{
	memset(out, 'x', cap);
	return dw_settings_uri(suffix, out, cap);
}

TEST(test_settings_uri)
{
	char out[96];
	/* pagina principale: suffisso vuoto o mancante */
	CHECK(try_uri("", out, sizeof(out)) == DW_SETTINGS_URI_OK);
	CHECK_STR(out, "settings_dlg:");
	CHECK(try_uri(NULL, out, sizeof(out)) == DW_SETTINGS_URI_OK);
	CHECK_STR(out, "settings_dlg:");
	/* le pagine dell'elenco (provate sulla PSVITA il 2026-12-10) */
	CHECK(try_uri("wifi", out, sizeof(out)) == DW_SETTINGS_URI_OK);
	CHECK_STR(out, "settings_dlg:wifi");
	CHECK(try_uri("network", out, sizeof(out)) == DW_SETTINGS_URI_OK);
	CHECK_STR(out, "settings_dlg:network");
	CHECK(try_uri("wifi::manual", out, sizeof(out)) == DW_SETTINGS_URI_OK);
	CHECK_STR(out, "settings_dlg:wifi::manual");
	CHECK(try_uri("wifi::wps", out, sizeof(out)) == DW_SETTINGS_URI_OK);
	CHECK_STR(out, "settings_dlg:wifi::wps");
	/* i dieci nomi ipotizzati per l'elenco delle reti (provati sulla PSVITA il 2026-12-10: tutti
	 * aprono la pagina principale; restano nell'elenco del comando di prova impuri) */
	static const char *const net_list[] = {
		"wifi::wifi_settings", "network_settings", "network_settings::wifi_settings", "wifi::",
		"network::wifi_settings", "wifi::access_points", "network::network_settings", "wifi::top",
		"wifi::main", "wifi::list",
	};
	CHECK(DW_ARRAY_LEN(net_list) == 10);
	for (size_t i = 0; i < DW_ARRAY_LEN(net_list); i++) {
		char want[96];
		snprintf(want, sizeof(want), "settings_dlg:%s", net_list[i]);
		CHECK(try_uri(net_list[i], out, sizeof(out)) == DW_SETTINGS_URI_OK);
		CHECK_STR(out, want);
	}
	/* il più lungo sta giusto in un buffer da "settings_dlg:" + 31 caratteri + fine */
	char fit31[sizeof(DW_SETTINGS_URI_PREFIX) + 31];
	CHECK(try_uri("network_settings::wifi_settings", fit31, sizeof(fit31)) == DW_SETTINGS_URI_OK);
	CHECK_STR(fit31, "settings_dlg:network_settings::wifi_settings");
	CHECK(try_uri("network_settings::wifi_settings", fit31, sizeof(fit31) - 1) == DW_SETTINGS_URI_TOO_LONG);

	/* caratteri e parole a posto ma fuori dall'elenco: non si aprono (una pagina distruttiva dal nome
	 * nuovo non passa). Il confronto è esatto: niente prefissi, aggiunte o maiuscole; nemmeno i
	 * nomi vicini a quelli dell'elenco */
	static const char *const not_listed[] = {
		"custom_themes", "a1:b_2", "system", "network::wifi", "wifi:", "wifi:::", "wifii", "wif",
		"wifi::manual_", "wifi::wps2", "_wifi", "net_work", "wifi::lists", "wifi::list:", "wifi::wifi_setting",
		"network_setting", "network_settings::", "network_settings:wifi_settings", "wifi::access_point",
		"network::network", "wifi::top_", "wifi::main::list", "wifi_settings", "settings", "network_settings_",
	};
	for (size_t i = 0; i < DW_ARRAY_LEN(not_listed); i++) {
		CHECK(try_uri(not_listed[i], out, sizeof(out)) == DW_SETTINGS_URI_NOT_LISTED);
		CHECK_STR(out, "");
	}

	/* pericolosi: formattano, inizializzano, ripristinano, aggiornano o mandano in crash. out resta
	 * vuoto. Le parole vietate contano prima dell'elenco: proteggono anche se un giorno ci finisce un
	 * nome sbagliato */
	static const char *const bad_words[] = {
		"reset::format_mc_for_promote", "debug::crash_test", "reset", "debug", "format", "wifi::reset",
		"x_format_y", "init", "initialize", "sysupdate", "update", "erase", "delete", "re_set", "de:bug",
		"for_mat", "up:da_te", "r_e_s_e_t", "wifi::de_lete", "restore", "system::restore", "re_store",
		"factory", "factory_settings", "fac:tory", "wipe", "wi_pe", "wifi::wipe",
		/* i nomi nuovi dell'elenco con una parola vietata attaccata: vince sempre il divieto */
		"network_settings::reset", "wifi::wifi_settings_init", "wifi::list::delete", "network::network_settings_format",
		"wifi::top::update", "wifi::access_points::erase",
	};
	for (size_t i = 0; i < DW_ARRAY_LEN(bad_words); i++) {
		CHECK(try_uri(bad_words[i], out, sizeof(out)) == DW_SETTINGS_URI_FORBIDDEN);
		CHECK_STR(out, "");
	}

	/* caratteri fuori da a-z 0-9 : _ (anche le maiuscole: "RESET" non passa comunque) */
	static const char *const bad_chars[] = {
		"Wifi", "RESET", "wifi ", " wifi", "wi-fi", "wifi/x", "../app", "wifi?a=1", "wifi\n", "wifi;reset",
		"wifi.manual", "wif\xC3\xAC", "%72eset",
	};
	for (size_t i = 0; i < DW_ARRAY_LEN(bad_chars); i++) {
		CHECK(try_uri(bad_chars[i], out, sizeof(out)) == DW_SETTINGS_URI_BAD_CHAR);
		CHECK_STR(out, "");
	}

	/* lunghezza: al più DW_SETTINGS_SUFFIX_MAX caratteri (controllata per prima: 48 passano e poi non
	 * sono nell'elenco), e deve stare in out */
	char longs[DW_SETTINGS_SUFFIX_MAX + 2];
	memset(longs, 'a', sizeof(longs) - 1);
	longs[sizeof(longs) - 1] = '\0';
	CHECK(try_uri(longs, out, sizeof(out)) == DW_SETTINGS_URI_TOO_LONG);
	CHECK_STR(out, "");
	longs[DW_SETTINGS_SUFFIX_MAX] = '\0';
	CHECK(try_uri(longs, out, sizeof(out)) == DW_SETTINGS_URI_NOT_LISTED);
	CHECK_STR(out, "");
	char small[sizeof(DW_SETTINGS_URI_PREFIX) + 3]; /* "settings_dlg:" + 3 caratteri + fine */
	CHECK(try_uri("wifi", small, sizeof(small)) == DW_SETTINGS_URI_TOO_LONG);
	CHECK_STR(small, "");
	char fit[sizeof(DW_SETTINGS_URI_PREFIX) + 4]; /* "settings_dlg:wifi" e la fine, giusti */
	CHECK(try_uri("wifi", fit, sizeof(fit)) == DW_SETTINGS_URI_OK);
	CHECK_STR(fit, "settings_dlg:wifi");
	CHECK(dw_settings_uri("wifi", NULL, 0) == DW_SETTINGS_URI_TOO_LONG);
	CHECK(dw_settings_uri("reset", NULL, 0) == DW_SETTINGS_URI_FORBIDDEN);
	CHECK(dw_settings_uri("system", NULL, 0) == DW_SETTINGS_URI_NOT_LISTED);

	/* testi del registro */
	CHECK(strcmp(dw_settings_uri_result_str(DW_SETTINGS_URI_OK), "valido") == 0);
	CHECK(strstr(dw_settings_uri_result_str(DW_SETTINGS_URI_FORBIDDEN), "reset") != NULL);
	CHECK(strstr(dw_settings_uri_result_str(DW_SETTINGS_URI_FORBIDDEN), "restore") != NULL);
	CHECK(strstr(dw_settings_uri_result_str(DW_SETTINGS_URI_NOT_LISTED), "wifi::wps") != NULL);
	CHECK(strstr(dw_settings_uri_result_str(DW_SETTINGS_URI_NOT_LISTED), "sysuri.c") != NULL);
	CHECK(strstr(dw_settings_uri_result_str(DW_SETTINGS_URI_BAD_CHAR), "minuscole") != NULL);
	CHECK(strcmp(dw_settings_uri_result_str(DW_SETTINGS_URI_TOO_LONG), "troppo lungo") == 0);
}
