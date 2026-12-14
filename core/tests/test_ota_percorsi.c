/* SPDX-License-Identifier: AGPL-3.0-or-later
 * Aggiornamenti OTA, tappe 4 e 5: guardia dei percorsi del codice vero (vita/common/ota_percorsi.h), registro di
 * dwboot letto dal client (dw_oi_dwboot_stato) e le righe che deve trovare in plugins/dwboot/main.c, guardia dei
 * file di sviluppo (vita/otaprova/otaprova_tappa4.h). Piani: piano_tappa4.md, 12 e 17.2, e piano_tappa5.md, 13. */
#include "dwtest.h"
#include "dwboot_ota.h"

#include "ota_percorsi.h"
#include "otaprova_guardia.h"
#include "otaprova_tappa4.h"

#include <stdlib.h>
#include <string.h>

#define D DW_OTA_DIR
#define A1 "ux0:app/DRMW00001"
#define A2 "ux0:app/DRMW00002"

/* permessi: w scrittura, s sorgente di una rinomina, d rimozione, r lettura */
static void permessi(dw_oi_chi chi, dw_ota_canale canale, const char *p, const char *attesi)
{
	char t[5];
	size_t n = 0;
	if (dw_oi_scrittura_ok_c(chi, canale, p))
		t[n++] = 'w';
	if (dw_oi_sorgente_ok_c(chi, canale, p))
		t[n++] = 's';
	if (dw_oi_rimozione_ok_c(chi, canale, p))
		t[n++] = 'd';
	if (dw_oi_lettura_ok_c(chi, canale, p))
		t[n++] = 'r';
	t[n] = '\0';
	if (strcmp(t, attesi) != 0)
		fprintf(stderr, "  %s, %s: \"%s\", atteso \"%s\"\n", chi == DW_OI_CLIENT ? "client" : "DRMW00002", p, t, attesi);
	CHECK(strcmp(t, attesi) == 0);
}

