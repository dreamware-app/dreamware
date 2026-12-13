/* SPDX-License-Identifier: AGPL-3.0-or-later */
#include "gfx.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

/* alpha 0..255 -> 0..256 (255 diventa opaco pieno) */
static inline uint32_t a256(unsigned a)
{
	return a + (a >> 7);
}

/* c sopra d con alpha 0..256; i canali R e B (e G) si elaborano a coppie */
static inline uint32_t blend(uint32_t d, uint32_t c, uint32_t a)
{
	uint32_t ia = 256 - a;
	uint32_t rb = (((c & 0x00ff00ffu) * a + (d & 0x00ff00ffu) * ia) >> 8) & 0x00ff00ffu;
	uint32_t g = (((c & 0x0000ff00u) * a + (d & 0x0000ff00u) * ia) >> 8) & 0x0000ff00u;
	return 0xff000000u | rb | g;
}

/* Ritaglio di un rettangolo sulla superficie; ox/oy: quanto si è tagliato a
 * sinistra e in alto (per spostarsi nella sorgente). */
static bool clip(const gfx_surface *s, int *x, int *y, int *w, int *h, int *ox, int *oy)
{
	*ox = *oy = 0;
	if (*x < 0) {
		*ox = -*x;
		*w += *x;
		*x = 0;
	}
	if (*y < s->y0) {
		*oy = s->y0 - *y;
		*h -= *oy;
		*y = s->y0;
	}
	if (*x + *w > s->w)
		*w = s->w - *x;
	if (*y + *h > s->h)
		*h = s->h - *y;
	return *w > 0 && *h > 0;
}

void gfx_fill(gfx_surface *s, int x, int y, int w, int h, uint32_t color)
{
	int ox, oy;
	if (!clip(s, &x, &y, &w, &h, &ox, &oy))
		return;
	for (int j = 0; j < h; j++) {
		uint32_t *row = s->px + (size_t)(y + j) * s->stride + x;
		for (int i = 0; i < w; i++)
			row[i] = color;
	}
}

void gfx_fill_blend(gfx_surface *s, int x, int y, int w, int h, uint32_t color, unsigned alpha)
{
	int ox, oy;
	if (alpha == 0 || !clip(s, &x, &y, &w, &h, &ox, &oy))
		return;
	uint32_t a = a256(alpha), ia = 256 - a;
	uint32_t crb = (color & 0x00ff00ffu) * a, cg = (color & 0x0000ff00u) * a;
	for (int j = 0; j < h; j++) {
		uint32_t *row = s->px + (size_t)(y + j) * s->stride + x;
		for (int i = 0; i < w; i++) {
			uint32_t d = row[i];
			uint32_t rb = ((crb + (d & 0x00ff00ffu) * ia) >> 8) & 0x00ff00ffu;
			uint32_t g = ((cg + (d & 0x0000ff00u) * ia) >> 8) & 0x0000ff00u;
			row[i] = 0xff000000u | rb | g;
		}
	}
}

void gfx_vgradient(gfx_surface *s, int x, int y, int w, int h, uint32_t top, uint32_t bottom)
{
	static const uint8_t bayer[4][4] = {{0, 8, 2, 10}, {12, 4, 14, 6}, {3, 11, 1, 9}, {15, 7, 13, 5}};
	int x0 = x, y0 = y, h0 = h, ox, oy;
	if (!clip(s, &x, &y, &w, &h, &ox, &oy))
		return;
	int tr = top & 0xff, tg = (top >> 8) & 0xff, tb = (top >> 16) & 0xff;
	int br = bottom & 0xff, bg = (bottom >> 8) & 0xff, bb = (bottom >> 16) & 0xff;
	int span = h0 > 1 ? h0 - 1 : 1;
	for (int j = 0; j < h; j++) {
		int k = y + j - y0; /* riga nella sfumatura intera */
		/* canali in 8.8 virgola fissa */
		int r16 = tr * 256 + (br - tr) * 256 * k / span;
		int g16 = tg * 256 + (bg - tg) * 256 * k / span;
		int b16 = tb * 256 + (bb - tb) * 256 * k / span;
		uint32_t *row = s->px + (size_t)(y + j) * s->stride + x;
		const uint8_t *bt = bayer[(y + j) & 3];
		for (int i = 0; i < w; i++) {
			int t = bt[(x + i - x0) & 3] * 16 + 8; /* soglia del dithering */
			int r = (r16 + t) >> 8, g = (g16 + t) >> 8, b = (b16 + t) >> 8;
			if (r > 255)
				r = 255;
			if (g > 255)
				g = 255;
			if (b > 255)
				b = 255;
			row[i] = GFX_RGB(r, g, b);
		}
	}
}

