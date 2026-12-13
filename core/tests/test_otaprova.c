/* SPDX-License-Identifier: AGPL-3.0-or-later
 * Prove OTA (solo sviluppo): la guardia dei percorsi dei comandi "otaprova" del client e di
 * Dreamware Aggiornamento (vita/otaprova/otaprova_guardia.h). Le aperture in sola lettura vanno
 * all'elenco delle letture; RDWR, CREAT, TRUNC e APPEND sono scritture. Nessun file dei dati veri
 * di Dreamware passa, né in lettura né in scrittura. In più, da plugins/dwboot/dwboot_ota.h: il segno
 * aggiornamento.in_corso letto da dwboot, la regola a) di dwboot (attesa o riapertura) e la richiesta
 * di ripristino accettata solo se fresca. */
#include "dwtest.h"
#include "otaprova_guardia.h"

TEST(test_otaprova_flag)
{
	/* valori di psp2common/kernel/iofilemgr.h: RDONLY 1, WRONLY 2, RDWR 3 */
	CHECK(OTA_IO_RDWR == (OTA_IO_RDONLY | OTA_IO_WRONLY));
	CHECK(!ota_apertura_scrive(OTA_IO_RDONLY));
	CHECK(ota_apertura_scrive(OTA_IO_WRONLY));
	CHECK(ota_apertura_scrive(OTA_IO_RDWR));
	CHECK(ota_apertura_scrive(OTA_IO_RDONLY | OTA_IO_CREAT));
	CHECK(ota_apertura_scrive(OTA_IO_RDONLY | OTA_IO_TRUNC));
	CHECK(ota_apertura_scrive(OTA_IO_RDONLY | OTA_IO_APPEND));
	CHECK(ota_apertura_scrive(OTA_IO_WRONLY | OTA_IO_CREAT | OTA_IO_TRUNC));
	CHECK(ota_apertura_scrive(OTA_IO_WRONLY | OTA_IO_CREAT | OTA_IO_APPEND));
}

TEST(test_otaprova_guardia)
{
	const int R = OTA_IO_RDONLY, W = OTA_IO_WRONLY | OTA_IO_CREAT | OTA_IO_TRUNC;
	/* la sola lettura va all'elenco delle letture (era il guasto: ogni lettura contava come scrittura) */
	for (int i = 0; i < OTA_N_APP0_LETTURE; i++) {
		CHECK(ota_open_ok(OTA_APP0_LETTURE[i], R));
		CHECK(!ota_open_ok(OTA_APP0_LETTURE[i], W));
		CHECK(!ota_open_ok(OTA_APP0_LETTURE[i], OTA_IO_RDWR));
		CHECK(!ota_open_ok(OTA_APP0_LETTURE[i], OTA_IO_RDONLY | OTA_IO_APPEND));
		CHECK(!ota_write_ok(OTA_APP0_LETTURE[i]));
	}
	CHECK(ota_open_ok("app0:eboot.bin", R));
	CHECK(ota_open_ok("app0:sce_sys/param.sfo", R));
	CHECK(ota_open_ok("ux0:data/dreamware/dwboot.log", R));
	CHECK(!ota_open_ok("ux0:data/dreamware/dwboot.log", OTA_IO_WRONLY | OTA_IO_CREAT | OTA_IO_APPEND));
	CHECK(!ota_open_ok("ux0:data/dreamware/dwboot.log", OTA_IO_RDWR));
	/* cartella di prova: nomi otaprova*, lettura e scrittura */
	CHECK(ota_open_ok(OTA_DIR "/otaprova_esito.txt", R));
	CHECK(ota_open_ok(OTA_DIR "/otaprova_esito.txt", W));
	CHECK(ota_open_ok(OTA_DIR "/otaprova_esito.txt", OTA_IO_WRONLY | OTA_IO_CREAT | OTA_IO_APPEND));
	CHECK(ota_open_ok(OTA_DIR "/otaprova_copia.bin.part", OTA_IO_WRONLY | OTA_IO_CREAT));
	CHECK(!ota_open_ok(OTA_DIR "/esito.txt", R));
	CHECK(!ota_open_ok(OTA_DIR "/otaprova", W)); /* troppo corto */
	CHECK(!ota_open_ok(OTA_DIR "/otaprova..txt", W));
	CHECK(!ota_open_ok(OTA_DIR "/otaprova/../../dreamware/psn-token.dat", R));
	CHECK(!ota_open_ok(OTA_DIR "/otaprova_a/b.txt", W));
	CHECK(!ota_open_ok(OTA_DIR "2/otaprova_esito.txt", W));
	CHECK(!ota_open_ok(OTA_DIR, R));
	/* cartella dell'app: solo i cinque nomi fissi; app0: solo otaprova.new in scrittura */
	for (int i = 0; i < OTA_N_APP_NOMI; i++) {
		char p[96];
		snprintf(p, sizeof(p), "%s/%s", OTA_APP_DIR, OTA_APP_NOMI[i]);
		CHECK(ota_open_ok(p, W));
		CHECK(ota_open_ok(p, R));
	}
	CHECK(!ota_open_ok("ux0:app/DRMW00001/eboot.bin", W));
	/* tappa 3: i file installati con un nome dell'elenco chiuso si leggono (quali file cambiano), mai si
	 * scrivono (test_otaprova_guardia_scarico) */
	CHECK(ota_open_ok("ux0:app/DRMW00001/eboot.bin", R));
	CHECK(!ota_open_ok("ux0:app/DRMW00001/eboot.bin", OTA_IO_RDWR));
	CHECK(!ota_open_ok("ux0:app/DRMW00001/dwps.skprx", W));
	CHECK(!ota_open_ok("ux0:app/DRMW00001/dwboot.suprx", W));
	CHECK(!ota_open_ok("ux0:app/DRMW00001/sce_sys/param.sfo", W));
	CHECK(ota_open_ok("app0:otaprova.new", W));
	CHECK(ota_write_ok(OTA_APP0_NEW));
	CHECK(!ota_open_ok("app0:eboot.bin", W));
	CHECK(!ota_open_ok("app0:otaprova.dat", W));
	/* prova 2b: solo i due percorsi esatti */
	CHECK(ota_open_ok("ux0:/app/DRMW00001/otaprova.new", W));
	CHECK(ota_open_ok("ux0:app/DRMWPROBE/otaprova.new", W));
	CHECK(!ota_open_ok("ux0:/app/DRMW00001/eboot.bin", W));
	CHECK(!ota_open_ok("ux0:/app/DRMW00001/otaprova.dat", W));
	CHECK(!ota_open_ok("ux0:app/DRMWPROBE/eboot.bin", W));
	CHECK(!ota_open_ok("ux0:app/DRMWPROBE/otaprova.dat", W));
	CHECK(!ota_open_ok("ux0:app/DRMWPROBE/otaprova.new/x", W));
	/* dati veri di Dreamware e sistema: mai */
	static const char *const MAI[] = {
		"ux0:data/dreamware/psn-token.dat", "ux0:data/dreamware/account.txt", "ux0:data/dreamware/settings.txt",
		"ux0:data/dreamware/console.dwreg", "ux0:data/dreamware/autoboot.on", "ux0:data/dreamware-ota/manifesto.txt",
		"ur0:tai/config.txt", "os0:kd/bootimage.skprx", "vs0:app/NPXS10015/eboot.bin", "", NULL,
	};
	for (size_t i = 0; i < sizeof(MAI) / sizeof(MAI[0]); i++) {
		CHECK(!ota_open_ok(MAI[i], R));
		CHECK(!ota_open_ok(MAI[i], W));
		CHECK(!ota_write_ok(MAI[i]));
	}
	/* strada B: i tre segni veri, percorsi esatti, in lettura e in scrittura */
	CHECK(OTA_N_SEGNI_VERI == 3);
	for (int i = 0; i < OTA_N_SEGNI_VERI; i++) {
		CHECK(ota_open_ok(OTA_SEGNI_VERI[i], R));
		CHECK(ota_open_ok(OTA_SEGNI_VERI[i], W));
		CHECK(ota_open_ok(OTA_SEGNI_VERI[i], OTA_IO_WRONLY | OTA_IO_CREAT | OTA_IO_APPEND));
		CHECK(ota_write_ok(OTA_SEGNI_VERI[i]));
	}
	CHECK(ota_write_ok("ux0:data/dreamware-ota/aggiornamento.in_corso"));
	CHECK(ota_write_ok("ux0:data/dreamware-ota/versione.in_prova"));
	CHECK(ota_write_ok("ux0:data/dreamware-ota/ripristina.richiesta"));
	static const char *const NON_SEGNI[] = {
		"ux0:data/dreamware-ota/stato.txt",
		"ux0:data/dreamware-ota/manifesto.txt",
		"ux0:data/dreamware-ota/aggiornamento.in_corso.tmp",
		"ux0:data/dreamware-ota/AGGIORNAMENTO.IN_CORSO",
		"ux0:data/dreamware-ota",
		"ux0:data/dreamware-ota/",
		"ux0:data/dreamware-ota/../dreamware/psn-token.dat",
		"ux0:/data/dreamware-ota/versione.in_prova",
		"ux0:data/dreamware-ota//versione.in_prova",
		"ux0:data/dreamware-ota/otaprova_esito.txt",
	};
	for (size_t i = 0; i < sizeof(NON_SEGNI) / sizeof(NON_SEGNI[0]); i++) {
		CHECK(!ota_open_ok(NON_SEGNI[i], R));
		CHECK(!ota_open_ok(NON_SEGNI[i], W));
		CHECK(!ota_write_ok(NON_SEGNI[i]));
	}
	/* tappa 2: lo stato della verifica dei manifesti ("otaprova manifesto salva=1"), percorsi esatti */
	CHECK(OTA_N_STATO_VERO == 4);
	static const char *const STATO[] = {
		"ux0:data/dreamware-ota/serie_vista.txt", "ux0:data/dreamware-ota/serie_vista.txt.tmp",
		"ux0:data/dreamware-ota/revocate.txt", "ux0:data/dreamware-ota/revocate.txt.tmp"};
	for (size_t i = 0; i < sizeof(STATO) / sizeof(STATO[0]); i++) {
		CHECK(ota_open_ok(STATO[i], R));
		CHECK(ota_open_ok(STATO[i], W));
		CHECK(ota_write_ok(STATO[i]));
		CHECK(!ota_seconda_open_ok(STATO[i], R)); /* DRMW00002 no */
		CHECK(!ota_seconda_write_ok(STATO[i]));
	}
	static const char *const NON_STATO[] = {
		"ux0:data/dreamware-ota/serie_vista.txt.new", "ux0:data/dreamware-ota/SERIE_VISTA.TXT",
		"ux0:data/dreamware-ota/revocate.txt.old",    "ux0:/data/dreamware-ota/revocate.txt",
		"ux0:data/dreamware-ota-prova/serie_vista.txt", "ux0:data/dreamware/serie_vista.txt",
	};
	for (size_t i = 0; i < sizeof(NON_STATO) / sizeof(NON_STATO[0]); i++) {
		CHECK(!ota_open_ok(NON_STATO[i], R));
		CHECK(!ota_write_ok(NON_STATO[i]));
	}
	/* i file della seconda app nella cartella di prova passano anche per il client */
	CHECK(ota_open_ok(OTA_SECONDA_RICHIESTA, W));
	CHECK(ota_open_ok(OTA_SECONDA_ESITO, R));
	CHECK(ota_open_ok(OTA_CRASH_CONTATORE, W));
	CHECK(ota_open_ok(OTA_CRASH_REGISTRO, OTA_IO_WRONLY | OTA_IO_CREAT | OTA_IO_APPEND));
}

