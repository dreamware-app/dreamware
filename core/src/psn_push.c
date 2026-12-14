/* SPDX-License-Identifier: AGPL-3.0-or-later
 * Gioco fuori casa, passi 1-3 riusabili (dw/psn_push.h): righe di diagnosi, account con
 * il rinnovo dopo un 401, elenco delle console, canale push osservato. Spostati qui da
 * pc/psn_rp_cli.c (tappa 2 della Vita), con le stesse righe di uscita.
 *
 * REGOLA: mai nelle righe né nei log token, ID account, duid completi, identificativi
 * completi di console o sessioni, IP pubblici, contenuto dei messaggi push o corpi delle
 * risposte. Della console si mostrano solo gli ultimi 4 caratteri; dei messaggi solo
 * tipo, lunghezza e nomi dei campi.
 */
#include "dw/psn_push.h"
#include "dw/log.h"
#include "dw/net.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ------------------------------------------------------------ righe di diagnosi */

void dw_psn_out_init(dw_psn_out *o, dw_psn_out_fn fn, void *user)
{
	memset(o, 0, sizeof(*o));
	o->fn = fn;
	o->user = user;
}

static void emit_line(dw_psn_out *o)
{
	o->line[o->len] = '\0';
	if (o->fn)
		o->fn(o->user, o->err, o->line);
	else if (o->len > 0) {
		if (o->err)
			DW_LOGE("%s", o->line);
		else
			DW_LOGI("%s", o->line);
	}
	o->len = 0;
	o->err = false;
}

static void vsay(dw_psn_out *o, bool err, const char *fmt, va_list ap)
{
	char buf[1024];
	int n = dw_vsnprintf(buf, sizeof(buf), fmt, ap);
	if (n < 0)
		return;
	if ((size_t)n >= sizeof(buf))
		n = (int)sizeof(buf) - 1;
	if (o->len > 0 && o->err != err)
		emit_line(o); /* niente righe metà normali e metà di errore */
	o->err = err;
	for (int i = 0; i < n; i++) {
		if (buf[i] == '\n') {
			emit_line(o);
			o->err = err;
			continue;
		}
		if (o->len + 1 >= sizeof(o->line)) {
			emit_line(o);
			o->err = err;
		}
		o->line[o->len++] = buf[i];
	}
}

void dw_psn_say(dw_psn_out *o, const char *fmt, ...)
{
	va_list ap;
	va_start(ap, fmt);
	vsay(o, false, fmt, ap);
	va_end(ap);
}

void dw_psn_say_err(dw_psn_out *o, const char *fmt, ...)
{
	va_list ap;
	va_start(ap, fmt);
	vsay(o, true, fmt, ap);
	va_end(ap);
}

void dw_psn_out_flush(dw_psn_out *o)
{
	if (o->len > 0)
		emit_line(o);
}

void dw_psn_fmt_s(uint64_t ms, char *out, size_t cap)
{
	snprintf(out, cap, "%llu,%llu", (unsigned long long)(ms / 1000), (unsigned long long)((ms % 1000) / 100));
}

const char *dw_psn_yes_no(bool b) { return b ? "sì" : "no"; }

void dw_psn_print_http(dw_psn_out *o, const char *what, dw_err e, const dw_psn_http *info)
{
	if (info->status)
		dw_psn_say(o, "%s: HTTP %d in %u ms (%s)\n", what, info->status, (unsigned)info->ms,
		           info->tls_version[0] ? info->tls_version : "?");
	else
		dw_psn_say(o, "%s: non riuscita (%s) dopo %u ms\n", what, dw_err_str(e), (unsigned)info->ms);
	if (e == DW_ERR_CRYPTO)
		dw_psn_say(o, "  certificato del server non verificato: vedi il messaggio sopra (connessione rifiutata)\n");
	if (info->status && e != DW_OK) {
		dw_psn_say(o, "  risposta: %zu byte, campi: %s\n", info->body_len,
		           info->fields[0] ? info->fields : "(nessuno o non JSON)");
		if (info->error_code[0] || info->error_message[0])
			dw_psn_say(o, "  errore di Sony: codice %s, messaggio: %s\n", info->error_code[0] ? info->error_code : "?",
			           !info->error_message[0] ? "(nessuno)"
			           : dw_log_riservato()    ? "(non scritto: può nominare l'account)"
			                                   : info->error_message);
	}
}

