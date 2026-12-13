/* SPDX-License-Identifier: AGPL-3.0-or-later
 * dwcli nat: "che rete è questa?" (passo 0b del gioco fuori casa). 4 richieste STUN:
 * 2 porte locali x 2 server pubblici, poi il tipo di NAT dedotto dalle porte.
 * L'indirizzo pubblico non si stampa per intero: solo i primi due numeri e la classe.
 */
#include "psn_cli.h"
#include "dw/common.h"
#include "dw/log.h"
#include "dw/net.h"
#include "dw/stun.h"

#include <stdio.h>
#include <string.h>

/* Server STUN pubblici noti: l'elenco sta nel core (dw_stun_default_host). Si usano i
 * primi due che rispondono, con indirizzi diversi. */
#define N_STUN_MAX 8

static const char *stun_host(int i) { return dw_stun_default_host(i, NULL); }

static uint16_t stun_port(int i)
{
	uint16_t p = 0;
	dw_stun_default_host(i, &p);
	return p;
}

static void print_mapping(const dw_stun_mapping *m, uint16_t local_port)
{
	if (!m->ok) {
		printf("nessuna risposta");
		return;
	}
	char pfx[24];
	dw_ipv4_prefix2(m->ip, pfx, sizeof(pfx));
	printf("%s porta %u%s", pfx, m->port, m->port == local_port ? " (uguale)" : "");
}

static void print_cgnat_line(uint32_t local_ip, uint32_t public_ip)
{
	dw_ip_class pc = dw_ipv4_class(public_ip);
	printf("  CGNAT                 : ");
	if (pc != DW_IP_PUBLIC)
		printf("dubbio: il server STUN vede un indirizzo %s (proxy o rete particolare?)\n",
		       dw_ip_class_str(pc));
	else if (local_ip && local_ip == public_ip)
		printf("no: il PC ha direttamente l'indirizzo pubblico\n");
	else if (local_ip && dw_ipv4_class(local_ip) == DW_IP_CGNAT)
		printf("sì: il PC ha un indirizzo 100.64-100.127.x.x, dato dal CGNAT dell'operatore\n");
	else
		printf("non si vede dal PC. Confronta i primi due numeri dell'IP pubblico\n"
		       "                          con l'indirizzo WAN/Internet mostrato dal router: se il\n"
		       "                          router mostra 100.64-100.127.x.x, 10.x.x.x o numeri\n"
		       "                          diversi, c'è CGNAT (o un doppio NAT). Con l'hotspot del\n"
		       "                          telefono il CGNAT c'è quasi sempre.\n");
}

