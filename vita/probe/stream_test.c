/* SPDX-License-Identifier: AGPL-3.0-or-later
 * Dreamware — prove dello stream sulla Vita (app di prova).
 *
 *  - bench: quanto costano sul processore della Vita la verifica GMAC e la
 *    decifratura di un pacchetto video da 1454 B (con il cambio della chiave
 *    GMAC ogni 45000 di key_pos, come nello stream vero) e la ricostruzione FEC
 *    di un frame. Da qui si ricava il bitrate sostenibile da un core.
 *  - stream: sessione (dw_connect, con wake) e stream Takion dalla PS5
 *    registrata; i frame si ricostruiscono (FEC compresa) ma non si decodificano.
 *    Ogni secondo: pacchetti, bitrate, frame, perdite e tempo speso nella
 *    crittografia e nel ricevitore (per pacchetto audio o video).
 *  - video: come stream, più decodifica in un thread suo (video_vita), input
 *    della Vita (input_vita) e audio (audio_vita): si gioca dalla Vita.
 * Niente numeri in virgola mobile nei log: si usano decimi interi.
 */
#include "stream_test.h"

#include "dw/audio.h"
#include "dw/connect.h"
#include "dw/fec.h"
#include "dw/gkcrypt.h"
#include "dw/log.h"
#include "dw/net.h"
#include "dw/regist.h"
#include "dw/stream.h"
#include "dw/takion.h"
#include "dw/video.h"
#include "dw/h264.h"
#include "video_vita.h"
#include "audio_vita.h"
#include "stream_run.h"

#include <psp2/io/dirent.h>
#include <psp2/kernel/processmgr.h>
#include <stdio.h>
#include <string.h>

#define REG_DIR "ux0:data/dreamware"
#define SNAP_SIZE (3 * 1024 * 1024)
#define SNAP_MAX_AU 600

/* registrazione dello stream per la prova dei colori: intestazione + AU */
static struct {
	uint8_t data[SNAP_SIZE];
	size_t used;
	uint32_t len[SNAP_MAX_AU + 1]; /* len[0] = intestazione (SPS+PPS), poi un AU ciascuno */
	unsigned n;                    /* voci in len */
	bool on, full;
} g_snap;

/* x / n con un decimale, come "12.3" */
static void tenths(char *out, size_t cap, uint64_t x, uint64_t n)
{
	uint64_t t = n ? (x * 10 + n / 2) / n : 0;
	snprintf(out, cap, "%llu.%llu", (unsigned long long)(t / 10), (unsigned long long)(t % 10));
}

/* ------------------------------------------------------------ bench */

