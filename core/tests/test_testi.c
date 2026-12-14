/* SPDX-License-Identifier: AGPL-3.0-or-later
 * Le frasi sullo schermo, in italiano e in inglese (testi.def, ota_testi.def, segreti_testi.h):
 *  1. tabella(): due lingue piene, stessi valori e stessi tasti, solo %s %d %u, "PSVITA" scritto giusto, solo lettere che il
 *     font ha, niente trattini lunghi; poi ogni frase si compone con i valori più lunghi e si misura in tutti i posti
 *     dove compare (testi_posti.h, testi_larghezze.h);
 *  2. meccanismo(): scelta della lingua, righe rovinate, lingua.txt, composizione, tagli, decimali, ora;
 *  3. codice(file): cerca nei sorgenti le frasi scritte fuori dalle tabelle: una frase nuova nasce in due lingue. */
#include "dwtest.h"

#include "../../vita/client/ota_testi.h"
#include "../../vita/client/segreti_testi.h"
#include "../../vita/client/testi_client.h"
#include "testi_larghezze.h"
#include "testi_posti.h"

#include <ctype.h>
#include <stdint.h>
#include <stdlib.h>

#undef CHECK
#define CHECK(c, ...)                                  \
	do {                                               \
		dwtest_checks++;                               \
		if (!(c)) {                                    \
			dwtest_failures++;                         \
			fprintf(stderr, "  FALLITO: " __VA_ARGS__); \
			fputc('\n', stderr);                       \
		}                                              \
	} while (0)

/* ------------------------------------------------------------ elenchi */

enum {
#define P(nome, font, px, grasso, max, byte, righe) TXP_##nome,
	TX_POSTI(P)
#undef P
	TXP_N
};
static const struct {
	const char *nome;
	int font, px, grasso, max, byte, righe;
} POSTI[TXP_N] = {
#define P(nome, font, px, grasso, max, byte, righe) {#nome, font, px, grasso, max, byte, righe},
	TX_POSTI(P)
#undef P
};

typedef struct {
	char tipo; /* 'X' testo, 'A' anche, 'E' esempio */
	const char *nome, *it, *en;
	int posto;
} riga_def;
static const riga_def RIGHE[] = {
#define X(id, posto, it, en) {'X', #id, it, en, TXP_##posto},
#define ANCHE(id, posto) {'A', #id, NULL, NULL, TXP_##posto},
#define ESEMPIO(id, it, en) {'E', #id, it, en, 0},
#include "../../vita/client/testi.def"
#include "../../vita/client/ota_testi.def"
#undef X
#undef ANCHE
#undef ESEMPIO
};
#define N_RIGHE (sizeof(RIGHE) / sizeof(RIGHE[0]))

/* ------------------------------------------------------------ misure */

/* prossimo carattere UTF-8, 0 alla fine, 0xFFFFFFFF se non valido */
static uint32_t car(const char **p)
{
	const unsigned char *s = (const unsigned char *)*p;
	if (!*s)
		return 0;
	int n = *s < 0x80 ? 0 : (*s & 0xE0) == 0xC0 ? 1 : (*s & 0xF0) == 0xE0 ? 2 : -1;
	if (n < 0)
		return 0xFFFFFFFFu;
	uint32_t c = n == 0 ? *s : *s & (0x3Fu >> n);
	s++;
	for (int i = 0; i < n; i++, s++) {
		if ((*s & 0xC0) != 0x80)
			return 0xFFFFFFFFu;
		c = c << 6 | (*s & 0x3Fu);
	}
	*p = (const char *)s;
	return c;
}

/* pixel di t (fino a n byte) in un posto: come uig_text_width, più 24 px per ogni simbolo di un tasto */
static int largo(const char *t, size_t n, int posto)
{
	int tot = 0;
	const char *fine = t + n;
	for (const char *p = t; p < fine;) {
		if (p[0] == '{' && p + 2 < fine && p[2] == '}') {
			tot += 24;
			p += 3;
			continue;
		}
		uint32_t c = car(&p);
		if (c == 0 || c == 0xFFFFFFFFu)
			break;
		int i = c == 0x2026 ? 224 : c >= 32 && c <= 255 ? (int)c - 32 : '?' - 32;
		const int px = POSTI[posto].px;
		if (POSTI[posto].font == TXF_SISTEMA)
			tot += TX_SISTEMA[px == 16 ? 0 : px == 17 ? 1 : px == 21 ? 2 : POSTI[posto].grasso ? 4 : 3][i];
		else
			tot += (TX_PLEX[POSTI[posto].font == TXF_PLEX400][i] * px + 5000) / 10000;
	}
	return tot;
}

