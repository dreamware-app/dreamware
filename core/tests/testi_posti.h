/* SPDX-License-Identifier: AGPL-3.0-or-later
 * Dreamware: i posti dello schermo dove finiscono i testi. Solo per test_testi.c:
 * mai nella build pubblica.
 *
 * P(nome, font, px, grassetto, larghezza massima, byte massimi, righe)
 *   righe: 1 = una sola; 2 = due bilanciate, come toast_layout; 3 = a capo, al massimo 3, come draw_wrapped;
 *   0 = pezzo di una frase, non si misura da solo
 * Le larghezze vengono da dw/misure.h, le stesse che usano disegno e tocco; le poche scritte qui come numero sono quelle
 * che nel programma non hanno un nome (barra in alto, fascia, schermata di blocco, menu in gioco). */
#ifndef DW_TESTI_POSTI_H
#define DW_TESTI_POSTI_H

#include "dw/misure.h"

#define TXP_FIN_W(w) ((w) - 2 * DW_FIN_MARGINE)

enum { TXF_SISTEMA, TXF_PLEX600, TXF_PLEX400 };

#define TX_POSTI(P) \
	P(PEZZO, TXF_SISTEMA, 0, 0, 0, 0, 0) \
	/* menu principale */ \
	P(CAT, TXF_PLEX600, 22, 0, 160, 63, 1) P(VOCE, TXF_SISTEMA, 25, 1, DW_XMB_TESTO_W, 63, 1) P(SOTTO, TXF_SISTEMA, 16, 0, DW_XMB_TESTO_W, 111, 1) \
	P(ALTO, TXF_SISTEMA, 21, 0, 560, 63, 1) P(FASCIA, TXF_SISTEMA, 17, 0, 420, 159, 1) \
	/* schermata di blocco */ \
	P(OROLOGIO, TXF_PLEX400, 104, 0, 860, 31, 1) P(DATA, TXF_SISTEMA, 25, 0, 860, 63, 1) P(LARGA, TXF_SISTEMA, 16, 0, 860, 159, 1) \
	/* finestre larghe 640 meno i margini; C = quella di connessione, B = con l'icona accanto al titolo, Q = colonna del QR */ \
	P(TITOLO, TXF_PLEX600, 34, 0, TXP_FIN_W(640), 63, 1) P(TITOLOC, TXF_PLEX600, 34, 0, TXP_FIN_W(640), 95, 1) \
	P(TITOLOB, TXF_PLEX600, 34, 0, 538, 63, 1) P(TITOLOQ, TXF_PLEX600, 34, 0, DW_QR_COL_W, 63, 1) \
	P(RIGA, TXF_SISTEMA, 16, 0, TXP_FIN_W(640), 127, 1) P(RIGAC, TXF_SISTEMA, 16, 0, TXP_FIN_W(640), 95, 1) \
	P(RIGAS, TXF_SISTEMA, 17, 0, TXP_FIN_W(640), 159, 1) P(PULS, TXF_SISTEMA, 16, 0, DW_PULS_W - DW_PULS_TESTO, 31, 1) \
	P(PULS3, TXF_SISTEMA, 16, 0, DW_PULS_W3 - DW_PULS_TESTO, 31, 1) P(PULSQ, TXF_SISTEMA, 16, 0, DW_QR_PULS_W - DW_PULS_TESTO, 31, 1) \
	P(ZONE, TXF_SISTEMA, 16, 0, TXP_FIN_W(840), 159, 1) P(ZONES, TXF_SISTEMA, 17, 0, TXP_FIN_W(840), 159, 1) \
	P(PASSO, TXF_SISTEMA, 16, 0, 390, 80, 1) P(CASELLA, TXF_SISTEMA, 16, 0, 390, 120, 1) \
	P(QR16, TXF_SISTEMA, 16, 0, DW_QR_COL_W, 400, 3) P(QR17, TXF_SISTEMA, 17, 0, DW_QR_COL_W, 400, 3) \
	P(PAGINA, TXF_SISTEMA, 16, 0, 840 - 2 * DW_PAGINA_MARGINE, 400, 3) \
	/* messaggi, tastiera di Sony */ \
	P(POPUP, TXF_SISTEMA, 16, 0, 802, 127, 2) P(CENTRO, TXF_PLEX600, 22, 0, DW_MSG_MAX_W - DW_MSG_PAD, 127, 2) P(TASTIERA, TXF_SISTEMA, 16, 0, 400, 127, 1) \
	/* menu in gioco, riquadro e avvisi in partita */ \
	P(MENU, TXF_SISTEMA, 25, 1, 406, 63, 1) P(MENUS, TXF_SISTEMA, 16, 0, 406, 95, 1) P(MENUF, TXF_SISTEMA, 17, 0, 406, 159, 1) \
	P(MENUT, TXF_SISTEMA, 25, 1, 288, 63, 1) P(STAT, TXF_SISTEMA, 16, 0, 288, 95, 1) P(OSD, TXF_SISTEMA, 17, 0, 345, 95, 1) \
	P(AVVISO, TXF_SISTEMA, 16, 0, 484, 95, 1)

#endif
