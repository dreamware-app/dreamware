/* SPDX-License-Identifier: AGPL-3.0-or-later */
#include "dw/stream.h"
#include "dw/crypto.h"
#include "dw/log.h"
#include "dw/proto.h"
#include "dw/thread.h"

#include <mbedtls/platform_util.h>
#include <stdio.h>
#include <string.h>

/* TakionMessage.type */
enum {
	MSG_BIG = 0,
	MSG_BANG = 1,
	MSG_HEARTBEAT = 3,
	MSG_CORRUPTFRAME = 5,
	MSG_DISCONNECT = 8,
	MSG_STREAMINFO = 13,
	MSG_STREAMINFOACK = 14,
	MSG_CONNECTIONQUALITY = 16,
	MSG_CONTROLLERCONNECTION = 21,
	MSG_IDRREQUEST = 25,
};

/* campi di TakionMessage che contengono i payload */
enum { F_TYPE = 1, F_BIG = 2, F_BANG = 3, F_DISCONNECT = 10, F_STREAMINFO = 15, F_CONNQ = 17 };

#define HANDSHAKE_TIMEOUT_MS 5000
#define HANDSHAKE_TRIES 3
#define RETRANSMIT_AFTER_MS 200
#define RETRANSMIT_SCAN_MS 100
#define RETRANSMIT_MAX_TRIES 25
#define HEARTBEAT_MS 1000
#define CONGESTION_MS 200
#define FEEDBACK_MS 200
#define CTRL_PUMP_MS 20
#define DISCONNECT_WAIT_MS 400
#define SEND_FAIL_FATAL_MS 3000
#define CORRUPT_MIN_INTERVAL_MS 30
/* key_pos della console accettati: non più vecchi di 16 MB (riordino ampio, ma
 * niente replay di pacchetti catturati prima) e non più avanti di 64 MB (filtro
 * economico prima del GMAC contro pacchetti falsi) */
#define KP_REPLAY_WINDOW (16ull * 1024 * 1024)
#define KP_AHEAD_WINDOW (64ull * 1024 * 1024)

#define CH_MAIN 1
#define CH_STREAMINFOACK 9

static bool tsn_lt(uint32_t a, uint32_t b) { return (int32_t)(a - b) < 0; }

void dw_stream_config_default(dw_stream_config *cfg)
{
	cfg->width = 960;
	cfg->height = 540;
	cfg->max_fps = 60;
	cfg->bitrate_kbps = 6000;
	cfg->mtu = DW_STREAM_MTU_HOME;
	cfg->rcvbuf = 0; /* il più grande accettato */
}

bool dw_stream_mtu_test_ok(int mtu)
{
	return mtu >= DW_STREAM_MTU_TEST_MIN && mtu <= DW_STREAM_MTU_TEST_MAX;
}

int dw_stream_mtu_pick(int base, int test)
{
	return dw_stream_mtu_test_ok(test) ? test : base;
}

/* ------------------------------------------------------------ funzioni pure */

int dw_stream_launch_spec(char *out, size_t cap, const dw_stream_config *cfg,
                          const uint8_t hk[DW_HANDSHAKE_KEY_SIZE])
{
	char hkb[32];
	if (dw_base64_encode(hk, DW_HANDSHAKE_KEY_SIZE, hkb, sizeof(hkb)) < 0)
		return -1;
	/* Stesso modello di chiaki-ng (launchspec.c), campi nello stesso ordine:
	 * la console accetta anche valori segnaposto (sessionId, token, psnId). */
	int n = snprintf(out, cap,
	                 "{\"sessionId\":\"sessionId4321\","
	                 "\"streamResolutions\":[{\"resolution\":{\"width\":%d,\"height\":%d},\"maxFps\":%d,\"score\":10}],"
	                 "\"network\":{\"bwKbpsSent\":%d,\"bwLoss\":0.001000,\"mtu\":%d,\"rtt\":%d,\"ports\":[53,2053]},"
	                 "\"slotId\":1,"
	                 "\"appSpecification\":{\"minFps\":30,\"minBandwidth\":0,\"extTitleId\":\"ps3\",\"version\":1,"
	                 "\"timeLimit\":1,\"startTimeout\":100,\"afkTimeout\":100,\"afkTimeoutDisconnect\":100},"
	                 "\"konan\":{\"ps3AccessToken\":\"accessToken\",\"ps3RefreshToken\":\"refreshToken\"},"
	                 "\"requestGameSpecification\":{\"model\":\"bravia_tv\",\"platform\":\"android\","
	                 "\"audioChannels\":\"5.1\",\"language\":\"sp\",\"acceptButton\":\"X\","
	                 "\"connectedControllers\":[\"xinput\",\"ds3\",\"ds4\"],\"yuvCoefficient\":\"bt601\","
	                 "\"videoEncoderProfile\":\"hw4.1\",\"audioEncoderProfile\":\"audio1\","
	                 "\"adaptiveStreamMode\": \"resize\"},"
	                 "\"userProfile\":{\"onlineId\":\"psnId\",\"npId\":\"npId\",\"region\":\"US\","
	                 "\"languagesUsed\":[\"en\",\"jp\"]},"
	                 "\"videoCodec\":\"avc\",\"dynamicRange\":\"SDR\",\"handshakeKey\":\"%s\"}",
	                 cfg->width, cfg->height, cfg->max_fps, cfg->bitrate_kbps, cfg->mtu, 1, hkb);
	if (n < 0 || (size_t)n >= cap)
		return -1;
	return n;
}

int dw_stream_launch_spec_encode(const dw_rpcrypt *crypt, const char *json, size_t json_len, char *out,
                                 size_t cap)
{
	uint8_t p[2048], ks[2048];
	size_t n = json_len + 1;
	if (n > sizeof(p))
		return -1;
	memcpy(p, json, json_len);
	p[json_len] = 0;
	/* keystream = RPCrypt (AES-CFB) di soli zeri a contatore 0 */
	memset(ks, 0, n);
	if (dw_rpcrypt_encrypt(crypt, 0, ks, ks, n) != DW_OK)
		return -1;
	for (size_t i = 0; i < n; i++)
		p[i] ^= ks[i];
	return dw_base64_encode(p, n, out, cap);
}

long long dw_micro(double v)
{
	if (!(v > -9.0e12 && v < 9.0e12)) /* anche NaN: la conversione non sarebbe definita */
		return 0;
	return (long long)(v * 1e6);
}

dw_err dw_stream_parse_conn_quality(const uint8_t *msg, size_t len, dw_conn_quality *out)
{
	memset(out, 0, sizeof(*out));
	dw_pb_reader r;
	dw_pb_field f;
	uint64_t type = UINT64_MAX;
	const uint8_t *p = NULL;
	size_t pl = 0;
	dw_pbr_init(&r, msg, len);
	int k;
	while ((k = dw_pbr_next(&r, &f)) == 1) {
		if (f.field == F_TYPE && f.wire == DW_PB_VARINT)
			type = f.varint;
		else if (f.field == F_CONNQ && f.wire == DW_PB_LEN) {
			p = f.data;
			pl = f.len;
		}
	}
	if (k < 0 || type != MSG_CONNECTIONQUALITY)
		return DW_ERR_PARSE;
	dw_pbr_init(&r, p, p ? pl : 0);
	while ((k = dw_pbr_next(&r, &f)) == 1) {
		/* tipo atteso da takion.proto; un campo con un tipo diverso (o sconosciuto) si
		 * segna in other, per accorgersene sui messaggi veri */
		uint32_t bit = f.field < 32 ? 1u << f.field : 0;
		bool ok = true;
		switch (f.field) {
		case 1:
			if ((ok = f.wire == DW_PB_VARINT))
				out->target_bitrate = f.varint;
			break;
		case 2:
			if ((ok = f.wire == DW_PB_VARINT))
				out->upstream_bitrate = f.varint;
			break;
		case 3:
			if ((ok = f.wire == DW_PB_FIXED32)) {
				uint32_t b = (uint32_t)f.varint;
				memcpy(&out->upstream_loss, &b, sizeof(b));
			}
			break;
		case 4:
			if ((ok = f.wire == DW_PB_VARINT))
				out->disable_upstream_audio = f.varint != 0;
			break;
		case 5:
			if ((ok = f.wire == DW_PB_FIXED64)) {
				uint64_t b = f.varint;
				memcpy(&out->rtt, &b, sizeof(b));
			}
			break;
		case 6:
			if ((ok = f.wire == DW_PB_VARINT))
				out->loss = f.varint;
			break;
		case 7: /* non in takion.proto: perdita in percentuale (double) */
			if ((ok = f.wire == DW_PB_FIXED64)) {
				uint64_t b = f.varint;
				memcpy(&out->loss_pct, &b, sizeof(b));
			}
			break;
		case 8: /* non in takion.proto: unità segnalate nella finestra (varint) */
			if ((ok = f.wire == DW_PB_VARINT))
				out->units = f.varint;
			break;
		default:
			ok = false;
			break;
		}
		if (ok)
			out->present |= bit;
		else
			out->other |= bit;
	}
	return k < 0 ? DW_ERR_PARSE : DW_OK;
}

