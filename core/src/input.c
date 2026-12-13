/* SPDX-License-Identifier: AGPL-3.0-or-later */
#include "dw/input.h"

#include <math.h>
#include <string.h>

#define GYRO_MIN -30.0f
#define GYRO_MAX 30.0f
#define ACCEL_MIN -5.0f
#define ACCEL_MAX 5.0f
#define SQRT1_2 0.70710678118654752f

void dw_controller_idle(dw_controller_state *s)
{
	memset(s, 0, sizeof(*s));
	s->accel[1] = 1.0f; /* gravità */
	s->orient[3] = 1.0f; /* quaternione identità */
	for (int i = 0; i < DW_TOUCH_MAX; i++)
		s->touch[i].id = -1; /* con il solo memset sarebbero due dita in (0,0) */
}

static bool touches_equal(const dw_controller_state *a, const dw_controller_state *b)
{
	for (int i = 0; i < DW_TOUCH_MAX; i++) {
		const dw_touch *p = &a->touch[i], *q = &b->touch[i];
		if (p->id != q->id)
			return false;
		if (p->id >= 0 && (p->x != q->x || p->y != q->y))
			return false; /* la posizione conta solo per un dito appoggiato */
	}
	return true;
}

bool dw_controller_feedback_equal(const dw_controller_state *a, const dw_controller_state *b)
{
	if (a->lx != b->lx || a->ly != b->ly || a->rx != b->rx || a->ry != b->ry)
		return false;
	for (int i = 0; i < 3; i++)
		if (a->gyro[i] != b->gyro[i] || a->accel[i] != b->accel[i])
			return false;
	for (int i = 0; i < 4; i++)
		if (a->orient[i] != b->orient[i])
			return false;
	return true;
}

bool dw_controller_equal(const dw_controller_state *a, const dw_controller_state *b)
{
	return a->buttons == b->buttons && a->l2 == b->l2 && a->r2 == b->r2 && touches_equal(a, b) &&
	       dw_controller_feedback_equal(a, b);
}

void dw_controller_sanitize(dw_controller_state *s)
{
	static const float accel_rest[3] = {0.0f, 1.0f, 0.0f};
	for (int i = 0; i < 3; i++) {
		if (!isfinite(s->gyro[i]))
			s->gyro[i] = 0.0f;
		if (!isfinite(s->accel[i]))
			s->accel[i] = accel_rest[i];
	}
	float n2 = 0.0f;
	bool finite = true;
	for (int i = 0; i < 4; i++) {
		finite = finite && isfinite(s->orient[i]);
		n2 += s->orient[i] * s->orient[i];
	}
	if (!finite || !isfinite(n2) || n2 < 1e-6f) {
		s->orient[0] = s->orient[1] = s->orient[2] = 0.0f;
		s->orient[3] = 1.0f;
	}
	/* dita: id a 7 bit (negativo = nessun dito), coordinate dentro il touchpad
	 * (oltre i 12 bit sporcherebbero l'evento) */
	for (int i = 0; i < DW_TOUCH_MAX; i++) {
		dw_touch *t = &s->touch[i];
		if (t->id < 0) {
			t->id = -1;
			t->x = t->y = 0;
			continue;
		}
		t->id = (int8_t)(t->id & DW_TOUCH_ID_MASK);
		if (t->x > DW_TOUCHPAD_W - 1)
			t->x = DW_TOUCHPAD_W - 1;
		if (t->y > DW_TOUCHPAD_H - 1)
			t->y = DW_TOUCHPAD_H - 1;
	}
}

void dw_touch_tracker_init(dw_touch_tracker *t)
{
	memset(t, 0, sizeof(*t));
}

static uint16_t clamp_u16(uint16_t v, uint16_t max)
{
	return v > max ? max : v;
}

