/* SPDX-License-Identifier: AGPL-3.0-or-later */
#include "dw/fec.h"
#include "dw/video.h"
#include "dwtest.h"
#include "vectors_fec.h"

#include <stdlib.h>

TEST(test_fec_gf)
{
	CHECK(dw_gf_mul(0x02, 0x80) == 0x1d);
	CHECK(dw_gf_inv(0x02) == 0x8e && dw_gf_inv(0x03) == 0xf4);
	bool inv_ok = true;
	for (unsigned a = 1; a < 256; a++)
		inv_ok = inv_ok && dw_gf_mul((uint8_t)a, dw_gf_inv((uint8_t)a)) == 1;
	CHECK(inv_ok);
	/* matrice di Cauchy e parità di esempio della specifica (k=3, m=2) */
	CHECK(dw_fec_cauchy(0, 0, 2) == 0x8e && dw_fec_cauchy(0, 1, 2) == 0xf4 && dw_fec_cauchy(0, 2, 2) == 0x47);
	CHECK(dw_fec_cauchy(1, 0, 2) == 0xf4 && dw_fec_cauchy(1, 1, 2) == 0x8e && dw_fec_cauchy(1, 2, 2) == 0xa7);
	uint8_t u[5][4] = {{1, 2, 3, 4}, {5, 6, 7, 8}, {9, 10, 11, 12}};
	CHECK(dw_fec_encode(&u[0][0], 4, 4, 3, 2) == DW_OK);
	CHECK(memcmp(u[3], "\xc8\x8f\xb2\xf2", 4) == 0 && memcmp(u[4], "\x8e\xf4\x29\x04", 4) == 0);
}

/* Casi reali di chiaki-ng: frame catturati con unità perse, ricostruite dalla FEC. */
TEST(test_fec_real_cases)
{
	int ok_cases = 0, n_cases = (int)(sizeof(fec_cases) / sizeof(fec_cases[0]));
	for (int c = 0; c < n_cases; c++) {
		const dw_fec_case *tc = &fec_cases[c];
		size_t total = (size_t)tc->unit_size * (tc->k + tc->m);
		size_t b64len = strlen(tc->frame_b64);
		uint8_t *ref = (uint8_t *)malloc(b64len);
		uint8_t *buf = (uint8_t *)malloc(total);
		if (!ref || !buf) {
			free(ref);
			free(buf);
			CHECK(false);
			continue;
		}
		int n = dw_base64_decode(tc->frame_b64, b64len, ref, b64len);
		CHECK(n == (int)total);
		memcpy(buf, ref, total);
		unsigned er[16], ne = 0;
		for (int i = 0; i < 16 && tc->erasures[i] >= 0; i++) {
			er[ne++] = (unsigned)tc->erasures[i];
			memset(buf + (size_t)tc->erasures[i] * tc->unit_size, 0x42, tc->unit_size); /* come chiaki */
		}
		bool ok = n == (int)total &&
		          dw_fec_decode(buf, tc->unit_size, tc->unit_size, tc->k, tc->m, er, ne) == DW_OK &&
		          memcmp(buf, ref, (size_t)tc->unit_size * tc->k) == 0;
		if (ok)
			ok_cases++;
		else
			fprintf(stderr, "  caso FEC %d (k=%u m=%u) non riuscito\n", c, tc->k, tc->m);
		free(ref);
		free(buf);
	}
	CHECK(ok_cases == n_cases && n_cases >= 10);
}

