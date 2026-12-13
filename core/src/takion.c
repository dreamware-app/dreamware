/* SPDX-License-Identifier: AGPL-3.0-or-later */
#include "dw/takion.h"

#include <string.h>

static void write_ctrl_header(uint8_t *out, uint32_t tag, uint8_t chunk, uint8_t flags, size_t body_len)
{
	out[0] = DW_TAKION_PKT_CONTROL;
	dw_wr32(out + 1, tag);
	memset(out + 5, 0, 8); /* GMAC e key_pos */
	out[13] = chunk;
	out[14] = flags;
	dw_wr16(out + 15, (uint16_t)(body_len + 4));
}

dw_err dw_takion_parse_ctrl(const uint8_t *pkt, size_t len, dw_takion_ctrl *out)
{
	if (len < DW_TAKION_CTRL_HDR || (pkt[0] & 0x0f) != DW_TAKION_PKT_CONTROL)
		return DW_ERR_PARSE;
	uint16_t clen = dw_rd16(pkt + 15);
	if (clen < 4 || len != (size_t)clen + 13)
		return DW_ERR_PARSE;
	out->tag = dw_rd32(pkt + 1);
	out->key_pos = dw_rd32(pkt + 9);
	out->chunk_type = pkt[13];
	out->chunk_flags = pkt[14];
	out->body = pkt + DW_TAKION_CTRL_HDR;
	out->body_len = len - DW_TAKION_CTRL_HDR;
	return DW_OK;
}

size_t dw_takion_build_init(uint8_t out[33], uint32_t tag_local, uint32_t a_rwnd)
{
	write_ctrl_header(out, 0, DW_TAKION_CHUNK_INIT, 0, 16);
	uint8_t *b = out + DW_TAKION_CTRL_HDR;
	dw_wr32(b, tag_local);
	dw_wr32(b + 4, a_rwnd);
	dw_wr16(b + 8, 100);  /* stream in uscita */
	dw_wr16(b + 10, 100); /* stream in entrata */
	dw_wr32(b + 12, tag_local); /* TSN iniziale = tag */
	return 33;
}

dw_err dw_takion_parse_init_ack(const dw_takion_ctrl *c, uint32_t *tag_remote, uint32_t *a_rwnd,
                                uint32_t *tsn, uint8_t cookie[DW_TAKION_COOKIE_SIZE])
{
	if (c->chunk_type != DW_TAKION_CHUNK_INIT_ACK || c->chunk_flags != 0 || c->body_len != 48)
		return DW_ERR_PARSE;
	const uint8_t *b = c->body;
	*tag_remote = dw_rd32(b);
	*a_rwnd = dw_rd32(b + 4);
	uint16_t out_streams = dw_rd16(b + 8), in_streams = dw_rd16(b + 10);
	*tsn = dw_rd32(b + 12);
	if (*tag_remote == 0 || out_streams < 1 || out_streams > 100 || in_streams < 100)
		return DW_ERR_PARSE;
	memcpy(cookie, b + 16, DW_TAKION_COOKIE_SIZE);
	return DW_OK;
}

size_t dw_takion_build_cookie(uint8_t out[49], uint32_t tag_remote, const uint8_t cookie[DW_TAKION_COOKIE_SIZE])
{
	write_ctrl_header(out, tag_remote, DW_TAKION_CHUNK_COOKIE, 0, DW_TAKION_COOKIE_SIZE);
	memcpy(out + DW_TAKION_CTRL_HDR, cookie, DW_TAKION_COOKIE_SIZE);
	return 49;
}

size_t dw_takion_build_data(uint8_t *out, size_t cap, uint32_t tag_remote, uint8_t flags, uint32_t tsn,
                            uint16_t channel, int type_byte, const uint8_t *data, size_t len)
{
	size_t prefix = type_byte >= 0 ? 9 : 8;
	size_t total = DW_TAKION_CTRL_HDR + prefix + len;
	if (total > cap || total > DW_TAKION_MAX_PKT || (len && !data))
		return 0;
	write_ctrl_header(out, tag_remote, DW_TAKION_CHUNK_DATA, flags, prefix + len);
	uint8_t *b = out + DW_TAKION_CTRL_HDR;
	dw_wr32(b, tsn);
	dw_wr16(b + 4, channel);
	b[6] = 0;
	b[7] = 0;
	if (type_byte >= 0)
		b[8] = (uint8_t)type_byte;
	if (len)
		memcpy(b + prefix, data, len);
	return total;
}

dw_err dw_takion_parse_data(const dw_takion_ctrl *c, dw_takion_data *out)
{
	if (c->chunk_type != DW_TAKION_CHUNK_DATA || c->body_len < 9)
		return DW_ERR_PARSE;
	out->tsn = dw_rd32(c->body);
	out->channel = dw_rd16(c->body + 4);
	out->type_byte = c->body[8];
	out->data = c->body + 9;
	out->len = c->body_len - 9;
	return DW_OK;
}

