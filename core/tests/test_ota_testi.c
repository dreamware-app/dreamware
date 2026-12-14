/* SPDX-License-Identifier: AGPL-3.0-or-later
 * Test dei testi del client sugli aggiornamenti (vita/client/ota_testi.h, tappa 6): lunghezze, "PSVITA", niente
 * trattini lunghi, stessi valori nelle due colonne, righe composte, e ogni caso di dw/ota_vista.h con la sua frase:
 * gli elenchi ATTESE, ATTESI e FRASI sono scritti a mano dal piano, così due voci scambiate nelle tabelle si vedono.
 * Piano: piano_tappa6.md, sezioni 2, 6.3, 7 e 11; piano_tappa5.md, sezione 10. */
#include "dwtest.h"

#include "../../vita/client/ota_testi.h"
#include "../../vita/client/segreti_testi.h"
#include "dw/common.h"
#include "menu_logica.h" /* il menu di emergenza: alcune frasi sono le stesse */
#include "ota_percorsi.h" /* DW_OI_APP_DREAMWARE */

#include <stdint.h>
#include <stdio.h>
#include <string.h>

#define TITOLO_MAX 34    /* caratteri */
#define RIGA_MAX 80
#define CENTRO_MAX 127   /* byte: toast_t.text in main.c, NUL escluso */
#define PULSANTE_MAX 20  /* 250 px (180 con tre pulsanti) con il font da 16 */
#define PAGINA_COLONNE 95 /* finestra alta, 690 px utili */
#define PAGINA_RIGHE 17
#define LUNGA "99.99"    /* la versione più lunga (dw_ota_scelta.versione) */

/* ------------------------------------------------------------ controlli su un testo */

/* Caratteri di un testo UTF-8, -1 se non è valido (sequenze tagliate, troppo lunghe, surrogati). */
static int caratteri(const char *t)
{
	int n = 0;
	for (const unsigned char *p = (const unsigned char *)t; *p; n++) {
		int seguono = *p < 0x80 ? 0 : (*p & 0xE0) == 0xC0 ? 1 : (*p & 0xF0) == 0xE0 ? 2 : (*p & 0xF8) == 0xF0 ? 3 : -1;
		uint32_t c = seguono == 0 ? *p : *p & (0x3Fu >> seguono);
		if (seguono < 0)
			return -1;
		p++;
		for (int i = 0; i < seguono; i++, p++) {
			if ((*p & 0xC0) != 0x80)
				return -1;
			c = c << 6 | (*p & 0x3Fu);
		}
		static const uint32_t MINIMO[] = {0, 0x80, 0x800, 0x10000};
		if (c < MINIMO[seguono] || (c >= 0xD800 && c < 0xE000) || c > 0x10FFFF)
			return -1;
	}
	return n;
}

static bool lettera(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); }

/* "Vita", "PS Vita", "PSVita", "PS VITA"... La console si scrive solo "PSVITA"; "vita" dentro un'altra parola va bene, e
 * VitaShell è il nome di un'app. */
static bool console_sbagliata(const char *t)
{
	for (const char *p = t; *p; p++) {
		char b[5] = "";
		for (int i = 0; i < 4 && p[i]; i++)
			b[i] = (char)(p[i] | 0x20);
		if (strcmp(b, "vita") != 0 || strncmp(p, "VitaShell", 9) == 0)
			continue;
		if (p - t >= 2 && strncmp(p - 2, "PSVITA", 6) == 0)
			continue;
		if (p > t && lettera(p[-1]) && !(p - t >= 2 && strncmp(p - 2, "PS", 2) == 0))
			continue;
		return true;
	}
	return false;
}

/* trattini lunghi: da U+2012 a U+2015, e il segno meno U+2212 */
static bool trattino_lungo(const char *t)
{
	for (const char *p = t; *p; p++)
		if ((memcmp(p, "\xE2\x80", 2) == 0 && p[2] >= '\x92' && p[2] <= '\x95') || strncmp(p, "\xE2\x88\x92", 3) == 0)
			return true;
	return false;
}

/* "sd" per "%s ... %d": i valori di un testo, nell'ordine. Un '%' seguito da un'altra lettera non si sa mettere. */
static bool valori(const char *t, char out[8])
{
	int n = 0;
	for (const char *p = strchr(t, '%'); p; p = strchr(p + 1, '%')) {
		if (p[1] == 's' || p[1] == 'd') {
			if (n < 7)
				out[n++] = p[1];
		} else if (lettera(p[1]) || (p[1] >= '0' && p[1] <= '9') || p[1] == '%') {
			return false;
		}
	}
	out[n] = '\0';
	return true;
}

/* ------------------------------------------------------------ la tabella */

static void tabella(void)
{
	CHECK_STR(ott_testo(OTT_IT, OTT_T_NIENTE), "");
	for (int id = OTT_T_NIENTE + 1; id < OTT_T_N; id++) {
		const char *it = OTT_TESTI[id][OTT_IT], *en = OTT_TESTI[id][OTT_EN];
		char vi[8] = "", ve[8] = "";
		bool c_e = it && it[0];
		if (!c_e)
			fprintf(stderr, "  testo %d: manca l'italiano\n", id);
		CHECK(c_e);
		if (!c_e)
			continue;
		int male = dwtest_failures;
		CHECK(valori(it, vi));
		CHECK(strlen(vi) <= 4);
		for (int l = 0; l < OTT_LINGUE; l++) {
			const char *t = ott_testo(l, id);
			CHECK(t[0] != '\0');
			CHECK(caratteri(t) > 0);
			CHECK(!console_sbagliata(t));
			CHECK(!trattino_lungo(t));
			CHECK(strchr(t, '\n') == NULL && strchr(t, '\t') == NULL && strstr(t, "  ") == NULL);
			CHECK(t[0] != ' ' && t[strlen(t) - 1] != ' ');
			/* i simboli dei tasti si disegnano solo nei sottotitoli: nelle finestre uscirebbero così come sono */
			CHECK((strchr(t, '{') != NULL) == (id == OTT_T_PS_SOTTO || id == OTT_T_AP_SOTTO_NO || id == OTT_T_AP_SOTTO_A_MANO ||
			                                       id == OTT_T_BL_SOTTO_NO));
		}
		CHECK(en && en[0] && valori(en, ve) && strcmp(vi, ve) == 0);
		if (dwtest_failures != male)
			fprintf(stderr, "  testo %d: \"%s\"\n", id, it);
	}
	/* l'inglese c'è sempre; una lingua sconosciuta vale inglese */
	CHECK_STR(ott_testo(OTT_EN, OTT_T_AGGIORNAMENTI), "Updates");
	CHECK_STR(ott_testo(OTT_EN, OTT_T_DEL_TARDI), "Later");
	CHECK_STR(ott_testo(7, OTT_T_DEL_TARDI), "Later");
	CHECK_STR(ott_testo(OTT_IT, OTT_T_DEL_TARDI), "Più tardi");
	for (int id = OTT_T_DEL_TITOLO; id < OTT_T_N; id++)
		CHECK(OTT_TESTI[id][OTT_EN] && OTT_TESTI[id][OTT_EN][0] && strcmp(OTT_TESTI[id][OTT_EN], OTT_TESTI[id][OTT_IT]) != 0);
	CHECK_STR(ott_testo(OTT_IT, -1), "");
	CHECK_STR(ott_testo(OTT_EN, OTT_T_N), "");

	/* i controlli qui sopra vedono davvero gli errori */
	CHECK(console_sbagliata("la Vita") && console_sbagliata("PS Vita") && console_sbagliata("PSVita") &&
	      console_sbagliata("PS VITA") && console_sbagliata("vita"));
	CHECK(!console_sbagliata("con VitaShell apri") && console_sbagliata("VitaShell sulla Vita") && console_sbagliata("Vitashell"));
	CHECK(!console_sbagliata("PSVITA") && !console_sbagliata("la PSVITA, evitare") && !console_sbagliata("vit"));
	CHECK(trattino_lungo("a \xE2\x80\x94 b") && trattino_lungo("a \xE2\x80\x93 b") && !trattino_lungo("a - b") &&
	      !trattino_lungo("\xE2\x80\xA6"));
	CHECK(caratteri("perché") == 6 && caratteri("a\xC3") == -1 && caratteri("\xC0\x80") == -1 && caratteri("\xA8") == -1 &&
	      caratteri("\xED\xA0\x80") == -1 && caratteri("· …") == 3);
	char v[8];
	CHECK(valori("%s di %s, %d di %d", v) && strcmp(v, "ssdd") == 0);
	CHECK(valori("al 50%.", v) && v[0] == '\0' && valori("50%", v));
	CHECK(!valori("%u", v) && !valori("%02d", v) && !valori("%%", v));
}

