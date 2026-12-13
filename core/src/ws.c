/* SPDX-License-Identifier: AGPL-3.0-or-later
 * WebSocket (RFC 6455): parti pure, per tutte le piattaforme. Scritto dall'RFC
 * (https://datatracker.ietf.org/doc/html/rfc6455), senza codice di altri progetti.
 */
#include "dw/ws.h"
#include "dw/crypto.h"

#include <stdio.h>
#include <string.h>

/* RFC 6455, 1.3: GUID fisso concatenato alla chiave del client */
static const char ws_guid[] = "258EAFA5-E914-47DA-95CA-C5AB0DC85B11";

/* ------------------------------------------------------------ handshake */

dw_err dw_ws_make_key(char out[DW_WS_KEY_LEN + 1])
{
	uint8_t rnd[16];
	if (dw_random_bytes(rnd, sizeof(rnd)) != DW_OK)
		return DW_ERR_CRYPTO;
	return dw_base64_encode(rnd, sizeof(rnd), out, DW_WS_KEY_LEN + 1) == DW_WS_KEY_LEN
	           ? DW_OK
	           : DW_ERR_BUFFER;
}

dw_err dw_ws_accept_for_key(const char *key, char out[DW_WS_ACCEPT_LEN + 1])
{
	char cat[128];
	uint8_t digest[DW_SHA1_SIZE];
	out[0] = '\0';
	if (!key)
		return DW_ERR_INVALID;
	int n = snprintf(cat, sizeof(cat), "%s%s", key, ws_guid);
	if (n <= 0 || (size_t)n >= sizeof(cat))
		return DW_ERR_INVALID;
	if (dw_sha1((const uint8_t *)cat, (size_t)n, digest) != DW_OK)
		return DW_ERR_CRYPTO;
	return dw_base64_encode(digest, sizeof(digest), out, DW_WS_ACCEPT_LEN + 1) == DW_WS_ACCEPT_LEN
	           ? DW_OK
	           : DW_ERR_BUFFER;
}

int dw_ws_build_request(const char *host, uint16_t port, const char *path, const char *key,
                        const char *protocol, const char *const *headers, int n_headers,
                        char *out, size_t cap)
{
	if (!host || !path || !key || !out || cap == 0)
		return -1;
	size_t len = 0;
	int n;
	if (port && port != 443)
		n = snprintf(out, cap, "GET %s HTTP/1.1\r\nHost: %s:%u\r\n", path, host, (unsigned)port);
	else
		n = snprintf(out, cap, "GET %s HTTP/1.1\r\nHost: %s\r\n", path, host);
	if (n <= 0 || (size_t)n >= cap)
		goto overflow;
	len = (size_t)n;
	n = snprintf(out + len, cap - len,
	             "Upgrade: websocket\r\nConnection: Upgrade\r\nSec-WebSocket-Key: %s\r\n"
	             "Sec-WebSocket-Version: 13\r\n",
	             key);
	if (n <= 0 || (size_t)n >= cap - len)
		goto overflow;
	len += (size_t)n;
	if (protocol && protocol[0]) {
		n = snprintf(out + len, cap - len, "Sec-WebSocket-Protocol: %s\r\n", protocol);
		if (n <= 0 || (size_t)n >= cap - len)
			goto overflow;
		len += (size_t)n;
	}
	for (int i = 0; i < n_headers; i++) {
		/* niente a capo dentro un header: aprirebbe header falsi */
		if (strpbrk(headers[i], "\r\n"))
			goto overflow;
		n = snprintf(out + len, cap - len, "%s\r\n", headers[i]);
		if (n <= 0 || (size_t)n >= cap - len)
			goto overflow;
		len += (size_t)n;
	}
	if (len + 3 > cap)
		goto overflow;
	memcpy(out + len, "\r\n", 3);
	return (int)(len + 2);

overflow:
	memset(out, 0, cap); /* può contenere il token */
	return -1;
}

static char lower(char c) { return (c >= 'A' && c <= 'Z') ? (char)(c - 'A' + 'a') : c; }

/* La lista separata da virgole contiene il token (senza maiuscole/minuscole)? */
static bool list_has_token(const char *list, const char *token)
{
	size_t tl = strlen(token);
	const char *p = list;
	while (*p) {
		while (*p == ' ' || *p == '\t' || *p == ',')
			p++;
		const char *s = p;
		while (*p && *p != ',')
			p++;
		const char *e = p;
		while (e > s && (e[-1] == ' ' || e[-1] == '\t'))
			e--;
		if ((size_t)(e - s) == tl) {
			size_t i = 0;
			while (i < tl && lower(s[i]) == lower(token[i]))
				i++;
			if (i == tl)
				return true;
		}
	}
	return false;
}

