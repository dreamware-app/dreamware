/* SPDX-License-Identifier: AGPL-3.0-or-later
 * Guardia dei percorsi di Dreamware Aggiornamento (vita/aggiorna/ag_percorsi.h): l'elenco chiuso dei file che il
 * percorso vero legge e cancella con gli aiuti ag_* di main.c, uguale nelle due build. La guardia dell'installazione
 * (ota_percorsi.h) è in test_ota_percorsi.c, quella delle prove (ota_seconda_*) in test_otaprova.c. */
#include "dwtest.h"

#include "ag_percorsi.h"
#include "ota_percorsi.h"
#include "otaprova_guardia.h"
#include "otaprova_tappa4.h"

#include <string.h>

#define D DW_OTA_DIR
#define A1 "ux0:app/DRMW00001"
#define A2 "ux0:app/DRMW00002"
#define RIPRISTINA "ux0:data/dreamware-ota/ripristina.richiesta"
#define IN_CORSO "ux0:data/dreamware-ota/aggiornamento.in_corso"

TEST(test_ag_percorsi_elenco)
{
	/* percorso per esteso: se uno dei nomi cambia, qui si vede */
	static const struct {
		const char *p;
		bool legge, cancella;
	} P[] = {
		{RIPRISTINA, true, true},           /* richiesta di dwboot: letta e tolta */
		{IN_CORSO, false, true},            /* il segno: solo tolto */
		{A1 "/versione.txt", true, false},  /* menu di emergenza */
		{A2 "/versione.txt", true, false},  /* la propria versione */
		{D "/lingua.txt", true, false},     /* la lingua scelta nel menu di Dreamware */
		{"ux0:data/dreamware/settings.txt", false, false},
	};
	for (size_t i = 0; i < sizeof(P) / sizeof(P[0]); i++) {
		CHECK(ag_lettura_ok(P[i].p) == P[i].legge);
		CHECK(ag_rimozione_ok(P[i].p) == P[i].cancella);
	}
	CHECK(strcmp(DW_OTA_RIPRISTINA, RIPRISTINA) == 0);
	CHECK(strcmp(DW_OTA_IN_CORSO, IN_CORSO) == 0);
	CHECK(strcmp(AG_VERSIONE_DREAMWARE, A1 "/versione.txt") == 0);
	CHECK(strcmp(AG_VERSIONE_PROPRIA, A2 "/versione.txt") == 0);
	CHECK(strcmp(AG_LINGUA, DW_OI_LINGUA) == 0); /* lo stesso file che scrive il client */
}

TEST(test_ag_percorsi_vietati)
{
	static const char *const NO[] = {
		/* file che tocca solo ota_installa_vita.c, con la sua guardia */
		DW_OI_GIORNALE, DW_OI_RICHIESTA, DW_OI_ELENCO, DW_OI_LOG, DW_OI_LOG_1, DW_OTA_PRONTO, DW_OTA_SERIE_VISTA,
		DW_OTA_REVOCATE, DW_OTA_SCARICO_MANIFESTO, DW_OTA_SCARICO_FIRMA, D "/scarico/dreamware/eboot.bin",
		D "/precedente/dreamware/eboot.bin", A1 "/eboot.bin", A2 "/eboot.bin", A1 "/dwps.skprx", A1 "/dwboot.suprx",
		A1 "/sce_sys/param.sfo",
		/* il segno della versione in prova: lo tiene il client */
		DW_OTA_IN_PROVA,
		/* dati veri di Dreamware e plugin */
		"ux0:data/dreamware/psn-token.dat", "ux0:data/dreamware/psn-token.dat.tmp", "ux0:data/dreamware/account.txt",
		"ux0:data/dreamware/settings.txt", "ux0:data/dreamware/console.dwreg", "ux0:data/dreamware/autoboot.on",
		"ux0:data/dreamware/autoboot.skip", "ux0:data/dreamware/boot_fail", "ux0:data/dreamware/dwboot.log",
		"ur0:tai/config.txt", "ux0:tai/config.txt",
		/* altre forme e vicini dei percorsi buoni */
		"ux0:/data/dreamware-ota/aggiornamento.in_corso", "ux0:data//dreamware-ota/aggiornamento.in_corso",
		"ux0:data/dreamware-ota/aggiornamento.in_corso.tmp", "ux0:data/dreamware-ota/aggiornamento.in_corso/",
		"ux0:data/dreamware-ota/AGGIORNAMENTO.IN_CORSO", "ux0:data/dreamware-ota/ripristina.richiesta.tmp",
		"ux0:data/dreamware-ota/../dreamware/psn-token.dat", " ux0:data/dreamware-ota/ripristina.richiesta",
		"ux0:/app/DRMW00001/versione.txt", "app0:versione.txt", A1 "/versione.txt.new", A1 "/VERSIONE.TXT",
		A1 "//versione.txt", A2 "/versione.txt.tmp", "ux0:app/DRMWPROBE/versione.txt", "ux0:data/dreamware/versione.txt",
		A1, A2, D, D "/", "ux0:data", "ux0:", "", NULL,
	};
	for (size_t i = 0; i < sizeof(NO) / sizeof(NO[0]); i++) {
		if (ag_lettura_ok(NO[i]) || ag_rimozione_ok(NO[i]))
			fprintf(stderr, "  ammesso: \"%s\"\n", NO[i] ? NO[i] : "(NULL)");
		CHECK(!ag_lettura_ok(NO[i]) && !ag_rimozione_ok(NO[i]));
	}
}

