/* SPDX-License-Identifier: AGPL-3.0-or-later
 * Test delle scelte della pagina Aggiornamenti (dw/ota_vista.h, tappa 6): schermata e sottotitolo da tutte le
 * combinazioni dello stato su disco, ricorda.txt, barra e tempo del download, controllo automatico, codici d'errore
 * e messaggi. Niente rete né file. */
#include "dw/ota_vista.h"
#include "dwtest.h"

#include <stdint.h>
#include <stdio.h>
#include <string.h>

#define INST 4u          /* serie installata nelle prove */
#define ORA 1796900000ll /* 2026-12-10 */
#define GIORNO 86400ll

static dw_ota_ricorda ricorda(uint32_t trovata, uint32_t saltata, bool mano)
{
	dw_ota_ricorda r;
	dw_ota_ricorda_iniziale(&r, DW_OTA_CANALE_PROVA);
	r.controllo = ORA - 100;
	r.trovata = trovata;
	if (trovata)
		snprintf(r.versione, sizeof(r.versione), "0.%u", (unsigned)trovata);
	r.saltata = saltata;
	r.saltata_mano = mano;
	return r;
}

/* niente di aperto, tutto a posto, niente da installare */
static dw_ota_disco disco(const dw_ota_ricorda *r)
{
	dw_ota_disco d;
	memset(&d, 0, sizeof(d));
	d.aggiorna_installata = true;
	d.precedente = true;
	d.serie_installata = INST;
	d.canale = true;
	d.ora = ORA;
	d.ricorda = r;
	return d;
}

/* ------------------------------------------------------------ schermata */

/* La tabella della sezione 3 scritta come nel piano: il numero della riga che vale (11 e 12 non hanno una schermata
 * loro, si continua sotto) */
static int riga_attesa(const dw_ota_disco *d, const dw_ota_ricorda *r)
{
	bool aperto = d->giornale == 1, niente = d->giornale == 0 || (aperto && d->fase == DW_OI_OK);
	bool finale = d->fase == DW_OI_PREPARATO || d->fase == DW_OI_ANNULLATO || d->fase == DW_OI_RIPRISTINATO;
	if (d->giornale == -1 && d->elenco)
		return 1;
	if (d->giornale == -1 && d->scartabile)
		return 2;
	if (d->giornale == -1)
		return 3;
	if (aperto && (d->fase == DW_OI_INSTALLA || d->fase == DW_OI_RIPRISTINO))
		return 4;
	if (aperto && finale && d->fermo)
		return 5;
	if (aperto && finale)
		return 6;
	if (aperto && d->fase == DW_OI_PROVA)
		return 7;
	if (niente && d->in_prova)
		return 8;
	if (niente && !d->aggiorna_installata)
		return 9;
	if ((d->pacchetto == DW_OTA_PK_BUONO || d->pacchetto == DW_OTA_PK_DA_VERIFICARE) && d->pacchetto_serie > INST &&
	    d->pacchetto_serie >= r->trovata)
		return 10;
	if (r->trovata > INST && r->trovata == r->saltata)
		return 13;
	if (r->trovata > INST && d->manifesto_serie == r->trovata && d->pacchetto == DW_OTA_PK_ASSENTE)
		return 14;
	if (r->trovata > INST)
		return 15;
	if (!d->canale)
		return 16;
	if (r->controllo > 0 && r->controllo <= d->ora && d->ora - r->controllo < GIORNO)
		return 17;
	return 18;
}

static dw_ota_schermata schermata_attesa(int riga, const dw_ota_disco *d, const dw_ota_ricorda *r)
{
	switch (riga) {
	case 1:
	case 4: return DW_OTA_SC_NON_FINITO;
	case 2: return DW_OTA_SC_ILLEGGIBILE;
	case 3: return DW_OTA_SC_ILLEGGIBILE_FERMO;
	case 5:
	case 9: return DW_OTA_SC_REINSTALLA;
	case 6:
		if (d->aggiorna_aperta)
			return DW_OTA_SC_RIAVVIA;
		return d->al_lavoro ? DW_OTA_SC_SI_CHIUDE : DW_OTA_SC_CHIUSURA_FERMA;
	case 7:
		if (d->plugin_non_visti)
			return d->avvii >= 2 ? DW_OTA_SC_NON_FINITO : DW_OTA_SC_IN_PROVA_RIAVVIA;
		return DW_OTA_SC_IN_PROVA;
	case 8: return DW_OTA_SC_CHIUSURA_FERMA;
	case 10: return DW_OTA_SC_PRONTA;
	case 13: return r->saltata_mano ? DW_OTA_SC_TORNATA_MANO : DW_OTA_SC_TORNATA_GUASTO;
	case 14: return DW_OTA_SC_A_META;
	case 15: return DW_OTA_SC_DISPONIBILE;
	case 16: return DW_OTA_SC_SENZA_CANALE;
	case 17: return DW_OTA_SC_AGGIORNATA;
	default: return DW_OTA_SC_RIPOSO;
	}
}

static unsigned g_viste[DW_OTA_SCHERMATE], g_sotto[DW_OTA_SOTTOTITOLI];
static unsigned long g_casi;

/* una combinazione: la riga della tabella e le regole che valgono sempre. NULL = tutto torna */
static const char *guarda(const dw_ota_disco *d)
{
	const dw_ota_ricorda *r = d->ricorda;
	dw_ota_scelta e = dw_ota_scegli(d);
	int riga = riga_attesa(d, r);
	g_casi++;
	if ((unsigned)e.schermata >= DW_OTA_SCHERMATE || (unsigned)e.sottotitolo >= DW_OTA_SOTTOTITOLI)
		return "fuori scala";
	g_viste[e.schermata]++;
	g_sotto[e.sottotitolo]++;
	if (e.schermata != schermata_attesa(riga, d, r))
		return "schermata";
	/* pulsanti */
	if (e.x == DW_OTA_P_TORNA || e.o == DW_OTA_P_TORNA)
		return "Torna alla P fuori dal triangolo";
	if (e.triangolo != DW_OTA_P_NIENTE && e.triangolo != DW_OTA_P_TORNA)
		return "triangolo con un'altra scritta";
	bool torna = d->precedente && ((riga == 7 && e.schermata != DW_OTA_SC_NON_FINITO) || riga >= 10);
	if ((e.triangolo == DW_OTA_P_TORNA) != torna)
		return "Torna alla P";
	if (e.x == DW_OTA_P_INSTALLA && (riga != 10 || d->pacchetto != DW_OTA_PK_BUONO))
		return "Installa ora senza verifica buona";
	if (riga == 10 && d->pacchetto == DW_OTA_PK_BUONO && e.x != DW_OTA_P_INSTALLA)
		return "manca Installa ora";
	if (e.x == DW_OTA_P_NIENTE && !(riga == 10 && d->pacchetto == DW_OTA_PK_DA_VERIFICARE))
		return "niente su X";
	if (e.o == DW_OTA_P_NIENTE && (e.x != DW_OTA_P_HO_CAPITO || torna))
		return "O vuoto con altri pulsanti";
	/* riga 11: si toglie solo un pacchetto superato o rifiutato, e mai con un giornale aperto */
	bool togli = riga > 10 && (d->pacchetto == DW_OTA_PK_BUONO || d->pacchetto == DW_OTA_PK_RIFIUTATO);
	if (e.togli_pacchetto != togli)
		return "togli_pacchetto";
	/* nome e serie */
	bool nome = riga == 10 || riga == 13 || riga == 14 || riga == 15;
	if (nome ? e.serie <= INST : (e.serie != 0 || e.versione[0]))
		return "serie";
	if (riga == 10 ? e.serie != d->pacchetto_serie : (nome && e.serie != r->trovata))
		return "serie di un'altra versione";
	if (nome && riga != 10 && strcmp(e.versione, r->versione) != 0)
		return "versione";
	/* pallino */
	bool pallino = riga == 10 ? d->pacchetto_serie != r->saltata
	                          : riga <= 6 || riga == 8 || riga == 9 || riga == 14 || riga == 15 ||
	                                e.schermata == DW_OTA_SC_NON_FINITO;
	if (e.pallino != pallino)
		return "pallino";
	return NULL;
}

