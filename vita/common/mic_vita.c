/* SPDX-License-Identifier: AGPL-3.0-or-later */
#include "mic_vita.h"

#include "dw/log.h"
#include "dw/mic.h"
#include "dw/net.h" /* dw_time_us */

#include <opus/opus.h>
#include <psp2/audioin.h>
#include <psp2/ctrl.h>
#include <psp2/kernel/threadmgr.h>
#include <psp2/power.h>

#include <limits.h> /* INT_MIN */
#include <malloc.h> /* memalign */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Non nell'header del nostro VitaSDK (vita_microfono.md §1.1): la via d'ingresso. Le note
 * della comunità la danno come valore di ritorno (-1 nessuna, 0 interno, 1 cuffie, 0x10
 * Bluetooth); non è certo che non voglia un puntatore, quindi se ne passa uno valido e si
 * accettano tutti e due i modi (read_route). Da provare sulla Vita (comando "micinfo"). */
int sceAudioInGetInput(int *mode);

#define MIC_GRAIN 256        /* VOICE 16 kHz: 256 o 512 campioni; 256 = 16 ms, provato da tre progetti */
#define MIC_PRIO 170         /* più bassa di audio e decoder (64) e del thread principale (160) */
#define MIC_STACK (128 * 1024) /* libopus usa la pila (come il thread audio) */
#define MIC_FAIL_READS 30    /* letture fallite di fila prima di arrendersi (~0,5 s) */
#define ROUTE_EVERY 62       /* blocchi (~1 s) fra due letture della via d'ingresso */
#define ROUTE_SENTINEL (-1000)

/* stato del thread e dei comandi; il thread scrive solo i campi "thread" e le statistiche */
static struct {
	dwm_config cfg;          /* configurazione voluta (thread dello stream) */
	unsigned cfg_gen;        /* cambia quando dwm_set_config cambia qualcosa oltre alla soglia: il
	                          * thread in corso riparte */
	volatile int want;       /* l'utente lo vuole acceso */
	bool failed_session;     /* fallito: non si riprova in questa partita, se l'utente non lo
	                          * riaccende; alla partita dopo sì (dwm_reset_stats) */
	SceUID thread;
	dw_stream *st;           /* stream del thread in corso */
	dwm_config tcfg;         /* copia per il thread in corso */
	unsigned tcfg_gen;
	volatile int stop, exited, ready, tfailed; /* thread */
	bool core_on;            /* dw_stream_mic_enable(true) fatto */
	bool core_failed;        /* fermato perché il core l'ha dato per guasto (DW_MIC_FAILED) */
	volatile int event;
	/* Dal vivo, senza lock (un int si scrive e si legge in un colpo solo):
	 *  - thr_dbx10: soglia minima d'apertura in decimi di dBFS (la scrive dwm_set_config, il
	 *    thread la rilegge a ogni blocco: vale dal frame dopo, senza ripartire);
	 *  - meter: livello e soglia d'apertura vera per la barra del menu in gioco
	 *    (dw_voice_meter_pack; lo scrive il thread a ogni blocco, 0 = thread fermo o non pronto). */
	volatile int thr_dbx10;
	volatile int meter;
	dwm_stats s;
	bool inited;
} g = {.thread = -1};

void dwm_config_default(dwm_config *c)
{
	memset(c, 0, sizeof(*c));
	/* 16 kHz mono: è già il formato della porta VOICE, quindi niente passaggio a 48 kHz né
	 * copia in stereo; costa la metà del 48 kHz stereo di chiaki-ng (11,9% contro 22,8% di un
	 * core a 333 MHz, tutti e due con la complessità 6; con la 10 di serie ~19% in 16 kHz mono).
	 * Provato con la PS5 dal PC il 2026-12-09: voce in Discord uguale. */
	c->rate = 16000;
	c->channels = 1;
	/* complessità 10: scelta dall'utente in una prova A/B dal vivo il 2026-12-09 (voce migliore
	 * della 6); sulla PSVITA ~1,9 ms per frame da 10 ms contro 1,24 ms, solo a gate aperto, nel
	 * thread del microfono sotto audio e decoder: niente latenza in più sul gioco */
	c->complexity = DWM_COMPLEXITY_DEFAULT;
	dw_voice_cfg_default(&c->voice);
}

static void init_once(void)
{
	if (g.inited)
		return;
	dwm_config_default(&g.cfg);
	g.thr_dbx10 = (int)lrintf(g.cfg.voice.open_min_dbfs * 10.0f);
	g.inited = true;
}

void dwm_get_config(dwm_config *c)
{
	init_once();
	*c = g.cfg;
}

/* Uguali tranne la soglia minima d'apertura (che cambia dal vivo, senza ripartire). Confronto
 * byte per byte: un campo nuovo conta da sé, senza doverlo aggiungere qui, e un float NaN uguale
 * a sé stesso non fa ripartire il thread a ogni soglia. Serve una struttura senza buchi: oggi
 * solo campi da 4 byte (se l'asserzione salta, controllare che memcmp vada ancora bene). */
