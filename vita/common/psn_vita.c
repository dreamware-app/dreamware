/* SPDX-License-Identifier: AGPL-3.0-or-later
 * Account PSN sulla Vita: file dei token, accesso con il codice e rinnovo in un thread,
 * callback dei token per la sequenza PSN (vedi psn_vita.h). Nel registro solo esiti,
 * codici HTTP e tempi: mai token, codici, duid o ID account.
 */
#include "psn_vita.h"

#include "dw/log.h"
#include "dw/thread.h"
#include "tls_vita.h"

#include <psp2/io/fcntl.h>
#include <psp2/io/stat.h>
#include <psp2/kernel/threadmgr.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define TOKEN_TMP DWP_TOKEN_FILE ".tmp"
#define TEXT_CAP (2 * DW_PSN_TOKEN_MAX + 4096)

static SceKernelLwMutexWork g_mtx;
static bool g_init;
static volatile int g_state = DWP_NONE;

static dw_thread *g_refresh_th;
static volatile int g_refresh_running;
static volatile int g_refresh_status = DW_PSN_AUTH_OK;
static volatile int g_refreshed; /* almeno un rinnovo finito */
static volatile int g_rejected_notice;

static dw_thread *g_login_th;
static volatile int g_login_running;
static struct {
	char code[DW_PSN_CODE_MAX];
	char duid[DW_PSN_DUID_LEN + 1];
	dwp_login_result res;
	bool ready; /* esito da consegnare */
} L;

static void lock(void) { sceKernelLockLwMutex(&g_mtx, 1, NULL); }
static void unlock(void) { sceKernelUnlockLwMutex(&g_mtx, 1); }

/* ------------------------------------------------------------ file */

static dw_err load_path(const char *path, dw_psn_tokens *t)
{
	char *buf = (char *)malloc(TEXT_CAP);
	if (!buf)
		return DW_ERR_BUFFER;
	dw_err e = DW_ERR_INVALID; /* file assente */
	SceUID fd = sceIoOpen(path, SCE_O_RDONLY, 0);
	if (fd >= 0) {
		int n = sceIoRead(fd, buf, TEXT_CAP - 1);
		sceIoClose(fd);
		if (n > 0 && n < TEXT_CAP - 1) {
			buf[n] = '\0';
			e = dw_psn_tokens_from_text(buf, (size_t)n, t);
		} else {
			e = DW_ERR_PARSE;
		}
	}
	dw_psn_wipe(buf, TEXT_CAP);
	free(buf);
	return e;
}

/* il file vero, oppure il temporaneo se il vero manca (salvataggio interrotto prima della
 * rinomina) */
static dw_err tokens_load(dw_psn_tokens *t)
{
	memset(t, 0, sizeof(*t));
	dw_err e = load_path(DWP_TOKEN_FILE, t);
	if (e == DW_ERR_INVALID) {
		memset(t, 0, sizeof(*t));
		e = load_path(TOKEN_TMP, t);
		if (e == DW_OK)
			DW_LOGW("psn: token letti dal file temporaneo (salvataggio precedente interrotto)");
	}
	if (e != DW_OK)
		dw_psn_wipe(t, sizeof(*t));
	return e;
}

/* temporaneo scritto e sincronizzato, poi al posto del vero */
static bool tokens_save(const dw_psn_tokens *t)
{
	char *text = (char *)malloc(TEXT_CAP);
	if (!text)
		return false;
	bool ok = false;
	int n = dw_psn_tokens_to_text(t, text, TEXT_CAP);
	if (n > 0) {
		sceIoMkdir("ux0:data/dreamware", 0777);
		SceUID fd = sceIoOpen(TOKEN_TMP, SCE_O_WRONLY | SCE_O_CREAT | SCE_O_TRUNC, 0666);
		if (fd >= 0) {
			ok = sceIoWrite(fd, text, (SceSize)n) == n;
			sceIoSyncByFd(fd, 0);
			sceIoClose(fd);
		}
		if (ok) {
			sceIoRemove(DWP_TOKEN_FILE);
			ok = sceIoRename(TOKEN_TMP, DWP_TOKEN_FILE) >= 0;
			/* se la rinomina non riesce il temporaneo resta: tokens_load lo usa */
		} else {
			sceIoRemove(TOKEN_TMP);
		}
	}
	dw_psn_wipe(text, TEXT_CAP);
	free(text);
	if (!ok)
		DW_LOGE("psn: token NON salvati in %s (memory card piena?)", DWP_TOKEN_FILE);
	return ok;
}

