/* SPDX-License-Identifier: AGPL-3.0-or-later
 * Test dello scaricamento OTA (dw/scarico.h, tappa 3): indirizzi, rimandi, intestazioni, regola
 * 206/200, dimensioni e, con un trasporto finto che fa la parte di GitHub, lo scaricamento intero
 * (rimandi seguiti, ripresa, mai un byte in più, stop, annullamento, file e memoria). Niente rete. */
#include "dw/net.h"
#include "dw/ota_manifesto.h"
#include "dw/scarico.h"
#include "dw/thread.h"
#include "dwtest.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ------------------------------------------------------------ indirizzi */

typedef struct {
	const char *url;
	dw_url_esito atteso;
	const char *host;     /* se OK */
	const char *percorso; /* se OK */
} caso_url;

TEST(test_scarico_url)
{
	static const caso_url casi[] = {
		{"https://github.com/esempio/prova/releases/latest/download/manifest.txt", DW_URL_OK,
		 "github.com", "/esempio/prova/releases/latest/download/manifest.txt"},
		{"https://release-assets.githubusercontent.com/a/b?sp=r&sig=x%3D&rscd=attachment%3B+filename%3Dx",
		 DW_URL_OK, "release-assets.githubusercontent.com", "/a/b?sp=r&sig=x%3D&rscd=attachment%3B+filename%3Dx"},
		{"https://objects.githubusercontent.com/x", DW_URL_OK, "objects.githubusercontent.com", "/x"},
		{"https://a.b.githubusercontent.com/x", DW_URL_OK, "a.b.githubusercontent.com", "/x"},
		{"HTTPS://GitHub.COM/Maiuscole", DW_URL_OK, "github.com", "/Maiuscole"}, /* host e schema minuscoli */
		{"https://github.com:443/a", DW_URL_OK, "github.com", "/a"},
		{"https://github.com", DW_URL_OK, "github.com", "/"},
		{"https://github.com?q=1", DW_URL_OK, "github.com", "/?q=1"},
		{"https://github.com/a#frammento", DW_URL_OK, "github.com", "/a"},
		{"https://github.com/%40", DW_URL_OK, "github.com", "/%40"}, /* '@' codificato: è solo testo */
		/* host fuori dall'elenco: il confronto è sull'host scomposto, non sul testo */
		{"https://github.com.evil.com/a", DW_URL_HOST, NULL, NULL},
		{"https://evil.com/github.com", DW_URL_HOST, NULL, NULL},
		{"https://evil.com/?u=https://github.com/", DW_URL_HOST, NULL, NULL},
		{"https://githubusercontent.com/a", DW_URL_HOST, NULL, NULL},
		{"https://evilgithubusercontent.com/a", DW_URL_HOST, NULL, NULL},
		{"https://x.githubusercontent.com.evil.com/a", DW_URL_HOST, NULL, NULL},
		{"https://api.github.com/a", DW_URL_HOST, NULL, NULL},
		{"https://gist.github.com/a", DW_URL_HOST, NULL, NULL},
		{"https://1.2.3.4/a", DW_URL_HOST, NULL, NULL},
		/* '@' in qualunque punto */
		{"https://github.com@evil.com/", DW_URL_CHIOCCIOLA, NULL, NULL},
		{"https://user:pass@github.com/", DW_URL_CHIOCCIOLA, NULL, NULL},
		{"https://github.com/a@b", DW_URL_CHIOCCIOLA, NULL, NULL},
		/* schema e porta */
		{"http://github.com/a", DW_URL_NON_HTTPS, NULL, NULL},
		{"ftp://github.com/a", DW_URL_NON_HTTPS, NULL, NULL},
		{"https://github.com:444/a", DW_URL_PORTA, NULL, NULL},
		{"https://github.com:80/a", DW_URL_PORTA, NULL, NULL},
		{"https://github.com:/a", DW_URL_MALFORMATO, NULL, NULL},
		{"https://github.com:0/a", DW_URL_MALFORMATO, NULL, NULL},
		{"https://github.com:65536/a", DW_URL_MALFORMATO, NULL, NULL},
		{"https://github.com:000443/a", DW_URL_MALFORMATO, NULL, NULL},
		{"https://github.com:443x/a", DW_URL_MALFORMATO, NULL, NULL},
		/* sintassi */
		{"", DW_URL_MALFORMATO, NULL, NULL},
		{"github.com/a", DW_URL_MALFORMATO, NULL, NULL},
		{"//github.com/a", DW_URL_MALFORMATO, NULL, NULL},
		{"https:/github.com/a", DW_URL_MALFORMATO, NULL, NULL},
		{"https:///a", DW_URL_MALFORMATO, NULL, NULL},
		{"https://github.com./a", DW_URL_MALFORMATO, NULL, NULL},
		{"https://.githubusercontent.com/a", DW_URL_MALFORMATO, NULL, NULL},
		{"https://x..githubusercontent.com/a", DW_URL_MALFORMATO, NULL, NULL},
		{"https://-x.githubusercontent.com/a", DW_URL_MALFORMATO, NULL, NULL},
		{"https://x-.githubusercontent.com/a", DW_URL_MALFORMATO, NULL, NULL},
		{"https://git_hub.com/a", DW_URL_MALFORMATO, NULL, NULL},
		{"https://[::1]/a", DW_URL_MALFORMATO, NULL, NULL},
		{"https://github.com/a b", DW_URL_MALFORMATO, NULL, NULL},
		{"https://github.com/a\r\nX-Altro: 1", DW_URL_MALFORMATO, NULL, NULL},
		{"https://github.com/a\\b", DW_URL_MALFORMATO, NULL, NULL},
		{"https://github.com/a\"b", DW_URL_MALFORMATO, NULL, NULL},
		{"https://github.com/\xc3\xa8", DW_URL_MALFORMATO, NULL, NULL},
		{"https://github.com\\@evil.com/", DW_URL_CHIOCCIOLA, NULL, NULL},
	};
	for (size_t i = 0; i < DW_ARRAY_LEN(casi); i++) {
		dw_url u;
		dw_url_esito e = dw_scarico_url_ammesso(casi[i].url, &u);
		if (e != casi[i].atteso)
			fprintf(stderr, "  url %u \"%s\": %s invece di %s\n", (unsigned)i, casi[i].url, dw_url_esito_testo(e),
			        dw_url_esito_testo(casi[i].atteso));
		CHECK(e == casi[i].atteso);
		if (e == DW_URL_OK && casi[i].atteso == DW_URL_OK) {
			CHECK_STR(u.host, casi[i].host);
			CHECK_STR(u.percorso, casi[i].percorso);
			CHECK(u.porta == 443);
			CHECK_STR(u.schema, "https");
		} else {
			CHECK(u.host[0] == '\0'); /* rifiutato: niente resti */
		}
	}
	/* troppo lungo */
	char lungo[DW_URL_MAX + 16];
	memcpy(lungo, "https://github.com/", 19);
	memset(lungo + 19, 'a', sizeof(lungo) - 20);
	lungo[sizeof(lungo) - 1] = '\0';
	dw_url u;
	CHECK(dw_scarico_url_ammesso(lungo, &u) == DW_URL_TROPPO_LUNGO);
	lungo[DW_URL_MAX - 1] = '\0'; /* 2047 caratteri: ci sta */
	CHECK(dw_scarico_url_ammesso(lungo, &u) == DW_URL_OK);
	CHECK(dw_scarico_url_ammesso(NULL, &u) == DW_URL_MALFORMATO);
	/* scomponi da solo non giudica schema, porta e host */
	CHECK(dw_url_scomponi("http://evil.com:8080/x", &u) == DW_URL_OK);
	CHECK_STR(u.schema, "http");
	CHECK_STR(u.host, "evil.com");
	CHECK(u.porta == 8080);
	CHECK(dw_url_scomponi("http://evil.com/x", &u) == DW_URL_OK && u.porta == 80);
	/* host ammessi */
	CHECK(dw_scarico_host_ammesso("github.com"));
	CHECK(dw_scarico_host_ammesso("objects.githubusercontent.com"));
	CHECK(!dw_scarico_host_ammesso(".githubusercontent.com"));
	CHECK(!dw_scarico_host_ammesso("githubusercontent.com"));
	CHECK(!dw_scarico_host_ammesso("GitHub.com")); /* già minuscolo da dw_url_scomponi */
	CHECK(!dw_scarico_host_ammesso("www.github.com"));
	CHECK(!dw_scarico_host_ammesso(NULL));
}