_Static_assert(sizeof(dw_voice_cfg) == 7 * sizeof(float) + 2 * sizeof(unsigned) &&
                   sizeof(dwm_config) == 4 * sizeof(int) + sizeof(dw_voice_cfg),
               "dwm_config con buchi o campi nuovi: rivedere same_but_threshold");
static bool same_but_threshold(const dwm_config *a, const dwm_config *b)
{
	dwm_config x = *a;
	x.voice.open_min_dbfs = b->voice.open_min_dbfs;
	return memcmp(&x, b, sizeof(x)) == 0;
}

void dwm_set_config(const dwm_config *c)
{
	init_once();
	dwm_config n = *c;
	if (n.rate != 16000)
		n.rate = 48000;
	if (n.channels != 1)
		n.channels = 2;
	if (n.complexity < 0 || n.complexity > 10)
		n.complexity = DWM_COMPLEXITY_DEFAULT;
	bool restart = !same_but_threshold(&g.cfg, &n);
	g.cfg = n;
	g.thr_dbx10 = (int)lrintf(n.voice.open_min_dbfs * 10.0f); /* il thread la prende al blocco dopo */
	if (restart)
		g.cfg_gen++;
}

void dwm_set_threshold(int level)
{
	dwm_config c;
	dwm_get_config(&c);
	c.voice.open_min_dbfs = dw_voice_thr_level_dbfs(level);
	dwm_set_config(&c); /* solo la soglia: niente ripartenza */
}

bool dwm_get_meter(float *db, bool *open, float *thr_db)
{
	return dw_voice_meter_unpack(g.meter, db, open, thr_db);
}

void dwm_request(bool on)
{
	init_once();
	if (on && !g.want)
		g.failed_session = false; /* riacceso dall'utente: si riprova */
	g.want = on ? 1 : 0;
}

bool dwm_requested(void)
{
	return g.want != 0;
}

dwm_stats dwm_get_stats(void)
{
	return g.s;
}

void dwm_reset_stats(void)
{
	memset(&g.s, 0, sizeof(g.s));
	g.s.route = DWM_ROUTE_UNKNOWN;
	/* partita nuova: se l'utente lo vuole ancora acceso si riprova una volta, anche dopo un
	 * guasto nella partita prima (altrimenti il menu direbbe "Acceso" con il microfono
	 * fermo); e un avviso rimasto della partita finita non compare in questa */
	g.failed_session = false;
	g.core_failed = false;
	g.event = DWM_EV_NONE;
}

int dwm_take_event(void)
{
	int e = g.event;
	if (e)
		g.event = DWM_EV_NONE;
	return e;
}

const char *dwm_route_name(int route)
{
	switch (route) {
	case DWM_ROUTE_NONE: return "nessuna";
	case DWM_ROUTE_INTERNAL: return "microfono della Vita";
	case DWM_ROUTE_HEADSET: return "cuffie";
	case DWM_ROUTE_BLUETOOTH: return "Bluetooth";
	case DWM_ROUTE_UNKNOWN: return "sconosciuta";
	default: return "altra";
	}
}

/* via d'ingresso: valore di ritorno o scritta nel puntatore (vedi la dichiarazione) */
static int read_route(void)
{
	int out = ROUTE_SENTINEL;
	int r = sceAudioInGetInput(&out);
	if (out != ROUTE_SENTINEL)
		return r < 0 ? DWM_ROUTE_UNKNOWN : out;
	if (r == -1 || r == 0 || r == 1 || r == 2 || r == 0x10 || r == 0x20)
		return r;
	return DWM_ROUTE_UNKNOWN;
}

static bool read_headphones(void)
{
	SceCtrlData pad;
	memset(&pad, 0, sizeof(pad));
	return sceCtrlPeekBufferPositive(0, &pad, 1) >= 0 && (pad.buttons & SCE_CTRL_HEADPHONE) != 0;
}

#if DW_STRUMENTI
void dwm_probe_route(int *route, bool *headphones)
{
	*route = read_route();
	*headphones = read_headphones();
}
#endif

/* ------------------------------------------------------------ encoder */

typedef struct {
	OpusEncoder *enc;
	int rate, channels;
	dw_up3 up;
	int16_t up_buf[3 * DW_VOICE_FRAME];
	int16_t st_buf[2 * 3 * DW_VOICE_FRAME];
	dw_stream *st; /* NULL = prova (dwm_bench): niente consegna */
	int last_n;    /* uscita dell'ultimo opus_encode (byte o errore), per la prova */
} enc_ctx;

static OpusEncoder *enc_create(int rate, int channels, int complexity, int *err)
{
	OpusEncoder *e = opus_encoder_create(rate, channels, OPUS_APPLICATION_RESTRICTED_LOWDELAY, err);
	if (!e || *err != OPUS_OK)
		return NULL;
	/* come chiaki-ng: CBR 32 kbit/s, quindi 40 byte ogni 10 ms; solo CELT */
	opus_encoder_ctl(e, OPUS_SET_BITRATE(DW_MIC_UNIT * 8 * 100));
	opus_encoder_ctl(e, OPUS_SET_VBR(0));
	opus_encoder_ctl(e, OPUS_SET_COMPLEXITY(complexity));
	opus_encoder_ctl(e, OPUS_SET_SIGNAL(OPUS_SIGNAL_MUSIC));
	opus_encoder_ctl(e, OPUS_SET_PHASE_INVERSION_DISABLED(1));
	return e;
}

