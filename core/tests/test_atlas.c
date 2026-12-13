/* SPDX-License-Identifier: AGPL-3.0-or-later
 * Atlante a ripiani (dw/atlas.h) e anello del registro (dw/logring.h): parti pure dei
 * glifi in poche texture e del registro della partita su file (OSSERVAZIONI, 2026-12-09).
 */
#include "dwtest.h"
#include "dw/atlas.h"
#include "dw/logring.h"

#include <stdint.h>
#include <stdlib.h>

/* ------------------------------------------------------------ atlante */

typedef struct {
	int x, y, w, h;
} rect_t;

static bool overlap(const rect_t *a, const rect_t *b)
{
	return a->x < b->x + b->w && b->x < a->x + a->w && a->y < b->y + b->h && b->y < a->y + a->h;
}

TEST(test_atlas_place)
{
	dw_atlas a;
	dw_atlas_init(&a, 256, 128);
	int x = -1, y = -1;
	/* il primo in alto a sinistra; il secondo, di altezza simile, sullo stesso ripiano */
	CHECK(dw_atlas_place(&a, 10, 10, 1, &x, &y) && x == 0 && y == 0);
	CHECK(a.n == 1 && a.shelf[0].h == 12); /* 11 arrotondato a 12 */
	CHECK(dw_atlas_place(&a, 7, 9, 1, &x, &y) && x == 11 && y == 0);
	/* più alto del ripiano: ripiano nuovo sotto */
	CHECK(dw_atlas_place(&a, 5, 20, 1, &x, &y) && x == 0 && y == 12);
	CHECK(a.n == 2 && a.bottom == 12 + 24);
	/* molto più basso: non spreca il ripiano da 12, ne apre uno suo */
	CHECK(dw_atlas_place(&a, 4, 3, 1, &x, &y) && y == 36);
	/* troppo grande o non valido */
	CHECK(!dw_atlas_place(&a, 300, 5, 1, &x, &y));
	CHECK(!dw_atlas_place(&a, 5, 200, 0, &x, &y));
	CHECK(!dw_atlas_place(&a, 0, 5, 1, &x, &y));
	CHECK(!dw_atlas_place(&a, 5, 5, -1, &x, &y));
	CHECK(!dw_atlas_place(NULL, 5, 5, 1, &x, &y));
}

TEST(test_atlas_fill)
{
	/* glifi di misure varie fino a pagina piena: dentro la pagina, mai sovrapposti
	 * (con l'aria), e una volta piena resta piena per le stesse misure */
	enum { MAX = 4000 };
	static rect_t r[MAX];
	dw_atlas a;
	dw_atlas_init(&a, 512, 512);
	uint32_t seed = 12345;
	int n = 0, fails = 0;
	long area = 0;
	while (n < MAX && fails < 50) {
		seed = seed * 1103515245u + 12345u;
		int w = 3 + (int)((seed >> 16) % 30), h = 6 + (int)((seed >> 8) % 36);
		int x, y;
		if (!dw_atlas_place(&a, w, h, 1, &x, &y)) {
			fails++;
			continue;
		}
		r[n++] = (rect_t){x, y, w + 1, h + 1};
		area += (long)(w + 1) * (h + 1);
	}
	CHECK(n > 100);
	bool inside = true, sep = true;
	for (int i = 0; i < n; i++) {
		inside = inside && r[i].x >= 0 && r[i].y >= 0 && r[i].x + r[i].w <= 512 && r[i].y + r[i].h <= 512;
		for (int j = i + 1; j < n && sep; j++)
			sep = !overlap(&r[i], &r[j]);
	}
	CHECK(inside);
	CHECK(sep);
	CHECK(area * 100 / (512 * 512) >= 60); /* almeno il 60% della pagina usato */
	CHECK(a.bottom <= 512 && a.n <= DW_ATLAS_SHELVES);
}

/* ------------------------------------------------------------ anello del registro */

static uint32_t copy_str(const dw_logring *r, uint32_t pos, char *out, uint32_t cap)
{
	uint32_t n = dw_logring_copy(r, &pos, out, cap - 1);
	out[n] = '\0';
	return n;
}

