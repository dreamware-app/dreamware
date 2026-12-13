/* SPDX-License-Identifier: AGPL-3.0-or-later */
#include "dw/audio.h"
#include "dwtest.h"

#define AU 8 /* byte per unità nei test */

typedef struct {
	int n;
	uint16_t frames[200];
	bool lost[200];
	bool fec[200];
	bool content_ok;
} audio_sink;

static void on_audio(void *user, const uint8_t *opus, size_t len, uint16_t frame, bool from_fec)
{
	audio_sink *s = (audio_sink *)user;
	if (s->n >= 200)
		return;
	s->frames[s->n] = frame;
	s->lost[s->n] = opus == NULL;
	s->fec[s->n] = from_fec;
	/* ogni unità contiene il proprio numero di frame: verifica che la copia giusta arrivi */
	if (opus && (len != AU || opus[0] != (uint8_t)(frame >> 8) || opus[1] != (uint8_t)frame))
		s->content_ok = false;
	s->n++;
}

/* pacchetto audio v12 come lo passa dw_stream: 1 sorgente + 2 copie dei frame precedenti */
static void send_audio_codec(dw_audio *a, uint16_t frame, uint8_t type, uint8_t codec)
{
	enum { SRC = 1, FEC = 2, TOTAL = SRC + FEC };
	uint8_t p[0x14 + TOTAL * AU];
	memset(p, 0, sizeof(p));
	p[0] = 0x03;
	p[3] = (uint8_t)(frame >> 8);
	p[4] = (uint8_t)frame;
	uint32_t d = (uint32_t)(TOTAL - 1) << 16 | (uint32_t)AU << 8 | FEC << 4 | SRC;
	p[5] = (uint8_t)(d >> 24);
	p[6] = (uint8_t)(d >> 16);
	p[7] = (uint8_t)(d >> 8);
	p[8] = (uint8_t)d;
	p[9] = codec;
	p[0x13] = type;
	for (int i = 0; i < TOTAL; i++) {
		uint16_t f = i < SRC ? (uint16_t)(frame + i) : (uint16_t)(frame - FEC + (i - SRC));
		p[0x14 + i * AU] = (uint8_t)(f >> 8);
		p[0x14 + i * AU + 1] = (uint8_t)f;
	}
	dw_audio_packet(a, p, sizeof(p), 0x14);
}

static void send_audio(dw_audio *a, uint16_t frame, uint8_t type)
{
	send_audio_codec(a, frame, type, DW_AUDIO_CODEC_OPUS);
}

