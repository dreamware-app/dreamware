/* SPDX-License-Identifier: AGPL-3.0-or-later
 * Menu di emergenza di Dreamware Aggiornamento (DRMW00002, vita/aggiorna/menu_logica.h): voci visibili e
 * selezione, voce e pulsante sotto il dito, gesti sullo schermo e ripetizione delle frecce (la regola del
 * client), indicatore della batteria (le soglie e le misure del client, comando "batt"), lingua, versione
 * letta da versione.txt e tabella dei testi. */
#include "dwtest.h"
#include "menu_logica.h"

TEST(test_agmenu_voci)
{
	int v[AGM_V_N];
	/* di solito quattro voci, "Continua l'aggiornamento" nascosta */
	CHECK(agm_voci(false, v, AGM_V_N) == 4);
	CHECK(v[0] == AGM_V_APRI && v[1] == AGM_V_RIPRISTINA && v[2] == AGM_V_RIAVVIA && v[3] == AGM_V_SPEGNI);
	/* con un'installazione o un ritorno indietro a metà: in cima */
	CHECK(agm_voci(true, v, AGM_V_N) == 5);
	CHECK(v[0] == AGM_V_CONTINUA && v[1] == AGM_V_APRI && v[4] == AGM_V_SPEGNI);
	CHECK(agm_voci(false, v, 2) == 2); /* mai oltre cap */
	CHECK(v[0] == AGM_V_APRI && v[1] == AGM_V_RIPRISTINA);
	CHECK(agm_voci(false, v, 0) == 0);
	/* selezione: si ferma sulla prima e sull'ultima, senza giro */
	CHECK(agm_muovi(0, 4, -1) == 0);
	CHECK(agm_muovi(0, 4, 1) == 1);
	CHECK(agm_muovi(3, 4, 1) == 3);
	CHECK(agm_muovi(2, 4, -1) == 1);
	CHECK(agm_muovi(7, 4, 0) == 3); /* fuori dall'elenco: riportata dentro */
	CHECK(agm_muovi(0, 0, 1) == 0);
	/* titolo e sottotitolo di ogni voce */
	for (int i = 0; i < AGM_V_N; i++) {
		CHECK(agm_voce_titolo(i) >= 0);
		CHECK(agm_voce_sotto(i) == agm_voce_titolo(i) + 1);
	}
	CHECK(agm_voce_titolo(AGM_V_APRI) == AGM_T_APRI && agm_voce_sotto(AGM_V_APRI) == AGM_T_APRI_SOTTO);
	CHECK(agm_voce_sotto(AGM_V_CONTINUA) == AGM_T_CONTINUA_SOTTO);
	CHECK(agm_voce_sotto(AGM_V_RIPRISTINA) == AGM_T_RIPRISTINA_SOTTO);
	CHECK(agm_voce_sotto(AGM_V_RIAVVIA) == AGM_T_RIAVVIA_SOTTO);
	CHECK(agm_voce_sotto(AGM_V_SPEGNI) == AGM_T_SPEGNI_SOTTO);
	CHECK(agm_voce_titolo(-1) == -1 && agm_voce_titolo(AGM_V_N) == -1 && agm_voce_sotto(AGM_V_N) == -1);
}

