/* SPDX-License-Identifier: AGPL-3.0-or-later
 * Dreamware — prova da banco del decoder asincrono (vedi asynctest.h).
 *
 * Domande a cui risponde (research_notes/Latenza decoder Vita, esperimento 2):
 * - il ritiro (GetPicture) consegna l'immagine dello stesso AU appena inviato,
 *   o il decoder trattiene frame come con il metodo sincrono?
 * - il "timeout" delle due funzioni è in µs ed è un'attesa vera?
 * - quanto durano invio e ritiro, che codici restituiscono, il pts torna?
 * Tutte le strutture passate al decoder stanno in memoria statica (se il
 * decoder tenesse un puntatore dopo il ritorno, non punterebbe nello stack).
 */
#include "asynctest.h"

#include "video_vita.h"
#include "videodec_async.h"

#include "dw/log.h"
#include "dw/net.h" /* dw_time_us */

#include <psp2/io/fcntl.h>
#include <psp2/kernel/sysmem.h>
#include <psp2/kernel/threadmgr.h>
#include <psp2/sysmodule.h>
#include <psp2/videodec.h>

#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define AT_W 960
#define AT_H 544
#define AT_PITCH 960
#define AT_FB_SIZE (2 * 1024 * 1024)
#define AT_SLOTS 4
#define AT_SLOT_SIZE (256 * 1024)
#define AT_MAX_AU 1500
#define AT_MAX_REC 12000
#define AT_REFS 8
#define AT_DIR "ux0:data/dreamware"
#define AT_MARK AT_DIR "/asynctest-DRMW00001.step"
#define ALIGN_UP(x, a) (((x) + ((a)-1)) & ~((a)-1))

enum { K_CAL, K_AU, K_FULL, K_WAIT, K_POLL, K_DRAIN, K_SYNC, K_PULL, K_COUNT };
static const char *const k_kind[K_COUNT] = {"taratura", "invio", "ritiro (ingresso pieno)", "ritiro", "ritiro breve",
                                            "svuotamento", "sincrono", "pull"};

static struct {
	/* registrazione */
	uint8_t *snap;
	SceUID snap_uid;
	uint32_t len[AT_MAX_AU + 1];
	int n; /* voci in len: [0] = intestazione SPS+PPS, poi un AU per voce */
	/* decoder */
	SceAvcdecCtrl ctrl;
	SceUID dec_uid, es_uid, fb_uid[2];
	uint8_t *es;
	void *fb[2];
	bool lib, decoder, cdram;
	int buf;
	/* per AU */
	uint64_t t_sub[AT_MAX_AU + 1], t_pic[AT_MAX_AU + 1];
	int16_t held[AT_MAX_AU + 1];
	uint32_t newest, out_count, pictures, same_iter, redirect, dropped, pts_bad, final_drain;
	/* ogni chiamata */
	struct rec {
		uint16_t iter;
		uint8_t kind, nout;
		int32_t rc;
		uint32_t dur;
		uint32_t pts;
		int32_t to_after;
	} rec[AT_MAX_REC];
	int nrec;
	uint64_t dur_sum[K_COUNT];
	uint32_t dur_max[K_COUNT], calls[K_COUNT];
	struct {
		int32_t rc;
		uint32_t count;
	} codes[K_COUNT][6];
	int unit_ms; /* la taratura dice che il timeout è in ms */
	/* immagine da salvare (copiata in RAM durante la prova, scritta dopo) */
	uint32_t save_idx;
	uint8_t *save_buf;
	SceUID save_uid;
	bool saved;
} T;

/* strutture d'uscita statiche, una per buffer */
static SceAvcdecPicture g_pic[2];
static SceAvcdecPicture *g_pp[2];
static SceAvcdecArrayPicture g_arr[2];
static SceAvcdecAu g_au;

void dwat_defaults(dwat_opts *o)
{
	o->mode = 1;
	o->cfg = 1;
	o->ld = 6;
	o->sub = 2000;
	o->wait = 20000;
	o->poll = 1000;
	o->period = 16683;
	o->cal = 1;
	o->mem = 1;
	o->n = 0;
	o->pull = 1;
	o->save = 0;
}