void dw_touch_tracker_update(dw_touch_tracker *t, const dw_touch_contact *c, unsigned n, dw_controller_state *s)
{
	/* id delle dita appoggiate prima di questo aggiornamento: un dito nuovo non
	 * prende mai l'id di uno appena sollevato (la console vedrebbe uno
	 * spostamento invece di sollevamento e nuovo dito) */
	int8_t before[DW_TOUCH_MAX];
	for (int i = 0; i < DW_TOUCH_MAX; i++)
		before[i] = t->slot[i].active ? t->slot[i].id : -1;
	/* dita già appoggiate: si seguono, o si liberano se il contatto è sparito */
	for (int i = 0; i < DW_TOUCH_MAX; i++) {
		if (!t->slot[i].active)
			continue;
		bool found = false;
		for (unsigned k = 0; k < n && !found; k++)
			if (c[k].src == t->slot[i].src) {
				t->slot[i].x = clamp_u16(c[k].x, DW_TOUCHPAD_W - 1);
				t->slot[i].y = clamp_u16(c[k].y, DW_TOUCHPAD_H - 1);
				found = true;
			}
		if (!found)
			t->slot[i].active = false;
	}
	/* contatti nuovi: primo posto libero e identificatore successivo */
	for (unsigned k = 0; k < n; k++) {
		bool known = false;
		for (int i = 0; i < DW_TOUCH_MAX && !known; i++)
			known = t->slot[i].active && t->slot[i].src == c[k].src;
		if (known)
			continue;
		int free_slot = -1;
		for (int i = 0; i < DW_TOUCH_MAX && free_slot < 0; i++)
			if (!t->slot[i].active)
				free_slot = i;
		if (free_slot < 0)
			break; /* terzo dito: ignorato, senza consumare identificatori */
		/* dopo il giro del contatore: mai l'id di un dito appoggiato ora o
		 * prima di questo aggiornamento (al massimo 2 + 2 id da saltare) */
		uint8_t id = t->next_id & DW_TOUCH_ID_MASK;
		for (bool clash = true; clash;) {
			clash = false;
			for (int i = 0; i < DW_TOUCH_MAX; i++)
				if ((t->slot[i].active && t->slot[i].id == (int8_t)id) || before[i] == (int8_t)id)
					clash = true;
			if (clash)
				id = (id + 1) & DW_TOUCH_ID_MASK;
		}
		t->next_id = (id + 1) & DW_TOUCH_ID_MASK;
		t->slot[free_slot].active = true;
		t->slot[free_slot].src = c[k].src;
		t->slot[free_slot].id = (int8_t)id;
		t->slot[free_slot].x = clamp_u16(c[k].x, DW_TOUCHPAD_W - 1);
		t->slot[free_slot].y = clamp_u16(c[k].y, DW_TOUCHPAD_H - 1);
	}
	for (int i = 0; i < DW_TOUCH_MAX; i++) {
		s->touch[i].id = t->slot[i].active ? t->slot[i].id : -1;
		s->touch[i].x = t->slot[i].active ? t->slot[i].x : 0;
		s->touch[i].y = t->slot[i].active ? t->slot[i].y : 0;
	}
}

/* valore in [min, max] -> 0..0xFFFF, come il controller (troncato) */
static uint16_t scale16(float v, float min, float max)
{
	float t = (v - min) / (max - min);
	if (t < 0.0f)
		t = 0.0f;
	if (t > 1.0f)
		t = 1.0f;
	return (uint16_t)(65535.0f * t);
}

/* Quaternione compresso in 32 bit: indice e segno della componente più grande,
 * le altre tre a 9 bit nell'intervallo [-1/sqrt2, 1/sqrt2]. */