TEST(test_oi_guardia)
{
	/* percorso, client, DRMW00002 (canale prova) */
	static const struct {
		const char *p, *client, *agg;
	} P[] = {
		/* file delle due app: ognuna scrive solo nell'altra */
		{A1 "/eboot.bin", "r", "wsdr"},
		{A1 "/versione.txt", "r", "wsdr"},
		{A1 "/licenses/THIRD_PARTY.md", "r", "wsdr"},
		{A1 "/certs/psn-ca.pem", "r", "wsdr"},
		{A1 "/fonts/IBMPlexSans.ttf", "r", "wsdr"},
		{A1 "/otaprova.self", "r", "wsdr"},
		{A1 "/dwps.skprx", "r", "wsdr"}, /* i plugin sono file come gli altri: il client ne legge l'impronta */
		{A1 "/dwboot.suprx", "r", "wsdr"},
		{A1 "/dwps.skprx.part", "", "wsdr"},
		{A1 "/eboot.bin.part", "", "wsdr"},
		{A2 "/eboot.bin", "wsdr", "r"},
		{A2 "/versione.txt", "wsdr", "r"},
		{A2 "/licenses/LICENSE-Dreamware.txt", "wsdr", "r"},
		{A2 "/eboot.bin.part", "wsdr", ""},
		{A2 "/dwboot.suprx", "", ""}, /* non è nell'elenco di DRMW00002 */
		{A2 "/dwps.skprx", "", ""},
		{"ux0:tai/dwps.skprx", "", ""},
		{"ur0:tai/dwboot.suprx", "", ""},
		/* scarico/ */
		{D "/scarico/dreamware/eboot.bin", "dr", "sr"},
		{D "/scarico/dreamware/eboot.bin.part", "wsdr", "r"}, /* ci arrivano i byte, poi prende il nome vero */
		{D "/scarico/dreamware/eboot.bin.part.part", "", ""},
		{D "/scarico/dreamware/licenses/A.txt.part", "wsdr", "sr"},
		{D "/scarico/dreamware/licenses/a.part", "wsdr", "sr"}, /* nome ammesso anche così: di certo è il .part di "a" */
		{D "/scarico/dreamware/otaprova.self.part", "wsdr", "r"},
		{D "/scarico/aggiorna/eboot.bin", "sdr", "r"},
		{D "/scarico/aggiorna/eboot.bin.part", "wsdr", "r"},
		{D "/scarico/aggiorna/dwps.skprx.part", "", ""}, /* non è nell'elenco di DRMW00002 */
		{D "/scarico/manifest.txt", "wdr", "r"},
		{D "/scarico/manifest.txt.tmp", "wdr", "r"},
		{D "/scarico/manifest.sig", "wdr", "r"},
		{D "/scarico/manifest.sig.tmp", "wdr", "r"},
		{D "/scarico/manifest.sig.part", "", ""},
		{D "/scarico/pronto.txt", "wdr", "r"},
		{D "/scarico/pronto.txt.tmp", "wdr", "r"},
		{D "/scarico/eboot.bin.part", "", ""},
		{D "/scarico/dreamware/.part", "", ""},
		{D "/scarico/dreamware/licenses/../eboot.bin.part", "", ""},
		{D "/scarico/dreamware/dwps.skprx", "dr", "sr"},
		{D "/scarico/dreamware/dwboot.suprx", "dr", "sr"},
		{D "/scarico/altro.txt", "", ""},
		/* copie */
		{D "/precedente/dreamware/eboot.bin", "wdr", "sr"},
		{D "/precedente/dreamware/dwps.skprx", "wdr", "sr"},
		{D "/precedente/dreamware/dwboot.suprx", "wdr", "sr"},
		{D "/precedente/aggiorna/licenses/A.txt", "wsdr", "r"},
		{D "/precedente/dreamware/eboot.bin.part", "", ""},
		{D "/precedente/elenco.txt", "wdr", "r"},
		{D "/precedente.nuova/dreamware/eboot.bin", "wsdr", ""},
		{D "/precedente.nuova/dreamware/fonts/A.ttf.part", "wsdr", ""},
		{D "/precedente.nuova/elenco.txt", "wsdr", ""},
		/* stato e segni */
		{D "/giornale.txt", "wdr", "wdr"},
		{D "/giornale.txt.tmp", "wsdr", "wsdr"},
		{D "/richiesta.txt", "wdr", "dr"},
		{D "/richiesta.txt.tmp", "wsdr", "dr"},
		{D "/versione.in_prova", "dr", "wdr"},
		{D "/versione.in_prova.tmp", "dr", "wsdr"},
		{D "/aggiornamento.in_corso", "wdr", "dr"},
		{D "/ripristina.richiesta", "dr", "dr"},
		{D "/ota.log", "wsdr", "wsdr"},
		{D "/ota.log.1", "wdr", "wdr"},
		{D "/serie_vista.txt", "wdr", "r"},
		{D "/serie_vista.txt.tmp", "wdr", "r"},
		{D "/revocate.txt", "wdr", "r"},
		{D "/revocate.txt.tmp", "wdr", "r"},
		{D "/ricorda.txt", "wdr", ""}, /* solo del client */
		{D "/ricorda.txt.tmp", "wdr", ""},
		{D "/ricorda.txt.part", "", ""},
		{D "/lingua.txt", "wdr", ""}, /* scrive il client; l'altra app la legge da ag_percorsi.h */
		{D "/lingua.txt.tmp", "wdr", ""},
		{D "/lingua.txt.part", "", ""},
		{"ux0:data/dreamware/dwboot.log", "r", "r"},
		/* mai */
		{D "/giornale.txt.tmp.tmp", "", ""},
		{D "/ota.log.2", "", ""},
		{D "/", "", ""},
		{D, "", ""},
		{"ux0:data/dreamware/settings.txt", "", ""},
		{"ux0:data/dreamware/ricorda.txt", "", ""},
		{"ux0:data/dreamware/manifest.txt", "", ""},
		{"ux0:data/dreamware/scarico/dreamware/eboot.bin.part", "", ""},
		{"ux0:data/dreamware/dreamware/eboot.bin.part", "", ""},
		{"ux0:data/dreamware/boot_fail", "", ""},
		{"ux0:data/dreamware/dwps.pending", "", ""},
		{"ux0:data/dreamware/dwboot.log.tmp", "", ""},
		{"ux0:data/dreamware-ota2/giornale.txt", "", ""},
		{A1 "/sce_sys/param.sfo", "", ""},
		{A2 "/sce_sys/param.sfo", "", ""},
		{A1 "/../DRMW00002/eboot.bin", "", ""},
		{A1 "/licenses/../eboot.bin", "", ""},
		{A1 "/licenses/a/b.txt", "", ""},
		{A1 "/EBOOT.BIN", "", ""},
		{A1 "/config.txt", "", ""},
		{A1 "/licenses/", "", ""},
		{A1 "/.part", "", ""},
		{A1, "", ""},
		{"ux0:/app/DRMW00001/eboot.bin", "", ""},
		{"ux0:app/DRMW00003/eboot.bin", "", ""},
		{"ux0:app/DRMWPROBE/eboot.bin", "", ""},
		{"app0:eboot.bin", "", ""},
		{"ur0:tai/config.txt", "", ""},
		{"ux0:tai/config.txt", "", ""},
		{"ux0:/", "", ""},
		{"ux0:", "", ""},
		{"", "", ""},
	};
	for (size_t i = 0; i < sizeof(P) / sizeof(P[0]); i++) {
		permessi(DW_OI_CLIENT, DW_OTA_CANALE_PROVA, P[i].p, P[i].client);
		permessi(DW_OI_AGGIORNA, DW_OTA_CANALE_PROVA, P[i].p, P[i].agg);
		/* la build pubblica ammette le stesse cose, tranne i nomi del solo canale prova */
		bool solo_prova = strstr(P[i].p, "otaprova.self") != NULL;
		permessi(DW_OI_CLIENT, DW_OTA_CANALE_STABILE, P[i].p, solo_prova ? "" : P[i].client);
		permessi(DW_OI_AGGIORNA, DW_OTA_CANALE_STABILE, P[i].p, solo_prova ? "" : P[i].agg);
	}
	CHECK(!dw_oi_scrittura_ok(DW_OI_CLIENT, NULL) && !dw_oi_lettura_ok(DW_OI_AGGIORNA, NULL) &&
	      !dw_oi_rimozione_ok(DW_OI_CLIENT, NULL) && !dw_oi_sorgente_ok(DW_OI_CLIENT, NULL));
	/* sul PC la chiave di prova c'è: i nomi sono quelli del canale prova */
	CHECK(dw_oi_canale_nomi() == DW_OTA_CANALE_PROVA && dw_oi_scrittura_ok(DW_OI_AGGIORNA, A1 "/otaprova.self"));
	CHECK(dw_oi_rimozione_ok(DW_OI_CLIENT, D "/scarico/pronto.txt") && dw_oi_sorgente_ok(DW_OI_AGGIORNA, D "/scarico/dreamware/eboot.bin"));
	/* il nome vero di un file scaricato nasce solo dalla rinomina del suo .part: scriverci sopra no */
	CHECK(dw_oi_sorgente_ok(DW_OI_CLIENT, D "/scarico/dreamware/eboot.bin.part") &&
	      !dw_oi_scrittura_ok(DW_OI_CLIENT, D "/scarico/dreamware/eboot.bin"));
}

