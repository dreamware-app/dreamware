/* SPDX-License-Identifier: AGPL-3.0-or-later */
#include "dw/connect.h"
#include "dw/http.h"
#include "dw/log.h"
#include "dw/net.h"
#include "dw/psn.h"

#include <string.h>

void dw_connect_opts_default(dw_connect_opts *o)
{
	memset(o, 0, sizeof(*o));
	o->wake_timeout_ms = 25000;
	o->session_id_timeout_ms = 10000;
}

static void keep_host(const dw_discovery_host *h, void *user)
{
	*(dw_discovery_host *)user = *h;
}

static bool cancelled(const dw_connect_opts *o)
{
	return o->cancel && o->cancel(o->cancel_user);
}

/* per le attese della discovery: annullare vale subito, non a fine attesa */
static bool stop_if_cancelled(void *user)
{
	return cancelled((const dw_connect_opts *)user);
}

static dw_err fail(dw_connect_result *r, dw_connect_status st, dw_err e)
{
	r->status = st;
	r->err = e;
	return e;
}

/* cred: la credenziale del risveglio (nasce dalla RegistKey), di dw_connect che la azzera a ogni uscita */
static dw_err connetti(dw_session *s, const dw_registration *reg, const char *addr, const dw_connect_opts *opts,
                       dw_connect_result *r, uint64_t *cred)
{
	dw_connect_opts def;
	if (!opts) {
		dw_connect_opts_default(&def);
		opts = &def;
	}
	memset(r, 0, sizeof(*r));
	if (!addr || !addr[0])
		addr = reg->host_addr;

	/* 1. la console all'indirizzo deve essere quella registrata e una PS5 */
	int found = dw_discovery_search_ex(addr, 2000, keep_host, &r->host, stop_if_cancelled, (void *)opts);
	if (found <= 0 && cancelled(opts))
		return fail(r, DW_CONNECT_CANCELLED, DW_ERR_UNKNOWN);
	/* messa a riposo da poco e muta: la si sveglia lo stesso (vedi connect.h) */
	r->blind = found == 0 && opts->wake && opts->wake_blind;
	if (found <= 0 && !r->blind) /* errore di rete o nessuna risposta */
		return fail(r, DW_CONNECT_NO_REPLY, found < 0 ? (dw_err)found : DW_ERR_TIMEOUT);
	char mac[13];
	dw_hex_encode(reg->mac, sizeof(reg->mac), mac, sizeof(mac));
	if (!r->blind && !dw_http_ieq(r->host.host_id, mac))
		return fail(r, DW_CONNECT_WRONG_CONSOLE, DW_ERR_INVALID);
	if (!r->blind && !dw_target_is_supported(r->host.target))
		return fail(r, DW_CONNECT_UNSUPPORTED, DW_ERR_UNSUPPORTED);

	/* 2. wake se in riposo (o se non risponde, con wake_blind) */
	if (r->blind || r->host.state != DW_HOST_STATE_READY) {
		if (!opts->wake)
			return fail(r, DW_CONNECT_STANDBY, DW_ERR_INVALID);
		if (dw_regist_key_to_credential(reg->regist_key_hex, cred) != DW_OK)
			return fail(r, DW_CONNECT_BAD_REGIST_KEY, DW_ERR_INVALID);
		if (r->blind) {
			memset(&r->host, 0, sizeof(r->host)); /* stato sconosciuto finché non risponde */
			DW_LOGI("connessione: nessuna risposta, ma è stata messa a riposo da poco: la sveglio lo stesso");
		} else {
			DW_LOGI("connessione: accendo %s...", dw_log_nome(r->host.host_name));
		}
		uint64_t t0 = dw_time_ms(), next_wake = t0;
		unsigned wakes = 0;
		while (r->host.state != DW_HOST_STATE_READY && dw_time_ms() - t0 < opts->wake_timeout_ms) {
			if (cancelled(opts))
				return fail(r, DW_CONNECT_CANCELLED, DW_ERR_UNKNOWN);
			uint64_t now = dw_time_ms();
			if (now >= next_wake) { /* un WAKEUP al secondo, come chiaki-ng */
				if (dw_discovery_wakeup(addr, true, *cred) != DW_OK)
					DW_LOGW("connessione: invio del wake fallito");
				wakes++;
				next_wake = now + 1000;
			}
			dw_discovery_host h;
			memset(&h, 0, sizeof(h));
			if (dw_discovery_search_ex(addr, 1000, keep_host, &h, stop_if_cancelled, (void *)opts) > 0) {
				/* ogni risposta: deve essere ancora la console registrata (con wake_blind è la
				 * prima volta che la si vede) */
				if (!dw_http_ieq(h.host_id, mac))
					return fail(r, DW_CONNECT_WRONG_CONSOLE, DW_ERR_INVALID);
				if (!dw_target_is_supported(h.target))
					return fail(r, DW_CONNECT_UNSUPPORTED, DW_ERR_UNSUPPORTED);
				if (r->blind && !r->first_reply_ms) {
					r->first_reply_ms = (uint32_t)(dw_time_ms() - t0);
					if (!r->first_reply_ms)
						r->first_reply_ms = 1;
					DW_LOGI("connessione: %s risponde dopo %u ms (%s)", dw_log_nome(h.host_name),
					        (unsigned)r->first_reply_ms, dw_host_state_str(h.state));
				}
				r->host = h;
			}
			/* fino al prossimo WAKEUP a fette da 30 ms: l'annullamento non aspetta */
			now = dw_time_ms();
			while (r->host.state != DW_HOST_STATE_READY && now < next_wake && !cancelled(opts)) {
				dw_sleep_ms(next_wake - now < 30 ? (unsigned)(next_wake - now) : 30u);
				now = dw_time_ms();
			}
		}
		if (r->host.state != DW_HOST_STATE_READY) {
			DW_LOGI("connessione: non accesa in %u ms (%u WAKEUP, %s)", (unsigned)(dw_time_ms() - t0), wakes,
			        r->blind && !r->first_reply_ms ? "mai risposto" : "ha risposto ma non si è accesa");
			/* con wake_blind e nessuna risposta: come prima, "non risponde" */
			if (r->blind && !r->first_reply_ms)
				return fail(r, DW_CONNECT_NO_REPLY, DW_ERR_TIMEOUT);
			return fail(r, DW_CONNECT_WAKE_FAILED, DW_ERR_TIMEOUT);
		}
		r->woke = true;
		r->wake_ms = (uint32_t)(dw_time_ms() - t0);
		DW_LOGI("connessione: %s accesa in %u ms (%u WAKEUP)", dw_log_nome(r->host.host_name), (unsigned)r->wake_ms,
		        wakes);
	}
	if (cancelled(opts))
		return fail(r, DW_CONNECT_CANCELLED, DW_ERR_UNKNOWN);

	/* 3. sessione e ID di sessione */
	dw_err e = dw_session_start(s, reg, addr, &r->reason);
	if (e != DW_OK)
		return fail(r, DW_CONNECT_SESSION, e);
	/* a fette da 100 ms, per controllare cancel (ognuna torna appena arriva
	 * l'ID); alla scadenza l'ID di ripiego, come chiaki-ng */
	uint64_t t0 = dw_time_ms();
	while (!s->have_session_id) {
		if (cancelled(opts)) {
			dw_session_close(s);
			return fail(r, DW_CONNECT_CANCELLED, DW_ERR_UNKNOWN);
		}
		uint64_t elapsed = dw_time_ms() - t0;
		if (elapsed >= opts->session_id_timeout_ms) {
			DW_LOGW("sessione: nessun SESSION_ID entro %u ms, uso un ID di ripiego", opts->session_id_timeout_ms);
			dw_session_use_fallback_id(s);
			break;
		}
		uint64_t left = opts->session_id_timeout_ms - elapsed;
		e = dw_session_wait_id(s, left < 100 ? (int)left : 100);
		if (e != DW_OK) {
			dw_session_close(s);
			return fail(r, DW_CONNECT_CTRL, e);
		}
	}
	r->status = DW_CONNECT_OK;
	return DW_OK;
}

