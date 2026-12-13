/* SPDX-License-Identifier: AGPL-3.0-or-later
 * Dreamware — gioco fuori casa, passi 1-3: funzioni pure (nessuna rete) per l'elenco
 * delle console dell'account, il server push, la sessione Remote Play, il comando di
 * avvio e le notifiche del canale push. Tutte le piattaforme, con test unitari.
 * Le chiamate HTTPS stanno in dw/psn_net.h (PC e Vita).
 *
 * SICUREZZA: il DUID della console, l'ID account, l'ID della sessione e customData1
 * sono identificativi o segreti: queste funzioni non li scrivono mai nei log e chi le
 * usa deve mostrare al massimo gli ultimi 4 caratteri del DUID (dw_psn_console_tail).
 */
#ifndef DW_PSN_RP_H
#define DW_PSN_RP_H

#include "dw/common.h"

#ifdef __cplusplus
extern "C" {
#endif

/* ------------------------------------------------------------ passo 1: console */

#define DW_PSN_CONSOLE_DUID_MAX 64 /* PS5: 64 caratteri esadecimali (32 byte) */
#define DW_PSN_CONSOLES_MAX 10     /* limit=10 nella richiesta */

typedef enum {
	DW_PSN_PLATFORM_UNKNOWN = 0,
	DW_PSN_PLATFORM_PS5,
	DW_PSN_PLATFORM_PS4,
} dw_psn_platform;

const char *dw_psn_platform_name(dw_psn_platform p); /* "PS5", "PS4", "?" */

typedef struct {
	char duid[DW_PSN_CONSOLE_DUID_MAX + 1]; /* identificativo: mai stampato per intero */
	bool duid_ok;          /* presente ed esadecimale */
	char name[64];         /* device.name (solo caratteri stampabili), vuoto se assente */
	dw_psn_platform platform;
	bool remote_play;      /* "remotePlay" in device.enabledFeatures */
	int n_features;        /* voci di device.enabledFeatures, -1 se assente */
	char state[32];        /* stato dichiarato da Sony (solo lettere), vuoto se assente */
	char state_field[32];  /* nome del campo da cui viene lo stato */
	int n_wake_modes;      /* voci di device.wakeupEnabledPowerModes, -1 se assente */
	char wake_modes[64];   /* le voci fatte solo di lettere e '_', separate da ", " */
} dw_psn_console;

/* Risposta di GET .../users/me/clients: legge fino a max console dall'array
 * "clients". requested = piattaforma chiesta nella richiesta (usata se la risposta
 * non la dice). *n = console lette, *total = elementi dell'array.
 * DW_ERR_PARSE se non è JSON o manca l'array "clients". */
dw_err dw_psn_parse_consoles(const char *json, size_t len, dw_psn_platform requested,
                             dw_psn_console *out, int max, int *n, int *total);

/* Ultimi 4 caratteri del DUID (minuscoli), "----" se manca. */
void dw_psn_console_tail(const dw_psn_console *c, char out[5]);

/* Stato in parole ("a riposo", "accesa", "spenta"...); NULL se non riconosciuto. */
const char *dw_psn_state_label(const char *state);

/* Scelta della console da riga di comando: "1".."99" = posizione nell'elenco (da 1),
 * 4 caratteri esadecimali = ultimi 4 del DUID. Ritorna l'indice (da 0) oppure
 * -1 = nessuna, -2 = più d'una (ultimi 4 uguali), -3 = scelta non valida. */
int dw_psn_select_console(const dw_psn_console *list, int n, const char *sel);

/* Scelta per nome (client della Vita: la PS5 registrata in casa si chiama come nell'elenco
 * PSN), fra le sole PS5 con Remote Play e identificativo valido: stesso nome senza badare
 * a maiuscole e spazi ai lati; senza nome uguale, l'unica PS5 utilizzabile dell'elenco.
 * Ritorna l'indice oppure -1 = nessuna, -2 = nessun nome uguale e più PS5 utilizzabili;
 * *by_name (può essere NULL) = trovata per nome. */
int dw_psn_select_console_by_name(const dw_psn_console *list, int n, const char *name, bool *by_name);

/* ------------------------------------------------------------ passo 2: server push */

/* Campo "fqdn" della risposta di /np/serveraddr, controllato con dw_psn_push_host_valid
 * (al nodo si manda il token: niente nomi fuori dal dominio di Sony). Un ":porta"
 * finale viene separato in *port (443 se assente). */
dw_err dw_psn_parse_push_server(const char *json, size_t len, char *host, size_t cap,
                                uint16_t *port);
/* Nome di host sintatticamente valido e dentro il dominio dei nodi push di Sony. */
bool dw_psn_push_host_valid(const char *host);

/* Secondi chiesti da Sony prima di riprovare (header X-PSN-RETRY-INTERVAL-*): -1 se
 * assente o non numerico. */
int dw_psn_parse_retry_seconds(const char *value);

/* ------------------------------------------------------------ passo 3: sessione */

#define DW_PSN_UUID_LEN 36
#define DW_PSN_SESSION_ID_MAX 64

/* UUID versione 4 casuale (pushContextId), minuscolo. */
dw_err dw_psn_make_uuid4(char out[DW_PSN_UUID_LEN + 1]);
bool dw_psn_uuid_valid(const char *s);

/* Corpo JSON di POST .../remotePlaySessions. Ritorna la lunghezza oppure -1. */
int dw_psn_session_body(const char *push_context_id, char *out, size_t cap);

typedef struct {
	char session_id[DW_PSN_SESSION_ID_MAX + 1]; /* identificativo: mai stampato */
	uint64_t account_id;                        /* identificativo: mai stampato */
	bool has_account_id;
	char fields[160];                           /* nomi dei campi della sessione, mai i valori */
} dw_psn_session;

/* Risposta della creazione: remotePlaySessions[0].sessionId (solo lettere, cifre e
 * '-') e members[0].accountId (numero o stringa di cifre). DW_ERR_INVALID se manca
 * l'ID della sessione o non è sicuro da mettere in un URL. */
dw_err dw_psn_parse_session(const char *json, size_t len, dw_psn_session *out);

/* Corpo JSON di POST .../commands con commandType "remotePlay" e initialParams
 * (JSON interno come stringa). console_duid in esadecimale (scritto minuscolo).
 * Ritorna la lunghezza oppure -1. Contiene identificativi: azzerarlo dopo l'uso. */
int dw_psn_start_body(const char *console_duid, uint64_t account_id, const char *session_id,
                      const uint8_t data1[16], const uint8_t data2[16], char *out, size_t cap);

/* ID account numerico dall'ID account in base64 (8 byte little-endian). */
dw_err dw_psn_user_id_from_account_b64(const char *b64, uint64_t *user_id);

/* ------------------------------------------------------------ notifiche push */

typedef enum {
	DW_PSN_PUSH_OTHER = 0,       /* JSON con un dataType non previsto (o senza) */
	DW_PSN_PUSH_NOT_JSON,
	DW_PSN_PUSH_SESSION_CREATED,
	DW_PSN_PUSH_MEMBER_CREATED,
	DW_PSN_PUSH_CUSTOM_DATA1,
	DW_PSN_PUSH_SESSION_MESSAGE,
	DW_PSN_PUSH_MEMBER_DELETED,
	DW_PSN_PUSH_SESSION_DELETED,
} dw_psn_push_kind;

typedef struct {
	dw_psn_push_kind kind;
	char data_type[96];       /* dataType se fatto solo di lettere, cifre e :._- (stampabile) */
	bool data_type_hidden;    /* c'era un dataType ma con altri caratteri: non copiato */
	char fields[160];         /* nomi dei campi di primo livello, mai i valori */
	char data_fields[160];    /* nomi dei campi di body.data, se è un oggetto */
	bool has_custom_data1;
	size_t custom_data1_len;
	char custom_data1[64];    /* segreto: mai stampato */
	bool has_member_duid;
	char member_duid[DW_PSN_CONSOLE_DUID_MAX + 1]; /* identificativo: solo per confronto */
	bool has_session_id;
	char session_id[DW_PSN_SESSION_ID_MAX + 1];   /* identificativo: solo per confronto */
} dw_psn_push_msg;

/* Classifica un messaggio del canale push (JSON). Non fallisce: un testo che non è
 * JSON dà DW_PSN_PUSH_NOT_JSON. */
void dw_psn_parse_push(const char *msg, size_t len, dw_psn_push_msg *out);
/* Nome breve in italiano del tipo, per lo schermo. */
const char *dw_psn_push_kind_name(dw_psn_push_kind k);

/* customData1: base64 di un testo che è a sua volta base64 di 16 byte (decodifica
 * tollerante come chiaki-ng: senza '=' finali, gruppo finale incompleto); il secondo
 * livello può dare fino a 4 byte in più (aggiornamento PSN di marzo 2026), ignorati.
 * Ripiego: 32 cifre esadecimali. */
typedef enum {
	DW_PSN_CD1_UNKNOWN = 0,
	DW_PSN_CD1_BASE64_TWICE,
	DW_PSN_CD1_HEX,
} dw_psn_cd1_form;
dw_err dw_psn_decode_custom_data1(const char *s, uint8_t out[16]);
/* Come sopra; form = forma riconosciuta, extra = byte in più ignorati. */
dw_err dw_psn_decode_custom_data1_ex(const char *s, uint8_t out[16], dw_psn_cd1_form *form, int *extra);

/* Forma di customData1 senza mostrarlo (diagnostica: tipi di carattere e lunghezze dei
 * due livelli di decodifica, mai i valori). */
typedef struct {
	size_t len;
	size_t hex_chars, b64_chars, pad_chars;
	int level1_bytes;        /* byte del primo livello base64, -1 se non decodificabile */
	bool level1_printable;   /* il primo livello è testo stampabile (quindi forse base64) */
	int level2_bytes;        /* byte del secondo livello, -1 se non decodificabile */
} dw_psn_cd1_shape;
void dw_psn_custom_data1_shape(const char *s, dw_psn_cd1_shape *sh);

/* Confronto di identificativi esadecimali senza distinguere maiuscole e minuscole. */
bool dw_psn_hex_id_equal(const char *a, const char *b);

/* Lista di nomi di campi "a, b, c" (da dw_json_list_keys) resa sicura da stampare:
 * i nomi che sembrano identificativi (tante cifre, esadecimale lungo, caratteri
 * strani) diventano "(?)". Modifica la lista sul posto. */
void dw_psn_sanitize_field_list(char *list);

#ifdef __cplusplus
}
#endif

#endif /* DW_PSN_RP_H */
