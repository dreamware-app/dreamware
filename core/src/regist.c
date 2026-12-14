/* SPDX-License-Identifier: AGPL-3.0-or-later */
#include "dw/regist.h"
#include "dw/crypto.h"
#include "dw/discovery.h"
#include "dw/http.h"
#include "dw/log.h"
#include "dw/net.h"
#include "dw/psn.h"

#include "rp_keys.h"

#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define REGIST_SEARCH_TIMEOUT_MS 3000
#define REGIST_CONNECT_TIMEOUT_MS 3000
/* Più largo dei 3 s di chiaki: dopo la POST il PIN è già consumato e la console
 * può aver accettato l'abbinamento, quindi conviene aspettare la risposta. */
#define REGIST_RECV_TIMEOUT_MS 10000
#define REGIST_AFTER_SEARCH_SLEEP_MS 100 /* la console non accetta subito la POST */
/* Valore dell'header HOST usato dai client esistenti: la console lo ignora. */
#define REGIST_HOST_HEADER "10.0.2.15"

const char *dw_rp_reason_str(uint32_t reason)
{
	switch (reason) {
	case DW_RP_REASON_REGIST_FAILED: return "registrazione rifiutata (PIN errato o scaduto)";
	case DW_RP_REASON_INVALID_PSN_ID: return "ID account PSN non valido";
	case DW_RP_REASON_IN_USE: return "un'altra sessione Remote Play è attiva";
	case DW_RP_REASON_CRASH: return "Remote Play si è bloccato sulla console";
	case DW_RP_REASON_RP_VERSION: return "versione di protocollo non corrispondente";
	case DW_RP_REASON_UNKNOWN: return "errore non specificato della console";
	default: return "motivo sconosciuto";
	}
}

dw_err dw_account_id_parse(const char *b64, uint8_t out[DW_PSN_ACCOUNT_ID_SIZE])
{
	if (!b64)
		return DW_ERR_INVALID;
	uint8_t tmp[16];
	int n = dw_base64_decode(b64, strlen(b64), tmp, sizeof(tmp));
	if (n == DW_PSN_ACCOUNT_ID_SIZE)
		memcpy(out, tmp, DW_PSN_ACCOUNT_ID_SIZE);
	dw_psn_wipe(tmp, sizeof(tmp));
	return n == DW_PSN_ACCOUNT_ID_SIZE ? DW_OK : DW_ERR_INVALID;
}

dw_err dw_regist_parse_pin(const char *s, uint32_t *pin)
{
	if (!s || strlen(s) != 8)
		return DW_ERR_INVALID;
	uint32_t v = 0;
	for (int i = 0; i < 8; i++) {
		if (s[i] < '0' || s[i] > '9')
			return DW_ERR_INVALID;
		v = v * 10u + (uint32_t)(s[i] - '0');
	}
	*pin = v;
	return DW_OK;
}

#define REGIST_PATH "/sie/ps5/rp/sess/rgst"

/* Segreti della registrazione PSN (NULL = registrazione con PIN). */
typedef struct {
	const uint8_t *custom_data1, *data1, *data2;
} psn_secrets;