static void componi(void)
{
	char t[160];
	ott_componi(t, sizeof(t), OTT_IT, OTT_T_SOTTO_PRONTA, "0.2", "0.3", 0, 0);
	CHECK_STR(t, "Versione 0.2 · la 0.3 è pronta da installare");
	ott_componi(t, sizeof(t), OTT_IT, OTT_T_SCARICO_RIGA, "1,2", "2,2", 2, 4);
	CHECK_STR(t, "1,2 di 2,2 MB · file 2 di 4");
	ott_componi(t, sizeof(t), OTT_IT, OTT_T_SCARICO_RIPROVO, NULL, NULL, 1, 3);
	CHECK_STR(t, "Connessione persa: riprovo (1 di 3)");
	ott_componi(t, sizeof(t), OTT_IT, OTT_T_BATTERIA_1, "x", "y", 1, 2); /* il 50% resta 50% */
	CHECK_STR(t, "Collega il caricatore o ricarica la PSVITA almeno al 50%.");
	ott_componi(t, sizeof(t), OTT_IT, OTT_T_DREAMWARE, NULL, NULL, 0, 0); /* mai un puntatore nullo */
	CHECK_STR(t, "Dreamware ");
	ott_componi(t, sizeof(t), OTT_IT, OTT_T_DREAMWARE, "%s%d", NULL, 7, 7); /* un valore non si rilegge */
	CHECK_STR(t, "Dreamware %s%d");
	ott_componi(t, sizeof(t), OTT_IT, OTT_T_N, "0.2", NULL, 0, 0);
	CHECK_STR(t, "");
	/* taglio: mai a metà di un carattere, sempre terminato, niente oltre cap */
	const char *intero = ott_testo(OTT_IT, OTT_T_SOTTO_RECENTE);
	char tutto[160];
	ott_componi(tutto, sizeof(tutto), OTT_IT, OTT_T_SOTTO_RECENTE, "0.2", NULL, 0, 0);
	CHECK(strlen(tutto) == strlen(intero) + 1); /* "0.2" al posto di "%s" */
	for (size_t cap = 1; cap <= strlen(tutto) + 2; cap++) {
		memset(t, 'z', sizeof(t));
		ott_componi(t, cap, OTT_IT, OTT_T_SOTTO_RECENTE, "0.2", NULL, 0, 0);
		size_t n = strlen(t);
		CHECK(n < cap && t[cap] == 'z' && caratteri(t) >= 0 && strncmp(t, tutto, n) == 0);
		CHECK(n + 1 == cap || n == strlen(tutto) || ((unsigned char)tutto[n] & 0xC0) == 0xC0);
	}
	strcpy(t, "x");
	ott_componi(t, 0, OTT_IT, OTT_T_DREAMWARE, "0.2", NULL, 0, 0);
	ott_componi(NULL, 10, OTT_IT, OTT_T_DREAMWARE, "0.2", NULL, 0, 0);
	CHECK_STR(t, "x");
}

/* ------------------------------------------------------------ finestre */

/* Lunghezze di una finestra composta, e nessun taglio: righe e pulsanti stanno nei loro spazi con margine. */
static void finestra_ok(const ott_finestra *f, const char *quale, int caso)
{
	int male = dwtest_failures;
	CHECK(f->titolo[0] != '\0' && caratteri(f->titolo) > 0 && caratteri(f->titolo) <= TITOLO_MAX);
	CHECK(f->riga1[0] != '\0' && caratteri(f->riga1) > 0 && caratteri(f->riga1) <= RIGA_MAX);
	CHECK(caratteri(f->riga2) >= 0 && caratteri(f->riga2) <= RIGA_MAX);
	CHECK(f->x[0] != '\0' && caratteri(f->x) <= PULSANTE_MAX);
	CHECK(caratteri(f->triangolo) >= 0 && caratteri(f->triangolo) <= PULSANTE_MAX);
	CHECK(caratteri(f->o) >= 0 && caratteri(f->o) <= PULSANTE_MAX);
	CHECK(strlen(f->titolo) + 1 < sizeof(f->titolo) && strlen(f->riga1) + 1 < sizeof(f->riga1) &&
	      strlen(f->riga2) + 1 < sizeof(f->riga2) && strlen(f->x) + 1 < sizeof(f->x) &&
	      strlen(f->triangolo) + 1 < sizeof(f->triangolo) && strlen(f->o) + 1 < sizeof(f->o));
	/* nessun valore dimenticato o vuoto ("La  è pronta", "Torna alla ") */
	const char *const t[] = {f->titolo, f->riga1, f->riga2, f->x, f->triangolo, f->o};
	for (size_t i = 0; i < DW_ARRAY_LEN(t); i++) {
		CHECK(strstr(t[i], "%s") == NULL && strstr(t[i], "%d") == NULL && strstr(t[i], "  ") == NULL);
		CHECK(t[i][0] == '\0' || t[i][strlen(t[i]) - 1] != ' ');
	}
	if (dwtest_failures != male)
		fprintf(stderr, "  %s %d: \"%s\" / \"%s\" / \"%s\" [%s] [%s] [%s]\n", quale, caso, f->titolo, f->riga1, f->riga2, f->x,
		        f->triangolo, f->o);
}

/* una scelta come la darebbe dw_ota_scegli, con i pulsanti veri e il triangolo dove può esserci */
static dw_ota_scelta scelta(dw_ota_schermata s, const char *versione)
{
	dw_ota_scelta e;
	memset(&e, 0, sizeof(e));
	e.schermata = s;
	e.x = DW_OTA_P_HO_CAPITO;
	e.triangolo = DW_OTA_P_TORNA;
	e.o = DW_OTA_P_CHIUDI;
	dw_strlcpy(e.versione, versione, sizeof(e.versione));
	return e;
}

