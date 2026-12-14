/* SPDX-License-Identifier: AGPL-3.0-or-later */
#include "dw/net.h"
#include "dw/log.h"

#include <stdio.h>
#include <string.h>

#if defined(_WIN32)
/* ---------------------------------------------------------------- Windows */
#include <windows.h>
#include <iphlpapi.h>
#include <stdlib.h>

int dw_net_broadcast_addrs(uint32_t *out, int max)
{
	ULONG size = 16 * 1024;
	IP_ADAPTER_ADDRESSES *list = NULL;
	const ULONG flags = GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST | GAA_FLAG_SKIP_DNS_SERVER;
	ULONG r = ERROR_BUFFER_OVERFLOW;
	for (int tries = 0; tries < 3 && r == ERROR_BUFFER_OVERFLOW; tries++) {
		free(list);
		list = (IP_ADAPTER_ADDRESSES *)malloc(size);
		if (!list)
			return 0;
		r = GetAdaptersAddresses(AF_INET, flags, NULL, list, &size);
	}
	int n = 0;
	if (r == NO_ERROR) {
		for (IP_ADAPTER_ADDRESSES *a = list; a && n < max; a = a->Next) {
			if (a->OperStatus != IfOperStatusUp || a->IfType == IF_TYPE_SOFTWARE_LOOPBACK)
				continue;
			for (IP_ADAPTER_UNICAST_ADDRESS *u = a->FirstUnicastAddress; u && n < max; u = u->Next) {
				if (!u->Address.lpSockaddr || u->Address.lpSockaddr->sa_family != AF_INET)
					continue;
				const struct sockaddr_in *sin = (const struct sockaddr_in *)u->Address.lpSockaddr;
				uint32_t ip = ntohl(sin->sin_addr.s_addr);
				if ((ip & 0xFFFF0000u) == 0xA9FE0000u) /* 169.254/16 link-local */
					continue;
				unsigned plen = u->OnLinkPrefixLength;
				if (plen == 0 || plen >= 31)
					continue;
				uint32_t mask = 0xFFFFFFFFu << (32u - plen);
				out[n++] = htonl(ip | ~mask);
			}
		}
	}
	free(list);
	return n;
}

dw_err dw_net_init(void)
{
	WSADATA wsa;
	int r = WSAStartup(MAKEWORD(2, 2), &wsa);
	if (r != 0) {
		DW_LOGE("WSAStartup fallita: %d", r);
		return DW_ERR_NETWORK;
	}
	return DW_OK;
}

void dw_net_shutdown(void) { WSACleanup(); }

void dw_sock_close(dw_socket s)
{
	if (s != INVALID_SOCKET)
		closesocket(s);
}

static int last_net_error(void) { return WSAGetLastError(); }

uint64_t dw_time_us(void)
{
	static LARGE_INTEGER freq;
	LARGE_INTEGER now;
	if (freq.QuadPart == 0)
		QueryPerformanceFrequency(&freq);
	QueryPerformanceCounter(&now);
	return (uint64_t)((now.QuadPart / freq.QuadPart) * 1000000ull +
	                  ((now.QuadPart % freq.QuadPart) * 1000000ull) / freq.QuadPart);
}

void dw_sleep_ms(unsigned ms) { Sleep(ms); }

#elif defined(__vita__)
/* ---------------------------------------------------------------- PS Vita
 * TODO(fase 3): verificare su hardware. Si usa lo strato BSD di newlib/VitaSDK
 * sopra sceNet; i timeout di ricezione via SO_RCVTIMEO. Per lo stream si
 * passerà a sceNetEpoll. */
#include <errno.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/kernel/threadmgr.h>
#include <psp2/net/net.h>
#include <psp2/net/netctl.h>
#include <psp2/sysmodule.h>
#include <stdlib.h>
#include <sys/select.h>
#include <sys/time.h>
#include <unistd.h>

/* Pool di sceNet: 2 MB (era 1 MB). Il buffer di ricezione dello stream arriva a 512 KB (il
 * tetto per socket di sceNet: 525312 byte rifiutati con ENOBUFS, uguale con il pool da 1 e
 * da 2 MB, OSSERVAZIONI 2026-12-09); se un giorno si riempisse tutto (thread fermo a lungo),
 * con le intestazioni dei pacchetti occuperebbe ~800 KB: con 2 MB agli altri socket (canale
 * ctrl, registro, PSN) ne resta più di 1 MB. In partita il pool resta quasi tutto libero. */