/* Un frame del gate aperto: (16 -> 48 kHz) (mono -> stereo) -> Opus -> core. */
static void on_voice_frame(void *user, const int16_t pcm[DW_VOICE_FRAME], bool reset)
{
	enc_ctx *c = (enc_ctx *)user;
	if (reset) { /* nuovo tratto di voce: encoder e filtro ripartono puliti */
		opus_encoder_ctl(c->enc, OPUS_RESET_STATE);
		dw_up3_reset(&c->up);
	}
	const int16_t *in = pcm;
	int fs = DW_VOICE_FRAME;
	if (c->rate == 48000) {
		dw_up3_run(&c->up, pcm, DW_VOICE_FRAME, c->up_buf);
		in = c->up_buf;
		fs = 3 * DW_VOICE_FRAME;
	}
	if (c->channels == 2) {
		for (int i = 0; i < fs; i++)
			c->st_buf[2 * i] = c->st_buf[2 * i + 1] = in[i];
		in = c->st_buf;
	}
	uint8_t out[DW_MIC_UNIT];
	uint64_t t0 = dw_time_us();
	int n = opus_encode(c->enc, in, fs, out, DW_MIC_UNIT);
	uint32_t dt = (uint32_t)(dw_time_us() - t0);
	c->last_n = n;
	if (!c->st)
		return; /* prova: conta il chiamante */
	if (n != DW_MIC_UNIT) {
		g.s.bad_size++;
		if (n < 0)
			g.s.last_error = n;
		return;
	}
	g.s.enc_us_total += dt;
	if (dt > g.s.enc_us_max)
		g.s.enc_us_max = dt;
	if (dw_stream_mic_push(c->st, out, DW_MIC_UNIT))
		g.s.encoded++;
	else
		g.s.refused++;
}

/* ------------------------------------------------------------ thread */

static int mic_thread(SceSize args, void *argp)
{
	(void)args;
	(void)argp;
	static int16_t buf[MIC_GRAIN] __attribute__((aligned(256))); /* allineato per prudenza (Moonmic) */
	static enc_ctx ec;
	static dw_voice voice;
	const dwm_config *cfg = &g.tcfg;
	memset(&ec, 0, sizeof(ec));
	int port = sceAudioInOpenPort(SCE_AUDIO_IN_PORT_TYPE_VOICE, MIC_GRAIN, DW_VOICE_RATE,
	                              SCE_AUDIO_IN_PARAM_FORMAT_S16_MONO);
	if (port < 0) {
		g.s.last_error = port;
		g.tfailed = 1;
		g.exited = 1;
		return 0;
	}
	int err = 0;
	ec.enc = enc_create(cfg->rate, cfg->channels, cfg->complexity, &err);
	if (!ec.enc) {
		g.s.last_error = err;
		sceAudioInReleasePort(port);
		g.tfailed = 1;
		g.exited = 1;
		return 0;
	}
	ec.rate = cfg->rate;
	ec.channels = cfg->channels;
	ec.st = g.st;
	dw_up3_init(&ec.up);
	/* gate e stima del rumore ripartono da zero a ogni avvio (gate chiuso); i contatori di
	 * dw_voice anche, quindi le statistiche li sommano a quelli degli avvii prima nella stessa
	 * partita (come encoded e blocks): le differenze al secondo non attraversano due avvii
	 * (dw_voice_tally_gate, provata sul PC con dw_voice_second) */
	dw_voice_init(&voice, &cfg->voice);
	const dw_voice_tally base = {.frames = g.s.frames, .frames_open = g.s.frames_open, .opens = g.s.opens};
	dw_voice_tally tot = base;
	g.s.route = read_route();
	g.s.headphones = read_headphones();
	g.s.sys_mute = sceAudioInGetStatus(SCE_AUDIO_IN_GETSTATUS_MUTE);
	g.s.ready = true;
	g.ready = 1;
	unsigned bad_reads = 0, n = 0;
	int thr_applied = INT_MIN; /* al primo blocco la soglia attuale (dwm_set_threshold) */
	while (!g.stop) {
		int r = sceAudioInInput(port, buf); /* bloccante: 16 ms per blocco */
		if (r < 0) {
			g.s.in_errors++;
			g.s.last_error = r;
			if (++bad_reads >= MIC_FAIL_READS) {
				g.tfailed = 1;
				break;
			}
			sceKernelDelayThread(16000);
			continue;
		}
		bad_reads = 0;
		g.s.blocks++;
		/* soglia scelta dall'utente (menu principale o in gioco) o da micset min=: dal frame
		 * dopo, senza ripartire (encoder, gate e rumore di fondo restano com'erano) */
		int thr = g.thr_dbx10;
		if (thr != thr_applied) {
			thr_applied = thr;
			dw_voice_set_open_min(&voice, (float)thr / 10.0f);
		}
		uint64_t t0 = dw_time_us();
		uint64_t enc0 = g.s.enc_us_total;
		dw_voice_feed(&voice, buf, MIC_GRAIN, on_voice_frame, &ec);
		/* la pulizia senza il tempo di Opus (che ha il suo contatore) */
		uint64_t all = dw_time_us() - t0, enc = g.s.enc_us_total - enc0;
		g.s.dsp_us_total += all > enc ? all - enc : 0;
		dw_voice_tally_gate(&tot, &base, &voice);
		g.s.frames = tot.frames;
		g.s.frames_open = tot.frames_open;
		g.s.opens = tot.opens;
		g.s.level_db = voice.level_db;
		g.s.noise_db = voice.noise_db;
		/* barra del menu in gioco, un int: picco, gate e la soglia d'apertura vera dello stesso
		 * frame (col rumore alto più su di quella del livello) */
		g.meter = dw_voice_meter_pack(voice.meter_db, voice.open, voice.open_db);
		if (++n % ROUTE_EVERY == 0) { /* cuffie messe o tolte durante la partita */
			g.s.route = read_route();
			g.s.headphones = read_headphones();
		}
	}
	g.meter = 0; /* niente barra dal vivo */
	opus_encoder_destroy(ec.enc);
	sceAudioInReleasePort(port);
	g.s.ready = false;
	g.exited = 1;
	return 0;
}

