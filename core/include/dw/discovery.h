/* SPDX-License-Identifier: AGPL-3.0-or-later
 * Dreamware — discovery e wake (protocollo "DDP", testo in stile HTTP su UDP).
 *
 *  - richiesta:  "SRCH * HTTP/1.1\n" + "device-discovery-protocol-version:<ver>\n"
 *  - PS4: porta UDP 987,  versione 00020020
 *  - PS5: porta UDP 9302, versione 00030010
 *  - risposta:   "HTTP/1.1 <codice> <testo>\n" + righe "chiave:valore"
 *                200 = accesa e pronta, 620 = rest mode
 *  - wake:       "WAKEUP * HTTP/1.1\n" + client-type/auth-type/model/app-type/
 *                user-credential/device-discovery-protocol-version, in unicast
 *
 * Righe terminate da LF (non CRLF), niente spazio dopo i due punti.
 * Riferimento: reports/Ricerca client Remote Play Vita.md, sezione Discovery.
 */
#ifndef DW_DISCOVERY_H
#define DW_DISCOVERY_H

#include "dw/common.h"

#ifdef __cplusplus
extern "C" {
#endif

#define DW_DISCOVERY_PORT_PS4 987
#define DW_DISCOVERY_PORT_PS5 9302
#define DW_DISCOVERY_PROTO_PS4 "00020020"
#define DW_DISCOVERY_PROTO_PS5 "00030010"
/* Porte locali da provare per il bind (poi ripiego su porta casuale). */
#define DW_DISCOVERY_LOCAL_PORT_MIN 9303
#define DW_DISCOVERY_LOCAL_PORT_MAX 9319

typedef enum {
	DW_HOST_STATE_UNKNOWN = 0,
	DW_HOST_STATE_READY = 1,   /* HTTP 200 */
	DW_HOST_STATE_STANDBY = 2, /* HTTP 620 */
} dw_host_state;

typedef struct {
	char addr[46];               /* IP del mittente (riempito dal ricevitore) */
	int status_code;             /* 200, 620, ... */
	dw_host_state state;
	bool is_ps5;
	dw_target target;
	char host_id[32];            /* MAC della console: identità stabile */
	char host_type[16];          /* "PS4" / "PS5" */
	char host_name[64];
	uint16_t host_request_port;
	char system_version[16];
	char protocol_version[16];
	char running_app_titleid[16];
	char running_app_name[128];
} dw_discovery_host;

const char *dw_host_state_str(dw_host_state s);

/* --- Funzioni pure (testabili senza rete) --- */

/* Costruisce la richiesta SRCH. Ritorna la lunghezza (incluso il NUL finale, che
 * va inviato come fanno i client esistenti) oppure 0 se cap è insufficiente. */
size_t dw_discovery_build_search(char *buf, size_t cap, bool ps5);

/* Costruisce il messaggio WAKEUP. Stessa convenzione di lunghezza. */
size_t dw_discovery_build_wakeup(char *buf, size_t cap, bool ps5, uint64_t credential);

/* Interpreta una risposta. NON riempie addr. Ritorna DW_ERR_PARSE se non è una
 * risposta DDP, DW_ERR_INVALID se è un'eco SRCH/WAKEUP da ignorare. */
dw_err dw_discovery_parse_response(const char *buf, size_t len, dw_discovery_host *out);

/* system-version (es. "12345678") + tipo -> target di protocollo. */
dw_target dw_target_from_system_version(const char *system_version, bool is_ps5);

/* Credenziale del wake dalla RegistKey salvata (stringa esadecimale restituita dalla
 * registrazione): hex -> testo ASCII esadecimale -> intero a 64 bit. */
dw_err dw_regist_key_to_credential(const char *regist_key_hex, uint64_t *out);

/* --- Funzioni di rete --- */

typedef void (*dw_discovery_cb)(const dw_discovery_host *host, void *user);

/* Cerca console per timeout_ms (> 0). target_ip NULL = broadcast (255.255.255.255
 * più i broadcast diretti di ogni interfaccia attiva), altrimenti unicast verso
 * quell'IP: in unicast si accettano solo risposte da quell'IP e si ritorna appena
 * la console risponde. Interroga solo la porta PS5 (9302, decisione D6) e ripete
 * la richiesta ogni secondo. Chiama cb una volta per console (per host_id), al massimo
 * DW_DISCOVERY_MAX_HOSTS console.
 * Ritorna il numero di console trovate (>= 0) oppure un dw_err negativo
 * (DW_ERR_INVALID per IP/timeout non validi, DW_ERR_NETWORK se nessun invio riesce). */
int dw_discovery_search(const char *target_ip, int timeout_ms, dw_discovery_cb cb, void *user);
/* Come dw_discovery_search, ma mentre aspetta chiama stop(stop_user) almeno ogni
 * ~30 ms: se torna true la ricerca finisce subito e ritorna le console trovate
 * fin lì (l'interfaccia resta viva e un annullamento vale subito). */
int dw_discovery_search_ex(const char *target_ip, int timeout_ms, dw_discovery_cb cb, void *user,
                           bool (*stop)(void *stop_user), void *stop_user);

/* Sveglia una console in rest mode. */
dw_err dw_discovery_wakeup(const char *ip, bool ps5, uint64_t credential);

#ifdef __cplusplus
}
#endif

#endif /* DW_DISCOVERY_H */