void gfx_mask_blend(gfx_surface *s, int x, int y, const gfx_mask *m, uint32_t color, unsigned alpha)
{
	int w = m->w, h = m->h, ox, oy;
	if (alpha == 0 || !clip(s, &x, &y, &w, &h, &ox, &oy))
		return;
	uint32_t al = a256(alpha);
	for (int j = 0; j < h; j++) {
		uint32_t *row = s->px + (size_t)(y + j) * s->stride + x;
		const uint8_t *mr = m->a + (size_t)(j + oy) * m->stride + ox;
		for (int i = 0; i < w; i++) {
			uint32_t cov = mr[i];
			if (!cov)
				continue;
			uint32_t a = (cov * al + 128) >> 8;
			a = a256(a);
			row[i] = a >= 256 ? color : blend(row[i], color, a);
		}
	}
}

void gfx_mask_blend_scaled(gfx_surface *s, int x, int y, int w, int h, const gfx_mask *m, uint32_t color,
                           unsigned alpha)
{
	if (w <= 0 || h <= 0)
		return;
	if (w == m->w && h == m->h) {
		gfx_mask_blend(s, x, y, m, color, alpha);
		return;
	}
	int x0 = x, y0 = y, cw = w, ch = h, ox, oy;
	if (alpha == 0 || !clip(s, &x, &y, &cw, &ch, &ox, &oy))
		return;
	uint32_t al = a256(alpha);
	/* passo nella sorgente in 16.16, centri dei pixel allineati */
	int32_t sx_step = (int32_t)(((int64_t)m->w << 16) / w), sy_step = (int32_t)(((int64_t)m->h << 16) / h);
	for (int j = 0; j < ch; j++) {
		int dy = y + j - y0;
		int32_t sy = (int32_t)(((int64_t)dy * sy_step) + (sy_step >> 1) - 32768);
		if (sy < 0)
			sy = 0;
		int iy = sy >> 16, fy = (sy >> 8) & 0xff;
		int iy1 = iy + 1 < m->h ? iy + 1 : iy;
		const uint8_t *r0 = m->a + (size_t)iy * m->stride, *r1 = m->a + (size_t)iy1 * m->stride;
		uint32_t *row = s->px + (size_t)(y + j) * s->stride + x;
		for (int i = 0; i < cw; i++) {
			int dx = x + i - x0;
			int32_t sx = (int32_t)(((int64_t)dx * sx_step) + (sx_step >> 1) - 32768);
			if (sx < 0)
				sx = 0;
			int ix = sx >> 16, fx = (sx >> 8) & 0xff;
			int ix1 = ix + 1 < m->w ? ix + 1 : ix;
			uint32_t top = r0[ix] * (256 - fx) + r0[ix1] * fx;
			uint32_t bot = r1[ix] * (256 - fx) + r1[ix1] * fx;
			uint32_t cov = (top * (256 - fy) + bot * fy) >> 16;
			if (!cov)
				continue;
			uint32_t a = a256((cov * al + 128) >> 8);
			row[i] = a >= 256 ? color : blend(row[i], color, a);
		}
	}
}

void gfx_mask_add(gfx_surface *s, int x, int y, const gfx_mask *m, uint32_t color, unsigned alpha)
{
	int w = m->w, h = m->h, ox, oy;
	if (alpha == 0 || !clip(s, &x, &y, &w, &h, &ox, &oy))
		return;
	uint32_t al = a256(alpha);
	uint32_t crb = color & 0x00ff00ffu, cg = color & 0x0000ff00u;
	for (int j = 0; j < h; j++) {
		uint32_t *row = s->px + (size_t)(y + j) * s->stride + x;
		const uint8_t *mr = m->a + (size_t)(j + oy) * m->stride + ox;
		for (int i = 0; i < w; i++) {
			uint32_t k = (mr[i] * al) >> 8; /* 0..255 */
			if (!k)
				continue;
			uint32_t d = row[i];
			uint32_t rb = (d & 0x00ff00ffu) + (((crb * k) >> 8) & 0x00ff00ffu);
			uint32_t g = (d & 0x0000ff00u) + (((cg * k) >> 8) & 0x0000ff00u);
			/* saturazione: un riporto nel bit 8 (R) o 24 (B) diventa 0xff */
			uint32_t c = rb & 0x01000100u;
			rb = (rb | (c - (c >> 8))) & 0x00ff00ffu;
			if (g & 0x00010000u)
				g = 0x0000ff00u;
			row[i] = 0xff000000u | rb | g;
		}
	}
}