TEST(test_scarico_rimando)
{
	dw_url da, a;
	CHECK(dw_scarico_url_ammesso("https://github.com/o/r/releases/latest/download/manifest.txt", &da) == DW_URL_OK);
	const char *l1 = "https://github.com/o/r/releases/download/prova-4/manifest.txt";
	CHECK(dw_scarico_rimando(&da, 0, l1, strlen(l1), &a) == DW_URL_OK);
	CHECK_STR(a.host, "github.com");
	CHECK_STR(a.percorso, "/o/r/releases/download/prova-4/manifest.txt");
	const char *l2 = "https://release-assets.githubusercontent.com/github-production-release-asset/1/2?sp=r&se=x";
	CHECK(dw_scarico_rimando(&a, 1, l2, strlen(l2), &a) == DW_URL_OK); /* a può essere da */
	CHECK_STR(a.host, "release-assets.githubusercontent.com");
	CHECK_STR(a.percorso, "/github-production-release-asset/1/2?sp=r&se=x");
	/* relativo con la barra: stesso server */
	CHECK(dw_scarico_rimando(&da, 0, "/altro/x", 8, &a) == DW_URL_OK);
	CHECK_STR(a.host, "github.com");
	CHECK_STR(a.percorso, "/altro/x");
	/* senza schema con la doppia barra: https */
	CHECK(dw_scarico_rimando(&da, 0, "//objects.githubusercontent.com/y", 33, &a) == DW_URL_OK);
	CHECK_STR(a.host, "objects.githubusercontent.com");
	CHECK(dw_scarico_rimando(&da, 0, "//evil.com/y", 12, &a) == DW_URL_HOST);
	/* rifiuti */
	CHECK(dw_scarico_rimando(&da, 0, "https://evil.com/x", 18, &a) == DW_URL_HOST);
	CHECK(dw_scarico_rimando(&da, 0, "https://github.com.evil.com/x", 29, &a) == DW_URL_HOST);
	CHECK(dw_scarico_rimando(&da, 0, "http://github.com/x", 19, &a) == DW_URL_NON_HTTPS);
	CHECK(dw_scarico_rimando(&da, 0, "https://github.com@evil.com/", 28, &a) == DW_URL_CHIOCCIOLA);
	CHECK(dw_scarico_rimando(&da, 0, "https://github.com:8443/x", 25, &a) == DW_URL_PORTA);
	CHECK(dw_scarico_rimando(&da, 0, "altro/x", 7, &a) == DW_URL_RELATIVO);
	CHECK(dw_scarico_rimando(&da, 0, "?q=1", 4, &a) == DW_URL_RELATIVO);
	CHECK(dw_scarico_rimando(&da, 0, "javascript:alert(1)", 19, &a) == DW_URL_MALFORMATO);
	CHECK(dw_scarico_rimando(&da, 0, "/a b", 4, &a) == DW_URL_MALFORMATO);
	CHECK(dw_scarico_rimando(&da, 0, "", 0, &a) == DW_URL_MALFORMATO);
	CHECK(dw_scarico_rimando(&da, 0, NULL, 0, &a) == DW_URL_MALFORMATO);
	CHECK(dw_scarico_rimando(&da, 0, "/a\0b", 4, &a) == DW_URL_MALFORMATO);
	/* al massimo 3 */
	CHECK(dw_scarico_rimando(&da, 2, l1, strlen(l1), &a) == DW_URL_OK);
	CHECK(dw_scarico_rimando(&da, 3, l1, strlen(l1), &a) == DW_URL_TROPPI_RIMANDI);
	/* codici */
	CHECK(dw_scarico_e_rimando(301) && dw_scarico_e_rimando(302) && dw_scarico_e_rimando(303));
	CHECK(dw_scarico_e_rimando(307) && dw_scarico_e_rimando(308));
	CHECK(!dw_scarico_e_rimando(200) && !dw_scarico_e_rimando(304) && !dw_scarico_e_rimando(300));
	/* Location lunga come quelle vere del server dei file (~1 KB) */
	char lunga[1600];
	int n = snprintf(lunga, sizeof(lunga), "https://release-assets.githubusercontent.com/p?jwt=");
	memset(lunga + n, 'A', sizeof(lunga) - (size_t)n - 1);
	lunga[sizeof(lunga) - 1] = '\0';
	CHECK(dw_scarico_rimando(&da, 1, lunga, strlen(lunga), &a) == DW_URL_OK);
	CHECK(strlen(a.percorso) == strlen(lunga) - strlen("https://release-assets.githubusercontent.com"));
}

TEST(test_scarico_intestazione)
{
	dw_scarico_risposta r;
	const char *ok = "HTTP/1.1 302 Found\r\nLocation: https://github.com/x\r\nContent-Length: 0\r\n"
	                 "Set-Cookie: a=b\r\n\r\ncorpo";
	CHECK(dw_scarico_intestazione(ok, strlen(ok), &r) == DW_OK);
	CHECK(r.status == 302);
	CHECK(r.content_length == 0);
	CHECK(r.location && r.location_len == 20 && memcmp(r.location, "https://github.com/x", 20) == 0);
	CHECK(r.lunghezza == strlen(ok) - 5);
	CHECK(!r.chunked && !r.compresso && !r.content_range);
	/* incompleta: servono altri byte, a ogni taglio */
	for (size_t k = 0; k < strlen(ok) - 5; k++)
		CHECK(dw_scarico_intestazione(ok, k, &r) == DW_ERR_BUFFER);
	/* solo LF, senza testo dopo il codice */
	const char *lf = "HTTP/1.0 200\nContent-length:  12 \nContent-Range: bytes 0-11/12\n\n";
	CHECK(dw_scarico_intestazione(lf, strlen(lf), &r) == DW_OK);
	CHECK(r.status == 200 && r.content_length == 12);
	CHECK(r.content_range && r.content_range_len == 13 && memcmp(r.content_range, "bytes 0-11/12", 13) == 0);
	/* Content-Length ripetuto: uguale va bene, diverso no */
	const char *cl2 = "HTTP/1.1 200 OK\r\nContent-Length: 5\r\ncontent-length: 5\r\n\r\n";
	CHECK(dw_scarico_intestazione(cl2, strlen(cl2), &r) == DW_OK && r.content_length == 5);
	const char *cl3 = "HTTP/1.1 200 OK\r\nContent-Length: 5\r\nContent-Length: 6\r\n\r\n";
	CHECK(dw_scarico_intestazione(cl3, strlen(cl3), &r) == DW_ERR_PARSE);
	const char *cl4 = "HTTP/1.1 200 OK\r\nContent-Length: +5\r\n\r\n";
	CHECK(dw_scarico_intestazione(cl4, strlen(cl4), &r) == DW_ERR_PARSE);
	const char *cl5 = "HTTP/1.1 200 OK\r\nContent-Length: 5, 5\r\n\r\n";
	CHECK(dw_scarico_intestazione(cl5, strlen(cl5), &r) == DW_ERR_PARSE);
	const char *cl6 = "HTTP/1.1 200 OK\r\nContent-Length: 1234567890123456789\r\n\r\n";
	CHECK(dw_scarico_intestazione(cl6, strlen(cl6), &r) == DW_ERR_PARSE);
	const char *cl7 = "HTTP/1.1 200 OK\r\nContent-Length : 5\r\n\r\n";
	CHECK(dw_scarico_intestazione(cl7, strlen(cl7), &r) == DW_ERR_PARSE);
	const char *loc2 = "HTTP/1.1 302 Found\r\nLocation: /a\r\nLocation: /b\r\n\r\n";
	CHECK(dw_scarico_intestazione(loc2, strlen(loc2), &r) == DW_ERR_PARSE);
	const char *piega = "HTTP/1.1 200 OK\r\nX-A: 1\r\n  continua\r\n\r\n";
	CHECK(dw_scarico_intestazione(piega, strlen(piega), &r) == DW_ERR_PARSE);
	const char *senza = "HTTP/1.1 200 OK\r\nriga senza due punti\r\n\r\n";
	CHECK(dw_scarico_intestazione(senza, strlen(senza), &r) == DW_ERR_PARSE);
	/* codifiche */
	const char *te = "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n";
	CHECK(dw_scarico_intestazione(te, strlen(te), &r) == DW_OK && r.chunked);
	const char *te2 = "HTTP/1.1 200 OK\r\nTransfer-Encoding: Identity\r\n\r\n";
	CHECK(dw_scarico_intestazione(te2, strlen(te2), &r) == DW_OK && !r.chunked);
	const char *ce = "HTTP/1.1 200 OK\r\nContent-Encoding: gzip\r\n\r\n";
	CHECK(dw_scarico_intestazione(ce, strlen(ce), &r) == DW_OK && r.compresso);
	const char *ce2 = "HTTP/1.1 200 OK\r\nContent-Encoding: identity\r\n\r\n";
	CHECK(dw_scarico_intestazione(ce2, strlen(ce2), &r) == DW_OK && !r.compresso);
	/* non HTTP o riga di stato sbagliata */
	CHECK(dw_scarico_intestazione("SSH-2.0", 7, &r) == DW_ERR_PARSE);
	CHECK(dw_scarico_intestazione("HTTP/2 200\r\n\r\n", 14, &r) == DW_ERR_PARSE);
	CHECK(dw_scarico_intestazione("HTTP/1.1 20x OK\r\n\r\n", 19, &r) == DW_ERR_PARSE);
	CHECK(dw_scarico_intestazione("HTTP/1.1 2000 OK\r\n\r\n", 20, &r) == DW_ERR_PARSE);
	CHECK(dw_scarico_intestazione("HTTP/1.1 099 X\r\n\r\n", 18, &r) == DW_ERR_PARSE);
	CHECK(dw_scarico_intestazione("HTT", 3, &r) == DW_ERR_BUFFER);
	CHECK(dw_scarico_intestazione("", 0, &r) == DW_ERR_BUFFER);
	CHECK(dw_scarico_intestazione(NULL, 0, &r) == DW_ERR_PARSE);
}

