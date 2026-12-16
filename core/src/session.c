/* SPDX-License-Identifier: AGPL-3.0-or-later */
#include "dw/session.h"
#include "dw/crypto.h"
#include "dw/log.h"
#include "dw/mic.h"
#include "dw/psn.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Attesa della risposta di init e ctrl, come chiaki-ng. NB: su Vita il connect
 * è ancora bloccante e ignora il timeout (TODO in net.c, fase 3). */
#define SESSION_TIMEOUT_MS 5000
#define SESSION_INIT_TO_CTRL_MS 10 /* pausa tra init e ctrl */

/* ------------------------------------------------------------ costruzione */

static bool is_hex_string(const char *s)
{
	if (!s || !*s)
		return false;
	for (; *s; s++) {
		char c = *s;
		if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F')))
			return false;
	}
	return true;
}

int dw_session_build_init(char *buf, size_t cap, const char *host_ip, const char *regist_key_hex)
{
	return dw_session_build_init_port(buf, cap, host_ip, DW_SESSION_PORT, regist_key_hex);
}

int dw_session_build_init_port(char *buf, size_t cap, const char *host_ip, uint16_t port,
                               const char *regist_key_hex)
{
	struct sockaddr_in tmp;
	if (!host_ip || dw_addr_ipv4(host_ip, 0, &tmp) != DW_OK || !is_hex_string(regist_key_hex) ||
	    port == 0)
		return -1;
	/* Ordine e nomi come i client esistenti: "Rp-Version" con la p minuscola. */
	int n = snprintf(buf, cap,
	                 "GET /sie/ps5/rp/sess/init HTTP/1.1\r\n"
	                 "Host: %s:%d\r\n"
	                 "User-Agent: remoteplay Windows\r\n"
	                 "Connection: close\r\n"
	                 "Content-Length: 0\r\n"
	                 "RP-Registkey: %s\r\n"
	                 "Rp-Version: %s\r\n"
	                 "\r\n",
	                 host_ip, (int)port, regist_key_hex, dw_target_rp_version(DW_TARGET_PS5_1));
	if (n < 0 || (size_t)n >= cap)
		return -1;
	return n;
}

static uint32_t reason_of(const dw_http_response *resp)
{
	const char *rs = dw_http_header_get(resp->headers, resp->n_headers, "RP-Application-Reason");
	return rs ? (uint32_t)strtoul(rs, NULL, 16) : 0;
}

dw_err dw_session_parse_init(const dw_http_response *resp, uint8_t nonce[16], uint32_t *reason)
{
	if (reason)
		*reason = 0;
	if (resp->status != 200) {
		if (reason)
			*reason = reason_of(resp);
		return DW_ERR_REFUSED;
	}
	const char *nb = dw_http_header_get(resp->headers, resp->n_headers, "RP-Nonce");
	uint8_t tmp[32];
	if (!nb || dw_base64_decode(nb, strlen(nb), tmp, sizeof(tmp)) != 16)
		return DW_ERR_PARSE;
	memcpy(nonce, tmp, 16);
	return DW_OK;
}

void dw_session_make_did(const uint8_t rnd[16], uint8_t did[DW_SESSION_DID_SIZE])
{
	static const uint8_t prefix[10] = {0x00, 0x18, 0x00, 0x00, 0x00, 0x07, 0x00, 0x40, 0x00, 0x80};
	memcpy(did, prefix, sizeof(prefix));
	memcpy(did + 10, rnd, 16);
	memset(did + 26, 0, 6);
}

/* base64(RPCrypt(contatore, dati)) in out. */
static bool enc_b64(const dw_rpcrypt *c, uint64_t counter, const uint8_t *data, size_t len, char *out,
                    size_t cap)
{
	uint8_t tmp[64];
	if (len > sizeof(tmp) || dw_rpcrypt_encrypt(c, counter, data, tmp, len) != DW_OK)
		return false;
	return dw_base64_encode(tmp, len, out, cap) >= 0;
}

/* NB: la richiesta ctrl non va mai scritta nei log. RP-Auth (RegistKey cifrata)
 * messo in XOR con RP-Server-Type, il cui testo in chiaro è noto, rivela la
 * RegistKey. */
int dw_session_build_ctrl(char *buf, size_t cap, const char *host_ip, const dw_rpcrypt *crypt,
                          const uint8_t regist_key[16], const uint8_t did[DW_SESSION_DID_SIZE],
                          uint32_t streaming_type, uint64_t *local)
{
	return dw_session_build_ctrl_port(buf, cap, host_ip, DW_SESSION_PORT, crypt, regist_key, did,
	                                  streaming_type, local);
}