void dwt_bench(void)
{
	static const uint8_t key[16] = {0x8a, 0x21, 0x5c, 0x07, 0xe3, 0x41, 0x9d, 0x66,
	                                0x12, 0xf0, 0x3b, 0xc8, 0x55, 0x9e, 0x04, 0x7d};
	static const uint8_t iv[16] = {0x31, 0x9c, 0x77, 0x02, 0xaa, 0x5e, 0x10, 0xe8,
	                               0x6b, 0x23, 0xd4, 0x91, 0x0f, 0x48, 0xbc, 0x35};
	static const uint8_t gmac_base[16] = {0x5d, 0x03, 0xe9, 0x84, 0x17, 0xb2, 0x6c, 0x40,
	                                      0xf1, 0x2a, 0x98, 0x55, 0xc7, 0x0e, 0x63, 0xbd};
	dw_gkcrypt gk;
	/* Verifica bit a bit contro Mbed TLS (sulla Vita GMAC e keystream usano
	 * l'assembly di OpenSSL): pacchetti casuali di ogni lunghezza, key_pos su più
	 * chiavi GMAC, prima con la chiave corrente all'indice 0 e poi più avanti. */
	if (dw_gk_init_raw(&gk, key, iv, gmac_base, gmac_base) == DW_OK) {
		static uint8_t a[1600], b[1600];
		uint32_t seed = 0x2545f491u;
		unsigned n = 0, bad_mac = 0, bad_crypt = 0;
		for (int i = 0; i < 400; i++) {
			if (i == 200)
				dw_gk_gmac_commit(&gk, 4 * DW_GK_GMAC_REFRESH_KEY_POS + 7); /* chiave corrente più avanti */
			seed = seed * 1103515245u + 12345u;
			size_t len = 1 + (seed >> 8) % 1500;
			seed = seed * 1103515245u + 12345u;
			uint64_t kpp = (seed >> 4) % (10u * DW_GK_GMAC_REFRESH_KEY_POS);
			for (size_t j = 0; j < len; j++) {
				seed = seed * 1103515245u + 12345u;
				a[j] = (uint8_t)(seed >> 16);
			}
			uint8_t m1[DW_GK_GMAC_SIZE], m2[DW_GK_GMAC_SIZE];
			if (dw_gk_gmac_peek(&gk, kpp, a, len, m1) != DW_OK || dw_gk_gmac_reference(&gk, kpp, a, len, m2) != DW_OK ||
			    memcmp(m1, m2, sizeof(m1)) != 0)
				bad_mac++;
			memcpy(b, a, len);
			if (dw_gk_crypt(&gk, kpp, a, len) != DW_OK || dw_gk_crypt_reference(&gk, kpp, b, len) != DW_OK ||
			    memcmp(a, b, len) != 0)
				bad_crypt++;
			n++;
		}
		DW_LOGI("bench: verifica contro Mbed TLS su %u pacchetti casuali: GMAC diversi %u, decifratura diversa %u", n,
		        bad_mac, bad_crypt);
		dw_gk_free(&gk);
	}
	if (dw_gk_init_raw(&gk, key, iv, gmac_base, gmac_base) != DW_OK) {
		DW_LOGE("bench: contesto GKCrypt non inizializzato");
		return;
	}
	static uint8_t pkt[1454];
	for (size_t i = 0; i < sizeof(pkt); i++)
		pkt[i] = (uint8_t)(i * 31 + 7);
	enum { N = 2000 };
	uint8_t mac[DW_GK_GMAC_SIZE];
	uint64_t kp = 0, t0 = dw_time_us();
	for (int i = 0; i < N; i++) {
		dw_gk_gmac(&gk, kp, pkt, sizeof(pkt), mac);
		kp += dw_takion_kp_advance(sizeof(pkt) - 0x15 + 16);
	}
	uint64_t t_gmac = dw_time_us() - t0;
	kp = 0;
	t0 = dw_time_us();
	for (int i = 0; i < N; i++) {
		dw_gk_crypt(&gk, kp + 16, pkt + 0x15, sizeof(pkt) - 0x15);
		kp += dw_takion_kp_advance(sizeof(pkt) - 0x15 + 16);
	}
	uint64_t t_crypt = dw_time_us() - t0;
	dw_gk_free(&gk);
	uint64_t per_x10 = (t_gmac + t_crypt) * 10 / N; /* decimi di µs per pacchetto */
	char g[32], c[32], mbit[32];
	tenths(g, sizeof(g), t_gmac, N);
	tenths(c, sizeof(c), t_crypt, N);
	/* Mbit/s = bit per pacchetto / µs per pacchetto */
	tenths(mbit, sizeof(mbit), (uint64_t)sizeof(pkt) * 8 * 10, per_x10);
	DW_LOGI("bench: pacchetto video da %u B: GMAC %s us, decifratura %s us; un core regge %llu pacchetti/s = %s "
	        "Mbit/s",
	        (unsigned)sizeof(pkt), g, c, (unsigned long long)(per_x10 ? 10000000ull / per_x10 : 0), mbit);

	/* FEC: un frame da 24 unità sorgente + 6 parità, 3 sorgenti perse */
	enum { K = 24, M = 6, U = 1400, R = 100 };
	static uint8_t pristine[(K + M) * U], units[(K + M) * U];
	for (size_t i = 0; i < (size_t)K * U; i++)
		pristine[i] = (uint8_t)(i * 13 + (i >> 8));
	if (dw_fec_encode(pristine, U, U, K, M) != DW_OK) {
		DW_LOGE("bench: codifica FEC fallita");
		return;
	}
	static const unsigned er[3] = {1, 9, 17};
	uint64_t t_fec = 0;
	bool ok = true;
	for (int r = 0; r < R; r++) {
		memcpy(units, pristine, sizeof(units));
		for (int e = 0; e < 3; e++)
			memset(units + (size_t)er[e] * U, 0, U);
		t0 = dw_time_us();
		dw_err e = dw_fec_decode(units, U, U, K, M, er, 3);
		t_fec += dw_time_us() - t0;
		ok = ok && e == DW_OK && memcmp(units, pristine, (size_t)K * U) == 0;
	}
	char f[32];
	tenths(f, sizeof(f), t_fec, R);
	DW_LOGI("bench: FEC %u+%u unità da %u B con 3 perse: %s us per frame%s", K, M, U, f,
	        ok ? "" : " (RICOSTRUZIONE ERRATA)");
}

