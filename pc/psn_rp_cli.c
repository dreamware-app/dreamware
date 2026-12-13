/* SPDX-License-Identifier: AGPL-3.0-or-later
 * dwcli: gioco fuori casa, passi 1-6 (solo PC, sviluppo):
 *   psn-consoles  elenco delle console dell'account, con Remote Play e stato (passo 1)
 *   psn-ws        canale push PSN via WebSocket: handshake, messaggi, ping (passo 2)
 *   psn-wake      sessione Remote Play + comando "remotePlay", che accende la PS5 a
 *                 riposo; si ferma a customData1, niente holepunch (passo 3)
 *   psn-connect   la sequenza completa del core (dw/psn_connect.h, la stessa della Vita):
 *                 avvio, holepunch CTRL, RUDP, registrazione PSN senza PIN, sess/init e
 *                 sess/ctrl fino al SESSION_ID; con --until frame holepunch DATA, "passa
 *                 allo stream" e Takion fino al primo fotogramma (ricevitore comune con
 *                 'dwcli stream')
 * Canale push, account e righe di diagnosi stanno nel core (dw/psn_push.h): qui solo
 * argomenti, domanda di conferma, Ctrl+C e il ricevitore dello stream.
 *
 * REGOLA: mai a schermo né nei log token, ID account, duid completi, identificativi
 * completi di console o sessioni, IP pubblici, contenuto dei messaggi push o corpi
 * delle risposte. Della console si mostrano solo gli ultimi 4 caratteri; dei messaggi
 * solo tipo, lunghezza e nomi dei campi.
 */
#include "dw/crypto.h"
#include "dw/log.h"
#include "dw/net.h"
#include "dw/psn_connect.h"
#include "dw/psn_push.h"
#include "psn_cli.h"
#include "stream_sink.h"

#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define WAIT_NOTIFY_MS 30000 /* creazione e avvio: 30 s per notifica, come chiaki-ng */
#define LEAVE_WAIT_MS 3000
#define FIRST_FRAME_WAIT_MS 15000
#define SERVICE_EVERY_MS 250 /* controllo del canale push durante lo stream */

static volatile sig_atomic_t g_stop;
static void on_sigint(int sig)
{
	(void)sig;
	g_stop = 1;
}

static bool cli_stop(void *user)
{
	(void)user;
	return g_stop != 0;
}

/* righe di diagnosi del core: a schermo (gli errori su stderr) */
static void cli_out(void *user, bool error, const char *line)
{
	(void)user;
	FILE *f = error ? stderr : stdout;
	fputs(line, f);
	fputc('\n', f);
}

/* token da psn-token.dat (rinnovo e salvataggio in psn_cli.c); user = dw_https. Rete, ora
 * e certificato restano tali (revisione della tappa 2): non diventano "accesso da rifare". */
static dw_err cli_tokens(void *user, dw_psn_tokens *t, bool force)
{
	return dw_cli_psn_tokens_ready((dw_https *)user, t, force);
}

static bool ask_confirm(void)
{
	char ans[16];
	if (!fgets(ans, sizeof(ans), stdin))
		return false;
	return ans[0] == 's' || ans[0] == 'S';
}

/* ------------------------------------------------------------ accesso */

typedef struct {
	dw_https *h;
	dw_psn_out out;
	dw_psn_account acc;
} cli_psn;

static int cli_open(cli_psn *c, const char *ca_path)
{
	memset(c, 0, sizeof(*c));
	dw_psn_out_init(&c->out, cli_out, NULL);
	c->h = dw_cli_open_https(ca_path);
	if (!c->h)
		return 1;
	return dw_psn_account_open(&c->acc, c->h, cli_tokens, c->h, &c->out) == DW_OK ? 0 : 1;
}

static void cli_close(cli_psn *c)
{
	dw_psn_out_flush(&c->out);
	dw_psn_account_close(&c->acc);
	dw_https_free(c->h);
	memset(c, 0, sizeof(*c));
}

/* ------------------------------------------------------------ psn-consoles */

