/* SPDX-License-Identifier: AGPL-3.0-or-later */
#include "stream_run.h"

#include "audio_vita.h"
#include "dw/h264.h"
#include "dw/log.h"
#include "dw/net.h"
#include "dw/takion.h"
#include "dw/thread.h"
#include "input_vita.h"
#include "mic_vita.h"
#include "tls_vita.h" /* DWTLS_STACK */
#include "video_vita.h"

#include <psp2/kernel/processmgr.h>
#include <psp2/net/net.h>
#include <psp2/rtc.h>

#include <stdio.h>
#include <string.h>

typedef struct {
	dw_stream *st;
	dw_video video;
	dw_audio audio;
	const dws_config *cfg;
	dws_state state;
	bool dec_tried, dec_ok; /* modo sync: decoder preparato al primo frame */
	bool header_ready, header_sent;
	bool receivers;      /* decoder e ricevitori video/audio pronti (prepare_receivers) */
	uint8_t header[600]; /* SPS (eventualmente riscritto) + PPS per il decoder */
	size_t header_len;
	/* secondi con la coda nel socket (stima "letta di fila") oltre il buffer di serie:
	 * in tutto, di fila adesso e di fila al massimo (vedi q_over_check) */
	uint32_t q_over_s, q_over_run, q_over_run_max;
	bool q_over_logged;
	/* standby: il thread che prova i socket al risveglio. Può restare fermo finché il Wi-Fi non torna: lo aspetta
	 * la chiusura, prima di chiudere i socket */
	struct {
		dw_socket dati, ctrl;
		bool vivi;
		volatile int finita;
		dw_thread *th;
	} sonda;
	bool standby_visto; /* questo annuncio di standby è già stato aspettato */
	bool standby_caduta; /* la rete non c'era più al risveglio */
} stream_ctx;

/* Coda nel socket oltre il buffer di serie del sistema per più secondi di fila: il thread
 * dello stream resta indietro, e con il buffer grande (512 KB invece di 121) quella coda
 * diventa ritardo invece di frame persi (revisione del 2026-12-09: da misurare con le scene
 * pesanti a bitrate alto, poi decidere con l'utente se abbassare il tetto). Una volta al
 * secondo: solo contatori e una riga W per partita, niente nel percorso dei frame. */
static void q_over_check(stream_ctx *c, const dw_stream *st)
{
	if (st->rcvbuf_default <= 0 || st->rcvbuf_set <= st->rcvbuf_default ||
	    c->state.win.run_max_bytes <= (uint32_t)st->rcvbuf_default) {
		c->q_over_run = 0;
		return;
	}
	c->q_over_s++;
	if (++c->q_over_run > c->q_over_run_max)
		c->q_over_run_max = c->q_over_run;
	if (c->q_over_run == 2 && !c->q_over_logged) {
		c->q_over_logged = true;
		DW_LOGW("stream: coda nel socket oltre i %d KB di serie per 2 s di fila (adesso %u KB): il thread dello "
		        "stream resta indietro, con il buffer da %d KB è ritardo",
		        st->rcvbuf_default / 1024, (unsigned)(c->state.win.run_max_bytes / 1024), st->rcvbuf_set / 1024);
	}
}

#define PSN_POLL_MS 100 /* via PSN: controllo dei flag del thread di servizio */

static stream_ctx g_ctx;

void dws_config_default(dws_config *c)
{
	memset(c, 0, sizeof(*c));
	c->video = true;
	c->low_delay = true;
	c->pull = true; /* ritardo del decoder 2,6 frame invece di 3,5 (OSSERVAZIONI) */
	/* fase 4, misurati in Tekken (OSSERVAZIONI): memoria del decoder in CDRAM e
	 * nessuna pausa dopo un pull vuoto = tasto -> immagine ~10-15 ms in meno; flip
	 * subito = 59 immagini mostrate al secondo invece di 46 */
	c->pull_backoff = 0;
	c->decmem_cdram = true;
	c->flip_early = true;
	/* configurazione 2 + low-delay 6, come il Remote Play di Sony (OSSERVAZIONI, prova
	 * da banco asynctest): il decoder non trattiene più frame, tasto -> immagine
	 * ~135 -> ~103 ms in Tekken. Resta attiva fino al riavvio dell'app. */
	c->rp_mode = true;
	/* 10 Mbit/s: dettaglio +15% rispetto a 6, decifratura ~43% di un core, stessa
	 * latenza (OSSERVAZIONI, prova del bitrate); il client lo sceglie dalle
	 * impostazioni (Qualità video) */
	c->bitrate_kbps = 10000;
	c->audio = true;
	c->audio_target = 2;
	c->input = true;
}

const dws_state *dws_get_state(void)
{
	return &g_ctx.state;
}

uint32_t dws_video_packets(void)
{
	const dw_stream *st = g_ctx.st;
	return st ? st->video_packets + st->dropped_units : 0;
}

static bool cancel_cb(void *user)
{
	const stream_ctx *c = (const stream_ctx *)user;
	return c->cfg->should_stop && c->cfg->should_stop(c->cfg->user);
}

static void on_av(void *user, const uint8_t *pkt, size_t len, size_t data_off, uint64_t key_pos)
{
	(void)key_pos;
	stream_ctx *c = (stream_ctx *)user;
	if ((pkt[0] & 0x0f) == DW_TAKION_PKT_VIDEO)
		dw_video_packet(&c->video, pkt, len, data_off);
	else
		dw_audio_packet(&c->audio, pkt, len, data_off);
}

