/* SPDX-License-Identifier: AGPL-3.0-or-later */
#include "video_vita.h"
#include "videodec_async.h"

#include "dw/log.h"
#include "dw/net.h" /* dw_time_us */

#include <psp2/display.h>
#include <psp2/kernel/sysmem.h>
#include <psp2/sysmodule.h>
#include <psp2/videodec.h>

#include <psp2/kernel/threadmgr.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Modalità a bassa latenza del decoder, da chiamare prima di
 * sceVideodecInitLibrary; 0 = ritardo minimo. Lo stub di VitaSDK la importa da
 * SceVideodecUser, dove sul firmware 3.65 non c'è (l'import resta irrisolto e la
 * chiamata fa crashare l'app): si usa lo stub di vita/stubs, libreria
 * SceVideodecLowDelayUser come in Moonlight per Vita. */
int dw_sceAvcdecSetLowDelayModeNongameapp(SceVideodecType codec, int32_t mode);

/* Massimo dei frame di riferimento accettato a 960x544: il percorso pubblico si
 * comporta come un decoder di livello 3.1 (DPB di 18000 macroblocchi = 8 frame);
 * con 9, quanti ne dichiara la PS5, sceVideodecInitLibrary risponde 0x80620802. */
#define MAX_REFS 8
#define PULL_MAX 1      /* AU vuoti al massimo dopo ogni AU */
#define PULL_BACKOFF 30 /* AU senza pull dopo un pull rimasto vuoto */

#define W 960
#define H 544
#define VISIBLE_H 540 /* la PS5 manda 960x540 codificato in 960x544 (righe 540-543: riempimento) */
#define PITCH 960                         /* in pixel: multiplo di 64 per lo schermo */
#define FB_COUNT 4 /* con il vsync: uno sullo schermo, uno in attesa del vblank, uno per decodificare, uno di riserva */
#define FB_SIZE (2 * 1024 * 1024)          /* 960*544*4 arrotondato a 256 KiB (CDRAM) */
#define ES_SIZE (1024 * 1024)              /* access unit più grande accettato */
#define ALIGN_UP(x, a) (((x) + (a) - 1) & ~((a) - 1))
#define PROBE_ARRIVALS 64   /* AU in volo nel decoder: bastano pochi frame */
#define PROBE_MAX_SAMPLES 2048
#define PROBE_RING 128
#define TRACE_MAX 8192

/* Traccia della prima inizializzazione e delle prime decodifiche (debug). */
static bool g_trace = true;
#define TRACE(...)                    \
	do {                              \
		if (g_trace)                  \
			DW_LOGD(__VA_ARGS__);     \
	} while (0)

static struct {
	bool lib, decoder;
	dwv_config cfg;
	SceAvcdecCtrl ctrl;
	SceUID dec_mem; /* memoria del decoder in RAM (ripiego, solo per questa partita) */
	void *es, *fb[FB_COUNT]; /* i buffer della sessione (g_es, g_fb) durante la partita */
	int shown, next; /* framebuffer sullo schermo (o in attesa del vblank) e prossima destinazione */
	/* vsync: il flip vale al vblank successivo, fino ad allora sullo schermo resta
	 * on_screen; flip_vcount = vblank contati al momento dell'ultimo flip */
	int on_screen;
	unsigned flip_vcount;
	/* menu sopra il gioco: niente frame sullo schermo, la GPU disegna l'ultimo
	 * (latest) e lo tiene bloccato (locked) mentre lo legge; protetti da g_spin */
	bool overlay;
	int latest, locked;
	/* riquadri del client (statistiche, avvisi), copiati in ogni frame */
	struct dwv_osd {
		const uint32_t *px;
		int w, h, stride, x, y;
	} osd[DWV_OSD_SLOTS];
	/* misura della latenza: arrivo dalla rete di ogni AU (per numero d'invio,
	 * che col pts esce con l'immagine) e cambiamento di una zona dello schermo */
	uint64_t cur_arrival_us;
	uint64_t arrival_us[PROBE_ARRIVALS];
	bool probe_on;
	int probe_x0, probe_y0, probe_x1, probe_y1, probe_step, probe_n;
	uint8_t probe_prev[PROBE_MAX_SAMPLES];
	bool probe_have_prev;
	dwv_probe_rec probe_ring[PROBE_RING];
	volatile uint32_t probe_w;
	bool started;    /* primo IDR già inviato */
	unsigned pull_backoff; /* AU da attendere prima del prossimo pull */
	bool pulls_off;        /* un pull ha dato errore: niente più pull */
	bool rp_active;        /* configurazione 2 + low-delay 6 attivi: ogni AU dà la sua immagine */
	dwv_stats st;
	/* cattura di un'immagine (prove dei colori) */
	void *cap_buf;
	size_t cap_size;
	uint32_t cap_pts;
	bool cap_armed, cap_done;
} v;

/* Sezioni critiche di poche istruzioni fra il thread del decoder (core 1) e
 * quello dell'interfaccia: basta uno spinlock. */
static volatile char g_spin;

static void spin_lock(void)
{
	while (__atomic_test_and_set(&g_spin, __ATOMIC_ACQUIRE))
		;
}

static void spin_unlock(void)
{
	__atomic_clear(&g_spin, __ATOMIC_RELEASE);
}

void dwv_set_overlay(bool on)
{
	spin_lock();
	v.overlay = on;
	spin_unlock();
}

void dwv_overlay_shown(void)
{
	spin_lock();
	if (v.overlay)
		v.shown = v.on_screen = -1; /* sullo schermo c'è la GPU: il buffer di prima si può riusare */
	spin_unlock();
}

