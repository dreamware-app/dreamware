/* SPDX-License-Identifier: AGPL-3.0-or-later
 * Gioco fuori casa: la sequenza "connetti alla console via PSN" (dw/psn_connect.h),
 * spostata qui da pc/psn_rp_cli.c (tappa 2 della Vita) con le stesse righe di
 * diagnosi. Fatti del protocollo: note research_notes/Gioco fuori casa/
 * segnalazione_psn.md (codice scritto da zero).
 *
 * REGOLA: mai nelle righe né nei log token, ID account, duid completi, identificativi
 * completi di console o sessioni, customData1, chiavi, IP pubblici.
 */
#include "dw/psn_connect.h"
#include "dw/crypto.h"
#include "dw/json.h"
#include "dw/net.h"
#include "dw/stun.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define WAIT_NOTIFY_MS 30000 /* creazione e avvio: 30 s per notifica, come chiaki-ng */
#define LEAVE_WAIT_MS 3000
#define LEAVE_HTTP_MS 3000   /* DELETE in chiusura: di solito ~0,3 s; la chiusura non blocca a lungo */
#define CLOSE_WS_WAIT_MS 3000
#define PUNCH_STUN_TIMEOUT_MS 1500
/* canale DATA: il ctrl è già aperto, quindi STUN più breve (2 server da 1 s) e servito a
 * fette (revisione dei passi 4-5: prima bloccava fino a 6 s) */
#define DATA_STUN_SERVERS 2
#define DATA_STUN_TIMEOUT_MS 1000
#define SESSION_ID_WAIT_MS 10000 /* come chiaki-ng */
#define SWITCH_WAIT_MS 5000      /* conferma di "passa allo stream", come chiaki-ng */
#define STREAM_START_MS 10000    /* BANG e STREAMINFO dopo l'handshake Takion */
#define BED_WAIT_MS 2000
#define SLICE_MS 100             /* attese a fette: l'annullamento vale entro ~100 ms */
#define SVC_SLICE_MS 200         /* thread di servizio: attesa sul canale push per giro */
#define SVC_STACK (64 * 1024)    /* TLS: come DWTLS_STACK della Vita */
#define FALLBACK_SERVICE_MS 250  /* senza thread di servizio: canale push dal ciclo dello stream */

/* chi usa la configurazione HTTPS e quindi che cosa vuol dire "annullato" */
enum { HTTPS_CONNECT = 0, HTTPS_SERVICE, HTTPS_CLOSING };

static volatile int g_active;

int dw_psnc_active(void) { return dw_flag_get(&g_active); }

/* ------------------------------------------------------------ nomi */

const char *dw_psnc_phase_name(dw_psnc_phase p)
{
	switch (p) {
	case DW_PSNC_PH_NONE: return "Preparo il collegamento";
	case DW_PSNC_PH_LOGIN: return "Accesso a PSN";
	case DW_PSNC_PH_FIND: return "Cerco la PS5";
	case DW_PSNC_PH_PSN: return "Mi collego a PSN";
	case DW_PSNC_PH_WAKE: return "Chiedo alla PS5 di avviare la partita";
	case DW_PSNC_PH_WAKE_AGAIN: return "La PS5 non risponde ancora: riprovo";
	case DW_PSNC_PH_PUNCH: return "Apro il collegamento diretto";
	case DW_PSNC_PH_REGIST: return "Mi faccio riconoscere dalla PS5";
	case DW_PSNC_PH_SESSION: return "Avvio la sessione";
	case DW_PSNC_PH_PUNCH_DATA: return "Apro il canale dello streaming";
	case DW_PSNC_PH_STREAM: return "Avvio lo streaming";
	case DW_PSNC_PH_PLAYING: return "In gioco";
	case DW_PSNC_PH_CLOSING: return "Chiudo il collegamento";
	}
	return "?";
}

const char *dw_psnc_status_str(dw_psnc_status s)
{
	switch (s) {
	case DW_PSNC_OK: return "riuscita";
	case DW_PSNC_CANCELLED: return "annullata";
	case DW_PSNC_AUTH: return "accesso a PSN da rifare";
	case DW_PSNC_CLOCK: return "ora del dispositivo sbagliata";
	case DW_PSNC_UNREACHABLE: return "PSN non raggiungibile";
	case DW_PSNC_CERT: return "certificato di PSN non riconosciuto";
	case DW_PSNC_NO_CONSOLE: return "console non disponibile via PSN";
	case DW_PSNC_COOLDOWN: return "PSN chiede di aspettare";
	case DW_PSNC_PSN: return "risposta inattesa di PSN";
	case DW_PSNC_NO_ANSWER: return "la PS5 non ha risposto";
	case DW_PSNC_PUNCH: return "collegamento diretto non riuscito";
	case DW_PSNC_REGIST: return "registrazione PSN non riuscita";
	case DW_PSNC_IN_USE: return "un'altra sessione Remote Play è attiva";
	case DW_PSNC_SESSION: return "sessione non avviata";
	case DW_PSNC_STREAM: return "stream non avviato";
	case DW_PSNC_PUSH_LOST: return "canale push perso";
	case DW_PSNC_TERMINATED: return "la PS5 ha chiuso la sessione";
	case DW_PSNC_ERROR: return "errore interno";
	}
	return "?";
}

dw_psnc_status dw_psnc_status_for(dw_err e, int http_status, dw_psnc_status otherwise)
{
	switch (e) {
	case DW_OK: return DW_PSNC_OK;
	case DW_ERR_CANCELLED: return DW_PSNC_CANCELLED;
	case DW_ERR_CLOCK: return DW_PSNC_CLOCK;
	case DW_ERR_CRYPTO: return DW_PSNC_CERT;
	case DW_ERR_NETWORK:
	case DW_ERR_TIMEOUT: return DW_PSNC_UNREACHABLE;
	case DW_ERR_BUFFER: return DW_PSNC_ERROR;
	case DW_ERR_REFUSED:
		if (http_status == 401 || http_status == 403)
			return DW_PSNC_AUTH;
		return otherwise;
	default: return otherwise;
	}
}

dw_psnc_wake_step dw_psnc_wake_plan(uint64_t elapsed_ms, int sent, uint64_t *until_ms)
{
	if (until_ms)
		*until_ms = DW_PSNC_WAKE_TOTAL_MS;
	if (elapsed_ms >= DW_PSNC_WAKE_TOTAL_MS)
		return DW_PSNC_WAKE_GIVE_UP;
	if (sent < 2 && elapsed_ms >= DW_PSNC_WAKE_RESEND_MS)
		return DW_PSNC_WAKE_RESEND;
	if (until_ms && sent < 2)
		*until_ms = DW_PSNC_WAKE_RESEND_MS;
	return DW_PSNC_WAKE_WAIT;
}

void dw_psnc_opts_default(dw_psnc_opts *o)
{
	memset(o, 0, sizeof(*o));
	o->goal = DW_PSNC_UNTIL_STREAM;
	dw_stream_config_default(&o->stream_cfg);
	o->stream_cfg.mtu = DW_STREAM_MTU_REMOTE;
}

/* ------------------------------------------------------------ appoggi */

static int64_t since_t0(const dw_psnc *c) { return (int64_t)(dw_time_ms() - c->t0); }

static void phase(dw_psnc *c, dw_psnc_phase ph)
{
	c->r.phase = ph;
	if (c->o.on_phase)
		c->o.on_phase(c->o.user, ph);
}

/* Solo dal thread principale: annullamento chiesto dal chiamante (sulla Vita la
 * callback disegna anche l'interfaccia). */
static bool user_cancelled(dw_psnc *c) { return c->o.cancel && c->o.cancel(c->o.user); }

static bool cancel_cb(void *user) { return user_cancelled((dw_psnc *)user); }

static bool term(dw_psnc *c) { return dw_flag_get(&c->terminated) != 0; }

/* stop del canale push: il chiamante (thread principale) o la fine del thread di servizio */
static bool watch_stop_main(void *user) { return user_cancelled((dw_psnc *)user); }
static bool watch_stop_svc(void *user) { return dw_flag_get(&((dw_psnc *)user)->svc_stop) != 0; }

static bool https_cancel(void *user)
{
	dw_psnc *c = (dw_psnc *)user;
	switch (c->https_mode) {
	case HTTPS_CONNECT: return user_cancelled(c);
	case HTTPS_SERVICE: return dw_flag_get(&c->svc_stop) != 0;
	default: return false; /* chiusura: si va fino in fondo */
	}
}

/* Token del chiamante senza annullamento (revisione della tappa 2): un rinnovo interrotto a
 * metà può far perdere il refresh token nuovo (Sony può cambiarlo a ogni uso) e obbligare a
 * rifare l'accesso. https_mode lo legge solo il thread che sta usando HTTPS, cioè questo. */