static void core_enable(dw_stream *st, bool on)
{
	if (g.core_on == on)
		return;
	g.core_on = on;
	dw_stream_mic_enable(st, on);
}

/* microfono non disponibile per il resto della partita: il menu lo dice, l'avviso compare */
static void mark_failed(void)
{
	g.s.failed = true;
	g.failed_session = true;
	g.event = DWM_EV_FAILED;
}

/* thread già finito (il chiamante l'ha visto finire): lo si cancella */
static void reap_ended(dw_stream *st)
{
	int r = sceKernelDeleteThread(g.thread);
	if (r < 0)
		DW_LOGW("microfono: thread non cancellato (0x%08x)", (unsigned)r);
	g.thread = -1;
	g.s.running = false;
	core_enable(st, false);
	if (g.core_failed) {
		mark_failed();
		DW_LOGW("microfono: fermato, lo stream l'ha dato per guasto (vedi sopra); si riprova alla prossima partita");
	} else if (g.tfailed) {
		mark_failed();
		DW_LOGW("microfono: non disponibile (0x%08x, via %s)", (unsigned)g.s.last_error, dwm_route_name(g.s.route));
	} else {
		DW_LOGI("microfono: fermo (%u frame codificati in tutto)", (unsigned)g.s.encoded);
	}
}

/* Thread che ha messo "exited": lo si cancella solo se è finito davvero. Il flag si scrive
 * appena prima del return del thread, e lì il thread audio (stesso core, più importante)
 * può interromperlo: in quel caso niente attesa, si riprova al giro dopo (cancellarlo
 * ancora vivo fallirebbe e lascerebbe occupati i 128 KB della sua pila). */
static bool reap_if_ended(dw_stream *st)
{
	SceUInt zero = 0;
	if (sceKernelWaitThreadEnd(g.thread, NULL, &zero) < 0)
		return false;
	reap_ended(st);
	return true;
}

static void start_thread(dw_stream *st)
{
	g.st = st;
	g.tcfg = g.cfg;
	g.tcfg_gen = g.cfg_gen;
	g.stop = g.exited = g.ready = g.tfailed = 0;
	g.meter = 0;
	g.core_failed = false;
	g.s.failed = false;
	g.thread = sceKernelCreateThread("dw_mic", mic_thread, MIC_PRIO, MIC_STACK, 0, SCE_KERNEL_CPU_MASK_USER_2, NULL);
	int r = g.thread;
	if (g.thread >= 0 && (r = sceKernelStartThread(g.thread, 0, NULL)) < 0) {
		sceKernelDeleteThread(g.thread);
		g.thread = -1;
	}
	if (g.thread < 0) {
		g.s.last_error = r;
		mark_failed();
		DW_LOGE("microfono: thread non avviato (0x%08x)", (unsigned)r);
		return;
	}
	g.s.running = true;
	g.s.starts++;
	DW_LOGI("microfono: avvio, Opus %d kHz %s, complessità %d, guadagno %.1f, soglia %.1f dBFS, tenuta %u ms, "
	        "recupero %u frame",
	        g.tcfg.rate / 1000, g.tcfg.channels == 2 ? "stereo" : "mono", g.tcfg.complexity, (double)g.tcfg.voice.gain,
	        (double)g.thr_dbx10 / 10.0, g.tcfg.voice.hold_ms, g.tcfg.voice.preroll);
}

