/* SPDX-License-Identifier: AGPL-3.0-or-later */
#include "dw/gkcrypt.h"
#include "dw/net.h"
#include "dw/takion.h"
#include "dw/input.h"
#include "dw/stream.h"
#include "dwtest.h"
#include "vectors_chiaki.h"

#include <math.h>

typedef struct {
	int n;
	uint16_t seq[32];
	uint8_t count[32];
	uint8_t payload[32][80];
	size_t len[32];
} hist_sink;

static void on_packet(void *user, const uint8_t *payload, size_t len, uint16_t seq, uint8_t count)
{
	hist_sink *h = (hist_sink *)user;
	if (h->n >= 32)
		return;
	h->seq[h->n] = seq;
	h->count[h->n] = count;
	memcpy(h->payload[h->n], payload, len);
	h->len[h->n] = len;
	h->n++;
}

TEST(test_input_state)
{
	dw_controller_state s;
	dw_controller_idle(&s);
	uint8_t p[28];
	dw_feedback_state_payload(&s, p);
	/* stato a riposo della specifica (gravità su Y, quaternione identità) */
	static const uint8_t idle[28] = {0xa0, 0xff, 0x7f, 0xff, 0x7f, 0xff, 0x7f, 0xff, 0x7f, 0x99,
	                                 0x99, 0xff, 0x7f, 0xfe, 0xf7, 0xef, 0x1f, 0x00, 0x00, 0x00,
	                                 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01};
	CHECK(memcmp(p, idle, 28) == 0);
	/* stick in big endian con segno */
	s.lx = 0x1234;
	s.ly = -1;
	s.rx = -32768;
	s.ry = 32767;
	dw_feedback_state_payload(&s, p);
	CHECK(p[0x11] == 0x12 && p[0x12] == 0x34 && p[0x13] == 0xff && p[0x14] == 0xff);
	CHECK(p[0x15] == 0x80 && p[0x16] == 0x00 && p[0x17] == 0x7f && p[0x18] == 0xff);
	dw_controller_state t;
	dw_controller_idle(&t);
	CHECK(!dw_controller_equal(&s, &t));
	t = s;
	CHECK(dw_controller_equal(&s, &t));

	/* codici degli eventi */
	dw_fb_event e;
	CHECK(dw_fb_button_event(DW_BTN_CROSS, true, &e) && e.len == 3 && memcmp(e.buf, "\x80\x88\xff", 3) == 0);
	CHECK(dw_fb_button_event(DW_BTN_CROSS, false, &e) && e.len == 3 && memcmp(e.buf, "\x80\x88\x00", 3) == 0);
	CHECK(dw_fb_button_event(DW_BTN_UP, true, &e) && memcmp(e.buf, "\x80\x80\xff", 3) == 0);
	CHECK(dw_fb_button_event(DW_BTN_PS, true, &e) && e.len == 2 && memcmp(e.buf, "\x80\xae", 2) == 0);
	CHECK(dw_fb_button_event(DW_BTN_PS, false, &e) && e.len == 2 && memcmp(e.buf, "\x80\x8e", 2) == 0);
	CHECK(dw_fb_button_event(DW_BTN_OPTIONS, true, &e) && e.buf[1] == 0xac);
	CHECK(!dw_fb_button_event(1u << 20, true, &e));
	dw_fb_trigger_event(true, 0x7f, &e);
	CHECK(e.len == 3 && memcmp(e.buf, "\x80\x87\x7f", 3) == 0);
}

TEST(test_input_history)
{
	static hist_sink h;
	memset(&h, 0, sizeof(h));
	dw_fb_history hist;
	dw_fb_history_init(&hist);
	dw_controller_state a, b;
	dw_controller_idle(&a);
	b = a;

	/* croce premuta e poi rilasciata (esempio della specifica) */
	b.buttons = DW_BTN_CROSS;
	CHECK(dw_fb_history_record(&hist, &a, &b, on_packet, &h) == 1);
	CHECK(dw_fb_history_record(&hist, &b, &a, on_packet, &h) == 1);
	CHECK(h.n == 2);
	CHECK(h.seq[0] == 0 && h.count[0] == 1 && h.len[0] == 3 && memcmp(h.payload[0], "\x80\x88\xff", 3) == 0);
	CHECK(h.seq[1] == 1 && h.count[1] == 2 && h.len[1] == 6 &&
	      memcmp(h.payload[1], "\x80\x88\x00\x80\x88\xff", 6) == 0); /* dal più nuovo */

	/* nello stesso cambiamento: prima i rilasci, poi le pressioni, poi L2/R2 */
	memset(&h, 0, sizeof(h));
	a.buttons = DW_BTN_SQUARE;
	b = a;
	b.buttons = DW_BTN_CROSS;
	b.r2 = 200;
	CHECK(dw_fb_history_record(&hist, &a, &b, on_packet, &h) == 3);
	CHECK(h.n == 3 && h.payload[0][1] == 0x8a && h.payload[0][2] == 0x00); /* rilascio del quadrato */
	CHECK(h.payload[1][1] == 0x88 && h.payload[1][2] == 0xff);                /* pressione della croce */
	CHECK(h.payload[2][1] == 0x87 && h.payload[2][2] == 200);                 /* R2 analogico */
	CHECK(h.seq[2] == (uint16_t)(h.seq[0] + 2));

	/* al massimo 1 evento nuovo + 8 ripetuti per pacchetto */
	memset(&h, 0, sizeof(h));
	dw_controller_state x, y;
	dw_controller_idle(&x);
	for (int i = 0; i < 12; i++) {
		y = x;
		y.l2 = (uint8_t)(i + 1);
		dw_fb_history_record(&hist, &x, &y, on_packet, &h);
		x = y;
	}
	CHECK(h.n == 12 && h.count[11] == 9 && h.len[11] == 27);
	CHECK(h.payload[11][2] == 12 && h.payload[11][5] == 11); /* il più nuovo in testa */
}

