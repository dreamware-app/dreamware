/* SPDX-License-Identifier: AGPL-3.0-or-later
 * Dreamware — la rete Wi-Fi ha una pagina di accesso (hotel, bar)?
 *
 * Quelle reti, finché non si fa l'accesso, rispondono loro al posto dei siti. Si chiedono due pagine
 * in HTTP semplice, di padroni diversi, di cui si sa la risposta giusta: se ne torna un'altra, la rete
 * chiede un accesso. Si guarda solo dopo che PSN non ha risposto, mai durante il gioco.
 * Nella richiesta non c'è il nome di Dreamware; nel registro mai un indirizzo.
 */
#ifndef DW_PORTALE_H
#define DW_PORTALE_H

#include "dw/common.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
	DW_PRT_MUTA,    /* nessuna risposta, o una che non dice niente */
	DW_PRT_PULITA,  /* la risposta vera: Internet c'è */
	DW_PRT_ACCESSO, /* risponde qualcun altro, con una pagina o un rimando */
} dw_prt_risposta;

typedef enum {
	DW_PRT_GITHUB, /* http://github.com/: rimando a https://github.com/ */
	DW_PRT_GOOGLE, /* http://connectivitycheck.gstatic.com/generate_204: codice 204, niente pagina */
} dw_prt_sito;

/* Giudica i byte ricevuti (intestazione e, se c'è, l'inizio della pagina). */
dw_prt_risposta dw_prt_leggi(dw_prt_sito sito, const char *buf, size_t len);

/* Le due risposte insieme. Una risposta vera basta a dire che Internet c'è: nel dubbio niente allarmi. */
bool dw_prt_chiede_accesso(dw_prt_risposta a, dw_prt_risposta b);

/* Fa le due richieste insieme e dice se la rete chiede un accesso. Blocca al massimo circa 7 s (DNS
 * compreso), di solito meno di 1: mai dal thread dell'interfaccia. host_prova e porta_prova: solo per le
 * prove, un server finto al posto dei due veri (NULL = quelli veri). */
bool dw_prt_controlla(const char *host_prova, uint16_t porta_prova);

#ifdef __cplusplus
}
#endif

#endif /* DW_PORTALE_H */
