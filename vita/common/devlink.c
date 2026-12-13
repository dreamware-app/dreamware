/* SPDX-License-Identifier: AGPL-3.0-or-later
 * Solo nella build di sviluppo (vita/CMakeLists.txt): la pubblica non apre nessuna porta. */
#include "devlink.h"

#include "dw/log.h"
#include "dw/net.h"
#include "dw/ping.h"
#include "dw/probe.h"

#include <psp2/kernel/cpu.h>
#include <psp2/kernel/threadmgr.h>
#include <psp2/net/netctl.h>

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <sys/time.h>

#define MAX_CLIENTS 3          /* PC collegati insieme (es. un registro lungo e i comandi) */
#define WAIT_IDLE_MS 1000      /* nessun PC: la rete si ricontrolla almeno ogni secondo */
#define WAIT_CLIENT_MS 20      /* PC collegati: le righe nuove partono entro 20 ms */
#define NET_CHECK_MS 1000
#define STALL_MS 8000          /* un PC che non riceve niente da 8 s, con righe in attesa: chiuso */
#define ACCEPT_ERRORS_MAX 5    /* errori di fila della porta: si riapre */
#define QUIT_FLUSH_MS 150      /* in uscita: tempo per mandare le ultime righe */
#define CLIENT_SNDBUF (16 * 1024)

/* diagnosi dei blocchi: dove si trova il server (0 attesa, 1 invio, 2 ricezione, 3 lock, 4 stato del Wi-Fi da sceNetCtl,
 * 5 porta che si apre o si chiude) */
static volatile int g_srv_where;
static volatile uint32_t g_srv_loops;
static volatile bool g_quit, g_stop, g_client, g_reopen;
static volatile uint32_t g_echo_count;
static char g_cmd[128]; /* casella dei comandi, sotto il lock del registro (dwl_lock) */
static bool g_cmd_ready;

static void post_command(const char *cmd)
{
	bool ok = false;
	dwl_lock();
	if (!g_cmd_ready) {
		dw_strlcpy(g_cmd, cmd, sizeof(g_cmd));
		g_cmd_ready = true;
		ok = true;
	}
	dwl_unlock();
	if (!ok)
		DW_LOGW("comando ignorato, un altro è in attesa: %s", strncmp(cmd, "ime ", 4) == 0 ? "ime" : cmd);
}

bool dwl_take_command(char *out, size_t cap)
{
	bool got = false;
	dwl_lock();
	if (g_cmd_ready) {
		dw_strlcpy(out, g_cmd, cap);
		g_cmd_ready = false;
		got = true;
	}
	dwl_unlock();
	return got;
}

bool dwl_stop_requested(void)
{
	return g_stop;
}

void dwl_clear_stop(void)
{
	g_stop = false;
}

bool dwl_client_connected(void)
{
	return g_client;
}

void dwl_debug_state(int *where, uint32_t *loops, uint32_t *log_bytes)
{
	*where = g_srv_where;
	*loops = g_srv_loops;
	*log_bytes = dwl_log_scritti();
}

uint32_t dwl_echo_count(void)
{
	return g_echo_count;
}

/* ------------------------------------------------------------ server del registro */

/* Un PC collegato: riceve prima il registro accumulato (fino a DW_PROBE_LIVE), poi le
 * righe nuove; manda i comandi, uno per riga. Socket non bloccanti: il server non si
 * ferma mai su un PC sparito (prima un invio bloccato su un PC morto teneva fermo
 * tutto: la porta accettava i PC nuovi senza mandare niente, OSSERVAZIONI 2026-12-09). */
typedef struct {
	bool on;
	dw_socket s;
	uint32_t rd, rd_live; /* prossimo byte da mandare; fin qui è registro vecchio */
	bool live_sent;
	char out[4096];
	uint32_t out_len, out_off;
	char cmd[128];
	size_t cl;
	uint64_t t_progress; /* ms: ultimo invio riuscito (o niente da mandare) */
	uint64_t t_since;    /* ms: collegato da */
	char ip[46];
} client_t;

