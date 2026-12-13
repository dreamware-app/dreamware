/* SPDX-License-Identifier: AGPL-3.0-or-later
 * Tappa 2 del gioco fuori casa sulla Vita: parti pure e annullamenti della sequenza PSN
 * del core (dw/psn_push.h, dw/psn_connect.h), thread di servizio, annullamento di TCP,
 * HTTPS, RUDP e STUN. Nessun traffico verso Internet: solo indirizzi locali.
 */
#include "dw/https.h"
#include "dw/net.h"
#include "dw/psn_connect.h"
#include "dw/psn_push.h"
#include "dw/rudp.h"
#include "dw/stun.h"
#include "dw/thread.h"
#include "dwtest.h"

#include <stdlib.h>
#include <string.h>

/* ------------------------------------------------------------ righe di diagnosi */

typedef struct {
	char lines[8][128];
	bool err[8];
	int n;
} captured;

static void capture(void *user, bool error, const char *line)
{
	captured *c = (captured *)user;
	if (c->n < 8) {
		snprintf(c->lines[c->n], sizeof(c->lines[0]), "%s", line);
		c->err[c->n] = error;
	}
	c->n++;
}

TEST(test_psn_out_lines)
{
	captured cap;
	memset(&cap, 0, sizeof(cap));
	dw_psn_out o;
	dw_psn_out_init(&o, capture, &cap);
	dw_psn_say(&o, "uno %d", 1);
	CHECK(cap.n == 0); /* riga ancora in costruzione */
	dw_psn_say(&o, " e %s\n\ndue\n", "pezzo");
	CHECK(cap.n == 3);
	CHECK_STR(cap.lines[0], "uno 1 e pezzo");
	CHECK_STR(cap.lines[1], ""); /* riga vuota */
	CHECK_STR(cap.lines[2], "due");
	CHECK(!cap.err[0] && !cap.err[2]);
	/* una riga normale in costruzione non si mescola con un errore */
	dw_psn_say(&o, "metà");
	dw_psn_say_err(&o, "errore %zu\n", (size_t)7);
	CHECK(cap.n == 5);
	CHECK_STR(cap.lines[3], "metà");
	CHECK(!cap.err[3]);
	CHECK_STR(cap.lines[4], "errore 7");
	CHECK(cap.err[4]);
	dw_psn_say(&o, "senza a capo");
	dw_psn_out_flush(&o);
	CHECK(cap.n == 6);
	CHECK_STR(cap.lines[5], "senza a capo");
	dw_psn_out_flush(&o); /* niente in sospeso: niente riga */
	CHECK(cap.n == 6);
	/* riga più lunga del buffer della riga (640): spezzata in due, niente perso */
	char big[900];
	memset(big, 'x', sizeof(big) - 1);
	big[sizeof(big) - 1] = '\0';
	cap.n = 0;
	dw_psn_say(&o, "%s\n", big);
	CHECK(cap.n == 2 && strlen(cap.lines[0]) == 127); /* capture tiene 127 caratteri */
	char s[24];
	dw_psn_fmt_s(12345, s, sizeof(s));
	CHECK_STR(s, "12,3");
	dw_psn_fmt_s(999, s, sizeof(s));
	CHECK_STR(s, "0,9");
	CHECK_STR(dw_psn_yes_no(true), "sì");
}

/* ------------------------------------------------------------ esiti e nomi */

