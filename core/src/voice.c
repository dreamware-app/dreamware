/* SPDX-License-Identifier: AGPL-3.0-or-later */
#include "dw/voice.h"

#include <math.h>
#include <string.h>

#define PI_F 3.14159265358979f
#define SLOT_FRAMES 20         /* 200 ms per finestra del minimo */
#define NOISE_START_DB (-50.0f) /* prima stima: stanza tranquilla */
#define NOISE_MIN_DB (-90.0f)
/* sotto: silenzio digitale (zeri esatti: -120), che non conta per il rumore di fondo */
#define SILENCE_DB (NOISE_MIN_DB - 10.0f)

void dw_voice_cfg_default(dw_voice_cfg *c)
{
	c->gain = 2.0f;           /* +6 dB: da regolare sulla Vita (micset gain=) */
	c->hpf_hz = 100.0f;
	c->open_above_db = 9.0f;
	c->open_min_dbfs = dw_voice_thr_level_dbfs(DW_VOICE_THR_DEFAULT); /* -40 */
	c->hyst_db = 4.0f;
	c->hold_ms = 250;         /* 200-300 ms (proposta) */
	c->preroll = 2;           /* 20 ms recuperati all'apertura */
	c->ceiling = 0.89f;       /* -1 dBFS */
	c->release_ms = 60.0f;
}

/* soglia d'apertura: sopra il rumore di fondo, mai sotto la soglia assoluta (del livello) */
static float open_threshold(const dw_voice *v)
{
	float t = v->noise_db + v->cfg.open_above_db;
	return t < v->cfg.open_min_dbfs ? v->cfg.open_min_dbfs : t;
}

void dw_voice_init(dw_voice *v, const dw_voice_cfg *c)
{
	memset(v, 0, sizeof(*v));
	v->cfg = *c;
	if (v->cfg.preroll > DW_VOICE_PREROLL_MAX)
		v->cfg.preroll = DW_VOICE_PREROLL_MAX;
	if (v->cfg.ceiling <= 0.0f || v->cfg.ceiling > 1.0f)
		v->cfg.ceiling = 1.0f;
	/* passa-alto del secondo ordine, Butterworth (Q = 1/sqrt(2)), trasformata bilineare */
	if (v->cfg.hpf_hz > 0.0f) {
		float w0 = 2.0f * PI_F * v->cfg.hpf_hz / DW_VOICE_RATE;
		float cw = cosf(w0), alpha = sinf(w0) / (2.0f * 0.70710678f);
		float a0 = 1.0f + alpha;
		v->b0 = (1.0f + cw) / 2.0f / a0;
		v->b1 = -(1.0f + cw) / a0;
		v->b2 = v->b0;
		v->a1 = -2.0f * cw / a0;
		v->a2 = (1.0f - alpha) / a0;
	} else {
		v->b0 = 1.0f;
	}
	float rel = v->cfg.release_ms > 0.0f ? v->cfg.release_ms : 1.0f;
	v->lim_rel = expf(-1.0f / (rel * 0.001f * DW_VOICE_RATE));
	v->noise_db = NOISE_START_DB;
	v->level_db = v->meter_db = DW_VOICE_METER_FLOOR_DB;
	v->open_db = open_threshold(v);
	for (unsigned i = 0; i < DW_VOICE_NOISE_SLOTS; i++)
		v->slot_min[i] = NOISE_START_DB;
	v->cur_min = 0.0f;
	v->hold_frames = (v->cfg.hold_ms + 9) / 10;
	if (v->hold_frames == 0)
		v->hold_frames = 1;
}

/* Filtro, guadagno e limitatore sul posto; ritorna il livello (dB del fondo scala)
 * prima del limitatore. */