static client_t g_cl[MAX_CLIENTS];
static int g_ncl;
static struct {
	uint64_t t_open;   /* ms: porta aperta l'ultima volta */
	char ip[16];       /* indirizzo della Vita quando si è aperta la porta (mai nel registro) */
	uint32_t reopen;   /* porta riaperta (rete cambiata, errori, richiesta) */
	uint32_t stalled;  /* PC chiusi perché fermi */
	uint32_t replaced; /* PC chiusi per far posto a uno nuovo */
	uint32_t accepted;
} g_srv;

static bool would_block(void)
{
	return errno == EAGAIN || errno == EWOULDBLOCK;
}

static void set_nonblock(dw_socket s)
{
	int nb = 1; /* SO_NONBLOCK = SCE_NET_SO_NBIO */
	setsockopt(s, SOL_SOCKET, SO_NONBLOCK, &nb, sizeof(nb));
}

/* Wi-Fi collegato: indirizzo della Vita in ip ("" e false se scollegato) */
static bool net_address(char *ip, size_t cap)
{
	int st = SCE_NETCTL_STATE_DISCONNECTED;
	ip[0] = '\0';
	if (sceNetCtlInetGetState(&st) < 0 || st != SCE_NETCTL_STATE_CONNECTED)
		return false;
	SceNetCtlInfo info;
	memset(&info, 0, sizeof(info));
	if (sceNetCtlInetGetInfo(SCE_NETCTL_INFO_GET_IP_ADDRESS, &info) < 0)
		return false;
	dw_strlcpy(ip, info.ip_address, cap);
	return ip[0] != '\0';
}

static void client_close(client_t *c, const char *why)
{
	if (!c->on)
		return;
	dw_sock_close(c->s);
	c->on = false;
	g_ncl--;
	g_client = g_ncl > 0;
	if (why)
		DW_LOGI("PC scollegato (%s): %s", c->ip, why);
	else
		DW_LOGI("PC scollegato");
}

static void clients_close_all(const char *why)
{
	for (int i = 0; i < MAX_CLIENTS; i++)
		client_close(&g_cl[i], why);
}

static void client_add(dw_socket s, const struct sockaddr_in *from)
{
	int slot = -1;
	for (int i = 0; i < MAX_CLIENTS && slot < 0; i++)
		if (!g_cl[i].on)
			slot = i;
	if (slot < 0) { /* tutti occupati: si chiude il più vecchio */
		slot = 0;
		for (int i = 1; i < MAX_CLIENTS; i++)
			if (g_cl[i].t_since < g_cl[slot].t_since)
				slot = i;
		g_srv.replaced++;
		client_close(&g_cl[slot], "troppi PC collegati, chiudo il più vecchio");
	}
	client_t *c = &g_cl[slot];
	memset(c, 0, sizeof(*c));
	set_nonblock(s);
	/* buffer d'invio piccolo: un PC sparito tiene al massimo 16 KB e, con righe in
	 * attesa, si vede fermo presto (con quello di serie la Vita ne teneva più di 50 KB);
	 * in casa bastano per mandare tutto l'anello in meno di un decimo di secondo */
	int sndbuf = CLIENT_SNDBUF;
	int rs = setsockopt(s, SOL_SOCKET, SO_SNDBUF, &sndbuf, sizeof(sndbuf));
	static bool sndbuf_logged;
	if (!sndbuf_logged) { /* una volta: la Vita lo accetta? */
		int got = 0;
		socklen_t gl = sizeof(got);
		getsockopt(s, SOL_SOCKET, SO_SNDBUF, &got, &gl);
		DW_LOGD("log: buffer d'invio dei PC %d byte (richiesti %d: %s)", got, CLIENT_SNDBUF, rs == 0 ? "ok" : "rifiutato");
		sndbuf_logged = true;
	}
	c->s = s;
	c->on = true;
	dw_addr_to_str(from, c->ip, sizeof(c->ip));
	c->rd = dwl_log_vecchia(&c->rd_live);
	c->t_progress = c->t_since = dw_time_ms();
	g_ncl++;
	g_client = true;
	g_srv.accepted++;
	DW_LOGI("PC collegato al log: %s", c->ip);
}

/* Prossimo pezzo da mandare: registro vecchio fino a rd_live, poi DW_PROBE_LIVE
 * (dwcli cerca il testo di --until solo dopo), poi le righe nuove. */