int dwat_set(dwat_opts *o, const char *key, int value)
{
	static const struct {
		const char *k;
		size_t off;
	} keys[] = {
		{"mode", offsetof(dwat_opts, mode)}, {"cfg", offsetof(dwat_opts, cfg)},   {"ld", offsetof(dwat_opts, ld)},
		{"sub", offsetof(dwat_opts, sub)},   {"wait", offsetof(dwat_opts, wait)}, {"poll", offsetof(dwat_opts, poll)},
		{"period", offsetof(dwat_opts, period)}, {"cal", offsetof(dwat_opts, cal)}, {"mem", offsetof(dwat_opts, mem)},
		{"n", offsetof(dwat_opts, n)},       {"pull", offsetof(dwat_opts, pull)}, {"save", offsetof(dwat_opts, save)},
	};
	for (size_t i = 0; i < sizeof(keys) / sizeof(keys[0]); i++)
		if (strcmp(key, keys[i].k) == 0) {
			memcpy((char *)o + keys[i].off, &value, sizeof(int));
			return 1;
		}
	return 0;
}

static void mark(const char *step)
{
	FILE *f = fopen(AT_MARK, "w");
	if (f) {
		fputs(step, f);
		fclose(f);
	}
}

static void *alloc_block(const char *name, unsigned type, size_t size, SceUID *uid)
{
	*uid = sceKernelAllocMemBlock(name, type, size, NULL);
	void *base = NULL;
	if (*uid < 0 || sceKernelGetMemBlockBase(*uid, &base) < 0) {
		DW_LOGW("asynctest: memoria %s (%u KiB) non disponibile: 0x%08x", name, (unsigned)(size / 1024), (unsigned)*uid);
		*uid = -1;
		return NULL;
	}
	return base;
}

static void free_block(SceUID *uid)
{
	if (*uid >= 0)
		sceKernelFreeMemBlock(*uid);
	*uid = -1;
}

static bool snap_load(void)
{
	FILE *f = fopen(AT_DIR "/snap.idx", "rb");
	if (!f) {
		DW_LOGW("asynctest: manca %s/snap.idx (registrala con l'app di prova: video 10 snap)", AT_DIR);
		return false;
	}
	T.n = (int)fread(T.len, sizeof(uint32_t), AT_MAX_AU + 1, f);
	fclose(f);
	size_t total = 0;
	for (int i = 0; i < T.n; i++)
		total += T.len[i];
	if (T.n < 3 || total == 0) {
		DW_LOGW("asynctest: snap.idx vuoto o rovinato (%d voci)", T.n);
		return false;
	}
	T.snap = alloc_block("dw_at_snap", SCE_KERNEL_MEMBLOCK_TYPE_USER_RW, ALIGN_UP(total, 4096), &T.snap_uid);
	if (!T.snap)
		return false;
	f = fopen(AT_DIR "/snap.h264", "rb");
	size_t got = f ? fread(T.snap, 1, total, f) : 0;
	if (f)
		fclose(f);
	if (got != total) {
		DW_LOGW("asynctest: snap.h264 di %u byte invece di %u", (unsigned)got, (unsigned)total);
		return false;
	}
	return true;
}

static void code_count(int kind, int32_t rc)
{
	for (int i = 0; i < 6; i++) {
		if (T.codes[kind][i].count && T.codes[kind][i].rc == rc) {
			T.codes[kind][i].count++;
			return;
		}
		if (!T.codes[kind][i].count) {
			T.codes[kind][i].rc = rc;
			T.codes[kind][i].count = 1;
			return;
		}
	}
}