TEST(test_audio_frames)
{
	static audio_sink s;
	memset(&s, 0, sizeof(s));
	s.content_ok = true;
	dw_audio a;
	dw_audio_init(&a, on_audio, &s);

	send_audio(&a, 1, 0x00); /* all'avvio le copie dei frame -1 e 0 si ignorano */
	for (uint16_t f = 2; f <= 4; f++)
		send_audio(&a, f, 0x00);
	/* perso il 5: lo recupera la copia nel 6 */
	send_audio(&a, 6, 0x00);
	send_audio(&a, 7, 0x00);
	/* persi 8 e 9: entrambi nelle copie del 10 */
	send_audio(&a, 10, 0x00);
	/* persi 11, 12, 13: il 14 ha le copie di 12 e 13, l'11 è perso davvero */
	send_audio(&a, 14, 0x00);
	/* riordino: arriva il 16 prima del 15 */
	send_audio(&a, 16, 0x00);
	send_audio(&a, 15, 0x00);
	/* pacchetto delle aptiche: ignorato */
	send_audio(&a, 17, DW_AUDIO_TYPE_HAPTICS);
	send_audio(&a, 17, 0x00);

	CHECK(s.content_ok);
	/* frame consegnati: 1..17 contigui, ciascuno una volta */
	bool contiguous = s.n == 17;
	for (int i = 0; i < s.n && contiguous; i++)
		contiguous = s.frames[i] == (uint16_t)(i + 1);
	CHECK(contiguous);
	CHECK(s.n >= 15 && s.fec[4] && s.fec[7] && s.fec[8] && s.fec[11] && s.fec[12] && s.fec[14]);
	CHECK(s.n >= 11 && s.lost[10] && !s.lost[9] && !s.lost[11]);
	CHECK(a.frames == 16 && a.frames_lost == 1 && a.frames_fec == 6 && a.packets_haptics == 1);

	/* buco grande: si riparte senza mascherare frame per frame */
	int before = s.n;
	send_audio(&a, 100, 0x00);
	CHECK(a.resyncs == 1 && s.n == before + 3); /* 98 e 99 dalle copie, poi 100 */
	CHECK(s.frames[before] == 98 && s.frames[before + 2] == 100);

	/* numerazione a 16 bit che si riavvolge */
	dw_audio_init(&a, on_audio, &s);
	s.n = 0;
	send_audio(&a, 0xfffe, 0x00);
	send_audio(&a, 0xffff, 0x00);
	send_audio(&a, 0x0001, 0x00); /* perso lo 0: lo recupera la copia */
	CHECK(s.n == 4 && s.frames[2] == 0 && s.fec[2] && s.frames[3] == 1);

	/* pacchetti malformati */
	uint8_t bad[0x14 + 8];
	memset(bad, 0, sizeof(bad));
	bad[0] = 0x03;
	bad[9] = 0x07; /* codec sconosciuto */
	uint32_t pb = a.packets_bad;
	dw_audio_packet(&a, bad, sizeof(bad), 0x14);
	dw_audio_packet(&a, bad, 10, 0x14);
	CHECK(a.packets_bad == pb + 2);

	dw_audio_header h;
	static const uint8_t ps5[14] = {0x02, 0x10, 0x00, 0x00, 0xbb, 0x80, 0x00, 0x00, 0x01, 0xe0, 0x00, 0x00, 0x00, 0x01};
	CHECK(dw_audio_header_parse(ps5, &h) == DW_OK && h.channels == 2 && h.bits == 16 && h.rate == 48000 &&
	      h.frame_size == 480);
}

typedef struct {
	uint32_t received, lost;
} stats_sink;

static void on_audio_stats(void *user, uint32_t received, uint32_t lost)
{
	stats_sink *s = (stats_sink *)user;
	s->received += received;
	s->lost += lost;
}

/* il flusso di gioco è il primo tipo non aptico; un altro tipo non si mescola */
TEST(test_audio_streams_stats)
{
	static audio_sink s;
	memset(&s, 0, sizeof(s));
	s.content_ok = true;
	dw_audio a;
	dw_audio_init(&a, on_audio, &s);

	send_audio(&a, 10, 0x00);
	send_audio(&a, 11, 0x05);
	send_audio(&a, 11, 0x00);
	CHECK(a.game_type_set && a.game_type == 0x00);
	CHECK(a.packets_other == 1 && a.last_other_type == 0x05 && s.n == 2);
	send_audio(&a, 12, DW_AUDIO_TYPE_HAPTICS); /* le aptiche restano a parte */
	CHECK(a.packets_haptics == 1 && a.packets_other == 1);
	CHECK(s.content_ok);

	/* un primo pacchetto non valido non fissa il tipo; se il primo valido non è
	 * 0x00, all'arrivo di un 0x00 valido si passa a quello e si riparte */
	memset(&s, 0, sizeof(s));
	s.content_ok = true;
	dw_audio_init(&a, on_audio, &s);
	send_audio_codec(&a, 5, 0x07, 0x09); /* codec sconosciuto */
	CHECK(!a.game_type_set && a.packets_bad == 1);
	send_audio(&a, 300, 0x05);
	CHECK(a.game_type_set && a.game_type == 0x05 && s.n == 1 && s.frames[0] == 300);
	send_audio(&a, 20, 0x00);
	CHECK(a.game_type == 0x00 && a.resyncs == 1 && s.n == 2 && s.frames[1] == 20);
	send_audio(&a, 301, 0x05);
	CHECK(a.packets_other == 1 && s.n == 2);
	send_audio(&a, 21, 0x00);
	CHECK(s.n == 3 && s.frames[2] == 21 && s.content_ok);
}

