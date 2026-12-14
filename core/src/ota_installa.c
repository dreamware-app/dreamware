/* SPDX-License-Identifier: AGPL-3.0-or-later
 * Dreamware — aggiornamenti OTA, tappe 4 e 5: installazione e ritorno indietro (vedi dw/ota_installa.h e
 * research_notes/Aggiornamenti OTA/piano_tappa4.md e piano_tappa5.md). In quest'ordine: formati, classificazione,
 * scritture verificate, motore, preparazione, client, Dreamware Aggiornamento, registro di dwboot.
 *
 * Regola di fondo: la fase del giornale dice cosa si vuole fare, le impronte dei tre posti di ogni file dicono
 * a che punto si è. Per questo ogni passo si può interrompere in qualunque punto e riprendere da capo.
 */
#include "dw/ota_installa.h"

#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#if defined(__GNUC__)
#define DW_FMT(a, b) __attribute__((format(printf, a, b)))
#else
#define DW_FMT(a, b)
#endif

#define CONTATORE_MAX 999999u /* riprese, avvii, tentativi_agg e partite nel giornale */

static void DW_FMT(3, 4) motivo_set(char *out, size_t cap, const char *fmt, ...)
{
	if (!out || cap == 0)
		return;
	va_list ap;
	va_start(ap, fmt);
	vsnprintf(out, cap, fmt, ap);
	va_end(ap);
}

/* ------------------------------------------------------------ nomi */

static const char *const FASI[DW_OI_FASI] = {"PREPARATO",  "INSTALLA",     "PROVA",    "OK",
                                             "RIPRISTINO", "RIPRISTINATO", "ANNULLATO"};
static const char *const CAUSE[DW_OI_CAUSE] = {"",       "interrotto", "non_parte", "rifiuto",    "controllo", "ripresa",
                                               "dwboot", "avvii",      "mano",      "incoerente", "plugin",    "altra"};
static const char *const MODI[DW_OI_MODI] = {"installa", "ripristina", "menu"};
static const char *const CANALI[DW_OTA_CANALI] = {"stabile", "prova"};
static const char *const AZIONI[2] = {"sostituisci", "nuovo"};

const char *dw_oi_fase_nome(dw_oi_fase f) { return (unsigned)f < DW_OI_FASI ? FASI[f] : "?"; }
const char *dw_oi_causa_nome(dw_oi_causa c) { return (unsigned)c < DW_OI_CAUSE ? CAUSE[c] : "?"; }
const char *dw_oi_modo_nome(dw_oi_modo m) { return (unsigned)m < DW_OI_MODI ? MODI[m] : "?"; }

const char *dw_oi_posto_nome(dw_oi_posto p)
{
	static const char *const N[] = {"assente", "vecchio", "nuovo", "altro", "illeggibile"};
	return (unsigned)p < DW_ARRAY_LEN(N) ? N[p] : "?";
}

const char *dw_oi_classe_nome(dw_oi_classe c)
{
	static const char *const N[] = {"fatto", "da fare", "a metà", "copia mancante", "resta", "incoerente", "sconosciuto"};
	return (unsigned)c < DW_ARRAY_LEN(N) ? N[c] : "?";
}

const char *dw_oi_op_nome(dw_oi_op_tipo t)
{
	static const char *const N[] = {"copia", "rinomina", "cancella", "crea cartella", "salva", "svuota"};
	return (unsigned)t < DW_ARRAY_LEN(N) ? N[t] : "?";
}

const char *dw_oi_esito_nome(dw_oi_esito e)
{
	static const char *const N[] = {"ok", "impossibile", "errore di lettura", "operazione rifiutata", "controllo sbagliato",
	                                "scrittura non riuscita"};
	return (unsigned)e < DW_ARRAY_LEN(N) ? N[e] : "?";
}

const char *dw_oi_uscita_nome(dw_oi_uscita u)
{
	static const char *const N[] = {"riavvio",           "ripristinato",       "annullato", "Dreamware",
	                                "menu, scheda piena", "menu, fermo", "menu, nessuna versione precedente"};
	return (unsigned)u < DW_ARRAY_LEN(N) ? N[u] : "?";
}

/* ------------------------------------------------------------ piccole utilità dei formati */

static bool cifra(char c) { return c >= '0' && c <= '9'; }
static char minuscola(char c) { return c >= 'A' && c <= 'Z' ? (char)(c + 32) : c; }

/* numero decimale senza zeri iniziali, min..max (al massimo 19 cifre) */
static bool numero(const char *s, size_t n, uint64_t min, uint64_t max, uint64_t *out)
{
	if (n == 0 || n > 19 || (n > 1 && s[0] == '0'))
		return false;
	uint64_t v = 0;
	for (size_t i = 0; i < n; i++) {
		if (!cifra(s[i]))
			return false;
		v = v * 10u + (uint64_t)(s[i] - '0');
	}
	if (v < min || v > max)
		return false;
	*out = v;
	return true;
}

static bool hex_leggi(const char *s, size_t n, uint8_t out[DW_SHA256_SIZE])
{
	if (n != 2 * DW_SHA256_SIZE)
		return false;
	for (size_t i = 0; i < n; i++) {
		char c = s[i];
		uint8_t v;
		if (cifra(c))
			v = (uint8_t)(c - '0');
		else if (c >= 'a' && c <= 'f')
			v = (uint8_t)(c - 'a' + 10);
		else
			return false;
		out[i / 2] = (i & 1) ? (uint8_t)(out[i / 2] | v) : (uint8_t)(v << 4);
	}
	return true;
}

/* "maggiore.minore", ognuno 0..99 senza zeri iniziali */
static bool versione_ok(const char *s, size_t n)
{
	const char *p = memchr(s, '.', n);
	uint64_t x;
	if (!p || n > 5)
		return false;
	size_t a = (size_t)(p - s);
	return numero(s, a, 0, 99, &x) && numero(p + 1, n - a - 1, 0, 99, &x);
}

static bool uguale(const char *s, size_t n, const char *lit) { return strlen(lit) == n && memcmp(s, lit, n) == 0; }

static bool uguale_ci(const char *a, size_t la, const char *b, size_t lb)
{
	if (la != lb)
		return false;
	for (size_t i = 0; i < la; i++)
		if (minuscola(a[i]) != minuscola(b[i]))
			return false;
	return true;
}

/* testo che cresce in un buffer fisso */
typedef struct {
	char *b;
	size_t cap, n;
	bool pieno;
} testo;

static void DW_FMT(2, 3) tx(testo *t, const char *fmt, ...)
{
	if (t->pieno)
		return;
	va_list ap;
	va_start(ap, fmt);
	int k = vsnprintf(t->b + t->n, t->cap - t->n, fmt, ap);
	va_end(ap);
	if (k < 0 || (size_t)k >= t->cap - t->n)
		t->pieno = true;
	else
		t->n += (size_t)k;
}

static size_t tx_fine(testo *t)
{
	if (t->pieno) {
		t->b[0] = '\0';
		return 0;
	}
	return t->n;
}

/* Prossima riga "chiave=valore\n": false alla fine o se la riga non è così (*male = true). */
typedef struct {
	const char *t;
	size_t len, pos;
	const char *k, *v;
	size_t kl, vl;
	bool male;
} righe;

static bool riga(righe *r)
{
	if (r->male || r->pos >= r->len)
		return false;
	const char *p = r->t + r->pos;
	const char *fine = memchr(p, '\n', r->len - r->pos);
	const char *u = fine ? memchr(p, '=', (size_t)(fine - p)) : NULL;
	if (!fine || !u || u == p || (size_t)(u - p) > DW_OTA_CHIAVE_NOME_MAX) {
		r->male = true;
		return false;
	}
	for (const char *q = p; q < u; q++)
		if (!((*q >= 'a' && *q <= 'z') || cifra(*q) || *q == '_')) {
			r->male = true;
			return false;
		}
	for (const char *q = u + 1; q < fine; q++)
		if ((unsigned char)*q < 0x20 || *q == 0x7f) { /* anche il CR */
			r->male = true;
			return false;
		}
	r->k = p;
	r->kl = (size_t)(u - p);
	r->v = u + 1;
	r->vl = (size_t)(fine - r->v);
	r->pos += (size_t)(fine - p) + 1;
	return true;
}

static int parola(const char *const *elenco, int n, const char *v, size_t vl)
{
	for (int i = 0; i < n; i++)
		if (uguale(v, vl, elenco[i]))
			return i;
	return -1;
}

/* ------------------------------------------------------------ ordine e regole del giornale */

/* posto di un nome nell'ordine d'installazione (sezione 7) */
static int rango(const char *nome)
{
	static const char *const PRIMA[] = {"certs/", "fonts/", "licenses/"};
	for (int i = 0; i < 3; i++)
		if (strncmp(nome, PRIMA[i], strlen(PRIMA[i])) == 0)
			return i;
	if (strcmp(nome, "otaprova.self") == 0)
		return 4;
	if (strcmp(nome, "eboot.bin") == 0)
		return 5;
	if (strcmp(nome, DW_OI_DWBOOT) == 0)
		return 6;
	if (strcmp(nome, "versione.txt") == 0)
		return 7;
	return 3; /* dwps.skprx */
}

static int confronta_voci(const dw_oi_voce *x, const dw_oi_voce *y)
{
	if (x->app != y->app)
		return x->app == DW_OTA_APP_AGGIORNA ? -1 : 1; /* prima la metà del client */
	int a = rango(x->nome), b = rango(y->nome);
	return a != b ? a - b : strcmp(x->nome, y->nome);
}

void dw_oi_ordina(dw_oi_voce *voci, size_t n)
{
	for (size_t i = 1; i < n; i++) {
		dw_oi_voce v = voci[i];
		size_t j = i;
		while (j > 0 && confronta_voci(&v, &voci[j - 1]) < 0) {
			voci[j] = voci[j - 1];
			j--;
		}
		voci[j] = v;
	}
}

/* due nomi della stessa app che sulla scheda finirebbero sullo stesso file: uguali a parte le maiuscole, o
 * "X" e "X.part" (le copie e il ripiego passano da "X.part") */
static bool si_scontrano(const char *a, const char *b)
{
	size_t la = strlen(a), lb = strlen(b), lp = strlen(DW_OTA_SUFFISSO_PART);
	if (uguale_ci(a, la, b, lb))
		return true;
	if (la > lb) {
		const char *t = a;
		a = b;
		b = t;
		size_t l = la;
		la = lb;
		lb = l;
	}
	return lb == la + lp && uguale_ci(a, la, b, la) && uguale_ci(b + la, lp, DW_OTA_SUFFISSO_PART, lp);
}

static bool versione_valida(const dw_oi_versione *v)
{
	return memchr(v->versione, '\0', sizeof(v->versione)) && versione_ok(v->versione, strlen(v->versione)) &&
	       v->serie >= 1 && v->serie <= DW_OTA_SERIE_MAX && v->formato_dati >= 1 && v->formato_dati <= DW_OTA_SERIE_MAX;
}

static bool giornale_valido(const dw_oi_giornale *g)
{
	if ((unsigned)g->fase >= DW_OI_FASI || (unsigned)g->canale >= DW_OTA_CANALI || (unsigned)g->causa >= DW_OI_CAUSE ||
	    !memchr(g->tag, '\0', sizeof(g->tag)) || !dw_ota_tag_ok(g->tag) || !versione_valida(&g->da) ||
	    !versione_valida(&g->a) || g->a.serie <= g->da.serie || g->riprese > CONTATORE_MAX || g->avvii > CONTATORE_MAX ||
	    g->tentativi_agg > CONTATORE_MAX || g->partite > CONTATORE_MAX || g->n_voci < 1 || g->n_voci > DW_OTA_FILE_MAX)
		return false;
	for (size_t i = 0; i < g->n_voci; i++) {
		const dw_oi_voce *v = &g->voce[i];
		if ((unsigned)v->app >= DW_OTA_APP_N || (unsigned)v->azione > DW_OI_NUOVO ||
		    !memchr(v->nome, '\0', sizeof(v->nome)) || !dw_ota_nome_ammesso(v->app, g->canale, v->nome) || v->byte_n < 1 ||
		    v->byte_n > DW_OTA_FILE_BYTE_MAX || v->byte_v > DW_OTA_FILE_BYTE_MAX)
			return false;
		if (v->azione == DW_OI_SOSTITUISCI && v->byte_v == v->byte_n && memcmp(v->sha_v, v->sha_n, DW_SHA256_SIZE) == 0)
			return false; /* non cambia: vecchio e nuovo non si distinguerebbero */
		for (size_t j = 0; j < i; j++)
			if (g->voce[j].app == v->app && si_scontrano(g->voce[j].nome, v->nome))
				return false;
	}
	return true;
}

/* ------------------------------------------------------------ giornale.txt */

enum {
	G_FORMATO,
	G_FASE,
	G_ID,
	G_CANALE,
	G_TAG,
	G_DA_VERSIONE,
	G_DA_SERIE,
	G_DA_FORMATO,
	G_A_VERSIONE,
	G_A_SERIE,
	G_A_FORMATO,
	G_RIPRESE,
	G_AVVII,
	G_TENTATIVI,
	G_FERMO,
	G_CAUSA,
	G_MOTIVO,
	G_MOSTRATO,
	G_PARTITE,    /* queste due possono mancare: giornale scritto prima della tappa 5 */
	G_PARTITA_OK,
	G_FINE,
	G_FILE, /* l'unica che si ripete */
	G_N
};
static const char *const CHIAVI_G[G_N] = {
	"formato",  "fase",           "id",      "canale", "tag",           "da_versione", "da_serie", "da_formato_dati", "a_versione",
	"a_serie",  "a_formato_dati", "riprese", "avvii",  "tentativi_agg", "fermo",       "causa",    "motivo",          "mostrato",
	"partite",  "partita_ok",     "fine",    "file"};