#define DW_VITA_NET_POOL (2 * 1024 * 1024)
static void *g_net_pool = NULL;
static bool g_net_owned = false;    /* sceNet inizializzato da noi */
static bool g_netctl_owned = false; /* sceNetCtl inizializzato da noi */

dw_err dw_net_init(void)
{
	if (sceSysmoduleLoadModule(SCE_SYSMODULE_NET) < 0)
		return DW_ERR_NETWORK;
	g_net_pool = malloc(DW_VITA_NET_POOL);
	if (!g_net_pool)
		return DW_ERR_NETWORK;
	SceNetInitParam p;
	p.memory = g_net_pool;
	p.size = DW_VITA_NET_POOL;
	p.flags = 0;
	int r = sceNetInit(&p);
	if (r == (int)SCE_NET_ERROR_EBUSY) {
		/* già inizializzato da altri: il nostro pool non viene usato */
		free(g_net_pool);
		g_net_pool = NULL;
		g_net_owned = false;
	} else if (r < 0) {
		DW_LOGE("sceNetInit fallita: 0x%08x", (unsigned)r);
		free(g_net_pool);
		g_net_pool = NULL;
		return DW_ERR_NETWORK;
	} else {
		g_net_owned = true;
	}
	r = sceNetCtlInit();
	g_netctl_owned = r >= 0;
	if (r < 0)
		DW_LOGD("sceNetCtlInit: 0x%08x (probabilmente già inizializzato)", (unsigned)r);
	return DW_OK;
}

void dw_net_shutdown(void)
{
	if (g_netctl_owned)
		sceNetCtlTerm();
	if (g_net_owned)
		sceNetTerm();
	free(g_net_pool);
	g_net_pool = NULL;
	g_net_owned = g_netctl_owned = false;
}

int dw_net_broadcast_addrs(uint32_t *out, int max)
{
	(void)out;
	(void)max;
	return 0; /* una sola interfaccia: basta 255.255.255.255 */
}

void dw_sock_close(dw_socket s)
{
	if (s >= 0)
		close(s);
}

static int last_net_error(void) { return errno; }

uint64_t dw_time_us(void) { return (uint64_t)sceKernelGetProcessTimeWide(); }
void dw_sleep_ms(unsigned ms) { sceKernelDelayThread(ms * 1000u); }

#else
/* ---------------------------------------------------------------- POSIX */
#include <errno.h>
#include <fcntl.h>
#include <ifaddrs.h>
#include <net/if.h>
#include <sys/select.h>
#include <time.h>
#include <unistd.h>

dw_err dw_net_init(void) { return DW_OK; }
void dw_net_shutdown(void) {}

int dw_net_broadcast_addrs(uint32_t *out, int max)
{
	struct ifaddrs *ifs = NULL;
	if (getifaddrs(&ifs) != 0)
		return 0;
	int n = 0;
	for (struct ifaddrs *i = ifs; i && n < max; i = i->ifa_next) {
		if (!i->ifa_addr || i->ifa_addr->sa_family != AF_INET || !i->ifa_broadaddr)
			continue;
		unsigned f = i->ifa_flags;
		if (!(f & IFF_UP) || !(f & IFF_BROADCAST) || (f & IFF_LOOPBACK))
			continue;
		out[n++] = ((const struct sockaddr_in *)i->ifa_broadaddr)->sin_addr.s_addr;
	}
	freeifaddrs(ifs);
	return n;
}

void dw_sock_close(dw_socket s)
{
	if (s >= 0)
		close(s);
}

static int last_net_error(void) { return errno; }

uint64_t dw_time_us(void)
{
	struct timespec ts;
	clock_gettime(CLOCK_MONOTONIC, &ts);
	return (uint64_t)ts.tv_sec * 1000000ull + (uint64_t)ts.tv_nsec / 1000ull;
}

void dw_sleep_ms(unsigned ms)
{
	struct timespec ts = {(time_t)(ms / 1000u), (long)(ms % 1000u) * 1000000L};
	nanosleep(&ts, NULL);
}
#endif

/* ------------------------------------------------------------ comune */

bool dw_sock_valid(dw_socket s) { return s != DW_INVALID_SOCKET; }

dw_socket dw_udp_open(void)
{
	dw_socket s = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
	if (s == DW_INVALID_SOCKET)
		DW_LOGE("socket UDP fallito: %d", last_net_error());
	return s;
}