TEST(test_scarico_range)
{
	const char *cr = "bytes 100-1970/1971";
	size_t n = strlen(cr);
	/* 200: sempre da capo */
	CHECK(dw_scarico_range(200, 0, NULL, 0, 0) == DW_RANGE_DA_CAPO);
	CHECK(dw_scarico_range(200, 100, NULL, 0, 1971) == DW_RANGE_DA_CAPO);
	/* 206 giusto */
	CHECK(dw_scarico_range(206, 100, cr, n, 1971) == DW_RANGE_IN_CODA);
	CHECK(dw_scarico_range(206, 100, cr, n, 0) == DW_RANGE_IN_CODA);
	CHECK(dw_scarico_range(206, 100, "BYTES  100-1970/1971", 20, 1971) == DW_RANGE_IN_CODA);
	CHECK(dw_scarico_range(206, 100, "bytes 100-1970/*", 16, 0) == DW_RANGE_IN_CODA);
	/* 206 sbagliati */
	CHECK(dw_scarico_range(206, 0, cr, n, 1971) == DW_RANGE_ERRORE);        /* Range non chiesto */
	CHECK(dw_scarico_range(206, 100, NULL, 0, 1971) == DW_RANGE_ERRORE);    /* senza Content-Range */
	CHECK(dw_scarico_range(206, 99, cr, n, 1971) == DW_RANGE_ERRORE);       /* inizio diverso */
	CHECK(dw_scarico_range(206, 100, cr, n, 1972) == DW_RANGE_ERRORE);      /* totale diverso */
	CHECK(dw_scarico_range(206, 100, "bytes 100-1000/1971", 19, 1971) == DW_RANGE_ERRORE); /* non fino alla fine */
	CHECK(dw_scarico_range(206, 100, "bytes 100-99/1971", 17, 0) == DW_RANGE_ERRORE);
	CHECK(dw_scarico_range(206, 100, "bytes 100-1970/*", 16, 1971) == DW_RANGE_ERRORE);
	CHECK(dw_scarico_range(206, 100, "bytes=100-1970/1971", 19, 1971) == DW_RANGE_ERRORE);
	CHECK(dw_scarico_range(206, 100, "bytes 100-1970/1971 ", 20, 1971) == DW_RANGE_ERRORE);
	CHECK(dw_scarico_range(206, 100, "items 100-1970/1971", 19, 1971) == DW_RANGE_ERRORE);
	CHECK(dw_scarico_range(206, 100, "bytes -1970/1971", 16, 1971) == DW_RANGE_ERRORE);
	/* altri codici */
	CHECK(dw_scarico_range(416, 100, "bytes */1971", 12, 1971) == DW_RANGE_ERRORE);
	CHECK(dw_scarico_range(302, 0, NULL, 0, 0) == DW_RANGE_ERRORE);
	CHECK(dw_scarico_range(204, 0, NULL, 0, 0) == DW_RANGE_ERRORE);
}

TEST(test_scarico_dimensione)
{
	uint64_t lim = 0;
	bool es = false;
	/* dimensione dichiarata: Content-Length deve tornare */
	CHECK(dw_scarico_dimensione(0, 1000, 1000, 0, &lim, &es) == DW_SCARICO_FATTO && lim == 1000 && es);
	CHECK(dw_scarico_dimensione(400, 600, 1000, 0, &lim, &es) == DW_SCARICO_FATTO && lim == 600 && es);
	CHECK(dw_scarico_dimensione(0, 1001, 1000, 0, &lim, &es) == DW_SCARICO_TROPPO_GRANDE);
	CHECK(dw_scarico_dimensione(400, 601, 1000, 0, &lim, &es) == DW_SCARICO_TROPPO_GRANDE);
	CHECK(dw_scarico_dimensione(0, 999, 1000, 0, &lim, &es) == DW_SCARICO_DIMENSIONE);
	CHECK(dw_scarico_dimensione(1001, 0, 1000, 0, &lim, &es) == DW_SCARICO_TROPPO_GRANDE);
	/* senza Content-Length: fino alla chiusura, mai oltre */
	CHECK(dw_scarico_dimensione(0, -1, 1000, 0, &lim, &es) == DW_SCARICO_FATTO && lim == 1000 && es);
	CHECK(dw_scarico_dimensione(300, -1, 1000, 0, &lim, &es) == DW_SCARICO_FATTO && lim == 700 && es);
	/* dimensione sconosciuta: vale il massimo */
	CHECK(dw_scarico_dimensione(0, 50, 0, 100, &lim, &es) == DW_SCARICO_FATTO && lim == 50 && es);
	CHECK(dw_scarico_dimensione(0, 101, 0, 100, &lim, &es) == DW_SCARICO_TROPPO_GRANDE);
	CHECK(dw_scarico_dimensione(0, -1, 0, 100, &lim, &es) == DW_SCARICO_FATTO && lim == 100 && !es);
	CHECK(dw_scarico_dimensione(0, 0, 1000, 0, NULL, &es) == DW_SCARICO_PARAMETRI);
}

/* ------------------------------------------------------------ trasporto finto */

#define FINTE_MAX 8

typedef struct {
	const char *host;      /* host atteso */
	const char *risposta;  /* intestazione e corpo */
	size_t len;            /* 0 = strlen */
	size_t pezzo;          /* byte per lettura (0 = 7: pezzi piccoli per provare i tagli) */
	bool silenzio;         /* finita la risposta: attesa scaduta invece della chiusura */
	char richiesta[4096];  /* quella ricevuta */
	size_t pos;
	bool aperta, chiusa;
} finta_conn;

typedef struct {
	finta_conn c[FINTE_MAX];
	int n, usate;
	int letture;
	int annulla_dopo; /* annullamento chiesto dopo tante letture (0 = mai) */
	int domande;      /* chiamate ad annullato */
	int annulla_alla_domanda; /* annullamento dalla domanda numero tanti (0 = mai) */
	bool riserva;     /* la connessione "verifica" con le radici di riserva */
	bool apri_errore; /* apri risponde DW_ERR_CRYPTO */
} finto;

static dw_err f_apri(void *ctx, const char *host, uint16_t porta, int timeout_ms, void **conn, bool *ris)
{
	finto *f = (finto *)ctx;
	(void)timeout_ms;
	*conn = NULL;
	*ris = false;
	if (f->apri_errore)
		return DW_ERR_CRYPTO;
	if (f->usate >= f->n || porta != 443 || strcmp(host, f->c[f->usate].host) != 0)
		return DW_ERR_NETWORK; /* connessione non prevista: il test la vede nei controlli */
	finta_conn *c = &f->c[f->usate++];
	c->aperta = true;
	*conn = c;
	*ris = f->riserva;
	return DW_OK;
}

static dw_err f_scrivi(void *conn, const void *buf, size_t len)
{
	finta_conn *c = (finta_conn *)conn;
	size_t have = strlen(c->richiesta);
	if (have + len >= sizeof(c->richiesta))
		return DW_ERR_NETWORK;
	memcpy(c->richiesta + have, buf, len);
	c->richiesta[have + len] = '\0';
	return DW_OK;
}

static finto *g_finto; /* per contare le letture (annullamento) */

static int f_leggi(void *conn, void *buf, size_t cap, int timeout_ms)
{
	finta_conn *c = (finta_conn *)conn;
	(void)timeout_ms;
	g_finto->letture++;
	size_t len = c->len ? c->len : strlen(c->risposta);
	if (c->pos >= len)
		return c->silenzio ? DW_RECV_TIMEOUT : 0;
	size_t k = c->pezzo ? c->pezzo : 7;
	if (k > cap)
		k = cap;
	if (k > len - c->pos)
		k = len - c->pos;
	memcpy(buf, c->risposta + c->pos, k);
	c->pos += k;
	return (int)k;
}