size_t dw_oi_giornale_testo(const dw_oi_giornale *g, char *out, size_t cap)
{
	if (!out || cap == 0)
		return 0;
	out[0] = '\0';
	if (!g || !giornale_valido(g))
		return 0;
	char id[2 * DW_SHA256_SIZE + 1], h[2 * DW_SHA256_SIZE + 1], mot[DW_OI_MOTIVO_MAX + 1];
	dw_hex_encode(g->id, DW_SHA256_SIZE, id, sizeof(id));
	size_t m = 0;
	for (; m < DW_OI_MOTIVO_MAX && g->motivo[m]; m++) {
		unsigned char c = (unsigned char)g->motivo[m];
		mot[m] = c < 0x20 || c == 0x7f ? '?' : (char)c;
	}
	mot[m] = '\0';
	testo t = {out, cap, 0, false};
	tx(&t, "formato=1\nfase=%s\nid=%s\ncanale=%s\ntag=%s\n", FASI[g->fase], id, CANALI[g->canale], g->tag);
	tx(&t, "da_versione=%s\nda_serie=%u\nda_formato_dati=%u\n", g->da.versione, (unsigned)g->da.serie,
	   (unsigned)g->da.formato_dati);
	tx(&t, "a_versione=%s\na_serie=%u\na_formato_dati=%u\n", g->a.versione, (unsigned)g->a.serie,
	   (unsigned)g->a.formato_dati);
	tx(&t, "riprese=%u\navvii=%u\ntentativi_agg=%u\nfermo=%d\ncausa=%s\nmotivo=%s\nmostrato=%d\n", (unsigned)g->riprese,
	   (unsigned)g->avvii, (unsigned)g->tentativi_agg, g->fermo ? 1 : 0, CAUSE[g->causa], mot, g->mostrato ? 1 : 0);
	tx(&t, "partite=%u\npartita_ok=%d\n", (unsigned)g->partite, g->partita_ok ? 1 : 0);
	for (size_t i = 0; i < g->n_voci; i++) {
		const dw_oi_voce *v = &g->voce[i];
		tx(&t, "file=%s %s %s ", dw_ota_app_nome(v->app), AZIONI[v->azione], v->nome);
		if (v->azione == DW_OI_SOSTITUISCI) {
			dw_hex_encode(v->sha_v, DW_SHA256_SIZE, h, sizeof(h));
			tx(&t, "%u %s ", (unsigned)v->byte_v, h);
		} else {
			tx(&t, "- - ");
		}
		dw_hex_encode(v->sha_n, DW_SHA256_SIZE, h, sizeof(h));
		tx(&t, "%u %s\n", (unsigned)v->byte_n, h);
	}
	tx(&t, "fine=1\n");
	return tx_fine(&t);
}

/* valore di file=: "<app> <azione> <nome> <byte_v> <sha_v> <byte_n> <sha_n>", un solo spazio fra i campi */
static bool voce_leggi(const char *v, size_t vl, dw_oi_voce *o)
{
	const char *campo[7];
	size_t lung[7];
	size_t n = 0, da = 0;
	for (size_t i = 0; i <= vl; i++) {
		if (i < vl && v[i] != ' ')
			continue;
		if (n == 7 || i == da)
			return false;
		campo[n] = v + da;
		lung[n++] = i - da;
		da = i + 1;
	}
	if (n != 7)
		return false;
	memset(o, 0, sizeof(*o));
	if (uguale(campo[0], lung[0], "dreamware"))
		o->app = DW_OTA_APP_DREAMWARE;
	else if (uguale(campo[0], lung[0], "aggiorna"))
		o->app = DW_OTA_APP_AGGIORNA;
	else
		return false;
	int az = parola(AZIONI, 2, campo[1], lung[1]);
	if (az < 0 || lung[2] >= sizeof(o->nome))
		return false;
	o->azione = (dw_oi_azione)az;
	memcpy(o->nome, campo[2], lung[2]);
	o->nome[lung[2]] = '\0';
	uint64_t b = 0;
	if (o->azione == DW_OI_NUOVO) {
		if (!uguale(campo[3], lung[3], "-") || !uguale(campo[4], lung[4], "-"))
			return false;
	} else {
		if (!numero(campo[3], lung[3], 0, DW_OTA_FILE_BYTE_MAX, &b) || !hex_leggi(campo[4], lung[4], o->sha_v))
			return false;
		o->byte_v = (uint32_t)b;
	}
	if (!numero(campo[5], lung[5], 1, DW_OTA_FILE_BYTE_MAX, &b) || !hex_leggi(campo[6], lung[6], o->sha_n))
		return false;
	o->byte_n = (uint32_t)b;
	return true;
}

static bool numero32(const righe *r, uint64_t min, uint64_t max, uint32_t *out)
{
	uint64_t n;
	if (!numero(r->v, r->vl, min, max, &n))
		return false;
	*out = (uint32_t)n;
	return true;
}

static bool versione_leggi(const righe *r, char out[6])
{
	if (!versione_ok(r->v, r->vl))
		return false;
	memcpy(out, r->v, r->vl);
	out[r->vl] = '\0';
	return true;
}

static bool bit_leggi(const righe *r, bool *out)
{
	if (r->vl != 1 || (r->v[0] != '0' && r->v[0] != '1'))
		return false;
	*out = r->v[0] == '1';
	return true;
}

/* causa= : una parola sconosciuta (di una versione successiva) vale "altra" */
static bool causa_leggi(const righe *r, dw_oi_causa *out)
{
	int c = parola(CAUSE, DW_OI_CAUSE, r->v, r->vl);
	if (c < 0)
		for (size_t i = 0; i < r->vl; i++)
			if (!((r->v[i] >= 'a' && r->v[i] <= 'z') || r->v[i] == '_') || r->vl > 24)
				return false;
	*out = c < 0 ? DW_OI_CAUSA_ALTRA : (dw_oi_causa)c;
	return true;
}

bool dw_oi_giornale_leggi(const char *txt, size_t len, dw_oi_giornale *g)
{
	if (!txt || !g || len == 0 || len > DW_OI_GIORNALE_TESTO_MAX || txt[len - 1] != '\n')
		return false;
	memset(g, 0, sizeof(*g));
	bool visto[G_N] = {false};
	righe r = {txt, len, 0, NULL, NULL, 0, 0, false};
	while (riga(&r)) {
		if (visto[G_FINE])
			return false; /* qualcosa dopo fine=1 */
		int k = parola(CHIAVI_G, G_N, r.k, r.kl);
		if (k < 0)
			continue; /* chiave di una versione successiva */
		if (visto[k] && k != G_FILE)
			return false;
		visto[k] = true;
		bool ok = true;
		int p;
		switch (k) {
		case G_FORMATO:
		case G_FINE:
			ok = uguale(r.v, r.vl, "1");
			break;
		case G_FASE:
			p = parola(FASI, DW_OI_FASI, r.v, r.vl);
			ok = p >= 0;
			g->fase = ok ? (dw_oi_fase)p : DW_OI_PREPARATO;
			break;
		case G_ID:
			ok = hex_leggi(r.v, r.vl, g->id);
			break;
		case G_CANALE:
			p = parola(CANALI, DW_OTA_CANALI, r.v, r.vl);
			ok = p >= 0;
			g->canale = ok ? (dw_ota_canale)p : DW_OTA_CANALE_STABILE;
			break;
		case G_TAG:
			ok = r.vl <= DW_OTA_TAG_MAX;
			if (ok)
				memcpy(g->tag, r.v, r.vl);
			break;
		case G_DA_VERSIONE:
			ok = versione_leggi(&r, g->da.versione);
			break;
		case G_DA_SERIE:
			ok = numero32(&r, 1, DW_OTA_SERIE_MAX, &g->da.serie);
			break;
		case G_DA_FORMATO:
			ok = numero32(&r, 1, DW_OTA_SERIE_MAX, &g->da.formato_dati);
			break;
		case G_A_VERSIONE:
			ok = versione_leggi(&r, g->a.versione);
			break;
		case G_A_SERIE:
			ok = numero32(&r, 1, DW_OTA_SERIE_MAX, &g->a.serie);
			break;
		case G_A_FORMATO:
			ok = numero32(&r, 1, DW_OTA_SERIE_MAX, &g->a.formato_dati);
			break;
		case G_RIPRESE:
			ok = numero32(&r, 0, CONTATORE_MAX, &g->riprese);
			break;
		case G_AVVII:
			ok = numero32(&r, 0, CONTATORE_MAX, &g->avvii);
			break;
		case G_TENTATIVI:
			ok = numero32(&r, 0, CONTATORE_MAX, &g->tentativi_agg);
			break;
		case G_FERMO:
			ok = bit_leggi(&r, &g->fermo);
			break;
		case G_CAUSA:
			ok = causa_leggi(&r, &g->causa);
			break;
		case G_MOTIVO: {
			size_t l = r.vl < DW_OI_MOTIVO_MAX ? r.vl : DW_OI_MOTIVO_MAX;
			while (l < r.vl && l > 0 && ((unsigned char)r.v[l] & 0xC0u) == 0x80u)
				l--; /* mai mezzo carattere */
			memcpy(g->motivo, r.v, l);
			break;
		}
		case G_MOSTRATO:
			ok = bit_leggi(&r, &g->mostrato);
			break;
		case G_PARTITE:
			ok = numero32(&r, 0, CONTATORE_MAX, &g->partite);
			break;
		case G_PARTITA_OK:
			ok = bit_leggi(&r, &g->partita_ok);
			break;
		default: /* G_FILE */
			ok = g->n_voci < DW_OTA_FILE_MAX && voce_leggi(r.v, r.vl, &g->voce[g->n_voci]);
			g->n_voci += ok ? 1u : 0u;
			break;
		}
		if (!ok)
			return false;
	}
	if (r.male)
		return false;
	for (int k = 0; k < G_N; k++)
		if (!visto[k] && k != G_PARTITE && k != G_PARTITA_OK)
			return false;
	if (!giornale_valido(g))
		return false;
	dw_oi_ordina(g->voce, g->n_voci);
	return true;
}

/* ------------------------------------------------------------ richiesta.txt */

enum { R_FORMATO, R_MODO, R_CAUSA, R_ID, R_T0A, R_RTC0, R_PID, R_FINE, R_N };
static const char *const CHIAVI_R[R_N] = {"formato", "modo", "causa", "id", "t0a", "rtc0", "pid_client", "fine"};

size_t dw_oi_richiesta_testo(const dw_oi_richiesta *r, char *out, size_t cap)
{
	if (!out || cap == 0)
		return 0;
	out[0] = '\0';
	if (!r || (unsigned)r->modo >= DW_OI_MODI || (unsigned)r->causa >= DW_OI_CAUSE)
		return 0;
	char id[2 * DW_SHA256_SIZE + 1];
	dw_hex_encode(r->id, DW_SHA256_SIZE, id, sizeof(id));
	testo t = {out, cap, 0, false};
	tx(&t, "formato=1\nmodo=%s\ncausa=%s\nid=%s\nt0a=%llu\nrtc0=%llu\npid_client=0x%08x\nfine=1\n", MODI[r->modo],
	   CAUSE[r->causa], id, (unsigned long long)r->t0a, (unsigned long long)r->rtc0, (unsigned)r->pid_client);
	return tx_fine(&t);
}

bool dw_oi_richiesta_leggi(const char *txt, size_t len, dw_oi_richiesta *o)
{
	if (!txt || !o || len == 0 || len > DW_OI_RICHIESTA_TESTO_MAX || txt[len - 1] != '\n')
		return false;
	memset(o, 0, sizeof(*o));
	bool visto[R_N] = {false};
	righe r = {txt, len, 0, NULL, NULL, 0, 0, false};
	while (riga(&r)) {
		if (visto[R_FINE])
			return false;
		int k = parola(CHIAVI_R, R_N, r.k, r.kl);
		if (k < 0)
			continue;
		if (visto[k])
			return false;
		visto[k] = true;
		bool ok = true;
		int p;
		switch (k) {
		case R_FORMATO:
		case R_FINE:
			ok = uguale(r.v, r.vl, "1");
			break;
		case R_MODO:
			p = parola(MODI, DW_OI_MODI, r.v, r.vl);
			ok = p >= 0;
			o->modo = ok ? (dw_oi_modo)p : DW_OI_MODO_MENU;
			break;
		case R_CAUSA:
			ok = causa_leggi(&r, &o->causa);
			break;
		case R_ID:
			ok = hex_leggi(r.v, r.vl, o->id);
			break;
		case R_T0A:
			ok = numero(r.v, r.vl, 0, INT64_MAX, &o->t0a);
			break;
		case R_RTC0:
			ok = numero(r.v, r.vl, 0, INT64_MAX, &o->rtc0);
			break;
		default: { /* R_PID: solo per il registro */
			uint8_t b[4] = {0};
			ok = r.vl == 10 && r.v[0] == '0' && r.v[1] == 'x' && dw_hex_decode(r.v + 2, 8, b, sizeof(b)) == 4;
			o->pid_client = (uint32_t)b[0] << 24 | (uint32_t)b[1] << 16 | (uint32_t)b[2] << 8 | b[3];
			break;
		}
		}
		if (!ok)
			return false;
	}
	if (r.male)
		return false;
	for (int k = 0; k < R_N; k++)
		if (!visto[k])
			return false;
	return true;
}

bool dw_oi_richiesta_fresca(const dw_oi_richiesta *r, uint64_t rtc_adesso)
{
	return r && r->rtc0 <= rtc_adesso && rtc_adesso - r->rtc0 < DW_OI_RICHIESTA_MAX_US;
}

/* ------------------------------------------------------------ letture semplici del giornale */

size_t dw_oi_voci_app(const dw_oi_giornale *g, dw_ota_app app)
{
	size_t n = 0;
	for (size_t i = 0; g && i < g->n_voci; i++)
		n += g->voce[i].app == app ? 1u : 0u;
	return n;
}

uint64_t dw_oi_byte_copie(const dw_oi_giornale *g)
{
	uint64_t b = 0;
	for (size_t i = 0; g && i < g->n_voci; i++)
		b += g->voce[i].azione == DW_OI_SOSTITUISCI ? g->voce[i].byte_v : 0u;
	return b;
}

bool dw_oi_scarico_libero(const dw_oi_giornale *g, bool illeggibile)
{
	return !illeggibile && (!g || g->fase == DW_OI_OK);
}

bool dw_oi_interrotto(const dw_oi_giornale *g)
{
	return g && (g->fase == DW_OI_INSTALLA || g->fase == DW_OI_RIPRISTINO);
}

const dw_oi_voce *dw_oi_cambia(const dw_oi_giornale *g, const char *nome)
{
	for (size_t i = 0; g && i < g->n_voci; i++)
		if (g->voce[i].app == DW_OTA_APP_DREAMWARE && strcmp(g->voce[i].nome, nome) == 0)
			return &g->voce[i];
	return NULL;
}

bool dw_oi_riavvio_dopo_ritorno(const dw_oi_giornale *g)
{
	return dw_oi_cambia(g, DW_OI_DWPS) || dw_oi_cambia(g, DW_OI_DWBOOT);
}

bool dw_oi_plugin_da_provare(const dw_oi_giornale *g)
{
	return dw_oi_riavvio_dopo_ritorno(g) && (g->fase == DW_OI_PROVA || g->fase == DW_OI_OK) && !g->partita_ok;
}

bool dw_oi_dati_nuovi(int letto, const dw_oi_giornale *g, uint32_t formato)
{
	if (letto != 1)
		return letto == 0;
	return g->da.formato_dati >= formato || (g->fase == DW_OI_OK && !dw_oi_plugin_da_provare(g));
}

bool dw_oi_ritorno_perde(const dw_oi_giornale *g)
{
	return g->da.formato_dati < g->a.formato_dati && dw_oi_dati_nuovi(1, g, g->a.formato_dati);
}

/* in PROVA e in OK il client può ancora chiedere il ritorno da solo? */
static bool ritorno_da_solo(const dw_oi_giornale *g) { return !g->fermo && g->riprese < DW_OI_RIPRESE_AVANTI; }

bool dw_oi_plugin_da_vedere(const dw_oi_giornale *g)
{
	return dw_oi_plugin_da_provare(g) && g->fase == DW_OI_PROVA && ritorno_da_solo(g);
}