int dw_session_build_ctrl_port(char *buf, size_t cap, const char *host_ip, uint16_t port,
                               const dw_rpcrypt *crypt, const uint8_t regist_key[16],
                               const uint8_t did[DW_SESSION_DID_SIZE], uint32_t streaming_type,
                               uint64_t *local)
{
	struct sockaddr_in tmp;
	if (!host_ip || dw_addr_ipv4(host_ip, 0, &tmp) != DW_OK || !crypt || !local || port == 0)
		return -1;
	static const uint8_t os_type[10] = {'W', 'i', 'n', '1', '0', '.', '0', '.', '0', 0};
	static const uint8_t start_bitrate[4] = {0, 0, 0, 0};
	const uint8_t stype[4] = {(uint8_t)streaming_type, (uint8_t)(streaming_type >> 8),
	                          (uint8_t)(streaming_type >> 16), (uint8_t)(streaming_type >> 24)};
	char auth[32], didb[48], os[24], br[12], st[12];
	uint64_t n0 = *local;
	if (!enc_b64(crypt, n0 + 0, regist_key, 16, auth, sizeof(auth)) ||
	    !enc_b64(crypt, n0 + 1, did, DW_SESSION_DID_SIZE, didb, sizeof(didb)) ||
	    !enc_b64(crypt, n0 + 2, os_type, sizeof(os_type), os, sizeof(os)) ||
	    !enc_b64(crypt, n0 + 3, start_bitrate, sizeof(start_bitrate), br, sizeof(br)) ||
	    !enc_b64(crypt, n0 + 4, stype, sizeof(stype), st, sizeof(st)))
		return -1;
	int n = snprintf(buf, cap,
	                 "GET /sie/ps5/rp/sess/ctrl HTTP/1.1\r\n"
	                 "Host: %s:%d\r\n"
	                 "User-Agent: remoteplay Windows\r\n"
	                 "Connection: keep-alive\r\n"
	                 "Content-Length: 0\r\n"
	                 "RP-Auth: %s\r\n"
	                 "RP-Version: %s\r\n"
	                 "RP-Did: %s\r\n"
	                 "RP-ControllerType: 3\r\n"
	                 "RP-ClientType: 11\r\n"
	                 "RP-OSType: %s\r\n"
	                 "RP-ConPath: 1\r\n"
	                 "RP-PadProcNo: 3\r\n"
	                 "RP-StartBitrate: %s\r\n"
	                 "RP-StreamingType: %s\r\n"
	                 "\r\n",
	                 host_ip, (int)port, auth, dw_target_rp_version(DW_TARGET_PS5_1), didb, os, br, st);
	if (n < 0 || (size_t)n >= cap)
		return -1;
	*local = n0 + 5;
	return n;
}

dw_err dw_session_parse_ctrl(const dw_http_response *resp, const dw_rpcrypt *crypt,
                             uint64_t *remote, int *server_type, bool *prohibit)
{
	*server_type = -1;
	*prohibit = false;
	if (resp->status != 200)
		return DW_ERR_REFUSED;
	const char *ph = dw_http_header_get(resp->headers, resp->n_headers, "RP-Prohibit");
	if (ph && strcmp(ph, "1") == 0)
		*prohibit = true;
	const char *sh = dw_http_header_get(resp->headers, resp->n_headers, "RP-Server-Type");
	if (!sh)
		return DW_OK; /* tollerato come fa chiaki-ng: il contatore remoto resta fermo */
	uint8_t enc[16], dec[16];
	int n = dw_base64_decode(sh, strlen(sh), enc, sizeof(enc));
	if (n < 0)
		return DW_ERR_PARSE; /* base64 non valido o più di 16 byte */
	if (n != 16)
		return DW_OK;
	if (dw_rpcrypt_decrypt(crypt, *remote, enc, dec, 16) != DW_OK)
		return DW_ERR_CRYPTO;
	(*remote)++;
	*server_type = dec[0];
	return DW_OK;
}

/* ------------------------------------------------------------ rete */

/* I valori arrivano dalla rete: niente caratteri di controllo nel log, e i
 * valori sensibili nascosti a prescindere da maiuscole e minuscole. */
static void log_headers(dw_log_level level, const char *what, const dw_http_response *r)
{
	static const char *const secret[] = {"RP-Nonce", "RP-Server-Type", "RP-Auth", "RP-Did",
	                                     "RP-Registkey"};
	dw_log(level, "sessione: risposta %s HTTP %d (%d header)", what, r->status, r->n_headers);
	for (int i = 0; i < r->n_headers; i++) {
		bool hide = dw_log_riservato() && !dw_http_header_da_registro(r->headers[i].key);
		for (size_t k = 0; k < DW_ARRAY_LEN(secret) && !hide; k++)
			hide = dw_http_ieq(r->headers[i].key, secret[k]);
		char key[64], val[256];
		dw_strlcpy(key, r->headers[i].key, sizeof(key));
		dw_strlcpy(val, r->headers[i].value, sizeof(val));
		for (char *p = key; *p; p++)
			if ((unsigned char)*p < 0x20 || *p == 0x7f)
				*p = '.';
		for (char *p = val; *p; p++)
			if ((unsigned char)*p < 0x20 || *p == 0x7f)
				*p = '.';
		if (hide)
			dw_log(level, "sessione:   %s: <nascosto, %zu caratteri>", key, strlen(val));
		else
			dw_log(level, "sessione:   %s: %s", key, val);
	}
}

/* Invia la richiesta e legge solo l'intestazione della risposta: i byte
 * successivi restano in buf, oltre resp->header_len. */
static dw_err http_exchange(dw_socket s, const char *req, size_t req_len, char *buf, size_t cap,
                            size_t *len, dw_http_response *resp)
{
	dw_err e = dw_sock_send_all(s, req, req_len);
	if (e != DW_OK)
		return e;
	return dw_http_recv_header(s, buf, cap, len, resp, SESSION_TIMEOUT_MS);
}

