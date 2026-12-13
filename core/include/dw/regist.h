/* SPDX-License-Identifier: AGPL-3.0-or-later
 * Dreamware — registrazione con PIN (abbinamento una tantum con la PS5).
 *
 *  1. probe UDP "SRC3" (+NUL) verso la console:9295, risposta "RES3"
 *     (solo mentre sulla console è aperta la schermata "Collega dispositivo")
 *  2. POST TCP :9295 /sie/ps5/rp/sess/rgst: 480 byte di riempitivo
 *     con dentro il nonce offuscato, poi il testo interno cifrato (Client-Type +
 *     Np-AccountId) — il PIN non viaggia mai: entra nella chiave AES
 *  3. risposta cifrata con lo stesso contesto, contatore 0: RegistKey, RP-Key, MAC
 *
 * Riferimento: reports/Ricerca client Remote Play Vita.md, "Registrazione con PIN".
 */
#ifndef DW_REGIST_H
#define DW_REGIST_H

#include "dw/common.h"
#include "dw/rpcrypt.h"
#include "dw/rudp.h"

#ifdef __cplusplus
extern "C" {
#endif

#define DW_REGIST_PORT 9295
#define DW_PSN_ACCOUNT_ID_SIZE 8
#define DW_REGIST_PADDING_SIZE 0x1E0

/* Codici RP-Application-Reason noti */
#define DW_RP_REASON_REGIST_FAILED 0x80108b09u /* PIN errato o scaduto */
#define DW_RP_REASON_INVALID_PSN_ID 0x80108b02u
#define DW_RP_REASON_IN_USE 0x80108b10u
#define DW_RP_REASON_CRASH 0x80108b15u
#define DW_RP_REASON_RP_VERSION 0x80108b11u
#define DW_RP_REASON_UNKNOWN 0x80108bffu

const char *dw_rp_reason_str(uint32_t reason);

/* Dati da conservare per ogni console (meno di 100 byte utili). */
typedef struct {
	dw_target target;
	char host_addr[46];
	char regist_key_hex[33];  /* come inviata dalla console (serve per wake e init) */
	uint8_t regist_key[16];   /* decodificata, riempita con zeri */
	uint8_t rp_key[16];       /* "morning": chiave per il cifrario di sessione */
	uint8_t mac[6];
	char nickname[64];
	uint32_t key_type;
} dw_registration;

/* ID account PSN: base64 di 8 byte (12 caratteri). */
dw_err dw_account_id_parse(const char *b64, uint8_t out[DW_PSN_ACCOUNT_ID_SIZE]);

/* PIN: esattamente 8 cifre. */
dw_err dw_regist_parse_pin(const char *s, uint32_t *pin);

/* --- Funzioni pure (testabili senza rete) --- */

/* Corpo della richiesta. crypt viene inizializzato e serve poi per la risposta. */
dw_err dw_regist_build_payload(dw_target target, const uint8_t ambassador[16],
                               const char *account_id_b64, uint32_t pin, uint8_t *buf,
                               size_t cap, size_t *len, dw_rpcrypt *crypt);

/* Corpo della registrazione PSN senza PIN (gioco fuori casa, passo 5): stesso schema,
 * ma la chiave nasce da customData1 (della console), data1 e data2 (nostri, mandati con
 * il comando di avvio) e l'ambassador è offuscato con la variante PSN. */
dw_err dw_regist_build_payload_psn(dw_target target, const uint8_t ambassador[16],
                                   const char *account_id_b64, const uint8_t custom_data1[16],
                                   const uint8_t data1[16], const uint8_t data2[16], uint8_t *buf,
                                   size_t cap, size_t *len, dw_rpcrypt *crypt);

/* Intestazione HTTP della richiesta; ritorna la lunghezza o -1. */
int dw_regist_build_header(char *buf, size_t cap, dw_target target, size_t payload_len);
/* Come sopra con l'header HOST indicato (la registrazione PSN mette l'IP locale). */
int dw_regist_build_header_host(char *buf, size_t cap, dw_target target, size_t payload_len,
                                const char *host);

/* Decifra (in place) e interpreta il corpo della risposta. */
dw_err dw_regist_parse_payload(const dw_rpcrypt *crypt, dw_target target, uint8_t *body,
                               size_t len, dw_registration *out);

/* --- Rete --- */

/* Corpo della risposta 200, decifrato (contiene i segreti). Solo per dwcli, che lo salva sul PC di chi sviluppa: sulla
 * PSVITA non si conserva e non si scrive mai. */
typedef struct {
	uint8_t data[4096]; /* come il buffer di ricezione */
	size_t len; /* 0 = la console non ha risposto 200 */
} dw_regist_raw;

/* Esegue la registrazione completa. *reason riceve RP-Application-Reason se la
 * console rifiuta (può essere NULL). raw (può essere NULL) riceve il corpo
 * decifrato appena la console risponde 200, anche se poi l'interpretazione
 * fallisce; senza raw la copia decifrata si azzera e basta. Accettata dalla
 * console ma non interpretata: DW_ERR_PARSE (serve un PIN nuovo). */
dw_err dw_regist_run(const char *host_ip, dw_target target, const char *account_id_b64,
                     uint32_t pin, dw_registration *out, uint32_t *reason, dw_regist_raw *raw);

/* Registrazione PSN dentro RUDP sul canale CTRL aperto dal holepunch: INIT/COOKIE,
 * richiesta (intestazione + corpo in un solo messaggio), risposta, ACK/FINISH. Si fa a
 * ogni connessione fuori casa e dà RegistKey e RP-Key nuove, che sostituiscono quelle
 * della registrazione di casa (out è solo in memoria: host_addr resta vuoto).
 * local_ip = IP locale del client (header HOST). info (può essere NULL) riceve tempi
 * ed esito senza contenuti. */
typedef struct {
	uint32_t handshake_ms;  /* INIT + COOKIE */
	uint32_t response_ms;   /* risposta HTTP ricevuta (dall'inizio) */
	uint32_t total_ms;
	int status;             /* codice HTTP della console, 0 se nessuna risposta */
	bool finish_ok;
} dw_regist_psn_info;

dw_err dw_regist_psn_run(dw_rudp *r, dw_target target, const char *local_ip,
                         const char *account_id_b64, const uint8_t custom_data1[16],
                         const uint8_t data1[16], const uint8_t data2[16], dw_registration *out,
                         uint32_t *reason, dw_regist_psn_info *info);

/* --- Persistenza (testo "chiave=valore", una riga ciascuna) --- */
int dw_registration_to_text(const dw_registration *r, char *buf, size_t cap);
dw_err dw_registration_from_text(const char *text, size_t len, dw_registration *out);

#ifdef __cplusplus
}
#endif

#endif /* DW_REGIST_H */