TEST(test_psnc_status_names)
{
	CHECK(dw_psnc_status_for(DW_OK, 200, DW_PSNC_PSN) == DW_PSNC_OK);
	CHECK(dw_psnc_status_for(DW_ERR_CANCELLED, 0, DW_PSNC_PSN) == DW_PSNC_CANCELLED);
	CHECK(dw_psnc_status_for(DW_ERR_CLOCK, 0, DW_PSNC_PSN) == DW_PSNC_CLOCK);
	CHECK(dw_psnc_status_for(DW_ERR_CRYPTO, 0, DW_PSNC_PSN) == DW_PSNC_CERT);
	CHECK(dw_psnc_status_for(DW_ERR_NETWORK, 0, DW_PSNC_PSN) == DW_PSNC_UNREACHABLE);
	CHECK(dw_psnc_status_for(DW_ERR_TIMEOUT, 0, DW_PSNC_PSN) == DW_PSNC_UNREACHABLE);
	CHECK(dw_psnc_status_for(DW_ERR_REFUSED, 401, DW_PSNC_PSN) == DW_PSNC_AUTH);
	CHECK(dw_psnc_status_for(DW_ERR_REFUSED, 403, DW_PSNC_PSN) == DW_PSNC_AUTH);
	CHECK(dw_psnc_status_for(DW_ERR_REFUSED, 500, DW_PSNC_PSN) == DW_PSNC_PSN);
	CHECK(dw_psnc_status_for(DW_ERR_PARSE, 200, DW_PSNC_NO_CONSOLE) == DW_PSNC_NO_CONSOLE);
	CHECK(dw_psnc_status_for(DW_ERR_BUFFER, 0, DW_PSNC_PSN) == DW_PSNC_ERROR);
	for (int p = DW_PSNC_PH_NONE; p <= DW_PSNC_PH_CLOSING; p++)
		CHECK(strcmp(dw_psnc_phase_name((dw_psnc_phase)p), "?") != 0);
	for (int s = DW_PSNC_OK; s <= DW_PSNC_ERROR; s++)
		CHECK(strcmp(dw_psnc_status_str((dw_psnc_status)s), "?") != 0);
	CHECK(strcmp(dw_err_str(DW_ERR_CANCELLED), "?") != 0);
	dw_psnc_opts o;
	dw_psnc_opts_default(&o);
	CHECK(o.goal == DW_PSNC_UNTIL_STREAM && o.stream_cfg.mtu == DW_STREAM_MTU_REMOTE && o.stream_cfg.width > 0);
	/* nomi scelti dall'utente (2026-12-09) */
	CHECK_STR(dw_psnc_phase_name(DW_PSNC_PH_STREAM), "Avvio lo streaming");
	CHECK_STR(dw_psnc_phase_name(DW_PSNC_PH_PUNCH_DATA), "Apro il canale dello streaming");
	CHECK_STR(dw_psnc_phase_name(DW_PSNC_PH_WAKE_AGAIN), "La PS5 non risponde ancora: riprovo");
}

/* Comando di avvio ripetuto: dopo 30 s senza risposta il secondo, in tutto 60 s dal primo. */
TEST(test_psnc_wake_plan)
{
	uint64_t until = 0;
	/* primo comando appena mandato: si aspetta fino a 30 s */
	CHECK(dw_psnc_wake_plan(0, 1, &until) == DW_PSNC_WAKE_WAIT && until == 30000);
	CHECK(dw_psnc_wake_plan(29999, 1, &until) == DW_PSNC_WAKE_WAIT && until == 30000);
	/* a 30 s senza risposta: secondo comando (una volta sola) */
	CHECK(dw_psnc_wake_plan(30000, 1, &until) == DW_PSNC_WAKE_RESEND);
	CHECK(dw_psnc_wake_plan(45000, 1, &until) == DW_PSNC_WAKE_RESEND); /* attesa uscita in ritardo */
	/* dopo il secondo: fino a 60 s dal primo, poi basta */
	CHECK(dw_psnc_wake_plan(30700, 2, &until) == DW_PSNC_WAKE_WAIT && until == 60000);
	CHECK(dw_psnc_wake_plan(59999, 2, &until) == DW_PSNC_WAKE_WAIT && until == 60000);
	CHECK(dw_psnc_wake_plan(60000, 2, &until) == DW_PSNC_WAKE_GIVE_UP);
	CHECK(dw_psnc_wake_plan(60000, 1, &until) == DW_PSNC_WAKE_GIVE_UP); /* mai un comando oltre i 60 s */
	CHECK(dw_psnc_wake_plan(90000, 3, &until) == DW_PSNC_WAKE_GIVE_UP);
	CHECK(dw_psnc_wake_plan(1000, 1, NULL) == DW_PSNC_WAKE_WAIT); /* until facoltativo */
	/* simulazione con un orologio finto: comandi mandati e fine dell'attesa */
	uint64_t now = 0;
	int sent = 1, resends = 0;
	for (int guard = 0; guard < 10; guard++) {
		dw_psnc_wake_step st = dw_psnc_wake_plan(now, sent, &until);
		if (st == DW_PSNC_WAKE_GIVE_UP)
			break;
		if (st == DW_PSNC_WAKE_RESEND) {
			sent++;
			resends++;
			now += 650; /* durata della POST */
			continue;
		}
		CHECK(until > now);
		now = until; /* la PS5 non risponde: l'attesa arriva in fondo */
	}
	CHECK(resends == 1 && sent == 2 && now == 60000);
}

/* ------------------------------------------------------------ thread */

typedef struct {
	volatile int stop;
	volatile int rounds;
	volatile int done;
} thr_ctx;

static void thr_main(void *arg)
{
	thr_ctx *t = (thr_ctx *)arg;
	while (!dw_flag_get(&t->stop)) {
		dw_flag_set(&t->rounds, dw_flag_get(&t->rounds) + 1);
		dw_sleep_ms(5);
	}
	dw_flag_set(&t->done, 1);
}