TEST(test_agmenu_zone)
{
	/* righe alte almeno 60 px; ogni riga copre la sua barra e metà dell'aria con le vicine */
	CHECK(AGM_RIGA_H >= 60 && AGM_PUL_H >= 60);
	const int x = AGM_LISTA_X + 100;
	for (int i = 0; i < 4; i++) {
		int y = agm_riga_y(i);
		CHECK(agm_riga_a(x, y, 4) == i); /* bordo alto della barra */
		CHECK(agm_riga_a(x, y + AGM_RIGA_H / 2, 4) == i);
		CHECK(agm_riga_a(x, y + AGM_RIGA_H - 1, 4) == i); /* bordo basso */
		CHECK(agm_riga_a(x, y - AGM_RIGA_ARIA, 4) == i);  /* metà dell'aria sopra */
		CHECK(agm_riga_a(x, y + AGM_RIGA_H + AGM_RIGA_ARIA - 1, 4) == i); /* e sotto */
	}
	/* fra la prima e l'ultima voce nessun punto morto */
	bool pieno = true;
	for (int y = agm_riga_y(0) - AGM_RIGA_ARIA; y < agm_riga_y(3) + AGM_RIGA_H + AGM_RIGA_ARIA; y++)
		pieno = pieno && agm_riga_a(x, y, 4) >= 0;
	CHECK(pieno);
	CHECK(agm_riga_a(x, agm_riga_y(0) - AGM_RIGA_ARIA - 1, 4) == -1); /* sopra: titolo e versione */
	CHECK(agm_riga_a(x, AGM_VERSIONE_Y, 4) == -1);
	CHECK(agm_riga_a(x, agm_riga_y(4) - AGM_RIGA_ARIA, 4) == -1); /* sotto l'ultima voce */
	CHECK(agm_riga_a(x, agm_riga_y(4), 5) == 4);                  /* con "Continua" le voci sono 5 */
	CHECK(agm_riga_a(x, AGM_FASCIA_Y + 5, 5) == -1);              /* la fascia non è una voce */
	CHECK(agm_riga_a(AGM_LISTA_X - 1, agm_riga_y(1) + 10, 4) == -1); /* fuori dalle barre */
	CHECK(agm_riga_a(AGM_LISTA_X + AGM_LISTA_W, agm_riga_y(1) + 10, 4) == -1);
	CHECK(agm_riga_a(AGM_LISTA_X, agm_riga_y(1) + 10, 4) == 1);
	CHECK(agm_riga_a(AGM_LISTA_X + AGM_LISTA_W - 1, agm_riga_y(1) + 10, 4) == 1);
	/* pulsanti delle finestre: X a sinistra, O a destra; un solo pulsante al centro */
	const int cy = AGM_PUL_Y + AGM_PUL_H / 2;
	CHECK(agm_pulsante_a(AGM_PUL_X_SI + 10, cy, 2) == AGM_P_SI);
	CHECK(agm_pulsante_a(AGM_PUL_X_NO + 10, cy, 2) == AGM_P_NO);
	CHECK(agm_pulsante_a(AGM_SCR_W / 2, cy, 2) == AGM_P_NESSUNO); /* fra i due */
	CHECK(agm_pulsante_a(AGM_PUL_X_SI + 10, AGM_PUL_Y - AGM_PUL_MARGINE, 2) == AGM_P_SI);
	CHECK(agm_pulsante_a(AGM_PUL_X_SI + 10, AGM_PUL_Y - AGM_PUL_MARGINE - 1, 2) == AGM_P_NESSUNO);
	CHECK(agm_pulsante_a(AGM_PUL_X_SI + 10, AGM_PUL_Y + AGM_PUL_H + AGM_PUL_MARGINE - 1, 2) == AGM_P_SI);
	CHECK(agm_pulsante_a(AGM_PUL_X_SI + 10, AGM_PUL_Y + AGM_PUL_H + AGM_PUL_MARGINE, 2) == AGM_P_NESSUNO);
	CHECK(agm_pulsante_a(AGM_SCR_W / 2, cy, 1) == AGM_P_SI);
	CHECK(agm_pulsante_a(AGM_PUL_X_SI + 10, cy, 1) == AGM_P_NESSUNO);
	CHECK(agm_pulsante_a(AGM_SCR_W / 2, agm_riga_y(1) + 10, 2) == AGM_P_NESSUNO);
	/* misure: finestra sopra la fascia, pulsanti dentro la finestra e sotto le sue righe di testo */
	CHECK(AGM_FIN_Y + AGM_FIN_H <= AGM_FASCIA_Y);
	CHECK(AGM_PUL_Y >= AGM_FIN_Y + 150 && AGM_PUL_Y + AGM_PUL_H <= AGM_FIN_Y + AGM_FIN_H);
	CHECK(AGM_PUL_X_SI >= AGM_FIN_X && AGM_PUL_X_NO + AGM_PUL_W <= AGM_FIN_X + AGM_FIN_W);
	CHECK(AGM_PUL_X_SI + AGM_PUL_W < AGM_PUL_X_NO);
}