dw_socket dw_tcp_open(void)
{
	dw_socket s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
	if (s == DW_INVALID_SOCKET)
		DW_LOGE("socket TCP fallito: %d", last_net_error());
	return s;
}

static dw_err set_int_opt(dw_socket s, int level, int opt, int val, const char *name)
{
	if (setsockopt(s, level, opt, (const char *)&val, sizeof(val)) != 0) {
		DW_LOGW("setsockopt %s fallito: %d", name, last_net_error());
		return DW_ERR_NETWORK;
	}
	return DW_OK;
}

dw_err dw_sock_set_broadcast(dw_socket s, bool on)
{
	return set_int_opt(s, SOL_SOCKET, SO_BROADCAST, on ? 1 : 0, "SO_BROADCAST");
}

dw_err dw_sock_set_reuseaddr(dw_socket s, bool on)
{
	return set_int_opt(s, SOL_SOCKET, SO_REUSEADDR, on ? 1 : 0, "SO_REUSEADDR");
}

dw_err dw_sock_set_rcvbuf(dw_socket s, int bytes)
{
	return set_int_opt(s, SOL_SOCKET, SO_RCVBUF, bytes, "SO_RCVBUF");
}

int dw_sock_get_rcvbuf(dw_socket s)
{
	int v = 0;
	dw_socklen len = (dw_socklen)sizeof(v);
	if (getsockopt(s, SOL_SOCKET, SO_RCVBUF, (char *)&v, &len) != 0)
		return -1;
	return v;
}

static bool try_rcvbuf(dw_socket s, int bytes, int *err)
{
	if (setsockopt(s, SOL_SOCKET, SO_RCVBUF, (const char *)&bytes, sizeof(bytes)) == 0)
		return true;
	*err = last_net_error();
	return false;
}

int dw_sock_set_rcvbuf_best(dw_socket s, int want, int *refused_from, int *err)
{
	*refused_from = 0;
	*err = 0;
	const int floor = 16 * 1024, step = 1024;
	if (want < floor)
		want = floor;
	if (try_rcvbuf(s, want, err)) {
		int got = dw_sock_get_rcvbuf(s);
		return got > 0 ? got : want;
	}
	/* a metà finché non viene accettato, poi a bisezione (a passi di 1 KB) fra
	 * l'ultimo rifiutato e il primo accettato: si trova il tetto esatto (una
	 * quindicina di setsockopt, una volta per partita) */
	int hi = want, lo = 0;
	for (int v = want / 2; v >= floor; v /= 2) {
		if (try_rcvbuf(s, v, err)) {
			lo = v;
			break;
		}
		hi = v;
	}
	if (!lo)
		return -1; /* rifiutato anche il minimo: resta quello di serie */
	while (hi - lo > step) {
		int mid = lo + (hi - lo) / 2;
		mid -= mid % step;
		if (mid <= lo)
			break;
		if (try_rcvbuf(s, mid, err))
			lo = mid;
		else
			hi = mid;
	}
	*refused_from = hi;
	if (!try_rcvbuf(s, lo, err)) /* l'ultimo tentativo può essere stato un rifiuto */
		return -1;
	int got = dw_sock_get_rcvbuf(s);
	return got > 0 ? got : lo;
}

#if !defined(_WIN32) && !defined(__vita__)
#include <sys/ioctl.h>
#endif

int dw_sock_pending(dw_socket s)
{
#if defined(_WIN32)
	u_long n = 0;
	return ioctlsocket(s, FIONREAD, &n) == 0 ? (int)n : -1;
#elif defined(__vita__)
	(void)s; /* TODO(fase 3): SO_RCVBUF / sceNetGetsockopt */
	return -1;
#else
	int n = 0;
	return ioctl(s, FIONREAD, &n) == 0 ? n : -1;
#endif
}

dw_err dw_sock_bind_any(dw_socket s, uint16_t port)
{
	struct sockaddr_in a;
	memset(&a, 0, sizeof(a));
	a.sin_family = AF_INET;
	a.sin_addr.s_addr = htonl(INADDR_ANY);
	a.sin_port = htons(port);
	if (bind(s, (struct sockaddr *)&a, sizeof(a)) != 0)
		return DW_ERR_NETWORK;
	return DW_OK;
}

