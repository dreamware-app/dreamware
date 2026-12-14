/* SPDX-License-Identifier: AGPL-3.0-or-later
 * WebSocket sopra la connessione TLS di https.c. Compilato su PC e Vita; sulla Vita
 * TODO(passo 2): provarlo davvero (canale push PSN) e misurarne memoria e batteria.
 *
 * SICUREZZA: la richiesta di upgrade contiene il token: azzerata subito dopo l'invio.
 * I messaggi ricevuti possono contenere identificativi: buffer azzerati alla fine.
 */
#include "dw/crypto.h"
#include "dw/https.h"
#include "dw/log.h"
#include "dw/net.h"
#include "dw/ws.h"

#include <mbedtls/platform_util.h>

#include <stdlib.h>
#include <string.h>

#define WS_IN_MIN (16 * 1024)

struct dw_ws {
	dw_tls_conn *tls;
	dw_ws_rx rx;
	uint8_t *in, *msg;
	size_t in_cap, msg_cap;
	bool close_sent, close_received, broken;
	uint16_t peer_code;
};

static void ws_destroy(dw_ws *ws, bool notify)
{
	if (!ws)
		return;
	if (ws->tls)
		dw_tls_close(ws->tls, notify);
	if (ws->in) {
		mbedtls_platform_zeroize(ws->in, ws->in_cap);
		free(ws->in);
	}
	if (ws->msg) {
		mbedtls_platform_zeroize(ws->msg, ws->msg_cap);
		free(ws->msg);
	}
	mbedtls_platform_zeroize(ws, sizeof(*ws));
	free(ws);
}

void dw_ws_sblocca(dw_ws *ws)
{
	if (ws)
		dw_tls_sblocca(ws->tls);
}

void dw_ws_free(dw_ws *ws) { ws_destroy(ws, ws && !ws->broken); }

bool dw_ws_closed(const dw_ws *ws) { return !ws || ws->broken || ws->close_received; }

static dw_err send_frame(dw_ws *ws, uint8_t opcode, const void *data, size_t len)
{
	if (!ws || ws->broken)
		return DW_ERR_NETWORK;
	uint8_t mask[4];
	if (dw_random_bytes(mask, sizeof(mask)) != DW_OK)
		return DW_ERR_CRYPTO;
	uint8_t small[DW_WS_HEADER_MAX + DW_WS_CONTROL_MAX];
	size_t cap = DW_WS_HEADER_MAX + len;
	uint8_t *frame = cap <= sizeof(small) ? small : (uint8_t *)malloc(cap);
	if (!frame)
		return DW_ERR_BUFFER;
	int n = dw_ws_build_frame(opcode, true, mask, data, len, frame, cap);
	dw_err e = n > 0 ? dw_tls_write(ws->tls, frame, (size_t)n) : DW_ERR_INVALID;
	mbedtls_platform_zeroize(frame, cap);
	if (frame != small)
		free(frame);
	if (e == DW_ERR_NETWORK)
		ws->broken = true;
	return e;
}

dw_err dw_ws_send(dw_ws *ws, uint8_t opcode, const void *data, size_t len)
{
	if (!ws)
		return DW_ERR_INVALID;
	if (ws->close_sent || opcode == DW_WS_OP_CLOSE)
		return DW_ERR_INVALID; /* la chiusura passa da dw_ws_close */
	return send_frame(ws, opcode, data, len);
}

static dw_err send_close(dw_ws *ws, uint16_t code)
{
	uint8_t payload[2] = {(uint8_t)(code >> 8), (uint8_t)code};
	ws->close_sent = true;
	/* 1005 non si manda mai: chiusura senza codice */
	return send_frame(ws, DW_WS_OP_CLOSE, payload, code == DW_WS_CLOSE_NO_CODE ? 0 : 2);
}