/* req e nonce: di dw_session_start, che li azzera a ogni uscita (RegistKey in chiaro, e quello che serve per le chiavi) */
static dw_err start_tcp(dw_session *s, const dw_registration *reg, const char *host_ip, uint32_t *reason, char *req,
                        size_t req_cap, uint8_t nonce[16])
{
	if (reason)
		*reason = 0;
	if (!s)
		return DW_ERR_INVALID;
	memset(s, 0, sizeof(*s));
	s->sock = DW_INVALID_SOCKET;
	s->server_type = -1;
	if (!reg || !host_ip)
		return DW_ERR_INVALID;
	s->target = reg->target;
	if (!dw_target_is_supported(s->target))
		return DW_ERR_UNSUPPORTED;
	dw_strlcpy(s->host, host_ip, sizeof(s->host));
	s->started_ms = dw_time_ms();
	dw_http_response *resp = &s->work.resp;
	char *buf = s->work.buf;
	size_t blen = 0;

	/* 1. init */
	int rl = dw_session_build_init(req, req_cap, host_ip, reg->regist_key_hex);
	if (rl < 0) {
		DW_LOGE("sessione: IP o RegistKey non validi");
		return DW_ERR_INVALID;
	}
	dw_socket a = dw_tcp_connect(host_ip, DW_SESSION_PORT, SESSION_TIMEOUT_MS);
	if (!dw_sock_valid(a)) {
		DW_LOGE("sessione: connessione per l'init non riuscita");
		return DW_ERR_NETWORK;
	}
	DW_LOGD("sessione: init (%d byte)", rl);
	dw_err e = http_exchange(a, req, (size_t)rl, buf, sizeof(s->work.buf), &blen, resp);
	dw_sock_close(a);
	if (e != DW_OK) {
		DW_LOGE("sessione: risposta all'init non ricevuta (%s)", dw_err_str(e));
		return e;
	}
	uint32_t code = 0;
	e = dw_session_parse_init(resp, nonce, &code);
	if (reason)
		*reason = code;
	log_headers(e == DW_OK ? DW_LOG_DEBUG : DW_LOG_ERROR, "init", resp);
	if (e == DW_ERR_REFUSED) {
		DW_LOGE("sessione: init rifiutato (HTTP %d, motivo 0x%08lx: %s)", resp->status,
		        (unsigned long)code, dw_rp_reason_str(code));
		return e;
	}
	if (e != DW_OK) {
		DW_LOGE("sessione: RP-Nonce assente o di lunghezza diversa da 16 byte");
		return e;
	}

	/* 2. chiavi e device id */
	e = dw_rpcrypt_init_session(&s->crypt, s->target, nonce, reg->rp_key);
	if (e != DW_OK)
		return e;
	uint8_t rnd[16];
	if (dw_random_bytes(rnd, sizeof(rnd)) != DW_OK)
		return DW_ERR_CRYPTO;
	dw_session_make_did(rnd, s->did);
	dw_sleep_ms(SESSION_INIT_TO_CTRL_MS);

	/* 3. ctrl: in caso di timeout si riapre la connessione e si rimandano gli
	 * stessi byte, una volta sola (come chiaki-ng) */
	uint64_t local = 0;
	rl = dw_session_build_ctrl(req, req_cap, host_ip, &s->crypt, reg->regist_key, s->did,
	                           DW_SESSION_STREAMING_H264, &local);
	if (rl < 0)
		return DW_ERR_BUFFER;
	dw_socket c = DW_INVALID_SOCKET;
	for (int attempt = 0; attempt < 2; attempt++) {
		c = dw_tcp_connect(host_ip, DW_SESSION_PORT, SESSION_TIMEOUT_MS);
		if (!dw_sock_valid(c)) {
			DW_LOGE("sessione: connessione per il ctrl non riuscita");
			return DW_ERR_NETWORK;
		}
		DW_LOGD("sessione: richiesta ctrl (%d byte)%s", rl, attempt ? ", secondo tentativo" : "");
		e = http_exchange(c, req, (size_t)rl, buf, sizeof(s->work.buf), &blen, resp);
		if (e == DW_ERR_TIMEOUT && attempt == 0) {
			DW_LOGW("sessione: nessuna risposta alla richiesta ctrl, riprovo");
			dw_sock_close(c);
			continue;
		}
		break;
	}
	if (e != DW_OK) {
		DW_LOGE("sessione: risposta ctrl non ricevuta (%s)", dw_err_str(e));
		dw_sock_close(c);
		return e;
	}
	uint64_t remote = 0;
	e = dw_session_parse_ctrl(resp, &s->crypt, &remote, &s->server_type, &s->prohibit);
	log_headers(e == DW_OK ? DW_LOG_DEBUG : DW_LOG_ERROR, "ctrl", resp);
	if (e == DW_ERR_REFUSED) {
		code = reason_of(resp);
		if (reason)
			*reason = code;
		DW_LOGE("sessione: ctrl rifiutato (HTTP %d, motivo 0x%08lx: %s)", resp->status,
		        (unsigned long)code, dw_rp_reason_str(code));
		dw_sock_close(c);
		return e;
	}
	if (e != DW_OK) {
		DW_LOGE("sessione: RP-Server-Type non valido nella risposta ctrl");
		dw_sock_close(c);
		return e;
	}
	/* Una PS5 risponde Content-Length: 0 e i byte successivi sono già frame: un
	 * corpo verrebbe letto come frame, quindi si rifiuta (come playactor). */
	if (dw_http_content_length(resp) > 0) {
		DW_LOGE("sessione: risposta ctrl con un corpo inatteso (Content-Length %ld)",
		        dw_http_content_length(resp));
		dw_sock_close(c);
		return DW_ERR_PARSE;
	}
	if (s->server_type < 0)
		DW_LOGW("sessione: RP-Server-Type assente o corto, contatore remoto fermo a 0");
	else if (s->server_type != 2)
		DW_LOGW("sessione: RP-Server-Type %d invece di 2 (PS5): chiavi o contatori probabilmente errati",
		        s->server_type);
	if (s->prohibit)
		DW_LOGW("sessione: la console segnala contenuto non trasmissibile (RP-Prohibit 1)");

	dw_ctrl_init(&s->ctrl, &s->crypt, local, remote);
	if (blen > resp->header_len &&
	    dw_ctrl_feed(&s->ctrl, (const uint8_t *)buf + resp->header_len, blen - resp->header_len) != DW_OK) {
		dw_sock_close(c);
		return DW_ERR_BUFFER;
	}
	s->sock = c;
	DW_LOGI("sessione: canale ctrl aperto con %s (server type %d) in %llu ms", dw_log_ip(host_ip), s->server_type,
	        (unsigned long long)(dw_time_ms() - s->started_ms));
	return DW_OK;
}

