/* SPDX-License-Identifier: AGPL-3.0-or-later
 * Le misure dell'interfaccia (dw/misure.h): zone comode per il dito e mai attaccate, testi che non toccano i pulsanti,
 * pagine lunghe che ci stanno, barra in alto con il nome della rete. Italiano e inglese, con le frasi vere. */
#include "dw/misure.h"
#include "dwtest.h"

#include "../../vita/client/ota_testi.h"
#include "../../vita/client/testi_client.h"
#include "testi_misura.h"

#include "dw/ota_manifesto.h"

#define COMODA 60 /* px: 7 mm meno uno */
#define STACCO 17 /* px: 2 mm */

/* quanto sporge un carattere sopra e sotto la sua riga di base */
enum { SU_TITOLO = 25, GIU_TITOLO = 8, SU_RIGA = 13, GIU_RIGA = 5 };

static int distanza(dw_rett a, dw_rett b)
{
	const int dx = a.x > b.x ? a.x - (b.x + b.w) : b.x - (a.x + a.w), dy = a.y > b.y ? a.y - (b.y + b.h) : b.y - (a.y + a.h);
	return dx > dy ? dx : dy;
}

static bool contiene(dw_rett fuori, dw_rett dentro)
{
	return dentro.x >= fuori.x && dentro.y >= fuori.y && dentro.x + dentro.w <= fuori.x + fuori.w && dentro.y + dentro.h <= fuori.y + fuori.h;
}

/* ------------------------------------------------------------ finestre */

static void finestre(void)
{
	static const int MAX_PULSANTI[DW_FIN_N] = {[DW_FIN_NORMALE] = 3, [DW_FIN_CASELLA] = 2, [DW_FIN_BARRA] = 1, [DW_FIN_ATTESA] = 1,
	                                           [DW_FIN_INTERNET] = 1, [DW_FIN_PAGINA] = 2, [DW_FIN_ZONE] = 3, [DW_FIN_QR] = 2};
	const dw_rett schermo = {0, 0, DW_SCHERMO_W, DW_SCHERMO_H};
	for (int f = 0; f < DW_FIN_N; f++) {
		const dw_rett r = dw_fin_rett(f);
		const dw_fin_mis *m = &DW_FIN[f];
		CHECK(contiene(schermo, r) && r.x * 2 + r.w == DW_SCHERMO_W && r.y * 2 + r.h == DW_SCHERMO_H);
		/* righe in ordine, senza toccarsi, e sopra i pulsanti */
		int y = m->titolo + GIU_TITOLO;
		CHECK(m->titolo - SU_TITOLO >= 12);
		const int righe[] = {m->riga1, m->riga2};
		for (size_t i = 0; i < 2; i++) {
			if (!righe[i])
				continue;
			CHECK(righe[i] - SU_RIGA >= y);
			y = righe[i] + GIU_RIGA;
		}
		if (f != DW_FIN_QR)
			CHECK(m->pulsanti - y >= STACCO);
		for (int n = 1; n <= MAX_PULSANTI[f]; n++) {
			for (int i = 0; i < n; i++) {
				const dw_rett p = dw_fin_pulsante(f, n, i), z = dw_fin_pulsante_zona(f, n, i);
				CHECK(contiene(r, z) && contiene(z, p) && z.h >= COMODA && z.w >= COMODA);
				CHECK(dw_fin_pulsante_a(f, n, p.x + p.w / 2, z.y) == i && dw_fin_pulsante_a(f, n, p.x + p.w / 2, z.y - 1) != i);
				for (int k = 0; k < i; k++)
					CHECK(distanza(z, dw_fin_pulsante_zona(f, n, k)) >= STACCO);
			}
		}
		CHECK(dw_fin_pulsante_a(f, 2, 2, 2) == -1);
	}
	/* casella e barra: comode anche loro, e lontane dai pulsanti */
	for (int i = 0; i < 2; i++)
		CHECK(distanza(dw_fin_casella(), dw_fin_pulsante_zona(DW_FIN_CASELLA, 2, i)) >= STACCO);
	CHECK(dw_fin_casella().h >= COMODA && contiene(dw_fin_rett(DW_FIN_CASELLA), dw_fin_casella()));
	CHECK(DW_CASELLA_Y - DW_FIN[DW_FIN_CASELLA].riga1 - GIU_RIGA >= 0 && DW_CASELLA_RIGA - SU_RIGA > DW_CASELLA_Y &&
	      DW_CASELLA_RIGA + GIU_RIGA < DW_CASELLA_Y + DW_CASELLA_H);
	const dw_rett barra = dw_fin_barra_zona();
	CHECK(barra.h >= COMODA && distanza(barra, dw_fin_pulsante_zona(DW_FIN_BARRA, 1, 0)) >= STACCO);
	CHECK(DW_BARRA_SOTTO - SU_RIGA >= DW_BARRA_Y + DW_BARRA_H && DW_FIN[DW_FIN_BARRA].pulsanti - DW_BARRA_SOTTO - GIU_RIGA >= STACCO);
	CHECK(dw_fin_barra_livello(0) == 1 && dw_fin_barra_livello(960) == 10 && dw_fin_barra_livello(480) == 5 && dw_fin_barra_livello(481 + 3) == 6);
	/* fasi della connessione via Internet, e "La PS5 non risponde ancora" sotto l'ultima */
	CHECK(DW_FASI_Y - SU_RIGA - DW_FIN[DW_FIN_INTERNET].riga1 - GIU_RIGA >= STACCO &&
	      DW_FIN[DW_FIN_INTERNET].pulsanti - (DW_FASI_Y + 4 * DW_FASI_PASSO) - GIU_RIGA >= STACCO);
	/* touch posteriore: il pannello fra le righe e lo stato */
	CHECK(DW_ZONE_PAN_Y - DW_FIN[DW_FIN_ZONE].riga2 - GIU_RIGA >= 8 && DW_ZONE_STATO - SU_RIGA - DW_ZONE_PAN_Y - DW_ZONE_PAN_H >= 8 &&
	      DW_FIN[DW_FIN_ZONE].pulsanti - DW_ZONE_STATO - GIU_RIGA >= STACCO);
}