/* Larghezza della riga più larga come la disegna il programma, e quante righe vengono */
static int misura(const char *t, int posto, int *righe)
{
	const int max = POSTI[posto].max;
	int w = largo(t, strlen(t), posto);
	*righe = 1;
	if (w <= max || POSTI[posto].righe == 1)
		return w;
	if (POSTI[posto].righe == 2) { /* toast_layout: lo spazio che fa venire le due righe più uguali */
		int meglio = w;
		for (const char *p = strchr(t, ' '); p; p = strchr(p + 1, ' ')) {
			int a = largo(t, (size_t)(p - t), posto), b = largo(p + 1, strlen(p + 1), posto);
			if ((a > b ? a : b) < meglio)
				meglio = a > b ? a : b;
		}
		*righe = 2;
		return meglio;
	}
	int piu = 0; /* draw_wrapped: a capo prima della parola che non ci sta */
	const char *ini = t, *buono = NULL;
	*righe = 0;
	for (const char *p = t;; p++) {
		if (*p && *p != ' ')
			continue;
		if (largo(ini, (size_t)(p - ini), posto) > max && buono) {
			int a = largo(ini, (size_t)(buono - ini), posto);
			piu = a > piu ? a : piu;
			++*righe;
			ini = buono + 1;
			buono = NULL;
		}
		if (!*p) {
			int a = largo(ini, (size_t)(p - ini), posto);
			piu = a > piu ? a : piu;
			++*righe;
			return piu;
		}
		buono = p;
	}
}

/* ------------------------------------------------------------ 1. tabella */

/* "%s%d" e simboli dei tasti in ordine alfabetico; false = c'è un % che dwt_componi non capisce */
static bool segni(const char *t, char out[16])
{
	int n = 0;
	int tasti[128] = {0};
	bool ok = true;
	for (const char *p = t; *p; p++) {
		if (p[0] == '%' && (p[1] == 's' || p[1] == 'd' || p[1] == 'u')) {
			if (n < 8)
				out[n++] = p[1] == 'u' ? 'd' : p[1];
			p++;
		} else if (p[0] == '%') { /* il segno %: dopo non può esserci né una lettera, né una cifra, né un altro % */
			ok = ok && !isalnum((unsigned char)p[1]) && p[1] != '%';
		} else if (p[0] == '{' && p[1] && p[2] == '}') {
			tasti[(unsigned char)p[1] & 127]++;
		}
	}
	for (int c = 0; c < 128 && n < 15; c++)
		for (int i = 0; i < tasti[c] && n < 15; i++)
			out[n++] = (char)c;
	out[n] = '\0';
	return ok;
}

/* Compone t con i valori "a|b|c" dell'esempio. false = i valori non sono quanti ne vuole il testo. */
static bool componi_esempio(char *out, size_t cap, const char *t, const char *valori)
{
	static char tieni[256];
	dwt_valori v = {{NULL}, {0}};
	size_t is = 0, in = 0;
	snprintf(tieni, sizeof(tieni), "%s", valori ? valori : "");
	char *q = valori ? tieni : NULL;
	for (const char *p = t; *p; p++) {
		if (p[0] != '%' || (p[1] != 's' && p[1] != 'd' && p[1] != 'u'))
			continue;
		if (!q)
			return false;
		char *fine = strchr(q, '|');
		if (fine)
			*fine = '\0';
		if (p[1] == 's' && is < 3)
			v.s[is++] = q;
		else if (p[1] != 's' && in < 4)
			v.n[in++] = atoi(q);
		else
			return false;
		q = fine ? fine + 1 : NULL;
	}
	dwt_componi(out, cap, t, v);
	return q == NULL;
}