/* Alla fine di un avvio, riuscito o no. Se non è riuscito anche il contesto di cifratura: da lì si risale alla RP-Key, e
 * la struttura resta a chi ha chiamato */
static dw_err start_fine(dw_session *s, dw_err e, char *req, size_t req_cap, uint8_t nonce[16])
{
	dw_psn_wipe(req, req_cap);
	dw_psn_wipe(nonce, 16);
	if (e != DW_OK && s) {
		dw_psn_wipe(&s->crypt, sizeof(s->crypt));
		dw_psn_wipe(&s->ctrl.crypt, sizeof(s->ctrl.crypt));
	}
	return e;
}

dw_err dw_session_start(dw_session *s, const dw_registration *reg, const char *host_ip, uint32_t *reason)
{
	char req[1024];
	uint8_t nonce[16];
	return start_fine(s, start_tcp(s, reg, host_ip, reason, req, sizeof(req), nonce), req, sizeof(req), nonce);
}

/* ------------------------------------------------------------ fuori casa: RUDP */

/* Una richiesta HTTP dentro RUDP (con il suo INIT/COOKIE): la risposta va in
 * s->work.buf e l'intestazione in s->work.resp. */
static dw_err rudp_http(dw_session *s, uint16_t *remote, const char *req, size_t req_len,
                        size_t *blen)
{
	dw_err e = dw_rudp_handshake(s->rudp, remote);
	if (e != DW_OK)
		return e;
	e = dw_rudp_request(s->rudp, remote, req, req_len, (uint8_t *)s->work.buf,
	                    sizeof(s->work.buf) - 1, blen);
	if (e != DW_OK)
		return e;
	s->work.buf[*blen] = '\0';
	return dw_http_parse_response(s->work.buf, *blen, &s->work.resp) == DW_OK ? DW_OK : DW_ERR_PARSE;
}