TEST(test_oi_guardia_cartelle)
{
	static const struct {
		const char *p;
		bool client, agg;
	} P[] = {
		{D, true, true},
		{A1 "/licenses", false, true},
		{A1 "/certs", false, true},
		{A1 "/fonts", false, true},
		{A2 "/licenses", true, false},
		{D "/scarico", true, false},
		{D "/scarico/dreamware", true, false},
		{D "/scarico/aggiorna/licenses", true, false},
		{D "/precedente", true, false},
		{D "/precedente/dreamware/fonts", true, false},
		{D "/precedente.nuova", true, false},
		{D "/precedente.nuova/aggiorna", true, false},
		{A1, false, false},
		{A2, false, false},
		{A1 "/sce_sys", false, false},
		{A1 "/licenses/a", false, false},
		{D "/precedente/altro", false, false},
		{D "/precedenti", false, false},
		{"ux0:data", false, false},
		{"ux0:data/dreamware", false, false},
		{"", false, false},
	};
	for (size_t i = 0; i < sizeof(P) / sizeof(P[0]); i++) {
		CHECK(dw_oi_cartella_ok(DW_OI_CLIENT, P[i].p) == P[i].client);
		CHECK(dw_oi_cartella_ok(DW_OI_AGGIORNA, P[i].p) == P[i].agg);
	}
	CHECK(!dw_oi_cartella_ok(DW_OI_CLIENT, NULL));
}

