/* SPDX-License-Identifier: AGPL-3.0-or-later */
#include "dw/https.h"
#include "dw/crypto.h"
#include "dw/http.h"
#include "dw/log.h"
#include "dw/net.h"

#include <mbedtls/ctr_drbg.h>
#include <mbedtls/error.h>
#include <mbedtls/net_sockets.h> /* solo i codici MBEDTLS_ERR_NET_* */
#include <mbedtls/platform_util.h>
#include <mbedtls/ssl.h>
#include <mbedtls/x509_crt.h>
#if defined(MBEDTLS_PSA_CRYPTO_C)
#include <psa/crypto.h>
#endif

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define DW_HTTPS_DEFAULT_TIMEOUT 15000
#define DW_HTTPS_CA_FILE_MAX (1024 * 1024)

struct dw_https {
	mbedtls_x509_crt ca;
	mbedtls_ctr_drbg_context drbg;
	mbedtls_ssl_config conf;
	int n_ca;
	dw_https_probe_fn probe; /* solo diagnosi (memoria e stack durante l'handshake) */
	void *probe_ctx;
	bool (*cancel)(void *user); /* annullamento delle connessioni in corso (dw_https_set_cancel) */
	void *cancel_user;
};

#define CANCEL_SLICE_MS 100 /* con l'annullamento attivo le attese si fanno a fette */

/* ------------------------------------------------------------ data e ora */

static bool is_leap(int y) { return (y % 4 == 0 && y % 100 != 0) || y % 400 == 0; }

/* Giorni dal 1970-01-01 (anni dal 1970 in poi, mese 1-12). */
static int64_t days_from_date(int y, int m, int d)
{
	static const int before[12] = {0, 31, 59, 90, 120, 151, 181, 212, 243, 273, 304, 334};
	int64_t days = 0;
	for (int k = 1970; k < y; k++)
		days += is_leap(k) ? 366 : 365;
	return days + before[m - 1] + (m > 2 && is_leap(y) ? 1 : 0) + d - 1;
}

int64_t dw_build_date_unix(const char *date)
{
	static const char months[] = "JanFebMarAprMayJunJulAugSepOctNovDec";
	if (!date || strlen(date) < 11)
		return -1;
	int m = 0, d = 0, y = 0;
	for (int i = 0; i < 12; i++)
		if (strncmp(date, months + 3 * i, 3) == 0)
			m = i + 1;
	if (m == 0 || sscanf(date + 3, "%d %d", &d, &y) != 2 || d < 1 || d > 31 || y < 1970 || y > 9999)
		return -1;
	return days_from_date(y, m, d) * 86400;
}

bool dw_clock_plausible(int64_t now_unix, int64_t build_unix)
{
	return build_unix <= 0 || now_unix >= build_unix - 86400;
}

bool dw_tls_flags_only_dates(uint32_t flags)
{
	const uint32_t dates = MBEDTLS_X509_BADCERT_EXPIRED | MBEDTLS_X509_BADCERT_FUTURE;
	return (flags & dates) != 0 && (flags & ~dates) == 0;
}

void dw_format_utc(int64_t t, char *out, size_t cap)
{
	static const int mdays[12] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
	if (!out || cap == 0)
		return;
	if (t < 0)
		t = 0;
	int64_t days = t / 86400;
	int secs = (int)(t % 86400);
	int y = 1970, m = 0;
	while (y < 9999 && days >= (is_leap(y) ? 366 : 365)) {
		days -= is_leap(y) ? 366 : 365;
		y++;
	}
	while (m < 11 && days >= mdays[m] + (m == 1 && is_leap(y) ? 1 : 0)) {
		days -= mdays[m] + (m == 1 && is_leap(y) ? 1 : 0);
		m++;
	}
	snprintf(out, cap, "%04d-%02d-%02d %02d:%02d UTC", y, m + 1, (int)days + 1, secs / 3600, secs / 60 % 60);
}

static int64_t g_clock_test_offset; /* solo prove: ora finta per il controllo qui sotto */

void dw_clock_set_test_offset(int64_t seconds) { g_clock_test_offset = seconds; }

int64_t dw_clock_now_unix(void) { return (int64_t)time(NULL) + g_clock_test_offset; }

/* Prima di ogni connessione: con un'ora che viene prima di questa versione di
 * Dreamware nessun certificato risulterebbe valido. Meglio dirlo subito e chiaro. */
static dw_err clock_check(void)
{
	int64_t now = dw_clock_now_unix();
	if (dw_clock_plausible(now, dw_build_date_unix(__DATE__)))
		return DW_OK;
	char today[32];
	dw_format_utc(now, today, sizeof(today));
	DW_LOGE("data e ora del dispositivo sbagliate: risulta %s, prima di questa versione di Dreamware "
	        "(%s); i certificati dei server non si possono controllare",
	        today, __DATE__);
	return DW_ERR_CLOCK;
}

static void log_mbedtls(const char *what, int err)
{
	char msg[160];
	mbedtls_strerror(err, msg, sizeof(msg));
	DW_LOGE("%s: %s (-0x%04x)", what, msg, (unsigned)-err);
}