static void riferisci(const dw_ota_disco *d, const char *male, unsigned *n)
{
	if (!male)
		return;
	if ((*n)++ < 5)
		fprintf(stderr,
		        "  %s: giornale %d fase %d fermo %d avvii %u in_prova %d, pacchetto %d serie %u, manifesto %u, trovata %u, "
		        "saltata %u, controllo %lld\n",
		        male, d->giornale, (int)d->fase, d->fermo, (unsigned)d->avvii, d->in_prova, (int)d->pacchetto,
		        (unsigned)d->pacchetto_serie, (unsigned)d->manifesto_serie, (unsigned)d->ricorda->trovata,
		        (unsigned)d->ricorda->saltata, (long long)d->ricorda->controllo);
}

TEST(test_ota_vista_tutte)
{
	unsigned male = 0;
	memset(g_viste, 0, sizeof(g_viste));
	memset(g_sotto, 0, sizeof(g_sotto));
	g_casi = 0;

	/* righe 1-9: ogni giornale, ogni segno, con sotto niente, una versione trovata o una pronta */
	for (int sotto = 0; sotto < 3; sotto++) {
		dw_ota_ricorda r = ricorda(sotto ? 5 : 0, 0, false);
		for (int g = -1; g <= 1; g++)
			for (int fase = 0; fase < DW_OI_FASI; fase++)
				for (unsigned avvii = 0; avvii < 4; avvii++)
					for (unsigned b = 0; b < 1u << 9; b++) {
						dw_ota_disco d = disco(&r);
						d.giornale = g;
						d.fase = (dw_oi_fase)fase;
						d.avvii = avvii;
						d.elenco = b & 1;
						d.scartabile = b & 2;
						d.fermo = b & 4;
						d.plugin_non_visti = b & 8;
						d.al_lavoro = b & 16;
						d.aggiorna_aperta = b & 32;
						d.in_prova = b & 64;
						d.aggiorna_installata = b & 128;
						d.precedente = b & 256;
						if (sotto == 2) {
							d.pacchetto = DW_OTA_PK_BUONO;
							d.pacchetto_serie = d.manifesto_serie = 5;
							strcpy(d.pacchetto_versione, "0.5");
						}
						riferisci(&d, guarda(&d), &male);
					}
	}
	/* righe 10-18: ogni pacchetto, ogni cosa ricordata, senza giornale e con un giornale OK */
	static const uint32_t SERIE[] = {0, INST - 1, INST, 5, 6, 7};
	static const int64_t QUANDO[] = {0, ORA, ORA - 1, ORA - GIORNO + 1, ORA - GIORNO, ORA - 40 * GIORNO, ORA + 1};
	for (int pk = 0; pk < DW_OTA_PACCHETTI; pk++)
		for (size_t ps = 0; ps < DW_ARRAY_LEN(SERIE); ps++)
			for (size_t ms = 0; ms < DW_ARRAY_LEN(SERIE); ms++)
				for (size_t tr = 0; tr < DW_ARRAY_LEN(SERIE); tr++)
					for (size_t sa = 0; sa < DW_ARRAY_LEN(SERIE); sa++)
						for (size_t q = 0; q < DW_ARRAY_LEN(QUANDO); q++)
							for (unsigned b = 0; b < 1u << 4; b++) {
								dw_ota_ricorda r = ricorda(SERIE[tr], SERIE[sa], b & 1);
								r.controllo = QUANDO[q];
								dw_ota_disco d = disco(&r);
								d.giornale = b & 2 ? 1 : 0;
								d.fase = DW_OI_OK;
								d.canale = b & 4;
								d.precedente = b & 8;
								d.pacchetto = (dw_ota_pacchetto)pk;
								d.pacchetto_serie = SERIE[ps];
								d.manifesto_serie = SERIE[ms];
								riferisci(&d, guarda(&d), &male);
							}
	CHECK(male == 0);
	CHECK(g_casi == 3ul * 3 * 7 * 4 * 512 + 5ul * 6 * 6 * 6 * 6 * 7 * 16);
	/* nessuna schermata e nessun sottotitolo che non esca mai */
	for (int i = 0; i < DW_OTA_SCHERMATE; i++)
		CHECK(g_viste[i] > 0);
	for (int i = 0; i < DW_OTA_SOTTOTITOLI; i++)
		CHECK(g_sotto[i] > 0);
}

/* sottotitolo, pulsanti e pallino di ogni schermata: la tabella S2 e l'elenco di S1, con e senza versione P */
static void schermata(const dw_ota_disco *d0, dw_ota_schermata s, dw_ota_sottotitolo st, dw_ota_pulsante x,
                      dw_ota_pulsante o_con, dw_ota_pulsante o_senza, bool torna, bool pallino, const char *versione)
{
	for (int con = 0; con < 2; con++) {
		dw_ota_disco d = *d0;
		d.precedente = con;
		dw_ota_scelta e = dw_ota_scegli(&d);
		CHECK(e.schermata == s);
		CHECK(e.sottotitolo == st);
		CHECK(e.x == x);
		CHECK(e.triangolo == (con && torna ? DW_OTA_P_TORNA : DW_OTA_P_NIENTE));
		CHECK(e.o == (con ? o_con : o_senza));
		CHECK(e.pallino == pallino);
		CHECK_STR(e.versione, versione);
	}
}

