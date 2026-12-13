/* SPDX-License-Identifier: AGPL-3.0-or-later
 * La schermata di blocco di Sony tolta da dwboot: le regole di plugins/dwboot/dwboot_blocco.h (quando si modifica la shell, come
 * lo dice il registro) e il giro intero fra accensioni, con una shell e una scheda finte. */
#include "dwtest.h"

#include "dwboot_blocco.h"
#include "dwboot_ota.h"

#include <stdbool.h>
#include <stdio.h>
#include <string.h>

#define N DW_BLOCCO_CODICE
#define V1 0x4770BD10u /* quello che c'era: valori qualunque */
#define V2 0xF7FF2000u

static void quando(void)
{
	static const unsigned MEM[4][2] = {{V1, V2}, {N, V2}, {V1, N}, {N, N}};
	for (int vuole = -1; vuole < 2; vuole++)
		for (int prove = -1; prove <= 3; prove++)
			for (int nid = 0; nid < 3; nid++)
				for (int m = 0; m < 4; m++) {
					const unsigned n = nid == 0 ? DW_BLOCCO_NID : nid == 1 ? 0x0552F692u /* 3.60 */ : 0;
					const int fa = dw_blocco_da_fare(vuole, prove, n, MEM[m]), bene = prove == 0 || prove == 1;
					CHECK(fa == (vuole == 1 && bene && nid == 0 && m != 3));
					for (int nostro = 0; nostro < 2; nostro++) {
						const dw_blocco b = dw_blocco_stato(vuole, prove, n, MEM[m], nostro);
						CHECK((b == DW_BLOCCO_SOSPESO) == !bene);
						CHECK((b == DW_BLOCCO_LASCIATO) == (bene && vuole == 0));
						CHECK((b == DW_BLOCCO_RIMANDATO) == (bene && vuole == -1));
						CHECK((b == DW_BLOCCO_NON_QUI) == (bene && vuole == 1 && nid != 0));
						CHECK((b == DW_BLOCCO_TOLTO) == (bene && vuole == 1 && nid == 0 && m == 3 && nostro));
						CHECK((b == DW_BLOCCO_TOLTO_ALTRO) == (bene && vuole == 1 && nid == 0 && m == 3 && !nostro));
						CHECK((b == DW_BLOCCO_ERRORE) == (bene && vuole == 1 && nid == 0 && m != 3));
					}
				}
}