void dw_psn_print_console(dw_psn_out *o, int idx, const dw_psn_console *k)
{
	char tail[5];
	dw_psn_console_tail(k, tail);
	dw_psn_say(o, "  %d) %s  %s%s%s\n", idx, dw_psn_platform_name(k->platform), k->name[0] ? "\"" : "",
	           k->name[0] ? dw_log_nome(k->name) : "(senza nome)", k->name[0] ? "\"" : "");
	if (k->state[0]) {
		const char *label = dw_psn_state_label(k->state);
		dw_psn_say(o, "     stato          : %s (%s: %s)\n", label ? label : "non riconosciuto", k->state_field,
		           k->state);
	} else {
		dw_psn_say(o, "     stato          : non indicato da PSN in questo elenco\n");
	}
	if (k->n_features >= 0)
		dw_psn_say(o, "     Remote Play    : %s (funzioni attive dichiarate: %d)\n", dw_psn_yes_no(k->remote_play),
		           k->n_features);
	else
		dw_psn_say(o, "     Remote Play    : no (elenco delle funzioni assente)\n");
	if (k->n_wake_modes > 0)
		dw_psn_say(o, "     accensione via rete: abilitata da %s\n",
		           k->wake_modes[0] ? k->wake_modes : "(modalità non leggibili)");
	else if (k->n_wake_modes == 0)
		dw_psn_say(o, "     accensione via rete: elenco vuoto (forse \"Abilita l'accensione della PS5 dalla "
		              "rete\" è spenta)\n");
	if (!dw_log_riservato())
		dw_psn_say(o, "     identificativo : ...%s (solo gli ultimi 4 caratteri)\n", tail);
	if (k->platform != DW_PSN_PLATFORM_PS5)
		dw_psn_say(o, "     (non supportata da Dreamware: solo PS5)\n");
}

void dw_psn_print_arrival(dw_psn_out *o, const char *what, int64_t at, int64_t since)
{
	char s[24];
	if (at < 0) {
		dw_psn_say(o, "  %-30s: non arrivato\n", what);
		return;
	}
	dw_psn_fmt_s((uint64_t)at, s, sizeof(s));
	dw_psn_say(o, "  %-30s: a +%s s", what, s);
	if (since >= 0 && at >= since) {
		dw_psn_fmt_s((uint64_t)(at - since), s, sizeof(s));
		dw_psn_say(o, " (%s s dopo il comando)", s);
	}
	dw_psn_say(o, "\n");
}

/* ------------------------------------------------------------ account */

/* I token da chi li conserva. Qui basta l'access token, che dura un'ora: quello di rinnovo vale per mesi e chi rinnova lo
 * rilegge sempre dal file, quindi non resta in memoria per tutta la partita. */
static dw_err tokens_prendi(dw_psn_account *a, bool force)
{
	dw_err e = a->tokens(a->tokens_user, a->t, force);
	if (e == DW_OK)
		dw_psn_wipe(a->t->refresh_token, sizeof(a->t->refresh_token));
	else
		dw_psn_wipe(a->t, sizeof(*a->t));
	return e;
}

dw_err dw_psn_account_open(dw_psn_account *a, dw_https *h, dw_psn_tokens_fn tokens, void *user, dw_psn_out *out)
{
	memset(a, 0, sizeof(*a));
	a->h = h;
	a->tokens = tokens;
	a->tokens_user = user;
	a->out = out;
	if (!h || !tokens)
		return DW_ERR_INVALID;
	a->t = (dw_psn_tokens *)calloc(1, sizeof(*a->t));
	if (!a->t)
		return DW_ERR_BUFFER;
	return tokens_prendi(a, false);
}

void dw_psn_account_close(dw_psn_account *a)
{
	if (a->t) {
		dw_psn_wipe(a->t, sizeof(*a->t));
		free(a->t);
	}
	memset(a, 0, sizeof(*a));
}

/* HTTP 401: il token non vale (orologio del dispositivo sbagliato?): un solo rinnovo
 * forzato per account aperto, poi la richiesta si ripete una volta. */
bool dw_psn_account_retry_401(dw_psn_account *a, dw_err e, int status)
{
	a->last_status = status;
	if (e != DW_ERR_REFUSED || status != 401 || a->forced)
		return false;
	a->forced = true;
	dw_psn_say(a->out, "Il server ha risposto 401 (token non accettato): provo un rinnovo e ripeto.\n");
	return tokens_prendi(a, true) == DW_OK;
}