/* S1 e S2 del piano: versione installata 0.2, nuova 0.3, precedente 0.1 */
typedef struct {
	const char *titolo, *riga1, *riga2, *x, *triangolo, *o;
} frasi;
#define TORNA "Torna alla 0.1"
static const struct {
	frasi f;
	const char *sotto; /* dopo "Versione 0.2" */
} ATTESE[DW_OTA_SCHERMATE] = {
	[DW_OTA_SC_SENZA_CANALE] = {{"Dreamware 0.2", "Gli aggiornamenti via Internet non ci sono ancora.",
	                             "Per ora si reinstalla il VPK (guida nel README).", "Ho capito", TORNA, "Chiudi"},
	                            ""},
	[DW_OTA_SC_RIPOSO] = {{"Dreamware 0.2", "Guarda se c'è una versione nuova.", "", "Cerca ora", TORNA, "Chiudi"},
	                      " · cerca la versione nuova"},
	[DW_OTA_SC_AGGIORNATA] = {{"Dreamware 0.2", "Hai già la versione più recente.", "", "Cerca ora", TORNA, "Chiudi"},
	                          " · è la più recente"},
	[DW_OTA_SC_DISPONIBILE] = {{"Dreamware 0.2", "È disponibile la 0.3.", "", "Aggiorna", TORNA, "Chiudi"},
	                           " · disponibile la 0.3"},
	[DW_OTA_SC_A_META] = {{"Dreamware 0.2", "È disponibile la 0.3.", "Il download riprende da dove era arrivato.",
	                       "Riprendi", TORNA, "Chiudi"},
	                      " · disponibile la 0.3"},
	[DW_OTA_SC_PRONTA] = {{"Dreamware 0.2", "La 0.3 è pronta da installare.",
	                       "Dreamware si chiude e la PSVITA si riavvia da sola.", "Installa ora", TORNA, "Più tardi"},
	                      " · la 0.3 è pronta da installare"},
	[DW_OTA_SC_IN_PROVA] = {{"Dreamware 0.2", "Questa versione è installata da poco.",
	                         "Se qualcosa non va puoi tornare alla 0.1.", "Ho capito", TORNA, "Chiudi"},
	                        " · installata da poco"},
	[DW_OTA_SC_IN_PROVA_RIAVVIA] = {{"Dreamware 0.2", "Riavvia la PSVITA per completare l'aggiornamento.",
	                                 "Se qualcosa non va puoi tornare alla 0.1.", "Ho capito", TORNA, "Chiudi"},
	                                " · installata da poco"},
	[DW_OTA_SC_NON_FINITO] = {{"Aggiornamento non finito", "Apri Dreamware Update per finirlo",
	                           "o tornare alla versione precedente.", "Apri", "", "Più tardi"},
	                          " · aggiornamento non finito"},
	[DW_OTA_SC_SI_CHIUDE] = {{"Dreamware 0.2", "Sto finendo l'aggiornamento di prima.", "Riprova fra qualche secondo.",
	                          "Ho capito", "", ""},
	                         " · aggiornamento non finito"},
	[DW_OTA_SC_CHIUSURA_FERMA] = {{"Dreamware 0.2", "L'aggiornamento di prima non è ancora chiuso.",
	                               "Se la scheda di memoria è piena libera spazio, poi riprova.", "Riprova", "", "Chiudi"},
	                              " · aggiornamento non finito"},
	[DW_OTA_SC_RIAVVIA] = {{"Riavvia la PSVITA", "Dreamware Update è ancora aperta: riavvia e riprova.", "",
	                        "Ho capito", "", ""},
	                       " · aggiornamento non finito"},
	[DW_OTA_SC_REINSTALLA] = {{"Dreamware 0.2", "Dreamware Update, l'app che installa, manca o è rovinata.",
	                           "Reinstallala dal suo VPK (guida nel README).", "Ho capito", "", ""},
	                          " · serve il tuo intervento"},
	[DW_OTA_SC_TORNATA_GUASTO] = {{"Dreamware 0.2", "La 0.3 non ha funzionato su questa PSVITA.",
	                               "Puoi riprovarla, o aspettare la prossima.", "Riprova", TORNA, "Chiudi"},
	                              " · la 0.3 è stata tolta"},
	[DW_OTA_SC_TORNATA_MANO] = {{"Dreamware 0.2", "Dalla 0.3 sei tornato indietro tu.", "Se vuoi la puoi rimettere.",
	                             "Rimetti", TORNA, "Chiudi"},
	                            " · la 0.3 è stata tolta"},
	[DW_OTA_SC_ILLEGGIBILE] = {{"Aggiornamento non riconosciuto", "I dati dell'ultimo aggiornamento non si leggono più.",
	                            "Vuoi toglierli? Dreamware e i tuoi dati non cambiano.", "Togli", "", "Più tardi"},
	                           " · serve il tuo intervento"},
	[DW_OTA_SC_ILLEGGIBILE_FERMO] = {{"Dreamware 0.2", "I dati dell'ultimo aggiornamento non si leggono.",
	                                  "Reinstalla Dreamware dal VPK (guida nel README).", "Ho capito", "", ""},
	                                 " · serve il tuo intervento"},
};

static void confronta(const ott_finestra *f, const frasi *a, const char *quale, int caso)
{
	int male = dwtest_failures;
	if (!a->titolo) { /* caso nuovo in dw/ota_vista.h */
		fprintf(stderr, "  %s %d: manca nell'elenco di questo test\n", quale, caso);
		CHECK(a->titolo != NULL);
		return;
	}
	CHECK_STR(f->titolo, a->titolo);
	CHECK_STR(f->riga1, a->riga1);
	CHECK_STR(f->riga2, a->riga2);
	CHECK_STR(f->x, a->x);
	CHECK_STR(f->triangolo, a->triangolo);
	CHECK_STR(f->o, a->o);
	if (dwtest_failures != male)
		fprintf(stderr, "  %s %d: non è quella del piano\n", quale, caso);
}

/* uno stato su disco che porta a quella schermata (sezione 3) */
static dw_ota_disco disco(dw_ota_schermata s, dw_ota_ricorda *r)
{
	dw_ota_disco d;
	memset(&d, 0, sizeof(d));
	dw_ota_ricorda_iniziale(r, DW_OTA_CANALE_PROVA);
	d.aggiorna_installata = s != DW_OTA_SC_REINSTALLA;
	d.canale = s != DW_OTA_SC_SENZA_CANALE;
	d.precedente = true;
	d.serie_installata = 2;
	d.ora = 1796900000;
	d.ricorda = r;
	if (s == DW_OTA_SC_AGGIORNATA)
		r->controllo = d.ora - 3600;
	if (s == DW_OTA_SC_DISPONIBILE || s == DW_OTA_SC_A_META || s == DW_OTA_SC_TORNATA_GUASTO ||
	    s == DW_OTA_SC_TORNATA_MANO) {
		r->trovata = 3;
		dw_strlcpy(r->versione, "0.3", sizeof(r->versione));
	}
	if (s == DW_OTA_SC_TORNATA_GUASTO || s == DW_OTA_SC_TORNATA_MANO)
		r->saltata = 3;
	r->saltata_mano = s == DW_OTA_SC_TORNATA_MANO;
	d.manifesto_serie = s == DW_OTA_SC_A_META ? 3 : 0;
	if (s == DW_OTA_SC_PRONTA) {
		d.pacchetto = DW_OTA_PK_BUONO;
		d.pacchetto_serie = 3;
		dw_strlcpy(d.pacchetto_versione, "0.3", sizeof(d.pacchetto_versione));
	}
	if (s == DW_OTA_SC_IN_PROVA || s == DW_OTA_SC_IN_PROVA_RIAVVIA) {
		d.giornale = 1;
		d.fase = DW_OI_PROVA;
		d.avvii = 1;
		d.plugin_non_visti = s == DW_OTA_SC_IN_PROVA_RIAVVIA;
	}
	if (s == DW_OTA_SC_NON_FINITO) {
		d.giornale = 1;
		d.fase = DW_OI_INSTALLA;
	}
	if (s == DW_OTA_SC_SI_CHIUDE || s == DW_OTA_SC_CHIUSURA_FERMA || s == DW_OTA_SC_RIAVVIA) {
		d.giornale = 1;
		d.fase = DW_OI_PREPARATO;
		d.al_lavoro = s == DW_OTA_SC_SI_CHIUDE;
		d.aggiorna_aperta = s == DW_OTA_SC_RIAVVIA;
	}
	if (s == DW_OTA_SC_ILLEGGIBILE || s == DW_OTA_SC_ILLEGGIBILE_FERMO) {
		d.giornale = -1;
		d.scartabile = s == DW_OTA_SC_ILLEGGIBILE;
	}
	return d;
}