TEST(test_fec_roundtrip)
{
	enum { K = 8, M = 4, U = 37 };
	uint8_t units[K + M][U], ref[K][U];
	for (int j = 0; j < K; j++)
		for (int b = 0; b < U; b++)
			units[j][b] = (uint8_t)(j * 31 + b * 7 + 1);
	memcpy(ref, units, sizeof(ref));
	CHECK(dw_fec_encode(&units[0][0], U, U, K, M) == DW_OK);
	/* perse 4 sorgenti (il massimo): ricostruite dalle 4 parità */
	unsigned er[4] = {0, 3, 5, 7};
	for (int i = 0; i < 4; i++)
		memset(units[er[i]], 0, U);
	CHECK(dw_fec_decode(&units[0][0], U, U, K, M, er, 4) == DW_OK);
	CHECK(memcmp(units, ref, sizeof(ref)) == 0);
	/* troppe perdite: errore */
	unsigned er5[5] = {0, 1, 2, 3, 4};
	CHECK(dw_fec_decode(&units[0][0], U, U, K, M, er5, 5) == DW_ERR_INVALID);
	/* oltre 256 unità la matrice di Cauchy su GF(2^8) non esiste: errore esplicito */
	CHECK(dw_fec_decode(&units[0][0], U, U, 250, 10, er, 1) == DW_ERR_UNSUPPORTED);
}

/* ---- ricostruzione dei frame ---- */

typedef struct {
	int frames, fec_frames;
	uint16_t last_frame;
	uint8_t au[256];
	size_t au_len;
	int corrupts;
	uint16_t c_start, c_end;
} video_sink;

static void on_frame(void *user, const uint8_t *au, size_t len, uint16_t frame, bool fec)
{
	video_sink *s = (video_sink *)user;
	s->frames++;
	s->fec_frames += fec ? 1 : 0;
	s->last_frame = frame;
	s->au_len = len < sizeof(s->au) ? len : sizeof(s->au);
	memcpy(s->au, au, s->au_len);
}

static void on_corrupt(void *user, uint16_t start, uint16_t end)
{
	video_sink *s = (video_sink *)user;
	s->corrupts++;
	s->c_start = start;
	s->c_end = end;
}

enum { VK = 3, VM = 2, VU = 24 };
static uint8_t g_units[VK + VM][VU];
static const size_t g_pad[VK] = {0, 5, 10};
static uint8_t g_expected_au[64];
static size_t g_expected_len;

static void build_frame_units(void)
{
	memset(g_units, 0, sizeof(g_units));
	g_expected_len = 0;
	for (int j = 0; j < VK; j++) {
		g_units[j][0] = (uint8_t)(g_pad[j] >> 8);
		g_units[j][1] = (uint8_t)g_pad[j];
		size_t n = VU - 2 - g_pad[j];
		for (size_t b = 0; b < n; b++)
			g_units[j][2 + b] = (uint8_t)(0x10 * j + b + 1);
		if (j == 0)
			memcpy(&g_units[0][2], "\x00\x00\x00\x01\x65", 5); /* inizio di una slice IDR */
		memcpy(g_expected_au + g_expected_len, &g_units[j][2], n);
		g_expected_len += n;
	}
	dw_fec_encode(&g_units[0][0], VU, VU, VK, VM);
}

static bool g_use_skip;      /* come dw_stream con av_skip: prima dw_video_need_of */
static unsigned g_skipped;   /* pacchetti buttati senza verifica né decifratura */
static unsigned g_header_only; /* pacchetti verificati ma non decifrati */
static bool g_forge;         /* i pacchetti "solo intestazione" non passano la verifica (falsi) */

/* pacchetto video come lo passa dw_stream (dati già decifrati da 0x15) */
static void send_unit(dw_video *v, uint16_t frame, unsigned unit)
{
	uint8_t p[0x15 + VU];
	memset(p, 0, sizeof(p));
	p[0] = 0x02;
	p[3] = (uint8_t)(frame >> 8);
	p[4] = (uint8_t)frame;
	uint32_t d = (uint32_t)unit << 21 | (uint32_t)(VK + VM - 1) << 10 | VM;
	p[5] = (uint8_t)(d >> 24);
	p[6] = (uint8_t)(d >> 16);
	p[7] = (uint8_t)(d >> 8);
	p[8] = (uint8_t)d;
	p[9] = 0x03;
	size_t dlen = unit < VK ? VU - g_pad[unit] : VU; /* il padding delle sorgenti non viaggia */
	memcpy(p + 0x15, g_units[unit], dlen);
	if (g_use_skip) {
		dw_video_need need = dw_video_need_of(v, p, 0x15 + dlen);
		if (need == DW_VIDEO_DROP) {
			g_skipped++;
			return;
		}
		if (need == DW_VIDEO_HEADER_ONLY) {
			g_header_only++;
			if (g_forge)
				return; /* GMAC errato: come in dw_stream, non arriva al ricevitore */
			memset(p + 0x15, 0xA5, dlen); /* non decifrato: i dati non si devono usare */
		}
	}
	dw_video_packet(v, p, 0x15 + dlen, 0x15);
}