static dwp_state state_of(dw_err load, const dw_psn_tokens *t)
{
	if (load != DW_OK)
		return DWP_NONE;
	return t->rejected_time > 0 ? DWP_REJECTED : DWP_LINKED;
}

void dwp_init(void)
{
	if (g_init)
		return;
	sceKernelCreateLwMutex(&g_mtx, "dw_psn", 0, 0, NULL);
	g_init = true;
	dw_psn_tokens *t = (dw_psn_tokens *)calloc(1, sizeof(*t));
	if (!t)
		return;
	dw_err e = tokens_load(t);
	g_state = state_of(e, t);
	DW_LOGI("psn: account %s", g_state == DWP_LINKED     ? "collegato (gioco fuori casa possibile)"
	                           : g_state == DWP_REJECTED ? "da ricollegare (Sony ha rifiutato il rinnovo)"
	                                                     : "non collegato");
	dw_psn_wipe(t, sizeof(*t));
	free(t);
}

dwp_state dwp_get_state(void) { return (dwp_state)dw_flag_get(&g_state); }

/* ------------------------------------------------------------ token per la partita */

dw_err dwp_tokens(void *user, dw_psn_tokens *t, bool force)
{
	dw_https *h = (dw_https *)user;
	lock();
	dw_err e = tokens_load(t);
	if (e != DW_OK || t->rejected_time > 0) {
		dw_flag_set(&g_state, state_of(e, t));
		unlock();
		DW_LOGW("psn: %s", e != DW_OK ? "nessun accesso salvato" : "accesso già rifiutato da Sony: va rifatto");
		dw_psn_wipe(t, sizeof(*t));
		return DW_ERR_REFUSED;
	}
	int64_t now = dw_clock_now_unix(), left = 0;
	if (!dw_psn_tokens_need_refresh(t, now, force, &left)) {
		unlock();
		DW_LOGI("psn: access token valido ancora per circa %d minuti", (int)(left / 60));
		return DW_OK;
	}
	dw_psn_token_response *tr = (dw_psn_token_response *)calloc(1, sizeof(*tr));
	if (!tr) {
		unlock();
		dw_psn_wipe(t, sizeof(*t));
		return DW_ERR_BUFFER;
	}
	dw_psn_refresh_result rr;
	dw_psn_http info;
	dw_psn_tokens_refresh(h, t, tr, now, &rr, &info);
	bool saved = false;
	if (rr.status == DW_PSN_AUTH_OK || rr.status == DW_PSN_AUTH_REJECTED)
		saved = tokens_save(t); /* SUBITO: il refresh token vecchio può non valere più */
	if (rr.status == DW_PSN_AUTH_REJECTED) {
		dw_flag_set(&g_state, DWP_REJECTED);
		dw_flag_set(&g_rejected_notice, 1);
	} else if (rr.status == DW_PSN_AUTH_OK) {
		dw_flag_set(&g_state, DWP_LINKED);
	}
	dw_flag_set(&g_refresh_status, rr.status);
	dw_flag_set(&g_refreshed, 1);
	unlock();
	if (rr.status == DW_PSN_AUTH_OK && !t->account_id[0]) {
		/* ID account non ricavato all'accesso: si riprova a ogni rinnovo finché non c'è (la
		 * partita via PSN lo usa; senza, si affida all'ID della sessione) */
		dw_psn_http ai;
		char acc[16];
		if (dw_psn_fetch_account_id(h, t->access_token, acc, sizeof(acc), &ai) == DW_OK) {
			dw_strlcpy(t->account_id, acc, sizeof(t->account_id));
			lock();
			/* non si ricrea il file se nel frattempo l'account è stato scollegato */
			bool s2 = dwp_get_state() == DWP_LINKED && tokens_save(t);
			unlock();
			DW_LOGI("psn: ID account ricavato dopo il rinnovo (%s)", s2 ? "salvato" : "NON salvato");
		} else {
			DW_LOGW("psn: ID account ancora non ricavato (HTTP %d)", ai.status);
		}
		dw_psn_wipe(acc, sizeof(acc));
	}
	if (rr.status != DW_PSN_AUTH_OK && rr.net == DW_OK)
		DW_LOGI("psn: risposta di Sony al rinnovo: campi %s; errore OAuth \"%s\", codice %lld",
		        tr->n_fields ? tr->fields : "nessuno", tr->error, (long long)tr->error_code);
	DW_LOGI("psn: rinnovo dell'accesso%s: %s (HTTP %d in %u ms)%s%s", force ? " (forzato)" : "",
	        dw_psn_auth_status_str(rr.status), info.status, (unsigned)info.ms,
	        rr.status == DW_PSN_AUTH_OK ? (rr.changed ? "; refresh token cambiato" : "; refresh token uguale") : "",
	        rr.status == DW_PSN_AUTH_OK || rr.status == DW_PSN_AUTH_REJECTED ? (saved ? "; salvato" : "; NON salvato") : "");
	dw_psn_wipe(tr, sizeof(*tr));
	free(tr);
	if (rr.status != DW_PSN_AUTH_OK)
		dw_psn_wipe(t, sizeof(*t));
	return dw_psn_auth_to_err(rr.status);
}

