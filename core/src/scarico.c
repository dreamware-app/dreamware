/* SPDX-License-Identifier: AGPL-3.0-or-later
 * Dreamware — scaricamento HTTPS per gli aggiornamenti OTA (tappa 3): regole e funzioni pure in
 * dw/scarico.h; il TLS è quello di dw/https.h (dw_tls_open, dw_tls_read), con le stesse verifiche.
 */
#include "dw/scarico.h"
#include "dw/log.h"
#include "dw/net.h"

#include "dw_ota_radici.h" /* generato da cmake/ota_radici.cmake */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define TIMEOUT_DI_SERIE 15000
#define DURATA_BASE_MS 60000u
#define DURATA_TETTO_MS 3600000u
#define BYTE_PER_SECONDO_MINIMI 16384u /* per la durata di serie: 1 s ogni 16 KiB */

static const char HOST_GITHUB[] = "github.com";
static const char SUFFISSO_FILE[] = ".githubusercontent.com";

/* ------------------------------------------------------------ testi */

const char *dw_url_esito_testo(dw_url_esito e)
{
	switch (e) {
	case DW_URL_OK: return "ok";
	case DW_URL_MALFORMATO: return "indirizzo malformato";
	case DW_URL_TROPPO_LUNGO: return "indirizzo troppo lungo";
	case DW_URL_CHIOCCIOLA: return "'@' nell'indirizzo";
	case DW_URL_NON_HTTPS: return "non https";
	case DW_URL_PORTA: return "porta diversa da 443";
	case DW_URL_HOST: return "server non ammesso";
	case DW_URL_RELATIVO: return "rimando relativo non ammesso";
	case DW_URL_TROPPI_RIMANDI: return "troppi rimandi";
	}
	return "?";
}

const char *dw_scarico_fine_testo(dw_scarico_fine f)
{
	switch (f) {
	case DW_SCARICO_FATTO: return "fatto";
	case DW_SCARICO_URL: return "indirizzo rifiutato";
	case DW_SCARICO_RIMANDO: return "rimando rifiutato";
	case DW_SCARICO_TROPPI_RIMANDI: return "troppi rimandi";
	case DW_SCARICO_HTTP: return "codice HTTP inatteso";
	case DW_SCARICO_RISPOSTA: return "risposta malformata";
	case DW_SCARICO_NON_SUPPORTATO: return "corpo chunked o compresso";
	case DW_SCARICO_RANGE: return "risposta alla ripresa non valida";
	case DW_SCARICO_TROPPO_GRANDE: return "più byte del previsto";
	case DW_SCARICO_DIMENSIONE: return "dimensione diversa da quella dichiarata";
	case DW_SCARICO_CORTO: return "connessione chiusa prima della fine";
	case DW_SCARICO_RETE: return "errore di rete";
	case DW_SCARICO_TEMPO: return "tempo massimo superato";
	case DW_SCARICO_ANNULLATO: return "annullato";
	case DW_SCARICO_FERMATO: return "fermato apposta (prova)";
	case DW_SCARICO_FILE: return "errore del file";
	case DW_SCARICO_PARAMETRI: return "richiesta sbagliata";
	case DW_SCARICO_MEMORIA: return "memoria esaurita";
	}
	return "?";
}

/* ------------------------------------------------------------ indirizzi */

static char minuscola(char c) { return c >= 'A' && c <= 'Z' ? (char)(c - 'A' + 'a') : c; }

static bool lettera(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); }

static bool cifra(char c) { return c >= '0' && c <= '9'; }

/* host già minuscolo: [a-z0-9-] in etichette di 1..63 caratteri separate da un punto, che non
 * cominciano né finiscono con '-'; niente punto iniziale, finale o doppio; al massimo 253 */
static bool host_valido(const char *h)
{
	size_t len = strlen(h), etichetta = 0;
	if (len == 0 || len > 253)
		return false;
	for (size_t i = 0; i <= len; i++) {
		char c = h[i];
		if (c == '.' || c == '\0') {
			if (etichetta == 0 || etichetta > 63 || h[i - 1] == '-')
				return false;
			etichetta = 0;
			continue;
		}
		if (!((c >= 'a' && c <= 'z') || cifra(c) || c == '-'))
			return false;
		if (etichetta == 0 && c == '-')
			return false;
		etichetta++;
	}
	return true;
}

/* caratteri del percorso e della query: ASCII stampabile senza spazio, '@' (già escluso), '"', '<',
 * '>', '\\', '^', '`', '{', '|', '}' */
static bool car_percorso(char c)
{
	unsigned char u = (unsigned char)c;
	if (u <= 0x20 || u >= 0x7f)
		return false;
	return strchr("\"<>\\^`{|}", c) == NULL;
}