void dwv_probe_set(int x0, int y0, int x1, int y1, int step)
{
	int n = 0;
	if (step > 0 && x0 >= 0 && y0 >= 0 && x1 <= W && y1 <= H && x1 > x0 && y1 > y0)
		n = ((x1 - x0 + step - 1) / step) * ((y1 - y0 + step - 1) / step);
	v.probe_on = false;
	if (n <= 0 || n > PROBE_MAX_SAMPLES)
		return;
	v.probe_x0 = x0;
	v.probe_y0 = y0;
	v.probe_x1 = x1;
	v.probe_y1 = y1;
	v.probe_step = step;
	v.probe_n = n;
	v.probe_have_prev = false;
	__atomic_store_n(&v.probe_on, true, __ATOMIC_RELEASE);
}

void dwv_probe_off(void)
{
	__atomic_store_n(&v.probe_on, false, __ATOMIC_RELEASE);
}

bool dwv_probe_read(uint32_t *cursor, dwv_probe_rec *out)
{
	uint32_t w = __atomic_load_n(&v.probe_w, __ATOMIC_ACQUIRE);
	if (*cursor == w)
		return false;
	if (w - *cursor > PROBE_RING)
		*cursor = w - PROBE_RING; /* rimasto indietro: i più vecchi sono persi */
	*out = v.probe_ring[*cursor % PROBE_RING];
	(*cursor)++;
	return true;
}

/* Cambiamento della zona sorvegliata rispetto all'immagine precedente: somma
 * delle differenze di luminanza su una griglia di punti, letta dal framebuffer
 * in CDRAM (lento senza cache: solo durante la misura, ~1000 punti). */
static void probe_frame(int dst, uint32_t pts, bool pts_ok)
{
	const uint32_t *fb = (const uint32_t *)v.fb[dst];
	const uint8_t *luma = (const uint8_t *)v.fb[dst]; /* NV12: piano della luminanza */
	uint32_t sad = 0;
	int k = 0;
	for (int y = v.probe_y0; y < v.probe_y1; y += v.probe_step)
		for (int x = v.probe_x0; x < v.probe_x1; x += v.probe_step) {
			uint8_t l;
			if (v.cfg.yuv) {
				l = luma[(size_t)y * PITCH + x];
			} else {
				uint32_t p = fb[(size_t)y * PITCH + x];
				l = (uint8_t)((((p & 0xff) * 2) + (((p >> 8) & 0xff) * 5) + ((p >> 16) & 0xff)) >> 3);
			}
			if (v.probe_have_prev)
				sad += (uint32_t)(l > v.probe_prev[k] ? l - v.probe_prev[k] : v.probe_prev[k] - l);
			v.probe_prev[k++] = l;
		}
	bool first = !v.probe_have_prev;
	v.probe_have_prev = true;
	if (first)
		return;
	dwv_probe_rec *r = &v.probe_ring[v.probe_w % PROBE_RING];
	r->seq = v.st.output;
	r->t_arrival_us = pts_ok ? v.arrival_us[pts % PROBE_ARRIVALS] : 0;
	r->t_decoded_us = dw_time_us();
	r->sad = sad;
	r->samples = (uint32_t)k;
	__atomic_store_n(&v.probe_w, v.probe_w + 1, __ATOMIC_RELEASE);
}

void dwv_set_osd(int slot, const uint32_t *px, int w, int h, int stride, int x, int y)
{
	if (slot < 0 || slot >= DWV_OSD_SLOTS)
		return;
	if (px && (w <= 0 || h <= 0 || x < 0 || y < 0 || x + w > W || y + h > H))
		px = NULL; /* fuori dallo schermo: niente */
	spin_lock();
	v.osd[slot] = (struct dwv_osd){px, w, h, stride, x, y};
	spin_unlock();
}

/* Le ultime 4 righe del frame decodificato sono il riempimento del codificatore
 * (di solito una copia dell'ultima riga dell'immagine): sullo schermo una sottile
 * striscia. Si fanno nere (opache: anche il menu le disegna), ~15 KB per frame. */
static void blank_padding(int dst)
{
	uint32_t *p = (uint32_t *)v.fb[dst] + (size_t)VISIBLE_H * PITCH;
	for (size_t i = 0; i < (size_t)(H - VISIBLE_H) * PITCH; i++)
		p[i] = 0xFF000000u; /* nero, alfa pieno (A8B8G8R8) */
}

/* poche righe copiate da RAM a CDRAM (~50 µs a riquadro): niente lettura del frame */
static void osd_blit(int dst)
{
	struct dwv_osd o[DWV_OSD_SLOTS];
	spin_lock();
	memcpy(o, v.osd, sizeof(o));
	spin_unlock();
	uint32_t *fb = (uint32_t *)v.fb[dst];
	for (int i = 0; i < DWV_OSD_SLOTS; i++) {
		if (!o[i].px)
			continue;
		for (int r = 0; r < o[i].h; r++)
			memcpy(fb + (size_t)(o[i].y + r) * PITCH + o[i].x, o[i].px + (size_t)r * o[i].stride, (size_t)o[i].w * 4);
	}
}

void *dwv_lock_latest(void)
{
	spin_lock();
	int l = v.latest;
	v.locked = l;
	spin_unlock();
	return l >= 0 ? v.fb[l] : NULL;
}

void dwv_unlock(void)
{
	spin_lock();
	v.locked = -1;
	spin_unlock();
}

int dwv_frame_buffers(void **fb, size_t *size, int max)
{
	int n = 0;
	for (int i = 0; i < FB_COUNT && n < max; i++)
		if (v.fb[i])
			fb[n++] = v.fb[i];
	*size = FB_SIZE;
	return n;
}

void dwv_set_capture(uint32_t pts, void *buf, size_t size)
{
	v.cap_pts = pts;
	v.cap_buf = buf;
	v.cap_size = size;
	v.cap_done = false;
	v.cap_armed = buf != NULL;
}

bool dwv_captured(void)
{
	return v.cap_done;
}

static void *alloc_block(const char *name, unsigned type, size_t size, SceUID *uid);

/* Memoria del decoder in CDRAM: l'immagine esce molto prima (decodifica con
 * immagine 2,7 ms invece di 12, tasto -> immagine ~10 ms in meno: OSSERVAZIONI,
 * fase 4). Il blocco (~11 MB) si prende una volta e resta per tutta la vita
 * dell'app: dopo varie partite la CDRAM si frammenta e sceAvcdecCreateDecoder
 * rifiutava il blocco nuovo (0x80620009). Se lo rifiuta comunque, RAM normale. */