TEST(test_logring)
{
	char buf[16], out[64];
	dw_logring r;
	dw_logring_init(&r, buf, sizeof(buf));
	dw_logring_put(&r, "abcdef", 6);
	CHECK(dw_logring_oldest(&r) == 0);
	CHECK(copy_str(&r, 0, out, sizeof(out)) == 6);
	CHECK_STR(out, "abcdef");
	/* giro dell'anello: restano gli ultimi 16 byte */
	dw_logring_put(&r, "0123456789ABCDEF", 16);
	CHECK(r.wr == 22 && dw_logring_oldest(&r) == 6);
	copy_str(&r, 0, out, sizeof(out)); /* posizione rimasta indietro: dal più vecchio */
	CHECK_STR(out, "0123456789ABCDEF");
	copy_str(&r, 18, out, sizeof(out));
	CHECK_STR(out, "CDEF");
	/* copia a pezzi: la posizione avanza */
	uint32_t pos = 6;
	CHECK(dw_logring_copy(&r, &pos, out, 10) == 10 && pos == 16);
	CHECK(dw_logring_copy(&r, &pos, out, 10) == 6 && pos == 22);
	CHECK(dw_logring_copy(&r, &pos, out, 10) == 0);
	/* più lungo dell'anello: resta la fine */
	dw_logring_put(&r, "xxxxxxxxxxxxxxxxxxxxABCDEFGHIJKLMNOP", 36);
	copy_str(&r, 0, out, sizeof(out));
	CHECK_STR(out, "ABCDEFGHIJKLMNOP");
	/* contatore vicino a 2^32: le posizioni restano giuste */
	dw_logring_init(&r, buf, sizeof(buf));
	r.wr = 0xFFFFFFF8u;
	dw_logring_put(&r, "123456789012", 12);
	CHECK(r.wr == 4u && r.len == 12 && dw_logring_oldest(&r) == 0xFFFFFFF8u);
	pos = 0xFFFFFFFCu;
	CHECK(dw_logring_copy(&r, &pos, out, sizeof(out)) == 8 && pos == 4u);
	out[8] = '\0';
	CHECK_STR(out, "56789012");
	dw_logring_put(&r, "abcdefgh", 8); /* anello pieno dopo il giro del contatore */
	CHECK(r.len == 16 && dw_logring_oldest(&r) == 0xFFFFFFFCu);
	copy_str(&r, 0xFFFFFFF0u, out, sizeof(out)); /* rimasta indietro: dal più vecchio */
	CHECK_STR(out, "56789012abcdefgh");
	copy_str(&r, 0, out, sizeof(out)); /* 0 viene dopo 0xFFFFFFFC: ancora nell'anello */
	CHECK_STR(out, "9012abcdefgh");
}

TEST(test_logring_game_plan)
{
	char buf[128];
	dw_logring r;
	dw_logring_init(&r, buf, sizeof(buf));
	uint32_t from = 0, gap = 1;
	/* partita corta: tutta nell'anello */
	r.wr = 80;
	r.len = 80;
	dw_logring_game_plan(&r, 30, 0, &from, &gap);
	CHECK(from == 30 && gap == 0);
	/* anello pieno da poco: l'inizio è perso, la copia dell'inizio (40 byte) arriva dentro */
	r.wr = 160; /* nell'anello da 32 a 160 */
	r.len = 128;
	dw_logring_game_plan(&r, 30, 40, &from, &gap);
	CHECK(from == 70 && gap == 0);
	/* partita lunga: fra la copia dell'inizio e l'anello mancano dei byte */
	r.wr = 1000; /* nell'anello da 872 */
	dw_logring_game_plan(&r, 30, 40, &from, &gap);
	CHECK(from == 872 && gap == 872 - 70);
	/* senza copia dell'inizio */
	dw_logring_game_plan(&r, 30, 0, &from, &gap);
	CHECK(from == 872 && gap == 842);
	/* copia dell'inizio più lunga della partita: si tiene la partita */
	r.wr = 120;
	r.len = 120;
	dw_logring_game_plan(&r, 100, 500, &from, &gap);
	CHECK(from == 100 && gap == 0);
	/* attraverso 2^32 */
	r.wr = 50;
	r.len = 128; /* anello da 0xFFFFFFB2 (50 - 128) */
	dw_logring_game_plan(&r, 0xFFFFFF00u, 10, &from, &gap);
	CHECK(from == 0xFFFFFFB2u && gap == 0xFFFFFFB2u - 0xFFFFFF0Au);
}