/* ------------------------------------------------------------ stream */

static void log_audio(const char *what, const dwa_stats *s, const dwa_stats *prev)
{
	uint32_t dec = s->p.decoded - prev->p.decoded;
	uint32_t n = s->opus_ops - prev->opus_ops; /* decodifiche e PLC */
	char avg[32];
	tenths(avg, sizeof(avg), s->decode_us_total - prev->decode_us_total, n);
	DW_LOGI("audio %s: %u decodificati, %u persi, %u in ritardo, %u in silenzio, scartati: %u già mascherati, "
	        "%u raffica, %u deriva; buchi del dispositivo %u, coda min %u max %u, decodifica media %s us (max %llu), "
	        "errori %u (ultimo %d)",
	        what, dec, s->p.lost - prev->p.lost, s->p.underruns - prev->p.underruns, s->p.silent - prev->p.silent,
	        s->p.stale - prev->p.stale,
	        (s->p.burst_stale + s->p.burst_live) - (prev->p.burst_stale + prev->p.burst_live),
	        s->p.trimmed - prev->p.trimmed,
	        s->xruns - prev->xruns, s->p.queue_min, s->p.queue_max, avg, (unsigned long long)s->decode_us_max,
	        (s->p.errors + s->out_errors) - (prev->p.errors + prev->out_errors),
	        s->out_last_error ? s->out_last_error : s->p.last_error);
}

static bool write_file(const char *path, const void *data, size_t len)
{
	FILE *f = fopen(path, "wb");
	if (!f)
		return false;
	bool ok = fwrite(data, 1, len, f) == len;
	return fclose(f) == 0 && ok;
}

static void save_snap(void)
{
	if (g_snap.n < 2) {
		DW_LOGW("snap: nessun AU registrato");
		return;
	}
	bool ok = write_file(REG_DIR "/snap.h264", g_snap.data, g_snap.used) &&
	          write_file(REG_DIR "/snap.idx", g_snap.len, g_snap.n * sizeof(uint32_t));
	DW_LOGI("snap: %s %u AU (%u byte) in %s/snap.h264 e snap.idx", ok ? "salvati" : "ERRORE nel salvare", g_snap.n - 1,
	        (unsigned)g_snap.used, REG_DIR);
}

static void *read_file(const char *path, size_t *len, void *buf, size_t cap)
{
	FILE *f = fopen(path, "rb");
	if (!f)
		return NULL;
	*len = fread(buf, 1, cap, f);
	fclose(f);
	return buf;
}

