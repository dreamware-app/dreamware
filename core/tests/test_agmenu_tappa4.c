/* SPDX-License-Identifier: AGPL-3.0-or-later
 * Menu di emergenza di Dreamware Aggiornamento, tappa 4: testi, uscite e finestre nuovi di
 * vita/aggiorna/menu_logica.h. Piani: piano_tappa4.md, 13 e 17.3, e piano_tappa5.md, 5.4 (ritorno con riavvio). */
#include "dwtest.h"

#include "dw/common.h"
#include "menu_logica.h"

#include <string.h>

/* quanti "%s" e "%d" in un testo; -1 se c'è un '%' diverso */
static int segni(const char *t, int *s, int *d)
{
	*s = *d = 0;
	for (const char *p = strchr(t, '%'); p; p = strchr(p + 2, '%')) {
		if (p[1] == 's')
			++*s;
		else if (p[1] == 'd')
			++*d;
		else
			return -1;
	}
	return 0;
}

static void testi(void)
{
	static const struct {
		int id, s, d;
	} CON_VALORI[] = {{AGM_T_ANCHE_PRECEDENTE, 1, 0}, {AGM_T_TORNARE_DOMANDA, 1, 0}, {AGM_T_FILE, 0, 2},
	                  {AGM_T_INSTALLATO, 0, 1},       {AGM_T_RIPRISTINATA, 1, 1},    {AGM_T_RIPRISTINATA_RIAVVIO, 1, 1},
	                  {AGM_T_RIAPRO, 0, 1}};
	/* ogni testo ha i valori che agm_componi gli dà, uguali nelle due lingue e nello stesso ordine */
	for (int id = 0; id < AGM_T_N; id++) {
		int vs = 0, vd = 0;
		for (size_t i = 0; i < DW_ARRAY_LEN(CON_VALORI); i++)
			if (CON_VALORI[i].id == id) {
				vs = CON_VALORI[i].s;
				vd = CON_VALORI[i].d;
			}
		for (int l = 0; l < AGM_LINGUE; l++) {
			const char *t = agm_testo(l, id);
			int s, d;
			CHECK(segni(t, &s, &d) == 0 && s == vs && d == vd);
			CHECK(!s || !d || strstr(t, "%s") < strstr(t, "%d"));
		}
	}
	/* i testi decisi (D6, sezione 13) */
	CHECK_STR(agm_testo(AGM_IT, AGM_T_INSTALLAZIONE), "Installazione dell'aggiornamento");
	CHECK_STR(agm_testo(AGM_EN, AGM_T_INSTALLAZIONE), "Installing the update");
	CHECK_STR(agm_testo(AGM_IT, AGM_T_RIPRISTINO), "Ripristino della versione precedente");
	CHECK_STR(agm_testo(AGM_EN, AGM_T_RIPRISTINO), "Restoring the previous version");
	CHECK_STR(agm_testo(AGM_IT, AGM_T_NON_SPEGNERE), "Non spegnere la PSVITA e non togliere la scheda di memoria.");
	CHECK_STR(agm_testo(AGM_EN, AGM_T_NON_SPEGNERE), "Do not turn off the PSVITA or remove the memory card.");
	CHECK_STR(agm_testo(AGM_IT, AGM_T_NON_VALIDO), "Aggiornamento non valido: niente è stato cambiato.");
	CHECK_STR(agm_testo(AGM_EN, AGM_T_NON_VALIDO), "Invalid update: nothing was changed.");
	CHECK_STR(agm_testo(AGM_IT, AGM_T_NON_RIUSCITO), "Aggiornamento non riuscito: niente è cambiato.");
	CHECK_STR(agm_testo(AGM_EN, AGM_T_NON_RIUSCITO), "Update failed: nothing has changed.");
	CHECK_STR(agm_testo(AGM_IT, AGM_T_INTERVENTO), "Aggiornamento non riuscito: serve il tuo intervento.");
	CHECK_STR(agm_testo(AGM_EN, AGM_T_INTERVENTO), "Update failed: your action is needed.");
	CHECK_STR(agm_testo(AGM_IT, AGM_T_PIENA), "Scheda di memoria piena: libera spazio e riprova.");
	CHECK_STR(agm_testo(AGM_EN, AGM_T_PIENA), "Memory card full: free some space and try again.");
	CHECK_STR(agm_testo(AGM_IT, AGM_T_TORNARE_RIGA), "I tuoi dati e le PS5 registrate restano.");
	CHECK_STR(agm_testo(AGM_EN, AGM_T_TORNARE_RIGA), "Your data and registered PS5 consoles stay.");
	CHECK_STR(agm_testo(AGM_IT, AGM_T_FASCIA_RIAVVIA), "{X} riavvia ora");
	CHECK_STR(agm_testo(AGM_EN, AGM_T_FASCIA_RIAVVIA), "{X} restart now");
	CHECK(AGM_T_FASCIA_RIAVVIA > AGM_T_FASCIA_MENU && AGM_T_FASCIA_RIAVVIA < AGM_T_FASCIA_AVVISO);
	CHECK_STR(agm_testo(AGM_IT, AGM_T_VERSIONE), "Versione installata: "); /* com'era */

	/* con i valori: giusti e sempre dentro le righe (96 byte in installa.c, 64 il titolo di una finestra) */
	char t[96];
	agm_componi(t, sizeof(t), AGM_IT, AGM_T_FILE, NULL, 3, 9);
	CHECK_STR(t, "File 3 di 9");
	agm_componi(t, sizeof(t), AGM_EN, AGM_T_FILE, NULL, 3, 9);
	CHECK_STR(t, "File 3 of 9");
	agm_componi(t, sizeof(t), AGM_IT, AGM_T_INSTALLATO, NULL, 5, 0);
	CHECK_STR(t, "Aggiornamento installato. Riavvio tra 5 s.");
	agm_componi(t, sizeof(t), AGM_EN, AGM_T_INSTALLATO, NULL, 5, 0);
	CHECK_STR(t, "Update installed. Restarting in 5 s.");
	agm_componi(t, sizeof(t), AGM_IT, AGM_T_RIPRISTINATA, "0.2", 5, 0);
	CHECK_STR(t, "Versione 0.2 ripristinata. Riapro Dreamware tra 5 s.");
	agm_componi(t, sizeof(t), AGM_EN, AGM_T_RIPRISTINATA, "0.2", 5, 0);
	CHECK_STR(t, "Version 0.2 restored. Reopening Dreamware in 5 s.");
	/* il ritorno che rimette un plugin finisce con il riavvio: testi sotto i 64 byte anche con i numeri più lunghi */
	agm_componi(t, sizeof(t), AGM_IT, AGM_T_RIPRISTINATA_RIAVVIO, "0.2", 5, 0);
	CHECK_STR(t, "Versione 0.2 ripristinata. Riavvio tra 5 s.");
	agm_componi(t, sizeof(t), AGM_EN, AGM_T_RIPRISTINATA_RIAVVIO, "0.2", 5, 0);
	CHECK_STR(t, "Version 0.2 restored. Restarting in 5 s.");
	for (int l = 0; l < AGM_LINGUE; l++) {
		agm_componi(t, sizeof(t), l, AGM_T_RIPRISTINATA_RIAVVIO, "99.99", 64, 64);
		CHECK(strlen(t) < 64);
	}
	agm_componi(t, sizeof(t), AGM_IT, AGM_T_TORNARE_DOMANDA, "0.2", 0, 0);
	CHECK_STR(t, "Tornare alla versione 0.2?");
	agm_componi(t, sizeof(t), AGM_EN, AGM_T_TORNARE_DOMANDA, "0.2", 0, 0);
	CHECK_STR(t, "Go back to version 0.2?");
	agm_componi(t, sizeof(t), AGM_IT, AGM_T_TORNARE_DOMANDA, NULL, 0, 0); /* mai un puntatore nullo in %s */
	CHECK_STR(t, "Tornare alla versione ?");
	agm_componi(t, sizeof(t), AGM_IT, AGM_T_PIENA, "x", 1, 2); /* senza valori: com'è */
	CHECK_STR(t, agm_testo(AGM_IT, AGM_T_PIENA));
	volatile size_t poco = 5; /* non costante: gcc avvisa di ogni taglio che vede, qui è voluto */
	agm_componi(t, poco, AGM_IT, AGM_T_PIENA, NULL, 0, 0);
	CHECK_STR(t, "Sche");
	strcpy(t, "x");
	agm_componi(t, 0, AGM_IT, AGM_T_PIENA, NULL, 0, 0);
	CHECK_STR(t, "x");
	for (int id = 0; id < AGM_T_N; id++)
		for (int l = 0; l < AGM_LINGUE; l++) {
			agm_componi(t, sizeof(t), l, id, "99.99", 64, 64);
			CHECK(strlen(t) < 70 && strchr(t, '%') == NULL);
		}

	/* riga sotto il titolo del menu */
	char r[128];
	agm_riga_versione(r, sizeof(r), AGM_IT, "0.5", "0.2");
	CHECK_STR(r, "Versione installata: 0.5 (sulla scheda c'è anche la 0.2)");
	agm_riga_versione(r, sizeof(r), AGM_EN, "0.5", "0.2");
	CHECK_STR(r, "Installed version: 0.5 (the card also has 0.2)");
	agm_riga_versione(r, sizeof(r), AGM_IT, "0.2", "");
	CHECK_STR(r, "Versione installata: 0.2");
	agm_riga_versione(r, sizeof(r), AGM_IT, "0.2", "0.2"); /* a metà di un lavoro: non si ripete */
	CHECK_STR(r, "Versione installata: 0.2");
	agm_riga_versione(r, sizeof(r), AGM_IT, "", "0.2"); /* versione.txt che manca a metà di un lavoro */
	CHECK_STR(r, "Versione installata: sconosciuta (sulla scheda c'è anche la 0.2)");
	agm_riga_versione(r, sizeof(r), AGM_EN, "", NULL);
	CHECK_STR(r, "Installed version: unknown");
}