static void client_fill(client_t *c)
{
	if (c->out_off < c->out_len)
		return;
	c->out_off = c->out_len = 0;
	if (!c->live_sent && (int32_t)(c->rd_live - c->rd) <= 0) {
		static const char live[] = DW_PROBE_LIVE "\n";
		memcpy(c->out, live, sizeof(live) - 1);
		c->out_len = sizeof(live) - 1;
		c->live_sent = true;
		return;
	}
	uint32_t cap = sizeof(c->out);
	if (!c->live_sent && c->rd_live - c->rd < cap)
		cap = c->rd_live - c->rd;
	g_srv_where = 3;
	c->out_len = dwl_log_leggi(&c->rd, c->out, cap);
}

static bool client_ready(const client_t *c)
{
	return c->out_off < c->out_len || !c->live_sent || c->rd != dwl_log_scritti();
}

/* comandi dal PC, uno per riga; "stop" non si accoda: interrompe quello che è in corso */
static void client_input(client_t *c, const char *in, int n)
{
	for (int i = 0; i < n; i++) {
		char ch = in[i];
		if (ch == '\n' || ch == '\r') {
			if (c->cl > 0) {
				c->cmd[c->cl] = '\0';
				if (strcmp(c->cmd, "stop") == 0) {
					g_stop = true;
					DW_LOGI("log: \"stop\" dal PC"); /* misura dell'annullamento: da qui alla fase di chiusura */
				} else
					post_command(c->cmd);
				c->cl = 0;
			}
		} else if (c->cl + 1 < sizeof(c->cmd)) {
			c->cmd[c->cl++] = ch;
		}
	}
}

static void client_serve(client_t *c, bool readable, uint64_t now)
{
	if (readable) {
		char in[256];
		g_srv_where = 2;
		int r = (int)recv(c->s, in, sizeof(in), 0);
		if (r == 0) {
			client_close(c, NULL);
			return;
		}
		if (r < 0 && !would_block()) {
			client_close(c, "ricezione fallita");
			return;
		}
		if (r > 0)
			client_input(c, in, r);
	}
	client_fill(c);
	if (c->out_off >= c->out_len) {
		c->t_progress = now; /* niente da mandare: non è fermo */
		return;
	}
	g_srv_where = 1;
	int r = (int)send(c->s, c->out + c->out_off, (int)(c->out_len - c->out_off), 0);
	if (r > 0) {
		c->out_off += (uint32_t)r;
		c->t_progress = now;
	} else if (r < 0 && !would_block()) {
		client_close(c, "invio fallito");
		return;
	}
	if (c->out_off < c->out_len && now - c->t_progress > STALL_MS) {
		g_srv.stalled++;
		client_close(c, "non riceve più niente da 8 s");
	}
}

/* Porta d'ascolto non bloccante (come dw_tcp_listen ma senza una riga d'errore a ogni
 * tentativo: si riprova finché non riesce) */
static dw_socket listener_open(void)
{
	dw_socket l = dw_tcp_open();
	if (!dw_sock_valid(l))
		return l;
	dw_sock_set_reuseaddr(l, true);
	struct sockaddr_in a;
	memset(&a, 0, sizeof(a));
	a.sin_family = AF_INET;
	a.sin_port = htons(DW_PROBE_PORT);
	a.sin_addr.s_addr = htonl(INADDR_ANY);
	/* coda di 4 connessioni in attesa: più tollerante con le connessioni ravvicinate
	 * di dwcli durante le prove automatiche */
	if (bind(l, (struct sockaddr *)&a, sizeof(a)) != 0 || listen(l, 4) != 0) {
		dw_sock_close(l);
		return DW_INVALID_SOCKET;
	}
	set_nonblock(l);
	return l;
}

/* Fine del collegamento: tutti i PC chiusi e la porta chiusa (si riapre al giro dopo,
 * con il Wi-Fi collegato). */
static void server_reset(dw_socket *listener, const char *why)
{
	clients_close_all(why);
	if (dw_sock_valid(*listener))
		dw_sock_close(*listener);
	*listener = DW_INVALID_SOCKET;
	g_srv.reopen++;
	DW_LOGI("log: %s: collegamenti chiusi, riapro la porta TCP %d", why, DW_PROBE_PORT);
}

