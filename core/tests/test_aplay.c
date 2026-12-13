/* SPDX-License-Identifier: AGPL-3.0-or-later
 * Riproduzione dell'audio di gioco (dw/aplay.h) con PCM sintetico al posto di libopus:
 * "decodificare" il frame i vuol dire generare il segnale nei suoi 480 campioni. Segnali:
 * sinusoidi vicine a 100 Hz, 1 kHz e 8 kHz (125, 1050 e 8050 Hz: un frame non contiene un
 * numero intero di periodi, così togliere un frame è un salto vero; con 100, 1000 e 8000 Hz
 * esatti uno scarto non si vedrebbe) e rumore. Il PLC continua il segnale con un guadagno
 * che scende. Come libopus, il decoder raccorda in 120 campioni (la sovrapposizione MDCT di
 * 2,5 ms) il seguito di quello che ha decodificato per ultimo col frame nuovo: dopo un PLC e
 * anche quando un frame è stato saltato senza dirglielo (scarto del modo 0).
 * Arrivi come nell'analisi del 2026-12-10: un frame ogni 10 ms con un po' di variazione,
 * pause del Wi-Fi di 30-100 ms (in media ogni 6,4 s in casa, 4,1 s via PSN), qualche frame
 * perso (segnalato all'arrivo del successivo); in più deriva fra gli orologi e salti stabili
 * del ritardo di rete (revisione del 2026-12-10). Il confronto fra i modi usa la posizione
 * d'uscita esatta di ogni frame: (blocco + 1) · DW_APLAY_GRAIN − pend_off − pend_skip dopo il
 * blocco in cui è stato prelevato. Con DW_APLAY_SIM=1 nell'ambiente stampa i numeri delle
 * simulazioni lunghe.
 */
#include "dw/aplay.h"
#include "dwtest.h"

#include <math.h>
#include <stdlib.h>

#define PI_D 3.14159265358979323846
#define FS 480
#define AMP 12000.0
#define MAX_ARR 200000             /* arrivi (33 minuti) */
#define OUT_CAP (48000 * 20)       /* campioni stereo registrati (20 s) */

enum { SIG_NONE, SIG_LOW, SIG_MID, SIG_HIGH, SIG_NOISE, SIG_COUNT };
static const double k_freq[SIG_COUNT] = {0, 125.0, 1050.0, 8050.0, 0};

static double sig_at(int sig, uint64_t t, int ch)
{
	if (sig == SIG_NOISE) {
		uint32_t h = (uint32_t)(t * 2u + (uint64_t)ch) * 2654435761u;
		h ^= h >> 15;
		h *= 2246822519u;
		h ^= h >> 13;
		return ((double)(h & 0xFFFF) / 32767.5 - 1.0) * AMP * 0.7;
	}
	return AMP * sin(2.0 * PI_D * k_freq[sig] * (double)t / 48000.0 + (ch ? 1.0 : 0.0));
}

static int16_t clip16(double v)
{
	v = v > 32767.0 ? 32767.0 : v < -32768.0 ? -32768.0 : v;
	return (int16_t)lrint(v);
}

/* ------------------------------------------------------------ decoder e arrivi sintetici */

typedef struct {
	uint64_t t_us;
	uint32_t idx;
	bool lost;
} arrival;

typedef struct {
	int sig;
	uint64_t now;
	bool started;   /* il decoder ha già prodotto qualcosa */
	uint32_t pos;   /* frame che il PLC (o il raccordo) continua */
	double gain;    /* guadagno del PLC (1 dopo un frame vero) */
	bool after_plc;
	unsigned calls, calls_max; /* chiamate al decoder nel blocco, il massimo */
	unsigned block;
	int32_t age[65536]; /* per seq: età al prelievo in µs, -1 = mai suonato */
	uint16_t order[MAX_ARR]; /* seq suonati, in ordine */
	unsigned first_block;    /* blocco del primo prelievo di un frame vero */
	unsigned n_order;
	/* posizione d'uscita esatta per frame (indice degli arrivi, senza giri), -1 = mai */
	int64_t pos_of[MAX_ARR];
	uint16_t seq0, last_seq;
	uint32_t last_idx;
	bool have_idx, took;
	uint32_t took_idx;
	unsigned shadow_diff; /* modo 0: prelievi in cui l'ombra non coincide (atteso 0) */
	unsigned left;        /* frame rimasti in coda alla fine */
	dw_aplay_stats snap[2]; /* contatori ai blocchi g_snap_at */
	bool record;
	int16_t out[OUT_CAP * 2];
	unsigned out_n;
} sim;

static dw_aplay g_p;
static sim g_s0, g_s1;
static arrival g_arr[MAX_ARR];
static unsigned g_snap_at[2] = {~0u, ~0u}; /* blocchi a cui copiare i contatori in sim.snap */

static void wr32(uint8_t *p, uint32_t v)
{
	p[0] = (uint8_t)v;
	p[1] = (uint8_t)(v >> 8);
	p[2] = (uint8_t)(v >> 16);
	p[3] = (uint8_t)(v >> 24);
}