TEST(test_input_history_packet)
{
	dw_gkcrypt l;
	CHECK(dw_gk_init(&l, DW_GK_INDEX_LOCAL, ecdh_handshake_key, ecdh_secret) == DW_OK);
	static const uint8_t events[6] = {0x80, 0x88, 0x00, 0x80, 0x88, 0xff};
	uint8_t p[64];
	size_t n = dw_stream_build_feedback_history(&l, 0x40, 1, 2, events, sizeof(events), p, sizeof(p));
	CHECK(n == 18);
	CHECK(p[0] == 0x01 && p[1] == 0x00 && p[2] == 0x01 && p[3] == 0x01); /* seq 1, eventi - 1 */
	CHECK(p[4] == 0 && p[5] == 0 && p[6] == 0 && p[7] == 0x40);
	/* gli eventi si decifrano a key_pos+16 */
	uint8_t dec[6];
	memcpy(dec, p + 12, 6);
	CHECK(dw_gk_crypt(&l, 0x40 + 16, dec, 6) == DW_OK && memcmp(dec, events, 6) == 0);
	/* GMAC a key_pos con il campo GMAC a zero e il key_pos presente */
	uint8_t tmp[64], mac[4];
	memcpy(tmp, p, n);
	memset(tmp + 8, 0, 4);
	CHECK(dw_gk_gmac(&l, 0x40, tmp, n, mac) == DW_OK && memcmp(mac, p + 8, 4) == 0);
	CHECK(dw_stream_build_feedback_history(&l, 0x40, 1, 0, events, 6, p, sizeof(p)) == 0);
	CHECK(dw_stream_build_feedback_history(&l, 0x40, 1, 2, events, 6, p, 10) == 0);
	dw_gk_free(&l);
}

/* Tutti i codici degli eventi, dalla tabella di chiaki-ng (feedback.c). */
TEST(test_input_codes)
{
	static const struct {
		uint32_t bit;
		uint8_t press[3], release[3];
		uint8_t len;
	} t[] = {
		{DW_BTN_CROSS, {0x80, 0x88, 0xff}, {0x80, 0x88, 0x00}, 3},
		{DW_BTN_CIRCLE, {0x80, 0x89, 0xff}, {0x80, 0x89, 0x00}, 3},
		{DW_BTN_SQUARE, {0x80, 0x8a, 0xff}, {0x80, 0x8a, 0x00}, 3},
		{DW_BTN_TRIANGLE, {0x80, 0x8b, 0xff}, {0x80, 0x8b, 0x00}, 3},
		{DW_BTN_LEFT, {0x80, 0x82, 0xff}, {0x80, 0x82, 0x00}, 3},
		{DW_BTN_RIGHT, {0x80, 0x83, 0xff}, {0x80, 0x83, 0x00}, 3},
		{DW_BTN_UP, {0x80, 0x80, 0xff}, {0x80, 0x80, 0x00}, 3},
		{DW_BTN_DOWN, {0x80, 0x81, 0xff}, {0x80, 0x81, 0x00}, 3},
		{DW_BTN_L1, {0x80, 0x84, 0xff}, {0x80, 0x84, 0x00}, 3},
		{DW_BTN_R1, {0x80, 0x85, 0xff}, {0x80, 0x85, 0x00}, 3},
		{DW_BTN_L3, {0x80, 0xaf}, {0x80, 0x8f}, 2},
		{DW_BTN_R3, {0x80, 0xb0}, {0x80, 0x90}, 2},
		{DW_BTN_OPTIONS, {0x80, 0xac}, {0x80, 0x8c}, 2},
		{DW_BTN_SHARE, {0x80, 0xad}, {0x80, 0x8d}, 2},
		{DW_BTN_TOUCHPAD, {0x80, 0xb1}, {0x80, 0x91}, 2},
		{DW_BTN_PS, {0x80, 0xae}, {0x80, 0x8e}, 2},
	};
	CHECK(sizeof(t) / sizeof(t[0]) == DW_BTN_COUNT);
	for (size_t i = 0; i < sizeof(t) / sizeof(t[0]); i++) {
		dw_fb_event e;
		CHECK(dw_fb_button_event(t[i].bit, true, &e) && e.len == t[i].len && memcmp(e.buf, t[i].press, e.len) == 0);
		CHECK(dw_fb_button_event(t[i].bit, false, &e) && e.len == t[i].len &&
		      memcmp(e.buf, t[i].release, e.len) == 0);
	}
	dw_fb_event e;
	CHECK(!dw_fb_button_event(1u << 16, true, &e));
	dw_fb_trigger_event(false, 255, &e);
	CHECK(e.len == 3 && e.buf[0] == 0x80 && e.buf[1] == 0x86 && e.buf[2] == 0xff);
	dw_fb_trigger_event(true, 0x42, &e);
	CHECK(e.len == 3 && e.buf[1] == 0x87 && e.buf[2] == 0x42);

	/* numerazione degli eventi che si riavvolge */
	static hist_sink h;
	memset(&h, 0, sizeof(h));
	dw_fb_history hist;
	dw_fb_history_init(&hist);
	hist.next_seq = 65534;
	dw_controller_state a, b;
	dw_controller_idle(&a);
	b = a;
	for (int i = 1; i <= 3; i++) {
		b.l2 = (uint8_t)(i * 50);
		dw_fb_history_record(&hist, &a, &b, on_packet, &h);
		a = b;
	}
	CHECK(h.n == 3 && h.seq[0] == 65534 && h.seq[1] == 65535 && h.seq[2] == 0 && h.count[2] == 3);
	CHECK(h.len[2] == 9 && h.payload[2][1] == 0x86 && h.payload[2][2] == 150 && h.payload[2][8] == 50);
	uint8_t p[12 + 9];
	dw_gkcrypt l;
	CHECK(dw_gk_init(&l, DW_GK_INDEX_LOCAL, ecdh_handshake_key, ecdh_secret) == DW_OK);
	CHECK(dw_stream_build_feedback_history(&l, 0x40, 0, 3, h.payload[2], h.len[2], p, sizeof(p)) == sizeof(p));
	CHECK(p[0] == DW_TAKION_PKT_FEEDBACK_HISTORY && p[1] == 0 && p[2] == 0 && p[3] == 2);
	dw_gk_free(&l);
}