TEST(test_thread_flags)
{
	thr_ctx t;
	memset(&t, 0, sizeof(t));
	dw_thread *th = dw_thread_start("dw_test", thr_main, &t, 32 * 1024);
	CHECK(th != NULL);
	if (!th)
		return;
	uint64_t until = dw_time_ms() + 2000;
	while (dw_flag_get(&t.rounds) < 2 && dw_time_ms() < until)
		dw_sleep_ms(5);
	CHECK(dw_flag_get(&t.rounds) >= 2);
	dw_flag_set(&t.stop, 1);
	dw_thread_join(th);
	CHECK(dw_flag_get(&t.done) == 1);
	dw_thread_join(NULL);
	CHECK(dw_thread_start("dw_test", NULL, NULL, 0) == NULL);
}

/* ------------------------------------------------------------ annullamenti */

typedef struct {
	int calls;
	int after; /* risponde true dalla chiamata numero after (0 = subito) */
} cancel_ctx;

static bool cancel_after(void *user)
{
	cancel_ctx *c = (cancel_ctx *)user;
	return ++c->calls > c->after;
}

static dw_socket udp_local(struct sockaddr_in *addr)
{
	dw_socket s = dw_udp_open();
	if (!dw_sock_valid(s) || dw_sock_bind_any(s, 0) != DW_OK)
		return DW_INVALID_SOCKET;
	dw_addr_ipv4("127.0.0.1", dw_sock_local_port(s), addr);
	return s;
}

TEST(test_cancel_rudp_stun_tcp)
{
	CHECK(dw_net_init() == DW_OK);
	struct sockaddr_in ca, pa;
	dw_socket cli = udp_local(&ca), mute = udp_local(&pa); /* "console" che non risponde */
	CHECK(dw_sock_valid(cli) && dw_sock_valid(mute));
	if (!dw_sock_valid(cli) || !dw_sock_valid(mute))
		return;

	/* RUDP: senza annullamento l'handshake aspetterebbe 3 x 1 s */
	dw_rudp *r = (dw_rudp *)calloc(1, sizeof(*r));
	CHECK(r && dw_rudp_init(r, cli, &pa) == DW_OK);
	cancel_ctx cc = {0, 2};
	r->cancel = cancel_after;
	r->cancel_user = &cc;
	uint16_t remote = 0;
	uint64_t t0 = dw_time_ms();
	CHECK(dw_rudp_handshake(r, &remote) == DW_ERR_CANCELLED);
	uint64_t ms = dw_time_ms() - t0;
	CHECK(cc.calls == 3 && ms >= 200 && ms < 800); /* ~3 fette da 100 ms */
	free(r);

	/* STUN: idle che risponde true = annullato subito, senza aspettare il tetto */
	cancel_ctx sc = {0, 1};
	uint32_t ip = 0;
	uint16_t port = 0;
	t0 = dw_time_ms();
	CHECK(dw_stun_query_idle(cli, &pa, 3000, cancel_after, &sc, &ip, &port) == DW_ERR_CANCELLED);
	CHECK(dw_time_ms() - t0 < 1000 && sc.calls == 2);

	/* TCP verso una porta locale chiusa: annullata entro ~100 ms (o rifiutata prima) */
	dw_socket probe = dw_tcp_open();
	CHECK(dw_sock_valid(probe));
	dw_sock_bind_any(probe, 0);
	uint16_t closed_port = dw_sock_local_port(probe); /* legata ma non in ascolto */
	struct sockaddr_in to;
	dw_addr_ipv4("127.0.0.1", closed_port, &to);
	cancel_ctx tc = {0, 0};
	dw_err why = DW_OK;
	t0 = dw_time_ms();
	dw_socket s = dw_tcp_connect_server(&to, 5000, cancel_after, &tc, &why);
	CHECK(!dw_sock_valid(s));
	CHECK(why == DW_ERR_CANCELLED || why == DW_ERR_NETWORK);
	CHECK(dw_time_ms() - t0 < 1500);
	if (dw_sock_valid(s))
		dw_sock_close(s);
	dw_sock_close(probe);

	CHECK(dw_stun_default_count() >= 2);
	uint16_t sp = 0;
	CHECK(dw_stun_default_host(0, &sp) != NULL && sp != 0);
	CHECK(dw_stun_default_host(-1, NULL) == NULL && dw_stun_default_host(dw_stun_default_count(), NULL) == NULL);
	cancel_ctx none = {0, 0};
	struct sockaddr_in addrs[4];
	CHECK(dw_stun_resolve_defaults(addrs, 4, cancel_after, &none) == 0); /* annullato prima del DNS */
	dw_sock_close(cli);
	dw_sock_close(mute);
}