/* cosa serve al ricevitore di un pacchetto video: verifica e decifratura solo se
 * servono (dw_stream.av_skip, dw_video_need_of) */
static int av_skip(void *user, const uint8_t *pkt, size_t len)
{
	stream_ctx *c = (stream_ctx *)user;
	switch (dw_video_need_of(&c->video, pkt, len)) {
	case DW_VIDEO_DROP:
		return DW_AV_DROP;
	case DW_VIDEO_HEADER_ONLY:
		return DW_AV_VERIFY_ONLY;
	default:
		return DW_AV_FULL;
	}
}

static void decoder_config(const dws_config *o, dwv_config *vc)
{
	memset(vc, 0, sizeof(*vc));
	vc->low_delay = o->low_delay;
	vc->vsync = o->vsync;
	vc->pts = o->pts;
	vc->aud = o->aud;
	vc->yuv = o->yuv;
	vc->pull = o->pull;
	vc->pull_max = o->pull_max > 0 ? (unsigned)o->pull_max : 0;
	vc->backoff_custom = o->pull_backoff >= 0;
	vc->pull_backoff = o->pull_backoff >= 0 ? (unsigned)o->pull_backoff : 0;
	vc->flip_early = o->flip_early;
	vc->decmem_cdram = o->decmem_cdram;
	vc->trace = o->trace;
	vc->rp_mode = o->rp_mode;
	vc->ref_frames = o->refs > 0 ? (unsigned)o->refs : 8; /* 8: il massimo a 960x544 */
	vc->bt709 = true;
}

/* SPS + PPS dallo STREAMINFO (arriva sempre prima dei frame), riscritto se chiesto */
static void prepare_header(stream_ctx *c)
{
	const dws_config *o = c->cfg;
	c->header_ready = true;
	dw_h264_sps sps;
	if (dw_h264_find_sps(c->st->video_header, c->st->video_header_len, &sps) == DW_OK)
		DW_LOGI("video: SPS profilo %u livello %u, %ux%u (codificato %ux%u), %u frame di riferimento, "
		        "riordino %u, matrice %u",
		        sps.profile_idc, sps.level_idc, sps.width, sps.height, sps.coded_width, sps.coded_height,
		        sps.max_num_ref_frames, sps.bitstream_restriction ? sps.max_num_reorder_frames : 99,
		        sps.matrix_coefficients);
	else
		DW_LOGW("video: SPS non leggibile");
	memcpy(c->header, c->st->video_header, c->st->video_header_len);
	c->header_len = c->st->video_header_len;
	if (o->dfb > 0 || o->refs > 0) {
		unsigned refs = o->refs > 0 ? (unsigned)o->refs : 8;
		unsigned dfb = o->dfb > 0 ? (unsigned)o->dfb : refs;
		size_t n = dw_h264_rewrite_header(c->st->video_header, c->st->video_header_len, refs, dfb, c->header,
		                                  sizeof(c->header));
		if (n) {
			c->header_len = n;
			dw_h264_sps r;
			if (dw_h264_find_sps(c->header, n, &r) == DW_OK)
				DW_LOGI("video: SPS riscritto: %u riferimenti, max_dec_frame_buffering %u (%u byte)",
				        r.max_num_ref_frames, r.max_dec_frame_buffering, (unsigned)n);
		} else {
			DW_LOGW("video: riscrittura dell'SPS fallita, uso quello originale");
		}
	}
}

static void on_frame(void *user, const uint8_t *au, size_t len, uint16_t frame, bool fec_used)
{
	(void)fec_used;
	stream_ctx *c = (stream_ctx *)user;
	dws_state *s = &c->state;
	s->frames++;
	if (len > s->frame_bytes_max)
		s->frame_bytes_max = (uint32_t)len;
	bool idr = false;
	for (size_t i = 0; i + 3 < len && i < 256; i++) /* IDR (NAL 5) nelle prime NAL */
		if (au[i] == 0 && au[i + 1] == 0 && au[i + 2] == 1 && (au[i + 3] & 0x1f) == 5) {
			s->idr++;
			idr = true;
			break;
		}
	if (!c->cfg->video)
		return;
	if (!c->header_ready)
		prepare_header(c);
	if (c->cfg->on_au)
		c->cfg->on_au(c->cfg->user, c->header, c->header_len, au, len, idr);
	if (s->threaded) {
		/* SPS e PPS solo davanti al primo IDR; il decoder salta ciò che lo precede */
		bool with_header = idr && !c->header_sent;
		if (dwv_submit(with_header ? c->header : NULL, c->header_len, au, len, idr)) {
			c->header_sent = c->header_sent || with_header;
		} else {
			/* coda piena: frame perso per il decoder, la console non deve usarlo
			 * come riferimento */
			s->dropped++;
			dw_stream_send_corrupt(c->st, frame, frame);
		}
		return;
	}
	/* modo sync: il decoder si prepara al primo frame, nel thread della rete */
	if (!c->dec_tried) {
		c->dec_tried = true;
		dwv_config vc;
		decoder_config(c->cfg, &vc);
		c->dec_ok = dwv_init(&vc);
		s->decoder = c->dec_ok;
	}
	if (c->dec_ok)
		dwv_decode(c->header, c->header_len, au, len, idr);
}

static void on_corrupt(void *user, uint16_t start, uint16_t end)
{
	stream_ctx *c = (stream_ctx *)user;
	dw_stream_send_corrupt(c->st, start, end);
}