static void registro(void)
{
	char t[512];
	for (int b = DW_BLOCCO_LASCIATO; b < DW_BLOCCO_STATI; b++) {
		snprintf(t, sizeof(t), "[4,2 s] dwboot 16: partito, apertura attiva\n[12,3 s] " DW_BLOCCO_RIGA "%s\n[12,3 s] app in esecuzione: -\n",
		         dw_blocco_parola((dw_blocco)b));
		CHECK(dw_blocco_dal_registro(t) == (dw_blocco)b);
		for (size_t n = 0; n < strlen(t); n++) { /* tagliato in ogni punto: mai un altro stato */
			char u[512];
			memcpy(u, t, n);
			u[n] = '\0';
			const dw_blocco x = dw_blocco_dal_registro(u);
			CHECK(x == DW_BLOCCO_IGNOTO || x == (dw_blocco)b);
		}
	}
	CHECK(dw_blocco_dal_registro("") == DW_BLOCCO_IGNOTO && dw_blocco_dal_registro(NULL) == DW_BLOCCO_IGNOTO);
	CHECK(dw_blocco_dal_registro("[4,2 s] dwboot 15: partito, apertura attiva\n") == DW_BLOCCO_IGNOTO);
	CHECK(dw_blocco_dal_registro("[4,2 s] " DW_BLOCCO_RIGA "parola nuova\n") == DW_BLOCCO_IGNOTO);
	/* le righe le scrive davvero dwboot, prima di aprire Dreamware */
	FILE *f = fopen(DW_TEST_DWBOOT_C, "rb");
	CHECK(f != NULL);
	if (!f)
		return;
	static char c[256 * 1024];
	size_t n = fread(c, 1, sizeof(c) - 1, f);
	c[n] = '\0';
	fclose(f);
	const char *scrive = strstr(c, "sceClibSnprintf(msg, cap, DW_BLOCCO_RIGA \"%s\", dw_blocco_parola(b));");
	const char *chiama = strstr(c, "\tblocco_dopo(msg, sizeof(msg));\n"), *apre = strstr(c, "\"apertura di Dreamware: 0x%08x\"");
	CHECK(scrive && chiama && apre && scrive < chiama && chiama < apre);
	/* prima il contatore, poi la modifica; e la modifica prima di creare il thread */
	const char *conta = strstr(c, "write_int(DW_BLOCCO_PROVE, prove + 1);"), *inietta = strstr(c, "taiInjectData(g_blocco.modid");
	const char *alza = strstr(c, "\tfail_alza();\n"), *togli = strstr(c, "\tblocco_togli();\n"), *thread = strstr(c, "sceKernelCreateThread(\"dwboot\"");
	CHECK(conta && inietta && conta < inietta && alza && togli && thread && alza < togli && togli < thread);
	/* prima i contatori, poi il codice di sblocco, poi la shell; e la rinuncia si scrive prima dell'attesa */
	const char *f0 = strstr(c, "static void blocco_togli(void)\n"), *esce = f0 ? strstr(f0, "prove >= DW_BLOCCO_PROVE_MAX)\n\t\treturn;") : NULL;
	const char *secco = f0 ? strstr(f0, "if (!g_fail.alzato) {") : NULL;
	const char *cod = f0 ? strstr(f0, "g_blocco.vuole = senza_codice();\n\tif (!g_blocco.vuole)\n\t\treturn;") : NULL;
	const char *trova = f0 ? strstr(f0, "blocco_trova();") : NULL;
	const char *rinuncia = strstr(c, "DW_RIGA_RINUNCIA, g_fail.letto"), *attesa = strstr(c, "MIN_WAIT_US)\n");
	CHECK(esce && secco && cod && trova && esce < secco && secco < cod && cod < trova && rinuncia && attesa && rinuncia < attesa);
	/* il codice di sblocco: letto in un posto solo, cancellato subito, mai in una riga */
	const char *leggi = strstr(c, "sceRegMgrGetKeyStr("), *via = leggi ? strstr(leggi, "*p = '\\0';") : NULL;
	CHECK(leggi && !strstr(leggi + 1, "sceRegMgrGetKeyStr(") && via && via - leggi < 400);
	CHECK(!strstr(c, "%s\", codice") && !strstr(c, "log_line(codice"));
}

/* una PSVITA finta: i contatori sulla scheda, la shell in memoria */
static struct {
	bool codice, altro_plugin, rifiuta;
	bool secco; /* manca autoboot.on */
	int prove; /* 0 = il file non c'è */
	int fail;  /* boot_fail, lo stesso */
	unsigned mem[2];
	int nostro, vuole, prove_lette;
} P;

/* dwboot, come in main.c. fin_dove: 0 = la shell cade prima degli 8 secondi, 1 = dwboot arriva a 8 secondi ma la PSVITA resta ferma o
 * cade dopo, 2 = Dreamware resta aperto 30 secondi */
static dw_blocco accendi(int fin_dove)
{
	P.mem[0] = V1;
	P.mem[1] = V2;
	if (P.altro_plugin)
		P.mem[0] = P.mem[1] = N;
	P.nostro = P.vuole = 0;
	const int fail = P.fail, n = dw_conta_prima(!P.secco, 1, fail > 0, fail);
	if (n > 0)
		P.fail = n;
	unsigned nid = 0;
	P.prove = P.prove_lette = dw_blocco_prove(P.prove, fail > 0, fail, DW_BOOT_FAIL_MAX);
	if (P.prove_lette < DW_BLOCCO_PROVE_MAX) {
		P.vuole = n < 0 ? -1 : !P.codice;
		nid = P.vuole > 0 ? DW_BLOCCO_NID : 0;
		if (dw_blocco_da_fare(P.vuole, P.prove_lette, nid, P.mem)) {
			P.prove = P.prove_lette + 1;
			if (!P.rifiuta) {
				P.mem[0] = P.mem[1] = N;
				P.nostro = 1;
			}
		}
	}
	if (fin_dove == 0)
		return DW_BLOCCO_IGNOTO;
	const dw_blocco b = dw_blocco_stato(P.vuole, P.prove_lette, nid, P.mem, P.nostro);
	if (b != DW_BLOCCO_SOSPESO)
		P.prove = 0;
	if (fin_dove == 2)
		P.fail = 0; /* avvio_riuscito, nel client */
	return b;
}