static void finestre(void)
{
	/* uscite: tutte diverse e mai 0 (0 = la finestra si chiude soltanto) */
	static const int ESCI[] = {AGM_ESCI_APRI, AGM_ESCI_RIAVVIA, AGM_ESCI_SPEGNI, AGM_ESCI_RIPRISTINA, AGM_ESCI_CONTINUA};
	for (size_t i = 0; i < DW_ARRAY_LEN(ESCI); i++) {
		CHECK(ESCI[i] > 0);
		for (size_t j = 0; j < i; j++)
			CHECK(ESCI[i] != ESCI[j]);
	}
	/* ogni finestra ha nome, titolo e prima riga; le domande escono dal menu, gli avvisi no */
	for (int f = AGM_F_NESSUNA + 1; f < AGM_F_N; f++) {
		const agm_finestra *w = &AGM_FINESTRE[f];
		CHECK(w->nome && w->nome[0]);
		CHECK(w->titolo >= 0 && w->titolo < AGM_T_FASCIA_MENU && w->riga1 >= 0 && w->riga1 < AGM_T_FASCIA_MENU);
		CHECK(w->riga2 >= -1 && w->riga2 < AGM_T_FASCIA_MENU);
		CHECK(w->npuls == 1 || w->npuls == 2);
		CHECK((w->npuls == 2) == (w->esci != 0));
		for (int g = AGM_F_NESSUNA; g < f; g++)
			CHECK(strcmp(w->nome, AGM_FINESTRE[g].nome) != 0);
	}
	CHECK_STR(AGM_FINESTRE[AGM_F_NESSUNA].nome, "nessuna");
	const agm_finestra *c = &AGM_FINESTRE[AGM_F_RIPRISTINA_CONFERMA];
	CHECK(c->titolo == AGM_T_TORNARE_DOMANDA && c->riga1 == AGM_T_TORNARE_RIGA && c->npuls == 2);
	CHECK(c->esci == AGM_ESCI_RIPRISTINA);
	CHECK(AGM_FINESTRE[AGM_F_RIAVVIA].esci == AGM_ESCI_RIAVVIA && AGM_FINESTRE[AGM_F_SPEGNI].esci == AGM_ESCI_SPEGNI);
	/* avvisi dopo un lavoro che ha bisogno dell'utente */
	CHECK(agm_finestra_avviso(AGM_T_PIENA) == AGM_F_PIENA);
	CHECK(agm_finestra_avviso(AGM_T_INTERVENTO) == AGM_F_INTERVENTO);
	CHECK(agm_finestra_avviso(AGM_T_NESSUNA_PRECEDENTE) == AGM_F_PRECEDENTE);
	CHECK(AGM_FINESTRE[AGM_F_PRECEDENTE].riga2 == AGM_T_REINSTALLA);
	CHECK(agm_finestra_avviso(-1) == AGM_F_NESSUNA);
	CHECK(agm_finestra_avviso(AGM_T_TORNARE_RIGA) == AGM_F_NESSUNA); /* una domanda non è un avviso */
	CHECK(agm_finestra_avviso(AGM_T_N) == AGM_F_NESSUNA);
}

TEST(test_agmenu_tappa4)
{
	CHECK(AGM_V_N == 5); /* le voci restano 5 */
	testi();
	finestre();
}