void dwm_tick(dw_stream *st)
{
	if (!st)
		return;
	init_once();
	if (g.thread >= 0 && g.exited && !reap_if_ended(st))
		return; /* finisce fra un attimo: lo si cancella al giro dopo */
	bool want = g.want && !g.failed_session;
	if (g.thread < 0) {
		if (!want)
			return; /* microfono spento: tutto qui */
		if (dw_stream_mic_state(st) == DW_MIC_FAILED) {
			/* riacceso dal menu dopo un guasto dello stream in questa partita: lo stream
			 * non lo riaccetta, quindi niente periferica aperta per niente */
			mark_failed();
			DW_LOGW("microfono: lo stream l'ha già dato per guasto in questa partita");
			return;
		}
		start_thread(st);
		return;
	}
	if (g.stop)
		return; /* in chiusura (anche se intanto è stato riacceso): riparte dopo la fine */
	if (g.core_on && dw_stream_mic_state(st) == DW_MIC_FAILED) {
		/* un messaggio alla PS5 non è partito (o un pacchetto non firmato): lo stream non
		 * manda più niente, quindi via cattura e codifica per il resto della partita; il
		 * menu dirà "Non disponibile" */
		g.core_failed = true;
		g.stop = 1;
		core_enable(st, false);
		return;
	}
	if (!want || g.tcfg_gen != g.cfg_gen) {
		/* spento o configurazione nuova: il thread finisce dopo il blocco in corso (al
		 * massimo 16 ms), lo si cancella a un giro successivo; la PS5 lo sa subito */
		g.stop = 1;
		core_enable(st, false);
		return;
	}
	if (g.ready && !g.core_on) {
		st->mic.active_byte = (uint8_t)(g.tcfg.active_byte ? 1 : 0);
		core_enable(st, true); /* MIC_CONNECT e MIC_TOGGLE li manda il core, dopo il primo audio */
		g.event = DWM_EV_READY;
		DW_LOGI("microfono: pronto (via %s%s%s)", dwm_route_name(g.s.route), g.s.headphones ? ", cuffie" : "",
		        g.s.sys_mute == 1 ? ", ATTENZIONE: microfono di sistema muto" : "");
	}
}

void dwm_stop(dw_stream *st)
{
	if (g.thread < 0)
		return;
	g.stop = 1;
	core_enable(st, false);
	SceUInt timeout = 500 * 1000; /* il thread finisce dopo il blocco in corso (16 ms) */
	if (sceKernelWaitThreadEnd(g.thread, NULL, &timeout) < 0) {
		/* non dovrebbe mai succedere: il thread userebbe ancora la coda dello stream */
		DW_LOGE("microfono: il thread non si è fermato");
		return;
	}
	reap_ended(st);
}

#if DW_STRUMENTI
/* ------------------------------------------------------------ prove dal PC */

static void bench_noop(void *user, const int16_t pcm[DW_VOICE_FRAME], bool reset)
{
	(void)user;
	(void)pcm;
	(void)reset;
}

void dwm_bench(int frames, int mhz)
{
	if (frames < 20)
		frames = 200;
	int mhz0 = scePowerGetArmClockFrequency();
	if (mhz > 0 && mhz != mhz0)
		scePowerSetArmClockFrequency(mhz);
	static const struct {
		int rate, channels;
	} fmts[4] = {{48000, 2}, {48000, 1}, {16000, 1}, {16000, 2}};
	static const int cxs[3] = {DWM_COMPLEXITY_DEFAULT, 6, 5}; /* quella di serie (10) e due più leggere */
	static int16_t pcm16[DW_VOICE_FRAME];
	static enc_ctx ec;
	DW_LOGI("microfono: prova di Opus a %d MHz, %d frame per caso (40 byte, CBR, solo CELT)",
	        scePowerGetArmClockFrequency(), frames);
	for (int f = 0; f < 4; f++)
		for (int c = 0; c < 3; c++) {
			int err = 0;
			memset(&ec, 0, sizeof(ec));
			ec.enc = enc_create(fmts[f].rate, fmts[f].channels, cxs[c], &err);
			if (!ec.enc) {
				DW_LOGW("microfono: encoder %d Hz non creato (%d)", fmts[f].rate, err);
				continue;
			}
			ec.rate = fmts[f].rate;
			ec.channels = fmts[f].channels;
			dw_up3_init(&ec.up);
			uint64_t total = 0, worst = 0;
			int bad = 0, bad_n = 0;
			uint32_t seed = 1;
			for (int k = 0; k < frames; k++) {
				/* voce finta: tre armoniche che cambiano piano più un po' di rumore */
				for (int i = 0; i < DW_VOICE_FRAME; i++) {
					float t = (float)(k * DW_VOICE_FRAME + i) / DW_VOICE_RATE;
					float f0 = 140.0f + 40.0f * sinf(t * 1.3f);
					seed = seed * 1103515245u + 12345u;
					float v = 6000.0f * sinf(6.2831853f * f0 * t) + 3000.0f * sinf(6.2831853f * 2.0f * f0 * t) +
					          1500.0f * sinf(6.2831853f * 3.1f * f0 * t) + (float)((int)(seed >> 20) - 2048);
					pcm16[i] = (int16_t)v;
				}
				uint64_t t0 = dw_time_us();
				on_voice_frame(&ec, pcm16, k == 0); /* con il passaggio a 48 kHz e stereo, come in partita */
				uint64_t dt = dw_time_us() - t0;
				total += dt;
				if (dt > worst)
					worst = dt;
				if (ec.last_n != DW_MIC_UNIT) { /* ogni frame deve uscire di 40 byte esatti */
					bad++;
					bad_n = ec.last_n;
				}
			}
			/* anche il silenzio digitale (dopo un tratto di voce): un frame in più fuori dal tempo */
			int16_t big[2 * 3 * DW_VOICE_FRAME];
			memset(big, 0, sizeof(big));
			uint8_t out[64];
			int fs = fmts[f].rate == 48000 ? 3 * DW_VOICE_FRAME : DW_VOICE_FRAME;
			int nb = opus_encode(ec.enc, big, fs, out, DW_MIC_UNIT);
			if (nb != DW_MIC_UNIT) {
				bad++;
				bad_n = nb;
			}
			opus_encoder_destroy(ec.enc);
			unsigned avg = (unsigned)(total / (uint64_t)frames);
			if (bad)
				DW_LOGW("microfono: Opus %d kHz %s, complessità %d: %d frame su %d non di 40 byte (ultimo %d)",
				        fmts[f].rate / 1000, fmts[f].channels == 2 ? "stereo" : "mono", cxs[c], bad, frames + 1, bad_n);
			DW_LOGI("microfono: Opus %d kHz %s, complessità %d: media %u µs, massimo %u µs per frame da 10 ms "
			        "(%u,%u%% di un core), %s",
			        fmts[f].rate / 1000, fmts[f].channels == 2 ? "stereo" : "mono", cxs[c], avg, (unsigned)worst,
			        avg / 100, (avg % 100) / 10, bad ? "ATTENZIONE: frame non di 40 byte" : "tutti di 40 byte");
		}
	/* la pulizia da sola, su un blocco da 256 campioni */
	static dw_voice v;
	dw_voice_cfg vc;
	dw_voice_cfg_default(&vc);
	vc.open_min_dbfs = 10.0f; /* gate chiuso: solo filtro, livelli e limitatore */
	dw_voice_init(&v, &vc);
	static int16_t blk[MIC_GRAIN];
	for (int i = 0; i < MIC_GRAIN; i++)
		blk[i] = (int16_t)(4000.0f * sinf(0.1f * (float)i));
	uint64_t t0 = dw_time_us();
	for (int k = 0; k < frames; k++)
		dw_voice_feed(&v, blk, MIC_GRAIN, bench_noop, NULL);
	unsigned per = (unsigned)((dw_time_us() - t0) / (uint64_t)frames);
	DW_LOGI("microfono: pulizia (filtro, gate, limitatore) %u µs per blocco da 16 ms", per);
	if (scePowerGetArmClockFrequency() != mhz0)
		scePowerSetArmClockFrequency(mhz0);
}