void dwt_cscscan(unsigned frame, unsigned max_csc, void *restore_fb)
{
	static uint8_t capture[960 * 544 * 4];
	size_t hlen = 0, ilen = 0;
	if (!read_file(REG_DIR "/snap.h264", &hlen, g_snap.data, sizeof(g_snap.data)) ||
	    !read_file(REG_DIR "/snap.idx", &ilen, g_snap.len, sizeof(g_snap.len)) || ilen < 2 * sizeof(uint32_t)) {
		DW_LOGE("cscscan: snap.h264/snap.idx mancanti (registra prima con: video 10 snap)");
		return;
	}
	unsigned n = (unsigned)(ilen / sizeof(uint32_t));
	size_t total = 0;
	for (unsigned i = 0; i < n; i++)
		total += g_snap.len[i];
	if (total != hlen || frame + 1 >= n) {
		DW_LOGE("cscscan: file incoerenti (%u voci, %u/%u byte) o frame %u oltre i %u registrati", n, (unsigned)total,
		        (unsigned)hlen, frame, n - 1);
		return;
	}
	/* passate: cscCoefficient 0..max_csc in RGBA, poi una in NV12 */
	for (unsigned pass = 0; pass <= max_csc + 1; pass++) {
		bool yuv = pass == max_csc + 1;
		dwv_config vc;
		memset(&vc, 0, sizeof(vc));
		vc.low_delay = true;
		vc.pts = true;
		vc.ref_frames = 8;
		vc.bt709 = true;
		vc.yuv = yuv;
		vc.csc_force = !yuv;
		vc.csc = (uint8_t)pass;
		if (!dwv_init(&vc)) {
			DW_LOGE("cscscan: decoder non inizializzato");
			return;
		}
		dwv_set_capture(frame, capture, sizeof(capture));
		const uint8_t *p = g_snap.data + g_snap.len[0];
		for (unsigned i = 1; i < n && !dwv_captured(); i++) {
			dwv_decode(g_snap.data, g_snap.len[0], p, g_snap.len[i], i == 1);
			p += g_snap.len[i];
		}
		for (int k = 0; k < 8 && !dwv_captured(); k++) /* le immagini trattenute */
			dwv_decode(NULL, 0, NULL, 0, false);
		const dwv_stats *vs = dwv_get_stats();
		char path[64];
		if (yuv)
			snprintf(path, sizeof(path), REG_DIR "/yuv.nv12");
		else
			snprintf(path, sizeof(path), REG_DIR "/csc%u.rgba", pass);
		bool saved = dwv_captured() && write_file(path, capture, yuv ? 960 * 544 * 3 / 2 : sizeof(capture));
		DW_LOGI("cscscan: %s%u: frame %u %s, %u AU, %u immagini, errori %u (ultimo 0x%08x)%s%s", yuv ? "NV12" : "csc ",
		        yuv ? 0 : pass, frame, dwv_captured() ? "catturato" : "NON catturato", vs->submitted, vs->output,
		        vs->errors, (unsigned)vs->last_error, saved ? " -> " : "", saved ? path : "");
		dwv_term(restore_fb);
	}
}

/* primo file .dwreg nella cartella dei dati (sceIo diretto: opendir della newlib
 * richiederebbe pthread) */
static bool find_registration(char *path, size_t cap)
{
	SceUID d = sceIoDopen(REG_DIR);
	if (d < 0)
		return false;
	bool found = false;
	SceIoDirent e;
	memset(&e, 0, sizeof(e));
	while (!found && sceIoDread(d, &e) > 0) {
		size_t n = strlen(e.d_name);
		if (n > 6 && strcmp(e.d_name + n - 6, ".dwreg") == 0) {
			snprintf(path, cap, "%s/%s", REG_DIR, e.d_name);
			found = true;
		}
	}
	sceIoDclose(d);
	return found;
}

/* stato dei log al secondo (valori del secondo precedente) */
static struct {
	const dwt_opts *opts;
	bool (*abort_cb)(void);
	uint32_t pv, pa, pf, pl, pfec, paf, pg, pdo, pds;
	uint64_t pdus, pbytes, pcrypto, precv, prev_t;
	dwa_stats pas;
} g_log;

static bool log_should_stop(void *user)
{
	(void)user;
	return g_log.abort_cb && g_log.abort_cb();
}

static void log_connected(void *user, const dw_connect_result *r)
{
	(void)user;
	DW_LOGI("stream: connessa a %s%s", r->host.host_name, r->woke ? " (accesa dal riposo)" : "");
}

static void log_streaming(void *user, const dw_stream *st)
{
	(void)user;
	DW_LOGI("stream: in corso %dx%d, ricevo per %d s (L+R+Start+Select per uscire)", st->width, st->height,
	        g_log.opts->seconds);
	g_log.prev_t = dw_time_ms();
}