static dw_err tokens_nocancel(void *user, dw_psn_tokens *t, bool force)
{
	dw_psnc *c = (dw_psnc *)user;
	int m = c->https_mode;
	c->https_mode = HTTPS_CLOSING;
	dw_err e = c->o.tokens(c->o.tokens_user, t, force);
	c->https_mode = m;
	return e;
}

/* Fine con un esito. Se il chiamante ha annullato, l'esito è "annullata". */
static dw_err stop(dw_psnc *c, dw_psnc_status st, dw_err e)
{
	if (st != DW_PSNC_OK && st != DW_PSNC_CANCELLED && user_cancelled(c))
		st = DW_PSNC_CANCELLED;
	if (st == DW_PSNC_CANCELLED)
		e = DW_ERR_CANCELLED;
	c->r.status = st;
	c->r.err = e != DW_OK ? e : (st == DW_PSNC_OK ? DW_OK : DW_ERR_UNKNOWN);
	return c->r.err;
}

/* Esito quando il canale push si ferma durante un'attesa. */
static dw_psnc_status push_status(dw_psnc *c)
{
	if (term(c) || c->w.at_session_deleted >= 0)
		return DW_PSNC_TERMINATED;
	if (!dw_psn_watch_alive(&c->w))
		return DW_PSNC_PUSH_LOST;
	return DW_PSNC_CANCELLED;
}

static void print_ms(dw_psn_out *o, const char *what, int64_t ms)
{
	char s[24];
	if (ms < 0) {
		dw_psn_say(o, "  %-36s: -\n", what);
		return;
	}
	dw_psn_fmt_s((uint64_t)ms, s, sizeof(s));
	dw_psn_say(o, "  %-36s: %s s\n", what, s);
}

/* Candidato a schermo: tipo e indirizzo reso sicuro; la porta solo se l'indirizzo è
 * privato. */
static void print_candidate(dw_psn_out *o, const char *pre, const dw_psn_candidate *k)
{
	char a[32];
	dw_psn_addr_for_log(k->addr, a, sizeof(a));
	bool priv = strcmp(a, "pubblico") != 0;
	dw_psn_say(o, "%s%s %s", pre, dw_psn_cand_type_name(k->type), a);
	if (priv)
		dw_psn_say(o, " porta %u", (unsigned)k->port);
	dw_psn_say(o, "\n");
}

/* ------------------------------------------------------------ canale dei messaggi di sessione
 * POST HTTPS in uscita, canale push (osservato da c->w) in entrata. */

static void ws_service(dw_psnc *c)
{
	if (!c->svc)
		dw_psn_watch_service(&c->w);
}

/* Serve il canale ctrl senza attese (heartbeat, conferme, ritrasmissioni). */
static void ctrl_service(dw_psnc *c)
{
	if (c->sig_ctrl && c->ss.link == DW_SESSION_OPEN)
		dw_session_pump(&c->ss, 0, false);
}

static dw_err sig_send(void *user, const char *body)
{
	dw_psnc *c = (dw_psnc *)user;
	dw_psn_out *o = c->w.out; /* del thread che sta servendo il canale */
	const size_t cap = 8192;
	char *env = (char *)malloc(cap);
	if (!env)
		return DW_ERR_BUFFER;
	char act[16] = "?";
	dw_json_get_string(body, strlen(body), "action", act, sizeof(act), NULL);
	dw_err e = DW_ERR_BUFFER;
	dw_psn_http info;
	memset(&info, 0, sizeof(info));
	if (dw_psn_msg_envelope(body, c->account, c->k->duid, env, cap) > 0) {
		do {
			e = dw_psn_session_message(c->acc.h, c->acc.t->access_token, c->sess.session_id, env, &info);
		} while (dw_psn_account_retry_401(&c->acc, e, info.status));
	}
	dw_psn_wipe(env, cap);
	free(env);
	char ts[24];
	dw_psn_fmt_s(dw_time_ms() - c->w.t0, ts, sizeof(ts));
	if (e == DW_OK) {
		c->sent++;
		if ((int)info.ms > c->send_ms_max)
			c->send_ms_max = (int)info.ms;
		dw_psn_say(o, "  +%s s  -> %s mandato alla PS5 (HTTP %d in %u ms)\n", ts, act, info.status, (unsigned)info.ms);
	} else {
		char what[64];
		snprintf(what, sizeof(what), "  +%s s  -> invio di %s", ts, act);
		dw_psn_print_http(o, what, e, &info);
	}
	return e;
}

/* solo dal thread principale (holepunch) */
static dw_err sig_next(void *user, int timeout_ms, dw_psn_sess_msg *out)
{
	dw_psnc *c = (dw_psnc *)user;
	dw_psn_watch *w = &c->w;
	uint64_t deadline = dw_time_ms() + (uint64_t)(timeout_ms > 0 ? timeout_ms : 0);
	while (true) {
		if (dw_psn_watch_pop(w, out))
			return DW_OK;
		if (w->at_session_deleted >= 0)
			return DW_ERR_REFUSED; /* sessione PSN chiusa */
		if (user_cancelled(c))
			return DW_ERR_CANCELLED;
		if (!dw_psn_watch_alive(w))
			return DW_ERR_NETWORK;
		uint64_t now = dw_time_ms();
		if (now >= deadline)
			return DW_ERR_TIMEOUT;
		/* con il canale ctrl aperto si attende a fette brevi, servendolo in mezzo */
		uint64_t until = deadline;
		if (c->sig_ctrl && until > now + SLICE_MS)
			until = now + SLICE_MS;
		dw_psn_watch_until(w, until, dw_psn_watch_queue_ready);
		ctrl_service(c);
	}
}

static bool sig_idle(void *user)
{
	dw_psnc *c = (dw_psnc *)user;
	ws_service(c);
	ctrl_service(c);
	return user_cancelled(c);
}

/* La console ha già mandato l'OFFER del canale DATA? Le ripetizioni dell'OFFER CTRL non
 * contano (revisione dei passi 4-5: altrimenti il punch DATA userebbe i candidati CTRL). */
static bool queue_has_offer(const dw_psn_watch *w, const dw_psn_punch *pd)
{
	for (int i = 0; i < w->sq_count; i++) {
		const dw_psn_sess_msg *m = &w->sq[(w->sq_head + i) % DW_PSN_WATCH_QUEUE];
		if (m->action == DW_PSN_ACT_OFFER && m->has_conn && !dw_psn_punch_is_stale_offer(pd, m))
			return true;
	}
	return false;
}

/* Dopo il punch DATA nessuno legge più la coda dei messaggi della PS5: la si svuota qui
 * (revisione dei passi 4-5). Alle OFFER ripetute si risponde RESULT, come chiaki-ng (note
 * par. 4.2); TERMINATE o la sessione PSN chiusa fermano la partita. Le risposte sono POST
 * HTTPS bloccanti (~0,3 s sul PC, fino a ~0,7 s sulla Vita): per questo di norma gira nel
 * thread di servizio. */
static void sq_service(dw_psnc *c)
{
	dw_psn_watch *w = &c->w;
	if (!c->serve_queue)
		return;
	if (w->at_session_deleted >= 0 && !term(c)) {
		dw_flag_set(&c->terminated, 1);
		dw_psn_say(w->out, "  la sessione PSN risulta chiusa: fermo la prova\n");
	}
	dw_psn_sess_msg *m = (dw_psn_sess_msg *)malloc(sizeof(*m));
	if (!m)
		return;
	while (dw_psn_watch_pop(w, m)) {
		dw_psn_action a = m->action;
		int req = m->req_id;
		dw_psn_wipe(m, sizeof(*m));
		c->late_msgs++;
		if (a == DW_PSN_ACT_OFFER) {
			char body[256];
			if (dw_psn_msg_body(DW_PSN_ACT_RESULT, req, NULL, body, sizeof(body)) > 0 && sig_send(c, body) == DW_OK)
				c->auto_results++;
		} else if (a == DW_PSN_ACT_TERMINATE && !term(c)) {
			dw_flag_set(&c->terminated, 1);
			dw_psn_say(w->out, "  la PS5 ha mandato TERMINATE: fermo la prova\n");
		}
	}
	free(m);
}

/* ------------------------------------------------------------ thread di servizio */

static bool svc_queue(const dw_psn_watch *w) { return w->sq_count > 0; }

static void svc_main(void *arg)
{
	dw_psnc *c = (dw_psnc *)arg;
	while (!dw_flag_get(&c->svc_stop)) {
		if (!dw_psn_watch_alive(&c->w)) {
			dw_flag_set(&c->push_lost, 1); /* niente più da servire: il thread finisce */
			break;
		}
		/* dorme sul socket del canale push (al massimo SVC_SLICE_MS), poi la coda */
		dw_psn_watch_until(&c->w, dw_time_ms() + SVC_SLICE_MS, svc_queue);
		sq_service(c);
	}
	if (!dw_psn_watch_alive(&c->w))
		dw_flag_set(&c->push_lost, 1);
	dw_psn_out_flush(&c->out_svc);
}