size_t dw_stream_build_big(uint8_t *out, size_t cap, const char *session_id, const char *launch_spec_b64,
                           const uint8_t pub[DW_ECDH_PUB_SIZE], const uint8_t sig[32])
{
	static const uint8_t encrypted_key[4] = {0, 0, 0, 0};
	uint8_t inner[2048];
	dw_pb_writer w;
	dw_pbw_init(&w, inner, sizeof(inner));
	dw_pbw_varint(&w, 1, DW_TAKION_VERSION); /* client_version */
	dw_pbw_string(&w, 2, session_id);        /* session_key */
	dw_pbw_string(&w, 3, launch_spec_b64);   /* launch_spec */
	dw_pbw_bytes(&w, 4, encrypted_key, sizeof(encrypted_key));
	dw_pbw_bytes(&w, 5, pub, DW_ECDH_PUB_SIZE); /* ecdh_pub_key */
	dw_pbw_bytes(&w, 6, sig, 32);               /* ecdh_sig */
	if (w.overflow)
		return 0;
	dw_pb_writer m;
	dw_pbw_init(&m, out, cap);
	dw_pbw_varint(&m, F_TYPE, MSG_BIG);
	dw_pbw_bytes(&m, F_BIG, inner, w.len);
	return m.overflow ? 0 : m.len;
}

/* ------------------------------------------------------------ invio */

/* Un invio fallito (coda Wi-Fi piena, riassociazione) non chiude lo stream: i
 * DATA restano nel send buffer e vengono reinviati, ACK/CONGESTION/feedback si
 * perdono come in chiaki-ng. Si chiude solo se gli invii falliscono per più di
 * SEND_FAIL_FATAL_MS di fila. */
static dw_err send_raw(dw_stream *st, const uint8_t *p, size_t n)
{
	if (dw_sock_sendto(st->sock, p, n, &st->addr) == (int)n) {
		st->send_fail_since_ms = 0;
		return DW_OK;
	}
	uint64_t now = dw_time_ms();
	st->send_errors++;
	if (st->send_fail_since_ms == 0) {
		st->send_fail_since_ms = now ? now : 1;
		DW_LOGW("stream: invio fallito (errori finora: %u)", (unsigned)st->send_errors);
	} else if (now - st->send_fail_since_ms > SEND_FAIL_FATAL_MS) {
		DW_LOGE("stream: invii falliti da più di %d ms", SEND_FAIL_FATAL_MS);
		return DW_ERR_NETWORK;
	}
	return DW_OK;
}

/* Firma un pacchetto CONTROL/CONGESTION (se le chiavi ci sono) e fa avanzare il
 * key_pos locale secondo la regola di chiaki-ng. Prima del BANG resta tutto a 0. */
static dw_err sign_out(dw_stream *st, uint8_t *pkt, size_t len, size_t adv_size)
{
	if (!st->keys)
		return DW_OK;
	dw_err e = dw_takion_sign(&st->gk_local, pkt, len, st->kp_local);
	if (e != DW_OK)
		return e;
	st->kp_local += dw_takion_kp_advance(adv_size);
	return DW_OK;
}

/* DATA affidabile: resta nel send buffer finché non arriva il DATA_ACK. */
static dw_err send_data(dw_stream *st, uint8_t flags, uint16_t channel, int type_byte, const uint8_t *d,
                        size_t n)
{
	dw_stream_tx *slot = NULL;
	for (int i = 0; i < DW_STREAM_TX_SLOTS && !slot; i++)
		if (!st->tx[i].used)
			slot = &st->tx[i];
	if (!slot) {
		DW_LOGD("stream: send buffer pieno");
		return DW_ERR_BUFFER;
	}
	size_t len = dw_takion_build_data(slot->data, sizeof(slot->data), st->tag_remote, flags, st->tsn_local,
	                                  channel, type_byte, d, n);
	if (len == 0)
		return DW_ERR_BUFFER;
	dw_err e = sign_out(st, slot->data, len, n);
	if (e != DW_OK)
		return e;
	slot->used = true;
	slot->tsn = st->tsn_local++;
	slot->len = (uint16_t)len;
	slot->tries = 1;
	slot->sent_ms = dw_time_ms();
	slot->sent_us = dw_time_us();
	return send_raw(st, slot->data, len);
}

dw_err dw_stream_send_message(dw_stream *st, uint16_t channel, const uint8_t *msg, size_t len)
{
	return send_data(st, 1, channel, 0, msg, len);
}

static dw_err flush_corrupt(dw_stream *st)
{
	uint8_t inner[16], msg[32];
	dw_pb_writer w, m;
	dw_pbw_init(&w, inner, sizeof(inner));
	dw_pbw_varint(&w, 1, st->corrupt_start);
	dw_pbw_varint(&w, 2, st->corrupt_end);
	dw_pbw_init(&m, msg, sizeof(msg));
	dw_pbw_varint(&m, F_TYPE, MSG_CORRUPTFRAME);
	dw_pbw_bytes(&m, 6, inner, w.len); /* corrupt_payload */
	if (w.overflow || m.overflow)
		return DW_ERR_BUFFER;
	dw_err e = dw_stream_send_message(st, 2, msg, m.len);
	if (e == DW_ERR_BUFFER) {
		/* send buffer pieno: resta in attesa e si riprova tra 30 ms, non a ogni pacchetto */
		st->next_corrupt_ms = dw_time_ms() + CORRUPT_MIN_INTERVAL_MS;
		return DW_OK;
	}
	DW_LOGD("stream: CORRUPTFRAME %u..%u", st->corrupt_start, st->corrupt_end);
	st->corrupt_pending = false;
	st->next_corrupt_ms = dw_time_ms() + CORRUPT_MIN_INTERVAL_MS;
	return e;
}

dw_err dw_stream_send_corrupt(dw_stream *st, uint16_t start, uint16_t end)
{
	if (!st->corrupt_pending) {
		st->corrupt_pending = true;
		st->corrupt_start = start;
		st->corrupt_end = end;
	} else {
		/* si allarga l'intervallo in attesa invece di mandare un altro messaggio */
		if ((int16_t)(start - st->corrupt_start) < 0)
			st->corrupt_start = start;
		if ((int16_t)(end - st->corrupt_end) > 0)
			st->corrupt_end = end;
	}
	return dw_time_ms() >= st->next_corrupt_ms ? flush_corrupt(st) : DW_OK;
}

void dw_stream_report_units(dw_stream *st, uint32_t received, uint32_t lost)
{
	st->win_received += received;
	st->win_lost += lost;
}

void dw_stream_take_window(dw_stream *st, dw_stream_window *w)
{
	w->rtt_min_us = st->rtt_win_min_us;
	w->rtt_max_us = st->rtt_win_max_us;
	w->rtt_n = st->rtt_win_n;
	w->run_max_bytes = st->rx_run_win_max;
	st->rtt_win_min_us = st->rtt_win_max_us = st->rtt_win_n = 0;
	st->rx_run_win_max = 0;
}

static dw_err send_data_ack(dw_stream *st, uint32_t tsn)
{
	uint8_t p[29];
	dw_takion_build_data_ack(p, st->tag_remote, tsn, DW_TAKION_A_RWND);
	dw_err e = sign_out(st, p, sizeof(p), sizeof(p));
	return e != DW_OK ? e : send_raw(st, p, sizeof(p));
}

/* Frammentazione del BIG come chiaki-ng, con la condizione corretta: i pezzi
 * intermedi proseguono solo se il resto supera mtu-25. */
static dw_err send_fragmented(dw_stream *st, uint16_t channel, const uint8_t *msg, size_t n, int *pieces)
{
	size_t sizes[8];
	int k = dw_takion_fragment_plan(n, st->cfg.mtu, sizes, 8);
	*pieces = k;
	if (k < 1)
		return DW_ERR_BUFFER;
	size_t off = 0;
	for (int i = 0; i < k; i++) {
		/* primo pezzo DATA (con il byte di tipo), poi DATA_CONT; flag 1 solo sull'ultimo */
		dw_err e = send_data(st, i == k - 1 ? 1 : 0, channel, i == 0 ? 0 : -1, msg + off, sizes[i]);
		if (e != DW_OK)
			return e;
		off += sizes[i];
	}
	return DW_OK;
}

size_t dw_stream_build_feedback_state(dw_gkcrypt *gk, uint64_t key_pos, uint16_t seq,
                                      const uint8_t payload[28], uint8_t out[40])
{
	out[0] = DW_TAKION_PKT_FEEDBACK_STATE;
	dw_wr16(out + 1, seq);
	out[3] = 0;
	dw_wr32(out + 4, (uint32_t)key_pos);
	memset(out + 8, 0, 4);
	memcpy(out + 12, payload, 28);
	if (dw_gk_crypt(gk, key_pos + 16, out + 12, 28) != DW_OK)
		return 0;
	uint8_t mac[DW_GK_GMAC_SIZE];
	if (dw_gk_gmac(gk, key_pos, out, 40, mac) != DW_OK)
		return 0;
	memcpy(out + 8, mac, 4);
	return 40;
}

static dw_err send_feedback_state(dw_stream *st)
{
	uint8_t payload[28], p[40];
	dw_feedback_state_payload(&st->ctrl, payload);
	uint64_t k = st->kp_local;
	st->kp_local += dw_takion_kp_advance(28 + 16);
	if (dw_stream_build_feedback_state(&st->gk_local, k, st->feedback_seq++, payload, p) == 0)
		return DW_ERR_CRYPTO;
	st->last_state_ms = dw_time_ms();
	st->ctrl_dirty = false;
	return send_raw(st, p, sizeof(p));
}

