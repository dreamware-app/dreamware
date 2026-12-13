/* SPDX-License-Identifier: AGPL-3.0-or-later
 * Pulizia della voce del microfono (dw/voice.h): filtro, gate con tenuta e recupero
 * dell'inizio, limitatore, da 16 a 48 kHz. */
#include "dw/voice.h"
#include "dwtest.h"

#include <math.h>
#include <stdlib.h>

#define PI_D 3.14159265358979

typedef struct {
	unsigned n, resets;
	unsigned first_reset_at; /* indice del frame col primo reset */
	int16_t last[DW_VOICE_FRAME];
	double energy; /* somma dei quadrati di tutti i frame ricevuti */
	int peak;
	uint32_t hash;
} sink;

static void on_frame(void *user, const int16_t pcm[DW_VOICE_FRAME], bool reset)
{
	sink *s = (sink *)user;
	if (reset) {
		if (s->resets == 0)
			s->first_reset_at = s->n;
		s->resets++;
	}
	for (unsigned i = 0; i < DW_VOICE_FRAME; i++) {
		s->energy += (double)pcm[i] * pcm[i];
		int a = abs(pcm[i]);
		if (a > s->peak)
			s->peak = a;
		s->hash = s->hash * 31u + (uint16_t)pcm[i];
	}
	memcpy(s->last, pcm, sizeof(s->last));
	s->n++;
}

static uint32_t lcg = 12345;

/* I test del gate sono scritti per la soglia del livello 3 (-50 dBFS), quella di serie fino al
 * 2026-12-10: la mettono esplicitamente, così non dipendono dal livello di serie (oggi 5). */
static void cfg_l3(dw_voice_cfg *c)
{
	dw_voice_cfg_default(c);
	c->open_min_dbfs = dw_voice_thr_level_dbfs(3);
}
static int noise(int amp)
{
	lcg = lcg * 1103515245u + 12345u;
	return (int)((lcg >> 16) % (unsigned)(2 * amp + 1)) - amp;
}

/* n campioni: tono di freq Hz e ampiezza amp più rumore di ampiezza namp, da t0 */
static void gen(int16_t *out, unsigned n, double freq, double amp, int namp, unsigned t0)
{
	for (unsigned i = 0; i < n; i++) {
		double v = amp * sin(2.0 * PI_D * freq * (double)(t0 + i) / DW_VOICE_RATE) + noise(namp);
		out[i] = (int16_t)(v > 32767 ? 32767 : v < -32768 ? -32768 : v);
	}
}

static unsigned feed(dw_voice *v, const int16_t *x, unsigned n, unsigned block, sink *s)
{
	unsigned sent = 0;
	for (unsigned off = 0; off < n; off += block)
		sent += dw_voice_feed(v, x + off, n - off < block ? n - off : block, on_frame, s);
	return sent;
}

