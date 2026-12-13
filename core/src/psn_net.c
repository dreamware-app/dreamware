/* SPDX-License-Identifier: AGPL-3.0-or-later
 * Gioco fuori casa: chiamate HTTPS ai server PSN (passi 0-6). PC e Vita.
 * Indirizzi, header e sequenza dalle note research_notes/Gioco fuori casa/
 * segnalazione_psn.md (paragrafi 2-4); costanti di Sony in third_party/psn_oauth.
 */
#include "dw/psn_net.h"
#include "dw/json.h"
#include "dw/log.h"
#include "dw/net.h"
#include "psn_oauth.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MAX_HEADERS 12

/* Testo di errore di Sony mostrabile: solo ASCII stampabile e nessuna sequenza di 8 o
 * più cifre/lettere esadecimali di fila (potrebbe essere un identificativo). */
static bool message_safe(const char *s)
{
	int run = 0;
	for (; *s; s++) {
		unsigned char c = (unsigned char)*s;
		if (c < 0x20 || c >= 0x7f)
			return false;
		bool hexish = (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F');
		run = hexish ? run + 1 : 0;
		if (run >= 8)
			return false;
	}
	return true;
}

static void fill_info(const dw_https_response *resp, uint64_t t0, dw_psn_http *info)
{
	info->ms = (uint32_t)(dw_time_ms() - t0);
	info->status = resp->status;
	info->connect_ms = resp->connect_ms;
	info->body_len = resp->body_len;
	dw_strlcpy(info->tls_version, resp->tls_version, sizeof(info->tls_version));
	info->fields[0] = info->error_code[0] = info->error_message[0] = '\0';
	if (!resp->body || !resp->body_len)
		return;
	if (dw_json_list_keys(resp->body, resp->body_len, info->fields, sizeof(info->fields)) < 0)
		info->fields[0] = '\0';
	dw_psn_sanitize_field_list(info->fields);
	if (resp->status >= 200 && resp->status < 300)
		return;
	const char *v;
	size_t vl;
	uint64_t code;
	char msg[256];
	if (dw_json_pointer(resp->body, resp->body_len, "/error/code", &v, &vl) == DW_OK &&
	    dw_json_value_uint64(v, vl, &code) == DW_OK)
		snprintf(info->error_code, sizeof(info->error_code), "%llu", (unsigned long long)code);
	if (dw_json_pointer(resp->body, resp->body_len, "/error/message", &v, &vl) == DW_OK &&
	    dw_json_value_string(v, vl, msg, sizeof(msg), NULL) == DW_OK) {
		if (message_safe(msg))
			dw_strlcpy(info->error_message, msg, sizeof(info->error_message));
		else
			dw_strlcpy(info->error_message, "(omesso: caratteri non sicuri da mostrare)",
			           sizeof(info->error_message));
	}
	dw_psn_wipe(msg, sizeof(msg));
}

dw_err dw_psn_auth_request(dw_https *h, const char *method, const char *path, const char *body,
                           int timeout_ms, char *buf, size_t cap, dw_https_response *resp)
{
	char auth[128], auth_line[160];
	if (dw_psn_basic_auth(auth, sizeof(auth)) < 0)
		return DW_ERR_INVALID;
	snprintf(auth_line, sizeof(auth_line), "Authorization: %s", auth);
	const char *headers[] = {auth_line, "Content-Type: application/x-www-form-urlencoded"};
	dw_https_request req;
	memset(&req, 0, sizeof(req));
	req.method = method;
	req.host = dw_psn_auth_host;
	req.path = path;
	req.headers = headers;
	req.n_headers = body ? 2 : 1;
	req.body = body;
	req.body_len = body ? strlen(body) : 0;
	req.timeout_ms = timeout_ms;
	dw_err e = dw_https_do(h, &req, buf, cap, resp);
	dw_psn_wipe(auth, sizeof(auth));
	dw_psn_wipe(auth_line, sizeof(auth_line));
	return e;
}

/* POST /2.0/oauth/token con il codice (from_code) o con il refresh token */
static dw_err token_post(dw_https *h, const char *secret, bool from_code, dw_psn_token_response *tr,
                         bool *json_ok, dw_psn_http *info)
{
	memset(info, 0, sizeof(*info));
	*json_ok = false;
	const size_t body_cap = 2 * DW_PSN_TOKEN_MAX + 1024;
	char *body = (char *)malloc(body_cap);
	char *buf = (char *)malloc(DW_PSN_RESP_CAP);
	dw_err e = DW_ERR_BUFFER;
	if (body && buf) {
		e = DW_ERR_INVALID;
		int bl = from_code ? dw_psn_body_from_code(secret, body, body_cap)
		                   : dw_psn_body_from_refresh(secret, body, body_cap);
		if (bl > 0) {
			dw_https_response resp;
			uint64_t t0 = dw_time_ms();
			e = dw_psn_auth_request(h, "POST", dw_psn_token_path, body, DW_PSN_HTTP_TIMEOUT_MS * 2,
			                        buf, DW_PSN_RESP_CAP, &resp);
			if (e == DW_OK) {
				fill_info(&resp, t0, info);
				*json_ok = dw_psn_parse_token_response(resp.body, resp.body_len, tr) == DW_OK;
				if (!*json_ok)
					memset(tr, 0, sizeof(*tr)); /* non JSON: niente campi */
			}
		}
	}
	if (body)
		dw_psn_wipe(body, body_cap);
	if (buf)
		dw_psn_wipe(buf, DW_PSN_RESP_CAP);
	free(body);
	free(buf);
	return e;
}

dw_err dw_psn_refresh(dw_https *h, const char *refresh_token, dw_psn_token_response *tr,
                      bool *json_ok, dw_psn_http *info)
{
	return token_post(h, refresh_token, false, tr, json_ok, info);
}

dw_err dw_psn_exchange_code(dw_https *h, const char *code, dw_psn_token_response *tr, bool *json_ok,
                            dw_psn_http *info)
{
	return token_post(h, code, true, tr, json_ok, info);
}

dw_err dw_psn_fetch_account_id(dw_https *h, const char *access_token, char *out, size_t cap,
                               dw_psn_http *info)
{
	memset(info, 0, sizeof(*info));
	if (cap > 0)
		out[0] = '\0';
	if (!access_token || !access_token[0] || strpbrk(access_token, " \r\n"))
		return DW_ERR_INVALID;
	size_t plen = strlen(dw_psn_token_path) + strlen(access_token) + 2;
	char *path = (char *)malloc(plen);
	char *buf = (char *)malloc(DW_PSN_RESP_CAP);
	dw_err e = DW_ERR_BUFFER;
	if (path && buf) {
		snprintf(path, plen, "%s/%s", dw_psn_token_path, access_token);
		dw_https_response resp;
		uint64_t t0 = dw_time_ms();
		e = dw_psn_auth_request(h, "GET", path, NULL, DW_PSN_HTTP_TIMEOUT_MS, buf, DW_PSN_RESP_CAP, &resp);
		if (e == DW_OK) {
			fill_info(&resp, t0, info);
			uint64_t uid = 0;
			if (resp.status != 200)
				e = DW_ERR_REFUSED;
			else if (dw_psn_parse_user_id(resp.body, resp.body_len, &uid) != DW_OK ||
			         dw_psn_account_id_from_user_id(uid, out, cap) != DW_PSN_ACCOUNT_B64_LEN)
				e = DW_ERR_PARSE;
			uid = 0;
		}
	}
	if (path)
		dw_psn_wipe(path, plen);
	if (buf)
		dw_psn_wipe(buf, DW_PSN_RESP_CAP);
	free(path);
	free(buf);
	if (e != DW_OK && cap > 0)
		out[0] = '\0';
	return e;
}

/* Richiesta con il token dell'utente (Bearer); timeout_ms per tutta la richiesta. */
static dw_err api_request(dw_https *h, const char *method, const char *host, const char *path,
                          const char *token, const char *const *extra, int n_extra,
                          const char *json_body, bool json_type, const char *user_agent, int timeout_ms,
                          char *buf, size_t cap, dw_https_response *resp, dw_psn_http *info)
{
	memset(info, 0, sizeof(*info));
	if (!token || !token[0] || strpbrk(token, "\r\n"))
		return DW_ERR_INVALID;
	size_t al = strlen(token) + 32;
	char *auth = (char *)malloc(al);
	if (!auth)
		return DW_ERR_BUFFER;
	snprintf(auth, al, "Authorization: Bearer %s", token);
	const char *headers[MAX_HEADERS];
	int n = 0;
	headers[n++] = auth;
	if (json_body || json_type)
		headers[n++] = "Content-Type: application/json; charset=utf-8";
	for (int i = 0; i < n_extra && n < MAX_HEADERS; i++)
		headers[n++] = extra[i];
	dw_https_request req;
	memset(&req, 0, sizeof(req));
	req.method = method;
	req.host = host;
	req.path = path;
	req.headers = headers;
	req.n_headers = n;
	req.body = json_body;
	req.body_len = json_body ? strlen(json_body) : 0;
	req.timeout_ms = timeout_ms;
	req.user_agent = user_agent;
	uint64_t t0 = dw_time_ms();
	dw_err e = dw_https_do(h, &req, buf, cap, resp);
	if (e == DW_OK)
		fill_info(resp, t0, info);
	else
		info->ms = (uint32_t)(dw_time_ms() - t0);
	dw_psn_wipe(auth, al);
	free(auth);
	return e;
}

static bool ok_2xx(int status) { return status >= 200 && status < 300; }

dw_err dw_psn_list_consoles(dw_https *h, const char *access_token, dw_psn_platform platform,
                            dw_psn_console *out, int max, int *n, int *total, dw_psn_http *info)
{
	*n = 0;
	*total = 0;
	char path[256], lang[64];
	snprintf(path, sizeof(path), "%s%s%s%s", dw_psn_clients_path, dw_psn_clients_query_platform,
	         dw_psn_platform_name(platform), dw_psn_clients_query_rest);
	snprintf(lang, sizeof(lang), "Accept-Language: %s", dw_psn_clients_language);
	const char *extra[] = {lang};
	char *buf = (char *)malloc(DW_PSN_RESP_CAP);
	if (!buf)
		return DW_ERR_BUFFER;
	dw_https_response resp;
	dw_err e = api_request(h, "GET", dw_psn_web_host, path, access_token, extra, 1, NULL, false, NULL,
	                       DW_PSN_HTTP_TIMEOUT_MS, buf, DW_PSN_RESP_CAP, &resp, info);
	if (e == DW_OK) {
		if (resp.status != 200)
			e = DW_ERR_REFUSED;
		else
			e = dw_psn_parse_consoles(resp.body, resp.body_len, platform, out, max, n, total);
		if (e == DW_OK && *n > 0 && dw_log_get_level() >= DW_LOG_DEBUG) {
			/* solo i nomi dei campi della prima console (per capire il formato), mai i valori */
			const char *arr, *el, *dev;
			size_t al, ell, dl;
			char keys[256];
			if (dw_json_get_raw(resp.body, resp.body_len, "clients", &arr, &al) == DW_OK &&
			    dw_json_array_at(arr, al, 0, &el, &ell) == DW_OK) {
				if (dw_json_list_keys(el, ell, keys, sizeof(keys)) >= 0) {
					dw_psn_sanitize_field_list(keys);
					DW_LOGD("campi di clients[0]: %s", keys);
				}
				if (dw_json_get_raw(el, ell, "device", &dev, &dl) == DW_OK &&
				    dw_json_list_keys(dev, dl, keys, sizeof(keys)) >= 0) {
					dw_psn_sanitize_field_list(keys);
					DW_LOGD("campi di clients[0].device: %s", keys);
				}
				const char *pr;
				size_t pl;
				if (dw_json_get_raw(el, ell, "deviceProperties", &pr, &pl) == DW_OK) {
					char kind = dw_json_value_kind(pr, pl);
					keys[0] = '\0';
					if (kind == 'o' && dw_json_list_keys(pr, pl, keys, sizeof(keys)) >= 0)
						dw_psn_sanitize_field_list(keys);
					DW_LOGD("clients[0].deviceProperties: tipo '%c', campi: %s", kind ? kind : '?', keys);
				}
			}
		}
	}
	dw_psn_wipe(buf, DW_PSN_RESP_CAP);
	free(buf);
	return e;
}

dw_err dw_psn_push_server(dw_https *h, const char *access_token, char *host, size_t cap,
                          uint16_t *port, dw_psn_http *info)
{
	char *buf = (char *)malloc(DW_PSN_RESP_CAP);
	if (!buf)
		return DW_ERR_BUFFER;
	dw_https_response resp;
	dw_err e = api_request(h, "GET", dw_psn_push_host, dw_psn_serveraddr_path, access_token, NULL, 0,
	                       NULL, false, NULL, DW_PSN_HTTP_TIMEOUT_MS, buf, DW_PSN_RESP_CAP, &resp, info);
	if (e == DW_OK) {
		if (resp.status != 200)
			e = DW_ERR_REFUSED;
		else
			e = dw_psn_parse_push_server(resp.body, resp.body_len, host, cap, port);
	}
	dw_psn_wipe(buf, DW_PSN_RESP_CAP);
	free(buf);
	return e;
}

dw_err dw_psn_push_connect(dw_https *h, const char *access_token, const char *host, uint16_t port,
                           int timeout_ms, dw_ws **ws, dw_ws_connect_info *ci, int *retry_min,
                           int *retry_max)
{
	*ws = NULL;
	*retry_min = *retry_max = -1;
	if (!access_token || !access_token[0] || strpbrk(access_token, "\r\n") ||
	    !dw_psn_push_host_valid(host))
		return DW_ERR_INVALID;
	size_t al = strlen(access_token) + 32;
	char *auth = (char *)malloc(al);
	dw_http_response *resp = (dw_http_response *)calloc(1, sizeof(*resp));
	dw_err e = DW_ERR_BUFFER;
	if (auth && resp) {
		snprintf(auth, al, "Authorization: Bearer %s", access_token);
		const char *headers[MAX_HEADERS];
		int n = 0;
		headers[n++] = auth;
		for (int i = 0; i < dw_psn_push_headers_count && n < MAX_HEADERS; i++)
			headers[n++] = dw_psn_push_headers[i];
		e = dw_ws_connect(h, host, port, dw_psn_push_ws_path, dw_psn_push_protocol, headers, n,
		                  timeout_ms, DW_PSN_WS_MAX_MESSAGE, ws, ci, resp);
		if (e == DW_ERR_REFUSED) {
			*retry_min = dw_psn_parse_retry_seconds(
				dw_http_header_get(resp->headers, resp->n_headers, dw_psn_retry_min_header));
			*retry_max = dw_psn_parse_retry_seconds(
				dw_http_header_get(resp->headers, resp->n_headers, dw_psn_retry_max_header));
		}
	}
	if (auth)
		dw_psn_wipe(auth, al);
	free(auth);
	free(resp);
	return e;
}

dw_err dw_psn_session_create(dw_https *h, const char *access_token, const char *push_context_id,
                             dw_psn_session *out, dw_psn_http *info)
{
	memset(out, 0, sizeof(*out));
	char body[512];
	if (dw_psn_session_body(push_context_id, body, sizeof(body)) < 0)
		return DW_ERR_INVALID;
	char *buf = (char *)malloc(DW_PSN_RESP_CAP);
	if (!buf)
		return DW_ERR_BUFFER;
	dw_https_response resp;
	dw_err e = api_request(h, "POST", dw_psn_web_host, dw_psn_sessions_path, access_token, NULL, 0,
	                       body, true, NULL, DW_PSN_HTTP_TIMEOUT_MS, buf, DW_PSN_RESP_CAP, &resp, info);
	if (e == DW_OK) {
		if (!ok_2xx(resp.status))
			e = DW_ERR_REFUSED;
		else
			e = dw_psn_parse_session(resp.body, resp.body_len, out);
	}
	dw_psn_wipe(buf, DW_PSN_RESP_CAP);
	free(buf);
	return e;
}

dw_err dw_psn_start_remote_play(dw_https *h, const char *access_token, const char *console_duid,
                                uint64_t account_id, const char *session_id,
                                const uint8_t data1[16], const uint8_t data2[16], dw_psn_http *info)
{
	memset(info, 0, sizeof(*info));
	char body[1024];
	if (dw_psn_start_body(console_duid, account_id, session_id, data1, data2, body, sizeof(body)) < 0)
		return DW_ERR_INVALID;
	char *buf = (char *)malloc(DW_PSN_RESP_CAP);
	dw_err e = DW_ERR_BUFFER;
	if (buf) {
		dw_https_response resp;
		e = api_request(h, "POST", dw_psn_web_host, dw_psn_commands_path, access_token, NULL, 0, body,
		                true, dw_psn_command_user_agent, DW_PSN_HTTP_TIMEOUT_MS, buf, DW_PSN_RESP_CAP, &resp, info);
		if (e == DW_OK && !ok_2xx(resp.status))
			e = DW_ERR_REFUSED;
		dw_psn_wipe(buf, DW_PSN_RESP_CAP);
		free(buf);
	}
	dw_psn_wipe(body, sizeof(body));
	return e;
}

dw_err dw_psn_session_message(dw_https *h, const char *access_token, const char *session_id,
                              const char *envelope, dw_psn_http *info)
{
	memset(info, 0, sizeof(*info));
	char path[256];
	int n = snprintf(path, sizeof(path), "%s/%s%s", dw_psn_sessions_path, session_id ? session_id : "",
	                 dw_psn_session_message_suffix);
	if (!session_id || !session_id[0] || strpbrk(session_id, "/?#%\r\n ") || n <= 0 ||
	    (size_t)n >= sizeof(path) || !envelope)
		return DW_ERR_INVALID;
	char *buf = (char *)malloc(DW_PSN_RESP_CAP);
	dw_err e = DW_ERR_BUFFER;
	if (buf) {
		dw_https_response resp;
		e = api_request(h, "POST", dw_psn_web_host, path, access_token, NULL, 0, envelope, true, NULL,
		                DW_PSN_HTTP_TIMEOUT_MS, buf, DW_PSN_RESP_CAP, &resp, info);
		if (e == DW_OK && !ok_2xx(resp.status))
			e = DW_ERR_REFUSED;
		dw_psn_wipe(buf, DW_PSN_RESP_CAP);
		free(buf);
	}
	dw_psn_wipe(path, sizeof(path));
	return e;
}

dw_err dw_psn_session_leave(dw_https *h, const char *access_token, const char *session_id,
                            dw_psn_http *info)
{
	return dw_psn_session_leave_t(h, access_token, session_id, DW_PSN_HTTP_TIMEOUT_MS, info);
}

dw_err dw_psn_session_leave_t(dw_https *h, const char *access_token, const char *session_id, int timeout_ms,
                              dw_psn_http *info)
{
	memset(info, 0, sizeof(*info));
	char path[256];
	int n = snprintf(path, sizeof(path), "%s/%s/members/me", dw_psn_sessions_path,
	                 session_id ? session_id : "");
	if (!session_id || !session_id[0] || strpbrk(session_id, "/?#%\r\n ") || n <= 0 ||
	    (size_t)n >= sizeof(path))
		return DW_ERR_INVALID;
	char *buf = (char *)malloc(DW_PSN_RESP_CAP);
	dw_err e = DW_ERR_BUFFER;
	if (buf) {
		dw_https_response resp;
		e = api_request(h, "DELETE", dw_psn_web_host, path, access_token, NULL, 0, NULL, true, NULL,
		                timeout_ms, buf, DW_PSN_RESP_CAP, &resp, info);
		if (e == DW_OK && !ok_2xx(resp.status))
			e = DW_ERR_REFUSED;
		dw_psn_wipe(buf, DW_PSN_RESP_CAP);
		free(buf);
	}
	dw_psn_wipe(path, sizeof(path));
	return e;
}
