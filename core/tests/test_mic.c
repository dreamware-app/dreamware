/* SPDX-License-Identifier: AGPL-3.0-or-later
 * Microfono verso la PS5 (dw/mic.h): pacchetto, coda, payload ctrl e invio dallo stream. */
#include "dw/audio.h"
#include "dw/gkcrypt.h"
#include "dw/mic.h"
#include "dw/net.h"
#include "dw/stream.h"
#include "dw/takion.h"
#include "dwtest.h"
#include "vectors_chiaki.h"

static void make_frame(uint8_t f[DW_MIC_UNIT], uint8_t tag)
{
	for (int i = 0; i < DW_MIC_UNIT; i++)
		f[i] = (uint8_t)(tag * 7 + i);
}

/* decifra una copia dei dati del pacchetto (come farebbe la PS5) */
static void decrypt_units(dw_gkcrypt *mirror, const uint8_t *pkt, uint64_t kp, uint8_t out[DW_MIC_PKT_SIZE])
{
	memcpy(out, pkt, DW_MIC_PKT_SIZE);
	dw_gk_crypt(mirror, kp + 16, out + DW_MIC_HDR, DW_MIC_UNITS * DW_MIC_UNIT);
}

typedef struct {
	int n;
	uint16_t idx[16];
	uint8_t data[16][DW_MIC_UNIT];
	bool lost[16], fec[16];
} rx_frames;

static void on_rx_frame(void *user, const uint8_t *opus, size_t len, uint16_t frame_index, bool from_fec)
{
	rx_frames *r = (rx_frames *)user;
	if (r->n >= 16)
		return;
	r->idx[r->n] = frame_index;
	r->lost[r->n] = opus == NULL;
	r->fec[r->n] = from_fec;
	if (opus && len == DW_MIC_UNIT)
		memcpy(r->data[r->n], opus, DW_MIC_UNIT);
	r->n++;
}

