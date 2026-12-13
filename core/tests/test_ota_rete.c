/* SPDX-License-Identifier: AGPL-3.0-or-later
 * Aggiornamenti OTA, tappa 6: niente rete degli aggiornamenti in partita (piano_tappa6.md, sezione 9, punto 2). Legge
 * vita/client/main.c come testo e controlla da dove parte un lavoro di ota_rete.c:
 *  - dwo_rete_avvia si scrive solo dentro il ciclo del menu di main() e nelle due funzioni di PUNTI;
 *  - menu_tick, le funzioni cb_* (girano durante lo stream) e i thread (*_thread, vivi anche in partita) non nominano
 *    niente di dwo_rete_;
 *  - da play(), da quelle e dai thread non si arriva a un avvio neanche passando da altre funzioni;
 *  - ota_auto_passo la chiama solo il ciclo del menu, che durante una partita o una finestra è fermo;
 *  - il diario di rete (diario_rete.h, solo sviluppo): play() lo ferma, e menu_tick, cb_* e i thread non lo nominano.
 * Lo stesso controllo gira su copie di main.c rovinate apposta: se un giorno non vedesse più niente, qui si nota. */
#include "dwtest.h"

#include <ctype.h>
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>

/* Gli stessi nomi sono scritti in vita/client/ota_rete.h ("DOVE"). */
#define AUTO "ota_auto_passo"
static const char *const PUNTI[] = {AUTO, "ota_rete_finestra"};
#define N_PUNTI (sizeof(PUNTI) / sizeof(PUNTI[0]))
#define CICLO "while (!g_quit)"

#define FUNZIONI_MAX 2000

typedef struct {
	char nome[64];
	size_t da, a; /* corpo, graffe escluse */
} funzione;

static char g_perche[256]; /* l'ultimo "no" */

static bool no(const char *cosa, const char *dove)
{
	snprintf(g_perche, sizeof(g_perche), "%.150s%s%.80s", cosa, dove ? ": " : "", dove ? dove : "");
	return false;
}

static bool lettera(char c) { return isalnum((unsigned char)c) || c == '_'; }

/* Copia con gli stessi posti, ma con spazi al posto di commenti, testi, caratteri e poi righe del preprocessore. *macro:
 * una di quelle righe (o una che la continua) nomina dwo_rete_: lì un avvio non si vedrebbe. */
static char *spoglia(const char *s, bool *macro)
{
	size_t n = strlen(s);
	char *t = (char *)malloc(n + 1);
	if (!t)
		return NULL;
	memcpy(t, s, n + 1);
	for (size_t i = 0; i < n;) {
		size_t f = i;
		if (s[i] == '/' && s[i + 1] == '*') {
			const char *e = strstr(s + i + 2, "*/");
			f = e ? (size_t)(e - s) + 2 : n;
		} else if (s[i] == '/' && s[i + 1] == '/') {
			f = i + strcspn(s + i, "\n");
		} else if (s[i] == '"' || s[i] == '\'') {
			for (f = i + 1; f < n && s[f] != s[i]; f++)
				if (s[f] == '\\')
					f++;
			f = f < n ? f + 1 : n;
		}
		for (size_t k = i; k < f; k++)
			if (s[k] != '\n')
				t[k] = ' ';
		i = f > i ? f : i + 1;
	}
	*macro = false;
	for (size_t i = 0; i < n;) {
		const bool riga = t[i + strspn(t + i, " \t")] == '#'; /* con quelle che la continuano */
		size_t f = i;
		do {
			f += strcspn(t + f, "\n");
			f += f < n;
		} while (riga && f < n && (t[f - 2] == '\\' || (t[f - 2] == '\r' && t[f - 3] == '\\')));
		for (; riga && i < f; i++) {
			*macro = *macro || strncmp(t + i, "dwo_rete_", 9) == 0;
			if (t[i] != '\n')
				t[i] = ' ';
		}
		i = f;
	}
	return t;
}