void dw_oi_dwps_pending_testo(const uint8_t sha[DW_SHA256_SIZE], char out[DW_OI_DWPS_PENDING_TESTO])
{
	memcpy(out, "sha256=", 7);
	dw_hex_encode(sha, DW_SHA256_SIZE, out + 7, DW_OI_DWPS_PENDING_TESTO - 7);
}

bool dw_oi_dwps_pending_di(const char *txt, const uint8_t sha[DW_SHA256_SIZE])
{
	char t[DW_OI_DWPS_PENDING_TESTO];
	dw_oi_dwps_pending_testo(sha, t);
	return txt && strcmp(txt, t) == 0;
}

dw_oi_messaggio dw_oi_messaggio_chiusura(const dw_oi_giornale *g)
{
	if (!g)
		return DW_OI_M_NESSUNO;
	if (g->fase == DW_OI_ANNULLATO) {
		switch (g->causa) {
		case DW_OI_CAUSA_RIFIUTO:
			return DW_OI_M_NON_VALIDO;
		case DW_OI_CAUSA_NON_PARTE:
		case DW_OI_CAUSA_INCOERENTE:
		case DW_OI_CAUSA_CONTROLLO:
			return DW_OI_M_NON_RIUSCITO;
		default:
			return DW_OI_M_INTERROTTO;
		}
	}
	if (g->fase != DW_OI_RIPRISTINATO)
		return DW_OI_M_NESSUNO;
	switch (g->causa) {
	case DW_OI_CAUSA_MANO:
		return DW_OI_M_TORNATO_MANO;
	case DW_OI_CAUSA_CONTROLLO:
	case DW_OI_CAUSA_RIPRESA:
	case DW_OI_CAUSA_INCOERENTE:
		return DW_OI_M_RIMASTO;
	default:
		return DW_OI_M_TORNATO_GUASTO;
	}
}

/* ------------------------------------------------------------ classificazione */

/* tabella 7 con i tre posti leggibili (un posto senza senso, come VECCHIO in scarico/, vale "altro") */
static dw_oi_classe classifica_letti(bool avanti, dw_oi_azione az, dw_oi_posto inst, dw_oi_posto prec, dw_oi_posto scar)
{
	if (az == DW_OI_NUOVO) {
		if (avanti) {
			if (inst == DW_OI_P_NUOVO)
				return DW_OI_C_FATTO;
			return inst == DW_OI_P_ASSENTE && scar == DW_OI_P_NUOVO ? DW_OI_C_DA_FARE : DW_OI_C_INCOERENTE;
		}
		return inst == DW_OI_P_NUOVO ? DW_OI_C_DA_FARE : inst == DW_OI_P_ASSENTE ? DW_OI_C_FATTO : DW_OI_C_RESTA;
	}
	if (inst == (avanti ? DW_OI_P_NUOVO : DW_OI_P_VECCHIO))
		return DW_OI_C_FATTO;
	if (avanti) {
		if (inst == DW_OI_P_VECCHIO && prec != DW_OI_P_VECCHIO)
			return DW_OI_C_COPIA_MANCANTE;
		if (prec != DW_OI_P_VECCHIO || scar != DW_OI_P_NUOVO)
			return DW_OI_C_INCOERENTE;
		return inst == DW_OI_P_VECCHIO ? DW_OI_C_DA_FARE : inst == DW_OI_P_ASSENTE ? DW_OI_C_A_META : DW_OI_C_INCOERENTE;
	}
	if (prec != DW_OI_P_VECCHIO)
		return DW_OI_C_INCOERENTE;
	return inst == DW_OI_P_NUOVO ? DW_OI_C_DA_FARE : inst == DW_OI_P_ASSENTE ? DW_OI_C_A_META : DW_OI_C_INCOERENTE;
}

dw_oi_classe dw_oi_classifica(bool avanti, dw_oi_azione azione, dw_oi_posto inst, dw_oi_posto prec, dw_oi_posto scar)
{
	/* un posto illeggibile si prova con tutto quello che potrebbe contenere: se la classe non cambia, non decide */
	dw_oi_posto *p[3] = {&inst, &prec, &scar};
	for (int i = 0; i < 3; i++) {
		if (*p[i] != DW_OI_P_ILLEGGIBILE)
			continue;
		dw_oi_classe prima = DW_OI_C_SCONOSCIUTO;
		for (int v = DW_OI_P_ASSENTE; v <= DW_OI_P_ALTRO; v++) {
			*p[i] = (dw_oi_posto)v;
			dw_oi_classe c = dw_oi_classifica(avanti, azione, inst, prec, scar);
			if (c == DW_OI_C_SCONOSCIUTO || (v != DW_OI_P_ASSENTE && c != prima))
				return DW_OI_C_SCONOSCIUTO;
			prima = c;
		}
		return prima;
	}
	return classifica_letti(avanti, azione, inst, prec, scar);
}

/* ------------------------------------------------------------ percorsi */

typedef enum { POSTO_INSTALLATO, POSTO_PRECEDENTE, POSTO_SCARICO, POSTO_NUOVA } posto_dove;

/* cartella dell'app in un posto, senza '/' finale */
static bool base(char *out, size_t cap, const dw_oi_cartelle *c, posto_dove dove, dw_ota_app app)
{
	int n;
	if (dove == POSTO_INSTALLATO)
		n = snprintf(out, cap, "%s", c->installata[app]);
	else
		n = snprintf(out, cap, "%s/%s",
		             dove == POSTO_PRECEDENTE ? c->precedente : dove == POSTO_SCARICO ? c->scarico : c->precedente_nuova,
		             dw_ota_app_nome(app));
	return n > 0 && (size_t)n < cap;
}

static bool percorso(char *out, size_t cap, const dw_oi_cartelle *c, posto_dove dove, const dw_oi_voce *v,
                     const char *suffisso)
{
	if (!base(out, cap, c, dove, v->app))
		return false;
	size_t l = strlen(out);
	int n = snprintf(out + l, cap - l, "/%s%s", v->nome, suffisso);
	return n > 0 && (size_t)n < cap - l;
}

/* ------------------------------------------------------------ operazioni */

static int op(dw_oi_fs *fs, dw_oi_op_tipo tipo, const char *da, const char *a, int esito, bool zona)
{
	fs->k++;
	if (fs->dopo_op) {
		dw_oi_op o = {fs->k, zona, tipo, da, a, esito};
		fs->dopo_op(fs->ctx, &o);
	}
	return esito;
}

static int fa_copia(dw_oi_fs *fs, const char *da, const char *a)
{
	return op(fs, DW_OI_OP_COPIA, da, a, fs->copia(fs->ctx, da, a), false);
}

static int fa_rinomina(dw_oi_fs *fs, const char *da, const char *a)
{
	return op(fs, DW_OI_OP_RINOMINA, da, a, fs->rinomina(fs->ctx, da, a), false);
}

/* zona: dopo questa cancellazione, se riesce, segue la rinomina dello stesso file (R5) */
static int fa_cancella(dw_oi_fs *fs, const char *p, bool zona)
{
	int r = fs->cancella(fs->ctx, p);
	return op(fs, DW_OI_OP_CANCELLA, p, NULL, r, zona && r == 0);
}

static int fa_svuota(dw_oi_fs *fs, const char *dir)
{
	uint64_t b;
	if (fs->stat(fs->ctx, dir, &b) == DW_OI_FS_ASSENTE)
		return 0;
	return op(fs, DW_OI_OP_SVUOTA, dir, NULL, fs->svuota(fs->ctx, dir), false);
}

/* la sottocartella del file (o la cartella), se manca */
static int fa_cartella(dw_oi_fs *fs, const char *dir)
{
	uint64_t b;
	if (fs->stat(fs->ctx, dir, &b) == 0)
		return 0;
	return op(fs, DW_OI_OP_MKDIR, dir, NULL, fs->mkdir(fs->ctx, dir), false);
}

static bool assente(dw_oi_fs *fs, const char *p)
{
	uint64_t b;
	return fs->stat(fs->ctx, p, &b) == DW_OI_FS_ASSENTE;
}

bool dw_oi_salva_verificato(dw_oi_fs *fs, const char *p, const void *d, size_t n)
{
	if (!fs || !p || (!d && n))
		return false;
	uint8_t voluta[DW_SHA256_SIZE], letta[DW_SHA256_SIZE];
	uint64_t b = 0;
	if (dw_sha256(d, n, voluta) != DW_OK || op(fs, DW_OI_OP_SALVA, p, NULL, fs->salva(fs->ctx, p, d, n), false) != 0)
		return false;
	return fs->sha(fs->ctx, p, &b, letta) == 0 && b == n && memcmp(voluta, letta, sizeof(letta)) == 0;
}

bool dw_oi_togli_verificato(dw_oi_fs *fs, const char *p)
{
	char tmp[DW_OI_PERCORSO_MAX];
	int l = p ? snprintf(tmp, sizeof(tmp), "%s.tmp", p) : -1;
	if (!fs || l <= 0 || (size_t)l >= sizeof(tmp))
		return false;
	/* prima il .tmp: rimasto da solo verrebbe riletto al posto del file */
	if (!assente(fs, tmp))
		fa_cancella(fs, tmp, false);
	if (!assente(fs, p))
		fa_cancella(fs, p, false);
	return assente(fs, tmp) && assente(fs, p);
}

/* Il testo è l'inizio (anche vuoto) di un giornale in PREPARATO? */
static bool inizio_preparato(const char *t, size_t n)
{
	static const char TESTA[] = "formato=1\nfase=PREPARATO\n";
	size_t l = sizeof(TESTA) - 1;
	return memcmp(t, TESTA, n < l ? n : l) == 0;
}

int dw_oi_giornale_carica(dw_oi_fs *fs, const dw_oi_cartelle *c, dw_oi_giornale *g)
{
	size_t n = 0;
	const bool manca = assente(fs, c->giornale); /* allora leggi dà il .tmp, se c'è */
	int r = fs->leggi(fs->ctx, c->giornale, fs->lavoro->testo, DW_OI_GIORNALE_TESTO_MAX, &n);
	if (r == DW_OI_FS_ASSENTE)
		return 0;
	if (r == 0 && dw_oi_giornale_leggi(fs->lavoro->testo, n, g)) {
		char tmp[DW_OI_PERCORSO_MAX];
		/* corrente mancata fra la cancellazione e la rinomina: si finisce la rinomina, perché il prossimo
		 * salvataggio riscrive il .tmp, che adesso è l'unica copia */
		if (manca && (size_t)snprintf(tmp, sizeof(tmp), "%s.tmp", c->giornale) < sizeof(tmp))
			fa_rinomina(fs, tmp, c->giornale);
		return 1;
	}
	/* Un .tmp a metà senza il file vero c'è solo se la corrente è mancata durante il PRIMO salvataggio, sempre
	 * in PREPARATO: nessun file delle app è stato toccato, il giornale non è mai cominciato. Tutto il resto è un
	 * giornale illeggibile. */
	return r == 0 && manca && inizio_preparato(fs->lavoro->testo, n) ? 0 : -1;
}

bool dw_oi_elenco_carica(dw_oi_fs *fs, const dw_oi_cartelle *c, dw_oi_giornale *g)
{
	size_t n = 0;
	return fs->leggi(fs->ctx, c->elenco, fs->lavoro->testo, DW_OI_GIORNALE_TESTO_MAX, &n) == 0 &&
	       dw_oi_giornale_leggi(fs->lavoro->testo, n, g) && g->fase == DW_OI_PREPARATO;
}

bool dw_oi_giornale_salva(dw_oi_fs *fs, const dw_oi_cartelle *c, const dw_oi_giornale *g)
{
	size_t n = dw_oi_giornale_testo(g, fs->lavoro->testo, sizeof(fs->lavoro->testo));
	return n > 0 && n <= DW_OI_GIORNALE_TESTO_MAX && dw_oi_salva_verificato(fs, c->giornale, fs->lavoro->testo, n);
}

/* La parte del giornale che cambia dopo PREPARATO: si tiene da parte per rimetterla se il salvataggio non riesce. */
typedef struct {
	dw_oi_fase fase;
	uint32_t riprese, avvii, tentativi_agg, partite;
	bool fermo, mostrato, partita_ok;
	dw_oi_causa causa;
	char motivo[DW_OI_MOTIVO_MAX + 1];
} testa;

static testa testa_di(const dw_oi_giornale *g)
{
	testa t = {g->fase,     g->riprese,    g->avvii, g->tentativi_agg, g->partite, g->fermo,
	           g->mostrato, g->partita_ok, g->causa, {0}};
	memcpy(t.motivo, g->motivo, sizeof(t.motivo));
	return t;
}

static void testa_rimetti(dw_oi_giornale *g, const testa *t)
{
	g->fase = t->fase;
	g->riprese = t->riprese;
	g->avvii = t->avvii;
	g->tentativi_agg = t->tentativi_agg;
	g->partite = t->partite;
	g->fermo = t->fermo;
	g->mostrato = t->mostrato;
	g->partita_ok = t->partita_ok;
	g->causa = t->causa;
	memcpy(g->motivo, t->motivo, sizeof(g->motivo));
}

/* salva il giornale cambiato; se non riesce rimette la testa di prima */
static bool salva_o_rimetti(dw_oi_fs *fs, const dw_oi_cartelle *c, dw_oi_giornale *g, const testa *prima)
{
	if (dw_oi_giornale_salva(fs, c, g))
		return true;
	testa_rimetti(g, prima);
	return false;
}

/* Cambio di fase: contatori a zero e fermo tolto (R2: solo qui), salvato e riletto. partite e partita_ok restano: i
 * plugin si provano in partita anche dopo la conferma. */
static bool cambia_fase(dw_oi_fs *fs, const dw_oi_cartelle *c, dw_oi_giornale *g, dw_oi_fase fase, dw_oi_causa causa,
                        const char *motivo)
{
	testa prima = testa_di(g);
	g->fase = fase;
	g->riprese = g->avvii = g->tentativi_agg = 0;
	g->fermo = g->mostrato = false;
	g->causa = causa;
	dw_strlcpy(g->motivo, motivo ? motivo : "", sizeof(g->motivo));
	return salva_o_rimetti(fs, c, g, &prima);
}

static bool metti_fermo(dw_oi_fs *fs, const dw_oi_cartelle *c, dw_oi_giornale *g, const char *motivo)
{
	testa prima = testa_di(g);
	g->fermo = true;
	if (motivo && motivo[0])
		dw_strlcpy(g->motivo, motivo, sizeof(g->motivo));
	return salva_o_rimetti(fs, c, g, &prima);
}

/* ------------------------------------------------------------ motore */

static void rapporto_zero(dw_oi_rapporto *r)
{
	memset(r, 0, sizeof(*r));
	r->voce = -1;
}