/* ------------------------------------------------------------ prove dal PC: porte e registrazione */

#define REC_MAX_S 10
#define REC_MAX_FRAMES (REC_MAX_S * 100)

/* livello di n campioni in dB del fondo scala, senza filtro né guadagno */
static float pcm_dbfs(const int16_t *p, unsigned n)
{
	double e = 0.0;
	for (unsigned i = 0; i < n; i++)
		e += (double)p[i] * p[i];
	return (float)(10.0 * log10(e / ((double)n * 32768.0 * 32768.0) + 1e-12));
}

static const char *port_name(int type)
{
	return type == SCE_AUDIO_IN_PORT_TYPE_RAW ? "RAW" : "VOICE";
}

void dwm_probe_ports(void)
{
	if (g.thread >= 0) {
		DW_LOGW("micporte: il microfono è in uso");
		return;
	}
	static const struct {
		int type, grain, rate;
	} ports[] = {{SCE_AUDIO_IN_PORT_TYPE_VOICE, 256, 16000}, {SCE_AUDIO_IN_PORT_TYPE_VOICE, 512, 16000},
	             {SCE_AUDIO_IN_PORT_TYPE_RAW, 256, 16000},   {SCE_AUDIO_IN_PORT_TYPE_RAW, 768, 48000},
	             /* queste due dovrebbero essere rifiutate (0x80260102, misura del blocco) */
	             {SCE_AUDIO_IN_PORT_TYPE_RAW, 480, 48000},   {SCE_AUDIO_IN_PORT_TYPE_VOICE, 160, 16000}};
	static int16_t buf[768] __attribute__((aligned(256)));
	int route;
	bool hp;
	dwm_probe_route(&route, &hp);
	DW_LOGI("micporte: via %s (%d), cuffie %s, microfono di sistema muto: %d", dwm_route_name(route), route,
	        hp ? "sì" : "no", sceAudioInGetStatus(SCE_AUDIO_IN_GETSTATUS_MUTE));
	for (unsigned i = 0; i < sizeof(ports) / sizeof(ports[0]); i++) {
		const int type = ports[i].type, grain = ports[i].grain, rate = ports[i].rate;
		int port = sceAudioInOpenPort((SceAudioInPortType)type, grain, rate, SCE_AUDIO_IN_PARAM_FORMAT_S16_MONO);
		if (port < 0) {
			DW_LOGI("micporte: %s %d kHz, blocchi da %d: rifiutata (0x%08x)", port_name(type), rate / 1000, grain,
			        (unsigned)port);
			continue;
		}
		int adopt = sceAudioInGetAdopt((SceAudioInPortType)type);
		int mute = sceAudioInGetStatus(SCE_AUDIO_IN_GETSTATUS_MUTE);
		int route_open = read_route();
		/* qualche lettura: la prima (avvio della cattura) e le altre (ritmo dei blocchi) */
		unsigned first = 0, dmin = ~0u, dmax = 0, fails = 0, ok = 0;
		int ferr = 0;
		uint64_t t = dw_time_us();
		for (int k = 0; k < 8; k++) {
			int r = sceAudioInInput(port, buf);
			uint64_t now = dw_time_us();
			unsigned d = (unsigned)(now - t);
			t = now;
			if (r < 0) {
				fails++;
				ferr = r;
				continue;
			}
			if (ok++ == 0)
				first = d;
			else {
				dmin = d < dmin ? d : dmin;
				dmax = d > dmax ? d : dmax;
			}
		}
		float lv = ok ? pcm_dbfs(buf, (unsigned)grain) : 0.0f;
		sceAudioInReleasePort(port);
		DW_LOGI("micporte: %s %d kHz, blocchi da %d (%u µs): aperta (%d), adopt %d, muto %d, via %s; prima lettura "
		        "%u µs, poi %u-%u µs; livello dell'ultimo blocco %.1f dBFS",
		        port_name(type), rate / 1000, grain, (unsigned)((unsigned)grain * 1000000u / (unsigned)rate), port, adopt,
		        mute, dwm_route_name(route_open), first, ok > 1 ? dmin : 0u, dmax, (double)lv);
		if (fails)
			DW_LOGW("micporte: %s %d kHz/%d: %u letture fallite su 8 (0x%08x)", port_name(type), rate / 1000, grain,
			        fails, (unsigned)ferr);
	}
}