int dw_cli_nat(int timeout_ms)
{
	printf("Prova del NAT con STUN (RFC 5389): 2 porte locali x 2 server pubblici.\n");

	int n_stun = dw_stun_default_count() < N_STUN_MAX ? dw_stun_default_count() : N_STUN_MAX;
	struct sockaddr_in addr[N_STUN_MAX];
	bool resolved[N_STUN_MAX];
	for (int i = 0; i < n_stun; i++)
		resolved[i] = dw_net_resolve_ipv4(stun_host(i), stun_port(i), &addr[i]) == DW_OK;

	dw_socket s[2] = {DW_INVALID_SOCKET, DW_INVALID_SOCKET};
	dw_nat_probe p;
	memset(&p, 0, sizeof(p));
	int rc = 1;
	for (int i = 0; i < 2; i++) {
		s[i] = dw_udp_open();
		if (!dw_sock_valid(s[i]) || dw_sock_bind_any(s[i], 0) != DW_OK) {
			fprintf(stderr, "Impossibile aprire un socket UDP.\n");
			goto out;
		}
		p.local_port[i] = dw_sock_local_port(s[i]);
	}

	/* IP locale verso Internet (nessun pacchetto inviato) */
	for (int i = 0; i < n_stun && !p.local_ip; i++) {
		uint32_t be = 0;
		if (resolved[i] && dw_net_local_ipv4_for(&addr[i], &be) == DW_OK)
			p.local_ip = ntohl(be);
	}

	/* prima porta: si scelgono i due server che rispondono */
	int chosen[2] = {-1, -1}, n_chosen = 0;
	for (int i = 0; i < n_stun && n_chosen < 2; i++) {
		if (!resolved[i]) {
			printf("  %s: nome non risolto\n", stun_host(i));
			continue;
		}
		if (n_chosen == 1 && addr[i].sin_addr.s_addr == addr[chosen[0]].sin_addr.s_addr)
			continue;
		dw_stun_mapping *m = &p.map[0][n_chosen];
		dw_err e = dw_stun_query(s[0], &addr[i], timeout_ms, &m->ip, &m->port);
		if (e == DW_OK) {
			m->ok = true;
			chosen[n_chosen++] = i;
		} else {
			printf("  %s:%u: %s\n", stun_host(i), stun_port(i),
			       e == DW_ERR_TIMEOUT ? "nessuna risposta" : dw_err_str(e));
		}
	}
	/* seconda porta: gli stessi server */
	for (int j = 0; j < n_chosen; j++) {
		dw_stun_mapping *m = &p.map[1][j];
		m->ok = dw_stun_query(s[1], &addr[chosen[j]], timeout_ms, &m->ip, &m->port) == DW_OK;
	}

	for (int j = 0; j < n_chosen; j++)
		printf("  server %d              : %s:%u\n", j + 1, stun_host(chosen[j]),
		       stun_port(chosen[j]));
	for (int i = 0; i < 2 && n_chosen > 0; i++) {
		printf("  porta locale %-5u    :", p.local_port[i]);
		for (int j = 0; j < n_chosen; j++) {
			printf("%s server %d -> ", j ? "  |" : "", j + 1);
			print_mapping(&p.map[i][j], p.local_port[i]);
		}
		printf("\n");
	}

	dw_nat_result r;
	dw_nat_classify(&p, &r);
	char pfx[24];
	printf("\nRisultato\n");
	printf("  tipo di NAT           : %s", dw_nat_type_str(r.type));
	switch (r.type) {
	case DW_NAT_EASY:
		printf(": la porta pubblica non cambia con la destinazione\n");
		break;
	case DW_NAT_SYMMETRIC:
		if (r.multiple_ips)
			printf(": anche l'indirizzo pubblico cambia con la destinazione\n");
		else
			printf(": porta pubblica diversa per ogni destinazione (passo %+d, %+d)\n",
			       r.port_delta[0], r.port_delta[1]);
		break;
	default:
		printf("\n");
	}
	if (r.responses > 0) {
		printf("  porta conservata      : %s (porta pubblica = locale in %d risposte su %d)\n",
		       r.preserved == r.responses ? "sì" : (r.preserved ? "in parte" : "no"), r.preserved,
		       r.responses);
		if (p.local_ip) {
			dw_ipv4_prefix2(p.local_ip, pfx, sizeof(pfx));
			printf("  IP locale del PC      : %s (%s)\n", pfx, dw_ip_class_str(dw_ipv4_class(p.local_ip)));
		}
		dw_ipv4_prefix2(r.public_ip, pfx, sizeof(pfx));
		printf("  IP pubblico           : %s (%s)%s\n", pfx, dw_ip_class_str(dw_ipv4_class(r.public_ip)),
		       r.multiple_ips ? ", più di uno" : "");
		print_cgnat_line(p.local_ip, r.public_ip);
	}

	printf("\nCosa vuol dire: ");
	switch (r.type) {
	case DW_NAT_NONE:
	case DW_NAT_EASY:
		printf("da questa rete il collegamento diretto con la PS5 di solito riesce.\n");
		break;
	case DW_NAT_SYMMETRIC:
		if (r.sequential)
			printf("collegamento diretto difficile. Le porte sembrano assegnate in sequenza:\n"
			       "indovinarle (port guessing, più tentativi) ha qualche speranza.\n");
		else
			printf("collegamento diretto molto difficile da questa rete, anche per l'app di Sony\n"
			       "(porte che sembrano casuali).\n");
		break;
	case DW_NAT_BLOCKED:
		printf("nessuna risposta. Questa rete blocca l'UDP (o i server STUN): qui il gioco\n"
		       "fuori casa non funzionerebbe.\n");
		break;
	case DW_NAT_INCONSISTENT:
		printf("le due porte locali danno risultati diversi: ripeti la prova.\n");
		break;
	case DW_NAT_UNKNOWN:
		printf("ha risposto un solo server: serve un secondo server per capire il tipo. Ripeti la prova.\n");
		break;
	}
	printf("Annota anche il Tipo NAT della PS5 (Impostazioni > Rete > Stato della connessione).\n");
	rc = 0;

out:
	for (int i = 0; i < 2; i++)
		if (dw_sock_valid(s[i]))
			dw_sock_close(s[i]);
	return rc;
}