size_t dw_takion_build_data_ack(uint8_t out[29], uint32_t tag_remote, uint32_t tsn, uint32_t a_rwnd)
{
	write_ctrl_header(out, tag_remote, DW_TAKION_CHUNK_DATA_ACK, 0, 12);
	uint8_t *b = out + DW_TAKION_CTRL_HDR;
	dw_wr32(b, tsn);
	dw_wr32(b + 4, a_rwnd);
	dw_wr16(b + 8, 0);  /* gap block */
	dw_wr16(b + 10, 0); /* TSN duplicati */
	return 29;
}

dw_err dw_takion_parse_data_ack(const dw_takion_ctrl *c, uint32_t *tsn)
{
	if (c->chunk_type != DW_TAKION_CHUNK_DATA_ACK || c->body_len != 12)
		return DW_ERR_PARSE;
	*tsn = dw_rd32(c->body);
	return DW_OK;
}

int dw_takion_fragment_plan(size_t n, int mtu, size_t *sizes, int max)
{
	if (mtu < 200 || max < 1)
		return -1;
	size_t m = (size_t)mtu - 50;
	if (n + 26 <= m) {
		sizes[0] = n;
		return 1;
	}
	int k = 0;
	sizes[k++] = m - 26;
	size_t off = m - 26;
	while (n - off > m - 25) {
		if (k >= max - 1)
			return -1;
		sizes[k++] = m - 25;
		off += m - 25;
	}
	if (k >= max)
		return -1;
	sizes[k++] = n - off;
	return k;
}

size_t dw_takion_build_congestion(uint8_t out[15], uint16_t word0, uint16_t received, uint16_t lost)
{
	out[0] = DW_TAKION_PKT_CONGESTION;
	dw_wr16(out + 1, word0);
	dw_wr16(out + 3, received);
	dw_wr16(out + 5, lost);
	memset(out + 7, 0, 8);
	return 15;
}

/* offset di GMAC e key_pos per tipo; false se il tipo non è autenticato così */
static bool mac_offsets(uint8_t type, size_t *gmac_off, size_t *kp_off, bool *zero_kp)
{
	switch (type & 0x0f) {
	case DW_TAKION_PKT_CONTROL:
		*gmac_off = 5;
		*kp_off = 9;
		*zero_kp = true;
		return true;
	case DW_TAKION_PKT_CONGESTION:
		*gmac_off = 7;
		*kp_off = 11;
		*zero_kp = true;
		return true;
	case DW_TAKION_PKT_VIDEO:
	case DW_TAKION_PKT_AUDIO:
		*gmac_off = 10;
		*kp_off = 14;
		*zero_kp = false;
		return true;
	default:
		return false;
	}
}

dw_err dw_takion_sign(dw_gkcrypt *gk, uint8_t *pkt, size_t len, uint64_t key_pos)
{
	size_t go, ko;
	bool zk;
	if (!mac_offsets(pkt[0], &go, &ko, &zk) || len < ko + 4)
		return DW_ERR_INVALID;
	memset(pkt + go, 0, 4);
	memset(pkt + ko, 0, 4);
	if (!zk)
		dw_wr32(pkt + ko, (uint32_t)key_pos);
	uint8_t mac[DW_GK_GMAC_SIZE];
	dw_err e = dw_gk_gmac(gk, key_pos, pkt, len, mac);
	if (e != DW_OK)
		return e;
	memcpy(pkt + go, mac, 4);
	dw_wr32(pkt + ko, (uint32_t)key_pos);
	return DW_OK;
}

dw_err dw_takion_verify(dw_gkcrypt *gk, uint8_t *pkt, size_t len, uint64_t key_pos)
{
	size_t go, ko;
	bool zk;
	if (!mac_offsets(pkt[0], &go, &ko, &zk) || len < ko + 4)
		return DW_ERR_INVALID;
	uint8_t mac_rx[4], kp_rx[4];
	memcpy(mac_rx, pkt + go, 4);
	memcpy(kp_rx, pkt + ko, 4);
	memset(pkt + go, 0, 4);
	if (zk)
		memset(pkt + ko, 0, 4);
	uint8_t mac[DW_GK_GMAC_SIZE];
	dw_err e = dw_gk_gmac_peek(gk, key_pos, pkt, len, mac);
	memcpy(pkt + go, mac_rx, 4);
	memcpy(pkt + ko, kp_rx, 4);
	if (e != DW_OK)
		return e;
	uint8_t diff = 0;
	for (int i = 0; i < 4; i++)
		diff |= (uint8_t)(mac[i] ^ mac_rx[i]);
	return diff ? DW_ERR_CRYPTO : DW_OK;
}

uint64_t dw_takion_kp_extend(uint64_t last, uint32_t kp32)
{
	uint64_t cand = (last & ~(uint64_t)0xffffffffu) | kp32;
	if (cand + 0x80000000ull < last)
		cand += 0x100000000ull;
	else if (cand > last + 0x80000000ull && cand >= 0x100000000ull)
		cand -= 0x100000000ull;
	return cand;
}