/* Sensori non validi: stessi byte del controller fermo, e uguaglianza coerente. */
TEST(test_input_sanitize)
{
	dw_controller_state idle, s;
	dw_controller_idle(&idle);
	uint8_t a[28], b[28];
	dw_feedback_state_payload(&idle, a);
	static const uint8_t rest[17] = {0xa0, 0xff, 0x7f, 0xff, 0x7f, 0xff, 0x7f, 0xff, 0x7f,
	                                 0x99, 0x99, 0xff, 0x7f, 0xfe, 0xf7, 0xef, 0x1f};
	CHECK(memcmp(a, rest, sizeof(rest)) == 0);

	s = idle;
	s.gyro[0] = NAN;
	s.gyro[2] = INFINITY;
	s.accel[1] = -INFINITY;
	s.orient[1] = NAN;
	dw_feedback_state_payload(&s, b);
	CHECK(memcmp(a, b, sizeof(a)) == 0);
	dw_controller_sanitize(&s);
	CHECK(dw_controller_equal(&s, &idle));

	/* quaternione nullo (stato azzerato con memset): identità, non 180 gradi su X */
	memset(&s, 0, sizeof(s));
	s.accel[1] = 1.0f;
	dw_feedback_state_payload(&s, b);
	CHECK(memcmp(a + 0x0d, b + 0x0d, 4) == 0);

	/* per FEEDBACK_STATE contano solo stick e sensori */
	s = idle;
	s.buttons = DW_BTN_CROSS;
	s.l2 = 200;
	CHECK(dw_controller_feedback_equal(&s, &idle) && !dw_controller_equal(&s, &idle));
	s.ry = -1;
	CHECK(!dw_controller_feedback_equal(&s, &idle));
}

/* Dita sul touchpad: codifica (vettori ricavati dalla specifica), uguaglianze,
 * ordine degli eventi rispetto al clic, assegnazione degli identificatori. */