/* Più PC alla volta (MAX_CLIENTS), mai fermo: socket non bloccanti e select con
 * attesa breve. La porta si riapre quando cambia la rete (Wi-Fi scollegato o
 * indirizzo della Vita diverso: dopo l'hotspot del telefono la porta accettava i PC
 * senza mandare niente), dopo errori ripetuti o con dwl_reopen. Un PC che non riceve
 * più niente si chiude dopo STALL_MS. */
static int server_thread(SceSize args, void *argp)
{
	(void)args;
	(void)argp;
	dw_socket listener = DW_INVALID_SOCKET;
	uint64_t next_net = 0, quit_until = 0;
	int errors = 0;
	bool open_warned = false;
	for (;;) {
		g_srv_loops++;
		g_srv_where = 0;
		uint64_t now = dw_time_ms();
		if (g_quit) {
			/* in uscita: le ultime righe ai PC collegati, poi basta */
			if (!quit_until)
				quit_until = now + QUIT_FLUSH_MS;
			bool pending = false;
			for (int i = 0; i < MAX_CLIENTS; i++)
				pending = pending || (g_cl[i].on && client_ready(&g_cl[i]));
			if (!pending || now >= quit_until)
				break;
		} else if (now >= next_net || !dw_sock_valid(listener)) {
			next_net = now + NET_CHECK_MS;
			char ip[16];
			g_srv_where = 4;
			bool up = net_address(ip, sizeof(ip));
			g_srv_where = 5;
			if (dw_sock_valid(listener)) {
				const char *why = g_reopen ? "riapertura chiesta"
				                  : !up    ? "Wi-Fi scollegato"
				                  : strcmp(ip, g_srv.ip) != 0 ? "rete cambiata (indirizzo della Vita diverso)"
				                                             : NULL;
				if (why) {
					g_reopen = false;
					server_reset(&listener, why);
				}
			}
			if (!dw_sock_valid(listener) && up) {
				listener = listener_open();
				if (dw_sock_valid(listener)) {
					dw_strlcpy(g_srv.ip, ip, sizeof(g_srv.ip));
					g_srv.t_open = now;
					errors = 0;
					open_warned = false;
				} else if (!open_warned) {
					DW_LOGE("log: porta TCP %d non disponibile: riprovo", DW_PROBE_PORT);
					open_warned = true;
				}
			}
			g_srv_where = 0;
			if (!dw_sock_valid(listener)) {
				dw_sleep_ms(open_warned ? 2000 : 500); /* Wi-Fi scollegato o porta occupata: si riprova */
				continue;
			}
		}
		fd_set rfds, wfds, efds;
		FD_ZERO(&rfds);
		FD_ZERO(&wfds);
		/* vuoto e mai NULL: un socket in errore la select di VitaSDK lo segna qui senza guardare se c'è */
		FD_ZERO(&efds);
		int maxfd = -1;
		if (dw_sock_valid(listener) && !g_quit) {
			FD_SET(listener, &rfds);
			maxfd = listener;
		}
		bool ready = false;
		for (int i = 0; i < MAX_CLIENTS; i++) {
			client_t *c = &g_cl[i];
			if (!c->on)
				continue;
			FD_SET(c->s, &rfds);
			if (c->out_off < c->out_len)
				FD_SET(c->s, &wfds); /* aspetta lo spazio per mandare */
			else if (client_ready(c))
				ready = true; /* righe da mandare subito */
			if (c->s > maxfd)
				maxfd = c->s;
		}
		if (maxfd < 0) {
			dw_sleep_ms(20);
			continue;
		}
		int wait = ready ? 0 : g_ncl > 0 ? WAIT_CLIENT_MS : WAIT_IDLE_MS;
		struct timeval tv;
		tv.tv_sec = wait / 1000;
		tv.tv_usec = (wait % 1000) * 1000;
		const uint64_t da = dw_time_ms();
		int r = select(maxfd + 1, &rfds, &wfds, &efds, &tv);
		now = dw_time_ms();
		if (dw_select_early(r, now - da, wait))
			dw_sleep_ms(10);
		if (r < 0) {
			if (++errors >= ACCEPT_ERRORS_MAX) {
				server_reset(&listener, "attesa sulla porta fallita più volte");
				errors = 0;
			} else {
				dw_sleep_ms(100);
			}
			continue;
		}
		if (dw_sock_valid(listener) && FD_ISSET(listener, &efds)) {
			if (++errors >= ACCEPT_ERRORS_MAX) {
				server_reset(&listener, "porta in errore");
				errors = 0;
				continue;
			}
			dw_sleep_ms(100);
		} else if (dw_sock_valid(listener) && FD_ISSET(listener, &rfds)) {
			struct sockaddr_in from;
			socklen_t fl = sizeof(from);
			dw_socket s = accept(listener, (struct sockaddr *)&from, &fl);
			if (dw_sock_valid(s)) {
				errors = 0;
				client_add(s, &from);
			} else if (!would_block() && ++errors >= ACCEPT_ERRORS_MAX) {
				server_reset(&listener, "porta in errore");
				errors = 0;
				continue;
			} else if (!would_block()) {
				dw_sleep_ms(100);
			}
		}
		for (int i = 0; i < MAX_CLIENTS; i++) {
			client_t *c = &g_cl[i];
			if (c->on && FD_ISSET(c->s, &efds))
				client_close(c, "connessione in errore");
			if (c->on)
				client_serve(c, FD_ISSET(c->s, &rfds) != 0, now);
		}
	}
	clients_close_all(NULL);
	if (dw_sock_valid(listener))
		dw_sock_close(listener);
	return 0;
}