static void record(int iter, int kind, int32_t rc, uint32_t dur, unsigned nout, uint32_t pts, int to_after)
{
	T.calls[kind]++;
	T.dur_sum[kind] += dur;
	if (dur > T.dur_max[kind])
		T.dur_max[kind] = dur;
	code_count(kind, rc);
	if (T.nrec < AT_MAX_REC)
		T.rec[T.nrec++] = (struct rec){(uint16_t)iter, (uint8_t)kind, (uint8_t)nout, rc, dur, pts, to_after};
}

static void pic_prep(int b)
{
	SceAvcdecPicture *p = &g_pic[b];
	memset(p, 0, sizeof(*p));
	p->size = sizeof(*p);
	p->info.pts.upper = p->info.pts.lower = 0xFFFFFFFFu;
	p->frame.pixelType = SCE_AVCDEC_PIXELFORMAT_RGBA8888;
	p->frame.framePitch = AT_PITCH;
	p->frame.frameWidth = AT_W;
	p->frame.frameHeight = AT_H;
	p->frame.horizontalSize = AT_W;
	p->frame.verticalSize = AT_H;
	p->frame.opt.rgba.alpha = 0xFF;
	p->frame.pPicture[0] = T.fb[b];
	g_pp[b] = p;
	memset(&g_arr[b], 0, sizeof(g_arr[b]));
	g_arr[b].numOfElm = 1;
	g_arr[b].pPicture = &g_pp[b];
}

/* un'immagine uscita: a quale AU appartiene (pts, o l'ordine d'uscita se il pts
 * non torna) e quando */
static void note_picture(int b, uint64_t t, int iter, int n)
{
	T.pictures++;
	T.out_count++;
	uint32_t pts = g_pic[b].info.pts.lower;
	if (g_pic[b].info.pts.upper != 0 || pts == 0 || pts > (uint32_t)n) {
		T.pts_bad++;
		pts = T.out_count;
	}
	if (g_pic[b].frame.pPicture[0] != T.fb[b])
		T.redirect++;
	if (pts <= (uint32_t)n && !T.t_pic[pts])
		T.t_pic[pts] = t;
	if (T.save_buf && pts == T.save_idx && !T.saved) {
		memcpy(T.save_buf, T.fb[b], (size_t)AT_PITCH * AT_H * 4);
		T.saved = true;
	}
	if ((int)pts == iter)
		T.same_iter++;
	if (pts > T.newest)
		T.newest = pts;
}

static int scaled(int us)
{
	if (!T.unit_ms)
		return us;
	int v = us / 1000;
	return v > 0 ? v : 1;
}

/* ritiro asincrono: true se è uscita un'immagine */
static bool retrieve(const dwa_api *a, int timeout_us, int kind, int iter, int n)
{
	int b = T.buf;
	T.buf ^= 1;
	pic_prep(b);
	int to = scaled(timeout_us);
	uint64_t t = dw_time_us();
	int r = a->get_picture(&T.ctrl, &g_arr[b], &to);
	uint64_t t1 = dw_time_us();
	bool got = r >= 0 && g_arr[b].numOfOutput > 0;
	record(iter, kind, r, (uint32_t)(t1 - t), g_arr[b].numOfOutput, got ? g_pic[b].info.pts.lower : 0xFFFFFFFFu, to);
	if (got)
		note_picture(b, t1, iter, n);
	return got;
}

/* decodifica sincrona (metodo di oggi): AU, o AU vuoto se es è NULL */
static bool sync_decode(const uint8_t *es, uint32_t size, uint32_t pts, int kind, int iter, int n)
{
	int b = T.buf;
	T.buf ^= 1;
	pic_prep(b);
	memset(&g_au, 0, sizeof(g_au));
	g_au.pts.upper = es ? 0 : 0xFFFFFFFFu;
	g_au.pts.lower = es ? pts : 0xFFFFFFFFu;
	g_au.dts.upper = g_au.dts.lower = 0xFFFFFFFFu;
	g_au.es.pBuf = (void *)es;
	g_au.es.size = size;
	uint64_t t = dw_time_us();
	int r = sceAvcdecDecode(&T.ctrl, &g_au, &g_arr[b]);
	uint64_t t1 = dw_time_us();
	bool got = r >= 0 && g_arr[b].numOfOutput > 0;
	record(iter, kind, r, (uint32_t)(t1 - t), g_arr[b].numOfOutput, got ? g_pic[b].info.pts.lower : 0xFFFFFFFFu, 0);
	if (got)
		note_picture(b, t1, iter, n);
	return got;
}