dw_err dw_psn_fetch_consoles(dw_psn_account *a, dw_psn_platform p, dw_psn_console *out, int max, int *n,
                             int *total, bool show)
{
	dw_psn_http info;
	dw_err e;
	do {
		e = dw_psn_list_consoles(a->h, a->t->access_token, p, out, max, n, total, &info);
	} while (dw_psn_account_retry_401(a, e, info.status));
	if (show) {
		char what[64];
		snprintf(what, sizeof(what), "Elenco %s", dw_psn_platform_name(p));
		dw_psn_print_http(a->out, what, e, &info);
		if (e == DW_OK)
			dw_psn_say(a->out, "  console nell'elenco: %d%s\n", *total, *total > *n ? " (mostrate solo le prime)" : "");
		else if (e == DW_ERR_PARSE)
			dw_psn_say(a->out, "  risposta senza l'elenco \"clients\" atteso (campi: %s)\n",
			           info.fields[0] ? info.fields : "nessuno");
	}
	return e;
}

/* ------------------------------------------------------------ canale push */

void dw_psn_watch_init(dw_psn_watch *w, dw_ws *ws, uint64_t t0, dw_psn_out *out, bool (*stop)(void *user),
                       void *stop_user)
{
	memset(w, 0, sizeof(*w));
	w->ws = ws;
	w->t0 = t0;
	w->out = out;
	w->stop = stop;
	w->stop_user = stop_user;
	w->next_ping_at = dw_time_ms() + DW_PSN_PING_EVERY_MS;
	w->at_session_created = w->at_member_self = w->at_member_console = w->at_custom_data1 = -1;
	w->at_session_message = w->at_member_deleted = w->at_session_deleted = -1;
}

bool dw_psn_watch_alive(const dw_psn_watch *w) { return w->ws && !w->lost && !w->closed_by_server; }

static bool stop_requested(const dw_psn_watch *w) { return w->stop && w->stop(w->stop_user); }

bool dw_psn_watch_usable(const dw_psn_watch *w) { return dw_psn_watch_alive(w) && !stop_requested(w); }

static void stamp(const dw_psn_watch *w, char *out, size_t cap) { dw_psn_fmt_s(dw_time_ms() - w->t0, out, cap); }

static void set_once(int64_t *at, const dw_psn_watch *w)
{
	if (*at < 0)
		*at = (int64_t)(dw_time_ms() - w->t0);
}