static dw_err build_payload(dw_target target, const uint8_t ambassador[16], const char *account_id_b64,
                            uint32_t pin, const psn_secrets *psn, uint8_t *buf, size_t cap, size_t *len,
                            dw_rpcrypt *crypt)
{
	if (!dw_target_is_supported(target))
		return DW_ERR_UNSUPPORTED;
	uint8_t account[DW_PSN_ACCOUNT_ID_SIZE];
	if (dw_account_id_parse(account_id_b64, account) != DW_OK)
		return DW_ERR_INVALID;
	if (cap < DW_REGIST_PADDING_SIZE)
		return DW_ERR_BUFFER;

	/* Riempitivo: i client esistenti usano 'A'; da esso derivano due offset. */
	memset(buf, 'A', DW_REGIST_PADDING_SIZE);
	size_t key_0_off = buf[0x18D] & 0x1F;
	size_t key_1_off = buf[0] >> 3;

	uint8_t aeropause[16];
	dw_err e;
	if (psn) {
		e = dw_rpcrypt_init_regist_psn(crypt, target, ambassador, key_0_off, psn->custom_data1,
		                               psn->data1, psn->data2);
		if (e == DW_OK)
			e = dw_rpcrypt_aeropause_psn(target, key_1_off, crypt->ambassador, aeropause);
	} else {
		e = dw_rpcrypt_init_regist(crypt, target, ambassador, key_0_off, pin);
		if (e == DW_OK)
			e = dw_rpcrypt_aeropause(target, key_1_off, crypt->ambassador, aeropause);
	}
	if (e != DW_OK)
		return e;
	memcpy(buf + 0xC7, aeropause + 8, 8);
	memcpy(buf + 0x191, aeropause, 8);

	/* Testo interno: ID account ricodificato in forma canonica. */
	char account_b64[16];
	if (dw_base64_encode(account, sizeof(account), account_b64, sizeof(account_b64)) < 0)
		return DW_ERR_BUFFER;
	char *inner = (char *)buf + DW_REGIST_PADDING_SIZE;
	size_t inner_cap = cap - DW_REGIST_PADDING_SIZE;
	int n = snprintf(inner, inner_cap, "Client-Type: %s\r\nNp-AccountId: %s\r\n",
	                 dw_rp_regist_client_type, account_b64);
	if (n < 0 || (size_t)n >= inner_cap)
		return DW_ERR_BUFFER;
	e = dw_rpcrypt_encrypt(crypt, 0, (uint8_t *)inner, (uint8_t *)inner, (size_t)n);
	if (e != DW_OK)
		return e;
	*len = DW_REGIST_PADDING_SIZE + (size_t)n;
	return DW_OK;
}

dw_err dw_regist_build_payload(dw_target target, const uint8_t ambassador[16],
                               const char *account_id_b64, uint32_t pin, uint8_t *buf,
                               size_t cap, size_t *len, dw_rpcrypt *crypt)
{
	return build_payload(target, ambassador, account_id_b64, pin, NULL, buf, cap, len, crypt);
}

dw_err dw_regist_build_payload_psn(dw_target target, const uint8_t ambassador[16],
                                   const char *account_id_b64, const uint8_t custom_data1[16],
                                   const uint8_t data1[16], const uint8_t data2[16], uint8_t *buf,
                                   size_t cap, size_t *len, dw_rpcrypt *crypt)
{
	if (!custom_data1 || !data1 || !data2)
		return DW_ERR_INVALID;
	psn_secrets s = {custom_data1, data1, data2};
	return build_payload(target, ambassador, account_id_b64, 0, &s, buf, cap, len, crypt);
}

int dw_regist_build_header(char *buf, size_t cap, dw_target target, size_t payload_len)
{
	return dw_regist_build_header_host(buf, cap, target, payload_len, REGIST_HOST_HEADER);
}

int dw_regist_build_header_host(char *buf, size_t cap, dw_target target, size_t payload_len,
                                const char *host)
{
	const char *ver = dw_target_rp_version(target);
	if (!dw_target_is_supported(target) || !ver || !host || !host[0] || strpbrk(host, "\r\n"))
		return -1;
	/* Formato identico a quello dei client esistenti, incluso il frammento
	 * " HTTP/1.1" ripetuto sulla seconda riga, che la console tollera: in una
	 * registrazione non vale la pena rischiare variazioni. */
	int n = snprintf(buf, cap,
	                 "POST %s HTTP/1.1\r\n HTTP/1.1\r\n"
	                 "HOST: %s\r\n"
	                 "User-Agent: remoteplay Windows\r\n"
	                 "Connection: close\r\n"
	                 "Content-Length: %llu\r\n"
	                 "RP-Version: %s\r\n"
	                 "\r\n",
	                 REGIST_PATH, host, (unsigned long long)payload_len, ver);
	if (n < 0 || (size_t)n >= cap)
		return -1;
	return n;
}

static bool hex_field(const char *value, uint8_t *out, size_t want, bool exact)
{
	size_t hl = strlen(value);
	if (hl == 0 || hl % 2 || hl / 2 > want || (exact && hl / 2 != want))
		return false;
	memset(out, 0, want);
	return dw_hex_decode(value, hl, out, want) >= 0;
}