static dw_err start_rudp(dw_session *s, const dw_registration *reg, dw_rudp *r, const char *host_ip, uint16_t ctrl_port,
                         uint32_t *reason, dw_session_rudp_info *info, char *req, size_t req_cap, uint8_t nonce[16])
{
	if (reason)
		*reason = 0;
	if (info)
		memset(info, 0, sizeof(*info));
	if (!s)
		return DW_ERR_INVALID;
	memset(s, 0, sizeof(*s));
	s->sock = DW_INVALID_SOCKET;
	s->server_type = -1;
	if (!reg || !r || !host_ip || !ctrl_port)
		return DW_ERR_INVALID;
	s->target = reg->target;
	if (!dw_target_is_supported(s->target))
		return DW_ERR_UNSUPPORTED;
	dw_strlcpy(s->host, host_ip, sizeof(s->host));
	s->started_ms = dw_time_ms();
	s->rudp = r;
	dw_http_response *resp = &s->work.resp;
	size_t blen = 0;
	uint16_t remote = 0;

	/* 1. init (con FINISH) */
	int rl = dw_session_build_init_port(req, req_cap, host_ip, ctrl_port, reg->regist_key_hex);
	if (rl < 0) {
		s->rudp = NULL;
		return DW_ERR_INVALID;
	}
	dw_err e = rudp_http(s, &remote, req, (size_t)rl, &blen);
	if (info)
		info->init_ms = (uint32_t)(dw_time_ms() - s->started_ms);
	if (e != DW_OK) {
		DW_LOGE("sessione (RUDP): risposta all'init non ricevuta (%s)", dw_err_str(e));
		s->rudp = NULL;
		return e;
	}
	if (info)
		info->init_status = resp->status;
	dw_err fe = dw_rudp_finish(r, remote);
	if (info)
		info->init_finish_ok = fe == DW_OK;
	if (fe != DW_OK)
		DW_LOGW("sessione (RUDP): FINISH dopo l'init non arrivato (%s), proseguo", dw_err_str(fe));
	uint32_t code = 0;
	e = dw_session_parse_init(resp, nonce, &code);
	if (reason)
		*reason = code;
	log_headers(e == DW_OK ? DW_LOG_DEBUG : DW_LOG_ERROR, "init", resp);
	if (e != DW_OK) {
		if (e == DW_ERR_REFUSED)
			DW_LOGE("sessione (RUDP): init rifiutato (HTTP %d, motivo 0x%08lx: %s)", resp->status,
			        (unsigned long)code, dw_rp_reason_str(code));
		else
			DW_LOGE("sessione (RUDP): RP-Nonce assente o non valido");
		s->rudp = NULL;
		return e;
	}

	/* 2. chiavi e device id */
	e = dw_rpcrypt_init_session(&s->crypt, s->target, nonce, reg->rp_key);
	if (e != DW_OK) {
		s->rudp = NULL;
		return e;
	}
	uint8_t rnd[16];
	if (dw_random_bytes(rnd, sizeof(rnd)) != DW_OK) {
		s->rudp = NULL;
		return DW_ERR_CRYPTO;
	}
	dw_session_make_did(rnd, s->did);
	dw_sleep_ms(SESSION_INIT_TO_CTRL_MS);

	/* 3. ctrl: stesso socket, nuovo INIT/COOKIE; niente FINISH (il canale resta aperto) */
	uint64_t local = 0;
	rl = dw_session_build_ctrl_port(req, req_cap, host_ip, ctrl_port, &s->crypt, reg->regist_key,
	                                s->did, DW_SESSION_STREAMING_H264, &local);
	if (rl < 0) {
		s->rudp = NULL;
		return DW_ERR_BUFFER;
	}
	local++; /* PS5 su RUDP: il primo messaggio ctrl cifrato usa il contatore 6 */
	e = rudp_http(s, &remote, req, (size_t)rl, &blen);
	if (e == DW_ERR_TIMEOUT) {
		DW_LOGW("sessione (RUDP): nessuna risposta alla richiesta ctrl, riprovo");
		e = rudp_http(s, &remote, req, (size_t)rl, &blen);
	}
	if (info)
		info->ctrl_ms = (uint32_t)(dw_time_ms() - s->started_ms);
	if (e != DW_OK) {
		DW_LOGE("sessione (RUDP): risposta ctrl non ricevuta (%s)", dw_err_str(e));
		s->rudp = NULL;
		return e;
	}
	if (info)
		info->ctrl_status = resp->status;
	if (dw_rudp_send_ack(r, remote) != DW_OK) {
		s->rudp = NULL;
		return DW_ERR_NETWORK;
	}
	uint64_t rem = 0;
	e = dw_session_parse_ctrl(resp, &s->crypt, &rem, &s->server_type, &s->prohibit);
	log_headers(e == DW_OK ? DW_LOG_DEBUG : DW_LOG_ERROR, "ctrl", resp);
	if (e != DW_OK) {
		if (e == DW_ERR_REFUSED) {
			code = reason_of(resp);
			if (reason)
				*reason = code;
			DW_LOGE("sessione (RUDP): ctrl rifiutato (HTTP %d, motivo 0x%08lx: %s)", resp->status,
			        (unsigned long)code, dw_rp_reason_str(code));
		} else {
			DW_LOGE("sessione (RUDP): RP-Server-Type non valido nella risposta ctrl");
		}
		s->rudp = NULL;
		return e;
	}
	if (s->server_type < 0)
		DW_LOGW("sessione (RUDP): RP-Server-Type assente o corto, contatore remoto fermo a 0");
	else if (s->server_type != 2)
		DW_LOGW("sessione (RUDP): RP-Server-Type %d invece di 2 (PS5): chiavi o contatori errati?",
		        s->server_type);
	if (s->prohibit)
		DW_LOGW("sessione (RUDP): la console segnala contenuto non trasmissibile (RP-Prohibit 1)");
	dw_ctrl_init(&s->ctrl, &s->crypt, local, rem);
	/* byte oltre l'intestazione: frame già arrivati con la risposta (come chiaki-ng) */
	if (blen > resp->header_len &&
	    dw_ctrl_feed(&s->ctrl, (const uint8_t *)s->work.buf + resp->header_len, blen - resp->header_len) !=
	        DW_OK) {
		s->rudp = NULL;
		return DW_ERR_BUFFER;
	}
	s->rudp_remote = remote;
	s->link = DW_SESSION_OPEN;
	DW_LOGI("sessione (RUDP): canale ctrl aperto (server type %d) in %llu ms", s->server_type,
	        (unsigned long long)(dw_time_ms() - s->started_ms));
	return DW_OK;
}

dw_err dw_session_start_rudp(dw_session *s, const dw_registration *reg, dw_rudp *r, const char *host_ip, uint16_t ctrl_port,
                             uint32_t *reason, dw_session_rudp_info *info)
{
	char req[1024];
	uint8_t nonce[16];
	dw_err e = start_rudp(s, reg, r, host_ip, ctrl_port, reason, info, req, sizeof(req), nonce);
	return start_fine(s, e, req, sizeof(req), nonce);
}

static bool is_open(const dw_session *s)
{
	return s->rudp ? s->link == DW_SESSION_OPEN : dw_sock_valid(s->sock);
}

dw_err dw_session_send(dw_session *s, uint16_t type, const uint8_t *payload, size_t len)
{
	if (!s || !is_open(s))
		return DW_ERR_NETWORK;
	uint8_t frame[DW_CTRL_HEADER_SIZE + 512];
	size_t fl = len <= 512 ? dw_ctrl_build(&s->ctrl, type, payload, len, frame, sizeof(frame)) : 0;
	if (fl == 0)
		return DW_ERR_BUFFER;
	DW_LOGV("sessione: ctrl -> %s (0x%04x), %zu byte", dw_ctrl_type_name(type), type, len);
	if (s->rudp)
		return dw_rudp_send_frame(s->rudp, frame, fl);
	return dw_sock_send_all(s->sock, frame, fl);
}

dw_err dw_session_send_mic_connect(dw_session *s)
{
	return dw_session_send(s, DW_CTRL_MIC_CONNECT, dw_mic_connect_payload, sizeof(dw_mic_connect_payload));
}

dw_err dw_session_send_mic_toggle(dw_session *s, bool active, uint8_t active_byte)
{
	uint8_t p[4];
	dw_mic_toggle_payload(active, active_byte, p);
	return dw_session_send(s, DW_CTRL_MIC_TOGGLE, p, sizeof(p));
}