/* Dal punch DATA in poi il canale push e la coda li serve il thread di servizio. Se il
 * thread non parte, li serve il thread principale come prima (con le pause delle POST). */
static void svc_start(dw_psnc *c)
{
	c->serve_queue = true;
	if (!c->have_watch || c->svc)
		return;
	dw_psn_out_flush(&c->out);
	c->w.out = &c->out_svc;
	c->acc.out = &c->out_svc;
	c->w.stop = watch_stop_svc;
	c->w.stop_user = c;
	c->https_mode = HTTPS_SERVICE;
	dw_flag_set(&c->svc_stop, 0);
	dw_flag_set(&c->push_lost, 0);
	c->svc = dw_thread_start("dw_psn_svc", svc_main, c, SVC_STACK);
	if (!c->svc) {
		c->w.out = &c->out;
		c->acc.out = &c->out;
		c->w.stop = watch_stop_main;
		c->https_mode = HTTPS_CONNECT;
		DW_LOGW("psn: thread di servizio non avviato: canale push servito dal ciclo principale");
	}
}

static void svc_join(dw_psnc *c)
{
	if (!c->svc)
		return;
	dw_flag_set(&c->svc_stop, 1);
	dw_thread_join(c->svc);
	c->svc = NULL;
	dw_psn_out_flush(&c->out_svc);
	c->w.out = &c->out;
	c->acc.out = &c->out;
	c->w.stop = watch_stop_main;
	c->w.stop_user = c;
	c->https_mode = HTTPS_CONNECT;
}

/* ------------------------------------------------------------ holepunch e canale ctrl */

/* Attesa del SESSION_ID (o tenuta del canale) a fette, servendo anche il canale push e,
 * dopo il punch DATA, la coda dei messaggi della PS5 (se non c'è il thread di servizio).
 * pd non NULL: si esce anche quando la console manda l'OFFER del canale DATA. */
static dw_err pump_with_ws(dw_psnc *c, int ms, bool until_id, const dw_psn_punch *pd)
{
	dw_session *ss = &c->ss;
	uint64_t deadline = dw_time_ms() + (uint64_t)ms;
	while (!user_cancelled(c) && !term(c)) {
		uint64_t now = dw_time_ms();
		if (now >= deadline)
			return DW_OK;
		int slice = (int)(deadline - now);
		if (slice > SLICE_MS)
			slice = SLICE_MS;
		dw_err e = until_id ? dw_session_wait_id(ss, slice) : dw_session_pump(ss, slice, false);
		if (e != DW_OK)
			return e;
		if (until_id && ss->have_session_id)
			return DW_OK;
		if (!c->svc) {
			ws_service(c);
			sq_service(c);
		}
		if (pd && !c->svc && queue_has_offer(&c->w, pd))
			return DW_OK;
	}
	return term(c) ? DW_ERR_REFUSED : DW_ERR_CANCELLED;
}

static void print_punch(dw_psnc *c, const char *what, const dw_psn_punch *p, dw_err e)
{
	dw_psn_out *o = &c->out;
	dw_psn_say(o, "%s: %s", what, e == DW_OK ? "CANALE APERTO" : "non riuscito");
	if (e != DW_OK)
		dw_psn_say(o, " durante \"%s\" (%s)%s", dw_psn_punch_stage_name(p->stage), dw_err_str(e),
		           p->terminated ? ", la PS5 ha mandato TERMINATE" : "");
	dw_psn_say(o, "\n");
	dw_psn_say(o, "  candidati della PS5: %d (LOCAL %d, STATIC %d, STUN %d, DERIVED %d), scartati %d\n",
	           p->console_cands, p->console_by_type[1], p->console_by_type[0], p->console_by_type[2],
	           p->console_by_type[3], p->console_skipped);
	dw_psn_say(o, "  pacchetti da 88 byte: %d giri, %d richieste mandate; richieste della PS5: %d durante la "
	              "prova,\n    %d dopo la scelta, %d dopo l'ACCEPT (risposte mandate %d); %d risposte alla nostra "
	              "richiesta\n    (%d con id diverso), %d DERIVED, %d ignorati\n",
	           p->rounds, p->req_sent, p->req_from_console, p->post_requests, p->extra_requests, p->resp_sent,
	           p->resp_received, p->resp_bad_id, p->derived, p->ignored);
	dw_psn_say(o, "  messaggi: %d mandati finora (POST più lento %d ms), OFFER ripetute confermate %d, OFFER CTRL "
	              "in ritardo scartate %d,\n    altri ignorati %d, error nel RESULT della nostra OFFER %d\n",
	           c->sent, c->send_ms_max, p->dup_offers, p->stale_offers, p->other_msgs, p->console_result_error);
	if (e == DW_OK)
		print_candidate(o, "  candidato scelto: ", &p->chosen);
}

static void print_punch_times(dw_psnc *c, const char *what, const dw_psn_punch *p, int64_t start, int64_t end, bool ok)
{
	dw_psn_out *o = &c->out;
	char line[64];
	snprintf(line, sizeof(line), "inizio holepunch %s", what);
	print_ms(o, line, start);
	if (p->at_offer)
		print_ms(o, "  OFFER della PS5 (dall'inizio punch)", p->at_offer);
	if (p->at_result)
		print_ms(o, "  RESULT della nostra OFFER", p->at_result);
	if (p->at_checked)
		print_ms(o, "  candidato raggiunto", p->at_checked);
	if (p->at_accept)
		print_ms(o, "  ACCEPT della PS5", p->at_accept);
	snprintf(line, sizeof(line), "%s %s", ok ? "canale aperto:" : "holepunch fallito:", what);
	print_ms(o, line, end);
}

static bool sid_arrived(const dw_session *ss)
{
	/* arrivato = la console ha mandato il suo SESSION_ID: un ID valido oppure il testo fisso
	 * "InvalidSessionId" che la nostra PS5 manda anche in casa (si usa l'ID di ripiego) */
	return ss->have_session_id && (!ss->session_id_fallback || ss->session_id_invalid);
}

/* esito di un holepunch fallito */
static dw_psnc_status punch_status(dw_psnc *c, const dw_psn_punch *p, dw_err e)
{
	if (e == DW_ERR_CANCELLED)
		return DW_PSNC_CANCELLED;
	if (p->terminated || term(c) || c->w.at_session_deleted >= 0)
		return DW_PSNC_TERMINATED;
	if (c->have_watch && !dw_psn_watch_alive(&c->w))
		return DW_PSNC_PUSH_LOST;
	if (e == DW_ERR_BUFFER)
		return DW_PSNC_ERROR;
	if (e == DW_ERR_CLOCK || e == DW_ERR_CRYPTO) /* messaggi di sessione via HTTPS */
		return dw_psnc_status_for(e, 0, DW_PSNC_PUNCH);
	return DW_PSNC_PUNCH; /* di solito nessun candidato raggiungibile (DW_ERR_TIMEOUT) */
}

/* ------------------------------------------------------------ passo 6: avvio dello stream */

