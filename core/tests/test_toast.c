/* SPDX-License-Identifier: AGPL-3.0-or-later
 * Popup rapidi: durata secondo il testo, entrata, uscita e cambio senza scatti (dw/toast.h). */
#include "dw/toast.h"
#include "dwtest.h"

#include <math.h>

static bool near(float a, float b)
{
	return fabsf(a - b) < 0.002f;
}

TEST(test_toast_hold)
{
	CHECK(dw_toast_chars(NULL) == 0);
	CHECK(dw_toast_chars("") == 0);
	CHECK(dw_toast_chars("abc") == 3);
	CHECK(dw_toast_chars("Luminosità") == 10);            /* à: due byte, un carattere */
	CHECK(dw_toast_chars("Premi {X} per giocare") == 19);  /* il simbolo del tasto conta uno */
	CHECK(dw_toast_chars("{}") == 2 && dw_toast_chars("{ab}") == 4); /* non sono simboli */
	/* corto: almeno 2,5 s; lungo: al massimo 5 s; in mezzo cresce col testo */
	CHECK(dw_toast_hold_ms("Ancora 3") == DW_TOAST_MIN_MS);
	CHECK(dw_toast_hold_ms("PS5 messa in riposo") == 2545);
	CHECK(dw_toast_hold_ms("Account PSN non collegato: collegalo da Console > Account PSN") == 1500 + 55 * 61);
	CHECK(dw_toast_hold_ms("Wi-Fi non collegato: collegalo da PSVITA > Impostazioni della PSVITA") == DW_TOAST_MAX_MS);
	CHECK(dw_toast_hold_ms("Tasto PS disattivato: il plugin ha dato problemi (in gioco usa Start+Select)") ==
	      DW_TOAST_MAX_MS);
	CHECK(dw_toast_hold_ms("Connessione annullata") < dw_toast_hold_ms("Account PSN collegato: ora puoi giocare"));
}

TEST(test_toast_anim)
{
	dw_toast_frame f;
	dw_toast_anim a = {3000, 0.0f, false};
	/* entrata: da nascosto a in vista in IN_MS, sempre crescente, più veloce all'inizio */
	dw_toast_at(&a, 0, &f);
	CHECK(near(f.vis, 0.0f) && !f.done && f.new_a == 1.0f && f.old_a == 0.0f && f.morph == 1.0f);
	float prev = -1.0f;
	for (uint32_t t = 0; t <= DW_TOAST_IN_MS; t += 10) {
		dw_toast_at(&a, t, &f);
		CHECK(f.vis >= prev);
		prev = f.vis;
	}
	CHECK(near(prev, 1.0f));
	dw_toast_at(&a, DW_TOAST_IN_MS / 2, &f);
	CHECK(f.vis > 0.8f); /* a metà dell'entrata già quasi tutto: rallenta all'arrivo */
	/* in vista fino all'uscita */
	dw_toast_at(&a, 1000, &f);
	CHECK(near(f.vis, 1.0f));
	dw_toast_at(&a, 3000 - DW_TOAST_OUT_MS, &f);
	CHECK(near(f.vis, 1.0f));
	/* uscita: decrescente fino a zero, poi finito */
	prev = 2.0f;
	for (uint32_t t = 3000 - DW_TOAST_OUT_MS; t < 3000; t += 10) {
		dw_toast_at(&a, t, &f);
		CHECK(f.vis <= prev && !f.done);
		prev = f.vis;
	}
	dw_toast_at(&a, 3000 - DW_TOAST_OUT_MS / 2, &f);
	CHECK(f.vis > 0.5f); /* l'uscita parte piano */
	dw_toast_at(&a, 3000, &f);
	CHECK(f.done && near(f.vis, 0.0f));
	dw_toast_at(&a, 90000, &f);
	CHECK(f.done);

	/* un popup nuovo mentre il vecchio esce (visibilità 0,4): riparte da lì, senza salti */
	dw_toast_anim b = {2500, 0.4f, true};
	dw_toast_at(&b, 0, &f);
	CHECK(near(f.vis, dw_ease_out(0.4f)) && near(f.old_a, 1.0f) && near(f.new_a, 0.0f) && near(f.morph, 0.0f));
	/* cambio: il testo vecchio sparisce nella prima metà, il nuovo compare nella seconda */
	dw_toast_at(&b, DW_TOAST_SWAP_MS / 4, &f);
	CHECK(near(f.old_a, 0.5f) && near(f.new_a, 0.0f));
	dw_toast_at(&b, DW_TOAST_SWAP_MS / 2, &f);
	CHECK(near(f.old_a, 0.0f) && near(f.new_a, 0.0f));
	dw_toast_at(&b, DW_TOAST_SWAP_MS * 3 / 4, &f);
	CHECK(near(f.old_a, 0.0f) && near(f.new_a, 0.5f) && f.morph > 0.9f);
	dw_toast_at(&b, DW_TOAST_SWAP_MS, &f);
	CHECK(near(f.new_a, 1.0f) && near(f.morph, 1.0f) && near(f.vis, 1.0f));
	/* larghezza: sempre crescente verso la nuova */
	prev = -1.0f;
	for (uint32_t t = 0; t <= DW_TOAST_SWAP_MS; t += 5) {
		dw_toast_at(&b, t, &f);
		CHECK(f.morph >= prev);
		prev = f.morph;
	}
	/* con il vecchio del tutto in vista il pannello non si muove durante il cambio */
	dw_toast_anim c = {4000, 1.0f, true};
	for (uint32_t t = 0; t <= DW_TOAST_SWAP_MS; t += 20) {
		dw_toast_at(&c, t, &f);
		CHECK(near(f.vis, 1.0f));
	}
	CHECK(near(dw_ease_out(0.0f), 0.0f) && near(dw_ease_out(1.0f), 1.0f) && near(dw_ease_out(7.0f), 1.0f));
}
