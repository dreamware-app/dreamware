/* SPDX-License-Identifier: AGPL-3.0-or-later
 * Dreamware — STUN (RFC 5389), scritto da zero sulla RFC: Binding Request, lettura
 * dell'indirizzo pubblico (XOR-MAPPED-ADDRESS o MAPPED-ADDRESS) e prova del tipo di
 * NAT ("che rete è questa?", passo 0b del gioco fuori casa).
 * Gli indirizzi IPv4 e le porte di questo modulo sono nell'ordine dell'host.
 */
#ifndef DW_STUN_H
#define DW_STUN_H

#include "dw/common.h"
#include "dw/net.h"

#ifdef __cplusplus
extern "C" {
#endif

#define DW_STUN_HEADER_SIZE 20
#define DW_STUN_TID_SIZE 12
#define DW_STUN_MAGIC_COOKIE 0x2112A442u

#define DW_STUN_BINDING_REQUEST 0x0001
#define DW_STUN_BINDING_SUCCESS 0x0101
#define DW_STUN_BINDING_ERROR 0x0111

#define DW_STUN_ATTR_MAPPED_ADDRESS 0x0001
#define DW_STUN_ATTR_ERROR_CODE 0x0009
#define DW_STUN_ATTR_XOR_MAPPED_ADDRESS 0x0020

/* Binding Request senza attributi (20 byte). Ritorna i byte scritti, 0 se cap < 20. */
size_t dw_stun_build_binding_request(const uint8_t tid[DW_STUN_TID_SIZE], uint8_t *out, size_t cap);

typedef struct {
	uint16_t type;
	uint8_t tid[DW_STUN_TID_SIZE];
	bool has_mapped;     /* indirizzo IPv4 mappato presente */
	bool from_xor;       /* letto da XOR-MAPPED-ADDRESS (altrimenti MAPPED-ADDRESS) */
	uint32_t mapped_ip;
	uint16_t mapped_port;
	int error_code;      /* ERROR-CODE (es. 400), 0 se assente */
} dw_stun_message;

/* Legge un messaggio STUN. DW_ERR_PARSE se non è STUN RFC 5389 (cookie, lunghezze,
 * attributi fuori dai limiti). Gli attributi sconosciuti vengono ignorati. */
dw_err dw_stun_parse(const uint8_t *buf, size_t len, dw_stun_message *out);

/* Binding Request da s verso server, con ritrasmissioni (RTO 500 ms raddoppiato, come
 * RFC 5389 7.2.1) fino a timeout_ms. Accetta solo la risposta con lo stesso ID di
 * transazione, arrivata dall'indirizzo del server.
 * DW_OK, DW_ERR_TIMEOUT, DW_ERR_REFUSED (risposta di errore), DW_ERR_NETWORK. */
dw_err dw_stun_query(dw_socket s, const struct sockaddr_in *server, int timeout_ms,
                     uint32_t *mapped_ip, uint16_t *mapped_port);
/* Come dw_stun_query, ma se idle non è NULL lo chiama ogni ~100 ms di attesa (per servire
 * altri canali, per esempio il ctrl aperto durante il punch DATA). Se idle risponde true
 * la richiesta finisce subito con DW_ERR_CANCELLED; altrimenti il tetto resta timeout_ms. */
dw_err dw_stun_query_idle(dw_socket s, const struct sockaddr_in *server, int timeout_ms,
                          bool (*idle)(void *user), void *user, uint32_t *mapped_ip, uint16_t *mapped_port);

/* ---- server STUN pubblici noti ----
 * Di gestori diversi (note research_notes/Gioco fuori casa/nat_e_reti.md, par. 1): li
 * usano 'dwcli nat' e i candidati del holepunch (psn_connect.c). */
int dw_stun_default_count(void);
/* Nome del server i (0..count-1) e porta; NULL se i è fuori dall'elenco. */
const char *dw_stun_default_host(int i, uint16_t *port);
/* Risolve (DNS) i server noti in ordine, fino a max indirizzi. cancel (può essere NULL)
 * si controlla prima di ogni nome: se risponde true si smette. Ritorna gli indirizzi
 * scritti. Blocca (DNS): non dal thread dell'interfaccia. */
int dw_stun_resolve_defaults(struct sockaddr_in *out, int max, bool (*cancel)(void *user), void *user);

/* ---- classificazione degli indirizzi ---- */

typedef enum {
	DW_IP_PUBLIC = 0,
	DW_IP_PRIVATE,    /* 10/8, 172.16/12, 192.168/16 */
	DW_IP_CGNAT,      /* 100.64.0.0/10 (RFC 6598) */
	DW_IP_LOOPBACK,   /* 127/8 */
	DW_IP_LINK_LOCAL, /* 169.254/16 */
	DW_IP_SPECIAL,    /* 0/8, multicast, riservati */
} dw_ip_class;

dw_ip_class dw_ipv4_class(uint32_t ip);
const char *dw_ip_class_str(dw_ip_class c);
/* Solo i primi due numeri: "93.45.x.x" (l'indirizzo pubblico completo non si stampa). */
void dw_ipv4_prefix2(uint32_t ip, char *out, size_t cap);

/* ---- tipo di NAT: 2 porte locali x 2 server STUN ---- */

typedef enum {
	DW_NAT_UNKNOWN = 0,  /* risposte insufficienti per decidere */
	DW_NAT_BLOCKED,      /* nessuna risposta: UDP bloccato o server irraggiungibili */
	DW_NAT_NONE,         /* indirizzo e porta pubblici = locali: nessun NAT */
	DW_NAT_EASY,         /* stessa porta pubblica per ogni destinazione ("a cono") */
	DW_NAT_SYMMETRIC,    /* porta o IP pubblico diversi per destinazioni diverse */
	DW_NAT_INCONSISTENT, /* le due porte locali danno risultati diversi */
} dw_nat_type;

typedef struct {
	bool ok;
	uint32_t ip;
	uint16_t port;
} dw_stun_mapping;

typedef struct {
	uint32_t local_ip;          /* IP locale verso Internet, 0 se ignoto */
	uint16_t local_port[2];     /* porte locali dei due socket */
	dw_stun_mapping map[2][2];  /* [porta locale][server] */
} dw_nat_probe;

typedef struct {
	dw_nat_type type;
	int responses;          /* risposte ricevute, 0..4 */
	uint32_t public_ip;     /* primo indirizzo pubblico visto, 0 se nessuno */
	bool multiple_ips;      /* indirizzi pubblici diversi per destinazioni diverse */
	int preserved;          /* risposte con porta pubblica = porta locale */
	int port_delta[2];      /* porta(server 2) - porta(server 1), per porta locale */
	bool delta_known[2];
	bool sequential;        /* simmetrico con passi piccoli (1..16): porte in sequenza */
} dw_nat_result;

void dw_nat_classify(const dw_nat_probe *p, dw_nat_result *r);
const char *dw_nat_type_str(dw_nat_type t);

#ifdef __cplusplus
}
#endif

#endif /* DW_STUN_H */
