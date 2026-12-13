/* SPDX-License-Identifier: AGPL-3.0-or-later
 * Popup rapidi: tempi dell'animazione (dw/toast.h). */
#include "dw/toast.h"

static float clamp01(float v)
{
	return v < 0.0f ? 0.0f : v > 1.0f ? 1.0f : v;
}

float dw_ease_out(float x)
{
	x = clamp01(x);
	float u = 1.0f - x;
	return 1.0f - u * u * u;
}

int dw_toast_chars(const char *text)
{
	int n = 0;
	if (!text)
		return 0;
	for (const unsigned char *p = (const unsigned char *)text; *p; p++) {
		if (p[0] == '{' && p[1] && p[1] != '}' && p[2] == '}') { /* simbolo di un tasto */
			n++;
			p += 2;
			continue;
		}
		if ((*p & 0xC0) != 0x80) /* i byte di continuazione UTF-8 non contano */
			n++;
	}
	return n;
}

uint32_t dw_toast_hold_ms(const char *text)
{
	uint32_t ms = 1500u + 55u * (uint32_t)dw_toast_chars(text);
	return ms < DW_TOAST_MIN_MS ? DW_TOAST_MIN_MS : ms > DW_TOAST_MAX_MS ? DW_TOAST_MAX_MS : ms;
}

void dw_toast_at(const dw_toast_anim *a, uint32_t t_ms, dw_toast_frame *f)
{
	float t = (float)t_ms;
	/* entrata a velocità costante dalla visibilità di partenza, uscita negli ultimi OUT_MS */
	float in = clamp01(a->vis0 + t / (float)DW_TOAST_IN_MS);
	float out = t_ms >= a->hold_ms ? 0.0f : clamp01((float)(a->hold_ms - t_ms) / (float)DW_TOAST_OUT_MS);
	float v = in < out ? in : out;
	/* la cubica sulla visibilità: in entrata rallenta all'arrivo, in uscita parte piano */
	f->level = v;
	f->vis = dw_ease_out(v);
	f->done = t_ms >= a->hold_ms;
	if (a->swap) {
		float s = clamp01(t / (float)DW_TOAST_SWAP_MS);
		f->old_a = clamp01(1.0f - 2.0f * s);
		f->new_a = clamp01(2.0f * s - 1.0f);
		f->morph = dw_ease_out(s);
	} else {
		f->old_a = 0.0f;
		f->new_a = 1.0f;
		f->morph = 1.0f;
	}
}