/* ------------------------------------------------------------ rinnovo all'accensione */

static void refresh_main(void *arg)
{
	(void)arg;
	uint64_t t0 = dw_time_ms();
	dw_https *h = dwtls_new();
	dw_psn_tokens *t = (dw_psn_tokens *)calloc(1, sizeof(*t));
	if (h && t) {
		dw_err e = dwp_tokens(h, t, true);
		DW_LOGI("psn: rinnovo all'accensione finito in %u ms: %s", (unsigned)(dw_time_ms() - t0),
		        e == DW_OK ? "accesso valido" : dw_psn_auth_status_str((dw_psn_auth_status)dw_flag_get(&g_refresh_status)));
	} else {
		dw_flag_set(&g_refresh_status, DW_PSN_AUTH_ERROR);
	}
	if (t) {
		dw_psn_wipe(t, sizeof(*t));
		free(t);
	}
	dw_https_free(h);
	dw_flag_set(&g_refresh_running, 0);
}

/* thread finito: si libera (non blocca: ha già finito) */
static void reap(void)
{
	if (g_refresh_th && !dw_flag_get(&g_refresh_running)) {
		dw_thread_join(g_refresh_th);
		g_refresh_th = NULL;
	}
	if (g_login_th && !dw_flag_get(&g_login_running)) {
		dw_thread_join(g_login_th);
		g_login_th = NULL;
	}
}

bool dwp_refresh_busy(void)
{
	reap();
	return g_refresh_th != NULL;
}

bool dwp_refresh_start_if(int min_left_s)
{
	reap();
	if (!g_init || g_refresh_th || g_login_th || dwp_get_state() != DWP_LINKED)
		return false;
	dw_psn_tokens *t = (dw_psn_tokens *)calloc(1, sizeof(*t));
	if (!t)
		return false;
	int64_t left = 0;
	lock();
	bool ok = tokens_load(t) == DW_OK;
	if (ok)
		dw_psn_tokens_need_refresh(t, dw_clock_now_unix(), false, &left);
	unlock();
	dw_psn_wipe(t, sizeof(*t));
	free(t);
	if (ok && left >= min_left_s) {
		DW_LOGI("psn: access token valido ancora per circa %d minuti: nessun rinnovo prima della partita",
		        (int)(left / 60));
		return false;
	}
	return dwp_refresh_start();
}

bool dwp_refresh_start(void)
{
	reap();
	if (!g_init || g_refresh_th || g_login_th || dwp_get_state() != DWP_LINKED)
		return false;
	dw_flag_set(&g_refresh_running, 1);
	g_refresh_th = dw_thread_start("dw_psn_refresh", refresh_main, NULL, DWTLS_STACK);
	if (!g_refresh_th) {
		dw_flag_set(&g_refresh_running, 0);
		return false;
	}
	DW_LOGI("psn: rinnovo dell'accesso all'accensione avviato");
	return true;
}

dw_psn_auth_status dwp_refresh_result(void) { return (dw_psn_auth_status)dw_flag_get(&g_refresh_status); }

bool dwp_refreshed(void) { return dw_flag_get(&g_refreshed) != 0; }

bool dwp_take_rejected_notice(void)
{
	if (!dw_flag_get(&g_rejected_notice))
		return false;
	dw_flag_set(&g_rejected_notice, 0);
	return true;
}

/* ------------------------------------------------------------ accesso con il codice */

bool dwp_login_duid(char out[DW_PSN_DUID_LEN + 1])
{
	bool ok = false;
	dw_psn_tokens *t = (dw_psn_tokens *)calloc(1, sizeof(*t));
	if (t) {
		lock();
		if (tokens_load(t) == DW_OK && dw_psn_duid_valid(t->duid)) {
			dw_strlcpy(out, t->duid, DW_PSN_DUID_LEN + 1);
			ok = true;
		}
		unlock();
		dw_psn_wipe(t, sizeof(*t));
		free(t);
	}
	return ok || dw_psn_make_duid(out) == DW_OK;
}

