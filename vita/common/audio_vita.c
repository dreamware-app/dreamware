/* SPDX-License-Identifier: AGPL-3.0-or-later */
#include "audio_vita.h"

#include "dw/log.h"
#include "dw/net.h" /* dw_time_us */

#include <opus/opus.h>
#include <psp2/audioout.h>
#include <psp2/kernel/threadmgr.h>

#include <string.h>

/* Campioni per sceAudioOutOutput (multiplo di 64): DW_APLAY_GRAIN, 4 ms. Il blocco
 * successivo si prepara mentre questo suona, quindi un frame si preleva fino a un blocco
 * e mezzo prima di suonarlo: con 192 al massimo ~8 ms, con 512 erano ~21 ms. */
#define XRUN_US 100 /* Output tornata subito: il blocco precedente era già finito (buco) */
#define AUDIO_THREAD_PRIO 64

static struct {
	SceUID thread;
	SceKernelLwMutexWork mtx;
	bool mtx_ok;
	volatile bool stop, running;
	bool zombie; /* thread rimasto vivo dopo dwa_stop: il modulo non si riavvia */
	OpusDecoder *dec;
	int port;
	/* Due blocchi alternati: sceAudioOutOutput non copia i campioni, il
	 * dispositivo li legge mentre li suona. Riscrivere lo stesso blocco subito
	 * dopo averlo passato corrompe quello in riproduzione (suono "graffiato"). */
	int16_t pcm[2][DW_APLAY_GRAIN * 2];
	unsigned cur; /* blocco da riempire */
	dw_aplay ap;  /* coda e decisioni (core) */
	dwa_stats st; /* parte della Vita (p si copia da ap.st alla lettura) */
} a;

/* fuori da a: dwa_start la azzera, il modo resta fra una partita e l'altra */
static volatile int g_mode = DW_APLAY_MODE_NEW;
static uint32_t g_gen;

const char *dwa_mode_name(int mode)
{
	return mode == DW_APLAY_MODE_OLD ? "comportamento di prima"
	                                 : "niente frame tenuti dopo le pause, mai dietro al modo 0, dissolvenze, silenzi morbidi";
}

void dwa_set_mode(int mode)
{
	g_mode = mode == DW_APLAY_MODE_OLD ? DW_APLAY_MODE_OLD : DW_APLAY_MODE_NEW;
	DW_LOGI("audio: modo %d (%s)%s", g_mode, dwa_mode_name(g_mode),
	        a.running ? ", dal prossimo frame" : ", dalla prossima partita");
}

int dwa_get_mode(void)
{
	return g_mode;
}

/* Una chiamata a libopus (data NULL = PLC per max campioni), misurata */
static int cb_decode(void *user, const uint8_t *data, int len, int16_t *pcm, int max)
{
	(void)user;
	uint64_t t0 = dw_time_us();
	int r = opus_decode(a.dec, data, len, pcm, max, 0);
	uint64_t dt = dw_time_us() - t0;
	a.st.opus_ops++;
	a.st.decode_us_total += dt;
	if (dt > a.st.decode_us_max)
		a.st.decode_us_max = dt;
	return r;
}

static void cb_lock(void *user)
{
	(void)user;
	sceKernelLockLwMutex(&a.mtx, 1, NULL);
}

static void cb_unlock(void *user)
{
	(void)user;
	sceKernelUnlockLwMutex(&a.mtx, 1);
}

static uint64_t cb_now(void *user)
{
	(void)user;
	return dw_time_us();
}

static int audio_thread(SceSize args, void *argp)
{
	(void)args;
	(void)argp;
	bool prev_ok = false; /* l'Output precedente ha accodato un blocco */
	while (!a.stop) {
		dw_aplay_set_mode(&a.ap, g_mode); /* vale dal prelievo successivo */
		int16_t *out = a.pcm[a.cur];
		dw_aplay_block(&a.ap, out);
		/* blocca finché il blocco precedente non è finito: è il dispositivo a
		 * dare il ritmo. Questo blocco resta in uso fino al prossimo ritorno. */
		uint64_t t = dw_time_us();
		int r = sceAudioOutOutput(a.port, out);
		uint64_t dt = dw_time_us() - t;
		if (r < 0) {
			a.st.out_errors++;
			a.st.out_last_error = r;
			dw_sleep_ms(4);
		} else if (prev_ok && dt < XRUN_US) {
			a.st.xruns++; /* preparato troppo tardi: il dispositivo è rimasto senza campioni */
		}
		prev_ok = r >= 0;
		a.cur ^= 1;
		a.st.outputs++;
	}
	sceAudioOutOutput(a.port, NULL); /* attende la fine dell'ultimo blocco prima del rilascio della porta */
	return 0;
}