TEST(test_input_touch)
{
	static const struct {
		bool down;
		uint8_t id;
		uint16_t x, y;
		uint8_t b[5];
	} v[] = {
		{true, 0, 100, 200, {0xd0, 0x00, 0x06, 0x40, 0xc8}},  {true, 0, 480, 471, {0xd0, 0x00, 0x1e, 0x01, 0xd7}},
		{true, 0, 481, 471, {0xd0, 0x00, 0x1e, 0x11, 0xd7}},  {false, 0, 480, 471, {0xc0, 0x00, 0x1e, 0x01, 0xd7}},
		{true, 1, 1440, 471, {0xd0, 0x01, 0x5a, 0x01, 0xd7}}, {true, 5, 0, 0, {0xd0, 0x05, 0x00, 0x00, 0x00}},
		{true, 0, 960, 0, {0xd0, 0x00, 0x3c, 0x00, 0x00}},    {true, 127, 960, 471, {0xd0, 0x7f, 0x3c, 0x01, 0xd7}},
		{true, 2, 1919, 941, {0xd0, 0x02, 0x77, 0xf3, 0xad}}, {true, 4, 1800, 900, {0xd0, 0x04, 0x70, 0x83, 0x84}},
	};
	dw_fb_event e;
	for (size_t i = 0; i < sizeof(v) / sizeof(v[0]); i++) {
		dw_fb_touch_event(v[i].down, v[i].id, v[i].x, v[i].y, &e);
		CHECK(e.len == 5 && memcmp(e.buf, v[i].b, 5) == 0);
	}
	/* fuori dal touchpad: limitato; id a 7 bit */
	dw_fb_touch_event(true, 0xff, 5000, 5000, &e);
	CHECK(e.len == 5 && memcmp(e.buf, "\xd0\x7f\x77\xf3\xad", 5) == 0);

	/* riposo senza dita; la posizione conta solo per un dito appoggiato; le dita
	 * non contano per FEEDBACK_STATE */
	dw_controller_state a, b;
	dw_controller_idle(&a);
	CHECK(a.touch[0].id == -1 && a.touch[1].id == -1);
	b = a;
	b.touch[1].x = 77;
	CHECK(dw_controller_equal(&a, &b));
	b.touch[1].id = 3;
	CHECK(!dw_controller_equal(&a, &b) && dw_controller_feedback_equal(&a, &b));
	a = b;
	a.touch[1].x = 78;
	CHECK(!dw_controller_equal(&a, &b));
	a = b;
	a.touch[1].y = 1; /* solo Y diversa */
	CHECK(!dw_controller_equal(&a, &b));

	/* clic sul lato sinistro: dito e clic insieme, poi rilascio di entrambi.
	 * Il dito si appoggia prima del clic e si solleva dopo il suo rilascio. */
	dw_fb_history hist;
	dw_fb_history_init(&hist);
	static hist_sink h;
	memset(&h, 0, sizeof(h));
	dw_controller_idle(&a);
	b = a;
	b.touch[0].id = 0;
	b.touch[0].x = 480;
	b.touch[0].y = 471;
	b.buttons = DW_BTN_TOUCHPAD;
	CHECK(dw_fb_history_record(&hist, &a, &b, on_packet, &h) == 2);
	CHECK(dw_fb_history_record(&hist, &b, &a, on_packet, &h) == 2);
	CHECK(h.n == 4);
	CHECK(h.seq[0] == 0 && h.count[0] == 1 && h.len[0] == 5 && memcmp(h.payload[0], "\xd0\x00\x1e\x01\xd7", 5) == 0);
	CHECK(h.seq[1] == 1 && h.count[1] == 2 && h.len[1] == 7 &&
	      memcmp(h.payload[1], "\x80\xb1\xd0\x00\x1e\x01\xd7", 7) == 0);
	CHECK(h.seq[2] == 2 && h.count[2] == 3 && h.len[2] == 9 &&
	      memcmp(h.payload[2], "\x80\x91\x80\xb1\xd0\x00\x1e\x01\xd7", 9) == 0);
	CHECK(h.seq[3] == 3 && h.count[3] == 4 && h.len[3] == 14 &&
	      memcmp(h.payload[3], "\xc0\x00\x1e\x01\xd7\x80\x91\x80\xb1\xd0\x00\x1e\x01\xd7", 14) == 0);

	/* nello stesso posto un dito nuovo: si solleva il vecchio, poi il nuovo */
	dw_fb_history_init(&hist);
	memset(&h, 0, sizeof(h));
	dw_controller_idle(&a);
	a.touch[0].id = 3;
	a.touch[0].x = 100;
	a.touch[0].y = 200;
	b = a;
	b.touch[0].id = 4;
	b.touch[0].x = 1800;
	b.touch[0].y = 900;
	CHECK(dw_fb_history_record(&hist, &a, &b, on_packet, &h) == 2);
	CHECK(h.n == 2 && memcmp(h.payload[0], "\xc0\x03\x06\x40\xc8", 5) == 0 &&
	      memcmp(h.payload[1], "\xd0\x04\x70\x83\x84", 5) == 0);
	/* dito fermo: nessun evento */
	CHECK(dw_fb_history_record(&hist, &b, &b, on_packet, &h) == 0);
	a = b;
	a.touch[0].y = 901; /* spostamento solo verticale: D0 con la nuova Y */
	CHECK(dw_fb_history_record(&hist, &b, &a, on_packet, &h) == 1);
	CHECK(h.n == 3 && memcmp(h.payload[2], "\xd0\x04\x70\x83\x85", 5) == 0);

	/* identificatori: 0, 1, il terzo dito ignorato senza consumarne */
	dw_touch_tracker tr;
	dw_touch_tracker_init(&tr);
	dw_controller_state s;
	dw_controller_idle(&s);
	dw_touch_contact c[3] = {{10, 100, 200}, {11, 1500, 300}, {12, 5, 5}};
	dw_touch_tracker_update(&tr, c, 3, &s);
	CHECK(s.touch[0].id == 0 && s.touch[0].x == 100 && s.touch[0].y == 200);
	CHECK(s.touch[1].id == 1 && s.touch[1].x == 1500 && tr.next_id == 2);
	c[0].x = 101; /* si sposta il primo, sparisce il secondo */
	dw_touch_tracker_update(&tr, c, 1, &s);
	CHECK(s.touch[0].id == 0 && s.touch[0].x == 101 && s.touch[1].id == -1);
	dw_touch_contact d[2] = {{10, 101, 200}, {13, 900, 900}}; /* dito nuovo: posto libero, id 2 */
	dw_touch_tracker_update(&tr, d, 2, &s);
	CHECK(s.touch[0].id == 0 && s.touch[1].id == 2 && s.touch[1].x == 900 && s.touch[1].y == 900);
	d[1].x = 3000; /* fuori dal touchpad: limitato */
	d[1].y = 3000;
	dw_touch_tracker_update(&tr, d, 2, &s);
	CHECK(s.touch[1].id == 2 && s.touch[1].x == DW_TOUCHPAD_W - 1 && s.touch[1].y == DW_TOUCHPAD_H - 1);
	dw_touch_tracker_update(&tr, NULL, 0, &s); /* tutte sollevate */
	CHECK(s.touch[0].id == -1 && s.touch[1].id == -1);
	/* giro del contatore: dopo 127 viene 0, saltando l'id ancora in uso */
	dw_touch_tracker_init(&tr);
	tr.next_id = 127;
	dw_touch_contact g[2] = {{20, 0, 0}, {21, 5, 5}};
	dw_touch_tracker_update(&tr, g, 1, &s);
	CHECK(s.touch[0].id == 127 && tr.next_id == 0);
	tr.next_id = 127;
	dw_touch_tracker_update(&tr, g, 2, &s);
	CHECK(s.touch[0].id == 127 && s.touch[1].id == 0 && tr.next_id == 1);
	/* sparisce il dito del posto 0: quello del posto 1 resta dov'è, il nuovo va nel posto 0 */
	dw_touch_tracker_init(&tr);
	dw_touch_contact p[2] = {{10, 100, 200}, {11, 1500, 300}};
	dw_touch_tracker_update(&tr, p, 2, &s);
	dw_touch_contact q[2] = {{11, 1500, 300}, {12, 700, 700}};
	dw_touch_tracker_update(&tr, q, 1, &s);
	CHECK(s.touch[0].id == -1 && s.touch[1].id == 1 && s.touch[1].x == 1500 && s.touch[1].y == 300);
	dw_touch_tracker_update(&tr, q, 2, &s);
	CHECK(s.touch[0].id == 2 && s.touch[0].x == 700 && s.touch[1].id == 1 && s.touch[1].x == 1500);
	/* giro del contatore con l'id in uso nel posto 1 */
	dw_touch_tracker_init(&tr);
	tr.next_id = 126;
	dw_touch_contact r[3] = {{30, 0, 0}, {31, 5, 5}, {32, 9, 9}};
	dw_touch_tracker_update(&tr, r, 2, &s);     /* posto 0 id 126, posto 1 id 127 */
	dw_touch_tracker_update(&tr, r + 1, 1, &s); /* posto 0 libero, posto 1 id 127 */
	CHECK(s.touch[0].id == -1 && s.touch[1].id == 127);
	tr.next_id = 127;
	dw_touch_tracker_update(&tr, r + 1, 2, &s); /* contatti 31 e 32 */
	CHECK(s.touch[0].id == 0 && s.touch[1].id == 127 && tr.next_id == 1);
	/* un dito nuovo non prende l'id di quello sollevato nello stesso aggiornamento */
	dw_touch_tracker_init(&tr);
	tr.next_id = 5;
	dw_touch_contact u1 = {40, 10, 10}, u2 = {41, 20, 20};
	dw_touch_tracker_update(&tr, &u1, 1, &s);
	CHECK(s.touch[0].id == 5);
	tr.next_id = 5;
	dw_touch_tracker_update(&tr, &u2, 1, &s);
	CHECK(s.touch[0].id == 6 && tr.next_id == 7);
	/* terzo dito: restano le dita già appoggiate, qualunque sia l'ordine */
	dw_touch_tracker_init(&tr);
	dw_touch_contact w3[3] = {{50, 1, 1}, {51, 2, 2}, {52, 3, 3}};
	dw_touch_tracker_update(&tr, w3, 3, &s);     /* 50 id 0, 51 id 1, 52 ignorato */
	dw_touch_tracker_update(&tr, w3 + 1, 2, &s); /* sparisce 50: 52 prende il posto 0, id 2 */
	CHECK(s.touch[0].id == 2 && s.touch[0].x == 3 && s.touch[1].id == 1);
	dw_touch_contact w4[3] = {{53, 4, 4}, {51, 2, 2}, {52, 3, 3}}; /* un dito nuovo in testa */
	dw_touch_tracker_update(&tr, w4, 3, &s);
	CHECK(s.touch[0].id == 2 && s.touch[1].id == 1 && tr.next_id == 3);

	/* ripulitura: id negativo = nessun dito, coordinate dentro il touchpad */
	dw_controller_idle(&s);
	s.touch[0].id = -5;
	s.touch[0].x = 10;
	s.touch[1].id = 3;
	s.touch[1].x = 4000;
	s.touch[1].y = 4000;
	dw_controller_sanitize(&s);
	CHECK(s.touch[0].id == -1 && s.touch[0].x == 0);
	CHECK(s.touch[1].id == 3 && s.touch[1].x == DW_TOUCHPAD_W - 1 && s.touch[1].y == DW_TOUCHPAD_H - 1);
}