/* Cosa c'è in un posto. La dimensione basta per dire che è un altro file: l'impronta si calcola solo se torna. */
static dw_oi_posto guarda(dw_oi_fs *fs, const char *p, const dw_oi_voce *v, bool puo_vecchio, bool puo_nuovo)
{
	uint64_t b = 0;
	int r = fs->stat(fs->ctx, p, &b);
	if (r == DW_OI_FS_ASSENTE)
		return DW_OI_P_ASSENTE;
	if (r != 0)
		return DW_OI_P_ILLEGGIBILE;
	bool vb = puo_vecchio && v->azione == DW_OI_SOSTITUISCI && b == v->byte_v, nb = puo_nuovo && b == v->byte_n;
	if (!vb && !nb)
		return DW_OI_P_ALTRO;
	uint8_t h[DW_SHA256_SIZE];
	uint64_t letti = 0;
	r = fs->sha(fs->ctx, p, &letti, h);
	if (r != 0 || letti != b)
		return r == DW_OI_FS_ASSENTE ? DW_OI_P_ASSENTE : DW_OI_P_ILLEGGIBILE;
	if (nb && memcmp(h, v->sha_n, sizeof(h)) == 0)
		return DW_OI_P_NUOVO;
	return vb && memcmp(h, v->sha_v, sizeof(h)) == 0 ? DW_OI_P_VECCHIO : DW_OI_P_ALTRO;
}

/* I tre posti di una voce e la sua classe. L'installato per ultimo: chi poi lo cancella ha appena ricalcolato la
 * sua impronta (R6). */
static void esamina(dw_oi_fs *fs, const dw_oi_cartelle *c, const dw_oi_voce *v, bool avanti, dw_oi_stato_voce *s)
{
	char p[DW_OI_PERCORSO_MAX];
	s->scar = percorso(p, sizeof(p), c, POSTO_SCARICO, v, "") ? guarda(fs, p, v, false, true) : DW_OI_P_ILLEGGIBILE;
	if (v->azione == DW_OI_NUOVO)
		s->prec = DW_OI_P_ASSENTE; /* non c'era: nessuna copia */
	else
		s->prec = percorso(p, sizeof(p), c, POSTO_PRECEDENTE, v, "") ? guarda(fs, p, v, true, false)
		                                                             : DW_OI_P_ILLEGGIBILE;
	s->inst = percorso(p, sizeof(p), c, POSTO_INSTALLATO, v, "") ? guarda(fs, p, v, true, true) : DW_OI_P_ILLEGGIBILE;
	s->classe = dw_oi_classifica(avanti, v->azione, s->inst, s->prec, s->scar);
}

void dw_oi_giro(dw_oi_fs *fs, const dw_oi_cartelle *c, const dw_oi_giornale *g, dw_ota_app app, bool avanti,
                dw_oi_conto *conto)
{
	memset(conto, 0, sizeof(*conto));
	conto->cattiva = -1;
	for (size_t i = 0; i < g->n_voci; i++) {
		const dw_oi_voce *v = &g->voce[i];
		if (v->app != app)
			continue;
		dw_oi_stato_voce s;
		esamina(fs, c, v, avanti, &s);
		conto->n++;
		conto->classe[s.classe]++;
		bool com_era = v->azione == DW_OI_NUOVO ? s.inst == DW_OI_P_ASSENTE : s.inst == DW_OI_P_VECCHIO;
		conto->vecchi += com_era ? 1u : 0u;
		conto->nuovi += s.inst == DW_OI_P_NUOVO ? 1u : 0u;
		conto->altri += s.inst == DW_OI_P_ALTRO ? 1u : 0u;
		conto->buchi += v->azione == DW_OI_SOSTITUISCI && s.inst == DW_OI_P_ASSENTE ? 1u : 0u;
		if (conto->cattiva < 0 && (s.classe == DW_OI_C_INCOERENTE || s.classe == DW_OI_C_COPIA_MANCANTE ||
		                           s.classe == DW_OI_C_SCONOSCIUTO)) {
			conto->cattiva = (int)i;
			conto->stato_cattiva = s;
		}
	}
}

bool dw_oi_conto_fatto(const dw_oi_conto *c) { return c->classe[DW_OI_C_FATTO] + c->classe[DW_OI_C_RESTA] == c->n; }

bool dw_oi_conto_pulito(const dw_oi_conto *c)
{
	return c->classe[DW_OI_C_INCOERENTE] + c->classe[DW_OI_C_COPIA_MANCANTE] + c->classe[DW_OI_C_SCONOSCIUTO] == 0;
}

bool dw_oi_conto_sconosciuto(const dw_oi_conto *c) { return c->classe[DW_OI_C_SCONOSCIUTO] > 0; }

/* rapporto dalla voce cattiva di un giro a secco */
static void rapporto_conto(dw_oi_rapporto *r, const dw_oi_giornale *g, const dw_oi_conto *k, const char *verso)
{
	if (k->cattiva < 0)
		return;
	const dw_oi_voce *v = &g->voce[k->cattiva];
	r->voce = k->cattiva;
	r->stato = k->stato_cattiva;
	r->esito = dw_oi_conto_sconosciuto(k) ? DW_OI_E_SCONOSCIUTO : DW_OI_E_IMPOSSIBILE;
	motivo_set(r->motivo, sizeof(r->motivo), "%s, %s %.40s: %s (%s, %s, %s)", verso, dw_ota_app_nome(v->app), v->nome,
	           dw_oi_classe_nome(r->stato.classe), dw_oi_posto_nome(r->stato.inst), dw_oi_posto_nome(r->stato.prec),
	           dw_oi_posto_nome(r->stato.scar));
}

/* copia verificata (dimensione e impronta); una copia sbagliata non resta */
static int copia_verificata(dw_oi_fs *fs, const char *da, const char *a, uint32_t byte, const uint8_t sha[DW_SHA256_SIZE])
{
	int r = fa_copia(fs, da, a);
	if (r == 0) {
		uint8_t h[DW_SHA256_SIZE];
		uint64_t b = 0;
		r = fs->sha(fs->ctx, a, &b, h);
		if (r == 0 && (b != byte || memcmp(h, sha, sizeof(h)) != 0))
			r = -1;
	}
	if (r != 0 && !assente(fs, a))
		fa_cancella(fs, a, false);
	return r;
}

/* Una voce già classificata DA_FARE o A_META. *codice: ritorno dell'operazione rifiutata. */
static dw_oi_esito fai(dw_oi_fs *fs, const dw_oi_cartelle *c, const dw_oi_voce *v, bool avanti, dw_oi_classe classe,
                       int *codice)
{
	char inst[DW_OI_PERCORSO_MAX], sorg[DW_OI_PERCORSO_MAX], part[DW_OI_PERCORSO_MAX];
	if (!percorso(inst, sizeof(inst), c, POSTO_INSTALLATO, v, "") ||
	    !percorso(part, sizeof(part), c, POSTO_INSTALLATO, v, DW_OTA_SUFFISSO_PART) ||
	    !percorso(sorg, sizeof(sorg), c, avanti ? POSTO_SCARICO : POSTO_PRECEDENTE, v, ""))
		return DW_OI_E_OPERAZIONE;
	if (!avanti && v->azione == DW_OI_NUOVO) { /* prima non c'era */
		*codice = fa_cancella(fs, inst, false);
		return *codice == 0 ? DW_OI_E_OK : DW_OI_E_OPERAZIONE;
	}
	const char *barra = strchr(v->nome, '/');
	if (barra) {
		char dir[DW_OI_PERCORSO_MAX];
		size_t l = strlen(inst) - strlen(barra);
		memcpy(dir, inst, l);
		dir[l] = '\0';
		*codice = fa_cartella(fs, dir);
		if (*codice != 0)
			return DW_OI_E_OPERAZIONE;
	}
	uint32_t byte = avanti ? v->byte_n : v->byte_v;
	const uint8_t *sha = avanti ? v->sha_n : v->sha_v;
	bool copiato = fs->usa_copia;
	if (copiato) { /* ripiego già noto: la copia è pronta prima di cancellare */
		*codice = copia_verificata(fs, sorg, part, byte, sha);
		if (*codice != 0)
			return DW_OI_E_OPERAZIONE;
	}
	if (classe == DW_OI_C_DA_FARE && v->azione == DW_OI_SOSTITUISCI) {
		*codice = fa_cancella(fs, inst, true);
		if (*codice != 0)
			return DW_OI_E_OPERAZIONE;
	}
	if (!copiato) {
		*codice = fa_rinomina(fs, sorg, inst);
		if (*codice == 0)
			return DW_OI_E_OK;
		/* rinomina fra cartelle rifiutata: da qui si copia, in un nome a parte della stessa cartella (una copia
		 * interrotta non deve mai sembrare il file installato) */
		fs->usa_copia = true;
		int r = copia_verificata(fs, sorg, part, byte, sha);
		if (r != 0)
			return DW_OI_E_OPERAZIONE;
	}
	*codice = fa_rinomina(fs, part, inst);
	return *codice == 0 ? DW_OI_E_OK : DW_OI_E_OPERAZIONE;
}

/* Copie "X.part" del ripiego rimaste da un giro interrotto: di solito non ce ne sono (solo una stat per voce). */
static void part_via(dw_oi_fs *fs, const dw_oi_cartelle *c, const dw_oi_giornale *g, dw_ota_app app)
{
	for (size_t i = 0; i < g->n_voci; i++) {
		char part[DW_OI_PERCORSO_MAX];
		if (g->voce[i].app == app && percorso(part, sizeof(part), c, POSTO_INSTALLATO, &g->voce[i], DW_OTA_SUFFISSO_PART) &&
		    !assente(fs, part))
			fa_cancella(fs, part, false);
	}
}

dw_oi_esito dw_oi_applica(dw_oi_fs *fs, const dw_oi_cartelle *c, const dw_oi_giornale *g, dw_ota_app app, bool avanti,
                          dw_oi_rapporto *r)
{
	dw_oi_rapporto qui;
	if (!r)
		r = &qui;
	rapporto_zero(r);
	unsigned n = (unsigned)dw_oi_voci_app(g, app), fatte = 0;
	for (size_t j = 0; j < g->n_voci; j++) {
		size_t i = avanti ? j : g->n_voci - 1 - j;
		const dw_oi_voce *v = &g->voce[i];
		if (v->app != app)
			continue;
		dw_oi_stato_voce s;
		esamina(fs, c, v, avanti, &s);
		fatte++;
		if (fs->su_voce)
			fs->su_voce(fs->ctx, fatte, n, v, &s, avanti);
		dw_oi_esito e = DW_OI_E_OK;
		if (s.classe == DW_OI_C_DA_FARE || s.classe == DW_OI_C_A_META)
			e = fai(fs, c, v, avanti, s.classe, &r->codice);
		else if (s.classe != DW_OI_C_FATTO && s.classe != DW_OI_C_RESTA)
			e = s.classe == DW_OI_C_SCONOSCIUTO ? DW_OI_E_SCONOSCIUTO : DW_OI_E_IMPOSSIBILE;
		if (e != DW_OI_E_OK) {
			r->esito = e;
			r->voce = (int)i;
			r->stato = s;
			if (e == DW_OI_E_OPERAZIONE)
				motivo_set(r->motivo, sizeof(r->motivo), "%s %.48s: operazione rifiutata (0x%08x)", dw_ota_app_nome(app),
				           v->nome, (unsigned)r->codice);
			else
				motivo_set(r->motivo, sizeof(r->motivo), "%s %.48s: %s (%s, %s, %s)", dw_ota_app_nome(app), v->nome,
				           dw_oi_classe_nome(s.classe), dw_oi_posto_nome(s.inst), dw_oi_posto_nome(s.prec),
				           dw_oi_posto_nome(s.scar));
			return e;
		}
	}
	part_via(fs, c, g, app);
	return DW_OI_E_OK;
}

/* versione.txt dell'app: 0 = letto in *v, DW_OI_FS_ASSENTE, o errore (-1 anche se non è valido) */
static int versione_installata(dw_oi_fs *fs, const dw_oi_cartelle *c, dw_ota_app app, dw_ota_versione_txt *v)
{
	char p[DW_OI_PERCORSO_MAX], t[1024], mot[8];
	size_t n = 0;
	int l = snprintf(p, sizeof(p), "%s/versione.txt", c->installata[app]);
	if (l <= 0 || (size_t)l >= sizeof(p))
		return -1;
	int r = fs->leggi(fs->ctx, p, t, sizeof(t), &n);
	if (r != 0)
		return r;
	return dw_ota_versione_analizza(t, n, v, mot, sizeof(mot)) ? 0 : 2; /* 2: letto, ma non è un versione.txt */
}

static bool versione_uguale(const dw_ota_versione_txt *t, const dw_oi_versione *v)
{
	return t->serie == v->serie && t->formato_dati == v->formato_dati && strcmp(t->versione, v->versione) == 0;
}

dw_oi_esito dw_oi_controllo(dw_oi_fs *fs, const dw_oi_cartelle *c, const dw_oi_giornale *g, dw_ota_app app,
                            bool avanti, dw_oi_rapporto *r)
{
	dw_oi_rapporto qui;
	if (!r)
		r = &qui;
	rapporto_zero(r);
	for (size_t i = 0; i < g->n_voci; i++) {
		const dw_oi_voce *v = &g->voce[i];
		if (v->app != app)
			continue;
		dw_oi_stato_voce s;
		esamina(fs, c, v, avanti, &s);
		bool ok = s.classe == DW_OI_C_FATTO || s.classe == DW_OI_C_RESTA;
		bool letto = s.classe != DW_OI_C_SCONOSCIUTO;
		if (avanti && ok && v->azione == DW_OI_SOSTITUISCI) { /* anche la copia per tornare indietro */
			ok = s.prec == DW_OI_P_VECCHIO;
			letto = s.prec != DW_OI_P_ILLEGGIBILE;
		}
		if (!ok) {
			r->esito = letto ? DW_OI_E_CONTROLLO : DW_OI_E_SCONOSCIUTO;
			r->voce = (int)i;
			r->stato = s;
			motivo_set(r->motivo, sizeof(r->motivo), "controllo finale, %s %.40s: installato %s, copia %s",
			           dw_ota_app_nome(app), v->nome, dw_oi_posto_nome(s.inst), dw_oi_posto_nome(s.prec));
			return r->esito;
		}
	}
	if (!avanti && app == DW_OTA_APP_AGGIORNA)
		return DW_OI_E_OK; /* la DRMW00002 di prima può avere un'altra versione */
	dw_ota_versione_txt t;
	int l = versione_installata(fs, c, app, &t);
	if (l != 0 || !versione_uguale(&t, avanti ? &g->a : &g->da)) {
		r->esito = l < 0 ? DW_OI_E_SCONOSCIUTO : DW_OI_E_CONTROLLO;
		r->codice = l < 0 ? l : 0;
		motivo_set(r->motivo, sizeof(r->motivo), "controllo finale, %s versione.txt: %s", dw_ota_app_nome(app),
		           l < 0 ? "non letto" : l != 0 ? "manca o non valido" : "un'altra versione");
	}
	return r->esito;
}

