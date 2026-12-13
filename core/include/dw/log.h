/* SPDX-License-Identifier: AGPL-3.0-or-later
 * Dreamware — log.
 * NB: non usare nel percorso critico dello stream (regola latenza n.4):
 * lì si registrano timestamp in un ring buffer, non stringhe.
 */
#ifndef DW_LOG_H
#define DW_LOG_H

#include <stdarg.h>
#include <stdbool.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
	DW_LOG_ERROR = 0,
	DW_LOG_WARN = 1,
	DW_LOG_INFO = 2,
	DW_LOG_DEBUG = 3,
	DW_LOG_VERBOSE = 4,
} dw_log_level;

typedef void (*dw_log_cb)(dw_log_level level, const char *msg, void *user);

/* cb == NULL ripristina l'uscita predefinita (stderr). */
void dw_log_set_callback(dw_log_cb cb, void *user);
void dw_log_set_level(dw_log_level max_level);
dw_log_level dw_log_get_level(void);

/* Registro riservato (la build pubblica): nelle righe mai il nome di una PS5, un indirizzo IP intero, un MAC o un
 * identificativo, perché chi ha un problema manda il registro così com'è. Di serie è acceso sulla PSVITA (chi
 * dimentica di scegliere ottiene quello sicuro; lo sceglie dwl_init_log, vita/common/registro.c) e spento sul PC.
 * Ogni riga nuova con un nome o un indirizzo passa da dw_log_nome o dw_log_ip; per il resto c'è dw_log_riservato. */
void dw_log_set_riservato(bool on);
bool dw_log_riservato(void);
/* Indirizzo di una riga: "192.168.1.40" -> ".40"; quello che non è un IPv4 -> "(nascosto)". Non riservato: ip com'è.
 * Torna un pezzo di ip o un testo fisso: niente da liberare. */
const char *dw_log_ip(const char *ip);
/* Nome di una PS5 in una riga: "PS5". Non riservato: nome com'è. */
const char *dw_log_nome(const char *nome);

#if defined(__MINGW32__)
/* MinGW: "printf" indica il dialetto MSVCRT (senza %zu); il runtime UCRT supporta C99. */
#define DW_PRINTF(fmt_idx, arg_idx) __attribute__((format(gnu_printf, fmt_idx, arg_idx)))
#elif defined(__GNUC__) || defined(__clang__)
#define DW_PRINTF(fmt_idx, arg_idx) __attribute__((format(printf, fmt_idx, arg_idx)))
#else
#define DW_PRINTF(fmt_idx, arg_idx)
#endif

void dw_log(dw_log_level level, const char *fmt, ...) DW_PRINTF(2, 3);
/* vsnprintf che accetta %zu anche sulla Vita (la sua printf non conosce il modificatore z). */
int dw_vsnprintf(char *buf, size_t cap, const char *fmt, va_list ap);
void dw_log_hexdump(dw_log_level level, const char *label, const void *buf, size_t len);

#define DW_LOGE(...) dw_log(DW_LOG_ERROR, __VA_ARGS__)
#define DW_LOGW(...) dw_log(DW_LOG_WARN, __VA_ARGS__)
#define DW_LOGI(...) dw_log(DW_LOG_INFO, __VA_ARGS__)
#define DW_LOGD(...) dw_log(DW_LOG_DEBUG, __VA_ARGS__)
#define DW_LOGV(...) dw_log(DW_LOG_VERBOSE, __VA_ARGS__)

#ifdef __cplusplus
}
#endif

#endif /* DW_LOG_H */
