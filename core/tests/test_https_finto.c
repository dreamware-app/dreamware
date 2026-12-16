/* SPDX-License-Identifier: AGPL-3.0-or-later
 * dw_https_do contro un server TLS finto su 127.0.0.1, con chiave e certificato creati qui (solo sul PC, nessuna rete
 * fuori dal computer): risposta con più di DW_HTTP_MAX_HEADERS intestazioni (controllo 1.0, B6) e risposta che arriva
 * un byte alla volta dentro un record TLS (B2 e C3). */
#include <stdio.h>
#include <string.h>
#include <time.h>

#include <mbedtls/ctr_drbg.h>
#include <mbedtls/entropy.h>
#include <mbedtls/net_sockets.h>
#include <mbedtls/pk.h>
#include <mbedtls/ssl.h>
#include <mbedtls/x509_crt.h>

#include "dw/https.h"
#include "dw/net.h"
#include "dw/thread.h"
#include "dwtest.h"

typedef struct {
	mbedtls_entropy_context ent;
	mbedtls_ctr_drbg_context drbg;
	mbedtls_pk_context key;
	mbedtls_x509_crt crt;
	unsigned char pem[2048];
	mbedtls_net_context ascolto;
	uint16_t porta;
	const char *risposta; /* mandata dopo aver letto la richiesta */
	int gocce_ms;         /* > 0: un byte TCP alla volta, con questa pausa, dopo l'handshake */
	bool handshake_fatto;
} finto;

/* contesto della connessione: il socket e il puntatore al server, uno dopo l'altro */
typedef struct {
	mbedtls_net_context net;
	finto *f;
} conn_finta;

static int bio_send(void *ctx, const unsigned char *buf, size_t len)
{
	conn_finta *c = (conn_finta *)ctx;
	if (c->f->gocce_ms > 0 && c->f->handshake_fatto) {
		dw_sleep_ms((unsigned)c->f->gocce_ms);
		return mbedtls_net_send(&c->net, buf, 1);
	}
	return mbedtls_net_send(&c->net, buf, len);
}

static int bio_recv(void *ctx, unsigned char *buf, size_t len)
{
	return mbedtls_net_recv(&((conn_finta *)ctx)->net, buf, len);
}

static void servi(void *arg)
{
	finto *f = (finto *)arg;
	conn_finta c;
	c.f = f;
	mbedtls_net_init(&c.net);
	if (mbedtls_net_accept(&f->ascolto, &c.net, NULL, 0, NULL) != 0)
		return;
	mbedtls_ssl_config conf;
	mbedtls_ssl_context ssl;
	mbedtls_ssl_config_init(&conf);
	mbedtls_ssl_init(&ssl);
	if (mbedtls_ssl_config_defaults(&conf, MBEDTLS_SSL_IS_SERVER, MBEDTLS_SSL_TRANSPORT_STREAM,
	                                MBEDTLS_SSL_PRESET_DEFAULT) == 0 &&
	    mbedtls_ssl_conf_own_cert(&conf, &f->crt, &f->key) == 0) {
		mbedtls_ssl_conf_rng(&conf, mbedtls_ctr_drbg_random, &f->drbg);
		mbedtls_ssl_conf_max_tls_version(&conf, MBEDTLS_SSL_VERSION_TLS1_2);
		if (mbedtls_ssl_setup(&ssl, &conf) == 0) {
			mbedtls_ssl_set_bio(&ssl, &c, bio_send, bio_recv, NULL);
			if (mbedtls_ssl_handshake(&ssl) == 0) {
				unsigned char req[2048];
				size_t n = 0;
				while (n < sizeof(req) - 1) { /* fino alla fine dell'intestazione: le richieste di prova sono GET */
					int r = mbedtls_ssl_read(&ssl, req + n, sizeof(req) - 1 - n);
					if (r <= 0)
						break;
					n += (size_t)r;
					req[n] = 0;
					if (strstr((const char *)req, "\r\n\r\n"))
						break;
				}
				f->handshake_fatto = true;
				const unsigned char *p = (const unsigned char *)f->risposta;
				size_t len = strlen(f->risposta);
				while (len) { /* un record solo: la risposta di prova sta in 16 KB */
					int r = mbedtls_ssl_write(&ssl, p, len);
					if (r <= 0)
						break; /* il cliente se n'è andato */
					p += r;
					len -= (size_t)r;
				}
				mbedtls_ssl_close_notify(&ssl);
			}
		}
	}
	mbedtls_ssl_free(&ssl);
	mbedtls_ssl_config_free(&conf);
	mbedtls_net_free(&c.net);
}