void gfx_round_rect(gfx_surface *s, int x, int y, int w, int h, int r, uint32_t color, unsigned alpha)
{
	if (w <= 0 || h <= 0 || alpha == 0)
		return;
	if (r * 2 > w)
		r = w / 2;
	if (r * 2 > h)
		r = h / 2;
	/* fascia centrale piena */
	gfx_fill_blend(s, x, y + r, w, h - 2 * r, color, alpha);
	/* righe degli angoli: tratto centrale pieno, angoli con copertura */
	for (int j = 0; j < r; j++) {
		float dy = (float)r - (float)j - 0.5f; /* distanza dal centro dell'angolo */
		for (int side = 0; side < 2; side++) {
			int yy = side ? y + h - 1 - j : y + j;
			if (yy < s->y0 || yy >= s->h)
				continue;
			gfx_fill_blend(s, x + r, yy, w - 2 * r, 1, color, alpha);
			uint32_t *row = s->px + (size_t)yy * s->stride;
			for (int i = 0; i < r; i++) {
				float dx = (float)r - (float)i - 0.5f;
				float cov = (float)r - sqrtf(dx * dx + dy * dy) + 0.5f;
				if (cov <= 0.0f)
					continue;
				if (cov > 1.0f)
					cov = 1.0f;
				uint32_t a = a256((unsigned)(cov * (float)alpha));
				int xl = x + i, xr = x + w - 1 - i;
				if (xl >= 0 && xl < s->w)
					row[xl] = blend(row[xl], color, a);
				if (xr >= 0 && xr < s->w && xr != xl)
					row[xr] = blend(row[xr], color, a);
			}
		}
	}
}

/* (3a + b) / 4 per canale */
static inline uint32_t mix31(uint32_t a, uint32_t b)
{
	uint32_t rb = (((a & 0x00ff00ffu) * 3 + (b & 0x00ff00ffu)) >> 2) & 0x00ff00ffu;
	uint32_t g = (((a & 0x0000ff00u) * 3 + (b & 0x0000ff00u)) >> 2) & 0x0000ff00u;
	return 0xff000000u | rb | g;
}

static void hrow2x(uint32_t *out, const uint32_t *in, int w)
{
	for (int i = 0; i < w; i++) {
		uint32_t c = in[i];
		out[2 * i] = mix31(c, in[i > 0 ? i - 1 : 0]);
		out[2 * i + 1] = mix31(c, in[i + 1 < w ? i + 1 : w - 1]);
	}
}

void gfx_upscale2x(gfx_surface *dst, const gfx_surface *src)
{
	static uint32_t rows[3][2048];
	int w = src->w, h = src->h;
	if (w * 2 > 2048 || dst->w < 2 * w || dst->h < 2 * h)
		return;
	uint32_t *prev = rows[0], *cur = rows[1], *next = rows[2];
	hrow2x(cur, src->px, w);
	memcpy(prev, cur, (size_t)w * 2 * sizeof(uint32_t));
	for (int j = 0; j < h; j++) {
		if (j + 1 < h)
			hrow2x(next, src->px + (size_t)(j + 1) * src->stride, w);
		else
			memcpy(next, cur, (size_t)w * 2 * sizeof(uint32_t));
		uint32_t *d0 = dst->px + (size_t)(2 * j) * dst->stride, *d1 = d0 + dst->stride;
		for (int i = 0; i < 2 * w; i++) {
			d0[i] = mix31(cur[i], prev[i]);
			d1[i] = mix31(cur[i], next[i]);
		}
		uint32_t *t = prev;
		prev = cur;
		cur = next;
		next = t;
	}
}

