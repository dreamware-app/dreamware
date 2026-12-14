/* SPDX-License-Identifier: AGPL-3.0-or-later
 * Dopo uno standby: la partita è ancora viva? Il Wi-Fi è tornato? (dw/risveglio.h) */
#include "dw/net.h"
#include "dw/risveglio.h"
#include "dw/thread.h"
#include "dwtest.h"

/* giri ogni 4 ms come il ciclo della partita; pps = pacchetti al secondo da quando_ms in poi.
 * Ritorna l'esito e quando è arrivato. */
static dw_rsv_esito giro(uint32_t parte, unsigned coda, unsigned pps, uint32_t quando_ms, uint32_t *ms)
{
	dw_risveglio r;
	const uint64_t t0 = 785980;
	dw_risveglio_inizia(&r, t0, 7);
	uint32_t n = parte + coda; /* quelli rimasti nel socket arrivano tutti insieme */
	for (uint32_t t = 0; t < 20000; t += 4) {
		uint32_t arrivati = t > quando_ms ? (t - quando_ms) * pps / 1000 : 0;
		dw_rsv_esito e = dw_risveglio_guarda(&r, t0 + t, n + arrivati, 7);
		if (e == DW_RSV_VIVA || e == DW_RSV_PERSA) {
			*ms = t;
			/* detto una volta sola */
			CHECK(dw_risveglio_guarda(&r, t0 + t + 4, n + arrivati + 100, 7) == DW_RSV_NIENTE);
			return e;
		}
		CHECK(e == DW_RSV_ASPETTA);
	}
	*ms = 0;
	return DW_RSV_NIENTE;
}

TEST(test_risveglio_partita)
{
	uint32_t ms;
	dw_risveglio r = {0};
	CHECK(dw_risveglio_guarda(&r, 1000, 5, 0) == DW_RSV_NIENTE); /* nessuno standby: niente da fare */

	/* standby breve, il Wi-Fi non è caduto: viva in poco più di mezzo secondo */
	CHECK(giro(1000, 0, 600, 0, &ms) == DW_RSV_VIVA && ms >= DW_RSV_CODA_MS && ms < 700);
	/* immagine ferma, 60 pacchetti al secondo: un attimo in più */
	CHECK(giro(1000, 0, 60, 0, &ms) == DW_RSV_VIVA && ms < 1000);
	/* la PS5 non manda più, ma nel socket c'erano 300 pacchetti di prima: non ingannano */
	CHECK(giro(1000, 300, 0, 0, &ms) == DW_RSV_PERSA && ms >= DW_RSV_MASSIMO_MS && ms < DW_RSV_MASSIMO_MS + 8);
	/* il Wi-Fi torna dopo 5 s e la PS5 c'è ancora */
	CHECK(giro(1000, 12, 600, 5000, &ms) == DW_RSV_VIVA && ms >= 5000 && ms < 5100);
	/* il contatore fa il giro durante il conto */
	CHECK(giro(0xFFFFFFF0u, 0, 600, 0, &ms) == DW_RSV_VIVA && ms < 700);

	/* un secondo standby ricomincia da capo */
	dw_risveglio_inizia(&r, 10000, 0);
	CHECK(dw_risveglio_guarda(&r, 10500, 100, 0) == DW_RSV_ASPETTA);
	dw_risveglio_inizia(&r, 19000, 0);
	CHECK(dw_risveglio_guarda(&r, 19100, 500, 0) == DW_RSV_ASPETTA);
	CHECK(dw_risveglio_guarda(&r, 20500, 500, 0) == DW_RSV_ASPETTA); /* 10,5 s dal primo, 1,5 dal secondo */
	CHECK(dw_risveglio_guarda(&r, 20504, 520, 0) == DW_RSV_VIVA);
	/* orologio che torna indietro: si aspetta, non si sbaglia */
	dw_risveglio_inizia(&r, 5000, 0);
	CHECK(dw_risveglio_guarda(&r, 4000, 0, 0) == DW_RSV_ASPETTA);

	/* standby vero: il Wi-Fi è caduto, non arriva niente e gli invii falliscono. Si chiude a 1 s, non a 10 */
	dw_risveglio_inizia(&r, 1000, 3);
	CHECK(dw_risveglio_guarda(&r, 1500, 900, 20) == DW_RSV_ASPETTA);
	CHECK(dw_risveglio_guarda(&r, 1999, 900, 40) == DW_RSV_ASPETTA);
	CHECK(dw_risveglio_guarda(&r, 2000, 900, 40) == DW_RSV_PERSA);
	/* invii falliti ma la PS5 manda ancora: un inciampo, non si chiude */
	dw_risveglio_inizia(&r, 1000, 3);
	CHECK(dw_risveglio_guarda(&r, 1500, 900, 20) == DW_RSV_ASPETTA);
	CHECK(dw_risveglio_guarda(&r, 2000, 905, 40) == DW_RSV_ASPETTA);
	CHECK(dw_risveglio_guarda(&r, 2100, 920, 40) == DW_RSV_VIVA);
	/* pochi invii falliti, già prima del risveglio: non bastano */
	dw_risveglio_inizia(&r, 1000, 30);
	CHECK(dw_risveglio_guarda(&r, 1500, 900, 34) == DW_RSV_ASPETTA && dw_risveglio_guarda(&r, 3000, 900, 34) == DW_RSV_ASPETTA);
}

