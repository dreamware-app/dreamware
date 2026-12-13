/* SPDX-License-Identifier: AGPL-3.0-or-later */
#include "dw/ping.h"
#include "dw/log.h"

#include <stdlib.h>
#include <string.h>

static const uint8_t k_magic[4] = {'D', 'W', 'P', 'G'};

size_t dw_ping_build(uint8_t *buf, size_t cap, size_t size, uint32_t seq)
{
	if (!buf || size < DW_PING_MIN_SIZE || size > DW_PING_MAX_SIZE || size > cap)
		return 0;
	memcpy(buf, k_magic, 4);
	buf[4] = (uint8_t)(seq >> 24);
	buf[5] = (uint8_t)(seq >> 16);
	buf[6] = (uint8_t)(seq >> 8);
	buf[7] = (uint8_t)seq;
	for (size_t i = 8; i < size; i++)
		buf[i] = (uint8_t)i;
	return size;
}

dw_err dw_ping_parse(const uint8_t *buf, size_t len, uint32_t *seq)
{
	if (!buf || len < DW_PING_MIN_SIZE || len > DW_PING_MAX_SIZE || memcmp(buf, k_magic, 4) != 0)
		return DW_ERR_PARSE;
	*seq = (uint32_t)buf[4] << 24 | (uint32_t)buf[5] << 16 | (uint32_t)buf[6] << 8 | buf[7];
	return DW_OK;
}

int dw_ping_echo_once(dw_socket s, int timeout_ms)
{
	uint8_t buf[DW_PING_MAX_SIZE + 1];
	struct sockaddr_in from;
	int n = dw_sock_recvfrom_timeout(s, buf, sizeof(buf), &from, timeout_ms);
	if (n <= 0)
		return n < 0 ? -1 : 0;
	uint32_t seq;
	if (dw_ping_parse(buf, (size_t)n, &seq) != DW_OK)
		return 0;
	return dw_sock_sendto(s, buf, (size_t)n, &from) == n ? 1 : 0;
}

int dw_ping_run(const char *ip, uint16_t port, int count, int interval_ms, size_t size,
                int timeout_ms, uint32_t *samples_us)
{
	struct sockaddr_in to;
	if (!ip || !samples_us || count <= 0 || interval_ms < 0 || timeout_ms <= 0 ||
	    size < DW_PING_MIN_SIZE || size > DW_PING_MAX_SIZE || dw_addr_ipv4(ip, port, &to) != DW_OK)
		return DW_ERR_INVALID;
	uint64_t *sent_at = (uint64_t *)calloc((size_t)count, sizeof(uint64_t));
	if (!sent_at)
		return DW_ERR_UNKNOWN;
	dw_socket s = dw_udp_open();
	if (!dw_sock_valid(s) || dw_sock_bind_any(s, 0) != DW_OK) {
		dw_sock_close(s);
		free(sent_at);
		return DW_ERR_NETWORK;
	}
	memset(samples_us, 0, (size_t)count * sizeof(uint32_t));

	uint8_t pkt[DW_PING_MAX_SIZE + 1];
	int sent = 0, received = 0;
	bool any_sent = false;
	uint64_t next = dw_time_us();
	uint64_t end = 0;
	while (received < count) {
		uint64_t now = dw_time_us();
		if (sent < count && now >= next) {
			dw_ping_build(pkt, sizeof(pkt), size, (uint32_t)sent);
			sent_at[sent] = dw_time_us();
			if (dw_sock_sendto(s, pkt, size, &to) == (int)size)
				any_sent = true;
			sent++;
			/* cadenza fissa; se si è in ritardo non si recuperano gli invii persi */
			next += (uint64_t)interval_ms * 1000u;
			if (next < now)
				next = now;
			if (sent == count)
				end = now + (uint64_t)timeout_ms * 1000u;
			continue;
		}
		if (sent == count && now >= end)
			break;
		uint64_t wake = sent < count ? next : end;
		int wait = (int)((wake - now + 999) / 1000);
		struct sockaddr_in from;
		int n = dw_sock_recvfrom_timeout(s, pkt, sizeof(pkt), &from, wait);
		uint64_t t1 = dw_time_us();
		if (n < 0)
			break;
		uint32_t seq;
		if (n == 0 || from.sin_addr.s_addr != to.sin_addr.s_addr ||
		    dw_ping_parse(pkt, (size_t)n, &seq) != DW_OK || seq >= (uint32_t)sent || samples_us[seq])
			continue;
		uint64_t rtt = t1 - sent_at[seq];
		samples_us[seq] = rtt == 0 ? 1u : (rtt > UINT32_MAX ? UINT32_MAX : (uint32_t)rtt);
		received++;
	}
	dw_sock_close(s);
	free(sent_at);
	if (!any_sent) {
		DW_LOGE("ping: nessun datagramma inviato (rete assente?)");
		return DW_ERR_NETWORK;
	}
	return received;
}