static void log_second(void *user, const dws_state *s)
{
	(void)user;
	const dw_stream *st = s->st;
	uint64_t now = s->t0_ms + s->elapsed_ms;
	uint64_t dt = now - g_log.prev_t; /* ms */
	if (dt == 0)
		dt = 1;
	unsigned sec = (unsigned)(s->elapsed_ms / 1000);
	uint32_t pkts = st->video_packets + st->audio_packets - g_log.pv - g_log.pa;
	uint64_t us_c = st->us_crypto - g_log.pcrypto, us_r = st->us_receiver - g_log.precv;
	char mbit[32], cpu_c[32], cpu_r[32], per_c[32], per_r[32];
	tenths(mbit, sizeof(mbit), (st->video_bytes - g_log.pbytes) * 8, dt * 1000); /* bit/µs = Mbit/s */
	tenths(cpu_c, sizeof(cpu_c), us_c * 100, dt * 1000);                         /* percento */
	tenths(cpu_r, sizeof(cpu_r), us_r * 100, dt * 1000);
	tenths(per_c, sizeof(per_c), us_c, pkts);
	tenths(per_r, sizeof(per_r), us_r, pkts);
	DW_LOGI("stream %3u s: video %u pkt, %s Mbit/s, %u frame (%u persi, %u con FEC), audio %u frame; "
	        "crittografia %s%% del tempo (%s us/pkt AV), ricevitore %s%% (%s us/pkt AV); GMAC errati %u",
	        sec, st->video_packets - g_log.pv, mbit, s->frames - g_log.pf, s->video->frames_lost - g_log.pl,
	        s->video->frames_fec - g_log.pfec, s->audio->frames - g_log.paf, cpu_c, per_c, cpu_r, per_r,
	        st->gmac_failures - g_log.pg);
	g_log.pv = st->video_packets;
	g_log.pa = st->audio_packets;
	g_log.pf = s->frames;
	g_log.pl = s->video->frames_lost;
	g_log.pfec = s->video->frames_fec;
	g_log.paf = s->audio->frames;
	if (s->decoder) {
		const dwv_stats *vs = dwv_get_stats();
		uint32_t sub = vs->submitted - g_log.pds;
		char avg[32];
		tenths(avg, sizeof(avg), (vs->decode_us_total - g_log.pdus), sub);
		dwv_queue_stats qs = dwv_get_queue_stats();
		DW_LOGI("video %3u s: %u AU decodificati, %u immagini, decodifica media %s us (max %llu), "
		        "trattenuti max %u, errori %u, flip %u, coda max %u, scartati %u",
		        sec, sub, vs->output - g_log.pdo, avg, (unsigned long long)vs->decode_us_max, vs->held_max, vs->errors,
		        vs->flips, qs.depth_max, s->dropped);
		g_log.pds = vs->submitted;
		g_log.pdo = vs->output;
		g_log.pdus = vs->decode_us_total;
	}
	if (s->audio_on) {
		dwa_stats as = dwa_get_stats();
		char what[16];
		snprintf(what, sizeof(what), "%3u s", sec);
		log_audio(what, &as, &g_log.pas);
		g_log.pas = as;
	}
	g_log.pbytes = st->video_bytes;
	g_log.pg = st->gmac_failures;
	g_log.pcrypto = st->us_crypto;
	g_log.precv = st->us_receiver;
	g_log.prev_t = now;
}

/* registrazione per la prova dei colori: dal primo IDR, con SPS e PPS */
static void snap_au(void *user, const uint8_t *hdr, size_t hlen, const uint8_t *au, size_t len, bool idr)
{
	(void)user;
	if (g_log.opts->snap <= 0 || g_snap.full)
		return;
	if (!g_snap.on && idr && hlen <= SNAP_SIZE) {
		g_snap.on = true;
		memcpy(g_snap.data, hdr, hlen);
		g_snap.used = hlen;
		g_snap.len[0] = (uint32_t)hlen;
		g_snap.n = 1;
	}
	if (!g_snap.on)
		return;
	if (g_snap.n > (unsigned)g_log.opts->snap || g_snap.n > SNAP_MAX_AU || g_snap.used + len > SNAP_SIZE) {
		g_snap.full = true;
		return;
	}
	memcpy(g_snap.data + g_snap.used, au, len);
	g_snap.used += len;
	g_snap.len[g_snap.n++] = (uint32_t)len;
}