static dw_url_esito scomponi(const char *url, dw_url *out)
{
	size_t n = 0;
	while (n < DW_URL_MAX && url[n])
		n++;
	if (n >= DW_URL_MAX)
		return DW_URL_TROPPO_LUNGO;
	if (memchr(url, '@', n))
		return DW_URL_CHIOCCIOLA;
	for (size_t i = 0; i < n; i++) {
		unsigned char u = (unsigned char)url[i];
		if (u <= 0x20 || u >= 0x7f)
			return DW_URL_MALFORMATO; /* controllo, spazio, non ASCII (anche CR e LF) */
	}
	/* schema: lettera, poi [A-Za-z0-9+.-], poi "://" */
	size_t i = 0;
	if (n == 0 || !lettera(url[0]))
		return DW_URL_MALFORMATO;
	while (i < n && (lettera(url[i]) || cifra(url[i]) || url[i] == '+' || url[i] == '.' || url[i] == '-'))
		i++;
	if (i >= sizeof(out->schema) || n - i < 3 || memcmp(url + i, "://", 3) != 0)
		return DW_URL_MALFORMATO;
	for (size_t k = 0; k < i; k++)
		out->schema[k] = minuscola(url[k]);
	out->schema[i] = '\0';
	/* host */
	size_t p = i + 3, h0 = p;
	while (p < n && url[p] != ':' && url[p] != '/' && url[p] != '?' && url[p] != '#')
		p++;
	size_t hl = p - h0;
	if (hl == 0 || hl >= sizeof(out->host))
		return DW_URL_MALFORMATO;
	for (size_t k = 0; k < hl; k++)
		out->host[k] = minuscola(url[h0 + k]);
	out->host[hl] = '\0';
	if (!host_valido(out->host))
		return DW_URL_MALFORMATO;
	/* porta */
	if (p < n && url[p] == ':') {
		size_t d0 = ++p;
		uint32_t v = 0;
		while (p < n && cifra(url[p])) {
			if (p - d0 >= 5)
				return DW_URL_MALFORMATO;
			v = v * 10u + (uint32_t)(url[p] - '0');
			p++;
		}
		if (p == d0 || v == 0 || v > 65535u || (p < n && url[p] != '/' && url[p] != '?' && url[p] != '#'))
			return DW_URL_MALFORMATO;
		out->porta = (uint16_t)v;
	} else if (strcmp(out->schema, "https") == 0) {
		out->porta = 443;
	} else if (strcmp(out->schema, "http") == 0) {
		out->porta = 80;
	} else {
		out->porta = 0;
	}
	/* percorso e query, fino al frammento (che non si manda) */
	size_t fine = p;
	while (fine < n && url[fine] != '#')
		fine++;
	for (size_t k = p; k < fine; k++)
		if (!car_percorso(url[k]))
			return DW_URL_MALFORMATO;
	size_t o = 0;
	if (p == fine || url[p] == '?')
		out->percorso[o++] = '/'; /* "https://host" e "https://host?q" */
	if (fine - p + o >= sizeof(out->percorso))
		return DW_URL_TROPPO_LUNGO;
	memcpy(out->percorso + o, url + p, fine - p);
	out->percorso[o + fine - p] = '\0';
	return DW_URL_OK;
}

dw_url_esito dw_url_scomponi(const char *url, dw_url *out)
{
	if (!out)
		return DW_URL_MALFORMATO;
	memset(out, 0, sizeof(*out));
	if (!url)
		return DW_URL_MALFORMATO;
	dw_url_esito e = scomponi(url, out);
	if (e != DW_URL_OK)
		memset(out, 0, sizeof(*out));
	return e;
}

bool dw_scarico_host_ammesso(const char *host)
{
	if (!host)
		return false;
	if (strcmp(host, HOST_GITHUB) == 0)
		return true;
	size_t n = strlen(host), s = sizeof(SUFFISSO_FILE) - 1;
	/* almeno un carattere prima del punto del suffisso; host_valido esclude le etichette vuote */
	if (n <= s || memcmp(host + n - s, SUFFISSO_FILE, s) != 0)
		return false;
	return host_valido(host);
}

dw_url_esito dw_scarico_url_ammesso(const char *url, dw_url *out)
{
	dw_url_esito e = dw_url_scomponi(url, out);
	if (e != DW_URL_OK)
		return e;
	if (strcmp(out->schema, "https") != 0)
		e = DW_URL_NON_HTTPS;
	else if (out->porta != 443)
		e = DW_URL_PORTA;
	else if (!dw_scarico_host_ammesso(out->host))
		e = DW_URL_HOST;
	if (e != DW_URL_OK)
		memset(out, 0, sizeof(*out));
	return e;
}

bool dw_scarico_e_rimando(int status)
{
	return status == 301 || status == 302 || status == 303 || status == 307 || status == 308;
}

dw_url_esito dw_scarico_rimando(const dw_url *da, int rimandi_fatti, const char *location, size_t len, dw_url *a)
{
	if (!da || !a)
		return DW_URL_MALFORMATO;
	if (rimandi_fatti >= DW_SCARICO_RIMANDI_MAX)
		return DW_URL_TROPPI_RIMANDI;
	if (!location || len == 0 || memchr(location, '\0', len))
		return DW_URL_MALFORMATO;
	char s[DW_URL_MAX];
	size_t o = 0;
	if (len >= 2 && location[0] == '/' && location[1] == '/') {
		/* "//host/percorso": stesso schema della pagina, cioè https */
		memcpy(s, "https:", 6);
		o = 6;
	} else if (location[0] == '/') {
		/* "/percorso": stesso server (da è già passato dalle regole: https, 443) */
		int r = snprintf(s, sizeof(s), "https://%s", da->host);
		if (r <= 0 || (size_t)r >= sizeof(s))
			return DW_URL_TROPPO_LUNGO;
		o = (size_t)r;
	} else {
		/* assoluto solo con uno schema seguito da ':'; ogni altro relativo è rifiutato */
		size_t i = 0;
		while (i < len && (lettera(location[i]) || cifra(location[i]) || location[i] == '+' ||
		                   location[i] == '.' || location[i] == '-'))
			i++;
		if (i == 0 || !lettera(location[0]) || i >= len || location[i] != ':')
			return DW_URL_RELATIVO;
	}
	if (o + len >= sizeof(s))
		return DW_URL_TROPPO_LUNGO;
	memcpy(s + o, location, len);
	s[o + len] = '\0';
	dw_url nuovo;
	dw_url_esito e = dw_scarico_url_ammesso(s, &nuovo);
	if (e == DW_URL_OK)
		*a = nuovo;
	return e;
}