/* I posti dei testi (testi_posti.h, provati da test_testi.c) non sono più larghi dello spazio vero */
static void larghezze(void)
{
	static const struct {
		int posto, largo;
	} P[] = {
		{TXP_VOCE, DW_XMB_TESTO_W}, {TXP_SOTTO, DW_XMB_TESTO_W},
		{TXP_TITOLO, 640 - 2 * DW_FIN_MARGINE}, {TXP_RIGA, 640 - 2 * DW_FIN_MARGINE}, {TXP_RIGAS, 640 - 2 * DW_FIN_MARGINE},
		{TXP_TITOLOC, 640 - 2 * DW_FIN_MARGINE}, {TXP_RIGAC, 640 - 2 * DW_FIN_MARGINE},
		{TXP_PULS, DW_PULS_W - DW_PULS_TESTO}, {TXP_PULS3, DW_PULS_W3 - DW_PULS_TESTO}, {TXP_PULSQ, DW_QR_PULS_W - DW_PULS_TESTO},
		{TXP_TITOLOQ, DW_QR_COL_W}, {TXP_QR16, DW_QR_COL_W}, {TXP_QR17, DW_QR_COL_W}, {TXP_ZONE, 840 - 2 * DW_FIN_MARGINE},
		{TXP_PAGINA, 840 - 2 * DW_PAGINA_MARGINE}, {TXP_MENU, DW_GIOCO_W - 36 - 28}, {TXP_MENUS, DW_GIOCO_W - 36 - 28},
		{TXP_MENUF, DW_GIOCO_W - 64}, {TXP_MENUT, DW_GIOCO_STAT_W - 56}, {TXP_STAT, DW_GIOCO_STAT_W - 56}, {TXP_CENTRO, DW_MSG_MAX_W - DW_MSG_PAD}};
	for (size_t i = 0; i < DW_ARRAY_LEN(P); i++) {
		if (P[i].largo < POSTI[P[i].posto].max)
			fprintf(stderr, "  posto %s: %d px, ma i testi si provano su %d\n", POSTI[P[i].posto].nome, P[i].largo, POSTI[P[i].posto].max);
		CHECK(P[i].largo >= POSTI[P[i].posto].max);
	}
}

/* ------------------------------------------------------------ pagine lunghe e QR */