TEST(test_voice_gate)
{
	static int16_t x[16000 * 8];
	dw_voice_cfg c;
	cfg_l3(&c);
	static dw_voice v;
	dw_voice_init(&v, &c);
	sink s;
	memset(&s, 0, sizeof(s));

	/* 3 s di silenzio con un filo di rumore (~-60 dBFS): niente esce */
	gen(x, 48000, 0, 0, 30, 0);
	CHECK(feed(&v, x, 48000, 256, &s) == 0 && s.n == 0 && v.opens == 0 && !v.open);
	CHECK(v.frames == 300 && v.noise_db < -55.0f);

	/* voce finta: 500 ms di tono a 300 Hz (-12 dBFS) che inizia a metà di un frame */
	unsigned t = 48000 + 80;
	gen(x, 80, 0, 0, 30, 0);              /* fine del frame di silenzio */
	gen(x + 80, 8000, 300, 8000, 30, t);  /* 500 ms di tono */
	gen(x + 8080, 16000, 0, 0, 30, 0);    /* 1 s di silenzio */
	feed(&v, x, 24080, 256, &s);
	CHECK(v.opens == 1 && !v.open);
	CHECK(s.resets == 1 && s.first_reset_at == 0); /* il primo frame mandato azzera l'encoder */
	/* frame mandati: 2 recuperati + quello dell'inizio + il tono + la tenuta (25) + la chiusura */
	CHECK(s.n >= 2 + 50 + 25 && s.n <= 2 + 51 + 27);
	/* il tono c'è tutto: nei frame mandati l'energia è quella attesa (dopo +6 dB) */
	double expect = 8000.0 * 8000.0 / 2.0 * 4.0 * 8000.0;
	CHECK(s.energy > expect * 0.85 && s.energy < expect * 1.15);
	/* chiusura senza scatto: l'ultimo campione dell'ultimo frame è zero */
	CHECK(s.last[DW_VOICE_FRAME - 1] == 0);
	CHECK(v.frames_open == s.n);

	/* stessa sequenza a blocchi di misure diverse: stesso risultato */
	static dw_voice w;
	dw_voice_init(&w, &c);
	sink s2;
	memset(&s2, 0, sizeof(s2));
	lcg = 777;
	gen(x, 48000, 0, 0, 30, 0);
	gen(x + 48000, 8000, 300, 8000, 30, 48000);
	gen(x + 56000, 16000, 0, 0, 30, 0);
	lcg = 777;
	feed(&w, x, 72000, 256, &s2);
	static dw_voice w2;
	dw_voice_init(&w2, &c);
	sink s3;
	memset(&s3, 0, sizeof(s3));
	feed(&w2, x, 72000, 7, &s3);
	CHECK(s2.n == s3.n && s2.hash == s3.hash && s2.n > 0);

	/* rumore costante e forte (~-30 dBFS): il gate si apre all'inizio, poi la stima del
	 * rumore di fondo lo raggiunge e il gate resta chiuso */
	static dw_voice z;
	dw_voice_init(&z, &c);
	sink sz;
	memset(&sz, 0, sizeof(sz));
	gen(x, 16000 * 8, 0, 0, 1500, 0);
	feed(&z, x, 16000 * 6, 256, &sz);
	unsigned n6 = sz.n;
	feed(&z, x + 16000 * 6, 16000 * 2, 256, &sz);
	CHECK(!z.open && sz.n == n6); /* ultimi 2 s: niente */
	CHECK(z.noise_db > -40.0f);
	/* qui comanda la parte adattiva: la soglia d'apertura vera (per il segno della barra) è
	 * sopra il rumore, ben oltre la soglia del livello */
	CHECK(fabsf(z.open_db - (z.noise_db + c.open_above_db)) < 1e-4f && z.open_db > c.open_min_dbfs + 15.0f);
}

TEST(test_voice_filter_limiter)
{
	static int16_t x[16000];
	dw_voice_cfg c;
	cfg_l3(&c);
	c.open_min_dbfs = 10.0f; /* gate mai aperto: qui contano solo filtro e livelli */
	static dw_voice v;
	sink s;
	memset(&s, 0, sizeof(s));
	/* passa-alto: 30 Hz attenuato di oltre 15 dB rispetto a 1 kHz della stessa ampiezza */
	dw_voice_init(&v, &c);
	gen(x, 8000, 1000, 4000, 0, 0);
	feed(&v, x, 8000, 160, &s);
	float l1k = v.level_db;
	dw_voice_init(&v, &c);
	gen(x, 8000, 30, 4000, 0, 0);
	feed(&v, x, 8000, 160, &s);
	float l30 = v.level_db;
	CHECK(l1k - l30 > 15.0f);
	/* 1 kHz passa: -18 dBFS d'ingresso (ampiezza 4000, efficace 2828) + 6 dB */
	CHECK(fabsf(l1k - (float)(20.0 * log10(2828.4 / 32768.0) + 6.02)) < 0.5f);

	/* limitatore: onda quadra quasi al fondo scala con +6 dB, mai oltre -1 dBFS */
	cfg_l3(&c);
	dw_voice_init(&v, &c);
	memset(&s, 0, sizeof(s));
	for (unsigned i = 0; i < 16000; i++)
		x[i] = (int16_t)((i / 40) % 2 ? 30000 : -30000);
	feed(&v, x, 16000, 256, &s);
	CHECK(s.n > 0 && v.limited > 0 && s.peak <= (int)(0.89f * 32767.0f) + 1);
}

/* Goertzel: ampiezza della componente a freq Hz in n campioni a fs Hz */
static double tone_amp(const int16_t *x, unsigned n, double freq, double fs)
{
	double w = 2.0 * PI_D * freq / fs, c = 2.0 * cos(w), s1 = 0, s2 = 0;
	for (unsigned i = 0; i < n; i++) {
		double s0 = x[i] + c * s1 - s2;
		s2 = s1;
		s1 = s0;
	}
	double re = s1 - s2 * cos(w), im = s2 * sin(w);
	return 2.0 * sqrt(re * re + im * im) / n;
}