static void on_units(void *user, uint32_t received, uint32_t lost)
{
	stream_ctx *c = (stream_ctx *)user;
	dw_stream_report_units(c->st, received, lost);
}

static void on_audio(void *user, const uint8_t *opus, size_t len, uint16_t frame, bool from_fec)
{
	(void)from_fec;
	stream_ctx *c = (stream_ctx *)user;
	if (c->state.audio_on)
		dwa_push(opus, len, frame); /* opus NULL: frame perso, il thread audio lo maschera */
}

/* Audio dal formato dello STREAMINFO (noto dopo dw_stream_start) */
static void start_audio(stream_ctx *c)
{
	dw_audio_header ah;
	if (dw_audio_header_parse(c->st->audio_header, &ah) != DW_OK) {
		DW_LOGW("audio: intestazione dello STREAMINFO non valida, niente audio");
		return;
	}
	c->state.audio_on = dwa_start(ah.channels, ah.rate, ah.frame_size, (unsigned)c->cfg->audio_target);
}

static void stop_decoder(stream_ctx *c)
{
	if (c->state.threaded)
		dwv_thread_stop(); /* chiude il decoder e rimette restore_fb sullo schermo */
	else if (c->dec_tried)
		dwv_term(c->cfg->restore_fb);
}

/* Decoder (nel suo thread) e ricevitori video/audio, prima dello stream: il decoder è
 * pronto prima che arrivino i frame, così l'inizializzazione (~400 ms) non fa perdere
 * pacchetti. Uguale in casa e via PSN. */
static dw_err prepare_receivers(stream_ctx *c)
{
	const dws_config *cfg = c->cfg;
	if (cfg->video && !cfg->sync) {
		dwv_config vc;
		decoder_config(cfg, &vc);
		c->state.threaded = dwv_thread_start(&vc, cfg->restore_fb);
		c->state.decoder = c->state.threaded;
		if (!c->state.threaded)
			DW_LOGW("video: thread di decodifica non disponibile, niente video");
	}
	if (cfg->input && !cfg->read_input)
		dwi_init();
	if (dw_video_init(&c->video, on_frame, on_corrupt, c) != DW_OK) {
		DW_LOGE("stream: memoria per il video non disponibile");
		stop_decoder(c);
		return DW_ERR_BUFFER;
	}
	dw_audio_init(&c->audio, on_audio, c);
	dw_video_set_stats_cb(&c->video, on_units);
	dw_audio_set_stats_cb(&c->audio, on_units);
	c->receivers = true;
	return DW_OK;
}

/* Memoria del pool di sceNet (2 MB dal 2026-12-09, core/src/net.c): libera adesso e al
 * minimo dall'avvio (con il buffer di ricezione da 512 KB e via PSN, più socket insieme). */
static void log_net_pool(void)
{
	SceNetStatisticsInfo si;
	memset(&si, 0, sizeof(si));
	int r = sceNetGetStatisticsInfo(&si, 0);
	if (r >= 0)
		DW_LOGI("rete: pool sceNet libero %d KiB, minimo dall'avvio %d KiB", si.libnet_mem_free_size / 1024,
		        si.libnet_mem_free_min / 1024);
	else
		DW_LOGI("rete: statistiche del pool sceNet non disponibili (0x%08x)", (unsigned)r);
}

/* microsecondi in millisecondi con un decimale, con la virgola */
static void ms_tenths(char *out, size_t cap, uint32_t us)
{
	snprintf(out, cap, "%u,%u", (unsigned)(us / 1000), (unsigned)(us % 1000 / 100));
}

/* Riepilogo a fine partita (solo contatori raccolti durante lo stream): per le prove in
 * casa e fuori casa, da leggere in ultima_partita.log (scripts/riepilogo-partita.js). */