/* Entropia per il generatore di Mbed TLS: la stessa fonte del resto di Dreamware. */
static int entropy_cb(void *ctx, unsigned char *out, size_t len)
{
	(void)ctx;
	return dw_random_bytes(out, len) == DW_OK ? 0 : MBEDTLS_ERR_CTR_DRBG_ENTROPY_SOURCE_FAILED;
}

/* Legge tutto il file aggiungendo un NUL (Mbed TLS lo vuole per il PEM). */
static unsigned char *read_whole_file(const char *path, size_t *len)
{
	FILE *f = fopen(path, "rb");
	if (!f)
		return NULL;
	unsigned char *buf = NULL;
	long size = -1;
	if (fseek(f, 0, SEEK_END) == 0)
		size = ftell(f);
	if (size > 0 && size <= DW_HTTPS_CA_FILE_MAX && fseek(f, 0, SEEK_SET) == 0) {
		buf = (unsigned char *)malloc((size_t)size + 1);
		if (buf && fread(buf, 1, (size_t)size, f) == (size_t)size) {
			buf[size] = '\0';
			*len = (size_t)size;
		} else {
			free(buf);
			buf = NULL;
		}
	}
	fclose(f);
	return buf;
}

/* pem: testo PEM con il NUL in pem[pem_len] (Mbed TLS lo vuole); nome: per il registro */
static dw_https *https_new(const unsigned char *pem, size_t pem_len, const char *nome)
{
	dw_https *h = (dw_https *)calloc(1, sizeof(*h));
	int r;
	if (!h)
		return NULL;
	mbedtls_x509_crt_init(&h->ca);
	mbedtls_ctr_drbg_init(&h->drbg);
	mbedtls_ssl_config_init(&h->conf);
#if defined(MBEDTLS_PSA_CRYPTO_C)
	/* richiesto da Mbed TLS 3.6 prima di ogni handshake */
	if (psa_crypto_init() != PSA_SUCCESS) {
		DW_LOGE("inizializzazione di PSA Crypto fallita");
		goto fail;
	}
#endif
	r = mbedtls_x509_crt_parse(&h->ca, pem, pem_len + 1);
	if (r < 0) {
		log_mbedtls("certificati CA non validi", r);
		goto fail;
	}
	if (r > 0)
		DW_LOGW("%d certificati CA di %s non letti", r, nome);
	for (const mbedtls_x509_crt *c = &h->ca; c && c->raw.len > 0; c = c->next)
		h->n_ca++;
	if (h->n_ca == 0) {
		DW_LOGE("nessun certificato CA in %s", nome);
		goto fail;
	}
	static const unsigned char pers[] = "dreamware-https";
	r = mbedtls_ctr_drbg_seed(&h->drbg, entropy_cb, NULL, pers, sizeof(pers) - 1);
	if (r != 0) {
		log_mbedtls("generatore casuale TLS", r);
		goto fail;
	}
	r = mbedtls_ssl_config_defaults(&h->conf, MBEDTLS_SSL_IS_CLIENT, MBEDTLS_SSL_TRANSPORT_STREAM,
	                                MBEDTLS_SSL_PRESET_DEFAULT);
	if (r != 0) {
		log_mbedtls("configurazione TLS", r);
		goto fail;
	}
	/* verifica del certificato del server obbligatoria: mai disattivarla */
	mbedtls_ssl_conf_authmode(&h->conf, MBEDTLS_SSL_VERIFY_REQUIRED);
	mbedtls_ssl_conf_ca_chain(&h->conf, &h->ca, NULL);
	mbedtls_ssl_conf_rng(&h->conf, mbedtls_ctr_drbg_random, &h->drbg);
	/* solo TLS 1.2: il server di autenticazione Sony rifiuta TLS 1.3 */
	mbedtls_ssl_conf_min_tls_version(&h->conf, MBEDTLS_SSL_VERSION_TLS1_2);
	mbedtls_ssl_conf_max_tls_version(&h->conf, MBEDTLS_SSL_VERSION_TLS1_2);
	return h;

fail:
	dw_https_free(h);
	return NULL;
}

dw_https *dw_https_new(const char *ca_pem_path)
{
	size_t pem_len = 0;
	unsigned char *pem = ca_pem_path ? read_whole_file(ca_pem_path, &pem_len) : NULL;
	if (!pem) {
		DW_LOGE("file dei certificati CA non leggibile: %s", ca_pem_path ? ca_pem_path : "(nessuno)");
		return NULL;
	}
	dw_https *h = https_new(pem, pem_len, ca_pem_path);
	free(pem);
	return h;
}

dw_https *dw_https_new_pem(const char *pem, size_t len, const char *nome)
{
	if (!pem || len == 0 || len > DW_HTTPS_CA_FILE_MAX)
		return NULL;
	/* copia con il NUL finale: il testo può non averlo (o averlo già, va bene lo stesso) */
	unsigned char *copia = (unsigned char *)malloc(len + 1);
	if (!copia)
		return NULL;
	memcpy(copia, pem, len);
	copia[len] = '\0';
	dw_https *h = https_new(copia, len, nome ? nome : "(certificati in memoria)");
	free(copia);
	return h;
}