static void f_chiudi(void *conn, bool notify)
{
	(void)notify;
	((finta_conn *)conn)->chiusa = true;
}

static bool f_annullato(void *ctx)
{
	finto *f = (finto *)ctx;
	f->domande++;
	if (f->annulla_alla_domanda > 0 && f->domande >= f->annulla_alla_domanda)
		return true;
	return f->annulla_dopo > 0 && f->letture >= f->annulla_dopo;
}

static dw_scarico_trasporto trasporto(finto *f)
{
	g_finto = f;
	dw_scarico_trasporto t = {f, f_apri, f_scrivi, f_leggi, f_chiudi, f_annullato};
	return t;
}

static void finta(finto *f, const char *host, const char *risposta)
{
	finta_conn *c = &f->c[f->n++];
	memset(c, 0, sizeof(*c));
	c->host = host;
	c->risposta = risposta;
}

/* tutte le connessioni aperte sono state chiuse */
static bool tutte_chiuse(const finto *f)
{
	for (int i = 0; i < f->usate; i++)
		if (!f->c[i].chiusa)
			return false;
	return true;
}

static const char FILE_PROVA[] = "test_scarico_tmp.bin";

static long leggi_file(const char *p, char *buf, size_t cap)
{
	FILE *f = fopen(p, "rb");
	if (!f)
		return -1;
	size_t n = fread(buf, 1, cap, f);
	fclose(f);
	return (long)n;
}

static void scrivi_file(const char *p, const char *testo, size_t n)
{
	FILE *f = fopen(p, "wb");
	if (f) {
		fwrite(testo, 1, n, f);
		fclose(f);
	}
}

static void sha_di(const char *s, size_t n, uint8_t out[DW_SHA256_SIZE]) { dw_sha256(s, n, out); }

/* il corpo del file finto: 26 lettere ripetute */
#define CORPO "abcdefghijklmnopqrstuvwxyzabcdefghijklmnopqrstuvwxyz0123456789" /* 62 byte */
#define CORPO_N 62

static const char R302_1[] = "HTTP/1.1 302 Found\r\nContent-Type: text/html; charset=utf-8\r\n"
                             "Location: https://github.com/o/r/releases/download/prova-4/dreamware-eboot.bin\r\n"
                             "Content-Length: 0\r\n\r\n";
static const char R302_2[] = "HTTP/1.1 302 Found\r\n"
                             "Location: https://release-assets.githubusercontent.com/github-production-release-asset/"
                             "1/2?sp=r&sig=abc%3D&rscd=attachment%3B+filename%3Ddreamware-eboot.bin\r\n"
                             "Content-Length: 0\r\n\r\n";
static const char R200[] = "HTTP/1.1 200 OK\r\nContent-Length: 62\r\nAccept-Ranges: bytes\r\n"
                           "Content-Type: application/octet-stream\r\n\r\n" CORPO;
static const char URL0[] = "https://github.com/o/r/releases/latest/download/dreamware-eboot.bin";
static const char ASSET[] = "release-assets.githubusercontent.com";

static dw_scarico_req req_file(const dw_scarico_trasporto *t, uint64_t dimensione)
{
	dw_scarico_req q;
	memset(&q, 0, sizeof(q));
	q.url = URL0;
	q.file = FILE_PROVA;
	q.dimensione = dimensione;
	q.trasporto = t;
	return q;
}

TEST(test_scarico_finto_rimandi)
{
	finto f;
	memset(&f, 0, sizeof(f));
	finta(&f, "github.com", R302_1);
	finta(&f, "github.com", R302_2);
	finta(&f, ASSET, R200);
	dw_scarico_trasporto t = trasporto(&f);
	dw_scarico_req q = req_file(&t, CORPO_N);
	dw_scarico_esito es;
	remove(FILE_PROVA);
	CHECK(dw_https_scarica(NULL, &q, &es) == DW_OK);
	CHECK(es.fine == DW_SCARICO_FATTO && es.completo);
	CHECK(es.n_passi == 3);
	CHECK(es.passi[0].status == 302 && es.passi[1].status == 302 && es.passi[2].status == 200);
	CHECK_STR(es.passi[2].host, ASSET);
	CHECK(es.ricevuti == CORPO_N && es.dimensione == CORPO_N && es.da == 0);
	CHECK(!es.ripreso && !es.ricominciato);
	uint8_t h[DW_SHA256_SIZE];
	sha_di(CORPO, CORPO_N, h);
	CHECK(memcmp(es.sha256, h, DW_SHA256_SIZE) == 0);
	char buf[256];
	CHECK(leggi_file(FILE_PROVA, buf, sizeof(buf)) == CORPO_N && memcmp(buf, CORPO, CORPO_N) == 0);
	/* le richieste: Host giusto, niente Range, user agent "Dreamware" e nient'altro di personale */
	const char *riga = "GET /o/r/releases/latest/download/dreamware-eboot.bin HTTP/1.1\r\n";
	CHECK(strncmp(f.c[0].richiesta, riga, strlen(riga)) == 0);
	CHECK(strstr(f.c[0].richiesta, "\r\nHost: github.com\r\n") != NULL);
	CHECK(strstr(f.c[0].richiesta, "\r\nUser-Agent: Dreamware\r\n") != NULL);
	CHECK(strstr(f.c[0].richiesta, "Accept-Encoding: identity\r\n") != NULL);
	CHECK(strstr(f.c[0].richiesta, "Range:") == NULL);
	CHECK(strstr(f.c[0].richiesta, "Cookie") == NULL);
	CHECK(strstr(f.c[2].richiesta, "\r\nHost: release-assets.githubusercontent.com\r\n") != NULL);
	CHECK(strstr(f.c[2].richiesta, "GET /github-production-release-asset/1/2?sp=r&sig=abc%3D&") != NULL);
	CHECK(tutte_chiuse(&f));
	/* pezzi grossi: tutto in una lettura (corpo arrivato insieme all'intestazione) */
	memset(&f, 0, sizeof(f));
	finta(&f, ASSET, R200);
	f.c[0].pezzo = 4096;
	q.url = "https://release-assets.githubusercontent.com/x";
	CHECK(dw_https_scarica(NULL, &q, &es) == DW_OK && es.completo && es.dimensione == CORPO_N);
	CHECK(memcmp(es.sha256, h, DW_SHA256_SIZE) == 0);
	remove(FILE_PROVA);
}