TEST(test_ota_vista_schermate)
{
	dw_ota_ricorda r = ricorda(0, 0, false);
	dw_ota_disco d = disco(&r);
	/* B2, B, A */
	schermata(&d, DW_OTA_SC_AGGIORNATA, DW_OTA_ST_RECENTE, DW_OTA_P_CERCA, DW_OTA_P_CHIUDI, DW_OTA_P_CHIUDI, true, false,
	          "");
	d.ricorda = NULL;
	schermata(&d, DW_OTA_SC_RIPOSO, DW_OTA_ST_CERCA, DW_OTA_P_CERCA, DW_OTA_P_CHIUDI, DW_OTA_P_CHIUDI, true, false, "");
	d.canale = false;
	schermata(&d, DW_OTA_SC_SENZA_CANALE, DW_OTA_ST_VERSIONE, DW_OTA_P_HO_CAPITO, DW_OTA_P_CHIUDI, DW_OTA_P_NIENTE, true,
	          false, "");
	/* C, D, E */
	r = ricorda(5, 0, false);
	d = disco(&r);
	schermata(&d, DW_OTA_SC_DISPONIBILE, DW_OTA_ST_DISPONIBILE, DW_OTA_P_AGGIORNA, DW_OTA_P_CHIUDI, DW_OTA_P_CHIUDI, true,
	          true, "0.5");
	d.manifesto_serie = 5;
	schermata(&d, DW_OTA_SC_A_META, DW_OTA_ST_DISPONIBILE, DW_OTA_P_RIPRENDI, DW_OTA_P_CHIUDI, DW_OTA_P_CHIUDI, true, true,
	          "0.5");
	d.pacchetto = DW_OTA_PK_BUONO;
	d.pacchetto_serie = 5;
	strcpy(d.pacchetto_versione, "0.5");
	schermata(&d, DW_OTA_SC_PRONTA, DW_OTA_ST_PRONTA, DW_OTA_P_INSTALLA, DW_OTA_P_PIU_TARDI, DW_OTA_P_PIU_TARDI, true, true,
	          "0.5");
	/* M e M2 */
	r = ricorda(5, 5, false);
	d = disco(&r);
	schermata(&d, DW_OTA_SC_TORNATA_GUASTO, DW_OTA_ST_TOLTA, DW_OTA_P_RIPROVA, DW_OTA_P_CHIUDI, DW_OTA_P_CHIUDI, true,
	          false, "0.5");
	r.saltata_mano = true;
	schermata(&d, DW_OTA_SC_TORNATA_MANO, DW_OTA_ST_TOLTA, DW_OTA_P_RIMETTI, DW_OTA_P_CHIUDI, DW_OTA_P_CHIUDI, true, false,
	          "0.5");
	/* F, anche con un plugin nuovo non visto (1ª e 2ª apertura) */
	r = ricorda(5, 0, false);
	d = disco(&r);
	d.giornale = 1;
	d.fase = DW_OI_PROVA;
	d.in_prova = true;
	d.avvii = 1;
	schermata(&d, DW_OTA_SC_IN_PROVA, DW_OTA_ST_IN_PROVA, DW_OTA_P_HO_CAPITO, DW_OTA_P_CHIUDI, DW_OTA_P_NIENTE, true,
	          false, "");
	d.plugin_non_visti = true;
	schermata(&d, DW_OTA_SC_IN_PROVA_RIAVVIA, DW_OTA_ST_IN_PROVA, DW_OTA_P_HO_CAPITO, DW_OTA_P_CHIUDI, DW_OTA_P_NIENTE,
	          true, false, "");
	d.avvii = 2;
	schermata(&d, DW_OTA_SC_NON_FINITO, DW_OTA_ST_NON_FINITO, DW_OTA_P_APRI, DW_OTA_P_PIU_TARDI, DW_OTA_P_PIU_TARDI, false,
	          true, "");
	/* G, I, I2, riavvio, L */
	d.fase = DW_OI_INSTALLA;
	schermata(&d, DW_OTA_SC_NON_FINITO, DW_OTA_ST_NON_FINITO, DW_OTA_P_APRI, DW_OTA_P_PIU_TARDI, DW_OTA_P_PIU_TARDI, false,
	          true, "");
	d.fase = DW_OI_RIPRISTINATO;
	d.al_lavoro = true;
	schermata(&d, DW_OTA_SC_SI_CHIUDE, DW_OTA_ST_NON_FINITO, DW_OTA_P_HO_CAPITO, DW_OTA_P_NIENTE, DW_OTA_P_NIENTE, false,
	          true, "");
	d.aggiorna_aperta = true;
	schermata(&d, DW_OTA_SC_RIAVVIA, DW_OTA_ST_NON_FINITO, DW_OTA_P_HO_CAPITO, DW_OTA_P_NIENTE, DW_OTA_P_NIENTE, false,
	          true, "");
	d.aggiorna_aperta = d.al_lavoro = false;
	schermata(&d, DW_OTA_SC_CHIUSURA_FERMA, DW_OTA_ST_NON_FINITO, DW_OTA_P_RIPROVA, DW_OTA_P_CHIUDI, DW_OTA_P_CHIUDI,
	          false, true, "");
	d.fermo = true;
	schermata(&d, DW_OTA_SC_REINSTALLA, DW_OTA_ST_INTERVENTO, DW_OTA_P_HO_CAPITO, DW_OTA_P_NIENTE, DW_OTA_P_NIENTE, false,
	          true, "");
	/* N, N2 */
	d = disco(&r);
	d.giornale = -1;
	d.scartabile = true;
	schermata(&d, DW_OTA_SC_ILLEGGIBILE, DW_OTA_ST_INTERVENTO, DW_OTA_P_TOGLI, DW_OTA_P_PIU_TARDI, DW_OTA_P_PIU_TARDI,
	          false, true, "");
	d.scartabile = false;
	schermata(&d, DW_OTA_SC_ILLEGGIBILE_FERMO, DW_OTA_ST_INTERVENTO, DW_OTA_P_HO_CAPITO, DW_OTA_P_NIENTE, DW_OTA_P_NIENTE,
	          false, true, "");
	/* tutto a zero (ingresso non riempito): niente crolli, si chiede di reinstallare */
	memset(&d, 0, sizeof(d));
	CHECK(dw_ota_scegli(&d).schermata == DW_OTA_SC_REINSTALLA);
}

/* righe 10-12: il pacchetto pronto e quello che è successo intorno */
TEST(test_ota_vista_pacchetto)
{
	/* la 0.5 era pronta, poi si è trovata la 0.6: mai "Installa ora", la 0.5 si toglie e si propone la 0.6 */
	dw_ota_ricorda r = ricorda(6, 0, false);
	dw_ota_disco d = disco(&r);
	d.pacchetto = DW_OTA_PK_RIFIUTATO;
	d.pacchetto_serie = d.manifesto_serie = 5;
	strcpy(d.pacchetto_versione, "0.5");
	dw_ota_scelta e = dw_ota_scegli(&d);
	CHECK(e.schermata == DW_OTA_SC_DISPONIBILE && e.serie == 6 && e.togli_pacchetto);
	CHECK_STR(e.versione, "0.6");
	d.pacchetto = DW_OTA_PK_BUONO; /* serie_vista.txt non salvata: la verifica passa ancora, ma è superata */
	e = dw_ota_scegli(&d);
	CHECK(e.schermata == DW_OTA_SC_DISPONIBILE && e.serie == 6 && e.togli_pacchetto);
	/* prima della verifica niente si tocca, e il sottotitolo non promette la 0.5 */
	d.pacchetto = DW_OTA_PK_DA_VERIFICARE;
	e = dw_ota_scegli(&d);
	CHECK(e.schermata == DW_OTA_SC_DISPONIBILE && !e.togli_pacchetto);
	/* errore della scheda: niente si tocca, e non è un download a metà anche se il manifesto è quello giusto */
	d.pacchetto = DW_OTA_PK_NON_LETTO;
	d.manifesto_serie = 6;
	e = dw_ota_scegli(&d);
	CHECK(e.schermata == DW_OTA_SC_DISPONIBILE && !e.togli_pacchetto);
	/* rifiutato con il manifesto della stessa serie: va via anche il manifesto, quindi C e non D */
	d.pacchetto = DW_OTA_PK_RIFIUTATO;
	e = dw_ota_scegli(&d);
	CHECK(e.schermata == DW_OTA_SC_DISPONIBILE && e.togli_pacchetto);
	/* download a metà della 0.5 e trovata la 0.6: C, non D */
	d.pacchetto = DW_OTA_PK_ASSENTE;
	d.manifesto_serie = 5;
	CHECK(dw_ota_scegli(&d).schermata == DW_OTA_SC_DISPONIBILE);
	d.manifesto_serie = 6;
	CHECK(dw_ota_scegli(&d).schermata == DW_OTA_SC_A_META);
	CHECK(!dw_ota_scegli(&d).togli_pacchetto); /* il manifest.txt di un download a metà resta */

	/* VPK messo a mano: il pacchetto è della serie installata o di una più vecchia */
	r = ricorda(0, 0, false);
	d = disco(&r);
	d.pacchetto = DW_OTA_PK_BUONO;
	for (uint32_t s = INST - 1; s <= INST; s++) {
		d.pacchetto_serie = s;
		e = dw_ota_scegli(&d);
		CHECK(e.schermata == DW_OTA_SC_AGGIORNATA && e.togli_pacchetto);
	}
	/* pacchetto caricato dal PC, mai cercato: pronto anche se trovata è 0; il nome viene dal suo manifesto */
	d.pacchetto_serie = 5;
	strcpy(d.pacchetto_versione, "0.5");
	e = dw_ota_scegli(&d);
	CHECK(e.schermata == DW_OTA_SC_PRONTA && e.x == DW_OTA_P_INSTALLA && e.serie == 5);
	CHECK_STR(e.versione, "0.5");
	/* all'avvio: solo pronto.txt e ricorda.txt. Il sottotitolo c'è, "Installa ora" no */
	r = ricorda(5, 0, false);
	d.pacchetto = DW_OTA_PK_DA_VERIFICARE;
	d.pacchetto_versione[0] = '\0';
	e = dw_ota_scegli(&d);
	CHECK(e.schermata == DW_OTA_SC_PRONTA && e.sottotitolo == DW_OTA_ST_PRONTA && e.x == DW_OTA_P_NIENTE && e.pallino);
	CHECK_STR(e.versione, "0.5");
	r = ricorda(0, 0, false);
	CHECK_STR(dw_ota_scegli(&d).versione, ""); /* il nome non si sa ancora */
	/* una versione già tornata indietro e riscaricata si può installare, ma senza pallino */
	r = ricorda(5, 5, true);
	d.pacchetto = DW_OTA_PK_BUONO;
	e = dw_ota_scegli(&d);
	CHECK(e.schermata == DW_OTA_SC_PRONTA && e.x == DW_OTA_P_INSTALLA && !e.pallino);
	/* con un giornale aperto il pacchetto non si tocca e non si propone */
	d.giornale = 1;
	d.fase = DW_OI_PREPARATO;
	d.pacchetto = DW_OTA_PK_RIFIUTATO;
	e = dw_ota_scegli(&d);
	CHECK(e.schermata == DW_OTA_SC_CHIUSURA_FERMA && !e.togli_pacchetto);
}