static void log_summary(const stream_ctx *c, const dw_stream *st)
{
	const dw_video *v = &c->video;
	uint32_t units = v->units_received + v->units_lost;
	unsigned u1000 = units ? (unsigned)((uint64_t)v->units_lost * 1000u / units) : 0; /* millesimi */
	DW_LOGI("riepilogo: video: %u frame, %u riparati dalla FEC, %u persi (FEC non riuscita %u, chiusi dal frame nuovo "
	        "%u, ultima unità arrivata %u, mai arrivati %u, padding %u); completati dopo l'ultima unità (riordino) %u; "
	        "unità perse %u su %u (%u,%u%%, grezze), arrivate dopo il loro frame perso %u, pacchetti in ritardo %u, IDR %u",
	        (unsigned)c->state.frames, (unsigned)v->frames_fec, (unsigned)v->frames_lost, (unsigned)v->lost_fec,
	        (unsigned)v->lost_new_frame, (unsigned)v->lost_last_unit, (unsigned)v->lost_skipped,
	        (unsigned)v->lost_padding, (unsigned)v->lost_reordered, (unsigned)v->units_lost, (unsigned)units, u1000 / 10,
	        u1000 % 10, (unsigned)v->units_after_fail, (unsigned)v->packets_late, (unsigned)c->state.idr);
	uint64_t bytes = st->video_bytes + st->audio_bytes;
	unsigned mb10 = (unsigned)(bytes * 10 / (1024 * 1024));
	uint32_t pkts = st->video_packets + st->audio_packets;
	DW_LOGI("riepilogo: rete: %u,%u MB ricevuti, datagramma più grande %u byte, nostri DATA ritrasmessi %u, GMAC "
	        "errati %u, pacchetti vecchi %u; buffer di ricezione %d KB (di serie %d KB), coda più lunga letta di fila "
	        "%u KB (%u pacchetti), pacchetti già in coda %u su %u, secondi con la coda oltre quella di serie %u (di "
	        "fila al massimo %u)",
	        mb10 / 10, mb10 % 10, (unsigned)st->rx_max_len, (unsigned)st->data_retransmits,
	        (unsigned)st->gmac_failures, (unsigned)st->stale_packets, st->rcvbuf_set / 1024, st->rcvbuf_default / 1024,
	        (unsigned)(st->rx_run_max / 1024), (unsigned)st->rx_run_max_pkts, (unsigned)st->rx_queued, (unsigned)pkts,
	        (unsigned)c->q_over_s, (unsigned)c->q_over_run_max);
	if (st->cq_target_n)
		DW_LOGI("riepilogo: PS5: %u CONNECTIONQUALITY (%u non leggibili), obiettivo min %llu, medio %llu, max %llu "
		        "kbit/s",
		        (unsigned)st->cq_n, (unsigned)st->cq_bad, (unsigned long long)(st->cq_target_min / 1000),
		        (unsigned long long)(st->cq_target_sum / st->cq_target_n / 1000),
		        (unsigned long long)(st->cq_target_max / 1000));
	else
		DW_LOGI("riepilogo: PS5: %u CONNECTIONQUALITY (%u non leggibili), obiettivo mai ricevuto", (unsigned)st->cq_n,
		        (unsigned)st->cq_bad);
	if (c->state.audio_on) {
		const dw_audio *a = &c->audio;
		dwa_stats as = dwa_get_stats();
		const dw_aplay_stats *p = &as.p;
		/* dropped comprende raffica, ripartenza e coda piena: qui separati */
		DW_LOGI("riepilogo: audio: %u frame, %u riparati dalle copie, %u persi in rete, %u ripartenze, %u pacchetti "
		        "vecchi; Vita: %u underrun, %u in silenzio, %u già mascherati (stale), scartati %u per raffica, %u alla "
		        "ripartenza, %u con la coda piena, %u per deriva, %u per non restare dietro al modo 0; %u xrun",
		        (unsigned)a->frames, (unsigned)a->frames_fec, (unsigned)a->frames_lost, (unsigned)a->resyncs,
		        (unsigned)a->packets_old, (unsigned)p->underruns, (unsigned)p->silent, (unsigned)p->stale,
		        (unsigned)(p->burst_stale + p->burst_live), (unsigned)p->restart_trim, (unsigned)p->full_drops,
		        (unsigned)p->trimmed, (unsigned)p->behind, (unsigned)as.xruns);
		/* deriva fra gli orologi (posti suonati contro frame mandati, minimo per finestra di 10 s):
		 * dice in che direzione va la coppia PS5/PSVITA */
		int32_t ppm;
		if (dw_aplay_drift_ppm(p, &ppm))
			DW_LOGI("riepilogo: audio deriva: %+d ppm (positiva = la PS5 manda più in fretta, negativa = la PSVITA "
			        "suona più in fretta)%s",
			        (int)ppm, as.xruns ? "; con xrun la misura non vale" : "");
		else
			DW_LOGI("riepilogo: audio deriva: non misurata (partita troppo corta)");
		/* età al prelievo (adesso - arrivo del frame suonato) di tutta la partita: il ritardo
		 * dell'audio in coda, da confrontare fra audiomodo 0 e 1 */
		uint32_t age[3];
		char amin[16] = "-", amed[16] = "-", ap90[16] = "-", amax[16] = "-", aavg[16] = "-";
		if (dw_aplay_age_pct(p, NULL, age)) {
			ms_tenths(amin, sizeof(amin), p->age_min_us);
			ms_tenths(amed, sizeof(amed), age[1]);
			ms_tenths(ap90, sizeof(ap90), age[2]);
			ms_tenths(amax, sizeof(amax), p->age_max_us);
			ms_tenths(aavg, sizeof(aavg), (uint32_t)(p->age_sum_us / p->age_n));
		}
		DW_LOGI("riepilogo: audio PSVITA: modo %u (cambi %u), tenuti tardi %u, frame stale arrivati da soli %u / "
		        "insieme ad altri %u, dietro al modo 0 %u, scarti con dissolvenza %u, scarti secchi %u, raffica %u "
		        "mascherati / %u in orario, tolti alla ripartenza %u, PLC->vero %u, PLC->silenzio %u, gradini %u, "
		        "salite %u, discese %u, decodifiche anticipate %u (non usate %u), decodifica max %u us; età al "
		        "prelievo min %s, media %s, mediana %s, p90 %s, max %s ms (%u frame)",
		        (unsigned)p->mode, (unsigned)p->mode_switches, (unsigned)p->kept_late, (unsigned)p->late_single,
		        (unsigned)p->late_multi, (unsigned)p->behind, (unsigned)p->xfades, (unsigned)p->hard_drops,
		        (unsigned)p->burst_stale, (unsigned)p->burst_live, (unsigned)p->restart_trim, (unsigned)p->plc_to_real,
		        (unsigned)p->plc_to_silence, (unsigned)p->steps, (unsigned)p->fade_ins, (unsigned)p->fade_outs,
		        (unsigned)p->pre_decodes, (unsigned)p->pre_unused, (unsigned)as.decode_us_max, amin, aavg, amed, ap90,
		        amax, (unsigned)p->age_n);
	}
}