/* Ogni percorso che il motore compone passa la guardia di chi lo usa, con i nomi più lunghi; e sta nei limiti. */
TEST(test_oi_percorsi_lunghi)
{
	const dw_oi_cartelle *c = dw_oi_cartelle_psvita();
	char nome[DW_OTA_NOME_MAX], p[256];
	snprintf(nome, sizeof(nome), "licenses/%048d", 7);
	snprintf(p, sizeof(p), "%s/dreamware/%s.part", c->precedente_nuova, nome);
	CHECK(strlen(p) < 128 && strlen(p) < DW_OI_PERCORSO_MAX); /* 128 = DWF_PERCORSO_MAX (file_sicuro.h) */
	CHECK(dw_oi_scrittura_ok(DW_OI_CLIENT, p) && dw_oi_sorgente_ok(DW_OI_CLIENT, p));
	for (int a = 0; a < DW_OTA_APP_N; a++) {
		dw_oi_chi chi = a == DW_OTA_APP_DREAMWARE ? DW_OI_AGGIORNA : DW_OI_CLIENT; /* chi installa questa metà */
		const char *app = dw_ota_app_nome((dw_ota_app)a);
		snprintf(p, sizeof(p), "%s/%s", c->installata[a], nome);
		CHECK(dw_oi_scrittura_ok(chi, p) && dw_oi_rimozione_ok(chi, p) && dw_oi_lettura_ok(chi, p));
		snprintf(p, sizeof(p), "%s/%s.part", c->installata[a], nome); /* ripiego con la copia */
		CHECK(dw_oi_scrittura_ok(chi, p) && dw_oi_rimozione_ok(chi, p) && dw_oi_lettura_ok(chi, p) && dw_oi_sorgente_ok(chi, p));
		snprintf(p, sizeof(p), "%s/licenses", c->installata[a]);
		CHECK(dw_oi_cartella_ok(chi, p));
		snprintf(p, sizeof(p), "%s/%s/%s", c->scarico, app, nome);
		CHECK(dw_oi_sorgente_ok(chi, p) && dw_oi_lettura_ok(chi, p));
		snprintf(p, sizeof(p), "%s/%s/%s.part", c->scarico, app, nome); /* lo scaricamento li scrive per tutte e due */
		CHECK(strlen(p) < 128 && dw_oi_scrittura_ok(DW_OI_CLIENT, p) && dw_oi_sorgente_ok(DW_OI_CLIENT, p) &&
		      !dw_oi_scrittura_ok(DW_OI_AGGIORNA, p));
		snprintf(p, sizeof(p), "%s/%s/%s", c->precedente, app, nome);
		CHECK(dw_oi_sorgente_ok(chi, p) && dw_oi_lettura_ok(chi, p) && dw_oi_scrittura_ok(DW_OI_CLIENT, p));
		/* le copie della preparazione: il client legge tutte e due le app */
		snprintf(p, sizeof(p), "%s/%s", c->installata[a], nome);
		CHECK(dw_oi_lettura_ok(DW_OI_CLIENT, p));
		snprintf(p, sizeof(p), "%s/%s/%s", c->precedente_nuova, app, nome);
		CHECK(dw_oi_scrittura_ok(DW_OI_CLIENT, p) && dw_oi_sorgente_ok(DW_OI_CLIENT, p));
	}
	static const char *const VERSIONI[] = {A1 "/versione.txt", A2 "/versione.txt"};
	for (int i = 0; i < 2; i++)
		CHECK(dw_oi_lettura_ok(DW_OI_CLIENT, VERSIONI[i]) && dw_oi_lettura_ok(DW_OI_AGGIORNA, VERSIONI[i]));
	CHECK_STR(c->installata[DW_OTA_APP_DREAMWARE], A1);
	CHECK_STR(c->installata[DW_OTA_APP_AGGIORNA], A2);
	CHECK_STR(c->in_prova, "ux0:data/dreamware-ota/versione.in_prova");
	CHECK_STR(c->pronto, "ux0:data/dreamware-ota/scarico/pronto.txt");
	/* tempi: il messaggio e la conferma dopo la finestra di 60 s di dwboot */
	CHECK(DW_OI_MESSAGGIO_US == 5000000ull && DW_OI_CONFERMA_US == 90000000ull);
	CHECK(DW_OI_ATTESA_MIN_US + DW_OI_SORVEGLIANZA_ETA_US < DW_OI_ATTESA_MAX_US);
	CHECK(DW_OI_DWBOOT_MINIMO <= DW_DWBOOT_NUMERO); /* dopo un ritorno indietro c'è ancora il dwboot vecchio */
}