unsigned dw_oi_passi(dw_oi_fs *fs, const dw_oi_cartelle *c, const dw_oi_giornale *g, dw_ota_app app, bool avanti,
                     unsigned k0, dw_oi_passo_fn fn, void *ctx)
{
	unsigned n = 0;
	char viste[3][16];
	int n_viste = 0;
	for (size_t j = 0; j < g->n_voci; j++) {
		const dw_oi_voce *v = &g->voce[avanti ? j : g->n_voci - 1 - j];
		if (v->app != app)
			continue;
		char inst[DW_OI_PERCORSO_MAX], sorg[DW_OI_PERCORSO_MAX];
		if (!percorso(inst, sizeof(inst), c, POSTO_INSTALLATO, v, "") ||
		    !percorso(sorg, sizeof(sorg), c, avanti ? POSTO_SCARICO : POSTO_PRECEDENTE, v, ""))
			continue;
		const char *barra = strchr(v->nome, '/');
		if (avanti && barra && (size_t)(barra - v->nome) < sizeof(viste[0])) { /* sottocartella che manca */
			char sotto[16], dir[DW_OI_PERCORSO_MAX];
			memcpy(sotto, v->nome, (size_t)(barra - v->nome));
			sotto[barra - v->nome] = '\0';
			bool gia = false;
			for (int k = 0; k < n_viste; k++)
				gia = gia || strcmp(viste[k], sotto) == 0;
			size_t l = strlen(inst) - strlen(barra);
			memcpy(dir, inst, l);
			dir[l] = '\0';
			if (!gia && n_viste < 3) {
				memcpy(viste[n_viste++], sotto, sizeof(sotto));
				if (assente(fs, dir)) {
					dw_oi_op o = {k0 + ++n, false, DW_OI_OP_MKDIR, dir, NULL, 0};
					if (fn)
						fn(ctx, &o);
				}
			}
		}
		if (v->azione == DW_OI_SOSTITUISCI || !avanti) {
			dw_oi_op o = {k0 + ++n, v->azione == DW_OI_SOSTITUISCI, DW_OI_OP_CANCELLA, inst, NULL, 0};
			if (fn)
				fn(ctx, &o);
		}
		if (v->azione == DW_OI_SOSTITUISCI || avanti) {
			dw_oi_op o = {k0 + ++n, false, DW_OI_OP_RINOMINA, sorg, inst, 0};
			if (fn)
				fn(ctx, &o);
		}
	}
	return n;
}

/* ------------------------------------------------------------ preparazione */

dw_oi_piano_esito dw_oi_piano(dw_oi_fs *fs, const dw_oi_cartelle *c, const dw_ota_manifesto *m,
                              const uint8_t id[DW_SHA256_SIZE], const dw_ota_pronto *pronto, const dw_oi_versione *da,
                              dw_oi_giornale *g, char *motivo, size_t cap)
{
	memset(g, 0, sizeof(*g));
	if (motivo && cap)
		motivo[0] = '\0';
	if (memcmp(pronto->manifesto, id, DW_SHA256_SIZE) != 0 || pronto->serie != m->serie || pronto->canale != m->canale ||
	    strcmp(pronto->tag, m->tag) != 0) {
		motivo_set(motivo, cap, "pronto.txt non è di questo manifesto");
		return DW_OI_PIANO_CAMBIATA;
	}
	if (!dw_ota_formato_ok(m->formato_dati, da->formato_dati)) {
		motivo_set(motivo, cap, "formato dei dati %u, più basso di quello installato (%u)", (unsigned)m->formato_dati,
		           (unsigned)da->formato_dati);
		return DW_OI_PIANO_NON_AMMESSO;
	}
	if (dw_ota_scontro_part(m, NULL, NULL)) {
		motivo_set(motivo, cap, "due file del manifesto si scontrano (X e X%s)", DW_OTA_SUFFISSO_PART);
		return DW_OI_PIANO_NON_AMMESSO;
	}
	dw_ota_versione_txt ver;
	int rv = versione_installata(fs, c, DW_OTA_APP_DREAMWARE, &ver);
	if (rv < 0) {
		motivo_set(motivo, cap, "versione.txt di Dreamware non letto (0x%08x)", (unsigned)rv);
		return DW_OI_PIANO_ERRORE;
	}
	if (rv != 0 || !versione_uguale(&ver, da)) {
		motivo_set(motivo, cap, "versione.txt di Dreamware non dice %s (serie %u)", da->versione, (unsigned)da->serie);
		return DW_OI_PIANO_NON_AMMESSO;
	}
	g->fase = DW_OI_PREPARATO;
	memcpy(g->id, id, DW_SHA256_SIZE);
	g->canale = m->canale;
	dw_strlcpy(g->tag, m->tag, sizeof(g->tag));
	g->da = *da;
	dw_strlcpy(g->a.versione, m->versione, sizeof(g->a.versione));
	g->a.serie = m->serie;
	g->a.formato_dati = m->formato_dati;
	unsigned gia = 0; /* file di scarico/ già installati uguali */
	for (size_t i = 0; i < m->n_file; i++) {
		const dw_ota_file *f = &m->file[i];
		dw_oi_voce v;
		memset(&v, 0, sizeof(v));
		v.app = f->app;
		v.azione = DW_OI_NUOVO;
		dw_strlcpy(v.nome, f->nome, sizeof(v.nome));
		v.byte_n = f->byte;
		memcpy(v.sha_n, f->sha256, DW_SHA256_SIZE);
		char p[DW_OI_PERCORSO_MAX];
		dw_oi_posto scar = percorso(p, sizeof(p), c, POSTO_SCARICO, &v, "") ? guarda(fs, p, &v, false, true)
		                                                                     : DW_OI_P_ILLEGGIBILE;
		if (scar == DW_OI_P_ALTRO) {
			motivo_set(motivo, cap, "scarico, %s %.48s: dimensione o impronta sbagliata", dw_ota_app_nome(f->app), f->nome);
			return DW_OI_PIANO_ROVINATO;
		}
		dw_oi_posto inst = percorso(p, sizeof(p), c, POSTO_INSTALLATO, &v, "") ? guarda(fs, p, &v, false, true)
		                                                                        : DW_OI_P_ILLEGGIBILE;
		if (scar == DW_OI_P_ILLEGGIBILE || inst == DW_OI_P_ILLEGGIBILE) {
			motivo_set(motivo, cap, "%s %.48s: errore di lettura", dw_ota_app_nome(f->app), f->nome);
			return DW_OI_PIANO_ERRORE;
		}
		if (scar == DW_OI_P_ASSENTE) {
			if (inst == DW_OI_P_NUOVO)
				continue; /* non cambia */
			motivo_set(motivo, cap, "cartella cambiata: %s %.48s cambia ma non è in scarico/", dw_ota_app_nome(f->app),
			           f->nome);
			return DW_OI_PIANO_CAMBIATA;
		}
		if (inst == DW_OI_P_NUOVO) { /* già installato dopo lo scaricamento (VPK): niente da cambiare, scarico/ si
			                          * svuota comunque alla fine. Rifiutare non servirebbe: un altro scaricamento tiene i
			                          * file già arrivati */
			gia++;
			continue;
		}
		if (inst == DW_OI_P_ALTRO) {
			uint64_t b = 0;
			int r = fs->sha(fs->ctx, p, &b, v.sha_v);
			if (r != 0 || b > DW_OTA_FILE_BYTE_MAX) {
				motivo_set(motivo, cap, "%s %.48s: installato non letto", dw_ota_app_nome(f->app), f->nome);
				return DW_OI_PIANO_ERRORE;
			}
			v.azione = DW_OI_SOSTITUISCI;
			v.byte_v = (uint32_t)b;
		}
		g->voce[g->n_voci++] = v;
	}
	/* pronto.txt conta anche i file già installati se è di prima del VPK, non li conta se è stato riscritto dopo */
	if (pronto->file < g->n_voci || pronto->file > g->n_voci + gia) {
		motivo_set(motivo, cap, "cartella cambiata: %u file da installare (%u già installati), pronto.txt ne dice %u",
		           (unsigned)g->n_voci, gia, (unsigned)pronto->file);
		return DW_OI_PIANO_CAMBIATA;
	}
	dw_oi_ordina(g->voce, g->n_voci);
	if (!giornale_valido(g)) {
		motivo_set(motivo, cap, "niente da installare o elenco non valido");
		return DW_OI_PIANO_NON_AMMESSO;
	}
	return DW_OI_PIANO_OK;
}

/* cartelle di precedente/ (o precedente.nuova/) che servono alle voci "sostituisci" */
static int cartelle_copie(dw_oi_fs *fs, const dw_oi_cartelle *c, const dw_oi_giornale *g, posto_dove dove)
{
	int r = fa_cartella(fs, dove == POSTO_PRECEDENTE ? c->precedente : c->precedente_nuova);
	for (size_t i = 0; i < g->n_voci && r == 0; i++) {
		const dw_oi_voce *v = &g->voce[i];
		char d[DW_OI_PERCORSO_MAX];
		if (v->azione != DW_OI_SOSTITUISCI)
			continue;
		if (!base(d, sizeof(d), c, dove, v->app))
			return -1;
		r = fa_cartella(fs, d);
		const char *barra = strchr(v->nome, '/');
		if (r == 0 && barra) {
			size_t l = strlen(d);
			int k = snprintf(d + l, sizeof(d) - l, "/%.*s", (int)(barra - v->nome), v->nome);
			if (k <= 0 || (size_t)k >= sizeof(d) - l)
				return -1;
			r = fa_cartella(fs, d);
		}
	}
	return r;
}

/* Svuota precedente/ (o precedente.nuova/) per le copie di questo giornale. Un file estraneo (.DS_Store e simili, li
 * lascia un computer collegato via USB) non si toglie e tiene la cartella: va bene lo stesso, purché non sia rimasto
 * niente al posto di un file che serve. */
static int svuota_copie(dw_oi_fs *fs, const dw_oi_cartelle *c, const dw_oi_giornale *g, posto_dove dove)
{
	int r = fa_svuota(fs, dove == POSTO_PRECEDENTE ? c->precedente : c->precedente_nuova);
	if (r == 0)
		return 0;
	if (!assente(fs, dove == POSTO_PRECEDENTE ? c->elenco : c->elenco_nuovo))
		return r;
	for (size_t i = 0; i < g->n_voci; i++) {
		char p[DW_OI_PERCORSO_MAX];
		const dw_oi_voce *v = &g->voce[i];
		if (v->azione == DW_OI_SOSTITUISCI && (!percorso(p, sizeof(p), c, dove, v, "") || !assente(fs, p)))
			return r;
	}
	return 0;
}

static dw_oi_esito prepara_errore(dw_oi_rapporto *r, dw_oi_esito e, int voce, int codice, const char *cosa)
{
	r->esito = e;
	r->voce = voce;
	r->codice = codice;
	motivo_set(r->motivo, sizeof(r->motivo), "preparazione: %s (0x%08x)", cosa, (unsigned)codice);
	return e;
}

dw_oi_esito dw_oi_prepara_precedente(dw_oi_fs *fs, const dw_oi_cartelle *c, dw_oi_giornale *g, dw_oi_rapporto *r)
{
	dw_oi_rapporto qui;
	if (!r)
		r = &qui;
	rapporto_zero(r);
	g->fase = DW_OI_PREPARATO;
	int e = svuota_copie(fs, c, g, POSTO_NUOVA); /* resti di una preparazione interrotta */
	if (e == 0)
		e = cartelle_copie(fs, c, g, POSTO_NUOVA);
	if (e != 0)
		return prepara_errore(r, DW_OI_E_OPERAZIONE, -1, e, "precedente.nuova/ non preparata");
	for (size_t i = 0; i < g->n_voci; i++) {
		const dw_oi_voce *v = &g->voce[i];
		char da[DW_OI_PERCORSO_MAX], part[DW_OI_PERCORSO_MAX], a[DW_OI_PERCORSO_MAX];
		if (v->azione != DW_OI_SOSTITUISCI)
			continue;
		if (!percorso(da, sizeof(da), c, POSTO_INSTALLATO, v, "") ||
		    !percorso(part, sizeof(part), c, POSTO_NUOVA, v, DW_OTA_SUFFISSO_PART) ||
		    !percorso(a, sizeof(a), c, POSTO_NUOVA, v, ""))
			return prepara_errore(r, DW_OI_E_OPERAZIONE, (int)i, -1, "percorso troppo lungo");
		e = copia_verificata(fs, da, part, v->byte_v, v->sha_v);
		if (e == 0)
			e = fa_rinomina(fs, part, a);
		if (e != 0)
			return prepara_errore(r, DW_OI_E_OPERAZIONE, (int)i, e, "copia della versione di adesso non riuscita");
	}
	size_t n = dw_oi_giornale_testo(g, fs->lavoro->testo, sizeof(fs->lavoro->testo));
	if (n == 0 || !dw_oi_salva_verificato(fs, c->elenco_nuovo, fs->lavoro->testo, n))
		return prepara_errore(r, DW_OI_E_SCRITTURA, -1, 0, "elenco.txt non salvato");
	/* solo adesso se ne va la versione di prima (prima il suo giornale: senza, all'avvio si pulisce tutto) */
	if (!dw_oi_togli_verificato(fs, c->giornale))
		return prepara_errore(r, DW_OI_E_SCRITTURA, -1, 0, "giornale di prima non tolto");
	e = svuota_copie(fs, c, g, POSTO_PRECEDENTE);
	if (e == 0)
		e = cartelle_copie(fs, c, g, POSTO_PRECEDENTE);
	if (e != 0)
		return prepara_errore(r, DW_OI_E_OPERAZIONE, -1, e, "precedente/ non preparata");
	for (size_t i = 0; i < g->n_voci; i++) {
		const dw_oi_voce *v = &g->voce[i];
		char da[DW_OI_PERCORSO_MAX], a[DW_OI_PERCORSO_MAX];
		if (v->azione != DW_OI_SOSTITUISCI)
			continue;
		if (!percorso(da, sizeof(da), c, POSTO_NUOVA, v, "") || !percorso(a, sizeof(a), c, POSTO_PRECEDENTE, v, ""))
			return prepara_errore(r, DW_OI_E_OPERAZIONE, (int)i, -1, "percorso troppo lungo");
		e = fa_rinomina(fs, da, a);
		if (e != 0)
			return prepara_errore(r, DW_OI_E_OPERAZIONE, (int)i, e, "copia non spostata in precedente/");
	}
	e = fa_rinomina(fs, c->elenco_nuovo, c->elenco);
	if (e != 0)
		return prepara_errore(r, DW_OI_E_OPERAZIONE, -1, e, "elenco.txt non spostato");
	fa_svuota(fs, c->precedente_nuova); /* restano solo cartelle vuote */
	return DW_OI_E_OK;
}