uint16_t dw_sock_local_port(dw_socket s)
{
	struct sockaddr_in a;
	dw_socklen len = (dw_socklen)sizeof(a);
	memset(&a, 0, sizeof(a));
	if (getsockname(s, (struct sockaddr *)&a, &len) != 0)
		return 0;
	return ntohs(a.sin_port);
}

dw_err dw_addr_ipv4(const char *ip, uint16_t port, struct sockaddr_in *out)
{
	memset(out, 0, sizeof(*out));
	out->sin_family = AF_INET;
	out->sin_port = htons(port);
	if (inet_pton(AF_INET, ip, &out->sin_addr) != 1)
		return DW_ERR_INVALID;
	return DW_OK;
}

void dw_addr_to_str(const struct sockaddr_in *addr, char *out, size_t cap)
{
	if (!inet_ntop(AF_INET, (void *)&addr->sin_addr, out, (dw_socklen)cap) && cap > 0)
		out[0] = '\0';
}

#if !defined(_WIN32) && !defined(__vita__)
#include <netdb.h>
#endif

dw_err dw_net_resolve_ipv4(const char *host, uint16_t port, struct sockaddr_in *out)
{
	if (!host || !*host)
		return DW_ERR_INVALID;
	if (dw_addr_ipv4(host, port, out) == DW_OK)
		return DW_OK;
	char shown[128]; /* nei log il nome senza le etichette con l'IP (nodi push di Sony) */
	dw_host_for_log(host, shown, sizeof(shown));
#if defined(__vita__)
	/* Risolutore di sistema (sceNetResolver), uno per richiesta: si può chiamare da più
	 * thread. Il getaddrinfo di newlib non si usa: su Vita non è affidabile.
	 * Attesa per tentativo in µs: 2 s, 2 tentativi (revisione della tappa 1: con 5 s x 3
	 * l'attesa non interrompibile arrivava a ~15 s; una risposta DNS arriva in pochi ms,
	 * 9-13 ms misurati sulla Vita). La memoria la prende sceNet dal suo pool (NULL). */
	int rid = sceNetResolverCreate("dw_dns", NULL, 0);
	if (rid < 0) {
		DW_LOGE("risolutore dei nomi non disponibile (0x%08x)", (unsigned)rid);
		return DW_ERR_NETWORK;
	}
	SceNetInAddr a;
	memset(&a, 0, sizeof(a));
	int r = sceNetResolverStartNtoa(rid, host, &a, 2 * 1000 * 1000, 2, 0);
	sceNetResolverDestroy(rid);
	if (r < 0 || a.s_addr == 0) {
		DW_LOGE("indirizzo di %s non trovato (DNS, errore 0x%08x)", shown, (unsigned)r);
		return DW_ERR_NETWORK;
	}
	memset(out, 0, sizeof(*out));
	out->sin_family = AF_INET;
	out->sin_port = htons(port);
	out->sin_addr.s_addr = a.s_addr;
	memset(&a, 0, sizeof(a));
	return DW_OK;
#else
	struct addrinfo hints, *res = NULL;
	memset(&hints, 0, sizeof(hints));
	hints.ai_family = AF_INET; /* il Remote Play PS5 è solo IPv4 */
	int r = getaddrinfo(host, NULL, &hints, &res);
	if (r != 0 || !res) {
		DW_LOGE("indirizzo di %s non trovato (DNS, errore %d)", shown, r);
		return DW_ERR_NETWORK;
	}
	dw_err e = DW_ERR_NETWORK;
	for (struct addrinfo *a = res; a; a = a->ai_next) {
		if (a->ai_family == AF_INET && a->ai_addr && a->ai_addrlen >= sizeof(struct sockaddr_in)) {
			memcpy(out, a->ai_addr, sizeof(*out));
			out->sin_port = htons(port);
			e = DW_OK;
			break;
		}
	}
	freeaddrinfo(res);
	return e;
#endif
}

dw_err dw_net_local_ipv4_for(const struct sockaddr_in *dst, uint32_t *ip_be)
{
	dw_socket s = dw_udp_open();
	if (!dw_sock_valid(s))
		return DW_ERR_NETWORK;
	dw_err e = DW_ERR_NETWORK;
	if (connect(s, (const struct sockaddr *)dst, (dw_socklen)sizeof(*dst)) == 0) {
		struct sockaddr_in a;
		dw_socklen len = (dw_socklen)sizeof(a);
		memset(&a, 0, sizeof(a));
		if (getsockname(s, (struct sockaddr *)&a, &len) == 0 && a.sin_addr.s_addr != 0) {
			*ip_be = a.sin_addr.s_addr;
			e = DW_OK;
		}
	}
	dw_sock_close(s);
	return e;
}