/* Specifica OTA tappa 3 ("otaprova scarica"): la cartella di scarico solo con i file fissi e i nomi
 * dell'elenco chiuso (più .part), i file installati delle due app solo in lettura e solo con quei nomi.
 * Dreamware Aggiornamento non ne vede niente. */
/* tappa 4: i file dell'installazione vera ("otaprova ota-stato"), solo lettura e solo per il client */
static void guardia_tappa4(void)
{
	static const char *const SI[] = {
		"ux0:data/dreamware-ota/giornale.txt",
		"ux0:data/dreamware-ota/giornale.txt.tmp",
		"ux0:data/dreamware-ota/richiesta.txt",
		"ux0:data/dreamware-ota/richiesta.txt.tmp",
		"ux0:data/dreamware-ota/ota.log",
		"ux0:data/dreamware-ota/ota.log.1",
		"ux0:data/dreamware-ota/precedente/elenco.txt",
		"ux0:data/dreamware-ota/precedente/elenco.txt.tmp",
		"ux0:data/dreamware-ota/precedente/dreamware/eboot.bin",
		"ux0:data/dreamware-ota/precedente/dreamware/otaprova.self",
		"ux0:data/dreamware-ota/precedente/dreamware/licenses/THIRD_PARTY.md",
		"ux0:data/dreamware-ota/precedente/aggiorna/versione.txt",
	};
	for (size_t i = 0; i < sizeof(SI) / sizeof(SI[0]); i++) {
		CHECK(ota_tappa4_lettura_ok(SI[i]));
		CHECK(ota_open_ok(SI[i], OTA_IO_RDONLY));
		CHECK(!ota_write_ok(SI[i]));
		CHECK(!ota_open_ok(SI[i], OTA_IO_RDWR));
		CHECK(!ota_open_ok(SI[i], OTA_IO_WRONLY | OTA_IO_CREAT | OTA_IO_TRUNC));
		CHECK(!ota_seconda_open_ok(SI[i], OTA_IO_RDONLY)); /* DRMW00002 ha la sua guardia (ota_percorsi.h) */
	}
	static const char *const NO[] = {
		"ux0:data/dreamware-ota/stato.txt",
		"ux0:data/dreamware-ota/ota.log.2",
		"ux0:data/dreamware-ota/ota.log.tmp",
		"ux0:data/dreamware-ota/Giornale.txt",
		"ux0:data/dreamware-ota/giornale.txt.tmp.tmp",
		"ux0:data/dreamware-ota/precedente",
		"ux0:data/dreamware-ota/precedente/",
		"ux0:data/dreamware-ota/precedente/eboot.bin",
		"ux0:data/dreamware-ota/precedente/dreamware/settings.txt",
		"ux0:data/dreamware-ota/precedente/dreamware/eboot.bin.part",
		"ux0:data/dreamware-ota/precedente/dreamware/fonts/../../../../dreamware/psn-token.dat",
		"ux0:data/dreamware-ota/precedente/aggiorna/dwps.skprx",
		"ux0:data/dreamware-ota/precedente.nuova/elenco.txt",
		"ux0:data/dreamware-ota/precedente.nuova/dreamware/eboot.bin",
		"ux0:/data/dreamware-ota/giornale.txt",
		"ux0:data/dreamware/giornale.txt",
	};
	for (size_t i = 0; i < sizeof(NO) / sizeof(NO[0]); i++) {
		bool male = ota_tappa4_lettura_ok(NO[i]) || ota_open_ok(NO[i], OTA_IO_RDONLY);
		CHECK(!male);
		if (male)
			fprintf(stderr, "  accettato per sbaglio: %s\n", NO[i]);
	}
	CHECK(!ota_tappa4_lettura_ok(NULL));
	/* il segno della misura M2 all'avvio sta nella cartella di prova */
	CHECK(ota_in_cartella_prova(OTA_M2_AVVIO) && ota_write_ok(OTA_M2_AVVIO));
}