TEST(test_video_frames)
{
	build_frame_units();
	video_sink s;
	memset(&s, 0, sizeof(s));
	dw_video v;
	CHECK(dw_video_init(&v, on_frame, on_corrupt, &s) == DW_OK);

	/* frame 1 completo: consegnato alla terza sorgente, le parità sono ignorate */
	send_unit(&v, 1, 0);
	send_unit(&v, 1, 1);
	CHECK(s.frames == 0);
	send_unit(&v, 1, 2);
	CHECK(s.frames == 1 && s.fec_frames == 0 && s.last_frame == 1);
	CHECK(s.au_len == g_expected_len && memcmp(s.au, g_expected_au, g_expected_len) == 0);
	send_unit(&v, 1, 3);
	send_unit(&v, 1, 4);
	CHECK(s.frames == 1);

	/* frame 2 senza la sorgente 1: ricostruita con la FEC */
	send_unit(&v, 2, 0);
	send_unit(&v, 2, 3);
	send_unit(&v, 2, 2);
	CHECK(s.frames == 2 && s.fec_frames == 1);
	CHECK(s.au_len == g_expected_len && memcmp(s.au, g_expected_au, g_expected_len) == 0);

	/* frame 3 mai arrivato: segnalato quando inizia il 4 */
	send_unit(&v, 4, 1);
	CHECK(s.corrupts == 1 && s.c_start == 3 && s.c_end == 3);
	send_unit(&v, 4, 0);
	send_unit(&v, 4, 4); /* ultima unità (parità): completa il frame con la FEC */
	CHECK(s.frames == 3 && s.last_frame == 4 && s.fec_frames == 2);

	/* frame 5 incompleto (2 unità su 3) quando inizia il 6 */
	send_unit(&v, 5, 0);
	send_unit(&v, 5, 1);
	send_unit(&v, 6, 0);
	CHECK(s.corrupts == 2 && s.c_start == 5 && s.c_end == 5 && v.frames_lost == 2); /* 3 saltato + 5 */
	send_unit(&v, 6, 1);
	send_unit(&v, 6, 2);
	CHECK(s.frames == 4 && s.last_frame == 6);

	/* arriva l'ultima unità ma il frame non è ricostruibile: segnalato subito */
	send_unit(&v, 7, 0);
	send_unit(&v, 7, 4);
	CHECK(s.corrupts == 3 && s.c_start == 7 && s.c_end == 7 && v.frames_lost == 3);

	/* pacchetto in ritardo di un frame passato */
	uint32_t late = v.packets_late;
	send_unit(&v, 2, 1);
	CHECK(v.packets_late == late + 1 && s.frames == 4);

	/* numerazione dei frame che si riavvolge a 16 bit */
	send_unit(&v, 8, 0);
	send_unit(&v, 8, 1);
	send_unit(&v, 8, 2);
	CHECK(s.frames == 5);
	v.last_complete = 0xffff;
	v.frame = 0xffff;
	send_unit(&v, 0, 0);
	send_unit(&v, 0, 1);
	send_unit(&v, 0, 2);
	CHECK(s.frames == 6 && s.last_frame == 0 && s.corrupts == 3);
	dw_video_free(&v);

	/* frame 1 (IDR) perso del tutto: il primo frame visto chiede {1, F-1} */
	memset(&s, 0, sizeof(s));
	CHECK(dw_video_init(&v, on_frame, on_corrupt, &s) == DW_OK);
	send_unit(&v, 3, 0);
	CHECK(s.corrupts == 1 && s.c_start == 1 && s.c_end == 2);
	dw_video_free(&v);
}