/* h (DW_HTTP_MAX_HEADERS posti): di chi chiama, che lo azzera (RegistKey e RP-Key restano lì in chiaro) */
static dw_err parse_payload(const dw_rpcrypt *crypt, dw_target target, uint8_t *body, size_t len, dw_registration *out,
                            dw_http_header *h)
{
	if (!dw_target_is_supported(target))
		return DW_ERR_UNSUPPORTED;
	dw_err e = dw_rpcrypt_decrypt(crypt, 0, body, body, len);
	if (e != DW_OK)
		return e;

	int n = dw_http_parse_header_lines((const char *)body, len, h, DW_HTTP_MAX_HEADERS);
	/* Log dettagliato SENZA segreti né identificativi: l'output -vv finisce spesso in
	 * chat e segnalazioni. Oltre alle chiavi (RP-Key, PS5-RegistKey, AP-Key) la risposta
	 * porta MAC e nome della console e i dati del Wi-Fi (AP-Ssid, AP-Bssid): di ogni
	 * intestazione si scrivono solo nome e lunghezza, il valore solo per RP-KeyType. */
	for (int i = 0; i < n; i++) {
		if (strcmp(h[i].key, "RP-KeyType") == 0)
			DW_LOGV("registrazione: %s: %s", h[i].key, h[i].value);
		else
			DW_LOGV("registrazione: %s: <%zu caratteri, non mostrato>", h[i].key, strlen(h[i].value));
	}
	if (n == 0) /* niente hexdump: se la decifratura fosse giusta conterrebbe chiavi in chiaro */
		DW_LOGV("registrazione: risposta decifrata senza intestazioni leggibili (%zu byte, non mostrata)", len);

	const char *rk = dw_http_header_get(h, n, "PS5-RegistKey");
	const char *key = dw_http_header_get(h, n, "RP-Key");
	const char *mac = dw_http_header_get(h, n, "PS5-Mac");
	const char *nick = dw_http_header_get(h, n, "PS5-Nickname");
	const char *ktype = dw_http_header_get(h, n, "RP-KeyType");

	memset(out, 0, sizeof(*out));
	out->target = target;
	if (!rk || strlen(rk) >= sizeof(out->regist_key_hex) ||
	    !hex_field(rk, out->regist_key, sizeof(out->regist_key), false)) {
		DW_LOGE("registrazione: RegistKey assente o non valida");
		if (rk)
			DW_LOGE("registrazione: RegistKey di %zu caratteri (attesi da 2 a 32, esadecimali)",
			        strlen(rk));
		return DW_ERR_PARSE;
	}
	dw_strlcpy(out->regist_key_hex, rk, sizeof(out->regist_key_hex));
	/* Solo un avviso: rifiutare qui farebbe perdere un abbinamento già accettato. */
	uint64_t cred = 0;
	if (dw_regist_key_to_credential(rk, &cred) != DW_OK)
		DW_LOGW("registrazione: RegistKey (%zu caratteri) non convertibile nella credenziale "
		        "del wake: il wake potrebbe non funzionare", strlen(rk));
	dw_psn_wipe(&cred, sizeof(cred));
	if (!key || !hex_field(key, out->rp_key, sizeof(out->rp_key), true)) {
		if (key)
			DW_LOGE("registrazione: RP-Key di %zu caratteri, attesi 32 esadecimali", strlen(key));
		else
			DW_LOGE("registrazione: RP-Key assente");
		return DW_ERR_PARSE;
	}
	if (!mac || !hex_field(mac, out->mac, sizeof(out->mac), true)) {
		if (mac && dw_log_riservato())
			DW_LOGE("registrazione: MAC di %zu caratteri non valido, attesi 12 esadecimali", strlen(mac));
		else if (mac) /* il MAC non è un segreto, ma fuori dalle build di sviluppo nel registro non va */
			DW_LOGE("registrazione: MAC \"%s\" non valido, attesi 12 caratteri esadecimali", mac);
		else
			DW_LOGE("registrazione: MAC assente");
		return DW_ERR_PARSE;
	}
	if (nick)
		dw_strlcpy(out->nickname, nick, sizeof(out->nickname));
	if (ktype)
		out->key_type = (uint32_t)strtoul(ktype, NULL, 0);
	return DW_OK;
}

dw_err dw_regist_parse_payload(const dw_rpcrypt *crypt, dw_target target, uint8_t *body, size_t len,
                               dw_registration *out)
{
	dw_http_header h[DW_HTTP_MAX_HEADERS];
	dw_err e = parse_payload(crypt, target, body, len, out, h);
	dw_psn_wipe(h, sizeof(h));
	return e;
}