/* la configurazione 2 vale per tutto il processo, fino al riavvio dell'app */
static bool g_config2;
static SceUID g_dec_cdram_uid = -1;
static void *g_dec_cdram; /* allineato a 1 MiB dentro il blocco */
static size_t g_dec_cdram_size;

/* Il blocco si prende 1 MiB più grande e si usa la parte allineata a 1 MiB: un
 * blocco allineato solo a 256 KiB (0x62a40000) è stato rifiutato con 0x80620009,
 * mentre i blocchi presi per partita (allineati a 1 MiB per caso) andavano. */
static void *dec_cdram_get(size_t size)
{
	if (g_dec_cdram && g_dec_cdram_size >= size)
		return g_dec_cdram;
	if (g_dec_cdram) {
		sceKernelFreeMemBlock(g_dec_cdram_uid);
		g_dec_cdram = NULL;
		g_dec_cdram_uid = -1;
	}
	void *base = alloc_block("dw_avcdec_cdram", SCE_KERNEL_MEMBLOCK_TYPE_USER_CDRAM_RW, size + 1024 * 1024,
	                         &g_dec_cdram_uid);
	g_dec_cdram = base ? (void *)ALIGN_UP((uintptr_t)base, 1024 * 1024) : NULL;
	g_dec_cdram_size = g_dec_cdram ? size : 0;
	return g_dec_cdram;
}

/* Framebuffer del video (4 x 2 MiB di CDRAM) e buffer degli AU (1 MiB di RAM
 * contigua): presi una volta e mai liberati, come la memoria del decoder. Presi e
 * liberati a ogni partita, la CDRAM lasciata libera fra una partita e l'altra finiva
 * all'interfaccia (un glifo = una texture = 256 KiB) e alla terza partita della stessa
 * sessione mancava (0x80024309, niente video: OSSERVAZIONI, 2026-12-09). */
static SceUID g_fb_uid[FB_COUNT] = {-1, -1, -1, -1};
static void *g_fb[FB_COUNT];
static SceUID g_es_uid = -1;
static void *g_es;

static bool session_buffers_get(void)
{
	for (int i = 0; i < FB_COUNT; i++)
		if (!g_fb[i])
			g_fb[i] = alloc_block("dw_video_fb", SCE_KERNEL_MEMBLOCK_TYPE_USER_CDRAM_RW, FB_SIZE, &g_fb_uid[i]);
	if (!g_es)
		g_es = alloc_block("dw_avc_es", SCE_KERNEL_MEMBLOCK_TYPE_USER_MAIN_PHYCONT_NC_RW, ES_SIZE, &g_es_uid);
	bool ok = g_es != NULL;
	for (int i = 0; i < FB_COUNT; i++)
		ok = ok && g_fb[i];
	return ok;
}

void dwv_reserve(size_t dec_bytes)
{
	bool dec = dec_cdram_get(ALIGN_UP(dec_bytes, 1024 * 1024)) != NULL;
	bool bufs = session_buffers_get();
	DW_LOGI("video: memoria presa per tutta la sessione: decoder %u KiB in CDRAM%s, %d framebuffer da %u KiB in "
	        "CDRAM e %u KiB per gli AU%s",
	        (unsigned)(g_dec_cdram_size / 1024), dec ? "" : " (NON disponibile)", FB_COUNT, (unsigned)(FB_SIZE / 1024),
	        (unsigned)(ES_SIZE / 1024), bufs ? "" : " (NON tutti disponibili: si riprova alla partita)");
}

static void *alloc_block(const char *name, unsigned type, size_t size, SceUID *uid)
{
	*uid = sceKernelAllocMemBlock(name, type, size, NULL);
	void *base = NULL;
	if (*uid < 0 || sceKernelGetMemBlockBase(*uid, &base) < 0) {
		SceKernelFreeMemorySizeInfo mi;
		memset(&mi, 0, sizeof(mi));
		mi.size = sizeof(mi);
		sceKernelGetFreeMemorySize(&mi);
		DW_LOGE("video: memoria %s (%u KiB) non disponibile: 0x%08x (libere: CDRAM %d KiB, RAM contigua %d KiB)", name,
		        (unsigned)(size / 1024), (unsigned)*uid, mi.size_cdram / 1024, mi.size_phycont / 1024);
		*uid = -1;
		return NULL;
	}
	return base;
}