static void watch_message(dw_psn_watch *w, const dw_ws_event *ev)
{
	dw_psn_out *o = w->out;
	dw_psn_push_msg *m = (dw_psn_push_msg *)calloc(1, sizeof(*m));
	if (!m)
		return;
	dw_psn_parse_push((const char *)ev->data, ev->len, m);
	w->n_msgs++;
	if (ev->type == DW_WS_EV_TEXT)
		w->n_text++;
	else
		w->n_binary++;
	unsigned kind = (unsigned)m->kind; /* sulla Vita l'enum non ha segno */
	if (kind < DW_ARRAY_LEN(w->by_kind))
		w->by_kind[kind]++;
	char ts[24];
	stamp(w, ts, sizeof(ts));
	dw_psn_say(o, "  +%s s  messaggio %s di %zu byte: %s", ts, ev->type == DW_WS_EV_TEXT ? "TEXT" : "BINARY", ev->len,
	           dw_psn_push_kind_name(m->kind));
	if (m->data_type[0])
		dw_psn_say(o, " [%s]", m->data_type);
	else if (m->data_type_hidden)
		dw_psn_say(o, " [dataType con caratteri inattesi: non mostrato]");
	dw_psn_say(o, "\n");
	if (m->kind != DW_PSN_PUSH_NOT_JSON)
		dw_psn_say(o, "           campi: %s%s%s\n", m->fields[0] ? m->fields : "(nessuno)",
		           m->data_fields[0] ? "; body.data: " : "", m->data_fields);

	switch (m->kind) {
	case DW_PSN_PUSH_SESSION_CREATED:
		set_once(&w->at_session_created, w);
		if (w->session_id && m->has_session_id)
			dw_psn_say(o, "           della nostra sessione: %s\n",
			           dw_psn_yes_no(strcmp(m->session_id, w->session_id) == 0));
		break;
	case DW_PSN_PUSH_MEMBER_CREATED:
		if (w->console_duid && m->has_member_duid) {
			bool is_console = dw_psn_hex_id_equal(m->member_duid, w->console_duid);
			dw_psn_say(o, "           è la PS5 scelta: %s\n", dw_psn_yes_no(is_console));
			set_once(is_console ? &w->at_member_console : &w->at_member_self, w);
		} else {
			set_once(&w->at_member_self, w);
		}
		break;
	case DW_PSN_PUSH_CUSTOM_DATA1:
		if (m->has_custom_data1) {
			uint8_t d[16];
			bool ok16 = dw_psn_decode_custom_data1(m->custom_data1, d) == DW_OK;
			dw_psn_wipe(d, sizeof(d));
			dw_psn_say(o, "           customData1 ARRIVATO (%zu caratteri; si decodifica in 16 byte: %s; "
			              "contenuto non mostrato)\n",
			           m->custom_data1_len, dw_psn_yes_no(ok16));
			if (w->at_custom_data1 < 0) {
				w->custom_data1_16 = ok16;
				if (w->keep_cd1 && m->custom_data1_len < sizeof(w->cd1)) {
					memcpy(w->cd1, m->custom_data1, m->custom_data1_len + 1);
					w->cd1_set = true;
				}
			}
			set_once(&w->at_custom_data1, w);
		} else {
			dw_psn_say(o, "           (senza il campo body.data.customData1)\n");
		}
		break;
	case DW_PSN_PUSH_SESSION_MESSAGE:
		set_once(&w->at_session_message, w);
		if (w->sq) {
			if (w->sq_count >= DW_PSN_WATCH_QUEUE) {
				w->sq_dropped++;
				dw_psn_say(o, "           (coda dei messaggi piena: scartato)\n");
				break;
			}
			dw_psn_sess_msg *sm = &w->sq[(w->sq_head + w->sq_count) % DW_PSN_WATCH_QUEUE];
			if (dw_psn_sess_msg_from_push((const char *)ev->data, ev->len, sm) != DW_OK) {
				w->sq_bad++;
				dw_psn_say(o, "           messaggio di sessione non interpretabile\n");
				break;
			}
			w->sq_count++;
			int by[4] = {0, 0, 0, 0};
			for (int i = 0; i < sm->n_cand; i++)
				by[sm->cand[i].type & 3]++;
			dw_psn_say(o, "           -> %s reqId %d, error %d", dw_psn_action_name(sm->action), sm->req_id, sm->error);
			if (sm->has_conn)
				dw_psn_say(o, ", candidati %d (LOCAL %d, STATIC %d, STUN %d, DERIVED %d%s)", sm->n_cand, by[1], by[0],
				           by[2], by[3], sm->n_cand_skipped ? ", altri scartati" : "");
			if (sm->peer_addr_fixed)
				dw_psn_say(o, ", localPeerAddr senza valore (corretto)");
			dw_psn_say(o, "\n");
		}
		break;
	case DW_PSN_PUSH_MEMBER_DELETED:
		set_once(&w->at_member_deleted, w);
		break;
	case DW_PSN_PUSH_SESSION_DELETED:
		set_once(&w->at_session_deleted, w);
		if (w->session_id && m->has_session_id)
			dw_psn_say(o, "           della nostra sessione: %s\n",
			           dw_psn_yes_no(strcmp(m->session_id, w->session_id) == 0));
		break;
	default:
		break;
	}
	dw_psn_wipe(m, sizeof(*m));
	free(m);
}