void dw_https_free(dw_https *h)
{
	if (!h)
		return;
	mbedtls_ssl_config_free(&h->conf);
	mbedtls_ctr_drbg_free(&h->drbg);
	mbedtls_x509_crt_free(&h->ca);
	free(h);
}

int dw_https_ca_count(const dw_https *h) { return h ? h->n_ca : 0; }

void dw_https_set_probe(dw_https *h, dw_https_probe_fn fn, void *ctx)
{
	if (!h)
		return;
	h->probe = fn;
	h->probe_ctx = ctx;
}

void dw_https_set_cancel(dw_https *h, bool (*fn)(void *user), void *user)
{
	if (!h)
		return;
	h->cancel = fn;
	h->cancel_user = user;
}

static bool h_cancelled(const dw_https *h) { return h && h->cancel && h->cancel(h->cancel_user); }

bool dw_https_cancel_pending(const dw_https *h) { return h_cancelled(h); }

/* ------------------------------------------------------------ connessione */

typedef struct dw_tls_conn {
	dw_https *h;
	dw_socket s;
	int read_timeout_ms; /* attesa di ogni lettura: <0 infinita, 0 nessuna */
	/* revisione della tappa 3: scadenza assoluta della dw_tls_read o dell'handshake in corso (0 =
	 * nessuna), che vale anche con i byte a gocce, e la prossima domanda a cancel */
	uint64_t deadline;
	uint64_t cancel_at;
	mbedtls_ssl_context ssl;
	bool cancelled;      /* un'attesa è stata interrotta da dw_https_set_cancel */
	/* diagnosi di un certificato rifiutato (solo nomi di CA pubbliche e date) */
	int sent_by_server;   /* certificati mandati dal server */
	char leaf_issuer[96]; /* CN dell'emittente del certificato del server */
	/* il primo certificato della catena (dal server verso la CA) scaduto o non ancora
	 * valido: validità AAAA-MM-GG e profondità (0 = del server) */
	int date_depth;       /* -1 = nessuno */
	char date_from[12], date_to[12];
} tls_conn;

typedef struct {
	uint32_t dns_ms;     /* risoluzione del nome */
	uint32_t tcp_ms;     /* connessione TCP */
	uint32_t connect_ms; /* connessione TCP + handshake TLS */
} conn_times;

static void common_name(const mbedtls_x509_name *dn, char *out, size_t cap);

static void probe(const tls_conn *c)
{
	if (c->h && c->h->probe)
		c->h->probe(c->h->probe_ctx);
}

static void x509_date(const mbedtls_x509_time *t, char *out, size_t cap)
{
	snprintf(out, cap, "%04d-%02d-%02d", t->year, t->mon, t->day);
}

/* Chiamata da Mbed TLS per ogni certificato della catena (non cambia l'esito). */
static int verify_note(void *ctx, mbedtls_x509_crt *crt, int depth, uint32_t *flags)
{
	tls_conn *c = (tls_conn *)ctx;
	probe(c);
	if (depth == 0 && crt) {
		int n = 0;
		for (const mbedtls_x509_crt *p = crt; p && p->raw.len > 0; p = p->next)
			n++;
		c->sent_by_server = n;
		common_name(&crt->issuer, c->leaf_issuer, sizeof(c->leaf_issuer));
	}
	/* Mbed TLS chiama prima la CA e poi giù fino al server: si tiene il certificato con
	 * problemi di date più vicino al server (revisione della tappa 1: prima si mostravano
	 * sempre le date del certificato del server, anche se a scadere era un intermedio) */
	if (crt && flags && (*flags & (MBEDTLS_X509_BADCERT_EXPIRED | MBEDTLS_X509_BADCERT_FUTURE)) &&
	    (c->date_depth < 0 || depth < c->date_depth)) {
		c->date_depth = depth;
		x509_date(&crt->valid_from, c->date_from, sizeof(c->date_from));
		x509_date(&crt->valid_to, c->date_to, sizeof(c->date_to));
	}
	return 0;
}

static int bio_send(void *ctx, const unsigned char *buf, size_t len)
{
	tls_conn *c = (tls_conn *)ctx;
	probe(c);
	if (len > 16384)
		len = 16384;
	return dw_sock_send_all(c->s, buf, len) == DW_OK ? (int)len : MBEDTLS_ERR_NET_SEND_FAILED;
}

/* L'attesa è quella della connessione (read_timeout_ms), non quella della
 * configurazione condivisa: il WebSocket la cambia a ogni lettura.
 * Revisione della tappa 3: Mbed TLS richiama il bio finché un record (fino a 16 KB) o
 * l'handshake sono interi, quindi con i byte che arrivano a gocce un'attesa per chiamata non
 * scadeva mai e cancel non si chiedeva mai. Ora la scadenza (deadline) è una sola per tutta la
 * dw_tls_read o tutto l'handshake, e cancel si chiede al più ogni fetta anche se le fette non
 * restano mai vuote: prima di leggere, così nessun byte va perso. */