/* Funzioni definite in t (già spoglio): a livello zero una graffa subito dopo una parentesi chiusa. 0 = graffe che non
 * tornano o troppe funzioni. */
static size_t funzioni(const char *t, funzione *f)
{
	size_t n = 0, aperta = 0;
	int prof = 0;
	bool corpo = false;
	for (size_t i = 0; t[i]; i++) {
		if (t[i] == '{' && prof++ == 0) {
			size_t k = i;
			while (k > 0 && isspace((unsigned char)t[k - 1]))
				k--;
			corpo = k > 0 && t[k - 1] == ')';
			if (!corpo)
				continue;
			int tonde = 0;
			do {
				k--;
				tonde += t[k] == ')' ? 1 : t[k] == '(' ? -1 : 0;
			} while (k > 0 && tonde > 0);
			while (k > 0 && isspace((unsigned char)t[k - 1]))
				k--;
			size_t fine = k;
			while (k > 0 && lettera(t[k - 1]))
				k--;
			if (n == FUNZIONI_MAX || fine - k >= sizeof(f[n].nome))
				return 0;
			memcpy(f[n].nome, t + k, fine - k);
			f[n].nome[fine - k] = '\0';
			aperta = i + 1;
		} else if (t[i] == '}') {
			if (--prof < 0)
				return 0;
			if (prof == 0 && corpo) {
				f[n].da = aperta;
				f[n++].a = i;
				corpo = false;
			}
		}
	}
	return prof == 0 ? n : 0;
}

static const funzione *cerca_funzione(const funzione *f, size_t n, const char *nome, size_t l)
{
	for (size_t i = 0; i < n; i++)
		if (strncmp(f[i].nome, nome, l) == 0 && f[i].nome[l] == '\0')
			return &f[i];
	return NULL;
}

/* La prossima parola uguale a nome (o che comincia così, con prefisso) in [da, a); a = non c'è più. */
static size_t parola(const char *t, size_t da, size_t a, const char *nome, bool prefisso)
{
	size_t l = strlen(nome);
	for (size_t i = da; i + l <= a; i++)
		if (t[i] == nome[0] && strncmp(t + i, nome, l) == 0 && (i == 0 || !lettera(t[i - 1])) &&
		    (prefisso || !lettera(t[i + l])))
			return i;
	return a;
}

static bool e_thread(const char *nome)
{
	size_t l = strlen(nome);
	return l > 7 && strcmp(nome + l - 7, "_thread") == 0;
}

static bool in_partita(const char *nome)
{
	return strcmp(nome, "menu_tick") == 0 || strncmp(nome, "cb_", 3) == 0 || e_thread(nome);
}

/* Da f si arriva a una funzione che scrive dwo_rete_avvia? visti: già guardate, di qualunque partenza. */
static bool arriva(const char *t, const funzione *f, size_t n, size_t qui, bool *visti)
{
	if (visti[qui])
		return false;
	visti[qui] = true;
	if (parola(t, f[qui].da, f[qui].a, "dwo_rete_avvia", false) < f[qui].a)
		return true;
	for (size_t i = f[qui].da; i < f[qui].a;) {
		size_t l = 0;
		while (lettera(t[i + l]))
			l++;
		const funzione *g = l && !isdigit((unsigned char)t[i]) ? cerca_funzione(f, n, t + i, l) : NULL;
		if (g && arriva(t, f, n, (size_t)(g - f), visti))
			return true;
		i += l ? l : 1;
	}
	return false;
}

/* La funzione che contiene il posto i, NULL = nessuna. */
static const funzione *dentro(const funzione *f, size_t n, size_t i)
{
	for (size_t k = 0; k < n; k++)
		if (i >= f[k].da && i < f[k].a)
			return &f[k];
	return NULL;
}

