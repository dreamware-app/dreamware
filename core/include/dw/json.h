/* SPDX-License-Identifier: AGPL-3.0-or-later
 * Dreamware — lettore JSON minimo e tollerante, solo per i campi di primo livello di
 * un oggetto (le risposte dei server PSN). Nessuna allocazione e nessun albero:
 * ogni chiamata rilegge il testo. Oggetti e array annidati vengono saltati.
 *
 * Esiti comuni:
 *   DW_OK          campo trovato e convertito
 *   DW_ERR_PARSE   il testo non è un oggetto JSON valido
 *   DW_ERR_INVALID campo assente o di tipo diverso
 *   DW_ERR_BUFFER  il valore non sta nel buffer di uscita
 */
#ifndef DW_JSON_H
#define DW_JSON_H

#include "dw/common.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Stringa (sequenze di escape decodificate, \uXXXX in UTF-8). out è sempre terminato;
 * out_len (può essere NULL) riceve la lunghezza senza NUL. */
dw_err dw_json_get_string(const char *json, size_t len, const char *key, char *out, size_t cap,
                          size_t *out_len);

/* Numero intero. Accetta anche una stringa di sole cifre ("123"), come fa Sony per
 * alcuni identificativi. Niente parte decimale né esponente. */
dw_err dw_json_get_int64(const char *json, size_t len, const char *key, int64_t *out);
dw_err dw_json_get_uint64(const char *json, size_t len, const char *key, uint64_t *out);

/* Nomi dei campi di primo livello, separati da ", " (troncati con "..." se non stanno).
 * Ritorna il numero di campi oppure -1 se il testo non è un oggetto JSON valido. */
int dw_json_list_keys(const char *json, size_t len, char *out, size_t cap);

/* ---- valori annidati (passi 1-3 del gioco fuori casa) ----
 * Un "valore" è un pezzo del testo originale (puntatore + lunghezza, niente copie):
 * può essere passato di nuovo a tutte le funzioni qui sopra e qui sotto. */

/* Testo grezzo del valore del campo di primo livello key (oggetto, array, stringa
 * con le virgolette, numero...). */
dw_err dw_json_get_raw(const char *json, size_t len, const char *key, const char **val,
                       size_t *val_len);

/* Numero di elementi di un array; -1 se il testo non è un array JSON valido. */
int dw_json_array_len(const char *json, size_t len);
/* Elemento index (da 0) di un array. DW_ERR_INVALID se non c'è. */
dw_err dw_json_array_at(const char *json, size_t len, int index, const char **val,
                        size_t *val_len);
/* L'array contiene la stringa s? (elementi non stringa ignorati) */
bool dw_json_array_has_string(const char *json, size_t len, const char *s);

/* Puntatore JSON (RFC 6901) come "/body/data/members/0/deviceUniqueId": "" = tutto
 * il documento; ~1 = '/', ~0 = '~'. DW_ERR_INVALID se il percorso non esiste. */
dw_err dw_json_pointer(const char *json, size_t len, const char *ptr, const char **val,
                       size_t *val_len);

/* Conversione di un valore grezzo (tipicamente da dw_json_pointer): stringa e intero
 * con le stesse regole di dw_json_get_string e dw_json_get_uint64. */
dw_err dw_json_value_string(const char *val, size_t len, char *out, size_t cap, size_t *out_len);
dw_err dw_json_value_uint64(const char *val, size_t len, uint64_t *out);

/* Tipo di un valore grezzo: 'o' oggetto, 'a' array, 's' stringa, 'n' numero,
 * 'b' true/false, 'z' null, 0 se vuoto o non riconosciuto (solo il primo carattere). */
char dw_json_value_kind(const char *val, size_t len);

#ifdef __cplusplus
}
#endif

#endif /* DW_JSON_H */