static int bio_recv_timeout(void *ctx, unsigned char *buf, size_t len, uint32_t timeout)
{
	tls_conn *c = (tls_conn *)ctx;
	(void)timeout;
	probe(c);
	int wait_ms = c->read_timeout_ms;
	if (c->deadline && wait_ms > 0) {
		uint64_t now = dw_time_ms();
		if (now >= c->deadline)
			return MBEDTLS_ERR_SSL_TIMEOUT;
		if (c->deadline - now < (uint64_t)wait_ms)
			wait_ms = (int)(c->deadline - now);
	}
	if (!c->h || !c->h->cancel || wait_ms == 0) {
		int r = dw_sock_recv_timeout(c->s, buf, len, wait_ms);
		if (r == DW_RECV_TIMEOUT)
			return MBEDTLS_ERR_SSL_TIMEOUT;
		if (r < 0)
			return MBEDTLS_ERR_NET_RECV_FAILED;
		return r;
	}
	/* con l'annullamento attivo: attese di 100 ms al massimo, e una domanda a cancel ogni fetta */
	uint64_t deadline = wait_ms > 0 ? dw_time_ms() + (uint64_t)wait_ms : 0;
	while (true) {
		uint64_t now = dw_time_ms();
		if (now >= c->cancel_at) {
			c->cancel_at = now + CANCEL_SLICE_MS;
			if (h_cancelled(c->h)) {
				c->cancelled = true;
				return MBEDTLS_ERR_SSL_TIMEOUT;
			}
		}
		int wait = (int)(c->cancel_at - now); /* fino alla prossima domanda: al massimo una fetta */
		if (deadline) {
			if (now >= deadline)
				return MBEDTLS_ERR_SSL_TIMEOUT;
			if (deadline - now < (uint64_t)wait)
				wait = (int)(deadline - now);
		}
		int r = dw_sock_recv_timeout(c->s, buf, len, wait);
		if (r == DW_RECV_TIMEOUT)
			continue;
		if (r < 0)
			return MBEDTLS_ERR_NET_RECV_FAILED;
		return r;
	}
}

/* Certificato rifiutato: il motivo nel log. Se il problema sono solo le date
 * (scaduto o non ancora valido) di solito l'ora del dispositivo è sbagliata. */
static dw_err verify_failed(tls_conn *c, const char *shown)
{
	char info[512];
	uint32_t flags = mbedtls_ssl_get_verify_result(&c->ssl);
	if (dw_tls_flags_only_dates(flags)) {
		char now[32], which[192];
		dw_format_utc(dw_clock_now_unix(), now, sizeof(now));
		if (c->date_depth > 0)
			snprintf(which, sizeof(which), "un certificato della catena di %s", shown);
		else
			snprintf(which, sizeof(which), "il certificato di %s", shown);
		const char *from = c->date_from[0] ? c->date_from : "?", *to = c->date_to[0] ? c->date_to : "?";
		if (flags & MBEDTLS_X509_BADCERT_FUTURE)
			DW_LOGE("%s risulta non ancora valido: data e ora del dispositivo indietro (ora: %s; il "
			        "certificato vale dal %s al %s)",
			        which, now, from, to);
		else /* revisione della tappa 1: l'ora qui è plausibile (controllata prima), quindi o è
		      * avanti o il certificato è scaduto davvero (per esempio un intermedio del file
		      * delle CA: serve un Dreamware aggiornato) */
			DW_LOGE("%s risulta scaduto: o data e ora del dispositivo sono avanti, o i certificati di "
			        "Dreamware vanno aggiornati (ora: %s; il certificato vale dal %s al %s)",
			        which, now, from, to);
		return DW_ERR_CLOCK;
	}
	if (mbedtls_x509_crt_verify_info(info, sizeof(info), "  ", flags) < 0)
		info[0] = '\0';
	size_t il = strlen(info);
	if (il > 0 && info[il - 1] == '\n')
		info[il - 1] = '\0';
	DW_LOGE("il certificato di %s NON è valido (connessione rifiutata):\n%s", shown, info);
	if (c->sent_by_server > 0)
		DW_LOGE("  il server ha mandato %d certificat%s; emittente del suo certificato: %s%s",
		        c->sent_by_server, c->sent_by_server == 1 ? "o" : "i",
		        c->leaf_issuer[0] ? c->leaf_issuer : "?",
		        c->sent_by_server == 1 ? " (catena senza intermedio)" : "");
	return DW_ERR_CRYPTO;
}

/* I passi di una connessione nel registro (debug), inizio e fine: se uno resta appeso si vede quale. Mai l'indirizzo. */
static dw_err passo_fine(const char *passo, uint64_t da, dw_err e)
{
	DW_LOGD("rete: %s: fine in %u ms: %s", passo, (unsigned)(dw_time_ms() - da), dw_err_str(e));
	return e;
}