TEST(test_voice_up3)
{
	static dw_up3 u;
	dw_up3_init(&u);
	static int16_t in[1600], out[4800];
	/* continua: resta uguale (guadagno 1 per ogni fase) */
	for (int i = 0; i < 160; i++)
		in[i] = 10000;
	dw_up3_run(&u, in, 160, out);
	bool dc = true;
	for (int i = 3 * DW_UP3_TAPS; i < 480 && dc; i++)
		dc = abs(out[i] - 10000) <= 2;
	CHECK(dc);
	/* 1 kHz: passa intero; l'immagine a 15 kHz (16 - 1) quasi sparisce */
	dw_up3_reset(&u);
	gen(in, 1600, 1000, 10000, 0, 0);
	dw_up3_run(&u, in, 1600, out);
	double a1 = tone_amp(out + 480, 4320, 1000, 48000), a15 = tone_amp(out + 480, 4320, 15000, 48000),
	       a17 = tone_amp(out + 480, 4320, 17000, 48000);
	CHECK(a1 > 9500 && a1 < 10300);
	CHECK(a15 < a1 * 0.01 && a17 < a1 * 0.01); /* oltre 40 dB sotto */
	/* 4 kHz (voce) intero, 6 kHz ancora quasi intero */
	dw_up3_reset(&u);
	gen(in, 1600, 4000, 10000, 0, 0);
	dw_up3_run(&u, in, 1600, out);
	double a4 = tone_amp(out + 480, 4320, 4000, 48000);
	dw_up3_reset(&u);
	gen(in, 1600, 6000, 10000, 0, 0);
	dw_up3_run(&u, in, 1600, out);
	double a6 = tone_amp(out + 480, 4320, 6000, 48000);
	printf("  up3: 1 kHz %.0f, 4 kHz %.0f, 6 kHz %.0f, immagini 15/17 kHz %.1f/%.1f (su 10000)\n", a1, a4, a6, a15, a17);
	CHECK(a4 > 9800 && a6 > 9000);
	/* a blocchi da 160 come sulla Vita: stesso risultato */
	static dw_up3 u2;
	dw_up3_init(&u2);
	static int16_t out2[4800];
	for (int b = 0; b < 10; b++)
		dw_up3_run(&u2, in + b * 160, 160, out2 + b * 480);
	CHECK(memcmp(out, out2, sizeof(out)) == 0);
}

/* Soglia scelta dall'utente: livello 1..10 -> soglia assoluta minima d'apertura, a passi da
 * 5 dB; il 3 è quello di serie; fuori intervallo si riporta dentro. */
TEST(test_voice_threshold_map)
{
	for (int n = 1; n <= DW_VOICE_THR_LEVELS; n++) {
		CHECK(dw_voice_thr_level_clamp(n) == n);
		CHECK(dw_voice_thr_level_dbfs(n) == -65.0f + 5.0f * (float)n);
		CHECK(dw_voice_thr_scale(dw_voice_thr_level_dbfs(n)) == (float)n); /* il livello N sta a N */
	}
	CHECK(dw_voice_thr_level_dbfs(1) == -60.0f && dw_voice_thr_level_dbfs(10) == -15.0f);
	/* il livello di serie è il 5 (-40 dBFS), scelto dall'utente il 2026-12-10 */
	dw_voice_cfg c;
	dw_voice_cfg_default(&c);
	CHECK(DW_VOICE_THR_DEFAULT == 5 && dw_voice_thr_level_dbfs(DW_VOICE_THR_DEFAULT) == -40.0f);
	CHECK(c.open_min_dbfs == -40.0f);
	/* fuori intervallo: agli estremi */
	CHECK(dw_voice_thr_level_clamp(0) == 1 && dw_voice_thr_level_clamp(-7) == 1);
	CHECK(dw_voice_thr_level_clamp(11) == 10 && dw_voice_thr_level_clamp(1000) == 10);
	CHECK(dw_voice_thr_level_dbfs(0) == -60.0f && dw_voice_thr_level_dbfs(-3) == -60.0f);
	CHECK(dw_voice_thr_level_dbfs(11) == -15.0f && dw_voice_thr_level_dbfs(99) == -15.0f);
	/* scala della barra: limitata a 0..10 */
	CHECK(dw_voice_thr_scale(-100.0f) == 0.0f && dw_voice_thr_scale(0.0f) == 10.0f);
	CHECK(fabsf(dw_voice_thr_scale(-62.5f) - 0.5f) < 1e-5f);
}