bool dwv_init(const dwv_config *cfg)
{
	g_trace = true;
	memset(&v, 0, sizeof(v));
	v.cfg = *cfg;
	v.dec_mem = -1;
	v.shown = v.on_screen = -1;
	v.latest = v.locked = -1;
	unsigned refs = cfg->ref_frames ? cfg->ref_frames : 1;
	if (refs > MAX_REFS)
		refs = MAX_REFS;

	TRACE("video: init: carico il modulo AVCDEC");
	int r = sceSysmoduleLoadModule(SCE_SYSMODULE_AVCDEC);
	TRACE("video: init: modulo 0x%08x", (unsigned)r);
	if (r < 0)
		DW_LOGW("video: modulo AVCDEC: 0x%08x (forse già caricato)", (unsigned)r);
	int ld_mode = 0;
	if (cfg->rp_mode) {
		/* sceVideodecSetConfig non è nelle intestazioni di VitaSDK: si cerca a
		 * runtime (una funzione che manca non fa crashare l'app) */
		const dwa_api *a = dwa_get();
		if (a->set_config) {
			r = a->set_config(SCE_VIDEODEC_TYPE_HW_AVCDEC, 2);
			DW_LOGI("video: configurazione 2 del decoder (come il Remote Play di Sony): 0x%08x", (unsigned)r);
		} else {
			r = -1;
			DW_LOGW("video: sceVideodecSetConfig non trovata: decoder come prima");
		}
		if (r >= 0) {
			g_config2 = true;
			ld_mode = 6; /* senza la configurazione 2 il modo 6 è rifiutato (0x80620002) */
		}
	} else if (g_config2) {
		DW_LOGW("video: la configurazione 2 resta attiva fino al riavvio dell'app (rp=0 non la toglie)");
	}
	if (cfg->low_delay || ld_mode) {
		TRACE("video: init: low-delay");
		r = dw_sceAvcdecSetLowDelayModeNongameapp(SCE_VIDEODEC_TYPE_HW_AVCDEC, ld_mode);
		DW_LOGI("video: modalità low-delay %d: 0x%08x", ld_mode, (unsigned)r);
		v.rp_active = ld_mode == 6 && r >= 0;
	}
	SceVideodecQueryInitInfoHwAvcdec init;
	memset(&init, 0, sizeof(init));
	init.size = sizeof(init);
	init.horizontal = W;
	init.vertical = H;
	init.numOfRefFrames = refs;
	init.numOfStreams = 1;
	TRACE("video: init: sceVideodecInitLibrary %ux%u, %u riferimenti", W, H, refs);
	r = sceVideodecInitLibrary(SCE_VIDEODEC_TYPE_HW_AVCDEC, &init);
	TRACE("video: init: InitLibrary 0x%08x", (unsigned)r);
	if (r < 0) {
		DW_LOGE("video: sceVideodecInitLibrary: 0x%08x", (unsigned)r);
		dwv_term(NULL);
		return false;
	}
	v.lib = true;

	SceAvcdecQueryDecoderInfo q = {W, H, refs};
	SceAvcdecDecoderInfo di;
	memset(&di, 0, sizeof(di));
	r = sceAvcdecQueryDecoderMemSize(SCE_VIDEODEC_TYPE_HW_AVCDEC, &q, &di);
	if (r < 0) {
		DW_LOGE("video: sceAvcdecQueryDecoderMemSize: 0x%08x", (unsigned)r);
		dwv_term(NULL);
		return false;
	}
	size_t dec_size = ALIGN_UP((size_t)di.frameMemSize, 1024 * 1024);
	TRACE("video: init: memoria del decoder %u byte (arrotondata %u KiB)", (unsigned)di.frameMemSize, (unsigned)(dec_size / 1024));
	bool cdram = cfg->decmem_cdram;
	void *dec = cdram ? dec_cdram_get(dec_size) : NULL; /* persistente: v.dec_mem resta -1 */
	if (!dec) {
		cdram = false;
		dec = alloc_block("dw_avcdec", SCE_KERNEL_MEMBLOCK_TYPE_USER_MAIN_PHYCONT_NC_RW, dec_size, &v.dec_mem);
	}
	/* buffer della sessione (dwv_reserve all'avvio; se allora mancavano, si riprova qui) */
	bool bufs_ok = session_buffers_get();
	if (bufs_ok) {
		v.es = g_es;
		for (int i = 0; i < FB_COUNT; i++) {
			v.fb[i] = g_fb[i];
			memset(v.fb[i], 0, FB_SIZE); /* nero all'inizio della partita */
		}
	}
	if (!dec || !bufs_ok) {
		dwv_term(NULL);
		return false;
	}
	TRACE("video: init: memoria allocata, creo il decoder");
	memset(&v.ctrl, 0, sizeof(v.ctrl));
	v.ctrl.frameBuf.pBuf = dec;
	v.ctrl.frameBuf.size = (uint32_t)dec_size;
	r = sceAvcdecCreateDecoder(SCE_VIDEODEC_TYPE_HW_AVCDEC, &v.ctrl, &q);
	if (r < 0 && cdram) {
		DW_LOGW("video: decoder in CDRAM rifiutato (0x%08x, %u KiB richiesti, blocco %p di %u KiB): uso la RAM normale",
		        (unsigned)r, (unsigned)(dec_size / 1024), dec, (unsigned)(g_dec_cdram_size / 1024));
		cdram = false;
		dec = alloc_block("dw_avcdec", SCE_KERNEL_MEMBLOCK_TYPE_USER_MAIN_PHYCONT_NC_RW, dec_size, &v.dec_mem);
		if (dec) {
			memset(&v.ctrl, 0, sizeof(v.ctrl));
			v.ctrl.frameBuf.pBuf = dec;
			v.ctrl.frameBuf.size = (uint32_t)dec_size;
			r = sceAvcdecCreateDecoder(SCE_VIDEODEC_TYPE_HW_AVCDEC, &v.ctrl, &q);
		}
	}
	if (r < 0) {
		DW_LOGE("video: sceAvcdecCreateDecoder: 0x%08x", (unsigned)r);
		dwv_term(NULL);
		return false;
	}
	v.decoder = true;
	DW_LOGI("video: decoder pronto %ux%u, %u frame di riferimento, memoria %u KiB in %s, low-delay %s%s, %s%s%s", W, H,
	        refs, (unsigned)(dec_size / 1024), cdram ? "CDRAM" : "RAM", cfg->low_delay || ld_mode ? "sì" : "no",
	        v.rp_active ? " (modo 6, configurazione 2)" : g_config2 ? " (configurazione 2 rimasta attiva)" : "",
	        cfg->vsync ? "vsync" : "flip immediato",
	        cfg->pts ? ", pts" : "", cfg->aud ? ", AUD in coda" : "");
	if (cfg->yuv || cfg->pull)
		DW_LOGI("video: prova: %s%s", cfg->yuv ? "uscita NV12 senza schermo " : "", cfg->pull ? "pull con AU vuoti" : "");
	return true;
}

