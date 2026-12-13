/* SPDX-License-Identifier: AGPL-3.0-or-later */
#include "dw/ping.h"
#include "dw/stats.h"
#include "dwtest.h"

TEST(test_stats)
{
	dw_stats st;
	uint32_t work[100];

	static const uint32_t five[] = {5, 1, 4, 2, 3};
	dw_stats_compute(five, 5, false, work, &st);
	CHECK(st.total == 5 && st.count == 5);
	CHECK(st.min == 1 && st.max == 5 && st.mean == 3);
	CHECK(st.median == 3); /* nearest-rank: indice ceil(2.5) - 1 = 2 */
	CHECK(st.p95 == 5 && st.p99 == 5);
	CHECK(st.stddev == 1); /* varianza 2 -> radice intera 1 */
	CHECK(five[0] == 5);   /* i campioni non vengono toccati */

	/* 0 = campione perso */
	static const uint32_t lost[] = {0, 10, 0, 20};
	dw_stats_compute(lost, 4, true, work, &st);
	CHECK(st.total == 4 && st.count == 2);
	CHECK(st.min == 10 && st.max == 20 && st.mean == 15);
	CHECK(st.median == 10 && st.p95 == 20);
	CHECK(st.stddev == 5);
	dw_stats_compute(lost, 4, false, work, &st);
	CHECK(st.count == 4 && st.min == 0);

	static const uint32_t none[] = {0, 0, 0};
	dw_stats_compute(none, 3, true, work, &st);
	CHECK(st.total == 3 && st.count == 0 && st.max == 0 && st.p99 == 0);
	dw_stats_compute(none, 0, true, work, &st);
	CHECK(st.total == 0 && st.count == 0);

	/* 1..100 in ordine inverso, ordinamento sul posto (work == samples) */
	uint32_t seq[100];
	for (int i = 0; i < 100; i++)
		seq[i] = (uint32_t)(100 - i);
	dw_stats_compute(seq, 100, true, seq, &st);
	CHECK(st.count == 100 && st.min == 1 && st.max == 100);
	CHECK(st.median == 50 && st.p95 == 95 && st.p99 == 99);
	CHECK(st.mean == 50); /* 5050 / 100, troncato */
	CHECK(st.stddev == 28); /* sqrt(833) = 28.86, sulla media troncata */

	/* valori grandi: niente overflow nel quadrato */
	static const uint32_t big[] = {0xFFFFFFF0u, 0x00000010u};
	dw_stats_compute(big, 2, false, work, &st);
	CHECK(st.min == 0x10 && st.max == 0xFFFFFFF0u && st.mean == 0x80000000u);
	CHECK(st.stddev == 0x7FFFFFF0u);
}

TEST(test_ping)
{
	uint8_t buf[DW_PING_MAX_SIZE + 8];
	uint32_t seq = 0;
	CHECK(dw_ping_build(buf, sizeof(buf), 64, 0x01020304u) == 64);
	CHECK(memcmp(buf, "DWPG\x01\x02\x03\x04", 8) == 0);
	CHECK(dw_ping_parse(buf, 64, &seq) == DW_OK && seq == 0x01020304u);
	CHECK(dw_ping_build(buf, sizeof(buf), DW_PING_MAX_SIZE, 7) == DW_PING_MAX_SIZE);
	CHECK(dw_ping_parse(buf, DW_PING_MAX_SIZE, &seq) == DW_OK && seq == 7);
	CHECK(dw_ping_build(buf, sizeof(buf), DW_PING_MIN_SIZE - 1, 1) == 0);
	CHECK(dw_ping_build(buf, sizeof(buf), DW_PING_MAX_SIZE + 1, 1) == 0);
	CHECK(dw_ping_build(buf, 32, 64, 1) == 0); /* cap insufficiente */
	CHECK(dw_ping_parse(buf, DW_PING_MIN_SIZE - 1, &seq) == DW_ERR_PARSE);
	buf[0] = 'X';
	CHECK(dw_ping_parse(buf, 64, &seq) == DW_ERR_PARSE);
	CHECK(dw_ping_run("not-an-ip", 9961, 1, 0, 64, 100, &seq) == DW_ERR_INVALID);
	CHECK(dw_ping_run("127.0.0.1", 9961, 1, 0, 4, 100, &seq) == DW_ERR_INVALID);
}