/* Input ostili: datagrammi casuali (seme fisso) ai parser che ricevono dati dalla
 * rete. Non devono andare in crash né consegnare frame da pacchetti assurdi. */
static uint32_t xs_state = 0x12345678u;
static uint32_t xs(void)
{
	xs_state ^= xs_state << 13;
	xs_state ^= xs_state >> 17;
	xs_state ^= xs_state << 5;
	return xs_state;
}

#include "dw/audio.h"
#include "dw/proto.h"
#include "dw/takion.h"

TEST(test_hostile_input)
{
	static uint8_t pkt[1600];
	video_sink vs;
	memset(&vs, 0, sizeof(vs));
	dw_video v;
	CHECK(dw_video_init(&v, on_frame, on_corrupt, &vs) == DW_OK);
	dw_audio a;
	dw_audio_init(&a, NULL, NULL);
	int pb_fields = 0;
	for (int it = 0; it < 30000; it++) {
		size_t len = xs() % sizeof(pkt);
		for (size_t i = 0; i < len; i++)
			pkt[i] = (uint8_t)xs();
		if (it & 1) {
			/* intestazione AV plausibile con campi estremi */
			pkt[0] = (it & 2) ? 0x02 : 0x12;
			size_t off = 0x15 + ((pkt[0] & 0x10) ? 3 : 0);
			dw_video_packet(&v, pkt, len, off < len ? off : len);
			pkt[0] = 0x03;
			pkt[9] = 0x05;
			dw_audio_packet(&a, pkt, len, 0x14 < len ? 0x14 : len);
		}
		dw_takion_ctrl c;
		if (dw_takion_parse_ctrl(pkt, len, &c) == DW_OK) {
			dw_takion_data d;
			uint32_t t, ar, tsn;
			uint8_t cookie[32];
			dw_takion_parse_data(&c, &d);
			dw_takion_parse_data_ack(&c, &t);
			dw_takion_parse_init_ack(&c, &t, &ar, &tsn, cookie);
		}
		dw_pb_reader r;
		dw_pb_field f;
		dw_pbr_init(&r, pkt, len);
		while (dw_pbr_next(&r, &f) == 1)
			pb_fields++;
	}
	CHECK(pb_fields > 0);
	CHECK(v.packets_bad > 0 && a.packets_bad > 0);
	dw_video_free(&v);
}

/* Statistiche per la CONGESTION: riportate alla chiusura del frame, contando
 * anche le unità FEC arrivate dopo la consegna (rete perfetta = 0 perse). */
typedef struct {
	uint32_t rx, lost;
} stats_sink;

static void on_stats(void *user, uint32_t received, uint32_t lost)
{
	stats_sink *s = (stats_sink *)user;
	s->rx += received;
	s->lost += lost;
}

TEST(test_video_stats)
{
	build_frame_units();
	stats_sink st;
	memset(&st, 0, sizeof(st));
	dw_video v;
	CHECK(dw_video_init(&v, NULL, NULL, &st) == DW_OK);
	dw_video_set_stats_cb(&v, on_stats);
	/* rete perfetta: 3 frame con tutte le 5 unità */
	for (uint16_t f = 1; f <= 3; f++)
		for (unsigned u = 0; u < VK + VM; u++)
			send_unit(&v, f, u);
	send_unit(&v, 4, 0); /* chiude il frame 3 */
	CHECK(st.rx == 15 && st.lost == 0);
	/* un'unità persa per frame (la sorgente 1): ricostruita dalla FEC, ma contata */
	memset(&st, 0, sizeof(st));
	for (unsigned u = 1; u < VK + VM; u++)
		send_unit(&v, 4, u);
	for (uint16_t f = 5; f <= 6; f++)
		for (unsigned u = 0; u < VK + VM; u++)
			if (u != 1)
				send_unit(&v, f, u);
	send_unit(&v, 7, 0);
	CHECK(st.rx == 5 + 4 + 4 && st.lost == 0 + 1 + 1);
	CHECK(v.frames_fec == 2 && v.frames_lost == 0);
	dw_video_free(&v);
}

