/* SPDX-License-Identifier: AGPL-3.0-or-later
 * La rete ha una pagina di accesso? Le risposte vere e quelle strane (dw/portale.h). Nessuna rete. */
#include "dw/portale.h"
#include "dwtest.h"

static dw_prt_risposta g(const char *t) { return dw_prt_leggi(DW_PRT_GITHUB, t, strlen(t)); }
static dw_prt_risposta n(const char *t) { return dw_prt_leggi(DW_PRT_GOOGLE, t, strlen(t)); }

TEST(test_portale)
{
	/* le risposte vere, lette dal PC il 2026-12-13 */
	CHECK(g("HTTP/1.1 301 Moved Permanently\r\nContent-Length: 0\r\nLocation: https://github.com/\r\n\r\n") == DW_PRT_PULITA);
	CHECK(n("HTTP/1.1 204 No Content\r\nContent-Length: 0\r\nCross-Origin-Resource-Policy: cross-origin\r\n\r\n") == DW_PRT_PULITA);

	/* rimando alla pagina di accesso: assoluto, relativo, in HTTPS, o un altro sito che somiglia a quello vero */
	static const char *const RIMANDI[] = {"http://10.0.0.1/login", "/login.html", "https://wifi.hotel.example/?mac=00:11", "https://github.com.example/",
	                                      "http://github.com/", "https://example/github.com/"};
	for (size_t i = 0; i < sizeof(RIMANDI) / sizeof(RIMANDI[0]); i++) {
		char t[256];
		for (int c = 0; c < 5; c++) {
			static const int CODICI[] = {301, 302, 303, 307, 308};
			snprintf(t, sizeof(t), "HTTP/1.0 %d X\r\nLocation: %s\r\n\r\n", CODICI[c], RIMANDI[i]);
			CHECK(g(t) == DW_PRT_ACCESSO && n(t) == DW_PRT_ACCESSO);
		}
	}
	/* pagina data al posto della risposta, con e senza lunghezza; 511 */
	CHECK(n("HTTP/1.1 200 OK\r\nContent-Type: text/html\r\n\r\n<html>accesso") == DW_PRT_ACCESSO);
	CHECK(g("HTTP/1.1 200 OK\nContent-Length: 900\n\n<!DOCTYPE html>") == DW_PRT_ACCESSO);
	CHECK(n("HTTP/1.1 511 Network Authentication Required\r\n\r\n") == DW_PRT_ACCESSO);

	/* non dicono niente: vuote, errori, filtri, tagliate, non HTTP */
	CHECK(n("") == DW_PRT_MUTA && g("") == DW_PRT_MUTA);
	CHECK(n("HTTP/1.1 200 OK\r\nContent-Length: 0\r\n\r\n") == DW_PRT_MUTA);
	CHECK(n("HTTP/1.1 200 OK\r\n\r\nok\r\n") == DW_PRT_MUTA);
	CHECK(n("HTTP/1.1 403 Forbidden\r\n\r\nAccess Denied") == DW_PRT_MUTA);
	CHECK(g("HTTP/1.1 503 Service Unavailable\r\n\r\npagina") == DW_PRT_MUTA);
	CHECK(g("HTTP/1.1 204 No Content\r\n\r\n") == DW_PRT_MUTA); /* GitHub non risponde così */
	CHECK(g("HTTP/1.1 302 Found\r\nLocation: http://10.0.0.1/lo") == DW_PRT_MUTA); /* intestazione a metà */
	CHECK(g("SSH-2.0-OpenSSH\r\n\r\n") == DW_PRT_MUTA);
	CHECK(dw_prt_leggi(DW_PRT_GITHUB, "\0\0\0\0\0\0\0\0", 8) == DW_PRT_MUTA);

	/* un rimando più lungo di ogni indirizzo sensato: è comunque un rimando altrove */
	static char lungo[6000];
	int k = snprintf(lungo, sizeof(lungo), "HTTP/1.1 302 Found\r\nLocation: http://10.0.0.1/?x=");
	memset(lungo + k, 'a', 4000);
	memcpy(lungo + k + 4000, "\r\n\r\n", 5);
	CHECK(g(lungo) == DW_PRT_ACCESSO);

	/* le due insieme: una risposta vera basta a non dare allarmi */
	CHECK(dw_prt_chiede_accesso(DW_PRT_ACCESSO, DW_PRT_ACCESSO));
	CHECK(dw_prt_chiede_accesso(DW_PRT_ACCESSO, DW_PRT_MUTA) && dw_prt_chiede_accesso(DW_PRT_MUTA, DW_PRT_ACCESSO));
	CHECK(!dw_prt_chiede_accesso(DW_PRT_ACCESSO, DW_PRT_PULITA) && !dw_prt_chiede_accesso(DW_PRT_PULITA, DW_PRT_ACCESSO));
	CHECK(!dw_prt_chiede_accesso(DW_PRT_MUTA, DW_PRT_MUTA) && !dw_prt_chiede_accesso(DW_PRT_PULITA, DW_PRT_PULITA));
	CHECK(!dw_prt_chiede_accesso(DW_PRT_MUTA, DW_PRT_PULITA));
}