/* ------------------------------------------------------------ sequenza fermata prima della rete */

typedef struct {
	dw_err tokens_result;
	int tokens_calls;
	bool cancel;
	int phases[16];
	int n_phases;
	captured cap;
} seq_ctx;

static dw_err seq_tokens(void *user, dw_psn_tokens *t, bool force)
{
	seq_ctx *s = (seq_ctx *)user;
	(void)force;
	s->tokens_calls++;
	if (s->tokens_result == DW_OK) {
		/* token finti (mai mandati: la richiesta viene annullata prima della connessione) */
		snprintf(t->access_token, sizeof(t->access_token), "finto");
		snprintf(t->refresh_token, sizeof(t->refresh_token), "finto");
	}
	return s->tokens_result;
}

static bool seq_cancel(void *user) { return ((seq_ctx *)user)->cancel; }

static void seq_phase(void *user, dw_psnc_phase ph)
{
	seq_ctx *s = (seq_ctx *)user;
	if (s->n_phases < 16)
		s->phases[s->n_phases++] = (int)ph;
}

TEST(test_psnc_stops_before_network)
{
	CHECK(dw_net_init() == DW_OK);
	dw_https *h = dw_https_new(DW_TEST_CA_PEM);
	CHECK(h != NULL);
	if (!h)
		return;
	int active0 = dw_psnc_active();
	seq_ctx s;
	dw_psnc_opts o;

	/* opzioni incomplete: errore, niente callback */
	dw_psnc_opts_default(&o);
	dw_psnc *c = dw_psnc_new(&o);
	CHECK(c && dw_psnc_active() == active0 + 1);
	CHECK(dw_psnc_connect(c) == DW_ERR_INVALID && c->r.status == DW_PSNC_ERROR);
	dw_psnc_free(c);
	CHECK(dw_psnc_active() == active0);

	/* token rifiutati: accesso da rifare, fermo alla fase di accesso */
	memset(&s, 0, sizeof(s));
	s.tokens_result = DW_ERR_REFUSED;
	dw_psnc_opts_default(&o);
	o.https = h;
	o.tokens = seq_tokens;
	o.tokens_user = &s;
	o.console = "1"; /* posizione nell'elenco */
	o.goal = DW_PSNC_UNTIL_CTRL;
	o.user = &s;
	o.on_phase = seq_phase;
	o.cancel = seq_cancel;
	o.out = capture;
	o.out_user = &s.cap;
	c = dw_psnc_new(&o);
	CHECK(dw_psnc_connect(c) == DW_ERR_REFUSED);
	CHECK(c->r.status == DW_PSNC_AUTH && c->r.phase == DW_PSNC_PH_LOGIN && !c->have_watch && s.tokens_calls == 1);
	CHECK(s.n_phases == 1 && s.phases[0] == DW_PSNC_PH_LOGIN);
	dw_psnc_close(c, true);
	CHECK(s.phases[s.n_phases - 1] == DW_PSNC_PH_CLOSING);
	dw_psnc_report(c); /* senza canale push: niente righe */
	dw_psnc_free(c);

	/* ora sbagliata detta dal fornitore dei token */
	memset(&s, 0, sizeof(s));
	s.tokens_result = DW_ERR_CLOCK;
	o.tokens_user = &s;
	o.user = &s;
	o.out_user = &s.cap;
	c = dw_psnc_new(&o);
	dw_psnc_connect(c);
	CHECK(c->r.status == DW_PSNC_CLOCK);
	dw_psnc_free(c);

	/* annullato: la richiesta dell'elenco si ferma prima del DNS (niente rete) */
	memset(&s, 0, sizeof(s));
	s.tokens_result = DW_OK;
	s.cancel = true;
	o.tokens_user = &s;
	o.user = &s;
	o.out_user = &s.cap;
	c = dw_psnc_new(&o);
	uint64_t t0 = dw_time_ms();
	CHECK(dw_psnc_connect(c) == DW_ERR_CANCELLED);
	CHECK(dw_time_ms() - t0 < 1000);
	CHECK(c->r.status == DW_PSNC_CANCELLED && c->r.phase == DW_PSNC_PH_FIND && c->r.t_access >= 0 && !c->have_watch);
	CHECK(s.cap.n >= 1 && strstr(s.cap.lines[0], "Elenco PS5: non riuscita (annullato)") != NULL);
	dw_psnc_free(c);
	CHECK(dw_psnc_active() == active0);
	dw_https_free(h);
}