/* "Passa allo stream" (senza Senkusha) e Takion sul socket DATA del holepunch. */
static dw_err stream_begin(dw_psnc *c)
{
	dw_psn_out *o = &c->out;
	dw_session *ss = &c->ss;
	dw_psnc_result *r = &c->r;
	phase(c, DW_PSNC_PH_STREAM);
	if (c->o.before_stream && !c->o.before_stream(c->o.user)) {
		dw_psn_say(o, "Niente stream: preparazione non riuscita\n");
		return stop(c, DW_PSNC_ERROR, DW_ERR_BUFFER);
	}
	dw_psn_say(o, "\n\"Passa allo stream\" sul canale ctrl (senza Senkusha)...\n");
	uint64_t t_sw = dw_time_ms();
	r->at_switch_sent = (int64_t)(t_sw - c->t0);
	dw_err e = dw_session_send_stream_switch(ss);
	if (e != DW_OK) {
		dw_psn_say(o, "  invio non riuscito (%s)\n", dw_err_str(e));
		return stop(c, DW_PSNC_STREAM, e);
	}
	uint64_t deadline = t_sw + SWITCH_WAIT_MS;
	while (!ss->stream_switch_ok && ss->link == DW_SESSION_OPEN && !user_cancelled(c) && !term(c)) {
		uint64_t now = dw_time_ms();
		if (now >= deadline)
			break;
		int slice = (int)(deadline - now);
		if (slice > SLICE_MS)
			slice = SLICE_MS;
		if (dw_session_wait_stream_switch(ss, slice) != DW_OK)
			break;
		if (!c->svc) {
			ws_service(c);
			sq_service(c);
		}
	}
	r->switch_ok = ss->stream_switch_ok;
	if (r->switch_ok) {
		r->at_switch_ok = since_t0(c);
		r->switch_ms = (uint32_t)(r->at_switch_ok - r->at_switch_sent);
		dw_psn_say(o, "  la PS5 ha confermato (messaggio ctrl 0x34) dopo %u ms\n", (unsigned)r->switch_ms);
	} else {
		dw_psn_say(o, "  nessuna conferma 0x34 in %d s (canale ctrl %s)\n", SWITCH_WAIT_MS / 1000,
		           ss->link == DW_SESSION_OPEN ? "aperto" : "chiuso");
		if (ss->link != DW_SESSION_OPEN)
			return stop(c, DW_PSNC_SESSION, DW_ERR_NETWORK);
		if (term(c))
			return stop(c, DW_PSNC_TERMINATED, DW_ERR_REFUSED);
		if (user_cancelled(c))
			return stop(c, DW_PSNC_CANCELLED, DW_ERR_CANCELLED);
		dw_psn_say(o, "  provo comunque Takion, per capire se serve Senkusha\n");
	}
	if (term(c))
		return stop(c, DW_PSNC_TERMINATED, DW_ERR_REFUSED);
	if (user_cancelled(c))
		return stop(c, DW_PSNC_CANCELLED, DW_ERR_CANCELLED);

	dw_stream_config cfg = c->o.stream_cfg;
	dw_stream *st = c->o.stream;
	dw_psn_say(o, "\nTakion sul canale DATA (%dx%d@%d, %d kbps, MTU %d)...\n", cfg.width, cfg.height, cfg.max_fps,
	           cfg.bitrate_kbps, cfg.mtu);
	c->t_tk = dw_time_ms();
	e = dw_stream_start_on(st, ss, &cfg, c->o.on_av, c->o.av_user, STREAM_START_MS, c->pd.sock, &c->pd.peer, cancel_cb,
	                       c);
	if (e != DW_OK) {
		dw_psn_say(o, "Avvio dello stream fallito: %s%s%s (canale ctrl %s)\n", dw_err_str(e),
		           st->disconnected_by_console ? ", la PS5 chiude: " : "", st->disconnect_reason,
		           ss->link == DW_SESSION_OPEN ? "aperto" : "chiuso");
		return stop(c, e == DW_ERR_CANCELLED ? DW_PSNC_CANCELLED : DW_PSNC_STREAM, e);
	}
	uint64_t t_on = dw_time_ms();
	r->stream_ok = true;
	r->takion_ms = (uint32_t)(t_on - c->t_tk);
	r->at_takion_ok = (int64_t)(t_on - c->t0);
	dw_psn_say(o, "Stream avviato in %u ms (handshake, BIG/BANG, STREAMINFO): %dx%d, video header %zu byte\n",
	           (unsigned)r->takion_ms, st->width, st->height, st->video_header_len);
	phase(c, DW_PSNC_PH_PLAYING);
	return stop(c, DW_PSNC_OK, DW_OK);
}

/* ------------------------------------------------------------ comando di avvio */

/* Comando remotePlay alla PS5 scelta, nella nostra sessione (con il rinnovo dopo un 401). */
static dw_err send_remote_play(dw_psnc *c, dw_psn_http *info)
{
	dw_err e;
	do {
		e = dw_psn_start_remote_play(c->acc.h, c->acc.t->access_token, c->k->duid, c->account, c->sess.session_id,
		                             c->data1, c->data2, info);
	} while (dw_psn_account_retry_401(&c->acc, e, info->status));
	return e;
}

/* la PS5 ha risposto: è entrata nella sessione (o ha già pubblicato customData1) */
static bool wake_answered(const dw_psn_watch *w)
{
	return dw_psn_watch_console_joined(w) || dw_psn_watch_custom_data1(w);
}

/* Attesa della PS5 dopo il primo comando (mandato a t_cmd): se in DW_PSNC_WAKE_RESEND_MS non
 * entra nella sessione si rimanda il comando, in tutto si aspetta DW_PSNC_WAKE_TOTAL_MS
 * (dw_psnc_wake_plan). Canale push e HTTPS a fette: annullamento entro ~100 ms (la
 * risoluzione del nome per il secondo comando no, come in tutta la sequenza). DW_OK anche
 * se la PS5 non risponde (lo dice customData1 mancante); DW_ERR_CANCELLED se annullato
 * durante il secondo comando. */
static dw_err wake_wait(dw_psnc *c, uint64_t t_cmd)
{
	dw_psn_out *o = &c->out;
	dw_psnc_result *r = &c->r;
	char s[24];
	while (!wake_answered(&c->w) && dw_psn_watch_usable(&c->w)) {
		uint64_t until = 0;
		dw_psnc_wake_step st = dw_psnc_wake_plan(dw_time_ms() - t_cmd, r->wake_commands, &until);
		if (st == DW_PSNC_WAKE_GIVE_UP)
			break;
		if (st == DW_PSNC_WAKE_WAIT) {
			dw_psn_watch_until(&c->w, t_cmd + until, wake_answered);
			continue;
		}
		phase(c, DW_PSNC_PH_WAKE_AGAIN);
		dw_psn_fmt_s(dw_time_ms() - t_cmd, s, sizeof(s));
		dw_psn_say(o, "\nLa PS5 non è entrata nella sessione in %s s: rimando il comando remotePlay (stessa sessione)\n",
		           s);
		dw_psn_http info;
		memset(&info, 0, sizeof(info));
		dw_err e = send_remote_play(c, &info);
		r->wake_commands++;
		r->at_command2 = since_t0(c);
		dw_psn_print_http(o, "Secondo comando remotePlay alla PS5", e, &info);
		if (e == DW_ERR_CANCELLED || user_cancelled(c))
			return DW_ERR_CANCELLED;
		if (e != DW_OK)
			dw_psn_say(o, "Secondo comando non riuscito: aspetto comunque la PS5 fino a %d s dal primo\n",
			           DW_PSNC_WAKE_TOTAL_MS / 1000);
	}
	if (c->w.at_member_console >= 0 && r->at_command >= 0) {
		dw_psn_fmt_s((uint64_t)(c->w.at_member_console - r->at_command), s, sizeof(s));
		dw_psn_say(o, "La PS5 è entrata nella sessione %s s dopo il primo comando", s);
		if (r->at_command2 >= 0 && c->w.at_member_console >= r->at_command2) {
			dw_psn_fmt_s((uint64_t)(c->w.at_member_console - r->at_command2), s, sizeof(s));
			dw_psn_say(o, " (%s s dopo il secondo)", s);
		} else if (r->at_command2 >= 0) {
			dw_psn_say(o, " (prima del secondo)");
		}
		dw_psn_say(o, "\n");
	}
	/* la PS5 ha risposto al secondo comando: si torna alla fase normale (sulla Vita sparisce
	 * la riga "non risponde ancora" mentre si aspetta customData1) */
	if (r->phase == DW_PSNC_PH_WAKE_AGAIN && wake_answered(&c->w))
		phase(c, DW_PSNC_PH_WAKE);
	return DW_OK;
}

/* ------------------------------------------------------------ sequenza */

dw_psnc *dw_psnc_new(const dw_psnc_opts *o)
{
	if (!o)
		return NULL;
	dw_psnc *c = (dw_psnc *)calloc(1, sizeof(*c));
	if (!c)
		return NULL;
	c->o = *o;
	c->p.sock = DW_INVALID_SOCKET;
	c->pd.sock = DW_INVALID_SOCKET;
	c->ss.sock = DW_INVALID_SOCKET;
	dw_psn_out_init(&c->out, o->out, o->out_user);
	dw_psn_out_init(&c->out_svc, o->out, o->out_user);
	dw_psnc_result *r = &c->r;
	r->t_access = r->t_list = r->t_ws = r->t_create = r->t_stun = -1;
	r->at_command = r->at_punch_start = r->at_punch_end = r->at_regist_end = r->at_ctrl_end = r->at_sid = -1;
	r->at_command2 = -1;
	r->at_data_start = r->at_data_end = r->at_switch_sent = r->at_switch_ok = r->at_takion_ok = r->at_first_frame = -1;
	r->retry_min_s = r->retry_max_s = -1;
	c->idx = -1;
	__atomic_add_fetch(&g_active, 1, __ATOMIC_ACQ_REL);
	return c;
}