dw_err dw_connect(dw_session *s, const dw_registration *reg, const char *addr, const dw_connect_opts *opts,
                  dw_connect_result *r)
{
	uint64_t cred = 0;
	dw_err e = connetti(s, reg, addr, opts, r, &cred);
	dw_psn_wipe(&cred, sizeof(cred));
	return e;
}

void dw_bed_memo_set(dw_bed_memo *m, const uint8_t mac[6], const char *net, uint64_t now_ms)
{
	memset(m, 0, sizeof(*m));
	if (!mac || !net || !net[0] || strlen(net) >= sizeof(m->net))
		return; /* rete sconosciuta (o identità troppo lunga): meglio non ricordare niente */
	memcpy(m->mac, mac, sizeof(m->mac));
	memcpy(m->net, net, strlen(net) + 1);
	m->at_ms = now_ms;
	m->valid = true;
}

bool dw_bed_memo_recent(const dw_bed_memo *m, const uint8_t mac[6], const char *net, uint64_t now_ms,
                        uint64_t *ago_ms)
{
	if (!m->valid || !mac || !net || !net[0])
		return false;
	if (memcmp(m->mac, mac, sizeof(m->mac)) != 0 || strcmp(m->net, net) != 0)
		return false;
	if (now_ms < m->at_ms || now_ms - m->at_ms > DW_BED_RECENT_MS)
		return false;
	if (ago_ms)
		*ago_ms = now_ms - m->at_ms;
	return true;
}

const char *dw_connect_status_str(dw_connect_status st)
{
	switch (st) {
	case DW_CONNECT_OK: return "connessa";
	case DW_CONNECT_NO_REPLY: return "la console non risponde alla discovery";
	case DW_CONNECT_WRONG_CONSOLE: return "all'indirizzo risponde un'altra console";
	case DW_CONNECT_UNSUPPORTED: return "non è una PS5 supportata";
	case DW_CONNECT_STANDBY: return "la console è in riposo (wake non richiesto)";
	case DW_CONNECT_WAKE_FAILED: return "la console non si è accesa in tempo";
	case DW_CONNECT_BAD_REGIST_KEY: return "RegistKey non valida per il wake";
	case DW_CONNECT_SESSION: return "avvio della sessione fallito";
	case DW_CONNECT_CTRL: return "canale ctrl caduto prima dell'ID di sessione";
	case DW_CONNECT_CANCELLED: return "interrotta";
	}
	return "?";
}
