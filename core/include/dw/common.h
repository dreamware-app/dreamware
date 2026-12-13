/* SPDX-License-Identifier: AGPL-3.0-or-later
 * Dreamware — tipi comuni: errori, target console, utilità.
 */
#ifndef DW_COMMON_H
#define DW_COMMON_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
	DW_OK = 0,
	DW_ERR_UNKNOWN = -1,
	DW_ERR_NETWORK = -2,
	DW_ERR_TIMEOUT = -3,
	DW_ERR_PARSE = -4,
	DW_ERR_INVALID = -5,
	DW_ERR_BUFFER = -6,
	DW_ERR_CRYPTO = -7,
	DW_ERR_REFUSED = -8,
	DW_ERR_UNSUPPORTED = -9,
	DW_ERR_CLOCK = -10, /* data e ora del dispositivo sbagliate (certificati TLS "fuori data") */
	DW_ERR_CANCELLED = -11, /* interrotto da chi ha chiamato (callback di annullamento) */
} dw_err;

const char *dw_err_str(dw_err e);

/* Versione di protocollo Remote Play della console.
 * I valori coincidono con quelli usati dalla comunità per confrontarli con >=. */
typedef enum {
	DW_TARGET_UNKNOWN = 0,
	DW_TARGET_PS4_8 = 800,          /* PS4 FW < 7: non supportato (D6) */
	DW_TARGET_PS4_9 = 900,          /* PS4 FW 7.x: non supportato (D6) */
	DW_TARGET_PS4_10 = 1000,        /* PS4 FW >= 8 */
	DW_TARGET_PS5_UNKNOWN = 1000000,
	DW_TARGET_PS5_1 = 1000100,
} dw_target;

static inline bool dw_target_is_ps5(dw_target t) { return t >= DW_TARGET_PS5_UNKNOWN; }

/* Dreamware supporta solo PS5 (decisione D6). I target PS4 restano nell'enum solo
 * per riconoscere e segnalare le console non supportate. */
static inline bool dw_target_is_supported(dw_target t) { return dw_target_is_ps5(t); }

/* Stringa "RP-Version" da inviare alla console ("1.0", "10.0", ...), NULL se sconosciuto. */
const char *dw_target_rp_version(dw_target t);
const char *dw_target_name(dw_target t);

/* Esadecimale <-> byte. hex_decode accetta maiuscole/minuscole; ritorna il numero
 * di byte scritti oppure -1 se la stringa non è esadecimale valida o non sta in out. */
int dw_hex_decode(const char *hex, size_t hex_len, uint8_t *out, size_t out_cap);
/* Scrive 2*len caratteri + NUL in out (out_cap >= 2*len+1). */
void dw_hex_encode(const uint8_t *buf, size_t len, char *out, size_t out_cap);

/* Base64 standard (RFC 4648, con '='). encode scrive il NUL finale e ritorna la
 * lunghezza (senza NUL) oppure -1 se out_cap non basta. decode ignora gli spazi
 * finali e ritorna i byte scritti oppure -1 se l'input non è valido o non sta. */
int dw_base64_encode(const uint8_t *in, size_t len, char *out, size_t out_cap);
int dw_base64_decode(const char *in, size_t len, uint8_t *out, size_t out_cap);

/* Copia sicura con troncamento e NUL finale garantito. Ritorna strlen(src). */
size_t dw_strlcpy(char *dst, const char *src, size_t cap);

/* Nome di un server da scrivere nei log o a schermo: le etichette con cifre (i nodi
 * push di Sony hanno l'IP nel nome, es. "1-2-3-4-pushcl") diventano "*-pushcl". */
void dw_host_for_log(const char *host, char *out, size_t cap);

#define DW_ARRAY_LEN(a) (sizeof(a) / sizeof((a)[0]))

#ifdef __cplusplus
}
#endif

#endif /* DW_COMMON_H */