/* play() ferma il diario di rete prima di dwl_game_begin, cioè prima di qualunque pacchetto */
static bool diario_fermo(const char *t, const funzione *f)
{
	return parola(t, f->da, f->a, "dwdia_ferma", false) < parola(t, f->da, f->a, "dwl_game_begin", false);
}

/* true = main.c è in regola; altrimenti il perché è in g_perche. */
static bool in_regola(const char *src)
{
	static funzione f[FUNZIONI_MAX];
	static bool visti[FUNZIONI_MAX];
	bool macro = false, ok = true;
	char *t = spoglia(src, &macro);
	if (!t)
		return no("memoria", NULL);
	size_t n = funzioni(t, f), tutto = strlen(t), cb = 0, thread = 0;
	const funzione *m = cerca_funzione(f, n, "main", 4);
	const char *c = m ? strstr(t + m->da, CICLO) : NULL;
	size_t ciclo = c ? (size_t)(c - t) : 0, ciclo_fine = 0;
	for (size_t i = ciclo, prof = 0; c && i < m->a && !ciclo_fine; i++) {
		if (t[i] == '{')
			prof++;
		else if (t[i] == '}' && --prof == 0)
			ciclo_fine = i;
	}
	for (size_t i = 0; i < n; i++) {
		cb += strncmp(f[i].nome, "cb_", 3) == 0;
		thread += e_thread(f[i].nome);
	}
	if (!ciclo_fine)
		ok = no("non trovo il ciclo del menu in main()", CICLO);
	else if (!cerca_funzione(f, n, "play", 4) || !cerca_funzione(f, n, "menu_tick", 9) || cb < 5 || thread < 3)
		ok = no("non trovo play, menu_tick, le funzioni cb_* o i thread: il controllo non vede più niente", NULL);
	else if (macro)
		ok = no("dwo_rete_ in una riga del preprocessore", NULL);
	for (size_t i = 0; ok && (i = parola(t, i, tutto, AUTO, false)) < tutto; i++) {
		const funzione *q = dentro(f, n, i);
		const char *dopo = t + i + strlen(AUTO); /* fuori dalle funzioni: la definizione o una dichiarazione */
		if (q ? q != m || i < ciclo || i > ciclo_fine : dopo[strspn(dopo, " \t\r\n")] != '(')
			ok = no(AUTO " chiamata fuori dal ciclo del menu", q ? q->nome : "fuori");
	}
	for (size_t i = 0; ok && (i = parola(t, i, tutto, "dwo_rete_avvia", false)) < tutto; i++) {
		const funzione *q = dentro(f, n, i);
		bool punto = q == m && i > ciclo && i < ciclo_fine;
		for (size_t k = 0; q && k < N_PUNTI; k++)
			punto = punto || strcmp(q->nome, PUNTI[k]) == 0;
		if (!punto)
			ok = no("dwo_rete_avvia fuori dal ciclo del menu, da ota_auto_passo e da ota_rete_finestra", q ? q->nome : "fuori");
	}
	memset(visti, 0, sizeof(visti));
	for (size_t i = 0; ok && i < n; i++) {
		if (in_partita(f[i].nome) && parola(t, f[i].da, f[i].a, "dwo_rete_", true) < f[i].a)
			ok = no("gira durante lo stream, o è un thread, e nomina dwo_rete_", f[i].nome);
		else if (in_partita(f[i].nome) && parola(t, f[i].da, f[i].a, "dwdia_", true) < f[i].a)
			ok = no("gira durante lo stream, o è un thread, e nomina il diario di rete", f[i].nome);
		else if (strcmp(f[i].nome, "play") == 0 && !diario_fermo(t, &f[i]))
			ok = no("play() non ferma il diario di rete prima del registro della partita", NULL);
		else if ((in_partita(f[i].nome) || strcmp(f[i].nome, "play") == 0) && arriva(t, f, n, i, visti))
			ok = no("da qui si arriva a dwo_rete_avvia", f[i].nome);
	}
	free(t);
	return ok;
}