TEST(test_otaprova_guardia_scarico)
{
	const int R = OTA_IO_RDONLY, W = OTA_IO_WRONLY | OTA_IO_CREAT | OTA_IO_TRUNC,
	          A = OTA_IO_WRONLY | OTA_IO_CREAT | OTA_IO_APPEND;
	CHECK(strcmp(DW_OTA_SCARICO, "ux0:data/dreamware-ota/scarico") == 0);
	static const char *const SCARICO_SI[] = {
		"ux0:data/dreamware-ota/scarico/manifest.txt",
		"ux0:data/dreamware-ota/scarico/manifest.txt.tmp",
		"ux0:data/dreamware-ota/scarico/manifest.sig",
		"ux0:data/dreamware-ota/scarico/manifest.sig.tmp",
		"ux0:data/dreamware-ota/scarico/pronto.txt",
		"ux0:data/dreamware-ota/scarico/pronto.txt.tmp",
		"ux0:data/dreamware-ota/scarico/dreamware/eboot.bin",
		"ux0:data/dreamware-ota/scarico/dreamware/eboot.bin.part",
		"ux0:data/dreamware-ota/scarico/dreamware/dwps.skprx",
		"ux0:data/dreamware-ota/scarico/dreamware/dwboot.suprx.part",
		"ux0:data/dreamware-ota/scarico/dreamware/versione.txt",
		"ux0:data/dreamware-ota/scarico/dreamware/otaprova.self",
		"ux0:data/dreamware-ota/scarico/dreamware/fonts/prova-grande.bin",
		"ux0:data/dreamware-ota/scarico/dreamware/fonts/prova-grande.bin.part",
		"ux0:data/dreamware-ota/scarico/dreamware/licenses/THIRD_PARTY.md",
		"ux0:data/dreamware-ota/scarico/dreamware/certs/ota-ca.pem.part",
		"ux0:data/dreamware-ota/scarico/aggiorna/eboot.bin",
		"ux0:data/dreamware-ota/scarico/aggiorna/eboot.bin.part",
		"ux0:data/dreamware-ota/scarico/aggiorna/versione.txt",
		"ux0:data/dreamware-ota/scarico/aggiorna/licenses/LICENSE-Dreamware.txt",
		/* un nome che finisce con .part è già un nome dell'elenco chiuso (otaprova.c rifiuta un manifesto con
		 * "X" e "X.part" nella stessa app) */
		"ux0:data/dreamware-ota/scarico/dreamware/fonts/x.tmp.part",
	};
	for (size_t i = 0; i < sizeof(SCARICO_SI) / sizeof(SCARICO_SI[0]); i++) {
		CHECK(ota_scarico_ok(SCARICO_SI[i]));
		CHECK(ota_write_ok(SCARICO_SI[i]));
		CHECK(ota_open_ok(SCARICO_SI[i], R));
		CHECK(ota_open_ok(SCARICO_SI[i], W));
		CHECK(ota_open_ok(SCARICO_SI[i], A));
		CHECK(!ota_seconda_open_ok(SCARICO_SI[i], R)); /* DRMW00002 no (la tappa 4 avrà le sue regole) */
		CHECK(!ota_seconda_write_ok(SCARICO_SI[i]));
	}
	static const char *const SCARICO_NO[] = {
		"ux0:data/dreamware-ota/scarico",
		"ux0:data/dreamware-ota/scarico/",
		"ux0:data/dreamware-ota/scarico/manifest.txt.part",
		"ux0:data/dreamware-ota/scarico/pronto.txt.part",
		"ux0:data/dreamware-ota/scarico/manifesto.txt",
		"ux0:data/dreamware-ota/scarico/MANIFEST.TXT",
		"ux0:data/dreamware-ota/scarico/eboot.bin",
		"ux0:data/dreamware-ota/scarico/dreamware",
		"ux0:data/dreamware-ota/scarico/dreamware/",
		"ux0:data/dreamware-ota/scarico/dreamware/EBOOT.BIN",
		"ux0:data/dreamware-ota/scarico/dreamware/eboot.bin.tmp",
		"ux0:data/dreamware-ota/scarico/dreamware/eboot.bin.new",
		"ux0:data/dreamware-ota/scarico/dreamware/eboot.bin.part.part",
		"ux0:data/dreamware-ota/scarico/dreamware/.part",
		"ux0:data/dreamware-ota/scarico/dreamware/settings.txt",
		"ux0:data/dreamware-ota/scarico/dreamware/psn-token.dat",
		"ux0:data/dreamware-ota/scarico/dreamware/sce_sys/param.sfo",
		"ux0:data/dreamware-ota/scarico/dreamware/sce_module/libc.suprx",
		"ux0:data/dreamware-ota/scarico/dreamware/fonts/../../../dreamware/psn-token.dat",
		"ux0:data/dreamware-ota/scarico/dreamware/fonts/a/b.ttf",
		"ux0:data/dreamware-ota/scarico/dreamware/fonts/.part",
		"ux0:data/dreamware-ota/scarico/dreamware/fonts/x..part",
		"ux0:data/dreamware-ota/scarico/dreamware/fonts/x.tmp.tmp",
		"ux0:data/dreamware-ota/scarico/dreamware//eboot.bin",
		"ux0:data/dreamware-ota/scarico/aggiorna/dwps.skprx", /* in aggiorna solo eboot.bin e versione.txt */
		"ux0:data/dreamware-ota/scarico/aggiorna/otaprova.self",
		"ux0:data/dreamware-ota/scarico/dreamwarex/eboot.bin",
		"ux0:data/dreamware-ota/scarico/DRMW00001/eboot.bin",
		"ux0:data/dreamware-ota/scarico2/dreamware/eboot.bin",
		"ux0:/data/dreamware-ota/scarico/dreamware/eboot.bin",
		"ux0:data/dreamware-ota/scarico/../dreamware/psn-token.dat",
	};
	for (size_t i = 0; i < sizeof(SCARICO_NO) / sizeof(SCARICO_NO[0]); i++) {
		bool male = ota_scarico_ok(SCARICO_NO[i]) || ota_write_ok(SCARICO_NO[i]) || ota_open_ok(SCARICO_NO[i], R);
		CHECK(!male);
		if (male)
			fprintf(stderr, "  accettato per sbaglio: %s\n", SCARICO_NO[i]);
	}
	/* un nome lungo il massimo del manifesto (48 caratteri dopo fonts/) con .part: sì; uno di più: no */
	char p[160];
	snprintf(p, sizeof(p), "%s/dreamware/fonts/%s.part", DW_OTA_SCARICO,
	         "a23456789012345678901234567890123456789012345678");
	CHECK(ota_scarico_ok(p));
	snprintf(p, sizeof(p), "%s/dreamware/fonts/%s.part", DW_OTA_SCARICO,
	         "a234567890123456789012345678901234567890123456789");
	CHECK(!ota_scarico_ok(p));

	/* cartelle */
	static const char *const CARTELLE_SI[] = {
		"ux0:data/dreamware-ota/scarico",          "ux0:data/dreamware-ota/scarico/dreamware",
		"ux0:data/dreamware-ota/scarico/aggiorna", "ux0:data/dreamware-ota/scarico/dreamware/certs",
		"ux0:data/dreamware-ota/scarico/dreamware/fonts", "ux0:data/dreamware-ota/scarico/dreamware/licenses",
		"ux0:data/dreamware-ota/scarico/aggiorna/licenses",
	};
	for (size_t i = 0; i < sizeof(CARTELLE_SI) / sizeof(CARTELLE_SI[0]); i++)
		CHECK(ota_scarico_cartella_ok(CARTELLE_SI[i]));
	static const char *const CARTELLE_NO[] = {
		NULL,
		"",
		"ux0:data/dreamware-ota",
		"ux0:data/dreamware-ota/scarico/",
		"ux0:data/dreamware-ota/scarico/dreamware/",
		"ux0:data/dreamware-ota/scarico/dreamware/sce_sys",
		"ux0:data/dreamware-ota/scarico/dreamware/Fonts",
		"ux0:data/dreamware-ota/scarico/dreamware/fonts/",
		"ux0:data/dreamware-ota/scarico/dreamware/fonts/x",
		"ux0:data/dreamware-ota/scarico/dreamware/..",
		"ux0:data/dreamware-ota/scarico/dreamware/.",
		"ux0:data/dreamware-ota/scarico/dreamwarex",
		"ux0:data/dreamware-ota/scarico/altro",
		"ux0:data/dreamware",
		"ux0:data/dreamware-ota-prova",
	};
	for (size_t i = 0; i < sizeof(CARTELLE_NO) / sizeof(CARTELLE_NO[0]); i++)
		CHECK(!ota_scarico_cartella_ok(CARTELLE_NO[i]));

	/* file installati: lettura dei nomi dell'elenco chiuso, scrittura mai */
	static const char *const INST_SI[] = {
		"ux0:app/DRMW00001/eboot.bin",        "ux0:app/DRMW00001/dwps.skprx",
		"ux0:app/DRMW00001/dwboot.suprx",     "ux0:app/DRMW00001/versione.txt",
		"ux0:app/DRMW00001/otaprova.self",    "ux0:app/DRMW00001/certs/psn-ca.pem",
		"ux0:app/DRMW00001/certs/ota-ca.pem", "ux0:app/DRMW00001/fonts/IBMPlexSans.ttf",
		"ux0:app/DRMW00001/licenses/THIRD_PARTY.md", "ux0:app/DRMW00002/eboot.bin",
		"ux0:app/DRMW00002/versione.txt",     "ux0:app/DRMW00002/licenses/LICENSE-Dreamware.txt",
	};
	for (size_t i = 0; i < sizeof(INST_SI) / sizeof(INST_SI[0]); i++) {
		CHECK(ota_installato_ok(INST_SI[i]));
		CHECK(ota_open_ok(INST_SI[i], R));
		CHECK(ota_read_ok(INST_SI[i]));
		CHECK(!ota_write_ok(INST_SI[i]));
		CHECK(!ota_open_ok(INST_SI[i], W));
		CHECK(!ota_open_ok(INST_SI[i], A));
		CHECK(!ota_open_ok(INST_SI[i], OTA_IO_RDWR));
		CHECK(!ota_open_ok(INST_SI[i], OTA_IO_RDONLY | OTA_IO_TRUNC));
	}
	static const char *const INST_NO[] = {
		"ux0:app/DRMW00001/sce_sys/param.sfo",
		"ux0:app/DRMW00001/sce_module/libc.suprx",
		"ux0:app/DRMW00001/EBOOT.BIN",
		"ux0:app/DRMW00001/eboot.bin.old",
		"ux0:app/DRMW00001/eboot.bin.new",
		"ux0:app/DRMW00001/settings.txt",
		"ux0:app/DRMW00001/",
		"ux0:app/DRMW00001",
		"ux0:app/DRMW00001//eboot.bin",
		"ux0:app/DRMW00001/fonts/../../DRMW00002/eboot.bin",
		"ux0:app/DRMW00001/../../data/dreamware/psn-token.dat",
		"ux0:/app/DRMW00001/eboot.bin",
		"ux0:app/DRMW00002/dwps.skprx",
		"ux0:app/DRMW00002/otaprova.self",
		"ux0:app/DRMW00002/sce_sys/param.sfo",
		"ux0:app/DRMWPROBE/eboot.bin",
		"ux0:app/DRMW000011/eboot.bin",
		"app0:dwboot.suprx.old",
		"ux0:data/dreamware/settings.txt",
	};
	for (size_t i = 0; i < sizeof(INST_NO) / sizeof(INST_NO[0]); i++) {
		bool male = ota_installato_ok(INST_NO[i]) || ota_open_ok(INST_NO[i], R) || ota_write_ok(INST_NO[i]);
		CHECK(!male);
		if (male)
			fprintf(stderr, "  accettato per sbaglio: %s\n", INST_NO[i]);
	}
	CHECK(!ota_installato_ok(NULL));
	CHECK(!ota_scarico_ok(NULL));
	guardia_tappa4();
}

/* Prove di Dreamware Aggiornamento (DRMW00002, SOLO SVILUPPO): elenco chiuso più stretto di quello del client. Quello del
 * percorso vero è in test_ag_percorsi.c. */
TEST(test_otaprova_seconda_guardia)
{
	const int R = OTA_IO_RDONLY, W = OTA_IO_WRONLY | OTA_IO_CREAT | OTA_IO_TRUNC,
	          A = OTA_IO_WRONLY | OTA_IO_CREAT | OTA_IO_APPEND;
	static const char *const SI[] = {
		OTA_SECONDA_RICHIESTA, OTA_SECONDA_ESITO,  OTA_SECONDA_EVENTI, OTA_SECONDA_LANCIO,
		OTA_SECONDA_DWBOOT,    OTA_CRASH_CONTATORE, OTA_CRASH_REGISTRO, OTA_APP_NEW,
		OTA_APP_DAT,           DW_OTA_IN_CORSO,     DW_OTA_IN_PROVA,    DW_OTA_RIPRISTINA,
	};
	for (size_t i = 0; i < sizeof(SI) / sizeof(SI[0]); i++) {
		CHECK(ota_seconda_open_ok(SI[i], R));
		CHECK(ota_seconda_open_ok(SI[i], W));
		CHECK(ota_seconda_open_ok(SI[i], A));
		CHECK(ota_seconda_open_ok(SI[i], OTA_IO_RDWR));
		CHECK(ota_seconda_write_ok(SI[i]));
		CHECK(ota_seconda_read_ok(SI[i]));
	}
	CHECK(strcmp(OTA_APP_NEW, "ux0:app/DRMW00001/otaprova.new") == 0);
	CHECK(strcmp(OTA_APP_DAT, "ux0:app/DRMW00001/otaprova.dat") == 0);
	/* prova 2d, spostamento da ux0:data: partenza nella cartella di prova, arrivo otaprova.new */
	CHECK(strcmp(OTA_SPOSTA_NEW, "ux0:data/dreamware-ota-prova/otaprova_sposta.new") == 0);
	CHECK(ota_seconda_write_ok(OTA_SPOSTA_NEW));
	CHECK(ota_seconda_open_ok(OTA_SPOSTA_NEW, W));
	CHECK(ota_seconda_open_ok(OTA_SPOSTA_NEW, R));
	CHECK(ota_write_ok(OTA_SPOSTA_NEW)); /* "otaprova pulisci" del client */
	/* dwboot.log: solo in lettura */
	CHECK(ota_seconda_open_ok(OTA_DWBOOT_LOG, R));
	CHECK(ota_seconda_read_ok(OTA_DWBOOT_LOG));
	CHECK(!ota_seconda_write_ok(OTA_DWBOOT_LOG));
	static const int SCRIVE[] = {OTA_IO_WRONLY,
	                             OTA_IO_RDWR,
	                             OTA_IO_RDONLY | OTA_IO_APPEND,
	                             OTA_IO_RDONLY | OTA_IO_CREAT,
	                             OTA_IO_RDONLY | OTA_IO_TRUNC,
	                             OTA_IO_WRONLY | OTA_IO_CREAT | OTA_IO_TRUNC,
	                             OTA_IO_WRONLY | OTA_IO_CREAT | OTA_IO_APPEND};
	for (size_t i = 0; i < sizeof(SCRIVE) / sizeof(SCRIVE[0]); i++)
		CHECK(!ota_seconda_open_ok(OTA_DWBOOT_LOG, SCRIVE[i]));
	/* mai: altri file dell'app di Dreamware, altre forme del percorso, altre app, segreti */
	static const char *const NO[] = {
		"ux0:app/DRMW00001/eboot.bin",
		"ux0:app/DRMW00001/versione.txt", /* i versione.txt li legge il percorso vero (ag_percorsi.h) */
		"ux0:app/DRMW00002/versione.txt",
		"ux0:app/DRMW00001/dwps.skprx",
		"ux0:app/DRMW00001/dwboot.suprx",
		"ux0:app/DRMW00001/otaprova_segno.old",
		"ux0:app/DRMW00001/otaprova_versione.txt",
		"ux0:app/DRMW00001/sce_sys/param.sfo",
		"ux0:/app/DRMW00001/otaprova.new",
		"ux0:app/DRMWPROBE/otaprova.new",
		"app0:otaprova.new",
		"app0:eboot.bin",
		"ux0:app/DRMW00002/eboot.bin",
		"ux0:app/DRMW00002/otaprova.new",
		"ux0:data/dreamware/psn-token.dat",
		"ux0:data/dreamware/psn-token.dat.tmp",
		"ux0:data/dreamware/account.txt",
		"ux0:data/dreamware/settings.txt",
		"ux0:data/dreamware/console.dwreg",
		"ux0:data/dreamware/autoboot.on",
		"ux0:data/dreamware/autoboot.skip",
		"ux0:data/dreamware/boot_fail",
		"ux0:data/dreamware-ota/manifesto.txt",
		"ux0:data/dreamware-ota/aggiornamento.in_corso.tmp",
		OTA_DIR "/esito.txt",
		OTA_DIR "/otaprova/../../dreamware/psn-token.dat",
		OTA_DIR,
		"ur0:tai/config.txt",
		"",
		NULL,
	};
	for (size_t i = 0; i < sizeof(NO) / sizeof(NO[0]); i++) {
		CHECK(!ota_seconda_open_ok(NO[i], R));
		CHECK(!ota_seconda_open_ok(NO[i], W));
		CHECK(!ota_seconda_write_ok(NO[i]));
		CHECK(!ota_seconda_read_ok(NO[i]));
	}
}