TEST(test_risveglio_socket)
{
	CHECK(!dw_sock_vivo(DW_INVALID_SOCKET));
	dw_socket s = dw_udp_open();
	CHECK(dw_sock_valid(s));
	struct sockaddr_in io;
	CHECK(dw_sock_bind_any(s, 0) == DW_OK);
	CHECK(dw_sock_vivo(s)); /* vuoto */
	CHECK(dw_addr_ipv4("127.0.0.1", dw_sock_local_port(s), &io) == DW_OK);
	CHECK(dw_sock_sendto(s, "ciao", 4, &io) == 4);
	dw_sleep_ms(20);
	CHECK(dw_sock_vivo(s) && dw_sock_vivo(s)); /* un datagramma in attesa: guardare non lo toglie */
	char b[8];
	struct sockaddr_in da;
	CHECK(dw_sock_recvfrom_timeout(s, b, sizeof(b), &da, 200) == 4 && memcmp(b, "ciao", 4) == 0);
	CHECK(dw_sock_recvfrom_timeout(s, b, sizeof(b), &da, 0) == 0);
	CHECK(dw_sock_vivo(s)); /* di nuovo vuoto */
	dw_sock_close(s);
}

typedef struct {
	dw_socket s;
	int esito;
	volatile int finito;
} lettore;

static void leggi(void *arg)
{
	lettore *l = (lettore *)arg;
	char b[8];
	l->esito = dw_sock_recv_timeout(l->s, b, sizeof(b), -1); /* senza scadenza: come una lettura ferma dopo uno standby */
	dw_flag_set(&l->finito, 1);
}

/* Una lettura TCP ferma in un altro thread torna quando si sblocca il suo socket, e il socket risulta morto */
TEST(test_risveglio_sblocca)
{
	dw_sock_sblocca(DW_INVALID_SOCKET);
	dw_socket a = dw_tcp_listen(0, 1);
	CHECK(dw_sock_valid(a));
	lettore l = {.s = dw_tcp_connect("127.0.0.1", dw_sock_local_port(a), 2000)};
	dw_socket b = dw_tcp_accept(a, NULL);
	CHECK(dw_sock_valid(l.s) && dw_sock_valid(b));
	CHECK(dw_sock_vivo(l.s) && dw_sock_vivo(b));
	dw_thread *th = dw_thread_start("lettore", leggi, &l, 0);
	CHECK(th != NULL);
	dw_sleep_ms(50);
	CHECK(dw_flag_get(&l.finito) == 0);
	dw_sock_sblocca(l.s);
	dw_thread_join(th); /* se non si sbloccasse il test resterebbe qui */
	CHECK(l.esito <= 0); /* torna senza dati: su Windows come una scadenza, altrove come un errore */
	CHECK(!dw_sock_vivo(l.s));
	dw_sleep_ms(20);
	CHECK(!dw_sock_vivo(b)); /* e l'altro capo se ne accorge */
	dw_sock_close(l.s);
	dw_sock_close(a);
	dw_sock_close(b);
}

TEST(test_risveglio_wifi)
{
	const uint32_t mai = UINT32_MAX;
	/* ogni giorno: collegato, si parte subito */
	CHECK(dw_wifi_giudica(3, mai, true, 0) == DW_WIFI_PRONTO);
	/* spento o senza rete da un pezzo: si dice subito, come prima */
	CHECK(dw_wifi_giudica(0, mai, true, 0) == DW_WIFI_NO);
	CHECK(dw_wifi_giudica(-1, mai, true, 0) == DW_WIFI_NO);
	/* si sta collegando: si aspetta, con o senza risveglio, ma non per sempre */
	for (int st = 1; st <= 2; st++) {
		CHECK(dw_wifi_giudica(st, mai, true, 0) == DW_WIFI_ASPETTA);
		CHECK(dw_wifi_giudica(st, 3000, true, DW_WIFI_ATTESA_MS - 1) == DW_WIFI_ASPETTA);
		CHECK(dw_wifi_giudica(st, 3000, true, DW_WIFI_ATTESA_MS) == DW_WIFI_NO);
	}

	/* la sequenza misurata dopo uno standby vero: 3 finto per 1,7 s, poi 0, 1, 2, e 3 vero a 5,5 s */
	for (uint32_t ms = 0; ms < 8000; ms += 100) {
		int st = ms < 1700 ? 3 : ms < 2600 ? 0 : ms < 4000 ? 1 : ms < 5500 ? 2 : 3;
		dw_wifi_esito e = dw_wifi_giudica(st, ms, ms >= 1700, ms);
		CHECK(e == (ms < 5500 ? DW_WIFI_ASPETTA : DW_WIFI_PRONTO));
	}
	/* appena visto cadere e tornare non si aspetta oltre */
	CHECK(dw_wifi_giudica(3, 1000, true, 900) == DW_WIFI_PRONTO);
	/* il Wi-Fi non è mai caduto (standby di un attimo): pronto a 2,5 s */
	CHECK(dw_wifi_giudica(3, DW_WIFI_INCERTO_MS - 1, false, 0) == DW_WIFI_ASPETTA);
	CHECK(dw_wifi_giudica(3, DW_WIFI_INCERTO_MS, false, 0) == DW_WIFI_PRONTO);
	/* svegliata dove la rete non c'è: dopo 10 s si dice */
	CHECK(dw_wifi_giudica(0, DW_WIFI_RITORNO_MS - 1, true, 5000) == DW_WIFI_ASPETTA);
	CHECK(dw_wifi_giudica(0, DW_WIFI_RITORNO_MS, true, 5000) == DW_WIFI_NO);
}