/* ------------------------------------------------------------ risposta */

/* nome di header (len byte) uguale a b (minuscolo), senza distinguere le maiuscole */
static bool nome_uguale(const char *a, size_t len, const char *b)
{
	size_t n = strlen(b);
	if (len != n)
		return false;
	for (size_t i = 0; i < n; i++)
		if (minuscola(a[i]) != b[i])
			return false;
	return true;
}

/* numero decimale di 1..18 cifre (niente segni né spazi): sta sempre in un int64_t */
static bool numero_u64(const char **p, const char *end, uint64_t *v)
{
	const char *s = *p;
	uint64_t x = 0;
	size_t k = 0;
	while (s + k < end && cifra(s[k])) {
		if (k >= 18)
			return false;
		x = x * 10u + (uint64_t)(s[k] - '0');
		k++;
	}
	if (k == 0)
		return false;
	*p = s + k;
	*v = x;
	return true;
}

dw_err dw_scarico_intestazione(const char *buf, size_t len, dw_scarico_risposta *out)
{
	if (!out)
		return DW_ERR_INVALID;
	memset(out, 0, sizeof(*out));
	out->content_length = -1;
	if (!buf)
		return DW_ERR_PARSE;
	/* se l'inizio non è nemmeno HTTP, inutile aspettare altri dati */
	if (memcmp(buf, "HTTP/", len < 5 ? len : 5) != 0)
		return DW_ERR_PARSE;
	/* fine dell'intestazione: la prima riga vuota (CRLF o LF) */
	size_t fine = 0;
	for (size_t i = 0; i < len && !fine; i++) {
		if (buf[i] != '\n')
			continue;
		if (i + 1 < len && buf[i + 1] == '\n')
			fine = i + 2;
		else if (i + 2 < len && buf[i + 1] == '\r' && buf[i + 2] == '\n')
			fine = i + 3;
	}
	if (!fine)
		return DW_ERR_BUFFER;
	/* riga di stato: "HTTP/1.x DDD[ testo]" */
	const char *le = (const char *)memchr(buf, '\n', fine);
	size_t sl = (size_t)(le - buf);
	if (sl > 0 && buf[sl - 1] == '\r')
		sl--;
	if (sl < 12 || memcmp(buf, "HTTP/1.", 7) != 0 || !cifra(buf[7]) || buf[8] != ' ' || !cifra(buf[9]) ||
	    !cifra(buf[10]) || !cifra(buf[11]) || (sl > 12 && buf[12] != ' '))
		return DW_ERR_PARSE;
	int status = (buf[9] - '0') * 100 + (buf[10] - '0') * 10 + (buf[11] - '0');
	if (status < 100 || status > 599)
		return DW_ERR_PARSE;
	/* righe "Nome: valore" */
	const char *p = le + 1, *end = buf + fine;
	while (p < end) {
		const char *e = (const char *)memchr(p, '\n', (size_t)(end - p));
		if (!e)
			e = end;
		size_t ll = (size_t)(e - p);
		if (ll > 0 && p[ll - 1] == '\r')
			ll--;
		if (ll == 0)
			break; /* riga vuota: fine */
		if (p[0] == ' ' || p[0] == '\t')
			return DW_ERR_PARSE; /* righe continuate (obs-fold): vietate */
		const char *colon = (const char *)memchr(p, ':', ll);
		if (!colon || colon == p)
			return DW_ERR_PARSE;
		size_t nl = (size_t)(colon - p);
		for (size_t k = 0; k < nl; k++)
			if ((unsigned char)p[k] <= 0x20 || (unsigned char)p[k] >= 0x7f)
				return DW_ERR_PARSE; /* niente spazi nel nome ("Content-Length :") */
		const char *v = colon + 1, *ve = p + ll;
		while (v < ve && (*v == ' ' || *v == '\t'))
			v++;
		while (ve > v && (ve[-1] == ' ' || ve[-1] == '\t'))
			ve--;
		size_t vl = (size_t)(ve - v);
		if (nome_uguale(p, nl, "content-length")) {
			const char *q = v;
			uint64_t x = 0;
			if (!numero_u64(&q, ve, &x) || q != ve)
				return DW_ERR_PARSE;
			if (out->content_length >= 0 && (uint64_t)out->content_length != x)
				return DW_ERR_PARSE; /* due lunghezze diverse: risposta ambigua */
			out->content_length = (int64_t)x;
		} else if (nome_uguale(p, nl, "location")) {
			if (out->location)
				return DW_ERR_PARSE;
			out->location = v;
			out->location_len = vl;
		} else if (nome_uguale(p, nl, "content-range")) {
			if (out->content_range)
				return DW_ERR_PARSE;
			out->content_range = v;
			out->content_range_len = vl;
		} else if (nome_uguale(p, nl, "transfer-encoding")) {
			if (!nome_uguale(v, vl, "identity"))
				out->chunked = true;
		} else if (nome_uguale(p, nl, "content-encoding")) {
			if (vl > 0 && !nome_uguale(v, vl, "identity"))
				out->compresso = true;
		}
		p = e + 1;
	}
	out->status = status;
	out->lunghezza = fine;
	return DW_OK;
}