size_t dw_stream_build_feedback_history(dw_gkcrypt *gk, uint64_t key_pos, uint16_t seq, uint8_t count,
                                        const uint8_t *payload, size_t len, uint8_t *out, size_t cap)
{
	if (count == 0 || 12 + len > cap)
		return 0;
	out[0] = DW_TAKION_PKT_FEEDBACK_HISTORY;
	dw_wr16(out + 1, seq);
	out[3] = (uint8_t)(count - 1); /* la console riaggiunge 1 */
	dw_wr32(out + 4, (uint32_t)key_pos);
	memset(out + 8, 0, 4);
	memcpy(out + 12, payload, len);
	if (dw_gk_crypt(gk, key_pos + 16, out + 12, len) != DW_OK)
		return 0;
	uint8_t mac[DW_GK_GMAC_SIZE];
	if (dw_gk_gmac(gk, key_pos, out, 12 + len, mac) != DW_OK)
		return 0;
	memcpy(out + 8, mac, 4);
	return 12 + len;
}

static dw_err send_history_packet(dw_stream *st, const uint8_t *payload, size_t len, uint16_t seq, uint8_t count)
{
	uint8_t p[12 + DW_FB_HISTORY_MAX_PAYLOAD];
	uint64_t k = st->kp_local;
	st->kp_local += dw_takion_kp_advance(len + 16);
	size_t n = dw_stream_build_feedback_history(&st->gk_local, k, seq, count, payload, len, p, sizeof(p));
	return n ? send_raw(st, p, n) : DW_ERR_CRYPTO;
}

/* Callback dello storico: ogni evento ha il suo pacchetto, che si conserva per
 * le ripetizioni. */
static void on_history_packet(void *user, const uint8_t *payload, size_t len, uint16_t seq, uint8_t count)
{
	dw_stream *st = (dw_stream *)user;
	if (len > sizeof(st->hist_pkt[0].payload))
		return;
	unsigned i = seq % DW_STREAM_HIST_KEEP;
	memcpy(st->hist_pkt[i].payload, payload, len);
	st->hist_pkt[i].len = len;
	st->hist_pkt[i].seq = seq;
	st->hist_pkt[i].count = count;
	dw_err e = send_history_packet(st, payload, len, seq, count);
	if (e != DW_OK && st->hist_err == DW_OK)
		st->hist_err = e;
}

static const uint64_t k_history_tail_ms[] = {20, 50, 100, 200};
#define HISTORY_TAIL_COUNT (sizeof(k_history_tail_ms) / sizeof(k_history_tail_ms[0]))
#define FEEDBACK_MIN_INTERVAL_MS 8

static void tail_add(dw_stream *st, uint16_t seq, uint64_t now)
{
	if (st->hist_tail_n == DW_STREAM_TAIL_SLOTS) { /* piena: esce la più vecchia */
		memmove(&st->hist_tail[0], &st->hist_tail[1], (DW_STREAM_TAIL_SLOTS - 1) * sizeof(st->hist_tail[0]));
		st->hist_tail_n--;
	}
	st->hist_tail[st->hist_tail_n].seq = seq;
	st->hist_tail[st->hist_tail_n].done = 0;
	st->hist_tail[st->hist_tail_n].t0 = now;
	st->hist_tail_n++;
}

/* Eventi del passaggio da prev a now, poi le ripetizioni: il pacchetto più nuovo
 * e, se gli eventi sono più di quelli che porta (9), anche un pacchetto ogni 9
 * eventi più indietro. Le ripetizioni in corso restano per i pacchetti che
 * portano eventi più vecchi di quelli del nuovo pacchetto. */
static dw_err record_history(dw_stream *st, const dw_controller_state *prev, const dw_controller_state *now)
{
	st->hist_err = DW_OK;
	int n = dw_fb_history_record(&st->hist, prev, now, on_history_packet, st);
	if (n <= 0)
		return DW_OK;
	uint16_t last = (uint16_t)(st->hist.next_seq - 1);
	uint16_t first_carried = (uint16_t)(last - DW_FB_HISTORY_REPEAT); /* il pacchetto last porta da qui */
	unsigned k = 0;
	for (unsigned i = 0; i < st->hist_tail_n; i++) {
		uint16_t seq = st->hist_tail[i].seq;
		unsigned slot = seq % DW_STREAM_HIST_KEEP;
		if (st->hist_pkt[slot].seq != seq || st->hist_pkt[slot].count == 0)
			continue;
		uint16_t oldest = (uint16_t)(seq - (st->hist_pkt[slot].count - 1));
		if ((int16_t)(oldest - first_carried) < 0)
			st->hist_tail[k++] = st->hist_tail[i]; /* porta eventi che il nuovo non ha più */
	}
	st->hist_tail_n = k;
	uint64_t t = dw_time_ms();
	/* un pacchetto porta 9 eventi: per coprire tutto il campione se ne ripete
	 * uno ogni 9, dal più vecchio (con la coda piena esce il più vecchio) */
	for (int off = ((n - 1) / (DW_FB_HISTORY_REPEAT + 1)) * (DW_FB_HISTORY_REPEAT + 1); off > 0;
	     off -= DW_FB_HISTORY_REPEAT + 1)
		tail_add(st, (uint16_t)(last - off), t);
	tail_add(st, last, t);
	return st->hist_err;
}

/* Ripetizioni dovute (a 20, 50, 100 e 200 ms dal primo invio), le più vecchie prima. */
static dw_err send_history_tail(dw_stream *st, uint64_t now)
{
	unsigned k = 0;
	dw_err err = DW_OK;
	for (unsigned i = 0; i < st->hist_tail_n; i++) {
		uint16_t seq = st->hist_tail[i].seq;
		unsigned slot = seq % DW_STREAM_HIST_KEEP;
		bool valid = st->hist_pkt[slot].seq == seq && st->hist_pkt[slot].len > 0;
		if (valid && err == DW_OK && now >= st->hist_tail[i].t0 + k_history_tail_ms[st->hist_tail[i].done]) {
			st->hist_tail[i].done++;
			err = send_history_packet(st, st->hist_pkt[slot].payload, st->hist_pkt[slot].len, seq,
			                          st->hist_pkt[slot].count);
		}
		if (valid && st->hist_tail[i].done < HISTORY_TAIL_COUNT)
			st->hist_tail[k++] = st->hist_tail[i];
	}
	st->hist_tail_n = k;
	return err;
}

bool dw_stream_history_pending(const dw_stream *st)
{
	return st->hist_tail_n > 0;
}

dw_err dw_stream_set_controller(dw_stream *st, const dw_controller_state *in)
{
	dw_controller_state s = *in;
	dw_controller_sanitize(&s); /* NaN: altrimenti lo stato risulterebbe sempre "cambiato" */
	if (dw_controller_equal(&st->ctrl, &s))
		return DW_OK;
	bool live = st->state == DW_STREAM_RUNNING && st->keys;
	dw_err e = DW_OK;
	if (live)
		e = record_history(st, &st->ctrl, &s);
	/* FEEDBACK_STATE solo se cambiano stick o sensori: pulsanti e grilletti
	 * viaggiano nello storico */
	bool feedback = !dw_controller_feedback_equal(&st->ctrl, &s);
	st->ctrl = s;
	if (feedback)
		st->ctrl_dirty = true;
	if (live && feedback && dw_time_ms() - st->last_state_ms >= FEEDBACK_MIN_INTERVAL_MS) {
		dw_err e2 = send_feedback_state(st);
		if (e == DW_OK)
			e = e2;
	}
	return e;
}

static dw_err send_congestion(dw_stream *st)
{
	uint8_t p[15];
	uint64_t rec = st->win_received, lost = st->win_lost, total = rec + lost;
	st->win_received = st->win_lost = 0;
	/* come chiaki-ng: perdita riportata al massimo del 5% (packet_loss_max) */
	if (total > 0 && lost * 100u > total * 5u) {
		lost = total * 5u / 100u;
		rec = total - lost;
	}
	dw_takion_build_congestion(p, 0, (uint16_t)(rec > 0xffff ? 0xffff : rec),
	                           (uint16_t)(lost > 0xffff ? 0xffff : lost));
	dw_err e = sign_out(st, p, sizeof(p), sizeof(p));
	return e != DW_OK ? e : send_raw(st, p, sizeof(p));
}

/* ------------------------------------------------------------ messaggi */

static dw_err handle_message(dw_stream *st, const uint8_t *m, size_t n);