dw_err dw_ws_connect(struct dw_https *h, const char *host, uint16_t port, const char *path,
                     const char *protocol, const char *const *headers, int n_headers,
                     int timeout_ms, size_t max_message, dw_ws **out, dw_ws_connect_info *info,
                     dw_http_response *resp)
{
	*out = NULL;
	memset(info, 0, sizeof(*info));
	if (resp)
		memset(resp, 0, sizeof(*resp));
	if (!h || !host || !path || max_message == 0)
		return DW_ERR_INVALID;
	if (timeout_ms <= 0)
		timeout_ms = 15000;

	dw_ws *ws = (dw_ws *)calloc(1, sizeof(*ws));
	if (!ws)
		return DW_ERR_BUFFER;
	ws->msg_cap = max_message;
	ws->in_cap = max_message + DW_WS_HEADER_MAX;
	if (ws->in_cap < WS_IN_MIN)
		ws->in_cap = WS_IN_MIN;
	ws->in = (uint8_t *)malloc(ws->in_cap);
	ws->msg = (uint8_t *)malloc(ws->msg_cap);
	dw_http_response *hr = (dw_http_response *)calloc(1, sizeof(*hr));
	char key[DW_WS_KEY_LEN + 1];
	dw_err e = DW_ERR_BUFFER;
	if (!ws->in || !ws->msg || !hr)
		goto fail;
	if ((e = dw_ws_make_key(key)) != DW_OK)
		goto fail;

	dw_tls_open_info ti;
	e = dw_tls_open(h, host, port, timeout_ms, &ws->tls, &ti);
	if (e != DW_OK)
		goto fail;
	info->connect_ms = ti.connect_ms;
	dw_strlcpy(info->tls_version, ti.tls_version, sizeof(info->tls_version));
	dw_strlcpy(info->ciphersuite, ti.ciphersuite, sizeof(info->ciphersuite));

	/* richiesta di upgrade (contiene il token: azzerata subito) */
	size_t req_cap = 1024 + strlen(host) + strlen(path) + (protocol ? strlen(protocol) : 0);
	for (int i = 0; i < n_headers; i++)
		req_cap += strlen(headers[i]) + 2;
	char *req = (char *)malloc(req_cap);
	if (!req) {
		e = DW_ERR_BUFFER;
		goto fail;
	}
	int rl = dw_ws_build_request(host, port, path, key, protocol, headers, n_headers, req, req_cap);
	uint64_t t0 = dw_time_ms();
	e = rl > 0 ? dw_tls_write(ws->tls, req, (size_t)rl) : DW_ERR_INVALID;
	mbedtls_platform_zeroize(req, req_cap);
	free(req);
	if (e != DW_OK)
		goto fail;

	/* risposta: intestazione HTTP; i byte dopo sono già frame */
	size_t have = 0;
	uint64_t deadline = t0 + (uint64_t)timeout_ms;
	while (true) {
		uint64_t now = dw_time_ms();
		if (now >= deadline) {
			e = DW_ERR_TIMEOUT;
			goto fail;
		}
		if (have + 1 >= ws->in_cap) {
			e = DW_ERR_PARSE;
			goto fail;
		}
		int r = dw_tls_read(ws->tls, ws->in + have, ws->in_cap - 1 - have, (int)(deadline - now));
		if (r == DW_RECV_TIMEOUT) {
			if (dw_tls_cancelled(ws->tls)) { /* dw_https_set_cancel */
				e = DW_ERR_CANCELLED;
				goto fail;
			}
			continue;
		}
		if (r <= 0) {
			e = DW_ERR_NETWORK;
			goto fail;
		}
		have += (size_t)r;
		dw_err pe = dw_http_parse_response((const char *)ws->in, have, hr);
		if (pe == DW_ERR_BUFFER)
			continue;
		if (pe != DW_OK) {
			e = DW_ERR_PARSE;
			goto fail;
		}
		break;
	}
	info->upgrade_ms = (uint32_t)(dw_time_ms() - t0);
	if (resp)
		*resp = *hr;
	e = dw_ws_check_response(hr, key, protocol, &info->hs);
	if (e != DW_OK) {
		DW_LOGD("WebSocket: upgrade non accettato (HTTP %d)", hr->status);
		goto fail;
	}
	/* i byte oltre l'intestazione sono i primi frame */
	size_t extra = have - hr->header_len;
	memmove(ws->in, ws->in + hr->header_len, extra);
	dw_ws_rx_init(&ws->rx, ws->in, ws->in_cap, ws->msg, ws->msg_cap);
	dw_ws_rx_commit(&ws->rx, extra);
	free(hr);
	*out = ws;
	return DW_OK;

fail:
	free(hr);
	ws_destroy(ws, false);
	return e;
}