/* Cambio dal vivo della soglia su un dw_voice già avviato: vale dal frame dopo, senza
 * azzerare gate, tenuta, rumore di fondo né contatori. */
TEST(test_voice_threshold_live)
{
	static int16_t x[16000 * 4];
	dw_voice_cfg c;
	cfg_l3(&c);
	static dw_voice v;
	dw_voice_init(&v, &c);
	sink s;
	memset(&s, 0, sizeof(s));
	lcg = 4242;
	/* 3 s di rumore leggero (~-60 dBFS dopo il guadagno): rumore di fondo stimato */
	gen(x, 48000, 0, 0, 30, 0);
	feed(&v, x, 48000, 160, &s);
	CHECK(!v.open && v.opens == 0 && v.noise_db < -55.0f);
	CHECK(v.open_db == c.open_min_dbfs); /* stanza tranquilla: comanda il livello (-50) */
	/* voce piana: tono a ~-44 dBFS dopo il guadagno; col livello 3 (-50) il gate si apre */
	unsigned t = 0;
	gen(x, 8000, 300, 146, 30, t);
	t += 8000;
	feed(&v, x, 8000, 160, &s);
	CHECK(v.open && v.opens == 1);
	CHECK(v.level_db > -46.0f && v.level_db < -42.0f);
	float noise = v.noise_db;
	uint32_t frames = v.frames, sent = s.n;
	/* soglia alzata al livello 6 (-35) col gate aperto: niente si azzera */
	dw_voice_set_open_min(&v, dw_voice_thr_level_dbfs(6));
	CHECK(v.open && v.noise_db == noise && v.frames == frames && v.opens == 1 && v.hold_left == v.hold_frames);
	/* dal frame dopo vale la soglia nuova: la voce resta sotto la chiusura (-39), parte la
	 * tenuta (25 frame), poi il gate si chiude da sé, come sempre */
	gen(x, 160, 300, 146, 30, t);
	t += 160;
	feed(&v, x, 160, 160, &s);
	CHECK(v.open && v.hold_left == v.hold_frames - 1 && v.frames == frames + 1);
	gen(x, 4800, 300, 146, 30, t);
	t += 4800;
	feed(&v, x, 4800, 160, &s);
	CHECK(!v.open && v.opens == 1);
	CHECK(s.n == sent + 25); /* la tenuta, chiusura compresa */
	CHECK(v.noise_db < -55.0f); /* la stima del rumore non è ripartita da capo (-50) */
	/* soglia abbassata al livello 1 (-60, ma la parte adattiva tiene a ~-51): la stessa voce
	 * riapre il gate al frame dopo, con l'encoder azzerato come a ogni nuovo tratto di voce */
	dw_voice_set_open_min(&v, dw_voice_thr_level_dbfs(1));
	unsigned resets = s.resets;
	gen(x, 160, 300, 146, 30, t);
	t += 160;
	feed(&v, x, 160, 160, &s);
	CHECK(v.open && v.opens == 2 && s.resets == resets + 1);
	/* al livello 1 la soglia vera è quella adattiva, sopra i -60 del livello: il segno della
	 * barra va lì, non sul livello */
	CHECK(fabsf(v.open_db - (v.noise_db + c.open_above_db)) < 1e-4f && v.open_db > dw_voice_thr_level_dbfs(1));
	/* livello 10 (-15): la voce piana non passa più (gate chiuso dopo la tenuta) */
	dw_voice_set_open_min(&v, dw_voice_thr_level_dbfs(10));
	gen(x, 6400, 300, 146, 30, t);
	t += 6400;
	feed(&v, x, 6400, 160, &s);
	CHECK(!v.open && v.opens == 2);
	CHECK(v.open_db == dw_voice_thr_level_dbfs(10));
	CHECK(v.frames == 300 + 50 + 1 + 30 + 1 + 40);
}

/* primi frame mandati: picco e reset di ognuno */
typedef struct {
	unsigned n;
	int peak[8];
	bool reset[8];
} first_sink;

static void on_first(void *user, const int16_t pcm[DW_VOICE_FRAME], bool reset)
{
	first_sink *s = (first_sink *)user;
	if (s->n < 8) {
		int p = 0;
		for (unsigned i = 0; i < DW_VOICE_FRAME; i++)
			p = abs(pcm[i]) > p ? abs(pcm[i]) : p;
		s->peak[s->n] = p;
		s->reset[s->n] = reset;
	}
	s->n++;
}