void gfx_copy(gfx_surface *dst, const gfx_surface *src)
{
	if (dst->stride == src->stride && dst->w == src->w) {
		memcpy(dst->px, src->px, (size_t)src->stride * src->h * sizeof(uint32_t));
		return;
	}
	int w = src->w < dst->w ? src->w : dst->w, h = src->h < dst->h ? src->h : dst->h;
	for (int j = 0; j < h; j++)
		memcpy(dst->px + (size_t)j * dst->stride, src->px + (size_t)j * src->stride, (size_t)w * sizeof(uint32_t));
}

bool gfx_mask_alloc(gfx_mask *m, int w, int h)
{
	m->a = (uint8_t *)calloc((size_t)w * h, 1);
	m->w = w;
	m->h = h;
	m->stride = w;
	return m->a != NULL;
}

void gfx_mask_free(gfx_mask *m)
{
	free(m->a);
	m->a = NULL;
}

void gfx_mask_radial(gfx_mask *m)
{
	float cx = (float)m->w * 0.5f, cy = (float)m->h * 0.5f, r = cx < cy ? cx : cy;
	for (int j = 0; j < m->h; j++)
		for (int i = 0; i < m->w; i++) {
			float dx = ((float)i + 0.5f - cx) / r, dy = ((float)j + 0.5f - cy) / r;
			float d = sqrtf(dx * dx + dy * dy);
			float v = d >= 1.0f ? 0.0f : (1.0f - d) * (1.0f - d);
			m->a[(size_t)j * m->stride + i] = (uint8_t)(v * 255.0f + 0.5f);
		}
}

/* ------------------------------------------------------------ versioni NEON */

#include <arm_neon.h>

void gfx_copy_neon(void *dst, const void *src, size_t bytes)
{
	uint8_t *d = (uint8_t *)dst;
	const uint8_t *s = (const uint8_t *)src;
	size_t n = bytes & ~(size_t)63;
	for (size_t i = 0; i < n; i += 64) {
		__builtin_prefetch(s + i + 256);
		uint8x16_t a = vld1q_u8(s + i), b = vld1q_u8(s + i + 16), c = vld1q_u8(s + i + 32), e = vld1q_u8(s + i + 48);
		vst1q_u8(d + i, a);
		vst1q_u8(d + i + 16, b);
		vst1q_u8(d + i + 32, c);
		vst1q_u8(d + i + 48, e);
	}
	if (bytes > n)
		memcpy(d + n, s + n, bytes - n);
}

/* (3a + b) / 4 per byte, con arrotondamento: media di a e della media di a e b */
static inline uint8x16_t mix31_v(uint8x16_t a, uint8x16_t b)
{
	return vrhaddq_u8(a, vrhaddq_u8(a, b));
}

static void hrow2x_neon(uint32_t *out, const uint32_t *in, int w)
{
	/* bordi in scalare, il centro 4 pixel alla volta */
	out[0] = mix31(in[0], in[0]);
	out[1] = mix31(in[0], in[1]);
	int i = 1;
	for (; i + 4 < w; i += 4) {
		uint8x16_t c = vld1q_u8((const uint8_t *)(in + i));
		uint8x16_t l = vld1q_u8((const uint8_t *)(in + i - 1));
		uint8x16_t r = vld1q_u8((const uint8_t *)(in + i + 1));
		uint32x4_t e = vreinterpretq_u32_u8(mix31_v(c, l)), o = vreinterpretq_u32_u8(mix31_v(c, r));
		uint32x4x2_t z = vzipq_u32(e, o);
		vst1q_u32(out + 2 * i, z.val[0]);
		vst1q_u32(out + 2 * i + 4, z.val[1]);
	}
	for (; i < w; i++) {
		out[2 * i] = mix31(in[i], in[i - 1]);
		out[2 * i + 1] = mix31(in[i], in[i + 1 < w ? i + 1 : w - 1]);
	}
}