static bool prepara(finto *f)
{
	memset(f, 0, sizeof(*f));
	mbedtls_entropy_init(&f->ent);
	mbedtls_ctr_drbg_init(&f->drbg);
	mbedtls_pk_init(&f->key);
	mbedtls_x509_crt_init(&f->crt);
	mbedtls_net_init(&f->ascolto);
	if (mbedtls_ctr_drbg_seed(&f->drbg, mbedtls_entropy_func, &f->ent, NULL, 0) != 0 ||
	    mbedtls_pk_setup(&f->key, mbedtls_pk_info_from_type(MBEDTLS_PK_ECKEY)) != 0 ||
	    mbedtls_ecp_gen_key(MBEDTLS_ECP_DP_SECP256R1, mbedtls_pk_ec(f->key), mbedtls_ctr_drbg_random, &f->drbg) != 0)
		return false;
	/* certificato che firma se stesso, per "localhost", valido da ieri a fra un anno */
	mbedtls_x509write_cert w;
	mbedtls_x509write_crt_init(&w);
	mbedtls_x509write_crt_set_version(&w, MBEDTLS_X509_CRT_VERSION_3);
	mbedtls_x509write_crt_set_md_alg(&w, MBEDTLS_MD_SHA256);
	mbedtls_x509write_crt_set_subject_key(&w, &f->key);
	mbedtls_x509write_crt_set_issuer_key(&w, &f->key);
	char da[16], a[16];
	time_t ora = time(NULL);
	time_t ieri = ora - 86400, poi = ora + 365 * 86400;
	strftime(da, sizeof(da), "%Y%m%d%H%M%S", gmtime(&ieri));
	strftime(a, sizeof(a), "%Y%m%d%H%M%S", gmtime(&poi));
	const unsigned char seriale[1] = {1};
	bool ok = mbedtls_x509write_crt_set_subject_name(&w, "CN=localhost") == 0 &&
	          mbedtls_x509write_crt_set_issuer_name(&w, "CN=localhost") == 0 &&
	          mbedtls_x509write_crt_set_serial_raw(&w, (unsigned char *)seriale, sizeof(seriale)) == 0 &&
	          mbedtls_x509write_crt_set_validity(&w, da, a) == 0 &&
	          mbedtls_x509write_crt_set_basic_constraints(&w, 1, -1) == 0 &&
	          mbedtls_x509write_crt_pem(&w, f->pem, sizeof(f->pem), mbedtls_ctr_drbg_random, &f->drbg) == 0 &&
	          mbedtls_x509_crt_parse(&f->crt, f->pem, strlen((const char *)f->pem) + 1) == 0 &&
	          mbedtls_net_bind(&f->ascolto, "127.0.0.1", "0", MBEDTLS_NET_PROTO_TCP) == 0;
	mbedtls_x509write_crt_free(&w);
	if (ok)
		f->porta = dw_sock_local_port((dw_socket)f->ascolto.fd);
	return ok && f->porta;
}

static void libera(finto *f)
{
	mbedtls_net_free(&f->ascolto);
	mbedtls_x509_crt_free(&f->crt);
	mbedtls_pk_free(&f->key);
	mbedtls_ctr_drbg_free(&f->drbg);
	mbedtls_entropy_free(&f->ent);
}