/* Il passo fra le righe che fa stare tutto, come finestra_testo in main.c (0 = non ci sta neanche stretto) */
static int passo_pagina(const ott_paragrafo *p, int n, bool con_riga, int *righe)
{
	*righe = 0;
	int mezzi = 0;
	for (int i = 0; i < n; i++) {
		int r;
		const int w = misura_in(p[i].testo, TXP_PAGINA, 840 - 2 * DW_PAGINA_MARGINE, &r);
		CHECK(w <= 840 - 2 * DW_PAGINA_MARGINE);
		*righe += r;
		mezzi += p[i].stacco;
	}
	for (int passo = DW_PAGINA_PASSO; passo >= DW_PAGINA_PASSO_MIN; passo--)
		if ((con_riga ? DW_PAGINA_TESTO : DW_PAGINA_TESTO_SOLO) + (*righe - 1) * passo + mezzi * (passo / 2) <= DW_PAGINA_FINE)
			return passo;
	return 0;
}

static void pagine(void)
{
	/* una nota lunga quanto permette il manifesto, di parole normali */
	static const char *const LUNGA[2] = {
		"Parole normali di una nota lunga che arriva al limite del manifesto, centosessanta byte, per vedere se le righe bastano "
		"anche nella peggiore delle ipotesi qui",
		"Ordinary words of a long note that reaches the limit of the manifest, one hundred and sixty bytes, to see if the lines are "
		"enough in the worst possible case"};
	CHECK(DW_FIN[DW_FIN_PAGINA].pulsanti - DW_PAGINA_FINE >= 14 && DW_FIN[DW_FIN_PAGINA].riga1 + GIU_RIGA < DW_PAGINA_TESTO - SU_RIGA);
	for (int l = 0; l < DWT_LINGUE; l++) {
		ott_paragrafo p[OTT_DELICATA_MAX + DW_OTA_NOTE_MAX];
		char codice[160];
		int righe, passo;
		for (int c = 1; c < 4; c++) { /* aggiornamento delicato: si legge comodo, senza stringere le righe */
			passo = passo_pagina(p, ott_delicata(p, l, (c & 1) != 0, (c & 2) != 0), false, &righe);
			if (passo != DW_PAGINA_PASSO)
				fprintf(stderr, "  aggiornamento delicato, lingua %d, caso %d: %d righe a %d px\n", l, c, righe, passo);
			CHECK(passo == DW_PAGINA_PASSO);
		}
		passo = passo_pagina(p, ott_licenza(p, l, "https://github.com/dreamware-app/dreamware", codice, sizeof(codice)), true, &righe);
		CHECK(passo == DW_PAGINA_PASSO);
		/* novità: sei note lunghe, e tutti e due gli avvisi */
		memset(p, 0, sizeof(p));
		int n = 0;
		while (n < (int)DW_OTA_NOTE_MAX)
			p[n++].testo = LUNGA[l];
		p[n].stacco = true;
		p[n++].testo = ott_testo(l, OTT_T_NOVITA_RITIRATA);
		p[n++].testo = ott_testo(l, OTT_T_NOVITA_DELICATA);
		CHECK(passo_pagina(p, n, true, &righe) > 0);

		/* colonna del QR: istruzioni, dove sta il codice, e la nota più lunga, sopra il primo pulsante */
		int r1, r2, r3 = 0;
		misura_in(tx(l, TX_INQUADRA_CON_IL_TELEFONO_ACCEDI), TXP_QR16, DW_QR_COL_W, &r1);
		misura_in(tx(l, TX_IL_CODICE_E_NELLA_BARRA_DELL), TXP_QR17, DW_QR_COL_W, &r2);
		const int note[] = {TX_SONY_HA_ANNULLATO_L_ACCESSO, TX_NON_TROVO_IL_CODICE_SCRIVI_I_6, TX_ACCESSO_NON_AVVIATO_RIPROVA,
		                    TX_CODICE_NON_ACCETTATO_E_SCADUTO};
		for (size_t i = 0; i < DW_ARRAY_LEN(note); i++) {
			int r;
			misura_in(tx(l, note[i]), TXP_QR17, DW_QR_COL_W, &r);
			r3 = r > r3 ? r : r3;
		}
		const int ultima = DW_QR_TESTO + DW_QR_PASSO * r1 + DW_QR_STACCO + DW_QR_PASSO2 * r2 + DW_QR_STACCO + DW_QR_PASSO2 * (r3 - 1);
		CHECK(ultima + GIU_RIGA <= DW_FIN[DW_FIN_QR].pulsanti - DW_PULS_PAD);
	}
	CHECK(DW_QR_COL_X + DW_QR_COL_W <= DW_FIN[DW_FIN_QR].w - DW_FIN_MARGINE && DW_QR_LATO <= DW_FIN[DW_FIN_QR].h && 14 + DW_QR_LATO < DW_QR_COL_X);
}