dw_range_esito dw_scarico_range(int status, uint64_t da, const char *content_range, size_t cr_len,
                                uint64_t dimensione)
{
	if (status == 200)
		return DW_RANGE_DA_CAPO;
	if (status != 206 || da == 0 || !content_range)
		return DW_RANGE_ERRORE;
	/* "bytes da-fine/totale" (o un asterisco al posto del totale, se non si sa) */
	const char *p = content_range, *end = content_range + cr_len;
	if (cr_len < 6 || !nome_uguale(p, 5, "bytes") || p[5] != ' ')
		return DW_RANGE_ERRORE;
	p += 5;
	while (p < end && *p == ' ')
		p++;
	uint64_t n = 0, m = 0, t = 0;
	if (!numero_u64(&p, end, &n) || p >= end || *p != '-')
		return DW_RANGE_ERRORE;
	p++;
	if (!numero_u64(&p, end, &m) || p >= end || *p != '/')
		return DW_RANGE_ERRORE;
	p++;
	bool totale_noto = !(p < end && *p == '*');
	if (totale_noto) {
		if (!numero_u64(&p, end, &t))
			return DW_RANGE_ERRORE;
	} else {
		p++;
	}
	if (p != end || n != da || m < n)
		return DW_RANGE_ERRORE;
	if (totale_noto) {
		/* "bytes=da-" chiede fino alla fine: l'ultimo byte deve essere l'ultimo del file */
		if (m + 1 != t || (dimensione && t != dimensione))
			return DW_RANGE_ERRORE;
	} else if (dimensione) {
		return DW_RANGE_ERRORE; /* con la dimensione dichiarata il totale deve esserci e tornare */
	}
	return DW_RANGE_IN_CODA;
}

/* Fine (M+1) di un Content-Range "bytes N-M/..." già accettato da dw_scarico_range: con "bytes=N-" è
 * dove il server dice che finisce il file (revisione della tappa 3) */
static uint64_t fine_range(const char *cr, size_t len)
{
	const char *p = (const char *)memchr(cr, '-', len), *end = cr + len;
	uint64_t m = 0;
	if (p) {
		p++;
		numero_u64(&p, end, &m);
	}
	return m + 1;
}

dw_scarico_fine dw_scarico_dimensione(uint64_t gia, int64_t content_length, uint64_t dimensione,
                                      uint64_t massimo, uint64_t *limite, bool *esatto)
{
	if (!limite || !esatto)
		return DW_SCARICO_PARAMETRI;
	*limite = 0;
	*esatto = false;
	uint64_t tetto = dimensione ? dimensione : massimo;
	if (gia > tetto)
		return DW_SCARICO_TROPPO_GRANDE;
	uint64_t resto = tetto - gia;
	if (content_length >= 0) {
		if ((uint64_t)content_length > resto)
			return DW_SCARICO_TROPPO_GRANDE;
		if (dimensione && (uint64_t)content_length != resto)
			return DW_SCARICO_DIMENSIONE;
		*limite = (uint64_t)content_length;
		*esatto = true;
		return DW_SCARICO_FATTO;
	}
	/* senza Content-Length si legge fino alla chiusura, mai oltre il resto */
	*limite = resto;
	*esatto = dimensione != 0;
	return DW_SCARICO_FATTO;
}

/* ------------------------------------------------------------ radici TLS */

int dw_scarico_radici_riserva_n(void) { return DW_OTA_RADICI_N; }

/* nome del file (dopo l'ultimo '/', '\\' o ':') per il registro */
static const char *nome_file(const char *path)
{
	const char *b = path;
	for (const char *p = path; *p; p++)
		if (*p == '/' || *p == '\\' || *p == ':')
			b = p + 1;
	return b;
}

dw_err dw_scarico_tls_apri(dw_scarico_tls *t, const char *ca_path)
{
	if (!t)
		return DW_ERR_INVALID;
	memset(t, 0, sizeof(*t));
	if (ca_path) {
		t->ca = dw_https_new(ca_path);
		if (!t->ca)
			DW_LOGW("scarico: radici di %s non caricate: uso solo quelle di riserva compilate",
			        nome_file(ca_path));
	}
	t->riserva = dw_https_new_pem(dw_ota_radici_pem, sizeof(dw_ota_radici_pem) - 1,
	                              "radici di riserva compilate");
	if (!t->riserva)
		DW_LOGW("scarico: radici di riserva compilate non caricate");
	if (!t->ca && !t->riserva) {
		DW_LOGE("scarico: nessuna radice TLS: niente scaricamenti");
		return DW_ERR_CRYPTO;
	}
	return DW_OK;
}

void dw_scarico_tls_chiudi(dw_scarico_tls *t)
{
	if (!t)
		return;
	dw_https_free(t->ca);
	dw_https_free(t->riserva);
	t->ca = t->riserva = NULL;
}

void dw_scarico_tls_annulla(dw_scarico_tls *t, bool (*fn)(void *user), void *user)
{
	if (!t)
		return;
	dw_https_set_cancel(t->ca, fn, user);
	dw_https_set_cancel(t->riserva, fn, user);
}

/* ------------------------------------------------------------ trasporto vero (TLS) */