dw_err dw_ws_check_response(const dw_http_response *resp, const char *key, const char *protocol,
                            dw_ws_handshake *out)
{
	memset(out, 0, sizeof(*out));
	out->status = resp->status;
	const char *up = dw_http_header_get(resp->headers, resp->n_headers, "Upgrade");
	const char *conn = dw_http_header_get(resp->headers, resp->n_headers, "Connection");
	const char *acc = dw_http_header_get(resp->headers, resp->n_headers, "Sec-WebSocket-Accept");
	const char *proto = dw_http_header_get(resp->headers, resp->n_headers, "Sec-WebSocket-Protocol");
	const char *ext = dw_http_header_get(resp->headers, resp->n_headers, "Sec-WebSocket-Extensions");
	out->upgrade_ok = up && list_has_token(up, "websocket") && conn && list_has_token(conn, "upgrade");
	char expected[DW_WS_ACCEPT_LEN + 1];
	if (acc && dw_ws_accept_for_key(key, expected) == DW_OK)
		out->accept_ok = strcmp(acc, expected) == 0; /* base64: maiuscole e minuscole contano */
	if (proto)
		dw_strlcpy(out->protocol, proto, sizeof(out->protocol));
	/* RFC 6455, 4.1: un sottoprotocollo non chiesto fa fallire la connessione */
	out->protocol_ok = proto ? (protocol && strcmp(proto, protocol) == 0) : true;
	out->extensions = ext && ext[0];
	if (resp->status != 101)
		return DW_ERR_REFUSED;
	return out->upgrade_ok && out->accept_ok && out->protocol_ok && !out->extensions ? DW_OK
	                                                                                 : DW_ERR_PARSE;
}

/* ------------------------------------------------------------ frame */

static bool is_control(uint8_t op) { return op >= 0x8; }

static bool opcode_known(uint8_t op)
{
	return op == DW_WS_OP_CONT || op == DW_WS_OP_TEXT || op == DW_WS_OP_BINARY ||
	       op == DW_WS_OP_CLOSE || op == DW_WS_OP_PING || op == DW_WS_OP_PONG;
}

void dw_ws_mask(uint8_t *data, size_t len, const uint8_t mask[4])
{
	for (size_t i = 0; i < len; i++)
		data[i] ^= mask[i & 3];
}

int dw_ws_build_frame(uint8_t opcode, bool fin, const uint8_t mask[4], const void *payload,
                      size_t len, uint8_t *out, size_t cap)
{
	if (!opcode_known(opcode) || !mask || (len && !payload))
		return -1;
	if (is_control(opcode) && (!fin || len > DW_WS_CONTROL_MAX))
		return -1;
	size_t h = 2;
	if (!out || cap < 2)
		return -1;
	out[0] = (uint8_t)((fin ? 0x80 : 0x00) | opcode);
	if (len <= 125) {
		out[1] = (uint8_t)(0x80 | len);
	} else if (len <= 0xFFFF) {
		if (cap < 4)
			return -1;
		out[1] = 0x80 | 126;
		out[2] = (uint8_t)(len >> 8);
		out[3] = (uint8_t)len;
		h = 4;
	} else {
		if (cap < 10)
			return -1;
		out[1] = 0x80 | 127;
		uint64_t l = (uint64_t)len;
		for (int i = 0; i < 8; i++)
			out[2 + i] = (uint8_t)(l >> (56 - 8 * i));
		h = 10;
	}
	if (cap < h + 4 || cap - h - 4 < len)
		return -1;
	memcpy(out + h, mask, 4);
	h += 4;
	if (len)
		memcpy(out + h, payload, len);
	dw_ws_mask(out + h, len, mask);
	return (int)(h + len);
}

dw_err dw_ws_parse_frame(const uint8_t *buf, size_t len, bool from_server, dw_ws_frame *out)
{
	memset(out, 0, sizeof(*out));
	if (len < 2)
		return DW_ERR_BUFFER;
	if (buf[0] & 0x70)
		return DW_ERR_PARSE; /* RSV1-3: nessuna estensione negoziata */
	out->fin = (buf[0] & 0x80) != 0;
	out->opcode = buf[0] & 0x0F;
	out->masked = (buf[1] & 0x80) != 0;
	if (!opcode_known(out->opcode))
		return DW_ERR_PARSE;
	if (from_server && out->masked)
		return DW_ERR_PARSE; /* RFC 6455, 5.1: il server non maschera */
	uint64_t pl = buf[1] & 0x7F;
	size_t h = 2;
	if (pl == 126) {
		if (len < 4)
			return DW_ERR_BUFFER;
		pl = ((uint64_t)buf[2] << 8) | buf[3];
		h = 4;
	} else if (pl == 127) {
		if (len < 10)
			return DW_ERR_BUFFER;
		if (buf[2] & 0x80)
			return DW_ERR_PARSE; /* il bit più alto deve essere 0 */
		pl = 0;
		for (int i = 0; i < 8; i++)
			pl = (pl << 8) | buf[2 + i];
		h = 10;
	}
	if (is_control(out->opcode) && (!out->fin || pl > DW_WS_CONTROL_MAX))
		return DW_ERR_PARSE;
	if (out->masked) {
		if (len < h + 4)
			return DW_ERR_BUFFER;
		memcpy(out->mask, buf + h, 4);
		h += 4;
	}
	out->payload_len = pl;
	out->header_len = h;
	return DW_OK;
}