static void login_main(void *arg)
{
	(void)arg;
	dwp_login_result *r = &L.res;
	memset(r, 0, sizeof(*r));
	dw_https *h = dwtls_new();
	dw_psn_tokens *t = (dw_psn_tokens *)calloc(1, sizeof(*t));
	dw_psn_token_response *tr = (dw_psn_token_response *)calloc(1, sizeof(*tr));
	dw_psn_http info;
	memset(&info, 0, sizeof(info));
	if (!h || !t || !tr) {
		r->status = DW_PSN_AUTH_ERROR;
	} else {
		dw_psn_code_shape shape;
		dw_psn_code_shape_of(L.code, &shape);
		DW_LOGI("psn: accesso con un codice di %u caratteri (lettere maiuscole %s, minuscole %s, cifre %s)",
		        (unsigned)shape.len, shape.upper ? "sì" : "no", shape.lower ? "sì" : "no", shape.digit ? "sì" : "no");
		r->status = dw_psn_login_with_code(h, L.code, L.duid, dw_clock_now_unix(), t, tr, &info);
		r->http_status = info.status;
		if (r->status != DW_PSN_AUTH_OK) /* solo nomi dei campi e codici d'errore, mai i valori */
			DW_LOGI("psn: risposta di Sony: %u byte, campi %s; errore OAuth \"%s\", codice %lld",
			        (unsigned)info.body_len, tr->n_fields ? tr->fields : (info.fields[0] ? info.fields : "nessuno"),
			        tr->error, (long long)tr->error_code);
		if (r->status == DW_PSN_AUTH_OK) {
			lock();
			r->saved = tokens_save(t); /* SUBITO, prima di ogni altra richiesta */
			if (r->saved)
				dw_flag_set(&g_state, DWP_LINKED);
			unlock();
			dw_psn_http ai;
			char acc[16];
			if (dw_psn_fetch_account_id(h, t->access_token, acc, sizeof(acc), &ai) == DW_OK) {
				r->account_ok = true;
				dw_strlcpy(r->account_b64, acc, sizeof(r->account_b64));
				dw_strlcpy(t->account_id, acc, sizeof(t->account_id));
				if (r->saved) {
					lock();
					tokens_save(t);
					unlock();
				}
			} else {
				DW_LOGW("psn: ID account non ricavato (HTTP %d)", ai.status);
			}
			dw_psn_wipe(acc, sizeof(acc));
		}
	}
	DW_LOGI("psn: accesso con il codice: %s (HTTP %d in %u ms); token salvati: %s; ID account ricavato: %s",
	        dw_psn_auth_status_str(r->status), info.status, (unsigned)info.ms, r->saved ? "sì" : "no",
	        r->account_ok ? "sì" : "no");
	dw_psn_wipe(L.code, sizeof(L.code));
	dw_psn_wipe(L.duid, sizeof(L.duid));
	if (tr) {
		dw_psn_wipe(tr, sizeof(*tr));
		free(tr);
	}
	if (t) {
		dw_psn_wipe(t, sizeof(*t));
		free(t);
	}
	dw_https_free(h);
	L.ready = true;
	dw_flag_set(&g_login_running, 0);
}

bool dwp_login_start(const char *code, const char *duid)
{
	reap();
	/* con un rinnovo in corso no (stesso file): chi chiama aspetta dwp_refresh_busy() == false */
	if (!g_init || g_login_th || g_refresh_th || !code || !code[0] || !dw_psn_duid_valid(duid))
		return false;
	dw_strlcpy(L.code, code, sizeof(L.code));
	dw_strlcpy(L.duid, duid, sizeof(L.duid));
	L.ready = false;
	dw_flag_set(&g_login_running, 1);
	g_login_th = dw_thread_start("dw_psn_login", login_main, NULL, DWTLS_STACK);
	if (!g_login_th) {
		dw_flag_set(&g_login_running, 0);
		dw_psn_wipe(L.code, sizeof(L.code));
		return false;
	}
	return true;
}

bool dwp_login_busy(void)
{
	reap();
	return g_login_th != NULL;
}

bool dwp_login_take(dwp_login_result *r)
{
	reap();
	if (g_login_th || !L.ready)
		return false;
	*r = L.res;
	dw_psn_wipe(&L.res, sizeof(L.res));
	L.ready = false;
	return true;
}

void dwp_unlink(void)
{
	lock();
	sceIoRemove(DWP_TOKEN_FILE);
	sceIoRemove(TOKEN_TMP);
	dw_flag_set(&g_state, DWP_NONE);
	unlock();
	DW_LOGI("psn: account scollegato (token cancellati)");
}