static void show(int i)
{
	SceDisplayFrameBuf fb;
	memset(&fb, 0, sizeof(fb));
	fb.size = sizeof(fb);
	fb.base = v.fb[i];
	fb.pitch = PITCH;
	fb.pixelformat = SCE_DISPLAY_PIXELFORMAT_A8B8G8R8;
	fb.width = W;
	fb.height = H;
	int prev = v.shown;
	if (sceDisplaySetFrameBuf(&fb, v.cfg.vsync ? SCE_DISPLAY_SETBUF_NEXTFRAME : SCE_DISPLAY_SETBUF_IMMEDIATE) >= 0) {
		if (v.cfg.vsync) {
			/* il conteggio dei vblank si legge DOPO il flip: se ce n'è stato uno
			 * dall'ultimo flip (anche durante questa chiamata), il buffer di prima è
			 * sullo schermo fino al prossimo vblank; altrimenti resta quello di prima
			 * ancora (il nuovo flip sostituisce quello in attesa, mai apparso). Se il
			 * vblank cade fra il flip e la lettura, si protegge un buffer in più per
			 * un refresh: prudente, mai il contrario. */
			unsigned vc = (unsigned)sceDisplayGetVcount();
			spin_lock();
			if (vc != v.flip_vcount)
				v.on_screen = prev;
			v.flip_vcount = vc;
			v.shown = i;
			spin_unlock();
		} else {
			v.shown = i;
		}
		v.st.flips++;
	}
}

/* buffer da non riscrivere adesso (da chiamare con lo spinlock preso) */
static bool fb_busy(int i)
{
	if (i == v.shown || i == v.locked)
		return true;
	return v.cfg.vsync && i == v.on_screen && (unsigned)sceDisplayGetVcount() == v.flip_vcount;
}

static bool au_waiting(void); /* thread: un altro AU è già in coda */
static unsigned queue_depth(void);

/* traccia delle chiamate al decoder (esperimenti sulla latenza) */
typedef struct {
	uint32_t t_us, dur_us, au_len, pts_out, vcount;
	uint16_t held;
	uint8_t kind; /* 0 AU, 1 pull */
	uint8_t got, idr, qdepth;
} trace_rec;
static trace_rec g_tr[TRACE_MAX];
static uint32_t g_tr_n;
static uint64_t g_tr_t0;

static void trace_call(int kind, uint64_t t0, uint64_t dt, size_t len, bool idr, bool got, uint32_t pts_out)
{
	if (!v.cfg.trace || g_tr_n >= TRACE_MAX)
		return;
	if (!g_tr_n)
		g_tr_t0 = t0;
	trace_rec *r = &g_tr[g_tr_n++];
	r->t_us = (uint32_t)(t0 - g_tr_t0);
	r->dur_us = (uint32_t)dt;
	r->au_len = (uint32_t)len;
	r->pts_out = got ? pts_out : 0xFFFFFFFFu;
	r->vcount = (uint32_t)sceDisplayGetVcount();
	r->held = (uint16_t)(v.st.submitted - v.st.output);
	r->kind = (uint8_t)kind;
	r->got = got;
	r->idr = idr;
	r->qdepth = (uint8_t)queue_depth();
}

int dwv_trace_save(const char *path)
{
	FILE *f = fopen(path, "w");
	if (!f)
		return -1;
	fprintf(f, "t_us,dur_us,tipo,au_byte,idr,immagine,pts_uscita,trattenuti,coda,vcount\n");
	for (uint32_t i = 0; i < g_tr_n; i++) {
		const trace_rec *r = &g_tr[i];
		fprintf(f, "%u,%u,%s,%u,%u,%u,%d,%u,%u,%u\n", (unsigned)r->t_us, (unsigned)r->dur_us, r->kind ? "pull" : "au",
		        (unsigned)r->au_len, r->idr, r->got, r->got ? (int)r->pts_out : -1, r->held, r->qdepth,
		        (unsigned)r->vcount);
	}
	fclose(f);
	return (int)g_tr_n;
}

/* Un'immagine pronta: cattura, ritardo dal pts, sonda, schermo. */
static void present(int buf, const SceAvcdecPicture *pic, bool use_pts)
{
	if (v.cap_armed && pic->info.pts.upper == 0 && pic->info.pts.lower == v.cap_pts) {
		size_t n = v.cfg.yuv ? (size_t)PITCH * H * 3 / 2 : (size_t)PITCH * H * 4;
		memcpy(v.cap_buf, v.fb[buf], n < v.cap_size ? n : v.cap_size);
		v.cap_done = true;
		v.cap_armed = false;
	}
	if (use_pts && pic->info.pts.upper == 0) {
		uint32_t lag = (v.st.submitted - 1) - pic->info.pts.lower; /* frame di ritardo */
		v.st.lag_total += lag;
		v.st.lag_count++;
		if (lag > v.st.lag_max)
			v.st.lag_max = lag;
	}
	if (__atomic_load_n(&v.probe_on, __ATOMIC_ACQUIRE))
		probe_frame(buf, pic->info.pts.lower, use_pts && pic->info.pts.upper == 0);
	if (!v.cfg.yuv) {
		blank_padding(buf); /* prima di renderlo visibile, anche al menu */
		spin_lock();
		bool overlay = v.overlay;
		v.latest = buf;
		spin_unlock();
		if (!overlay) {
			osd_blit(buf);
			show(buf);
		}
	}
}