static float process(dw_voice *v, int16_t *io)
{
	float y[DW_VOICE_FRAME];
	double e = 0.0;
	for (unsigned i = 0; i < DW_VOICE_FRAME; i++) {
		float x = (float)io[i] * (1.0f / 32768.0f);
		float f = v->b0 * x + v->b1 * v->x1 + v->b2 * v->x2 - v->a1 * v->y1 - v->a2 * v->y2;
		v->x2 = v->x1;
		v->x1 = x;
		v->y2 = v->y1;
		v->y1 = f;
		f *= v->cfg.gain;
		y[i] = f;
		e += (double)f * f;
	}
	/* niente valori subnormali nella storia del filtro (lenti sul processore) */
	if (fabsf(v->y1) < 1e-20f)
		v->y1 = 0.0f;
	if (fabsf(v->y2) < 1e-20f)
		v->y2 = 0.0f;
	for (unsigned i = 0; i < DW_VOICE_FRAME; i++) {
		float a = fabsf(y[i]);
		v->lim_env = a > v->lim_env ? a : v->lim_env * v->lim_rel;
		float s = y[i];
		if (v->lim_env > v->cfg.ceiling) {
			s *= v->cfg.ceiling / v->lim_env;
			v->limited++;
		}
		float q = s * 32767.0f;
		io[i] = (int16_t)(q > 32767.0f ? 32767 : q < -32768.0f ? -32768 : (int)lrintf(q));
	}
	return 10.0f * log10f((float)(e / DW_VOICE_FRAME) + 1e-12f);
}

/* rumore di fondo: minimo dei livelli in finestre da 200 ms, sugli ultimi ~3 s. Il silenzio
 * digitale non conta (come se il frame non ci fosse): la porta VOICE della PSVITA dà zeri esatti
 * nei primi ~0,6-1,3 s dopo l'apertura, che non dicono niente della stanza. Contati, portavano la
 * stima a -90 per ~3 s, cioè finché quelle finestre non uscivano dalla memoria: la parte adattiva
 * della soglia spariva proprio quando arrivava il primo rumore vero (il gioco dall'altoparlante
 * che rientra nel microfono apriva il gate per ~3 s). Così finché non arriva un frame vero restano
 * le finestre di partenza (NOISE_START_DB), come senza zeri; col fondo vero della stanza (~-80)
 * la stima ci scende già alla prima finestra da 200 ms. Un confronto per frame, niente ritardo. */
static void track_noise(dw_voice *v, float level)
{
	if (level < SILENCE_DB)
		return;
	if (v->slot_frames == 0 || level < v->cur_min)
		v->cur_min = level;
	if (++v->slot_frames >= SLOT_FRAMES) {
		v->slot_min[v->slot_pos] = v->cur_min;
		v->slot_pos = (v->slot_pos + 1) % DW_VOICE_NOISE_SLOTS;
		v->slot_frames = 0;
		float m = v->slot_min[0];
		for (unsigned i = 1; i < DW_VOICE_NOISE_SLOTS; i++)
			if (v->slot_min[i] < m)
				m = v->slot_min[i];
		v->noise_db = m < NOISE_MIN_DB ? NOISE_MIN_DB : m;
	}
}