/* Il percorso vero non ammette nessun file della cartella di prova, e le prove non allargano quello vero: i loro percorsi
 * in più (agg_percorso_ok di prove.c) sono un altro elenco. */
TEST(test_ag_percorsi_prove)
{
	static const char *const PROVA[] = {
		OTA_SECONDA_RICHIESTA, OTA_SECONDA_ESITO, OTA_SECONDA_EVENTI, OTA_SECONDA_LANCIO, OTA_SECONDA_DWBOOT,
		OTA_CRASH_CONTATORE, OTA_CRASH_REGISTRO, OTA_SPOSTA_NEW, OTA_APP_NEW, OTA_APP_DAT, OT4_INSTALLA_OPZIONI,
		OT4_GUASTO, OT4_AGG_GUASTO, OT4_M1_NEW, OT4_M1_LICENZE, OT4_M1_DIR, OT4_M1_DENTRO, OT4_M2_NEW,
		OTA_DIR "/otaprova_menu.rgba", OTA_DIR,
	};
	for (size_t i = 0; i < sizeof(PROVA) / sizeof(PROVA[0]); i++)
		CHECK(!ag_lettura_ok(PROVA[i]) && !ag_rimozione_ok(PROVA[i]));
	/* i versione.txt veri le prove non li toccano */
	CHECK(!ota_seconda_read_ok(AG_VERSIONE_DREAMWARE) && !ota_seconda_write_ok(AG_VERSIONE_DREAMWARE));
	CHECK(!ota_seconda_read_ok(AG_VERSIONE_PROPRIA) && !ota_seconda_write_ok(AG_VERSIONE_PROPRIA));
	/* la guardia dell'installazione resta un'altra cosa: i versione.txt si installano, il segno lo toglie anche lei */
	CHECK(dw_oi_rimozione_ok(DW_OI_AGGIORNA, DW_OTA_IN_CORSO));
}

/* La lettura delle righe "chiave=valore", senza le intestazioni delle prove, dà le stesse risposte di quella di prima */
TEST(test_ag_percorsi_righe)
{
	static const char *const T[] = {
		"dwboot\ns=123\n", "dwboot\r\ns=123\r\n", "s=0\n", "s=0x7b\n", "s=", "s=\n", "s= 45\n", "s=abc\n", "s=12abc\n",
		"dwboot\n", "", "ss=5\ns=6\n", "xs=5\n", " s=5\n", "s=1\ns=2\n", "s\n=3\n", "s=\ns=4\n", "s=-1\n",
		"s=99999999999999999999999\n", "s=1234567890123456789012345678901234567890\n", "versione=0.2\nserie=3\n",
		"serie=3\nversione=1.10\r\n", "versione", "versione=", "versione=\nversione=2\n", "\n\ns=7",
		"versione=aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa\n",
	};
	for (size_t i = 0; i < sizeof(T) / sizeof(T[0]); i++) {
		uint64_t a = 111, b = 111;
		bool ra = ag_ripristina_secondi(T[i], &a), rb = ota_kv_u64(T[i], "s", &b);
		CHECK(ra == rb && a == b);
		for (size_t cap = 1; cap <= 32; cap += 31) {
			char u[32] = "?", v[32] = "?";
			bool ru = ag_riga(T[i], "versione", u, cap), rv = ota_kv_str(T[i], "versione", v, cap);
			CHECK(ru == rv && strcmp(u, v) == 0);
		}
	}
	uint64_t s = 5;
	char v[8] = "?";
	CHECK(ag_ripristina_secondi("dwboot\ns=321\n", &s) && s == 321);
	CHECK(!ag_ripristina_secondi(NULL, &s) && s == 321);
	CHECK(!ag_riga(NULL, "s", v, sizeof(v)) && !ag_riga("s=1\n", "s", v, 0) && strcmp(v, "?") == 0);
}