bool dwv_decode(const uint8_t *header, size_t header_len, const uint8_t *au, size_t len, bool idr)
{
	if (!v.decoder)
		return false;
	if (!v.started && !idr) {
		v.st.skipped++; /* il decoder parte da un IDR, preceduto da SPS e PPS */
		return true;
	}
	size_t hl = !v.started && header ? header_len : 0;
	/* AUD (NAL 9, primary_pic_type 7): un decoder che aspetta l'inizio dell'AU
	 * successivo per chiudere il frame lo vede subito */
	static const uint8_t aud[6] = {0x00, 0x00, 0x00, 0x01, 0x09, 0xF0};
	size_t tail = v.cfg.aud ? sizeof(aud) : 0;
	if (hl + len + tail > ES_SIZE) {
		v.st.errors++;
		return false;
	}
	memcpy(v.es, header, hl);
	memcpy((uint8_t *)v.es + hl, au, len);
	memcpy((uint8_t *)v.es + hl + len, aud, tail);

	/* destinazione: mai il buffer sullo schermo (né quello che lo resta fino al
	 * vblank, con il vsync) né quello che la GPU sta leggendo */
	spin_lock();
	int dst = v.next;
	for (int k = 0; k < FB_COUNT && fb_busy(dst); k++)
		dst = (dst + 1) % FB_COUNT;
	if (dst == v.latest)
		v.latest = -1; /* sta per essere riscritto: la GPU non deve prenderlo */
	spin_unlock();
	SceAvcdecAu a;
	memset(&a, 0, sizeof(a));
	/* senza low-delay il pts porta il numero d'invio, riletto nell'immagine in
	 * uscita per misurare quanti frame trattiene il decoder; in low-delay niente
	 * timestamp, come FFmpeg-vita */
	bool use_pts = !v.cfg.low_delay || v.cfg.pts;
	a.pts.upper = use_pts ? 0 : 0xFFFFFFFFu;
	a.pts.lower = use_pts ? v.st.submitted : 0xFFFFFFFFu;
	a.dts.upper = a.dts.lower = 0xFFFFFFFFu;
	a.es.pBuf = hl + len + tail ? v.es : NULL; /* niente dati: AU vuoto (flush) */
	a.es.size = (uint32_t)(hl + len + tail);
	SceAvcdecPicture pic;
	memset(&pic, 0, sizeof(pic));
	pic.size = sizeof(pic);
	pic.info.pts.upper = pic.info.pts.lower = 0xFFFFFFFFu;
	pic.frame.pixelType = v.cfg.yuv ? SCE_AVCDEC_PIXELFORMAT_YUV420_PACKED_RASTER : SCE_AVCDEC_PIXELFORMAT_RGBA8888;
	pic.frame.framePitch = PITCH;
	pic.frame.frameWidth = W;
	pic.frame.frameHeight = H;
	pic.frame.horizontalSize = W; /* come Moonlight */
	pic.frame.verticalSize = H;
	pic.frame.opt.rgba.alpha = 0xFF;
	/* cscCoefficient: da 0 a 7 l'immagine è identica (il decoder lo ignora); la
	 * conversione è già BT.709 a gamma limitata come lo stream della PS5,
	 * verificata al pixel contro ffmpeg (OSSERVAZIONI, colori). 0 = predefinito,
	 * come gli altri client: secondo i nomi di Vita3K 1 sarebbe BT.601 e 2 BT.709 */
	pic.frame.opt.rgba.cscCoefficient = v.cfg.csc_force ? v.cfg.csc : 0;
	pic.frame.pPicture[0] = v.fb[dst];
	if (v.cfg.yuv) /* piano della crominanza dopo quello della luminanza */
		pic.frame.pPicture[1] = (uint8_t *)v.fb[dst] + (size_t)PITCH * H;
	SceAvcdecPicture *pp = &pic;
	SceAvcdecArrayPicture arr;
	memset(&arr, 0, sizeof(arr));
	arr.numOfElm = 1;
	arr.pPicture = &pp;

	TRACE("video: decode: AU %u byte (intestazione %u), destinazione fb %d", (unsigned)(hl + len), (unsigned)hl, dst);
	v.arrival_us[v.st.submitted % PROBE_ARRIVALS] = v.cur_arrival_us ? v.cur_arrival_us : dw_time_us();
	v.cur_arrival_us = 0;
	uint64_t t0 = dw_time_us();
	int r = sceAvcdecDecode(&v.ctrl, &a, &arr);
	uint64_t dt = dw_time_us() - t0;
	TRACE("video: decode: ret 0x%08x, %u immagini, %u us", (unsigned)r, (unsigned)arr.numOfOutput, (unsigned)dt);
	if (v.st.submitted >= 3)
		g_trace = false; /* dopo i primi frame niente più pause */
	v.st.submitted++;
	v.st.decode_us_total += dt;
	if (dt > v.st.decode_us_max)
		v.st.decode_us_max = dt;
	if (r < 0) {
		if (v.st.errors++ < 5)
			DW_LOGW("video: sceAvcdecDecode: 0x%08x (AU di %u byte)", (unsigned)r, (unsigned)(hl + len));
		v.st.last_error = r;
		return false;
	}
	v.started = true;
	v.st.output += arr.numOfOutput;
	uint32_t held = v.st.submitted - v.st.output;
	if (held > v.st.held_max)
		v.st.held_max = held;
	/* Il decoder decodifica un frame per chiamata: all'avvio accumula una coda
	 * di 3-4 frame (le prime chiamate non restituiscono immagini) che a regime
	 * non si svuota più. Un AU vuoto decodifica il frame successivo della coda
	 * (costa come una decodifica, di più se non esce niente). Quindi: al massimo
	 * un pull per frame finché la coda non è vuota; se un pull torna vuoto si
	 * smette per un po'. L'immagine più recente sostituisce l'altra.
	 * Niente pull se un altro AU aspetta già: nelle scene ferme un pull costa
	 * ~12 ms e, con i ~6 ms della decodifica, il thread non terrebbe i 60 fps
	 * (la coda si riempie e si scartano frame). Il prossimo AU fa uscire comunque
	 * l'immagine trattenuta. */
	bool got = arr.numOfOutput > 0;
	if (got) {
		v.st.au_img_us += dt;
		v.st.au_img_n++;
	} else {
		v.st.au_noimg_us += dt;
		v.st.au_noimg_n++;
	}
	trace_call(0, t0, dt, hl + len, idr, got, pic.info.pts.lower);
	/* flip subito: l'immagine dell'AU va sullo schermo prima del pull, che scrive
	 * in un altro buffer (né quello sullo schermo né quello letto dalla GPU) */
	bool shown_au = false;
	if (got && v.cfg.flip_early) {
		present(dst, &pic, use_pts);
		shown_au = true;
	}
	int out = dst, pdst = dst;
	if (shown_au) {
		spin_lock();
		pdst = (dst + 1) % FB_COUNT;
		for (int k = 0; k < FB_COUNT && (fb_busy(pdst) || pdst == dst); k++)
			pdst = (pdst + 1) % FB_COUNT;
		if (pdst == v.latest)
			v.latest = -1;
		spin_unlock();
	}
	bool pulled_new = false;
	unsigned backoff = v.cfg.backoff_custom ? v.cfg.pull_backoff : PULL_BACKOFF;
	if (v.cfg.pull && v.pull_backoff > 0)
		v.pull_backoff--;
	bool backlog = v.cfg.pull && v.pull_backoff == 0 && v.st.submitted > v.st.output && au_waiting();
	if (backlog)
		v.st.pull_skipped++;
	/* con la configurazione 2 + low-delay 6 ogni AU restituisce la sua immagine:
	 * il pull serve solo se questo non l'ha data (i totali non bastano: dopo un
	 * errore restano sfasati per sempre e si farebbe un pull a vuoto a ogni frame) */
	if (v.cfg.pull && !v.pulls_off && v.pull_backoff == 0 && !backlog && (!v.rp_active || !got)) {
		uint64_t tp = dw_time_us();
		unsigned pull_max = v.cfg.pull_max ? v.cfg.pull_max : PULL_MAX;
		for (unsigned k = 0; k < pull_max && v.st.submitted > v.st.output; k++) {
			SceAvcdecAu e = a;
			e.es.pBuf = NULL;
			e.es.size = 0;
			SceAvcdecPicture pic2 = pic;
			pic2.info.pts.upper = pic2.info.pts.lower = 0xFFFFFFFFu;
			pic2.frame.pPicture[0] = v.fb[pdst];
			if (v.cfg.yuv)
				pic2.frame.pPicture[1] = (uint8_t *)v.fb[pdst] + (size_t)PITCH * H;
			SceAvcdecPicture *pp2 = &pic2;
			SceAvcdecArrayPicture arr2;
			memset(&arr2, 0, sizeof(arr2));
			arr2.numOfElm = 1;
			arr2.pPicture = &pp2;
			v.st.pulls++;
			uint64_t tk = dw_time_us();
			int rp = sceAvcdecDecode(&v.ctrl, &e, &arr2);
			uint64_t dk = dw_time_us() - tk;
			trace_call(1, tk, dk, 0, false, rp >= 0 && arr2.numOfOutput > 0, pic2.info.pts.lower);
			if (rp < 0) {
				/* errore (non pull vuoto): niente più pull in questa sessione */
				v.st.pull_errors++;
				v.pulls_off = true;
				DW_LOGW("video: pull: 0x%08x, pull disattivati", (unsigned)rp);
				break;
			}
			if (arr2.numOfOutput == 0) {
				v.st.pull_empty_us += dk;
				v.st.pull_empty_n++;
				v.pull_backoff = backoff;
				break;
			}
			v.st.pull_full_us += dk;
			v.st.pull_full_n++;
			v.st.pulled++;
			v.st.output += arr2.numOfOutput;
			pic = pic2; /* l'immagine più nuova sostituisce l'altra */
			got = true;
			out = pdst;
			pulled_new = true;
		}
		v.st.pull_us_total += dw_time_us() - tp;
	}
	if (got) {
		if (!shown_au || pulled_new)
			present(out, &pic, use_pts);
		v.next = (out + 1) % FB_COUNT;
	}
	return true;
}