/* Probe UDP: la console risponde solo con la schermata di abbinamento aperta. */
static dw_err regist_probe(const char *host_ip)
{
	struct sockaddr_in to;
	if (dw_addr_ipv4(host_ip, DW_REGIST_PORT, &to) != DW_OK)
		return DW_ERR_INVALID;
	dw_socket s = dw_udp_open();
	if (!dw_sock_valid(s))
		return DW_ERR_NETWORK;
	if (dw_sock_bind_any(s, 0) != DW_OK) {
		dw_sock_close(s);
		return DW_ERR_NETWORK;
	}
	const char *src = "SRC3"; /* PS5 */
	const char *res = "RES3";
	if (dw_sock_sendto(s, src, 5 /* con NUL */, &to) != 5) {
		dw_sock_close(s);
		return DW_ERR_NETWORK;
	}
	dw_err result = DW_ERR_TIMEOUT;
	uint64_t deadline = dw_time_ms() + REGIST_SEARCH_TIMEOUT_MS;
	char buf[256];
	while (true) {
		/* una sola lettura dell'orologio per giro: niente timeout negativi (= infinito) */
		uint64_t now = dw_time_ms();
		if (now >= deadline)
			break;
		struct sockaddr_in from;
		int n = dw_sock_recvfrom_timeout(s, buf, sizeof(buf), &from, (int)(deadline - now));
		if (n < 0) {
			result = DW_ERR_NETWORK;
			break;
		}
		if (n == 0)
			continue;
		char ip[46];
		dw_addr_to_str(&from, ip, sizeof(ip));
		if (n >= 4 && from.sin_addr.s_addr == to.sin_addr.s_addr && memcmp(buf, res, 4) == 0) {
			DW_LOGI("registrazione: la console ha risposto alla ricerca (%s:%u)", dw_log_ip(ip),
			        (unsigned)ntohs(from.sin_port));
			result = DW_OK;
			break;
		}
		DW_LOGD("registrazione: datagramma inatteso da %s:%u (%d byte)", dw_log_ip(ip),
		        (unsigned)ntohs(from.sin_port), n);
		dw_log_hexdump(DW_LOG_VERBOSE, "registrazione: datagramma", buf, (size_t)n);
	}
	dw_sock_close(s);
	return result;
}