static unsigned feed_first(dw_voice *v, const int16_t *x, unsigned n, first_sink *s)
{
	unsigned sent = 0;
	for (unsigned off = 0; off < n; off += 256)
		sent += dw_voice_feed(v, x + off, n - off < 256 ? n - off : 256, on_first, s);
	return sent;
}

/* Ogni avvio del microfono riparte col gate chiuso. Il thread della PSVITA riusa lo stesso
 * dw_voice (static) e lo reinizializza a ogni avvio: qui un avvio finisce a metà parola, col gate
 * aperto, la tenuta piena e mezzo frame in sospeso; al successivo i primi 0,6-1,3 s della porta
 * VOICE sono zeri esatti (registri della prova del 2026-12-09) e non devono aprire il gate a
 * nessun livello della soglia; la prima parola poi parte intera, coi frame recuperati (zeri)
 * davanti, come sempre. Il gate aperto al 100% sul silenzio visto nei registri subito dopo
 * "microfono: avvio" veniva dalla riga del secondo (contatori di due avvii diversi), non da qui:
 * il silenzio passa solo col gate forzato aperto delle prove (micset open=-100 min=-200). */
TEST(test_voice_restart_silence)
{
	static int16_t x[16000 * 4];
	dw_voice_cfg c;
	cfg_l3(&c);
	static dw_voice v;
	sink s;
	/* avvio 1: mezzo secondo di stanza, poi voce; il microfono si spegne mentre si parla */
	dw_voice_init(&v, &c);
	memset(&s, 0, sizeof(s));
	lcg = 99;
	gen(x, 8000, 0, 0, 30, 0);
	gen(x + 8000, 4100, 300, 8000, 30, 8000);
	feed(&v, x, 12100, 256, &s);
	CHECK(v.open && v.opens == 1 && v.hold_left == v.hold_frames && v.fill == 100 && s.n > 2);

	/* avvio 2 sulla stessa struttura: tutto da capo */
	dw_voice_init(&v, &c);
	CHECK(!v.open && v.opens == 0 && v.frames == 0 && v.frames_open == 0 && v.hold_left == 0 && v.pre_n == 0 &&
	      v.fill == 0);
	CHECK(v.noise_db == -50.0f && v.level_db == DW_VOICE_METER_FLOOR_DB);
	/* 1,3 s di zeri esatti: niente esce, il livello è -120; il silenzio digitale non conta per il
	 * rumore di fondo, quindi la stima resta quella di partenza (-50) e la soglia vera è -41 */
	first_sink f;
	memset(&f, 0, sizeof(f));
	memset(x, 0, sizeof(x));
	CHECK(feed_first(&v, x, 20800, &f) == 0 && f.n == 0);
	CHECK(!v.open && v.opens == 0 && v.frames_open == 0 && v.frames == 130);
	CHECK(fabsf(v.level_db + 120.0f) < 0.01f && v.noise_db == -50.0f && v.open_db == -50.0f + c.open_above_db);
	/* prima parola: tono a -12 dBFS da metà del frame 131; il gate si apre su quel frame, prima
	 * i 2 frame recuperati (zeri, il primo con l'encoder azzerato), poi quello della voce */
	gen(x + 80, 3120, 300, 8000, 0, 80);
	CHECK(dw_voice_feed(&v, x, 160, on_first, &f) == 3);
	CHECK(v.open && v.opens == 1 && v.frames == 131);
	CHECK(f.n == 3 && f.reset[0] && !f.reset[1] && !f.reset[2] && f.peak[0] == 0 && f.peak[1] == 0 && f.peak[2] > 4000);
	/* il resto della parola passa tutto */
	CHECK(dw_voice_feed(&v, x + 160, 3040, on_first, &f) == 19 && v.frames_open == 22);

	/* nessun livello della soglia si apre sul silenzio digitale, nemmeno l'1 (-60 dBFS) con 4 s
	 * di zeri: la stima del fondo resta a -50, quindi la soglia vera è la più alta fra -41 e
	 * quella del livello */
	memset(x, 0, sizeof(x));
	for (int lv = 1; lv <= DW_VOICE_THR_LEVELS; lv++) {
		dw_voice_cfg cl = c;
		cl.open_min_dbfs = dw_voice_thr_level_dbfs(lv);
		dw_voice_init(&v, &cl);
		memset(&f, 0, sizeof(f));
		unsigned n = lv == 1 ? 16000u * 4u : 20800u;
		CHECK(feed_first(&v, x, n, &f) == 0 && f.n == 0 && !v.open && v.opens == 0);
		float adapt = -50.0f + cl.open_above_db;
		CHECK(v.noise_db == -50.0f && v.open_db == (adapt > cl.open_min_dbfs ? adapt : cl.open_min_dbfs));
	}

	/* gate forzato aperto per le prove di latenza (micset open=-100 min=-200): il silenzio passa,
	 * 100 frame al secondo dal primo, ed è voluto (il caso da 100 pacchetti nei registri) */
	dw_voice_cfg co = c;
	co.open_above_db = -100.0f;
	co.open_min_dbfs = -200.0f;
	dw_voice_init(&v, &co);
	memset(&f, 0, sizeof(f));
	CHECK(feed_first(&v, x, 16000, &f) == 100 && v.open && v.opens == 1 && f.reset[0] && f.peak[0] == 0);
}