static void una_frase(const char *nome, const char *t)
{
	const char *p = t;
	for (uint32_t c = car(&p); c; c = car(&p)) {
		if (c > 0xFF && c != 0x2026) { /* anche i trattini lunghi e le virgolette curve */
			CHECK(false, "%s: carattere U+%04X fuori dal font tenuto in memoria: \"%s\"", nome, (unsigned)c, t);
			break;
		}
	}
	for (const char *q = strstr(t, "ita"); q; q = strstr(q + 1, "ita")) /* VitaShell è il nome di un'app */
		CHECK(q == t || strncmp(q, "itaShell", 8) == 0 || (q[-1] != 'V' && !(q[-1] == 'v' && (q - 1 == t || !isalpha((unsigned char)q[-2])))),
		      "%s: la console si scrive PSVITA: \"%s\"", nome, t);
	for (const char *q = strstr(t, "VITA"); q; q = strstr(q + 1, "VITA"))
		CHECK(q - t >= 2 && strncmp(q - 2, "PS", 2) == 0, "%s: la console si scrive PSVITA: \"%s\"", nome, t);
}

static int g_testi, g_misure;

static void un_posto(const char *nome, const char *t, int posto)
{
	const int max = POSTI[posto].max;
	if (posto == TXP_PEZZO)
		return;
	int righe, w = misura(t, posto, &righe);
	g_misure++;
	CHECK(w <= max && righe <= POSTI[posto].righe, "%s in %s non ci sta: %d px su %d, %d righe: \"%s\"", nome, POSTI[posto].nome, w, max,
	      righe, t);
	CHECK(strlen(t) <= (size_t)POSTI[posto].byte, "%s in %s: %u byte su %d: \"%s\"", nome, POSTI[posto].nome,
	      (unsigned)strlen(t), POSTI[posto].byte, t);
}

static void tabella(void)
{
	for (size_t i = 0; i < N_RIGHE; i++) {
		const riga_def *x = &RIGHE[i], *e = NULL;
		if (x->tipo != 'X')
			continue;
		size_t fine = i + 1;
		for (; fine < N_RIGHE && RIGHE[fine].tipo != 'X'; fine++) {
			CHECK(strcmp(RIGHE[fine].nome, x->nome) == 0, "%s: ANCHE o ESEMPIO sotto un altro testo (%s)", RIGHE[fine].nome, x->nome);
			if (RIGHE[fine].tipo == 'E')
				e = &RIGHE[fine];
		}
		g_testi++;
		char a[16], b[16];
		CHECK(x->it && x->it[0], "%s: manca l'italiano", x->nome);
		CHECK(x->en && x->en[0], "%s: manca l'inglese", x->nome);
		bool buoni = segni(x->it, a);
		buoni = segni(x->en, b) && buoni;
		CHECK(buoni, "%s: un %% che non è %%s, %%d, %%u o il segno da solo: \"%s\" / \"%s\"", x->nome, x->it, x->en);
		CHECK(strcmp(a, b) == 0, "%s: valori o tasti diversi: \"%s\" / \"%s\"", x->nome, x->it, x->en);
		for (int l = 0; l < DWT_LINGUE; l++) {
			const char *t = l == DWT_IT ? x->it : x->en;
			char out[512];
			una_frase(x->nome, t);
			if (x->posto == TXP_PEZZO)
				continue;
			CHECK(componi_esempio(out, sizeof(out), t, e ? (l == DWT_IT ? e->it : e->en) : NULL),
			      "%s: ESEMPIO manca o non ha i valori giusti", x->nome);
			CHECK(!strstr(out, "%s") && !strstr(out, "%d") && !strstr(out, "%u") && !strstr(out, "%0"),
			      "%s: composto resta un segnaposto: \"%s\"", x->nome, out);
			un_posto(x->nome, out, x->posto);
			for (size_t k = i + 1; k < fine; k++)
				if (RIGHE[k].tipo == 'A')
					un_posto(x->nome, out, RIGHE[k].posto);
		}
	}
}

/* Finestre sui dati salvati: titolo, due righe e i pulsanti, stretti se sono tre */
static void finestre_segreti(void)
{
	for (int q = 0; q < SGT_F_N; q++) {
		for (int l = 0; l < DWT_LINGUE; l++) {
			const sgt_finestra_testi *f = &SGT_FINESTRE[q][l];
			const int puls = f->triangolo ? TXP_PULS3 : TXP_PULS;
			const char *t[] = {f->titolo, f->riga1, f->riga2, f->x, f->o, f->triangolo};
			const int posto[] = {TXP_TITOLO, TXP_RIGA, TXP_RIGA, puls, puls, puls};
			for (size_t i = 0; i < sizeof(t) / sizeof(t[0]); i++) {
				if (!t[i])
					continue;
				una_frase("segreti", t[i]);
				un_posto("segreti", t[i], posto[i]);
			}
		}
	}
	for (int i = 0; i < SGT_N; i++)
		for (int l = 0; l < DWT_LINGUE; l++)
			un_posto("segreti", SGT_TESTI[i][l], i == SGT_VOCE ? TXP_VOCE : i >= SGT_NON_SCOLLEGATO ? TXP_POPUP : i == SGT_RIDOTTA || i == SGT_CANCELLO ? TXP_RIGA : TXP_SOTTO);
}