static void watch_loop(dw_psn_watch *w, uint64_t deadline, dw_psn_watch_done_fn done, bool use_stop)
{
	char ts[24];
	dw_psn_out *o = w->out;
	if (!w->ws)
		return;
	/* PONG in ritardo: prima di dichiararlo mancante si legge quello che è già in coda
	 * (una chiamata HTTP lunga può aver bloccato la lettura); si dichiara mancante solo
	 * quando una lettura senza attesa non trova più niente */
	bool draining = false, queue_empty = false;
	while (!w->lost && !w->closed_by_server && !(done && done(w)) && !(use_stop && stop_requested(w))) {
		uint64_t now = dw_time_ms();
		if (now >= deadline)
			break;
		if (!w->ping_pending)
			draining = queue_empty = false;
		if (w->ping_pending && now - w->ping_sent_at >= DW_PSN_PONG_WAIT_MS && !queue_empty)
			draining = true;
		if (w->ping_pending && now - w->ping_sent_at >= DW_PSN_PONG_WAIT_MS && queue_empty) {
			draining = queue_empty = false;
			w->missing_pongs++;
			w->ping_pending = false;
			stamp(w, ts, sizeof(ts));
			dw_psn_say(o, "  +%s s  PONG non arrivato entro %d s\n", ts, DW_PSN_PONG_WAIT_MS / 1000);
		}
		if (!w->ping_pending && now >= w->next_ping_at) {
			uint8_t p[4] = {(uint8_t)(w->ping_seq >> 24), (uint8_t)(w->ping_seq >> 16), (uint8_t)(w->ping_seq >> 8),
			                (uint8_t)w->ping_seq};
			if (dw_ws_send(w->ws, DW_WS_OP_PING, p, sizeof(p)) != DW_OK) {
				w->lost = true;
				stamp(w, ts, sizeof(ts));
				dw_psn_say(o, "  +%s s  invio del PING non riuscito: connessione persa\n", ts);
				break;
			}
			w->pings_sent++;
			w->ping_pending = true;
			w->ping_sent_at = now;
			w->next_ping_at = now + DW_PSN_PING_EVERY_MS;
		}
		uint64_t until = deadline < w->next_ping_at ? deadline : w->next_ping_at;
		if (w->ping_pending && w->ping_sent_at + DW_PSN_PONG_WAIT_MS < until)
			until = w->ping_sent_at + DW_PSN_PONG_WAIT_MS;
		uint64_t wait = until > now ? until - now : 0;
		if (wait > DW_PSN_WATCH_SLICE_MS)
			wait = DW_PSN_WATCH_SLICE_MS;
		if (draining)
			wait = 0;
		dw_ws_event ev;
		dw_err e = dw_ws_next(w->ws, (int)wait, &ev);
		if (draining && e == DW_OK && ev.type == DW_WS_EV_NONE)
			queue_empty = true;
		if (e != DW_OK) {
			w->lost = true;
			stamp(w, ts, sizeof(ts));
			dw_psn_say(o, "  +%s s  connessione persa o protocollo violato dal server (%s)\n", ts, dw_err_str(e));
			break;
		}
		stamp(w, ts, sizeof(ts));
		switch (ev.type) {
		case DW_WS_EV_TEXT:
		case DW_WS_EV_BINARY:
			watch_message(w, &ev);
			break;
		case DW_WS_EV_PING:
			w->server_pings++;
			dw_psn_say(o, "  +%s s  PING dal server (%zu byte), risposto con PONG\n", ts, ev.len);
			break;
		case DW_WS_EV_PONG: {
			uint32_t seq = ev.len == 4 ? ((uint32_t)ev.data[0] << 24 | (uint32_t)ev.data[1] << 16 |
			                              (uint32_t)ev.data[2] << 8 | ev.data[3])
			                           : 0xFFFFFFFFu;
			if (w->ping_pending && seq == w->ping_seq) {
				uint64_t rtt = dw_time_ms() - w->ping_sent_at;
				w->pongs++;
				w->rtt_sum += rtt;
				if (rtt > w->rtt_max)
					w->rtt_max = rtt;
				w->ping_pending = false;
				w->ping_seq++;
				dw_psn_say(o, "  +%s s  PING -> PONG in %llu ms\n", ts, (unsigned long long)rtt);
			} else {
				dw_psn_say(o, "  +%s s  PONG non richiesto (%zu byte)\n", ts, ev.len);
			}
			break;
		}
		case DW_WS_EV_CLOSE:
			w->closed_by_server = true;
			w->close_code = ev.close_code;
			dw_psn_say(o, "  +%s s  CLOSE dal server, codice %u\n", ts, (unsigned)ev.close_code);
			break;
		default:
			break;
		}
	}
}

void dw_psn_watch_until(dw_psn_watch *w, uint64_t deadline, dw_psn_watch_done_fn done)
{
	watch_loop(w, deadline, done, true);
}

void dw_psn_watch_until_nostop(dw_psn_watch *w, uint64_t deadline, dw_psn_watch_done_fn done)
{
	watch_loop(w, deadline, done, false);
}

void dw_psn_watch_service(dw_psn_watch *w)
{
	if (dw_psn_watch_usable(w))
		watch_loop(w, dw_time_ms() + 1, NULL, true);
}