TEST(test_scarico_finto_rifiuti)
{
	finto f;
	dw_scarico_esito es;
	dw_scarico_trasporto t;
	dw_scarico_req q;
	/* indirizzo iniziale fuori elenco: nessuna connessione */
	memset(&f, 0, sizeof(f));
	t = trasporto(&f);
	q = req_file(&t, CORPO_N);
	q.url = "https://github.com.evil.com/x";
	CHECK(dw_https_scarica(NULL, &q, &es) == DW_ERR_REFUSED);
	CHECK(es.fine == DW_SCARICO_URL && es.url_esito == DW_URL_HOST && es.n_passi == 0 && f.usate == 0);
	q.url = "https://github.com@evil.com/x";
	CHECK(dw_https_scarica(NULL, &q, &es) == DW_ERR_REFUSED && es.url_esito == DW_URL_CHIOCCIOLA);
	/* rimando verso un server non ammesso: non ci si collega */
	static const char R_EVIL[] = "HTTP/1.1 302 Found\r\nLocation: https://evil.com/x\r\n\r\n";
	memset(&f, 0, sizeof(f));
	finta(&f, "github.com", R_EVIL);
	finta(&f, "evil.com", R200);
	t = trasporto(&f);
	q = req_file(&t, CORPO_N);
	CHECK(dw_https_scarica(NULL, &q, &es) == DW_ERR_REFUSED);
	CHECK(es.fine == DW_SCARICO_RIMANDO && es.url_esito == DW_URL_HOST && f.usate == 1 && tutte_chiuse(&f));
	/* rimando verso http */
	static const char R_HTTP[] = "HTTP/1.1 301 Moved\r\nLocation: http://github.com/x\r\n\r\n";
	memset(&f, 0, sizeof(f));
	finta(&f, "github.com", R_HTTP);
	t = trasporto(&f);
	q = req_file(&t, CORPO_N);
	CHECK(dw_https_scarica(NULL, &q, &es) == DW_ERR_REFUSED && es.url_esito == DW_URL_NON_HTTPS);
	/* rimando senza Location */
	static const char R_SENZA[] = "HTTP/1.1 302 Found\r\nContent-Length: 0\r\n\r\n";
	memset(&f, 0, sizeof(f));
	finta(&f, "github.com", R_SENZA);
	t = trasporto(&f);
	q = req_file(&t, CORPO_N);
	CHECK(dw_https_scarica(NULL, &q, &es) == DW_ERR_REFUSED && es.fine == DW_SCARICO_RIMANDO);
	/* quattro rimandi: si seguono i primi tre, il quarto no */
	static const char R_GIRO[] = "HTTP/1.1 302 Found\r\nLocation: /giro\r\n\r\n";
	memset(&f, 0, sizeof(f));
	for (int i = 0; i < 5; i++)
		finta(&f, "github.com", R_GIRO);
	t = trasporto(&f);
	q = req_file(&t, CORPO_N);
	CHECK(dw_https_scarica(NULL, &q, &es) == DW_ERR_REFUSED);
	CHECK(es.fine == DW_SCARICO_TROPPI_RIMANDI && es.n_passi == 4 && f.usate == 4 && tutte_chiuse(&f));
	/* codice HTTP inatteso */
	static const char R404[] = "HTTP/1.1 404 Not Found\r\nContent-Length: 9\r\n\r\nNot Found";
	memset(&f, 0, sizeof(f));
	finta(&f, "github.com", R404);
	t = trasporto(&f);
	q = req_file(&t, CORPO_N);
	CHECK(dw_https_scarica(NULL, &q, &es) == DW_ERR_REFUSED && es.fine == DW_SCARICO_HTTP && es.passi[0].status == 404);
	/* corpo chunked o compresso */
	static const char RCH[] = "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n3e\r\n" CORPO "\r\n0\r\n\r\n";
	memset(&f, 0, sizeof(f));
	finta(&f, "github.com", RCH);
	t = trasporto(&f);
	q = req_file(&t, CORPO_N);
	CHECK(dw_https_scarica(NULL, &q, &es) == DW_ERR_UNSUPPORTED && es.fine == DW_SCARICO_NON_SUPPORTATO);
	/* 206 senza Range chiesto */
	static const char R206[] = "HTTP/1.1 206 Partial Content\r\nContent-Length: 62\r\nContent-Range: bytes 0-61/62\r\n\r\n" CORPO;
	memset(&f, 0, sizeof(f));
	finta(&f, "github.com", R206);
	t = trasporto(&f);
	q = req_file(&t, CORPO_N);
	CHECK(dw_https_scarica(NULL, &q, &es) == DW_ERR_REFUSED && es.fine == DW_SCARICO_RANGE);
	/* intestazione malformata, o senza fine oltre il massimo */
	static const char RMAL[] = "HTTP/1.1 200 OK\r\nContent-Length: x\r\n\r\n";
	memset(&f, 0, sizeof(f));
	finta(&f, "github.com", RMAL);
	t = trasporto(&f);
	q = req_file(&t, CORPO_N);
	CHECK(dw_https_scarica(NULL, &q, &es) == DW_ERR_PARSE && es.fine == DW_SCARICO_RISPOSTA);
	char *enorme = (char *)malloc(DW_SCARICO_INTESTAZIONE_MAX + 100);
	if (enorme) {
		memcpy(enorme, "HTTP/1.1 200 OK\r\nX-Lungo: ", 26);
		memset(enorme + 26, 'x', DW_SCARICO_INTESTAZIONE_MAX + 100 - 27);
		enorme[DW_SCARICO_INTESTAZIONE_MAX + 99] = '\0';
		memset(&f, 0, sizeof(f));
		finta(&f, "github.com", enorme);
		f.c[0].pezzo = 4096;
		t = trasporto(&f);
		q = req_file(&t, CORPO_N);
		CHECK(dw_https_scarica(NULL, &q, &es) == DW_ERR_PARSE && es.fine == DW_SCARICO_RISPOSTA);
		free(enorme);
	}
	/* connessione non riuscita (certificato rifiutato anche con la riserva) */
	memset(&f, 0, sizeof(f));
	f.apri_errore = true;
	t = trasporto(&f);
	q = req_file(&t, CORPO_N);
	CHECK(dw_https_scarica(NULL, &q, &es) == DW_ERR_CRYPTO && es.fine == DW_SCARICO_RETE && es.n_passi == 1);
	/* richieste sbagliate */
	q = req_file(&t, CORPO_N);
	q.mem = (uint8_t *)es.sha256;
	q.mem_cap = sizeof(es.sha256);
	CHECK(dw_https_scarica(NULL, &q, &es) == DW_ERR_INVALID && es.fine == DW_SCARICO_PARAMETRI); /* file e memoria */
	q = req_file(NULL, CORPO_N);
	CHECK(dw_https_scarica(NULL, &q, &es) == DW_ERR_INVALID); /* niente radici né trasporto */
	q = req_file(&t, CORPO_N);
	q.user_agent = "Dreamware\r\nX-Altro: 1";
	CHECK(dw_https_scarica(NULL, &q, &es) == DW_ERR_INVALID);
	CHECK(dw_https_scarica(NULL, NULL, &es) == DW_ERR_INVALID);
	remove(FILE_PROVA);
}

TEST(test_scarico_finto_dimensioni)
{
	finto f;
	dw_scarico_esito es;
	dw_scarico_trasporto t;
	dw_scarico_req q;
	char buf[256];
	/* Content-Length più grande della dimensione dichiarata: niente scritto */
	memset(&f, 0, sizeof(f));
	finta(&f, ASSET, R200);
	t = trasporto(&f);
	q = req_file(&t, CORPO_N - 1);
	q.url = "https://release-assets.githubusercontent.com/x";
	CHECK(dw_https_scarica(NULL, &q, &es) == DW_ERR_BUFFER && es.fine == DW_SCARICO_TROPPO_GRANDE);
	CHECK(leggi_file(FILE_PROVA, buf, sizeof(buf)) == 0 && es.ricevuti == 0);
	/* Content-Length più piccolo: rifiutato */
	memset(&f, 0, sizeof(f));
	finta(&f, ASSET, R200);
	t = trasporto(&f);
	q = req_file(&t, CORPO_N + 1);
	q.url = "https://release-assets.githubusercontent.com/x";
	CHECK(dw_https_scarica(NULL, &q, &es) == DW_ERR_REFUSED && es.fine == DW_SCARICO_DIMENSIONE);
	/* senza Content-Length e con più byte del dichiarato: mai un byte in più nel file */
	static const char RSENZA[] = "HTTP/1.1 200 OK\r\nConnection: close\r\n\r\n" CORPO;
	memset(&f, 0, sizeof(f));
	finta(&f, ASSET, RSENZA);
	t = trasporto(&f);
	q = req_file(&t, 40);
	q.url = "https://release-assets.githubusercontent.com/x";
	CHECK(dw_https_scarica(NULL, &q, &es) == DW_ERR_BUFFER && es.fine == DW_SCARICO_TROPPO_GRANDE);
	CHECK(leggi_file(FILE_PROVA, buf, sizeof(buf)) == 40 && es.dimensione == 40);
	/* senza Content-Length, giusto: fino alla chiusura */
	memset(&f, 0, sizeof(f));
	finta(&f, ASSET, RSENZA);
	t = trasporto(&f);
	q = req_file(&t, CORPO_N);
	q.url = "https://release-assets.githubusercontent.com/x";
	CHECK(dw_https_scarica(NULL, &q, &es) == DW_OK && es.completo && es.dimensione == CORPO_N);
	/* senza Content-Length e dimensione sconosciuta: al massimo "massimo" */
	memset(&f, 0, sizeof(f));
	finta(&f, ASSET, RSENZA);
	t = trasporto(&f);
	q = req_file(&t, 0);
	q.url = "https://release-assets.githubusercontent.com/x";
	q.massimo = 10;
	CHECK(dw_https_scarica(NULL, &q, &es) == DW_ERR_BUFFER && es.dimensione == 10);
	CHECK(leggi_file(FILE_PROVA, buf, sizeof(buf)) == 10);
	/* byte dopo il corpo dichiarato (Content-Length 5): ignorati, non sono del file */
	static const char RCODA[] = "HTTP/1.1 200 OK\r\nContent-Length: 5\r\n\r\nabcdeXYZ";
	memset(&f, 0, sizeof(f));
	finta(&f, ASSET, RCODA);
	t = trasporto(&f);
	q = req_file(&t, 5);
	q.url = "https://release-assets.githubusercontent.com/x";
	CHECK(dw_https_scarica(NULL, &q, &es) == DW_OK && es.dimensione == 5);
	CHECK(leggi_file(FILE_PROVA, buf, sizeof(buf)) == 5 && memcmp(buf, "abcde", 5) == 0);
	/* chiusa a metà: corto, ma ciò che è arrivato resta (si riprende) */
	static const char RMETA[] = "HTTP/1.1 200 OK\r\nContent-Length: 62\r\n\r\nabcdefghijklmnopqrstuvwxyz";
	memset(&f, 0, sizeof(f));
	finta(&f, ASSET, RMETA);
	t = trasporto(&f);
	q = req_file(&t, CORPO_N);
	q.url = "https://release-assets.githubusercontent.com/x";
	CHECK(dw_https_scarica(NULL, &q, &es) == DW_ERR_NETWORK && es.fine == DW_SCARICO_CORTO);
	CHECK(es.dimensione == 26 && leggi_file(FILE_PROVA, buf, sizeof(buf)) == 26);
	/* attesa scaduta a metà */
	memset(&f, 0, sizeof(f));
	finta(&f, ASSET, RMETA);
	f.c[0].silenzio = true;
	t = trasporto(&f);
	q = req_file(&t, CORPO_N);
	q.url = "https://release-assets.githubusercontent.com/x";
	CHECK(dw_https_scarica(NULL, &q, &es) == DW_ERR_TIMEOUT && es.fine == DW_SCARICO_RETE);
	/* durata massima: 1 ms, con il server che tace */
	memset(&f, 0, sizeof(f));
	finta(&f, ASSET, "HTTP/1.1 200 OK\r\n");
	f.c[0].silenzio = true;
	t = trasporto(&f);
	q = req_file(&t, CORPO_N);
	q.url = "https://release-assets.githubusercontent.com/x";
	q.durata_max_ms = 1;
	CHECK(dw_https_scarica(NULL, &q, &es) == DW_ERR_TIMEOUT);
	remove(FILE_PROVA);
}