dw_oi_prepara_esito dw_oi_prepara(dw_oi_fs *fs, const dw_oi_cartelle *c, dw_oi_giornale *g, dw_oi_rapporto *r)
{
	dw_oi_rapporto qui;
	if (!r)
		r = &qui;
	bool pronte = dw_oi_prepara_precedente(fs, c, g, r) == DW_OI_E_OK;
	if (!pronte || !dw_oi_giornale_salva(fs, c, g)) {
		if (pronte)
			prepara_errore(r, DW_OI_E_SCRITTURA, -1, 0, "giornale non salvato");
		fa_svuota(fs, c->precedente_nuova);
		/* se il giornale OK di prima c'è ancora, con lui resta anche la sua versione precedente. Altrimenti via un
		 * PREPARATO salvato a metà, poi le copie (se non riesce ci pensa il prossimo avvio) */
		int l = dw_oi_giornale_carica(fs, c, g);
		if ((l == 0 || (l == 1 && g->fase == DW_OI_PREPARATO)) && dw_oi_togli_verificato(fs, c->giornale))
			fa_svuota(fs, c->precedente);
		return DW_OI_PREP_NIENTE;
	}
	dw_oi_esito e = dw_oi_applica(fs, c, g, DW_OTA_APP_AGGIORNA, true, r);
	if (e == DW_OI_E_OK)
		e = dw_oi_controllo(fs, c, g, DW_OTA_APP_AGGIORNA, true, r);
	if (e == DW_OI_E_OK)
		return DW_OI_PREP_PRONTO;
	/* DRMW00002 nuova non installata: torna quella di prima. Se il giornale non si salva resta PREPARATO, e
	 * all'avvio diventa ANNULLATO. Non è un rifiuto: può essere un errore passeggero della scheda, e la versione si può
	 * riprovare */
	if (!cambia_fase(fs, c, g, DW_OI_ANNULLATO, DW_OI_CAUSA_INTERROTTO, r->motivo))
		return DW_OI_PREP_DA_CHIUDERE;
	dw_oi_client_avvio_in in;
	memset(&in, 0, sizeof(in));
	in.serie = g->da.serie;
	dw_oi_client_esito ce;
	memset(&ce, 0, sizeof(ce));
	dw_oi_client_chiudi(fs, c, &in, g, &ce);
	return ce.seguito == DW_OI_CL_NIENTE && !ce.piena && ce.messaggio != DW_OI_M_REINSTALLA ? DW_OI_PREP_ANNULLATO
	                                                                                       : DW_OI_PREP_DA_CHIUDERE;
}

/* ------------------------------------------------------------ client */

/* Un plugin nuovo ha bloccato la PSVITA: il caricamento di dwps non è mai tornato, troppe partite non sono mai tornate al
 * menu, o con il dwboot nuovo troppe accensioni non sono arrivate in fondo. */
static bool plugin_guasto(const dw_oi_giornale *g, const char *dwps_pending, bool dwboot_fermo)
{
	const dw_oi_voce *ps = dw_oi_cambia(g, DW_OI_DWPS);
	return dw_oi_plugin_da_provare(g) &&
	       (g->partite >= DW_OI_PARTITE_MAX || (dwboot_fermo && g->fase == DW_OI_PROVA && dw_oi_cambia(g, DW_OI_DWBOOT)) ||
	        (ps && dw_oi_dwps_pending_di(dwps_pending, ps->sha_n)));
}

dw_oi_avvio dw_oi_decidi_avvio(const dw_oi_giornale *g, bool illeggibile, bool elenco, uint32_t serie, bool l,
                               bool in_prova, bool richiesta_rimasta, const char *dwps_pending, bool dwboot_fermo)
{
	dw_oi_avvio d;
	memset(&d, 0, sizeof(d));
	d.azione = DW_OI_A_NIENTE;
	d.modo = DW_OI_MODO_MENU;
	if (l)
		return d;
	if (illeggibile) {
		d.azione = DW_OI_A_ILLEGGIBILE;
		d.finestra = elenco;
		return d;
	}
	if (!g) {
		d.azione = DW_OI_A_PULISCI;
		return d;
	}
	bool da = serie == g->da.serie, a = serie == g->a.serie, torna;
	switch (g->fase) {
	case DW_OI_INSTALLA:
	case DW_OI_RIPRISTINO:
		torna = da || a; /* Dreamware misto: può girare l'eboot.bin vecchio o quello nuovo */
		break;
	case DW_OI_PROVA:
	case DW_OI_OK:
		torna = a;
		break;
	default:
		torna = da;
		break;
	}
	if (!torna) {
		d.azione = DW_OI_A_SCARTA;
		return d;
	}
	if (plugin_guasto(g, dwps_pending, dwboot_fermo)) {
		if (ritorno_da_solo(g)) {
			d.azione = DW_OI_A_PASSA;
			d.riprese = g->riprese + 1;
			d.modo = DW_OI_MODO_RIPRISTINA;
			d.causa = DW_OI_CAUSA_PLUGIN;
			return d;
		}
		d.tieni_plugin = true; /* e poi la riga della fase, come sempre */
	}
	/* Troppi avvii mai confermati: può essere un plugin che blocca nel menu, e dopo la conferma non lo conterebbe più
	 * nessuno */
	if (g->fase == DW_OI_PROVA && g->avvii >= DW_OI_AVVII_MAX && dw_oi_plugin_da_provare(g) && !ritorno_da_solo(g))
		d.tieni_plugin = true;
	switch (g->fase) {
	case DW_OI_PREPARATO:
		d.azione = DW_OI_A_ANNULLA;
		d.causa = richiesta_rimasta ? DW_OI_CAUSA_NON_PARTE : DW_OI_CAUSA_INTERROTTO;
		break;
	case DW_OI_INSTALLA:
		if (g->fermo || g->riprese > DW_OI_RIPRESE_AVANTI) {
			d.azione = g->fermo ? DW_OI_A_FINESTRA : DW_OI_A_FERMA;
			d.finestra = true;
			break;
		}
		d.azione = DW_OI_A_PASSA;
		d.riprese = g->riprese + 1;
		d.modo = g->riprese < DW_OI_RIPRESE_AVANTI ? DW_OI_MODO_INSTALLA : DW_OI_MODO_RIPRISTINA;
		d.causa = g->riprese < DW_OI_RIPRESE_AVANTI ? DW_OI_CAUSA_NESSUNA : DW_OI_CAUSA_RIPRESA;
		break;
	case DW_OI_RIPRISTINO:
		if (g->fermo || g->riprese >= DW_OI_RIPRESE_RIPRISTINO) {
			d.azione = g->fermo ? DW_OI_A_FINESTRA : DW_OI_A_FERMA;
			d.finestra = true;
			break;
		}
		d.azione = DW_OI_A_PASSA;
		d.riprese = g->riprese + 1;
		d.modo = DW_OI_MODO_INSTALLA; /* DRMW00002 segue il giornale, all'indietro */
		break;
	case DW_OI_PROVA:
		if (!in_prova) {
			d.azione = DW_OI_A_CONFERMA;
		} else if (g->avvii >= DW_OI_AVVII_MAX && g->riprese < DW_OI_RIPRESE_AVANTI) {
			d.azione = DW_OI_A_PASSA;
			d.riprese = g->riprese + 1;
			d.modo = DW_OI_MODO_RIPRISTINA;
			d.causa = DW_OI_CAUSA_AVVII;
		} else {
			d.azione = DW_OI_A_PROVA;
			d.avvii = g->avvii < CONTATORE_MAX ? g->avvii + 1 : g->avvii;
		}
		break;
	case DW_OI_OK:
		d.azione = in_prova ? DW_OI_A_TOGLI_IN_PROVA : DW_OI_A_NIENTE;
		break;
	default: /* RIPRISTINATO, ANNULLATO */
		d.azione = DW_OI_A_CHIUDI;
		break;
	}
	return d;
}

static void client_piena(dw_oi_client_esito *e)
{
	e->piena = true;
	e->messaggio = DW_OI_M_PIENA;
	e->versione[0] = '\0';
}

/* Un file di DRMW00002 che l'aggiornamento ha consumato manca da scarico/: pronto.txt non è più vero. */
static bool scarico_incompleto(dw_oi_fs *fs, const dw_oi_cartelle *c, const dw_oi_giornale *g)
{
	for (size_t i = 0; i < g->n_voci; i++) {
		char p[DW_OI_PERCORSO_MAX];
		if (percorso(p, sizeof(p), c, POSTO_SCARICO, &g->voce[i], "") && assente(fs, p))
			return true;
	}
	return false;
}

/* Via scarico/, prima pronto.txt: una cartella a metà non deve mai sembrare pronta. */
static void scarico_via(dw_oi_fs *fs, const dw_oi_cartelle *c)
{
	dw_oi_togli_verificato(fs, c->pronto);
	fa_svuota(fs, c->scarico);
}

/* scarico/manifest.txt è ancora quello di questo giornale? (no: è già uno scaricamento più nuovo) */
static bool scarico_di_questo(dw_oi_fs *fs, const dw_oi_cartelle *c, const dw_oi_giornale *g)
{
	char p[DW_OI_PERCORSO_MAX];
	uint8_t h[DW_SHA256_SIZE];
	uint64_t b;
	int l = snprintf(p, sizeof(p), "%s/" DW_OTA_NOME_MANIFESTO, c->scarico);
	return l > 0 && (size_t)l < sizeof(p) && fs->sha(fs->ctx, p, &b, h) == 0 && memcmp(h, g->id, sizeof(h)) == 0;
}

/* Giornale che si chiude: la versione nuova è tornata indietro? Non con "interrotto", che non dice niente di lei. */
static bool tornata_indietro(const dw_oi_giornale *g)
{
	return g->fase == DW_OI_RIPRISTINATO ||
	       (g->fase == DW_OI_ANNULLATO && (g->causa == DW_OI_CAUSA_RIFIUTO || g->causa == DW_OI_CAUSA_NON_PARTE ||
	                                       g->causa == DW_OI_CAUSA_INCOERENTE));
}

/* Metà aggiorna intera e pulizia. scarta: giornale da buttare (serie che non torna, o tutto reinstallato a mano). */
static void chiudi(dw_oi_fs *fs, const dw_oi_cartelle *c, const dw_oi_client_avvio_in *in, dw_oi_giornale *g,
                   dw_oi_client_esito *e, bool scarta)
{
	e->seguito = DW_OI_CL_NIENTE;
	dw_oi_conto k;
	dw_oi_giro(fs, c, g, DW_OTA_APP_AGGIORNA, false, &k);
	/* un file che non è né N né N+1: il motore non ne lascia mai (il ripiego copia in X.part), quindi DRMW00002 è
	 * stata reinstallata a mano e non si tocca. In uno scarto anche una DRMW00002 tutta N+1 va bene com'è */
	bool lavoro = !dw_oi_conto_fatto(&k) && k.altri == 0 && !(scarta && k.nuovi == k.n);
	/* "Reinstalla Dreamware Update" già chiesto (fermo=1) e adesso è tutta N+1: l'utente ha messo il VPK
	 * dell'ultima uscita, oppure non è mai stata toccata. È intera e con Dreamware N va d'accordo: si tiene e il
	 * giornale si chiude, altrimenti resterebbe aperto per sempre e con lui anche lo scaricamento (R8) */
	const bool accettata = lavoro && g->fermo && k.nuovi == k.n;
	if (lavoro && !accettata) {
		rapporto_conto(&e->rapporto, g, &k, "ritorno");
		/* dopo 2 tentativi falliti fermo è già 1 (qui sotto); se invece sono stati interrotti (corrente, crash) ne
		 * resta uno in più */
		if (g->fermo || g->tentativi_agg > DW_OI_TENTATIVI_AGG) {
			if (!g->fermo)
				metti_fermo(fs, c, g, e->rapporto.motivo);
			e->messaggio = DW_OI_M_REINSTALLA;
			return;
		}
		if (in && in->aggiorna_chiusa && !in->aggiorna_chiusa(in->ctx)) {
			e->seguito = DW_OI_CL_DA_CHIUDERE;
			return;
		}
		testa prima = testa_di(g);
		g->tentativi_agg++;
		if (!salva_o_rimetti(fs, c, g, &prima)) {
			client_piena(e);
			return;
		}
		if (dw_oi_conto_pulito(&k)) {
			if (dw_oi_applica(fs, c, g, DW_OTA_APP_AGGIORNA, false, &e->rapporto) == DW_OI_E_OK)
				dw_oi_controllo(fs, c, g, DW_OTA_APP_AGGIORNA, false, &e->rapporto);
		}
		if (e->rapporto.esito != DW_OI_E_OK) {
			if (g->tentativi_agg >= DW_OI_TENTATIVI_AGG) {
				metti_fermo(fs, c, g, e->rapporto.motivo);
				e->messaggio = DW_OI_M_REINSTALLA;
			} else {
				e->seguito = DW_OI_CL_DA_CHIUDERE;
			}
			return;
		}
	}
	if (accettata && g->causa == DW_OI_CAUSA_NON_PARTE) {
		e->messaggio = DW_OI_M_REINSTALLA; /* la N+1 non partiva: se è ancora quella, va detto un'altra volta */
	} else if (!scarta) {
		e->messaggio = dw_oi_messaggio_chiusura(g);
		dw_strlcpy(e->versione, g->da.versione, sizeof(e->versione));
	}
	if (!scarta && tornata_indietro(g)) { /* dopo uno scarto decide il VPK messo a mano */
		e->tornata = g->a.serie;
		dw_strlcpy(e->tornata_versione, g->a.versione, sizeof(e->tornata_versione));
		e->tornata_mano = g->causa == DW_OI_CAUSA_MANO;
	}
	/* pulizia, il giornale per ultimo: se si interrompe si ricomincia da qui. Un file estraneo in una cartella non
	 * deve tenere aperto il giornale: le cartelle si svuotano per quanto si può */
	part_via(fs, c, g, DW_OTA_APP_AGGIORNA);
	dw_oi_togli_verificato(fs, c->in_prova);
	if (scarta || g->fase == DW_OI_RIPRISTINATO) {
		scarico_via(fs, c);
	} else if (g->causa == DW_OI_CAUSA_RIFIUTO || scarico_incompleto(fs, c, g)) {
		dw_oi_togli_verificato(fs, c->pronto); /* il prossimo scaricamento riprende i file che mancano */
	}
	fa_svuota(fs, c->precedente);
	fa_svuota(fs, c->precedente_nuova);
	dw_oi_togli_verificato(fs, c->giornale);
}

void dw_oi_client_chiudi(dw_oi_fs *fs, const dw_oi_cartelle *c, const dw_oi_client_avvio_in *in, dw_oi_giornale *g,
                         dw_oi_client_esito *e)
{
	bool finito = g->fase == DW_OI_RIPRISTINATO || g->fase == DW_OI_ANNULLATO;
	rapporto_zero(&e->rapporto);
	e->messaggio = DW_OI_M_NESSUNO;
	e->versione[0] = '\0';
	e->tornata = 0;
	e->tornata_versione[0] = '\0';
	e->tornata_mano = false;
	e->piena = false;
	/* le altre fasi arrivano qui solo da uno scarto rimandato */
	chiudi(fs, c, in, g, e, !finito || (in && in->serie != g->da.serie));
}

/* Il giornale (o l'elenco, che può anche mancare) si legge dalla scheda ma non si riconosce: non è un errore di
 * lettura */