dw_err dw_regist_run(const char *host_ip, dw_target target, const char *account_id_b64,
                     uint32_t pin, dw_registration *out, uint32_t *reason, dw_regist_raw *raw)
{
	if (reason)
		*reason = 0;
	if (raw)
		raw->len = 0;
	if (!host_ip || !out)
		return DW_ERR_INVALID;
	if (!dw_target_is_supported(target))
		return DW_ERR_UNSUPPORTED;

	/* I buffer con segreti (nonce, chiave che nasce dal PIN, richiesta con l'ID account, risposta decifrata con
	 * RegistKey e RP-Key) si azzerano all'uscita unica in fondo, come nella registrazione PSN. */
	uint8_t ambassador[16];
	uint8_t payload[1024];
	char resp_buf[4096];
	dw_rpcrypt crypt;
	memset(&crypt, 0, sizeof(crypt));
	memset(payload, 0, sizeof(payload));
	memset(resp_buf, 0, sizeof(resp_buf));
	size_t payload_len = 0, resp_len = 0;
	dw_err e = DW_OK;
	if (dw_random_bytes(ambassador, sizeof(ambassador)) != DW_OK) {
		e = DW_ERR_CRYPTO;
		goto out;
	}
	e = dw_regist_build_payload(target, ambassador, account_id_b64, pin, payload, sizeof(payload), &payload_len,
	                            &crypt);
	if (e != DW_OK) {
		DW_LOGE("registrazione: impossibile preparare la richiesta (%s)", dw_err_str(e));
		goto out;
	}
	char header[512];
	int hl = dw_regist_build_header(header, sizeof(header), target, payload_len);
	if (hl < 0) {
		e = DW_ERR_BUFFER;
		goto out;
	}

	DW_LOGI("registrazione: cerco la console %s (schermata \"Collega dispositivo\" aperta?)", dw_log_ip(host_ip));
	e = regist_probe(host_ip);
	if (e != DW_OK) {
		if (e == DW_ERR_TIMEOUT)
			DW_LOGE("registrazione: nessuna risposta. Sulla console apri Impostazioni > Sistema > "
			        "Riproduzione remota > Collega dispositivo e riprova mentre il PIN è visibile.");
		goto out;
	}
	dw_sleep_ms(REGIST_AFTER_SEARCH_SLEEP_MS);

	dw_socket s = dw_tcp_connect(host_ip, DW_REGIST_PORT, REGIST_CONNECT_TIMEOUT_MS);
	if (!dw_sock_valid(s)) {
		e = DW_ERR_NETWORK;
		goto out;
	}
	DW_LOGD("registrazione: invio richiesta (%d + %zu byte)", hl, payload_len);
	/* l'intestazione non contiene segreti; il payload è cifrato */
	dw_log_hexdump(DW_LOG_VERBOSE, "registrazione: intestazione inviata", header, (size_t)hl);
	e = dw_sock_send_all(s, header, (size_t)hl);
	if (e == DW_OK)
		e = dw_sock_send_all(s, payload, payload_len);
	if (e != DW_OK) {
		dw_sock_close(s);
		goto out;
	}

	dw_http_response resp;
	e = dw_http_recv_response(s, resp_buf, sizeof(resp_buf), &resp_len, &resp,
	                          REGIST_RECV_TIMEOUT_MS);
	dw_sock_close(s);
	if (e != DW_OK) {
		DW_LOGE("registrazione: risposta non ricevuta (%s)", dw_err_str(e));
		goto out;
	}
	/* L'intestazione esterna non contiene segreti (le chiavi sono nel corpo cifrato): se la console rifiuta, la si
	 * mostra tutta per capire il motivo. Nel registro riservato i valori sono solo quelli dell'elenco chiuso. */
	dw_log_level hl_level = resp.status == 200 ? DW_LOG_DEBUG : DW_LOG_ERROR;
	dw_log(hl_level, "registrazione: risposta HTTP %d, %d header, corpo di %ld byte", resp.status,
	       resp.n_headers, dw_http_content_length(&resp));
	for (int i = 0; i < resp.n_headers; i++)
		dw_log(hl_level, "registrazione:   %s: %s", resp.headers[i].key,
		       dw_log_riservato() && !dw_http_header_da_registro(resp.headers[i].key) ? "<non mostrato>"
		                                                                             : resp.headers[i].value);
	if (resp.status != 200) {
		const char *rs = dw_http_header_get(resp.headers, resp.n_headers, "RP-Application-Reason");
		uint32_t code = rs ? (uint32_t)strtoul(rs, NULL, 16) : 0;
		if (reason)
			*reason = code;
		DW_LOGE("registrazione: la console ha risposto %d, motivo 0x%08" PRIx32 " (%s)", resp.status,
		        code, dw_rp_reason_str(code));
		e = DW_ERR_REFUSED;
		goto out;
	}
	long cl = dw_http_content_length(&resp);
	if (cl <= 0 || resp.header_len + (size_t)cl > resp_len) {
		DW_LOGE("registrazione: risposta senza corpo valido");
		e = DW_ERR_PARSE;
		goto out;
	}
	uint8_t *body = (uint8_t *)resp_buf + resp.header_len;
	e = dw_regist_parse_payload(&crypt, target, body, (size_t)cl, out);
	/* parse_payload decifra in place prima di interpretare */
	if (raw && (size_t)cl <= sizeof(raw->data)) {
		memcpy(raw->data, body, (size_t)cl);
		raw->len = (size_t)cl;
	}
	if (e != DW_OK) {
		DW_LOGE("registrazione: la console ha accettato l'abbinamento (HTTP 200) ma la risposta "
		        "non è stata interpretata");
		goto out;
	}
	dw_strlcpy(out->host_addr, host_ip, sizeof(out->host_addr));
out:
	dw_psn_wipe(ambassador, sizeof(ambassador));
	dw_psn_wipe(payload, sizeof(payload));
	dw_psn_wipe(resp_buf, sizeof(resp_buf));
	dw_psn_wipe(&crypt, sizeof(crypt));
	return e;
}