TEST(test_scarico_finto_ripresa)
{
	finto f;
	dw_scarico_esito es;
	dw_scarico_trasporto t;
	dw_scarico_req q;
	char buf[256];
	uint8_t h[DW_SHA256_SIZE];
	sha_di(CORPO, CORPO_N, h);
	/* primo giro fermato apposta dopo 20 byte (stop=N) */
	memset(&f, 0, sizeof(f));
	finta(&f, ASSET, R200);
	t = trasporto(&f);
	q = req_file(&t, CORPO_N);
	q.url = "https://release-assets.githubusercontent.com/x";
	q.stop_dopo = 20;
	remove(FILE_PROVA);
	CHECK(dw_https_scarica(NULL, &q, &es) == DW_ERR_CANCELLED && es.fine == DW_SCARICO_FERMATO);
	CHECK(es.ricevuti == 20 && leggi_file(FILE_PROVA, buf, sizeof(buf)) == 20 && tutte_chiuse(&f));
	/* ripresa: Range: bytes=20-, 206 giusto, in coda */
	static const char R206[] = "HTTP/1.1 206 Partial Content\r\nContent-Length: 42\r\n"
	                           "Content-Range: bytes 20-61/62\r\n\r\n" "uvwxyzabcdefghijklmnopqrstuvwxyz0123456789";
	memset(&f, 0, sizeof(f));
	finta(&f, "github.com", R302_2);
	finta(&f, ASSET, R206);
	t = trasporto(&f);
	q = req_file(&t, CORPO_N);
	q.riprendi = true;
	q.url = "https://github.com/o/r/releases/download/prova-4/dreamware-eboot.bin";
	CHECK(dw_https_scarica(NULL, &q, &es) == DW_OK && es.completo && es.ripreso && !es.ricominciato);
	CHECK(es.da == 20 && es.ricevuti == 42 && es.dimensione == CORPO_N);
	CHECK(memcmp(es.sha256, h, DW_SHA256_SIZE) == 0); /* anche i 20 byte già nel file */
	CHECK(strstr(f.c[0].richiesta, "\r\nRange: bytes=20-\r\n") != NULL); /* chiesto a ogni passo */
	CHECK(strstr(f.c[1].richiesta, "\r\nRange: bytes=20-\r\n") != NULL);
	CHECK(leggi_file(FILE_PROVA, buf, sizeof(buf)) == CORPO_N && memcmp(buf, CORPO, CORPO_N) == 0);
	/* file già tutto: nessuna richiesta, solo lo SHA-256 */
	memset(&f, 0, sizeof(f));
	t = trasporto(&f);
	q = req_file(&t, CORPO_N);
	q.riprendi = true;
	CHECK(dw_https_scarica(NULL, &q, &es) == DW_OK && es.completo && es.n_passi == 0 && f.usate == 0);
	CHECK(memcmp(es.sha256, h, DW_SHA256_SIZE) == 0 && es.ricevuti == 0 && es.da == CORPO_N);
	/* il server non riprende (200): da capo, il file si riscrive */
	scrivi_file(FILE_PROVA, "XXXXXXXXXX", 10);
	memset(&f, 0, sizeof(f));
	finta(&f, ASSET, R200);
	t = trasporto(&f);
	q = req_file(&t, CORPO_N);
	q.riprendi = true;
	q.url = "https://release-assets.githubusercontent.com/x";
	CHECK(dw_https_scarica(NULL, &q, &es) == DW_OK && es.ricominciato && !es.ripreso && es.da == 0);
	CHECK(strstr(f.c[0].richiesta, "\r\nRange: bytes=10-\r\n") != NULL);
	CHECK(memcmp(es.sha256, h, DW_SHA256_SIZE) == 0);
	CHECK(leggi_file(FILE_PROVA, buf, sizeof(buf)) == CORPO_N && memcmp(buf, CORPO, CORPO_N) == 0);
	/* 206 che comincia dal byte sbagliato: errore, il file non si tocca */
	scrivi_file(FILE_PROVA, CORPO, 20);
	static const char R206X[] = "HTTP/1.1 206 Partial Content\r\nContent-Length: 43\r\n"
	                            "Content-Range: bytes 19-61/62\r\n\r\n" "tuvwxyzabcdefghijklmnopqrstuvwxyz0123456789";
	memset(&f, 0, sizeof(f));
	finta(&f, ASSET, R206X);
	t = trasporto(&f);
	q = req_file(&t, CORPO_N);
	q.riprendi = true;
	q.url = "https://release-assets.githubusercontent.com/x";
	CHECK(dw_https_scarica(NULL, &q, &es) == DW_ERR_REFUSED && es.fine == DW_SCARICO_RANGE);
	CHECK(leggi_file(FILE_PROVA, buf, sizeof(buf)) == 20);
	/* 416 (link scaduto, file cambiato...): codice inatteso */
	static const char R416[] = "HTTP/1.1 416 Range Not Satisfiable\r\nContent-Range: bytes */62\r\n\r\n";
	memset(&f, 0, sizeof(f));
	finta(&f, ASSET, R416);
	t = trasporto(&f);
	q = req_file(&t, CORPO_N);
	q.riprendi = true;
	q.url = "https://release-assets.githubusercontent.com/x";
	CHECK(dw_https_scarica(NULL, &q, &es) == DW_ERR_REFUSED && es.fine == DW_SCARICO_HTTP);
	/* file più lungo della dimensione: da capo, senza Range */
	scrivi_file(FILE_PROVA, CORPO "in piu'", CORPO_N + 7);
	memset(&f, 0, sizeof(f));
	finta(&f, ASSET, R200);
	t = trasporto(&f);
	q = req_file(&t, CORPO_N);
	q.riprendi = true;
	q.url = "https://release-assets.githubusercontent.com/x";
	CHECK(dw_https_scarica(NULL, &q, &es) == DW_OK && es.ricominciato && es.da == 0);
	CHECK(strstr(f.c[0].richiesta, "Range:") == NULL);
	CHECK(leggi_file(FILE_PROVA, buf, sizeof(buf)) == CORPO_N);
	/* senza riprendi un file che c'è si riscrive da capo */
	scrivi_file(FILE_PROVA, CORPO, 20);
	memset(&f, 0, sizeof(f));
	finta(&f, ASSET, R200);
	t = trasporto(&f);
	q = req_file(&t, CORPO_N);
	q.url = "https://release-assets.githubusercontent.com/x";
	CHECK(dw_https_scarica(NULL, &q, &es) == DW_OK && es.da == 0 && strstr(f.c[0].richiesta, "Range:") == NULL);
	CHECK(leggi_file(FILE_PROVA, buf, sizeof(buf)) == CORPO_N);
	remove(FILE_PROVA);
}