static void dec_close(void)
{
	if (T.decoder)
		sceAvcdecDeleteDecoder(&T.ctrl);
	if (T.lib)
		sceVideodecTermLibrary(SCE_VIDEODEC_TYPE_HW_AVCDEC);
	T.decoder = T.lib = false;
	free_block(&T.dec_uid);
	free_block(&T.es_uid);
	free_block(&T.fb_uid[0]);
	free_block(&T.fb_uid[1]);
	free_block(&T.snap_uid);
	free_block(&T.save_uid);
	T.save_buf = NULL;
}

static bool dec_open(const dwat_opts *o, const dwa_api *a)
{
	int r = sceSysmoduleLoadModule(SCE_SYSMODULE_AVCDEC);
	DW_LOGI("asynctest: modulo AVCDEC 0x%08x", (unsigned)r);
	if (o->cfg) {
		mark("set_config");
		r = a->set_config(SCE_VIDEODEC_TYPE_HW_AVCDEC, 2);
		DW_LOGI("asynctest: sceVideodecSetConfig(HW_AVCDEC, 2) = 0x%08x", (unsigned)r);
	}
	if (o->ld >= 0) {
		mark("low_delay");
		r = a->low_delay(SCE_VIDEODEC_TYPE_HW_AVCDEC, o->ld);
		DW_LOGI("asynctest: low-delay modo %d = 0x%08x", o->ld, (unsigned)r);
	}
	SceVideodecQueryInitInfoHwAvcdec init;
	memset(&init, 0, sizeof(init));
	init.size = sizeof(init);
	init.horizontal = AT_W;
	init.vertical = AT_H;
	init.numOfRefFrames = AT_REFS;
	init.numOfStreams = 1;
	mark("init_library");
	r = o->mode ? a->init_library(SCE_VIDEODEC_TYPE_HW_AVCDEC, &init)
	            : sceVideodecInitLibrary(SCE_VIDEODEC_TYPE_HW_AVCDEC, &init);
	DW_LOGI("asynctest: InitLibrary%s = 0x%08x", o->mode ? "Nongameapp" : "", (unsigned)r);
	if (r < 0)
		return false;
	T.lib = true;
	SceAvcdecQueryDecoderInfo q = {AT_W, AT_H, AT_REFS};
	SceAvcdecDecoderInfo di;
	memset(&di, 0, sizeof(di));
	mark("query_mem");
	r = o->mode ? a->query_mem(SCE_VIDEODEC_TYPE_HW_AVCDEC, &q, &di)
	            : sceAvcdecQueryDecoderMemSize(SCE_VIDEODEC_TYPE_HW_AVCDEC, &q, &di);
	DW_LOGI("asynctest: QueryDecoderMemSize%s = 0x%08x, %u byte", o->mode ? "Nongameapp" : "", (unsigned)r,
	        (unsigned)di.frameMemSize);
	if (r < 0 || !di.frameMemSize)
		return false;
	size_t dec_size = ALIGN_UP((size_t)di.frameMemSize, 1024 * 1024);
	void *dec = NULL;
	if (o->mem) {
		void *base = alloc_block("dw_at_dec", SCE_KERNEL_MEMBLOCK_TYPE_USER_CDRAM_RW, dec_size + 1024 * 1024, &T.dec_uid);
		dec = base ? (void *)ALIGN_UP((uintptr_t)base, 1024 * 1024) : NULL;
		T.cdram = dec != NULL;
	}
	if (!dec)
		dec = alloc_block("dw_at_dec", SCE_KERNEL_MEMBLOCK_TYPE_USER_MAIN_PHYCONT_NC_RW, dec_size, &T.dec_uid);
	T.es = alloc_block("dw_at_es", SCE_KERNEL_MEMBLOCK_TYPE_USER_MAIN_PHYCONT_NC_RW, AT_SLOTS * AT_SLOT_SIZE, &T.es_uid);
	for (int b = 0; b < 2; b++)
		T.fb[b] = alloc_block("dw_at_fb", SCE_KERNEL_MEMBLOCK_TYPE_USER_CDRAM_RW, AT_FB_SIZE, &T.fb_uid[b]);
	if (!dec || !T.es || !T.fb[0] || !T.fb[1])
		return false;
	memset(&T.ctrl, 0, sizeof(T.ctrl));
	T.ctrl.frameBuf.pBuf = dec;
	T.ctrl.frameBuf.size = (uint32_t)dec_size;
	mark("create_decoder");
	r = o->mode ? a->create_decoder(SCE_VIDEODEC_TYPE_HW_AVCDEC, &T.ctrl, &q)
	            : sceAvcdecCreateDecoder(SCE_VIDEODEC_TYPE_HW_AVCDEC, &T.ctrl, &q);
	DW_LOGI("asynctest: CreateDecoder%s = 0x%08x (memoria %u KiB in %s)", o->mode ? "Nongameapp" : "", (unsigned)r,
	        (unsigned)(dec_size / 1024), T.cdram ? "CDRAM" : "RAM");
	if (r < 0)
		return false;
	T.decoder = true;
	return true;
}