/* Copia di src con testo all'inizio del corpo di una funzione, all'inizio del ciclo del menu (dove = CICLO) o in cima al
 * file (NULL). */
static char *rovina(const char *src, const char *dove, const char *testo)
{
	static funzione f[FUNZIONI_MAX];
	size_t posto = 0, l = strlen(testo), tutto = strlen(src);
	bool macro;
	char *t = spoglia(src, &macro), *r = (char *)malloc(tutto + l + 1);
	size_t n = t ? funzioni(t, f) : 0;
	const bool ciclo = dove && strcmp(dove, CICLO) == 0;
	const funzione *q = dove ? cerca_funzione(f, n, ciclo ? "main" : dove, strlen(ciclo ? "main" : dove)) : NULL;
	if (q)
		posto = q->da;
	if (q && ciclo)
		posto = (size_t)(strchr(strstr(t + q->da, CICLO), '{') - t) + 1;
	CHECK(t && r && (q || !dove));
	free(t);
	if (!r)
		return NULL;
	memcpy(r, src, posto);
	memcpy(r + posto, testo, l);
	memcpy(r + posto + l, src + posto, tutto - posto + 1);
	return r;
}

/* src rovinato in uno o due posti: attesi = è ancora in regola */
static void prova(const char *src, const char *dove, const char *testo, const char *dove2, const char *testo2, bool attesi)
{
	char *a = rovina(src, dove, testo), *b = a && testo2 ? rovina(a, dove2, testo2) : NULL;
	bool ok = in_regola(b ? b : a ? a : "");
	if (ok != attesi)
		fprintf(stderr, "  \"%s\" in %s%s%s: %s\n", testo, dove ? dove : "cima al file", dove2 ? " e in " : "",
		        dove2 ? dove2 : "", ok ? "passa, e non dovrebbe" : g_perche);
	CHECK(ok == attesi);
	free(a);
	free(b);
}

