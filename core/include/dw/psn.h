/* SPDX-License-Identifier: AGPL-3.0-or-later
 * Dreamware — accesso all'account PSN per il gioco fuori casa: OAuth 2.0
 * "authorization code" con il client dell'app Remote Play (solo PS5).
 * Solo funzioni pure: URL di accesso, codice incollato dall'utente, corpi delle
 * richieste, risposte del server e file dei token. La rete sta in dw/https.h.
 *
 * SICUREZZA: il codice, l'access token e il refresh token sono segreti. Nessuna
 * funzione di questo modulo li scrive nei log; chi le usa non deve stamparli
 * (al massimo la lunghezza).
 */
#ifndef DW_PSN_H
#define DW_PSN_H

#include "dw/common.h"

#ifdef __cplusplus
extern "C" {
#endif

#define DW_PSN_DUID_LEN 48        /* prefisso di 16 + 16 byte casuali in esadecimale */
#define DW_PSN_TOKEN_MAX 8192     /* VitaRPS5 accetta token fino a 8192 byte */
#define DW_PSN_CODE_MAX 512
#define DW_PSN_SCOPE_MAX 512
#define DW_PSN_ACCOUNT_B64_LEN 12 /* base64 di 8 byte */

/* duid del client: prefisso fisso + 16 byte casuali, esadecimale minuscolo. */
dw_err dw_psn_make_duid(char out[DW_PSN_DUID_LEN + 1]);
bool dw_psn_duid_valid(const char *duid);

/* Percent-encoding RFC 3986 (restano solo A-Z a-z 0-9 - . _ ~). Ritorna la lunghezza
 * scritta (senza NUL) oppure -1 se non sta. */
int dw_psn_url_encode(const char *in, char *out, size_t cap);

/* URL da aprire nel browser per l'accesso. Ritorna la lunghezza oppure -1. */
int dw_psn_authorize_url(const char *duid, char *out, size_t cap);

/* Ricava il codice dal testo incollato: l'URL intero della pagina "redirect"
 * (parametro code=...) oppure il solo codice. Toglie spazi, virgolette e "code="
 * iniziale; decodifica i %XX. DW_ERR_INVALID se non c'è un codice plausibile. */
dw_err dw_psn_extract_code(const char *input, char *code, size_t cap);

/* Forma del codice senza mostrarlo: lunghezza e tipi di carattere. */
typedef struct {
	size_t len;
	bool v3_prefix; /* inizia con "v3." (forma vista negli esempi pubblici) */
	bool upper, lower, digit, other;
} dw_psn_code_shape;
void dw_psn_code_shape_of(const char *code, dw_psn_code_shape *out);

/* Corpi application/x-www-form-urlencoded per /2.0/oauth/token. Ritornano la
 * lunghezza oppure -1. Contengono segreti: azzerarli dopo l'uso (dw_psn_wipe). */
int dw_psn_body_from_code(const char *code, char *out, size_t cap);
int dw_psn_body_from_refresh(const char *refresh_token, char *out, size_t cap);

/* Valore dell'header Authorization: "Basic base64(client_id:segreto)". */
int dw_psn_basic_auth(char *out, size_t cap);

/* Risposta di /2.0/oauth/token (riuscita o errore OAuth). */
typedef struct {
	char access_token[DW_PSN_TOKEN_MAX];  /* segreto: mai nei log */
	char refresh_token[DW_PSN_TOKEN_MAX]; /* segreto: mai nei log */
	char token_type[32];
	char scope[DW_PSN_SCOPE_MAX];
	int64_t expires_in;                   /* secondi, -1 se assente */
	int64_t refresh_expires_in;           /* refresh_token_expires_in, -1 se assente */
	char error[64];                       /* errore OAuth (es. "invalid_grant"), vuoto se assente */
	char error_description[160];          /* testo di Sony, solo ASCII stampabile */
	int64_t error_code;                   /* codice numerico di Sony, -1 se assente */
	char fields[320];                     /* nomi dei campi presenti, mai i valori */
	int n_fields;
} dw_psn_token_response;

/* DW_OK se il testo è un oggetto JSON (anche di errore): access_token vuoto se
 * manca. DW_ERR_PARSE se non è JSON; DW_ERR_BUFFER se un token è troppo lungo;
 * DW_ERR_INVALID se un token contiene caratteri non stampabili o spazi. */
dw_err dw_psn_parse_token_response(const char *json, size_t len, dw_psn_token_response *out);

/* user_id dalla risposta di GET /2.0/oauth/token/<access token> (numero o stringa). */
dw_err dw_psn_parse_user_id(const char *json, size_t len, uint64_t *user_id);

/* ID account = base64 degli 8 byte little-endian di user_id (12 caratteri).
 * Ritorna la lunghezza oppure -1. */
int dw_psn_account_id_from_user_id(uint64_t user_id, char *out, size_t cap);

/* Quanti dei 4 scope richiesti compaiono in granted (separati da spazi). */
int dw_psn_scopes_granted(const char *granted, int *requested);

/* Contenuto del file dei token (psn-token.dat). */
typedef struct {
	char access_token[DW_PSN_TOKEN_MAX];  /* segreto */
	char refresh_token[DW_PSN_TOKEN_MAX]; /* segreto */
	char duid[DW_PSN_DUID_LEN + 1];
	char scope[DW_PSN_SCOPE_MAX];
	char account_id[16];       /* base64 di 8 byte, vuoto se non ricavato */
	int64_t login_time;        /* ora Unix del primo accesso con il codice */
	int64_t issued_time;       /* ora Unix dell'ultima emissione dei token */
	int64_t expires_in;        /* durata dichiarata dell'access token (s), -1 se ignota */
	int64_t refresh_expires_in;/* durata dichiarata del refresh token (s), -1 se ignota */
	int64_t refresh_count;     /* rinnovi riusciti dopo il primo accesso */
	int64_t rejected_time;     /* ora Unix del rifiuto del refresh token, 0 = mai */
} dw_psn_tokens;

/* Testo "chiave=valore" per riga. Ritorna la lunghezza oppure -1 se non sta. */
int dw_psn_tokens_to_text(const dw_psn_tokens *t, char *out, size_t cap);
/* DW_ERR_PARSE se manca il refresh token o una riga non è valida. */
dw_err dw_psn_tokens_from_text(const char *text, size_t len, dw_psn_tokens *t);

/* Confronto senza uscite anticipate (per "il refresh token è cambiato?"). */
bool dw_psn_secret_equal(const char *a, const char *b);
/* Azzera la memoria di un segreto (senza che il compilatore tolga la scrittura). */
void dw_psn_wipe(void *p, size_t len);

#ifdef __cplusplus
}
#endif

#endif /* DW_PSN_H */