/* ------------------------------------------------------------ ricorda.txt */

#define BUONO                                                                                                          \
	"formato=1\ncanale=stabile\ncontrollo=1796900000\ntrovata=5\nversione=0.5\navvisata=5\nsaltata=0\n"                \
	"saltata_mano=0\nfine=1\n"

static bool uguali(const dw_ota_ricorda *a, const dw_ota_ricorda *b)
{
	return a->canale == b->canale && a->controllo == b->controllo && a->trovata == b->trovata &&
	       strcmp(a->versione, b->versione) == 0 && a->avvisata == b->avvisata && a->saltata == b->saltata &&
	       a->saltata_mano == b->saltata_mano;
}

static bool vuoto(const dw_ota_ricorda *r, dw_ota_canale c)
{
	dw_ota_ricorda z;
	dw_ota_ricorda_iniziale(&z, c);
	return uguali(r, &z);
}

TEST(test_ota_vista_ricorda)
{
	dw_ota_ricorda r, q;
	char t[DW_OTA_RICORDA_TESTO_MAX];
	dw_ota_ricorda_iniziale(&r, DW_OTA_CANALE_STABILE);
	CHECK(r.controllo == 0 && r.trovata == 0 && r.avvisata == 0 && r.saltata == 0 && !r.saltata_mano);
	r.controllo = ORA;
	r.trovata = r.avvisata = 5;
	strcpy(r.versione, "0.5");
	size_t n = dw_ota_ricorda_testo(&r, t, sizeof(t));
	CHECK(n > 0 && n == strlen(t));
	CHECK_STR(t, BUONO);
	CHECK(dw_ota_ricorda_leggi(t, n, DW_OTA_CANALE_STABILE, &q) && uguali(&q, &r));
	/* il primo salvataggio (niente trovato) e i valori più grandi vanno e tornano */
	dw_ota_ricorda_iniziale(&r, DW_OTA_CANALE_PROVA);
	n = dw_ota_ricorda_testo(&r, t, sizeof(t));
	CHECK(n > 0 && dw_ota_ricorda_leggi(t, n, DW_OTA_CANALE_PROVA, &q) && uguali(&q, &r));
	r.controllo = 99999999999ll;
	r.trovata = r.avvisata = r.saltata = DW_OTA_SERIE_MAX;
	strcpy(r.versione, "99.99");
	r.saltata_mano = true;
	n = dw_ota_ricorda_testo(&r, t, sizeof(t));
	CHECK(n > 0 && dw_ota_ricorda_leggi(t, n, DW_OTA_CANALE_PROVA, &q) && uguali(&q, &r));
	CHECK(dw_ota_ricorda_testo(&r, t, n) == 0); /* manca il posto del NUL */
	CHECK_STR(t, "");
	/* altro canale: da capo */
	CHECK(!dw_ota_ricorda_leggi(BUONO, strlen(BUONO), DW_OTA_CANALE_PROVA, &q) && vuoto(&q, DW_OTA_CANALE_PROVA));
	/* file mancante, vuoto */
	CHECK(!dw_ota_ricorda_leggi(NULL, 0, DW_OTA_CANALE_STABILE, &q) && vuoto(&q, DW_OTA_CANALE_STABILE));
	CHECK(!dw_ota_ricorda_leggi("", 0, DW_OTA_CANALE_STABILE, &q) && vuoto(&q, DW_OTA_CANALE_STABILE));
	/* tagliato in ogni punto: sempre da capo, mai mezzo letto */
	for (size_t i = 0; i < strlen(BUONO); i++) {
		memset(&q, 0xaa, sizeof(q));
		CHECK(!dw_ota_ricorda_leggi(BUONO, i, DW_OTA_CANALE_STABILE, &q) && vuoto(&q, DW_OTA_CANALE_STABILE));
	}
	/* chiavi di una versione successiva e ordine diverso */
	static const char *const SI[] = {
		"formato=1\ncanale=stabile\ncontrollo=0\ntrovata=0\nversione=\navvisata=0\nsaltata=0\nsaltata_mano=0\n"
		"chiave_nuova=testo con spazi, è = qualunque\naltra=\nfine=1\n",
		"versione=0.5\nsaltata_mano=1\nsaltata=5\navvisata=3\ntrovata=5\ncontrollo=7\ncanale=stabile\nformato=1\n"
		"fine=1\n",
	};
	for (size_t i = 0; i < DW_ARRAY_LEN(SI); i++)
		CHECK(dw_ota_ricorda_leggi(SI[i], strlen(SI[i]), DW_OTA_CANALE_STABILE, &q));
	CHECK(q.trovata == 5 && q.saltata == 5 && q.saltata_mano && q.avvisata == 3 && q.controllo == 7);
	/* rovinati o di un formato sconosciuto: X sta per una riga di BUONO cambiata */
#define CON(f, c, k, tr, v, a, s, m, z) f "\n" c "\n" k "\n" tr "\n" v "\n" a "\n" s "\n" m "\n" z "\n"
#define F "formato=1"
#define C "canale=stabile"
#define K "controllo=1"
#define T "trovata=5"
#define V "versione=0.5"
#define A "avvisata=0"
#define S "saltata=0"
#define M "saltata_mano=0"
#define Z "fine=1"
	CHECK(dw_ota_ricorda_leggi(CON(F, C, K, T, V, A, S, M, Z), strlen(CON(F, C, K, T, V, A, S, M, Z)),
	                           DW_OTA_CANALE_STABILE, &q));
	static const char *const NO[] = {
		CON("formato=2", C, K, T, V, A, S, M, Z),
		CON(F, "canale=altro", K, T, V, A, S, M, Z),
		CON(F, "canale=", K, T, V, A, S, M, Z),
		CON(F, C, "controllo=-1", T, V, A, S, M, Z),
		CON(F, C, "controllo=01", T, V, A, S, M, Z),
		CON(F, C, "controllo=100000000000", T, V, A, S, M, Z),
		CON(F, C, "controllo=1\r", T, V, A, S, M, Z),
		CON(F, C, K, "trovata=", V, A, S, M, Z),
		CON(F, C, K, "trovata=1000000000", V, A, S, M, Z),
		CON(F, C, K, "trovata=5x", V, A, S, M, Z),
		CON(F, C, K, T, "versione=", A, S, M, Z), /* trovata senza nome */
		CON(F, C, K, T, "versione=05", A, S, M, Z),
		CON(F, C, K, T, "versione=0.100", A, S, M, Z),
		CON(F, C, K, T, "versione=.5", A, S, M, Z),
		CON(F, C, K, T, "versione=10.100", A, S, M, Z),
		CON(F, C, K, T, "versione=1.2.3", A, S, M, Z),
		CON(F, C, K, T, V, "avvisata=x", S, M, Z),
		CON(F, C, K, T, V, A, "saltata= 1", M, Z),
		CON(F, C, K, T, V, A, S, "saltata_mano=2", Z),
		CON(F, C, K, T, V, A, S, M, "fine=0"),
		CON(F, C, K, T, V, A, S, M, M "\n" Z),           /* chiave ripetuta */
		CON(F, C, K, T, V, A, S, M, "avanzo\n" Z),       /* riga senza '=' */
		CON(F, C, K, T, V, A, S, M, "\n" Z),             /* riga vuota */
		CON(F, C, K, T, V, A, S, M, "Chiave=1\n" Z),
		CON(F, C, K, T, V, A, S, M, "=1\n" Z),
		CON(F, C, K, T, V, A, S, M, Z "\naltra=1"),      /* qualcosa dopo la fine */
		F "\n" C "\n" K "\n" T "\n" V "\n" A "\n" S "\n" Z "\n", /* manca una chiave */
	};
#undef CON
#undef F
#undef C
#undef K
#undef T
#undef V
#undef A
#undef S
#undef M
#undef Z
	for (size_t i = 0; i < DW_ARRAY_LEN(NO); i++) {
		bool letto = dw_ota_ricorda_leggi(NO[i], strlen(NO[i]), DW_OTA_CANALE_STABILE, &q);
		CHECK(!letto && vuoto(&q, DW_OTA_CANALE_STABILE));
		if (letto)
			fprintf(stderr, "  ricorda accettato per sbaglio: caso %u\n", (unsigned)i);
	}
	/* lungo proprio il massimo sì, un byte in più no */
	char tanto[DW_OTA_RICORDA_TESTO_MAX + 2];
	const size_t coda = strlen("\n" "fine=1\n"), testa = strlen(BUONO) - strlen("fine=1\n");
	for (int in_piu = 0; in_piu < 2; in_piu++) {
		size_t tot = DW_OTA_RICORDA_TESTO_MAX + (size_t)in_piu;
		memset(tanto, 'x', sizeof(tanto));
		memcpy(tanto, BUONO, testa);
		tanto[testa + 1] = '=';
		memcpy(tanto + tot - coda, "\nfine=1\n", coda);
		CHECK(dw_ota_ricorda_leggi(tanto, tot, DW_OTA_CANALE_STABILE, &q) == (in_piu == 0));
	}
	/* valori fuori regola: niente testo */
	dw_ota_ricorda_iniziale(&r, DW_OTA_CANALE_STABILE);
	r.trovata = 5; /* senza nome */
	CHECK(dw_ota_ricorda_testo(&r, t, sizeof(t)) == 0);
	strcpy(r.versione, "0.x");
	CHECK(dw_ota_ricorda_testo(&r, t, sizeof(t)) == 0);
	strcpy(r.versione, "0.5");
	CHECK(dw_ota_ricorda_testo(&r, t, sizeof(t)) > 0);
	r.controllo = -1;
	CHECK(dw_ota_ricorda_testo(&r, t, sizeof(t)) == 0);
	r.controllo = 100000000000ll;
	CHECK(dw_ota_ricorda_testo(&r, t, sizeof(t)) == 0);
	r.controllo = 0;
	r.saltata = DW_OTA_SERIE_MAX + 1;
	CHECK(dw_ota_ricorda_testo(&r, t, sizeof(t)) == 0);
	r.saltata = 0;
	r.canale = (dw_ota_canale)2;
	CHECK(dw_ota_ricorda_testo(&r, t, sizeof(t)) == 0);
	CHECK(dw_ota_ricorda_testo(NULL, t, sizeof(t)) == 0);
	CHECK(dw_ota_ricorda_testo(&r, NULL, 10) == 0);
}