TEST(test_agmenu_tocco)
{
	agm_tocco t;
	memset(&t, 0, sizeof(t));
	/* tocco: appoggio e sollievo senza spostarsi più di 20 px */
	CHECK(agm_tocco_passo(&t, true, 100, 200) == AGM_T_PREME);
	CHECK(t.x0 == 100 && t.y0 == 200);
	CHECK(agm_tocco_passo(&t, true, 105, 210) == AGM_T_NIENTE);
	CHECK(agm_tocco_passo(&t, false, 0, 0) == AGM_T_TOCCO);
	CHECK(t.x == 105 && t.y == 210); /* al sollevarsi resta l'ultimo punto toccato */
	CHECK(agm_tocco_passo(&t, false, 0, 0) == AGM_T_NIENTE);
	/* trascinamento: oltre 20 px non è più un tocco, neanche tornando vicino */
	CHECK(agm_tocco_passo(&t, true, 100, 200) == AGM_T_PREME);
	CHECK(agm_tocco_passo(&t, true, 100, 220) == AGM_T_NIENTE); /* 20 px esatti: ancora fermo */
	CHECK(agm_tocco_passo(&t, true, 100, 221) == AGM_T_TRASCINA);
	CHECK(agm_tocco_passo(&t, true, 100, 205) == AGM_T_TRASCINA);
	CHECK(agm_tocco_passo(&t, false, 0, 0) == AGM_T_FINE);
	/* il dito già appoggiato non conta finché non si solleva */
	agm_tocco_ignora(&t, true);
	CHECK(agm_tocco_passo(&t, true, 300, 300) == AGM_T_NIENTE);
	CHECK(agm_tocco_passo(&t, true, 400, 300) == AGM_T_NIENTE);
	CHECK(agm_tocco_passo(&t, false, 0, 0) == AGM_T_NIENTE);
	CHECK(agm_tocco_passo(&t, true, 50, 60) == AGM_T_PREME); /* il gesto dopo vale */
	CHECK(agm_tocco_passo(&t, false, 0, 0) == AGM_T_TOCCO);
	/* nessun dito da ignorare: la pressione dopo vale */
	agm_tocco_ignora(&t, false);
	CHECK(agm_tocco_passo(&t, true, 10, 10) == AGM_T_PREME);
	/* gesto ignorato dopo l'appoggio (finestra appena aperta): niente fino al sollievo */
	t.ignora = true;
	CHECK(agm_tocco_passo(&t, true, 80, 10) == AGM_T_NIENTE);
	CHECK(agm_tocco_passo(&t, false, 0, 0) == AGM_T_NIENTE);
	CHECK(agm_tocco_passo(&t, true, 10, 10) == AGM_T_PREME);

	/* frecce: un passo alla pressione, poi dopo 320 ms uno ogni 110 ms */
	const unsigned GIU = 0x40;
	agm_ripeti r = {0, 0};
	CHECK(agm_ripeti_passo(&r, GIU, 1000) == GIU);
	CHECK(agm_ripeti_passo(&r, GIU, 1100) == 0);
	CHECK(agm_ripeti_passo(&r, GIU, 1319) == 0);
	CHECK(agm_ripeti_passo(&r, GIU, 1320) == GIU);
	CHECK(agm_ripeti_passo(&r, GIU, 1400) == 0);
	CHECK(agm_ripeti_passo(&r, GIU, 1430) == GIU);
	CHECK(agm_ripeti_passo(&r, 0, 1500) == 0);
	CHECK(agm_ripeti_passo(&r, GIU, 1510) == GIU); /* premuta di nuovo */
	/* freccia tenuta all'apertura del menu: niente finché non si rilascia */
	agm_ripeti a = {GIU, UINT64_MAX};
	CHECK(agm_ripeti_passo(&a, GIU, 5000) == 0);
	CHECK(agm_ripeti_passo(&a, GIU, 90000) == 0);
	CHECK(agm_ripeti_passo(&a, 0, 90010) == 0);
	CHECK(agm_ripeti_passo(&a, GIU, 90020) == GIU);
}