/* Cause dei frame persi, unità grezze e unità arrivate dopo il frame perso (registro) */
TEST(test_video_loss_causes)
{
	build_frame_units();
	stats_sink st;
	memset(&st, 0, sizeof(st));
	dw_video v;
	CHECK(dw_video_init(&v, NULL, NULL, &st) == DW_OK);
	dw_video_set_stats_cb(&v, on_stats);
	for (unsigned u = 0; u < VK + VM; u++) /* frame 1 completo */
		send_unit(&v, 1, u);
	send_unit(&v, 2, 0);     /* frame 2: una sola unità... */
	send_unit(&v, 3, 0);     /* ...chiuso dal frame 3 */
	CHECK(v.lost_new_frame == 1 && v.frames_lost == 1);
	send_unit(&v, 3, 4);     /* ultima unità con 2 unità su k=3: perso subito */
	CHECK(v.lost_last_unit == 1 && v.frames_lost == 2 && v.failed);
	send_unit(&v, 3, 1);     /* una mancante arriva dopo (riordino): ora le unità sono k */
	CHECK(v.units_after_fail == 1 && v.lost_reordered == 0); /* si conta alla chiusura */
	for (unsigned u = 0; u < VK + VM; u++) /* frame 4 mai arrivato, frame 5 completo */
		send_unit(&v, 5, u);
	CHECK(v.lost_skipped == 1 && v.frames_lost == 3 && !v.failed);
	CHECK(v.lost_reordered == 1); /* il frame 3, chiuso con 3 unità su k=3; il 2 no (1 unità) */
	send_unit(&v, 6, 0); /* chiude il frame 5 */
	CHECK(v.lost_fec == 0 && v.lost_padding == 0);
	CHECK(v.lost_new_frame + v.lost_last_unit + v.lost_skipped == v.frames_lost);
	/* unità grezze dei frame chiusi (1, 2, 3, 5): le stesse mandate alla CONGESTION */
	CHECK(v.units_received == 5 + 1 + 3 + 5 && v.units_lost == 0 + 4 + 2 + 0);
	CHECK(st.rx == v.units_received && st.lost == v.units_lost);
	dw_video_free(&v);
}

/* Una sequenza con frame completi, unità FEC dopo la consegna, doppioni, frame
 * vecchi e un frame perso; restituisce statistiche e conteggi del ricevitore. */
typedef struct {
	uint32_t rx, lost, frames_ok, frames_fec, frames_lost, packets, late, bad, delivered;
} video_run;

static int g_delivered;
static void on_frame_count(void *user, const uint8_t *au, size_t len, uint16_t frame, bool fec)
{
	(void)user, (void)au, (void)len, (void)frame, (void)fec;
	g_delivered++;
}