/* Statistiche: ricevitore con un utente che raccoglie sia i frame sia i conteggi. */
typedef struct {
	audio_sink frames;
	stats_sink stats;
} both_sink;

static void on_both_frame(void *user, const uint8_t *opus, size_t len, uint16_t frame, bool from_fec)
{
	on_audio(&((both_sink *)user)->frames, opus, len, frame, from_fec);
}

static void on_both_stats(void *user, uint32_t received, uint32_t lost)
{
	on_audio_stats(&((both_sink *)user)->stats, received, lost);
}

TEST(test_audio_packet_stats)
{
	static both_sink b;
	memset(&b, 0, sizeof(b));
	b.frames.content_ok = true;
	audio_sink *s = &b.frames;
	stats_sink *ss = &b.stats;
	dw_audio a;
	dw_audio_init(&a, on_both_frame, &b);
	dw_audio_set_stats_cb(&a, on_both_stats);

	send_audio(&a, 10, 0x00);
	send_audio(&a, 11, 0x00);
	/* manca il 12: le copie del 13 ne recuperano il frame; per la CONGESTION la
	 * perdita si dichiara solo quando il 12 esce dalla finestra di riordino */
	send_audio(&a, 13, 0x00);
	CHECK(s->n == 4 && s->frames[2] == 12 && s->fec[2] && !s->lost[2]);
	CHECK(ss->received == 3 && ss->lost == 0);
	/* il 12 arriva in ritardo: nessuna perdita, nessun frame nuovo */
	send_audio(&a, 12, 0x00);
	CHECK(ss->received == 4 && ss->lost == 0 && s->n == 4);
	/* riordino di pacchetti adiacenti: nessuna perdita falsa */
	send_audio(&a, 14, 0x00);
	send_audio(&a, 16, 0x00);
	send_audio(&a, 15, 0x00);
	send_audio(&a, 17, 0x00);
	CHECK(ss->received == 8 && ss->lost == 0 && s->n == 8);

	/* il 18 si perde davvero (il frame arriva comunque dalle copie del 19): è
	 * perso quando esce dalla finestra di 32 frame, cioè all'arrivo del 50 */
	for (uint16_t f = 19; f <= 49; f++)
		send_audio(&a, f, 0x00);
	CHECK(ss->lost == 0);
	send_audio(&a, 50, 0x00);
	CHECK(ss->lost == 1 && ss->received == 40);
	CHECK(s->n == 41 && s->frames[8] == 18 && s->fec[8] && a.frames_lost == 0);

	/* un pacchetto molto vecchio da solo: scartato, nessuna perdita in più */
	uint16_t old = (uint16_t)(51 - 1000);
	send_audio(&a, old, 0x00);
	CHECK(a.packets_old == 1 && s->n == 41 && ss->lost == 1);
	send_audio(&a, 51, 0x00);
	CHECK(s->n == 42 && s->frames[41] == 51 && ss->lost == 1);
	/* il candidato si annulla con un pacchetto normale in mezzo */
	send_audio(&a, (uint16_t)(old + 1), 0x00);
	CHECK(a.packets_old == 2 && a.resyncs == 0 && s->n == 42);

	/* numerazione ripartita all'indietro: due pacchetti consecutivi la confermano */
	uint16_t r = (uint16_t)(52 - 5000);
	send_audio(&a, r, 0x00);
	CHECK(a.packets_old == 3 && a.resyncs == 0 && s->n == 42);
	send_audio(&a, (uint16_t)(r + 1), 0x00);
	CHECK(a.resyncs == 1 && s->n == 43 && s->frames[42] == (uint16_t)(r + 1) && !s->fec[42]);
	send_audio(&a, (uint16_t)(r + 2), 0x00);
	CHECK(s->n == 44 && s->frames[43] == (uint16_t)(r + 2));
	CHECK(ss->lost == 1 && ss->received == 46);
	CHECK(b.frames.content_ok);
}