TEST(test_agmenu_batteria)
{
	/* colore: le soglie di draw_battery del client (verde in carica, rosso fino al 10%, giallo fino al 20%) */
	CHECK(agm_batt_classe(100, false) == AGM_BATT_NORMALE);
	CHECK(agm_batt_classe(21, false) == AGM_BATT_NORMALE);
	CHECK(agm_batt_classe(20, false) == AGM_BATT_AVVISO);
	CHECK(agm_batt_classe(11, false) == AGM_BATT_AVVISO);
	CHECK(agm_batt_classe(10, false) == AGM_BATT_ZERO);
	CHECK(agm_batt_classe(5, false) == AGM_BATT_ZERO);
	CHECK(agm_batt_classe(0, false) == AGM_BATT_ZERO);
	CHECK(agm_batt_classe(5, true) == AGM_BATT_CARICA); /* in carica sempre verde */
	CHECK(agm_batt_classe(15, true) == AGM_BATT_CARICA);
	CHECK(agm_batt_classe(100, true) == AGM_BATT_CARICA);
	/* lettura valida: 0..100; un codice d'errore (negativo) nasconde l'indicatore */
	CHECK(agm_batt_valida(0) && agm_batt_valida(57) && agm_batt_valida(100));
	CHECK(!agm_batt_valida(-1) && !agm_batt_valida(101) && !agm_batt_valida((int)0x80010002));
	/* riempimento: 26 px al 100%, arrotondato in giù come nel client */
	CHECK(agm_batt_pieno(100) == 26);
	CHECK(agm_batt_pieno(50) == 13);
	CHECK(agm_batt_pieno(20) == 5);
	CHECK(agm_batt_pieno(10) == 2);
	CHECK(agm_batt_pieno(4) == 1);
	CHECK(agm_batt_pieno(3) == 0);
	CHECK(agm_batt_pieno(0) == 0);
	CHECK(agm_batt_pieno(-5) == 0 && agm_batt_pieno(150) == 26);
	/* percentuale */
	char t[8];
	agm_batt_testo(57, t, sizeof(t));
	CHECK_STR(t, "57%");
	agm_batt_testo(100, t, sizeof(t));
	CHECK_STR(t, "100%");
	agm_batt_testo(0, t, sizeof(t));
	CHECK_STR(t, "0%");
	agm_batt_testo(-3, t, sizeof(t)); /* fuori da 0..100: riportata dentro */
	CHECK_STR(t, "0%");
	agm_batt_testo(150, t, sizeof(t));
	CHECK_STR(t, "100%");
	agm_batt_testo(57, t, 0); /* nessuno spazio: non scrive */
	CHECK_STR(t, "100%");
	/* posto, come draw_top del client: la percentuale finisce al margine destro della lista, l'icona (piolo
	 * compreso) a 7 px, il fondo dell'icona sulla riga di base del titolo */
	agm_batt_posto p = agm_batt_misure(40, false);
	CHECK(p.testo_x + 40 == AGM_LISTA_X + AGM_LISTA_W);
	CHECK(p.icona_x + AGM_BATT_W + AGM_BATT_PIOLO + 7 == p.testo_x);
	CHECK(p.icona_y + AGM_BATT_H == AGM_TITOLO_Y);
	CHECK(p.sinistra == p.icona_x);
	/* in carica il fulmine (largo 13, alto 24) a sinistra dell'icona, centrato su di lei */
	agm_batt_posto q = agm_batt_misure(40, true);
	CHECK(q.icona_x == p.icona_x && q.testo_x == p.testo_x);
	CHECK(q.fulmine_cx == q.icona_x - 12 && q.fulmine_cy == q.icona_y + AGM_BATT_H / 2);
	CHECK(q.sinistra == q.icona_x - 20);
	CHECK(q.fulmine_cx - 7 >= q.sinistra && q.fulmine_cx + 7 < q.icona_x);
	/* dentro lo schermo e sopra la riga della versione (alta ~16 px sopra la sua riga di base) */
	CHECK(q.fulmine_cy - 12 >= 0 && q.fulmine_cy + 12 < AGM_VERSIONE_Y - 16);
	CHECK(q.testo_x + 40 <= AGM_SCR_W);
	/* non tocca il titolo in nessuna lingua: "100%" largo al più 60 px, in carica, e una stima larga di 17 px a
	 * carattere per il grassetto da 28 px (la misura vera la scrive il registro all'apertura del menu) */
	agm_batt_posto w = agm_batt_misure(60, true);
	for (int l = 0; l < AGM_LINGUE; l++)
		CHECK(AGM_TESTO_X + (int)strlen(agm_testo(l, AGM_T_TITOLO)) * 17 + AGM_BATT_ARIA_TITOLO <= w.sinistra);

	/* comando "batt" dal PC: niente o "vera" = quella vera, *pct e *carica non toccati */
	int pct = -7;
	bool c = true;
	CHECK(agm_batt_comando("", &pct, &c) == 0);
	CHECK(agm_batt_comando("   ", &pct, &c) == 0);
	CHECK(agm_batt_comando(" vera", &pct, &c) == 0);
	CHECK(agm_batt_comando(NULL, &pct, &c) == 0);
	CHECK(pct == -7 && c);
	/* finta */
	CHECK(agm_batt_comando(" 15", &pct, &c) == 1 && pct == 15 && !c);
	CHECK(agm_batt_comando("5", &pct, &c) == 1 && pct == 5 && !c);
	CHECK(agm_batt_comando(" carica 40", &pct, &c) == 1 && pct == 40 && c);
	CHECK(agm_batt_comando("0", &pct, &c) == 1 && pct == 0 && !c);
	CHECK(agm_batt_comando("40 c", &pct, &c) == 1 && pct == 40 && c); /* come "batt N c" del client */
	CHECK(agm_batt_comando("100  carica ", &pct, &c) == 1 && pct == 100 && c);
	CHECK(agm_batt_comando("007", &pct, &c) == 1 && pct == 7 && !c);
	/* rifiutati: niente cambia */
	static const char *const NO[] = {"101", "1000", "-5", "15%", "carica", "c", "15 20", "vera 15", "15 vera",
	                                 "carica40", "x", "Carica 40", "vero", "1 5"};
	for (size_t i = 0; i < sizeof(NO) / sizeof(NO[0]); i++) {
		pct = -7;
		c = false;
		CHECK(agm_batt_comando(NO[i], &pct, &c) == -1);
		CHECK(pct == -7 && !c);
	}
}