static dw_err handle_bang(dw_stream *st, const uint8_t *p, size_t n)
{
	dw_pb_reader r;
	dw_pb_field f;
	uint64_t server_version = 0, key_accepted = 0, version_accepted = 0;
	const uint8_t *pub = NULL, *sig = NULL;
	size_t pub_len = 0, sig_len = 0;
	char version_str[64] = "";
	dw_pbr_init(&r, p, n);
	int k;
	while ((k = dw_pbr_next(&r, &f)) == 1) {
		if (f.field == 1 && f.wire == DW_PB_VARINT)
			server_version = f.varint;
		else if (f.field == 3 && f.wire == DW_PB_VARINT)
			key_accepted = f.varint;
		else if (f.field == 4 && f.wire == DW_PB_VARINT)
			version_accepted = f.varint;
		else if (f.field == 7 && f.wire == DW_PB_LEN) {
			size_t l = f.len < sizeof(version_str) - 1 ? f.len : sizeof(version_str) - 1;
			memcpy(version_str, f.data, l);
			version_str[l] = '\0';
		} else if (f.field == 8 && f.wire == DW_PB_LEN) {
			pub = f.data;
			pub_len = f.len;
		} else if (f.field == 9 && f.wire == DW_PB_LEN) {
			sig = f.data;
			sig_len = f.len;
		}
	}
	if (k < 0)
		return DW_ERR_PARSE;
	for (char *c = version_str; *c; c++)
		if ((unsigned char)*c < 0x20 || (unsigned char)*c >= 0x7f)
			*c = '.';
	if (!version_accepted || !key_accepted) {
		DW_LOGE("stream: la console ha rifiutato il BIG (versione accettata %d, chiave accettata %d)",
		        (int)version_accepted, (int)key_accepted);
		return DW_ERR_REFUSED;
	}
	if (!pub || !sig) {
		DW_LOGE("stream: BANG senza chiave pubblica o firma");
		return DW_ERR_PARSE;
	}
	uint8_t secret[DW_ECDH_SECRET_SIZE];
	if (dw_ecdh_derive(&st->ecdh, pub, pub_len, st->hk, sig, sig_len, secret) != DW_OK) {
		DW_LOGE("stream: chiave pubblica o firma ECDH della console non valida");
		return DW_ERR_CRYPTO;
	}
	bool ok = dw_gk_init(&st->gk_local, DW_GK_INDEX_LOCAL, st->hk, secret) == DW_OK &&
	          dw_gk_init(&st->gk_remote, DW_GK_INDEX_REMOTE, st->hk, secret) == DW_OK;
	mbedtls_platform_zeroize(secret, sizeof(secret));
	if (!ok)
		return DW_ERR_CRYPTO;
	/* il BANG è autenticato solo dalla firma ECDH: lo si registra dopo averla verificata */
	DW_LOGI("stream: BANG accettato (server_version %llu%s%s)", (unsigned long long)server_version,
	        version_str[0] ? ", " : "", version_str);
	st->tsn_keys = st->tsn_remote + 1; /* da qui in poi ogni DATA ha un GMAC */
	st->keys = true;
	st->kp_local = 0;
	st->state = DW_STREAM_EXPECT_STREAMINFO;
	st->next_congestion_ms = dw_time_ms() + CONGESTION_MS;
	DW_LOGI("stream: chiavi dello stream pronte dopo %llu ms",
	        (unsigned long long)(dw_time_ms() - st->started_ms));
	return DW_OK;
}

static dw_err handle_streaminfo(dw_stream *st, const uint8_t *p, size_t n)
{
	static const uint8_t ack[] = {0x08, MSG_STREAMINFOACK};
	if (st->state != DW_STREAM_EXPECT_STREAMINFO) {
		/* ripetuto a stream avviato: basta l'ACK, non si cambia nulla (come chiaki-ng) */
		DW_LOGD("stream: STREAMINFO ripetuto, solo ACK");
		dw_err e = dw_stream_send_message(st, CH_STREAMINFOACK, ack, sizeof(ack));
		return e == DW_ERR_BUFFER ? DW_OK : e;
	}
	/* prima si legge tutto in variabili locali, poi si applica solo se valido */
	dw_pb_reader r, rr;
	dw_pb_field f, g;
	uint64_t w = 0, h = 0;
	uint8_t vh[sizeof(st->video_header)], ah[sizeof(st->audio_header)];
	size_t vhl = 0;
	bool have_res = false, have_audio = false, vh_too_big = false;
	int resolutions = 0;
	dw_pbr_init(&r, p, n);
	int k;
	while ((k = dw_pbr_next(&r, &f)) == 1) {
		if (f.field == 1 && f.wire == DW_PB_LEN) {
			resolutions++;
			if (have_res)
				continue; /* si usa il primo profilo */
			dw_pbr_init(&rr, f.data, f.len);
			while (dw_pbr_next(&rr, &g) == 1) {
				if (g.field == 1 && g.wire == DW_PB_VARINT)
					w = g.varint;
				else if (g.field == 2 && g.wire == DW_PB_VARINT)
					h = g.varint;
				else if (g.field == 3 && g.wire == DW_PB_LEN) {
					if (g.len > sizeof(vh)) {
						vh_too_big = true;
					} else {
						memcpy(vh, g.data, g.len);
						vhl = g.len;
					}
				}
			}
			have_res = true;
		} else if (f.field == 2 && f.wire == DW_PB_LEN && f.len == sizeof(ah)) {
			memcpy(ah, f.data, f.len);
			have_audio = true;
		} else {
			DW_LOGD("stream: STREAMINFO campo %u = %llu", f.field, (unsigned long long)f.varint);
		}
	}
	if (k < 0 || !have_res || !have_audio || w < 16 || w > 1920 || h < 16 || h > 1088 || vhl == 0 || vh_too_big) {
		DW_LOGE("stream: STREAMINFO non valido (risoluzione %llux%llu, video header %zu byte%s, audio %s)",
		        (unsigned long long)w, (unsigned long long)h, vhl, vh_too_big ? " oltre il limite" : "",
		        have_audio ? "ok" : "assente o non di 14 byte");
		return DW_ERR_PARSE;
	}
	st->width = (int)w;
	st->height = (int)h;
	memcpy(st->video_header, vh, vhl);
	st->video_header_len = vhl;
	memcpy(st->audio_header, ah, sizeof(ah));
	DW_LOGI("stream: STREAMINFO %dx%d (%d profili), video header %zu byte, audio %u canali %u Hz",
	        st->width, st->height, resolutions, st->video_header_len, st->audio_header[0],
	        (unsigned)dw_rd32(st->audio_header + 2));
	dw_log_hexdump(DW_LOG_DEBUG, "stream: video header", st->video_header,
	               st->video_header_len > 64 ? 64 : st->video_header_len);

	dw_err e = dw_stream_send_message(st, CH_STREAMINFOACK, ack, sizeof(ack));
	if (e != DW_OK)
		return e;
	/* controller collegato: DualShock 4 (come chiaki-ng su Android e VitaRPS5;
	 * chiaki-ng desktop dichiara un DualSense), quindi touchpad 1920x942
	 * (DW_TOUCHPAD_W/H); poi lo STREAMINFO del microfono */
	static const uint8_t ctrl_conn[] = {0x08, MSG_CONTROLLERCONNECTION, 0xb2, 0x01, 0x04, 0x10, 0x01, 0x18, 0x02};
	static const uint8_t mic_info[] = {0x08, MSG_STREAMINFO, 0x7a, 0x10, 0x12, 0x0e, 0x01, 0x10, 0x00, 0x00,
	                                   0xbb, 0x80, 0x00, 0x00, 0x01, 0xe0, 0x00, 0x00, 0x00, 0x01};
	if ((e = dw_stream_send_message(st, CH_MAIN, ctrl_conn, sizeof(ctrl_conn))) != DW_OK ||
	    (e = dw_stream_send_message(st, CH_MAIN, mic_info, sizeof(mic_info))) != DW_OK)
		return e;
	uint64_t now = dw_time_ms();
	st->state = DW_STREAM_RUNNING;
	st->next_heartbeat_ms = now + HEARTBEAT_MS;
	st->next_feedback_ms = now + FEEDBACK_MS;
	DW_LOGI("stream: in corso dopo %llu ms", (unsigned long long)(now - st->started_ms));
	/* st->ctrl qui è sempre a riposo (dw_stream_start è bloccante e lo azzera):
	 * i tasti già tenuti partono come pressioni con il primo
	 * dw_stream_set_controller dopo l'avvio */
	return DW_OK;
}