bool dw_psn_watch_pop(dw_psn_watch *w, dw_psn_sess_msg *out)
{
	if (!w->sq || w->sq_count <= 0)
		return false;
	if (out)
		*out = w->sq[w->sq_head];
	dw_psn_wipe(&w->sq[w->sq_head], sizeof(w->sq[0]));
	w->sq_head = (w->sq_head + 1) % DW_PSN_WATCH_QUEUE;
	w->sq_count--;
	return true;
}

bool dw_psn_watch_session_ready(const dw_psn_watch *w)
{
	return w->at_session_created >= 0 && w->at_member_self >= 0;
}
bool dw_psn_watch_console_joined(const dw_psn_watch *w) { return w->at_member_console >= 0; }
bool dw_psn_watch_custom_data1(const dw_psn_watch *w) { return w->at_custom_data1 >= 0; }
bool dw_psn_watch_left(const dw_psn_watch *w) { return w->at_member_deleted >= 0 || w->at_session_deleted >= 0; }
bool dw_psn_watch_queue_ready(const dw_psn_watch *w) { return w->sq_count > 0 || w->at_session_deleted >= 0; }

static void print_watch_summary(const dw_psn_watch *w, uint64_t open_ms, uint16_t our_close, uint16_t peer_close)
{
	dw_psn_out *o = w->out;
	char s[24];
	dw_psn_fmt_s(open_ms, s, sizeof(s));
	dw_psn_say(o, "  canale aperto     : %s s; ", s);
	if (w->closed_by_server)
		dw_psn_say(o, "chiuso dal server con codice %u\n", (unsigned)w->close_code);
	else if (w->lost)
		dw_psn_say(o, "connessione persa\n");
	else if (our_close)
		dw_psn_say(o, "chiuso da noi con %u, risposta del server: %s\n", (unsigned)our_close,
		           peer_close ? (peer_close == DW_WS_CLOSE_NO_CODE ? "CLOSE senza codice" : "CLOSE")
		                      : "nessuna entro 3 s");
	else
		dw_psn_say(o, "ancora aperto\n");
	if (our_close && peer_close && !w->closed_by_server)
		dw_psn_say(o, "  codice del server : %u\n", (unsigned)peer_close);
	dw_psn_say(o, "  messaggi ricevuti : %d (TEXT %d, BINARY %d)", w->n_msgs, w->n_text, w->n_binary);
	bool first = true;
	for (int k = 0; k < (int)DW_ARRAY_LEN(w->by_kind); k++) {
		if (!w->by_kind[k])
			continue;
		dw_psn_say(o, "%s%s %d", first ? "; per tipo: " : ", ", dw_psn_push_kind_name((dw_psn_push_kind)k),
		           w->by_kind[k]);
		first = false;
	}
	dw_psn_say(o, "\n  ping/pong         : %d PING inviati, %d PONG", w->pings_sent, w->pongs);
	if (w->pongs)
		dw_psn_say(o, " (medio %llu ms, massimo %llu ms)", (unsigned long long)(w->rtt_sum / (uint64_t)w->pongs),
		           (unsigned long long)w->rtt_max);
	dw_psn_say(o, ", PONG mancanti %d; PING dal server %d\n", w->missing_pongs, w->server_pings);
}

void dw_psn_watch_close(dw_psn_watch *w, uint64_t opened_at)
{
	dw_psn_watch_close_wait(w, opened_at, 3000);
}

void dw_psn_watch_close_wait(dw_psn_watch *w, uint64_t opened_at, int wait_ms)
{
	uint16_t peer = 0, ours = 0;
	uint64_t open_ms = dw_time_ms() - opened_at;
	if (w->ws && !w->lost && !w->closed_by_server) {
		ours = DW_WS_CLOSE_NORMAL;
		dw_ws_close(w->ws, DW_WS_CLOSE_NORMAL, wait_ms, &peer);
	}
	dw_psn_say(w->out, "\nRiepilogo del canale push\n");
	print_watch_summary(w, open_ms, ours, peer);
}

