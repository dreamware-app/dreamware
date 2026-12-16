/* SPDX-License-Identifier: AGPL-3.0-or-later */
#include <string.h>

#include "dw/net.h"
#include "dw/rudp.h"
#include "dw/stream.h"
#include "dwtest.h"

/* Partita in corso verso una console muta (controllo 1.0, A2): dw_stream_poll torna DW_ERR_TIMEOUT solo dopo
 * DW_STREAM_SILENZIO_US senza pacchetti e col socket vuoto. Niente timer nel mezzo: nessun pacchetto parte. */
static void prepara(dw_stream *st, dw_socket console)
{
	memset(st, 0, sizeof(*st));
	st->sock = dw_udp_open();
	CHECK(dw_sock_valid(st->sock) && dw_sock_bind_any(st->sock, 0) == DW_OK);
	CHECK(dw_addr_ipv4("127.0.0.1", dw_sock_local_port(console), &st->addr) == DW_OK);
	st->state = DW_STREAM_RUNNING;
	uint64_t dopo = dw_time_ms() + 100000;
	st->next_feedback_ms = st->next_heartbeat_ms = st->next_congestion_ms = dopo;
	st->next_retransmit_ms = st->next_ctrl_ms = dopo;
}

TEST(test_stream_console_muta)
{
	CHECK(dw_net_init() == DW_OK);
	dw_socket console = dw_udp_open();
	CHECK(dw_sock_valid(console) && dw_sock_bind_any(console, 0) == DW_OK);
	static dw_stream st;

	/* nessun pacchetto ancora (rx_last_us = 0): non si chiude, anche se il silenzio è lungo */
	prepara(&st, console);
	CHECK(dw_stream_poll(&st, 20) == DW_OK);

	/* ultimo pacchetto 5 s fa: si gioca */
	prepara(&st, console);
	st.rx_last_us = dw_time_us() - 5000000u;
	CHECK(dw_stream_poll(&st, 20) == DW_OK);

	/* 11 s fa: collegamento perso */
	prepara(&st, console);
	st.rx_last_us = dw_time_us() - 11000000u;
	CHECK(dw_stream_poll(&st, 20) == DW_ERR_TIMEOUT);

	/* stessa cosa prima della partita (attesa del BANG): non è compito di questo controllo */
	prepara(&st, console);
	st.state = DW_STREAM_EXPECT_BANG;
	st.rx_last_us = dw_time_us() - 11000000u;
	CHECK(dw_stream_poll(&st, 20) == DW_OK);

	/* chi chiama è stato fermo (menu in gioco) ma la console ha scritto: prima si legge, poi niente allarme */
	prepara(&st, console);
	st.rx_last_us = dw_time_us() - 11000000u;
	struct sockaddr_in a;
	CHECK(dw_addr_ipv4("127.0.0.1", dw_sock_local_port(st.sock), &a) == DW_OK);
	uint8_t p[8] = {0x0f}; /* tipo sconosciuto: si conta e basta */
	CHECK(dw_sock_sendto(console, p, sizeof(p), &a) == (int)sizeof(p));
	CHECK(dw_stream_poll(&st, 20) == DW_OK);
	CHECK(st.other_packets == 1);
	CHECK(dw_time_us() - st.rx_last_us < 1000000u);

	dw_sock_close(st.sock);
	dw_sock_close(console);
}

/* Canale ctrl via Internet con gli invii che falliscono (controllo 1.0, A3): il frame resta in coda, ogni invio fallito
 * conta come un tentativo e la sessione si chiude solo dopo DW_RUDP_RESEND_MAX invii, non al primo errore. */
TEST(test_rudp_invio_fallito)
{
	CHECK(dw_net_init() == DW_OK);
	dw_socket s = dw_udp_open();
	CHECK(dw_sock_valid(s) && dw_sock_bind_any(s, 0) == DW_OK);
	struct sockaddr_in peer;
	CHECK(dw_addr_ipv4("127.0.0.1", 9, &peer) == DW_OK);
	static dw_rudp r;
	CHECK(dw_rudp_init(&r, s, &peer) == DW_OK);
	dw_sock_close(s); /* da qui ogni sendto fallisce */
	const uint8_t fr[8] = {0};
	CHECK(dw_rudp_send_frame(&r, fr, sizeof(fr)) == DW_OK);
	CHECK(dw_rudp_pending_count(&r) == 1 && r.send_errors == 1 && r.sent == 0);
	CHECK(dw_rudp_send_ack(&r, 1) != DW_OK); /* la conferma fallisce: session.c la conta e va avanti */
	int giri = 0;
	dw_err e = DW_OK;
	while (e == DW_OK && giri < 100) {
		for (int i = 0; i < DW_RUDP_QUEUE; i++)
			r.q[i].last_ms = 0; /* come se fossero passati 400 ms */
		e = dw_rudp_service(&r);
		giri++;
	}
	CHECK(e == DW_ERR_TIMEOUT);
	CHECK(giri == DW_RUDP_RESEND_MAX); /* 24 reinvii falliti, poi il 25° giro chiude */
	CHECK(r.send_errors == DW_RUDP_RESEND_MAX);
	CHECK(dw_rudp_pending_count(&r) == 0);
}