/* ------------------------------------------------------------ registrazione PSN */

dw_err dw_regist_psn_run(dw_rudp *r, dw_target target, const char *local_ip,
                         const char *account_id_b64, const uint8_t custom_data1[16],
                         const uint8_t data1[16], const uint8_t data2[16], dw_registration *out,
                         uint32_t *reason, dw_regist_psn_info *info)
{
	if (reason)
		*reason = 0;
	if (info)
		memset(info, 0, sizeof(*info));
	if (!r || !local_ip || !out)
		return DW_ERR_INVALID;
	uint64_t t0 = dw_time_ms();
	/* Tutti i buffer con segreti (nonce, chiave di cifratura, richiesta con l'ID account,
	 * risposta con le chiavi nuove) si azzerano all'uscita unica in fondo, anche nei casi
	 * di errore. */
	uint8_t ambassador[16];
	uint8_t req[1200];
	uint8_t payload[1024];
	uint8_t resp[DW_RUDP_MAX_PACKET + 1];
	dw_rpcrypt crypt;
	memset(&crypt, 0, sizeof(crypt));
	memset(req, 0, sizeof(req));
	memset(payload, 0, sizeof(payload));
	size_t payload_len = 0, resp_len = 0;
	dw_err e = DW_OK;
	if (dw_random_bytes(ambassador, sizeof(ambassador)) != DW_OK) {
		e = DW_ERR_CRYPTO;
		goto out;
	}
	/* intestazione e corpo partono insieme, in un solo messaggio RUDP */
	e = dw_regist_build_payload_psn(target, ambassador, account_id_b64, custom_data1, data1, data2, payload,
	                                sizeof(payload), &payload_len, &crypt);
	if (e != DW_OK) {
		DW_LOGE("registrazione PSN: impossibile preparare la richiesta (%s)", dw_err_str(e));
		goto out;
	}
	int hl = dw_regist_build_header_host((char *)req, sizeof(req), target, payload_len, local_ip);
	if (hl < 0 || (size_t)hl + payload_len > sizeof(req)) {
		e = DW_ERR_BUFFER;
		goto out;
	}
	memcpy(req + hl, payload, payload_len);
	size_t req_len = (size_t)hl + payload_len;

	uint16_t remote = 0;
	e = dw_rudp_handshake(r, &remote);
	if (info)
		info->handshake_ms = (uint32_t)(dw_time_ms() - t0);
	if (e != DW_OK) {
		DW_LOGE("registrazione PSN: la console non risponde all'apertura RUDP (%s)", dw_err_str(e));
		goto out;
	}
	e = dw_rudp_request(r, &remote, req, req_len, resp, sizeof(resp) - 1, &resp_len);
	if (info)
		info->response_ms = (uint32_t)(dw_time_ms() - t0);
	if (e != DW_OK) {
		DW_LOGE("registrazione PSN: nessuna risposta (%s)", dw_err_str(e));
		goto out;
	}
	/* fine della richiesta: ACK e FINISH (se manca si prosegue, come chiaki-ng) */
	dw_err fe = dw_rudp_finish(r, remote);
	if (info)
		info->finish_ok = fe == DW_OK;
	if (fe != DW_OK)
		DW_LOGW("registrazione PSN: FINISH non arrivato (%s), proseguo", dw_err_str(fe));

	dw_http_response hr;
	resp[resp_len] = '\0';
	if (dw_http_parse_response((const char *)resp, resp_len, &hr) != DW_OK) {
		DW_LOGE("registrazione PSN: risposta non HTTP (%zu byte)", resp_len);
		e = DW_ERR_PARSE;
		goto out;
	}
	if (info)
		info->status = hr.status;
	if (hr.status != 200) {
		const char *rs = dw_http_header_get(hr.headers, hr.n_headers, "RP-Application-Reason");
		uint32_t code = rs ? (uint32_t)strtoul(rs, NULL, 16) : 0;
		if (reason)
			*reason = code;
		DW_LOGE("registrazione PSN: la console ha risposto %d, motivo 0x%08" PRIx32 " (%s)", hr.status,
		        code, dw_rp_reason_str(code));
		e = DW_ERR_REFUSED;
		goto out;
	}
	long cl = dw_http_content_length(&hr);
	if (cl <= 0 || hr.header_len + (size_t)cl > resp_len) {
		DW_LOGE("registrazione PSN: risposta senza corpo completo (Content-Length %ld, %zu byte)", cl,
		        resp_len);
		e = DW_ERR_PARSE;
		goto out;
	}
	e = dw_regist_parse_payload(&crypt, target, resp + hr.header_len, (size_t)cl, out);
	if (e != DW_OK) {
		DW_LOGE("registrazione PSN: risposta 200 ma chiavi non leggibili");
		goto out;
	}
	if (info)
		info->total_ms = (uint32_t)(dw_time_ms() - t0);
out:
	dw_psn_wipe(ambassador, sizeof(ambassador));
	dw_psn_wipe(req, sizeof(req));
	dw_psn_wipe(payload, sizeof(payload));
	dw_psn_wipe(resp, sizeof(resp));
	dw_psn_wipe(&crypt, sizeof(crypt));
	return e;
}