static void print_handshake(dw_psn_out *o, dw_err e, const dw_ws_connect_info *ci, int retry_min, int retry_max)
{
	if (ci->hs.status == 0) {
		dw_psn_say(o, "WebSocket: connessione non riuscita (%s)%s\n", dw_err_str(e),
		           e == DW_ERR_CRYPTO ? ": certificato del nodo push non verificato" : "");
		if (e == DW_ERR_CRYPTO)
			dw_psn_say(o, "  Alcuni nodi push mandano solo il certificato finale: serve l'intermedio\n"
			              "  \"COMODO RSA Domain Validation Secure Server CA\" nel file CA (--ca).\n");
		return;
	}
	dw_psn_say(o, "WebSocket: TLS %s in %u ms; risposta all'upgrade: HTTP %d in %u ms\n", ci->tls_version,
	           (unsigned)ci->connect_ms, ci->hs.status, (unsigned)ci->upgrade_ms);
	if (ci->hs.status == 101) {
		dw_psn_say(o, "  Upgrade/Connection giusti: %s; Sec-WebSocket-Accept giusto: %s; protocollo: %s%s\n",
		           dw_psn_yes_no(ci->hs.upgrade_ok), dw_psn_yes_no(ci->hs.accept_ok),
		           ci->hs.protocol[0] ? ci->hs.protocol : "(non indicato)",
		           ci->hs.extensions ? "; ESTENSIONI imposte dal server (non supportate)" : "");
		if (e != DW_OK)
			dw_psn_say(o, "  handshake NON valido secondo l'RFC 6455: connessione chiusa\n");
		return;
	}
	if (ci->hs.status == 403)
		dw_psn_say(o, "  403: Sony rifiuta il canale push (token senza il duid giusto, o token non valido).\n");
	if (retry_min >= 0 || retry_max >= 0)
		dw_psn_say(o, "  Sony chiede di aspettare prima di riprovare: da %d a %d secondi. Non riprovare prima.\n",
		           retry_min, retry_max);
	else
		dw_psn_say(o, "  nessun intervallo di attesa indicato dal server\n");
}

#define PUSH_NODE_TRIES 3

dw_err dw_psn_open_push(dw_psn_account *a, const char *fake_token, dw_ws **ws, dw_ws_connect_info *ci,
                        int *retry_min, int *retry_max)
{
	dw_psn_out *o = a->out;
	char host[256], prev[256] = "";
	uint16_t port = 443;
	dw_psn_http info;
	dw_err e = DW_ERR_UNKNOWN;
	int rmin = -1, rmax = -1;
	for (int attempt = 1; attempt <= PUSH_NODE_TRIES; attempt++) {
		do {
			e = dw_psn_push_server(a->h, a->t->access_token, host, sizeof(host), &port, &info);
		} while (dw_psn_account_retry_401(a, e, info.status));
		dw_psn_print_http(o, "Indirizzo del server push (serveraddr)", e, &info);
		if (e != DW_OK) {
			if (e == DW_ERR_INVALID)
				dw_psn_say(o, "  il nome del nodo manca o non è nel dominio dei server push di Sony: non mi "
				              "collego (il token andrebbe a un altro server)\n");
			dw_psn_wipe(prev, sizeof(prev));
			return e;
		}
		char shown[128];
		dw_host_for_log(host, shown, sizeof(shown));
		bool same = prev[0] && strcmp(prev, host) == 0;
		dw_psn_say(o, "  nodo push: %s, porta %u%s\n", shown, (unsigned)port,
		           attempt > 1 ? (same ? " (lo stesso di prima)" : " (un altro nodo)") : "");
		if (same) {
			e = DW_ERR_CRYPTO;
			break;
		}
		dw_strlcpy(prev, host, sizeof(prev));
		while (true) {
			const char *tok = fake_token ? fake_token : a->t->access_token;
			e = dw_psn_push_connect(a->h, tok, host, port, DW_PSN_WS_TIMEOUT_MS, ws, ci, &rmin, &rmax);
			if (fake_token || !dw_psn_account_retry_401(a, e, ci->hs.status))
				break;
		}
		if (e != DW_ERR_CRYPTO || attempt == PUSH_NODE_TRIES)
			break;
		dw_psn_say(o, "Certificato del nodo non verificato: chiedo un altro nodo (tentativo %d di %d).\n", attempt + 1,
		           PUSH_NODE_TRIES);
	}
	dw_psn_wipe(prev, sizeof(prev));
	dw_psn_wipe(host, sizeof(host));
	print_handshake(o, e, ci, rmin, rmax);
	if (retry_min)
		*retry_min = rmin;
	if (retry_max)
		*retry_max = rmax;
	return e;
}