TEST(test_scarico_finto_annulla_memoria)
{
	finto f;
	dw_scarico_esito es;
	dw_scarico_trasporto t;
	dw_scarico_req q;
	/* annullamento mentre i dati arrivano senza pause: si ferma alla lettura dopo */
	memset(&f, 0, sizeof(f));
	finta(&f, ASSET, R200);
	f.annulla_dopo = 17; /* l'intestazione (101 byte) arriva in 15 letture da 7 byte, poi il corpo */
	t = trasporto(&f);
	q = req_file(&t, CORPO_N);
	q.url = "https://release-assets.githubusercontent.com/x";
	CHECK(dw_https_scarica(NULL, &q, &es) == DW_ERR_CANCELLED && es.fine == DW_SCARICO_ANNULLATO);
	CHECK(es.ricevuti > 0 && es.ricevuti < CORPO_N && f.letture == 17 && tutte_chiuse(&f));
	/* annullamento durante l'intestazione */
	memset(&f, 0, sizeof(f));
	finta(&f, ASSET, R200);
	f.annulla_dopo = 5;
	t = trasporto(&f);
	CHECK(dw_https_scarica(NULL, &q, &es) == DW_ERR_CANCELLED && es.ricevuti == 0 && f.letture == 5);
	/* annullato prima di cominciare: nessuna connessione */
	memset(&f, 0, sizeof(f));
	finta(&f, ASSET, R200);
	f.annulla_dopo = 1;
	f.letture = 1;
	t = trasporto(&f);
	q = req_file(&t, CORPO_N);
	q.url = "https://release-assets.githubusercontent.com/x";
	CHECK(dw_https_scarica(NULL, &q, &es) == DW_ERR_CANCELLED && f.usate == 0);
	/* in memoria (manifesto): dimensione sconosciuta, al massimo mem_cap */
	uint8_t mem[64];
	static const char RMAN[] = "HTTP/1.1 200 OK\r\nContent-Length: 13\r\n\r\nformato=1\nx\n\n";
	memset(&f, 0, sizeof(f));
	finta(&f, "github.com", R302_2);
	finta(&f, ASSET, RMAN);
	f.riserva = true;
	t = trasporto(&f);
	memset(&q, 0, sizeof(q));
	q.url = "https://github.com/o/r/releases/latest/download/manifest.txt";
	q.mem = mem;
	q.mem_cap = sizeof(mem);
	q.trasporto = &t;
	CHECK(dw_https_scarica(NULL, &q, &es) == DW_OK && es.dimensione == 13 && memcmp(mem, "formato=1\nx\n\n", 13) == 0);
	CHECK(es.passi[0].con_riserva && es.passi[1].con_riserva);
	/* più grande della memoria: rifiutato prima di copiare */
	memset(&f, 0, sizeof(f));
	finta(&f, ASSET, R200);
	t = trasporto(&f);
	q.url = "https://release-assets.githubusercontent.com/manifest.sig";
	q.mem_cap = 61;
	CHECK(dw_https_scarica(NULL, &q, &es) == DW_ERR_BUFFER && es.fine == DW_SCARICO_TROPPO_GRANDE && es.dimensione == 0);
	/* senza Content-Length: si ferma a mem_cap */
	static const char RSENZA[] = "HTTP/1.1 200 OK\r\n\r\n" CORPO;
	memset(&f, 0, sizeof(f));
	finta(&f, ASSET, RSENZA);
	t = trasporto(&f);
	q.mem_cap = 50;
	CHECK(dw_https_scarica(NULL, &q, &es) == DW_ERR_BUFFER && es.dimensione == 50);
	/* memoria e ripresa insieme: no */
	q.riprendi = true;
	CHECK(dw_https_scarica(NULL, &q, &es) == DW_ERR_INVALID);
}

/* certificati di third_party/ca-certs/ota-ca.pem: le stesse nel file e nel programma */
#define RADICI 9

TEST(test_scarico_radici)
{
	CHECK(dw_scarico_radici_riserva_n() == RADICI);
	/* certs/ota-ca.pem è un nome dell'elenco chiuso: si aggiorna anche via OTA (non obbligatorio) */
	CHECK(dw_ota_nome_ammesso(DW_OTA_APP_DREAMWARE, DW_OTA_CANALE_STABILE, "certs/ota-ca.pem"));
	char asset[DW_OTA_ASSET_MAX];
	CHECK(dw_ota_nome_asset(DW_OTA_APP_DREAMWARE, DW_OTA_CANALE_PROVA, "certs/ota-ca.pem", asset, sizeof(asset)));
	CHECK_STR(asset, "dreamware-certs.ota-ca.pem");
	dw_scarico_tls t;
	/* solo la riserva compilata */
	CHECK(dw_scarico_tls_apri(&t, NULL) == DW_OK);
	CHECK(t.ca == NULL && t.riserva != NULL && dw_https_ca_count(t.riserva) == RADICI);
	dw_scarico_tls_chiudi(&t);
	/* file che manca: avviso, resta la riserva */
	CHECK(dw_scarico_tls_apri(&t, "non-esiste-ota-ca.pem") == DW_OK);
	CHECK(t.ca == NULL && t.riserva != NULL);
	dw_scarico_tls_chiudi(&t);
	/* il file vero: le stesse radici */
	CHECK(dw_scarico_tls_apri(&t, DW_TEST_OTA_CA_PEM) == DW_OK);
	CHECK(t.ca != NULL && dw_https_ca_count(t.ca) == RADICI && dw_https_ca_count(t.riserva) == RADICI);
	/* l'annullamento vale per tutte e due */
	CHECK(!dw_https_cancel_pending(t.ca) && !dw_https_cancel_pending(t.riserva));
	dw_scarico_tls_annulla(&t, NULL, NULL);
	dw_scarico_tls_chiudi(&t);
	CHECK(t.ca == NULL && t.riserva == NULL);
	/* PEM in memoria rotto */
	const char *rotto = "-----BEGIN CERTIFICATE-----\nAAAA\n-----END CERTIFICATE-----\n";
	CHECK(dw_https_new_pem(rotto, strlen(rotto), "prova") == NULL);
	CHECK(dw_https_new_pem(NULL, 0, NULL) == NULL);
}

static bool sempre(void *u)
{
	(void)u;
	return true;
}

TEST(test_scarico_radici_annulla)
{
	dw_scarico_tls t;
	CHECK(dw_scarico_tls_apri(&t, DW_TEST_OTA_CA_PEM) == DW_OK);
	dw_scarico_tls_annulla(&t, sempre, NULL);
	CHECK(dw_https_cancel_pending(t.ca) && dw_https_cancel_pending(t.riserva));
	/* con il TLS vero e l'annullamento già chiesto: nessuna connessione */
	dw_scarico_req q;
	memset(&q, 0, sizeof(q));
	q.url = "https://github.com/cli/cli/releases/latest";
	q.file = FILE_PROVA;
	dw_scarico_esito es;
	CHECK(dw_https_scarica(&t, &q, &es) == DW_ERR_CANCELLED && es.n_passi == 0);
	dw_scarico_tls_chiudi(&t);
	remove(FILE_PROVA);
}

/* ------------------------------------------------------------ revisione della tappa 3 */

