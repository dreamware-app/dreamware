/* SPDX-License-Identifier: AGPL-3.0-or-later */
#include "dw/atlas.h"

#include <string.h>

void dw_atlas_init(dw_atlas *a, int w, int h)
{
	if (!a)
		return;
	memset(a, 0, sizeof(*a));
	a->w = (uint16_t)(w < 1 ? 1 : w > 65535 ? 65535 : w);
	a->h = (uint16_t)(h < 1 ? 1 : h > 65535 ? 65535 : h);
}

bool dw_atlas_place(dw_atlas *a, int w, int h, int pad, int *x, int *y)
{
	if (!a || !x || !y || w <= 0 || h <= 0 || pad < 0)
		return false;
	int ww = w + pad, hh = h + pad;
	if (ww > a->w || hh > a->h)
		return false;
	/* il ripiano più basso che basta: poco spreco in altezza */
	int best = -1;
	for (int i = 0; i < a->n; i++) {
		const dw_atlas_shelf *s = &a->shelf[i];
		if (s->h < hh || s->h > hh + hh / 2 || a->w - s->used < ww)
			continue;
		if (best < 0 || s->h < a->shelf[best].h)
			best = i;
	}
	if (best < 0) {
		/* ripiano nuovo, alto un multiplo di 4: lo riusano i glifi di altezza simile */
		int sh = (hh + 3) & ~3;
		if (a->bottom + sh > a->h)
			sh = hh;
		if (a->n >= DW_ATLAS_SHELVES || a->bottom + sh > a->h)
			return false;
		best = a->n++;
		a->shelf[best].y = a->bottom;
		a->shelf[best].h = (uint16_t)sh;
		a->shelf[best].used = 0;
		a->bottom = (uint16_t)(a->bottom + sh);
	}
	dw_atlas_shelf *s = &a->shelf[best];
	*x = s->used;
	*y = s->y;
	s->used = (uint16_t)(s->used + ww);
	return true;
}