static dw_err conn_open(dw_https *h, tls_conn *c, const char *host, uint16_t port, int timeout_ms,
                        conn_times *t)
{
	memset(t, 0, sizeof(*t));
	c->h = h;
	c->s = DW_INVALID_SOCKET;
	c->read_timeout_ms = timeout_ms;
	c->deadline = c->cancel_at = 0;
	c->cancelled = false;
	c->sent_by_server = 0;
	c->date_depth = -1;
	c->leaf_issuer[0] = c->date_from[0] = c->date_to[0] = '\0';
	mbedtls_ssl_init(&c->ssl);
	dw_err e = clock_check();
	if (e != DW_OK)
		return e;
	if (h_cancelled(h))
		return DW_ERR_CANCELLED;
	char shown[128];
	dw_host_for_log(host, shown, sizeof(shown));
	struct sockaddr_in addr;
	uint64_t t_dns = dw_time_ms();
	DW_LOGD("rete: dns: inizio (%s)", shown);
	e = passo_fine("dns", t_dns, dw_net_resolve_ipv4(host, port, &addr));
	if (e != DW_OK)
		return e;
	if (h_cancelled(h))
		return DW_ERR_CANCELLED;
	DW_LOGD("HTTPS: connessione a %s, porta %u", shown, port); /* l'IP no: è pubblico */

	uint64_t t0 = dw_time_ms();
	t->dns_ms = (uint32_t)(t0 - t_dns);
	dw_err why = DW_ERR_NETWORK;
	DW_LOGD("rete: connect: inizio");
	c->s = dw_tcp_connect_server(&addr, timeout_ms, h->cancel, h->cancel_user, &why);
	passo_fine("connect", t0, dw_sock_valid(c->s) ? DW_OK : why);
	memset(&addr, 0, sizeof(addr));
	if (!dw_sock_valid(c->s)) {
		if (why != DW_ERR_CANCELLED)
			DW_LOGE("connessione a %s, porta %u, non riuscita%s", shown, port,
			        why == DW_ERR_TIMEOUT ? " (scaduta)" : "");
		/* revisione della tappa 1: scaduta = DW_ERR_TIMEOUT, non un generico errore di rete */
		return why == DW_ERR_TIMEOUT || why == DW_ERR_CANCELLED ? why : DW_ERR_NETWORK;
	}
	t->tcp_ms = (uint32_t)(dw_time_ms() - t0);
	int r = mbedtls_ssl_setup(&c->ssl, &h->conf);
	if (r == 0)
		r = mbedtls_ssl_set_hostname(&c->ssl, host); /* SNI e controllo del nome */
	if (r != 0) {
		log_mbedtls("preparazione TLS", r);
		return DW_ERR_CRYPTO;
	}
	mbedtls_ssl_set_bio(&c->ssl, c, bio_send, NULL, bio_recv_timeout);
	mbedtls_ssl_set_verify(&c->ssl, verify_note, c);
	uint64_t deadline = t0 + (uint64_t)timeout_ms;
	c->deadline = deadline; /* revisione della tappa 3: vale anche dentro l'handshake (byte a gocce) */
	const uint64_t t_tls = dw_time_ms();
	c->cancel_at = t_tls + CANCEL_SLICE_MS;
	DW_LOGD("rete: tls: inizio");
	while ((r = mbedtls_ssl_handshake(&c->ssl)) != 0) {
		if (c->cancelled)
			return passo_fine("tls", t_tls, DW_ERR_CANCELLED);
		if ((r == MBEDTLS_ERR_SSL_WANT_READ || r == MBEDTLS_ERR_SSL_WANT_WRITE) &&
		    dw_time_ms() < deadline)
			continue;
		if (r == MBEDTLS_ERR_X509_CERT_VERIFY_FAILED)
			return passo_fine("tls", t_tls, verify_failed(c, shown));
		log_mbedtls("handshake TLS", r);
		return passo_fine("tls", t_tls,
		                  r == MBEDTLS_ERR_SSL_TIMEOUT || r == MBEDTLS_ERR_SSL_WANT_READ ? DW_ERR_TIMEOUT : DW_ERR_NETWORK);
	}
	passo_fine("tls", t_tls, DW_OK);
	c->deadline = 0; /* dw_https_do legge con le sue attese, dw_tls_read imposta la sua */
	t->connect_ms = (uint32_t)(dw_time_ms() - t0);
	return DW_OK;
}

static void conn_close(tls_conn *c, bool notify)
{
	const bool aperta = dw_sock_valid(c->s);
	const uint64_t t0 = dw_time_ms();
	if (aperta)
		DW_LOGD("rete: chiusura: inizio");
	if (notify)
		mbedtls_ssl_close_notify(&c->ssl);
	mbedtls_ssl_free(&c->ssl); /* azzera anche i buffer interni */
	if (aperta) {
		dw_sock_close(c->s);
		passo_fine("chiusura", t0, DW_OK);
	}
	c->s = DW_INVALID_SOCKET;
}

static int ssl_write_all(mbedtls_ssl_context *ssl, const unsigned char *p, size_t len)
{
	while (len > 0) {
		int r = mbedtls_ssl_write(ssl, p, len);
		if (r == MBEDTLS_ERR_SSL_WANT_READ || r == MBEDTLS_ERR_SSL_WANT_WRITE)
			continue;
		if (r < 0)
			return r;
		p += r;
		len -= (size_t)r;
	}
	return 0;
}

static bool ci_contains(const char *hay, const char *needle)
{
	size_t n = strlen(needle);
	for (; *hay; hay++) {
		size_t i = 0;
		while (i < n && hay[i]) {
			char a = hay[i], b = needle[i];
			if (a >= 'A' && a <= 'Z')
				a = (char)(a - 'A' + 'a');
			if (a != b)
				break;
			i++;
		}
		if (i == n)
			return true;
	}
	return false;
}