/* Silenzio digitale e poi rumore vero: dopo gli zeri esatti dei primi 0,6-1,3 s della porta
 * VOICE arriva, per esempio, il gioco dall'altoparlante che rientra nel microfono interno a
 * -48/-44 dBFS dopo il guadagno, fra la soglia del livello 3 (-50) e quella adattiva di partenza
 * (fondo -50 + 9 = -41). Il silenzio digitale non conta per il rumore di fondo, quindi il gate
 * resta chiuso come senza zeri davanti. Prima gli zeri portavano la stima a -90 per ~3 s, la
 * parte adattiva spariva e il gioco passava (revisione: aperto da 1296 a 4608 ms, 336 frame). */
TEST(test_voice_silence_then_noise)
{
	static int16_t x[16000 * 8];
	dw_voice_cfg c;
	cfg_l3(&c);
	static dw_voice v;
	sink s;
	static const double after_gain[2] = {-48.0, -44.0};
	for (int k = 0; k < 2; k++) {
		/* rumore uniforme: valore efficace = amp / radice di 3; il guadagno di serie fa +6 dB */
		int amp = (int)lrint(32768.0 * pow(10.0, (after_gain[k] - 6.02) / 20.0) * sqrt(3.0));
		for (int zeros = 0; zeros <= 1; zeros++) {
			unsigned nz = zeros ? 20800u : 0u, n = nz + 16000u * 6u;
			memset(x, 0, nz * sizeof(int16_t));
			lcg = 31337;
			gen(x + nz, 16000 * 6, 0, 0, amp, 0);
			dw_voice_init(&v, &c);
			memset(&s, 0, sizeof(s));
			CHECK(feed(&v, x, n, 256, &s) == 0 && s.n == 0 && v.opens == 0 && !v.open && v.frames == n / 160);
			/* dopo 6 s la stima del fondo è il rumore vero (il minimo dei frame, poco sotto la
			 * media) e comanda la parte adattiva */
			CHECK(v.noise_db > (float)after_gain[k] - 2.0f && v.noise_db < (float)after_gain[k]);
			CHECK(fabsf(v.open_db - (v.noise_db + c.open_above_db)) < 1e-4f);
		}
	}

	/* zeri a metà partita: la stima del fondo non crolla a -90 (resta quella della stanza, al
	 * massimo un frame di passaggio più basso: la coda del passa-alto) e il gate resta chiuso */
	lcg = 4711;
	gen(x, 48000, 0, 0, 30, 0); /* 3 s di stanza, ~-60 dBFS dopo il guadagno */
	memset(x + 48000, 0, 32000 * sizeof(int16_t)); /* 2 s di zeri */
	dw_voice_init(&v, &c);
	memset(&s, 0, sizeof(s));
	feed(&v, x, 48000, 256, &s);
	float room = v.noise_db;
	CHECK(room < -55.0f && room > -70.0f);
	feed(&v, x + 48000, 32000, 256, &s);
	CHECK(s.n == 0 && !v.open && v.opens == 0 && v.frames == 500);
	CHECK(v.noise_db <= room && v.noise_db > room - 15.0f && v.noise_db > -85.0f);
}

/* il thread della PSVITA in piccolo: frame codificati e pacchetti (totali della partita) dal
 * callback, contatori del gate sommati a quelli degli avvii prima con dw_voice_tally_gate */
