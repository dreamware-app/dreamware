/* SPDX-License-Identifier: AGPL-3.0-or-later
 * Dreamware — connessione a una console registrata, uguale per PC e Vita:
 *  1. discovery all'indirizzo: deve rispondere la console del .dwreg (stesso
 *     MAC) e deve essere una PS5 supportata;
 *  2. se è in riposo e il wake è richiesto: un WAKEUP al secondo (come
 *     chiaki-ng) finché non risulta accesa;
 *  3. sessione (init HTTP + canale ctrl) e attesa dell'ID di sessione (con un
 *     ID di ripiego se non arriva, come chiaki-ng).
 * opts.cancel, se c'è, si controlla durante l'attesa dell'accensione e dell'ID di
 * sessione; la discovery iniziale (2 s) e l'avvio della sessione (init + ctrl,
 * ~10 s nel caso peggiore realistico) non sono interrompibili.
 *
 * Console messa a riposo da poco (opts.wake_blind): mentre scende a riposo la PS5
 * per un po' non risponde alla discovery (buchi misurati da 0 a 8 s e da 18 a 45 s
 * dopo il GOTO_BED, OSSERVAZIONI 2026-12-09). Se non risponde al punto 1 si manda
 * lo stesso un WAKEUP al secondo all'indirizzo registrato e si aspetta che risponda
 * accesa; MAC e modello si controllano appena risponde. Solo il chiamante sa se la
 * console è stata messa a riposo da poco e sulla stessa rete (dw_bed_memo qui sotto).
 */
#ifndef DW_CONNECT_H
#define DW_CONNECT_H

#include "dw/common.h"
#include "dw/discovery.h"
#include "dw/regist.h"
#include "dw/session.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
	DW_CONNECT_OK = 0,
	DW_CONNECT_NO_REPLY,      /* nessuna risposta alla discovery */
	DW_CONNECT_WRONG_CONSOLE, /* risponde un'altra console (MAC diverso) */
	DW_CONNECT_UNSUPPORTED,   /* non è una PS5 supportata */
	DW_CONNECT_STANDBY,       /* in riposo e wake non richiesto */
	DW_CONNECT_WAKE_FAILED,   /* non si è accesa in tempo */
	DW_CONNECT_BAD_REGIST_KEY, /* RegistKey non convertibile nella credenziale del wake */
	DW_CONNECT_SESSION,       /* avvio della sessione fallito (vedi reason) */
	DW_CONNECT_CTRL,          /* canale ctrl caduto prima dell'ID di sessione */
	DW_CONNECT_CANCELLED,
} dw_connect_status;

typedef struct {
	bool wake;                     /* accende la console se è in riposo */
	bool wake_blind;               /* messa a riposo da poco: WAKEUP anche se non risponde (vedi sopra) */
	unsigned wake_timeout_ms;      /* attesa dell'accensione (25 s) */
	unsigned session_id_timeout_ms; /* attesa dell'ID di sessione (10 s) */
	bool (*cancel)(void *user);    /* true = interrompi (vedi sopra quando si controlla) */
	void *cancel_user;
} dw_connect_opts;

typedef struct {
	dw_connect_status status;
	dw_err err;              /* errore del passo fallito */
	uint32_t reason;         /* RP-Application-Reason dell'init, se c'è */
	dw_discovery_host host;  /* ultima risposta della discovery */
	bool woke;               /* era in riposo ed è stata accesa */
	bool blind;              /* wake_blind: la discovery iniziale non aveva risposto */
	uint32_t wake_ms;        /* tempo di accensione */
	uint32_t first_reply_ms; /* blind: prima risposta della discovery dall'inizio dell'attesa (0 = nessuna) */
} dw_connect_result;

void dw_connect_opts_default(dw_connect_opts *o);

/* --- Console messa a riposo da noi (funzioni pure, testabili) ---
 * Dopo un GOTO_BED confermato si ricorda quale console, quando e su quale rete
 * (identità della rete data dal chiamante, per esempio SSID e gateway: mai nei
 * log). Una partita con la stessa console, sulla stessa rete ed entro
 * DW_BED_RECENT_MS usa il percorso di casa con wake_blind invece di cercarla e
 * passare a Internet. 3 minuti: la discesa a riposo misurata dura fino a ~45-60 s
 * (poi la PS5 risponde "rest mode" stabile e la ricerca normale la vede); il
 * margine copre chi riprende dopo un paio di minuti, ma una console sparita davvero
 * (spina staccata, portata altrove) torna presto alla regola di sempre. */
#define DW_BED_RECENT_MS (3u * 60u * 1000u)
#define DW_BED_NET_MAX 64

typedef struct {
	bool valid;
	uint8_t mac[6];
	uint64_t at_ms;            /* istante del GOTO_BED confermato */
	char net[DW_BED_NET_MAX];  /* identità della rete di allora */
} dw_bed_memo;

/* Ricorda il riposo (net vuota o NULL: niente da ricordare, la memo si svuota). */
void dw_bed_memo_set(dw_bed_memo *m, const uint8_t mac[6], const char *net, uint64_t now_ms);
/* Stessa console, stessa rete (non vuota) e non oltre DW_BED_RECENT_MS: true e, se
 * ago_ms non è NULL, da quanto. */
bool dw_bed_memo_recent(const dw_bed_memo *m, const uint8_t mac[6], const char *net, uint64_t now_ms,
                        uint64_t *ago_ms);
/* Connette la sessione s alla console reg all'indirizzo addr (NULL = quello
 * registrato). DW_OK con s pronta per dw_stream_start, altrimenti r->status
 * dice il passo fallito e la sessione non è aperta (chiusa, o mai avviata se il
 * fallimento è precedente a dw_session_start). */
dw_err dw_connect(dw_session *s, const dw_registration *reg, const char *addr, const dw_connect_opts *o,
                  dw_connect_result *r);
const char *dw_connect_status_str(dw_connect_status st);

#ifdef __cplusplus
}
#endif

#endif /* DW_CONNECT_H */
