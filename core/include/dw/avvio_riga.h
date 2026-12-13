/* SPDX-License-Identifier: AGPL-3.0-or-later
 * Dreamware — la riga del plugin d'avvio (dwboot) nel config.txt di taiHEN: c'è già? E se manca, che cosa si aggiunge in
 * fondo. Solo testo: niente file e niente funzioni Sce (chi legge e scrive è vita/client/avvio_auto.c).
 *
 * Le regole sono quelle di chi legge davvero quel file (taihen-parser, lexer.c e parser.c, e plugin_load_config di taiHEN):
 *  - una riga finisce con \r o con \n, gli spazi ai bordi non contano, il commento '#' vale solo a inizio riga;
 *  - "*nome" apre una sezione e le maiuscole contano: per la shell, dove gira dwboot, valgono "main" e "ALL". La stessa
 *    sezione si può ripetere, quindi una *main nuova in fondo va sempre bene;
 *  - dopo "*!main" o "*!ALL" la lettura finisce alla sezione successiva; una riga di 256 byte o più la ferma subito: quello
 *    che sta sotto non si legge più, e una riga in fondo non servirebbe;
 *  - se la lunghezza del file è un multiplo di 4096 il testo in memoria resta senza lo zero che lo chiude.
 * Il testo che c'è già non si cambia mai: si prepara solo quello da aggiungere.
 */
#ifndef DW_AVVIO_RIGA_H
#define DW_AVVIO_RIGA_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

#define DW_AVVIO_RIGA "ux0:app/DRMW00001/dwboot.suprx"
#define DW_AVVIO_FILE_MAX (64u * 1024u) /* un config.txt più grande, anche solo dopo l'aggiunta, non si tocca */
#define DW_AVVIO_AGGIUNTA_MAX 64        /* l'aggiunta più lunga con lo zero in fondo, e un po' di margine */

typedef enum {
	DW_AVVIO_ATTIVA = 0, /* la riga c'è e taiHEN la legge */
	DW_AVVIO_MANCA,      /* si può aggiungere in fondo: aggiunta è pronta */
	DW_AVVIO_STRANO,     /* è vuoto (i plugin di prima si sono persi), non è testo (un byte zero) o è troppo grande: non si tocca */
	DW_AVVIO_FERMO,      /* taiHEN smette di leggere prima della fine del file: in fondo non servirebbe */
} dw_avvio_esito;

/* Guarda il testo intero di un config.txt (n byte, senza zero in fondo; con n = 0 testo può essere NULL). Solo con
 * DW_AVVIO_MANCA aggiunta è da scrivere così com'è dopo l'ultimo byte; negli altri casi è "". Un percorso uguale a meno delle
 * maiuscole, o scritto "ux0:/app/...", conta come la nostra riga: aggiungerne un'altra farebbe partire due dwboot. */
dw_avvio_esito dw_avvio_guarda(const char *testo, size_t n, char aggiunta[DW_AVVIO_AGGIUNTA_MAX]);

#ifdef __cplusplus
}
#endif

#endif /* DW_AVVIO_RIGA_H */