int dw_sock_sendto(dw_socket s, const void *buf, size_t len, const struct sockaddr_in *to)
{
	int r = (int)sendto(s, (const char *)buf, (int)len, 0, (const struct sockaddr *)to,
	                    (dw_socklen)sizeof(*to));
	if (r < 0)
		DW_LOGD("sendto fallito: %d", last_net_error());
	return r;
}

/* Prepara l'attesa in lettura. Ritorna 1 se si può leggere, 0 se scade il timeout,
 * -1 su errore. Su Vita imposta SO_RCVTIMEO e ritorna sempre 1 (la recv stessa
 * scade con EAGAIN). */
static int wait_readable(dw_socket s, int timeout_ms)
{
#if defined(__vita__)
	/* TODO(fase 3): verificare la semantica di SO_RCVTIMEO su Vita. */
	struct timeval tv;
	int to = timeout_ms < 0 ? 0 : (timeout_ms == 0 ? 1 : timeout_ms);
	tv.tv_sec = to / 1000;
	tv.tv_usec = (to % 1000) * 1000;
	setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
	return 1;
#else
	if (timeout_ms < 0)
		return 1;
	fd_set rfds;
	FD_ZERO(&rfds);
	FD_SET(s, &rfds);
	struct timeval tv;
	tv.tv_sec = timeout_ms / 1000;
	tv.tv_usec = (timeout_ms % 1000) * 1000;
	/* il primo argomento è ignorato su Windows */
	int r = select((int)(s + 1), &rfds, NULL, NULL, &tv);
	if (r < 0)
		DW_LOGD("select fallita: %d", last_net_error());
	return r < 0 ? -1 : (r == 0 ? 0 : 1);
#endif
}

static bool err_would_block(void)
{
#if defined(_WIN32)
	int e = WSAGetLastError();
	return e == WSAEWOULDBLOCK || e == WSAETIMEDOUT;
#else
	return errno == EAGAIN || errno == EWOULDBLOCK;
#endif
}

void dw_sock_sblocca(dw_socket s)
{
	if (dw_sock_valid(s))
		shutdown(s, 2); /* lettura e scrittura: SHUT_RDWR, SD_BOTH */
}

bool dw_sock_vivo(dw_socket s)
{
	if (!dw_sock_valid(s))
		return false;
	char b;
#if defined(_WIN32)
	if (wait_readable(s, 0) <= 0)
		return true; /* niente da leggere, nemmeno un errore */
	int r = (int)recv(s, &b, 1, MSG_PEEK);
	if (r < 0 && WSAGetLastError() == WSAEMSGSIZE)
		return true; /* un datagramma più lungo di un byte */
#else
	int r = (int)recv(s, &b, 1, MSG_PEEK | MSG_DONTWAIT);
#endif
	return r > 0 || (r < 0 && err_would_block());
}

/* Connessione con attesa massima timeout_ms: connect non bloccante e select, poi il
 * socket torna bloccante. label va nei log al posto dell'indirizzo. cancel (può essere
 * NULL) si controlla almeno ogni 100 ms; *why (può essere NULL) riceve il motivo di un
 * fallimento: DW_ERR_TIMEOUT, DW_ERR_CANCELLED o DW_ERR_NETWORK. */