/* ------------------------------------------------------------ menu principale */

static void menu_principale(void)
{
	/* la barra sta fra la tacca della categoria e la voce sotto; le tre voci sotto stanno intere sopra la fascia */
	CHECK(DW_XMB_BARRA_Y >= DW_XMB_NOME + 12 && DW_XMB_BARRA_Y + DW_XMB_BARRA_H <= DW_XMB_RIGA + DW_XMB_PASSO - DW_XMB_SU);
	CHECK(DW_XMB_RIGA + 3 * DW_XMB_PASSO + 16 + GIU_RIGA <= DW_XMB_FASCIA);
	CHECK(DW_XMB_PRIMA + 16 + GIU_RIGA <= DW_XMB_FILA - DW_XMB_ICONA / 2 && DW_XMB_PRIMA2 + 3 + GIU_TITOLO <= DW_XMB_PRIMA - 6 - 21);
	CHECK(DW_XMB_PASSO >= COMODA && DW_XMB_CAT_SU - DW_XMB_ALTO >= COMODA && DW_XMB_ALTO >= COMODA && DW_XMB_CAT_GIU - DW_XMB_CAT_SU >= COMODA &&
	      DW_XMB_CERCA_H >= COMODA);
	CHECK(DW_XMB_BARRA_X >= DW_XMB_TOCCO_X && DW_XMB_BARRA_X + DW_XMB_BARRA_W <= DW_XMB_TOCCO_X + DW_XMB_TOCCO_W);

	/* messaggio: mai sulla barra, mai su mezza voce, dentro lo schermo, zona larga almeno quanto le righe */
	for (int righe = 1; righe <= 2; righe++) {
		for (int largo = 50; largo <= 900; largo += 50) {
			const dw_rett m = dw_msg_rett(righe, largo), z = dw_msg_zona(m);
			CHECK(m.y >= DW_XMB_BARRA_Y + DW_XMB_BARRA_H && m.x >= 0 && m.x + m.w <= DW_SCHERMO_W && m.w >= DW_XMB_BARRA_W && m.h >= COMODA);
			CHECK(contiene(z, m) && z.x <= DW_XMB_TOCCO_X && z.x + z.w >= DW_XMB_TOCCO_X + DW_XMB_TOCCO_W);
			for (int k = 1; k <= 3; k++) {
				const int su = DW_XMB_RIGA + k * DW_XMB_PASSO - 6 - 21, giu = DW_XMB_RIGA + k * DW_XMB_PASSO + 16 + GIU_RIGA;
				CHECK((m.y <= su && m.y + m.h >= giu) || m.y >= giu || m.y + m.h <= su);
			}
		}
	}
	CHECK(dw_msg_zona((dw_rett){0, 0, 0, 0}).w == 0);

	/* barra in alto (draw_top): da destra percentuale, batteria, fulmine, ora, Wi-Fi e nome della rete. Accanto ai quattro
	 * quadratini resta posto per il nome della voce passata */
	for (int l = 0; l < DWT_LINGUE; l++) {
		char ora[16];
		dwt_componi(ora, sizeof(ora), l == DWT_IT ? "20:05" : tx(l, TX_ORA_PM), (dwt_valori){.s = {"12:05"}});
		const int ore = DW_SCHERMO_W - DW_XMB_DESTRA - largo("100%", 4, TXP_ALTO) - 7 - 35 - 20 - DW_XMB_GRUPPI - largo(ora, strlen(ora), TXP_ALTO) -
		                DW_XMB_GRUPPI;
		const int wifi[] = {ore - 26 - DW_XMB_RETE_ARIA - DW_XMB_RETE_W, ore - largo(tx(l, TX_WI_FI_NON_COLLEGATO), strlen(tx(l, TX_WI_FI_NON_COLLEGATO)), TXP_ALTO),
		                    ore - largo(tx(l, TX_WI_FI_COLLEGAMENTO), strlen(tx(l, TX_WI_FI_COLLEGAMENTO)), TXP_ALTO)};
		for (size_t i = 0; i < DW_ARRAY_LEN(wifi); i++) {
			const int nome = wifi[i] - DW_XMB_ARIA_WIFI - DW_XMB_TESTO_X, zona = wifi[i] - DW_XMB_ARIA_WIFI - DW_XMB_TOCCO_X;
			if (nome < 140)
				fprintf(stderr, "  voce accanto all'ora, lingua %d, caso %u: %d px\n", l, (unsigned)i, nome);
			CHECK(nome >= 140 && zona >= 200); /* almeno una decina di lettere, poi "…" */
		}
	}
}

