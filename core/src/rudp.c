/* SPDX-License-Identifier: AGPL-3.0-or-later
 * RUDP del canale CTRL fuori casa (passo 5). Formati e costanti: note
 * research_notes/Gioco fuori casa/segnalazione_psn.md, par. 10 (fatti ricavati da
 * chiaki-ng); codice scritto da zero.
 * SICUREZZA: i pacchetti contengono l'IP della console (Host:) e i frame cifrati: non
 * si scrivono mai nei log, nemmeno in esadecimale.
 */
#include "dw/rudp.h"
#include "dw/crypto.h"
#include "dw/log.h"

#include <string.h>

/* ------------------------------------------------------------ utilità */

static void put16(uint8_t *p, uint16_t v)
{
	p[0] = (uint8_t)(v >> 8);
	p[1] = (uint8_t)v;
}

static void put32(uint8_t *p, uint32_t v)
{
	p[0] = (uint8_t)(v >> 24);
	p[1] = (uint8_t)(v >> 16);
	p[2] = (uint8_t)(v >> 8);
	p[3] = (uint8_t)v;
}

static uint16_t get16(const uint8_t *p) { return (uint16_t)(p[0] << 8 | p[1]); }

static uint32_t get32(const uint8_t *p)
{
	return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3];
}

bool dw_rudp_seq_le(uint16_t a, uint16_t b) { return (uint16_t)(b - a) < 0x8000u; }

/* Intestazione di 8 byte. len_field = lunghezza dichiarata (intestazione + dati). */
static void put_header(uint8_t *out, uint16_t len_field, uint16_t type)
{
	put16(out, (uint16_t)(0xC000u | (len_field & 0x0FFFu)));
	put32(out + 2, DW_RUDP_MAGIC);
	put16(out + 6, type);
}

/* ------------------------------------------------------------ parser */

int dw_rudp_parse(const uint8_t *buf, size_t len, dw_rudp_msg *out, int max)
{
	int n = 0;
	size_t off = 0;
	while (n < max && len - off >= DW_RUDP_HEADER_SIZE) {
		const uint8_t *p = buf + off;
		if (get32(p + 2) != DW_RUDP_MAGIC)
			break;
		size_t declared = get16(p) & 0x0FFFu;
		size_t remaining = len - off - DW_RUDP_HEADER_SIZE;
		size_t dl = declared > DW_RUDP_HEADER_SIZE ? declared - DW_RUDP_HEADER_SIZE : 0;
		if (dl > remaining)
			dl = remaining;
		dw_rudp_msg *m = &out[n++];
		m->type = get16(p + 6);
		m->subtype = p[6];
		m->data = p + DW_RUDP_HEADER_SIZE;
		m->data_len = dl;
		m->has_counter = dl >= 2;
		m->counter = dl >= 2 ? get16(m->data) : 0;
		off += DW_RUDP_HEADER_SIZE + dl;
	}
	return n;
}

/* ------------------------------------------------------------ costruttori */

/* Dati di INIT e COOKIE: contatore, 0B 01 01 00 01 00, header, 05 82 (14 byte). */
#define INIT_DATA_SIZE 14

static void put_init_data(uint8_t *d, uint16_t counter, uint32_t header)
{
	static const uint8_t after_counter[6] = {0x0B, 0x01, 0x01, 0x00, 0x01, 0x00};
	static const uint8_t after_header[2] = {0x05, 0x82};
	put16(d, counter);
	memcpy(d + 2, after_counter, sizeof(after_counter));
	put32(d + 8, header);
	memcpy(d + 12, after_header, sizeof(after_header));
}

size_t dw_rudp_build_init(uint16_t counter, uint32_t header, uint8_t *out, size_t cap)
{
	size_t total = DW_RUDP_HEADER_SIZE + INIT_DATA_SIZE;
	if (cap < total)
		return 0;
	put_header(out, (uint16_t)total, DW_RUDP_INIT_REQUEST);
	put_init_data(out + DW_RUDP_HEADER_SIZE, counter, header);
	return total;
}

size_t dw_rudp_build_cookie(uint16_t counter, uint32_t header, const uint8_t *cookie,
                            size_t cookie_len, uint8_t *out, size_t cap)
{
	size_t total = DW_RUDP_HEADER_SIZE + INIT_DATA_SIZE + cookie_len;
	if (cap < total || total > 0x0FFF || (cookie_len && !cookie))
		return 0;
	put_header(out, (uint16_t)total, DW_RUDP_COOKIE_REQUEST);
	put_init_data(out + DW_RUDP_HEADER_SIZE, counter, header);
	if (cookie_len)
		memcpy(out + DW_RUDP_HEADER_SIZE + INIT_DATA_SIZE, cookie, cookie_len);
	return total;
}