/* Colonna del QR: istruzioni (passo 28), dove sta il codice (24) e la nota più lunga devono finire sopra i pulsanti
 * (overlay_qr: prima riga a 150, primo pulsante a 402) */
static void colonna_qr(void)
{
	for (int l = 0; l < DWT_LINGUE; l++) {
		int r1, r2, r3 = 0;
		misura(tx(l, TX_INQUADRA_CON_IL_TELEFONO_ACCEDI), TXP_QR16, &r1);
		misura(tx(l, TX_IL_CODICE_E_NELLA_BARRA_DELL), TXP_QR17, &r2);
		const int note[] = {TX_SONY_HA_ANNULLATO_L_ACCESSO, TX_NON_TROVO_IL_CODICE_SCRIVI_I_6, TX_ACCESSO_NON_AVVIATO_RIPROVA,
		                    TX_CODICE_NON_ACCETTATO_E_SCADUTO};
		for (size_t i = 0; i < sizeof(note) / sizeof(note[0]); i++) {
			int r;
			misura(tx(l, note[i]), TXP_QR17, &r);
			r3 = r > r3 ? r : r3;
		}
		int ultima = 150 + 28 * r1 + 10 + 24 * r2 + 10 + 24 * (r3 - 1);
		CHECK(ultima <= 388, "colonna del QR: le righe toccano i pulsanti");
	}
}

/* Barra in alto, intera (draw_top, in carica): percentuale, batteria, fulmine, ora, scritta del Wi-Fi; a sinistra i 4
 * quadratini finiscono a 108 */
static void barra_in_alto(void)
{
	for (int l = 0; l < DWT_LINGUE; l++) {
		const int wifi[] = {TX_WI_FI_COLLEGAMENTO, TX_WI_FI_NON_COLLEGATO};
		for (size_t i = 0; i < 2; i++) {
			char ora[16];
			dwt_componi(ora, sizeof(ora), l == DWT_IT ? "20:05" : tx(l, TX_ORA_PM), (dwt_valori){.s = {"12:05"}});
			int w = 32 + largo("100%", 4, TXP_ALTO) + 7 + 35 + 20 + 24 + largo(ora, strlen(ora), TXP_ALTO) + 24 +
			        largo(tx(l, wifi[i]), strlen(tx(l, wifi[i])), TXP_ALTO);
			CHECK(w <= 960 - 108 - 24, "barra in alto: %d px", w);
		}
	}
}

/* Fascia in basso (draw_xmb): i suggerimenti a sinistra da x 48, la ricerca delle PS5 finisce a 48 px dal bordo destro */
static void fascia_in_basso(void)
{
	for (int l = 0; l < DWT_LINGUE; l++) {
		const char *a = tx(l, TX_MUOVI_O_TOCCO_SCEGLI), *b = tx(l, TX_CERCA_LE_PS5), *c = tx(l, TX_RICERCA_IN_CORSO);
		const int wb = largo(b, strlen(b), TXP_FASCIA), wc = largo(c, strlen(c), TXP_FASCIA);
		const int w = largo(a, strlen(a), TXP_FASCIA) + 24 + (wb > wc ? wb : wc);
		CHECK(w <= 960 - 2 * 48, "fascia in basso: %d px", w);
	}
}

/* ------------------------------------------------------------ 2. meccanismo */