static void on_tally(void *user, const int16_t pcm[DW_VOICE_FRAME], bool reset)
{
	(void)pcm;
	(void)reset;
	dw_voice_tally *t = (dw_voice_tally *)user;
	t->encoded++;
	t->packets++; /* lo stream lo manda subito */
	t->enc_us += 1900;
}

static void tally_feed(dw_voice *v, const dw_voice_tally *base, dw_voice_tally *t, const int16_t *x, unsigned n)
{
	for (unsigned off = 0; off < n; off += 256) {
		dw_voice_feed(v, x + off, n - off < 256 ? n - off : 256, on_tally, t);
		dw_voice_tally_gate(t, base, v);
	}
}

/* Riga del secondo del registro ("stats: microfono ...", dw_voice_second in cb_second) coi totali
 * della partita, come sulla PSVITA: un avvio con voce, lo spegnimento a metà parola (la coda va
 * nella riga del secondo dopo, "microfono spento", non nella prima dell'avvio dopo), nessuna riga
 * a microfono spento, poi un riavvio sul silenzio digitale: la prima riga dice +0 pacchetti, +0
 * frame codificati, gate aperto 0%. */
TEST(test_voice_second_line)
{
	static int16_t x[16000];
	dw_voice_cfg c;
	cfg_l3(&c);
	static dw_voice v;
	dw_voice_tally game, last, base;
	dw_voice_line ln;
	memset(&game, 0, sizeof(game));
	memset(&last, 0, sizeof(last));

	/* microfono mai acceso: nessuna riga */
	CHECK(!dw_voice_second(&last, &game, false, &ln));

	/* avvio 1: 1 s di stanza, niente da mandare */
	base = game;
	dw_voice_init(&v, &c);
	lcg = 2024;
	gen(x, 16000, 0, 0, 30, 0);
	tally_feed(&v, &base, &game, x, 16000);
	CHECK(dw_voice_second(&last, &game, true, &ln));
	CHECK(ln.packets == 0 && ln.encoded == 0 && ln.open_pct == 0 && ln.enc_us_avg == 0);
	/* 1 s di voce (tono a -12 dBFS): gate aperto dal primo frame, coi 2 recuperati davanti
	 * (102 frame su 100 analizzati: al massimo 100%) */
	gen(x, 16000, 300, 8000, 30, 16000);
	tally_feed(&v, &base, &game, x, 16000);
	CHECK(dw_voice_second(&last, &game, true, &ln));
	CHECK(ln.encoded == 102 && ln.packets == 102 && ln.open_pct == 100 && ln.enc_us_avg == 1900);
	/* metà secondo di stanza: il primo frame ha ancora la fine del tono nel filtro, poi la
	 * tenuta (25 frame, chiusura compresa), poi niente: 26 su 50 */
	gen(x, 8000, 0, 0, 30, 0);
	tally_feed(&v, &base, &game, x, 8000);
	CHECK(dw_voice_second(&last, &game, true, &ln));
	CHECK(ln.encoded == 26 && ln.open_pct == 52 && !v.open);
	/* di nuovo voce, e il microfono si spegne mentre si parla: 0,4 s dopo l'ultima riga, poi
	 * il thread si ferma; nel secondo dopo la riga c'è lo stesso, con la coda */
	gen(x, 6400, 300, 8000, 30, 40000);
	tally_feed(&v, &base, &game, x, 6400);
	CHECK(v.open && v.opens == 2);
	CHECK(dw_voice_second(&last, &game, false, &ln));
	CHECK(ln.encoded == 42 && ln.packets == 42 && ln.open_pct == 100);
	/* spento e niente di nuovo: nessuna riga, i totali dell'ultima restano */
	dw_voice_tally before = last;
	CHECK(!dw_voice_second(&last, &game, false, &ln) && memcmp(&last, &before, sizeof(last)) == 0);

	/* avvio 2 nella stessa partita (i totali letti prima di dw_voice_init): 1 s di zeri esatti
	 * della porta VOICE; la prima riga conta solo questo avvio */
	base = game;
	dw_voice_init(&v, &c);
	memset(x, 0, sizeof(x));
	tally_feed(&v, &base, &game, x, 16000);
	CHECK(dw_voice_second(&last, &game, true, &ln));
	CHECK(ln.packets == 0 && ln.encoded == 0 && ln.open_pct == 0 && ln.enc_us_avg == 0);
	CHECK(game.frames == 100 + 100 + 50 + 40 + 100 && game.opens == 2 && game.frames_open == 102 + 26 + 42);
	CHECK(game.encoded == game.frames_open && game.enc_us == 1900u * game.encoded);
	/* contro-prova: coi contatori del gate di questo avvio da soli (com'era prima) la differenza
	 * con la riga di prima gira e il "gate aperto" non direbbe 0% sul silenzio */
	dw_voice_tally wrong = game, last_wrong = before;
	wrong.frames = v.frames;
	wrong.frames_open = v.frames_open;
	wrong.opens = v.opens;
	CHECK(dw_voice_second(&last_wrong, &wrong, true, &ln) && ln.open_pct != 0);
}