static dw_err vero_apri(void *ctx, const char *host, uint16_t porta, int timeout_ms, void **conn,
                        bool *con_riserva)
{
	dw_scarico_tls *t = (dw_scarico_tls *)ctx;
	dw_tls_conn *c = NULL;
	dw_err e = DW_ERR_CRYPTO;
	*conn = NULL;
	*con_riserva = false;
	if (t->ca)
		e = dw_tls_open(t->ca, host, porta, timeout_ms, &c, NULL);
	/* certificato rifiutato con ota-ca.pem (o file non caricato): le radici compilate */
	if (e == DW_ERR_CRYPTO && t->riserva) {
		if (t->ca) {
			char shown[96];
			dw_host_for_log(host, shown, sizeof(shown));
			DW_LOGW("scarico: certificato di %s rifiutato con le radici del file (ota-ca.pem): riprovo con "
			        "quelle di riserva compilate",
			        shown);
		}
		e = dw_tls_open(t->riserva, host, porta, timeout_ms, &c, NULL);
		*con_riserva = e == DW_OK;
	}
	*conn = c;
	return e;
}

static dw_err vero_scrivi(void *conn, const void *buf, size_t len)
{
	return dw_tls_write((dw_tls_conn *)conn, buf, len);
}

static int vero_leggi(void *conn, void *buf, size_t cap, int timeout_ms)
{
	return dw_tls_read((dw_tls_conn *)conn, buf, cap, timeout_ms);
}

static void vero_chiudi(void *conn, bool notify) { dw_tls_close((dw_tls_conn *)conn, notify); }

static bool vero_annullato(void *ctx)
{
	dw_scarico_tls *t = (dw_scarico_tls *)ctx;
	return dw_https_cancel_pending(t->ca) || dw_https_cancel_pending(t->riserva);
}

/* ------------------------------------------------------------ destinazione */

typedef struct {
	FILE *f;
	const char *path;
	uint8_t *mem;
	size_t mem_cap;
	uint64_t n; /* byte nella destinazione */
	dw_sha256_ctx sha;
} destinazione;

static bool dest_scrivi(destinazione *d, const void *p, size_t len)
{
	if (len == 0)
		return true;
	if (d->f) {
		if (fwrite(p, 1, len, d->f) != len)
			return false;
	} else {
		if (len > d->mem_cap - (size_t)d->n)
			return false;
		memcpy(d->mem + d->n, p, len);
	}
	dw_sha256_update(&d->sha, p, len);
	d->n += len;
	return true;
}

/* 200 a una ripresa: tutto da capo */
static bool dest_da_capo(destinazione *d)
{
	if (d->f) {
		fclose(d->f);
		d->f = fopen(d->path, "wb");
		if (!d->f)
			return false;
	}
	d->n = 0;
	dw_sha256_init(&d->sha);
	return true;
}

/* Apre la destinazione. Con la ripresa, i byte già nel file entrano nello SHA-256 (buf: spazio di
 * lettura); un file più lungo di tetto si riscrive da capo. Revisione della tappa 3: rileggere un .part
 * grande (fino a 16 MiB, secondi sulla PSVITA) chiede l'annullamento a ogni pezzo; annullato = il file
 * resta com'è (DW_SCARICO_ANNULLATO). */
static dw_scarico_fine dest_apri(destinazione *d, const dw_scarico_req *req, const dw_scarico_trasporto *tr,
                                 uint64_t tetto, char *buf, size_t cap, bool *ricominciato)
{
	memset(d, 0, sizeof(*d));
	dw_sha256_init(&d->sha);
	if (req->mem) {
		d->mem = req->mem;
		d->mem_cap = req->mem_cap;
		return DW_SCARICO_FATTO;
	}
	d->path = req->file;
	if (req->riprendi) {
		FILE *f = fopen(req->file, "r+b");
		if (f) {
			bool lungo = false;
			size_t r;
			while (!lungo) {
				if (tr->annullato(tr->ctx)) {
					fclose(f);
					return DW_SCARICO_ANNULLATO;
				}
				if ((r = fread(buf, 1, cap, f)) == 0)
					break;
				if (d->n + r > tetto) {
					lungo = true;
					break;
				}
				dw_sha256_update(&d->sha, buf, r);
				d->n += r;
			}
			if (!lungo && ferror(f)) {
				fclose(f);
				return DW_SCARICO_FILE;
			}
			if (!lungo) {
				/* fra lettura e scrittura serve un fseek; si scrive in coda */
				if (fseek(f, 0, SEEK_END) != 0) {
					fclose(f);
					return DW_SCARICO_FILE;
				}
				d->f = f;
				return DW_SCARICO_FATTO;
			}
			fclose(f);
			*ricominciato = true;
			d->n = 0;
			dw_sha256_init(&d->sha);
		}
	}
	d->f = fopen(req->file, "wb");
	return d->f ? DW_SCARICO_FATTO : DW_SCARICO_FILE;
}

/* ------------------------------------------------------------ scaricamento */

static void u64_testo(uint64_t v, char out[24])
{
	char tmp[24];
	int i = 0, j = 0;
	do {
		tmp[i++] = (char)('0' + (int)(v % 10u));
		v /= 10u;
	} while (v && i < 23);
	while (i)
		out[j++] = tmp[--i];
	out[j] = '\0';
}

static bool testo_header_ok(const char *s)
{
	for (; *s; s++)
		if ((unsigned char)*s < 0x20 || (unsigned char)*s >= 0x7f)
			return false;
	return true;
}