int dw_cli_psn_consoles(const char *ca_path)
{
	int rc = 1;
	cli_psn c;
	memset(&c, 0, sizeof(c));
	printf("Console dell'account PSN (gioco fuori casa, passo 1)\n");
	dw_psn_console *list = (dw_psn_console *)calloc(2 * DW_PSN_CONSOLES_MAX, sizeof(*list));
	if (!list || cli_open(&c, ca_path) != 0)
		goto out;
	/* Solo l'elenco PS5: con il client Remote Play "platform=PS4" risponde 400 (provato il
	 * 2026-12-08) e Dreamware è solo PS5. Il tipo di ogni console viene dal suo campo
	 * "platform". */
	int count = 0, total = 0;
	if (dw_psn_fetch_consoles(&c.acc, DW_PSN_PLATFORM_PS5, list, DW_PSN_CONSOLES_MAX, &count, &total, true) != DW_OK)
		goto out;
	printf("\n");
	int rp = 0, with_state = 0, ps5 = 0, ps4 = 0;
	for (int i = 0; i < count; i++) {
		dw_psn_print_console(&c.out, i + 1, &list[i]);
		rp += list[i].remote_play;
		with_state += list[i].state[0] != '\0';
		ps5 += list[i].platform == DW_PSN_PLATFORM_PS5;
		ps4 += list[i].platform == DW_PSN_PLATFORM_PS4;
	}
	if (count == 0)
		printf("  nessuna console nell'elenco\n");
	printf("\nRiepilogo: %d console (%d PS5, %d PS4), %d con Remote Play attivo; stato indicato da "
	       "PSN per %d",
	       count, ps5, ps4, rp, with_state);
	fputs(with_state ? ".\n" : " (lo stato si vede solo in casa, con 'dwcli discover').\n", stdout);
	if (count > 0)
		printf("Per il passo 3: dwcli psn-wake --console XXXX (ultimi 4 caratteri) oppure la "
		       "posizione nell'elenco (1-%d).\n",
		       count);
	rc = 0;

out:
	if (list) {
		dw_psn_wipe(list, 2 * DW_PSN_CONSOLES_MAX * sizeof(*list));
		free(list);
	}
	cli_close(&c);
	return rc;
}

/* ------------------------------------------------------------ psn-ws */

int dw_cli_psn_ws(const char *ca_path, int seconds, bool bad_token)
{
	int rc = 1;
	cli_psn c;
	memset(&c, 0, sizeof(c));
	dw_ws *ws = NULL;
	char fake[65] = "";
	printf("Canale push PSN via WebSocket (gioco fuori casa, passo 2)\n");
	if (cli_open(&c, ca_path) != 0)
		goto out;
	printf("duid del client (legato al token all'accesso, non si manda a parte): %s\n",
	       dw_psn_duid_valid(c.acc.t->duid) ? "presente nel file, 48 caratteri, prefisso giusto"
	                                        : "MANCANTE o non valido: il canale push risponderà 403");
	if (bad_token) {
		uint8_t r[32];
		if (dw_random_bytes(r, sizeof(r)) != DW_OK)
			goto out;
		dw_hex_encode(r, sizeof(r), fake, sizeof(fake));
		printf("PROVA DEL RIFIUTO: l'upgrade parte con un token FINTO (casuale, non dell'account).\n");
	}
	dw_ws_connect_info ci;
	memset(&ci, 0, sizeof(ci)); /* letto anche se si esce prima del WebSocket */
	dw_err e = dw_psn_open_push(&c.acc, bad_token ? fake : NULL, &ws, &ci, NULL, NULL);
	if (bad_token) {
		if (e == DW_OK) {
			printf("INATTESO: il server ha accettato un token finto.\n");
			dw_ws_close(ws, DW_WS_CLOSE_NORMAL, 2000, NULL);
		} else {
			printf("\nRiepilogo: con un token finto la risposta è %s%d%s.\n", ci.hs.status ? "HTTP " : "", ci.hs.status,
			       ci.hs.status ? "" : " (nessuna risposta HTTP)");
			rc = ci.hs.status ? 0 : 1;
		}
		goto out;
	}
	if (e != DW_OK)
		goto out;

	dw_psn_watch w;
	uint64_t opened = dw_time_ms();
	dw_psn_watch_init(&w, ws, opened, &c.out, cli_stop, NULL);
	printf("\nAscolto per %d s (PING ogni %d s; Ctrl+C per fermare prima).\n", seconds, DW_PSN_PING_EVERY_MS / 1000);
	g_stop = 0;
	signal(SIGINT, on_sigint);
	dw_psn_watch_until(&w, opened + (uint64_t)seconds * 1000u, NULL);
	signal(SIGINT, SIG_DFL);
	if (g_stop)
		printf("  (fermato con Ctrl+C)\n");
	dw_psn_watch_close(&w, opened);
	printf("  handshake         : HTTP %d, Sec-WebSocket-Accept giusto: %s\n", ci.hs.status,
	       dw_psn_yes_no(ci.hs.accept_ok));
	rc = w.lost ? 1 : 0;

out:
	dw_psn_wipe(fake, sizeof(fake));
	dw_ws_free(ws);
	cli_close(&c);
	return rc;
}