static dw_err handle_message(dw_stream *st, const uint8_t *m, size_t n)
{
	dw_pb_reader r;
	dw_pb_field f;
	uint64_t type = UINT64_MAX;
	const uint8_t *bang = NULL, *info = NULL, *disc = NULL;
	size_t bang_len = 0, info_len = 0, disc_len = 0;
	dw_pbr_init(&r, m, n);
	int k;
	while ((k = dw_pbr_next(&r, &f)) == 1) {
		if (f.field == F_TYPE && f.wire == DW_PB_VARINT)
			type = f.varint;
		else if (f.field == F_BANG && f.wire == DW_PB_LEN) {
			bang = f.data;
			bang_len = f.len;
		} else if (f.field == F_STREAMINFO && f.wire == DW_PB_LEN) {
			info = f.data;
			info_len = f.len;
		} else if (f.field == F_DISCONNECT && f.wire == DW_PB_LEN) {
			disc = f.data;
			disc_len = f.len;
		}
	}
	if (k < 0 || type == UINT64_MAX) {
		DW_LOGW("stream: messaggio Takion malformato (%zu byte)", n);
		return DW_OK;
	}
	switch (type) {
	case MSG_BANG:
		if (st->state != DW_STREAM_EXPECT_BANG || !bang) {
			DW_LOGD("stream: BANG ripetuto o inatteso, ignorato");
			return DW_OK;
		}
		return handle_bang(st, bang, bang_len);
	case MSG_STREAMINFO:
		if (!info)
			return DW_OK;
		if (st->state == DW_STREAM_EXPECT_BANG) {
			/* prima del BANG non si può autenticare: la console arriva sempre col
			 * BANG prima (TSN precedente), quindi si ignora */
			DW_LOGW("stream: STREAMINFO prima del BANG, ignorato");
			return DW_OK;
		}
		return handle_streaminfo(st, info, info_len);
	case MSG_DISCONNECT: {
		st->disconnected_by_console = true;
		st->state = DW_STREAM_CLOSED;
		dw_pb_reader rr;
		dw_pb_field g;
		dw_pbr_init(&rr, disc, disc ? disc_len : 0);
		while (disc && dw_pbr_next(&rr, &g) == 1) {
			if (g.field == 1 && g.wire == DW_PB_LEN) {
				size_t l = g.len < sizeof(st->disconnect_reason) - 1 ? g.len : sizeof(st->disconnect_reason) - 1;
				memcpy(st->disconnect_reason, g.data, l);
				st->disconnect_reason[l] = '\0';
				for (size_t i = 0; i < l; i++)
					if ((unsigned char)st->disconnect_reason[i] < 0x20)
						st->disconnect_reason[i] = '.';
			}
		}
		DW_LOGW("stream: la console chiude lo stream (\"%s\")", st->disconnect_reason);
		return DW_OK;
	}
	case MSG_HEARTBEAT:
		DW_LOGV("stream: heartbeat dalla console");
		return DW_OK;
	case MSG_CONNECTIONQUALITY: {
		/* circa una volta al secondo: solo i valori in memoria (li scrive la riga "stats"
		 * del client); i primi due interi nel registro, per verificare i campi */
		dw_conn_quality q;
		if (dw_stream_parse_conn_quality(m, n, &q) != DW_OK) {
			st->cq_bad++;
			return DW_OK;
		}
		st->cq = q;
		st->cq_n++;
		if (q.present & (1u << 1)) {
			if (!st->cq_target_n || q.target_bitrate < st->cq_target_min)
				st->cq_target_min = q.target_bitrate;
			if (q.target_bitrate > st->cq_target_max)
				st->cq_target_max = q.target_bitrate;
			st->cq_target_sum += q.target_bitrate;
			st->cq_target_n++;
		}
		if (st->cq_n <= 2) {
			uint32_t lb;
			uint64_t rb;
			memcpy(&lb, &q.upstream_loss, sizeof(lb));
			memcpy(&rb, &q.rtt, sizeof(rb));
			/* float e double come milionesimi interi (niente printf in virgola mobile) */
			DW_LOGD("stream: CONNECTIONQUALITY n. %u (%zu byte): campi 0x%x (altri 0x%x), target_bitrate %llu, "
			        "upstream_bitrate %llu, upstream_loss x1e6 %lld (0x%08x), disable_upstream_audio %d, "
			        "rtt x1e6 %lld (0x%016llx), loss %llu, loss_pct (7) x1e6 %lld, units (8) %llu",
			        (unsigned)st->cq_n, n, (unsigned)q.present, (unsigned)q.other,
			        (unsigned long long)q.target_bitrate, (unsigned long long)q.upstream_bitrate,
			        dw_micro((double)q.upstream_loss), (unsigned)lb, (int)q.disable_upstream_audio,
			        dw_micro(q.rtt), (unsigned long long)rb, (unsigned long long)q.loss, dw_micro(q.loss_pct),
			        (unsigned long long)q.units);
			dw_log_hexdump(DW_LOG_DEBUG, "stream: CONNECTIONQUALITY", m, n);
		}
		return DW_OK;
	}
	default: {
		/* il primo di ogni tipo sconosciuto va nel registro normale (risposte della console
		 * mai viste, per esempio al microfono): solo tipo e lunghezza, mai il contenuto */
		uint32_t t32 = type > 0xFFFFFFFFull ? 0xFFFFFFFFu : (uint32_t)type;
		bool seen = false;
		for (unsigned i = 0; i < st->unknown_types_n && !seen; i++)
			seen = st->unknown_types[i] == t32;
		if (!seen && st->unknown_types_n < sizeof(st->unknown_types) / sizeof(st->unknown_types[0])) {
			st->unknown_types[st->unknown_types_n++] = t32;
			DW_LOGI("stream: messaggio Takion di tipo %llu mai visto (%zu byte)", (unsigned long long)type, n);
		} else {
			DW_LOGD("stream: messaggio Takion di tipo %llu (%zu byte)", (unsigned long long)type, n);
		}
		return DW_OK;
	}
	}
}

/* ------------------------------------------------------------ ricezione */

static dw_err deliver(dw_stream *st, uint8_t type_byte, const uint8_t *d, size_t n)
{
	if (type_byte != 0) {
		DW_LOGD("stream: DATA di tipo %u (%zu byte) ignorato", type_byte, n);
		return DW_OK;
	}
	return handle_message(st, d, n);
}

static dw_err on_data(dw_stream *st, const dw_takion_data *d)
{
	if (tsn_lt(d->tsn, st->tsn_remote))
		return send_data_ack(st, st->tsn_remote - 1); /* duplicato: si riconferma */
	if (d->tsn != st->tsn_remote) {
		/* Prima delle chiavi niente da parte: non si potrebbe più autenticare il
		 * pacchetto; la console lo ritrasmette. Dopo, è già verificato (GMAC). */
		if (!st->keys)
			return DW_OK;
		/* fuori ordine: si tiene da parte, solo dentro una finestra */
		if ((uint32_t)(d->tsn - st->tsn_remote) > 64)
			return DW_OK;
		for (int i = 0; i < DW_STREAM_RX_SLOTS; i++)
			if (st->rx[i].used && st->rx[i].tsn == d->tsn)
				return DW_OK;
		for (int i = 0; i < DW_STREAM_RX_SLOTS; i++) {
			if (!st->rx[i].used && d->len + 1 <= sizeof(st->rx[i].data)) {
				st->rx[i].used = true;
				st->rx[i].tsn = d->tsn;
				st->rx[i].data[0] = d->type_byte;
				memcpy(st->rx[i].data + 1, d->data, d->len);
				st->rx[i].len = (uint16_t)(d->len + 1);
				break;
			}
		}
		return DW_OK;
	}
	dw_err e = deliver(st, d->type_byte, d->data, d->len);
	st->tsn_remote++;
	/* l'ACK parte dopo l'elaborazione: quello del BANG è già autenticato */
	dw_err ea = send_data_ack(st, d->tsn);
	bool progress = true;
	while (e == DW_OK && progress) {
		progress = false;
		for (int i = 0; i < DW_STREAM_RX_SLOTS; i++) {
			if (st->rx[i].used && st->rx[i].tsn == st->tsn_remote) {
				st->rx[i].used = false;
				e = deliver(st, st->rx[i].data[0], st->rx[i].data + 1, st->rx[i].len - 1u);
				ea = send_data_ack(st, st->tsn_remote++);
				progress = true;
			}
		}
	}
	return e != DW_OK ? e : ea;
}

static bool kp_plausible(const dw_stream *st, uint64_t kp)
{
	return kp + KP_REPLAY_WINDOW >= st->kp_remote && kp <= st->kp_remote + KP_AHEAD_WINDOW;
}

/* Dopo un GMAC valido: si confermano chiave GMAC e key_pos della console. */
static void kp_accept(dw_stream *st, uint64_t kp)
{
	dw_gk_gmac_commit(&st->gk_remote, kp);
	if (kp > st->kp_remote)
		st->kp_remote = kp;
}

static dw_err on_control(dw_stream *st, uint8_t *p, size_t n)
{
	dw_takion_ctrl c;
	if (dw_takion_parse_ctrl(p, n, &c) != DW_OK || c.tag != st->tag_local) {
		st->other_packets++;
		return DW_OK;
	}
	if (st->keys) {
		uint64_t kp = dw_takion_kp_extend(st->kp_remote, c.key_pos);
		dw_takion_data d;
		bool pre_keys_dup = dw_takion_parse_data(&c, &d) == DW_OK && tsn_lt(d.tsn, st->tsn_keys);
		if (!pre_keys_dup && !kp_plausible(st, kp)) {
			st->stale_packets++;
			return DW_OK;
		}
		if (dw_takion_verify(&st->gk_remote, p, n, kp) != DW_OK) {
			/* un duplicato di un DATA consegnato prima delle chiavi (es. il BANG)
			 * non ha un GMAC valido: lo si riconferma, ma solo per quei TSN */
			if (pre_keys_dup)
				return send_data_ack(st, st->tsn_remote - 1);
			st->gmac_failures++;
			DW_LOGD("stream: GMAC non valido su un pacchetto CONTROL (chunk %u)", c.chunk_type);
			return DW_OK;
		}
		kp_accept(st, kp);
	}
	switch (c.chunk_type) {
	case DW_TAKION_CHUNK_DATA: {
		dw_takion_data d;
		if (dw_takion_parse_data(&c, &d) != DW_OK)
			return DW_OK;
		return on_data(st, &d);
	}
	case DW_TAKION_CHUNK_DATA_ACK: {
		uint32_t cum;
		if (dw_takion_parse_data_ack(&c, &cum) != DW_OK)
			return DW_OK;
		uint64_t now_us = dw_time_us();
		for (int i = 0; i < DW_STREAM_TX_SLOTS; i++)
			if (st->tx[i].used && !tsn_lt(cum, st->tx[i].tsn)) {
				st->tx[i].used = false;
				if (st->tx[i].tries == 1 && now_us >= st->tx[i].sent_us) {
					/* inviato una volta sola: la conferma è sua (niente ambiguità dei reinvii) */
					uint32_t rtt = (uint32_t)(now_us - st->tx[i].sent_us);
					st->rtt_last_us = rtt;
					if (!st->rtt_count || rtt < st->rtt_min_us)
						st->rtt_min_us = rtt;
					if (rtt > st->rtt_max_us)
						st->rtt_max_us = rtt;
					st->rtt_sum_us += rtt;
					st->rtt_count++;
					if (!st->rtt_win_n || rtt < st->rtt_win_min_us)
						st->rtt_win_min_us = rtt;
					if (rtt > st->rtt_win_max_us)
						st->rtt_win_max_us = rtt;
					st->rtt_win_n++;
				}
			}
		return DW_OK;
	}
	default:
		DW_LOGD("stream: chunk CONTROL %u ignorato", c.chunk_type);
		return DW_OK;
	}
}