bool dwa_start(unsigned channels, unsigned rate, unsigned frame_samples, unsigned target)
{
	if (a.zombie) {
		DW_LOGE("audio: il thread della sessione precedente non si è fermato, niente audio");
		return false;
	}
	memset(&a, 0, sizeof(a));
	a.thread = -1;
	a.port = -1;
	a.st.gen = ++g_gen;
	const dw_aplay_io io = {cb_decode, cb_lock, cb_unlock, cb_now, NULL, NULL};
	/* Il PLC deve durare esattamente un frame, multiplo di 2,5 ms (120 campioni) */
	if (channels != 2 || rate != 48000 || !dw_aplay_init(&a.ap, &io, frame_samples, target, g_mode)) {
		DW_LOGW("audio: formato non supportato (%u canali, %u Hz, %u campioni)", channels, rate, frame_samples);
		return false;
	}
	int err = 0;
	a.dec = opus_decoder_create(48000, 2, &err);
	if (!a.dec || err != OPUS_OK) {
		DW_LOGE("audio: decoder Opus non creato (%d)", err);
		dwa_stop();
		return false;
	}
	a.port = sceAudioOutOpenPort(SCE_AUDIO_OUT_PORT_TYPE_MAIN, DW_APLAY_GRAIN, 48000, SCE_AUDIO_OUT_MODE_STEREO);
	if (a.port < 0) {
		DW_LOGE("audio: porta audio non aperta: 0x%08x", (unsigned)a.port);
		dwa_stop();
		return false;
	}
	int vol[2] = {SCE_AUDIO_VOLUME_0DB, SCE_AUDIO_VOLUME_0DB};
	sceAudioOutSetVolume(a.port, (SceAudioOutChannelFlag)(SCE_AUDIO_VOLUME_FLAG_L_CH | SCE_AUDIO_VOLUME_FLAG_R_CH), vol);
	a.mtx_ok = sceKernelCreateLwMutex(&a.mtx, "dw_aq", 0, 0, NULL) >= 0;
	if (!a.mtx_ok) {
		DW_LOGE("audio: mutex non creato");
		dwa_stop();
		return false;
	}
	/* 128 KB di stack: libopus alloca sullo stack i buffer della decodifica */
	a.thread = sceKernelCreateThread("dw_audio", audio_thread, AUDIO_THREAD_PRIO, 128 * 1024, 0,
	                                 SCE_KERNEL_CPU_MASK_USER_2, NULL);
	if (a.thread < 0) {
		DW_LOGE("audio: thread non creato (0x%08x)", (unsigned)a.thread);
		dwa_stop();
		return false;
	}
	a.running = true; /* prima dell'avvio: i frame si accodano da subito */
	int r = sceKernelStartThread(a.thread, 0, NULL);
	if (r < 0) {
		DW_LOGE("audio: thread non avviato (0x%08x)", (unsigned)r);
		sceKernelDeleteThread(a.thread);
		a.thread = -1;
		dwa_stop();
		return false;
	}
	DW_LOGI("audio: pronto, Opus 48 kHz stereo, frame da %u campioni, blocchi da %u, coda obiettivo %u; modo %d (%s)",
	        frame_samples, DW_APLAY_GRAIN, a.ap.target, g_mode, dwa_mode_name(g_mode));
	return true;
}

void dwa_push(const uint8_t *opus, size_t len, uint16_t seq)
{
	if (!a.running)
		return;
	dw_aplay_push(&a.ap, opus, len, seq);
}

void dwa_stop(void)
{
	a.running = false;
	if (a.thread >= 0) {
		a.stop = true;
		SceUInt timeout = 1000 * 1000;
		if (sceKernelWaitThreadEnd(a.thread, NULL, &timeout) < 0) {
			/* il thread potrebbe ancora usare decoder, porta e mutex: non si
			 * libera niente e il modulo non si riavvia */
			DW_LOGE("audio: il thread non si è fermato, risorse lasciate allocate");
			a.zombie = true;
			return;
		}
		sceKernelDeleteThread(a.thread);
		a.thread = -1;
	}
	if (a.port >= 0) {
		int r = sceAudioOutReleasePort(a.port);
		if (r < 0)
			DW_LOGW("audio: rilascio della porta fallito: 0x%08x", (unsigned)r);
		a.port = -1;
	}
	if (a.dec) {
		opus_decoder_destroy(a.dec);
		a.dec = NULL;
	}
	if (a.mtx_ok) {
		sceKernelDeleteLwMutex(&a.mtx);
		a.mtx_ok = false;
	}
}

dwa_stats dwa_get_stats(void)
{
	/* copia senza lock: ogni campo ha un solo scrittore (o i due thread sotto il lock della
	 * coda), sono solo statistiche */
	dwa_stats s = a.st;
	s.p = a.ap.st;
	return s;
}