static video_run run_sequence(bool use_skip)
{
	build_frame_units();
	stats_sink st;
	memset(&st, 0, sizeof(st));
	dw_video v;
	g_delivered = 0;
	g_use_skip = use_skip;
	g_skipped = 0;
	g_header_only = 0;
	dw_video_init(&v, on_frame_count, NULL, &st);
	dw_video_set_stats_cb(&v, on_stats);
	for (uint16_t f = 1; f <= 3; f++) /* completi: le 2 FEC arrivano dopo la consegna */
		for (unsigned u = 0; u < VK + VM; u++)
			send_unit(&v, f, u);
	send_unit(&v, 3, 4);     /* doppione dopo la consegna */
	send_unit(&v, 4, 0);
	send_unit(&v, 4, 0);     /* doppione prima della consegna */
	send_unit(&v, 2, 1);     /* frame vecchio */
	send_unit(&v, 4, 2);
	send_unit(&v, 4, 3);     /* sorgente 1 persa: ricostruito con la FEC */
	send_unit(&v, 4, 4);     /* FEC dopo la consegna */
	send_unit(&v, 5, 0);     /* frame 5: solo un'unità, poi il 6 lo chiude come perso */
	for (unsigned u = 0; u < VK + VM; u++)
		send_unit(&v, 6, u);
	send_unit(&v, 7, 0);
	video_run r = {st.rx, st.lost, v.frames_ok, v.frames_fec, v.frames_lost, v.packets, v.packets_late,
	               v.packets_bad, (uint32_t)g_delivered};
	dw_video_free(&v);
	g_use_skip = false;
	return r;
}

TEST(test_video_unneeded)
{
	video_run a = run_sequence(false), b = run_sequence(true);
	/* stesso risultato per i frame e per le statistiche mandate alla console */
	CHECK(memcmp(&a, &b, sizeof(a)) == 0);
	CHECK(a.delivered == 5 && a.frames_lost == 1);
	/* solo intestazione (verificati, non decifrati): le FEC arrivate dopo la
	 * consegna, 2 x 3 frame + 1 del frame 4 + 2 del frame 6; buttati: il doppione
	 * dopo la consegna, il doppione prima, il frame vecchio */
	CHECK(g_header_only == 6 + 1 + 2);
	CHECK(g_skipped == 3);
	/* pacchetti falsi al posto delle FEC dopo la consegna: senza la verifica non
	 * cambiano i conti per la console (ricevute meno, perse di più) */
	g_forge = true;
	video_run f = run_sequence(true);
	g_forge = false;
	CHECK(f.delivered == a.delivered && f.frames_lost == a.frames_lost);
	CHECK(f.rx < a.rx && f.lost > a.lost);
}

/* Frame di 300 unità (280 sorgenti e 20 di FEC) senza la sorgente 270 (controllo 1.0, A7): oltre la 256ª unità la FEC
 * non ripara, quindi il frame è perso e non va consegnato con i dati vecchi. Lo stesso frame intero si consegna. */
static void send_big(dw_video *v, uint16_t frame, unsigned unit)
{
	enum { K = 280, M = 20 };
	uint8_t p[0x15 + 16];
	memset(p, 0, sizeof(p));
	p[0] = 0x02;
	p[3] = (uint8_t)(frame >> 8);
	p[4] = (uint8_t)frame;
	uint32_t d = (uint32_t)unit << 21 | (uint32_t)(K + M - 1) << 10 | M;
	p[5] = (uint8_t)(d >> 24);
	p[6] = (uint8_t)(d >> 16);
	p[7] = (uint8_t)(d >> 8);
	p[8] = (uint8_t)d;
	p[9] = 0x03;
	memset(p + 0x17, (int)(unit & 0x7f) + 1, 14); /* i primi due byte: riempimento 0 */
	dw_video_packet(v, p, sizeof(p), 0x15);
}

TEST(test_video_oltre_256)
{
	static dw_video v;
	stats_sink st;
	memset(&st, 0, sizeof(st));
	CHECK(dw_video_init(&v, NULL, NULL, &st) == DW_OK);
	for (unsigned u = 0; u < 300; u++)
		send_big(&v, 1, u);
	send_big(&v, 2, 0); /* chiude il frame 1 */
	CHECK(v.frames_ok == 1 && v.frames_lost == 0);
	for (unsigned u = 0; u < 300; u++)
		if (u != 270)
			send_big(&v, 3, u);
	send_big(&v, 4, 0);
	CHECK(v.frames_ok == 1); /* prima della correzione: 2, con i dati del frame 1 al posto della 270 */
	CHECK(v.frames_lost >= 2); /* il 2 (una sola unità) e il 3 */
	dw_video_free(&v);
}