TEST(test_mic_packet)
{
	/* avanzamento del key_pos: (120 + 16) + 136 % 16 = 144 */
	CHECK(DW_MIC_PKT_SIZE == 140);
	CHECK(dw_takion_kp_advance(DW_MIC_UNITS * DW_MIC_UNIT + 16) == 144 && DW_MIC_KP_ADVANCE == 144);

	dw_gkcrypt gk, mirror;
	CHECK(dw_gk_init(&gk, DW_GK_INDEX_LOCAL, ecdh_handshake_key, ecdh_secret) == DW_OK);
	CHECK(dw_gk_init(&mirror, DW_GK_INDEX_LOCAL, ecdh_handshake_key, ecdh_secret) == DW_OK);
	dw_mic_tx tx;
	dw_mic_tx_init(&tx);
	uint8_t f[4][DW_MIC_UNIT];
	for (int i = 0; i < 4; i++)
		make_frame(f[i], (uint8_t)(i + 1));

	/* quattro pacchetti di fila; il secondo passa la chiave GMAC 0 -> 1 (key_pos 45000) */
	uint64_t kp0 = 44900;
	static uint8_t p[4][DW_MIC_PKT_SIZE];
	uint64_t kp[4];
	for (int i = 0; i < 4; i++) {
		kp[i] = kp0 + (uint64_t)i * DW_MIC_KP_ADVANCE;
		CHECK(dw_mic_build_packet(&tx, &gk, kp[i], f[i], p[i]) == DW_MIC_PKT_SIZE);
	}
	CHECK((kp[0] - 1) / DW_GK_GMAC_REFRESH_KEY_POS == 0 && (kp[1] - 1) / DW_GK_GMAC_REFRESH_KEY_POS == 1);
	CHECK(tx.index == 4);

	/* byte fissi: 03, indici, 00 02 28 21, 05, key_pos, 00 00 */
	for (int i = 0; i < 4; i++) {
		CHECK(p[i][0] == 0x03);
		CHECK(dw_rd16(p[i] + 1) == (uint16_t)i && dw_rd16(p[i] + 3) == (uint16_t)(i + 1));
		CHECK(memcmp(p[i] + 5, "\x00\x02\x28\x21", 4) == 0 && p[i][9] == 0x05);
		CHECK(dw_rd32(p[i] + 14) == (uint32_t)kp[i]);
		CHECK(p[i][18] == 0x00 && p[i][19] == 0x00);
		/* GMAC accettato da chi riceve (contesto gemello, key_pos esteso) */
		CHECK(dw_takion_verify(&mirror, p[i], DW_MIC_PKT_SIZE, kp[i]) == DW_OK);
	}
	/* un byte cambiato: GMAC rifiutato (e il pacchetto ripristinato dopo la verifica) */
	p[2][30] ^= 0x01;
	CHECK(dw_takion_verify(&mirror, p[2], DW_MIC_PKT_SIZE, kp[2]) == DW_ERR_CRYPTO);
	p[2][30] ^= 0x01;
	CHECK(dw_takion_verify(&mirror, p[2], DW_MIC_PKT_SIZE, kp[2]) == DW_OK);
	/* key_pos sbagliato (scritto dentro e coperto dal GMAC): rifiutato */
	CHECK(dw_takion_verify(&mirror, p[2], DW_MIC_PKT_SIZE, kp[2] + 16) == DW_ERR_CRYPTO);

	/* ordine delle unità: nuovo, due passi prima, precedente; all'inizio copie del primo */
	static const int expect[4][3] = {{0, 0, 0}, {1, 0, 0}, {2, 0, 1}, {3, 1, 2}};
	uint8_t d[DW_MIC_PKT_SIZE];
	for (int i = 0; i < 4; i++) {
		decrypt_units(&mirror, p[i], kp[i], d);
		/* cifrati davvero: in chiaro il frame nuovo non compare */
		CHECK(memcmp(p[i] + DW_MIC_HDR, f[i], DW_MIC_UNIT) != 0);
		for (int u = 0; u < 3; u++)
			CHECK(memcmp(d + DW_MIC_HDR + u * DW_MIC_UNIT, f[expect[i][u]], DW_MIC_UNIT) == 0);
	}

	/* Il nostro ricevitore (stessa regola delle copie dell'audio della PS5) legge i
	 * pacchetti decifrati: frame 0..3 in ordine, e col pacchetto 2 perso il frame 2 arriva
	 * dalla copia del pacchetto 3. */
	for (int lose = 0; lose < 2; lose++) {
		dw_audio au;
		rx_frames rx;
		memset(&rx, 0, sizeof(rx));
		dw_audio_init(&au, on_rx_frame, &rx);
		for (int i = 0; i < 4; i++) {
			if (lose && i == 2)
				continue;
			decrypt_units(&mirror, p[i], kp[i], d);
			dw_audio_packet(&au, d, DW_MIC_PKT_SIZE, DW_MIC_HDR);
		}
		CHECK(rx.n == 4);
		for (int i = 0; i < rx.n && i < 4; i++) {
			CHECK(rx.idx[i] == (uint16_t)(i + 1) && !rx.lost[i]);
			CHECK(memcmp(rx.data[i], f[i], DW_MIC_UNIT) == 0);
		}
		CHECK(rx.n == 4 && rx.fec[2] == (lose == 1) && au.packets_bad == 0);
	}

	/* indice a 16 bit: da 65535 torna a 0, il frame è sempre indice + 1 */
	tx.index = 65535;
	CHECK(dw_mic_build_packet(&tx, &gk, 60000, f[0], p[0]) == DW_MIC_PKT_SIZE);
	CHECK(dw_rd16(p[0] + 1) == 65535 && dw_rd16(p[0] + 3) == 0 && tx.index == 0);

	/* Firma fuori ordine: dw_gk_gmac per un key_pos di una chiave già passata usa una
	 * chiave temporanea, quindi il GMAC resta giusto. Il contesto però non ha lock: la
	 * regola "un solo thread firma" resta (dw_stream). */
	dw_gkcrypt g2;
	CHECK(dw_gk_init(&g2, DW_GK_INDEX_LOCAL, ecdh_handshake_key, ecdh_secret) == DW_OK);
	dw_mic_tx t2;
	dw_mic_tx_init(&t2);
	uint8_t q1[DW_MIC_PKT_SIZE], q0[DW_MIC_PKT_SIZE];
	CHECK(dw_mic_build_packet(&t2, &g2, 45044, f[1], q1) == DW_MIC_PKT_SIZE);
	CHECK(dw_mic_build_packet(&t2, &g2, 44900, f[0], q0) == DW_MIC_PKT_SIZE);
	CHECK(dw_takion_verify(&mirror, q1, DW_MIC_PKT_SIZE, 45044) == DW_OK);
	CHECK(dw_takion_verify(&mirror, q0, DW_MIC_PKT_SIZE, 44900) == DW_OK);
	dw_gk_free(&g2);
	dw_gk_free(&gk);
	dw_gk_free(&mirror);
}