static uint32_t compress_quat(const float q[4])
{
	unsigned largest = 0;
	for (unsigned i = 1; i < 4; i++) {
		float a = q[i] < 0 ? -q[i] : q[i];
		float b = q[largest] < 0 ? -q[largest] : q[largest];
		if (a > b)
			largest = i;
	}
	uint32_t r = (q[largest] < 0.0f ? 1u : 0u) | (largest << 1);
	for (unsigned i = 0; i < 3; i++) {
		float v = q[i < largest ? i : i + 1];
		if (v < -SQRT1_2)
			v = -SQRT1_2;
		if (v > SQRT1_2)
			v = SQRT1_2;
		v = (v + SQRT1_2) * (511.0f / (2.0f * SQRT1_2));
		r |= (uint32_t)v << (3 + i * 9);
	}
	return r;
}

static void le16(uint8_t *p, uint16_t v)
{
	p[0] = (uint8_t)v;
	p[1] = (uint8_t)(v >> 8);
}

static void be16(uint8_t *p, int16_t v)
{
	p[0] = (uint8_t)((uint16_t)v >> 8);
	p[1] = (uint8_t)v;
}

void dw_feedback_state_payload(const dw_controller_state *in, uint8_t out[28])
{
	dw_controller_state c = *in;
	dw_controller_sanitize(&c);
	const dw_controller_state *s = &c;
	out[0] = 0xa0;
	for (int i = 0; i < 3; i++)
		le16(out + 1 + 2 * i, scale16(s->gyro[i], GYRO_MIN, GYRO_MAX));
	for (int i = 0; i < 3; i++)
		le16(out + 7 + 2 * i, scale16(s->accel[i], ACCEL_MIN, ACCEL_MAX));
	uint32_t q = compress_quat(s->orient);
	out[0x0d] = (uint8_t)q;
	out[0x0e] = (uint8_t)(q >> 8);
	out[0x0f] = (uint8_t)(q >> 16);
	out[0x10] = (uint8_t)(q >> 24);
	be16(out + 0x11, s->lx);
	be16(out + 0x13, s->ly);
	be16(out + 0x15, s->rx);
	be16(out + 0x17, s->ry);
	out[0x19] = 0x00;
	out[0x1a] = 0x00;
	out[0x1b] = 0x01; /* coda della versione 12 */
}

bool dw_fb_button_event(uint32_t button, bool pressed, dw_fb_event *e)
{
	e->buf[0] = 0x80;
	/* pulsanti con il valore nel terzo byte */
	uint8_t code3 = 0;
	switch (button) {
	case DW_BTN_CROSS: code3 = 0x88; break;
	case DW_BTN_CIRCLE: code3 = 0x89; break;
	case DW_BTN_SQUARE: code3 = 0x8a; break;
	case DW_BTN_TRIANGLE: code3 = 0x8b; break;
	case DW_BTN_LEFT: code3 = 0x82; break;
	case DW_BTN_RIGHT: code3 = 0x83; break;
	case DW_BTN_UP: code3 = 0x80; break;
	case DW_BTN_DOWN: code3 = 0x81; break;
	case DW_BTN_L1: code3 = 0x84; break;
	case DW_BTN_R1: code3 = 0x85; break;
	default: break;
	}
	if (code3) {
		e->buf[1] = code3;
		e->buf[2] = pressed ? 0xff : 0x00;
		e->len = 3;
		return true;
	}
	/* pulsanti con un codice diverso fra pressione e rilascio */
	switch (button) {
	case DW_BTN_L3: e->buf[1] = pressed ? 0xaf : 0x8f; break;
	case DW_BTN_R3: e->buf[1] = pressed ? 0xb0 : 0x90; break;
	case DW_BTN_OPTIONS: e->buf[1] = pressed ? 0xac : 0x8c; break;
	case DW_BTN_SHARE: e->buf[1] = pressed ? 0xad : 0x8d; break;
	case DW_BTN_TOUCHPAD: e->buf[1] = pressed ? 0xb1 : 0x91; break;
	case DW_BTN_PS: e->buf[1] = pressed ? 0xae : 0x8e; break;
	default: return false;
	}
	e->len = 2;
	return true;
}