/* Risposta con DW_HTTP_MAX_HEADERS intestazioni o più: quelle oltre non entrano nella risposta, ma Transfer-Encoding e
 * Content-Length decidono dove finisce il corpo. Si rileggono tutte in un elenco lungo, preso e liberato qui, solo per
 * queste due: prima con 40 intestazioni il corpo arrivava con i numeri dei pezzi in mezzo (controllo 1.0, B6). false =
 * niente memoria. */
#define INTESTAZIONI_TUTTE 256
static bool intestazioni_oltre(const char *buf, size_t header_len, long *cl, bool *chunked)
{
	const char *riga = memchr(buf, '\n', header_len);
	if (!riga)
		return true;
	riga++;
	dw_http_header *h = (dw_http_header *)calloc(INTESTAZIONI_TUTTE, sizeof(*h));
	if (!h)
		return false;
	int n = dw_http_parse_header_lines(riga, header_len - (size_t)(riga - buf), h, INTESTAZIONI_TUTTE);
	const char *v = dw_http_header_get(h, n, "Content-Length");
	if (v && *v) {
		char *fine = NULL;
		long x = strtol(v, &fine, 10);
		*cl = fine != v && *fine == '\0' && x >= 0 ? x : -1;
	}
	v = dw_http_header_get(h, n, "Transfer-Encoding");
	*chunked = v && ci_contains(v, "chunked");
	if (*chunked)
		*cl = -1; /* RFC 9112: Transfer-Encoding vince su Content-Length */
	free(h);
	return true;
}

static void copy_tls_names(mbedtls_ssl_context *ssl, char *ver, size_t vcap, char *cs, size_t cscap)
{
	const char *v = mbedtls_ssl_get_version(ssl);
	const char *c = mbedtls_ssl_get_ciphersuite(ssl);
	dw_strlcpy(ver, v ? v : "?", vcap);
	dw_strlcpy(cs, c ? c : "?", cscap);
}

/* ------------------------------------------------------------ richiesta */