static void on_av(dw_stream *st, uint8_t *p, size_t n)
{
	uint8_t type = p[0] & 0x0f;
	if (!st->keys || st->state != DW_STREAM_RUNNING) {
		st->av_before_keys++; /* prima di chiavi e STREAMINFO non si saprebbe decodificarlo */
		return;
	}
	size_t data_off = (type == DW_TAKION_PKT_VIDEO ? 0x15 : 0x14) + ((p[0] & 0x10) ? 3 : 0);
	if (n < data_off) {
		st->other_packets++;
		return;
	}
	uint64_t kp = dw_takion_kp_extend(st->kp_remote, dw_rd32(p + 0x0e));
	if (!kp_plausible(st, kp)) {
		st->stale_packets++; /* replay di un pacchetto vecchio o key_pos assurdo */
		return;
	}
	int need = type == DW_TAKION_PKT_VIDEO && st->av_skip ? st->av_skip(st->user, p, n) : DW_AV_FULL;
	if (need == DW_AV_DROP) {
		/* il ricevitore lo butterebbe (frame vecchio, unità doppia): niente GMAC né
		 * decifratura, nessun effetto oltre ai suoi conti locali; non è traffico
		 * verificato, quindi non entra in video_packets / video_bytes */
		st->dropped_units++;
		return;
	}
	uint64_t t0 = dw_time_us(); /* tempo: verifica e decifratura, poi il ricevitore */
	if (dw_takion_verify(&st->gk_remote, p, n, kp) != DW_OK) {
		st->gmac_failures++;
		return;
	}
	kp_accept(st, kp);
	if (need == DW_AV_VERIFY_ONLY)
		st->undecrypted_units++; /* unità dopo la consegna: conta per la console, i dati non servono */
	else if (dw_gk_crypt(&st->gk_remote, kp + 16, p + data_off, n - data_off) != DW_OK)
		return;
	uint64_t t1 = dw_time_us();
	st->us_crypto += t1 - t0;
	if (type == DW_TAKION_PKT_VIDEO) {
		if (st->video_packets++ == 0) {
			st->first_video_ms = dw_time_ms();
			DW_LOGI("stream: primo pacchetto video dopo %llu ms",
			        (unsigned long long)(st->first_video_ms - st->started_ms));
			dw_log_hexdump(DW_LOG_DEBUG, "stream: primo pacchetto video (intestazione + inizio dati)", p,
			               n < data_off + 16 ? n : data_off + 16);
		}
		st->video_bytes += n;
	} else {
		st->audio_packets++;
		st->audio_bytes += n;
	}
	if (st->on_av)
		st->on_av(st->user, p, n, data_off, kp);
	st->us_receiver += dw_time_us() - t1;
}

/* Messaggio di holepunch da 88 byte (richiesta 0x06000000 o risposta 0x07000000): sul
 * canale DATA fuori casa può arrivarne qualcuno in ritardo dopo il punch. */
static bool is_punch_message(const uint8_t *p, size_t n)
{
	if (n != 88)
		return false;
	uint32_t t = dw_rd32(p);
	return t == 0x06000000u || t == 0x07000000u;
}

static dw_err handle_packet(dw_stream *st, uint8_t *p, size_t n)
{
	if (is_punch_message(p, n)) {
		st->punch_late++;
		return DW_OK;
	}
	switch (p[0] & 0x0f) {
	case DW_TAKION_PKT_CONTROL:
		return on_control(st, p, n);
	case DW_TAKION_PKT_VIDEO:
	case DW_TAKION_PKT_AUDIO:
		on_av(st, p, n);
		return DW_OK;
	default:
		st->other_packets++;
		return DW_OK;
	}
}

/* ------------------------------------------------------------ ciclo */

static dw_err run_timers(dw_stream *st, uint64_t now)
{
	dw_err e;
	if (now >= st->next_retransmit_ms) {
		for (int i = 0; i < DW_STREAM_TX_SLOTS; i++) {
			dw_stream_tx *t = &st->tx[i];
			if (!t->used || now - t->sent_ms <= RETRANSMIT_AFTER_MS)
				continue;
			if (t->tries >= RETRANSMIT_MAX_TRIES) {
				DW_LOGW("stream: DATA con TSN 0x%08x mai confermato, abbandonato", (unsigned)t->tsn);
				t->used = false;
				continue;
			}
			t->tries++;
			t->sent_ms = now;
			st->data_retransmits++;
			DW_LOGV("stream: reinvio TSN 0x%08x (tentativo %d)", (unsigned)t->tsn, t->tries);
			if ((e = send_raw(st, t->data, t->len)) != DW_OK)
				return e;
		}
		st->next_retransmit_ms = now + RETRANSMIT_SCAN_MS;
	}
	if (st->keys && now >= st->next_congestion_ms) {
		if ((e = send_congestion(st)) != DW_OK)
			return e;
		st->next_congestion_ms = now + CONGESTION_MS;
	}
	if (st->state == DW_STREAM_RUNNING) {
		if (now >= st->next_heartbeat_ms) {
			static const uint8_t hb[] = {0x08, MSG_HEARTBEAT};
			e = dw_stream_send_message(st, CH_MAIN, hb, sizeof(hb));
			if (e != DW_OK && e != DW_ERR_BUFFER) /* send buffer pieno: si salta un battito */
				return e;
			st->next_heartbeat_ms = now + HEARTBEAT_MS;
		}
		if (st->corrupt_pending && now >= st->next_corrupt_ms && (e = flush_corrupt(st)) != DW_OK)
			return e;
		/* stato del pad: subito dopo un cambiamento (almeno 8 ms tra due invii),
		 * comunque ogni 200 ms */
		if (now >= st->next_feedback_ms ||
		    (st->ctrl_dirty && now - st->last_state_ms >= FEEDBACK_MIN_INTERVAL_MS)) {
			if ((e = send_feedback_state(st)) != DW_OK)
				return e;
			st->next_feedback_ms = now + FEEDBACK_MS;
		}
		/* ripetizioni dell'ultimo pacchetto di storico (un rilascio perso
		 * lascerebbe il tasto premuto) */
		if (st->hist_tail_n > 0) {
			if ((e = send_history_tail(st, now)) != DW_OK)
				return e;
		}
	}
	if (st->sess && now >= st->next_ctrl_ms) {
		/* canale ctrl: risposta agli heartbeat 0xFE della console */
		if ((e = dw_session_pump(st->sess, 0, false)) != DW_OK) {
			DW_LOGE("stream: canale ctrl perso");
			return e;
		}
		st->next_ctrl_ms = dw_time_ms() + CTRL_PUMP_MS;
	}
	return DW_OK;
}

/* ------------------------------------------------------------ microfono */

void dw_stream_mic_enable(dw_stream *st, bool on)
{
	dw_flag_set(&st->mic.want, on ? 1 : 0);
}

bool dw_stream_mic_push(dw_stream *st, const uint8_t *opus, size_t len)
{
	return dw_mic_queue_push(&st->mic.q, opus, len);
}

dw_mic_state dw_stream_mic_state(const dw_stream *st)
{
	if (st->mic.failed)
		return DW_MIC_FAILED;
	if (st->mic.active)
		return DW_MIC_ACTIVE;
	return dw_flag_get(&st->mic.want) ? DW_MIC_WAITING : DW_MIC_OFF;
}

/* MIC_CONNECT o MIC_TOGGLE sul canale ctrl (stesso thread che lo serve). Un invio fallito
 * ferma il microfono per la sessione, mai la partita: se il canale è davvero perso se ne
 * accorge il pump del ctrl. Senza canale ctrl (solo nelle prove) i messaggi si saltano. */
static bool mic_ctrl(dw_stream *st, uint16_t type, bool active)
{
	if (st->sess) {
		dw_err e = type == DW_CTRL_MIC_CONNECT ? dw_session_send_mic_connect(st->sess)
		                                       : dw_session_send_mic_toggle(st->sess, active, st->mic.active_byte);
		if (e != DW_OK) {
			DW_LOGW("microfono: %s non partito (%s): microfono fermo per questa partita", dw_ctrl_type_name(type),
			        dw_err_str(e));
			st->mic.failed = true;
			st->mic.active = false;
			return false;
		}
	}
	if (type == DW_CTRL_MIC_TOGGLE)
		st->mic.toggles++;
	return true;
}

static void mic_send_frame(dw_stream *st, const uint8_t frame[DW_MIC_UNIT], dw_err *err)
{
	uint8_t p[DW_MIC_PKT_SIZE];
	uint64_t t0 = dw_time_us();
	uint64_t k = st->kp_local; /* si riserva e si firma subito, nello stesso thread */
	st->kp_local += dw_takion_kp_advance(DW_MIC_UNITS * DW_MIC_UNIT + 16);
	if (dw_mic_build_packet(&st->mic.tx, &st->gk_local, k, frame, p) == 0) {
		DW_LOGW("microfono: pacchetto non firmato: microfono fermo per questa partita");
		st->mic.failed = true;
		return;
	}
	dw_err e = send_raw(st, p, sizeof(p)); /* errore solo dopo secondi di invii falliti: lo stream è perso */
	st->mic.us_send += dw_time_us() - t0;
	if (st->mic.packets++ == 0) {
		st->mic.first_ms = dw_time_ms();
		DW_LOGI("microfono: primo pacchetto alla console dopo %llu ms di stream",
		        (unsigned long long)(st->mic.first_ms - st->started_ms));
	}
	if (e != DW_OK && *err == DW_OK)
		*err = e;
}