void dw_session_use_fallback_id(dw_session *s)
{
	if (dw_ctrl_fallback_session_id(s->session_id, sizeof(s->session_id)) != DW_OK)
		dw_strlcpy(s->session_id, "0", sizeof(s->session_id)); /* non dovrebbe mai accadere */
	s->session_id_fallback = true;
	s->have_session_id = true;
}

static dw_err handle_frame(dw_session *s, uint16_t type, const uint8_t *p, size_t len)
{
	uint64_t t = dw_time_ms() - s->started_ms;
	DW_LOGD("sessione: ctrl <- %s (0x%04x), %zu byte, +%llu ms", dw_ctrl_type_name(type), type, len,
	        (unsigned long long)t);
	switch (type) {
	case DW_CTRL_LOGIN:
		if (len >= 1 && p[0] == 0) {
			s->login_ok = true;
			DW_LOGI("sessione: login accettato dalla console");
		} else if (len >= 1 && p[0] == 1) {
			/* "PIN errato" ha senso solo come risposta a un nostro PIN, che non
			 * mandiamo mai: come chiaki-ng si avvisa e si prosegue */
			DW_LOGW("sessione: LOGIN \"PIN errato\" senza che il PIN sia stato chiesto");
		} else {
			DW_LOGE("sessione: LOGIN con valore inatteso (%zu byte, primo 0x%02x): probabile "
			        "disallineamento del contatore remoto",
			        len, len ? p[0] : 0);
		}
		break;
	case DW_CTRL_LOGIN_PIN_REQ:
		DW_LOGE("sessione: la console chiede il passcode di login, non ancora supportato");
		return DW_ERR_UNSUPPORTED;
	case DW_CTRL_SESSION_ID:
		if (s->have_session_id) {
			DW_LOGD("sessione: SESSION_ID ripetuto, ignorato");
			break;
		}
		s->session_id_msg_ms = t;
		if (dw_ctrl_parse_session_id(p, len, s->session_id, sizeof(s->session_id)) == DW_OK) {
			s->have_session_id = true;
			DW_LOGI("sessione: ID di sessione ricevuto (%zu caratteri) dopo %llu ms", strlen(s->session_id),
			        (unsigned long long)t);
		} else if (len == 17 && p[0] == 0x10 && memcmp(p + 1, "InvalidSessionId", 16) == 0) {
			/* la nostra PS5 lo manda sempre, anche in casa (docs/OSSERVAZIONI.md): testo
			 * fisso, quindi decifrato bene; come chiaki-ng si usa un ID di ripiego */
			s->session_id_invalid = true;
			DW_LOGI("sessione: la console ha mandato \"InvalidSessionId\" dopo %llu ms (come in casa): uso "
			        "un ID di ripiego", (unsigned long long)t);
			dw_session_use_fallback_id(s);
		} else {
			DW_LOGW("sessione: ID di sessione non valido (%zu byte), uso un ID di ripiego", len);
			dw_log_hexdump(DW_LOG_DEBUG, "sessione: SESSION_ID", p, len);
			dw_session_use_fallback_id(s);
		}
		break;
	case DW_CTRL_HEARTBEAT_REQ: {
		s->heartbeats++;
		dw_err e = dw_session_send(s, DW_CTRL_HEARTBEAT_REP, NULL, 0);
		if (e != DW_OK)
			return e;
		if (s->rudp) {
			/* su RUDP una risposta può perdersi: da qui in poi parte anche da sola */
			s->hb_auto = true;
			s->hb_rep_last_ms = dw_time_ms();
		}
		DW_LOGD("sessione: heartbeat n. %u, risposto", (unsigned)s->heartbeats);
		break;
	}
	case DW_CTRL_SWITCH_TO_STREAM:
		/* fuori casa: conferma di "passa allo stream" (payload vuoto, come chiaki-ng) */
		if (!s->stream_switch_ok) {
			s->stream_switch_ok = true;
			s->stream_switch_ms = t;
			DW_LOGI("sessione: la console conferma il passaggio allo stream dopo %llu ms%s",
			        (unsigned long long)t, len ? " (payload non vuoto)" : "");
		} else {
			DW_LOGD("sessione: conferma del passaggio allo stream ripetuta, ignorata");
		}
		break;
	case DW_CTRL_DISPLAYA:
	case DW_CTRL_DISPLAYB:
		dw_log_hexdump(DW_LOG_DEBUG, dw_ctrl_type_name(type), p, len);
		break;
	case DW_CTRL_GOTO_BED_REP:
		/* la console ha ricevuto il GOTO_BED e va a riposo */
		s->bed_reply = true;
		s->bed_reply_code =
			len >= 4 ? (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | (uint32_t)p[3] : 0;
		DW_LOGI("sessione: la console conferma il riposo (risposta %u, %zu byte)", (unsigned)s->bed_reply_code, len);
		break;
	default: {
		/* il primo di ogni tipo nel registro normale (solo tipo e lunghezza), il contenuto
		 * solo nel log di debug */
		bool seen = false;
		for (unsigned i = 0; i < s->unknown_types_n && !seen; i++)
			seen = s->unknown_types[i] == type;
		if (!seen && s->unknown_types_n < sizeof(s->unknown_types) / sizeof(s->unknown_types[0])) {
			s->unknown_types[s->unknown_types_n++] = type;
			DW_LOGI("sessione: messaggio ctrl 0x%04x mai visto (%zu byte, +%llu ms)", type, len,
			        (unsigned long long)t);
		}
		dw_log_hexdump(DW_LOG_DEBUG, "sessione: messaggio non gestito", p, len);
		break;
	}
	}
	return DW_OK;
}

static dw_err link_lost(dw_session *s, dw_session_link how)
{
	s->link = how;
	DW_LOGW("sessione: canale ctrl %s dopo %llu ms",
	        how == DW_SESSION_CLOSED_BY_CONSOLE ? "chiuso dalla console" : "interrotto (reset o errore di rete)",
	        (unsigned long long)(dw_time_ms() - s->started_ms));
	if (!s->rudp) /* il socket RUDP è del chiamante */
		dw_sock_close(s->sock);
	s->sock = DW_INVALID_SOCKET;
	return DW_ERR_NETWORK;
}

/* Elabora i frame completi già nel buffer. DW_OK, oppure l'esito da restituire. */
static dw_err process_frames(dw_session *s)
{
	while (true) {
		uint16_t type = 0;
		size_t len = 0;
		int r = dw_ctrl_next(&s->ctrl, &type, s->work.payload, sizeof(s->work.payload), &len);
		if (r < 0) {
			DW_LOGE("sessione: frame ctrl non valido (%s)", dw_err_str((dw_err)r));
			return link_lost(s, DW_SESSION_BROKEN);
		}
		if (r == 0)
			return DW_OK;
		dw_err e = handle_frame(s, type, s->work.payload, len);
		if (e == DW_ERR_NETWORK)
			return link_lost(s, DW_SESSION_BROKEN);
		if (e != DW_OK)
			return e;
	}
}

/* Frame ritrasmesso dalla console (nostro ACK perso)? Va confermato di nuovo ma non
 * decifrato due volte, altrimenti il contatore remoto si disallinea. */
static bool rudp_seen(dw_session *s, uint16_t counter, const uint8_t *frame, size_t len)
{
	uint16_t type = (uint16_t)(frame[4] << 8 | frame[5]);
	for (int i = 0; i < DW_SESSION_RUDP_SEEN; i++)
		if (s->seen[i].len && s->seen[i].counter == counter && s->seen[i].len == len &&
		    s->seen[i].type == type)
			return true;
	s->seen[s->seen_pos].counter = counter;
	s->seen[s->seen_pos].len = (uint16_t)len;
	s->seen[s->seen_pos].type = type;
	s->seen_pos = (s->seen_pos + 1) % DW_SESSION_RUDP_SEEN;
	return false;
}

/* Un datagramma del canale ctrl su RUDP: conferme, frame, FINISH. */
static dw_err rudp_datagram(dw_session *s, const dw_rudp_msg *msgs, int k)
{
	uint16_t top_remote = (uint16_t)(msgs[0].counter + 1);
	bool ack = false, finish = false;
	for (int i = 0; i < k; i++) {
		dw_rudp_ctrl_item it;
		dw_rudp_ctrl_classify(&msgs[i], &it);
		if (it.has_acked)
			dw_rudp_on_acked(s->rudp, it.acked);
		ack |= it.ack_peer;
		finish |= it.finish;
		if (!it.frame)
			continue;
		if (rudp_seen(s, msgs[i].counter, it.frame, it.frame_len)) {
			s->frames_dup++;
			continue;
		}
		if (dw_ctrl_feed(&s->ctrl, it.frame, it.frame_len) != DW_OK) {
			DW_LOGE("sessione: buffer del canale ctrl pieno");
			return link_lost(s, DW_SESSION_BROKEN);
		}
	}
	if (ack) {
		s->rudp_remote = top_remote;
		/* conferma non partita: la console rimanda i dati e si conferma la volta dopo (controllo 1.0, A3) */
		if (dw_rudp_send_ack(s->rudp, top_remote) != DW_OK)
			s->rudp->send_errors++;
	}
	if (finish) {
		dw_err e = process_frames(s); /* prima i frame arrivati insieme al FINISH */
		if (e != DW_OK)
			return e;
		return link_lost(s, DW_SESSION_CLOSED_BY_CONSOLE);
	}
	return DW_OK;
}

#define RUDP_HEARTBEAT_REP_MS 4950

static dw_err pump_rudp(dw_session *s, int timeout_ms, bool until_session_id, bool fallback)
{
	if (s->link != DW_SESSION_OPEN)
		return DW_ERR_NETWORK;
	uint64_t deadline = dw_time_ms() + (uint64_t)(timeout_ms > 0 ? timeout_ms : 0);
	bool polled = false;
	dw_rudp_msg msgs[DW_RUDP_MSGS_MAX];
	while (true) {
		dw_err e = process_frames(s);
		if (e != DW_OK)
			return e;
		if (until_session_id && s->have_session_id)
			return DW_OK;
		/* ritrasmissioni e heartbeat spontaneo */
		if (dw_rudp_service(s->rudp) != DW_OK) {
			DW_LOGE("sessione: la console non conferma più i messaggi ctrl");
			return link_lost(s, DW_SESSION_BROKEN);
		}
		uint64_t now = dw_time_ms();
		if (s->hb_auto && now - s->hb_rep_last_ms >= RUDP_HEARTBEAT_REP_MS) {
			e = dw_session_send(s, DW_CTRL_HEARTBEAT_REP, NULL, 0);
			if (e == DW_ERR_NETWORK)
				return link_lost(s, DW_SESSION_BROKEN);
			s->hb_rep_last_ms = now;
			s->hb_auto_sent++;
		}
		if (now >= deadline && (timeout_ms > 0 || polled)) {
			if (until_session_id && fallback) {
				DW_LOGW("sessione: nessun SESSION_ID entro %d ms, uso un ID di ripiego", timeout_ms);
				dw_session_use_fallback_id(s);
			}
			return DW_OK;
		}
		uint64_t until = deadline;
		int resend = dw_rudp_next_resend_ms(s->rudp);
		if (resend >= 0 && now + (uint64_t)resend < until)
			until = now + (uint64_t)resend;
		if (s->hb_auto && s->hb_rep_last_ms + RUDP_HEARTBEAT_REP_MS < until)
			until = s->hb_rep_last_ms + RUDP_HEARTBEAT_REP_MS;
		int k = dw_rudp_recv(s->rudp, until > now ? (int)(until - now) : 0, msgs, DW_RUDP_MSGS_MAX);
		polled = true;
		if (k < 0)
			return link_lost(s, DW_SESSION_BROKEN);
		if (k == 0)
			continue;
		e = rudp_datagram(s, msgs, k);
		if (e != DW_OK)
			return e;
	}
}

/* fallback: alla scadenza senza ID si passa all'ID di ripiego */
static dw_err pump(dw_session *s, int timeout_ms, bool until_session_id, bool fallback)
{
	if (s && s->rudp)
		return pump_rudp(s, timeout_ms, until_session_id, fallback);
	if (!s || !dw_sock_valid(s->sock))
		return DW_ERR_NETWORK;
	uint64_t deadline = dw_time_ms() + (uint64_t)(timeout_ms > 0 ? timeout_ms : 0);
	bool polled = false; /* con timeout 0 si legge una volta sola ciò che è già arrivato */
	while (true) {
		dw_err pe = process_frames(s);
		if (pe != DW_OK)
			return pe;
		if (until_session_id && s->have_session_id)
			return DW_OK;
		uint64_t now = dw_time_ms();
		if (now >= deadline && (timeout_ms > 0 || polled)) {
			if (until_session_id && fallback) {
				/* come chiaki-ng: senza SESSION_ID si prosegue con un ID di ripiego */
				DW_LOGW("sessione: nessun SESSION_ID entro %d ms, uso un ID di ripiego", timeout_ms);
				dw_session_use_fallback_id(s);
			}
			return DW_OK;
		}
		/* Ricezione direttamente nello spazio libero del buffer dei frame: dopo il
		 * ciclo sopra resta sempre spazio, perché un frame valido sta in rx. */
		size_t space = sizeof(s->ctrl.rx) - s->ctrl.rx_len;
		if (space == 0) {
			DW_LOGE("sessione: buffer del canale ctrl pieno");
			return link_lost(s, DW_SESSION_BROKEN);
		}
		int n = dw_sock_recv_timeout(s->sock, s->ctrl.rx + s->ctrl.rx_len, space,
		                             deadline > now ? (int)(deadline - now) : 0);
		polled = true;
		if (n == DW_RECV_TIMEOUT)
			continue;
		if (n == 0)
			return link_lost(s, DW_SESSION_CLOSED_BY_CONSOLE);
		if (n < 0)
			return link_lost(s, DW_SESSION_BROKEN);
		s->ctrl.rx_len += (size_t)n;
	}
}

dw_err dw_session_pump(dw_session *s, int timeout_ms, bool until_session_id)
{
	return pump(s, timeout_ms, until_session_id, true);
}

dw_err dw_session_wait_id(dw_session *s, int timeout_ms)
{
	return pump(s, timeout_ms, true, false);
}

dw_err dw_session_send_stream_switch(dw_session *s)
{
	if (!s || !s->rudp)
		return DW_ERR_INVALID;
	if (s->link != DW_SESSION_OPEN)
		return DW_ERR_NETWORK;
	uint8_t rnd[16], frame[DW_RUDP_SWITCH_FRAME_SIZE];
	if (dw_random_bytes(rnd, sizeof(rnd)) != DW_OK)
		return DW_ERR_CRYPTO;
	dw_rudp_build_switch_frame(rnd, frame);
	dw_err e = dw_rudp_send_frame(s->rudp, frame, sizeof(frame));
	if (e == DW_OK) {
		s->stream_switch_sent = true;
		DW_LOGD("sessione: \"passa allo stream\" inviato (+%llu ms)",
		        (unsigned long long)(dw_time_ms() - s->started_ms));
	}
	return e;
}

dw_err dw_session_wait_stream_switch(dw_session *s, int timeout_ms)
{
	if (!s)
		return DW_ERR_INVALID;
	uint64_t deadline = dw_time_ms() + (uint64_t)(timeout_ms > 0 ? timeout_ms : 0);
	while (!s->stream_switch_ok) {
		uint64_t now = dw_time_ms();
		if (now >= deadline)
			break;
		/* a fette brevi: la conferma si vede appena il suo frame è elaborato */
		int slice = (int)(deadline - now);
		if (slice > 20)
			slice = 20;
		dw_err e = pump(s, slice, false, false);
		if (e != DW_OK)
			return e;
	}
	return DW_OK;
}

void dw_session_close(dw_session *s)
{
	if (!s)
		return;
	/* dal contesto di cifratura si risale alla RP-Key: con il canale chiuso non serve più */
	dw_psn_wipe(&s->crypt, sizeof(s->crypt));
	dw_psn_wipe(&s->ctrl.crypt, sizeof(s->ctrl.crypt));
	if (s->rudp) {
		/* su RUDP non c'è un messaggio di chiusura: la console chiude da sola senza
		 * heartbeat; il socket resta al chiamante */
		s->rudp = NULL;
		if (s->link == DW_SESSION_OPEN)
			s->link = DW_SESSION_BROKEN;
		return;
	}
	dw_sock_close(s->sock);
	s->sock = DW_INVALID_SOCKET;
}