static void schermate(void)
{
	ott_finestra f;
	char versione[sizeof(((dw_ota_scelta *)0)->versione)];
	CHECK(sizeof(versione) == sizeof(LUNGA)); /* LUNGA è davvero la più lunga */
	for (int l = 0; l < OTT_LINGUE; l++)
		for (int s = 0; s < DW_OTA_SCHERMATE; s++) {
			CHECK(OTT_SCHERMATE[s].titolo != OTT_T_NIENTE && OTT_SCHERMATE[s].riga1 != OTT_T_NIENTE);
			dw_ota_scelta e = scelta((dw_ota_schermata)s, LUNGA);
			ott_schermata(&f, l, &e, LUNGA, LUNGA);
			finestra_ok(&f, "schermata", s);
			CHECK((f.riga2[0] != '\0') == (OTT_SCHERMATE[s].riga2 != OTT_T_NIENTE));
			CHECK_STR(f.triangolo, l == OTT_IT ? "Torna alla " LUNGA : "Go back to " LUNGA);
			/* solo dove la riga parla della versione nuova o di quella precedente c'è un numero di versione */
			bool nuova = s == DW_OTA_SC_DISPONIBILE || s == DW_OTA_SC_A_META || s == DW_OTA_SC_PRONTA ||
			             s == DW_OTA_SC_TORNATA_GUASTO || s == DW_OTA_SC_TORNATA_MANO;
			bool prima = s == DW_OTA_SC_IN_PROVA || s == DW_OTA_SC_IN_PROVA_RIAVVIA;
			e = scelta((dw_ota_schermata)s, "0.3");
			ott_schermata(&f, l, &e, "0.2", "0.1");
			CHECK((strstr(f.riga1, "0.3") != NULL) == nuova && !strstr(f.riga2, "0.3"));
			CHECK((strstr(f.riga2, "0.1") != NULL) == prima && !strstr(f.riga1, "0.1"));
			CHECK(!strstr(f.riga1, "0.2") && !strstr(f.riga2, "0.2"));
		}
	for (int l = 0; l < OTT_LINGUE; l++)
		for (int p = DW_OTA_P_NIENTE + 1; p <= DW_OTA_P_PIU_TARDI; p++) {
			int id = ott_pulsante_id((dw_ota_pulsante)p);
			CHECK(id != OTT_T_NIENTE && ott_testo(l, id)[0] != '\0');
			CHECK((strstr(ott_testo(l, id), "%s") != NULL) == (p == DW_OTA_P_TORNA));
		}
	CHECK(ott_pulsante_id(DW_OTA_P_NIENTE) == OTT_T_NIENTE);

	/* dal disco alla finestra e al sottotitolo, frase per frase: passa anche da ogni pulsante e ogni sottotitolo */
	dw_ota_ricorda r;
	dw_ota_disco d;
	dw_ota_scelta e;
	for (int s = 0; s < DW_OTA_SCHERMATE; s++) {
		char t[128], sotto[128];
		d = disco((dw_ota_schermata)s, &r);
		e = dw_ota_scegli(&d);
		CHECK((int)e.schermata == s);
		ott_schermata(&f, OTT_IT, &e, "0.2", "0.1");
		confronta(&f, &ATTESE[s].f, "schermata", s);
		ott_sottotitolo(t, sizeof(t), OTT_IT, &e, "0.2");
		snprintf(sotto, sizeof(sotto), "Versione 0.2%s", ATTESE[s].sotto ? ATTESE[s].sotto : "?");
		CHECK_STR(t, sotto);
	}
	/* senza versione precedente: niente "puoi tornare alla " */
	d = disco(DW_OTA_SC_IN_PROVA, &r);
	d.precedente = false;
	e = dw_ota_scegli(&d);
	ott_schermata(&f, OTT_IT, &e, "0.3", "");
	CHECK_STR(f.riga1, "Questa versione è installata da poco.");
	CHECK_STR(f.riga2, "");
	CHECK_STR(f.x, "Ho capito");
	CHECK(f.triangolo[0] == '\0' && f.o[0] == '\0');
	ott_schermata(&f, OTT_IT, &e, "0.3", NULL);
	CHECK_STR(f.riga2, "");
}

static void sottotitoli(void)
{
	char t[128];
	dw_ota_scelta e = scelta(DW_OTA_SC_RIPOSO, LUNGA);
	for (int l = 0; l < OTT_LINGUE; l++)
		for (int s = 0; s < DW_OTA_SOTTOTITOLI; s++) {
			CHECK(OTT_SOTTO[s] != OTT_T_NIENTE);
			e.sottotitolo = (dw_ota_sottotitolo)s;
			ott_sottotitolo(t, sizeof(t), l, &e, LUNGA);
			CHECK(caratteri(t) > 0 && caratteri(t) <= RIGA_MAX && strchr(t, '%') == NULL);
			CHECK(strncmp(t, l == OTT_IT ? "Versione " LUNGA : "Version " LUNGA, strlen(l == OTT_IT ? "Versione " LUNGA : "Version " LUNGA)) == 0);
		}
	/* pronta, ma prima della verifica il nome può non esserci ancora */
	e.sottotitolo = DW_OTA_ST_PRONTA;
	e.versione[0] = '\0';
	ott_sottotitolo(t, sizeof(t), OTT_IT, &e, "0.2");
	CHECK_STR(t, "Versione 0.2 · aggiornamento pronto da installare");
	/* le altre voci del menu */
	static const int VOCI[] = {OTT_T_AGGIORNAMENTI, OTT_T_AUTO, OTT_T_PS_VOCE, OTT_T_AP_VOCE, OTT_T_BL_VOCE},
	                 RIGHE[] = {OTT_T_AUTO_SI, OTT_T_AUTO_NO, OTT_T_PS_SOTTO};
	for (int l = 0; l < OTT_LINGUE; l++) {
		for (size_t i = 0; i < DW_ARRAY_LEN(VOCI); i++)
			CHECK(caratteri(ott_testo(l, VOCI[i])) <= TITOLO_MAX);
		for (size_t i = 0; i < DW_ARRAY_LEN(RIGHE); i++)
			CHECK(caratteri(ott_testo(l, RIGHE[i])) <= RIGA_MAX);
		for (int s = AVV_DA_RIAVVIARE; s <= AVV_NON_SI_PUO; s++)
			CHECK(caratteri(ott_testo(l, ott_apertura_sotto((avv_stato)s))) <= 50); /* come quelli che ci stanno già */
		CHECK(caratteri(ott_testo(l, OTT_T_BL_SOTTO_NO)) <= 50 && caratteri(ott_testo(l, OTT_T_BL_SOTTO_ASPETTA)) <= 50);
	}
	CHECK_STR(ott_testo(OTT_IT, ott_apertura_sotto(AVV_DA_ATTIVARE)), "No: {X} per attivarla");
	CHECK_STR(ott_testo(OTT_IT, ott_apertura_sotto(AVV_DA_RIAVVIARE)), "Riavvia la PSVITA per finire");
	CHECK_STR(ott_testo(OTT_IT, ott_apertura_sotto(AVV_NON_SI_PUO)), "Da attivare a mano: {X} per sapere perché");
}

/* la tabella della sezione 7; versione installata 0.2, servono 33 MB e ce ne sono 12 */
static const frasi ATTESI[DW_OTA_AVVISI] = {
	[DW_OTA_AV_NESSUNO] = {"", "", "", "", "", ""},
	[DW_OTA_AV_WIFI] = {"Wi-Fi non collegato", "Collegalo da PSVITA > Impostazioni della PSVITA,",
	                    "poi cerca di nuovo gli aggiornamenti.", "Ho capito", "", ""},
	[DW_OTA_AV_ORA] = {"L'ora della PSVITA non è giusta",
	                   "Correggila in PSVITA > Impostazioni della PSVITA > Data e ora,",
	                   "poi riprova (se l'ora è giusta reinstalla il VPK: guida nel README).", "Ho capito", "", ""},
	[DW_OTA_AV_SERVER] = {"Server non verificato",
	                      "Prova un'altra rete (in hotel o al bar serve prima l'accesso dal browser).",
	                      "Se succede ovunque reinstalla il VPK (guida nel README).", "Ho capito", "", ""},
	[DW_OTA_AV_CONNESSIONE] = {"Connessione non riuscita", "Controlla che questa rete Wi-Fi abbia Internet, poi riprova.",
	                           "", "Ho capito", "", ""},
	[DW_OTA_AV_RISPOSTA] = {"Risposta inattesa del server", "Riprova più tardi.",
	                        "Se succede per giorni reinstalla il VPK (guida nel README).", "Ho capito", "", ""},
	[DW_OTA_AV_NON_AUTENTICO] = {"Aggiornamento non autentico", "Non è stato scaricato niente. Riprova più tardi.",
	                             "Se succede per giorni reinstalla il VPK (guida nel README).", "Ho capito", "", ""},
	[DW_OTA_AV_GIA_RECENTE] = {"Dreamware 0.2", "Hai già la versione più recente.", "", "Ho capito", "", ""},
	[DW_OTA_AV_NIENTE_DI_NUOVO] = {"Nessuna versione nuova", "Non c'è niente da installare.", "", "Ho capito", "", ""},
	[DW_OTA_AV_A_MANO] = {"Da installare a mano", "Questa versione non si può installare da qui:",
	                      "reinstalla Dreamware dal VPK (guida nel README).", "Ho capito", "", ""},
	[DW_OTA_AV_BATTERIA] = {"Batteria scarica", "Collega il caricatore o ricarica la PSVITA almeno al 50%.", "",
	                        "Ho capito", "", ""},
	[DW_OTA_AV_SPAZIO] = {"Spazio insufficiente", "Servono 33 MB liberi sulla scheda di memoria: ce ne sono 12.", "",
	                      "Ho capito", "", ""},
	[DW_OTA_AV_SCHEDA_PIENA] = {"Scheda di memoria piena", "Libera spazio: il download riprende da dove era arrivato.",
	                            "", "Ho capito", "", ""},
	[DW_OTA_AV_SCHEDA_ERRORE] = {"Errore della scheda di memoria", "Riprova. Se succede ancora, riavvia la PSVITA.", "",
	                             "Ho capito", "", ""},
	[DW_OTA_AV_INTERROTTO] = {"Download interrotto", "Quello che è arrivato resta: si riprende da lì.", "", "Riprendi",
	                          "", "Chiudi"},
	[DW_OTA_AV_FILE_ROVINATO] = {"File scaricato rovinato", "Non è stato installato niente.", "", "Riprova", "", "Chiudi"},
	[DW_OTA_AV_RISCARICA] = {"Da scaricare di nuovo", "L'aggiornamento scaricato non è più intero.", "",
	                         "Scarica di nuovo", "", "Chiudi"},
	[DW_OTA_AV_REINSTALLA] = {"Dreamware 0.2", "Dreamware Update, l'app che installa, manca o è rovinata.",
	                          "Reinstallala dal suo VPK (guida nel README).", "Ho capito", "", ""},
	[DW_OTA_AV_AGG_APERTA] = {"Riavvia la PSVITA", "Dreamware Update è ancora aperta: riavvia e riprova.", "",
	                          "Ho capito", "", ""},
	[DW_OTA_AV_DWBOOT] = {"Riavvia la PSVITA", "Il plugin d'avvio non è pronto: riavvia e riprova.", "", "Ho capito", "",
	                      ""},
	[DW_OTA_AV_DWBOOT_MAI] = {"Installazione da finire", "Per aggiornare attiva Dreamware > Apertura automatica.",
	                          "Se l'hai già attivata, riavvia la PSVITA e riprova.", "Ho capito", "", ""},
	[DW_OTA_AV_MEMORIA] = {"Riavvia la PSVITA", "Memoria insufficiente: riavvia e riprova.", "", "Ho capito", "", ""},
	[DW_OTA_AV_NON_RIUSCITO] = {"Aggiornamento non riuscito", "Niente è cambiato. Riprova.", "", "Ho capito", "", ""},
	[DW_OTA_AV_OCCUPATO] = {"Dreamware è occupato", "Riprova fra un minuto.", "", "Ho capito", "", ""},
	[DW_OTA_AV_SENZA_PRECEDENTE] = {"Nessuna versione precedente", "Non c'è più sulla scheda di memoria.", "",
	                                "Ho capito", "", ""},
};