static void meccanismo(void)
{
	char t[64];
	CHECK(dwt_lingua(DWT_AUTO, true, 5) == DWT_IT && dwt_lingua(DWT_AUTO, true, 1) == DWT_EN && dwt_lingua(DWT_AUTO, true, 18) == DWT_EN &&
	          dwt_lingua(DWT_AUTO, false, 5) == DWT_EN && dwt_lingua(DWT_SOLO_IT, true, 1) == DWT_IT &&
	          dwt_lingua(DWT_SOLO_EN, true, 5) == DWT_EN,
	      "scelta della lingua");
	static const struct {
		const char *riga;
		bool sua;
		int scelta;
	} R[] = {{"lingua=0\n", true, DWT_AUTO}, {"lingua=1\n", true, DWT_SOLO_IT}, {"lingua=2", true, DWT_SOLO_EN}, {"lingua=2\r\n", true, DWT_SOLO_EN},
	         {"lingua=3\n", true, DWT_AUTO}, {"lingua=-1\n", true, DWT_AUTO}, {"lingua=", true, DWT_AUTO}, {"lingua=12\n", true, DWT_AUTO},
	         {"lingua=1x\n", true, DWT_AUTO}, {"lingua=\xff\xfe\n", true, DWT_AUTO}, {"theme=1\n", false, -7}, {"lingua 1\n", false, -7}, {"", false, -7}};
	for (size_t i = 0; i < sizeof(R) / sizeof(R[0]); i++) {
		int s = -7;
		CHECK(dwt_riga_lingua(R[i].riga, &s) == R[i].sua && s == R[i].scelta, "riga %u di settings.txt: %d", (unsigned)i, s);
	}
	CHECK(dwt_file_lingua(NULL) == DWT_AUTO && dwt_file_lingua("") == DWT_AUTO && dwt_file_lingua("robaccia") == DWT_AUTO &&
	          dwt_file_lingua("lingua=2\n") == DWT_SOLO_EN,
	      "lingua.txt mancante o rovinato");
	/* lingua.txt: dopo un ritorno indietro settings.txt non ha più la riga, ma il file sì; e il file può sparire */
	CHECK(dwt_file_accorda(DWT_AUTO, false, NULL) == DWT_FILE_NIENTE, "automatica senza file");
	CHECK(dwt_file_accorda(DWT_AUTO, true, "lingua=2\n") == DWT_FILE_TOGLI, "automatica con un file vecchio");
	CHECK(dwt_file_accorda(DWT_SOLO_EN, false, NULL) == DWT_FILE_SCRIVI, "English e il file non c'è");
	CHECK(dwt_file_accorda(DWT_SOLO_EN, true, "lingua=1\n") == DWT_FILE_SCRIVI && dwt_file_accorda(DWT_SOLO_IT, true, "x") == DWT_FILE_SCRIVI,
	      "file che dice un'altra cosa");
	CHECK(dwt_file_accorda(DWT_SOLO_EN, true, "lingua=2\n") == DWT_FILE_NIENTE, "file già giusto: nessuna scrittura");

	dwt_componi(t, sizeof(t), tx(DWT_EN, TX_LIVELLO_SU_10), (dwt_valori){.n = {7}});
	CHECK(strcmp(t, "Level 7 of 10") == 0, "componi: %s", t);
	char due[4], dec[16];
	snprintf(due, sizeof(due), "%02d", 3);
	dwt_componi(t, sizeof(t), tx(DWT_EN, TX_IN_GIOCO_DA), (dwt_valori){.s = {due}, .n = {5}});
	CHECK(strcmp(t, "Playing for 5:03") == 0, "componi: %s", t);
	dwt_componi(t, sizeof(t), tx(DWT_IT, TX_FRAME_PERSI_MIN_PERCENTO_TOTALE), (dwt_valori){.s = {dwt_decimi(dec, sizeof(dec), DWT_IT, 4)}, .n = {2}});
	CHECK(strcmp(t, "Frame persi 2/min · 0,4% totale") == 0, "componi: %s", t);
	dwt_componi(t, sizeof(t), tx(DWT_EN, TX_DATI_MBIT_S), (dwt_valori){.s = {dwt_decimi(dec, sizeof(dec), DWT_EN, 145)}});
	CHECK(strcmp(t, "Data 14.5 Mbps") == 0, "componi: %s", t);
	dwt_componi(t, sizeof(t), "50%", (dwt_valori){.n = {1}});
	CHECK(strcmp(t, "50%") == 0, "segno %% da solo: %s", t);
	for (size_t cap = 1; cap < 26; cap++) {
		dwt_componi(t, cap, tx(DWT_IT, TX_CONNESSIONE_A), (dwt_valori){.s = {"PS5 però"}});
		const char *p = t;
		uint32_t c;
		while ((c = car(&p)) != 0 && c != 0xFFFFFFFFu)
			;
		CHECK(c == 0 && strlen(t) < cap, "taglio a %u: \"%s\"", (unsigned)cap, t);
	}
	static const struct {
		bool dodici;
		unsigned h, m;
		const char *t;
		bool pm;
	} O[] = {{false, 20, 5, "20:05", true}, {false, 0, 0, "00:00", false}, {true, 20, 5, "8:05", true}, {true, 0, 5, "12:05", false},
	         {true, 12, 0, "12:00", true}, {true, 11, 59, "11:59", false}, {true, 23, 59, "11:59", true}};
	for (size_t i = 0; i < sizeof(O) / sizeof(O[0]); i++) {
		bool pm;
		CHECK(dwt_ora(t, sizeof(t), O[i].dodici, O[i].h, O[i].m, &pm) == O[i].dodici && strcmp(t, O[i].t) == 0 && pm == O[i].pm, "ora: %s", t);
	}
}