/* trovata che sale, scende e va a 0; versioni tornate indietro; cosa si vede e cosa si annuncia dopo */
TEST(test_ota_vista_trovata)
{
	dw_ota_ricorda r;
	dw_ota_ricorda_iniziale(&r, DW_OTA_CANALE_PROVA);
	dw_ota_disco d = disco(&r);
	CHECK(dw_ota_scegli(&d).schermata == DW_OTA_SC_RIPOSO);
	CHECK(!dw_ota_da_annunciare(&r, INST) && !dw_ota_da_annunciare(NULL, INST));
	/* niente di nuovo: è un controllo riuscito */
	CHECK(dw_ota_ricorda_cercato(&r, DW_OTA_RIFIUTO_SERIE, INST, "0.4", ORA));
	CHECK(r.controllo == ORA && r.trovata == 0);
	CHECK_STR(r.versione, "");
	CHECK(dw_ota_scegli(&d).schermata == DW_OTA_SC_AGGIORNATA);
	/* esce la 0.5: si annuncia una volta sola */
	CHECK(dw_ota_ricorda_cercato(&r, DW_OTA_OK, 5, "0.5", ORA + 1));
	CHECK(r.trovata == 5 && r.controllo == ORA + 1 && dw_ota_da_annunciare(&r, INST));
	CHECK_STR(r.versione, "0.5");
	CHECK(dw_ota_scegli(&d).schermata == DW_OTA_SC_DISPONIBILE);
	r.avvisata = r.trovata;
	CHECK(!dw_ota_da_annunciare(&r, INST));
	/* esce la 0.6, che si installa solo a mano: si annuncia lo stesso */
	CHECK(dw_ota_ricorda_cercato(&r, DW_OTA_RIFIUTO_COMPATIBILE, 6, "0.6", ORA + 2));
	CHECK(r.trovata == 6 && dw_ota_da_annunciare(&r, INST));
	r.avvisata = 6;
	/* la 0.6 viene tolta da GitHub e resta la 0.5, rifiutata perché più bassa di una già vista: trovata a 0, niente
	 * più "disponibile" */
	CHECK(dw_ota_ricorda_cercato(&r, DW_OTA_RIFIUTO_SERIE, 5, "0.5", ORA + 3));
	d.ora = ORA + 4;
	CHECK(r.trovata == 0 && r.avvisata == 6 && dw_ota_scegli(&d).schermata == DW_OTA_SC_AGGIORNATA);
	CHECK(!dw_ota_scegli(&d).pallino);
	/* può anche scendere senza passare da 0 (serie vista non salvata): nessun annuncio di una più vecchia */
	r.trovata = 6;
	CHECK(dw_ota_ricorda_cercato(&r, DW_OTA_OK, 5, "0.5", ORA + 4));
	CHECK(r.trovata == 5 && !dw_ota_da_annunciare(&r, INST));
	CHECK_STR(r.versione, "0.5");
	/* manifesto non autentico o non capito, o errore: non è un controllo riuscito e niente cambia */
	static const dw_ota_esito MALE[] = {DW_OTA_RIFIUTO_DIMENSIONI, DW_OTA_RIFIUTO_FIRMA,  DW_OTA_RIFIUTO_FORMATO,
	                                    DW_OTA_RIFIUTO_CHIAVE,     DW_OTA_RIFIUTO_CANALE, DW_OTA_RIFIUTO_REVOCA,
	                                    DW_OTA_ERRORE};
	dw_ota_ricorda prima = r;
	for (size_t i = 0; i < DW_ARRAY_LEN(MALE); i++)
		CHECK(!dw_ota_ricorda_cercato(&r, MALE[i], 9, "0.9", ORA + 5) && uguali(&r, &prima));

	/* la 0.7 torna indietro per un guasto: ha un nome anche se non era mai stata trovata dalla ricerca */
	dw_ota_ricorda_tornata(&r, 7, "0.7", false);
	CHECK(r.saltata == 7 && !r.saltata_mano && r.trovata == 7);
	CHECK_STR(r.versione, "0.7");
	CHECK(!dw_ota_da_annunciare(&r, INST));
	dw_ota_scelta e = dw_ota_scegli(&d);
	CHECK(e.schermata == DW_OTA_SC_TORNATA_GUASTO && !e.pallino);
	/* la ricerca la ritrova: resta tornata indietro */
	CHECK(dw_ota_ricorda_cercato(&r, DW_OTA_OK, 7, "0.7", ORA + 6));
	CHECK(dw_ota_scegli(&d).schermata == DW_OTA_SC_TORNATA_GUASTO && !dw_ota_da_annunciare(&r, INST));
	/* esce la 0.8: si propone e si annuncia */
	CHECK(dw_ota_ricorda_cercato(&r, DW_OTA_OK, 8, "0.8", ORA + 7));
	CHECK(dw_ota_scegli(&d).schermata == DW_OTA_SC_DISPONIBILE && dw_ota_da_annunciare(&r, INST));
	/* l'utente toglie la 0.8 quando era già uscita la 0.9: trovata non scende */
	CHECK(dw_ota_ricorda_cercato(&r, DW_OTA_OK, 9, "0.9", ORA + 8));
	dw_ota_ricorda_tornata(&r, 8, "0.8", true);
	CHECK(r.saltata == 8 && r.saltata_mano && r.trovata == 9);
	CHECK_STR(r.versione, "0.9");
	CHECK(dw_ota_scegli(&d).schermata == DW_OTA_SC_DISPONIBILE);
	/* installata la 0.9: non è più una novità */
	CHECK(!dw_ota_da_annunciare(&r, 9));
	d.serie_installata = 9;
	CHECK(dw_ota_scegli(&d).schermata == DW_OTA_SC_RIPOSO); /* il controllo è nel futuro rispetto a d.ora */
	char t[DW_OTA_RICORDA_TESTO_MAX];
	CHECK(dw_ota_ricorda_testo(&r, t, sizeof(t)) > 0);
}