static uint32_t rd32(const uint8_t *p)
{
	return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

static void synth(int sig, uint32_t idx, int16_t *pcm, unsigned n, double g0, double g1)
{
	if (sig == SIG_NONE) {
		memset(pcm, 0, (size_t)n * 2 * sizeof(int16_t));
		return;
	}
	uint64_t t0 = (uint64_t)idx * FS;
	for (unsigned i = 0; i < n; i++) {
		double g = g0 + (g1 - g0) * (double)i / n;
		pcm[i * 2] = clip16(g * sig_at(sig, t0 + i, 0));
		pcm[i * 2 + 1] = clip16(g * sig_at(sig, t0 + i, 1));
	}
}

/* raccordo del decoder: dal seguito c (frame che il decoder continuava) al frame vero pcm */
static void join120(int16_t *pcm, const int16_t *c)
{
	for (unsigned i = 0; i < 120; i++) {
		double v = ((double)i + 0.5) / 120.0;
		pcm[i * 2] = clip16(c[i * 2] * (1.0 - v) + pcm[i * 2] * v);
		pcm[i * 2 + 1] = clip16(c[i * 2 + 1] * (1.0 - v) + pcm[i * 2 + 1] * v);
	}
}

static int sim_decode(void *user, const uint8_t *data, int len, int16_t *pcm, int max)
{
	sim *s = (sim *)user;
	s->calls++;
	if (data) {
		if (len != 8 || max < FS)
			return -4; /* come OPUS_INVALID_PACKET */
		uint32_t idx = rd32(data);
		synth(s->sig, idx, pcm, FS, 1.0, 1.0);
		if (s->started && (s->after_plc || idx != s->pos) && s->sig != SIG_NONE) {
			/* raccordo di libopus: dal seguito del PLC, o del frame dopo l'ultimo
			 * decodificato se uno è stato saltato senza dirlo al decoder */
			int16_t c[120 * 2];
			synth(s->sig, s->pos, c, 120, s->gain, s->gain);
			join120(pcm, c);
		}
		s->started = true;
		s->pos = idx + 1;
		s->gain = 1.0;
		s->after_plc = false;
		return FS;
	}
	double g1 = s->gain * 0.8;
	synth(s->sig, s->pos, pcm, (unsigned)max, s->gain, g1);
	s->started = true;
	s->gain = g1;
	s->pos++;
	s->after_plc = true;
	return max;
}

static uint64_t sim_now(void *user)
{
	return ((sim *)user)->now;
}

static void sim_on_play(void *user, uint16_t seq, uint64_t age)
{
	sim *s = (sim *)user;
	if (s->n_order == 0)
		s->first_block = s->block;
	s->age[seq] = (int32_t)age;
	if (s->n_order < MAX_ARR)
		s->order[s->n_order++] = seq;
	/* indice degli arrivi senza giri della numerazione */
	uint32_t idx = s->have_idx ? s->last_idx + (uint32_t)(int32_t)(int16_t)(uint16_t)(seq - s->last_seq)
	                           : (uint32_t)(uint16_t)(seq - s->seq0);
	s->have_idx = true;
	s->last_idx = idx;
	s->last_seq = seq;
	s->took = true;
	s->took_idx = idx;
}

/* Tutta la partita: blocchi da 4 ms preparati a k * 4 ms, frame accodati al loro arrivo.
 * mode_flip > 0: il modo si inverte ogni mode_flip blocchi; tail_us: quanto si va avanti dopo
 * l'ultimo arrivo (oltre 100 ms la partita finisce con PLC e silenzio). */
static void sim_run(sim *s, int sig, const arrival *a, unsigned na, uint16_t seq0, int mode, unsigned mode_flip,
                    uint64_t tail_us, dw_aplay_stats *st_out)
{
	dw_aplay_io io = {sim_decode, NULL, NULL, sim_now, sim_on_play, s};
	CHECK(dw_aplay_init(&g_p, &io, FS, 2, mode));
	s->sig = sig;
	s->started = false;
	s->pos = 0;
	s->gain = 1.0;
	s->after_plc = false;
	s->calls_max = 0;
	s->n_order = 0;
	s->out_n = 0;
	s->seq0 = seq0;
	s->have_idx = false;
	s->shadow_diff = 0;
	for (unsigned i = 0; i < 65536; i++)
		s->age[i] = -1;
	for (unsigned i = 0; i < na && i < MAX_ARR; i++)
		s->pos_of[i] = -1;
	uint64_t end = (na ? a[na - 1].t_us : 0) + tail_us;
	unsigned ai = 0;
	int16_t blk[DW_APLAY_GRAIN * 2];
	for (unsigned k = 0; (uint64_t)k * 4000 <= end; k++) {
		while (ai < na && a[ai].t_us <= (uint64_t)k * 4000) {
			uint8_t pl[8] = {0};
			wr32(pl, a[ai].idx);
			s->now = a[ai].t_us; /* arrivo vero, non quello del blocco */
			dw_aplay_push(&g_p, a[ai].lost ? NULL : pl, sizeof(pl), (uint16_t)(a[ai].idx + seq0));
			ai++;
		}
		if (mode_flip && k % mode_flip == 0 && k > 0)
			dw_aplay_set_mode(&g_p, g_p.mode_req == DW_APLAY_MODE_NEW ? DW_APLAY_MODE_OLD : DW_APLAY_MODE_NEW);
		s->now = (uint64_t)k * 4000;
		s->block = k;
		s->calls = 0;
		s->took = false;
		dw_aplay_block(&g_p, blk);
		if (s->took) {
			/* un prelievo al massimo per blocco (480 > 192): inizio del frame nell'uscita */
			int64_t at = (int64_t)(k + 1) * DW_APLAY_GRAIN - g_p.pend_off - g_p.pend_skip;
			if (s->took_idx < MAX_ARR)
				s->pos_of[s->took_idx] = at;
			/* modo 0 senza cambi: l'ombra deve prendere le stesse decisioni */
			if (mode == DW_APLAY_MODE_OLD && !mode_flip &&
			    (g_p.sh.last_seq != s->last_seq || (int64_t)g_p.sh.last_pos != at))
				s->shadow_diff++;
		}
		if (s->calls > s->calls_max)
			s->calls_max = s->calls;
		if (s->record && s->out_n + DW_APLAY_GRAIN <= OUT_CAP) {
			memcpy(s->out + s->out_n * 2, blk, sizeof(blk));
			s->out_n += DW_APLAY_GRAIN;
		}
		for (unsigned j = 0; j < 2; j++)
			if (k == g_snap_at[j])
				s->snap[j] = g_p.st;
	}
	s->left = g_p.count;
	*st_out = g_p.st;
}

static uint32_t rnd_u(uint32_t *s)
{
	*s = *s * 1664525u + 1013904223u;
	return *s;
}

static double rnd(uint32_t *s)
{
	return rnd_u(s) / 4294967296.0;
}

typedef struct {
	const char *name;
	unsigned seconds;
	double gap_ms, pmin, pmax, pexp; /* pause: distanza media, durata minima e massima, forma */
	double base, jit;                /* ritardo di base e variazione (ms) */
	double loss;                     /* frame persi in rete */
	double ppm;                      /* deriva: + la PS5 manda più in fretta, - la PSVITA suona più in fretta */
	double step_at_ms, step_ms;      /* da step_at_ms il ritardo di rete sale di step_ms e resta */
} scen;

/* Arrivi: frame i a i*10 (con la deriva) + base + variazione; dentro una pausa arriva alla
 * fine della pausa. Un frame perso si segnala all'arrivo del successivo. Fase ph_ms: dove
 * cadono i prelievi rispetto agli arrivi. */
static unsigned gen_arrivals(const scen *sc, uint32_t seed, double ph_ms, arrival *out)
{
	static double ps[16384], pd[16384];
	uint32_t r = seed, rl = seed ^ 0x5bd1e995u;
	unsigned n = sc->seconds * 100;
	if (n > MAX_ARR)
		n = MAX_ARR;
	unsigned np = 0;
	double t = 1000.0;
	while (sc->gap_ms > 0 && t < n * 10.0 && np < 16384) {
		t += -log(1.0 - rnd(&r)) * sc->gap_ms;
		ps[np] = t;
		pd[np] = sc->pmin + pow(rnd(&r), sc->pexp) * (sc->pmax - sc->pmin);
		np++;
	}
	double last = 0;
	unsigned lo = 0;
	for (unsigned i = 0; i < n; i++) {
		double send = i * 10.0 * (1.0 - sc->ppm * 1e-6);
		double x = send + sc->base + rnd(&r) * sc->jit;
		if (sc->step_ms != 0 && send >= sc->step_at_ms)
			x += sc->step_ms;
		while (lo < np && ps[lo] + sc->pmax < x)
			lo++;
		for (unsigned j = lo; j < np && ps[j] <= x; j++) {
			if (x < ps[j] + pd[j]) {
				x = ps[j] + pd[j] + rnd(&r) * 0.5;
				break;
			}
		}
		if (x < last)
			x = last;
		last = x;
		out[i].t_us = (uint64_t)((x + ph_ms) * 1000.0);
		out[i].idx = i;
		out[i].lost = false;
	}
	for (unsigned i = 0; i + 1 < n; i++) {
		if (rnd(&rl) < sc->loss) {
			out[i].lost = true;
			out[i].t_us = out[i + 1].t_us;
		}
	}
	return n;
}

/* ------------------------------------------------------------ gradini */

TEST(test_aplay_step)
{
	static int16_t buf[4096 * 2];
	/* segnali continui tagliati in un punto qualunque: mai un gradino (100 Hz, 1 kHz e 8 kHz
	 * esatti, 8 kHz forte: differenze di ~10000 a ogni campione, che una soglia fissa
	 * scambierebbe per salti) */
	const double freqs[] = {100.0, 1000.0, 8000.0, 125.0, 1050.0, 8050.0};
	const double amps[] = {1000.0, 10000.0, 30000.0};
	unsigned false_alarms = 0, cuts = 0;
	for (unsigned f = 0; f < 6; f++) {
		for (unsigned a = 0; a < 3; a++) {
			for (unsigned i = 0; i < 4096; i++) {
				buf[i * 2] = clip16(amps[a] * sin(2 * PI_D * freqs[f] * i / 48000.0));
				buf[i * 2 + 1] = clip16(amps[a] * sin(2 * PI_D * freqs[f] * i / 48000.0 + 1.0));
			}
			for (unsigned cut = 20; cut < 4000; cut += 37) {
				cuts++;
				false_alarms += dw_aplay_step(buf + (cut - 16) * 2, 16, buf + cut * 2, 16);
			}
		}
	}
	/* rumore forte */
	for (unsigned i = 0; i < 4096; i++) {
		buf[i * 2] = clip16(sig_at(SIG_NOISE, i, 0) * 2.5);
		buf[i * 2 + 1] = clip16(sig_at(SIG_NOISE, i, 1) * 2.5);
	}
	for (unsigned cut = 20; cut < 4000; cut++) {
		cuts++;
		false_alarms += dw_aplay_step(buf + (cut - 16) * 2, 16, buf + cut * 2, 16);
	}
	CHECK(false_alarms == 0);
	CHECK(cuts > 5000);
	/* salti veri: 125 Hz con un quarto di periodo saltato, 1050 Hz con mezzo periodo */
	int16_t a[16 * 2], b[16 * 2];
	unsigned hits = 0, tries = 0;
	for (unsigned ph = 0; ph < 64; ph++) {
		double t0 = ph * 7.3;
		for (unsigned i = 0; i < 16; i++) {
			a[i * 2] = clip16(AMP * sin(2 * PI_D * 125.0 * (t0 + i) / 48000.0));
			a[i * 2 + 1] = clip16(AMP * sin(2 * PI_D * 125.0 * (t0 + i) / 48000.0 + 1.0));
			double t1 = t0 + 16 + 96; /* 96 campioni = un quarto di periodo */
			b[i * 2] = clip16(AMP * sin(2 * PI_D * 125.0 * (t1 + i) / 48000.0));
			b[i * 2 + 1] = clip16(AMP * sin(2 * PI_D * 125.0 * (t1 + i) / 48000.0 + 1.0));
		}
		tries++;
		hits += dw_aplay_step(a, 16, b, 16);
		for (unsigned i = 0; i < 16; i++) {
			a[i * 2] = clip16(AMP * sin(2 * PI_D * 1050.0 * (t0 + i) / 48000.0));
			a[i * 2 + 1] = clip16(AMP * sin(2 * PI_D * 1050.0 * (t0 + i) / 48000.0 + 1.0));
			double t1 = t0 + 16 + 48000.0 / 1050.0 / 2.0;
			b[i * 2] = clip16(AMP * sin(2 * PI_D * 1050.0 * (t1 + i) / 48000.0));
			b[i * 2 + 1] = clip16(AMP * sin(2 * PI_D * 1050.0 * (t1 + i) / 48000.0 + 1.0));
		}
		tries++;
		hits += dw_aplay_step(a, 16, b, 16);
	}
	CHECK(hits == tries);
	/* dal silenzio: un attacco forte è un gradino, uno sotto il fondo (~ -42 dBFS) no */
	memset(a, 0, sizeof(a));
	for (unsigned i = 0; i < 16; i++) {
		b[i * 2] = clip16(8000.0 * cos(2 * PI_D * 300.0 * i / 48000.0));
		b[i * 2 + 1] = b[i * 2];
	}
	CHECK(dw_aplay_step(a, 16, b, 16));
	for (unsigned i = 0; i < 16; i++)
		b[i * 2] = b[i * 2 + 1] = (int16_t)(b[i * 2] / 80);
	CHECK(!dw_aplay_step(a, 16, b, 16));
	CHECK(!dw_aplay_step(a, 1, b, 16)); /* troppo poco prima del confine */
}

/* ------------------------------------------------------------ età al prelievo */

TEST(test_aplay_age_pct)
{
	static dw_aplay_stats a, b;
	memset(&a, 0, sizeof(a));
	memset(&b, 0, sizeof(b));
	uint32_t o[3];
	CHECK(!dw_aplay_age_pct(&a, NULL, o));
	/* 10 frame: 3 a 18,2 ms, 6 a 20,1 ms, 1 a 31 ms */
	a.age_hist[36] = 3;
	a.age_hist[40] = 6;
	a.age_hist[62] = 1;
	a.age_n = 10;
	CHECK(dw_aplay_age_pct(&a, NULL, o));
	CHECK(o[0] == 18000 && o[1] == 20000 && o[2] == 20000);
	/* differenza fra due istantanee: solo i frame del secondo */
	b = a;
	a.age_hist[62] += 9;
	a.age_hist[90] += 1;
	a.age_n += 10;
	CHECK(dw_aplay_age_pct(&a, &b, o));
	CHECK(o[0] == 31000 && o[1] == 31000 && o[2] == 31000);
	a.age_hist[90] += 9;
	a.age_n += 9;
	CHECK(dw_aplay_age_pct(&a, &b, o));
	CHECK(o[0] == 31000 && o[1] == 45000 && o[2] == 45000);
	/* oltre l'ultima fascia */
	memset(&a, 0, sizeof(a));
	a.age_hist[DW_APLAY_AGE_BINS - 1] = 1;
	a.age_n = 1;
	CHECK(dw_aplay_age_pct(&a, NULL, o) && o[0] == (DW_APLAY_AGE_BINS - 1) * DW_APLAY_AGE_BIN_US);
}

/* ------------------------------------------------------------ rampe e silenzi */

static uint16_t ramp_w(unsigned i, unsigned l)
{
	double s = sin(PI_D / 2 * ((double)i + 0.5) / l);
	return (uint16_t)(s * s * 32768.0 + 0.5);
}

static uint16_t fade_w(unsigned i, unsigned l)
{
	double c = cos(PI_D / 2 * ((double)i + 0.5) / l);
	return (uint16_t)(c * c * 32768.0 + 0.5);
}

static int q15t(int x, unsigned g)
{
	return (x * (int)g + 16384) >> 15;
}

/* primo campione (stereo) diverso da zero da from */
static unsigned first_nonzero(const int16_t *o, unsigned n, unsigned from)
{
	for (unsigned i = from; i < n; i++)
		if (o[i * 2] || o[i * 2 + 1])
			return i;
	return n;
}

/* inizio di almeno len campioni a zero di fila da from */
static unsigned zero_run(const int16_t *o, unsigned n, unsigned from, unsigned len)
{
	unsigned run = 0;
	for (unsigned i = from; i < n; i++) {
		run = (o[i * 2] || o[i * 2 + 1]) ? 0 : run + 1;
		if (run == len)
			return i + 1 - len;
	}
	return n;
}

TEST(test_aplay_fades)
{
	/* frame ogni 10 ms, una pausa di 250 ms a 1 s (10 PLC, silenzio, ripartenza), 3 s */
	static arrival a[400];
	unsigned n = 300;
	for (unsigned i = 0; i < n; i++) {
		double t = 3.0 + i * 10.0;
		if (t >= 1000.0 && t < 1250.0)
			t = 1250.0;
		a[i].t_us = (uint64_t)(t * 1000.0);
		a[i].idx = i + 1; /* 125 Hz: il frame 1 parte a un quarto di periodo, non da zero */
		a[i].lost = false;
	}
	for (int sig = SIG_LOW; sig <= SIG_NOISE; sig++) {
		dw_aplay_stats st0, st1;
		g_s0.record = g_s1.record = true;
		sim_run(&g_s0, sig, a, n, 0, DW_APLAY_MODE_OLD, 0, 0, &st0);
		sim_run(&g_s1, sig, a, n, 0, DW_APLAY_MODE_NEW, 0, 0, &st1);
		CHECK(g_s0.calls_max <= 1 && g_s1.calls_max <= 1);
		CHECK(g_s0.out_n == g_s1.out_n);
		/* stesse decisioni: stessi frame, nello stesso ordine */
		CHECK(g_s0.n_order == g_s1.n_order);
		CHECK(memcmp(g_s0.order, g_s1.order, g_s0.n_order * sizeof(uint16_t)) == 0);
		CHECK(st0.plc_to_silence == 1 && st1.plc_to_silence == 1);
		CHECK(st0.fade_ins == 0 && st0.fade_outs == 0);
		CHECK(st1.fade_ins == 2 && st1.fade_outs == 1);
		CHECK(st1.behind == 0 && st1.aligns == 0);
		CHECK(st1.steps == 0);
		if (sig == SIG_LOW || sig == SIG_MID)
			CHECK(st0.steps >= 2); /* fine netta del PLC e ripartenza netta (a 8 kHz e nel rumore il
			                       * rilevatore non li vede: gli acuti hanno già differenze grandi) */
		const int16_t *o0 = g_s0.out, *o1 = g_s1.out;
		unsigned on = g_s0.out_n;
		unsigned s0 = g_s0.first_block * DW_APLAY_GRAIN;
		unsigned e = zero_run(o0, on, s0, FS);   /* silenzio dopo il 10° PLC */
		unsigned s1 = first_nonzero(o0, on, e); /* ripartenza */
		CHECK(s0 > 0 && e > s0 + 10 * FS && s1 < on && s1 % DW_APLAY_GRAIN == 0);
		unsigned bad = 0;
		for (unsigned i = 0; i < on; i++) {
			for (unsigned c = 0; c < 2; c++) {
				int x0 = o0[i * 2 + c], want = x0;
				if (i >= s0 && i < s0 + DW_APLAY_FADE_IN)
					want = q15t(x0, ramp_w(i - s0, DW_APLAY_FADE_IN)); /* salita all'avvio */
				else if (i >= e - FS && i < e)
					want = q15t(x0, fade_w(i - (e - FS), FS)); /* discesa sul 10° PLC */
				else if (i >= s1 && i < s1 + DW_APLAY_FADE_IN)
					want = q15t(x0, ramp_w(i - s1, DW_APLAY_FADE_IN)); /* salita alla ripartenza */
				if (o1[i * 2 + c] != want)
					bad++;
			}
		}
		CHECK(bad == 0);
		/* la discesa arriva a zero e il silenzio dopo è zero esatto */
		CHECK(o1[(e - 1) * 2] == 0 && o1[(e - 1) * 2 + 1] == 0);
		CHECK(zero_run(o1, on, e - 1, FS) == e - 1);
	}
	g_s0.record = g_s1.record = false;
}

/* ------------------------------------------------------------ dissolvenze sugli scarti */

/* Modo 0 e modo 1 con le stesse decisioni (niente frame stale): stessi frame allo stesso
 * campione d'uscita. Dopo uno scarto il modo 0 dà N col raccordo del decoder (libopus salta
 * D senza saperlo: dal seguito di D a N in 120 campioni), il modo 1 N intero (il decoder ha
 * visto D) con la dissolvenza da D nei primi DW_APLAY_XFADE campioni; più la salita
 * all'avvio. */
static unsigned check_xfades(int sig, unsigned *drops)
{
	const sim *s0 = &g_s0, *s1 = &g_s1;
	unsigned bad = 0;
	*drops = 0;
	if (s0->n_order != s1->n_order || memcmp(s0->order, s1->order, s0->n_order * sizeof(uint16_t)) != 0 ||
	    s0->first_block != s1->first_block)
		return 1000000;
	unsigned base = s0->first_block * DW_APLAY_GRAIN;
	int16_t d[FS * 2], d1[120 * 2], nn[FS * 2], j0[FS * 2];
	for (unsigned j = 0; j < s0->n_order; j++) {
		unsigned at = base + j * FS;
		if (at + FS > s0->out_n)
			break;
		uint16_t nseq = s0->order[j];
		synth(sig, nseq, nn, FS, 1.0, 1.0);
		memcpy(j0, nn, sizeof(j0));
		uint16_t dseq = (uint16_t)(s0->order[j - (j > 0)] + 1);
		bool drop = j > 0 && nseq != dseq;
		if (drop) {
			(*drops)++;
			synth(sig, dseq, d, FS, 1.0, 1.0);
			join120(j0, d); /* modo 0: raccordo del decoder, dal seguito di D */
			/* modo 1: il decoder ha visto D; se ne sono stati tolti altri dopo D, raccordo dal
			 * seguito di D + 1 */
			if (nseq != (uint16_t)(dseq + 1)) {
				synth(sig, (uint16_t)(dseq + 1), d1, 120, 1.0, 1.0);
				join120(nn, d1);
			}
		}
		for (unsigned i = 0; i < FS; i++) {
			for (unsigned c = 0; c < 2; c++) {
				int x = nn[i * 2 + c], want1 = x;
				if (s0->out[(at + i) * 2 + c] != j0[i * 2 + c])
					bad++;
				if (j == 0 && i < DW_APLAY_FADE_IN)
					want1 = q15t(x, ramp_w(i, DW_APLAY_FADE_IN));
				else if (drop && i < DW_APLAY_XFADE) {
					unsigned w = ramp_w(i, DW_APLAY_XFADE);
					want1 = (d[i * 2 + c] * (int)(32768 - w) + x * (int)w + 16384) >> 15;
				}
				if (s1->out[(at + i) * 2 + c] != want1)
					bad++;
			}
		}
	}
	return bad;
}

TEST(test_aplay_xfade)
{
	static arrival a[1200];
	for (int sig = SIG_LOW; sig <= SIG_NOISE; sig++) {
		/* 1) raffica di frame in orario dopo audio vero: la rete passa da 73 a 3 ms di ritardo
		 * (dal frame 100 i frame arrivano 70 ms prima): 7 frame insieme, coda oltre 6, si torna
		 * a 2 togliendo frame ancora in orario subito dopo audio vero */
		unsigned n = 0;
		for (unsigned i = 0; i < 500; i++) {
			double t = i < 100 ? 73.0 + i * 10.0 : 3.0 + i * 10.0;
			if (i >= 100 && t < 1063.0)
				t = 1063.0; /* in ordine: non prima del frame 99 */
			a[n++] = (arrival){(uint64_t)(t * 1000.0), i, false};
		}
		dw_aplay_stats st0, st1;
		g_s0.record = g_s1.record = true;
		sim_run(&g_s0, sig, a, n, 0, DW_APLAY_MODE_OLD, 0, 0, &st0);
		sim_run(&g_s1, sig, a, n, 0, DW_APLAY_MODE_NEW, 0, 0, &st1);
		unsigned drops;
		CHECK(check_xfades(sig, &drops) == 0);
		CHECK(drops == 1);
		CHECK(st0.burst_live >= 6 && st1.burst_live == st0.burst_live && st1.burst_stale == 0);
		CHECK(st1.restart_trim == 0 && st1.behind == 0);
		CHECK(st0.hard_drops == 1 && st0.xfades == 0);
		CHECK(st1.xfades == 1 && st1.hard_drops == 0 && st1.pre_unused == 0);
		CHECK(st1.underruns == 0 && st1.steps == 0);
		CHECK(g_s0.calls_max <= 1 && g_s1.calls_max <= 1);

		/* 2) deriva: la PS5 manda il 5 per mille più in fretta (un frame in più ogni 2 s),
		 * 16 s con un po' di variazione: la finestra toglie un frame alla volta */
		uint32_t r = 77u + (uint32_t)sig;
		n = 1600;
		for (unsigned i = 0; i < n; i++)
			g_arr[i] = (arrival){(uint64_t)((3.0 + i * 10.0 * (1.0 - 0.005) + rnd(&r) * 2.0) * 1000.0), i, false};
		sim_run(&g_s0, sig, g_arr, n, 0, DW_APLAY_MODE_OLD, 0, 0, &st0);
		sim_run(&g_s1, sig, g_arr, n, 0, DW_APLAY_MODE_NEW, 0, 0, &st1);
		CHECK(check_xfades(sig, &drops) == 0);
		CHECK(drops >= 5 && drops == st0.trimmed && drops == st1.trimmed);
		CHECK(st0.hard_drops == drops && st0.xfades == 0);
		CHECK(st1.xfades == drops && st1.hard_drops == 0 && st1.pre_unused == 0);
		CHECK(st0.kept_late == 0 && st1.kept_late == 0 && st1.underruns == 0 && st1.steps == 0);
		CHECK(g_s0.calls_max <= 1 && g_s1.calls_max <= 1);
		/* con libopus (raccordo di 2,5 ms) lo scarto secco non fa un gradino al confine: il
		 * contatore dei gradini non serve a vedere gli scarti (resta al massimo la partenza
		 * netta dal silenzio del modo 0) */
		CHECK(st0.steps <= 1);
	}
	g_s0.record = g_s1.record = false;
}

/* all'avvio (e alla ripartenza dopo un silenzio) il modo 1 parte da target frame, non dal
 * più vecchio della coda */
TEST(test_aplay_restart_trim)
{
	static arrival a[300];
	unsigned n = 0;
	for (unsigned i = 0; i < 4; i++)
		a[n++] = (arrival){1000, i, false}; /* 4 frame insieme: 40 ms di coda */
	for (unsigned i = 4; i < 300; i++)
		a[n++] = (arrival){(uint64_t)(1000 + (i - 3) * 10000), i, false};
	dw_aplay_stats st0, st1;
	sim_run(&g_s0, SIG_NONE, a, n, 0, DW_APLAY_MODE_OLD, 0, 0, &st0);
	sim_run(&g_s1, SIG_NONE, a, n, 0, DW_APLAY_MODE_NEW, 0, 0, &st1);
	CHECK(g_s0.order[0] == 0 && g_s1.order[0] == 2);
	CHECK(st0.restart_trim == 0 && st1.restart_trim == 2 && st1.dropped == 2);
	CHECK(g_s0.first_block == g_s1.first_block);
	/* lo stesso posto suona un frame più nuovo: frame per frame mai più tardi */
	unsigned later = 0, earlier = 0;
	for (unsigned i = 0; i < n; i++) {
		if (g_s0.pos_of[i] < 0 || g_s1.pos_of[i] < 0)
			continue;
		later += g_s1.pos_of[i] > g_s0.pos_of[i];
		earlier += g_s1.pos_of[i] < g_s0.pos_of[i];
	}
	CHECK(later == 0 && earlier > 50);
}

/* ------------------------------------------------------------ mai più tardi del modo 0 */

typedef struct {
	unsigned runs;
	double seconds;
	unsigned both, later, earlier;
	unsigned later_hist[5]; /* fino a 4, 8, 12, 20 ms, oltre */
	double sum_diff; /* somma di (posizione modo 1 - posizione modo 0), campioni */
	int64_t later_max;
	unsigned calls_max;
	unsigned shadow_diff;
	dw_aplay_stats tot[2]; /* somme delle corse, istogramma dell'età compreso */
} cmp_acc;

static void acc_add(dw_aplay_stats *t, const dw_aplay_stats *s)
{
	t->pushed += s->pushed;
	t->decoded += s->decoded;
	t->lost += s->lost;
	t->underruns += s->underruns;
	t->silent += s->silent;
	t->stale += s->stale;
	t->dropped += s->dropped;
	t->trimmed += s->trimmed;
	t->kept_late += s->kept_late;
	t->burst_stale += s->burst_stale;
	t->burst_live += s->burst_live;
	t->behind += s->behind;
	t->aligns += s->aligns;
	t->late_single += s->late_single;
	t->late_multi += s->late_multi;
	t->xfades += s->xfades;
	t->hard_drops += s->hard_drops;
	t->pre_decodes += s->pre_decodes;
	t->pre_unused += s->pre_unused;
	t->plc_to_real += s->plc_to_real;
	t->plc_to_silence += s->plc_to_silence;
	t->fade_ins += s->fade_ins;
	t->fade_outs += s->fade_outs;
	t->age_n += s->age_n;
	t->age_sum_us += s->age_sum_us;
	for (unsigned b = 0; b < DW_APLAY_AGE_BINS; b++)
		t->age_hist[b] += s->age_hist[b];
}

/* stessi arrivi ai due modi; posizione d'uscita esatta di ogni frame suonato in tutti e due */
static void compare_arrivals(cmp_acc *acc, unsigned n, double seconds, uint16_t seq0, dw_aplay_stats st[2])
{
	sim_run(&g_s0, SIG_NONE, g_arr, n, seq0, DW_APLAY_MODE_OLD, 0, 300000, &st[0]);
	sim_run(&g_s1, SIG_NONE, g_arr, n, seq0, DW_APLAY_MODE_NEW, 0, 300000, &st[1]);
	for (unsigned i = 0; i < n; i++) {
		int64_t x0 = g_s0.pos_of[i], x1 = g_s1.pos_of[i];
		if (x0 < 0 || x1 < 0)
			continue;
		acc->both++;
		acc->sum_diff += (double)(x1 - x0);
		if (x1 > x0) {
			acc->later++;
			int64_t dd = x1 - x0; /* campioni: 48 = 1 ms */
			acc->later_hist[dd <= 192 ? 0 : dd <= 384 ? 1 : dd <= 576 ? 2 : dd <= 960 ? 3 : 4]++;
			if (dd > acc->later_max)
				acc->later_max = dd;
		} else if (x1 < x0) {
			acc->earlier++;
		}
	}
	unsigned cm = g_s0.calls_max > g_s1.calls_max ? g_s0.calls_max : g_s1.calls_max;
	if (cm > acc->calls_max)
		acc->calls_max = cm;
	acc->shadow_diff += g_s0.shadow_diff;
	/* contatori: coerenti con il modo */
	CHECK(st[0].pushed == n && st[1].pushed == n);
	CHECK(st[0].xfades == 0 && st[0].pre_decodes == 0 && st[0].fade_ins == 0 && st[0].fade_outs == 0);
	CHECK(st[0].behind == 0 && st[0].aligns == 0);
	const unsigned left[2] = {g_s0.left, g_s1.left};
	for (unsigned m = 0; m < 2; m++) {
		CHECK(st[m].dropped == st[m].burst_stale + st[m].burst_live + st[m].restart_trim + st[m].full_drops);
		/* ogni frame arrivato: suonato, perso, scartato o rimasto in coda */
		CHECK(st[m].pushed == st[m].decoded + st[m].errors + st[m].lost + st[m].stale + st[m].dropped +
		                          st[m].trimmed + st[m].behind + left[m]);
		acc_add(&acc->tot[m], &st[m]);
	}
	acc->runs++;
	acc->seconds += seconds;
}

static void compare_run(cmp_acc *acc, const scen *sc, uint32_t seed, double ph, uint16_t seq0)
{
	unsigned n = gen_arrivals(sc, seed, ph, g_arr);
	dw_aplay_stats st[2];
	compare_arrivals(acc, n, sc->seconds, seq0, st);
}

static void ms1(char *out, size_t cap, double us)
{
	snprintf(out, cap, "%.1f", us / 1000.0);
}

static void print_cmp(const char *name, const cmp_acc *acc)
{
	double min = acc->seconds / 60.0;
	printf("  aplay %s: %u corse, %.0f min di audio; per minuto, modo 0 -> modo 1:\n", name, acc->runs, min);
#define ROW(label, field)                                                                                     \
	printf("    %-38s %7.2f -> %7.2f\n", label, acc->tot[0].field / min, acc->tot[1].field / min)
	ROW("underrun", underruns);
	ROW("passaggi PLC -> vero", plc_to_real);
	ROW("passaggi PLC -> silenzio", plc_to_silence);
	ROW("stale scartati", stale);
	ROW("tenuti in ritardo", kept_late);
	ROW("scarti per deriva", trimmed);
	ROW("raffica: mascherati", burst_stale);
	ROW("raffica: in orario", burst_live);
	ROW("tolti per non restare dietro al modo 0", behind);
	ROW("frame riallineati al modo 0", aligns);
	ROW("scarti secchi (dopo audio vero)", hard_drops);
	ROW("scarti con dissolvenza", xfades);
#undef ROW
	for (unsigned m = 0; m < 2; m++) {
		uint32_t o[3] = {0, 0, 0};
		dw_aplay_age_pct(&acc->tot[m], NULL, o);
		char avg[16], a50[16], a90[16];
		ms1(avg, sizeof(avg), acc->tot[m].age_n ? (double)acc->tot[m].age_sum_us / acc->tot[m].age_n : 0);
		ms1(a50, sizeof(a50), o[1]);
		ms1(a90, sizeof(a90), o[2]);
		printf("    eta' al prelievo modo %u: media %s ms, mediana %s, p90 %s (fasce da 0,5 ms)\n", m, avg, a50, a90);
	}
	printf("    frame suonati in tutti e due: %u; nel modo 1 piu' tardi %u (max %.2f ms), prima %u; "
	       "decodifiche per blocco al massimo %u\n",
	       acc->both, acc->later, acc->later_max / 48.0, acc->earlier, acc->calls_max);
	if (acc->later)
		printf("    piu' tardi di: fino a 4 ms %u, 4-8 ms %u, 8-12 ms %u, 12-20 ms %u, oltre %u\n", acc->later_hist[0],
		       acc->later_hist[1], acc->later_hist[2], acc->later_hist[3], acc->later_hist[4]);
	printf("    differenza media modo 1 - modo 0, frame per frame: %.2f ms\n",
	       acc->both ? acc->sum_diff / acc->both / 48.0 : 0);
}

TEST(test_aplay_not_later)
{
	static const scen sc[] = {
		{"casa", 240, 6400, 30, 100, 1.6, 3, 3, 0.002, 0, 0, 0},
		{"via PSN", 240, 4100, 30, 100, 1.6, 3, 3, 0.002, 0, 0, 0},
		/* pause rare da 100 a 160 ms: un modo va in silenzio e riparte, l'altro a volte no */
		{"pause 100-160 ms", 300, 9000, 100, 160, 1.0, 3, 3, 0.002, 0, 0, 0},
		/* hotspot: pause fino a 160 ms ogni 0,4 s */
		{"hotspot", 120, 400, 20, 160, 3, 3, 8, 0.01, 0, 0, 0},
	};
	const double phases[] = {0.5, 2.5, 4.5, 6.5, 8.5};
	bool verbose = getenv("DW_APLAY_SIM") != NULL;
	for (unsigned k = 0; k < 4; k++) {
		static cmp_acc acc;
		memset(&acc, 0, sizeof(acc));
		unsigned seeds = k < 2 ? 3 : 2;
		for (uint32_t seed = 1; seed <= seeds; seed++)
			for (unsigned p = 0; p < 5; p++)
				compare_run(&acc, &sc[k], seed, phases[p], seed == 2 ? 65000 : 0); /* anche col giro dei seq */
		/* (a) nessun frame suona più tardi che col modo 0, al campione d'uscita */
		CHECK(acc.later == 0);
		CHECK(acc.earlier > 0);
		/* l'ombra è il modo 0 vero (nei test libopus non rifiuta pacchetti) */
		CHECK(acc.shadow_diff == 0);
		/* (d) mai due decodifiche nello stesso blocco */
		CHECK(acc.calls_max <= 1);
		/* in media prima, pochi underrun in più, quasi niente scarti per deriva */
		CHECK(acc.sum_diff < 0);
		CHECK(acc.tot[1].age_sum_us / acc.tot[1].age_n < acc.tot[0].age_sum_us / acc.tot[0].age_n);
		CHECK(acc.tot[1].plc_to_real <= acc.tot[0].plc_to_real * 1.15 + 3);
		CHECK(acc.tot[1].pre_unused * 1000 <= acc.tot[1].pre_decodes);
		if (k < 2) {
			CHECK(acc.tot[0].kept_late > 0 && acc.tot[1].kept_late * 4 < acc.tot[0].kept_late);
			CHECK(acc.tot[1].trimmed * 4 < acc.tot[0].trimmed);
			CHECK(acc.tot[1].hard_drops * 4 < acc.tot[0].hard_drops + 4);
			CHECK(acc.tot[1].underruns <= acc.tot[0].underruns * 1.3);
		}
		if (verbose)
			print_cmp(sc[k].name, &acc);
	}
	if (!verbose)
		return;
	/* simulazioni lunghe (solo con DW_APLAY_SIM): 12 semi x 5 fasi x 10 min */
	static const scen lng[] = {
		{"casa (lunga)", 600, 6400, 30, 100, 1.6, 3, 3, 0.002, 0, 0, 0},
		{"via PSN (lunga)", 600, 4100, 30, 100, 1.6, 3, 3, 0.002, 0, 0, 0},
		{"hotspot (pause 20-160 ms, ogni 0,4 s)", 600, 400, 20, 160, 3, 3, 8, 0.01, 0, 0, 0},
	};
	for (unsigned k = 0; k < 3; k++) {
		static cmp_acc acc;
		memset(&acc, 0, sizeof(acc));
		for (uint32_t seed = 1; seed <= 12; seed++)
			for (unsigned p = 0; p < 5; p++)
				compare_run(&acc, &lng[k], seed, phases[p], 0);
		print_cmp(lng[k].name, &acc);
	}
}

/* Orologio della PSVITA più veloce di quello della PS5 (deriva negativa), 30 minuti in casa:
 * senza tenere mai un frame stale il margine si consumerebbe e gli underrun crescerebbero coi
 * minuti; col ritardo cronico il modo 1 resta vicino al modo 0, mai più tardi. In più la
 * misura della deriva (dw_aplay_drift_ppm) deve ritrovare quella degli arrivi. */
TEST(test_aplay_drift_negative)
{
	const double ppms[] = {-10, -35, -100, +35};
	bool verbose = getenv("DW_APLAY_SIM") != NULL;
	for (unsigned k = 0; k < 4; k++) {
		scen sc = {"casa con deriva", 1800, 6400, 30, 100, 1.6, 3, 3, 0.002, ppms[k], 0, 0};
		static cmp_acc acc;
		memset(&acc, 0, sizeof(acc));
		unsigned n = gen_arrivals(&sc, 11 + k, 1.5, g_arr);
		dw_aplay_stats st[2];
		g_snap_at[0] = 150000; /* 10 minuti */
		g_snap_at[1] = 300000; /* 20 minuti */
		compare_arrivals(&acc, n, sc.seconds, 0, st);
		g_snap_at[0] = g_snap_at[1] = ~0u;
		CHECK(acc.later == 0);
		CHECK(acc.shadow_diff == 0);
		CHECK(acc.calls_max <= 1);
		/* underrun e passaggi da PLC a vero vicini al modo 0, su tutta la mezz'ora */
		/* (gli underrun in più allungano buchi che ci sono già: i passaggi da PLC a vero, cioè
		 * quello che si sente, restano quasi uguali) */
		CHECK(st[1].underruns <= st[0].underruns * 1.5);
		CHECK(st[1].plc_to_real <= st[0].plc_to_real * 1.1 + 10);
		/* e non crescono coi minuti: gli ultimi 10 minuti come i primi 10 */
		uint32_t u_first[2], u_last[2];
		const sim *ss[2] = {&g_s0, &g_s1};
		for (unsigned m = 0; m < 2; m++) {
			u_first[m] = ss[m]->snap[0].underruns;
			u_last[m] = st[m].underruns - ss[m]->snap[1].underruns;
		}
		CHECK(u_last[1] <= u_first[1] * 1.5 + 20);
		/* deriva misurata (sulla mezz'ora intera, modo 1): entro 3 ppm */
		int32_t ppm = 0;
		CHECK(dw_aplay_drift_ppm(&st[1], &ppm));
		CHECK(abs(ppm - (int32_t)ppms[k]) <= 3);
		if (verbose) {
			char name[80];
			snprintf(name, sizeof(name), "casa con deriva %+.0f ppm, 30 min (misurata %+d)", ppms[k], (int)ppm);
			print_cmp(name, &acc);
			printf("    underrun al minuto, primi e ultimi 10 min: modo 0 %.1f -> %.1f, modo 1 %.1f -> %.1f\n",
			       u_first[0] / 10.0, u_last[0] / 10.0, u_first[1] / 10.0, u_last[1] / 10.0);
		}
	}
}

/* Il ritardo di rete sale di colpo e resta così (Wi-Fi che cambia velocità, percorso via PSN):
 * il modo 1 si adatta come il modo 0 (al massimo un posto mascherato in più), mai più tardi,
 * senza silenzi. */
TEST(test_aplay_delay_step)
{
	const double steps[] = {8, 15, 35, 90};
	bool verbose = getenv("DW_APLAY_SIM") != NULL;
	for (unsigned k = 0; k < 4; k++) {
		static cmp_acc acc;
		memset(&acc, 0, sizeof(acc));
		unsigned under[2] = {0, 0}, sil[2] = {0, 0};
		for (unsigned ph = 0; ph < 6; ph++) {
			scen sc = {"salto", 20, 0, 0, 0, 1, 4, 1, 0, 0, 5000, steps[k]};
			unsigned n = gen_arrivals(&sc, 700 + ph, ph * 1.3, g_arr);
			dw_aplay_stats st[2];
			compare_arrivals(&acc, n, sc.seconds, 0, st);
			for (unsigned m = 0; m < 2; m++) {
				under[m] += st[m].underruns;
				sil[m] += st[m].plc_to_silence;
			}
		}
		CHECK(acc.later == 0);
		CHECK(acc.shadow_diff == 0);
		/* al massimo due posti in più a fase: uno di solito, due quando i primi frame in ritardo
		 * arrivano a due a due rispetto alla griglia dei prelievi (8/12 ms) */
		CHECK(under[1] <= under[0] + 12);
		CHECK(sil[1] <= sil[0]);
		if (verbose) {
			char name[64];
			snprintf(name, sizeof(name), "salto del ritardo di rete +%.0f ms", steps[k]);
			print_cmp(name, &acc);
		}
	}
}

/* Ripartenza solo nel modo 1: il modo 1 (che dopo l'avvio ha 20 ms di coda in meno) va in
 * silenzio in una pausa di 120 ms, il modo 0 no. La griglia dei posti del modo 1 riparte dal
 * blocco e resta sfasata: l'ombra lo fa partire dal punto del modo 0 (frame riallineato) e da lì
 * in poi i due modi suonano gli stessi frame agli stessi campioni, con la stessa uscita dopo i
 * raccordi. */
TEST(test_aplay_shadow_align)
{
	unsigned aligns = 0, same_after = 0;
	for (unsigned ph = 0; ph < 10; ph++) {
		unsigned n = 0;
		for (unsigned i = 0; i < 4; i++)
			g_arr[n++] = (arrival){(uint64_t)((10.0 + ph * 0.9) * 1000.0), i, false}; /* 4 insieme */
		for (unsigned i = 4; i < 600; i++) {
			double t = 10.0 + ph * 0.9 + (i - 3) * 10.0;
			if (t >= 2000.0 && t < 2120.0)
				t = 2120.0 + (t - 2000.0) * 0.01; /* pausa di 120 ms, poi tutti insieme */
			g_arr[n++] = (arrival){(uint64_t)(t * 1000.0), i, false};
		}
		dw_aplay_stats st0, st1;
		g_s0.record = g_s1.record = true;
		sim_run(&g_s0, SIG_MID, g_arr, n, 0, DW_APLAY_MODE_OLD, 0, 0, &st0);
		sim_run(&g_s1, SIG_MID, g_arr, n, 0, DW_APLAY_MODE_NEW, 0, 0, &st1);
		g_s0.record = g_s1.record = false;
		CHECK(g_s0.shadow_diff == 0);
		CHECK(g_s0.calls_max <= 1 && g_s1.calls_max <= 1);
		unsigned later = 0;
		for (unsigned i = 0; i < n; i++)
			if (g_s0.pos_of[i] >= 0 && g_s1.pos_of[i] > g_s0.pos_of[i])
				later++;
		CHECK(later == 0);
		aligns += st1.aligns;
		if (st1.aligns == 0)
			continue;
		/* dopo il riallineamento: stessi frame agli stessi campioni e, passati i raccordi
		 * (120 del decoder, DW_APLAY_XFADE della dissolvenza), la stessa uscita */
		unsigned from = 0;
		for (unsigned i = 0; i < n; i++)
			if (g_s1.pos_of[i] >= 0 && g_s1.pos_of[i] == g_s0.pos_of[i] && g_s1.pos_of[i] > 2000 * 48) {
				from = i;
				break;
			}
		CHECK(from > 0);
		unsigned diff = 0, cmp = 0;
		for (unsigned i = from + 1; i < from + 100 && i < n; i++) {
			int64_t p0 = g_s0.pos_of[i], p1 = g_s1.pos_of[i];
			if (p0 < 0 || p1 != p0 || p0 + FS > (int64_t)g_s0.out_n)
				continue;
			for (int64_t s = p0; s < p0 + FS; s++) {
				cmp++;
				diff += g_s0.out[s * 2] != g_s1.out[s * 2] || g_s0.out[s * 2 + 1] != g_s1.out[s * 2 + 1];
			}
		}
		CHECK(cmp > 0 && diff == 0);
		same_after++;
	}
	CHECK(aligns > 0 && same_after > 0);
}

/* il modo cambia mentre suona: dal prelievo dopo, senza decodifiche doppie né D perso */
TEST(test_aplay_mode_switch)
{
	static const scen sc = {"casa", 60, 2000, 30, 100, 1.6, 3, 3, 0.005, 0, 0, 0};
	const unsigned flips[] = {3, 7, 777};
	for (unsigned f = 0; f < 3; f++) {
		unsigned n = gen_arrivals(&sc, 9 + f, 3.5, g_arr);
		dw_aplay_stats st;
		sim_run(&g_s1, SIG_MID, g_arr, n, 0, DW_APLAY_MODE_NEW, flips[f], 300000, &st);
		CHECK(g_s1.calls_max <= 1);
		CHECK(st.mode_switches > 0);
		CHECK(st.pre_unused == 0);
		CHECK(st.pushed == n);
		CHECK(st.decoded + st.lost + st.underruns + st.silent >= n / 2);
	}
}