/* ------------------------------------------------------------ 3. frasi rimaste nel codice */

/* chiamate i cui testi non arrivano a schermo: registro, file, confronti, funzioni di sistema */
static const char *const NON_A_SCHERMO[] = {
	"DW_LOGI", "DW_LOGW", "DW_LOGE", "DW_LOGD", "DW_LOGV", "dwi_log", "uig_mem_log", "dwwifi_log", "strcmp", "strncmp", "strstr",
	"memcmp", "sscanf", "fopen", "marker_write", "wifi_restore_try", "dwm_record", "dwi_back_map_save", "uig_capture", "capture_display",
	"sceRegMgrGetKeyInt", "sceRegMgrSetKeyInt", "sceRegMgrGetKeyBin", "sceKernelCreateThread", "sceKernelCreateLwMutex",
	"sceKernelCreateCallback", "sceKernelAllocMemBlock", "sceIoOpen", "sceIoRemove", "sceIoGetstat", "_Static_assert",
	"dwps_pending_scrivi", "chiudi_per_passaggio", "ota_installa_cmd", "dwi_esiste", "conti_salva", "ag_stato_testo", "esito_add",
	"tb_add", "ES_ADD", "riga", "play_annullata", "dw_thread_start"};

/* Frasi italiane del core che oggi arrivano a schermo: fuori dal registro non si chiamano più */
static const char *const CORE_VIETATE[] = {"dw_rp_reason_str", "dw_connect_status_str", "dw_psnc_phase_name"};

/* I sorgenti controllati. STRETTO: ogni frase fuori dalla tabella. MAIUSCOLA: solo quelle che cominciano come una frase
 * per l'utente (maiuscola e poi minuscole): lì le altre sono parole del registro. Un pezzo minuscolo fuori tabella in
 * questi file non si vede: è il limite di questa prova. */
enum { STRETTO, MAIUSCOLA };
static const struct {
	const char *file;
	int modo;
} SORGENTI[] = {{"client/main.c", STRETTO}, {"client/ota_installa.c", MAIUSCOLA}, {"client/ota_rete.c", MAIUSCOLA},
                {"aggiorna/main.c", MAIUSCOLA}, {"aggiorna/installa.c", MAIUSCOLA}, {"aggiorna/menu.c", MAIUSCOLA}, {"aggiorna/schermo.c", MAIUSCOLA}};

/* eccezioni, una per una e con il loro file */
static const struct {
	const char *file, *testo;
} AMMESSI[] = {
	/* uguali nelle due lingue, o dati e non frasi */
	{"client/main.c", "PS5"}, {"client/main.c", "L1"}, {"client/main.c", "L2"}, {"client/main.c", "R1"}, {"client/main.c", "R2"},
	{"client/main.c", "Wi-Fi: "}, {"client/main.c", "Wi-Fi: %s"}, {"client/main.c", "ime"}, {"client/main.c", "Dreamware"}, {"client/main.c", "Dreamware "},
	/* parole per il registro, preparate prima */
	{"client/main.c", ", registro dell'ultima partita\\n"}, {"aggiorna/main.c", "Dreamware Aggiornamento %s (serie %u, build %s)"},
	{"client/main.c", "finestra"}, {"client/main.c", "finestra del QR"}, {"client/main.c", "%s/%s/%s ms"},
	{"client/main.c", "; PS5 obiettivo %llu kbit/s, perdita %llu/%llu (%s%%), rtt %s"}, {"client/ota_installa.c", "Dreamware %s, %s%s%s"},
	{"client/ota_rete.c", "%s%s HTTP %d in %u ms%s"}, {"client/ota_rete.c", "%llu KB/s"}, {"aggiorna/menu.c", "Annulla"},
	/* nomi delle voci del menu di emergenza per il registro */
	{"aggiorna/menu.c", "Continua l'aggiornamento"}, {"aggiorna/menu.c", "Apri Dreamware"}, {"aggiorna/menu.c", "Ripristina la versione precedente"},
	{"aggiorna/menu.c", "Riavvia la PSVITA"}, {"aggiorna/menu.c", "Spegni la PSVITA"},
	/* solo sviluppo: spariscono con gli strumenti di sviluppo */
	{"aggiorna/main.c", "Riavvio della PSVITA tra %d s."}, {"aggiorna/main.c", "Prova 2d: file di prova nella cartella di Dreamware."},
	{"aggiorna/main.c", "Prova 5: protezioni dell'aggiornamento"}, {"aggiorna/main.c", "Ripristino (prova)."},
	{"aggiorna/main.c", "Misura: file di prova nella cartella di Dreamware."}, {"client/main.c", "PS5 di prova"}, {"client/main.c", "25B"}, {"client/main.c", "Prova annullata"},
	{"client/main.c", "Prova finita"}, {"client/main.c", "Prova di sviluppo ancora in corso: riprova fra poco"}, {"client/main.c", "una prova è in corso"},
	{"client/main.c", "rinnovo dell'accesso PSN in corso, riprova fra un minuto"}, {"client/main.c", "registrazione di una console in corso"},
	{"client/main.c", "partita in corso"}};