static void avvisi(void)
{
	ott_finestra f;
	for (int a = 0; a < DW_OTA_AVVISI; a++) {
		ott_avviso(&f, OTT_IT, (dw_ota_avviso)a, "0.2", 33u * OTT_MB, 12u * OTT_MB);
		confronta(&f, &ATTESI[a], "avviso", a);
	}
	for (int l = 0; l < OTT_LINGUE; l++) {
		CHECK(!ott_avviso(&f, l, DW_OTA_AV_NESSUNO, "0.2", 0, 0) && f.titolo[0] == '\0' && f.x[0] == '\0');
		for (int a = DW_OTA_AV_NESSUNO + 1; a < DW_OTA_AVVISI; a++) {
			CHECK(OTT_AVVISI[a].r.titolo != OTT_T_NIENTE && OTT_AVVISI[a].r.riga1 != OTT_T_NIENTE &&
			      OTT_AVVISI[a].x != OTT_T_NIENTE);
			/* 64 GB: la scheda più grande */
			CHECK(ott_avviso(&f, l, (dw_ota_avviso)a, LUNGA, (uint64_t)64 << 30, ((uint64_t)64 << 30) - 1u));
			finestra_ok(&f, "avviso", a);
			CHECK((strstr(f.riga1, "65536") != NULL) == (a == DW_OTA_AV_SPAZIO));
			/* due pulsanti solo dove si può riprendere da lì */
			CHECK((f.o[0] != '\0') ==
			      (a == DW_OTA_AV_INTERROTTO || a == DW_OTA_AV_FILE_ROVINATO || a == DW_OTA_AV_RISCARICA));
			/* due righe: la prima non deve sembrare finita se la seconda continua la frase */
			if (f.riga2[0] >= 'a' && f.riga2[0] <= 'z')
				CHECK(f.riga1[strlen(f.riga1) - 1] != '.');
		}
	}
	CHECK(!ott_avviso(&f, OTT_IT, (dw_ota_avviso)DW_OTA_AVVISI, "0.2", 0, 0));
	/* MB interi: quelli che servono in su, quelli che ci sono in giù */
	ott_avviso(&f, OTT_IT, DW_OTA_AV_SPAZIO, "0.2", 33u * OTT_MB, 33u * OTT_MB - 1u);
	CHECK_STR(f.riga1, "Servono 33 MB liberi sulla scheda di memoria: ce ne sono 32.");
	ott_avviso(&f, OTT_IT, DW_OTA_AV_SPAZIO, "0.2", 33u * OTT_MB + 1u, 33u * OTT_MB);
	CHECK_STR(f.riga1, "Servono 34 MB liberi sulla scheda di memoria: ce ne sono 33.");
	/* le due che nel piano sono schermate dicono le stesse cose di quelle */
	ott_finestra g;
	static const struct {
		dw_ota_avviso a;
		dw_ota_schermata s;
	} UGUALI[] = {{DW_OTA_AV_GIA_RECENTE, DW_OTA_SC_AGGIORNATA},
	              {DW_OTA_AV_REINSTALLA, DW_OTA_SC_REINSTALLA},
	              {DW_OTA_AV_AGG_APERTA, DW_OTA_SC_RIAVVIA}};
	for (size_t i = 0; i < DW_ARRAY_LEN(UGUALI); i++) {
		dw_ota_scelta e = scelta(UGUALI[i].s, "0.3");
		ott_schermata(&g, OTT_IT, &e, "0.2", "0.1");
		ott_avviso(&f, OTT_IT, UGUALI[i].a, "0.2", 0, 0);
		CHECK_STR(f.titolo, g.titolo);
		CHECK_STR(f.riga1, g.riga1);
		CHECK_STR(f.riga2, g.riga2);
	}
}

/* vita/client/segreti_testi.h: stesse misure, e ogni esito ha la sua finestra */
static void finestre_dati(void)
{
	ott_finestra f;
	for (int l = 0; l < OTT_LINGUE; l++) {
		for (int q = 0; q < SGT_F_N; q++) {
			const sgt_finestra_testi *t = &SGT_FINESTRE[q][l], *it = &SGT_FINESTRE[q][OTT_IT];
			sgt_finestra(&f, l, q);
			finestra_ok(&f, "dati", q);
			CHECK_STR(f.titolo, t->titolo);
			CHECK(!t->o == !it->o && !t->triangolo == !it->triangolo);
			CHECK(!t->triangolo || t->o); /* "Togli i dati" mai sul secondo pulsante */
		}
		for (int i = 0; i < SGT_N; i++)
			CHECK(caratteri(SGT_TESTI[i][l]) > 0 && caratteri(SGT_TESTI[i][l]) <= RIGA_MAX);
	}
	CHECK_STR(SGT_FINESTRE[SGT_F_TOGLI][OTT_IT].x, "Togli");
	for (int e = SGR_OK; e <= SGR_ROVINATO; e++) {
		const int a = sgt_per_ps5((sgr_esito)e), b = sgt_per_psn((sgr_esito)e);
		CHECK((a < 0) == (e == SGR_OK || e == SGR_MANCA) && (b < 0) == (a < 0));
		/* si può togliere solo quello che non si aprirà più (sgr_togli_se) */
		CHECK(a < 0 || (SGT_FINESTRE[a][OTT_IT].triangolo != NULL) == (e == SGR_ROVINATO || e == SGR_CHIAVE_PERSA));
		CHECK(b < 0 || (SGT_FINESTRE[b][OTT_IT].triangolo != NULL) == (e == SGR_ROVINATO || e == SGR_CHIAVE_PERSA));
	}
}