/* ------------------------------------------------------------ psn-wake */

static const char *k_need_console = "Serve --console XXXX: gli ultimi 4 caratteri dell'identificativo (da "
                                    "'dwcli psn-consoles') oppure la posizione nell'elenco.\n";

int dw_cli_psn_wake(const char *ca_path, const char *sel, int seconds)
{
	if (!sel) {
		fputs(k_need_console, stderr);
		return 2;
	}
	int rc = 1;
	cli_psn c;
	memset(&c, 0, sizeof(c));
	dw_ws *ws = NULL;
	dw_psn_console *list = (dw_psn_console *)calloc(DW_PSN_CONSOLES_MAX, sizeof(*list));
	dw_psn_session sess;
	uint8_t data1[16], data2[16];
	bool session_open = false, have_watch = false;
	dw_psn_watch w;
	memset(&sess, 0, sizeof(sess));
	memset(&w, 0, sizeof(w));
	uint64_t T0 = dw_time_ms(), opened = 0;
	int64_t t_access = -1, t_list = -1, t_ws = -1, t_create = -1, t_command = -1, at_command = -1;
	char s[24];

	printf("Avvio della PS5 via PSN (gioco fuori casa, passo 3: sessione + comando remotePlay;\n"
	       "niente holepunch)\n");
	if (!list || cli_open(&c, ca_path) != 0)
		goto out;
	t_access = (int64_t)(dw_time_ms() - T0);

	uint64_t t = dw_time_ms();
	int n = 0, total = 0;
	if (dw_psn_fetch_consoles(&c.acc, DW_PSN_PLATFORM_PS5, list, DW_PSN_CONSOLES_MAX, &n, &total, true) != DW_OK)
		goto out;
	t_list = (int64_t)(dw_time_ms() - t);
	int idx = dw_psn_select_console(list, n, sel);
	if (idx < 0) {
		fprintf(stderr, "%s\n", idx == -2 ? "Più console finiscono con quei 4 caratteri: usa la posizione nell'elenco."
		                        : idx == -3 ? "Scelta non valida: 4 caratteri esadecimali o un numero da 1 a 99."
		                                    : "Nessuna PS5 dell'elenco corrisponde alla scelta.");
		goto out;
	}
	const dw_psn_console *k = &list[idx];
	printf("\nConsole scelta:\n");
	dw_psn_print_console(&c.out, idx + 1, k);
	if (!k->duid_ok) {
		fprintf(stderr, "Questa console non ha un identificativo valido nell'elenco: impossibile "
		                "mandarle il comando.\n");
		goto out;
	}
	if (!k->remote_play) {
		fprintf(stderr, "Secondo PSN Remote Play non è attivo su questa console: attivalo sulla PS5 "
		                "(Impostazioni > Sistema > Riproduzione remota).\n");
		goto out;
	}
	printf("\nIl comando accende la PS5 se è a riposo e apre una sessione Remote Play di prova\n"
	       "(chiusa alla fine, senza stream). Continuare? [s/N] ");
	if (!ask_confirm()) {
		printf("Nessun comando inviato.\n");
		rc = 0;
		goto out;
	}
	g_stop = 0;
	signal(SIGINT, on_sigint);

	/* canale push, prima della sessione (come l'app ufficiale) */
	printf("\n");
	t = dw_time_ms();
	dw_ws_connect_info ci;
	memset(&ci, 0, sizeof(ci));
	if (dw_psn_open_push(&c.acc, NULL, &ws, &ci, NULL, NULL) != DW_OK)
		goto out;
	t_ws = (int64_t)(dw_time_ms() - t);
	opened = dw_time_ms();
	dw_psn_watch_init(&w, ws, T0, &c.out, cli_stop, NULL);
	w.console_duid = k->duid;
	have_watch = true;

	/* sessione */
	char push_ctx[DW_PSN_UUID_LEN + 1];
	if (dw_psn_make_uuid4(push_ctx) != DW_OK)
		goto close_ws;
	dw_psn_http info;
	dw_err e;
	t = dw_time_ms();
	do {
		e = dw_psn_session_create(c.h, c.acc.t->access_token, push_ctx, &sess, &info);
	} while (dw_psn_account_retry_401(&c.acc, e, info.status));
	t_create = (int64_t)(dw_time_ms() - t);
	dw_psn_print_http(&c.out, "Creazione della sessione", e, &info);
	if (e != DW_OK) {
		if (e == DW_ERR_INVALID && info.status)
			printf("  risposta senza un sessionId valido (campi della sessione: %s)\n",
			       sess.fields[0] ? sess.fields : "nessuno");
		goto close_ws;
	}
	session_open = true;
	w.session_id = sess.session_id;
	printf("  campi della sessione: %s; ID account nella risposta: %s\n", sess.fields[0] ? sess.fields : "(nessuno)",
	       dw_psn_yes_no(sess.has_account_id));
	printf("Attendo le notifiche \"sessione creata\" e \"membro entrato\" (fino a %d s)...\n", WAIT_NOTIFY_MS / 1000);
	dw_psn_watch_until(&w, dw_time_ms() + WAIT_NOTIFY_MS, dw_psn_watch_session_ready);
	if (g_stop || w.lost || w.closed_by_server)
		goto leave;
	if (!dw_psn_watch_session_ready(&w))
		printf("  ATTENZIONE: notifiche della sessione incomplete; mando comunque il comando.\n");

	/* comando di avvio */
	uint64_t account = sess.account_id;
	if (!sess.has_account_id && dw_psn_user_id_from_account_b64(c.acc.t->account_id, &account) != DW_OK) {
		printf("ID account non disponibile (né nella sessione né in psn-token.dat): non mando il "
		       "comando.\n");
		goto leave;
	}
	if (dw_random_bytes(data1, sizeof(data1)) != DW_OK || dw_random_bytes(data2, sizeof(data2)) != DW_OK)
		goto leave;
	t = dw_time_ms();
	do {
		e = dw_psn_start_remote_play(c.h, c.acc.t->access_token, k->duid, account, sess.session_id, data1, data2,
		                             &info);
	} while (dw_psn_account_retry_401(&c.acc, e, info.status));
	account = 0;
	t_command = (int64_t)(dw_time_ms() - t);
	at_command = (int64_t)(dw_time_ms() - T0);
	dw_psn_print_http(&c.out, "Comando remotePlay alla PS5", e, &info);
	if (e != DW_OK)
		goto leave;
	printf("Attendo che la PS5 entri nella sessione e pubblichi customData1 (fino a %d s ciascuno)...\n",
	       WAIT_NOTIFY_MS / 1000);
	dw_psn_watch_until(&w, dw_time_ms() + WAIT_NOTIFY_MS, dw_psn_watch_console_joined);
	if (!g_stop && !w.lost && !w.closed_by_server)
		dw_psn_watch_until(&w, dw_time_ms() + WAIT_NOTIFY_MS, dw_psn_watch_custom_data1);
	if (w.at_custom_data1 >= 0) {
		dw_psn_fmt_s((uint64_t)(w.at_custom_data1 - at_command), s, sizeof(s));
		printf("customData1 arrivato, %s s dopo il comando: fine del passo 3.\n", s);
	}
	if (seconds > 0 && !g_stop && !w.lost && !w.closed_by_server) {
		printf("Ascolto ancora %d s (altri messaggi della PS5)...\n", seconds);
		dw_psn_watch_until(&w, dw_time_ms() + (uint64_t)seconds * 1000u, NULL);
	}

leave:
	if (session_open) {
		dw_err le;
		do {
			le = dw_psn_session_leave(c.h, c.acc.t->access_token, sess.session_id, &info);
		} while (dw_psn_account_retry_401(&c.acc, le, info.status));
		dw_psn_print_http(&c.out, "Uscita dalla sessione (DELETE)", le, &info);
		if (le == DW_OK && !w.lost && !w.closed_by_server) /* anche dopo Ctrl+C */
			dw_psn_watch_until_nostop(&w, dw_time_ms() + LEAVE_WAIT_MS, dw_psn_watch_left);
	}
close_ws:
	if (have_watch)
		dw_psn_watch_close(&w, opened);
	signal(SIGINT, SIG_DFL);
	if (g_stop)
		printf("  (interrotto con Ctrl+C)\n");

	printf("\nTempi delle fasi\n");
	if (t_access >= 0)
		printf("  accesso (token)               : %lld ms\n", (long long)t_access);
	if (t_list >= 0)
		printf("  elenco console                : %lld ms\n", (long long)t_list);
	if (t_ws >= 0)
		printf("  server push + WebSocket       : %lld ms\n", (long long)t_ws);
	if (t_create >= 0)
		printf("  creazione della sessione      : %lld ms\n", (long long)t_create);
	if (t_command >= 0)
		printf("  comando remotePlay            : %lld ms\n", (long long)t_command);
	if (have_watch) {
		dw_psn_print_arrival(&c.out, "notifica sessione creata", w.at_session_created, -1);
		dw_psn_print_arrival(&c.out, "nostro ingresso nella sessione", w.at_member_self, -1);
		dw_psn_print_arrival(&c.out, "PS5 entrata nella sessione", w.at_member_console, at_command);
		dw_psn_print_arrival(&c.out, "customData1", w.at_custom_data1, at_command);
		dw_psn_print_arrival(&c.out, "primo messaggio della PS5", w.at_session_message, at_command);
		dw_psn_print_arrival(&c.out, "uscita confermata",
		                     w.at_member_deleted >= 0 ? w.at_member_deleted : w.at_session_deleted, -1);
		printf("  customData1 arrivato          : %s%s\n", dw_psn_yes_no(w.at_custom_data1 >= 0),
		       w.at_custom_data1 >= 0
		           ? (w.custom_data1_16 ? " (16 byte dopo la doppia decodifica)" : " (ma NON si decodifica in 16 byte)")
		           : "");
		rc = w.at_custom_data1 >= 0 ? 0 : 1;
	}

out:
	signal(SIGINT, SIG_DFL);
	dw_psn_wipe(data1, sizeof(data1));
	dw_psn_wipe(data2, sizeof(data2));
	dw_psn_wipe(&sess, sizeof(sess));
	dw_psn_wipe(&w, sizeof(w));
	dw_ws_free(ws);
	if (list) {
		dw_psn_wipe(list, DW_PSN_CONSOLES_MAX * sizeof(*list));
		free(list);
	}
	cli_close(&c);
	return rc;
}