size_t dw_rudp_build_session(uint16_t counter, uint16_t remote, const uint8_t *payload, size_t len,
                             uint8_t *out, size_t cap)
{
	size_t main_len = DW_RUDP_HEADER_SIZE + 4;
	size_t sub_len = DW_RUDP_HEADER_SIZE + 2 + len;
	if (cap < main_len + sub_len || sub_len > 0x0FFF || (len && !payload))
		return 0;
	put_header(out, (uint16_t)main_len, DW_RUDP_SESSION_MESSAGE);
	put16(out + 8, counter);
	put16(out + 10, remote);
	uint8_t *s = out + main_len;
	put_header(s, (uint16_t)sub_len, DW_RUDP_DATA);
	put16(s + 8, counter);
	if (len)
		memcpy(s + 10, payload, len);
	return main_len + sub_len;
}

size_t dw_rudp_build_ack(uint16_t counter, uint16_t remote, uint8_t *out, size_t cap)
{
	size_t total = DW_RUDP_HEADER_SIZE + 6;
	if (cap < total)
		return 0;
	put_header(out, (uint16_t)total, DW_RUDP_ACK);
	put16(out + 8, counter);
	put16(out + 10, remote);
	out[12] = 0x00;
	out[13] = 0x92;
	return total;
}

size_t dw_rudp_build_data(uint16_t counter, const uint8_t *frame, size_t len, uint8_t *out,
                          size_t cap)
{
	size_t total = DW_RUDP_HEADER_SIZE + 2 + len;
	if (cap < total || total > 0x0FFF || (len && !frame))
		return 0;
	put_header(out, (uint16_t)total, DW_RUDP_DATA);
	put16(out + 8, counter);
	if (len)
		memcpy(out + 10, frame, len);
	return total;
}

void dw_rudp_build_switch_frame(const uint8_t rnd[16], uint8_t out[DW_RUDP_SWITCH_FRAME_SIZE])
{
	put32(out, 16);      /* lunghezza del "payload" */
	put16(out + 4, 0x000D);
	put16(out + 6, 0);
	memcpy(out + 8, rnd, 16);
}

/* ------------------------------------------------------------ canale ctrl */

static void frame_at(const dw_rudp_msg *m, size_t off, dw_rudp_ctrl_item *it)
{
	if (m->data_len < off + 8)
		return;
	uint32_t plen = get32(m->data + off);
	if ((size_t)plen == m->data_len - off - 8) {
		it->frame = m->data + off;
		it->frame_len = m->data_len - off;
	}
}

void dw_rudp_ctrl_classify(const dw_rudp_msg *m, dw_rudp_ctrl_item *it)
{
	memset(it, 0, sizeof(*it));
	if (m->subtype == DW_RUDP_SUB_FINISH) {
		it->finish = true;
		return;
	}
	if (m->data_len < 4)
		return; /* manca contatore + conferma: si ignora */
	switch (m->subtype) {
	case 0x12:
	case 0x26:
	case 0x36:
		it->has_acked = true;
		it->acked = get16(m->data + 2);
		it->ack_peer = true;
		frame_at(m, m->subtype == 0x12 ? 8 : m->subtype == 0x26 ? 6 : 2, it);
		break;
	case 0x02:
		it->ack_peer = true;
		frame_at(m, 2, it);
		break;
	case DW_RUDP_SUB_ACK:
		it->has_acked = true;
		it->acked = get16(m->data + 2);
		break;
	default:
		it->ack_peer = true;
		frame_at(m, 4, it);
		break;
	}
}

/* ------------------------------------------------------------ trasporto */

dw_err dw_rudp_init(dw_rudp *r, dw_socket sock, const struct sockaddr_in *peer)
{
	if (!r || !peer)
		return DW_ERR_INVALID;
	memset(r, 0, sizeof(*r));
	r->sock = sock;
	r->peer = *peer;
	uint8_t rnd[8];
	if (dw_random_bytes(rnd, sizeof(rnd)) != DW_OK)
		return DW_ERR_CRYPTO;
	uint32_t a = get32(rnd), b = get32(rnd + 4);
	r->counter = (uint16_t)(a % 0x5E00u + 0x1FFu);
	r->header = b + 0x8000u;
	return DW_OK;
}

static uint16_t next_counter(dw_rudp *r) { return r->counter++; }

static dw_err send_raw(dw_rudp *r, const uint8_t *buf, size_t len)
{
	if (len == 0)
		return DW_ERR_BUFFER;
	if (dw_sock_sendto(r->sock, buf, len, &r->peer) != (int)len)
		return DW_ERR_NETWORK;
	r->sent++;
	return DW_OK;
}