/* Stato verso la PS5 e frame della coda. Ordine all'accensione: MIC_CONNECT (solo la
 * prima volta), MIC_TOGGLE "attivo", poi i pacchetti; allo spegnimento i frame rimasti,
 * poi MIC_TOGGLE "muto". Si accende solo dopo il primo audio della partita (come
 * chiaki-ng). Da spento i frame arrivati si scartano: dalla Vita non parte niente. */
static dw_err mic_service(dw_stream *st)
{
	if (st->state != DW_STREAM_RUNNING || !st->keys)
		return DW_OK;
	if (st->mic.startup_mutes && !st->mic.startup_done && !st->mic.failed) {
		st->mic.startup_done = true;
		if (mic_ctrl(st, DW_CTRL_MIC_TOGGLE, false) && mic_ctrl(st, DW_CTRL_MIC_TOGGLE, false))
			DW_LOGI("microfono: due MIC_TOGGLE \"muto\" iniziali (prova, come chiaki-ng)");
	}
	bool want = dw_flag_get(&st->mic.want) != 0 && !st->mic.failed;
	if (want && !st->mic.active && st->audio_packets > 0) {
		if (!st->mic.connected) {
			if (!mic_ctrl(st, DW_CTRL_MIC_CONNECT, true))
				return DW_OK;
			st->mic.connected = true;
			DW_LOGI("microfono: MIC_CONNECT inviato");
		}
		if (!mic_ctrl(st, DW_CTRL_MIC_TOGGLE, true))
			return DW_OK;
		st->mic.active = true;
		DW_LOGI("microfono: attivo (MIC_TOGGLE, terzo byte %u)", st->mic.active_byte ? 1u : 0u);
	}
	dw_err err = DW_OK;
	if (st->mic.active) {
		/* thread dello stream rimasto fermo: la voce vecchia non serve più */
		st->mic.late += dw_mic_queue_trim(&st->mic.q, DW_MIC_BACKLOG_MAX);
		uint8_t f[DW_MIC_UNIT];
		while (!st->mic.failed && dw_mic_queue_pop(&st->mic.q, f))
			mic_send_frame(st, f, &err);
		if (!want && !st->mic.failed) {
			if (mic_ctrl(st, DW_CTRL_MIC_TOGGLE, false))
				DW_LOGI("microfono: muto (MIC_TOGGLE, terzo byte %u)", st->mic.active_byte ? 0u : 1u);
			st->mic.active = false;
		}
	} else {
		st->mic.muted += dw_mic_queue_trim(&st->mic.q, 0);
	}
	return err;
}

static bool from_console(const dw_stream *st, const struct sockaddr_in *from)
{
	return from->sin_addr.s_addr == st->addr.sin_addr.s_addr && from->sin_port == st->addr.sin_port;
}

dw_err dw_stream_poll(dw_stream *st, int timeout_ms)
{
	if (!dw_sock_valid(st->sock))
		return DW_ERR_NETWORK;
	uint64_t deadline = dw_time_ms() + (uint64_t)(timeout_ms > 0 ? timeout_ms : 0);
	while (true) {
		uint64_t now = dw_time_ms();
		dw_err e = run_timers(st, now);
		if (e != DW_OK)
			return e;
		if (st->state == DW_STREAM_CLOSED)
			return DW_ERR_NETWORK;
		if (now >= deadline)
			return DW_OK;
		/* microfono: solo nel tempo in cui il thread aspetterebbe la rete, mai nell'ultimo
		 * millisecondo prima di tornare al chiamante (che subito dopo legge i tasti) */
		if (deadline - now > 1 && (e = mic_service(st)) != DW_OK)
			return e;
		/* attesa breve: i timer hanno una granularità di qualche ms */
		uint64_t wait = deadline - now;
		if (wait > 5)
			wait = 5;
		struct sockaddr_in from;
		uint64_t t_call = dw_time_us();
		int n = dw_sock_recvfrom_timeout(st->sock, st->rbuf, sizeof(st->rbuf), &from, (int)wait);
		if (n < 0)
			return DW_ERR_NETWORK;
		if (n == 0) {
			st->rx_run_bytes = st->rx_run_pkts = 0; /* niente in coda */
			/* solo col socket vuoto: dopo una pausa di chi chiama (menu in gioco) prima si legge quello che è arrivato.
			 * dw_time_us si ferma durante lo standby, quindi il risveglio non conta come silenzio */
			if (st->state == DW_STREAM_RUNNING && st->rx_last_us && dw_time_us() - st->rx_last_us > DW_STREAM_SILENZIO_US) {
				DW_LOGW("stream: niente dalla console da %u s, collegamento perso",
				        (unsigned)((dw_time_us() - st->rx_last_us) / 1000000u));
				return DW_ERR_TIMEOUT;
			}
			continue;
		}
		if (!from_console(st, &from))
			continue;
		uint64_t t_rx = dw_time_us();
		/* coda nel socket (stima, vedi stream.h): solo contatori */
		if (t_rx - t_call < DW_STREAM_RX_QUEUED_US) {
			st->rx_queued++;
			st->rx_run_bytes += (uint32_t)n;
			st->rx_run_pkts++;
		} else {
			st->rx_run_bytes = (uint32_t)n; /* aspettato: la serie riparte da qui */
			st->rx_run_pkts = 1;
		}
		if (st->rx_run_bytes > st->rx_run_max) {
			st->rx_run_max = st->rx_run_bytes;
			st->rx_run_max_pkts = st->rx_run_pkts;
		}
		if (st->rx_run_bytes > st->rx_run_win_max)
			st->rx_run_win_max = st->rx_run_bytes;
		if (st->rx_last_us) {
			uint64_t gap = t_rx - st->rx_last_us;
			st->rx_gaps_30ms += gap >= 30000;
			st->rx_gaps_50ms += gap >= 50000;
			st->rx_gaps_100ms += gap >= 100000;
			if (gap > st->rx_gap_max_us)
				st->rx_gap_max_us = gap > 0xFFFFFFFFu ? 0xFFFFFFFFu : (uint32_t)gap;
		}
		st->rx_last_us = t_rx;
		if ((uint32_t)n > st->rx_max_len)
			st->rx_max_len = (uint32_t)n;
		if ((e = handle_packet(st, st->rbuf, (size_t)n)) != DW_OK)
			return e;
	}
}

/* ------------------------------------------------------------ avvio e chiusura */

static dw_err wait_ctrl_chunk(dw_stream *st, uint8_t chunk, const uint8_t *resend, size_t resend_len,
                              dw_takion_ctrl *out)
{
	for (int attempt = 0; attempt < HANDSHAKE_TRIES; attempt++) {
		dw_err e = send_raw(st, resend, resend_len);
		if (e != DW_OK)
			return e;
		uint64_t deadline = dw_time_ms() + HANDSHAKE_TIMEOUT_MS;
		while (true) {
			uint64_t now = dw_time_ms();
			if (now >= deadline)
				break;
			int wait = (int)(deadline - now);
			if (st->cancel && wait > 100)
				wait = 100; /* fuori casa: l'annullamento vale entro 100 ms */
			struct sockaddr_in from;
			int n = dw_sock_recvfrom_timeout(st->sock, st->rbuf, sizeof(st->rbuf), &from, wait);
			if (n < 0)
				return DW_ERR_NETWORK;
			if (n == 0 && st->cancel && st->cancel(st->cancel_user))
				return DW_ERR_CANCELLED;
			if (n == 0 || !from_console(st, &from))
				continue;
			if (dw_takion_parse_ctrl(st->rbuf, (size_t)n, out) == DW_OK && out->tag == st->tag_local &&
			    out->chunk_type == chunk)
				return DW_OK;
		}
		DW_LOGW("stream: nessuna risposta al passo %u dell'handshake, riprovo", chunk);
	}
	return DW_ERR_TIMEOUT;
}

/* ext_sock valido = socket del chiamante (fuori casa) verso peer; altrimenti un socket
 * nuovo verso sess->host:9296 (in casa). */