void gfx_upscale2x_neon(gfx_surface *dst, const gfx_surface *src)
{
	static uint32_t rows[3][2048] __attribute__((aligned(16)));
	int w = src->w, h = src->h;
	if (w * 2 > 2048 || dst->w < 2 * w || dst->h < 2 * h || (w & 1))
		return;
	uint32_t *prev = rows[0], *cur = rows[1], *next = rows[2];
	hrow2x_neon(cur, src->px, w);
	memcpy(prev, cur, (size_t)w * 2 * sizeof(uint32_t));
	for (int j = 0; j < h; j++) {
		if (j + 1 < h)
			hrow2x_neon(next, src->px + (size_t)(j + 1) * src->stride, w);
		else
			memcpy(next, cur, (size_t)w * 2 * sizeof(uint32_t));
		uint8_t *d0 = (uint8_t *)(dst->px + (size_t)(2 * j) * dst->stride);
		uint8_t *d1 = (uint8_t *)(dst->px + (size_t)(2 * j + 1) * dst->stride);
		const uint8_t *pc = (const uint8_t *)cur, *pp = (const uint8_t *)prev, *pn = (const uint8_t *)next;
		int bytes = 2 * w * 4;
		for (int k = 0; k < bytes; k += 16) {
			uint8x16_t c = vld1q_u8(pc + k);
			vst1q_u8(d0 + k, mix31_v(c, vld1q_u8(pp + k)));
			vst1q_u8(d1 + k, mix31_v(c, vld1q_u8(pn + k)));
		}
		uint32_t *t = prev;
		prev = cur;
		cur = next;
		next = t;
	}
}

void gfx_mask_add_neon(gfx_surface *s, int x, int y, const gfx_mask *m, uint32_t color)
{
	int w = m->w, h = m->h, ox, oy;
	if (!clip(s, &x, &y, &w, &h, &ox, &oy))
		return;
	uint8x8_t cr = vdup_n_u8(color & 0xff), cg = vdup_n_u8((color >> 8) & 0xff), cb = vdup_n_u8((color >> 16) & 0xff);
	for (int j = 0; j < h; j++) {
		uint8_t *row = (uint8_t *)(s->px + (size_t)(y + j) * s->stride + x);
		const uint8_t *mr = m->a + (size_t)(j + oy) * m->stride + ox;
		int i = 0;
		for (; i + 8 <= w; i += 8) {
			uint8x8_t k = vld1_u8(mr + i);
			uint8x8x4_t p = vld4_u8(row + 4 * i); /* canali separati: R, G, B, A */
			p.val[0] = vqadd_u8(p.val[0], vshrn_n_u16(vmull_u8(k, cr), 8));
			p.val[1] = vqadd_u8(p.val[1], vshrn_n_u16(vmull_u8(k, cg), 8));
			p.val[2] = vqadd_u8(p.val[2], vshrn_n_u16(vmull_u8(k, cb), 8));
			vst4_u8(row + 4 * i, p);
		}
		for (; i < w; i++) {
			uint32_t kk = mr[i];
			uint8_t *px = row + 4 * i;
			for (int c = 0; c < 3; c++) {
				uint32_t ch = c == 0 ? (color & 0xff) : c == 1 ? ((color >> 8) & 0xff) : ((color >> 16) & 0xff);
				uint32_t v = px[c] + ((kk * ch) >> 8);
				px[c] = (uint8_t)(v > 255 ? 255 : v);
			}
		}
	}
}

void gfx_vgradient_fast(gfx_surface *s, int y0, int h0, uint32_t top, uint32_t bottom)
{
	/* tutta la larghezza: per riga 4 pixel con il dithering, ripetuti */
	static const uint8_t bayer[4][4] = {{0, 8, 2, 10}, {12, 4, 14, 6}, {3, 11, 1, 9}, {15, 7, 13, 5}};
	int tr = top & 0xff, tg = (top >> 8) & 0xff, tb = (top >> 16) & 0xff;
	int br = bottom & 0xff, bg = (bottom >> 8) & 0xff, bb = (bottom >> 16) & 0xff;
	int span = h0 > 1 ? h0 - 1 : 1;
	for (int k = 0; k < h0; k++) {
		int y = y0 + k;
		if (y < s->y0 || y >= s->h)
			continue;
		int r16 = tr * 256 + (br - tr) * 256 * k / span;
		int g16 = tg * 256 + (bg - tg) * 256 * k / span;
		int b16 = tb * 256 + (bb - tb) * 256 * k / span;
		uint32_t pat[4] __attribute__((aligned(16)));
		for (int i = 0; i < 4; i++) {
			int t = bayer[y & 3][i] * 16 + 8;
			int r = (r16 + t) >> 8, g = (g16 + t) >> 8, b = (b16 + t) >> 8;
			pat[i] = GFX_RGB(r > 255 ? 255 : r, g > 255 ? 255 : g, b > 255 ? 255 : b);
		}
		uint32x4_t v = vld1q_u32(pat);
		uint32_t *row = s->px + (size_t)y * s->stride;
		int i = 0;
		for (; i + 4 <= s->w; i += 4)
			vst1q_u32(row + i, v);
		for (; i < s->w; i++)
			row[i] = pat[i & 3];
	}
}