static void rec_count(void *user, const int16_t pcm[DW_VOICE_FRAME], bool reset)
{
	(void)pcm;
	(void)reset;
	++*(uint32_t *)user;
}

static int cmp_float(const void *a, const void *b)
{
	float x = *(const float *)a, y = *(const float *)b;
	return x < y ? -1 : x > y ? 1 : 0;
}

/* valore al p per cento di un elenco ordinato */
static float pct(const float *sorted, unsigned n, unsigned p)
{
	return sorted[(size_t)(n - 1) * p / 100];
}

static void wr16le(uint8_t *p, unsigned v)
{
	p[0] = (uint8_t)v;
	p[1] = (uint8_t)(v >> 8);
}

static void wr32le(uint8_t *p, unsigned v)
{
	wr16le(p, v & 0xffffu);
	wr16le(p + 2, v >> 16);
}

static bool wav_write(const char *path, const int16_t *pcm, unsigned n, unsigned rate)
{
	uint8_t h[44];
	memcpy(h, "RIFF", 4);
	wr32le(h + 4, 36 + 2 * n);
	memcpy(h + 8, "WAVEfmt ", 8);
	wr32le(h + 16, 16);
	wr16le(h + 20, 1); /* PCM */
	wr16le(h + 22, 1); /* mono */
	wr32le(h + 24, rate);
	wr32le(h + 28, 2 * rate);
	wr16le(h + 32, 2);
	wr16le(h + 34, 16);
	memcpy(h + 36, "data", 4);
	wr32le(h + 40, 2 * n);
	FILE *f = fopen(path, "wb");
	if (!f)
		return false;
	bool ok = fwrite(h, 1, sizeof(h), f) == sizeof(h) && fwrite(pcm, sizeof(int16_t), n, f) == n; /* Vita: little endian */
	return fclose(f) == 0 && ok;
}