static unsigned frame_done(dw_voice *v, dw_voice_frame_cb cb, void *user)
{
	float level = process(v, v->frame);
	v->level_db = level;
	/* barra del livello: sale subito al picco, scende piano */
	float fall = v->meter_db - DW_VOICE_METER_FALL_DB;
	v->meter_db = level > fall ? level : fall;
	if (v->meter_db < DW_VOICE_METER_FLOOR_DB)
		v->meter_db = DW_VOICE_METER_FLOOR_DB;
	v->frames++;
	track_noise(v, level);
	float thr_open = open_threshold(v);
	v->open_db = thr_open; /* per la barra: il segno sulla soglia che conta davvero */
	float thr_close = thr_open - v->cfg.hyst_db;
	unsigned sent = 0;
	if (!v->open) {
		if (level >= thr_open) {
			/* apertura: prima i frame recuperati (il più vecchio con reset), poi questo */
			v->open = true;
			v->opens++;
			v->hold_left = v->hold_frames;
			bool reset = true;
			unsigned first = (v->pre_head + DW_VOICE_PREROLL_MAX - v->pre_n) % DW_VOICE_PREROLL_MAX;
			for (unsigned i = 0; i < v->pre_n; i++) {
				cb(user, v->pre[(first + i) % DW_VOICE_PREROLL_MAX], reset);
				reset = false;
				sent++;
			}
			v->pre_n = 0;
			cb(user, v->frame, reset);
			sent++;
		} else if (v->cfg.preroll > 0) {
			memcpy(v->pre[v->pre_head], v->frame, sizeof(v->frame));
			v->pre_head = (v->pre_head + 1) % DW_VOICE_PREROLL_MAX;
			if (v->pre_n < v->cfg.preroll)
				v->pre_n++;
		}
	} else {
		if (level >= thr_close)
			v->hold_left = v->hold_frames;
		else if (v->hold_left > 0)
			v->hold_left--;
		if (v->hold_left == 0) {
			/* chiusura: l'ultimo frame sfuma a zero, niente scatto */
			for (unsigned i = 0; i < DW_VOICE_FRAME; i++)
				v->frame[i] = (int16_t)((int32_t)v->frame[i] * (int32_t)(DW_VOICE_FRAME - 1 - i) / (DW_VOICE_FRAME - 1));
			cb(user, v->frame, false);
			sent++;
			v->open = false;
			v->pre_n = 0;
		} else {
			cb(user, v->frame, false);
			sent++;
		}
	}
	v->frames_open += sent;
	return sent;
}

unsigned dw_voice_feed(dw_voice *v, const int16_t *in, unsigned n, dw_voice_frame_cb cb, void *user)
{
	unsigned sent = 0;
	while (n > 0) {
		unsigned k = DW_VOICE_FRAME - v->fill;
		if (k > n)
			k = n;
		memcpy(v->frame + v->fill, in, k * sizeof(int16_t));
		v->fill += k;
		in += k;
		n -= k;
		if (v->fill == DW_VOICE_FRAME) {
			v->fill = 0;
			sent += frame_done(v, cb, user);
		}
	}
	return sent;
}

/* ------------------------------------------------------------ soglia scelta dall'utente */

int dw_voice_thr_level_clamp(int level)
{
	return level < 1 ? 1 : level > DW_VOICE_THR_LEVELS ? DW_VOICE_THR_LEVELS : level;
}

float dw_voice_thr_level_dbfs(int level)
{
	return DW_VOICE_THR_BASE_DB + DW_VOICE_THR_STEP_DB * (float)dw_voice_thr_level_clamp(level);
}

float dw_voice_thr_scale(float dbfs)
{
	float p = (dbfs - DW_VOICE_THR_BASE_DB) / DW_VOICE_THR_STEP_DB;
	return p < 0.0f ? 0.0f : p > (float)DW_VOICE_THR_LEVELS ? (float)DW_VOICE_THR_LEVELS : p;
}

void dw_voice_set_open_min(dw_voice *v, float dbfs)
{
	/* frame_done la rilegge a ogni frame: nient'altro da toccare */
	v->cfg.open_min_dbfs = dbfs;
}

/* ------------------------------------------------------------ barra del livello */

#define METER_VALID 0x2000
#define METER_OPEN 0x1000
#define METER_MASK 0x0fff /* decimi di dB sotto il fondo scala: 0..1200 (picco nei bit 0-11) */
#define METER_THR_SHIFT 16 /* soglia d'apertura nei bit 16-27, stessa misura */

/* dBFS -> decimi di dB sotto il fondo scala, limitati a 0..1200 (anche NaN: 0) */
static int meter_q(float db)
{
	float d = db <= 0.0f ? db : 0.0f;
	if (!(d >= DW_VOICE_METER_FLOOR_DB))
		d = DW_VOICE_METER_FLOOR_DB;
	return (int)lrintf(-d * 10.0f) & METER_MASK;
}

int dw_voice_meter_pack(float db, bool open, float thr_db)
{
	return METER_VALID | (open ? METER_OPEN : 0) | meter_q(db) | (meter_q(thr_db) << METER_THR_SHIFT);
}