TEST(test_agmenu_lingua_versione)
{
	/* italiano solo con la lingua di sistema italiana letta; inglese per tutto il resto */
	CHECK(agm_lingua(true, AGM_LANG_ITALIANO) == AGM_IT);
	CHECK(agm_lingua(false, AGM_LANG_ITALIANO) == AGM_EN);
	CHECK(agm_lingua(true, 1) == AGM_EN);  /* inglese americano */
	CHECK(agm_lingua(true, 18) == AGM_EN); /* inglese britannico */
	CHECK(agm_lingua(true, 0) == AGM_EN);  /* giapponese */
	CHECK(agm_lingua(true, 2) == AGM_EN);  /* francese */
	CHECK(agm_lingua(true, -1) == AGM_EN);
	/* versione.txt come lo scrive CMake (vita/versione.txt.in) e varianti accettate */
	char v[AGM_VERSIONE_MAX + 1];
	CHECK(agm_versione_da_testo("versione=0.2\nserie=2\nformato_dati=1\n", v, sizeof(v)));
	CHECK_STR(v, "0.2");
	CHECK(agm_versione_da_testo("serie=12\r\nversione=1.10\r\nformato_dati=3\r\n", v, sizeof(v)));
	CHECK_STR(v, "1.10");
	CHECK(agm_versione_da_testo("\xEF\xBB\xBFversione=0.3\n", v, sizeof(v))); /* BOM */
	CHECK_STR(v, "0.3");
	CHECK(agm_versione_da_testo("versione=12", v, sizeof(v))); /* senza a capo */
	CHECK_STR(v, "12");
	CHECK(agm_versione_da_testo("versione=123456789012345\n", v, sizeof(v))); /* 15 caratteri: il massimo */
	CHECK_STR(v, "123456789012345");
	/* rifiutate: "sconosciuta" */
	static const char *const NO[] = {
		"",
		"serie=2\nformato_dati=1\n",
		"versione=\n",
		"versione=.2\n",
		"versione=0.\n",
		"versione=0..2\n",
		"versione=0.2 \n",
		"versione= 0.2\n",
		"versione=v0.2\n",
		"versione=0,2\n",
		"versione=0.2\xC3\xA8\n",
		"versione=1234567890123456\n",
		"Versione=0.2\n",
		"xversione=0.2\n",
		"versione =0.2\n",
		"\xEF\xBBversione=0.2\n",
	};
	for (size_t i = 0; i < sizeof(NO) / sizeof(NO[0]); i++) {
		strcpy(v, "x");
		CHECK(!agm_versione_da_testo(NO[i], v, sizeof(v)));
		CHECK(v[0] == '\0');
	}
	CHECK(!agm_versione_da_testo("versione=0.2\n", v, 3)); /* non sta in out */
	CHECK(agm_versione_da_testo("versione=0.2\n", v, 4));
	CHECK(!agm_versione_da_testo(NULL, v, sizeof(v)));
	CHECK(!agm_versione_da_testo("versione=0.2\n", NULL, 8));
}

