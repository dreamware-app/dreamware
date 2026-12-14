/* SPDX-License-Identifier: AGPL-3.0-or-later
 * Dreamware: i testi del client. L'elenco è in testi.def; gli aggiornamenti hanno il loro, con la stessa
 * forma: ota_testi.def.
 *
 * In un elenco ci sono tre tipi di riga:
 *   X(TX_NOME, POSTO, "italiano", "inglese")     il testo, e dove finisce sullo schermo
 *   ANCHE(TX_NOME, POSTO)                        lo stesso testo usato anche in un altro posto
 *   ESEMPIO(TX_NOME, "a|b", "a|b")               i valori più lunghi per i suoi %s e %d, uno per lingua
 * ANCHE, ESEMPIO e il posto servono solo alla prova sul PC (core/tests/test_testi.c, che misura ogni frase nel suo
 * posto) e al comando di sviluppo "testi": nel programma pubblico restano le due frasi e basta.
 *
 * Nel codice: TXT(TX_NOME), oppure dwt_componi(out, cap, TXT(TX_NOME), (dwt_valori){.s = {...}, .n = {...}}).
 */
#ifndef DW_VITA_CLIENT_TESTI_CLIENT_H
#define DW_VITA_CLIENT_TESTI_CLIENT_H

#include "testi.h"

#define ANCHE(id, posto)
#define ESEMPIO(id, it, en)

enum {
#define X(id, posto, it, en) id,
#include "testi.def"
#undef X
	TX_N
};

static const char *const TESTI[TX_N][DWT_LINGUE] = {
#define X(id, posto, it, en) {it, en},
#include "testi.def"
#undef X
};

static inline const char *tx(int lingua, int id)
{
	return id < 0 || id >= TX_N ? "" : TESTI[id][lingua == DWT_IT ? DWT_IT : DWT_EN];
}
#undef ANCHE
#undef ESEMPIO

#endif