/* ------------------------------------------------------------ barra e tempo */

TEST(test_ota_vista_barra)
{
	const uint32_t KB = 1024u;
	/* un aggiornamento tipico: 4 file, 2,2 MB, byte che arrivano a pezzi da 16 KB */
	const uint32_t F[] = {1400 * KB, 700 * KB, 150 * KB, 3 * KB};
	dw_ota_avanzamento a;
	memset(&a, 0, sizeof(a));
	for (size_t i = 0; i < DW_ARRAY_LEN(F); i++)
		a.byte += F[i];
	a.file = DW_ARRAY_LEN(F);
	uint32_t b = dw_ota_barra(&a, 0);
	CHECK(b == 0);
	unsigned male = 0, salto = 0;
	uint32_t ultimo_file = 0;
	for (size_t i = 0; i < DW_ARRAY_LEN(F); i++) {
		a.byte_ora = 0; /* rimandi: la barra aspetta */
		CHECK(dw_ota_barra(&a, b) == b);
		ultimo_file = b;
		for (uint32_t n = 0; n < F[i];) {
			n = F[i] - n > 16 * KB ? n + 16 * KB : F[i];
			a.byte_ora = n;
			uint32_t ora = dw_ota_barra(&a, b);
			male += ora < b || ora > DW_OTA_BARRA_PIENA;
			if (ora - b > salto)
				salto = ora - b;
			b = ora;
		}
		a.byte_fatti += F[i];
		a.file_fatti++;
		a.byte_ora = 0;
		CHECK(dw_ota_barra(&a, b) == b); /* a file finito non salta */
	}
	CHECK(male == 0);
	CHECK(b == DW_OTA_BARRA_PIENA);
	CHECK(ultimo_file > 850 && ultimo_file < 900); /* tutti i MB arrivati, un file ancora da chiedere */
	CHECK(salto < 130);                            /* con i soli byte il primo file varrebbe da solo 620 */

	/* un file che ricomincia da capo: ferma, mai indietro, poi riparte */
	memset(&a, 0, sizeof(a));
	a.byte = 4000 * KB;
	a.file = 2;
	a.byte_ora = 1500 * KB;
	b = dw_ota_barra(&a, 0);
	a.byte_ora = 0;
	CHECK(dw_ota_barra(&a, b) == b);
	a.byte_ora = 100 * KB;
	CHECK(dw_ota_barra(&a, b) == b);
	a.byte_ora = 1600 * KB;
	CHECK(dw_ota_barra(&a, b) > b);
	/* mai oltre il fondo, anche con conti sbagliati */
	a.byte_ora = 9000 * KB;
	CHECK(dw_ota_barra(&a, 0) < DW_OTA_BARRA_PIENA); /* i byte ci sono tutti, un file no */
	a.byte_fatti = 4000 * KB;
	a.file_fatti = 2;
	CHECK(dw_ota_barra(&a, 0) == DW_OTA_BARRA_PIENA);
	a.file_fatti = 200;
	CHECK(dw_ota_barra(&a, 0) == DW_OTA_BARRA_PIENA);
	/* piena solo a tutto arrivato */
	a.byte_fatti = 4000 * KB - 1;
	a.file_fatti = 2;
	a.byte_ora = 0;
	CHECK(dw_ota_barra(&a, 0) == DW_OTA_BARRA_PIENA - 1);
	/* pacchetto più grande ammesso e niente da scaricare */
	memset(&a, 0, sizeof(a));
	CHECK(dw_ota_barra(&a, 0) == 0);
	a.byte = a.byte_fatti = DW_OTA_TOTALE_BYTE_MAX;
	a.file = a.file_fatti = DW_OTA_FILE_MAX;
	CHECK(dw_ota_barra(&a, 0) == DW_OTA_BARRA_PIENA);
}

TEST(test_ota_vista_tempo)
{
	/* metà barra in 10 s: ne mancano 10 */
	CHECK(dw_ota_tempo(0, 500, 10000) == 10);
	/* riga vuota: prima di 2 s, sotto i 5 s, niente arrivato, barra piena */
	CHECK(dw_ota_tempo(0, 100, 1999) == 0);
	CHECK(dw_ota_tempo(0, 100, 2000) == 20);
	CHECK(dw_ota_tempo(0, 500, 4999) == 0);
	CHECK(dw_ota_tempo(0, 500, 5000) == 5);
	CHECK(dw_ota_tempo(0, 0, 60000) == 0);
	CHECK(dw_ota_tempo(300, 300, 60000) == 0);
	CHECK(dw_ota_tempo(300, 200, 60000) == 0);
	CHECK(dw_ota_tempo(0, DW_OTA_BARRA_PIENA, 60000) == 0);
	/* ripresa: conta solo la parte fatta in questo giro (200 su 1000 in 10 s, ne restano 200) */
	CHECK(dw_ota_tempo(600, 800, 10000) == 10);
	/* passi di 5 s fino a 90, poi minuti interi */
	CHECK(dw_ota_tempo(0, 500, 7400) == 5);
	CHECK(dw_ota_tempo(0, 500, 7500) == 10);
	CHECK(dw_ota_tempo(0, 500, 90000) == 90);
	CHECK(dw_ota_tempo(0, 500, 90001) == 120);
	CHECK(dw_ota_tempo(0, 500, 149999) == 120);
	CHECK(dw_ota_tempo(0, 500, 150000) == 180);
	/* ogni valore è uno dei due tipi che il testo sa scrivere */
	unsigned male = 0;
	for (uint32_t b = 1; b <= DW_OTA_BARRA_PIENA; b++)
		for (uint64_t ms = 0; ms < 400000; ms += 777) {
			uint32_t s = dw_ota_tempo(0, b, ms);
			male += s != 0 && !(s >= 5 && s <= 90 && s % 5 == 0) && !(s >= 120 && s % 60 == 0);
		}
	CHECK(male == 0);
}