static void wait_until(uint64_t t)
{
	uint64_t now = dw_time_us();
	if (t > now + 200)
		sceKernelDelayThread((SceUInt)(t - now - 100));
	while (dw_time_us() < t)
		;
}

static unsigned ms10(uint64_t us) /* decimi di ms */
{
	return (unsigned)(us / 100);
}

static int cmp_u64(const void *a, const void *b)
{
	uint64_t x = *(const uint64_t *)a, y = *(const uint64_t *)b;
	return x < y ? -1 : x > y;
}

static void summary(const dwat_opts *o, int n)
{
	static uint64_t lat[AT_MAX_AU];
	int nl = 0, nl10 = 0;
	uint64_t sum10 = 0;
	for (int i = 1; i <= n; i++)
		if (T.t_pic[i] && T.t_sub[i] && T.t_pic[i] >= T.t_sub[i]) {
			lat[nl++] = T.t_pic[i] - T.t_sub[i];
			if (i > 10) {
				sum10 += T.t_pic[i] - T.t_sub[i];
				nl10++;
			}
		}
	qsort(lat, (size_t)nl, sizeof(lat[0]), cmp_u64);
	int held_n = 0, held_sum10 = 0, held_max = 0;
	for (int i = 11; i <= n; i++) {
		held_sum10 += T.held[i];
		held_n++;
		if (T.held[i] > held_max)
			held_max = T.held[i];
	}
	unsigned held100 = held_n ? (unsigned)(held_sum10 * 100 / held_n) : 0;
	DW_LOGI("asynctest: RISULTATO %s (cfg %d, low-delay %d, memoria %s): %d AU, %u immagini, %u AU senza immagine, "
	        "%u scartati",
	        o->mode ? "ASINCRONO" : "SINCRONO", o->cfg, o->ld, T.cdram ? "CDRAM" : "RAM", n, (unsigned)T.pictures,
	        (unsigned)(n - nl), (unsigned)T.dropped);
	if (nl)
		DW_LOGI("asynctest: invio -> immagine dello stesso AU: mediana %u,%u ms, p90 %u,%u ms, max %u,%u ms; media "
		        "dopo i primi 10 %u,%u ms",
		        ms10(lat[nl / 2]) / 10, ms10(lat[nl / 2]) % 10, ms10(lat[nl * 9 / 10]) / 10, ms10(lat[nl * 9 / 10]) % 10,
		        ms10(lat[nl - 1]) / 10, ms10(lat[nl - 1]) % 10, nl10 ? ms10(sum10 / nl10) / 10 : 0,
		        nl10 ? ms10(sum10 / nl10) % 10 : 0);
	DW_LOGI("asynctest: frame trattenuti dopo ogni AU (dal 11°): media %u,%02u, max %d; immagini dello stesso AU "
	        "uscite subito %u su %d; pts non tornato %u; buffer cambiato dal decoder %u; rimaste a fine prova %u",
	        held100 / 100, held100 % 100, held_max, (unsigned)T.same_iter, n, (unsigned)T.pts_bad,
	        (unsigned)T.redirect, (unsigned)T.final_drain);
	for (int k = 0; k < K_COUNT; k++) {
		if (!T.calls[k])
			continue;
		char codes[96];
		int p = 0;
		for (int c = 0; c < 6 && T.codes[k][c].count && p < (int)sizeof(codes) - 24; c++)
			p += snprintf(codes + p, sizeof(codes) - (size_t)p, "%s0x%08x x%u", c ? ", " : "", (unsigned)T.codes[k][c].rc,
			              (unsigned)T.codes[k][c].count);
		unsigned avg = ms10(T.dur_sum[k] / T.calls[k]);
		DW_LOGI("asynctest: %s: %u chiamate, durata media %u,%u ms, max %u,%u ms; codici %s", k_kind[k],
		        (unsigned)T.calls[k], avg / 10, avg % 10, ms10(T.dur_max[k]) / 10, ms10(T.dur_max[k]) % 10, codes);
	}
	/* le prime chiamate una per una: come si comporta l'API */
	for (int i = 0; i < T.nrec && T.rec[i].iter <= 6; i++) {
		const struct rec *r = &T.rec[i];
		DW_LOGI("asynctest: AU %u %s: 0x%08x, %u us, %u immagini, pts %d, timeout dopo %d", (unsigned)r->iter,
		        k_kind[r->kind], (unsigned)r->rc, (unsigned)r->dur, (unsigned)r->nout,
		        r->pts == 0xFFFFFFFFu ? -1 : (int)r->pts, (int)r->to_after);
	}
}

