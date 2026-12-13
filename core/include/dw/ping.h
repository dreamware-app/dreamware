/* SPDX-License-Identifier: AGPL-3.0-or-later
 * Dreamware — ping UDP con eco, per misurare la latenza del Wi-Fi della Vita.
 *
 * La discovery della PS5 non serve allo scopo: la console risponde sempre dopo
 * ~100 ms, anche in rest mode (vedi docs/OSSERVAZIONI.md). Si misura quindi un
 * percorso equivalente a quello dello stream: il PC (via cavo) invia datagrammi
 * all'app di prova sulla Vita, che li rimanda indietro.
 *
 * Datagramma: "DWPG" + numero di sequenza (uint32 big endian) + riempitivo fino
 * alla dimensione scelta (per simulare pacchetti video grandi). Il numero di
 * sequenza abbina ogni risposta alla sua richiesta anche se arriva in ritardo o
 * fuori ordine.
 */
#ifndef DW_PING_H
#define DW_PING_H

#include "dw/net.h"

#ifdef __cplusplus
extern "C" {
#endif

#define DW_PING_MIN_SIZE 8
#define DW_PING_MAX_SIZE 1472 /* MTU Ethernet 1500 - IP 20 - UDP 8 */

/* Costruisce un datagramma di size byte (DW_PING_MIN_SIZE..DW_PING_MAX_SIZE).
 * Ritorna size oppure 0 se size o cap non sono validi. */
size_t dw_ping_build(uint8_t *buf, size_t cap, size_t size, uint32_t seq);
/* Riconosce un datagramma di ping e ne estrae la sequenza. */
dw_err dw_ping_parse(const uint8_t *buf, size_t len, uint32_t *seq);

/* Lato eco: attende fino a timeout_ms un datagramma su s e, se è un ping, lo
 * rimanda al mittente. Ritorna 1 se ha risposto, 0 altrimenti, -1 su errore. */
int dw_ping_echo_once(dw_socket s, int timeout_ms);

/* Lato misura: count ping di size byte verso ip:port, uno ogni interval_ms; dopo
 * l'ultimo invio attende le risposte ancora per timeout_ms. samples_us (count
 * elementi) riceve l'RTT di ogni ping in µs, 0 = perso.
 * Ritorna il numero di risposte (>= 0) oppure un dw_err negativo. */
int dw_ping_run(const char *ip, uint16_t port, int count, int interval_ms, size_t size,
                int timeout_ms, uint32_t *samples_us);

#ifdef __cplusplus
}
#endif

#endif /* DW_PING_H */