dw_err dw_psnc_connect(dw_psnc *c)
{
	if (!c)
		return DW_ERR_INVALID;
	dw_psnc_result *r = &c->r;
	dw_psn_out *o = &c->out;
	dw_psnc_goal goal = c->o.goal;
	c->t0 = c->o.t0_ms ? c->o.t0_ms : dw_time_ms();
	if (!c->o.https || !c->o.tokens || (!c->o.console && !c->o.console_name) ||
	    (goal == DW_PSNC_UNTIL_STREAM && !c->o.stream))
		return stop(c, DW_PSNC_ERROR, DW_ERR_INVALID);
	c->https_mode = HTTPS_CONNECT;
	dw_https_set_cancel(c->o.https, https_cancel, c);
	dw_psn_http info;
	dw_err e;
	uint64_t t;

	/* accesso ed elenco delle console */
	phase(c, DW_PSNC_PH_LOGIN);
	e = dw_psn_account_open(&c->acc, c->o.https, tokens_nocancel, c, o);
	c->acc_open = c->acc.t != NULL;
	if (e != DW_OK) /* token mancanti o rinnovo rifiutato: accesso da rifare */
		return stop(c, dw_psnc_status_for(e, 401, DW_PSNC_AUTH), e);
	r->t_access = since_t0(c);

	phase(c, DW_PSNC_PH_FIND);
	t = dw_time_ms();
	int total = 0;
	e = dw_psn_fetch_consoles(&c->acc, DW_PSN_PLATFORM_PS5, c->list, DW_PSN_CONSOLES_MAX, &c->n_list, &total, true);
	if (e != DW_OK)
		return stop(c, dw_psnc_status_for(e, c->acc.last_status, DW_PSNC_PSN), e);
	r->t_list = (int64_t)(dw_time_ms() - t);
	if (c->o.console) {
		c->idx = dw_psn_select_console(c->list, c->n_list, c->o.console);
		if (c->idx < 0) {
			dw_psn_say_err(o, "%s\n", c->idx == -2 ? "Più console finiscono con quei 4 caratteri: usa la posizione "
			                                         "nell'elenco."
			                          : c->idx == -3 ? "Scelta non valida: 4 caratteri esadecimali o un numero da 1 a 99."
			                                         : "Nessuna PS5 dell'elenco corrisponde alla scelta.");
			return stop(c, DW_PSNC_NO_CONSOLE, DW_ERR_INVALID);
		}
	} else {
		bool by_name = false;
		c->idx = dw_psn_select_console_by_name(c->list, c->n_list, c->o.console_name, &by_name);
		if (c->idx < 0) {
			dw_psn_say_err(o, "%s\n", c->idx == -2 ? "Nessuna PS5 dell'elenco ha il nome della PS5 scelta, e ce n'è più "
			                                         "d'una: non so quale usare."
			                                       : "Nell'elenco non c'è nessuna PS5 con Remote Play attivo.");
			return stop(c, DW_PSNC_NO_CONSOLE, DW_ERR_INVALID);
		}
		dw_psn_say(o, "PS5 scelta %s\n", by_name ? "per nome" : "perché è l'unica utilizzabile dell'elenco");
	}
	c->k = &c->list[c->idx];
	const dw_psn_console *k = c->k;
	dw_psn_say(o, "\nConsole scelta:\n");
	dw_psn_print_console(o, c->idx + 1, k);
	if (!k->duid_ok || !k->remote_play || k->platform != DW_PSN_PLATFORM_PS5) {
		dw_psn_say_err(o, "Questa console non è una PS5 con Remote Play attivo e identificativo valido.\n");
		return stop(c, DW_PSNC_NO_CONSOLE, DW_ERR_UNSUPPORTED);
	}
	dw_psn_out_flush(o);
	if (c->o.confirm && !c->o.confirm(c->o.user, k)) {
		r->declined = true;
		return stop(c, DW_PSNC_CANCELLED, DW_ERR_CANCELLED);
	}
	if (user_cancelled(c))
		return stop(c, DW_PSNC_CANCELLED, DW_ERR_CANCELLED);

	/* canale push e sessione PSN */
	phase(c, DW_PSNC_PH_PSN);
	dw_psn_say(o, "\n");
	t = dw_time_ms();
	dw_ws_connect_info ci;
	memset(&ci, 0, sizeof(ci));
	e = dw_psn_open_push(&c->acc, NULL, &c->ws, &ci, &r->retry_min_s, &r->retry_max_s);
	if (e != DW_OK) {
		dw_psnc_status st = dw_psnc_status_for(e, ci.hs.status, DW_PSNC_PSN);
		if (e == DW_ERR_REFUSED && (r->retry_min_s >= 0 || r->retry_max_s >= 0))
			st = DW_PSNC_COOLDOWN;
		return stop(c, st, e);
	}
	r->t_ws = (int64_t)(dw_time_ms() - t);
	c->opened = dw_time_ms();
	dw_psn_watch_init(&c->w, c->ws, c->t0, o, watch_stop_main, c);
	c->w.console_duid = k->duid;
	c->w.sq = c->sq;
	c->w.keep_cd1 = true;
	c->have_watch = true;

	char push_ctx[DW_PSN_UUID_LEN + 1];
	if (dw_psn_make_uuid4(push_ctx) != DW_OK)
		return stop(c, DW_PSNC_ERROR, DW_ERR_CRYPTO);
	t = dw_time_ms();
	do {
		e = dw_psn_session_create(c->acc.h, c->acc.t->access_token, push_ctx, &c->sess, &info);
	} while (dw_psn_account_retry_401(&c->acc, e, info.status));
	r->t_create = (int64_t)(dw_time_ms() - t);
	dw_psn_print_http(o, "Creazione della sessione", e, &info);
	if (e != DW_OK)
		return stop(c, dw_psnc_status_for(e, info.status, DW_PSNC_PSN), e);
	c->session_open = true;
	c->w.session_id = c->sess.session_id;
	dw_psn_say(o, "Attendo le notifiche \"sessione creata\" e \"membro entrato\" (fino a %d s)...\n",
	           WAIT_NOTIFY_MS / 1000);
	dw_psn_watch_until(&c->w, dw_time_ms() + WAIT_NOTIFY_MS, dw_psn_watch_session_ready);
	if (!dw_psn_watch_usable(&c->w))
		return stop(c, push_status(c), DW_ERR_NETWORK);

	/* ID account: dalla sessione (come i messaggi di chiaki-ng), altrimenti dai token */
	uint64_t file_account = 0;
	bool file_ok = dw_psn_user_id_from_account_b64(c->acc.t->account_id, &file_account) == DW_OK;
	c->account = c->sess.has_account_id ? c->sess.account_id : file_account;
	dw_psn_say(o, "ID account: %s%s\n",
	           c->sess.has_account_id ? "dalla sessione" : (file_ok ? "da psn-token.dat" : "MANCANTE"),
	           c->sess.has_account_id && file_ok
	               ? (c->account == file_account ? " (uguale a psn-token.dat)" : " (DIVERSO da psn-token.dat)")
	               : "");
	file_account = 0;
	if (!c->account || dw_psn_account_id_from_user_id(c->account, c->account_b64, sizeof(c->account_b64)) < 0)
		return stop(c, DW_PSNC_AUTH, DW_ERR_INVALID);

	/* candidati locali prima del comando (come l'app ufficiale): socket + STUN */
	c->n_stun = dw_stun_resolve_defaults(c->stun, (int)DW_ARRAY_LEN(c->stun), cancel_cb, c);
	if (c->n_stun > 0)
		c->route = c->stun[0];
	else
		dw_addr_ipv4("1.1.1.1", 53, &c->route); /* solo per scegliere l'interfaccia: nessun invio */
	if (user_cancelled(c))
		return stop(c, DW_PSNC_CANCELLED, DW_ERR_CANCELLED);
	if (dw_psn_punch_init(&c->p, c->account) != DW_OK)
		return stop(c, DW_PSNC_ERROR, DW_ERR_CRYPTO);
	c->p.idle = cancel_cb; /* STUN: annullamento entro ~100 ms */
	c->p.idle_user = c;
	t = dw_time_ms();
	e = dw_psn_punch_open(&c->p, &c->route, c->stun, c->n_stun, PUNCH_STUN_TIMEOUT_MS);
	if (e != DW_OK) {
		if (e != DW_ERR_CANCELLED)
			dw_psn_say(o, "Socket del canale CTRL non aperto.\n");
		return stop(c, e == DW_ERR_CANCELLED ? DW_PSNC_CANCELLED : DW_PSNC_UNREACHABLE, e);
	}
	c->punch_open = true;
	r->t_stun = (int64_t)(dw_time_ms() - t);
	{
		char a[32];
		dw_psn_addr_for_log(c->p.local_ip, a, sizeof(a));
		dw_psn_say(o, "\nCandidati locali (socket UDP, porta locale %u; IP locale %s):\n", (unsigned)c->p.local_port, a);
		if (c->p.stun_ok)
			dw_psn_say(o, "  STUN: risposta in %u ms, porta pubblica %s la porta locale\n", (unsigned)c->p.stun_ms,
			           c->p.stun_port == c->p.local_port ? "uguale a" : "DIVERSA da");
		else
			dw_psn_say(o, "  STUN: nessuna risposta (%d server provati): solo il candidato LOCAL\n", c->n_stun);
		for (int i = 0; i < c->p.n_local; i++)
			print_candidate(o, "  ", &c->p.local_cand[i]);
	}

	/* comando di avvio e customData1 */
	phase(c, DW_PSNC_PH_WAKE);
	if (dw_random_bytes(c->data1, sizeof(c->data1)) != DW_OK || dw_random_bytes(c->data2, sizeof(c->data2)) != DW_OK)
		return stop(c, DW_PSNC_ERROR, DW_ERR_CRYPTO);
	e = send_remote_play(c, &info);
	r->at_command = since_t0(c);
	uint64_t t_cmd = dw_time_ms();
	r->wake_commands = 1;
	dw_psn_print_http(o, "\nComando remotePlay alla PS5", e, &info);
	if (e != DW_OK)
		return stop(c, dw_psnc_status_for(e, info.status, DW_PSNC_PSN), e);
	dw_psn_say(o, "Attendo che la PS5 entri nella sessione (fino a %d s; se non entra, a %d s rimando il comando), "
	              "poi customData1 (fino a %d s)...\n",
	           DW_PSNC_WAKE_TOTAL_MS / 1000, DW_PSNC_WAKE_RESEND_MS / 1000, WAIT_NOTIFY_MS / 1000);
	e = wake_wait(c, t_cmd);
	if (e != DW_OK)
		return stop(c, DW_PSNC_CANCELLED, e);
	if (dw_psn_watch_console_joined(&c->w) && dw_psn_watch_usable(&c->w))
		dw_psn_watch_until(&c->w, dw_time_ms() + WAIT_NOTIFY_MS, dw_psn_watch_custom_data1);
	if (!c->w.cd1_set) {
		dw_psn_say(o, "customData1 non arrivato: niente holepunch.\n");
		dw_psnc_status st = push_status(c);
		return stop(c, st == DW_PSNC_CANCELLED && !user_cancelled(c) ? DW_PSNC_NO_ANSWER : st, DW_ERR_TIMEOUT);
	}
	dw_psn_cd1_form form = DW_PSN_CD1_UNKNOWN;
	int cd1_extra = 0;
	r->cd1_ok = dw_psn_decode_custom_data1_ex(c->w.cd1, c->cd1, &form, &cd1_extra) == DW_OK;
	{
		dw_psn_cd1_shape sh;
		dw_psn_custom_data1_shape(c->w.cd1, &sh);
		dw_psn_say(o, "customData1: %zu caratteri (esadecimali %zu, base64 %zu, '=' %zu); primo livello base64: "
		              "%d byte%s; secondo livello: %d byte\n",
		           sh.len, sh.hex_chars, sh.b64_chars, sh.pad_chars, sh.level1_bytes,
		           sh.level1_printable ? " di testo" : " non di testo", sh.level2_bytes);
		dw_psn_say(o, "  forma riconosciuta: %s%s\n",
		           !r->cd1_ok               ? "NESSUNA (non si decodifica in 16 byte)"
		           : form == DW_PSN_CD1_HEX ? "16 byte in esadecimale"
		                                    : "base64 di base64 (16 byte)",
		           r->cd1_ok && cd1_extra ? " + byte in più ignorati" : "");
	}
	dw_psn_wipe(c->w.cd1, sizeof(c->w.cd1));
	if (!r->cd1_ok)
		return stop(c, DW_PSNC_PSN, DW_ERR_PARSE);

	/* passo 4: holepunch del canale CTRL */
	phase(c, DW_PSNC_PH_PUNCH);
	dw_psn_say(o, "\nHolepunch del canale CTRL...\n");
	dw_psn_signal sig = {c, sig_send, sig_next, sig_idle};
	r->at_punch_start = since_t0(c);
	e = dw_psn_punch_run(&c->p, &sig);
	r->at_punch_end = since_t0(c);
	r->punch_ok = e == DW_OK;
	print_punch(c, "Holepunch CTRL", &c->p, e);
	if (!r->punch_ok)
		return stop(c, punch_status(c, &c->p, e), e);
	if (goal == DW_PSNC_UNTIL_PUNCH)
		return stop(c, DW_PSNC_OK, DW_OK);
	/* identità del punch DATA già ora: serve a riconoscere le ripetizioni dell'OFFER CTRL */
	if (dw_psn_punch_init_data(&c->pd, &c->p) != DW_OK)
		return stop(c, DW_PSNC_ERROR, DW_ERR_CRYPTO);

	/* passo 5: RUDP, registrazione PSN, sess/init, sess/ctrl */
	phase(c, DW_PSNC_PH_REGIST);
	if (dw_rudp_init(&c->ru, c->p.sock, &c->p.peer) != DW_OK)
		return stop(c, DW_PSNC_ERROR, DW_ERR_CRYPTO);
	c->ru.cancel = cancel_cb;
	c->ru.cancel_user = c;
	dw_psn_say(o, "\nRegistrazione PSN senza PIN dentro RUDP...\n");
	uint32_t reason = 0;
	dw_regist_psn_info rinfo;
	memset(&rinfo, 0, sizeof(rinfo));
	e = dw_regist_psn_run(&c->ru, DW_TARGET_PS5_1, c->p.local_ip, c->account_b64, c->cd1, c->data1, c->data2, &c->reg,
	                      &reason, &rinfo);
	r->at_regist_end = since_t0(c);
	r->regist_ok = e == DW_OK;
	dw_psn_say(o, "Registrazione PSN: %s (INIT/COOKIE %u ms, risposta a %u ms, HTTP %d, FINISH %s)\n",
	           r->regist_ok ? "RIUSCITA, chiavi nuove solo in memoria" : dw_err_str(e), (unsigned)rinfo.handshake_ms,
	           (unsigned)rinfo.response_ms, rinfo.status, dw_psn_yes_no(rinfo.finish_ok));
	if (reason) {
		dw_psn_say(o, "  motivo della PS5: 0x%08lx (%s)\n", (unsigned long)reason, dw_rp_reason_str(reason));
		r->reason = reason;
		r->in_use = reason == DW_RP_REASON_IN_USE;
	}
	ws_service(c);
	if (!r->regist_ok)
		return stop(c, r->in_use ? DW_PSNC_IN_USE : e == DW_ERR_CANCELLED ? DW_PSNC_CANCELLED : DW_PSNC_REGIST, e);
	if (goal == DW_PSNC_UNTIL_REGIST)
		return stop(c, DW_PSNC_OK, DW_OK);

	phase(c, DW_PSNC_PH_SESSION);
	dw_psn_say(o, "\nsess/init e sess/ctrl dentro RUDP...\n");
	uint32_t ctrl_reason = 0;
	dw_session_rudp_info sinfo;
	memset(&sinfo, 0, sizeof(sinfo));
	e = dw_session_start_rudp(&c->ss, &c->reg, &c->ru, c->p.chosen.addr, c->p.chosen.port, &ctrl_reason, &sinfo);
	/* le chiavi nate per questa partita sono già nella sessione: qui starebbero in chiaro fino alla fine del gioco */
	dw_psn_wipe(&c->reg, sizeof(c->reg));
	dw_psn_wipe(c->data1, sizeof(c->data1));
	dw_psn_wipe(c->data2, sizeof(c->data2));
	dw_psn_wipe(c->cd1, sizeof(c->cd1));
	r->at_ctrl_end = since_t0(c);
	r->ctrl_ok = e == DW_OK;
	c->ctrl_open = r->ctrl_ok;
	dw_psn_say(o, "Canale ctrl: %s (init HTTP %d a %u ms, FINISH %s; ctrl HTTP %d a %u ms; server type %d)\n",
	           r->ctrl_ok ? "APERTO" : dw_err_str(e), sinfo.init_status, (unsigned)sinfo.init_ms,
	           dw_psn_yes_no(sinfo.init_finish_ok), sinfo.ctrl_status, (unsigned)sinfo.ctrl_ms, c->ss.server_type);
	if (ctrl_reason) {
		dw_psn_say(o, "  motivo della PS5: 0x%08lx (%s)\n", (unsigned long)ctrl_reason, dw_rp_reason_str(ctrl_reason));
		r->reason = ctrl_reason;
		r->in_use |= ctrl_reason == DW_RP_REASON_IN_USE;
	}
	if (!r->ctrl_ok)
		return stop(c, r->in_use ? DW_PSNC_IN_USE : e == DW_ERR_CANCELLED ? DW_PSNC_CANCELLED : DW_PSNC_SESSION, e);
	c->sig_ctrl = true;
	dw_psn_say(o, "Attendo il SESSION_ID (fino a %d s, o finché la PS5 non chiede il canale DATA)...\n",
	           SESSION_ID_WAIT_MS / 1000);
	e = pump_with_ws(c, SESSION_ID_WAIT_MS, true, &c->pd);
	r->got_sid = sid_arrived(&c->ss);
	dw_psn_say(o, "  dopo %.1f s: SESSION_ID %s; login %s; heartbeat della PS5 %u; OFFER DATA della PS5 %s\n",
	           (double)(dw_time_ms() - c->t0 - (uint64_t)r->at_ctrl_end) / 1000.0, r->got_sid ? "ARRIVATO" : "non ancora",
	           c->ss.login_ok ? "accettato" : "non segnalato", (unsigned)c->ss.heartbeats,
	           queue_has_offer(&c->w, &c->pd) ? "arrivata" : "non arrivata");
	if (r->got_sid)
		r->at_sid = since_t0(c);
	dw_err data_err = DW_ERR_UNKNOWN; /* holepunch DATA: non fatto */
	dw_psnc_status data_st = DW_PSNC_PUNCH; /* esito del punch DATA fallito */

	/* Holepunch del canale DATA: serve sempre allo stream; per il solo SESSION_ID serve se
	 * la PS5 non l'ha ancora mandato (via PSN lo manda solo dopo, come visto ai passi 4-5;
	 * anche chiaki-ng apre comunque il canale DATA). Il canale ctrl resta servito. */
	if ((goal == DW_PSNC_UNTIL_STREAM || !r->got_sid) && e == DW_OK && c->ss.link == DW_SESSION_OPEN &&
	    !user_cancelled(c)) {
		phase(c, DW_PSNC_PH_PUNCH_DATA);
		dw_psn_say(o, "\nHolepunch del canale DATA...\n");
		c->pd.idle = sig_idle; /* STUN servito a fette: canale push e ctrl restano vivi */
		c->pd.idle_user = c;
		e = dw_psn_punch_open(&c->pd, &c->route, c->stun, c->n_stun < DATA_STUN_SERVERS ? c->n_stun : DATA_STUN_SERVERS,
		                      DATA_STUN_TIMEOUT_MS);
		if (e != DW_OK) {
			if (e != DW_ERR_CANCELLED)
				dw_psn_say(o, "Socket del canale DATA non aperto.\n");
			return stop(c, e == DW_ERR_CANCELLED ? DW_PSNC_CANCELLED : DW_PSNC_UNREACHABLE, e);
		}
		c->data_open = true;
		dw_psn_say(o, "  candidati locali DATA: porta locale %u, STUN %s (%u ms)\n", (unsigned)c->pd.local_port,
		           c->pd.stun_ok ? (c->pd.stun_port == c->pd.local_port ? "ok (porta uguale)" : "ok (porta diversa)")
		                         : "nessuna risposta",
		           (unsigned)c->pd.stun_ms);
		r->at_data_start = since_t0(c);
		dw_err de = dw_psn_punch_run(&c->pd, &sig);
		r->at_data_end = since_t0(c);
		r->data_ok = de == DW_OK;
		print_punch(c, "Holepunch DATA", &c->pd, de);
		/* esito calcolato prima che il thread di servizio cominci a scrivere c->w
		 * (revisione della tappa 2: punch_status legge lo stato del canale push) */
		if (de != DW_OK)
			data_st = punch_status(c, &c->pd, de);
		/* da qui la coda dei messaggi della PS5 (OFFER ripetute, TERMINATE) e il canale
		 * push li serve il thread di servizio: niente più POST HTTPS in questo thread */
		svc_start(c);
		if (!r->got_sid && sid_arrived(&c->ss)) {
			r->got_sid = true;
			r->at_sid = since_t0(c);
			dw_psn_say(o, "SESSION_ID arrivato durante il punch DATA\n");
		}
		if (r->data_ok && !r->got_sid && c->ss.link == DW_SESSION_OPEN) {
			dw_psn_say(o, "Attendo il SESSION_ID (fino a %d s)...\n", SESSION_ID_WAIT_MS / 1000);
			uint64_t t_wait = dw_time_ms();
			e = pump_with_ws(c, SESSION_ID_WAIT_MS, true, NULL);
			r->got_sid = sid_arrived(&c->ss);
			if (r->got_sid) {
				r->at_sid = since_t0(c);
				dw_psn_say(o, "  arrivato %llu ms dopo l'apertura del canale DATA\n",
				           (unsigned long long)(dw_time_ms() - t_wait));
			}
		}
		data_err = de;
	}
	if (r->got_sid && c->ss.session_id_invalid)
		dw_psn_say(o, "SESSION_ID ARRIVATO: è il testo fisso \"InvalidSessionId\", come in casa con questa PS5\n"
		              "  (decifrato con le chiavi della registrazione PSN; si usa l'ID di ripiego come chiaki-ng);"
		              " login %s\n",
		           c->ss.login_ok ? "accettato" : "non segnalato");
	else if (r->got_sid)
		dw_psn_say(o, "SESSION_ID ARRIVATO (%zu caratteri, non mostrato); login %s\n", strlen(c->ss.session_id),
		           c->ss.login_ok ? "accettato" : "non segnalato");
	else
		dw_psn_say(o, "SESSION_ID non arrivato (%s; canale ctrl %s)%s\n", dw_err_str(e),
		           c->ss.link == DW_SESSION_OPEN ? "aperto" : "chiuso",
		           c->ss.session_id_fallback ? ": la PS5 ha mandato un ID non valido e non riconosciuto" : "");
	if (goal == DW_PSNC_UNTIL_CTRL && c->ss.link == DW_SESSION_OPEN && c->o.ctrl_hold_ms > 0 && !user_cancelled(c) &&
	    !term(c)) {
		dw_psn_say(o, "Tengo vivo il canale ctrl per %d s (heartbeat)...\n", c->o.ctrl_hold_ms / 1000);
		pump_with_ws(c, c->o.ctrl_hold_ms, false, NULL);
		dw_psn_say(o, "  heartbeat: %u richieste della PS5, %u risposte spontanee; canale %s\n",
		           (unsigned)c->ss.heartbeats, (unsigned)c->ss.hb_auto_sent,
		           c->ss.link == DW_SESSION_OPEN ? "ancora aperto" : "chiuso");
	}
	if (goal == DW_PSNC_UNTIL_CTRL) {
		if (r->got_sid)
			return stop(c, DW_PSNC_OK, DW_OK);
		return stop(c, term(c) ? DW_PSNC_TERMINATED : DW_PSNC_SESSION, e != DW_OK ? e : DW_ERR_TIMEOUT);
	}

	/* passo 6: "passa allo stream", Takion sul canale DATA */
	if (!r->got_sid || !r->data_ok || c->ss.link != DW_SESSION_OPEN || user_cancelled(c) || term(c)) {
		dw_psn_say(o, "Niente stream: %s\n", !r->got_sid                      ? "manca il SESSION_ID"
		                                     : !r->data_ok                    ? "canale DATA non aperto"
		                                     : c->ss.link != DW_SESSION_OPEN ? "canale ctrl chiuso"
		                                                                      : "prova interrotta");
		dw_psnc_status st = term(c)                                ? DW_PSNC_TERMINATED
		                    : !r->got_sid                          ? DW_PSNC_SESSION
		                    : c->ss.link != DW_SESSION_OPEN       ? DW_PSNC_SESSION
		                    : !r->data_ok && c->data_open          ? data_st
		                                                           : DW_PSNC_CANCELLED;
		return stop(c, st, !r->data_ok && r->got_sid ? data_err : e != DW_OK ? e : DW_ERR_UNKNOWN);
	}
	return stream_begin(c);
}