TEST(test_mic_queue)
{
	static dw_mic_queue q;
	dw_mic_queue_init(&q);
	uint8_t f[DW_MIC_UNIT], o[DW_MIC_UNIT];
	/* solo frame di 40 byte esatti */
	make_frame(f, 1);
	CHECK(!dw_mic_queue_push(&q, f, 39) && !dw_mic_queue_push(&q, f, 41) && !dw_mic_queue_push(&q, NULL, 40));
	CHECK(q.bad_size == 3 && dw_mic_queue_count(&q) == 0 && !dw_mic_queue_pop(&q, o));
	/* piena a 8: il nono si scarta */
	for (int i = 0; i < DW_MIC_QUEUE_SLOTS; i++) {
		make_frame(f, (uint8_t)(10 + i));
		CHECK(dw_mic_queue_push(&q, f, DW_MIC_UNIT));
	}
	CHECK(!dw_mic_queue_push(&q, f, DW_MIC_UNIT) && q.full == 1 && q.pushed == DW_MIC_QUEUE_SLOTS);
	CHECK(dw_mic_queue_count(&q) == DW_MIC_QUEUE_SLOTS);
	/* si tengono gli ultimi 4, in ordine */
	CHECK(dw_mic_queue_trim(&q, 4) == 4 && dw_mic_queue_count(&q) == 4);
	CHECK(dw_mic_queue_trim(&q, 4) == 0);
	for (int i = 4; i < DW_MIC_QUEUE_SLOTS; i++) {
		make_frame(f, (uint8_t)(10 + i));
		CHECK(dw_mic_queue_pop(&q, o) && memcmp(o, f, DW_MIC_UNIT) == 0);
	}
	CHECK(!dw_mic_queue_pop(&q, o));
	/* contatori a cavallo di 2^32 */
	q.head = q.tail = 0xFFFFFFFEu;
	for (int i = 0; i < 5; i++) {
		make_frame(f, (uint8_t)(40 + i));
		CHECK(dw_mic_queue_push(&q, f, DW_MIC_UNIT));
	}
	CHECK(dw_mic_queue_count(&q) == 5);
	for (int i = 0; i < 5; i++) {
		make_frame(f, (uint8_t)(40 + i));
		CHECK(dw_mic_queue_pop(&q, o) && memcmp(o, f, DW_MIC_UNIT) == 0);
	}
	CHECK(dw_mic_queue_count(&q) == 0 && dw_mic_queue_trim(&q, 0) == 0);
}

TEST(test_mic_ctrl_payloads)
{
	uint8_t p[4];
	CHECK(memcmp(dw_mic_connect_payload, "\x00\x00", 2) == 0);
	/* di serie come chiaki-ng: 0 = attivo, 1 = muto */
	dw_mic_toggle_payload(true, 0, p);
	CHECK(memcmp(p, "\x00\x01\x00\x59", 4) == 0);
	dw_mic_toggle_payload(false, 0, p);
	CHECK(memcmp(p, "\x00\x01\x01\x59", 4) == 0);
	/* scambiato per la prova */
	dw_mic_toggle_payload(true, 1, p);
	CHECK(memcmp(p, "\x00\x01\x01\x59", 4) == 0);
	dw_mic_toggle_payload(false, 1, p);
	CHECK(memcmp(p, "\x00\x01\x00\x59", 4) == 0);
	dw_mic_toggle_payload(true, 7, p); /* qualunque valore non zero vale 1 */
	CHECK(p[2] == 1);
	CHECK_STR(dw_mic_state_name(DW_MIC_ACTIVE), "attivo");
}

/* ---- Stream finto in RUNNING verso una "console" in loopback: cosa parte davvero. */
typedef struct {
	uint16_t index;
	uint64_t kp;
	bool gmac_ok;
	uint8_t unit0[DW_MIC_UNIT];
} mic_rx;