/* ------------------------------------------------------------ psn-connect (passi 3-6) */

typedef struct {
	int stop_at;     /* 1 = punch, 2 = registrazione, 3 = ctrl (SESSION_ID), 4 = primo fotogramma */
	bool sigint_set; /* Ctrl+C intercettato (dopo la domanda di conferma, come prima) */
} cli_connect;

static void cli_phase(void *user, dw_psnc_phase ph)
{
	cli_connect *cc = (cli_connect *)user;
	DW_LOGD("psn-connect: fase \"%s\"", dw_psnc_phase_name(ph));
	if (ph == DW_PSNC_PH_PSN && !cc->sigint_set) { /* niente più domande: Ctrl+C ferma la prova */
		g_stop = 0;
		signal(SIGINT, on_sigint);
		cc->sigint_set = true;
	}
}

static bool cli_confirm(void *user, const dw_psn_console *k)
{
	cli_connect *cc = (cli_connect *)user;
	(void)k;
	printf("\nIl comando accende la PS5 se è a riposo e apre una sessione Remote Play di prova\n"
	       "(chiusa alla fine%s). Continuare? [s/N] ",
	       cc->stop_at >= 4 ? ", con qualche secondo di stream" : ", senza stream");
	if (!ask_confirm()) {
		printf("Nessun comando inviato.\n");
		return false;
	}
	return true;
}