static size_t componi_richiesta(char *out, size_t cap, const dw_url *u, const char *ua, uint64_t da)
{
	char range[64] = "";
	if (da > 0) {
		char num[24];
		u64_testo(da, num);
		snprintf(range, sizeof(range), "Range: bytes=%s-\r\n", num);
	}
	int n = snprintf(out, cap,
	                 "GET %s HTTP/1.1\r\nHost: %s\r\nUser-Agent: %s\r\nAccept: */*\r\n"
	                 "Accept-Encoding: identity\r\n%sConnection: close\r\n\r\n",
	                 u->percorso, u->host, ua, range);
	return n > 0 && (size_t)n < cap ? (size_t)n : 0;
}

static uint64_t durata_di_serie(uint64_t byte)
{
	uint64_t d = DURATA_BASE_MS + byte / BYTE_PER_SECONDO_MINIMI * 1000u;
	return d > DURATA_TETTO_MS ? DURATA_TETTO_MS : d;
}

static int attesa(int timeout, uint64_t scadenza, uint64_t ora)
{
	uint64_t resto = scadenza > ora ? scadenza - ora : 1;
	return (uint64_t)timeout < resto ? timeout : (int)resto;
}

typedef struct {
	dw_url url;
	char buf[DW_SCARICO_INTESTAZIONE_MAX];
	char richiesta[DW_URL_MAX + 512];
} lavoro; /* ~37 KB: nello heap, non sulla pila dei thread della PSVITA */

/* Lettura in un'attesa: >0 byte, 0 chiusa; altrimenti *fine e *e dicono perché */
static int leggi(const dw_scarico_trasporto *tr, void *conn, void *buf, size_t cap, int timeout,
                 uint64_t scadenza, dw_scarico_fine *fine, dw_err *e)
{
	if (tr->annullato(tr->ctx)) {
		*fine = DW_SCARICO_ANNULLATO;
		*e = DW_ERR_CANCELLED;
		return -1;
	}
	uint64_t ora = dw_time_ms();
	if (ora >= scadenza) {
		*fine = DW_SCARICO_TEMPO;
		*e = DW_ERR_TIMEOUT;
		return -1;
	}
	int n = tr->leggi(conn, buf, cap, attesa(timeout, scadenza, ora));
	if (n == DW_RECV_TIMEOUT) {
		if (tr->annullato(tr->ctx)) {
			*fine = DW_SCARICO_ANNULLATO;
			*e = DW_ERR_CANCELLED;
		} else {
			*fine = dw_time_ms() >= scadenza ? DW_SCARICO_TEMPO : DW_SCARICO_RETE;
			*e = DW_ERR_TIMEOUT;
		}
		return -1;
	}
	if (n < 0) {
		*fine = DW_SCARICO_RETE;
		*e = DW_ERR_NETWORK;
		return -1;
	}
	return n;
}