static void accensioni(void)
{
	memset(&P, 0, sizeof(P));
	for (int i = 0; i < 5; i++) /* per tutti, dalla prima accensione */
		CHECK(accendi(2) == DW_BLOCCO_TOLTO && P.prove == 0);
	P.secco = true; /* la riga in config.txt messa a mano, o la cartella dei dati cancellata: la prima volta si rimanda */
	CHECK(accendi(2) == DW_BLOCCO_RIMANDATO && P.mem[0] == V1 && P.prove == 0);
	P.secco = false;
	CHECK(accendi(2) == DW_BLOCCO_TOLTO);
	/* chi mette un codice di sblocco riha la schermata dall'accensione dopo; chi lo toglie no */
	P.codice = true;
	CHECK(accendi(2) == DW_BLOCCO_LASCIATO && P.mem[0] == V1 && P.prove == 0);
	P.codice = false;
	CHECK(accendi(2) == DW_BLOCCO_TOLTO);
	/* la shell che si blocca: due tentativi, poi si accende senza la modifica e ci resta */
	accendi(0);
	CHECK(P.nostro);
	accendi(0);
	CHECK(P.nostro && P.prove == DW_BLOCCO_PROVE_MAX);
	for (int i = 0; i < 3; i++)
		CHECK(accendi(2) == DW_BLOCCO_SOSPESO && !P.nostro && P.mem[0] == V1 && P.prove == DW_BLOCCO_PROVE_MAX);
	P.prove = 0; /* richiesta dal menu */
	CHECK(accendi(2) == DW_BLOCCO_TOLTO);
	/* uno spegnimento a forza da solo non conta: l'accensione dopo riesce e il conto riparte */
	for (int i = 0; i < 4; i++) {
		accendi(0);
		CHECK(accendi(2) == DW_BLOCCO_TOLTO && P.prove == 0);
	}
	P.altro_plugin = true; /* NoLockScreen caricato prima: non si scrive due volte. Dopo di noi lo rifiuta taiHEN */
	CHECK(accendi(2) == DW_BLOCCO_TOLTO_ALTRO && !P.nostro && P.prove == 0);
	P.altro_plugin = false;
	P.rifiuta = true;
	CHECK(accendi(2) == DW_BLOCCO_ERRORE && P.mem[0] == V1 && P.prove == 0);
}

/* La modifica blocca la PSVITA, sempre nello stesso punto: dopo quante accensioni torna a funzionare da sola? */
static void blocca_sempre(void)
{
	for (int dove = 0; dove < 2; dove++) {
		memset(&P, 0, sizeof(P));
		int male = 0;
		while (male < 10) {
			accendi(dove);
			if (!P.nostro)
				break;
			male++;
		}
		CHECK(male == (dove ? DW_BOOT_FAIL_MAX : DW_BLOCCO_PROVE_MAX));
		/* da lì in poi si accende sempre, anche quando boot_fail è tornato a zero, finché non la si richiede dal menu */
		for (int i = 0; i < 5; i++)
			CHECK(accendi(2) == DW_BLOCCO_SOSPESO && !P.nostro && P.mem[0] == V1);
		P.prove = 0;
		CHECK(accendi(2) == DW_BLOCCO_TOLTO);
	}
}

/* dwboot 16: boot_fail si alza prima dell'attesa. Una shell che va in crash sempre si accende da sola alla quarta volta. */
static void contatore(void)
{
	for (int on = 0; on < 2; on++)
		for (int eboot = 0; eboot < 2; eboot++)
			for (int letto = -1; letto < 2; letto++)
				for (int v = 0; v < 6; v++)
					CHECK(dw_conta_prima(on, eboot, letto, v) == (on && eboot && letto >= 0 && v < 3 ? v + 1 : -1));
	int file = 0, accensioni_male = 0;
	for (int i = 0; i < 10; i++) {
		const int n = dw_conta_prima(1, 1, file > 0, file);
		if (n < 0)
			break;
		file = n; /* poi la shell va in crash */
		accensioni_male++;
	}
	CHECK(accensioni_male == 3 && file == DW_BOOT_FAIL_MAX);
}

TEST(test_blocco)
{
	contatore();
	quando();
	registro();
	accensioni();
	blocca_sempre();
}