/* Lo stream avviato dal core: primo fotogramma ricostruito (con --out: il primo scritto
 * nel file, cioè un IDR con SPS e PPS davanti), poi hold_s secondi; alla fine GOTO_BED
 * (se chiesto) con lo stream ancora aperto, come in casa, e DISCONNECT. */
static bool cli_stream(dw_psnc *pc, dw_stream *st, stream_ctx *sink, int hold_s, bool goto_bed, double *secs_out,
                       dw_mic_cli *mic)
{
	if (mic)
		dw_mic_cli_attach(mic, st);
	uint64_t t_on = pc->t0 + (uint64_t)pc->r.at_takion_ok;
	uint64_t first_deadline = t_on + FIRST_FRAME_WAIT_MS, end = 0, next_service = 0, now = t_on;
	bool first_frame = false, lost = false;
	while (!g_stop) {
		now = dw_time_ms();
		bool have = sink->out ? sink->frames_written > 0 : sink->frames > 0;
		if (have && !first_frame) {
			first_frame = true;
			dw_psnc_first_frame(pc);
			char s[24];
			dw_psn_fmt_s((uint64_t)pc->r.at_first_frame, s, sizeof(s));
			printf("PRIMO FOTOGRAMMA ricostruito %u ms dopo l'avvio di Takion (%s s dal comando dwcli)%s\n",
			       (unsigned)pc->r.first_frame_ms, s, sink->out ? ", scritto nel file" : "");
			if (hold_s > 0)
				printf("Ricevo ancora %d s di stream...\n", hold_s);
			end = now + (uint64_t)(hold_s > 0 ? hold_s : 0) * 1000u;
		}
		if (!first_frame && now >= first_deadline) {
			printf("Nessun fotogramma in %d s dall'avvio dello stream\n", FIRST_FRAME_WAIT_MS / 1000);
			break;
		}
		if (first_frame && now >= end)
			break;
		dw_err e = dw_stream_poll(st, mic ? 4 : 50); /* col microfono un frame ogni 10 ms */
		if (mic && e == DW_OK)
			dw_mic_cli_tick(mic);
		if (e != DW_OK) {
			lost = true;
			printf("Stream interrotto: %s%s%s\n", dw_err_str(e), st->disconnected_by_console ? ", la PS5 chiude: " : "",
			       st->disconnect_reason);
			break;
		}
		/* il canale push e la coda dei messaggi li serve il thread di servizio del core:
		 * qui solo due flag */
		dw_psnc_status ps = dw_psnc_poll(pc);
		if (ps == DW_PSNC_TERMINATED)
			break;
		if (now >= next_service) {
			next_service = now + SERVICE_EVERY_MS;
			if (!g_stop && ps == DW_PSNC_PUSH_LOST) { /* senza canale push TERMINATE e la chiusura PSN non si vedono */
				printf("Canale push PSN perso durante lo stream: fine della prova\n");
				break;
			}
		}
	}
	double secs = (double)(dw_time_ms() - t_on) / 1000.0;
	*secs_out = secs;

	/* PS5 a riposo con lo stream ancora aperto (come in casa), poi DISCONNECT */
	if (goto_bed)
		dw_psnc_goto_bed(pc, !lost);
	dw_stream_stop(st);
	printf("\nRiepilogo dello stream via PSN (%.1f s dopo l'avvio)\n", secs);
	dw_cli_sink_report(sink, st, secs);
	if (mic)
		dw_mic_cli_report(mic, st);
	printf("Rete: andata e ritorno %.1f ms (min %.1f, max %.1f, %u misure); buchi di ricezione >= 100 ms: %u "
	       "(max %.0f ms); messaggi di punch in ritardo ignorati: %u\n",
	       st->rtt_count ? (double)st->rtt_sum_us / st->rtt_count / 1000.0 : 0.0, st->rtt_min_us / 1000.0,
	       st->rtt_max_us / 1000.0, (unsigned)st->rtt_count, (unsigned)st->rx_gaps_100ms, st->rx_gap_max_us / 1000.0,
	       (unsigned)st->punch_late);
	printf("Canale ctrl durante la prova: %u richieste di heartbeat della PS5 risposte, %u risposte spontanee; "
	       "canale %s\n",
	       (unsigned)pc->ss.heartbeats, (unsigned)pc->ss.hb_auto_sent,
	       pc->ss.link == DW_SESSION_OPEN ? "aperto" : "chiuso");
	return first_frame;
}