static dw_socket tcp_connect_wait(const struct sockaddr_in *addr, int timeout_ms, const char *label,
                                  bool (*cancel)(void *user), void *cancel_user, dw_err *why)
{
	if (why)
		*why = DW_ERR_NETWORK;
	dw_socket s = dw_tcp_open();
	if (!dw_sock_valid(s))
		return s;
#if defined(_WIN32)
	u_long nb = 1;
	ioctlsocket(s, FIONBIO, &nb);
#elif defined(__vita__)
	int nb = 1; /* SO_NONBLOCK = SCE_NET_SO_NBIO */
	setsockopt(s, SOL_SOCKET, SO_NONBLOCK, &nb, sizeof(nb));
#else
	int fl = fcntl(s, F_GETFL, 0);
	fcntl(s, F_SETFL, fl | O_NONBLOCK);
#endif
	int r = connect(s, (const struct sockaddr *)addr, (dw_socklen)sizeof(*addr));
	bool ok = r == 0;
	bool timed_out = false, cancelled = false;
	int soerr = 0;
	if (!ok) {
#if defined(_WIN32)
		bool pending = WSAGetLastError() == WSAEWOULDBLOCK;
#elif defined(__vita__)
		/* il codice di sceNet tradotto da newlib non è sicuro: decide select, con la
		 * conferma di getpeername qui sotto */
		bool pending = true;
#else
		bool pending = errno == EINPROGRESS;
#endif
		if (pending) {
			uint64_t deadline = dw_time_ms() + (uint64_t)(timeout_ms > 0 ? timeout_ms : 0);
			while (true) {
				uint64_t now = dw_time_ms();
				if (now >= deadline) {
					timed_out = true;
					break;
				}
				int wait = (int)(deadline - now);
				if (cancel && wait > 100)
					wait = 100; /* a fette: l'annullamento vale entro 100 ms */
				fd_set wfds, efds;
				FD_ZERO(&wfds);
				FD_ZERO(&efds);
				FD_SET(s, &wfds);
				FD_SET(s, &efds);
				struct timeval tv;
				tv.tv_sec = wait / 1000;
				tv.tv_usec = (wait % 1000) * 1000;
				r = select((int)(s + 1), NULL, &wfds, &efds, &tv);
				if (r == 0) {
					if (cancel && cancel(cancel_user)) {
						cancelled = true;
						break;
					}
					if (dw_select_early(r, dw_time_ms() - now, wait))
						dw_sleep_ms(10);
					continue;
				}
				if (r < 0) {
					soerr = last_net_error();
					break;
				}
				/* su Windows un rifiuto finisce in efds: si legge comunque SO_ERROR */
				dw_socklen sl = (dw_socklen)sizeof(soerr);
				getsockopt(s, SOL_SOCKET, SO_ERROR, (char *)&soerr, &sl);
				ok = FD_ISSET(s, &wfds) && soerr == 0;
#if defined(__vita__)
				/* revisione della tappa 1: sulla Vita una connect fallita subito (Wi-Fi giù,
				 * rete irraggiungibile) può risultare "scrivibile" con SO_ERROR 0. La
				 * connessione vale solo se c'è anche l'altro capo. */
				if (ok) {
					struct sockaddr_in peer;
					dw_socklen pl = (dw_socklen)sizeof(peer);
					if (FD_ISSET(s, &efds) || getpeername(s, (struct sockaddr *)&peer, &pl) != 0) {
						ok = false;
						soerr = last_net_error();
					}
				}
#endif
				break;
			}
		} else {
			soerr = last_net_error();
		}
	}
	if (!ok) {
		if (cancelled)
			DW_LOGD("connessione a %s annullata", label);
		else if (timed_out)
			DW_LOGE("connessione a %s scaduta dopo %d ms", label, timeout_ms);
		else
			DW_LOGE("connessione a %s rifiutata o fallita (errore %d)", label, soerr);
		if (why)
			*why = cancelled ? DW_ERR_CANCELLED : timed_out ? DW_ERR_TIMEOUT : DW_ERR_NETWORK;
		dw_sock_close(s);
		return DW_INVALID_SOCKET;
	}
#if defined(_WIN32)
	nb = 0;
	ioctlsocket(s, FIONBIO, &nb);
#elif defined(__vita__)
	nb = 0;
	setsockopt(s, SOL_SOCKET, SO_NONBLOCK, &nb, sizeof(nb));
#else
	fcntl(s, F_SETFL, fl);
#endif
	return s;
}

dw_socket dw_tcp_connect(const char *ip, uint16_t port, int timeout_ms)
{
	struct sockaddr_in addr;
	if (dw_addr_ipv4(ip, port, &addr) != DW_OK)
		return DW_INVALID_SOCKET;
#if defined(__vita__)
	/* In casa (console in LAN) resta la connect bloccante di sempre: provata a lungo.
	 * TODO(fase 3): passare anche qui a tcp_connect_wait dopo una prova in casa. */
	(void)timeout_ms;
	dw_socket s = dw_tcp_open();
	if (!dw_sock_valid(s))
		return s;
	if (connect(s, (struct sockaddr *)&addr, sizeof(addr)) != 0) {
		DW_LOGE("connessione a %s:%u fallita: %d", dw_log_ip(ip), port, last_net_error());
		dw_sock_close(s);
		return DW_INVALID_SOCKET;
	}
	return s;
#else
	char label[64];
	snprintf(label, sizeof(label), "%s:%u", dw_log_ip(ip), port);
	return tcp_connect_wait(&addr, timeout_ms, label, NULL, NULL, NULL);
#endif
}