/* ------------------------------------------------------------ menu in gioco */

static void menu_in_gioco(void)
{
	const dw_rett pannello = {DW_GIOCO_X, DW_GIOCO_Y, DW_GIOCO_W, DW_GIOCO_H};
	CHECK(pannello.y >= 0 && pannello.y + pannello.h <= DW_SCHERMO_H && DW_GIOCO_STAT_X >= DW_GIOCO_X + DW_GIOCO_W + 16 &&
	      DW_GIOCO_STAT_X + DW_GIOCO_STAT_W <= DW_SCHERMO_W);
	CHECK(dw_gioco_riga(0).y - DW_GIOCO_TITOLO >= GIU_TITOLO + 8);
	for (int i = 0; i < DW_GIOCO_VOCI; i++) {
		const dw_rett r = dw_gioco_riga(i), b = dw_gioco_barra(i);
		CHECK(r.h >= COMODA && contiene(pannello, r) && r.y + r.h < DW_GIOCO_Y + DW_GIOCO_FILO);
		CHECK(contiene(r, b));
		CHECK(b.y >= DW_GIOCO_RIGA + i * DW_GIOCO_PASSO - 6 + 1); /* la scritta resta fuori dalla barra */
		CHECK(dw_gioco_riga_a(r.x, r.y) == i && dw_gioco_riga_a(r.x + r.w - 1, r.y + r.h - 1) == i && dw_gioco_riga_a(r.x - 1, r.y) == -1);
	}
	CHECK(dw_gioco_riga_a(200, dw_gioco_riga(0).y - 1) == -1 && dw_gioco_riga_a(200, DW_GIOCO_Y + DW_GIOCO_FILO) == -1);
	/* a destra di "Dreamware" e dei quattro quadratini resta posto per il nome della PS5 */
	const int titolo = 32 + largo("Dreamware", 9, TXP_TITOLO) + 16 + 4 * 14 + 16;
	static const char nome[] = "PS5 del salotto";
	if (DW_GIOCO_W - 32 - titolo < largo(nome, strlen(nome), TXP_STAT))
		fprintf(stderr, "  nome della PS5 nel menu in gioco: %d px su %d\n", largo(nome, strlen(nome), TXP_STAT), DW_GIOCO_W - 32 - titolo);
	CHECK(DW_GIOCO_W - 32 - titolo >= largo(nome, strlen(nome), TXP_STAT));
	/* "via Internet" va accanto al tempo di gioco */
	for (int l = 0; l < DWT_LINGUE; l++) {
		char t[128];
		dwt_componi(t, sizeof(t), tx(l, TX_IN_GIOCO_DA), (dwt_valori){.s = {"59"}, .n = {599}});
		strncat(t, tx(l, TX_VIA_INTERNET), sizeof(t) - strlen(t) - 1);
		const int w = largo(t, strlen(t), TXP_STAT);
		if (w > DW_GIOCO_STAT_W - 56)
			fprintf(stderr, "  \"%s\": %d px\n", t, w);
		CHECK(w <= DW_GIOCO_STAT_W - 56);
	}
}

TEST(test_misure)
{
	finestre();
	larghezze();
	pagine();
	menu_principale();
	menu_in_gioco();
}