int dw_cli_psn_connect(const char *ca_path, const char *sel, const char *until, int hold_s, bool goto_bed, bool yes,
                       const char *out_path, const dw_mic_cli_opts *mic_o)
{
	if (!sel) {
		fputs(k_need_console, stderr);
		return 2;
	}
	cli_connect cc;
	memset(&cc, 0, sizeof(cc));
	cc.stop_at = 3;
	if (until) {
		if (strcmp(until, "punch") == 0)
			cc.stop_at = 1;
		else if (strcmp(until, "regist") == 0)
			cc.stop_at = 2;
		else if (strcmp(until, "ctrl") == 0)
			cc.stop_at = 3;
		else if (strcmp(until, "frame") == 0)
			cc.stop_at = 4;
		else {
			fprintf(stderr, "--until vale punch, regist, ctrl o frame\n");
			return 2;
		}
	}
	int stop_at = cc.stop_at;
	if (out_path && stop_at < 4) {
		fprintf(stderr, "--out vale solo con --until frame\n");
		return 2;
	}
	if (mic_o && stop_at < 4) {
		fprintf(stderr, "--mic vale solo con --until frame\n");
		return 2;
	}
	static dw_mic_cli mic;
	if (mic_o && !dw_mic_cli_open(&mic, mic_o))
		return 2;
	int rc = 1;
	uint64_t T0 = dw_time_ms();
	dw_https *h = NULL;
	dw_psnc *pc = NULL;
	FILE *out_file = NULL;
	dw_stream *st = stop_at >= 4 ? (dw_stream *)calloc(1, sizeof(*st)) : NULL;
	stream_ctx *sink = stop_at >= 4 ? (stream_ctx *)calloc(1, sizeof(*sink)) : NULL;
	bool sink_ok = false, first_frame = false;
	double secs = 0;

	printf("Gioco fuori casa, passi 3-6: avvio via PSN, holepunch del canale CTRL, RUDP,\n"
	       "registrazione PSN senza PIN, sess/init e sess/ctrl, holepunch DATA e stream (fino a: %s)\n",
	       stop_at == 1   ? "punch"
	       : stop_at == 2 ? "registrazione"
	       : stop_at == 3 ? "SESSION_ID"
	                      : "primo fotogramma");
	printf("Le chiavi della registrazione di casa (.dwreg) NON si usano.\n");
	if (goto_bed && stop_at < 3)
		printf("ATTENZIONE: --riposo non ha effetto con --until %s: GOTO_BED passa dal canale ctrl, che qui\n"
		       "non si apre. La PS5 resterà accesa (per rimetterla a riposo: --until ctrl --riposo).\n",
		       stop_at == 1 ? "punch" : "regist");
	if (stop_at >= 4 && (!st || !sink))
		goto out;
	if (stop_at >= 4) {
		sink_ok = dw_cli_sink_init(sink, st) == DW_OK;
		if (!sink_ok)
			goto out;
		if (out_path) {
			out_file = fopen(out_path, "wb");
			if (!out_file) {
				fprintf(stderr, "Impossibile creare %s\n", out_path);
				rc = 2;
				goto out;
			}
			sink->out = out_file;
		}
	}
	h = dw_cli_open_https(ca_path);
	if (!h)
		goto out;

	dw_psnc_opts o;
	dw_psnc_opts_default(&o);
	o.https = h;
	o.tokens = cli_tokens;
	o.tokens_user = h;
	o.console = sel;
	o.goal = stop_at == 1 ? DW_PSNC_UNTIL_PUNCH
	         : stop_at == 2 ? DW_PSNC_UNTIL_REGIST
	         : stop_at == 3 ? DW_PSNC_UNTIL_CTRL
	                        : DW_PSNC_UNTIL_STREAM;
	o.t0_ms = T0;
	o.ctrl_hold_ms = stop_at == 3 && hold_s > 0 ? hold_s * 1000 : 0;
	o.stream = st;
	o.on_av = dw_cli_sink_on_av;
	o.av_user = sink;
	o.user = &cc;
	o.on_phase = cli_phase;
	o.cancel = cli_stop;
	o.confirm = yes ? NULL : cli_confirm;
	o.out = cli_out;
	pc = dw_psnc_new(&o);
	if (!pc)
		goto out;
	g_stop = 0;
	dw_err e = dw_psnc_connect(pc);
	if (stop_at >= 4 && e == DW_OK)
		first_frame = cli_stream(pc, st, sink, hold_s, goto_bed, &secs, mic_o ? &mic : NULL);

	/* chiusura pulita: GOTO_BED (se chiesto e non già mandato), uscita dalla sessione PSN,
	 * canale push */
	dw_psnc_close(pc, goto_bed);
	signal(SIGINT, SIG_DFL);
	if (!pc->have_watch) { /* fermato prima del canale push: niente riepilogo, come prima */
		rc = pc->r.declined ? 0 : 1;
		goto out;
	}
	if (g_stop)
		printf("  (interrotto con Ctrl+C)\n");
	dw_psnc_report(pc);
	const dw_psnc_result *r = &pc->r;
	if (stop_at >= 4 && r->stream_ok)
		printf("  stream: %u frame ricostruiti, %u persi, %u con FEC, %.1f Mbit/s di video in %.1f s\n",
		       sink->video.frames_ok, sink->video.frames_lost, sink->video.frames_fec,
		       secs > 0 ? (double)st->video_bytes * 8.0 / secs / 1e6 : 0.0, secs);
	if (r->in_use)
		printf("\nATTENZIONE: la PS5 dice che un'altra sessione Remote Play è attiva (non nostra?).\n"
		       "Non riprovare subito.\n");
	DW_LOGD("psn-connect: esito \"%s\" nella fase \"%s\" (%s)", dw_psnc_status_str(r->status),
	        dw_psnc_phase_name(r->phase), dw_err_str(r->err));

	if (stop_at == 1)
		rc = r->punch_ok ? 0 : 1;
	else if (stop_at == 2)
		rc = r->regist_ok ? 0 : 1;
	else if (stop_at == 3)
		rc = r->at_sid >= 0 ? 0 : 1;
	else
		rc = first_frame ? 0 : 1;
	if (r->in_use)
		rc = 3;

out:
	signal(SIGINT, SIG_DFL);
	if (out_file) {
		bool ok = !(sink && sink->out_error);
		if (fclose(out_file) != 0)
			ok = false;
		printf("File %s: %u frame, %llu byte%s (ffplay -f h264 -framerate 60 %s)\n", out_path,
		       sink ? sink->frames_written : 0u, sink ? (unsigned long long)sink->bytes_written : 0ull,
		       ok ? "" : ", ERRORE di scrittura", out_path);
		printf("  (il video mostra lo schermo della PS5, con nome e avatar PSN: non allegarlo a segnalazioni)\n");
	}
	if (sink_ok)
		dw_cli_sink_free(sink);
	if (mic_o)
		dw_mic_cli_close(&mic);
	dw_psnc_free(pc); /* azzera chiavi, identificativi e pacchetti */
	if (st)
		dw_psn_wipe(st, sizeof(*st));
	if (sink)
		dw_psn_wipe(sink, sizeof(*sink));
	free(st);
	free(sink);
	dw_https_free(h);
	return rc;
}