static bool testo_ignoto(dw_oi_fs *fs, const char *p, bool elenco, dw_oi_giornale *g)
{
	size_t n = 0;
	uint64_t b = 0;
	if (fs->stat(fs->ctx, p, &b) == 0 && b > DW_OI_GIORNALE_TESTO_MAX)
		return true; /* più lungo di qualunque giornale: leggi darebbe un errore */
	int r = fs->leggi(fs->ctx, p, fs->lavoro->testo, DW_OI_GIORNALE_TESTO_MAX, &n);
	if (r != 0)
		return r == DW_OI_FS_ASSENTE && elenco;
	return !dw_oi_giornale_leggi(fs->lavoro->testo, n, g) || (elenco && g->fase != DW_OI_PREPARATO);
}

bool dw_oi_client_scartabile(dw_oi_fs *fs, const dw_oi_cartelle *c, uint32_t serie, dw_oi_giornale *g)
{
	if (!testo_ignoto(fs, c->giornale, false, g) || !testo_ignoto(fs, c->elenco, true, g))
		return false;
	for (int a = 0; a < DW_OTA_APP_N; a++) {
		dw_ota_versione_txt v;
		if (versione_installata(fs, c, (dw_ota_app)a, &v) != 0 || v.serie != serie)
			return false;
	}
	return true;
}

bool dw_oi_client_scarta_illeggibile(dw_oi_fs *fs, const dw_oi_cartelle *c, uint32_t serie, dw_oi_giornale *g)
{
	if (!dw_oi_client_scartabile(fs, c, serie, g))
		return false;
	/* come chiudi(): il giornale per ultimo, se si interrompe la finestra torna */
	dw_oi_togli_verificato(fs, c->in_prova);
	scarico_via(fs, c);
	fa_svuota(fs, c->precedente);
	fa_svuota(fs, c->precedente_nuova);
	return dw_oi_togli_verificato(fs, c->giornale);
}

/* fermo=1 in INSTALLA o RIPRISTINO, ma nel frattempo l'utente ha rimesso a posto tutto a mano (VPK): il giornale
 * non serve più e la finestra non deve tornare a ogni avvio. Vale se le due app sono intere e uguali (tutte N, o
 * tutte N+1 senza più la possibilità di tornare indietro), o se l'eboot.bin di Dreamware è un altro. */
static bool rimesso_a_mano(dw_oi_fs *fs, const dw_oi_cartelle *c, const dw_oi_giornale *g)
{
	dw_oi_conto dw, ag;
	dw_oi_giro(fs, c, g, DW_OTA_APP_DREAMWARE, false, &dw);
	dw_oi_giro(fs, c, g, DW_OTA_APP_AGGIORNA, false, &ag);
	if (dw.vecchi == dw.n && ag.vecchi == ag.n) {
		if (ag.n > 0)
			return true;
		/* senza voci "aggiorna" può anche essere "fermata prima del primo file", e allora resta la finestra: lo dice
		 * il giro in avanti, ancora tutto da fare se nessun file è uscito da scarico/ */
		dw_oi_conto av;
		dw_oi_giro(fs, c, g, DW_OTA_APP_DREAMWARE, true, &av);
		return !dw_oi_conto_pulito(&av) && !dw_oi_conto_sconosciuto(&av);
	}
	if (dw.nuovi == dw.n && ag.nuovi == ag.n)
		return !dw_oi_conto_pulito(&dw) && !dw_oi_conto_sconosciuto(&dw);
	for (size_t i = 0; i < g->n_voci; i++) {
		const dw_oi_voce *v = &g->voce[i];
		dw_oi_stato_voce s;
		if (v->app != DW_OTA_APP_DREAMWARE || strcmp(v->nome, "eboot.bin") != 0)
			continue;
		esamina(fs, c, v, false, &s);
		return s.inst == DW_OI_P_ALTRO;
	}
	return false;
}

/* Un plugin nuovo non va e indietro non si può: dwps non si carica più, e nessuno chiede più il ritorno. In
 * quest'ordine: con partita_ok=1 salvato prima di dwps.pending, una corrente che manca lì in mezzo lascerebbe un dwps
 * che blocca ogni partita per sempre. */
static bool tieni_plugin(dw_oi_fs *fs, const dw_oi_cartelle *c, const dw_oi_client_avvio_in *in, dw_oi_giornale *g)
{
	const dw_oi_voce *ps = dw_oi_cambia(g, DW_OI_DWPS);
	if (ps) {
		char t[DW_OI_DWPS_PENDING_TESTO];
		dw_oi_dwps_pending_testo(ps->sha_n, t);
		if (!in->dwps_salta || !in->dwps_salta(in->ctx, t))
			return false;
	}
	const dw_oi_conti k = {g->avvii, g->partite, true};
	return dw_oi_client_conti(fs, c, g, &k);
}

void dw_oi_client_avvio(dw_oi_fs *fs, const dw_oi_cartelle *c, const dw_oi_client_avvio_in *in, dw_oi_giornale *g,
                        dw_oi_client_esito *e)
{
	memset(e, 0, sizeof(*e));
	rapporto_zero(&e->rapporto);
	e->giornale = dw_oi_giornale_carica(fs, c, g);
	if (e->giornale == 1)
		e->fase_prima = g->fase;
	bool in_prova = !assente(fs, c->in_prova);
	bool elenco = e->giornale < 0 && !in->l && dw_oi_elenco_carica(fs, c, g);
	dw_oi_avvio d = dw_oi_decidi_avvio(e->giornale == 1 ? g : NULL, e->giornale < 0, elenco, in->serie, in->l, in_prova,
	                                   in->richiesta_rimasta, in->dwps_pending, in->dwboot_fermo);
	e->azione = d.azione;
	e->finestra = d.finestra;
	if (d.tieni_plugin && !tieni_plugin(fs, c, in, g))
		client_piena(e);
	testa prima;
	memset(&prima, 0, sizeof(prima));
	if (e->giornale == 1)
		prima = testa_di(g);
	switch (d.azione) {
	case DW_OI_A_ILLEGGIBILE: /* niente di automatico; senza elenco la sola uscita è che lo butti l'utente */
		e->scartabile = !d.finestra && dw_oi_client_scartabile(fs, c, in->serie, g);
		break;
	case DW_OI_A_PULISCI:
		dw_oi_togli_verificato(fs, c->giornale); /* un .tmp a metà (dw_oi_giornale_carica) */
		fa_svuota(fs, c->precedente_nuova);
		fa_svuota(fs, c->precedente);
		if (in_prova && !in->tieni_in_prova)
			dw_oi_togli_verificato(fs, c->in_prova);
		break;
	case DW_OI_A_FINESTRA:
		if (rimesso_a_mano(fs, c, g)) {
			e->azione = DW_OI_A_SCARTA;
			e->finestra = false;
			chiudi(fs, c, in, g, e, true);
		}
		break;
	case DW_OI_A_FERMA:
		if (!metti_fermo(fs, c, g, "riprese automatiche finite"))
			client_piena(e);
		break;
	case DW_OI_A_ANNULLA:
		if (!cambia_fase(fs, c, g, DW_OI_ANNULLATO, d.causa,
		                 d.causa == DW_OI_CAUSA_NON_PARTE ? "Dreamware Aggiornamento non ha letto la richiesta"
		                                                  : "preparazione interrotta")) {
			client_piena(e);
			break;
		}
		chiudi(fs, c, in, g, e, false);
		break;
	case DW_OI_A_PASSA:
		g->riprese = d.riprese;
		if (!salva_o_rimetti(fs, c, g, &prima)) {
			client_piena(e); /* R1: senza il contatore salvato nessun passaggio */
			if (g->fase == DW_OI_PROVA)
				e->seguito = DW_OI_CL_PROVA; /* questo avvio funziona: può ancora confermare, come in A_PROVA */
			break;
		}
		e->seguito = DW_OI_CL_PASSA;
		e->modo = d.modo;
		e->causa = d.causa;
		break;
	case DW_OI_A_PROVA:
		g->avvii = d.avvii;
		if (!salva_o_rimetti(fs, c, g, &prima))
			client_piena(e);
		e->seguito = DW_OI_CL_PROVA;
		break;
	case DW_OI_A_CONFERMA: {
		/* fermo=1 qui vuol dire che un ritorno chiesto (3 avvii, dwboot o l'utente) era impossibile e DRMW00002 ha
		 * tolto il segno: la versione si tiene perché indietro non si può, ma va detto */
		const bool senza_ritorno = g->fermo;
		if (senza_ritorno)
			memcpy(e->rapporto.motivo, g->motivo, sizeof(e->rapporto.motivo)); /* per il registro */
		/* dwps non messo da parte (e->piena): la conferma azzererebbe gli avvii che lo chiedono */
		if (e->piena || !dw_oi_client_conferma(fs, c, g)) {
			client_piena(e);
			e->seguito = DW_OI_CL_PROVA; /* si riprova nel menu */
		} else if (senza_ritorno) {
			e->messaggio = DW_OI_M_SENZA_RITORNO;
		}
		break;
	}
	case DW_OI_A_TOGLI_IN_PROVA:
		dw_oi_togli_verificato(fs, c->in_prova);
		break;
	case DW_OI_A_CHIUDI:
		chiudi(fs, c, in, g, e, false);
		break;
	case DW_OI_A_SCARTA:
		chiudi(fs, c, in, g, e, true);
		break;
	default:
		break;
	}
	if (e->giornale == 1 && e->fase_prima == DW_OI_OK && e->azione != DW_OI_A_SCARTA && !in->l) {
		fa_svuota(fs, c->precedente_nuova); /* copie di una preparazione interrotta prima del giornale nuovo */
		if (scarico_di_questo(fs, c, g))    /* conferma interrotta dopo "OK", prima della pulizia */
			scarico_via(fs, c);
	}
	e->plugin_da_provare = e->giornale == 1 && e->azione != DW_OI_A_SCARTA && dw_oi_plugin_da_provare(g);
}

bool dw_oi_client_conferma(dw_oi_fs *fs, const dw_oi_cartelle *c, dw_oi_giornale *g)
{
	if (g->fase != DW_OI_PROVA)
		return g->fase == DW_OI_OK;
	if (!dw_oi_togli_verificato(fs, c->in_prova) || !cambia_fase(fs, c, g, DW_OI_OK, DW_OI_CAUSA_NESSUNA, ""))
		return false;
	scarico_via(fs, c);
	return true;
}

bool dw_oi_client_mostrato(dw_oi_fs *fs, const dw_oi_cartelle *c, dw_oi_giornale *g)
{
	if (g->fase != DW_OI_PROVA || g->mostrato)
		return true;
	testa prima = testa_di(g);
	g->mostrato = true;
	return salva_o_rimetti(fs, c, g, &prima);
}

bool dw_oi_client_conti(dw_oi_fs *fs, const dw_oi_cartelle *c, dw_oi_giornale *g, const dw_oi_conti *conti)
{
	dw_oi_conti k = *conti;
	if (k.partite > CONTATORE_MAX)
		k.partite = CONTATORE_MAX; /* oltre il giornale non sarebbe più valido */
	if ((g->fase != DW_OI_PROVA && g->fase != DW_OI_OK) ||
	    (g->avvii == k.avvii && g->partite == k.partite && g->partita_ok == k.partita_ok))
		return true;
	testa prima = testa_di(g);
	g->avvii = k.avvii;
	g->partite = k.partite;
	g->partita_ok = k.partita_ok;
	return salva_o_rimetti(fs, c, g, &prima);
}

/* ------------------------------------------------------------ Dreamware Aggiornamento */

dw_oi_aggiorna_azione dw_oi_decidi_aggiorna(const dw_oi_giornale *g, bool illeggibile, bool elenco, dw_oi_da richiesta,
                                            bool l)
{
	if (l || richiesta == DW_OI_R_NESSUNA || richiesta == DW_OI_R_MENU)
		return DW_OI_G_MENU;
	if (!g) {
		if (richiesta == DW_OI_R_INSTALLA)
			return DW_OI_G_RIFIUTA;
		return illeggibile && elenco ? DW_OI_G_INDIETRO_ELENCO : DW_OI_G_SOLO_SEGNI;
	}
	switch (g->fase) {
	case DW_OI_PREPARATO:
		return richiesta == DW_OI_R_INSTALLA ? DW_OI_G_AVANTI : DW_OI_G_SOLO_SEGNI;
	case DW_OI_INSTALLA:
		return richiesta == DW_OI_R_INSTALLA ? DW_OI_G_AVANTI : DW_OI_G_INDIETRO;
	case DW_OI_RIPRISTINO:
		return DW_OI_G_INDIETRO;
	case DW_OI_PROVA:
		return richiesta == DW_OI_R_INSTALLA ? DW_OI_G_RIFIUTA : DW_OI_G_INDIETRO;
	case DW_OI_OK: /* dwboot con una versione confermata: solo il segno, niente ritorno indietro */
		return richiesta == DW_OI_R_INSTALLA     ? DW_OI_G_RIFIUTA
		       : richiesta == DW_OI_R_RIPRISTINA ? DW_OI_G_INDIETRO
		                                         : DW_OI_G_SOLO_SEGNI;
	default: /* RIPRISTINATO, ANNULLATO: Dreamware è già tutto N */
		return richiesta == DW_OI_R_INSTALLA ? DW_OI_G_RIFIUTA : DW_OI_G_SOLO_SEGNI;
	}
}

bool dw_oi_giornale_coerente(const dw_oi_giornale *g, const dw_ota_manifesto *m, char *motivo, size_t cap)
{
	if (motivo && cap)
		motivo[0] = '\0';
	if (g->canale != m->canale || strcmp(g->tag, m->tag) != 0 || g->a.serie != m->serie ||
	    strcmp(g->a.versione, m->versione) != 0 || g->a.formato_dati != m->formato_dati) {
		motivo_set(motivo, cap, "giornale e manifesto dicono versioni diverse");
		return false;
	}
	if (!dw_ota_formato_ok(g->a.formato_dati, g->da.formato_dati)) {
		motivo_set(motivo, cap, "formato dei dati %u, più basso di quello installato (%u)", (unsigned)g->a.formato_dati,
		           (unsigned)g->da.formato_dati);
		return false;
	}
	for (size_t i = 0; i < g->n_voci; i++) {
		const dw_oi_voce *v = &g->voce[i];
		const dw_ota_file *f = dw_ota_manifesto_file(m, v->app, v->nome);
		if (!f || f->byte != v->byte_n || memcmp(f->sha256, v->sha_n, DW_SHA256_SIZE) != 0) {
			motivo_set(motivo, cap, "%s %.48s: diverso dal manifesto", dw_ota_app_nome(v->app), v->nome);
			return false;
		}
	}
	return true;
}

/* conta solo che ci sia (dwboot), il testo è per il registro */
bool dw_oi_in_prova_salva(dw_oi_fs *fs, const dw_oi_cartelle *c, const dw_oi_giornale *g)
{
	char t[64];
	int n = snprintf(t, sizeof(t), "serie=%u\nversione=%s\nda=%u\n", (unsigned)g->a.serie, g->a.versione,
	                 (unsigned)g->da.serie);
	return n > 0 && (size_t)n < sizeof(t) && dw_oi_salva_verificato(fs, c->in_prova, t, (size_t)n);
}