/* Il segno aggiornamento.in_corso letto da dwboot (dwboot_ota.h): µs dall'accensione nella prima
 * riga, età massima 2 minuti, mai più nuovo di adesso né più vecchio della partenza di dwboot. */
TEST(test_dwboot_segno)
{
	const unsigned long long MAX = DW_OTA_IN_CORSO_MAX_US;
	unsigned long long eta = 0;
	CHECK(MAX == 120000000ULL);
	CHECK(dw_ota_segno_stato("5000000\n", 8, 6000000, 0, MAX, &eta) == DW_OTA_SEGNO_RECENTE);
	CHECK(eta == 1000000);
	static const char LUNGO[] = "5000000\nda=otaprova seconda prova2d\n";
	eta = 0;
	CHECK(dw_ota_segno_stato(LUNGO, (int)strlen(LUNGO), 6000000, 0, MAX, &eta) == DW_OTA_SEGNO_RECENTE);
	CHECK(eta == 1000000);
	eta = 0;
	CHECK(dw_ota_segno_stato("5000000\r\n", 9, 6000000, 0, MAX, &eta) == DW_OTA_SEGNO_RECENTE);
	CHECK(eta == 1000000);
	/* età al limite */
	eta = 0;
	CHECK(dw_ota_segno_stato("1000000\n", 8, 1000000 + 119999999ULL, 0, MAX, &eta) == DW_OTA_SEGNO_RECENTE);
	CHECK(eta == 119999999ULL);
	CHECK(dw_ota_segno_stato("1000000\n", 8, 1000000 + 120000000ULL, 0, MAX, &eta) == DW_OTA_SEGNO_VECCHIO);
	/* più nuovo di adesso (accensione precedente) o più vecchio della partenza di dwboot */
	CHECK(dw_ota_segno_stato("7000000\n", 8, 6000000, 0, MAX, &eta) == DW_OTA_SEGNO_VECCHIO);
	CHECK(dw_ota_segno_stato("5000000\n", 8, 6000000, 5000001, MAX, &eta) == DW_OTA_SEGNO_VECCHIO);
	CHECK(dw_ota_segno_stato("5000000\n", 8, 6000000, 5000000, MAX, &eta) == DW_OTA_SEGNO_RECENTE);
	/* illeggibili */
	CHECK(dw_ota_segno_stato(0, 8, 6000000, 0, MAX, &eta) == DW_OTA_SEGNO_ILLEGGIBILE);
	CHECK(dw_ota_segno_stato("5000000\n", 0, 6000000, 0, MAX, &eta) == DW_OTA_SEGNO_ILLEGGIBILE);
	CHECK(dw_ota_segno_stato("5000000\n", -1, 6000000, 0, MAX, &eta) == DW_OTA_SEGNO_ILLEGGIBILE);
	CHECK(dw_ota_segno_stato("abc", 3, 6000000, 0, MAX, &eta) == DW_OTA_SEGNO_ILLEGGIBILE);
	CHECK(dw_ota_segno_stato(" 123", 4, 6000000, 0, MAX, &eta) == DW_OTA_SEGNO_ILLEGGIBILE);
	CHECK(dw_ota_segno_stato("12a", 3, 6000000, 0, MAX, &eta) == DW_OTA_SEGNO_ILLEGGIBILE);
	CHECK(dw_ota_segno_stato("12345678901234567890\n", 21, ~0ULL, 0, MAX, &eta) == DW_OTA_SEGNO_ILLEGGIBILE);
	CHECK(dw_ota_segno_stato("1234567890123456789\n", 20, 1234567890123456789ULL + 5, 0, MAX, &eta) ==
	      DW_OTA_SEGNO_RECENTE); /* 19 cifre: ancora valido */
	/* senza a capo: tutto il buffer è il numero */
	eta = 0;
	CHECK(dw_ota_segno_stato("123", 3, 6000000, 0, MAX, &eta) == DW_OTA_SEGNO_RECENTE);
	CHECK(eta == 6000000 - 123);
	/* solo le prime n cifre contano (il resto del buffer non letto) */
	CHECK(dw_ota_segno_stato("5000000x", 7, 6000000, 0, MAX, &eta) == DW_OTA_SEGNO_RECENTE);
	/* età non chiesta: puntatore nullo, nessun crash */
	CHECK(dw_ota_segno_stato("5000000\n", 8, 6000000, 0, MAX, 0) == DW_OTA_SEGNO_RECENTE);
}

/* Regola a) di dwboot (dw_ota_attesa): solo DW_OTA_ATTESA_SI ferma la riapertura. dwboot 13: DRMW00002 viva
 * (in elenco o sospesa) = sempre attesa, qualunque sia il segno; vista e poi chiusa davvero = 5 controlli e
 * poi Dreamware; incerta, o chiusa e mai vista = le regole di dwboot 11 (il segno da solo vale nei primi 10
 * controlli senza Dreamware o se DRMW00002 è comparsa). Oltre 2400 controlli si torna comunque alla
 * sorveglianza di prima. Argomenti: stato di DRMW00002, controlli da quando non è presente, controlli di
 * fila chiusa, attesa del ripristino, segno recente, vista da quando Dreamware non c'è, controlli senza
 * Dreamware. */
TEST(test_dwboot_attesa)
{
	const int V = DW_APP_VIVA, C = DW_APP_CHIUSA, I = DW_APP_INCERTA;
	CHECK(DW_OTA_UPD_GRACE_SCANS == 3);
	CHECK(DW_OTA_SEGNO_SOLO_SCANS == 10);
	CHECK(DW_OTA_AGG_FINE_SCANS == 5);
	CHECK(DW_OTA_ATTESA_MAX_SCANS == 2400);
	/* il tetto sta sopra il guardiano più lungo di DRMW00002 (1900 + 120 s) */
	CHECK(DW_OTA_ATTESA_MAX_SCANS > 1900 + 120);
	/* attendi con blocchi=0 (app sospendibile): la prova, con ~30 s di margine, sta nei 2 minuti del segno
	 * (serve ancora con dwboot 11 e 12, che il client accetta) */
	CHECK(OTA_SECONDA_SENZA_BLOCCHI_MAX_S * 1000000ULL + 30000000ULL <= DW_OTA_IN_CORSO_MAX_US);
	/* stato incerto: le regole di dwboot 11, uguali a prima */
	CHECK(dw_ota_attesa(I, 1000, 0, 0, 0, 0, 3) == DW_OTA_ATTESA_NO);
	CHECK(dw_ota_attesa(I, 3, 0, 0, 0, 1, 30) == DW_OTA_ATTESA_NO);
	CHECK(dw_ota_attesa(I, 0, 0, 0, 0, 1, 3) == DW_OTA_ATTESA_SI);
	CHECK(dw_ota_attesa(I, 2, 0, 0, 0, 1, 30) == DW_OTA_ATTESA_SI);
	CHECK(dw_ota_attesa(I, 1000, 0, 1, 0, 0, 3) == DW_OTA_ATTESA_SI); /* attesa dopo il ripristino */
	CHECK(dw_ota_attesa(I, 1000, 0, 0, 1, 0, 3) == DW_OTA_ATTESA_SI);
	CHECK(dw_ota_attesa(I, 1000, 0, 0, 1, 0, 9) == DW_OTA_ATTESA_SI);
	CHECK(dw_ota_attesa(I, 1000, 0, 0, 1, 0, 10) == DW_OTA_ATTESA_SEGNO_IGNORATO);
	CHECK(dw_ota_attesa(I, 1000, 0, 0, 1, 0, 12) == DW_OTA_ATTESA_SEGNO_IGNORATO);
	CHECK(dw_ota_attesa(I, 50, 0, 0, 1, 1, 60) == DW_OTA_ATTESA_SI);
	CHECK(dw_ota_attesa(I, 1000, 0, 0, 1, 1, 100) == DW_OTA_ATTESA_SI);
	CHECK(dw_ota_attesa(I, 50, 0, 0, 0, 1, 120) == DW_OTA_ATTESA_NO);
	/* viva, in elenco o sospesa: mai Dreamware sopra (prova 5a: standby con il segno di 146 s; 5b: tasto PS
	 * senza blocchi), con o senza segno, vista o no */
	CHECK(dw_ota_attesa(V, 0, 0, 0, 0, 1, 146) == DW_OTA_ATTESA_SI);
	CHECK(dw_ota_attesa(V, 0, 0, 0, 0, 0, 3) == DW_OTA_ATTESA_SI);
	CHECK(dw_ota_attesa(V, 0, 0, 0, 1, 1, 30) == DW_OTA_ATTESA_SI);
	CHECK(dw_ota_attesa(V, 0, 0, 0, 0, 1, 2399) == DW_OTA_ATTESA_SI);
	/* vista e poi chiusa davvero: 5 controlli, poi Dreamware anche con il segno recente (prova 2d-c: con
	 * dwboot 11 si aspettavano i 2 minuti del segno) */
	CHECK(dw_ota_attesa(C, 1, 1, 0, 1, 1, 31) == DW_OTA_ATTESA_SI);
	CHECK(dw_ota_attesa(C, 4, 4, 0, 1, 1, 34) == DW_OTA_ATTESA_SI);
	CHECK(dw_ota_attesa(C, 5, 5, 0, 1, 1, 35) == DW_OTA_ATTESA_FINITA);
	CHECK(dw_ota_attesa(C, 7, 7, 0, 0, 1, 37) == DW_OTA_ATTESA_FINITA);
	CHECK(dw_ota_attesa(C, 7, 7, 0, 0, 1, 37) != DW_OTA_ATTESA_SI);
	/* chiusa e mai vista (DRMW00002 non ancora partita, o lancio perso): le regole del segno */
	CHECK(dw_ota_attesa(C, 1000, 3, 0, 1, 0, 3) == DW_OTA_ATTESA_SI);
	CHECK(dw_ota_attesa(C, 1000, 9, 0, 1, 0, 9) == DW_OTA_ATTESA_SI);
	CHECK(dw_ota_attesa(C, 1000, 10, 0, 1, 0, 10) == DW_OTA_ATTESA_SEGNO_IGNORATO);
	CHECK(dw_ota_attesa(C, 1000, 3, 0, 0, 0, 3) == DW_OTA_ATTESA_NO);
	/* dopo l'apertura del ripristino: attesa finché non compare (o finisce l'attesa) */
	CHECK(dw_ota_attesa(C, 1000, 1, 15, 0, 0, 3) == DW_OTA_ATTESA_SI);
	CHECK(dw_ota_attesa(C, 1000, 20, 1, 0, 0, 20) == DW_OTA_ATTESA_SI);
	CHECK(dw_ota_attesa(C, 1000, 20, 0, 0, 0, 20) == DW_OTA_ATTESA_NO);
	/* tetto: oltre ~40 minuti senza Dreamware si torna alla sorveglianza, anche con DRMW00002 viva */
	CHECK(dw_ota_attesa(V, 0, 0, 0, 1, 1, 2400) == DW_OTA_ATTESA_TROPPO_LUNGA);
	CHECK(dw_ota_attesa(I, 0, 0, 5, 1, 1, 5000) == DW_OTA_ATTESA_TROPPO_LUNGA);
	CHECK(dw_ota_attesa(C, 3, 3, 0, 1, 1, 2400) == DW_OTA_ATTESA_TROPPO_LUNGA);
	/* fine di un aggiornamento, controllo per controllo: DRMW00002 viva 40 controlli (in elenco, poi sospesa
	 * col tasto PS), poi chiusa; Dreamware non torna. Si aspetta finché è viva e per 5 controlli dopo. */
	unsigned absent = 1000, chiusa = 0, primo_no = 0;
	for (unsigned g = 1; g <= 60 && !primo_no; g++) {
		int st = g <= 40 ? V : C;
		absent = st == V ? 0 : absent + 1;
		chiusa = st == C ? chiusa + 1 : 0;
		if (dw_ota_attesa(st, absent, chiusa, 0, 0, 1, g) != DW_OTA_ATTESA_SI)
			primo_no = g;
	}
	CHECK(primo_no == 40 + DW_OTA_AGG_FINE_SCANS);
	/* lo stesso con le assenze di Dreamware come nella sorveglianza (la regola a) si guarda solo a 3 assenze e
	 * un'attesa le azzera): Dreamware si riapre da 5 a 7 controlli dopo la chiusura di DRMW00002, secondo dove
	 * sono le 3 assenze quando DRMW00002 si chiude */
	unsigned min = 1000, max = 0;
	for (int fase = 0; fase < 3; fase++) {
		unsigned ua = 1000, uc = 0, riapre = 0;
		int a = fase;
		for (unsigned g = 1; g <= 80 && !riapre; g++) {
			int st = g <= 40 ? V : C;
			ua = st == V ? 0 : ua + 1;
			uc = st == C ? uc + 1 : 0;
			a = dw_assenze(a, C); /* Dreamware chiuso per tutta la prova */
			if (dw_riapri(a)) {
				if (dw_ota_attesa(st, ua, uc, 0, 0, 1, g) == DW_OTA_ATTESA_SI)
					a = 0;
				else
					riapre = g - 40;
			}
		}
		if (riapre < min)
			min = riapre;
		if (riapre > max)
			max = riapre;
	}
	CHECK(min == 5);
	CHECK(max == 7);
}