dw_err dw_https_do(dw_https *h, const dw_https_request *req, char *buf, size_t cap,
                   dw_https_response *resp)
{
	memset(resp, 0, sizeof(*resp));
	if (!h || !req || !req->method || !req->host || !req->path || !buf || cap < 64)
		return DW_ERR_INVALID;
	int timeout = req->timeout_ms > 0 ? req->timeout_ms : DW_HTTPS_DEFAULT_TIMEOUT;
	uint16_t port = req->port ? req->port : 443;

	/* intestazione della richiesta (contiene segreti: azzerata subito dopo l'invio) */
	const char *ua = req->user_agent ? req->user_agent : "Dreamware";
	size_t head_cap = 256 + strlen(req->method) + strlen(req->path) + strlen(req->host) + strlen(ua);
	for (int i = 0; i < req->n_headers; i++)
		head_cap += strlen(req->headers[i]) + 2;
	char *head = (char *)malloc(head_cap);
	if (!head)
		return DW_ERR_BUFFER;
	size_t hl = 0;
	int n = snprintf(head, head_cap,
	                 "%s %s HTTP/1.1\r\nHost: %s\r\nUser-Agent: %s\r\n"
	                 "Accept: application/json\r\nConnection: close\r\n",
	                 req->method, req->path, req->host, ua);
	bool ok = n > 0 && (size_t)n < head_cap;
	hl = ok ? (size_t)n : 0;
	for (int i = 0; ok && i < req->n_headers; i++) {
		n = snprintf(head + hl, head_cap - hl, "%s\r\n", req->headers[i]);
		ok = n > 0 && (size_t)n < head_cap - hl;
		hl += ok ? (size_t)n : 0;
	}
	if (ok && req->body) {
		/* niente %zu: lo snprintf della Vita non conosce "z" e scriveva un Content-Length
		 * rotto in tutte le POST (visto il 2026-12-09: Sony rispondeva 429 alla Vita e 400 al
		 * PC con la stessa richiesta) */
		n = snprintf(head + hl, head_cap - hl, "Content-Length: %lu\r\n", (unsigned long)req->body_len);
		ok = n > 0 && (size_t)n < head_cap - hl;
		hl += ok ? (size_t)n : 0;
	}
	if (ok) {
		n = snprintf(head + hl, head_cap - hl, "\r\n");
		ok = n > 0 && (size_t)n < head_cap - hl;
		hl += ok ? (size_t)n : 0;
	}
	if (!ok) {
		mbedtls_platform_zeroize(head, head_cap);
		free(head);
		return DW_ERR_BUFFER;
	}

	tls_conn c;
	conn_times ct;
	dw_err e = conn_open(h, &c, req->host, port, timeout, &ct);
	resp->connect_ms = ct.connect_ms;
	const uint64_t t_risposta = dw_time_ms();
	if (e == DW_OK) {
		DW_LOGD("rete: risposta: inizio");
		copy_tls_names(&c.ssl, resp->tls_version, sizeof(resp->tls_version), resp->ciphersuite,
		               sizeof(resp->ciphersuite));
		int r = ssl_write_all(&c.ssl, (const unsigned char *)head, hl);
		if (r == 0 && req->body && req->body_len)
			r = ssl_write_all(&c.ssl, (const unsigned char *)req->body, req->body_len);
		if (r != 0) {
			log_mbedtls("invio della richiesta HTTPS", r);
			e = passo_fine("risposta", t_risposta, DW_ERR_NETWORK);
		}
	}
	mbedtls_platform_zeroize(head, head_cap);
	free(head);
	if (e != DW_OK) {
		conn_close(&c, false);
		return e;
	}

	/* risposta: fino alla fine del corpo (Content-Length o chunked) o alla chiusura */
	dw_http_response *hr = (dw_http_response *)calloc(1, sizeof(*hr));
	if (!hr) {
		passo_fine("risposta", t_risposta, DW_ERR_BUFFER);
		conn_close(&c, true);
		return DW_ERR_BUFFER;
	}
	size_t have = 0;
	bool header_done = false, chunked = false;
	long cl = -1;
	uint64_t deadline = dw_time_ms() + (uint64_t)timeout;
	/* la scadenza vale anche dentro un record TLS che arriva a gocce: senza, ogni byte faceva ripartire l'attesa e un
	 * rinnovo PSN poteva durare ore (controllo 1.0, B2 e C3). Le risposte di Sony stanno in un record */
	c.deadline = deadline;
	while (true) {
		if (header_done) {
			size_t body_have = have - hr->header_len;
			if (cl >= 0 && body_have >= (size_t)cl)
				break;
			if (chunked && dw_http_dechunk(buf + hr->header_len, body_have, NULL, NULL) == DW_OK)
				break;
		}
		if (have + 1 >= cap) {
			e = DW_ERR_BUFFER;
			break;
		}
		if (dw_time_ms() > deadline) {
			e = DW_ERR_TIMEOUT;
			break;
		}
		int r = mbedtls_ssl_read(&c.ssl, (unsigned char *)buf + have, cap - 1 - have);
		if (c.cancelled) {
			e = DW_ERR_CANCELLED;
			break;
		}
		if (r == MBEDTLS_ERR_SSL_WANT_READ || r == MBEDTLS_ERR_SSL_WANT_WRITE)
			continue;
		if (r == 0 || r == MBEDTLS_ERR_SSL_PEER_CLOSE_NOTIFY)
			break; /* il server ha chiuso */
		if (r < 0) {
			if (r == MBEDTLS_ERR_SSL_TIMEOUT) {
				e = DW_ERR_TIMEOUT;
			} else {
				log_mbedtls("ricezione della risposta HTTPS", r);
				e = DW_ERR_NETWORK;
			}
			break;
		}
		have += (size_t)r;
		if (!header_done) {
			dw_err pe = dw_http_parse_response(buf, have, hr);
			if (pe == DW_ERR_BUFFER)
				continue;
			if (pe != DW_OK) {
				e = DW_ERR_PARSE;
				break;
			}
			header_done = true;
			cl = dw_http_content_length(hr);
			const char *te = dw_http_header_get(hr->headers, hr->n_headers, "Transfer-Encoding");
			chunked = te && ci_contains(te, "chunked");
			if (hr->n_headers == DW_HTTP_MAX_HEADERS && !intestazioni_oltre(buf, hr->header_len, &cl, &chunked)) {
				e = DW_ERR_BUFFER;
				break;
			}
			if (chunked)
				cl = -1; /* RFC 9112: Transfer-Encoding vince su Content-Length */
		}
	}
	passo_fine("risposta", t_risposta, e);
	conn_close(&c, true);

	if (e == DW_OK && !header_done)
		e = have ? DW_ERR_PARSE : DW_ERR_NETWORK;
	if (e == DW_OK) {
		char *body = buf + hr->header_len;
		size_t blen = have - hr->header_len;
		if (chunked) {
			if (dw_http_dechunk(body, blen, body, &blen) != DW_OK)
				e = DW_ERR_PARSE; /* corpo troncato o malformato */
		} else if (cl >= 0) {
			if (blen < (size_t)cl)
				e = DW_ERR_PARSE; /* chiusura prima della fine del corpo */
			else
				blen = (size_t)cl;
		}
		if (e == DW_OK) {
			body[blen] = '\0';
			resp->status = hr->status;
			resp->body = body;
			resp->body_len = blen;
			char shown[128];
			dw_host_for_log(req->host, shown, sizeof(shown));
			DW_LOGD("HTTPS %s %s: HTTP %d, corpo di %zu byte", req->method, shown, hr->status, blen);
		}
	}
	free(hr);
	if (e != DW_OK)
		mbedtls_platform_zeroize(buf, cap);
	return e;
}

/* ------------------------------------------------------------ solo handshake */