/* ------------------------------------------------------------ registro di dwboot */

static bool stato(const char *t, uint64_t now, dw_oi_dwboot *s) { return dw_oi_dwboot_stato(t, strlen(t), now, s); }

TEST(test_oi_dwboot_log)
{
	dw_oi_dwboot s;
	static const char BUONO[] = "[12,3 s] dwboot 15: partito, apertura attiva\n"
	                            "[20,4 s] Dreamware aperto (0x00000000)\n"
	                            "[25,0 s] sorveglianza attiva (Impostazioni e riapertura)\n";
	CHECK(stato(BUONO, 28000000, &s) && s.numero == 15 && !s.futuro && s.sorveglia && s.eta_us == 3000000 && !s.fermo);
	CHECK(dw_oi_dwboot_sorveglia(&s, 15, 2000000) && !dw_oi_dwboot_sorveglia(&s, 16, 2000000) &&
	      !dw_oi_dwboot_sorveglia(&s, 15, 4000000));
	/* registro di un'accensione precedente: un istante oltre l'ora attuale */
	CHECK(stato(BUONO, 24900000, &s) && s.futuro && s.eta_us == 0 && !dw_oi_dwboot_sorveglia(&s, 15, 0));
	/* ancora senza la riga della sorveglianza */
	CHECK(stato("[12,3 s] dwboot 15: partito, apertura attiva\n", 28000000, &s) && !s.sorveglia);
	CHECK(!dw_oi_dwboot_sorveglia(&s, 15, 0));
	/* dwboot più vecchio */
	CHECK(stato("[1,0 s] dwboot 9: partito, apertura attiva\n[2,0 s] sorveglianza attiva\n", 9000000, &s) && s.numero == 9);
	CHECK(!dw_oi_dwboot_sorveglia(&s, 15, 0));
	/* "mi fermo" in fondo: fino al riavvio niente riapertura */
	char t[600];
	snprintf(t, sizeof(t), "%s[300,0 s] troppe riaperture senza un minuto di funzionamento: mi fermo fino al riavvio\n", BUONO);
	CHECK(stato(t, 400000000, &s) && s.fermo && !dw_oi_dwboot_sorveglia(&s, 15, 0));
	/* inizio e fine uniti: una riga tagliata in mezzo non conta */
	CHECK(stato("[12,3 s] dwboot 15: partito, apertura attiva\n[20,\n4 s] sorveglianza att\n[25,0 s] sorveglianza attiva (x)\n",
	            28000000, &s) &&
	      s.sorveglia && s.eta_us == 3000000);
	/* la prima riga non è quella di dwboot, o è tagliata */
	CHECK(!stato("[12,3 s] altro\n[13,0 s] dwboot 15: partito\n", 28000000, &s));
	CHECK(!stato("12,3 s] dwboot 15: partito\n", 28000000, &s));
	CHECK(!stato("[12,3 s] dwboot : partito\n", 28000000, &s));
	CHECK(!stato("[12,3 s] dwboot 15: fermo\n", 28000000, &s));
	CHECK(!stato("", 28000000, &s) && !dw_oi_dwboot_stato(NULL, 0, 1, &s));
	/* senza l'a capo finale, e una riga di solo testo */
	CHECK(stato("[12,3 s] dwboot 15: partito\n[25,0 s] sorveglianza attiva", 26000000, &s) && s.sorveglia && s.eta_us == 1000000);
	/* testo qualunque: nessun crash, nessun "sì" */
	unsigned x = 12345;
	for (int i = 0; i < 200; i++) {
		for (size_t k = 0; k < sizeof(t); k++) {
			x = x * 1103515245u + 12345u;
			t[k] = (char)(x >> 16);
		}
		CHECK(!dw_oi_dwboot_stato(t, sizeof(t), 1000000, &s));
	}
}