void dwl_reopen(void)
{
	g_reopen = true;
}

void dwl_server_log(void)
{
	uint64_t now = dw_time_ms();
	uint32_t grande, ring = dwl_log_pieno(&grande);
	DW_LOGI("log: porta aperta da %u s, PC collegati %d (accettati %u), riaperture %u, PC chiusi perché fermi %u, "
	        "per far posto %u; anello %u KB su %u",
	        g_srv.t_open ? (unsigned)((now - g_srv.t_open) / 1000) : 0u, g_ncl, (unsigned)g_srv.accepted,
	        (unsigned)g_srv.reopen, (unsigned)g_srv.stalled, (unsigned)g_srv.replaced, (unsigned)(ring / 1024),
	        (unsigned)(grande / 1024));
}

/* ------------------------------------------------------------ eco UDP */

/* Eco per dwcli ping: priorità alta, così la misura include il meno possibile
 * di attesa nello scheduler. */
static int echo_thread(SceSize args, void *argp)
{
	(void)args;
	(void)argp;
	dw_socket s = dw_udp_open();
	if (!dw_sock_valid(s) || dw_sock_bind_any(s, DW_PROBE_ECHO_PORT) != DW_OK) {
		DW_LOGE("eco: porta UDP %d non disponibile", DW_PROBE_ECHO_PORT);
		dw_sock_close(s);
		return 0;
	}
	DW_LOGI("eco UDP attiva sulla porta %d", DW_PROBE_ECHO_PORT);
	while (!g_quit) {
		int r = dw_ping_echo_once(s, 200);
		if (r > 0)
			g_echo_count++;
		else if (r < 0)
			dw_sleep_ms(10);
	}
	dw_sock_close(s);
	return 0;
}

/* Thread di servizio sul core 0, con il thread di rete: sui core 1 e 2 durante
 * lo stream girano decodifica e audio a priorità 64, che li affamerebbero (il PC
 * non riusciva a ricollegarsi al log a stream avviato). */
static bool start_thread(const char *name, SceKernelThreadEntry fn, int prio)
{
	SceUID t = sceKernelCreateThread(name, fn, prio, 64 * 1024, 0, SCE_KERNEL_CPU_MASK_USER_0, NULL);
	if (t < 0 || sceKernelStartThread(t, 0, NULL) < 0) {
		DW_LOGE("thread %s non avviato: 0x%08x", name, (unsigned)t);
		return false;
	}
	return true;
}

void dwl_start(bool echo)
{
	if (echo) /* priorità più alta (numero più basso) del thread principale (160) */
		start_thread("dw_echo", echo_thread, 96);
	start_thread("dw_logsrv", server_thread, 150);
}

void dwl_stop(void)
{
	g_quit = true;
	dw_sleep_ms(DWL_STOP_MS); /* lascia al server il tempo di inviare le ultime righe */
}
