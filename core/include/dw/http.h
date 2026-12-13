/* SPDX-License-Identifier: AGPL-3.0-or-later
 * Dreamware — parser HTTP minimale per le risposte della console (porta 9295).
 * Nessuna allocazione: header copiati in array fissi.
 */
#ifndef DW_HTTP_H
#define DW_HTTP_H

#include "dw/common.h"
#include "dw/net.h"

#ifdef __cplusplus
extern "C" {
#endif

#define DW_HTTP_MAX_HEADERS 32

typedef struct {
	char key[64];
	char value[256];
} dw_http_header;

typedef struct {
	int status;                 /* codice HTTP (solo per le risposte) */
	dw_http_header headers[DW_HTTP_MAX_HEADERS];
	int n_headers;
	size_t header_len;          /* byte fino a "\r\n\r\n" compreso */
} dw_http_response;

/* Interpreta righe "Chiave: Valore" separate da CRLF o LF (anche senza riga di stato).
 * Ritorna il numero di header letti (gli eccedenti sono ignorati). */
int dw_http_parse_header_lines(const char *buf, size_t len, dw_http_header *out, int max);

/* Interpreta una risposta. DW_OK se l'intestazione è completa, DW_ERR_BUFFER se
 * mancano dati (serve ricevere ancora), DW_ERR_PARSE se non è HTTP. */
dw_err dw_http_parse_response(const char *buf, size_t len, dw_http_response *out);

/* Valore di un header (nome case-insensitive) oppure NULL. */
const char *dw_http_header_get(const dw_http_header *headers, int n, const char *key);

/* Riceve una risposta completa: intestazione + corpo di Content-Length byte (se
 * presente; senza Content-Length il corpo non viene atteso). *len = byte totali in
 * buf; il corpo inizia a resp->header_len.
 * Byte oltre il corpo (es. frame del canale ctrl) restano in buf. */
dw_err dw_http_recv_response(dw_socket s, char *buf, size_t cap, size_t *len,
                             dw_http_response *resp, int timeout_ms);

/* Come dw_http_recv_response ma si ferma alla fine dell'intestazione, senza
 * guardare Content-Length (come chiaki-ng per init e ctrl): i byte successivi
 * restano in buf, oltre resp->header_len. */
dw_err dw_http_recv_header(dw_socket s, char *buf, size_t cap, size_t *len, dw_http_response *resp,
                           int timeout_ms);

/* Confronto di nomi di header senza distinguere maiuscole e minuscole. */
bool dw_http_ieq(const char *a, const char *b);

/* Il valore di questa intestazione può stare in un registro riservato (dw/log.h)? Elenco chiuso: motivo del rifiuto,
 * versione del protocollo e misure. Di tutte le altre si scrive solo il nome. */
bool dw_http_header_da_registro(const char *key);

/* Content-Length della risposta, -1 se assente o non valido. */
long dw_http_content_length(const dw_http_response *resp);

/* Corpo "Transfer-Encoding: chunked" (RFC 9112, 7.1). Con out == NULL controlla
 * soltanto se è completo; out può coincidere con in (l'uscita non è mai più lunga
 * dell'ingresso). DW_OK se completo (*out_len = byte del corpo), DW_ERR_BUFFER se
 * mancano dati, DW_ERR_PARSE se il formato è sbagliato. */
dw_err dw_http_dechunk(const char *in, size_t len, char *out, size_t *out_len);

#ifdef __cplusplus
}
#endif

#endif /* DW_HTTP_H */