/* ------------------------------------------------------------ via PSN (fuori casa) */

static void psn_phase(void *user, dw_psnc_phase ph)
{
	const stream_ctx *c = (const stream_ctx *)user;
	DW_LOGI("psn: %s", dw_psnc_phase_name(ph));
	if (c->cfg->on_psn_phase)
		c->cfg->on_psn_phase(c->cfg->user, ph);
}

/* Canale ctrl e canale DATA aperti: come on_connected in casa, poi decoder e ricevitori
 * (prima di "passa allo stream"). */
static bool psn_before_stream(void *user)
{
	stream_ctx *c = (stream_ctx *)user;
	if (c->cfg->on_connected) {
		dw_connect_result r;
		memset(&r, 0, sizeof(r));
		r.status = DW_CONNECT_OK;
		c->cfg->on_connected(c->cfg->user, &r);
	}
	return prepare_receivers(c) == DW_OK;
}

/* Connessione via PSN fino allo stream avviato (sequenza del core). *out = connessione
 * da chiudere con psn_end anche se fallisce. */
static dw_err psn_connect(stream_ctx *c, dw_stream *st, dw_psnc **out, dw_connect_result *r)
{
	const dws_config *cfg = c->cfg;
	dw_psnc_opts o = *cfg->psn;
	o.goal = DW_PSNC_UNTIL_STREAM;
	o.stream = st;
	if (cfg->bitrate_kbps > 0)
		o.stream_cfg.bitrate_kbps = cfg->bitrate_kbps;
	o.stream_cfg.rcvbuf = cfg->rcvbuf;
	o.stream_cfg.mtu = dw_stream_mtu_pick(o.stream_cfg.mtu, cfg->mtu); /* prova "mtu N" */
	o.on_av = on_av;
	o.av_user = c;
	o.user = c;
	o.on_phase = psn_phase;
	o.cancel = cancel_cb;
	o.confirm = NULL;
	o.before_stream = psn_before_stream;
	o.ctrl_hold_ms = 0;
	*out = dw_psnc_new(&o);
	if (!*out) {
		r->status = DW_CONNECT_SESSION;
		r->err = DW_ERR_BUFFER;
		return DW_ERR_BUFFER;
	}
	DW_LOGI("stream: via PSN, chiedo %dx%d a %d fps, %d kbit/s, MTU %d%s", o.stream_cfg.width, o.stream_cfg.height,
	        o.stream_cfg.max_fps, o.stream_cfg.bitrate_kbps, o.stream_cfg.mtu,
	        dw_stream_mtu_test_ok(cfg->mtu) ? " (prova mtu)" : "");
	dw_err e = dw_psnc_connect(*out);
	const dw_psnc_result *pr = &(*out)->r;
	c->state.psn = *pr;
	if (e == DW_OK) {
		r->status = DW_CONNECT_OK;
		return DW_OK;
	}
	/* niente reason qui: con DW_RP_REASON_IN_USE il client ripeterebbe tutta la sequenza
	 * ogni 2 s (gestione da decidere con l'interfaccia, tappa 3) */
	r->status = pr->status == DW_PSNC_CANCELLED ? DW_CONNECT_CANCELLED : DW_CONNECT_SESSION;
	r->err = e;
	DW_LOGE("psn: connessione non riuscita: %s (fase \"%s\", %s)", dw_psnc_status_str(pr->status),
	        dw_psnc_phase_name(pr->phase), dw_err_str(e));
	return e;
}

/* Chiusura via PSN: canale ctrl, uscita dalla sessione PSN, canale push (stream già
 * fermato). */
static void psn_end(stream_ctx *c, dw_psnc *pc)
{
	if (!pc)
		return;
	dw_psnc_close(pc, false);
	c->state.psn = pc->r;
	dw_psnc_free(pc);
}

/* ------------------------------------------------------------ standby */

#define STANDBY_ANNUNCIO_MS 3000 /* dall'annuncio allo standby vero: oltre, non è arrivato e si continua */
#define SONDA_MS 200             /* la rete viva risponde in un attimo */
#define STANDBY_PSN_MAX_S 15     /* via Internet: oltre, la partita è persa */

static uint32_t passo(uint64_t *t)
{
	uint64_t prima = *t;
	*t = dw_time_ms();
	return (uint32_t)(*t - prima);
}

static void sonda(void *arg)
{
	stream_ctx *c = (stream_ctx *)arg;
	c->sonda.vivi = dw_sock_vivo(c->sonda.dati) && (!dw_sock_valid(c->sonda.ctrl) || dw_sock_vivo(c->sonda.ctrl));
	dw_flag_set(&c->sonda.finita, 1);
}

static void sonda_aspetta(stream_ctx *c)
{
	if (c->sonda.th)
		dw_thread_join(c->sonda.th);
	c->sonda.th = NULL;
}

/* Ora dell'orologio in secondi: va avanti anche durante lo standby, al contrario di dw_time_ms. 0 = non letta */
static uint64_t ora_vera_s(void)
{
	SceRtcTick t;
	return sceRtcGetCurrentTick(&t) < 0 ? 0 : t.tick / 1000000u;
}

/* Fermo qui, fuori dalla rete, per tutto lo standby (il processo si ferma in questa attesa); poi la prova dei
 * socket. DW_OK = si gioca ancora. ctrl = canale TCP, che dopo uno standby vero risulta morto. Via PSN non c'è (passa
 * dal socket dei dati, dove i pacchetti rimasti sembrano una rete viva): lì conta anche quanto è durato. */