static int mic_collect(dw_socket c, dw_gkcrypt *mirror, uint64_t *kp_last, mic_rx *out, int max)
{
	int n = 0, r;
	uint8_t b[1600], d[DW_MIC_PKT_SIZE];
	struct sockaddr_in from;
	while ((r = dw_sock_recvfrom_timeout(c, b, sizeof(b), &from, 20)) > 0) {
		if ((b[0] & 0x0f) != DW_TAKION_PKT_AUDIO || r != DW_MIC_PKT_SIZE || n >= max)
			continue;
		mic_rx *m = &out[n++];
		m->index = dw_rd16(b + 1);
		m->kp = dw_takion_kp_extend(*kp_last, dw_rd32(b + 14));
		if (m->kp > *kp_last)
			*kp_last = m->kp;
		m->gmac_ok = dw_takion_verify(mirror, b, (size_t)r, m->kp) == DW_OK;
		decrypt_units(mirror, b, m->kp, d);
		memcpy(m->unit0, d + DW_MIC_HDR, DW_MIC_UNIT);
	}
	return n;
}

static void mic_poll(dw_stream *st, unsigned ms)
{
	uint64_t t0 = dw_time_ms();
	while (dw_time_ms() - t0 < ms)
		dw_stream_poll(st, 5);
}

