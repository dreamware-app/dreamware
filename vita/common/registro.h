/* SPDX-License-Identifier: AGPL-3.0-or-later
 * Dreamware: registro in memoria e registro della partita su file (in tutte le build).
 *
 * Le righe di dw/log.h vanno in un anello in memoria (dw/logring.h), con il tempo dall'avvio. Da lì la build di
 * sviluppo le manda al PC (devlink.h); in tutte le build il pezzo dell'ultima partita finisce su file, da leggere dopo
 * via FTP. Nella build pubblica (DW_STRUMENTI = 0, vita/CMakeLists.txt) il registro è a livello INFO e riservato: mai
 * nomi delle PS5, indirizzi interi, MAC o identificativi (dw_log_nome, dw_log_ip in dw/log.h).
 */
#ifndef DW_VITA_REGISTRO_H
#define DW_VITA_REGISTRO_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifndef DW_STRUMENTI
#error "DW_STRUMENTI non definita: la mette vita/CMakeLists.txt (1 = build di sviluppo, 0 = pubblica)"
#endif

/* Log nell'anello (da chiamare all'avvio, prima di tutto il resto). */
void dwl_init_log(void);

/* Registro della partita su file, per le prove fuori casa e le segnalazioni, da leggere dopo via FTP:
 * dwl_game_begin all'inizio della partita (segna il punto dell'anello), poi
 * dwl_game_keep_head quando parte lo stream (copia in memoria l'inizio, che in una
 * partita più lunga dell'anello andrebbe perso), poi dwl_game_save alla fine: una sola
 * scrittura, che sovrascrive path. Niente scritture durante il gioco. prima: la prima riga
 * del file, con versione e build ("# Dreamware ...\n"). Ritorna i byte scritti, -1 se non
 * c'è una partita o il file non si scrive. */
void dwl_game_begin(void);
void dwl_game_keep_head(void);
int dwl_game_save(const char *path, const char *prima);

#if DW_STRUMENTI
/* Il registro letto da dentro Dreamware (vita/client/diario_rete.c e il server di devlink.c): il tempo che le righe
 * hanno fra parentesi quadre, adesso; la posizione dell'ultima riga scritta; la copia da *pos in avanti, al massimo cap
 * byte (dw_logring_copy: chi resta indietro riparte dalla riga più vecchia). */
uint64_t dwl_log_us(void);
uint32_t dwl_log_pos(void);
uint32_t dwl_log_leggi(uint32_t *pos, char *out, uint32_t cap);

/* ---- solo per devlink.c ---- */
/* Il lock dell'anello, che protegge anche la casella dei comandi. */
void dwl_lock(void);
void dwl_unlock(void);
/* Posizione della riga più vecchia e, in *ultima, dell'ultima: insieme, sotto lo stesso lock. */
uint32_t dwl_log_vecchia(uint32_t *ultima);
/* Byte scritti dall'inizio, senza lock: la legge anche il controllo dei blocchi (dwl_debug_state). */
uint32_t dwl_log_scritti(void);
/* Byte adesso nell'anello e, in *grande, la sua misura. */
uint32_t dwl_log_pieno(uint32_t *grande);
#endif

#endif