TEST(test_agmenu_testi)
{
	for (int id = 0; id < AGM_T_N; id++)
		for (int l = 0; l < AGM_LINGUE; l++) {
			const char *t = agm_testo(l, id);
			CHECK(t[0] != '\0');              /* nessun testo mancante */
			CHECK(strstr(t, "Vita") == NULL); /* la console si chiama PSVITA */
			CHECK(strlen(t) < 64);            /* stanno nel riquadro da 760 px con il testo da 22 px */
		}
	/* la console si chiama PSVITA in tutte e due le lingue */
	static const int PSVITA[] = {AGM_T_RIAVVIA,      AGM_T_SPEGNI,         AGM_T_RIAVVIA_DOMANDA,
	                             AGM_T_RIAVVIA_RIGA, AGM_T_SPEGNI_DOMANDA, AGM_T_SPEGNI_RIGA};
	for (size_t i = 0; i < sizeof(PSVITA) / sizeof(PSVITA[0]); i++)
		for (int l = 0; l < AGM_LINGUE; l++)
			CHECK(strstr(agm_testo(l, PSVITA[i]), "PSVITA") != NULL);
	/* i testi decisi (e quelli uguali al client) */
	CHECK_STR(agm_testo(AGM_IT, AGM_T_TITOLO), "Dreamware: menu di emergenza");
	CHECK_STR(agm_testo(AGM_IT, AGM_T_VERSIONE), "Versione installata: ");
	CHECK_STR(agm_testo(AGM_IT, AGM_T_SCONOSCIUTA), "sconosciuta");
	CHECK_STR(agm_testo(AGM_IT, AGM_T_APRI), "Apri Dreamware");
	CHECK_STR(agm_testo(AGM_IT, AGM_T_RIPRISTINA), "Ripristina la versione precedente");
	CHECK_STR(agm_testo(AGM_IT, AGM_T_RIAVVIA), "Riavvia la PSVITA");
	CHECK_STR(agm_testo(AGM_IT, AGM_T_SPEGNI), "Spegni la PSVITA");
	CHECK_STR(agm_testo(AGM_IT, AGM_T_RIAVVIA_SOTTO), "Si spegne e si riaccende");
	CHECK_STR(agm_testo(AGM_IT, AGM_T_SPEGNI_SOTTO), "Si spegne del tutto");
	CHECK_STR(agm_testo(AGM_IT, AGM_T_RIAVVIA_DOMANDA), "Riavviare la PSVITA?");
	CHECK_STR(agm_testo(AGM_IT, AGM_T_SPEGNI_DOMANDA), "Spegnere la PSVITA?");
	CHECK_STR(agm_testo(AGM_IT, AGM_T_CONTINUA), "Continua l'aggiornamento");
	CHECK_STR(agm_testo(AGM_IT, AGM_T_NESSUNA_PRECEDENTE), "Nessuna versione precedente sulla scheda di memoria.");
	CHECK_STR(agm_testo(AGM_IT, AGM_T_REINSTALLA), "Per riparare Dreamware reinstalla il VPK (guida nel README).");
	CHECK_STR(agm_testo(AGM_EN, AGM_T_TITOLO), "Dreamware: emergency menu");
	CHECK_STR(agm_testo(AGM_EN, AGM_T_RIAVVIA), "Restart the PSVITA");
	/* lingua sconosciuta: inglese; id fuori dalla tabella: "" */
	CHECK_STR(agm_testo(7, AGM_T_SI), "Yes");
	CHECK_STR(agm_testo(-1, AGM_T_SI), "Yes");
	CHECK_STR(agm_testo(AGM_IT, AGM_T_SI), "Sì");
	CHECK_STR(agm_testo(AGM_IT, AGM_T_N), "");
	CHECK_STR(agm_testo(AGM_IT, -1), "");
	/* nella fascia solo i simboli che la schermata sa disegnare ({X}, {O}, {+}); prima della fascia (titoli,
	 * voci, finestre, pulsanti) nessuno: si disegnano così come sono */
	CHECK(AGM_T_FASCIA_AVVISO == AGM_T_N - 1);
	for (int l = 0; l < AGM_LINGUE; l++) {
		for (int id = AGM_T_FASCIA_MENU; id < AGM_T_N; id++) {
			const char *t = agm_testo(l, id);
			CHECK(strchr(t, '{') != NULL);
			for (const char *p = strchr(t, '{'); p; p = strchr(p + 1, '{'))
				CHECK((p[1] == 'X' || p[1] == 'O' || p[1] == '+') && p[2] == '}');
		}
		for (int id = 0; id < AGM_T_FASCIA_MENU; id++)
			CHECK(strchr(agm_testo(l, id), '{') == NULL);
	}
}