void dwt_stream(const dwt_opts *opts, bool (*abort_cb)(void))
{
	char path[300];
	if (!find_registration(path, sizeof(path))) {
		DW_LOGE("stream: nessun file .dwreg in %s (copialo via FTP dal PC)", REG_DIR);
		return;
	}
	static char text[2048];
	FILE *f = fopen(path, "rb");
	size_t tl = f ? fread(text, 1, sizeof(text) - 1, f) : 0;
	if (f)
		fclose(f);
	text[tl] = '\0';
	static dw_registration reg;
	dw_err pe = dw_registration_from_text(text, tl, &reg);
	memset(text, 0, sizeof(text)); /* contiene le chiavi */
	if (pe != DW_OK) {
		DW_LOGE("stream: registrazione non valida in %s", path);
		return;
	}
	DW_LOGI("stream: registrazione di %s (%s)", reg.nickname[0] ? reg.nickname : "?", reg.host_addr);

	memset(&g_log, 0, sizeof(g_log));
	g_log.opts = opts;
	g_log.abort_cb = abort_cb;
	g_snap.used = 0;
	g_snap.n = 0;
	g_snap.on = g_snap.full = false;

	dws_config c;
	dws_config_default(&c);
	c.video = opts->video;
	c.sync = opts->sync;
	c.low_delay = opts->low_delay;
	c.rp_mode = opts->low_delay; /* "nolowdelay" deve misurare il decoder senza configurazione 2 */
	c.vsync = opts->vsync;
	c.pts = opts->pts;
	c.aud = opts->aud;
	c.yuv = opts->yuv;
	c.pull = opts->pull;
	c.refs = opts->refs;
	c.dfb = opts->dfb;
	c.audio = opts->audio;
	c.audio_target = opts->audio_target;
	c.input = opts->input;
	c.seconds = opts->seconds;
	c.restore_fb = opts->restore_fb;
	c.should_stop = log_should_stop;
	c.on_connected = log_connected;
	c.on_streaming = log_streaming;
	c.on_second = log_second;
	c.on_au = snap_au;
	dw_connect_result r;
	uint64_t t_conn = dw_time_ms();
	dw_err e = dws_run(&reg, &c, &r);
	memset(&reg, 0, sizeof(reg)); /* chiavi della console */
	const dws_state *s = dws_get_state();
	if (s->t0_ms == 0) { /* lo stream non è partito */
		if (r.status != DW_CONNECT_OK)
			DW_LOGE("stream: connessione fallita: %s (%s, reason 0x%08x %s) dopo %u ms", dw_connect_status_str(r.status),
			        dw_err_str(r.err), (unsigned)r.reason, r.reason ? dw_rp_reason_str(r.reason) : "",
			        (unsigned)(dw_time_ms() - t_conn));
		return;
	}
	(void)e;
	if (s->audio_on) {
		dwa_stats as = dwa_get_stats(), zero;
		memset(&zero, 0, sizeof(zero));
		log_audio("riepilogo", &as, &zero);
	}
	const dw_stream *st = s->st;
	uint64_t secs_ms = s->elapsed_ms ? s->elapsed_ms : 1;
	char fps[32], mbit[32];
	tenths(fps, sizeof(fps), (uint64_t)s->frames * 1000, secs_ms);
	tenths(mbit, sizeof(mbit), st->video_bytes * 8, secs_ms * 1000);
	DW_LOGI("stream: riepilogo %u s: %u frame (%s fps, %u IDR, frame max %u B), %u persi, %u con FEC, audio %u "
	        "frame (%u persi), video %s Mbit/s, GMAC errati %u, vecchi %u, invii falliti %u",
	        (unsigned)(secs_ms / 1000), s->frames, fps, s->idr, s->frame_bytes_max, s->video->frames_lost,
	        s->video->frames_fec, s->audio->frames, s->audio->frames_lost, mbit, st->gmac_failures, st->stale_packets,
	        st->send_errors);
	if (s->decoder) {
		const dwv_stats *vs = dwv_get_stats();
		char avg[32], lag[32], pull[32];
		tenths(avg, sizeof(avg), vs->decode_us_total, vs->submitted);
		tenths(lag, sizeof(lag), vs->lag_total, vs->lag_count);
		tenths(pull, sizeof(pull), vs->pull_us_total, vs->submitted);
		DW_LOGI("video: riepilogo: %u AU, %u immagini, %u saltati prima dell'IDR, decodifica media %s us (max %llu), "
		        "trattenuti max %u, ritardo dal pts %s frame (max %u, %u misure), errori %u (ultimo 0x%08x), flip %u, "
		        "pull %u/%u (%s us per AU, %u saltati per la coda)",
		        vs->submitted, vs->output, vs->skipped, avg, (unsigned long long)vs->decode_us_max, vs->held_max, lag,
		        vs->lag_max, vs->lag_count, vs->errors, (unsigned)vs->last_error, vs->flips, vs->pulled, vs->pulls, pull,
		        vs->pull_skipped);
	}
	if (opts->snap > 0) {
		save_snap();
		g_snap.used = 0;
		g_snap.n = 0;
		g_snap.on = g_snap.full = false;
	}
}