/* Una richiesta al server finto: esito, corpo (in buf) e durata */
static dw_err chiedi(finto *f, int timeout_ms, char *buf, size_t cap, dw_https_response *resp, uint32_t *ms)
{
	dw_https *h = dw_https_new_pem((const char *)f->pem, strlen((const char *)f->pem), "prova");
	if (!h)
		return DW_ERR_CRYPTO;
	dw_thread *th = dw_thread_start("finto", servi, f, 256 * 1024);
	dw_https_request req;
	memset(&req, 0, sizeof(req));
	req.method = "GET";
	req.host = "localhost";
	req.port = f->porta;
	req.path = "/";
	req.timeout_ms = timeout_ms;
	uint64_t t0 = dw_time_ms();
	dw_err e = dw_https_do(h, &req, buf, cap, resp);
	*ms = (uint32_t)(dw_time_ms() - t0);
	if (th)
		dw_thread_join(th);
	dw_https_free(h);
	return e;
}

TEST(test_https_finto)
{
	CHECK(dw_net_init() == DW_OK);
	static finto f;
	static char buf[32768];
	static char risposta[8192];
	dw_https_response resp;
	uint32_t ms;

	/* B6: 40 intestazioni prima di Transfer-Encoding. Prima il corpo arrivava come "7\r\n{"a":1}\r\n0\r\n\r\n" */
	CHECK(prepara(&f));
	size_t n = (size_t)snprintf(risposta, sizeof(risposta), "HTTP/1.1 200 OK\r\n");
	for (int i = 0; i < 40; i++)
		n += (size_t)snprintf(risposta + n, sizeof(risposta) - n, "X-Prova-%d: %d\r\n", i, i);
	snprintf(risposta + n, sizeof(risposta) - n, "Transfer-Encoding: chunked\r\nConnection: close\r\n\r\n7\r\n{\"a\":1}\r\n0\r\n\r\n");
	f.risposta = risposta;
	dw_err e = chiedi(&f, 5000, buf, sizeof(buf), &resp, &ms);
	CHECK(e == DW_OK && resp.status == 200);
	CHECK(e == DW_OK && resp.body_len == 7 && strcmp(resp.body, "{\"a\":1}") == 0);
	libera(&f);

	/* lo stesso con Content-Length dopo la trentaduesima, e qualcosa in più dopo il corpo che non si deve leggere */
	CHECK(prepara(&f));
	n = (size_t)snprintf(risposta, sizeof(risposta), "HTTP/1.1 200 OK\r\n");
	for (int i = 0; i < 40; i++)
		n += (size_t)snprintf(risposta + n, sizeof(risposta) - n, "X-Prova-%d: %d\r\n", i, i);
	snprintf(risposta + n, sizeof(risposta) - n, "Content-Length: 7\r\nConnection: close\r\n\r\n{\"b\":2}di troppo");
	f.risposta = risposta;
	e = chiedi(&f, 5000, buf, sizeof(buf), &resp, &ms);
	CHECK(e == DW_OK && resp.body_len == 7 && strcmp(resp.body, "{\"b\":2}") == 0);
	libera(&f);

	/* B2 e C3: un byte ogni 20 ms dentro un record (circa 200 byte, 4 s). Con 1 s di attesa: scade entro poco più di 1 s;
	 * prima finiva dopo tutto il record */
	CHECK(prepara(&f));
	f.risposta = "HTTP/1.1 200 OK\r\nContent-Length: 120\r\nConnection: close\r\n\r\n"
	             "........................................................................................................................";
	f.gocce_ms = 20;
	e = chiedi(&f, 1000, buf, sizeof(buf), &resp, &ms);
	CHECK(e == DW_ERR_TIMEOUT);
	CHECK(ms < 2500);
	libera(&f);

	/* la stessa risposta a gocce con un'attesa larga arriva intera */
	CHECK(prepara(&f));
	f.risposta = "HTTP/1.1 200 OK\r\nContent-Length: 12\r\nConnection: close\r\n\r\nrisposta ok!";
	f.gocce_ms = 5;
	e = chiedi(&f, 15000, buf, sizeof(buf), &resp, &ms);
	CHECK(e == DW_OK && resp.body_len == 12 && strcmp(resp.body, "risposta ok!") == 0);
	libera(&f);
}