dw_psnc_status dw_psnc_poll(dw_psnc *c)
{
	if (!c)
		return DW_PSNC_ERROR;
	if (!c->svc && c->serve_queue && c->have_watch) {
		/* ripiego senza thread di servizio: canale push e coda da qui, ogni 250 ms (le
		 * POST di risposta bloccano questo ciclo) */
		uint64_t now = dw_time_ms();
		if (now >= c->next_fallback) {
			c->next_fallback = now + FALLBACK_SERVICE_MS;
			dw_psn_watch_service(&c->w);
			sq_service(c);
		}
	}
	if (term(c))
		return DW_PSNC_TERMINATED;
	if (c->svc ? dw_flag_get(&c->push_lost) != 0 : (c->have_watch && !dw_psn_watch_alive(&c->w)))
		return DW_PSNC_PUSH_LOST;
	if (c->ctrl_open && c->ss.link != DW_SESSION_OPEN)
		return DW_PSNC_SESSION;
	return DW_PSNC_OK;
}

void dw_psnc_first_frame(dw_psnc *c)
{
	if (!c || c->r.at_first_frame >= 0)
		return;
	uint64_t now = dw_time_ms();
	c->r.at_first_frame = (int64_t)(now - c->t0);
	c->r.first_frame_ms = (uint32_t)(now - c->t_tk);
	const dw_stream *st = c->o.stream;
	if (st && st->first_video_ms && st->first_video_ms >= st->started_ms)
		c->r.first_video_ms = (uint32_t)(st->first_video_ms - st->started_ms);
}