static dw_err standby_passa(stream_ctx *c, dw_socket ctrl)
{
	const dws_config *cfg = c->cfg;
	uint64_t t = dw_time_ms();
	const uint64_t inizio = t, ora0 = ora_vera_s();
	while (cfg->suspended(cfg->user) && dw_time_ms() - inizio < STANDBY_ANNUNCIO_MS)
		sceKernelDelayThread(2000);
	c->standby_visto = cfg->suspended(cfg->user); /* annunciato e non arrivato: non si aspetta un'altra volta */
	const uint32_t prima = passo(&t);
	const uint64_t ora1 = ora_vera_s();
	const unsigned durata = ora0 && ora1 > ora0 ? (unsigned)(ora1 - ora0) : 0;
	if (!dw_sock_valid(ctrl) && durata > STANDBY_PSN_MAX_S) {
		DW_LOGI("stream: standby di %u s via Internet: partita persa", durata);
		return DW_ERR_NETWORK;
	}
	sonda_aspetta(c);
	c->sonda.dati = c->st->sock;
	c->sonda.ctrl = ctrl;
	c->sonda.vivi = false;
	c->sonda.finita = 0;
	c->sonda.th = dw_thread_start("dw_sonda", sonda, c, 16 * 1024);
	if (!c->sonda.th)
		return DW_OK; /* senza sonda: come prima, al peggio l'immagine resta ferma qualche secondo */
	while (!dw_flag_get(&c->sonda.finita) && dw_time_ms() - t < SONDA_MS)
		sceKernelDelayThread(1000);
	const bool finita = dw_flag_get(&c->sonda.finita) != 0, vivi = finita && c->sonda.vivi;
	if (finita)
		sonda_aspetta(c);
	DW_LOGI("stream: standby di %u s: ciclo fermo %u ms, rete %s in %u ms", durata, (unsigned)prima,
	        vivi ? "viva" : finita ? "caduta" : "che non risponde", (unsigned)passo(&t));
	return vivi ? DW_OK : DW_ERR_NETWORK;
}

/* ------------------------------------------------------------ chiusura */

typedef struct {
	stream_ctx *c;
	dw_stream *st;
	dw_session *sess;
	dw_psnc *pc;
	bool rete_persa; /* via PSN: la chiusura non aspetta una rete che non risponde */
	uint32_t ms[4];  /* stream, sessione, audio, decoder: dove va il tempo */
	volatile int finita;
} chiusura;

static void chiudi(void *arg)
{
	chiusura *x = (chiusura *)arg;
	stream_ctx *c = x->c;
	uint64_t t = dw_time_ms();
	sonda_aspetta(c);
	if (c->standby_caduta)
		x->st->state = DW_STREAM_CLOSED; /* niente DISCONNECT: aspetterebbe il Wi-Fi (5,8 s misurati) per niente */
	dw_stream_stop(x->st);
	x->ms[0] = passo(&t);
	log_net_pool();
	if (x->pc) {
		if (x->rete_persa)
			dw_psnc_link_lost(x->pc);
		psn_end(c, x->pc); /* canale ctrl, uscita dalla sessione PSN, canale push */
	} else {
		dw_session_close(x->sess);
	}
	x->ms[1] = passo(&t);
	if (c->state.audio_on)
		dwa_stop(); /* le statistiche restano leggibili con dwa_get_stats */
	x->ms[2] = passo(&t);
	stop_decoder(c); /* idem dwv_get_stats */
	dw_video_free(&c->video);
	x->ms[3] = passo(&t);
	dw_flag_set(&x->finita, 1);
}