void dwat_run(const dwat_opts *o)
{
	FILE *mf = fopen(AT_MARK, "r");
	if (mf) {
		char step[32] = "";
		if (fgets(step, sizeof(step), mf))
			DW_LOGW("asynctest: la prova precedente si è fermata al passo %s", step);
		fclose(mf);
		sceIoRemove(AT_MARK);
	}
	memset(&T, 0, sizeof(T));
	T.snap_uid = T.dec_uid = T.es_uid = T.fb_uid[0] = T.fb_uid[1] = T.save_uid = -1;
	if (o->save > 0) {
		T.save_idx = (uint32_t)o->save;
		T.save_buf = alloc_block("dw_at_save", SCE_KERNEL_MEMBLOCK_TYPE_USER_RW, 2 * 1024 * 1024, &T.save_uid);
	}
	if (!o->cfg && dwv_config2_active())
		DW_LOGW("asynctest: la configurazione 2 è già attiva in questo processo: cfg=0 non conta, riavvia l'app");
	const dwa_api *a = dwa_get();
	if (!dwa_complete(a) || !a->set_config || !a->low_delay) {
		DW_LOGW("asynctest: funzioni del decoder asincrono mancanti");
		return;
	}
	if (!snap_load()) {
		dec_close();
		return;
	}
	int n = T.n - 1;
	if (o->n > 0 && o->n < n)
		n = o->n;
	DW_LOGI("asynctest: %s, %d AU ogni %d us, invio %d, ritiro %d poi %d", o->mode ? "asincrono" : "sincrono", n, o->period,
	        o->sub, o->wait, o->poll);
	if (!dec_open(o, a)) {
		DW_LOGW("asynctest: decoder non pronto");
		dec_close();
		sceIoRemove(AT_MARK);
		return;
	}
	if (o->mode && o->cal) {
		/* taratura: nessun AU inviato, quindi nessuna immagine può uscire: la
		 * durata dice l'unità del timeout (5 ms se µs, 5 s se ms) */
		mark("taratura");
		retrieve(a, 5000, K_CAL, 0, n);
		uint32_t d = T.rec[T.nrec - 1].dur;
		T.unit_ms = d > 1000000;
		DW_LOGI("asynctest: taratura: ritiro con timeout 5000 -> %u us, codice 0x%08x: timeout in %s", (unsigned)d,
		        (unsigned)T.rec[T.nrec - 1].rc, T.unit_ms ? "ms" : d >= 3000 ? "µs (attesa vera)" : "µs? (non aspetta)");
	}
	mark("decodifica");
	uint64_t t0 = dw_time_us() + 1000;
	size_t off = T.len[0];
	for (int i = 1; i <= n; i++) {
		size_t hl = i == 1 ? T.len[0] : 0; /* SPS+PPS solo con il primo IDR */
		size_t len = T.len[i];
		const uint8_t *au = T.snap + off;
		off += len;
		if (hl + len > AT_SLOT_SIZE) {
			T.dropped++;
			continue;
		}
		uint8_t *es = T.es + (size_t)(i % AT_SLOTS) * AT_SLOT_SIZE;
		memcpy(es, T.snap, hl);
		memcpy(es + hl, au, len);
		wait_until(t0 + (uint64_t)(i - 1) * (uint64_t)o->period);
		T.t_sub[i] = dw_time_us();
		if (o->mode) {
			memset(&g_au, 0, sizeof(g_au));
			g_au.pts.upper = 0;
			g_au.pts.lower = (uint32_t)i;
			g_au.dts.upper = g_au.dts.lower = 0xFFFFFFFFu;
			g_au.es.pBuf = es;
			g_au.es.size = (uint32_t)(hl + len);
			int r = -1;
			for (int attempt = 0; attempt < 4; attempt++) {
				int to = scaled(o->sub);
				uint64_t t = dw_time_us();
				r = a->decode_au(&T.ctrl, &g_au, &to);
				record(i, K_AU, r, (uint32_t)(dw_time_us() - t), 0, 0, to);
				if (r >= 0)
					break;
				retrieve(a, o->wait, K_FULL, i, n); /* non accettato: si ritira e si riprova */
			}
			if (r < 0)
				T.dropped++;
			if (retrieve(a, o->wait, K_WAIT, i, n))
				for (int k = 0; k < 4 && retrieve(a, o->poll, K_POLL, i, n); k++)
					;
		} else {
			sync_decode(es, (uint32_t)(hl + len), (uint32_t)i, K_SYNC, i, n);
			if (o->pull && T.newest < (uint32_t)i)
				sync_decode(NULL, 0, 0, K_PULL, i, n);
		}
		T.held[i] = (int16_t)((uint32_t)i > T.newest ? (uint32_t)i - T.newest : 0);
	}
	/* immagini ancora dentro il decoder */
	for (int k = 0; k < 16; k++) {
		bool got = o->mode ? retrieve(a, o->wait, K_DRAIN, n + 1, n) : sync_decode(NULL, 0, 0, K_DRAIN, n + 1, n);
		if (!got)
			break;
		T.final_drain++;
	}
	mark("chiusura");
	summary(o, n);
	if (T.saved) {
		char path[96];
		snprintf(path, sizeof(path), AT_DIR "/at%d_%s.rgba", o->save, o->mode ? "asinc" : "sinc");
		FILE *f = fopen(path, "wb");
		bool ok = f && fwrite(T.save_buf, 1, (size_t)AT_PITCH * AT_H * 4, f) == (size_t)AT_PITCH * AT_H * 4;
		if (f)
			fclose(f);
		DW_LOGI("asynctest: immagine dell'AU %d %s in %s", o->save, ok ? "salvata" : "NON salvata", path);
	}
	dec_close();
	sceIoRemove(AT_MARK);
	DW_LOGI("asynctest: fine (prima di giocare riavvia l'app: SetConfig e low-delay restano attivi)");
}