/* dwboot 13: stato di un'app fuori dall'elenco (dw_app_stato) con i valori misurati da dwboot 12 sul 3.65
 * (registri M0-M4: ricerca per nome riuscita = 0x0 e un pid, ultimo pid vivo = 0x0 e il titolo; l'unico caso
 * misto visto è un'app che parte), il contatore delle assenze di Dreamware (dw_assenze) e la decisione della
 * riapertura (dw_riapri). */
TEST(test_dwboot_app_stato)
{
	const int V = DW_APP_VIVA, C = DW_APP_CHIUSA, I = DW_APP_INCERTA;
	const int NF = DW_APPMGR_NON_TROVATA, SP = DW_APPMGR_PID_SPARITO, ALTRO = (int)0x80800001u;
	const int S = DW_NOME_STESSO, A = DW_NOME_ALTRO, VU = DW_NOME_VUOTO;
	const int PID = 0x00032f9d, PROVV = 0x00060004; /* misurati: pid in elenco e pid provvisorio di un'app che parte */
	CHECK(NF == (int)0x80802012u);
	CHECK(SP == (int)0x80802002u);
	CHECK(NF < 0 && SP < 0);
	CHECK(V != C && V != I && C != I);
	CHECK(S != A && S != VU && A != VU);
	/* i valori misurati danno lo stesso stato per Dreamware (d = 0) e per DRMW00002 (d = 1) */
	for (int d = 0; d <= 1; d++) {
		/* in elenco: viva, qualunque cosa dicano le altre chiamate */
		CHECK(dw_app_stato(1, NF, -1, 1, SP, A, d) == V);
		CHECK(dw_app_stato(1, ALTRO, -1, 0, 0, A, d) == V);
		/* M1-M4: sospesa (standby, tasto PS) o in crash col messaggio su: il pid per nome, l'ultimo pid col titolo */
		CHECK(dw_app_stato(0, 0, PID, 1, 0, S, d) == V);
		/* app che parte: per nome un pid provvisorio, l'ultimo pid (processo vecchio) sparito o mai visto */
		CHECK(dw_app_stato(0, 0, PROVV, 1, SP, A, d) == V);
		CHECK(dw_app_stato(0, 0, PROVV, 0, 0, A, d) == V);
		/* 0x0 per nome senza pid, ma l'ultimo pid col titolo */
		CHECK(dw_app_stato(0, 0, -1, 1, 0, S, d) == V);
		/* chiusa davvero (uscita, passaggio all'altra app, fine, OK al messaggio di crash): 0x80802012 e 0x80802002 */
		CHECK(dw_app_stato(0, NF, -1, 1, SP, A, d) == C);
		CHECK(dw_app_stato(0, NF, -1, 0, 0, A, d) == C);  /* ultimo pid mai visto (DRMW00002 mai partita) */
		CHECK(dw_app_stato(0, NF, -1, 1, 0, VU, d) == C); /* nome vuoto */
		CHECK(dw_app_stato(0, NF, -1, 1, 0, A, d) == C);  /* pid riusato da un'altra app */
		CHECK(dw_app_stato(0, NF, -1, 1, SP, S, d) == C); /* con l'errore il nome non conta */
		/* chiusa solo con i codici misurati: un altro errore sull'ultimo pid non basta (per DRMW00002 abiliterebbe
		 * la fine dell'aggiornamento senza il segno) */
		CHECK(dw_app_stato(0, NF, -1, 1, (int)0x80010002u, A, d) == I);
		CHECK(dw_app_stato(0, ALTRO, -1, 0, 0, A, d) == I);
		CHECK(dw_app_stato(0, ALTRO, -1, 1, SP, A, d) == I);
		CHECK(dw_app_stato(0, SP, -1, 1, SP, A, d) == I); /* per nome solo 0x80802012 dice "chiusa" */
	}
	/* Dreamware, regola stretta: codici mai visti = incerta, cioè come dwboot 11 (riapertura dopo 3 assenze, innocua
	 * con Dreamware vivo); mai "vivo" senza scadenza per un codice inatteso */
	CHECK(dw_app_stato(0, 0x40010003, 0x40010003, 1, 0, S, 0) == I); /* ritorno positivo per nome */
	CHECK(dw_app_stato(0, 0, -1, 1, SP, A, 0) == I);                  /* 0x0 per nome senza pid né conferma */
	CHECK(dw_app_stato(0, 0, 0, 0, 0, A, 0) == I);
	CHECK(dw_app_stato(0, NF, -1, 1, 0, S, 0) == I);    /* misto: per nome no, ultimo pid sì */
	CHECK(dw_app_stato(0, ALTRO, -1, 1, 0, S, 0) == I);
	CHECK(dw_app_stato(0, NF, -1, 1, 5, S, 0) == I);    /* ritorno positivo sull'ultimo pid */
	/* DRMW00002, viva nel dubbio (mai Dreamware sopra l'aggiornamento, entro i ~40 minuti): basta che una delle due
	 * ricerche la trovi ancora */
	CHECK(dw_app_stato(0, 0x40010003, 0x40010003, 1, 0, S, 1) == V);
	CHECK(dw_app_stato(0, 0, -1, 1, SP, A, 1) == V);
	CHECK(dw_app_stato(0, NF, -1, 1, 0, S, 1) == V);
	CHECK(dw_app_stato(0, ALTRO, -1, 1, 0, S, 1) == V);
	CHECK(dw_app_stato(0, NF, -1, 1, 5, S, 1) == V);
	/* assenze di Dreamware: contano solo chiuso e incerto, vivo azzera */
	CHECK(dw_assenze(0, V) == 0);
	CHECK(dw_assenze(2, V) == 0);
	CHECK(dw_assenze(0, C) == 1);
	CHECK(dw_assenze(2, C) == 3);
	CHECK(dw_assenze(2, I) == 3);
	/* riapertura (dw_riapri): dopo 3 assenze, anche dopo un crash visto (dwboot 15: le assenze contano dall'OK,
	 * il processo in crash col messaggio su è vivo e le azzera). dwboot 13 apriva al primo controllo dopo OK,
	 * dwboot 14 al primo ma non prima del 2º dal crash: l'apertura nello stesso secondo dell'OK si perdeva */
	CHECK(DW_ASSENZE_SCANS == 3);
	CHECK(!dw_riapri(0));
	CHECK(!dw_riapri(1)); /* il primo controllo chiuso non basta, neanche dopo un crash */
	CHECK(!dw_riapri(2));
	CHECK(dw_riapri(3));
	CHECK(dw_riapri(4)); /* dopo un controllo d'attesa col messaggio ancora su (dw_crash_su_aspetta) */
	/* M1: standby di 20 s con Dreamware davanti (21 controlli fuori dall'elenco, processo vivo): mai le 3
	 * assenze della riapertura */
	int a = 0, max = 0;
	for (int i = 0; i < 21; i++) {
		a = dw_assenze(a, dw_app_stato(0, 0, PID, 1, 0, S, 0));
		if (a > max)
			max = a;
	}
	CHECK(max == 0);
	/* dopo un crash, con Dreamware chiuso davvero dall'OK: assenze 1 e 2 no, 3 sì, qualunque sia la distanza dal
	 * crash (su = controlli col messaggio su prima dell'OK; su = 0: OK subito, il caso delle aperture perse) */
	for (int su = 0; su <= 60; su++) {
		a = 0;
		for (int i = 0; i < su; i++)
			a = dw_assenze(a, dw_app_stato(0, 0, PID, 1, 0, S, 0)); /* messaggio su: vivo */
		int r[4] = {0};
		for (int k = 1; k <= 3; k++) {
			a = dw_assenze(a, dw_app_stato(0, NF, -1, 1, SP, A, 0)); /* OK premuto: chiuso davvero */
			r[k] = dw_riapri(a);
		}
		CHECK(!r[1] && !r[2] && r[3]);
	}
	/* incerto come prima (come dwboot 11): conta fra le assenze, 3 di fila, anche mescolato con chiuso */
	a = dw_assenze(0, I);
	CHECK(!dw_riapri(a));
	a = dw_assenze(a, I);
	CHECK(!dw_riapri(a));
	a = dw_assenze(a, I);
	CHECK(dw_riapri(a));
	a = dw_assenze(0, dw_app_stato(0, ALTRO, -1, 1, SP, A, 0)); /* OK, poi un controllo incerto */
	CHECK(!dw_riapri(a));
	a = dw_assenze(a, dw_app_stato(0, NF, -1, 1, SP, A, 0));
	CHECK(a == 2);
	CHECK(!dw_riapri(a));
	a = dw_assenze(a, dw_app_stato(0, NF, -1, 1, SP, A, 0));
	CHECK(dw_riapri(a));
	/* M4: crash visto al controllo 0, messaggio su 47 controlli (vivo), poi OK (chiuso): con o senza il crash
	 * visto la riapertura al 3º controllo dopo OK */
	a = 0;
	int riapre = 0;
	for (int i = 1; i <= 60 && !riapre; i++) {
		int st = i <= 47 ? dw_app_stato(0, 0, PID, 1, 0, S, 0) : dw_app_stato(0, NF, -1, 1, SP, A, 0);
		a = dw_assenze(a, st);
		if (dw_riapri(a))
			riapre = i;
	}
	CHECK(riapre == 50);
	/* prove sulla Slim (dwboot 13 e 14): crash visto al controllo 0, OK dopo su controlli col messaggio su, poi
	 * Dreamware chiuso. L'apertura arriva sempre al 3º controllo dopo OK (~2-3 s), mai nello stesso secondo
	 * dell'OK (il 1º controllo col processo sparito: lì si perdeva) */
	for (int su = 0; su <= 30; su++) {
		a = 0;
		riapre = 0;
		for (int i = 1; i <= 60 && !riapre; i++) {
			int st = i <= su ? dw_app_stato(0, 0, PID, 1, 0, S, 0) : dw_app_stato(0, NF, -1, 1, SP, A, 0);
			a = dw_assenze(a, st);
			if (dw_riapri(a))
				riapre = i;
		}
		CHECK(riapre == su + DW_ASSENZE_SCANS);
	}
	/* OK e "Avvia" prima del 3º controllo dopo OK: Dreamware si trova per nome (vivo), le assenze ripartono e
	 * dwboot non apre niente */
	a = dw_assenze(0, dw_app_stato(0, NF, -1, 1, SP, A, 0));
	a = dw_assenze(a, dw_app_stato(0, NF, -1, 1, SP, A, 0));
	CHECK(!dw_riapri(a));
	a = dw_assenze(a, dw_app_stato(0, 0, PROVV, 1, SP, A, 0));
	CHECK(a == 0);
	CHECK(!dw_riapri(a));
}

