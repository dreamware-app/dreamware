/* SPDX-License-Identifier: AGPL-3.0-or-later */
#include "dw/ctrl.h"
#include "dw/crypto.h"
#include "dw/net.h"

#include <stdio.h>
#include <string.h>

void dw_ctrl_init(dw_ctrl *c, const dw_rpcrypt *crypt, uint64_t local, uint64_t remote)
{
	memset(c, 0, sizeof(*c));
	c->crypt = *crypt;
	c->local = local;
	c->remote = remote;
}

dw_err dw_ctrl_feed(dw_ctrl *c, const uint8_t *data, size_t len)
{
	if (len > sizeof(c->rx) - c->rx_len)
		return DW_ERR_BUFFER;
	memcpy(c->rx + c->rx_len, data, len);
	c->rx_len += len;
	return DW_OK;
}

int dw_ctrl_next(dw_ctrl *c, uint16_t *type, uint8_t *out, size_t cap, size_t *len)
{
	if (c->rx_len < DW_CTRL_HEADER_SIZE)
		return 0;
	const uint8_t *h = c->rx;
	uint32_t plen = (uint32_t)h[0] << 24 | (uint32_t)h[1] << 16 | (uint32_t)h[2] << 8 | h[3];
	if (plen > DW_CTRL_MAX_PAYLOAD || plen > cap)
		return DW_ERR_BUFFER;
	if (c->rx_len < DW_CTRL_HEADER_SIZE + plen)
		return 0;
	*type = (uint16_t)(h[4] << 8 | h[5]);
	if (plen > 0) {
		dw_err e = dw_rpcrypt_decrypt(&c->crypt, c->remote, h + DW_CTRL_HEADER_SIZE, out, plen);
		if (e != DW_OK)
			return e;
		c->remote++;
	}
	*len = plen;
	size_t used = DW_CTRL_HEADER_SIZE + plen;
	memmove(c->rx, c->rx + used, c->rx_len - used);
	c->rx_len -= used;
	return 1;
}

size_t dw_ctrl_build(dw_ctrl *c, uint16_t type, const uint8_t *payload, size_t len, uint8_t *out,
                     size_t cap)
{
	if (len > DW_CTRL_MAX_PAYLOAD || cap < DW_CTRL_HEADER_SIZE + len || (len > 0 && !payload))
		return 0;
	out[0] = (uint8_t)(len >> 24);
	out[1] = (uint8_t)(len >> 16);
	out[2] = (uint8_t)(len >> 8);
	out[3] = (uint8_t)len;
	out[4] = (uint8_t)(type >> 8);
	out[5] = (uint8_t)type;
	out[6] = 0;
	out[7] = 0;
	if (len > 0) {
		if (dw_rpcrypt_encrypt(&c->crypt, c->local, payload, out + DW_CTRL_HEADER_SIZE, len) != DW_OK)
			return 0;
		c->local++;
	}
	return DW_CTRL_HEADER_SIZE + len;
}

dw_err dw_ctrl_parse_session_id(const uint8_t *payload, size_t len, char *out, size_t cap)
{
	if (!payload || len < 2)
		return DW_ERR_PARSE;
	/* Come chiaki-ng: l'ID è tutto ciò che segue il byte 0 (che vale la lunghezza,
	 * di norma 0x4A); un byte 0 diverso non basta a scartare l'ID. */
	size_t idl = len - 1;
	if (idl < DW_SESSION_ID_MIN || idl > DW_SESSION_ID_MAX || idl + 1 > cap)
		return DW_ERR_PARSE;
	for (size_t i = 0; i < idl; i++) {
		uint8_t ch = payload[1 + i];
		bool alnum = (ch >= '0' && ch <= '9') || (ch >= 'A' && ch <= 'Z') || (ch >= 'a' && ch <= 'z');
		if (!alnum)
			return DW_ERR_PARSE;
	}
	memcpy(out, payload + 1, idl);
	out[idl] = '\0';
	return DW_OK;
}

dw_err dw_ctrl_fallback_session_id(char *out, size_t cap)
{
	uint8_t rnd[48];
	if (dw_random_bytes(rnd, sizeof(rnd)) != DW_OK)
		return DW_ERR_CRYPTO;
	int n = snprintf(out, cap, "%llu", (unsigned long long)(dw_time_ms() / 1000u));
	if (n < 0 || (size_t)n >= cap)
		return DW_ERR_BUFFER;
	if (dw_base64_encode(rnd, sizeof(rnd), out + n, cap - (size_t)n) < 0)
		return DW_ERR_BUFFER;
	return DW_OK;
}

const char *dw_ctrl_type_name(uint16_t type)
{
	switch (type) {
	case DW_CTRL_DISPLAYA: return "DISPLAYA";
	case DW_CTRL_LOGIN_PIN_REQ: return "LOGIN_PIN_REQ";
	case DW_CTRL_LOGIN: return "LOGIN";
	case DW_CTRL_GO_HOME: return "GO_HOME";
	case DW_CTRL_DISPLAYB: return "DISPLAYB";
	case DW_CTRL_MIC_CONNECT: return "MIC_CONNECT";
	case DW_CTRL_SESSION_ID: return "SESSION_ID";
	case DW_CTRL_SWITCH_TO_STREAM: return "SWITCH_TO_STREAM";
	case DW_CTRL_MIC_TOGGLE: return "MIC_TOGGLE";
	case DW_CTRL_GOTO_BED: return "GOTO_BED";
	case DW_CTRL_HEARTBEAT_REQ: return "HEARTBEAT_REQ";
	case DW_CTRL_HEARTBEAT_REP: return "HEARTBEAT_REP";
	case DW_CTRL_DISPLAY_DEVICES: return "DISPLAY_DEVICES";
	case DW_CTRL_LOGIN_PIN_REP: return "LOGIN_PIN_REP";
	case DW_CTRL_GOTO_BED_REP: return "GOTO_BED_REP";
	default: return "?";
	}
}