TEST(test_scarico_finto_revisione)
{
	finto f;
	dw_scarico_esito es;
	dw_scarico_trasporto t;
	dw_scarico_req q;
	char buf[256];
	/* un 200 sbagliato a una ripresa (Content-Length che non torna): rifiutato prima di toccare il .part */
	static const char R200_CORTO[] = "HTTP/1.1 200 OK\r\nContent-Length: 61\r\n\r\n" CORPO;
	scrivi_file(FILE_PROVA, CORPO, 20);
	memset(&f, 0, sizeof(f));
	finta(&f, ASSET, R200_CORTO);
	t = trasporto(&f);
	q = req_file(&t, CORPO_N);
	q.riprendi = true;
	q.url = "https://release-assets.githubusercontent.com/x";
	CHECK(dw_https_scarica(NULL, &q, &es) == DW_ERR_REFUSED && es.fine == DW_SCARICO_DIMENSIONE);
	CHECK(leggi_file(FILE_PROVA, buf, sizeof(buf)) == 20 && memcmp(buf, CORPO, 20) == 0 && !es.ricominciato);
	/* lo stesso con un 200 più grande della dimensione */
	static const char R200_LUNGO[] = "HTTP/1.1 200 OK\r\nContent-Length: 63\r\n\r\n" CORPO "!";
	memset(&f, 0, sizeof(f));
	finta(&f, ASSET, R200_LUNGO);
	t = trasporto(&f);
	CHECK(dw_https_scarica(NULL, &q, &es) == DW_ERR_BUFFER && es.fine == DW_SCARICO_TROPPO_GRANDE);
	CHECK(leggi_file(FILE_PROVA, buf, sizeof(buf)) == 20);

	/* senza dimensione dichiarata un 206 dichiara la sua: Content-Length che non torna rifiutato */
	static const char R206_CORTO[] = "HTTP/1.1 206 Partial Content\r\nContent-Length: 5\r\n"
	                                 "Content-Range: bytes 20-61/62\r\n\r\nuvwxy";
	memset(&f, 0, sizeof(f));
	finta(&f, ASSET, R206_CORTO);
	t = trasporto(&f);
	q = req_file(&t, 0);
	q.riprendi = true;
	q.url = "https://release-assets.githubusercontent.com/x";
	CHECK(dw_https_scarica(NULL, &q, &es) == DW_ERR_REFUSED && es.fine == DW_SCARICO_DIMENSIONE && !es.completo);
	CHECK(leggi_file(FILE_PROVA, buf, sizeof(buf)) == 20);
	/* senza Content-Length: deve arrivare fino alla fine del Content-Range, chiusa prima = corto */
	static const char R206_CHIUSA[] = "HTTP/1.1 206 Partial Content\r\nContent-Range: bytes 20-61/*\r\n\r\nuvwxy";
	memset(&f, 0, sizeof(f));
	finta(&f, ASSET, R206_CHIUSA);
	t = trasporto(&f);
	CHECK(dw_https_scarica(NULL, &q, &es) == DW_ERR_NETWORK && es.fine == DW_SCARICO_CORTO);
	CHECK(leggi_file(FILE_PROVA, buf, sizeof(buf)) == 25);
	/* quello giusto: completo, 62 byte */
	scrivi_file(FILE_PROVA, CORPO, 20);
	static const char R206[] = "HTTP/1.1 206 Partial Content\r\nContent-Length: 42\r\n"
	                           "Content-Range: bytes 20-61/62\r\n\r\n" "uvwxyzabcdefghijklmnopqrstuvwxyz0123456789";
	memset(&f, 0, sizeof(f));
	finta(&f, ASSET, R206);
	t = trasporto(&f);
	CHECK(dw_https_scarica(NULL, &q, &es) == DW_OK && es.completo && es.ripreso && es.dimensione == CORPO_N);
	CHECK(leggi_file(FILE_PROVA, buf, sizeof(buf)) == CORPO_N && memcmp(buf, CORPO, CORPO_N) == 0);
	/* un 206 che dichiara più del massimo: rifiutato */
	scrivi_file(FILE_PROVA, CORPO, 20);
	memset(&f, 0, sizeof(f));
	finta(&f, ASSET, R206);
	t = trasporto(&f);
	q.massimo = 50;
	CHECK(dw_https_scarica(NULL, &q, &es) == DW_ERR_BUFFER && es.fine == DW_SCARICO_TROPPO_GRANDE);
	CHECK(leggi_file(FILE_PROVA, buf, sizeof(buf)) == 20);

	/* annullamento mentre si rilegge il .part per l'impronta: si chiede a ogni pezzo, il file resta */
	size_t grande = 200u * 1024u;
	char *pieno = (char *)malloc(grande);
	if (pieno) {
		memset(pieno, 'x', grande);
		scrivi_file(FILE_PROVA, pieno, grande);
		free(pieno);
	}
	memset(&f, 0, sizeof(f));
	finta(&f, ASSET, R200);
	f.annulla_alla_domanda = 2;
	t = trasporto(&f);
	q = req_file(&t, 300u * 1024u);
	q.riprendi = true;
	q.url = "https://release-assets.githubusercontent.com/x";
	CHECK(dw_https_scarica(NULL, &q, &es) == DW_ERR_CANCELLED && es.fine == DW_SCARICO_ANNULLATO);
	CHECK(f.usate == 0 && f.domande == 2); /* fermo al secondo pezzo, nessuna connessione */
	FILE *fp = fopen(FILE_PROVA, "rb");
	long lung = -1;
	if (fp) {
		if (fseek(fp, 0, SEEK_END) == 0)
			lung = ftell(fp);
		fclose(fp);
	}
	CHECK(lung == (long)grande);
	/* anche con il file già tutto (nessuna richiesta): annullato, non "fatto" */
	scrivi_file(FILE_PROVA, CORPO, CORPO_N);
	memset(&f, 0, sizeof(f));
	f.annulla_alla_domanda = 1;
	t = trasporto(&f);
	q = req_file(&t, CORPO_N);
	q.riprendi = true;
	CHECK(dw_https_scarica(NULL, &q, &es) == DW_ERR_CANCELLED && es.fine == DW_SCARICO_ANNULLATO && !es.completo);
	CHECK(leggi_file(FILE_PROVA, buf, sizeof(buf)) == CORPO_N);
	remove(FILE_PROVA);
}

/* Byte a gocce con il TLS vero (loopback): il "server" manda l'inizio di un record TLS da 4 KiB e poi un
 * byte ogni 30 ms. Mbed TLS richiama il bio finché il record è intero: l'attesa dell'handshake e
 * l'annullamento devono valere lo stesso (prima della revisione: fermo fino all'ultimo byte). */
typedef struct {
	dw_socket lis;
	volatile int stop;
} gocce_ctx;

static void gocce_server(void *arg)
{
	gocce_ctx *g = (gocce_ctx *)arg;
	dw_socket s = dw_tcp_accept(g->lis, NULL);
	if (!dw_sock_valid(s))
		return;
	static const uint8_t testa[6] = {0x16, 0x03, 0x03, 0x10, 0x00, 0x02}; /* handshake, 4096 byte, ServerHello */
	bool ok = dw_sock_send_all(s, testa, sizeof(testa)) == DW_OK;
	uint64_t fine = dw_time_ms() + 10000;
	static const uint8_t zero = 0;
	while (ok && !dw_flag_get(&g->stop) && dw_time_ms() < fine) {
		dw_sleep_ms(30);
		ok = dw_sock_send_all(s, &zero, 1) == DW_OK;
	}
	dw_sock_close(s);
}

static uint64_t g_gocce_annulla_alle;

static bool gocce_annulla(void *u)
{
	(void)u;
	return g_gocce_annulla_alle && dw_time_ms() >= g_gocce_annulla_alle;
}

/* dw_tls_open verso il server a gocce; *ms quanto ci ha messo */
static dw_err gocce_prova(dw_https *h, int timeout_ms, uint64_t annulla_dopo, uint32_t *ms)
{
	*ms = 0;
	gocce_ctx g;
	memset(&g, 0, sizeof(g));
	g.lis = dw_tcp_listen(0, 1);
	if (!dw_sock_valid(g.lis))
		return DW_ERR_UNKNOWN;
	dw_thread *th = dw_thread_start("dw_gocce", gocce_server, &g, 64 * 1024);
	if (!th) {
		dw_sock_close(g.lis);
		return DW_ERR_UNKNOWN;
	}
	uint64_t t0 = dw_time_ms();
	g_gocce_annulla_alle = annulla_dopo ? t0 + annulla_dopo : 0;
	dw_tls_conn *c = NULL;
	dw_err e = dw_tls_open(h, "127.0.0.1", dw_sock_local_port(g.lis), timeout_ms, &c, NULL);
	*ms = (uint32_t)(dw_time_ms() - t0);
	if (c)
		dw_tls_close(c, false);
	dw_flag_set(&g.stop, 1);
	dw_sock_close(g.lis); /* sblocca accept se la connessione non è mai arrivata */
	dw_thread_join(th);
	return e;
}

TEST(test_scarico_tls_gocce)
{
	CHECK(dw_net_init() == DW_OK);
	dw_scarico_tls t;
	CHECK(dw_scarico_tls_apri(&t, NULL) == DW_OK);
	if (!t.riserva) {
		dw_net_shutdown();
		return;
	}
	uint32_t ms = 0;
	/* attesa di 600 ms per connessione e handshake: scade anche se un byte arriva ogni 30 ms */
	dw_err e = gocce_prova(t.riserva, 600, 0, &ms);
	if (e != DW_ERR_TIMEOUT || ms >= 2000)
		fprintf(stderr, "  gocce, attesa: %s in %u ms\n", dw_err_str(e), (unsigned)ms);
	CHECK(e == DW_ERR_TIMEOUT && ms >= 500 && ms < 2000);
	/* annullamento dopo 300 ms con un'attesa lunga: fermo entro poco */
	dw_scarico_tls_annulla(&t, gocce_annulla, NULL);
	e = gocce_prova(t.riserva, 15000, 300, &ms);
	if (e != DW_ERR_CANCELLED || ms >= 1500)
		fprintf(stderr, "  gocce, annullamento: %s in %u ms\n", dw_err_str(e), (unsigned)ms);
	CHECK(e == DW_ERR_CANCELLED && ms >= 250 && ms < 1500);
	dw_scarico_tls_annulla(&t, NULL, NULL);
	dw_scarico_tls_chiudi(&t);
	dw_net_shutdown();
}