bool dwv_config2_active(void)
{
	return g_config2;
}

const dwv_stats *dwv_get_stats(void)
{
	return &v.st;
}

void dwv_term(void *restore_fb)
{
	if (restore_fb) {
		SceDisplayFrameBuf fb;
		memset(&fb, 0, sizeof(fb));
		fb.size = sizeof(fb);
		fb.base = restore_fb;
		fb.pitch = PITCH;
		fb.pixelformat = SCE_DISPLAY_PIXELFORMAT_A8B8G8R8;
		fb.width = W;
		fb.height = H;
		sceDisplaySetFrameBuf(&fb, SCE_DISPLAY_SETBUF_NEXTFRAME);
		sceDisplayWaitVblankStart(); /* i buffer del video non sono più sullo schermo */
	}
	if (v.decoder)
		sceAvcdecDeleteDecoder(&v.ctrl);
	if (v.lib)
		sceVideodecTermLibrary(SCE_VIDEODEC_TYPE_HW_AVCDEC);
	if (v.dec_mem >= 0)
		sceKernelFreeMemBlock(v.dec_mem);
	/* framebuffer e buffer degli AU restano alla sessione (g_fb, g_es): mai liberati */
	v.decoder = v.lib = false;
	v.dec_mem = -1;
	v.es = NULL;
	spin_lock();
	for (int i = 0; i < FB_COUNT; i++)
		v.fb[i] = NULL; /* partita finita: nessuno deve più mapparli o disegnarli */
	v.latest = v.locked = v.shown = v.on_screen = -1;
	v.overlay = false;
	memset(v.osd, 0, sizeof(v.osd));
	spin_unlock();
}

/* ------------------------------------------------------------ thread */

#define Q_SLOTS 8
#define Q_SLOT_SIZE DWV_Q_SLOT_SIZE
#define DECODE_THREAD_PRIO 64 /* più alta del thread principale (rete) */

static struct {
	SceUID thread, items, ready;
	SceKernelLwMutexWork mtx;
	bool mtx_ok;
	uint8_t *buf[Q_SLOTS];
	size_t len[Q_SLOTS];
	bool idr[Q_SLOTS];
	uint64_t t_arr[Q_SLOTS]; /* µs: quando l'AU è arrivato completo dalla rete */
	unsigned head, count; /* AU in [head, head+count) modulo Q_SLOTS */
	volatile bool stop, init_ok;
	dwv_config cfg;
	void *restore_fb;
	dwv_queue_stats qs;
} q;