static void altre_finestre(void)
{
	ott_finestra f;
	char t[128];
	for (int l = 0; l < OTT_LINGUE; l++) {
		ott_novita(&f, l, LUNGA, LUNGA, (uint64_t)9999 * OTT_MB, false);
		finestra_ok(&f, "novità", 0);
		ott_ritorno(&f, l, LUNGA, false, true);
		finestra_ok(&f, "ritorno", 2);
		ott_ritorno(&f, l, LUNGA, false, false);
		finestra_ok(&f, "ritorno", 0);
		ott_ritorno(&f, l, LUNGA, true, false);
		finestra_ok(&f, "ritorno", 1);
		ott_tasto_ps(&f, l);
		finestra_ok(&f, "tasto PS", 0);
		/* titoli e righe delle finestre di attesa (S3, S5, S6, S7) */
		static const int TITOLI[] = {OTT_T_AGGIORNAMENTI, OTT_T_SCARICO, OTT_T_PREPARO, OTT_T_TORNO},
		                 RIGHE[] = {OTT_T_CERCO, OTT_T_ANNULLO, OTT_T_SCARICO_CONTROLLO, OTT_T_SCARICO_RIPROVO,
		                            OTT_T_NON_SPEGNERE, OTT_T_ASPETTA},
		                 PAGINA[] = {OTT_T_NOVITA_VUOTE, OTT_T_NOVITA_RITIRATA, OTT_T_NOVITA_DELICATA};
		for (size_t i = 0; i < DW_ARRAY_LEN(TITOLI); i++) {
			ott_componi(t, sizeof(t), l, TITOLI[i], LUNGA, NULL, 0, 0);
			CHECK(caratteri(t) <= TITOLO_MAX);
		}
		for (size_t i = 0; i < DW_ARRAY_LEN(RIGHE); i++) {
			ott_componi(t, sizeof(t), l, RIGHE[i], LUNGA, NULL, 99, 99);
			CHECK(caratteri(t) <= RIGA_MAX);
		}
		for (size_t i = 0; i < DW_ARRAY_LEN(PAGINA); i++)
			CHECK(caratteri(ott_testo(l, PAGINA[i])) <= PAGINA_COLONNE);
	}
	ott_novita(&f, OTT_IT, "0.3", "0.2", 2306867, false);
	CHECK_STR(f.titolo, "Dreamware 0.3");
	CHECK_STR(f.riga1, "Hai la 0.2 · 2,2 MB da scaricare");
	CHECK_STR(f.x, "Scarica");
	CHECK_STR(f.o, "Più tardi");
	ott_novita(&f, OTT_IT, "0.3", "0.2", 2306867, true);
	CHECK_STR(f.x, "Riprendi");
	ott_ritorno(&f, OTT_IT, "0.1", false, true);
	CHECK_STR(f.riga1, "Dovrai registrare di nuovo le PS5 e rifare l'accesso PSN.");
	ott_ritorno(&f, OTT_IT, "0.1", false, false);
	CHECK_STR(f.titolo, "Tornare alla versione 0.1?");
	CHECK_STR(f.riga1, "I tuoi dati e le PS5 registrate restano.");
	CHECK_STR(f.riga2, "Dreamware si chiude e si riapre da solo.");
	CHECK_STR(f.x, "Ripristina");
	ott_ritorno(&f, OTT_IT, "0.1", true, false);
	CHECK_STR(f.riga2, "Dreamware si chiude e la PSVITA si riavvia da sola.");
	/* le stesse parole del menu di emergenza, dove il ritorno si fa davvero */
	CHECK_STR(ott_testo(OTT_IT, OTT_T_TORNARE), agm_testo(AGM_IT, AGM_T_TORNARE_DOMANDA));
	CHECK_STR(ott_testo(OTT_IT, OTT_T_TORNARE_1), agm_testo(AGM_IT, AGM_T_TORNARE_RIGA));
	CHECK_STR(ott_testo(OTT_IT, OTT_T_TORNARE_1_PERDE), agm_testo(AGM_IT, AGM_T_TORNARE_PERDE));
	CHECK_STR(ott_testo(OTT_IT, OTT_T_MSG_NON_VALIDO), agm_testo(AGM_IT, AGM_T_NON_VALIDO));
	CHECK_STR(ott_testo(OTT_IT, OTT_T_MSG_NON_RIUSCITO), agm_testo(AGM_IT, AGM_T_NON_RIUSCITO));
	CHECK_STR(ott_testo(OTT_IT, OTT_T_PERCHE_PIENA), agm_testo(AGM_IT, AGM_T_PIENA));
}

/* ------------------------------------------------------------ righe sole */

static void righe(void)
{
	char t[128];
	/* MB: un decimale, la virgola in italiano */
	static const struct {
		uint64_t byte;
		const char *it, *en;
	} MB[] = {{0, "0,0", "0.0"},          {1, "0,1", "0.1"},           {100000, "0,1", "0.1"},
	          {OTT_MB, "1,0", "1.0"},     {2306867, "2,2", "2.2"},     {2044723, "1,9", "1.9"},
	          {2044724, "2,0", "2.0"},    {15u * OTT_MB, "15,0", "15.0"}, {32u * OTT_MB, "32,0", "32.0"}};
	for (size_t i = 0; i < DW_ARRAY_LEN(MB); i++) {
		ott_mb(t, sizeof(t), OTT_IT, MB[i].byte);
		CHECK_STR(t, MB[i].it);
		ott_mb(t, sizeof(t), OTT_EN, MB[i].byte);
		CHECK_STR(t, MB[i].en);
	}
	ott_download(t, sizeof(t), OTT_IT, 1258291, 2306867, 2, 4);
	CHECK_STR(t, "1,2 di 2,2 MB · file 2 di 4");
	ott_download(t, sizeof(t), OTT_IT, 2306868, 2306867, 4, 4); /* mai più del totale */
	CHECK_STR(t, "2,2 di 2,2 MB · file 4 di 4");
	for (int l = 0; l < OTT_LINGUE; l++) {
		ott_download(t, sizeof(t), l, (uint64_t)9999 * OTT_MB, (uint64_t)9999 * OTT_MB, 99, 99);
		CHECK(caratteri(t) <= RIGA_MAX);
	}

	/* tempo: tutto quello che dw_ota_tempo può dire */
	ott_tempo(t, sizeof(t), OTT_IT, 0);
	CHECK_STR(t, "");
	ott_tempo(t, sizeof(t), OTT_IT, 5);
	CHECK_STR(t, "circa 5 secondi");
	ott_tempo(t, sizeof(t), OTT_IT, 10);
	CHECK_STR(t, "circa 10 secondi");
	ott_tempo(t, sizeof(t), OTT_IT, 90);
	CHECK_STR(t, "circa 90 secondi");
	ott_tempo(t, sizeof(t), OTT_IT, 120);
	CHECK_STR(t, "circa 2 minuti");
	ott_tempo(t, sizeof(t), OTT_IT, 180);
	CHECK_STR(t, "circa 3 minuti");
	bool secondi = false, minuti = false, vuota = false;
	for (uint64_t ms = 0; ms < 4000000u; ms += 250u) {
		uint32_t s = dw_ota_tempo(0, 500, ms); /* a metà barra resta quanto è passato */
		ott_tempo(t, sizeof(t), OTT_IT, s);
		if (s == 0) {
			vuota = true;
			CHECK(t[0] == '\0');
			continue;
		}
		char attesa[32];
		snprintf(attesa, sizeof(attesa), s <= 90 ? "circa %u secondi" : "circa %u minuti", (unsigned)(s <= 90 ? s : s / 60));
		CHECK(strcmp(t, attesa) == 0 && s >= 5 && (s <= 90 || (s % 60 == 0 && s >= 120))); /* mai "1 minuti" */
		*(s <= 90 ? &secondi : &minuti) = true;
	}
	CHECK(vuota && secondi && minuti);

	/* puntini che si muovono, come nelle altre attese */
	static const char *const CERCO[] = {"Cerco una versione nuova", "Cerco una versione nuova.", "Cerco una versione nuova..",
	                                    "Cerco una versione nuova..."};
	for (unsigned p = 0; p < 8; p++) {
		ott_attesa(t, sizeof(t), OTT_IT, OTT_T_CERCO, p);
		CHECK_STR(t, CERCO[p % 4]);
	}
	ott_attesa(t, sizeof(t), OTT_IT, OTT_T_NON_SPEGNERE, 0); /* un punto solo: resta */
	CHECK_STR(t, "Non spegnere la PSVITA.");
	ott_attesa(t, 6, OTT_IT, OTT_T_CERCO, 3);
	CHECK_STR(t, "Cerco");
}