/* ------------------------------------------------------------ controllo automatico */

TEST(test_ota_vista_24_ore)
{
	CHECK(!dw_ota_controllo_recente(ORA, 0)); /* mai */
	CHECK(dw_ota_controllo_recente(ORA, ORA));
	CHECK(dw_ota_controllo_recente(ORA, ORA - 1));
	CHECK(dw_ota_controllo_recente(ORA, ORA - GIORNO + 1));
	CHECK(!dw_ota_controllo_recente(ORA, ORA - GIORNO));
	CHECK(!dw_ota_controllo_recente(ORA, 1));
	CHECK(!dw_ota_controllo_recente(ORA, ORA + 1)); /* orologio corretto all'indietro */
	CHECK(!dw_ota_controllo_recente(0, ORA));       /* orologio a zero */
	CHECK(!dw_ota_controllo_recente(0, 0));
}

static dw_ota_auto_in auto_in(void)
{
	dw_ota_auto_in in;
	memset(&in, 0, sizeof(in));
	in.ora_us = 5000000;
	in.acceso = in.canale = in.wifi = in.avviato = in.ora_ok = true;
	in.ora = ORA;
	in.controllo = ORA - 2 * GIORNO;
	return in;
}

/* gira il ciclo del menu a passi di passo_us per s secondi: quante volte parte */
static unsigned gira(dw_ota_auto *a, dw_ota_auto_in *in, unsigned s, uint64_t passo_us)
{
	unsigned n = 0;
	for (uint64_t fine = in->ora_us + s * 1000000ull; in->ora_us < fine; in->ora_us += passo_us)
		n += dw_ota_auto_giro(a, in);
	return n;
}

TEST(test_ota_vista_auto)
{
	dw_ota_auto a;
	dw_ota_auto_in in = auto_in();
	memset(&a, 0, sizeof(a));
	/* dopo 60 s di menu e Wi-Fi, non prima */
	CHECK(gira(&a, &in, 60, 16667) == 0);
	CHECK(gira(&a, &in, 1, 16667) == 1);
	/* R8 occupato (chi chiama non fa partire niente): si riguarda dopo altri 60 s */
	CHECK(gira(&a, &in, 58, 16667) == 0);
	CHECK(gira(&a, &in, 3, 16667) == 1);
	/* riuscito: per 24 ore niente */
	in.controllo = in.ora;
	CHECK(gira(&a, &in, 200, 16667) == 0);
	in.ora += GIORNO;
	CHECK(dw_ota_auto_giro(&a, &in)); /* l'attesa era già finita */
	/* fallito: basta fino al prossimo risveglio, poi altri 60 s */
	a.fallito = true;
	CHECK(gira(&a, &in, 300, 16667) == 0);
	in.risvegli++;
	CHECK(gira(&a, &in, 60, 16667) == 0);
	CHECK(gira(&a, &in, 1, 16667) == 1);

	/* un buco di più di 2 s (partita, finestra, Impostazioni) fa ripartire l'attesa; uno di 2 s no */
	memset(&a, 0, sizeof(a));
	in = auto_in();
	CHECK(gira(&a, &in, 50, 16667) == 0);
	in.ora_us += 2000001;
	CHECK(gira(&a, &in, 60, 16667) == 0);
	CHECK(gira(&a, &in, 1, 16667) == 1);
	memset(&a, 0, sizeof(a));
	in = auto_in();
	CHECK(gira(&a, &in, 62, 2000000) == 1);
	/* Wi-Fi caduto un attimo: da capo */
	memset(&a, 0, sizeof(a));
	in = auto_in();
	CHECK(gira(&a, &in, 50, 16667) == 0);
	in.wifi = false;
	CHECK(!dw_ota_auto_giro(&a, &in));
	in.wifi = true;
	CHECK(gira(&a, &in, 60, 16667) == 0);
	CHECK(gira(&a, &in, 1, 16667) == 1);
	/* contatore che torna indietro: da capo, niente conti con il segno */
	memset(&a, 0, sizeof(a));
	in = auto_in();
	CHECK(gira(&a, &in, 50, 16667) == 0);
	in.ora_us = 1;
	CHECK(gira(&a, &in, 60, 16667) == 0);
	CHECK(gira(&a, &in, 1, 16667) == 1);

	/* una condizione che manca basta a fermarlo; appena torna, se i 60 s ci sono già, parte subito */
	for (int manca = 0; manca < 6; manca++) {
		memset(&a, 0, sizeof(a));
		in = auto_in();
		bool *const C[] = {&in.acceso, &in.canale, &in.avviato, &in.ora_ok};
		if (manca < 4)
			*C[manca] = false;
		else if (manca == 4)
			in.occupato = true;
		else
			in.controllo = in.ora - 10;
		CHECK(gira(&a, &in, 100, 16667) == 0);
		if (manca < 4)
			*C[manca] = true;
		else if (manca == 4)
			in.occupato = false;
		else
			in.controllo = in.ora + 10; /* orologio corretto all'indietro: vale come mai controllato */
		CHECK(dw_ota_auto_giro(&a, &in));
	}
}

/* ------------------------------------------------------------ messaggi */