dw_err dws_run(const dw_registration *reg, const dws_config *cfg, dw_connect_result *rout)
{
	static dw_session sess;
	static dw_stream st;
	stream_ctx *c = &g_ctx;
	memset(c, 0, sizeof(*c));
	c->st = &st;
	c->cfg = cfg;
	c->state.st = &st;
	c->state.video = &c->video;
	c->state.audio = &c->audio;
	c->state.via_psn = cfg->psn != NULL;

	dw_psnc *pc = NULL; /* via PSN */
	dw_connect_result r;
	memset(&r, 0, sizeof(r));
	dw_err e;
	if (cfg->psn) {
		/* via PSN: decoder e ricevitori li prepara psn_before_stream, poco prima dello stream */
		e = psn_connect(c, &st, &pc, &r);
		if (rout)
			*rout = r;
		if (e != DW_OK) {
			psn_end(c, pc);
			if (c->receivers) {
				stop_decoder(c);
				dw_video_free(&c->video);
			}
			c->state.err = e;
			return e;
		}
	} else {
		dw_connect_opts o;
		dw_connect_opts_default(&o);
		o.wake = true;
		o.wake_blind = cfg->wake_blind;
		if (cfg->wake_timeout_ms > 0)
			o.wake_timeout_ms = cfg->wake_timeout_ms;
		o.cancel = cancel_cb;
		o.cancel_user = c;
		e = dw_connect(&sess, reg, NULL, &o, &r);
		if (rout)
			*rout = r;
		if (e != DW_OK) {
			c->state.err = e;
			return e;
		}
		if (cfg->on_connected)
			cfg->on_connected(cfg->user, &r);
		e = prepare_receivers(c);
		if (e != DW_OK) {
			dw_session_close(&sess);
			c->state.err = e;
			return e;
		}
		dw_stream_config scfg;
		dw_stream_config_default(&scfg);
		if (cfg->bitrate_kbps > 0)
			scfg.bitrate_kbps = cfg->bitrate_kbps;
		scfg.rcvbuf = cfg->rcvbuf;
		scfg.mtu = dw_stream_mtu_pick(scfg.mtu, cfg->mtu); /* prova "mtu N" */
		DW_LOGI("stream: chiedo %dx%d a %d fps, %d kbit/s, MTU %d%s", scfg.width, scfg.height, scfg.max_fps,
		        scfg.bitrate_kbps, scfg.mtu, dw_stream_mtu_test_ok(cfg->mtu) ? " (prova mtu)" : "");
		e = dw_stream_start(&st, &sess, &scfg, on_av, c, 10000);
		if (e != DW_OK) {
			DW_LOGE("stream: avvio fallito: %s", dw_err_str(e));
			dw_session_close(&sess);
			stop_decoder(c);
			dw_video_free(&c->video);
			c->state.err = e;
			return e;
		}
	}
	st.av_skip = av_skip;
	if (cfg->on_streaming)
		cfg->on_streaming(cfg->user, &st);
	if (cfg->audio)
		start_audio(c);

	uint64_t t0 = dw_time_ms(), next = t0 + 1000, next_input = 0, next_psn = t0;
	c->state.t0_ms = t0;
	dwm_reset_stats(); /* microfono: parte da sé se l'utente lo vuole (dwm_request), mai altrimenti */
	dw_controller_state cs;
	dw_controller_idle(&cs);
	bool quit = false, push_lost_logged = false, first_frame = false, psn_terminated = false;
	while (e == DW_OK && !quit && (cfg->seconds <= 0 || dw_time_ms() - t0 < (uint64_t)cfg->seconds * 1000u) &&
	       !(cfg->should_stop && cfg->should_stop(cfg->user))) {
		if (cfg->suspended) { /* standby: un confronto a ogni giro */
			if (!cfg->suspended(cfg->user)) {
				c->standby_visto = false;
			} else if (!c->standby_visto) {
				e = standby_passa(c, pc ? DW_INVALID_SOCKET : sess.sock);
				if (e != DW_OK) {
					c->standby_caduta = true;
					break;
				}
			}
		}
		e = dw_stream_poll(&st, 4);
		uint64_t now = dw_time_ms();
		if (pc && now >= next_psn) {
			/* via PSN: il canale push e i messaggi della PS5 li serve il thread di servizio
			 * del core (le sue POST HTTPS non fermano questo ciclo); qui solo due flag */
			next_psn = now + PSN_POLL_MS;
			if (!first_frame && c->state.frames > 0) {
				first_frame = true;
				dw_psnc_first_frame(pc);
				DW_LOGI("psn: primo fotogramma %u ms dopo l'avvio di Takion, %lld ms dopo il comando remotePlay",
				        (unsigned)pc->r.first_frame_ms,
				        pc->r.at_command >= 0 ? (long long)(pc->r.at_first_frame - pc->r.at_command) : -1LL);
			}
			dw_psnc_status ps = dw_psnc_poll(pc);
			if (ps == DW_PSNC_TERMINATED) {
				DW_LOGW("stream: la PS5 ha chiuso la sessione PSN");
				e = DW_ERR_NETWORK;
				psn_terminated = true;
				c->state.psn_terminated = true;
				break;
			}
			if (ps == DW_PSNC_PUSH_LOST && !push_lost_logged) {
				/* lo stream continua (Takion e canale ctrl non ne dipendono); solo un
				 * TERMINATE della PS5 non si vedrebbe più */
				push_lost_logged = true;
				DW_LOGW("stream: canale push PSN perso, lo stream continua");
			}
		}
		if (cfg->input && now >= next_input && e == DW_OK) {
			/* ogni 4 ms (come il poll della rete): un tasto arriva in media ~2 ms prima che
			 * con 8 ms. Nessun traffico in più: dw_stream_set_controller non manda niente se
			 * lo stato non cambia e limita gli invii degli stick */
			next_input = now + 4;
			bool go = cfg->read_input ? cfg->read_input(cfg->user, &cs) : dwi_read(&cs);
			if (!go) {
				quit = true;
				c->state.quit_by_user = true;
			} else {
				e = dw_stream_set_controller(&st, &cs);
			}
		}
		/* microfono: dopo i tasti, mai fra la rete e l'input; senza microfono qualche
		 * controllo di flag e niente altro */
		dwm_tick(&st);
		if (now < next)
			continue;
		next += 1000;
		sceKernelPowerTick(SCE_KERNEL_POWER_TICK_DISABLE_AUTO_SUSPEND); /* niente standby durante lo stream */
		c->state.elapsed_ms = now - t0;
		dw_stream_take_window(&st, &c->state.win); /* valori dell'ultimo secondo, per on_second */
		q_over_check(c, &st);
		if (cfg->on_second)
			cfg->on_second(cfg->user, &c->state);
	}
	if (e == DW_OK && cfg->lost && cfg->lost(cfg->user)) {
		e = DW_ERR_NETWORK;
		c->standby_caduta = true;
	}
	c->state.standby_lost = c->standby_caduta;
	c->state.elapsed_ms = dw_time_ms() - t0;
	/* il thread del microfono usa la coda dello stream: fermo prima di chiudere */
	dwm_stop(&st);
	{
		/* risparmio di crittografia: buttati senza verifica, verificati senza decifratura */
		uint32_t all = st.video_packets + st.dropped_units;
		DW_LOGI("stream: pacchetti video %u: %u buttati senza crittografia, %u verificati senza decifrarli "
		        "(decifratura risparmiata sul %u%%)",
		        (unsigned)all, (unsigned)st.dropped_units, (unsigned)st.undecrypted_units,
		        all ? (unsigned)(100ull * (st.dropped_units + st.undecrypted_units) / all) : 0u);
		dwv_queue_stats qs = dwv_get_queue_stats();
		DW_LOGI("stream: AU più grande %u KB (posto in coda: %u KB), AU scartati dalla coda %u",
		        (unsigned)(qs.au_max / 1024), (unsigned)(DWV_Q_SLOT_SIZE / 1024), (unsigned)qs.dropped);
	}
	if (cfg->input && e == DW_OK) {
		/* niente tasti premuti sulla console: rilascio e ripetizioni prima del DISCONNECT */
		dw_controller_idle(&cs);
		dw_stream_set_controller(&st, &cs);
		uint64_t until = dw_time_ms() + 250;
		while (dw_stream_history_pending(&st) && dw_time_ms() < until && dw_stream_poll(&st, 5) == DW_OK)
			;
	}
	if (e != DW_OK)
		DW_LOGE("stream: interrotto: %s%s%s", dw_err_str(e), st.disconnected_by_console ? ", motivo: " : "",
		        st.disconnect_reason);
	if (e == DW_OK && c->state.quit_by_user && cfg->goto_bed && cfg->goto_bed(cfg->user)) {
		if (pc) {
			/* via PSN: GOTO_BED su RUDP, attesa della conferma servendo lo stream (2 s al più) */
			dw_psnc_goto_bed(pc, true);
			c->state.bed_sent = pc->r.bed_sent;
			c->state.bed_confirmed = pc->r.bed_acked;
			DW_LOGI("stream: console in riposo (GOTO_BED via PSN): %s",
			        pc->r.bed_acked ? "confermato" : pc->r.bed_sent ? "mandato" : "non mandato");
		} else {
			/* console in riposo: messaggio vuoto sul canale ctrl, poi ancora un poco di
			 * rete (lo stream fa girare anche il ctrl) finché la console risponde (0x8050,
			 * di solito in ~20 ms) o chiude, al massimo 1,5 s */
			sess.bed_reply = false;
			dw_err ge = dw_session_send(&sess, DW_CTRL_GOTO_BED, NULL, 0);
			uint64_t t_bed = dw_time_ms(), until = t_bed + 1500;
			dw_err pe = DW_OK;
			while (ge == DW_OK && !sess.bed_reply && dw_time_ms() < until && (pe = dw_stream_poll(&st, 10)) == DW_OK)
				;
			/* confermato solo dalla console (risposta 0 o chiusura dello stream): un errore di
			 * rete non dice se il GOTO_BED è arrivato */
			c->state.bed_sent = ge == DW_OK;
			c->state.bed_confirmed =
				ge == DW_OK && ((sess.bed_reply && sess.bed_reply_code == 0) || st.disconnected_by_console);
			if (ge != DW_OK)
				DW_LOGI("stream: console in riposo (GOTO_BED): %s", dw_err_str(ge));
			else if (c->state.bed_confirmed)
				DW_LOGI("stream: console in riposo (GOTO_BED): confermato dopo %u ms (%s)", (unsigned)(dw_time_ms() - t_bed),
				        sess.bed_reply ? "risposta della console" : "la console ha chiuso lo stream");
			else
				DW_LOGI("stream: console in riposo (GOTO_BED): mandato, %s", pe != DW_OK ? "rete interrotta" :
				        sess.bed_reply ? "risposta della console non 0" : "nessuna risposta in 1,5 s");
		}
	}
	if (cfg->before_teardown)
		cfg->before_teardown(cfg->user);
	c->state.err = e;
	/* stream scaduto o rete persa (non chiuso dalla PS5): la chiusura non aspetta una rete
	 * che non risponde (revisione della tappa 2: niente blocchi lunghi dell'interfaccia).
	 * Solo per gli errori di rete: con gli altri (decoder, protocollo) l'uscita dalla
	 * sessione PSN si fa, così un nuovo tentativo non trova "un'altra sessione attiva" */
	chiusura x = {.c = c, .st = &st, .sess = &sess, .pc = pc,
	              .rete_persa = (e == DW_ERR_TIMEOUT || e == DW_ERR_NETWORK) && !psn_terminated &&
	                            !st.disconnected_by_console};
	dw_thread *dietro = cfg->closing_tick && cfg->closing_behind && cfg->closing_behind(cfg->user)
	                        ? dw_thread_start("dw_chiusura", chiudi, &x, DWTLS_STACK)
	                        : NULL;
	if (dietro) {
		while (!dw_flag_get(&x.finita)) {
			cfg->closing_tick(cfg->user);
			sceKernelDelayThread(1000); /* il thread della chiusura ha meno precedenza, sullo stesso core */
		}
		dw_thread_join(dietro);
	} else {
		chiudi(&x);
	}
	DW_LOGI("stream: chiusura%s: stream %u ms, sessione %u ms, audio %u ms, decoder %u ms",
	        dietro ? " dietro l'interfaccia" : "", (unsigned)x.ms[0], (unsigned)x.ms[1], (unsigned)x.ms[2],
	        (unsigned)x.ms[3]);
	log_summary(c, &st);
	return e;
}