static void messaggi(void)
{
	char t[256];
	for (int l = 0; l < OTT_LINGUE; l++) {
		for (int m = DW_OI_M_NESSUNO + 1; m <= DW_OI_M_RIAVVIA; m++) {
			CHECK(ott_messaggio_id((dw_oi_messaggio)m) != OTT_T_NIENTE);
			bool avviso = ott_messaggio(t, sizeof(t), l, (dw_oi_messaggio)m, LUNGA);
			CHECK(t[0] != '\0' && strlen(t) <= CENTRO_MAX && strchr(t, '%') == NULL);
			CHECK(avviso == (m != DW_OI_M_AGGIORNATO && m != DW_OI_M_TORNATO_MANO));
		}
		/* ogni altra frase che può uscire al centro: S8, S9 e i motivi di un rifiuto */
		static const int SOLI[] = {OTT_T_MSG_DISPONIBILE, OTT_T_MSG_RITIRATA, OTT_T_MSG_ANNULLATO, OTT_T_PS_BENE,
		                           OTT_T_PS_MALE};
		for (size_t i = 0; i < DW_ARRAY_LEN(SOLI); i++) {
			ott_componi(t, sizeof(t), l, SOLI[i], LUNGA, NULL, 0, 0);
			CHECK(strlen(t) <= CENTRO_MAX);
		}
		for (int id = OTT_T_PERCHE_APRE; id <= OTT_T_OCC_POCO; id++) {
			char v[8];
			CHECK(strlen(ott_testo(l, id)) <= CENTRO_MAX && valori(ott_testo(l, id), v) && v[0] == '\0');
		}
	}
	CHECK(!ott_messaggio(t, sizeof(t), OTT_IT, DW_OI_M_NESSUNO, "0.3") && t[0] == '\0');
	/* le frasi della tappa 4, com'erano */
	static const char *const FRASI[DW_OI_M_RIAVVIA + 1] = {
		[DW_OI_M_NESSUNO] = "",
		[DW_OI_M_AGGIORNATO] = "Dreamware aggiornato alla versione 0.2.",
		[DW_OI_M_TORNATO_GUASTO] = "Aggiornamento non riuscito: Dreamware è tornato alla versione 0.2. I tuoi dati sono "
		                           "al sicuro.",
		[DW_OI_M_TORNATO_MANO] = "Dreamware è tornato alla versione 0.2.",
		[DW_OI_M_RIMASTO] = "Aggiornamento non riuscito: Dreamware è rimasto alla versione 0.2.",
		[DW_OI_M_INTERROTTO] = "Aggiornamento interrotto: niente è cambiato.",
		[DW_OI_M_NON_RIUSCITO] = "Aggiornamento non riuscito: niente è cambiato.",
		[DW_OI_M_NON_VALIDO] = "Aggiornamento non valido: niente è stato cambiato.",
		[DW_OI_M_PIENA] = "Scheda di memoria piena: aggiornamento fermo.",
		[DW_OI_M_REINSTALLA] = "Reinstalla Dreamware Update (guida nel README).",
		[DW_OI_M_SENZA_RITORNO] = "Nessuna versione precedente. Se Dreamware dà problemi reinstalla il VPK (guida nel "
		                          "README).",
		[DW_OI_M_RIAVVIA] = "Riavvia la PSVITA per completare l'aggiornamento.",
	};
	for (int m = 0; m <= DW_OI_M_RIAVVIA; m++) {
		ott_messaggio(t, sizeof(t), OTT_IT, (dw_oi_messaggio)m, "0.2");
		CHECK_STR(t, FRASI[m] ? FRASI[m] : "(manca in FRASI)");
	}
	ott_messaggio(t, sizeof(t), OTT_IT, DW_OI_M_SENZA_RITORNO, NULL); /* una frase senza versione non la vuole */
	CHECK_STR(t, FRASI[DW_OI_M_SENZA_RITORNO]);
	ott_componi(t, sizeof(t), OTT_IT, OTT_T_MSG_DISPONIBILE, "0.3", NULL, 0, 0);
	CHECK_STR(t, "È disponibile Dreamware 0.3: la trovi in Dreamware > Aggiornamenti.");
}

/* ------------------------------------------------------------ avviso delicato */

/* righe che servono a un paragrafo, a capo sulle parole come draw_wrapped in main.c */
static int righe_di(const char *t)
{
	int n = 1, col = 0;
	while (*t) {
		char parola[64];
		size_t l = strcspn(t, " ");
		snprintf(parola, sizeof(parola), "%.*s", (int)l, t);
		int w = caratteri(parola);
		if (col > 0 && col + 1 + w > PAGINA_COLONNE) {
			n++;
			col = 0;
		}
		col += (col > 0 ? 1 : 0) + w;
		t += l;
		while (*t == ' ')
			t++;
	}
	return n;
}

static void delicata(void)
{
	ott_paragrafo p[OTT_DELICATA_MAX];
	char t[64];
	for (int l = 0; l < OTT_LINGUE; l++) {
		CHECK(caratteri(ott_testo(l, OTT_T_DEL_TITOLO)) <= TITOLO_MAX);
		CHECK(caratteri(ott_testo(l, OTT_T_DEL_TARDI)) <= PULSANTE_MAX);
		const char *prima[4] = {NULL};
		for (int c = 1; c < 4; c++) { /* 1 = dwps, 2 = dwboot, 3 = tutti e due */
			int n = ott_delicata(p, l, (c & 1) != 0, (c & 2) != 0), totale = 0, stacchi = 0;
			CHECK(n == OTT_DELICATA_MAX - ((c & 2) ? 0 : 1)); /* la riga della microSD solo con dwboot */
			bool microsd = false;
			for (int i = 0; i < n; i++) {
				CHECK(p[i].testo && p[i].testo[0]);
				totale += righe_di(p[i].testo);
				stacchi += p[i].stacco ? 1 : 0;
				microsd = microsd || strstr(p[i].testo, "microSD");
			}
			CHECK(microsd == ((c & 2) != 0));
			CHECK(stacchi == 2 && !p[0].stacco);
			if (totale > PAGINA_RIGHE)
				fprintf(stderr, "  avviso delicato, lingua %d, caso %d: %d righe\n", l, c, totale);
			CHECK(totale <= PAGINA_RIGHE);
			prima[c] = p[0].testo;
		}
		CHECK(strcmp(prima[1], prima[2]) != 0 && strcmp(prima[2], prima[3]) != 0 && strcmp(prima[1], prima[3]) != 0);
		for (int s = 0; s <= OTT_DELICATA_ATTESA_S; s++) {
			ott_delicata_x(t, sizeof(t), l, s);
			CHECK(caratteri(t) <= PULSANTE_MAX && (strchr(t, '(') != NULL) == (s > 0));
		}
	}
	ott_delicata(p, OTT_IT, true, false);
	CHECK_STR(p[0].testo, "Questo aggiornamento cambia anche il tasto PS di Dreamware.");
	ott_delicata(p, OTT_IT, false, true);
	CHECK_STR(p[0].testo, "Questo aggiornamento cambia anche l'apertura all'accensione di Dreamware.");
	ott_delicata(p, OTT_EN, true, true);
	CHECK_STR(p[0].testo, "This update also changes Dreamware's PS button and opening at power-on.");
	ott_delicata_x(t, sizeof(t), OTT_IT, 10);
	CHECK_STR(t, "Ho capito (10)");
	ott_delicata_x(t, sizeof(t), OTT_EN, 0);
	CHECK_STR(t, "I understand");
	/* i nomi citati sono quelli che l'utente trova davvero: la voce del menu di emergenza, il nome dell'app e "Più tardi" */
	for (int l = 0; l < OTT_LINGUE; l++) {
		char voce[96];
		int agm = l == OTT_IT ? AGM_IT : AGM_EN;
		snprintf(voce, sizeof(voce), "\"%s\"", agm_testo(agm, AGM_T_RIPRISTINA));
		CHECK(strstr(ott_testo(l, OTT_T_DEL_PASSO_4), voce) != NULL);
		CHECK(strstr(ott_testo(l, OTT_T_DEL_PASSO_3), agm_testo(agm, AGM_T_APP)) != NULL);
		CHECK(strstr(ott_testo(l, OTT_T_DEL_MICROSD), agm_testo(agm, AGM_T_APP)) != NULL);
		CHECK(strstr(ott_testo(l, OTT_T_DEL_MICROSD), ott_testo(l, OTT_T_DEL_TARDI)) != NULL);
	}
}

/* ------------------------------------------------------------ Dreamware > Licenza */