/* dwboot 13: crash con il messaggio di Sony su (dw_crash_app), dallo stato del core dump misurato da dwboot
 * 12: ritorno 0x0 e il pid dell'app finché c'è il messaggio, 0x80802013 senza crash e dopo OK. L'ultimo pid
 * vale solo se la ricerca per nome non trova niente. */
TEST(test_dwboot_crash)
{
	const int P = 0x00112e7f, Q = 0x00060004, NESSUNO = (int)0x80802013u; /* P: pid del crash misurato in M4 */
	CHECK(dw_crash_app(0, P, P, -1)); /* pid trovato per nome (aperta ma mai vista in elenco) */
	CHECK(dw_crash_app(0, P, P, P));  /* M4: per nome e ultimo pid */
	CHECK(dw_crash_app(0, P, P, Q));
	CHECK(dw_crash_app(0, P, -1, P)); /* per nome niente: l'ultimo pid visto in elenco */
	/* per nome un altro processo vivo (Dreamware riaperto): il core dump del pid vecchio non è suo */
	CHECK(!dw_crash_app(0, P, Q, P));
	CHECK(!dw_crash_app(NESSUNO, P, P, P)); /* niente crash, o dopo OK */
	CHECK(!dw_crash_app(1, P, P, P));       /* solo il ritorno 0x0 */
	CHECK(!dw_crash_app(0, Q, P, -1));      /* crash di un altro processo */
	CHECK(!dw_crash_app(0, Q, -1, -1));
	CHECK(!dw_crash_app(0, 0, 0, 0));       /* buffer azzerato */
	CHECK(!dw_crash_app(0, -1, -1, -1));
	CHECK(!dw_crash_app(0, P, -1, -1));     /* pid dell'app non noto */
	/* dwboot 14: prima di aprire dopo un crash, messaggio ancora su per la shell (dw_crash_su_aspetta): si aspetta,
	 * al massimo 3 controlli, poi si apre lo stesso */
	CHECK(DW_CRASH_SU_MAX_SCANS == 3);
	CHECK(dw_crash_su_aspetta(0, 0));
	CHECK(dw_crash_su_aspetta(0, 2));
	CHECK(!dw_crash_su_aspetta(0, 3));
	CHECK(!dw_crash_su_aspetta(NESSUNO, 0)); /* misura M4: dopo OK 0x80802013 */
	CHECK(!dw_crash_su_aspetta(1, 0));       /* non letto */
	unsigned attese = 0, apre = 0;
	for (unsigned g = 1; g <= 10 && !apre; g++) {
		if (dw_crash_su_aspetta(0, attese))
			attese++;
		else
			apre = g;
	}
	CHECK(apre == 4 && attese == 3);
}

/* Rete di sicurezza (dw_vivo_fermo): Dreamware vivo fuori dall'elenco senza nessun messaggio di crash per
 * DW_VIVO_MAX_SCANS controlli conta come incerto (come dwboot 11). */
TEST(test_dwboot_vivo_fermo)
{
	const int V = DW_APP_VIVA, C = DW_APP_CHIUSA, I = DW_APP_INCERTA, NESSUNO = (int)0x80802013u;
	CHECK(DW_VIVO_MAX_SCANS == 300);
	/* più lungo dei 47 s del messaggio di crash misurato e di uno standby di prova, molto più corto dei ~40 minuti */
	CHECK(DW_VIVO_MAX_SCANS > 60 && DW_VIVO_MAX_SCANS < DW_OTA_ATTESA_MAX_SCANS);
	CHECK(dw_vivo_fermo(7, 1, V, 0, NESSUNO) == 0); /* in elenco */
	CHECK(dw_vivo_fermo(7, 0, C, 0, NESSUNO) == 0); /* chiuso */
	CHECK(dw_vivo_fermo(7, 0, I, 0, NESSUNO) == 0); /* incerto: già come dwboot 11 */
	CHECK(dw_vivo_fermo(7, 0, V, 0, NESSUNO) == 8);
	CHECK(dw_vivo_fermo(7, 0, V, 0, 1) == 8);  /* core dump non letto */
	CHECK(dw_vivo_fermo(7, 0, V, 1, NESSUNO) == 7); /* crash visto: si aspetta l'OK, senza limite */
	CHECK(dw_vivo_fermo(7, 0, V, 0, 0) == 7);       /* messaggio di crash su (anche con un pid diverso) */
	CHECK(dw_vivo_fermo(DW_VIVO_MAX_SCANS, 0, V, 0, NESSUNO) == DW_VIVO_MAX_SCANS);
	/* standby di 20 s (M1): mai la rete; sospeso senza fine: la rete al controllo 300 */
	unsigned n = 0, quando = 0;
	for (unsigned i = 1; i <= 1000 && !quando; i++) {
		n = dw_vivo_fermo(n, 0, V, 0, NESSUNO);
		if (i == 21)
			CHECK(n == 21);
		if (n >= DW_VIVO_MAX_SCANS)
			quando = i;
	}
	CHECK(quando == DW_VIVO_MAX_SCANS);
	/* messaggio di crash su per 1000 controlli (pid non riconosciuto): la rete non scatta */
	n = 0;
	for (unsigned i = 1; i <= 1000; i++)
		n = dw_vivo_fermo(n, 0, V, 0, 0);
	CHECK(n == 0);
}

/* Modello della regola b) di dwboot 13, 14 e 15 nella prova 4 (otaprova crashavvio), con le funzioni di
 * dwboot_ota.h: ogni crash si vede col messaggio di Sony su e conta subito; l'utente preme OK dopo su controlli
 * col messaggio su e dwboot decide al 3º controllo con Dreamware chiuso (dwboot 15, come una chiusura normale),
 * oppure l'utente ha già premuto "Avvia" (bit k-1 di avvia_prima: Dreamware già in avvio, trovato per nome,
 * nessuna decisione). dopo_exit: si comincia con un'uscita pulita (riapertura contata) invece che dall'apertura
 * all'accensione (che non conta). Torna il crash al cui OK si apre il ripristino (0 = mai entro n crash, -1 =
 * dwboot non decide al controllo atteso). */
