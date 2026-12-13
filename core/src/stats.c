/* SPDX-License-Identifier: AGPL-3.0-or-later */
#include "dw/stats.h"

#include <stdlib.h>
#include <string.h>

static int cmp_u32(const void *a, const void *b)
{
	uint32_t x = *(const uint32_t *)a, y = *(const uint32_t *)b;
	return x < y ? -1 : (x > y ? 1 : 0);
}

static uint32_t isqrt64(uint64_t v)
{
	uint64_t r = 0, bit = 1ull << 62;
	while (bit > v)
		bit >>= 2;
	while (bit) {
		if (v >= r + bit) {
			v -= r + bit;
			r = (r >> 1) + bit;
		} else {
			r >>= 1;
		}
		bit >>= 2;
	}
	return (uint32_t)r;
}

/* nearest-rank: indice ceil(p * n / 100) - 1, con p in [1, 100] */
static uint32_t rank(const uint32_t *sorted, int n, int p)
{
	int idx = (int)(((int64_t)p * n + 99) / 100) - 1;
	if (idx < 0)
		idx = 0;
	if (idx >= n)
		idx = n - 1;
	return sorted[idx];
}

void dw_stats_compute(const uint32_t *samples, int n, bool skip_zero, uint32_t *work, dw_stats *out)
{
	memset(out, 0, sizeof(*out));
	if (n <= 0)
		return;
	out->total = n;
	int m = 0;
	for (int i = 0; i < n; i++) {
		uint32_t v = samples[i];
		if (skip_zero && v == 0)
			continue;
		work[m++] = v; /* sicuro anche se work == samples: m <= i */
	}
	out->count = m;
	if (m == 0)
		return;
	qsort(work, (size_t)m, sizeof(uint32_t), cmp_u32);
	uint64_t sum = 0;
	for (int i = 0; i < m; i++)
		sum += work[i];
	uint64_t mean = sum / (uint64_t)m;
	uint64_t var = 0;
	for (int i = 0; i < m; i++) {
		/* |d| < 2^32, quindi il quadrato sta in 64 bit senza segno */
		uint64_t d = work[i] >= mean ? work[i] - mean : mean - work[i];
		var += d * d;
	}
	out->min = work[0];
	out->max = work[m - 1];
	out->mean = (uint32_t)mean;
	out->median = rank(work, m, 50);
	out->p95 = rank(work, m, 95);
	out->p99 = rank(work, m, 99);
	out->stddev = isqrt64(var / (uint64_t)m);
}