void dwm_record(int secs, bool raw48, const char *path)
{
	if (g.thread >= 0) {
		DW_LOGW("micrec: il microfono è in uso");
		return;
	}
	init_once();
	if (secs < 1)
		secs = 5;
	if (secs > REC_MAX_S)
		secs = REC_MAX_S;
	const int type = raw48 ? SCE_AUDIO_IN_PORT_TYPE_RAW : SCE_AUDIO_IN_PORT_TYPE_VOICE;
	const unsigned grain = raw48 ? 768u : (unsigned)MIC_GRAIN, rate = raw48 ? 48000u : (unsigned)DW_VOICE_RATE;
	const unsigned blocks = ((unsigned)secs * rate + grain - 1) / grain;
	const unsigned block_us = grain * 1000000u / rate;
	int16_t *pcm = memalign(256, (size_t)blocks * grain * sizeof(int16_t)); /* allineato come in partita */
	if (!pcm) {
		DW_LOGW("micrec: memoria non disponibile");
		return;
	}
	int port = sceAudioInOpenPort((SceAudioInPortType)type, (int)grain, (int)rate, SCE_AUDIO_IN_PARAM_FORMAT_S16_MONO);
	if (port < 0) {
		DW_LOGW("micrec: %s %u kHz non aperta (0x%08x)", port_name(type), rate / 1000, (unsigned)port);
		free(pcm);
		return;
	}
	int route;
	bool hp;
	dwm_probe_route(&route, &hp);
	DW_LOGI("micrec: registro %d s da %s %u kHz (via %s, cuffie %s)", secs, port_name(type), rate / 1000,
	        dwm_route_name(route), hp ? "sì" : "no");
	unsigned got = 0, fails = 0, late = 0, first = 0, dmax = 0;
	int ferr = 0;
	uint64_t sum = 0, t = dw_time_us();
	for (unsigned b = 0; b < blocks; b++) {
		int r = sceAudioInInput(port, pcm + (size_t)got * grain);
		uint64_t now = dw_time_us();
		unsigned d = (unsigned)(now - t);
		t = now;
		if (r < 0) {
			ferr = r;
			if (++fails >= MIC_FAIL_READS)
				break;
			sceKernelDelayThread(block_us);
			continue;
		}
		if (got++ == 0)
			first = d;
		else {
			sum += d;
			dmax = d > dmax ? d : dmax;
			late += d > block_us * 3 / 2;
		}
	}
	sceAudioInReleasePort(port);
	const unsigned n = got * grain;
	bool saved = n > 0 && wav_write(path, pcm, n, rate);
	DW_LOGI("micrec: WAV %s %s (%u campioni a %u kHz); letture: la prima dopo %u µs, poi media %u µs e massimo "
	        "%u µs (blocco da %u µs), %u in ritardo di oltre metà blocco, %u fallite (0x%08x)",
	        path, saved ? "salvato" : "NON salvato", n, rate / 1000, first,
	        got > 1 ? (unsigned)(sum / (got - 1)) : 0u, dmax, block_us, late, fails, (unsigned)ferr);
	/* livelli per frame da 10 ms, senza filtro né guadagno */
	const unsigned fr = rate / 100;
	unsigned nf = n / fr;
	if (nf > REC_MAX_FRAMES)
		nf = REC_MAX_FRAMES;
	if (nf == 0) {
		free(pcm);
		return;
	}
	static float lv[REC_MAX_FRAMES], srt[REC_MAX_FRAMES];
	double dc = 0.0;
	int peak = 0;
	unsigned clip = 0;
	for (unsigned i = 0; i < n; i++) {
		int a = pcm[i] < 0 ? -pcm[i] : pcm[i];
		dc += pcm[i];
		peak = a > peak ? a : peak;
		clip += a >= 32767;
	}
	for (unsigned k = 0; k < nf; k++)
		lv[k] = pcm_dbfs(pcm + (size_t)k * fr, fr);
	memcpy(srt, lv, nf * sizeof(float));
	qsort(srt, nf, sizeof(float), cmp_float);
	DW_LOGI("micrec: primi frame %.1f %.1f %.1f %.1f %.1f dBFS (avvio della cattura)", (double)lv[0],
	        (double)lv[nf > 1 ? 1 : 0], (double)lv[nf > 2 ? 2 : 0], (double)lv[nf > 3 ? 3 : 0], (double)lv[nf > 4 ? 4 : 0]);
	DW_LOGI("micrec: %u frame da 10 ms senza filtro: minimo %.1f, 10%% %.1f, mediana %.1f, 90%% %.1f, massimo %.1f "
	        "dBFS; picco %d (%.1f dBFS), %u campioni al limite, continua %.0f",
	        nf, (double)srt[0], (double)pct(srt, nf, 10), (double)pct(srt, nf, 50), (double)pct(srt, nf, 90),
	        (double)srt[nf - 1], peak, 20.0 * log10((double)(peak ? peak : 1) / 32768.0), clip, dc / (double)n);
	if (!raw48) {
		/* cosa farebbe la pulizia di partita con la configurazione attuale (micset) */
		static dw_voice v;
		dw_voice_init(&v, &g.cfg.voice);
		uint32_t sent = 0;
		float noise1 = v.noise_db, noise3 = v.noise_db;
		for (unsigned k = 0; k < nf; k++) {
			dw_voice_feed(&v, pcm + (size_t)k * fr, fr, rec_count, &sent);
			lv[k] = v.level_db;
			if (k == 99)
				noise1 = v.noise_db;
			if (k == 299)
				noise3 = v.noise_db;
		}
		memcpy(srt, lv, nf * sizeof(float));
		qsort(srt, nf, sizeof(float), cmp_float);
		float thr = v.noise_db + v.cfg.open_above_db;
		if (thr < v.cfg.open_min_dbfs)
			thr = v.cfg.open_min_dbfs;
		/* registrazione più corta di 1 s o 3 s: la stima a quel punto non esiste */
		char n1[16] = "n/d", n3[16] = "n/d";
		if (nf > 99)
			snprintf(n1, sizeof n1, "%.1f", (double)noise1);
		if (nf > 299)
			snprintf(n3, sizeof n3, "%.1f", (double)noise3);
		DW_LOGI("micrec: dopo filtro e guadagno (x%.1f): minimo %.1f, 10%% %.1f, mediana %.1f, 90%% %.1f, massimo "
		        "%.1f dBFS; rumore di fondo stimato %.1f dBFS (dopo 1 s %s, dopo 3 s %s), soglia di apertura "
		        "%.1f; gate aperto %u volte, %u frame su %u mandati a Opus (%u%%), limitatore su %u campioni",
		        (double)v.cfg.gain, (double)srt[0], (double)pct(srt, nf, 10), (double)pct(srt, nf, 50),
		        (double)pct(srt, nf, 90), (double)srt[nf - 1], (double)v.noise_db, n1, n3, (double)thr,
		        (unsigned)v.opens, (unsigned)sent, nf, (unsigned)(100u * sent / nf), (unsigned)v.limited);
	}
	free(pcm);
}
#endif