/* GOTO_BED e attesa della conferma RUDP (fino a 2 s). */
static void send_goto_bed(dw_psnc *c, bool stream_up, int pump_ms)
{
	dw_session *ss = &c->ss;
	dw_stream *st = c->o.stream;
	c->r.bed_sent = dw_session_send(ss, DW_CTRL_GOTO_BED, NULL, 0) == DW_OK;
	uint64_t until = dw_time_ms() + BED_WAIT_MS;
	while (c->r.bed_sent && dw_rudp_pending_count(&c->ru) > 0 && dw_time_ms() < until && ss->link == DW_SESSION_OPEN) {
		if (stream_up && st && dw_stream_poll(st, 20) != DW_OK)
			stream_up = false; /* la PS5 chiude lo stream: si serve solo il ctrl */
		else if (!stream_up || !st)
			dw_session_pump(ss, pump_ms, false);
	}
	c->r.bed_acked = c->r.bed_sent && dw_rudp_pending_count(&c->ru) == 0;
	dw_psn_say(&c->out, "GOTO_BED (PS5 a riposo): %s\n", !c->r.bed_sent  ? "non mandato"
	                                                    : c->r.bed_acked ? "mandato e confermato dalla PS5"
	                                                                     : "mandato, conferma non arrivata");
}