/* Niente toccato: si riapre Dreamware, se il suo eboot.bin c'è. */
static dw_oi_uscita riapri(dw_oi_fs *fs, const dw_oi_cartelle *c)
{
	char p[DW_OI_PERCORSO_MAX];
	int l = snprintf(p, sizeof(p), "%s/eboot.bin", c->installata[DW_OTA_APP_DREAMWARE]);
	return l > 0 && (size_t)l < sizeof(p) && assente(fs, p) ? DW_OI_U_MENU_FERMO : DW_OI_U_DREAMWARE;
}

dw_oi_uscita dw_oi_solo_segni(dw_oi_fs *fs, const dw_oi_cartelle *c, dw_oi_giornale *g)
{
	if (!dw_oi_togli_verificato(fs, c->in_prova))
		return DW_OI_U_MENU_PIENA;
	if (g && g->fase == DW_OI_PREPARATO)
		return cambia_fase(fs, c, g, DW_OI_ANNULLATO, DW_OI_CAUSA_INTERROTTO, "ritorno chiesto prima dell'installazione")
		           ? DW_OI_U_ANNULLATO
		           : DW_OI_U_MENU_PIENA;
	return riapri(fs, c);
}

bool dw_oi_ferma(dw_oi_fs *fs, const dw_oi_cartelle *c, dw_oi_giornale *g)
{
	if (!dw_oi_interrotto(g) || g->fermo)
		return true;
	return metti_fermo(fs, c, g, "Dreamware aperto dal menu di emergenza");
}

/* Il ritorno indietro; motivo: perché (NULL se lo chiede l'utente, dwboot o il client), finisce nel giornale. */
static dw_oi_uscita indietro(dw_oi_fs *fs, const dw_oi_cartelle *c, dw_oi_giornale *g, dw_oi_causa causa, bool a_mano,
                             const char *motivo, dw_oi_rapporto *r)
{
	rapporto_zero(r);
	if (g->fase == DW_OI_RIPRISTINATO || g->fase == DW_OI_ANNULLATO)
		return dw_oi_solo_segni(fs, c, g);
	/* 2. prima di toccare: tutte le copie ci sono? */
	dw_oi_conto k;
	dw_oi_giro(fs, c, g, DW_OTA_APP_DREAMWARE, false, &k);
	if (!dw_oi_conto_pulito(&k)) {
		rapporto_conto(r, g, &k, "ritorno");
		if (dw_oi_conto_sconosciuto(&k))
			return riapri(fs, c);
		/* impossibile: senza versione.in_prova dwboot smette di chiederlo */
		if (g->fase == DW_OI_PREPARATO) {
			g->fase = DW_OI_RIPRISTINO; /* dall'elenco: la fase vera non si legge */
			g->causa = causa;
		}
		if (!dw_oi_togli_verificato(fs, c->in_prova) || !metti_fermo(fs, c, g, r->motivo))
			return DW_OI_U_MENU_PIENA;
		return DW_OI_U_MENU_NESSUNA;
	}
	/* 3. giornale (la fase non cambia in una ripresa: contatori e causa restano) */
	if (g->fase != DW_OI_RIPRISTINO) {
		if (!cambia_fase(fs, c, g, DW_OI_RIPRISTINO, causa, motivo))
			return DW_OI_U_MENU_PIENA;
	} else if (a_mano && g->fermo) {
		testa prima = testa_di(g);
		g->fermo = false;
		if (!salva_o_rimetti(fs, c, g, &prima))
			return DW_OI_U_MENU_PIENA;
	}
	/* 4. e 5. */
	dw_oi_esito e = dw_oi_applica(fs, c, g, DW_OTA_APP_DREAMWARE, false, r);
	if (e == DW_OI_E_OK)
		e = dw_oi_controllo(fs, c, g, DW_OTA_APP_DREAMWARE, false, r);
	if (e == DW_OI_E_SCONOSCIUTO)
		return riapri(fs, c);
	if (e != DW_OI_E_OK)
		return metti_fermo(fs, c, g, r->motivo) ? DW_OI_U_MENU_FERMO : DW_OI_U_MENU_PIENA;
	/* 6. il motivo resta nel giornale fino alla chiusura del client */
	char mot[DW_OI_MOTIVO_MAX + 1];
	memcpy(mot, g->motivo, sizeof(mot));
	memcpy(r->motivo, g->motivo, sizeof(r->motivo));
	if (!dw_oi_togli_verificato(fs, c->in_prova) || !cambia_fase(fs, c, g, DW_OI_RIPRISTINATO, g->causa, mot))
		return DW_OI_U_MENU_PIENA;
	return DW_OI_U_RIPRISTINATO;
}

dw_oi_uscita dw_oi_indietro(dw_oi_fs *fs, const dw_oi_cartelle *c, dw_oi_giornale *g, dw_oi_causa causa, bool a_mano,
                            dw_oi_rapporto *r)
{
	dw_oi_rapporto qui;
	return indietro(fs, c, g, causa, a_mano, NULL, r ? r : &qui);
}

dw_oi_uscita dw_oi_avanti(dw_oi_fs *fs, const dw_oi_cartelle *c, dw_oi_giornale *g, const dw_oi_verificato *v,
                          bool a_mano, dw_oi_rapporto *r)
{
	dw_oi_rapporto qui;
	if (!r)
		r = &qui;
	rapporto_zero(r);
	if (g->fase != DW_OI_PREPARATO && g->fase != DW_OI_INSTALLA)
		return riapri(fs, c);
	const bool prep = g->fase == DW_OI_PREPARATO;
	/* a) - d): controlli, tutti in sola lettura */
	dw_oi_conto k;
	dw_oi_causa causa = DW_OI_CAUSA_INCOERENTE;
	bool si = true, boh = false;
	dw_oi_giro(fs, c, g, DW_OTA_APP_AGGIORNA, true, &k);
	if (!dw_oi_conto_fatto(&k)) { /* questa app non è la N+1 intera */
		si = false;
		boh = dw_oi_conto_sconosciuto(&k);
		r->esito = boh ? DW_OI_E_SCONOSCIUTO : DW_OI_E_IMPOSSIBILE;
		motivo_set(r->motivo, sizeof(r->motivo), "Dreamware Aggiornamento non è quello nuovo (%u file su %u)",
		           k.classe[DW_OI_C_FATTO], k.n);
	}
	if (si && v->stato != DW_OI_V_OK) {
		si = false;
		boh = v->stato == DW_OI_V_ILLEGGIBILE;
		causa = v->causa != DW_OI_CAUSA_NESSUNA ? v->causa : DW_OI_CAUSA_RIFIUTO;
		r->esito = boh ? DW_OI_E_SCONOSCIUTO : DW_OI_E_IMPOSSIBILE;
		motivo_set(r->motivo, sizeof(r->motivo), "%s", v->motivo);
	}
	if (si && prep) {
		dw_ota_versione_txt t;
		int l = versione_installata(fs, c, DW_OTA_APP_DREAMWARE, &t);
		if (l != 0 || t.serie != g->da.serie) {
			si = false;
			boh = l < 0;
			r->esito = boh ? DW_OI_E_SCONOSCIUTO : DW_OI_E_IMPOSSIBILE;
			motivo_set(r->motivo, sizeof(r->motivo), "versione.txt di Dreamware non dice la serie %u", (unsigned)g->da.serie);
		}
	}
	if (si) {
		dw_oi_giro(fs, c, g, DW_OTA_APP_DREAMWARE, true, &k);
		if (!dw_oi_conto_pulito(&k)) {
			si = false;
			boh = dw_oi_conto_sconosciuto(&k);
			rapporto_conto(r, g, &k, "avanti");
		}
	}
	/* e) */
	if (boh)
		return riapri(fs, c);
	if (!si && prep)
		return cambia_fase(fs, c, g, DW_OI_ANNULLATO, causa, r->motivo) ? DW_OI_U_ANNULLATO : DW_OI_U_MENU_PIENA;
	char mot[DW_OI_MOTIVO_MAX + 1];
	memcpy(mot, r->motivo, sizeof(mot));
	if (!si)
		return indietro(fs, c, g, DW_OI_CAUSA_CONTROLLO, a_mano, mot, r);
	/* f) il segno prima della prima rinomina. In INSTALLA c'è già; se manca (tolto da un ritorno impossibile) si
	 * rimette: in PROVA senza segno l'avvio dopo la prenderebbe per già confermata */
	if ((prep || assente(fs, c->in_prova)) && !dw_oi_in_prova_salva(fs, c, g)) {
		if (prep)
			dw_oi_togli_verificato(fs, c->in_prova);
		return DW_OI_U_MENU_PIENA;
	}
	if (prep && !cambia_fase(fs, c, g, DW_OI_INSTALLA, DW_OI_CAUSA_NESSUNA, "")) {
		dw_oi_togli_verificato(fs, c->in_prova);
		return DW_OI_U_MENU_PIENA;
	}
	if (g->fermo && a_mano) {
		testa prima = testa_di(g);
		g->fermo = false;
		if (!salva_o_rimetti(fs, c, g, &prima))
			return DW_OI_U_MENU_PIENA;
	}
	/* g) e h) */
	dw_oi_esito e = dw_oi_applica(fs, c, g, DW_OTA_APP_DREAMWARE, true, r);
	if (e == DW_OI_E_OK)
		e = dw_oi_controllo(fs, c, g, DW_OTA_APP_DREAMWARE, true, r);
	if (e == DW_OI_E_SCONOSCIUTO)
		return riapri(fs, c);
	if (e != DW_OI_E_OK) {
		memcpy(mot, r->motivo, sizeof(mot));
		return indietro(fs, c, g, DW_OI_CAUSA_CONTROLLO, a_mano, mot, r);
	}
	/* i) */
	return cambia_fase(fs, c, g, DW_OI_PROVA, DW_OI_CAUSA_NESSUNA, "") ? DW_OI_U_RIAVVIA : DW_OI_U_MENU_PIENA;
}

bool dw_oi_precedente(dw_oi_fs *fs, const dw_oi_cartelle *c, const dw_oi_giornale *g, bool da_elenco, char *out,
                      size_t cap)
{
	if (out && cap)
		out[0] = '\0';
	if (!g || !(da_elenco || g->fase == DW_OI_INSTALLA || g->fase == DW_OI_PROVA || g->fase == DW_OI_OK ||
	            g->fase == DW_OI_RIPRISTINO))
		return false;
	/* a metà di un'installazione o di un ritorno alcune copie sono già tornate al loro posto e versione.txt può
	 * mancare; il giro a secco prima del ritorno decide davvero */
	const bool meta = da_elenco || dw_oi_interrotto(g);
	for (size_t i = 0; i < g->n_voci; i++) {
		const dw_oi_voce *v = &g->voce[i];
		char p[DW_OI_PERCORSO_MAX];
		uint64_t b = 0;
		if (v->app != DW_OTA_APP_DREAMWARE || v->azione != DW_OI_SOSTITUISCI)
			continue;
		bool ok = percorso(p, sizeof(p), c, POSTO_PRECEDENTE, v, "") && fs->stat(fs->ctx, p, &b) == 0 && b == v->byte_v;
		if (!ok && meta)
			ok = percorso(p, sizeof(p), c, POSTO_INSTALLATO, v, "") && fs->stat(fs->ctx, p, &b) == 0 && b == v->byte_v;
		if (!ok)
			return false;
	}
	dw_ota_versione_txt t;
	int l = versione_installata(fs, c, DW_OTA_APP_DREAMWARE, &t);
	if (!(l == 0 && (t.serie == g->da.serie || t.serie == g->a.serie)) && !(meta && l == DW_OI_FS_ASSENTE))
		return false;
	if (out && cap)
		dw_strlcpy(out, g->da.versione, cap);
	return true;
}

/* ------------------------------------------------------------ registro di dwboot */

static bool inizia(const char *p, const char *fine, const char *con)
{
	size_t l = strlen(con);
	return (size_t)(fine - p) >= l && memcmp(p, con, l) == 0;
}

static bool contiene(const char *p, const char *fine, const char *cosa)
{
	for (; p < fine; p++)
		if (inizia(p, fine, cosa))
			return true;
	return false;
}

bool dw_oi_dwboot_stato(const char *txt, size_t n, uint64_t now_us, dw_oi_dwboot *s)
{
	memset(s, 0, sizeof(*s));
	uint64_t t_sorv = 0;
	bool prima = true;
	for (size_t i = 0; txt && i < n;) {
		const char *p = txt + i;
		const char *e = memchr(p, '\n', n - i);
		const char *fine = e ? e : txt + n;
		i = (size_t)(fine - txt) + 1;
		/* "[123,4 s] " */
		uint64_t sec = 0;
		const char *q = p;
		unsigned cifre = 0;
		if (q < fine && *q == '[')
			for (q++; q < fine && cifra(*q) && cifre < 10; q++, cifre++)
				sec = sec * 10u + (uint64_t)(*q - '0');
		if (cifre == 0 || fine - q < 6 || q[0] != ',' || !cifra(q[1]) || memcmp(q + 2, " s] ", 4) != 0) {
			prima = false;
			continue; /* riga tagliata (inizio e fine uniti) */
		}
		uint64_t t = sec * 1000000u + (uint64_t)(q[1] - '0') * 100000u;
		q += 6;
		if (t > now_us)
			s->futuro = true;
		if (prima && inizia(q, fine, "dwboot ")) {
			const char *d = q + 7;
			int num = 0;
			unsigned k = 0;
			for (; d < fine && cifra(*d) && k < 6; d++, k++)
				num = num * 10 + (*d - '0');
			if (k > 0 && inizia(d, fine, ": partito"))
				s->numero = num;
		}
		prima = false;
		if (inizia(q, fine, "sorveglianza attiva")) {
			s->sorveglia = true;
			t_sorv = t;
		}
		if (contiene(q, fine, "mi fermo"))
			s->fermo = true;
		if (contiene(q, fine, "niente apertura (Dreamware lo azzera)")) /* DW_RIGA_RINUNCIA */
			s->rinuncia = true;
	}
	if (s->sorveglia && !s->futuro)
		s->eta_us = now_us - t_sorv;
	return s->numero > 0;
}

bool dw_oi_dwboot_sorveglia(const dw_oi_dwboot *s, int minimo, uint64_t eta_min_us)
{
	return s && s->numero >= minimo && !s->futuro && s->sorveglia && !s->fermo && s->eta_us >= eta_min_us;
}

dw_oi_dwboot_esito dw_oi_dwboot_valuta(const dw_oi_dwboot *s, bool manca, int minimo)
{
	if (!s)
		return manca ? DW_OI_DWBOOT_MAI : DW_OI_DWBOOT_RIAVVIA;
	return s->futuro || s->numero < minimo ? DW_OI_DWBOOT_RIAVVIA : DW_OI_DWBOOT_PRONTO;
}

bool dw_oi_registro_di_adesso(uint64_t data, uint64_t ora, uint64_t acceso, uint64_t margine)
{
	return data != 0 && data + acceso + margine >= ora && data <= ora + margine;
}