TEST(test_stream_mic_loopback)
{
	CHECK(dw_net_init() == DW_OK);
	dw_socket con = dw_udp_open();
	CHECK(dw_sock_valid(con) && dw_sock_bind_any(con, 0) == DW_OK);
	static dw_stream st;
	memset(&st, 0, sizeof(st));
	st.sock = dw_udp_open();
	CHECK(dw_sock_valid(st.sock) && dw_sock_bind_any(st.sock, 0) == DW_OK);
	CHECK(dw_addr_ipv4("127.0.0.1", dw_sock_local_port(con), &st.addr) == DW_OK);
	st.state = DW_STREAM_RUNNING;
	st.keys = true;
	CHECK(dw_gk_init(&st.gk_local, DW_GK_INDEX_LOCAL, ecdh_handshake_key, ecdh_secret) == DW_OK);
	CHECK(dw_gk_init(&st.gk_remote, DW_GK_INDEX_REMOTE, ecdh_handshake_key, ecdh_secret) == DW_OK);
	dw_controller_idle(&st.ctrl);
	dw_fb_history_init(&st.hist);
	uint64_t later = dw_time_ms() + 100000; /* niente altri pacchetti nel mezzo */
	st.next_feedback_ms = st.next_heartbeat_ms = st.next_congestion_ms = later;
	st.next_retransmit_ms = st.next_ctrl_ms = later;
	st.kp_local = 44800; /* i pacchetti passano il cambio della chiave GMAC (45000) */
	dw_gkcrypt mirror;
	CHECK(dw_gk_init(&mirror, DW_GK_INDEX_LOCAL, ecdh_handshake_key, ecdh_secret) == DW_OK);
	uint64_t kp_last = 0;
	static mic_rx rx[32];
	uint8_t f[DW_MIC_UNIT];

	/* mai acceso: la PS5 non sa niente, i frame si scartano */
	CHECK(dw_stream_mic_state(&st) == DW_MIC_OFF);
	make_frame(f, 1);
	CHECK(dw_stream_mic_push(&st, f, DW_MIC_UNIT));
	mic_poll(&st, 15);
	CHECK(mic_collect(con, &mirror, &kp_last, rx, 32) == 0 && st.mic.muted == 1 && st.mic.toggles == 0);

	/* acceso ma senza audio della partita: si aspetta (come chiaki-ng) */
	dw_stream_mic_enable(&st, true);
	CHECK(dw_stream_mic_state(&st) == DW_MIC_WAITING);
	CHECK(dw_stream_mic_push(&st, f, DW_MIC_UNIT));
	mic_poll(&st, 15);
	CHECK(mic_collect(con, &mirror, &kp_last, rx, 32) == 0 && st.mic.muted == 2 && !st.mic.connected);

	/* primo audio: MIC_CONNECT, MIC_TOGGLE attivo, poi i pacchetti */
	st.audio_packets = 1;
	mic_poll(&st, 15);
	CHECK(st.mic.connected && st.mic.active && st.mic.toggles == 1 && dw_stream_mic_state(&st) == DW_MIC_ACTIVE);
	for (int i = 0; i < 3; i++) {
		make_frame(f, (uint8_t)(20 + i));
		CHECK(dw_stream_mic_push(&st, f, DW_MIC_UNIT));
	}
	mic_poll(&st, 15);
	int n = mic_collect(con, &mirror, &kp_last, rx, 32);
	CHECK(n == 3 && st.mic.packets == 3);
	for (int i = 0; i < n; i++) {
		make_frame(f, (uint8_t)(20 + i));
		CHECK(rx[i].index == (uint16_t)i && rx[i].gmac_ok && memcmp(rx[i].unit0, f, DW_MIC_UNIT) == 0);
		CHECK(rx[i].kp == 44800 + (uint64_t)i * 144); /* nessun altro pacchetto in mezzo: +144 */
	}
	CHECK(n == 3 && rx[2].kp > 45000 && st.kp_local == 44800 + 3 * 144);

	/* thread dello stream fermo con 8 frame in coda: partono solo gli ultimi 4 */
	for (int i = 0; i < DW_MIC_QUEUE_SLOTS; i++) {
		make_frame(f, (uint8_t)(30 + i));
		CHECK(dw_stream_mic_push(&st, f, DW_MIC_UNIT));
	}
	CHECK(!dw_stream_mic_push(&st, f, DW_MIC_UNIT)); /* piena */
	mic_poll(&st, 15);
	n = mic_collect(con, &mirror, &kp_last, rx, 32);
	CHECK(n == DW_MIC_BACKLOG_MAX && st.mic.late == DW_MIC_QUEUE_SLOTS - DW_MIC_BACKLOG_MAX);
	for (int i = 0; i < n; i++) {
		make_frame(f, (uint8_t)(30 + DW_MIC_QUEUE_SLOTS - DW_MIC_BACKLOG_MAX + i));
		CHECK(rx[i].gmac_ok && rx[i].index == (uint16_t)(3 + i) && memcmp(rx[i].unit0, f, DW_MIC_UNIT) == 0);
	}

	/* muto: MIC_TOGGLE muto, da lì non parte niente */
	dw_stream_mic_enable(&st, false);
	mic_poll(&st, 15);
	CHECK(!st.mic.active && st.mic.toggles == 2 && dw_stream_mic_state(&st) == DW_MIC_OFF);
	uint32_t muted0 = st.mic.muted;
	make_frame(f, 50);
	CHECK(dw_stream_mic_push(&st, f, DW_MIC_UNIT));
	mic_poll(&st, 15);
	CHECK(mic_collect(con, &mirror, &kp_last, rx, 32) == 0 && st.mic.muted == muted0 + 1);

	/* di nuovo attivo: niente secondo MIC_CONNECT, la numerazione continua */
	dw_stream_mic_enable(&st, true);
	make_frame(f, 51);
	mic_poll(&st, 15);
	CHECK(dw_stream_mic_push(&st, f, DW_MIC_UNIT));
	mic_poll(&st, 15);
	n = mic_collect(con, &mirror, &kp_last, rx, 32);
	CHECK(n == 1 && rx[0].gmac_ok && rx[0].index == 7 && st.mic.toggles == 3 && st.mic.connected);

	/* opzioni di prova: i due "muto" iniziali si contano una volta sola */
	st.mic.startup_mutes = true;
	mic_poll(&st, 15);
	mic_poll(&st, 15);
	CHECK(st.mic.startup_done && st.mic.toggles == 5);

	/* canale ctrl chiuso: il MIC_TOGGLE "muto" non parte, il microfono resta guasto per la
	 * sessione (il client Vita lo legge e ferma la cattura); la partita continua, dalla Vita
	 * non parte più niente, nemmeno se lo si riaccende */
	static dw_session dead;
	memset(&dead, 0, sizeof(dead));
	dead.sock = DW_INVALID_SOCKET;
	st.sess = &dead;
	dw_stream_mic_enable(&st, false);
	CHECK(dw_stream_poll(&st, 15) == DW_OK);
	CHECK(st.mic.failed && !st.mic.active && st.mic.toggles == 5 && dw_stream_mic_state(&st) == DW_MIC_FAILED);
	dw_stream_mic_enable(&st, true);
	uint32_t packets0 = st.mic.packets, muted1 = st.mic.muted;
	make_frame(f, 60);
	CHECK(dw_stream_mic_push(&st, f, DW_MIC_UNIT));
	mic_poll(&st, 15);
	CHECK(dw_stream_mic_state(&st) == DW_MIC_FAILED && !st.mic.active && st.mic.packets == packets0);
	CHECK(st.mic.muted == muted1 + 1 && mic_collect(con, &mirror, &kp_last, rx, 32) == 0);
	st.sess = NULL;

	dw_sock_close(st.sock);
	dw_sock_close(con);
	dw_gk_free(&st.gk_local);
	dw_gk_free(&st.gk_remote);
	dw_gk_free(&mirror);
	dw_net_shutdown();
}