/* Si può aggiornare? Mai partito (manca la riga in config.txt) e solo da riavviare sono due frasi diverse. */
TEST(test_oi_dwboot_valuta)
{
	dw_oi_dwboot s;
	static const char ADESSO[] = "[12,3 s] dwboot 15: partito, apertura attiva\n";
	CHECK(stato(ADESSO, 28000000, &s) && dw_oi_dwboot_valuta(&s, false, 15) == DW_OI_DWBOOT_PRONTO);
	/* anche alla prima accensione con il plugin, quando Dreamware si apre a mano: partito è partito */
	CHECK(stato("[12,3 s] dwboot 15: partito, prova a secco (manca autoboot.on)\n", 28000000, &s) &&
	      dw_oi_dwboot_valuta(&s, false, 15) == DW_OI_DWBOOT_PRONTO);
	/* è partito altre volte: basta riavviare */
	CHECK(stato(ADESSO, 5000000, &s) && s.futuro && dw_oi_dwboot_valuta(&s, false, 15) == DW_OI_DWBOOT_RIAVVIA);
	CHECK(stato(ADESSO, 28000000, &s) && dw_oi_dwboot_valuta(&s, false, 16) == DW_OI_DWBOOT_RIAVVIA);
	/* il registro non c'è proprio: mai partito */
	CHECK(dw_oi_dwboot_valuta(NULL, true, 15) == DW_OI_DWBOOT_MAI);
	/* c'è ma non si legge, è vuoto o non comincia come deve: non si sa, quindi non si dice "manca la riga" */
	CHECK(dw_oi_dwboot_valuta(NULL, false, 15) == DW_OI_DWBOOT_RIAVVIA);
	/* letto vince su "non c'è" (creato fra le due letture) */
	CHECK(stato(ADESSO, 28000000, &s) && dw_oi_dwboot_valuta(&s, true, 15) == DW_OI_DWBOOT_PRONTO);
}

/* Le righe lette qui le scrive plugins/dwboot/main.c: se cambiano, il client non riconosce più la sorveglianza. */
TEST(test_oi_dwboot_righe)
{
	FILE *f = fopen(DW_TEST_DWBOOT_C, "rb");
	CHECK(f != NULL);
	if (!f)
		return;
	static char t[256 * 1024];
	size_t n = fread(t, 1, sizeof(t) - 1, f);
	t[n] = '\0';
	fclose(f);
	CHECK(n > 10000 && n < sizeof(t) - 1);
	CHECK(strstr(t, "\"dwboot %d: partito, %s\"") != NULL);
	CHECK(strstr(t, "\"sorveglianza attiva") != NULL);
	CHECK(strstr(t, "senza un minuto di funzionamento: mi fermo fino al riavvio\"") != NULL);
	CHECK(strstr(t, "rifiutata per 10 secondi: mi fermo fino al riavvio\"") != NULL);
	CHECK(strstr(t, "[%u,%u s] ") != NULL); /* istante davanti a ogni riga */
	CHECK(strstr(t, "\"contatore boot_fail %s: \" DW_RIGA_RINUNCIA") != NULL);
	dw_oi_dwboot s;
	CHECK(stato("[4,2 s] dwboot 16: partito, apertura attiva\n[12,3 s] contatore boot_fail >= 3: " DW_RIGA_RINUNCIA "\n", 40000000, &s) &&
	      s.rinuncia && !s.fermo && !s.sorveglia);
	CHECK(stato("[4,2 s] dwboot 16: partito, apertura attiva\n[12,3 s] apertura di Dreamware: 0x00000000\n", 40000000, &s) && !s.rinuncia);
	/* dw_oi_dwboot_valuta: il registro nasce quando dwboot parte, prima di ogni altra cosa, e dwboot non lo toglie mai */
	const char *crea = strstr(t, "g_log = sceIoOpen(LOG_PATH, SCE_O_WRONLY | SCE_O_CREAT | SCE_O_TRUNC");
	const char *riga = strstr(t, "\"dwboot %d: partito, %s\"");
	CHECK(crea != NULL && riga != NULL && crea < riga);
	CHECK(strstr(t, "sceIoRemove(LOG_PATH") == NULL && strstr(t, "sceIoRename(") == NULL);
	CHECK(!dw_oi_rimozione_ok(DW_OI_CLIENT, DW_OI_DWBOOT_LOG) && !dw_oi_rimozione_ok(DW_OI_AGGIORNA, DW_OI_DWBOOT_LOG));
}

/* ------------------------------------------------------------ guardia di sviluppo (otaprova_tappa4.h) */