static void licenza(void)
{
	static const char REPO[] = "https://github.com/dreamware-app/dreamware"; /* esempio */
	ott_paragrafo p[OTT_LICENZA_MAX];
	char codice[160], t[64];
	for (int l = 0; l < OTT_LINGUE; l++) {
		CHECK(caratteri(ott_testo(l, OTT_T_LICENZA)) <= TITOLO_MAX);
		ott_componi(t, sizeof(t), l, OTT_T_LIC_RIGA, LUNGA, NULL, 0, 0);
		CHECK(caratteri(t) > 0 && caratteri(t) <= RIGA_MAX && strstr(t, LUNGA));
		for (int c = 0; c < 3; c++) { /* senza indirizzo, vuoto, con l'indirizzo */
			const char *repo = c == 0 ? NULL : c == 1 ? "" : REPO;
			int n = ott_licenza(p, l, repo, codice, sizeof(codice)), totale = 0, con_codice = 0;
			bool garanzia = false, sony = false, licenza_detta = false, dove = false;
			CHECK(n == OTT_LICENZA_MAX - (c < 2 ? 1 : 0));
			for (int i = 0; i < n; i++) {
				CHECK(p[i].testo && p[i].testo[0] && !strstr(p[i].testo, "%s") && p[i].stacco == (i > 0));
				totale += righe_di(p[i].testo);
				con_codice += strstr(p[i].testo, "github.com") != NULL;
				licenza_detta = licenza_detta || strstr(p[i].testo, "AGPL");
				garanzia = garanzia || strstr(p[i].testo, "garanzia") || strstr(p[i].testo, "warranty");
				sony = sony || strstr(p[i].testo, "Sony");
				/* il percorso vero dei testi, da scrivere in VitaShell: alla fine, senza un punto attaccato */
				const char *q = strstr(p[i].testo, DW_OI_APP_DREAMWARE "/licenses");
				dove = dove || (q && q[strlen(DW_OI_APP_DREAMWARE "/licenses")] == '\0');
			}
			CHECK(licenza_detta && garanzia && sony && dove);
			CHECK(con_codice == (c == 2 ? 1 : 0) && (c < 2 || strstr(p[2].testo, REPO)));
			/* con uno stacco di mezza riga prima di ognuno tranne il primo */
			CHECK(totale + n / 2 <= PAGINA_RIGHE);
		}
	}
}

/* ------------------------------------------------------------ Dreamware > Apertura automatica */

static void apertura(void)
{
#define A_MANO "Puoi farlo a mano: guida, parte D."
#define NO "Apertura automatica non attivata"
	static const struct {
		ott_apertura_quale q;
		avv_esito perche;
		frasi f;
	} CASI[] = {
	    {OTT_AP_CHIEDE, AVV_OK, {"Attivare l'apertura automatica?", "La PSVITA si accende direttamente su Dreamware,",
	                             "e puoi ricevere gli aggiornamenti.", "Attiva", "", "Non ora"}},
	    {OTT_AP_FATTA, AVV_OK, {"Apertura automatica attivata", "Riavvia la PSVITA per finire.", "", "Riavvia ora", "",
	                            "Più tardi"}},
	    {OTT_AP_CERA, AVV_OK, {"Apertura automatica attivata", "Riavvia la PSVITA per finire.",
	                           "Se l'hai già riavviata e non parte: guida, parte D.", "Riavvia ora", "", "Più tardi"}},
	    {OTT_AP_NO, AVV_MANCA, {NO, "Non trovo config.txt, il file con l'elenco dei plugin.", A_MANO, "Ho capito", "", ""}},
	    {OTT_AP_NO, AVV_STRANO, {NO, "config.txt ha qualcosa di insolito: non l'ho toccato.", A_MANO, "Ho capito", "", ""}},
	    {OTT_AP_NO, AVV_LETTURA, {NO, "Non riesco a leggere config.txt: non l'ho toccato.", A_MANO, "Ho capito", "", ""}},
	    {OTT_AP_NO, AVV_COPIA, {NO, "Non riesco a fare una copia di config.txt: non l'ho toccato.", A_MANO, "Ho capito", "", ""}},
	    {OTT_AP_NO, AVV_SCRITTURA, {NO, "Scrittura non riuscita, ma config.txt non è rovinato.", A_MANO, "Ho capito", "", ""}},
	    {OTT_AP_NO, AVV_ROVINATO, {NO, "Scrittura non riuscita, e config.txt può essere rovinato.",
	                               "Con VitaShell rimetti la copia: config.txt.dreamware.", "Ho capito", "", ""}},
	};
#undef A_MANO
#undef NO
	ott_finestra f;
	CHECK(DW_ARRAY_LEN(CASI) == 3 + AVV_ESITI - 1); /* ogni perché ha la sua frase */
	for (size_t i = 0; i < DW_ARRAY_LEN(CASI); i++)
		for (int l = 0; l < OTT_LINGUE; l++) {
			ott_apertura(&f, l, CASI[i].q, CASI[i].perche);
			finestra_ok(&f, "apertura", (int)i);
			if (l == OTT_IT)
				confronta(&f, &CASI[i].f, "apertura", (int)i);
		}
	/* gli aggiornamenti mandano alla voce che c'è davvero */
	for (int l = 0; l < OTT_LINGUE; l++)
		CHECK(strstr(ott_testo(l, OTT_T_PERCHE_DWBOOT_MAI), ott_testo(l, OTT_T_AP_VOCE)) != NULL);
}

/* ------------------------------------------------------------ Dreamware > Blocco della PSVITA */

static void blocco(void)
{
	static const frasi CASI[OTT_BL_FINESTRE] = {
		[OTT_BL_RIPROVA] = {"Riprovare a togliere il blocco?", "L'accensione non finiva, e l'ho lasciato.",
		                    "Se succede ancora, lo lascio di nuovo.", "Riprova", "", "Annulla"},
		[OTT_BL_FATTO] = {"Vale dal prossimo riavvio", "Riavvia la PSVITA per finire.", "", "Riavvia ora", "", "Più tardi"},
	};
	ott_finestra f;
	for (int q = 0; q < OTT_BL_FINESTRE; q++)
		for (int l = 0; l < OTT_LINGUE; l++) {
			ott_blocco(&f, l, (ott_blocco_quale)q);
			finestra_ok(&f, "blocco", q);
			if (l == OTT_IT)
				confronta(&f, &CASI[q], "blocco", q);
		}
	/* di solito non c'è niente da scegliere: la voce c'è solo quando dwboot ha smesso di toglierlo */
	for (int b = DW_BLOCCO_IGNOTO; b < DW_BLOCCO_STATI; b++) {
		CHECK(ott_blocco_voce((dw_blocco)b) == (b == DW_BLOCCO_SOSPESO));
		CHECK(!ott_blocco_aspetta((dw_blocco)b, true) && ott_blocco_aspetta((dw_blocco)b, false) == (b == DW_BLOCCO_SOSPESO));
	}
}

/* ------------------------------------------------------------ Dreamware Update installata da Dreamware */

static void update(void)
{
	static const char TITOLO[] = "Dreamware Update non installata", SERVE[] = "Serve solo per gli aggiornamenti: puoi giocare lo stesso.";
	const frasi piena = {TITOLO, SERVE, "Scheda di memoria piena: libera spazio e riapri Dreamware.", "Ho capito", "", ""};
	const frasi a_mano = {TITOLO, SERVE, "Installa dreamware-update.vpk con VitaShell (guida nel README).", "Ho capito", "", ""};
	ott_finestra f;
	CHECK(!iup_da_dire(IUP_OK) && !iup_da_dire(IUP_SENZA_COPIA) && !iup_da_dire(IUP_BASTA));
	for (int e = 0; e < IUP_ESITI; e++)
		for (int l = 0; l < OTT_LINGUE && iup_da_dire((iup_esito)e); l++) {
			ott_update(&f, l, (iup_esito)e);
			finestra_ok(&f, "update", e);
			if (l == OTT_IT)
				confronta(&f, e == IUP_PIENA ? &piena : &a_mano, "update", e);
		}
	for (int l = 0; l < OTT_LINGUE; l++)
		CHECK(caratteri(ott_testo(l, OTT_T_UP_PREPARO)) <= TITOLO_MAX);
	CHECK_STR(ott_testo(OTT_EN, OTT_T_UP_PREPARO), "Getting Dreamware ready...");
}

TEST(test_ota_testi)
{
	tabella();
	componi();
	schermate();
	sottotitoli();
	avvisi();
	altre_finestre();
	finestre_dati();
	righe();
	messaggi();
	delicata();
	licenza();
	apertura();
	blocco();
	update();
}
