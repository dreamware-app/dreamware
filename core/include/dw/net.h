/* SPDX-License-Identifier: AGPL-3.0-or-later
 * Dreamware — livello piattaforma: socket e tempo.
 * Nasconde le differenze tra Windows (Winsock), POSIX e PS Vita (sceNet via newlib).
 */
#ifndef DW_NET_H
#define DW_NET_H

#include "dw/common.h"

#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
typedef SOCKET dw_socket;
typedef int dw_socklen;
#define DW_INVALID_SOCKET INVALID_SOCKET
#else
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <sys/types.h>
typedef int dw_socket;
typedef socklen_t dw_socklen;
#define DW_INVALID_SOCKET (-1)
#endif

#ifdef __cplusplus
extern "C" {
#endif

/* Da chiamare una volta all'avvio (WSAStartup su Windows, sceNetInit su Vita). */
dw_err dw_net_init(void);
void dw_net_shutdown(void);

dw_socket dw_udp_open(void);
dw_socket dw_tcp_open(void);
void dw_sock_close(dw_socket s);
bool dw_sock_valid(dw_socket s);

dw_err dw_sock_set_broadcast(dw_socket s, bool on);
dw_err dw_sock_set_reuseaddr(dw_socket s, bool on);
/* Dimensione buffer di ricezione del kernel (importante per lo stream: troppo
 * piccolo -> perdite quando il thread che legge è occupato; la latenza non cambia
 * finché chi legge è più veloce di chi manda, perché la coda si svuota subito:
 * vedi dw_stream.rx_run_max). */
dw_err dw_sock_set_rcvbuf(dw_socket s, int bytes);
/* Buffer di ricezione in uso (getsockopt), -1 se non leggibile. */
int dw_sock_get_rcvbuf(dw_socket s);
/* Il buffer più grande accettato fra want e 16 KB: prima want, poi a metà finché il
 * sistema accetta, poi a bisezione (passi di 1 KB) fino al tetto esatto. Ritorna il
 * valore riletto (o quello accettato se non si rilegge), -1 se nessuno è accettato
 * (resta quello di serie). *refused_from = il più piccolo rifiutato (0 se want è
 * stato accettato), *err = errore dell'ultimo rifiuto. */
int dw_sock_set_rcvbuf_best(dw_socket s, int want, int *refused_from, int *err);
/* Byte arrivati e non ancora letti nel buffer di ricezione (diagnostica
 * dell'arretrato); -1 se non disponibile. */
int dw_sock_pending(dw_socket s);

/* Bind su 0.0.0.0:port (port 0 = qualsiasi). */
dw_err dw_sock_bind_any(dw_socket s, uint16_t port);
/* Porta locale effettiva dopo il bind. */
uint16_t dw_sock_local_port(dw_socket s);

/* Indirizzi di broadcast diretti (addr | ~mask) delle interfacce IPv4 attive, in
 * network byte order. Serve su PC con più schede di rete: Windows invia il
 * broadcast 255.255.255.255 da una sola interfaccia. Sulla Vita (una sola
 * interfaccia Wi-Fi) ritorna 0. Ritorna il numero di indirizzi scritti. */
int dw_net_broadcast_addrs(uint32_t *out, int max);

/* Indirizzo IPv4 da stringa "a.b.c.d". */
dw_err dw_addr_ipv4(const char *ip, uint16_t port, struct sockaddr_in *out);
void dw_addr_to_str(const struct sockaddr_in *addr, char *out, size_t cap);

/* Nome (o "a.b.c.d") -> indirizzo IPv4 con la porta indicata. PC: getaddrinfo.
 * Vita: sceNetResolver (2 s per tentativo, 2 tentativi: al massimo ~4 s, non
 * interrompibili). Blocca: non dal thread dell'interfaccia. Nei log mai l'indirizzo
 * trovato. */
dw_err dw_net_resolve_ipv4(const char *host, uint16_t port, struct sockaddr_in *out);
/* IP locale (network byte order) che il sistema userebbe per raggiungere dst:
 * socket UDP "connesso", nessun pacchetto inviato. */
dw_err dw_net_local_ipv4_for(const struct sockaddr_in *dst, uint32_t *ip_be);

/* Ritorna i byte inviati oppure -1. */
int dw_sock_sendto(dw_socket s, const void *buf, size_t len, const struct sockaddr_in *to);

/* Attende fino a timeout_ms (0 = non blocca, <0 = infinito) e riceve un datagramma.
 * Ritorna i byte ricevuti, 0 se scade il timeout, -1 su errore. */
int dw_sock_recvfrom_timeout(dw_socket s, void *buf, size_t cap, struct sockaddr_in *from,
                             int timeout_ms);

/* Il socket risponde ancora? Guarda senza leggere e senza aspettare: true se è vivo, con o senza dati da leggere, false se
 * ha un errore o se l'altro capo ha chiuso. Sulla Vita, dopo uno standby vero, qualunque lettura può restare ferma finché
 * il Wi-Fi non torna (5,4 s misurati il 2026-12-14), anche questa: lì si chiama da un thread a parte. */
bool dw_sock_vivo(dw_socket s);
/* Fa tornare con un errore chi sta leggendo da questo socket TCP in un altro thread. Il socket resta da chiudere. */
void dw_sock_sblocca(dw_socket s);

/* --- TCP --- */

/* Connessione con timeout. Ritorna DW_INVALID_SOCKET in caso di errore.
 * Sulla Vita il timeout per ora non vale (connect bloccante, provata in casa). */
dw_socket dw_tcp_connect(const char *ip, uint16_t port, int timeout_ms);
/* Connessione a un server su Internet (PSN): attesa massima timeout_ms anche sulla
 * Vita (connect non bloccante) e nei log nessun indirizzo, solo la porta.
 * cancel (può essere NULL) si controlla almeno ogni 100 ms. In caso di errore *why (può
 * essere NULL) dice perché: DW_ERR_TIMEOUT (scaduta), DW_ERR_CANCELLED (annullata),
 * DW_ERR_NETWORK (rifiutata o rete irraggiungibile). */
dw_socket dw_tcp_connect_server(const struct sockaddr_in *addr, int timeout_ms, bool (*cancel)(void *user),
                                void *cancel_user, dw_err *why);
/* Invia tutto il buffer. */
dw_err dw_sock_send_all(dw_socket s, const void *buf, size_t len);

/* Socket TCP in ascolto su 0.0.0.0:port. Ritorna DW_INVALID_SOCKET in caso di errore. */
dw_socket dw_tcp_listen(uint16_t port, int backlog);
/* Accetta una connessione (bloccante). from può essere NULL. */
dw_socket dw_tcp_accept(dw_socket listener, struct sockaddr_in *from);

#define DW_RECV_TIMEOUT (-2)
/* Riceve fino a cap byte attendendo al massimo timeout_ms.
 * Ritorna >0 byte ricevuti, 0 se il peer ha chiuso, DW_RECV_TIMEOUT, -1 su errore. */
int dw_sock_recv_timeout(dw_socket s, void *buf, size_t cap, int timeout_ms);

/* Una select che torna 0 molto prima della sua attesa (ms = quanto è durata). Succede con quella di VitaSDK: un evento
 * EPOLLHUP la sveglia, ma non lo riporta a nessuno. Chi ricomincia subito girerebbe a vuoto: ci vuole una pausa. */
static inline bool dw_select_early(int r, uint64_t ms, int wait_ms)
{
	return r == 0 && wait_ms > 0 && ms < (uint64_t)wait_ms / 2;
}

/* Tempo monotono. */
uint64_t dw_time_us(void);
static inline uint64_t dw_time_ms(void) { return dw_time_us() / 1000u; }
void dw_sleep_ms(unsigned ms);

#ifdef __cplusplus
}
#endif

#endif /* DW_NET_H */