/* Barra del livello: il picco sale subito e scende di 0,3 dB a frame; un intero per
 * passarlo all'interfaccia. */
TEST(test_voice_meter)
{
	static int16_t x[16000];
	dw_voice_cfg c;
	cfg_l3(&c);
	static dw_voice v;
	dw_voice_init(&v, &c);
	sink s;
	memset(&s, 0, sizeof(s));
	CHECK(v.meter_db == DW_VOICE_METER_FLOOR_DB);
	gen(x, 8000, 300, 8000, 0, 0); /* -15 dBFS d'ingresso, ~-9 dopo il guadagno */
	feed(&v, x, 8000, 160, &s);
	float m0 = v.meter_db;
	CHECK(fabsf(m0 - v.level_db) < 0.01f && m0 > -10.0f && m0 < -8.0f);
	memset(x, 0, sizeof(x));
	feed(&v, x, 1600, 160, &s); /* 10 frame di silenzio */
	CHECK(fabsf(v.meter_db - (m0 - 10.0f * DW_VOICE_METER_FALL_DB)) < 0.05f);
	CHECK(v.level_db < -60.0f);
	for (int i = 0; i < 5; i++)
		feed(&v, x, 16000, 160, &s); /* 5 s: arriva in fondo e si ferma lì */
	CHECK(fabsf(v.meter_db - DW_VOICE_METER_FLOOR_DB) < 0.01f);

	/* un intero: picco e soglia d'apertura in decimi di dB e gate aperto; 0 = niente da mostrare */
	float db, thr;
	bool open;
	int w = dw_voice_meter_pack(-44.34f, true, -36.26f);
	CHECK(w != 0 && dw_voice_meter_unpack(w, &db, &open, &thr) && open && fabsf(db - (-44.3f)) < 0.051f &&
	      fabsf(thr - (-36.3f)) < 0.051f);
	w = dw_voice_meter_pack(-3.0f, false, -50.0f);
	CHECK(w != 0 && dw_voice_meter_unpack(w, &db, &open, &thr) && !open && fabsf(db + 3.0f) < 0.051f &&
	      fabsf(thr + 50.0f) < 0.051f);
	/* fuori da -120..0 agli estremi (micset min= può dare di tutto), anche NaN */
	CHECK(dw_voice_meter_unpack(dw_voice_meter_pack(5.0f, true, 10.0f), &db, &open, &thr) && db == 0.0f && thr == 0.0f);
	CHECK(dw_voice_meter_unpack(dw_voice_meter_pack(-500.0f, false, -200.0f), &db, &open, &thr) &&
	      db == DW_VOICE_METER_FLOOR_DB && thr == DW_VOICE_METER_FLOOR_DB && !open);
	CHECK(dw_voice_meter_unpack(dw_voice_meter_pack(NAN, false, NAN), &db, &open, &thr) && db == 0.0f && thr == 0.0f);
	CHECK(dw_voice_meter_pack(DW_VOICE_METER_FLOOR_DB, false, DW_VOICE_METER_FLOOR_DB) != 0);
	CHECK(dw_voice_meter_pack(0.0f, true, 0.0f) > 0); /* niente segno: resta un int positivo */
	CHECK(!dw_voice_meter_unpack(0, &db, &open, &thr) && !open && thr == DW_VOICE_METER_FLOOR_DB);
	/* dal frame vero: la soglia d'apertura dello stesso frame (qui dopo il tono solo zeri, che
	 * non contano per il rumore di fondo: stima ancora quella di partenza, -50, soglia -41) */
	CHECK(dw_voice_meter_unpack(dw_voice_meter_pack(v.meter_db, v.open, v.open_db), &db, &open, &thr) &&
	      fabsf(thr - v.open_db) < 0.051f && thr == -50.0f + c.open_above_db);
}
