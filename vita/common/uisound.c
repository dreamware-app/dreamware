/* SPDX-License-Identifier: AGPL-3.0-or-later */
#include "uisound.h"

#include "dw/log.h"

#include <psp2/audioout.h>
#include <psp2/kernel/threadmgr.h>

#include <math.h>
#include <string.h>

#define RATE 48000
#define GRAIN 256
#define MAX_SAMPLES (RATE / 4) /* 250 ms al massimo per suono */
#define AMP 4600.0f            /* ~14% del fondo scala: discreti */

static int16_t g_pcm[UISND_COUNT][MAX_SAMPLES];
static int g_len[UISND_COUNT];
static volatile int g_pending = -1;
static volatile bool g_enabled = true;
static SceUID g_sema = -1;
static int g_port = -1;
/* Due blocchi alternati: sceAudioOutOutput non copia i campioni, il dispositivo
 * li legge mentre li suona (come in audio_vita.c). Il blocco appena passato si
 * riscrive solo dopo il ritorno della chiamata successiva. */
static int16_t g_buf[2][GRAIN];
static unsigned g_cur;

/* Un "pop" morbido, aggiunto a buf: seno puro con l'altezza che scende un poco
 * all'inizio (da f0 a f1, come una goccia), attacco dolce di 4 ms e coda
 * esponenziale; poi un filtro passa-basso leggero (vedi synth). Niente
 * armoniche: un suono tondo, basso e corto. */
static void pop(int16_t *buf, int *len, float start_ms, float f0, float f1, float dur_ms, float gain)
{
	int s0 = (int)(start_ms * RATE / 1000.0f), n = (int)(dur_ms * RATE / 1000.0f);
	float attack = RATE * 0.004f, tau = n / 4.0f, glide = RATE * 0.008f;
	float phase = 0.0f;
	for (int i = 0; i < n && s0 + i < MAX_SAMPLES; i++) {
		float f = f1 + (f0 - f1) * expf(-(float)i / glide);
		phase += 2.0f * (float)M_PI * f / RATE;
		float rise = i < attack ? 0.5f - 0.5f * cosf((float)M_PI * i / attack) : 1.0f;
		float env = rise * expf(-(float)i / tau);
		int idx = s0 + i;
		int x = buf[idx] + (int)(sinf(phase) * env * AMP * gain);
		buf[idx] = (int16_t)(x > 32767 ? 32767 : x < -32768 ? -32768 : x);
	}
	if (s0 + n > *len)
		*len = s0 + n < MAX_SAMPLES ? s0 + n : MAX_SAMPLES;
}

/* passa-basso a un polo (~2,2 kHz): toglie ogni spigolo rimasto */
static void soften(int16_t *buf, int len)
{
	const float a = 0.25f;
	float y = 0.0f;
	for (int i = 0; i < len; i++) {
		y += a * ((float)buf[i] - y);
		buf[i] = (int16_t)y;
	}
}

static void synth(void)
{
	memset(g_pcm, 0, sizeof(g_pcm));
	/* note basse (Sol3..Re5) e brevi; spostarsi è il suono più leggero */
	pop(g_pcm[UISND_MOVE], &g_len[UISND_MOVE], 0, 600, 440, 48, 0.62f);
	pop(g_pcm[UISND_CATEGORY], &g_len[UISND_CATEGORY], 0, 500, 370, 62, 0.72f);
	pop(g_pcm[UISND_SELECT], &g_len[UISND_SELECT], 0, 440, 392, 50, 0.8f);
	pop(g_pcm[UISND_SELECT], &g_len[UISND_SELECT], 55, 640, 587, 90, 0.8f);
	pop(g_pcm[UISND_BACK], &g_len[UISND_BACK], 0, 640, 587, 50, 0.72f);
	pop(g_pcm[UISND_BACK], &g_len[UISND_BACK], 55, 440, 392, 90, 0.72f);
	pop(g_pcm[UISND_TICK], &g_len[UISND_TICK], 0, 680, 520, 36, 0.5f);
	pop(g_pcm[UISND_UNLOCK], &g_len[UISND_UNLOCK], 0, 420, 392, 90, 0.75f);
	pop(g_pcm[UISND_UNLOCK], &g_len[UISND_UNLOCK], 70, 530, 494, 90, 0.75f);
	pop(g_pcm[UISND_UNLOCK], &g_len[UISND_UNLOCK], 140, 630, 587, 160, 0.75f);
	for (int k = 0; k < UISND_COUNT; k++)
		soften(g_pcm[k], g_len[k]);
}

/* un blocco nel buffer libero; fade = sfumato a zero (suono interrotto) */
static void out_grain(const int16_t *src, int n, bool fade)
{
	int16_t *b = g_buf[g_cur];
	for (int i = 0; i < GRAIN; i++)
		b[i] = i < n ? (fade ? (int16_t)(src[i] * (GRAIN - i) / GRAIN) : src[i]) : 0;
	sceAudioOutOutput(g_port, b);
	g_cur ^= 1;
}

static int sound_thread(SceSize args, void *argp)
{
	(void)args;
	(void)argp;
	for (;;) {
		sceKernelWaitSema(g_sema, 1, NULL);
		int k = g_pending;
		g_pending = -1;
		if (k < 0 || k >= UISND_COUNT || !g_enabled || g_port < 0)
			continue;
		for (int pos = 0; pos < g_len[k]; pos += GRAIN) {
			int n = g_len[k] - pos < GRAIN ? g_len[k] - pos : GRAIN;
			if (g_pending >= 0) { /* un suono nuovo interrompe questo: 5 ms a sfumare, niente clic */
				out_grain(g_pcm[k] + pos, n, true);
				break;
			}
			out_grain(g_pcm[k] + pos, n, false);
		}
		if (g_pending < 0)
			out_grain(NULL, 0, false); /* un blocco di silenzio: l'ultimo blocco suona fino in fondo */
	}
	return 0;
}

bool uisnd_init(void)
{
	if (g_sema >= 0)
		return true;
	synth();
	g_port = sceAudioOutOpenPort(SCE_AUDIO_OUT_PORT_TYPE_VOICE, GRAIN, RATE, SCE_AUDIO_OUT_MODE_MONO);
	if (g_port < 0) {
		DW_LOGW("suoni dei menu: porta audio non disponibile: 0x%08x", (unsigned)g_port);
		return false;
	}
	g_sema = sceKernelCreateSema("dw_uisnd", 0, 0, 16, NULL);
	/* sul core dell'audio del gioco, sotto di lui (priorità 64): suona solo nei menu */
	SceUID th = sceKernelCreateThread("dw_uisnd", sound_thread, 150, 16 * 1024, 0, SCE_KERNEL_CPU_MASK_USER_2, NULL);
	if (g_sema < 0 || th < 0 || sceKernelStartThread(th, 0, NULL) < 0) {
		DW_LOGW("suoni dei menu: thread non avviato");
		return false;
	}
	return true;
}

void uisnd_set_enabled(bool on)
{
	g_enabled = on;
}

void uisnd_play(uisnd_kind k)
{
	if (!g_enabled || g_sema < 0)
		return;
	g_pending = (int)k;
	sceKernelSignalSema(g_sema, 1);
}