static int modello_prova4(int n, unsigned avvia_prima, int dopo_exit, int su)
{
	const int V = DW_APP_VIVA, C = DW_APP_CHIUSA;
	unsigned relaunches = dopo_exit ? 1 : 0;
	for (int k = 1; k <= n; k++) {
		relaunches++; /* crash k visto col messaggio su (controllo 0) */
		int crash_pend = 1;
		if (avvia_prima & (1u << (k - 1))) {
			if (dw_assenze(0, V) != 0)
				return -1;
			continue; /* Dreamware in elenco: crash_pend azzerato, il crash resta contato */
		}
		/* su controlli col messaggio su (vivo), poi Dreamware chiuso davvero fino alla decisione */
		int absent = 0, controlli = 0;
		for (int i = 0; i < su; i++)
			absent = dw_assenze(absent, V);
		do {
			absent = dw_assenze(absent, C);
			controlli++;
		} while (!dw_riapri(absent) && controlli < 10);
		if (controlli != DW_ASSENZE_SCANS)
			return -1;
		if (dw_riaperture_prima(relaunches, crash_pend) >= DW_RIAPERTURE_MAX)
			return k;
		/* "messaggio di crash chiuso: riapro Dreamware": la riapertura non conta */
	}
	return 0;
}

TEST(test_dwboot_regola_b)
{
	CHECK(DW_RIAPERTURE_MAX == 3);
	CHECK(dw_riaperture_prima(0, 0) == 0);
	CHECK(dw_riaperture_prima(3, 0) == 3);
	CHECK(dw_riaperture_prima(1, 1) == 0);
	CHECK(dw_riaperture_prima(4, 1) == 3);
	CHECK(dw_riaperture_prima(0, 1) == 0);
	/* con OK subito (su = 0, T5) o dopo ~20 controlli (T4): gli stessi numeri */
	for (int su = 0; su <= 20; su += 20) {
		/* i numeri di dwboot 11 (e del client: "4 crash dopo un riavvio, 3 dopo exit") */
		CHECK(modello_prova4(6, 0, 0, su) == 4);
		CHECK(modello_prova4(6, 0, 1, su) == 3);
		CHECK(modello_prova4(3, 0, 0, su) == 0); /* crashavvio 3 dopo un riavvio: niente ripristino */
		CHECK(modello_prova4(3, 0, 1, su) == 3);
		/* "Avvia" premuto prima di dwboot ai crash 1-3: il crash conta lo stesso, ripristino al 4º (con dwboot 13
		 * prima della revisione: mai) */
		CHECK(modello_prova4(6, 0x7u, 0, su) == 4);
		/* "Avvia" prima di dwboot ai crash 4 e 5: il ripristino al primo OK in cui dwboot arriva prima */
		CHECK(modello_prova4(6, 0x18u, 0, su) == 6);
		/* l'utente sempre prima: nessuna decisione di dwboot, nessun ripristino (resta "Avvia" a mano) */
		CHECK(modello_prova4(6, 0x3fu, 0, su) == 0);
	}
}

/* dwboot 13: aperture perse (dw_riprova): 10 controlli senza l'app, poi di nuovo, al massimo 3 volte in più.
 * dwboot 14: 3 controlli per la prima verifica dell'apertura che segue un crash, 10 per i nuovi tentativi
 * (dw_riprova_soglia). */
TEST(test_dwboot_riprova)
{
	const unsigned N = DW_RIPROVA_SCANS, K = DW_RIPROVA_SCANS_DOPO_OK;
	CHECK(DW_RIPROVA_SCANS == 10);
	CHECK(DW_RIPROVA_SCANS_DOPO_OK == 3);
	CHECK(DW_RIPROVA_MAX == 3);
	CHECK(dw_riprova_soglia(0, 0) == 10);
	CHECK(dw_riprova_soglia(1, 0) == 3);
	CHECK(dw_riprova_soglia(1, 1) == 10); /* i nuovi tentativi: 10 anche dopo un crash */
	CHECK(dw_riprova_soglia(1, 3) == 10);
	CHECK(dw_riprova_soglia(0, 2) == 10);
	CHECK(dw_riprova(1, 1, 0, N) == DW_RIPROVA_COMPARSA);
	CHECK(dw_riprova(1, 50, 3, N) == DW_RIPROVA_COMPARSA);
	CHECK(dw_riprova(0, 1, 0, N) == DW_RIPROVA_ASPETTA);
	CHECK(dw_riprova(0, 9, 0, N) == DW_RIPROVA_ASPETTA);
	CHECK(dw_riprova(0, 10, 0, N) == DW_RIPROVA_SI);
	CHECK(dw_riprova(0, 10, 2, N) == DW_RIPROVA_SI);
	CHECK(dw_riprova(0, 10, 3, N) == DW_RIPROVA_BASTA);
	CHECK(dw_riprova(0, 9, 3, N) == DW_RIPROVA_ASPETTA);
	/* con la soglia di 3 controlli: stessi tentativi */
	CHECK(dw_riprova(1, 1, 0, K) == DW_RIPROVA_COMPARSA);
	CHECK(dw_riprova(0, 1, 0, K) == DW_RIPROVA_ASPETTA);
	CHECK(dw_riprova(0, 2, 0, K) == DW_RIPROVA_ASPETTA);
	CHECK(dw_riprova(0, 3, 0, K) == DW_RIPROVA_SI);
	CHECK(dw_riprova(0, 3, 2, K) == DW_RIPROVA_SI);
	CHECK(dw_riprova(0, 3, 3, K) == DW_RIPROVA_BASTA);
	CHECK(dw_riprova(0, 2, 3, K) == DW_RIPROVA_ASPETTA);
	/* soglia fuori misura: come dwboot 13 (10 controlli) */
	CHECK(dw_riprova(0, 3, 0, 0) == DW_RIPROVA_ASPETTA);
	CHECK(dw_riprova(0, 10, 0, 0) == DW_RIPROVA_SI);
	CHECK(dw_riprova(0, 10, 0, 99) == DW_RIPROVA_SI);
	CHECK(dw_riprova(0, 9, 0, 99) == DW_RIPROVA_ASPETTA);
	/* apertura persa per sempre: 3 aperture in più, poi basta, dopo 40 controlli (dopo un crash 33: il primo
	 * tentativo dopo 3, gli altri dopo 10) */
	for (int dopo = 0; dopo <= 1; dopo++) {
		unsigned scans = 0, prove = 0, aperture = 0, fine = 0, primo = 0;
		for (unsigned i = 1; i <= 100 && !fine; i++) {
			int d = dw_riprova(0, ++scans, prove, dw_riprova_soglia(dopo, prove));
			if (d == DW_RIPROVA_SI) {
				if (!primo)
					primo = i;
				prove++;
				scans = 0;
				aperture++;
			} else if (d == DW_RIPROVA_BASTA) {
				fine = i;
			}
		}
		CHECK(aperture == 3);
		CHECK(primo == (dopo ? 3u : 10u));
		CHECK(fine == (dopo ? 33u : 40u));
	}
	/* l'app compare 3 controlli dopo il secondo tentativo: fine, nessuna apertura in più */
	unsigned scans = 0, prove = 0, aperture = 0, fine = 0;
	for (unsigned i = 1; i <= 100 && !fine; i++) {
		int comparsa = prove == 2 && scans >= 2;
		scans++;
		int d = dw_riprova(comparsa, scans, prove, N);
		if (d == DW_RIPROVA_SI) {
			prove++;
			scans = 0;
			aperture++;
		} else if (d != DW_RIPROVA_ASPETTA) {
			fine = i;
			CHECK(d == DW_RIPROVA_COMPARSA);
		}
	}
	CHECK(aperture == 2);
	CHECK(fine == 23);
}

/* Modello di dwboot 15 dopo una chiusura di Dreamware, controllo per controllo come nella sorveglianza: al
 * controllo 0 crash visto (crash = 1) o Dreamware in elenco, poi su controlli vivo (messaggio di crash su, o in
 * elenco), poi chiuso davvero per sempre (OK premuto, o uscita) e tutte le aperture di dwboot si perdono. In
 * *apre il controllo dell'apertura contato dal primo con Dreamware chiuso (1 = il primo), in t[] quelli dei
 * nuovi tentativi (0 = mai), in *fine quello di "non comparso neanche dopo 3 tentativi" (0 = mai). */
static void modello_dopo_chiusura(int crash, int su, unsigned *apre, unsigned t[DW_RIPROVA_MAX], unsigned *fine)
{
	const int V = DW_APP_VIVA, C = DW_APP_CHIUSA;
	int absent = 0, crash_pend = crash, att = 0, att_crash = 0;
	unsigned scans = 0, prove = 0;
	*apre = *fine = 0;
	for (int k = 0; k < DW_RIPROVA_MAX; k++)
		t[k] = 0;
	for (int i = 0; i < su; i++)
		absent = dw_assenze(absent, V);
	for (unsigned g = 1; g <= 80 && !*fine; g++) {
		absent = dw_assenze(absent, C);
		if (att) {
			int d = dw_riprova(0, ++scans, prove, dw_riprova_soglia(att_crash, prove));
			if (d == DW_RIPROVA_SI) {
				t[prove++] = g;
				scans = 0;
			} else if (d == DW_RIPROVA_BASTA) {
				*fine = g;
			}
		} else if (dw_riapri(absent)) {
			*apre = g;
			att_crash = crash_pend;
			crash_pend = 0;
			att = 1;
		}
	}
}

/* Modello di un nuovo tentativo rimandato (prova T9, caso c): apertura al controllo 0 (att_crash: segue un
 * crash), Dreamware mai trovato, messaggio di crash di Sony di un crash non riconosciuto su fino al controllo ok
 * escluso. Torna il controllo del primo nuovo tentativo (0 = mai). */
static unsigned modello_rimando(int att_crash, unsigned ok)
{
	const int NESSUNO = (int)0x80802013u;
	unsigned scans = 0, prove = 0;
	int su = 0;
	for (unsigned g = 1; g <= 100; g++) {
		unsigned soglia = dw_riprova_soglia(att_crash, prove);
		if (dw_riprova(0, ++scans, prove, soglia) != DW_RIPROVA_SI)
			continue;
		int rim = dw_rimando(g < ok ? 0 : NESSUNO, su);
		if (rim == DW_RIMANDO_VIA)
			return g;
		su = rim == DW_RIMANDO_SU;
		scans = soglia - 1; /* come la sorveglianza: ricontrollo al prossimo controllo */
	}
	return 0;
}

/* Prove sulla Slim (2026-12-11): l'apertura chiesta nello stesso secondo dell'OK al messaggio di crash si perdeva
 * a qualunque distanza dal crash (dwboot 13 al 1º controllo dopo OK, dwboot 14 al 1º ma non prima del 2º dal
 * crash: persa 4 volte su 5), il nuovo tentativo 3 controlli dopo arrivava sempre. dwboot 15: dopo OK la prima
 * apertura al 3º controllo con Dreamware chiuso, come una chiusura normale; la prima verifica dopo un crash resta
 * di 3 controlli e i nuovi tentativi a 10. */