dw_err dw_https_scarica(dw_scarico_tls *t, const dw_scarico_req *req, dw_scarico_esito *out)
{
	if (!out)
		return DW_ERR_INVALID;
	memset(out, 0, sizeof(*out));
	uint64_t t0 = dw_time_ms();
	const char *ua = req && req->user_agent ? req->user_agent : "Dreamware";
	if (!req || !req->url || !req->file == !req->mem || (req->mem && (req->mem_cap == 0 || req->riprendi)) ||
	    (req->mem && req->dimensione > req->mem_cap) || (!req->trasporto && (!t || (!t->ca && !t->riserva))) ||
	    !testo_header_ok(ua) || strlen(ua) > 128) {
		out->fine = DW_SCARICO_PARAMETRI;
		return DW_ERR_INVALID;
	}
	dw_scarico_trasporto vero = {t, vero_apri, vero_scrivi, vero_leggi, vero_chiudi, vero_annullato};
	const dw_scarico_trasporto *tr = req->trasporto ? req->trasporto : &vero;
	uint64_t massimo = req->massimo ? req->massimo : DW_SCARICO_MASSIMO_DI_SERIE;
	if (req->mem && massimo > req->mem_cap)
		massimo = req->mem_cap;
	uint64_t tetto = req->dimensione ? req->dimensione : massimo;
	int timeout = req->timeout_ms > 0 ? req->timeout_ms : TIMEOUT_DI_SERIE;
	uint64_t scadenza = t0 + (req->durata_max_ms ? req->durata_max_ms : durata_di_serie(tetto));

	lavoro *w = (lavoro *)malloc(sizeof(*w));
	if (!w) {
		out->fine = DW_SCARICO_MEMORIA;
		return DW_ERR_BUFFER;
	}
	dw_url_esito ue = dw_scarico_url_ammesso(req->url, &w->url);
	if (ue != DW_URL_OK) {
		DW_LOGE("scarico: indirizzo rifiutato: %s", dw_url_esito_testo(ue));
		out->fine = DW_SCARICO_URL;
		out->url_esito = ue;
		free(w);
		return DW_ERR_REFUSED;
	}

	destinazione d;
	dw_scarico_fine fine = dest_apri(&d, req, tr, tetto, w->buf, sizeof(w->buf), &out->ricominciato);
	if (fine != DW_SCARICO_FATTO) {
		if (fine != DW_SCARICO_ANNULLATO)
			DW_LOGE("scarico: file di destinazione non aperto o non letto");
		out->fine = fine;
		free(w);
		return fine == DW_SCARICO_ANNULLATO ? DW_ERR_CANCELLED : DW_ERR_UNKNOWN;
	}
	out->da = d.n;
	dw_err e = DW_OK;
	bool esatto = false;
	uint64_t limite = 0, corpo = 0, t_dati = 0;
	int rimandi = 0;

	/* il file c'è già tutto: nessuna richiesta, solo lo SHA-256 (lo controlla chi chiama) */
	bool gia_tutto = req->riprendi && req->dimensione && d.n == req->dimensione;
	while (!gia_tutto) {
		if (tr->annullato(tr->ctx)) {
			fine = DW_SCARICO_ANNULLATO;
			e = DW_ERR_CANCELLED;
			break;
		}
		uint64_t tp = dw_time_ms();
		if (tp >= scadenza) {
			fine = DW_SCARICO_TEMPO;
			e = DW_ERR_TIMEOUT;
			break;
		}
		dw_scarico_passo *ps = &out->passi[out->n_passi++];
		dw_host_for_log(w->url.host, ps->host, sizeof(ps->host));
		void *conn = NULL;
		e = tr->apri(tr->ctx, w->url.host, w->url.porta, attesa(timeout, scadenza, tp), &conn, &ps->con_riserva);
		if (e != DW_OK) {
			ps->ms = (uint32_t)(dw_time_ms() - tp);
			fine = e == DW_ERR_CANCELLED ? DW_SCARICO_ANNULLATO : DW_SCARICO_RETE;
			if (e != DW_ERR_CANCELLED)
				DW_LOGE("scarico: %s: connessione non riuscita (%s)", ps->host, dw_err_str(e));
			break;
		}
		/* passi nel registro (debug) come quelli di https.c: se la rete si ferma qui si vede dove */
		const uint64_t t_risposta = dw_time_ms();
		DW_LOGD("rete: risposta: inizio");
		size_t rl = componi_richiesta(w->richiesta, sizeof(w->richiesta), &w->url, ua, d.n);
		e = rl ? tr->scrivi(conn, w->richiesta, rl) : DW_ERR_BUFFER;
		if (e != DW_OK) {
			DW_LOGD("rete: risposta: fine in %u ms: richiesta non mandata", (unsigned)(dw_time_ms() - t_risposta));
			tr->chiudi(conn, false);
			ps->ms = (uint32_t)(dw_time_ms() - tp);
			fine = DW_SCARICO_RETE;
			e = DW_ERR_NETWORK;
			DW_LOGE("scarico: %s: richiesta non mandata", ps->host);
			break;
		}

		/* intestazione */
		dw_scarico_risposta r;
		size_t have = 0;
		while (true) {
			if (have >= sizeof(w->buf) - 1) {
				fine = DW_SCARICO_RISPOSTA;
				e = DW_ERR_PARSE;
				break;
			}
			int n = leggi(tr, conn, w->buf + have, sizeof(w->buf) - 1 - have, timeout, scadenza, &fine, &e);
			if (n < 0)
				break;
			if (n == 0) { /* chiusa prima della fine dell'intestazione */
				fine = have ? DW_SCARICO_RISPOSTA : DW_SCARICO_RETE;
				e = have ? DW_ERR_PARSE : DW_ERR_NETWORK;
				break;
			}
			have += (size_t)n;
			dw_err pe = dw_scarico_intestazione(w->buf, have, &r);
			if (pe == DW_OK)
				break;
			if (pe != DW_ERR_BUFFER) {
				fine = DW_SCARICO_RISPOSTA;
				e = DW_ERR_PARSE;
				break;
			}
		}
		ps->ms = (uint32_t)(dw_time_ms() - tp);
		DW_LOGD("rete: risposta: fine in %u ms: %s", (unsigned)(dw_time_ms() - t_risposta), dw_err_str(e));
		if (fine != DW_SCARICO_FATTO) {
			tr->chiudi(conn, false);
			if (fine == DW_SCARICO_RISPOSTA)
				DW_LOGE("scarico: %s: risposta malformata o troppo grande", ps->host);
			else if (fine != DW_SCARICO_ANNULLATO)
				DW_LOGE("scarico: %s: nessuna risposta (%s)", ps->host, dw_err_str(e));
			break;
		}
		ps->status = r.status;
		DW_LOGD("scarico: %s: HTTP %d in %u ms%s", ps->host, r.status, (unsigned)ps->ms,
		        ps->con_riserva ? " (radici di riserva)" : "");

		/* rimando: si controlla e si segue */
		if (dw_scarico_e_rimando(r.status)) {
			tr->chiudi(conn, false);
			ue = dw_scarico_rimando(&w->url, rimandi, r.location, r.location_len, &w->url);
			if (ue != DW_URL_OK) {
				fine = ue == DW_URL_TROPPI_RIMANDI ? DW_SCARICO_TROPPI_RIMANDI : DW_SCARICO_RIMANDO;
				out->url_esito = ue;
				e = DW_ERR_REFUSED;
				DW_LOGE("scarico: %s: rimando rifiutato (%s)", ps->host, dw_url_esito_testo(ue));
				break;
			}
			rimandi++;
			continue;
		}
		if (r.status != 200 && r.status != 206) {
			tr->chiudi(conn, false);
			fine = DW_SCARICO_HTTP;
			e = DW_ERR_REFUSED;
			DW_LOGE("scarico: %s: HTTP %d", ps->host, r.status);
			break;
		}
		if (r.chunked || r.compresso) {
			tr->chiudi(conn, false);
			fine = DW_SCARICO_NON_SUPPORTATO;
			e = DW_ERR_UNSUPPORTED;
			DW_LOGE("scarico: %s: corpo %s: non supportato", ps->host, r.chunked ? "chunked" : "compresso");
			break;
		}
		/* regola 206/200 */
		dw_range_esito re = dw_scarico_range(r.status, d.n, r.content_range, r.content_range_len, req->dimensione);
		if (re == DW_RANGE_ERRORE) {
			tr->chiudi(conn, false);
			fine = DW_SCARICO_RANGE;
			e = DW_ERR_REFUSED;
			DW_LOGE("scarico: %s: risposta alla ripresa non valida (HTTP %d)", ps->host, r.status);
			break;
		}
		/* quanti byte può portare il corpo: mai oltre la dimensione dichiarata. Revisione della tappa 3:
		 * si controlla prima di toccare il file (un 200 sbagliato a una ripresa non svuota più il .part) e,
		 * senza dimensione dichiarata, vale quella del 206 (la fine del Content-Range), mai oltre il massimo */
		uint64_t dichiarata = req->dimensione;
		if (re == DW_RANGE_IN_CODA && !dichiarata)
			dichiarata = fine_range(r.content_range, r.content_range_len);
		if (!req->dimensione && dichiarata > massimo)
			fine = DW_SCARICO_TROPPO_GRANDE;
		else
			fine = dw_scarico_dimensione(re == DW_RANGE_DA_CAPO ? 0 : d.n, r.content_length, dichiarata, massimo,
			                             &limite, &esatto);
		if (fine != DW_SCARICO_FATTO) {
			tr->chiudi(conn, false);
			e = fine == DW_SCARICO_TROPPO_GRANDE ? DW_ERR_BUFFER : DW_ERR_REFUSED;
			DW_LOGE("scarico: %s: %s", ps->host, dw_scarico_fine_testo(fine));
			break;
		}
		if (re == DW_RANGE_DA_CAPO && d.n > 0) {
			DW_LOGW("scarico: %s: il server non riprende (HTTP 200): ricomincio da capo", ps->host);
			if (!dest_da_capo(&d)) {
				tr->chiudi(conn, false);
				fine = DW_SCARICO_FILE;
				e = DW_ERR_UNKNOWN;
				break;
			}
			out->ricominciato = true;
			out->da = 0;
		}
		out->ripreso = re == DW_RANGE_IN_CODA;

		/* corpo: i byte già arrivati con l'intestazione, poi a pezzi */
		bool con_cl = r.content_length >= 0, chiusa = false;
		const char *dati = w->buf + r.lunghezza;
		size_t pronti = have - r.lunghezza;
		t_dati = dw_time_ms();
		DW_LOGD("rete: corpo: inizio");
		while (true) {
			if (pronti > 0) {
				size_t usa = pronti;
				bool oltre = false, stop = false;
				if ((uint64_t)usa > limite - corpo) {
					usa = (size_t)(limite - corpo); /* mai un byte in più */
					oltre = true;
				}
				if (req->stop_dopo && out->ricevuti + usa >= req->stop_dopo) {
					usa = (size_t)(req->stop_dopo - out->ricevuti);
					stop = true;
				}
				if (!dest_scrivi(&d, dati, usa)) {
					fine = DW_SCARICO_FILE;
					e = DW_ERR_UNKNOWN;
					break;
				}
				corpo += usa;
				out->ricevuti += usa;
				bool finito = con_cl && corpo == limite; /* i byte dopo il corpo non sono del file */
				if (finito)
					break;
				if (oltre && !stop) {
					fine = DW_SCARICO_TROPPO_GRANDE;
					e = DW_ERR_BUFFER;
					break;
				}
				if (stop) {
					fine = DW_SCARICO_FERMATO;
					e = DW_ERR_CANCELLED;
					break;
				}
				pronti = 0;
			}
			if ((con_cl && corpo == limite) || chiusa)
				break;
			int n = leggi(tr, conn, w->buf, sizeof(w->buf), timeout, scadenza, &fine, &e);
			if (n < 0)
				break;
			if (n == 0) {
				chiusa = true;
				continue;
			}
			dati = w->buf;
			pronti = (size_t)n;
		}
		if (fine == DW_SCARICO_FATTO && esatto && corpo != limite) {
			fine = DW_SCARICO_CORTO;
			e = DW_ERR_NETWORK;
		}
		DW_LOGD("rete: corpo: fine in %u ms: %s, %lu byte", (unsigned)(dw_time_ms() - t_dati), dw_scarico_fine_testo(fine),
		        (unsigned long)corpo);
		tr->chiudi(conn, fine == DW_SCARICO_FATTO);
		if (fine != DW_SCARICO_FATTO && fine != DW_SCARICO_ANNULLATO && fine != DW_SCARICO_FERMATO)
			DW_LOGE("scarico: %s: %s (%s) dopo %lu byte del corpo", ps->host, dw_scarico_fine_testo(fine),
			        dw_err_str(e), (unsigned long)corpo);
		break;
	}

	/* chiusura del file: un errore qui conta solo se tutto il resto era andato bene */
	if (d.f) {
		bool ok = fflush(d.f) == 0 && !ferror(d.f);
		if (fclose(d.f) != 0)
			ok = false;
		d.f = NULL;
		if (!ok && fine == DW_SCARICO_FATTO) {
			fine = DW_SCARICO_FILE;
			e = DW_ERR_UNKNOWN;
			DW_LOGE("scarico: file di destinazione non scritto");
		}
	}
	out->dimensione = d.n;
	out->fine = fine;
	if (fine == DW_SCARICO_FATTO) {
		dw_sha256_finish(&d.sha, out->sha256);
		out->completo = true;
	}
	uint64_t ora = dw_time_ms();
	out->ms_totale = (uint32_t)(ora - t0);
	out->ms_dati = t_dati ? (uint32_t)(ora - t_dati) : 0;
	free(w);
	return e;
}