/* ---- Stream finto in RUNNING verso una "console" in loopback: verifica che
 * cosa parte davvero da dw_stream_set_controller e dalle ripetizioni. */
typedef struct {
	uint8_t type;
	uint16_t seq;
	uint8_t count;
	bool gmac_ok;
	uint8_t pl[96];
	size_t pl_len;
} lb_pkt;

static int lb_collect_t(dw_socket c, dw_gkcrypt *mirror, uint64_t *kp_last, lb_pkt *out, int max, int timeout_ms)
{
	int n = 0, r;
	uint8_t b[1600], tmp[1600], mac[4];
	struct sockaddr_in from;
	while ((r = dw_sock_recvfrom_timeout(c, b, sizeof(b), &from, timeout_ms)) > 0) {
		uint8_t type = b[0] & 0x0f;
		if ((type != DW_TAKION_PKT_FEEDBACK_STATE && type != DW_TAKION_PKT_FEEDBACK_HISTORY) || r < 12 ||
		    r > 12 + 96 || n >= max)
			continue;
		lb_pkt *p = &out[n++];
		p->type = type;
		p->seq = dw_rd16(b + 1);
		p->count = (uint8_t)(b[3] + 1);
		uint64_t kp = dw_takion_kp_extend(*kp_last, dw_rd32(b + 4));
		if (kp > *kp_last)
			*kp_last = kp;
		memcpy(tmp, b, (size_t)r);
		memset(tmp + 8, 0, 4);
		p->gmac_ok = dw_gk_gmac_peek(mirror, kp, tmp, (size_t)r, mac) == DW_OK && memcmp(mac, b + 8, 4) == 0;
		p->pl_len = (size_t)r - 12;
		memcpy(p->pl, b + 12, p->pl_len);
		dw_gk_crypt(mirror, kp + 16, p->pl, p->pl_len);
	}
	return n;
}

static int lb_collect(dw_socket c, dw_gkcrypt *mirror, uint64_t *kp_last, lb_pkt *out, int max)
{
	return lb_collect_t(c, mirror, kp_last, out, max, 20);
}