void gfx_upscale2x_strip_neon(uint32_t *dst, int dst_stride, const gfx_surface *half, int y_out0, int rows)
{
	static uint32_t hb[3][2048] __attribute__((aligned(16)));
	int w = half->w, h = half->h;
	if (w * 2 > 2048 || (w & 1) || rows <= 0)
		return;
	/* righe della sorgente coinvolte: da (y_out0 / 2) - 1 a ((y_out0 + rows - 1) / 2) + 1 */
	int j_first = (y_out0 >> 1) - 1, j_last = ((y_out0 + rows - 1) >> 1) + 1;
	int have = -1000; /* indice di sorgente in hb[1] (riga corrente) */
	uint32_t *prev = hb[0], *cur = hb[1], *next = hb[2];
	(void)j_last;
	for (int r = 0; r < rows; r++) {
		int y = y_out0 + r, j = y >> 1;
		if (have != j) {
			if (have == j - 1) { /* si scorre di una riga */
				uint32_t *t = prev;
				prev = cur;
				cur = next;
				next = t;
				int jn = j + 1 < h ? j + 1 : h - 1;
				hrow2x_neon(next, half->px + (size_t)jn * half->stride, w);
			} else { /* prima volta: tre righe */
				int jp = j - 1 >= 0 ? j - 1 : 0, jn = j + 1 < h ? j + 1 : h - 1;
				hrow2x_neon(prev, half->px + (size_t)jp * half->stride, w);
				hrow2x_neon(cur, half->px + (size_t)j * half->stride, w);
				hrow2x_neon(next, half->px + (size_t)jn * half->stride, w);
			}
			have = j;
		}
		const uint8_t *pc = (const uint8_t *)cur, *po = (const uint8_t *)((y & 1) ? next : prev);
		uint8_t *d = (uint8_t *)(dst + (size_t)r * dst_stride);
		int bytes = 2 * w * 4;
		for (int k = 0; k < bytes; k += 16)
			vst1q_u8(d + k, mix31_v(vld1q_u8(pc + k), vld1q_u8(po + k)));
	}
	(void)j_first;
}

void gfx_mask_add_alpha_neon(gfx_surface *s, int x, int y, const gfx_mask *m, uint32_t color, unsigned alpha)
{
	int w = m->w, h = m->h, ox, oy;
	if (alpha == 0 || !clip(s, &x, &y, &w, &h, &ox, &oy))
		return;
	/* colore già moltiplicato per l'intensità */
	uint32_t al = a256(alpha);
	uint8x8_t cr = vdup_n_u8((uint8_t)(((color & 0xff) * al) >> 8));
	uint8x8_t cg = vdup_n_u8((uint8_t)((((color >> 8) & 0xff) * al) >> 8));
	uint8x8_t cb = vdup_n_u8((uint8_t)((((color >> 16) & 0xff) * al) >> 8));
	for (int j = 0; j < h; j++) {
		uint8_t *row = (uint8_t *)(s->px + (size_t)(y + j) * s->stride + x);
		const uint8_t *mr = m->a + (size_t)(j + oy) * m->stride + ox;
		int i = 0;
		for (; i + 8 <= w; i += 8) {
			uint8x8_t k = vld1_u8(mr + i);
			uint8x8x4_t p = vld4_u8(row + 4 * i);
			p.val[0] = vqadd_u8(p.val[0], vshrn_n_u16(vmull_u8(k, cr), 8));
			p.val[1] = vqadd_u8(p.val[1], vshrn_n_u16(vmull_u8(k, cg), 8));
			p.val[2] = vqadd_u8(p.val[2], vshrn_n_u16(vmull_u8(k, cb), 8));
			vst4_u8(row + 4 * i, p);
		}
	}
}