int dw_rudp_recv(dw_rudp *r, int timeout_ms, dw_rudp_msg *msgs, int max)
{
	uint64_t deadline = dw_time_ms() + (uint64_t)(timeout_ms > 0 ? timeout_ms : 0);
	bool first = true;
	while (true) {
		uint64_t now = dw_time_ms();
		if (!first && now >= deadline)
			return 0;
		first = false;
		struct sockaddr_in from;
		int left = deadline > now ? (int)(deadline - now) : 0;
		int n = dw_sock_recvfrom_timeout(r->sock, r->rx, sizeof(r->rx), &from, left);
		if (n < 0)
			return -1;
		if (n == 0) {
			if (dw_time_ms() >= deadline)
				return 0;
			continue; /* datagramma vuoto o errore ICMP già scartato */
		}
		if (from.sin_addr.s_addr != r->peer.sin_addr.s_addr || from.sin_port != r->peer.sin_port) {
			r->ignored++;
			continue;
		}
		int k = dw_rudp_parse(r->rx, (size_t)n, msgs, max);
		if (k == 0) {
			r->ignored++; /* per esempio un messaggio di punch da 88 byte in ritardo */
			continue;
		}
		r->received++;
		return k;
	}
}

typedef bool (*match_fn)(const dw_rudp_msg *m);

static bool is_init_resp(const dw_rudp_msg *m)
{
	return m->subtype == DW_RUDP_SUB_INIT_RESPONSE && m->data_len >= 8;
}
static bool is_cookie_resp(const dw_rudp_msg *m)
{
	return m->subtype == DW_RUDP_SUB_COOKIE_RESPONSE && m->data_len >= 2;
}
static bool is_data(const dw_rudp_msg *m)
{
	return ((m->subtype & 0x0F) == 0x02 || (m->subtype & 0x0F) == 0x06) && m->data_len >= 2;
}
static bool is_finish(const dw_rudp_msg *m) { return m->subtype == DW_RUDP_SUB_FINISH; }

/* Manda out (già pronto) e attende un messaggio che soddisfa match: fino a
 * DW_RUDP_TRIES invii, DW_RUDP_TRY_MS ciascuno. I messaggi diversi si scartano. *found
 * punta dentro r->rx (valido fino alla prossima ricezione). */
static dw_err exchange(dw_rudp *r, const uint8_t *out, size_t out_len, match_fn match,
                       dw_rudp_msg *found)
{
	dw_rudp_msg msgs[DW_RUDP_MSGS_MAX];
	for (int t = 0; t < DW_RUDP_TRIES; t++) {
		dw_err e = send_raw(r, out, out_len);
		if (e != DW_OK)
			return e;
		uint64_t deadline = dw_time_ms() + DW_RUDP_TRY_MS;
		while (true) {
			uint64_t now = dw_time_ms();
			if (now >= deadline)
				break;
			int wait = (int)(deadline - now);
			if (r->cancel && wait > 100)
				wait = 100; /* a fette: l'annullamento vale entro 100 ms */
			int k = dw_rudp_recv(r, wait, msgs, DW_RUDP_MSGS_MAX);
			if (k < 0)
				return DW_ERR_NETWORK;
			if (k == 0) {
				if (r->cancel && r->cancel(r->cancel_user))
					return DW_ERR_CANCELLED;
				if (dw_time_ms() < deadline)
					continue;
				break;
			}
			for (int i = 0; i < k; i++) {
				if (match(&msgs[i])) {
					*found = msgs[i];
					return DW_OK;
				}
			}
			r->ignored++;
		}
		if (t + 1 < DW_RUDP_TRIES)
			r->resent++;
	}
	return DW_ERR_TIMEOUT;
}

dw_err dw_rudp_handshake(dw_rudp *r, uint16_t *remote)
{
	uint8_t out[DW_RUDP_MAX_PACKET];
	uint8_t cookie[DW_RUDP_MAX_PACKET];
	dw_rudp_msg m;
	size_t n = dw_rudp_build_init(next_counter(r), r->header, out, sizeof(out));
	dw_err e = exchange(r, out, n, is_init_resp, &m);
	if (e != DW_OK) {
		DW_LOGD("rudp: nessuna INIT_RESPONSE (%s)", dw_err_str(e));
		return e;
	}
	size_t cl = m.data_len - 8;
	memcpy(cookie, m.data + 8, cl);
	n = dw_rudp_build_cookie(next_counter(r), r->header, cookie, cl, out, sizeof(out));
	if (n == 0)
		return DW_ERR_BUFFER;
	e = exchange(r, out, n, is_cookie_resp, &m);
	if (e != DW_OK) {
		DW_LOGD("rudp: nessuna COOKIE_RESPONSE (%s)", dw_err_str(e));
		return e;
	}
	*remote = (uint16_t)(m.counter + 1);
	DW_LOGD("rudp: INIT e COOKIE completati (cookie di %zu byte)", cl);
	return DW_OK;
}