TEST(test_oi_guardia_sviluppo)
{
	/* i file nuovi stanno nella cartella di prova e li ammette la guardia che c'è già */
	static const char *const PROVA[] = {OT4_INSTALLA_OPZIONI, OT4_GUASTO, OT4_AGG_GUASTO, OT4_M1_NEW, OT4_M2_NEW};
	for (size_t i = 0; i < sizeof(PROVA) / sizeof(PROVA[0]); i++)
		CHECK(ota_write_ok(PROVA[i]) && ota_seconda_write_ok(PROVA[i]) && !dw_oi_scrittura_ok(DW_OI_CLIENT, PROVA[i]) &&
		      !dw_oi_lettura_ok(DW_OI_AGGIORNA, PROVA[i]));
	/* i file delle misure: percorsi esatti, ognuno dal suo programma e mai dalle altre guardie */
	CHECK(ot4_m1_ok(A1 "/licenses/otaprova_m1.txt") && ot4_m1_ok(A1 "/otaprova_dir/otaprova_m1.txt"));
	CHECK(ot4_m1_cartella_ok(A1 "/otaprova_dir") && !ot4_m1_ok(A1 "/otaprova_dir"));
	CHECK(ot4_m2_ok(A2 "/otaprova.new") && ot4_m2_ok(A2 "/licenses/otaprova_m2.txt"));
	static const char *const NO[] = {A1 "/eboot.bin",  A2 "/eboot.bin", A1 "/otaprova.new",           A1 "/licenses/LICENSE.txt",
	                                 A2 "/licenses/a", D "/giornale.txt", A1 "/licenses/otaprova_m1.txt.part", "", "ux0:data"};
	for (size_t i = 0; i < sizeof(NO) / sizeof(NO[0]); i++)
		CHECK(!ot4_m1_ok(NO[i]) && !ot4_m2_ok(NO[i]) && !ot4_m1_cartella_ok(NO[i]));
	CHECK(!ot4_m1_ok(OT4_M2_RADICE) && !ot4_m2_ok(OT4_M1_LICENZE) && !ot4_m1_ok(NULL) && !ot4_m2_ok(NULL));
	CHECK(!ota_write_ok(OT4_M2_LICENZE) && !ota_seconda_write_ok(OT4_M1_LICENZE));
	/* nomi di prova fuori dall'elenco chiuso: non finiscono mai in un giornale */
	CHECK(!dw_ota_nome_ammesso(DW_OTA_APP_DREAMWARE, DW_OTA_CANALE_PROVA, "otaprova_dir/otaprova_m1.txt"));

	/* opzioni: argomenti e file */
	ot4_opzioni o, q;
	char t[OT4_TESTO_MAX];
	CHECK(ot4_opzioni_leggi("interrompi=12 modo=crash sempre=1", false, &o) && o.interrompi == 12 && o.modo == OT4_CRASH &&
	      o.sempre && !o.interrompi_client && o.altera == OT4_ALTERA_NIENTE);
	CHECK(ot4_interrompi(&o, false, 12) && !ot4_interrompi(&o, false, 11) && !ot4_interrompi(&o, true, 12));
	size_t n = ot4_opzioni_testo(&o, t, sizeof(t));
	CHECK(n > 0 && n == strlen(t) && ot4_opzioni_leggi(t, true, &q) && memcmp(&o, &q, sizeof(o)) == 0);
	t[n - 7] = '\0'; /* senza "fine=1" */
	CHECK(!ot4_opzioni_leggi(t, true, &q));
	CHECK(!ot4_opzioni_leggi("fine=1", false, &q));
	CHECK(ot4_opzioni_leggi("", false, &o) && o.interrompi == 0 && !ot4_interrompi(&o, false, 0));
	/* "modo=tardi=S" e i guasti */
	ot4_guasto g, h;
	CHECK(ot4_guasto_leggi("serie=5 modo=tardi=120", false, &g) && g.modo == OT4_G_TARDI && g.secondi == 120 && g.serie == 5);
	n = ot4_guasto_testo(&g, t, sizeof(t));
	CHECK(n > 0 && ot4_guasto_leggi(t, true, &h) && memcmp(&g, &h, sizeof(g)) == 0);
	CHECK(ot4_guasto_leggi("serie=5 modo=dwps volte=1", false, &g) && g.modo == OT4_G_DWPS && g.volte == 1);
	CHECK(ot4_agg_guasto_testo(5, t, sizeof(t)) > 0 && ot4_agg_guasto_leggi(t, true) == 5);
}