typedef struct {
	char nome[40];
	int virgole;
} chiamata;

/* resta qualcosa da leggere tolti %d e simili, simboli dei tasti e punteggiatura? I percorsi e le righe "chiave=%d"
 * (settings.txt, stato del guardiano) non sono frasi. */
static bool e_frase(const char *t, int modo)
{
	if (strncmp(t, "ux0:", 4) == 0 || strncmp(t, "app0:", 5) == 0 || t[0] == '/' || strstr(t, "=%d") || strstr(t, "=%u"))
		return false;
	bool prima = true, maiuscola = false;
	for (const char *p = t; *p; p++) {
		if (p[0] == '%') {
			p++;
			while (*p && strchr("0123456789.*-l", *p))
				p++;
			if (!*p)
				break;
		} else if (p[0] == '{' && p[1] && p[2] == '}') {
			p += 2;
		} else if (p[0] == '\\' && p[1]) {
			p++;
		} else if (isalpha((unsigned char)*p) || (unsigned char)*p >= 0xC3) {
			if (modo == STRETTO)
				return true;
			if (prima)
				maiuscola = isupper((unsigned char)*p) != 0;
			else if (maiuscola && islower((unsigned char)*p))
				return true;
			if (!maiuscola)
				return false;
			prima = false;
		}
	}
	return false;
}