static bool au_waiting(void)
{
	if (q.thread < 0 || !q.mtx_ok)
		return false; /* modo sync: nessuna coda */
	sceKernelLockLwMutex(&q.mtx, 1, NULL);
	bool more = q.count > 1; /* count comprende l'AU in decodifica */
	sceKernelUnlockLwMutex(&q.mtx, 1);
	return more;
}

static unsigned queue_depth(void)
{
	return q.thread >= 0 ? q.count : 0; /* lettura senza lock: solo per la traccia */
}

static int decode_thread(SceSize args, void *argp)
{
	(void)args;
	(void)argp;
	q.init_ok = dwv_init(&q.cfg);
	sceKernelSignalSema(q.ready, 1);
	if (!q.init_ok)
		return 0;
	for (;;) {
		SceUInt timeout = 100 * 1000; /* µs */
		int r = sceKernelWaitSema(q.items, 1, &timeout);
		if (q.stop)
			break;
		if (r < 0)
			continue; /* scaduto: si ricontrolla stop */
		sceKernelLockLwMutex(&q.mtx, 1, NULL);
		unsigned i = q.head;
		size_t len = q.len[i];
		bool idr = q.idr[i];
		uint64_t t_arr = q.t_arr[i];
		sceKernelUnlockLwMutex(&q.mtx, 1);
		/* il produttore non tocca il posto i finché non è liberato */
		v.cur_arrival_us = t_arr;
		dwv_decode(NULL, 0, q.buf[i], len, idr);
		sceKernelLockLwMutex(&q.mtx, 1, NULL);
		q.head = (q.head + 1) % Q_SLOTS;
		q.count--;
		sceKernelUnlockLwMutex(&q.mtx, 1);
	}
	dwv_term(q.restore_fb);
	return 0;
}

static void thread_cleanup(void)
{
	if (q.thread >= 0)
		sceKernelDeleteThread(q.thread);
	if (q.items >= 0)
		sceKernelDeleteSema(q.items);
	if (q.ready >= 0)
		sceKernelDeleteSema(q.ready);
	if (q.mtx_ok)
		sceKernelDeleteLwMutex(&q.mtx);
	for (int i = 0; i < Q_SLOTS; i++)
		free(q.buf[i]);
	memset(&q, 0, sizeof(q));
	q.thread = q.items = q.ready = -1;
}

bool dwv_thread_start(const dwv_config *cfg, void *restore_fb)
{
	memset(&q, 0, sizeof(q));
	q.thread = q.items = q.ready = -1;
	q.cfg = *cfg;
	q.restore_fb = restore_fb;
	for (int i = 0; i < Q_SLOTS; i++)
		if (!(q.buf[i] = (uint8_t *)malloc(Q_SLOT_SIZE))) {
			DW_LOGE("video: memoria per la coda degli AU non disponibile");
			thread_cleanup();
			return false;
		}
	q.mtx_ok = sceKernelCreateLwMutex(&q.mtx, "dw_vq", 0, 0, NULL) >= 0;
	q.items = sceKernelCreateSema("dw_vq_items", 0, 0, Q_SLOTS, NULL);
	q.ready = sceKernelCreateSema("dw_vq_ready", 0, 0, 1, NULL);
	q.thread = sceKernelCreateThread("dw_decode", decode_thread, DECODE_THREAD_PRIO, 64 * 1024, 0,
	                                 SCE_KERNEL_CPU_MASK_USER_1, NULL);
	if (!q.mtx_ok || q.items < 0 || q.ready < 0 || q.thread < 0 || sceKernelStartThread(q.thread, 0, NULL) < 0) {
		DW_LOGE("video: thread di decodifica non avviato (0x%08x)", (unsigned)q.thread);
		thread_cleanup();
		return false;
	}
	SceUInt timeout = 3 * 1000 * 1000;
	if (sceKernelWaitSema(q.ready, 1, &timeout) < 0 || !q.init_ok) {
		DW_LOGE("video: decoder non inizializzato nel thread");
		dwv_thread_stop();
		return false;
	}
	return true;
}

bool dwv_submit(const uint8_t *header, size_t header_len, const uint8_t *au, size_t len, bool idr)
{
	if (q.thread < 0 || !q.init_ok)
		return false;
	size_t hl = header ? header_len : 0;
	if (hl + len > q.qs.au_max)
		q.qs.au_max = (uint32_t)(hl + len); /* per scegliere i bitrate alti: deve restare sotto Q_SLOT_SIZE */
	if (hl + len > Q_SLOT_SIZE) {
		q.qs.dropped++;
		return false;
	}
	sceKernelLockLwMutex(&q.mtx, 1, NULL);
	bool full = q.count == Q_SLOTS;
	unsigned i = (q.head + q.count) % Q_SLOTS;
	sceKernelUnlockLwMutex(&q.mtx, 1);
	if (full) {
		q.qs.dropped++;
		return false;
	}
	/* posto libero: il consumatore non lo legge finché count non lo include */
	memcpy(q.buf[i], header, hl);
	memcpy(q.buf[i] + hl, au, len);
	q.len[i] = hl + len;
	q.idr[i] = idr;
	q.t_arr[i] = dw_time_us();
	sceKernelLockLwMutex(&q.mtx, 1, NULL);
	q.count++;
	if (q.count > q.qs.depth_max)
		q.qs.depth_max = q.count;
	sceKernelUnlockLwMutex(&q.mtx, 1);
	q.qs.queued++;
	sceKernelSignalSema(q.items, 1);
	return true;
}

void dwv_thread_stop(void)
{
	if (q.thread < 0)
		return;
	q.stop = true;
	sceKernelSignalSema(q.items, 1);
	SceUInt timeout = 2 * 1000 * 1000;
	if (sceKernelWaitThreadEnd(q.thread, NULL, &timeout) < 0)
		DW_LOGW("video: il thread di decodifica non si è fermato in tempo");
	dwv_queue_stats keep = q.qs;
	thread_cleanup();
	q.qs = keep;
}

dwv_queue_stats dwv_get_queue_stats(void)
{
	return q.qs;
}