dw_err dw_ws_next(dw_ws *ws, int timeout_ms, dw_ws_event *ev)
{
	memset(ev, 0, sizeof(*ev));
	if (!ws)
		return DW_ERR_INVALID;
	if (ws->broken)
		return DW_ERR_NETWORK;
	uint64_t deadline = dw_time_ms() + (uint64_t)(timeout_ms > 0 ? timeout_ms : 0);
	while (true) {
		dw_err e = dw_ws_rx_next(&ws->rx, ev);
		if (e != DW_OK) {
			DW_LOGD("WebSocket: il server viola il protocollo (%s)", dw_err_str(e));
			if (!ws->close_sent)
				send_close(ws, e == DW_ERR_BUFFER ? DW_WS_CLOSE_TOO_BIG : DW_WS_CLOSE_PROTOCOL);
			ws->broken = true;
			memset(ev, 0, sizeof(*ev));
			return e;
		}
		if (ev->type != DW_WS_EV_NONE) {
			if (ev->type == DW_WS_EV_PING && !ws->close_sent) {
				/* RFC 6455, 5.5.3: PONG con lo stesso contenuto */
				uint8_t copy[DW_WS_CONTROL_MAX];
				size_t n = ev->len;
				memcpy(copy, ev->data, n);
				send_frame(ws, DW_WS_OP_PONG, copy, n);
			} else if (ev->type == DW_WS_EV_CLOSE) {
				ws->close_received = true;
				ws->peer_code = ev->close_code;
				if (!ws->close_sent)
					send_close(ws, ev->close_code);
			}
			return DW_OK;
		}
		size_t avail;
		uint8_t *space = dw_ws_rx_space(&ws->rx, &avail);
		if (avail == 0) {
			ws->broken = true;
			return DW_ERR_BUFFER;
		}
		uint64_t now = dw_time_ms();
		int wait = now < deadline ? (int)(deadline - now) : 0;
		int r = dw_tls_read(ws->tls, space, avail, wait);
		if (r == DW_RECV_TIMEOUT)
			return DW_OK; /* niente di nuovo */
		if (r <= 0) {
			ws->broken = true;
			return DW_ERR_NETWORK;
		}
		dw_ws_rx_commit(&ws->rx, (size_t)r);
	}
}

dw_err dw_ws_close(dw_ws *ws, uint16_t code, int timeout_ms, uint16_t *peer_code)
{
	if (peer_code)
		*peer_code = 0;
	if (!ws)
		return DW_ERR_INVALID;
	dw_err e = DW_OK;
	if (!ws->close_sent && !ws->broken)
		e = send_close(ws, code);
	uint64_t deadline = dw_time_ms() + (uint64_t)(timeout_ms > 0 ? timeout_ms : 0);
	while (e == DW_OK && !ws->close_received && !ws->broken) {
		uint64_t now = dw_time_ms();
		if (now >= deadline)
			break;
		dw_ws_event ev;
		e = dw_ws_next(ws, (int)(deadline - now), &ev);
	}
	if (peer_code && ws->close_received)
		*peer_code = ws->peer_code;
	return ws->close_received ? DW_OK : (e == DW_OK ? DW_ERR_TIMEOUT : e);
}