/* ------------------------------------------------------------ persistenza */

int dw_registration_to_text(const dw_registration *r, char *buf, size_t cap)
{
	char rp_key[33], mac[13];
	dw_hex_encode(r->rp_key, sizeof(r->rp_key), rp_key, sizeof(rp_key));
	dw_hex_encode(r->mac, sizeof(r->mac), mac, sizeof(mac));
	int n = snprintf(buf, cap,
	                 "# Dreamware - registrazione console (dati privati: non condividere)\n"
	                 "target=%d\n"
	                 "host=%s\n"
	                 "nickname=%s\n"
	                 "mac=%s\n"
	                 "regist_key=%s\n"
	                 "rp_key=%s\n"
	                 "key_type=%" PRIu32 "\n",
	                 (int)r->target, r->host_addr, r->nickname, mac, r->regist_key_hex, rp_key,
	                 r->key_type);
	dw_psn_wipe(rp_key, sizeof(rp_key));
	if (n < 0 || (size_t)n >= cap)
		return -1;
	return n;
}

dw_err dw_registration_from_text(const char *text, size_t len, dw_registration *out)
{
	memset(out, 0, sizeof(*out));
	bool have_rk = false, have_key = false, have_target = false;
	const char *p = text, *end = text + len;
	char key[32], val[128]; /* ci passano anche le chiavi: si azzerano in fondo */
	while (p < end) {
		const char *le = memchr(p, '\n', (size_t)(end - p));
		if (!le)
			le = end;
		const char *eq = memchr(p, '=', (size_t)(le - p));
		if (*p != '#' && eq) {
			size_t kl = (size_t)(eq - p), vl = (size_t)(le - eq - 1);
			while (vl > 0 && (eq[vl] == '\r' || eq[vl] == ' '))
				vl--;
			if (kl < sizeof(key) && vl < sizeof(val)) {
				memcpy(key, p, kl);
				key[kl] = '\0';
				memcpy(val, eq + 1, vl);
				val[vl] = '\0';
				if (strcmp(key, "target") == 0) {
					out->target = (dw_target)atoi(val);
					have_target = true;
				} else if (strcmp(key, "host") == 0)
					dw_strlcpy(out->host_addr, val, sizeof(out->host_addr));
				else if (strcmp(key, "nickname") == 0)
					dw_strlcpy(out->nickname, val, sizeof(out->nickname));
				else if (strcmp(key, "mac") == 0)
					hex_field(val, out->mac, sizeof(out->mac), true);
				else if (strcmp(key, "regist_key") == 0) {
					if (strlen(val) < sizeof(out->regist_key_hex) &&
					    hex_field(val, out->regist_key, sizeof(out->regist_key), false)) {
						dw_strlcpy(out->regist_key_hex, val, sizeof(out->regist_key_hex));
						have_rk = true;
					}
				} else if (strcmp(key, "rp_key") == 0)
					have_key = hex_field(val, out->rp_key, sizeof(out->rp_key), true);
				else if (strcmp(key, "key_type") == 0)
					out->key_type = (uint32_t)strtoul(val, NULL, 10);
			}
		}
		p = le < end ? le + 1 : end;
	}
	dw_psn_wipe(val, sizeof(val));
	if (!have_rk || !have_key || !have_target || !dw_target_is_supported(out->target))
		return DW_ERR_PARSE;
	return DW_OK;
}