void dw_fb_trigger_event(bool r2, uint8_t value, dw_fb_event *e)
{
	e->buf[0] = 0x80;
	e->buf[1] = r2 ? 0x87 : 0x86;
	e->buf[2] = value;
	e->len = 3;
}

void dw_fb_touch_event(bool down, uint8_t id, uint16_t x, uint16_t y, dw_fb_event *e)
{
	x = clamp_u16(x, DW_TOUCHPAD_W - 1);
	y = clamp_u16(y, DW_TOUCHPAD_H - 1);
	e->buf[0] = down ? 0xd0 : 0xc0;
	e->buf[1] = id & DW_TOUCH_ID_MASK;
	/* x e y a 12 bit, uno dopo l'altro: x alta, x bassa | y alta, y bassa */
	e->buf[2] = (uint8_t)(x >> 4);
	e->buf[3] = (uint8_t)(((x & 0x0f) << 4) | ((y >> 8) & 0x0f));
	e->buf[4] = (uint8_t)y;
	e->len = 5;
}

void dw_fb_history_init(dw_fb_history *h)
{
	memset(h, 0, sizeof(*h));
}

static void push(dw_fb_history *h, const dw_fb_event *e, dw_fb_packet_cb cb, void *user)
{
	h->begin = (h->begin + DW_FB_HISTORY_SIZE - 1) % DW_FB_HISTORY_SIZE;
	if (h->len < DW_FB_HISTORY_SIZE)
		h->len++;
	h->ev[h->begin] = *e;
	uint16_t seq = h->next_seq++;
	uint8_t payload[DW_FB_HISTORY_MAX_PAYLOAD];
	size_t n = 0;
	for (unsigned i = 0; i < h->len; i++) {
		const dw_fb_event *x = &h->ev[(h->begin + i) % DW_FB_HISTORY_SIZE];
		memcpy(payload + n, x->buf, x->len);
		n += x->len;
	}
	if (cb)
		cb(user, payload, n, seq, (uint8_t)h->len);
	/* nei pacchetti successivi si ripetono solo gli eventi più recenti */
	if (h->len > DW_FB_HISTORY_REPEAT)
		h->len = DW_FB_HISTORY_REPEAT;
}

int dw_fb_history_record(dw_fb_history *h, const dw_controller_state *prev, const dw_controller_state *now,
                         dw_fb_packet_cb cb, void *user)
{
	int count = 0;
	dw_fb_event e;
	for (int pass = 0; pass < 2; pass++) {
		bool pressed = pass == 1; /* prima i rilasci, poi le pressioni */
		if (pressed) {
			/* dita fra rilasci e pressioni, posto per posto: un dito che
			 * cambia (id diverso) si solleva e poi si appoggia il nuovo */
			for (int i = 0; i < DW_TOUCH_MAX; i++) {
				const dw_touch *p = &prev->touch[i], *q = &now->touch[i];
				if (p->id >= 0 && p->id != q->id) {
					dw_fb_touch_event(false, (uint8_t)p->id, p->x, p->y, &e);
					push(h, &e, cb, user);
					count++;
				}
				if (q->id >= 0 && (q->id != p->id || q->x != p->x || q->y != p->y)) {
					dw_fb_touch_event(true, (uint8_t)q->id, q->x, q->y, &e);
					push(h, &e, cb, user);
					count++;
				}
			}
		}
		for (int i = 0; i < DW_BTN_COUNT; i++) {
			uint32_t b = 1u << i;
			bool was = (prev->buttons & b) != 0, is = (now->buttons & b) != 0;
			if (was == is || is != pressed || !dw_fb_button_event(b, is, &e))
				continue;
			push(h, &e, cb, user);
			count++;
		}
	}
	if (prev->l2 != now->l2) {
		dw_fb_trigger_event(false, now->l2, &e);
		push(h, &e, cb, user);
		count++;
	}
	if (prev->r2 != now->r2) {
		dw_fb_trigger_event(true, now->r2, &e);
		push(h, &e, cb, user);
		count++;
	}
	return count;
}