TEST(test_ota_rete_main)
{
	FILE *fp = fopen(DW_TEST_MAIN_C, "rb");
	CHECK(fp != NULL);
	if (!fp)
		return;
	static char src[1024 * 1024];
	size_t n = fread(src, 1, sizeof(src) - 1, fp);
	src[n] = '\0';
	fclose(fp);
	CHECK(n > 100000 && n < sizeof(src) - 1);

	bool ok = in_regola(src);
	if (!ok)
		fprintf(stderr, "  main.c: %s\n", g_perche);
	CHECK(ok);

	/* dove un avvio non deve stare */
	static const char AVVIA[] = "\n\tdwo_rete_avvia(DWO_RETE_CERCA);\n";
	static const char *const MAI[] = {"play", "menu_tick", "cb_should_stop", "cb_second", "menu_input", "activate", "main",
	                                  "power_thread"};
	for (size_t i = 0; i < sizeof(MAI) / sizeof(MAI[0]); i++)
		prova(src, MAI[i], AVVIA, NULL, NULL, false);
	prova(src, NULL, "static bool (*const A)(dwo_rete_lavoro) = dwo_rete_avvia;\n", NULL, NULL, false);
	prova(src, NULL, "#define PARTI dwo_rete_avvia(DWO_RETE_CERCA)\n", NULL, NULL, false);
	prova(src, NULL, "# define PARTI(a) \\\n\tif (a) \\\r\n\t\tdwo_rete_ferma()\n", "cb_second", "PARTI(1);", false);
	/* durante lo stream neanche il resto di ota_rete.h */
	static const char *const STREAM[] = {"menu_tick", "cb_should_stop", "cb_streaming", "cb_second", "cb_read_input",
	                                     "cb_before_teardown", "search_thread"};
	for (size_t i = 0; i < sizeof(STREAM) / sizeof(STREAM[0]); i++)
		prova(src, STREAM[i], "\n\tif (dwo_rete_occupata())\n\t\tdwo_rete_ferma();\n", NULL, NULL, false);
	/* il diario di rete mai durante lo stream, e play() lo ferma prima di cominciare */
	prova(src, "cb_second", "\n\tdwdia_battito(1);\n", NULL, NULL, false);
	prova(src, "menu_tick", "\n\tdwdia_avvio();\n", NULL, NULL, false);
	prova(src, "play", "\n\tdwl_game_begin();\n", NULL, NULL, false);
	prova(src, "activate", "\n\tdwdia_svuota(300);\n", NULL, NULL, true);
	/* passando da un'altra funzione */
	static const char FINESTRA[] = "static void ota_rete_finestra(void)\n{\n\tdwo_rete_avvia(DWO_RETE_CERCA_FILE);\n}\n"
	                               "static void pagina_finta(void) { ota_rete_finestra(); }\n";
	prova(src, NULL, FINESTRA, "play", "\n\tpagina_finta();\n", false);
	prova(src, NULL, FINESTRA, "menu_tick", "\n\tpagina_finta();\n", false);
	prova(src, NULL, FINESTRA, "cb_goto_bed", "\n\tpagina_finta();\n", false);
	prova(src, NULL, FINESTRA, "connecting_input", "\n\tpagina_finta();\n", false); /* la chiama cb_should_stop */
	prova(src, NULL, FINESTRA, "search_thread", "\n\tpagina_finta();\n", false); /* i thread vivono anche in partita */
	/* il controllo automatico solo dal ciclo del menu */
	static const char PASSO[] = "static void ota_auto_passo(void)\n{\n\tdwo_rete_avvia(DWO_RETE_CERCA);\n}\n";
	static const char *const NON_DA_QUI[] = {"power_thread", "search_thread", "watchdog_thread", "choose", "activate",
	                                         "play", "main"};
	for (size_t i = 0; i < sizeof(NON_DA_QUI) / sizeof(NON_DA_QUI[0]); i++)
		prova(src, NULL, PASSO, NON_DA_QUI[i], "\n\tota_auto_passo();\n", false);
	prova(src, NULL, PASSO, "activate", "\n\tvoid (*passo)(void) = ota_auto_passo;\n\tpasso();\n", false);
	prova(src, NULL, "static void ota_auto_passo(void);\nstatic void (*const P)(void) = ota_auto_passo;\n", NULL, NULL,
	      false);

	/* dove può stare */
	prova(src, CICLO, AVVIA, NULL, NULL, true);
	prova(src, NULL, FINESTRA, "activate", "\n\tpagina_finta();\n", true);
	prova(src, NULL, PASSO, CICLO, "\n\tota_auto_passo();\n", true);
	prova(src, NULL, "static void ota_auto_passo(void);\n", CICLO, "\n\tota_auto_passo();\n", true);
	prova(src, "play", "\n\tdwo_rete_ferma();\n\twhile (dwo_rete_occupata())\n\t\t;\n\tdwo_rete_libera();\n", NULL, NULL, true);
	prova(src, NULL, "#include \"ota_rete.h\" /* dwo_rete_avvia e\n * dwo_rete_ferma */\n", NULL, NULL, true);
	/* commenti e testi non contano, neanche con graffe e virgolette dentro */
	prova(src, "cb_second", "\n\t/* dwo_rete_avvia } */ // dwo_rete_ferma {\n", NULL, NULL, true);
	prova(src, "play", "\n\tconst char *a = \"dwo_rete_avvia(\\\"}\", b = '\\'', c = '{';\n", NULL, NULL, true);

	/* un main.c che non si riconosce più non deve passare per buono */
	CHECK(!in_regola("") && !in_regola("int main(void)\n{\n\treturn 0;\n}\n"));
	CHECK(!in_regola("static void play(int i)\n{\n\tif (i) {\n}\nint main(void)\n{\n\twhile (!g_quit) {\n\t}\n}\n"));
}
