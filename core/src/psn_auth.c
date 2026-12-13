/* SPDX-License-Identifier: AGPL-3.0-or-later
 * Accesso all'account PSN e rinnovo dei token (dw/psn_auth.h), spostati qui da
 * pc/psn_cli.c perché li usi anche la Vita. Mai token, codici o ID account nei log.
 */
#include "dw/psn_auth.h"

#include <string.h>

const char *dw_psn_auth_status_str(dw_psn_auth_status s)
{
	switch (s) {
	case DW_PSN_AUTH_OK: return "riuscito";
	case DW_PSN_AUTH_CODE_BAD: return "codice rifiutato";
	case DW_PSN_AUTH_REJECTED: return "accesso da rifare";
	case DW_PSN_AUTH_CLOCK: return "ora sbagliata";
	case DW_PSN_AUTH_NETWORK: return "rete";
	case DW_PSN_AUTH_CERT: return "certificato";
	case DW_PSN_AUTH_SERVER: return "risposta di Sony inattesa";
	case DW_PSN_AUTH_ERROR: return "errore interno";
	case DW_PSN_AUTH_WAIT: return "Sony chiede di aspettare";
	}
	return "?";
}

dw_psn_auth_status dw_psn_auth_classify(dw_err net, int http_status, bool json_ok, const char *oauth_error,
                                        bool tokens_present, bool refresh)
{
	switch (net) {
	case DW_OK: break;
	case DW_ERR_CLOCK: return DW_PSN_AUTH_CLOCK;
	case DW_ERR_CRYPTO: return DW_PSN_AUTH_CERT;
	case DW_ERR_NETWORK:
	case DW_ERR_TIMEOUT: return DW_PSN_AUTH_NETWORK;
	case DW_ERR_BUFFER:
	case DW_ERR_INVALID: return DW_PSN_AUTH_ERROR;
	default: return DW_PSN_AUTH_SERVER; /* risposta HTTP illeggibile e simili */
	}
	if (http_status == 200 && json_ok && tokens_present)
		return DW_PSN_AUTH_OK;
	if (http_status == 429) /* troppe richieste (visto il 2026-12-09 dalla Vita con un codice finto) */
		return DW_PSN_AUTH_WAIT;
	bool grant = json_ok && oauth_error && strcmp(oauth_error, "invalid_grant") == 0;
	if (refresh)
		return http_status == 400 && grant ? DW_PSN_AUTH_REJECTED : DW_PSN_AUTH_SERVER;
	/* scambio: un 400 (o 401) è il codice che non vale più o è sbagliato */
	if (http_status == 400 || http_status == 401)
		return DW_PSN_AUTH_CODE_BAD;
	return DW_PSN_AUTH_SERVER;
}

dw_err dw_psn_auth_to_err(dw_psn_auth_status s)
{
	switch (s) {
	case DW_PSN_AUTH_OK: return DW_OK;
	case DW_PSN_AUTH_CLOCK: return DW_ERR_CLOCK;
	case DW_PSN_AUTH_CERT: return DW_ERR_CRYPTO;
	case DW_PSN_AUTH_NETWORK: return DW_ERR_NETWORK;
	case DW_PSN_AUTH_SERVER:
	case DW_PSN_AUTH_WAIT: return DW_ERR_TIMEOUT; /* "riprova più tardi", non un accesso da rifare */
	case DW_PSN_AUTH_ERROR: return DW_ERR_BUFFER;
	default: return DW_ERR_REFUSED;
	}
}

bool dw_psn_tokens_need_refresh(const dw_psn_tokens *t, int64_t now, bool force, int64_t *left_s)
{
	int64_t life = t->expires_in > 0 ? t->expires_in : 3600; /* un'ora se Sony non lo dice */
	int64_t left = t->issued_time + life - now;
	if (left_s)
		*left_s = left;
	/* margine di 2 minuti; un'emissione "nel futuro" vuol dire orologio cambiato */
	return force || !t->access_token[0] || left < 120 || t->issued_time > now + 300;
}

dw_psn_auth_status dw_psn_login_with_code(dw_https *h, const char *code, const char *duid, int64_t now,
                                          dw_psn_tokens *out, dw_psn_token_response *tr, dw_psn_http *info)
{
	memset(out, 0, sizeof(*out));
	memset(info, 0, sizeof(*info));
	if (!h || !code || !code[0] || !dw_psn_duid_valid(duid) || !tr)
		return DW_PSN_AUTH_ERROR;
	bool json_ok = false;
	dw_err e = dw_psn_exchange_code(h, code, tr, &json_ok, info);
	bool tokens = json_ok && tr->access_token[0] && tr->refresh_token[0];
	dw_psn_auth_status st = dw_psn_auth_classify(e, info->status, json_ok, tr->error, tokens, false);
	if (st != DW_PSN_AUTH_OK)
		return st;
	dw_strlcpy(out->access_token, tr->access_token, sizeof(out->access_token));
	dw_strlcpy(out->refresh_token, tr->refresh_token, sizeof(out->refresh_token));
	dw_strlcpy(out->duid, duid, sizeof(out->duid));
	dw_strlcpy(out->scope, tr->scope, sizeof(out->scope));
	out->login_time = out->issued_time = now;
	out->expires_in = tr->expires_in;
	out->refresh_expires_in = tr->refresh_expires_in;
	return DW_PSN_AUTH_OK;
}

void dw_psn_tokens_refresh(dw_https *h, dw_psn_tokens *t, dw_psn_token_response *tr, int64_t now,
                           dw_psn_refresh_result *res, dw_psn_http *info)
{
	memset(res, 0, sizeof(*res));
	res->net = dw_psn_refresh(h, t->refresh_token, tr, &res->json_ok, info);
	bool tokens = res->json_ok && tr->access_token[0];
	res->status = dw_psn_auth_classify(res->net, info->status, res->json_ok, tr->error, tokens, true);
	if (res->status == DW_PSN_AUTH_OK) {
		res->has_new_refresh = tr->refresh_token[0] != '\0';
		res->changed = res->has_new_refresh && !dw_psn_secret_equal(tr->refresh_token, t->refresh_token);
		dw_strlcpy(t->access_token, tr->access_token, sizeof(t->access_token));
		if (res->has_new_refresh)
			dw_strlcpy(t->refresh_token, tr->refresh_token, sizeof(t->refresh_token));
		if (tr->scope[0])
			dw_strlcpy(t->scope, tr->scope, sizeof(t->scope));
		t->issued_time = now;
		t->expires_in = tr->expires_in;
		t->refresh_expires_in = tr->refresh_expires_in;
		t->refresh_count++;
	} else if (res->status == DW_PSN_AUTH_REJECTED) {
		t->rejected_time = now;
	}
}
