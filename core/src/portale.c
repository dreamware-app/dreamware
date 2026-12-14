/* SPDX-License-Identifier: AGPL-3.0-or-later */
#include "dw/portale.h"
#include "dw/log.h"
#include "dw/net.h"
#include "dw/scarico.h"
#include "dw/thread.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define PRT_ATTESA_MS 3000 /* collegamento e risposta, oltre al DNS */
#define PRT_CORPO_MIN 5    /* meno di così non è una pagina su cui fare l'accesso (come Android) */
#define PRT_BUF 8192

static const struct {
	const char *host, *percorso;
} SITI[] = {
	[DW_PRT_GITHUB] = {"github.com", "/"},
	[DW_PRT_GOOGLE] = {"connectivitycheck.gstatic.com", "/generate_204"},
};

dw_prt_risposta dw_prt_leggi(dw_prt_sito sito, const char *buf, size_t len)
{
	dw_scarico_risposta r;
	if (dw_scarico_intestazione(buf, len, &r) != DW_OK)
		return DW_PRT_MUTA; /* non finita, o non è HTTP */
	if (sito == DW_PRT_GOOGLE && r.status == 204)
		return DW_PRT_PULITA;
	if (dw_scarico_e_rimando(r.status)) {
		char dove[DW_URL_MAX];
		dw_url u;
		if (sito == DW_PRT_GITHUB && r.location && r.location_len < sizeof(dove)) {
			memcpy(dove, r.location, r.location_len);
			dove[r.location_len] = '\0';
			if (dw_url_scomponi(dove, &u) == DW_URL_OK && strcmp(u.schema, "https") == 0 && strcmp(u.host, "github.com") == 0)
				return DW_PRT_PULITA;
		}
		return DW_PRT_ACCESSO;
	}
	if (r.status == 511) /* "serve un accesso alla rete" (RFC 6585) */
		return DW_PRT_ACCESSO;
	if (r.status != 200)
		return DW_PRT_MUTA; /* un filtro o un errore: non si sa */
	return len - r.lunghezza >= PRT_CORPO_MIN ? DW_PRT_ACCESSO : DW_PRT_MUTA;
}

bool dw_prt_chiede_accesso(dw_prt_risposta a, dw_prt_risposta b)
{
	return a != DW_PRT_PULITA && b != DW_PRT_PULITA && (a == DW_PRT_ACCESSO || b == DW_PRT_ACCESSO);
}

typedef struct {
	dw_prt_sito sito;
	const char *host;
	uint16_t porta;
	dw_prt_risposta esito;
	char buf[PRT_BUF];
} sonda;

static void sonda_fai(void *arg)
{
	sonda *s = (sonda *)arg;
	s->esito = DW_PRT_MUTA;
	struct sockaddr_in a;
	if (dw_net_resolve_ipv4(s->host, s->porta, &a) != DW_OK)
		return;
	const uint64_t scade = dw_time_ms() + PRT_ATTESA_MS;
	dw_socket k = dw_tcp_connect_server(&a, PRT_ATTESA_MS, NULL, NULL, NULL);
	if (!dw_sock_valid(k))
		return;
	char q[256];
	int n = snprintf(q, sizeof(q), "GET %s HTTP/1.1\r\nHost: %s\r\nUser-Agent: Mozilla/5.0\r\nAccept: */*\r\nConnection: close\r\n\r\n",
	                 SITI[s->sito].percorso, SITI[s->sito].host);
	size_t len = 0;
	if (dw_sock_send_all(k, q, (size_t)n) == DW_OK) {
		for (;;) {
			const uint64_t ora = dw_time_ms();
			if (ora >= scade || len == sizeof(s->buf))
				break;
			int r = dw_sock_recv_timeout(k, s->buf + len, sizeof(s->buf) - len, (int)(scade - ora));
			if (r <= 0)
				break;
			len += (size_t)r;
			if (dw_prt_leggi(s->sito, s->buf, len) != DW_PRT_MUTA)
				break; /* basta così */
		}
	}
	dw_sock_close(k);
	s->esito = dw_prt_leggi(s->sito, s->buf, len);
}

bool dw_prt_controlla(const char *host_prova, uint16_t porta_prova)
{
	static const char *const NOMI[] = {"muta", "quella vera", "pagina di accesso"};
	const uint64_t t0 = dw_time_ms();
	sonda *s = (sonda *)calloc(2, sizeof(*s));
	if (!s)
		return false;
	for (int i = 0; i < 2; i++) {
		s[i].sito = i == 0 ? DW_PRT_GITHUB : DW_PRT_GOOGLE;
		s[i].host = host_prova ? host_prova : SITI[s[i].sito].host;
		s[i].porta = host_prova ? porta_prova : 80;
	}
	dw_thread *th = dw_thread_start("dw_portale", sonda_fai, &s[1], 32 * 1024);
	sonda_fai(&s[0]);
	if (th)
		dw_thread_join(th);
	else
		sonda_fai(&s[1]);
	const bool si = dw_prt_chiede_accesso(s[0].esito, s[1].esito);
	DW_LOGI("rete: risposta %s da GitHub, %s da Google in %u ms: %s", NOMI[s[0].esito], NOMI[s[1].esito],
	        (unsigned)(dw_time_ms() - t0), si ? "chiede un accesso" : "nessuna pagina di accesso");
	free(s);
	return si;
}