static dw_err stream_start(dw_stream *st, dw_session *sess, const dw_stream_config *cfg, dw_stream_av_cb on_av_cb,
                           void *user, int timeout_ms, dw_socket ext_sock, const struct sockaddr_in *peer)
{
	st->sess = sess;
	st->cfg = *cfg;
	dw_controller_idle(&st->ctrl);
	dw_fb_history_init(&st->hist);
	st->hist_tail_n = 0;
	st->on_av = on_av_cb;
	st->user = user;
	st->started_ms = dw_time_ms();
	if (dw_sock_valid(ext_sock)) {
		st->sock = ext_sock;
		st->sock_owned = false;
		st->addr = *peer;
	} else {
		if (dw_addr_ipv4(sess->host, DW_TAKION_PORT, &st->addr) != DW_OK)
			return DW_ERR_INVALID;
		st->sock = dw_udp_open();
		st->sock_owned = true;
		if (!dw_sock_valid(st->sock) || dw_sock_bind_any(st->sock, 0) != DW_OK) {
			dw_stream_stop(st);
			return DW_ERR_NETWORK;
		}
	}
	/* il video arriva a raffiche: il buffer di ricezione più grande che il sistema
	 * accetta (sulla Vita 1 MB viene rifiutato con ENOBUFS), riletto e scritto nel
	 * registro; uguale in casa e via PSN (anche sul socket del holepunch) */
	st->rcvbuf_default = dw_sock_get_rcvbuf(st->sock);
	st->rcvbuf_set = st->rcvbuf_default;
	if (cfg->rcvbuf >= 0) {
		int refused = 0, err = 0;
		int want = cfg->rcvbuf > 0 ? cfg->rcvbuf : DW_STREAM_RCVBUF_WANT;
		int got = dw_sock_set_rcvbuf_best(st->sock, want, &refused, &err);
		if (got > 0)
			st->rcvbuf_set = got;
		if (refused)
			DW_LOGI("stream: buffer di ricezione %d KB (chiesti %d KB, di serie %d KB; rifiutati da %d byte in su, "
			        "errore %d)",
			        st->rcvbuf_set / 1024, want / 1024, st->rcvbuf_default / 1024, refused, err);
		else
			DW_LOGI("stream: buffer di ricezione %d KB (chiesti %d KB, di serie %d KB)", st->rcvbuf_set / 1024,
			        want / 1024, st->rcvbuf_default / 1024);
	} else {
		DW_LOGI("stream: buffer di ricezione di serie, %d KB (prova)", st->rcvbuf_default / 1024);
	}

	if (dw_random_bytes(&st->tag_local, sizeof(st->tag_local)) != DW_OK ||
	    dw_random_bytes(st->hk, sizeof(st->hk)) != DW_OK || dw_ecdh_init(&st->ecdh) != DW_OK) {
		dw_stream_stop(st);
		return DW_ERR_CRYPTO;
	}
	st->ecdh_ready = true;
	if (st->tag_local == 0)
		st->tag_local = 1;
	st->tsn_local = st->tag_local;

	/* 1. handshake */
	uint8_t pkt[64];
	dw_takion_ctrl c;
	size_t pl = dw_takion_build_init(pkt, st->tag_local, DW_TAKION_A_RWND);
	dw_err e = wait_ctrl_chunk(st, DW_TAKION_CHUNK_INIT_ACK, pkt, pl, &c);
	uint32_t arwnd = 0, tsn_c = 0;
	uint8_t cookie[DW_TAKION_COOKIE_SIZE];
	if (e == DW_OK && dw_takion_parse_init_ack(&c, &st->tag_remote, &arwnd, &tsn_c, cookie) != DW_OK)
		e = DW_ERR_PARSE;
	if (e != DW_OK) {
		DW_LOGE("stream: handshake Takion fallito (INIT_ACK: %s)", dw_err_str(e));
		dw_stream_stop(st);
		return e;
	}
	/* il primo TSN della console coincide col suo tag (chiaki-ng ignora quello dell'INIT_ACK) */
	st->tsn_remote = st->tag_remote;
	DW_LOGD("stream: INIT_ACK: tag console 0x%08x, TSN 0x%08x, a_rwnd 0x%x", (unsigned)st->tag_remote,
	        (unsigned)tsn_c, (unsigned)arwnd);
	pl = dw_takion_build_cookie(pkt, st->tag_remote, cookie);
	if ((e = wait_ctrl_chunk(st, DW_TAKION_CHUNK_COOKIE_ACK, pkt, pl, &c)) != DW_OK) {
		DW_LOGE("stream: handshake Takion fallito (COOKIE_ACK: %s)", dw_err_str(e));
		dw_stream_stop(st);
		return e;
	}
	DW_LOGI("stream: handshake Takion completato in %llu ms", (unsigned long long)(dw_time_ms() - st->started_ms));

	/* 2. BIG */
	uint8_t pub[DW_ECDH_PUB_SIZE], sig[32];
	int jl = dw_stream_launch_spec(st->boot.json, sizeof(st->boot.json), cfg, st->hk);
	int ll = jl > 0 ? dw_stream_launch_spec_encode(&sess->crypt, st->boot.json, (size_t)jl, st->boot.ls,
	                                               sizeof(st->boot.ls))
	                : -1;
	size_t bl = 0;
	if (ll > 0 && dw_ecdh_pub(&st->ecdh, pub) == DW_OK && dw_ecdh_sign(st->hk, pub, sizeof(pub), sig) == DW_OK)
		bl = dw_stream_build_big(st->boot.big, sizeof(st->boot.big), sess->session_id, st->boot.ls, pub, sig);
	if (bl == 0) {
		mbedtls_platform_zeroize(&st->boot, sizeof(st->boot));
		DW_LOGE("stream: impossibile costruire il BIG");
		dw_stream_stop(st);
		return DW_ERR_BUFFER;
	}
	st->state = DW_STREAM_EXPECT_BANG;
	st->next_retransmit_ms = dw_time_ms() + RETRANSMIT_SCAN_MS;
	int pieces = 0;
	e = send_fragmented(st, CH_MAIN, st->boot.big, bl, &pieces);
	mbedtls_platform_zeroize(&st->boot, sizeof(st->boot)); /* la launch spec contiene la handshake key */
	if (e != DW_OK) {
		dw_stream_stop(st);
		return e;
	}
	DW_LOGD("stream: BIG di %zu byte (launch spec %d caratteri, MTU %d) in %d datagrammi", bl, jl, cfg->mtu, pieces);

	/* 3. attesa di BANG e STREAMINFO */
	uint64_t deadline = dw_time_ms() + (uint64_t)timeout_ms;
	while (st->state != DW_STREAM_RUNNING) {
		uint64_t now = dw_time_ms();
		if (now >= deadline) {
			DW_LOGE("stream: %s non ricevuto entro %d ms",
			        st->state == DW_STREAM_EXPECT_BANG ? "BANG" : "STREAMINFO", timeout_ms);
			dw_stream_stop(st);
			return DW_ERR_TIMEOUT;
		}
		e = dw_stream_poll(st, (int)(deadline - now < 50 ? deadline - now : 50));
		if (e == DW_OK && st->cancel && st->cancel(st->cancel_user))
			e = DW_ERR_CANCELLED;
		if (e != DW_OK) {
			dw_stream_stop(st);
			return e;
		}
	}
	st->cancel = NULL; /* solo per l'avvio */
	st->cancel_user = NULL;
	return DW_OK;
}

dw_err dw_stream_start(dw_stream *st, dw_session *sess, const dw_stream_config *cfg, dw_stream_av_cb on_av_cb,
                       void *user, int timeout_ms)
{
	memset(st, 0, sizeof(*st));
	st->sock = DW_INVALID_SOCKET;
	if (!sess || !cfg || !sess->have_session_id || !dw_sock_valid(sess->sock))
		return DW_ERR_INVALID;
	return stream_start(st, sess, cfg, on_av_cb, user, timeout_ms, DW_INVALID_SOCKET, NULL);
}

dw_err dw_stream_start_on(dw_stream *st, dw_session *sess, const dw_stream_config *cfg, dw_stream_av_cb on_av_cb,
                          void *user, int timeout_ms, dw_socket sock, const struct sockaddr_in *peer,
                          bool (*cancel)(void *user), void *cancel_user)
{
	memset(st, 0, sizeof(*st));
	st->sock = DW_INVALID_SOCKET;
	st->cancel = cancel;
	st->cancel_user = cancel_user;
	if (!sess || !cfg || !sess->have_session_id || !dw_sock_valid(sock) || !peer)
		return DW_ERR_INVALID;
	/* canale ctrl aperto: su RUDP (fuori casa) o su TCP */
	if (sess->rudp ? sess->link != DW_SESSION_OPEN : !dw_sock_valid(sess->sock))
		return DW_ERR_INVALID;
	return stream_start(st, sess, cfg, on_av_cb, user, timeout_ms, sock, peer);
}

void dw_stream_stop(dw_stream *st)
{
	if (dw_sock_valid(st->sock) && st->tag_remote != 0 && st->state != DW_STREAM_CLOSED) {
		static const uint8_t disc[] = {0x08, MSG_DISCONNECT, 0x52, 0x16, 0x0a, 0x14, 'C', 'l', 'i', 'e', 'n', 't',
		                               ' ', 'D', 'i', 's', 'c', 'o', 'n', 'n', 'e', 'c', 't', 'i', 'n', 'g'};
		uint32_t tsn = st->tsn_local;
		st->sess = NULL; /* il canale ctrl lo gestisce e lo chiude il chiamante */
		/* in chiusura niente più microfono (non esiste un messaggio di commiato: si smette) */
		dw_flag_set(&st->mic.want, 0);
		st->mic.active = false;
		/* in chiusura i reinvii in sospeso non servono più: posto garantito al DISCONNECT */
		for (int i = 0; i < DW_STREAM_TX_SLOTS; i++)
			st->tx[i].used = false;
		st->corrupt_pending = false;
		if (dw_stream_send_message(st, CH_MAIN, disc, sizeof(disc)) == DW_OK) {
			/* attesa dell'ACK (il reinvio a 200 ms lo fanno i timer) */
			uint64_t until = dw_time_ms() + DISCONNECT_WAIT_MS;
			bool acked = false;
			while (!acked && dw_time_ms() < until) {
				if (dw_stream_poll(st, 20) != DW_OK)
					break;
				acked = true;
				for (int i = 0; i < DW_STREAM_TX_SLOTS; i++)
					if (st->tx[i].used && st->tx[i].tsn == tsn)
						acked = false;
			}
			DW_LOGI("stream: DISCONNECT inviato%s", acked ? " e confermato" : " (nessuna conferma)");
		}
	}
	st->state = DW_STREAM_CLOSED;
	if (st->sock_owned)
		dw_sock_close(st->sock); /* il socket DATA del holepunch resta al chiamante */
	st->sock_owned = false;
	st->sock = DW_INVALID_SOCKET;
	dw_gk_free(&st->gk_local); /* senza effetto se non inizializzati */
	dw_gk_free(&st->gk_remote);
	st->keys = false;
	if (st->ecdh_ready) {
		dw_ecdh_free(&st->ecdh);
		st->ecdh_ready = false;
	}
	mbedtls_platform_zeroize(st->hk, sizeof(st->hk));
}