dw_socket dw_tcp_connect_server(const struct sockaddr_in *addr, int timeout_ms, bool (*cancel)(void *user),
                                void *cancel_user, dw_err *why)
{
	if (why)
		*why = DW_ERR_INVALID;
	if (!addr)
		return DW_INVALID_SOCKET;
	char label[48];
	snprintf(label, sizeof(label), "un server (porta %u)", (unsigned)ntohs(addr->sin_port));
	return tcp_connect_wait(addr, timeout_ms, label, cancel, cancel_user, why);
}

/* Linux: niente SIGPIPE se la console ha chiuso la connessione (si riceve un
 * errore). Windows e Vita non generano il segnale. */
#if defined(MSG_NOSIGNAL) && !defined(__vita__)
#define DW_SEND_FLAGS MSG_NOSIGNAL
#else
#define DW_SEND_FLAGS 0
#endif

dw_err dw_sock_send_all(dw_socket s, const void *buf, size_t len)
{
	const char *p = (const char *)buf;
	while (len > 0) {
		int chunk = len > 65536 ? 65536 : (int)len;
		int r = (int)send(s, p, chunk, DW_SEND_FLAGS);
		if (r <= 0) {
			DW_LOGD("send fallita: %d", last_net_error());
			return DW_ERR_NETWORK;
		}
		p += r;
		len -= (size_t)r;
	}
	return DW_OK;
}

dw_socket dw_tcp_listen(uint16_t port, int backlog)
{
	dw_socket s = dw_tcp_open();
	if (!dw_sock_valid(s))
		return s;
	dw_sock_set_reuseaddr(s, true);
	if (dw_sock_bind_any(s, port) != DW_OK || listen(s, backlog) != 0) {
		DW_LOGE("ascolto sulla porta TCP %u fallito: %d", port, last_net_error());
		dw_sock_close(s);
		return DW_INVALID_SOCKET;
	}
	return s;
}

dw_socket dw_tcp_accept(dw_socket listener, struct sockaddr_in *from)
{
	struct sockaddr_in tmp;
	dw_socklen alen = (dw_socklen)sizeof(tmp);
	dw_socket c = accept(listener, (struct sockaddr *)&tmp, &alen);
	if (c != DW_INVALID_SOCKET && from)
		*from = tmp;
	return c;
}

int dw_sock_recv_timeout(dw_socket s, void *buf, size_t cap, int timeout_ms)
{
	int w = wait_readable(s, timeout_ms);
	if (w == 0)
		return DW_RECV_TIMEOUT;
	if (w < 0)
		return -1;
	int r = (int)recv(s, (char *)buf, (int)cap, 0);
	if (r < 0) {
		if (err_would_block())
			return DW_RECV_TIMEOUT;
		DW_LOGD("recv fallita: %d", last_net_error());
		return -1;
	}
	return r;
}

int dw_sock_recvfrom_timeout(dw_socket s, void *buf, size_t cap, struct sockaddr_in *from,
                             int timeout_ms)
{
	int w = wait_readable(s, timeout_ms);
	if (w <= 0)
		return w;
	struct sockaddr_in tmp;
	dw_socklen alen = (dw_socklen)sizeof(tmp);
	int r = (int)recvfrom(s, (char *)buf, (int)cap, 0, (struct sockaddr *)&tmp, &alen);
	if (r < 0) {
#if defined(__vita__)
		if (errno == EAGAIN || errno == EWOULDBLOCK)
			return 0;
#elif defined(_WIN32)
		/* Windows segnala su UDP l'ICMP "port unreachable" (WSAECONNRESET), il TTL
		 * scaduto (WSAENETRESET) e un datagramma più grande del buffer (WSAEMSGSIZE,
		 * che chiunque in LAN può mandare): si scarta il datagramma e basta. */
		int werr = WSAGetLastError();
		if (werr == WSAECONNRESET || werr == WSAENETRESET || werr == WSAEMSGSIZE)
			return 0;
#endif
		DW_LOGD("recvfrom fallita: %d", last_net_error());
		return -1;
	}
	if (from)
		*from = tmp;
	return r;
}