static int codice(const char *radice, const char *file, int modo)
{
	char percorso[512];
	snprintf(percorso, sizeof(percorso), "%s/%s", radice, file);
	FILE *f = fopen(percorso, "rb");
	if (!f) {
		CHECK(false, "%s non aperto", percorso);
		return 0;
	}
	fseek(f, 0, SEEK_END);
	long n = ftell(f);
	rewind(f);
	char *s = malloc((size_t)n + 2);
	if (!s || fread(s, 1, (size_t)n, f) != (size_t)n)
		n = 0;
	fclose(f);
	if (!s)
		return 0;
	s[n] = s[n + 1] = '\0';
	static chiamata pila[256];
	int liv = 0, riga = 1, trovati = 0, salta = 0; /* salta > 0: dentro un #if di sviluppo, quante #if aperte */
	char ult[40] = "", lit[1024];
	size_t ll = 0;
	int lriga = 0;
	bool in_lit = false, a_capo = true;
	for (char *p = s;; p++) {
		bool stringa = *p == '"';
		if (in_lit && !stringa && !isspace((unsigned char)*p) && !(p[0] == '/' && p[1] == '*')) {
			/* fine di una stringa (unita a quelle attaccate): si giudica */
			bool ok = salta > 0 || !e_frase(lit, modo);
			for (int i = liv - 1; i >= 0 && !ok; i--)
				for (size_t k = 0; k < sizeof(NON_A_SCHERMO) / sizeof(NON_A_SCHERMO[0]) && !ok; k++)
					ok = i < 256 && strcmp(pila[i].nome, NON_A_SCHERMO[k]) == 0;
			for (size_t k = 0; k < sizeof(AMMESSI) / sizeof(AMMESSI[0]) && !ok; k++)
				ok = strcmp(file, AMMESSI[k].file) == 0 && strcmp(lit, AMMESSI[k].testo) == 0;
			if (!ok) {
				trovati++;
				if (trovati <= 12 || getenv("TUTTI"))
					printf("  %s:%d: \"%s\"\n", file, lriga, lit);
			}
			in_lit = false;
			ll = 0;
		}
		if (!*p)
			break;
		if (*p == '\n') {
			riga++;
			a_capo = true;
			continue;
		}
		if (isspace((unsigned char)*p))
			continue;
		if (*p == '#' && a_capo) {
			bool dev = strncmp(p, "#if DW_BUILD_SVILUPPO", 21) == 0 || strncmp(p, "#if DW_AGG_SVILUPPO", 19) == 0;
			if (salta > 0)
				salta += strncmp(p, "#if", 3) == 0 ? 1 : strncmp(p, "#endif", 6) == 0 ? -1 : 0;
			else if (dev)
				salta = 1;
			if (salta == 1 && strncmp(p, "#else", 5) == 0)
				salta = 0;
			if (strncmp(p, "#include", 8) == 0 || strncmp(p, "#if", 3) == 0 || strncmp(p, "#e", 2) == 0) {
				while (p[1] && p[1] != '\n')
					p++;
				continue;
			}
		}
		a_capo = false;
		if (p[0] == '/' && p[1] == '*') {
			for (p += 2; *p && !(p[0] == '*' && p[1] == '/'); p++)
				riga += *p == '\n';
			p++;
		} else if (p[0] == '/' && p[1] == '/') {
			while (p[1] && p[1] != '\n')
				p++;
		} else if (*p == '\'') {
			for (p++; *p && *p != '\''; p++)
				p += *p == '\\';
		} else if (stringa) {
			if (!in_lit)
				lriga = riga;
			in_lit = true;
			for (p++; *p && *p != '"'; p++) {
				if (*p == '\\' && ll + 1 < sizeof(lit))
					lit[ll++] = *p++;
				if (ll + 1 < sizeof(lit))
					lit[ll++] = *p;
			}
			lit[ll] = '\0';
		} else if (isalnum((unsigned char)*p) || *p == '_') {
			size_t k = 0;
			while (isalnum((unsigned char)p[0]) || p[0] == '_') {
				if (k + 1 < sizeof(ult))
					ult[k++] = *p;
				p++;
			}
			ult[k] = '\0';
			p--;
			bool male = false;
			for (size_t i = 0; i < sizeof(CORE_VIETATE) / sizeof(CORE_VIETATE[0]); i++)
				male = male || strcmp(ult, CORE_VIETATE[i]) == 0;
			/* TXT(...) come formato di printf: leggerebbe valori a caso */
			if (strcmp(ult, "TXT") == 0 && liv > 0 && liv <= 256 && strcmp(pila[liv - 1].nome, "snprintf") == 0 && pila[liv - 1].virgole == 2)
				male = true;
			for (int i = liv - 1; i >= 0 && male; i--)
				for (size_t j = 0; j < sizeof(NON_A_SCHERMO) / sizeof(NON_A_SCHERMO[0]); j++)
					if (i < 256 && strcmp(pila[i].nome, NON_A_SCHERMO[j]) == 0)
						male = false;
			if (male && salta == 0) {
				trovati++;
				printf("  %s:%d: %s fuori dal registro o usato come formato\n", file, riga, ult);
			}
			continue; /* ult resta fino alla parentesi */
		} else if (*p == '(') {
			if (liv < 256) {
				strcpy(pila[liv].nome, ult);
				pila[liv].virgole = 0;
			}
			liv++;
		} else if (*p == ',' && liv > 0 && liv <= 256) {
			pila[liv - 1].virgole++;
		} else if (*p == ')') {
			liv -= liv > 0;
		}
		ult[0] = '\0';
	}
	free(s);
	return trovati;
}

TEST(test_testi)
{
	tabella();
	finestre_segreti();
	colonna_qr();
	barra_in_alto();
	fascia_in_basso();
	meccanismo();
	int fuori = 0;
	for (size_t i = 0; i < sizeof(SORGENTI) / sizeof(SORGENTI[0]); i++)
		fuori += codice(DW_TEST_VITA_DIR, SORGENTI[i].file, SORGENTI[i].modo);
	CHECK(fuori == 0, "%d frasi fuori dalle tabelle", fuori);
	printf("  testi: %d frasi, %d misure\n", g_testi, g_misure);
}