/* ------------------------------------------------------------ ricezione */

void dw_ws_rx_init(dw_ws_rx *rx, uint8_t *in, size_t in_cap, uint8_t *msg, size_t msg_cap)
{
	memset(rx, 0, sizeof(*rx));
	rx->in = in;
	rx->in_cap = in_cap;
	rx->msg = msg;
	rx->msg_cap = msg_cap;
}

uint8_t *dw_ws_rx_space(dw_ws_rx *rx, size_t *avail)
{
	*avail = rx->in_cap - rx->in_len;
	return rx->in + rx->in_len;
}

void dw_ws_rx_commit(dw_ws_rx *rx, size_t n)
{
	if (n > rx->in_cap - rx->in_len)
		n = rx->in_cap - rx->in_len;
	rx->in_len += n;
}

static void rx_drop(dw_ws_rx *rx, size_t n)
{
	memmove(rx->in, rx->in + n, rx->in_len - n);
	rx->in_len -= n;
}

/* Codici che non possono comparire in un frame CLOSE (RFC 6455, 7.4) */
static bool close_code_valid(uint16_t c)
{
	if (c < 1000 || c >= 5000)
		return false;
	if (c == 1004 || c == 1005 || c == 1006 || c == 1015)
		return false;
	return c <= 1014 || c >= 3000;
}

dw_err dw_ws_rx_next(dw_ws_rx *rx, dw_ws_event *ev)
{
	memset(ev, 0, sizeof(*ev));
	while (true) {
		dw_ws_frame f;
		dw_err e = dw_ws_parse_frame(rx->in, rx->in_len, true, &f);
		if (e == DW_ERR_BUFFER)
			return rx->in_len >= rx->in_cap ? DW_ERR_BUFFER : DW_OK;
		if (e != DW_OK)
			return e;
		if (f.payload_len > rx->in_cap - f.header_len)
			return DW_ERR_BUFFER; /* il frame non starebbe nel buffer */
		size_t total = f.header_len + (size_t)f.payload_len;
		if (rx->in_len < total)
			return DW_OK; /* frame incompleto */
		const uint8_t *pl = rx->in + f.header_len;
		size_t plen = (size_t)f.payload_len;

		if (is_control(f.opcode)) {
			memcpy(rx->ctrl, pl, plen);
			rx_drop(rx, total);
			ev->data = rx->ctrl;
			ev->len = plen;
			if (f.opcode == DW_WS_OP_PING) {
				ev->type = DW_WS_EV_PING;
			} else if (f.opcode == DW_WS_OP_PONG) {
				ev->type = DW_WS_EV_PONG;
			} else {
				ev->type = DW_WS_EV_CLOSE;
				ev->close_code = DW_WS_CLOSE_NO_CODE;
				if (plen == 1)
					return DW_ERR_PARSE;
				if (plen >= 2) {
					ev->close_code = (uint16_t)((rx->ctrl[0] << 8) | rx->ctrl[1]);
					if (!close_code_valid(ev->close_code))
						return DW_ERR_PARSE;
				}
			}
			return DW_OK;
		}

		if (f.opcode == DW_WS_OP_CONT) {
			if (!rx->in_msg)
				return DW_ERR_PARSE; /* continuazione senza un messaggio aperto */
		} else {
			if (rx->in_msg)
				return DW_ERR_PARSE; /* nuovo messaggio prima della fine del precedente */
			rx->msg_len = 0;
			rx->msg_op = f.opcode;
		}
		if (plen > rx->msg_cap - rx->msg_len)
			return DW_ERR_BUFFER;
		memcpy(rx->msg + rx->msg_len, pl, plen);
		rx->msg_len += plen;
		rx_drop(rx, total);
		if (!f.fin) {
			rx->in_msg = true;
			continue;
		}
		rx->in_msg = false;
		ev->type = rx->msg_op == DW_WS_OP_TEXT ? DW_WS_EV_TEXT : DW_WS_EV_BINARY;
		ev->data = rx->msg;
		ev->len = rx->msg_len;
		return DW_OK;
	}
}