dw_err dw_rudp_request(dw_rudp *r, uint16_t *remote, const void *req, size_t req_len, uint8_t *resp,
                       size_t cap, size_t *resp_len)
{
	uint8_t out[DW_RUDP_MAX_PACKET];
	*resp_len = 0;
	size_t n = dw_rudp_build_session(next_counter(r), *remote, (const uint8_t *)req, req_len, out,
	                                 sizeof(out));
	if (n == 0)
		return DW_ERR_BUFFER;
	dw_rudp_msg m;
	dw_err e = exchange(r, out, n, is_data, &m);
	if (e != DW_OK) {
		DW_LOGD("rudp: nessuna risposta alla richiesta (%s)", dw_err_str(e));
		return e;
	}
	size_t got = m.data_len - 2;
	if (got > cap)
		return DW_ERR_BUFFER;
	memcpy(resp, m.data + 2, got);
	*resp_len = got;
	*remote = (uint16_t)(m.counter + 1);
	return got ? DW_OK : DW_ERR_NETWORK;
}

dw_err dw_rudp_send_ack(dw_rudp *r, uint16_t remote)
{
	uint8_t out[32];
	size_t n = dw_rudp_build_ack(r->counter, remote, out, sizeof(out));
	return send_raw(r, out, n);
}

dw_err dw_rudp_finish(dw_rudp *r, uint16_t remote)
{
	uint8_t out[32];
	size_t n = dw_rudp_build_ack(r->counter, remote, out, sizeof(out));
	dw_rudp_msg m;
	return exchange(r, out, n, is_finish, &m);
}

dw_err dw_rudp_send_frame(dw_rudp *r, const uint8_t *frame, size_t len)
{
	dw_rudp_pending *slot = NULL;
	for (int i = 0; i < DW_RUDP_QUEUE && !slot; i++)
		if (!r->q[i].used)
			slot = &r->q[i];
	if (!slot) {
		DW_LOGW("rudp: coda di ritrasmissione piena (%d frame non confermati)", DW_RUDP_QUEUE);
		return DW_ERR_BUFFER;
	}
	uint16_t c = next_counter(r);
	size_t n = dw_rudp_build_data(c, frame, len, slot->buf, sizeof(slot->buf));
	if (n == 0)
		return DW_ERR_BUFFER;
	/* invio fallito (rete che si riaggancia, coda piena): il frame resta in coda e riparte con le ritrasmissioni. Prima
	 * un solo errore chiudeva la partita via Internet (controllo 1.0, A3); si chiude dopo DW_RUDP_RESEND_MAX invii */
	if (send_raw(r, slot->buf, n) != DW_OK) {
		r->send_errors++;
		DW_LOGW("rudp: invio fallito, si riprova (errori finora: %u)", (unsigned)r->send_errors);
	}
	slot->used = true;
	slot->seq = (uint16_t)(c + 1);
	slot->len = (uint16_t)n;
	slot->tries = 1;
	slot->last_ms = dw_time_ms();
	return DW_OK;
}

void dw_rudp_on_acked(dw_rudp *r, uint16_t acked)
{
	for (int i = 0; i < DW_RUDP_QUEUE; i++) {
		if (r->q[i].used && dw_rudp_seq_le(r->q[i].seq, acked)) {
			r->q[i].used = false;
			r->acked++;
		}
	}
}

dw_err dw_rudp_service(dw_rudp *r)
{
	uint64_t now = dw_time_ms();
	for (int i = 0; i < DW_RUDP_QUEUE; i++) {
		dw_rudp_pending *p = &r->q[i];
		if (!p->used || now - p->last_ms < DW_RUDP_RESEND_MS)
			continue;
		if (p->tries >= DW_RUDP_RESEND_MAX) {
			p->used = false;
			r->failed = true;
			DW_LOGW("rudp: frame mai confermato dopo %d invii", DW_RUDP_RESEND_MAX);
			continue;
		}
		if (send_raw(r, p->buf, p->len) != DW_OK) /* conta come un tentativo: vedi dw_rudp_send_frame */
			r->send_errors++;
		p->tries++;
		p->last_ms = now;
		r->resent++;
	}
	return r->failed ? DW_ERR_TIMEOUT : DW_OK;
}

int dw_rudp_next_resend_ms(const dw_rudp *r)
{
	uint64_t now = dw_time_ms();
	int best = -1;
	for (int i = 0; i < DW_RUDP_QUEUE; i++) {
		const dw_rudp_pending *p = &r->q[i];
		if (!p->used)
			continue;
		uint64_t due = p->last_ms + DW_RUDP_RESEND_MS;
		int ms = due > now ? (int)(due - now) : 0;
		if (best < 0 || ms < best)
			best = ms;
	}
	return best;
}

int dw_rudp_pending_count(const dw_rudp *r)
{
	int n = 0;
	for (int i = 0; i < DW_RUDP_QUEUE; i++)
		n += r->q[i].used;
	return n;
}