TEST(test_ota_vista_avvisi)
{
	const int64_t TANTO = 500ll * 1024 * 1024, MB = 1024 * 1024;
	/* ogni fine possibile di dw_https_scarica con i dw_err con cui esce davvero (dw/scarico.h): riga per manifesto e
	 * firma, riga per un file */
	static const struct {
		dw_scarico_fine fine;
		dw_err e;
		dw_ota_avviso cerca, file;
	} T[] = {
		{DW_SCARICO_FATTO, DW_OK, DW_OTA_AV_NESSUNO, DW_OTA_AV_NESSUNO},
		{DW_SCARICO_URL, DW_ERR_REFUSED, DW_OTA_AV_RISPOSTA, DW_OTA_AV_RISPOSTA},
		{DW_SCARICO_RIMANDO, DW_ERR_REFUSED, DW_OTA_AV_RISPOSTA, DW_OTA_AV_RISPOSTA},
		{DW_SCARICO_TROPPI_RIMANDI, DW_ERR_REFUSED, DW_OTA_AV_RISPOSTA, DW_OTA_AV_RISPOSTA},
		{DW_SCARICO_HTTP, DW_ERR_REFUSED, DW_OTA_AV_RISPOSTA, DW_OTA_AV_RISPOSTA},
		{DW_SCARICO_RISPOSTA, DW_ERR_PARSE, DW_OTA_AV_RISPOSTA, DW_OTA_AV_RISPOSTA},
		{DW_SCARICO_NON_SUPPORTATO, DW_ERR_UNSUPPORTED, DW_OTA_AV_RISPOSTA, DW_OTA_AV_RISPOSTA},
		{DW_SCARICO_RANGE, DW_ERR_REFUSED, DW_OTA_AV_RISPOSTA, DW_OTA_AV_RISPOSTA},
		{DW_SCARICO_TROPPO_GRANDE, DW_ERR_BUFFER, DW_OTA_AV_RISPOSTA, DW_OTA_AV_RISPOSTA},
		{DW_SCARICO_DIMENSIONE, DW_ERR_REFUSED, DW_OTA_AV_RISPOSTA, DW_OTA_AV_RISPOSTA},
		{DW_SCARICO_CORTO, DW_ERR_NETWORK, DW_OTA_AV_CONNESSIONE, DW_OTA_AV_INTERROTTO},
		{DW_SCARICO_RETE, DW_ERR_NETWORK, DW_OTA_AV_CONNESSIONE, DW_OTA_AV_INTERROTTO},
		{DW_SCARICO_RETE, DW_ERR_TIMEOUT, DW_OTA_AV_CONNESSIONE, DW_OTA_AV_INTERROTTO},
		{DW_SCARICO_RETE, DW_ERR_CLOCK, DW_OTA_AV_ORA, DW_OTA_AV_ORA},
		{DW_SCARICO_RETE, DW_ERR_CRYPTO, DW_OTA_AV_SERVER, DW_OTA_AV_SERVER},
		{DW_SCARICO_RETE, DW_ERR_BUFFER, DW_OTA_AV_MEMORIA, DW_OTA_AV_MEMORIA},
		{DW_SCARICO_TEMPO, DW_ERR_TIMEOUT, DW_OTA_AV_CONNESSIONE, DW_OTA_AV_INTERROTTO},
		{DW_SCARICO_ANNULLATO, DW_ERR_CANCELLED, DW_OTA_AV_NESSUNO, DW_OTA_AV_NESSUNO},
		{DW_SCARICO_FERMATO, DW_ERR_CANCELLED, DW_OTA_AV_NESSUNO, DW_OTA_AV_NESSUNO},
		{DW_SCARICO_FILE, DW_ERR_UNKNOWN, DW_OTA_AV_SCHEDA_ERRORE, DW_OTA_AV_SCHEDA_ERRORE},
		{DW_SCARICO_PARAMETRI, DW_ERR_INVALID, DW_OTA_AV_RISPOSTA, DW_OTA_AV_RISPOSTA},
		{DW_SCARICO_MEMORIA, DW_ERR_BUFFER, DW_OTA_AV_MEMORIA, DW_OTA_AV_MEMORIA},
	};
	bool visto[DW_SCARICO_MEMORIA + 1] = {false};
	for (size_t i = 0; i < DW_ARRAY_LEN(T); i++) {
		visto[T[i].fine] = true;
		CHECK(dw_ota_avviso_scarico(false, T[i].e, T[i].fine, TANTO, MB) == T[i].cerca);
		CHECK(dw_ota_avviso_scarico(true, T[i].e, T[i].fine, TANTO, MB) == T[i].file);
	}
	for (int f = 0; f <= DW_SCARICO_MEMORIA; f++)
		CHECK(visto[f]);
	/* errori senza uno scaricamento (radici TLS, indirizzo non composto...): zitto solo se riuscito o annullato */
	for (int e = DW_OK; e >= DW_ERR_CANCELLED; e--)
		for (int file = 0; file < 2; file++)
			CHECK((dw_ota_avviso_scarico(file, (dw_err)e, DW_SCARICO_FATTO, TANTO, MB) == DW_OTA_AV_NESSUNO) ==
			      (e == DW_OK || e == DW_ERR_CANCELLED));
	CHECK(dw_ota_avviso_scarico(false, DW_ERR_CRYPTO, DW_SCARICO_FATTO, -1, 0) == DW_OTA_AV_SERVER);
	CHECK(dw_ota_avviso_scarico(true, DW_ERR_CLOCK, DW_SCARICO_FATTO, -1, 0) == DW_OTA_AV_ORA);
	CHECK(dw_ota_avviso_scarico(true, DW_ERR_INVALID, DW_SCARICO_FATTO, -1, 0) == DW_OTA_AV_RISPOSTA);
	CHECK(dw_ota_avviso_scarico(true, DW_ERR_UNKNOWN, DW_SCARICO_FATTO, 0, 0) == DW_OTA_AV_SCHEDA_PIENA);

	/* scheda piena o scheda rotta: lo stesso codice, decide lo spazio libero (byte che mancano più 1 MB) */
	CHECK(dw_ota_avviso_scarico(true, DW_ERR_UNKNOWN, DW_SCARICO_FILE, 0, 2 * MB) == DW_OTA_AV_SCHEDA_PIENA);
	CHECK(dw_ota_avviso_scarico(true, DW_ERR_UNKNOWN, DW_SCARICO_FILE, 3 * MB - 1, 2 * MB) == DW_OTA_AV_SCHEDA_PIENA);
	CHECK(dw_ota_avviso_scarico(true, DW_ERR_UNKNOWN, DW_SCARICO_FILE, 3 * MB, 2 * MB) == DW_OTA_AV_SCHEDA_ERRORE);
	CHECK(dw_ota_avviso_scarico(true, DW_ERR_UNKNOWN, DW_SCARICO_FILE, -1, 2 * MB) == DW_OTA_AV_SCHEDA_ERRORE);

	/* verifica del manifesto: ogni esito */
	for (int e = DW_OTA_OK; e <= DW_OTA_ERRORE; e++) {
		dw_ota_avviso a = dw_ota_avviso_verifica((dw_ota_esito)e, INST + 1, INST, true);
		CHECK((a == DW_OTA_AV_NESSUNO) == (e == DW_OTA_OK));
		/* la firma è buona ma il manifesto segue regole nate dopo questa versione: riprovare non serve, si dice come fare */
		bool regole = e == DW_OTA_RIFIUTO_FORMATO;
		CHECK((a == DW_OTA_AV_A_MANO) == (regole || e == DW_OTA_RIFIUTO_COMPATIBILE));
		bool falso = e != DW_OTA_OK && e != DW_OTA_RIFIUTO_SERIE && e != DW_OTA_RIFIUTO_COMPATIBILE && !regole &&
		             e != DW_OTA_ERRORE;
		CHECK((a == DW_OTA_AV_NON_AUTENTICO) == falso);
		/* un controllo riuscito non è mai "non autentico", e viceversa; con le regole nuove la versione non si sa */
		dw_ota_ricorda r = ricorda(0, 0, false);
		CHECK(dw_ota_ricorda_cercato(&r, (dw_ota_esito)e, INST + 1, "0.5", ORA) ==
		      (!falso && !regole && e != DW_OTA_ERRORE));
	}
	/* formato dei dati, come lo passa vita/client/ota_rete.c: più alto o uguale si installa da qui, più basso no */
	for (uint32_t inst = 1; inst <= 3; inst++)
		for (uint32_t nuovo = 1; nuovo <= 3; nuovo++)
			CHECK(dw_ota_avviso_verifica(DW_OTA_OK, INST + 1, INST, dw_ota_formato_ok(nuovo, inst)) ==
			      (nuovo >= inst ? DW_OTA_AV_NESSUNO : DW_OTA_AV_A_MANO));
	CHECK(dw_ota_avviso_verifica(DW_OTA_RIFIUTO_COMPATIBILE, INST + 1, INST, true) == DW_OTA_AV_A_MANO);
	CHECK(dw_ota_avviso_verifica(DW_OTA_RIFIUTO_SERIE, INST, INST, true) == DW_OTA_AV_GIA_RECENTE);
	CHECK(dw_ota_avviso_verifica(DW_OTA_RIFIUTO_SERIE, INST - 1, INST, true) == DW_OTA_AV_GIA_RECENTE);
	CHECK(dw_ota_avviso_verifica(DW_OTA_RIFIUTO_SERIE, INST + 1, INST, true) == DW_OTA_AV_NIENTE_DI_NUOVO);
	CHECK(dw_ota_avviso_verifica(DW_OTA_RIFIUTO_SERIE, INST + 2000, INST, true) == DW_OTA_AV_NIENTE_DI_NUOVO);
	CHECK(dw_ota_avviso_verifica(DW_OTA_ERRORE, INST + 1, INST, true) == DW_OTA_AV_MEMORIA);
	CHECK(DW_OTA_AV_SENZA_PRECEDENTE == DW_OTA_AVVISI - 1); /* 24 righe più "niente da dire" */
}