TEST(test_dwboot_dopo_ok)
{
	unsigned apre = 0, t[DW_RIPROVA_MAX], fine = 0;
	/* OK subito dopo il crash, dopo un controllo col messaggio su o dopo ~25 s (T4, T9): sempre apertura al 3º
	 * controllo chiuso (~2-3 s dopo OK), tentativi 3, poi 10 e 10 controlli dopo, fine 10 dopo l'ultimo: 33
	 * controlli dall'apertura */
	for (int su = 0; su <= 25; su++) {
		modello_dopo_chiusura(1, su, &apre, t, &fine);
		CHECK(apre == DW_ASSENZE_SCANS);
		CHECK(t[0] == 6 && t[1] == 16 && t[2] == 26);
		CHECK(fine == 36);
		CHECK(fine - apre == 33);
	}
	/* chiusura normale (uscita): apertura al 3º controllo, tutte le verifiche di 10 */
	modello_dopo_chiusura(0, 5, &apre, t, &fine);
	CHECK(apre == DW_ASSENZE_SCANS);
	CHECK(t[0] == 13 && t[1] == 23 && t[2] == 33);
	CHECK(fine - apre == 40);
	/* il ripristino aperto dopo OK si riprova prima che finisca la sua attesa, con ogni soglia di verifica */
	CHECK(DW_RIPRISTINO_ATTESA_SCANS == 15);
	CHECK(dw_riprova_soglia(1, 0) < DW_RIPRISTINO_ATTESA_SCANS);
	CHECK(dw_riprova_soglia(0, 0) < DW_RIPRISTINO_ATTESA_SCANS);
	CHECK(dw_riprova_soglia(1, 1) < DW_RIPRISTINO_ATTESA_SCANS);
	/* nuovo tentativo con il messaggio di crash di Sony (dw_rimando) */
	const int NESSUNO = (int)0x80802013u;
	CHECK(dw_rimando(0, 0) == DW_RIMANDO_SU);
	CHECK(dw_rimando(0, 1) == DW_RIMANDO_SU);
	CHECK(dw_rimando(NESSUNO, 1) == DW_RIMANDO_CHIUSO);
	CHECK(dw_rimando(NESSUNO, 0) == DW_RIMANDO_VIA);
	/* T9 (c): con il messaggio su alla verifica si ricontrolla a ogni controllo e il tentativo parte al 2º
	 * controllo con il messaggio giù, ~1-2 s dopo OK (dwboot 13: dopo un'altra verifica intera, da 1 a 10 s dopo
	 * OK, anche nel primo secondo) */
	for (unsigned ok = 11; ok <= 40; ok++)
		CHECK(modello_rimando(0, ok) == ok + 1);
	for (unsigned ok = 4; ok <= 40; ok++)
		CHECK(modello_rimando(1, ok) == ok + 1);
	/* messaggio chiuso prima della fine della verifica: nessun rimando, il tentativo alla fine della verifica
	 * (se l'OK cade proprio nel secondo prima, resta la corsa: fuori dalle decisioni il core dump non si legge) */
	CHECK(modello_rimando(0, 5) == 10);
	CHECK(modello_rimando(0, 10) == 10);
	CHECK(modello_rimando(1, 3) == 3);
}

/* Richiesta di ripristino di dwboot (dw_ota_ripristina_fresca): valida solo se scritta in questa
 * accensione da meno di 5 minuti. */
TEST(test_dwboot_ripristina_fresca)
{
	CHECK(DW_OTA_RIPRISTINA_MAX_S == 300);
	CHECK(dw_ota_ripristina_fresca(1, 80, 82));
	CHECK(dw_ota_ripristina_fresca(1, 80, 80));
	CHECK(dw_ota_ripristina_fresca(1, 80, 379));
	CHECK(!dw_ota_ripristina_fresca(1, 80, 380));
	CHECK(!dw_ota_ripristina_fresca(1, 80, 5000));
	/* dal futuro: accensione precedente */
	CHECK(!dw_ota_ripristina_fresca(1, 900, 40));
	/* riga s= mancante */
	CHECK(!dw_ota_ripristina_fresca(0, 80, 82));
	CHECK(!dw_ota_ripristina_fresca(0, 0, 0));
	/* il formato scritto da dwboot si legge con ota_kv_u64 */
	uint64_t s = 0;
	CHECK(ota_kv_u64("dwboot\ns=123\n", "s", &s));
	CHECK(s == 123);
	s = 7;
	CHECK(!ota_kv_u64("dwboot\n", "s", &s));
	CHECK(s == 7);
}

/* Righe di misura di dwboot 12 (dw_riga_misura): il client le salta nei conteggi di dwbootlog (dwboot 13
 * non le scrive più, ma un registro di dwboot 12 si può ancora leggere prima del riavvio). */
TEST(test_dwboot_riga_misura)
{
	CHECK(DW_DWBOOT_NUMERO == 15);
	CHECK(DW_DWBOOT_NUMERO >= DW_DWBOOT_MINIMO);
	CHECK(DW_DWBOOT_MINIMO == 11);
	/* le righe nuove di dwboot 13 non sono di misura (dwboot 14 non ne aggiunge, allunga solo "messaggio di crash
	 * chiuso"; dwboot 15 aggiunge la versione di Dreamware in fondo alla prima riga) */
	CHECK(!dw_riga_misura("[0,8 s] dwboot 15: partito, apertura attiva (Dreamware 0.2)"));
	CHECK(!dw_riga_misura("[29,3 s] messaggio di crash chiuso: riapro Dreamware (core dump 0x80802013, 3 controlli "
	                      "dal crash)"));
	CHECK(!dw_riga_misura("[38,3 s] Dreamware non comparso 3 controlli dopo l'apertura, riprovo (1 di 3): apertura "
	                      "di Dreamware 0x00000000 (per nome 0x80802012, ultimo pid 0x00112e7f errore 0x80802002)"));
	CHECK(!dw_riga_misura("[40,1 s] Dreamware fuori dall'elenco ma vivo (sospeso, Impostazioni o messaggio di "
	                      "crash): niente riapertura (per nome 0x00000000 pid 0x40010003, ultimo pid 0x40010003 "
	                      "stesso titolo)"));
	CHECK(!dw_riga_misura("[41,0 s] Dreamware in crash (core dump finito): aspetto che l'utente chiuda il messaggio "
	                      "di Sony (core dump 0x00000000 pid 0x40010003 avanzamento 100 finito 1)"));
	CHECK(dw_riga_misura("[12,3 s] misura: app lista 3 [NPXS10079] saltati 0"));
	CHECK(dw_riga_misura("[0,8 s] misura: alimentazione 0x80000000 (accensione premuta) alle 12,3 s"));
	CHECK(dw_riga_misura("misura: lancio di Dreamware 0x00000000 tornato in 12 ms"));
	CHECK(!dw_riga_misura("[12,3 s] Dreamware chiuso: apertura di Dreamware 0x00000000"));
	CHECK(!dw_riga_misura("[12,3 s] sorveglianza attiva (Impostazioni e riapertura)"));
	CHECK(!dw_riga_misura("[12,3 s]misura: senza spazio"));
	CHECK(!dw_riga_misura("[12,3 s misura: senza parentesi chiusa"));
	CHECK(!dw_riga_misura("[12,3 s] misura:senza spazio dopo"));
	CHECK(!dw_riga_misura("[12,3 s] nota: misura: in mezzo"));
	CHECK(!dw_riga_misura("misura"));
	CHECK(!dw_riga_misura(""));
	CHECK(!dw_riga_misura("["));
	CHECK(!dw_riga_misura(0));
}

/* Copia per il registro (ota_testo_utf8): UTF-8 valido passa, controlli e byte non validi diventano '?'. */
TEST(test_otaprova_testo_utf8)
{
	char o[64];
	ota_testo_utf8(o, sizeof(o), "Dreamware Aggiornamento in elenco: s\xc3\xac", 100);
	CHECK_STR(o, "Dreamware Aggiornamento in elenco: s\xc3\xac");
	ota_testo_utf8(o, sizeof(o), "perch\xc3\xa9 \xe2\x82\xac \xf0\x9f\x98\x80 \xc3\xa0", 100); /* é € emoji à */
	CHECK_STR(o, "perch\xc3\xa9 \xe2\x82\xac \xf0\x9f\x98\x80 \xc3\xa0");
	/* controlli ASCII e DEL */
	ota_testo_utf8(o, sizeof(o), "a\tb\x01" "c\x7f" "d\x1b[0m", 100);
	CHECK_STR(o, "a?b?c?d?[0m");
	/* controlli C1 (U+0085), surrogati, forme troppo lunghe e oltre U+10FFFF: un '?' per sequenza intera */
	ota_testo_utf8(o, sizeof(o), "x\xc2\x85y\xed\xa0\x80z\xe0\x80\xafw\xf4\x90\x80\x80v", 100);
	CHECK_STR(o, "x?y?z?w?v");
	/* byte mai validi e continuazioni isolate: un '?' a byte */
	ota_testo_utf8(o, sizeof(o), "a\xc0\xaf" "b\x80" "c\xff" "d\xf8", 100);
	CHECK_STR(o, "a??b?c?d?");
	/* sequenza interrotta: '?' per il primo byte, il resto si legge da capo */
	ota_testo_utf8(o, sizeof(o), "a\xc3(b\xe2\x82z", 100);
	CHECK_STR(o, "a?(b??z");
	/* tagliata dal limite max o dal buffer: niente mezzo carattere */
	ota_testo_utf8(o, sizeof(o), "s\xc3\xac", 2);
	CHECK_STR(o, "s");
	ota_testo_utf8(o, 3, "s\xc3\xac", 100);
	CHECK_STR(o, "s");
	ota_testo_utf8(o, 4, "s\xc3\xac", 100);
	CHECK_STR(o, "s\xc3\xac");
	ota_testo_utf8(o, 4, "abcdef", 100);
	CHECK_STR(o, "abc");
	/* NUL in mezzo a una sequenza: si ferma, non legge oltre */
	static const char NUL_DENTRO[] = {'a', (char)0xe2, (char)0x82, 0, (char)0xac, 0};
	ota_testo_utf8(o, sizeof(o), NUL_DENTRO, sizeof(NUL_DENTRO));
	CHECK_STR(o, "a??");
	/* casi vuoti */
	ota_testo_utf8(o, sizeof(o), 0, 10);
	CHECK_STR(o, "");
	ota_testo_utf8(o, sizeof(o), "abc", 0);
	CHECK_STR(o, "");
	o[0] = 'x';
	ota_testo_utf8(o, 1, "abc", 3);
	CHECK_STR(o, "");
}