bool dw_voice_meter_unpack(int w, float *db, bool *open, float *thr_db)
{
	if (!(w & METER_VALID)) {
		*db = *thr_db = DW_VOICE_METER_FLOOR_DB;
		*open = false;
		return false;
	}
	*db = -(float)(w & METER_MASK) / 10.0f;
	*open = (w & METER_OPEN) != 0;
	*thr_db = -(float)((w >> METER_THR_SHIFT) & METER_MASK) / 10.0f;
	return true;
}

/* ------------------------------------------------------------ statistiche per il registro */

void dw_voice_tally_gate(dw_voice_tally *t, const dw_voice_tally *base, const dw_voice *v)
{
	t->frames = base->frames + v->frames;
	t->frames_open = base->frames_open + v->frames_open;
	t->opens = base->opens + v->opens;
}

bool dw_voice_second(dw_voice_tally *last, const dw_voice_tally *now, bool on, dw_voice_line *out)
{
	/* totali che solo salgono: le differenze senza segno restano giuste anche quando girano */
	uint32_t dpk = now->packets - last->packets, dfr = now->frames - last->frames,
	         dop = now->frames_open - last->frames_open, den = now->encoded - last->encoded;
	uint64_t dus = now->enc_us - last->enc_us;
	if (!on && !dpk && !dfr && !den)
		return false;
	out->packets = dpk;
	out->encoded = den;
	/* i frame recuperati all'apertura contano nel secondo in cui partono: a volte qualcuno in
	 * più di quelli analizzati, quindi al massimo 100 */
	out->open_pct = dfr ? (dop >= dfr ? 100u : (unsigned)((uint64_t)dop * 100u / dfr)) : 0u;
	out->enc_us_avg = den ? (unsigned)(dus / den) : 0u;
	*last = *now;
	return true;
}

/* ------------------------------------------------------------ 16 -> 48 kHz */

void dw_up3_init(dw_up3 *u)
{
	memset(u, 0, sizeof(*u));
	/* sinc finestrato (Blackman) con taglio a 7,4 kHz su 48 kHz, 3 * DW_UP3_TAPS coefficienti,
	 * diviso nelle tre fasi; ogni fase ha somma 1 (guadagno 1 in continua) */
	const unsigned n = 3 * DW_UP3_TAPS;
	const float fc = 7400.0f / 48000.0f, mid = (float)(n - 1) / 2.0f;
	for (unsigned p = 0; p < 3; p++) {
		float sum = 0.0f;
		for (unsigned k = 0; k < DW_UP3_TAPS; k++) {
			unsigned i = 3 * k + p;
			float t = (float)i - mid;
			float s = fabsf(t) < 1e-6f ? 2.0f * fc : sinf(2.0f * PI_F * fc * t) / (PI_F * t);
			float w = 0.42f - 0.5f * cosf(2.0f * PI_F * (float)i / (float)(n - 1)) +
			          0.08f * cosf(4.0f * PI_F * (float)i / (float)(n - 1));
			u->h[p][k] = s * w;
			sum += u->h[p][k];
		}
		for (unsigned k = 0; k < DW_UP3_TAPS; k++)
			u->h[p][k] /= sum;
	}
}

void dw_up3_reset(dw_up3 *u)
{
	memset(u->hist, 0, sizeof(u->hist));
}

void dw_up3_run(dw_up3 *u, const int16_t *in, unsigned n, int16_t *out)
{
	for (unsigned m = 0; m < n; m++) {
		memmove(u->hist + 1, u->hist, (DW_UP3_TAPS - 1) * sizeof(float));
		u->hist[0] = (float)in[m];
		for (unsigned p = 0; p < 3; p++) {
			float acc = 0.0f;
			for (unsigned k = 0; k < DW_UP3_TAPS; k++)
				acc += u->h[p][k] * u->hist[k];
			out[3 * m + p] = (int16_t)(acc > 32767.0f ? 32767 : acc < -32768.0f ? -32768 : (int)lrintf(acc));
		}
	}
}