static void common_name(const mbedtls_x509_name *dn, char *out, size_t cap)
{
	char s[256];
	out[0] = '\0';
	if (mbedtls_x509_dn_gets(s, sizeof(s), dn) <= 0)
		return;
	const char *cn = strstr(s, "CN=");
	if (!cn) {
		dw_strlcpy(out, s, cap);
		return;
	}
	cn += 3;
	const char *end = strstr(cn, ", ");
	size_t n = end ? (size_t)(end - cn) : strlen(cn);
	if (n >= cap)
		n = cap - 1;
	memcpy(out, cn, n);
	out[n] = '\0';
}

dw_err dw_https_handshake(dw_https *h, const char *host, uint16_t port, int timeout_ms,
                          dw_tls_info *info)
{
	memset(info, 0, sizeof(*info));
	if (!h || !host)
		return DW_ERR_INVALID;
	tls_conn c;
	conn_times ct;
	dw_err e = conn_open(h, &c, host, port ? port : 443,
	                     timeout_ms > 0 ? timeout_ms : DW_HTTPS_DEFAULT_TIMEOUT, &ct);
	info->dns_ms = ct.dns_ms;
	info->tcp_ms = ct.tcp_ms;
	info->connect_ms = ct.connect_ms;
	if (e == DW_OK) {
		probe(&c); /* memoria con la connessione aperta */
		copy_tls_names(&c.ssl, info->tls_version, sizeof(info->tls_version), info->ciphersuite,
		               sizeof(info->ciphersuite));
#if defined(MBEDTLS_SSL_KEEP_PEER_CERTIFICATE)
		const mbedtls_x509_crt *peer = mbedtls_ssl_get_peer_cert(&c.ssl);
		if (peer)
			snprintf(info->server_valid_to, sizeof(info->server_valid_to), "%04d-%02d-%02d",
			         peer->valid_to.year, peer->valid_to.mon, peer->valid_to.day);
		for (; peer && peer->raw.len > 0 && info->chain_len < DW_TLS_CHAIN_MAX; peer = peer->next)
			common_name(&peer->subject, info->chain[info->chain_len++], sizeof(info->chain[0]));
#endif
	}
	conn_close(&c, e == DW_OK);
	return e;
}

/* ------------------------------------------------------------ connessione persistente */

dw_err dw_tls_open(dw_https *h, const char *host, uint16_t port, int timeout_ms, dw_tls_conn **out,
                   dw_tls_open_info *info)
{
	*out = NULL;
	if (info)
		memset(info, 0, sizeof(*info));
	if (!h || !host)
		return DW_ERR_INVALID;
	tls_conn *c = (tls_conn *)calloc(1, sizeof(*c));
	if (!c)
		return DW_ERR_BUFFER;
	conn_times ct;
	dw_err e = conn_open(h, c, host, port ? port : 443,
	                     timeout_ms > 0 ? timeout_ms : DW_HTTPS_DEFAULT_TIMEOUT, &ct);
	if (e != DW_OK) {
		conn_close(c, false);
		free(c);
		return e;
	}
	if (info) {
		info->connect_ms = ct.connect_ms;
		copy_tls_names(&c->ssl, info->tls_version, sizeof(info->tls_version), info->ciphersuite,
		               sizeof(info->ciphersuite));
	}
	*out = c;
	return DW_OK;
}

dw_err dw_tls_write(dw_tls_conn *c, const void *buf, size_t len)
{
	if (!c || !dw_sock_valid(c->s))
		return DW_ERR_INVALID;
	int r = ssl_write_all(&c->ssl, (const unsigned char *)buf, len);
	if (r != 0) {
		log_mbedtls("invio TLS", r);
		return DW_ERR_NETWORK;
	}
	return DW_OK;
}

int dw_tls_read(dw_tls_conn *c, void *buf, size_t cap, int timeout_ms)
{
	if (!c || !dw_sock_valid(c->s) || cap == 0)
		return -1;
	c->read_timeout_ms = timeout_ms < 0 ? -1 : timeout_ms;
	/* revisione della tappa 3: timeout_ms vale per tutta la lettura, anche con i byte a gocce */
	c->deadline = timeout_ms > 0 ? dw_time_ms() + (uint64_t)timeout_ms : 0;
	c->cancelled = false;
	while (true) {
		int r = mbedtls_ssl_read(&c->ssl, (unsigned char *)buf, cap);
		if (r > 0)
			return r;
		if (c->cancelled)
			return DW_RECV_TIMEOUT; /* attesa interrotta: per chi legge è come scaduta */
		if (r == 0 || r == MBEDTLS_ERR_SSL_PEER_CLOSE_NOTIFY)
			return 0;
		if (r == MBEDTLS_ERR_SSL_TIMEOUT)
			return DW_RECV_TIMEOUT;
		if (r == MBEDTLS_ERR_SSL_WANT_READ || r == MBEDTLS_ERR_SSL_WANT_WRITE)
			continue;
		log_mbedtls("ricezione TLS", r);
		return -1;
	}
}

bool dw_tls_cancelled(const dw_tls_conn *c) { return c && c->cancelled; }

void dw_tls_sblocca(dw_tls_conn *c)
{
	if (c)
		dw_sock_sblocca(c->s);
}

void dw_tls_close(dw_tls_conn *c, bool notify)
{
	if (!c)
		return;
	c->read_timeout_ms = 1000;
	conn_close(c, notify);
	free(c);
}