void dw_psnc_goto_bed(dw_psnc *c, bool stream_up)
{
	if (!c || !c->ctrl_open || c->ss.link != DW_SESSION_OPEN || c->r.bed_sent)
		return;
	send_goto_bed(c, stream_up, 50);
}

void dw_psnc_link_lost(dw_psnc *c)
{
	if (!c)
		return;
	c->link_lost = true;
	/* il thread di servizio può essere fermo in una lettura cominciata prima di uno standby: senza il Wi-Fi (per
	 * esempio l'hotspot del telefono che si è spento) non tornerebbe, e la chiusura lo aspetterebbe per sempre */
	if (c->svc)
		dw_ws_sblocca(c->ws);
}

void dw_psnc_close(dw_psnc *c, bool goto_bed)
{
	if (!c || c->closed)
		return;
	c->closed = true;
	dw_psn_out *o = &c->out;
	dw_psnc_phase reached = c->r.phase;
	phase(c, DW_PSNC_PH_CLOSING);
	c->r.phase = reached; /* nel risultato resta la fase raggiunta */
	svc_join(c);
	c->https_mode = HTTPS_CLOSING; /* la chiusura va fino in fondo, anche dopo un annullamento */
	if (c->ctrl_open) {
		if (goto_bed && !c->r.bed_sent && c->ss.link == DW_SESSION_OPEN)
			send_goto_bed(c, false, 100);
		dw_psn_say(o, "Canale ctrl: %u frame ritrasmessi dalla PS5 scartati; RUDP: %u inviati, %u ricevuti, "
		              "%u ritrasmessi, %u ignorati\n",
		           (unsigned)c->ss.frames_dup, (unsigned)c->ru.sent, (unsigned)c->ru.received, (unsigned)c->ru.resent,
		           (unsigned)c->ru.ignored);
		dw_session_close(&c->ss);
	} else if (goto_bed && c->o.goal >= DW_PSNC_UNTIL_CTRL && c->session_open) {
		dw_psn_say(o, "GOTO_BED non mandato: il canale ctrl non si è aperto (la PS5 resta accesa).\n");
	}
	if (c->serve_queue)
		dw_psn_say(o, "Messaggi della PS5 dopo il punch DATA: %d (RESULT automatici %d)%s\n", c->late_msgs,
		           c->auto_results, term(c) ? "; prova fermata da TERMINATE o sessione chiusa" : "");
	if (c->session_open && c->link_lost) {
		/* revisione della tappa 2: con la rete caduta il DELETE bloccherebbe per secondi
		 * (DNS, connessione) senza riuscire; la sessione PSN scade da sola */
		dw_psn_say(o, "Rete persa: uscita dalla sessione PSN saltata (scade da sola)\n");
		c->session_open = false;
	}
	if (c->session_open) {
		dw_psn_http info;
		dw_err le;
		do {
			le = dw_psn_session_leave_t(c->acc.h, c->acc.t->access_token, c->sess.session_id, LEAVE_HTTP_MS, &info);
		} while (dw_psn_account_retry_401(&c->acc, le, info.status));
		dw_psn_print_http(o, "Uscita dalla sessione (DELETE)", le, &info);
		if (le == DW_OK && dw_psn_watch_alive(&c->w))
			dw_psn_watch_until_nostop(&c->w, dw_time_ms() + LEAVE_WAIT_MS, dw_psn_watch_left);
		c->session_open = false;
	}
	if (c->have_watch)
		dw_psn_watch_close_wait(&c->w, c->opened, c->link_lost ? 0 : CLOSE_WS_WAIT_MS);
	dw_psn_out_flush(o);
	if (c->punch_open)
		dw_psn_punch_close(&c->p);
	if (c->data_open)
		dw_psn_punch_close(&c->pd);
	c->punch_open = c->data_open = false;
	if (c->o.https)
		dw_https_set_cancel(c->o.https, NULL, NULL);
}

void dw_psnc_report(dw_psnc *c)
{
	if (!c || !c->have_watch)
		return;
	dw_psn_out *o = &c->out;
	const dw_psnc_result *r = &c->r;
	char s[24];
	dw_psn_say(o, "\nEsito per fase (tempi dall'avvio del comando)\n");
	print_ms(o, "accesso (token)", r->t_access);
	print_ms(o, "elenco console (durata)", r->t_list);
	print_ms(o, "server push + WebSocket (durata)", r->t_ws);
	print_ms(o, "creazione sessione (durata)", r->t_create);
	print_ms(o, "socket + STUN (durata)", r->t_stun);
	print_ms(o, "comando remotePlay", r->at_command);
	if (r->at_command2 >= 0)
		print_ms(o, "secondo comando remotePlay", r->at_command2);
	dw_psn_print_arrival(o, "PS5 entrata nella sessione", c->w.at_member_console, r->at_command);
	dw_psn_print_arrival(o, "customData1", c->w.at_custom_data1, r->at_command);
	dw_psn_print_arrival(o, "primo messaggio della PS5", c->w.at_session_message, r->at_command);
	if (r->at_punch_start >= 0)
		print_punch_times(c, "CTRL", &c->p, r->at_punch_start, r->at_punch_end, r->punch_ok);
	if (r->at_regist_end >= 0)
		print_ms(o, r->regist_ok ? "registrazione PSN riuscita" : "registrazione PSN fallita", r->at_regist_end);
	if (r->at_ctrl_end >= 0)
		print_ms(o, r->ctrl_ok ? "canale ctrl aperto (init + ctrl)" : "init/ctrl falliti", r->at_ctrl_end);
	if (r->at_data_start >= 0)
		print_punch_times(c, "DATA", &c->pd, r->at_data_start, r->at_data_end, r->data_ok);
	print_ms(o, "SESSION_ID", r->at_sid);
	if (r->at_command >= 0 && r->at_sid >= 0) {
		dw_psn_fmt_s((uint64_t)(r->at_sid - r->at_command), s, sizeof(s));
		dw_psn_say(o, "  dal comando remotePlay al SESSION_ID: %s s\n", s);
	}
	if (c->o.goal == DW_PSNC_UNTIL_STREAM) {
		print_ms(o, "\"passa allo stream\" inviato", r->at_switch_sent);
		print_ms(o, "conferma 0x34 della PS5", r->at_switch_ok);
		print_ms(o, "Takion avviato (STREAMINFO)", r->at_takion_ok);
		print_ms(o, "PRIMO FOTOGRAMMA", r->at_first_frame);
		if (r->at_command >= 0 && r->at_first_frame >= 0) {
			dw_psn_fmt_s((uint64_t)(r->at_first_frame - r->at_command), s, sizeof(s));
			dw_psn_say(o, "  dal comando remotePlay al primo fotogramma: %s s\n", s);
		}
	}
	dw_psn_out_flush(o);
}

void dw_psnc_free(dw_psnc *c)
{
	if (!c)
		return;
	dw_psnc_close(c, false);
	dw_ws_free(c->ws);
	c->ws = NULL;
	if (c->acc_open)
		dw_psn_account_close(&c->acc);
	/* chiavi, identificativi e pacchetti: azzerati prima di liberare */
	dw_psn_wipe(c, sizeof(*c));
	free(c);
	__atomic_sub_fetch(&g_active, 1, __ATOMIC_ACQ_REL);
}