static void lb_poll(dw_stream *st, unsigned ms)
{
	uint64_t t0 = dw_time_ms();
	while (dw_time_ms() - t0 < ms)
		dw_stream_poll(st, 5);
}

/* Fa girare lo stream per ms e raccoglie i pacchetti man mano, con l'istante di
 * arrivo (ms da t_ref). */
static int lb_poll_collect(dw_stream *st, dw_socket c, dw_gkcrypt *mirror, uint64_t *kp_last, lb_pkt *out,
                           uint64_t *at, int max, unsigned ms, uint64_t t_ref)
{
	int n = 0;
	uint64_t t0 = dw_time_ms();
	while (dw_time_ms() - t0 < ms) {
		dw_stream_poll(st, 2);
		int got = lb_collect_t(c, mirror, kp_last, out + n, max - n, 0);
		for (int i = 0; i < got; i++)
			at[n + i] = dw_time_ms() - t_ref;
		n += got;
	}
	return n;
}

TEST(test_stream_input_loopback)
{
	CHECK(dw_net_init() == DW_OK);
	dw_socket con = dw_udp_open();
	CHECK(dw_sock_valid(con) && dw_sock_bind_any(con, 0) == DW_OK);
	static dw_stream st;
	memset(&st, 0, sizeof(st));
	st.sock = dw_udp_open();
	CHECK(dw_sock_valid(st.sock) && dw_sock_bind_any(st.sock, 0) == DW_OK);
	CHECK(dw_addr_ipv4("127.0.0.1", dw_sock_local_port(con), &st.addr) == DW_OK);
	st.state = DW_STREAM_RUNNING;
	st.keys = true;
	CHECK(dw_gk_init(&st.gk_local, DW_GK_INDEX_LOCAL, ecdh_handshake_key, ecdh_secret) == DW_OK);
	CHECK(dw_gk_init(&st.gk_remote, DW_GK_INDEX_REMOTE, ecdh_handshake_key, ecdh_secret) == DW_OK);
	dw_controller_idle(&st.ctrl);
	dw_fb_history_init(&st.hist);
	uint64_t later = dw_time_ms() + 100000;
	st.next_feedback_ms = st.next_heartbeat_ms = st.next_congestion_ms = later;
	st.next_retransmit_ms = st.next_ctrl_ms = later;
	st.kp_local = 44990; /* a cavallo del cambio della chiave GMAC (45000) */
	dw_gkcrypt mirror;
	CHECK(dw_gk_init(&mirror, DW_GK_INDEX_LOCAL, ecdh_handshake_key, ecdh_secret) == DW_OK);
	uint64_t kp_last = 0;
	static lb_pkt pk[64];

	/* solo un pulsante: un pacchetto di storico, nessun FEEDBACK_STATE */
	dw_controller_state s = st.ctrl;
	s.buttons = DW_BTN_CROSS;
	CHECK(dw_stream_set_controller(&st, &s) == DW_OK);
	int n = lb_collect(con, &mirror, &kp_last, pk, 64);
	CHECK(n == 1 && pk[0].type == DW_TAKION_PKT_FEEDBACK_HISTORY && pk[0].seq == 0 && pk[0].count == 1);
	CHECK(n == 1 && pk[0].gmac_ok && pk[0].pl_len == 3 && pk[0].pl[1] == 0x88 && pk[0].pl[2] == 0xff);

	/* lo stick: un FEEDBACK_STATE subito, dopo il cambio di chiave */
	s.lx = 32767;
	CHECK(dw_stream_set_controller(&st, &s) == DW_OK);
	n = lb_collect(con, &mirror, &kp_last, pk, 64);
	CHECK(n == 1 && pk[0].type == DW_TAKION_PKT_FEEDBACK_STATE && pk[0].gmac_ok && pk[0].pl_len == 28);
	CHECK(n == 1 && pk[0].pl[0x11] == 0x7f && pk[0].pl[0x12] == 0xff && pk[0].pl[0x1b] == 0x01);
	CHECK(kp_last > 45000);

	/* sensore NaN: dopo la ripulitura lo stato è uguale, non parte niente */
	s.gyro[0] = NAN;
	CHECK(dw_stream_set_controller(&st, &s) == DW_OK);
	CHECK(lb_collect(con, &mirror, &kp_last, pk, 64) == 0);
	s.gyro[0] = 0.0f;

	/* ripetizioni del pacchetto di storico: 4, con lo stesso seq */
	lb_poll(&st, 260);
	n = lb_collect(con, &mirror, &kp_last, pk, 64);
	int reps = 0;
	for (int i = 0; i < n; i++)
		reps += pk[i].type == DW_TAKION_PKT_FEEDBACK_HISTORY && pk[i].seq == 0 && pk[i].gmac_ok;
	CHECK(reps == 4 && n == 4);

	/* raffica di 18 eventi (rilascio di X, 15 pressioni, L2, R2): un pacchetto
	 * per evento, poi si ripetono sia il più nuovo (eventi 10..18) sia quello con
	 * i 9 precedenti (1..9), il più vecchio prima */
	dw_controller_state t = s;
	t.buttons = 0xffffu & ~(uint32_t)DW_BTN_CROSS;
	t.l2 = 255;
	t.r2 = 128;
	CHECK(dw_stream_set_controller(&st, &t) == DW_OK);
	n = lb_collect(con, &mirror, &kp_last, pk, 64);
	bool burst_ok = n == 18;
	for (int i = 0; i < n && burst_ok; i++)
		burst_ok = pk[i].type == DW_TAKION_PKT_FEEDBACK_HISTORY && pk[i].seq == (uint16_t)(i + 1) && pk[i].gmac_ok &&
		           pk[i].count == (i + 2 < 9 ? i + 2 : 9);
	CHECK(burst_ok);
	lb_poll(&st, 260);
	n = lb_collect(con, &mirror, &kp_last, pk, 64);
	bool tail_ok = n == 8;
	for (int i = 0; i < n && tail_ok; i++)
		tail_ok = pk[i].type == DW_TAKION_PKT_FEEDBACK_HISTORY && pk[i].seq == (i % 2 ? 18 : 9) &&
		          pk[i].count == 9 && pk[i].gmac_ok;
	CHECK(tail_ok);
	/* il pacchetto 9 porta per primo l'evento 9 (pressione di L1: 80 84 ff) e per
	 * ultimo l'evento 1 (rilascio di X: 80 88 00) */
	if (tail_ok) {
		CHECK(pk[0].pl[0] == 0x80 && pk[0].pl[1] == 0x84 && pk[0].pl[2] == 0xff);
		CHECK(pk[0].pl[pk[0].pl_len - 3] == 0x80 && pk[0].pl[pk[0].pl_len - 2] == 0x88 &&
		      pk[0].pl[pk[0].pl_len - 1] == 0x00);
	}

	/* tempi delle ripetizioni: subito, poi a 20, 50, 100 e 200 ms (con margine
	 * per la granularità dei timer) */
	static uint64_t at[64];
	dw_controller_state u = t;
	u.buttons &= ~(uint32_t)DW_BTN_PS; /* un solo evento: rilascio di PS, seq 19 */
	uint64_t t_ref = dw_time_ms();
	CHECK(dw_stream_set_controller(&st, &u) == DW_OK);
	n = lb_poll_collect(&st, con, &mirror, &kp_last, pk, at, 64, 260, t_ref);
	static const unsigned expect_ms[5] = {0, 20, 50, 100, 200};
	bool timing_ok = n == 5;
	for (int i = 0; i < n && timing_ok; i++)
		timing_ok = pk[i].type == DW_TAKION_PKT_FEEDBACK_HISTORY && pk[i].seq == 19 && at[i] >= expect_ms[i] &&
		            at[i] <= expect_ms[i] + 30;
	CHECK(timing_ok);

	/* due cambi di stick a meno di 8 ms: il primo parte subito, il secondo dai
	 * timer, e poi lo stato non è più "sporco" */
	u.lx = 0;
	CHECK(dw_stream_set_controller(&st, &u) == DW_OK);
	u.lx = -32767;
	CHECK(dw_stream_set_controller(&st, &u) == DW_OK);
	CHECK(st.ctrl_dirty);
	n = lb_poll_collect(&st, con, &mirror, &kp_last, pk, at, 64, 40, dw_time_ms());
	CHECK(n == 2 && pk[0].type == DW_TAKION_PKT_FEEDBACK_STATE && pk[1].type == DW_TAKION_PKT_FEEDBACK_STATE);
	CHECK(n == 2 && pk[0].pl[0x11] == 0x00 && pk[0].pl[0x12] == 0x00 && pk[1].pl[0x11] == 0x80 &&
	      pk[1].pl[0x12] == 0x01 && pk[1].gmac_ok);
	CHECK(!st.ctrl_dirty);

	/* raffica di 18 eventi a cavallo del riavvolgimento di seq (14 rilasci, X e
	 * PS, L2, R2): si ripetono 65532 (eventi 65524..65532) e 5 (65533..5) */
	st.hist.next_seq = 65524;
	dw_controller_state w = u;
	w.buttons = DW_BTN_CROSS | DW_BTN_PS;
	w.l2 = 0;
	w.r2 = 0;
	CHECK(dw_stream_set_controller(&st, &w) == DW_OK);
	n = lb_collect(con, &mirror, &kp_last, pk, 64);
	CHECK(n == 18 && pk[0].seq == 65524 && pk[17].seq == 5);
	n = lb_poll_collect(&st, con, &mirror, &kp_last, pk, at, 64, 260, dw_time_ms());
	int c_old = 0, c_new = 0, c_other = 0;
	for (int i = 0; i < n; i++) {
		if (pk[i].type != DW_TAKION_PKT_FEEDBACK_HISTORY)
			continue; /* FEEDBACK_STATE periodici */
		if (pk[i].seq == 65532)
			c_old++;
		else if (pk[i].seq == 5)
			c_new++;
		else
			c_other++;
	}
	CHECK(c_old == 4 && c_new == 4 && c_other == 0);

	/* un evento 10 ms dopo una raffica di 12 (seq 6..17) non cancella le
	 * ripetizioni ancora dovute: si ripetono 8 (eventi 0..8), 17 (9..17) e 18 */
	dw_controller_state x = w;
	x.buttons |= DW_BTN_CIRCLE | DW_BTN_SQUARE | DW_BTN_TRIANGLE | DW_BTN_LEFT | DW_BTN_RIGHT | DW_BTN_UP |
	             DW_BTN_DOWN | DW_BTN_L1 | DW_BTN_R1 | DW_BTN_L3 | DW_BTN_R3 | DW_BTN_OPTIONS;
	CHECK(dw_stream_set_controller(&st, &x) == DW_OK);
	int n1 = lb_poll_collect(&st, con, &mirror, &kp_last, pk, at, 64, 10, dw_time_ms());
	x.buttons |= DW_BTN_SHARE;
	CHECK(dw_stream_set_controller(&st, &x) == DW_OK);
	int n2 = lb_poll_collect(&st, con, &mirror, &kp_last, pk + n1, at + n1, 64 - n1, 260, dw_time_ms());
	int c8 = 0, c17 = 0, c18 = 0, hist = 0;
	for (int i = 0; i < n1 + n2; i++) {
		if (pk[i].type != DW_TAKION_PKT_FEEDBACK_HISTORY)
			continue;
		hist++;
		c8 += pk[i].seq == 8;
		c17 += pk[i].seq == 17;
		c18 += pk[i].seq == 18;
	}
	CHECK(c8 == 5 && c17 == 5 && c18 == 5); /* primo invio + 4 ripetizioni ciascuno */
	CHECK(hist == 13 + 12);

	/* solo un dito sul touchpad: storico, nessun FEEDBACK_STATE */
	dw_controller_state y = x;
	y.touch[0].id = 0;
	y.touch[0].x = 480;
	y.touch[0].y = 471;
	uint16_t s0 = st.hist.next_seq;
	CHECK(dw_stream_set_controller(&st, &y) == DW_OK);
	n = lb_collect(con, &mirror, &kp_last, pk, 64);
	CHECK(n == 1 && pk[0].type == DW_TAKION_PKT_FEEDBACK_HISTORY && pk[0].seq == s0 && pk[0].gmac_ok);
	CHECK(n == 1 && pk[0].pl_len >= 5 && memcmp(pk[0].pl, "\xd0\x00\x1e\x01\xd7", 5) == 0);
	y.touch[0].x = 481; /* spostamento di 1: un altro D0 */
	CHECK(dw_stream_set_controller(&st, &y) == DW_OK);
	n = lb_collect(con, &mirror, &kp_last, pk, 64);
	CHECK(n == 1 && pk[0].type == DW_TAKION_PKT_FEEDBACK_HISTORY && pk[0].seq == (uint16_t)(s0 + 1) &&
	      memcmp(pk[0].pl, "\xd0\x00\x1e\x11\xd7", 5) == 0);
	CHECK(dw_stream_set_controller(&st, &y) == DW_OK); /* dito fermo: niente */
	CHECK(lb_collect(con, &mirror, &kp_last, pk, 64) == 0);
	y.touch[0].y = 472; /* spostamento solo verticale: un altro D0 */
	CHECK(dw_stream_set_controller(&st, &y) == DW_OK);
	n = lb_collect(con, &mirror, &kp_last, pk, 64);
	CHECK(n == 1 && pk[0].type == DW_TAKION_PKT_FEEDBACK_HISTORY && pk[0].seq == (uint16_t)(s0 + 2) &&
	      memcmp(pk[0].pl, "\xd0\x00\x1e\x11\xd8", 5) == 0);

	/* due dita, poi un campione da 22 eventi (15 rilasci, 2 dita cambiate = 4
	 * eventi, clic, L2, R2): si ripetono i pacchetti last-18, last-9 e last */
	y.touch[1].id = 1;
	y.touch[1].x = 1440;
	y.touch[1].y = 471;
	CHECK(dw_stream_set_controller(&st, &y) == DW_OK);
	lb_poll_collect(&st, con, &mirror, &kp_last, pk, at, 64, 260, dw_time_ms());
	dw_controller_state z = y;
	z.buttons = DW_BTN_TOUCHPAD;
	z.touch[0].id = 2;
	z.touch[1].id = 3;
	z.l2 = 255;
	z.r2 = 255;
	uint16_t first = st.hist.next_seq;
	CHECK(dw_stream_set_controller(&st, &z) == DW_OK);
	n = lb_collect(con, &mirror, &kp_last, pk, 64);
	bool big_ok = n == 22;
	for (int i = 0; i < n && big_ok; i++)
		big_ok = pk[i].type == DW_TAKION_PKT_FEEDBACK_HISTORY && pk[i].seq == (uint16_t)(first + i) && pk[i].gmac_ok;
	CHECK(big_ok);
	if (big_ok) { /* rilasci, poi dita posto per posto, poi clic, L2, R2 */
		CHECK(pk[15].pl[0] == 0xc0 && pk[15].pl[1] == 0x00 && pk[16].pl[0] == 0xd0 && pk[16].pl[1] == 0x02);
		CHECK(pk[17].pl[0] == 0xc0 && pk[17].pl[1] == 0x01 && pk[18].pl[0] == 0xd0 && pk[18].pl[1] == 0x03);
		CHECK(pk[19].pl[0] == 0x80 && pk[19].pl[1] == 0xb1);
		CHECK(pk[20].pl[1] == 0x86 && pk[21].pl[1] == 0x87 && pk[21].count == 9);
	}
	n = lb_poll_collect(&st, con, &mirror, &kp_last, pk, at, 64, 260, dw_time_ms());
	int r18 = 0, r9 = 0, r0 = 0, rother = 0;
	uint16_t last = (uint16_t)(first + 21);
	for (int i = 0; i < n; i++) {
		if (pk[i].type != DW_TAKION_PKT_FEEDBACK_HISTORY)
			continue;
		if (pk[i].seq == (uint16_t)(last - 18))
			r18++;
		else if (pk[i].seq == (uint16_t)(last - 9))
			r9++;
		else if (pk[i].seq == last)
			r0++;
		else
			rother++;
	}
	CHECK(r18 == 4 && r9 == 4 && r0 == 4 && rother == 0);

	dw_gk_free(&mirror);
	dw_gk_free(&st.gk_local);
	dw_gk_free(&st.gk_remote);
	dw_sock_close(st.sock);
	dw_sock_close(con);
}
