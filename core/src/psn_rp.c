/* SPDX-License-Identifier: AGPL-3.0-or-later
 * Gioco fuori casa, passi 1-3: funzioni pure. I formati (nomi dei campi, forma dei
 * corpi JSON) sono fatti ricavati dalle note research_notes/Gioco fuori casa/
 * segnalazione_psn.md (paragrafi 2-4); le costanti di Sony stanno in
 * third_party/psn_oauth. Nessun codice di altri progetti.
 */
#include "dw/psn_rp.h"
#include "dw/crypto.h"
#include "dw/json.h"
#include "dw/psn.h"
#include "psn_oauth.h"

#include <inttypes.h>
#include <stdio.h>
#include <string.h>

/* ------------------------------------------------------------ utilità */

static char lower(char c) { return (c >= 'A' && c <= 'Z') ? (char)(c - 'A' + 'a') : c; }

static bool ieq(const char *a, const char *b)
{
	while (*a && *b && lower(*a) == lower(*b)) {
		a++;
		b++;
	}
	return *a == '\0' && *b == '\0';
}

static bool is_hex(char c)
{
	return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F');
}

static bool all_hex(const char *s, size_t min, size_t max)
{
	size_t n = strlen(s);
	if (n < min || n > max)
		return false;
	for (size_t i = 0; i < n; i++)
		if (!is_hex(s[i]))
			return false;
	return true;
}

bool dw_psn_hex_id_equal(const char *a, const char *b)
{
	if (!a || !b || !a[0])
		return false;
	return ieq(a, b);
}

/* Toglie i caratteri di controllo (il testo va a schermo); il resto (UTF-8) resta. */
static void printable_utf8(char *s)
{
	for (; *s; s++)
		if ((unsigned char)*s < 0x20 || (unsigned char)*s == 0x7f)
			*s = '?';
}

/* Toglie una sequenza UTF-8 rimasta a metà dopo un troncamento. */
static void trim_partial_utf8(char *s)
{
	size_t n = strlen(s);
	size_t i = n;
	while (i > 0 && ((unsigned char)s[i - 1] & 0xC0) == 0x80)
		i--;
	if (i == 0)
		return;
	unsigned char lead = (unsigned char)s[i - 1];
	size_t need = lead >= 0xF0 ? 4 : lead >= 0xE0 ? 3 : lead >= 0xC0 ? 2 : 1;
	if (n - (i - 1) < need)
		s[i - 1] = '\0';
}

/* Un nome di campo che sembra un identificativo (tante cifre, esadecimale lungo,
 * caratteri strani) non si mostra: Sony potrebbe usare oggetti con chiavi = ID. */
static bool key_looks_safe(const char *k, size_t n)
{
	if (n == 0 || n > 40)
		return false;
	size_t digits = 0, hex = 0;
	for (size_t i = 0; i < n; i++) {
		char c = k[i];
		bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
		          c == '_' || c == '-' || c == '.' || c == ':' || c == '@' || c == '$';
		if (!ok)
			return false;
		if (c >= '0' && c <= '9')
			digits++;
		if (is_hex(c))
			hex++;
	}
	return digits < 6 && !(n >= 16 && hex == n);
}

void dw_psn_sanitize_field_list(char *list)
{
	char out[512];
	size_t o = 0;
	const char *p = list;
	while (*p) {
		const char *e = strstr(p, ", ");
		size_t n = e ? (size_t)(e - p) : strlen(p);
		/* la sostituzione non è mai più lunga del nome: la lista non si allunga */
		bool safe = key_looks_safe(p, n);
		const char *piece = safe ? p : (n >= 3 ? "(?)" : "?");
		size_t pl = safe ? n : (n >= 3 ? 3 : (n ? 1 : 0));
		if (o + pl + 3 >= sizeof(out))
			break;
		if (o) {
			out[o++] = ',';
			out[o++] = ' ';
		}
		memcpy(out + o, piece, pl);
		o += pl;
		p += n;
		if (e)
			p += 2;
	}
	out[o] = '\0';
	memcpy(list, out, o + 1); /* l'uscita non è mai più lunga dell'ingresso */
}

static void field_list(const char *json, size_t len, char *out, size_t cap)
{
	if (dw_json_list_keys(json, len, out, cap) < 0 && cap)
		out[0] = '\0';
	dw_psn_sanitize_field_list(out);
}

/* ------------------------------------------------------------ console */

const char *dw_psn_platform_name(dw_psn_platform p)
{
	switch (p) {
	case DW_PSN_PLATFORM_PS5: return "PS5";
	case DW_PSN_PLATFORM_PS4: return "PS4";
	default: return "?";
	}
}

static dw_psn_platform platform_from(const char *s)
{
	if (ieq(s, "PS5") || ieq(s, "PROSPERO"))
		return DW_PSN_PLATFORM_PS5;
	if (ieq(s, "PS4") || ieq(s, "ORBIS"))
		return DW_PSN_PLATFORM_PS4;
	return DW_PSN_PLATFORM_UNKNOWN;
}

/* Possibili campi di stato: le note non ne citano nessuno per questa richiesta, si
 * legge solo se Sony lo manda (solo lettere: niente identificativi). */
static const char *const state_fields[] = {
	"powerState", "consoleState", "deviceState", "systemState", "standbyState",
	"connectionStatus", "onlineStatus", "status", "state",
};

static bool state_value_ok(const char *v)
{
	size_t n = strlen(v);
	if (n == 0 || n > 31)
		return false;
	for (size_t i = 0; i < n; i++) {
		char c = v[i];
		if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_' || c == ' ' || c == '-'))
			return false;
	}
	return true;
}

static void find_state(const char *obj, size_t len, dw_psn_console *c)
{
	for (size_t i = 0; i < DW_ARRAY_LEN(state_fields) && !c->state[0]; i++) {
		char v[64];
		if (dw_json_get_string(obj, len, state_fields[i], v, sizeof(v), NULL) == DW_OK &&
		    state_value_ok(v)) {
			dw_strlcpy(c->state, v, sizeof(c->state));
			dw_strlcpy(c->state_field, state_fields[i], sizeof(c->state_field));
		}
	}
}

static void parse_one_console(const char *el, size_t el_len, dw_psn_platform requested,
                              dw_psn_console *c)
{
	memset(c, 0, sizeof(*c));
	c->platform = requested;
	c->n_features = -1;
	c->n_wake_modes = -1;
	if (dw_json_get_string(el, el_len, "duid", c->duid, sizeof(c->duid), NULL) == DW_OK)
		c->duid_ok = all_hex(c->duid, 16, DW_PSN_CONSOLE_DUID_MAX);
	if (!c->duid_ok)
		dw_psn_wipe(c->duid, sizeof(c->duid));

	char tmp[256];
	if (dw_json_get_string(el, el_len, "platform", tmp, sizeof(tmp), NULL) == DW_OK &&
	    platform_from(tmp) != DW_PSN_PLATFORM_UNKNOWN)
		c->platform = platform_from(tmp);
	find_state(el, el_len, c);

	const char *dev;
	size_t dev_len;
	if (dw_json_get_raw(el, el_len, "device", &dev, &dev_len) != DW_OK ||
	    dw_json_value_kind(dev, dev_len) != 'o')
		return;
	if (dw_json_get_string(dev, dev_len, "name", tmp, sizeof(tmp), NULL) == DW_OK) {
		dw_strlcpy(c->name, tmp, sizeof(c->name));
		trim_partial_utf8(c->name);
		printable_utf8(c->name);
	}
	if (dw_json_get_string(dev, dev_len, "platform", tmp, sizeof(tmp), NULL) == DW_OK &&
	    platform_from(tmp) != DW_PSN_PLATFORM_UNKNOWN)
		c->platform = platform_from(tmp);
	const char *feat;
	size_t feat_len;
	if (dw_json_get_raw(dev, dev_len, "enabledFeatures", &feat, &feat_len) == DW_OK &&
	    dw_json_value_kind(feat, feat_len) == 'a') {
		c->n_features = dw_json_array_len(feat, feat_len);
		c->remote_play = dw_json_array_has_string(feat, feat_len, dw_psn_feature_remote_play);
	}
	/* modalità di risparmio energetico da cui la console si accende via rete */
	const char *wm;
	size_t wm_len;
	if (dw_json_get_raw(dev, dev_len, "wakeupEnabledPowerModes", &wm, &wm_len) == DW_OK &&
	    dw_json_value_kind(wm, wm_len) == 'a') {
		c->n_wake_modes = dw_json_array_len(wm, wm_len);
		for (int i = 0; i < c->n_wake_modes; i++) {
			const char *v;
			size_t vl;
			char item[32];
			if (dw_json_array_at(wm, wm_len, i, &v, &vl) != DW_OK ||
			    dw_json_value_string(v, vl, item, sizeof(item), NULL) != DW_OK || !state_value_ok(item) ||
			    strchr(item, ' '))
				continue;
			size_t used = strlen(c->wake_modes);
			if (used + strlen(item) + 3 > sizeof(c->wake_modes))
				break;
			snprintf(c->wake_modes + used, sizeof(c->wake_modes) - used, "%s%s", used ? ", " : "", item);
		}
	}
	find_state(dev, dev_len, c);
}

dw_err dw_psn_parse_consoles(const char *json, size_t len, dw_psn_platform requested,
                             dw_psn_console *out, int max, int *n, int *total)
{
	*n = 0;
	*total = 0;
	const char *arr;
	size_t arr_len;
	if (dw_json_list_keys(json, len, NULL, 0) < 0)
		return DW_ERR_PARSE;
	if (dw_json_get_raw(json, len, "clients", &arr, &arr_len) != DW_OK ||
	    dw_json_value_kind(arr, arr_len) != 'a')
		return DW_ERR_PARSE;
	int count = dw_json_array_len(arr, arr_len);
	if (count < 0)
		return DW_ERR_PARSE;
	*total = count;
	for (int i = 0; i < count && *n < max; i++) {
		const char *el;
		size_t el_len;
		if (dw_json_array_at(arr, arr_len, i, &el, &el_len) != DW_OK ||
		    dw_json_value_kind(el, el_len) != 'o')
			continue;
		parse_one_console(el, el_len, requested, &out[*n]);
		(*n)++;
	}
	return DW_OK;
}

void dw_psn_console_tail(const dw_psn_console *c, char out[5])
{
	size_t n = c->duid_ok ? strlen(c->duid) : 0;
	if (n < 4) {
		memcpy(out, "----", 5);
		return;
	}
	for (int i = 0; i < 4; i++)
		out[i] = lower(c->duid[n - 4 + (size_t)i]);
	out[4] = '\0';
}

const char *dw_psn_state_label(const char *state)
{
	static const struct {
		const char *v;
		const char *label;
	} map[] = {
		{"standby", "a riposo"},    {"rest", "a riposo"},        {"resting", "a riposo"},
		{"sleep", "a riposo"},      {"suspended", "a riposo"},   {"on", "accesa"},
		{"awake", "accesa"},        {"active", "accesa"},        {"power_on", "accesa"},
		{"poweron", "accesa"},      {"running", "accesa"},       {"online", "collegata a PSN"},
		{"off", "spenta"},          {"power_off", "spenta"},     {"poweroff", "spenta"},
		{"offline", "non collegata a PSN"},
	};
	if (!state || !state[0])
		return NULL;
	for (size_t i = 0; i < DW_ARRAY_LEN(map); i++)
		if (ieq(state, map[i].v))
			return map[i].label;
	return NULL;
}

int dw_psn_select_console(const dw_psn_console *list, int n, const char *sel)
{
	if (!sel)
		return -3;
	size_t sl = strlen(sel);
	bool digits = sl > 0;
	for (size_t i = 0; i < sl; i++)
		if (sel[i] < '0' || sel[i] > '9')
			digits = false;
	if (digits && sl <= 2) {
		int idx = 0;
		for (size_t i = 0; i < sl; i++)
			idx = idx * 10 + (sel[i] - '0');
		return idx >= 1 && idx <= n ? idx - 1 : -1;
	}
	if (sl != 4 || !all_hex(sel, 4, 4))
		return -3;
	int found = -1, matches = 0;
	for (int i = 0; i < n; i++) {
		char tail[5];
		dw_psn_console_tail(&list[i], tail);
		if (list[i].duid_ok && ieq(tail, sel)) {
			found = i;
			matches++;
		}
	}
	return matches == 0 ? -1 : (matches > 1 ? -2 : found);
}

/* uguali senza badare a maiuscole e agli spazi ai lati */
static bool name_eq(const char *a, const char *b)
{
	while (*a == ' ')
		a++;
	while (*b == ' ')
		b++;
	size_t la = strlen(a), lb = strlen(b);
	while (la > 0 && a[la - 1] == ' ')
		la--;
	while (lb > 0 && b[lb - 1] == ' ')
		lb--;
	if (la != lb || la == 0)
		return false;
	for (size_t i = 0; i < la; i++)
		if (lower(a[i]) != lower(b[i]))
			return false;
	return true;
}

int dw_psn_select_console_by_name(const dw_psn_console *list, int n, const char *name, bool *by_name)
{
	if (by_name)
		*by_name = false;
	int usable = 0, last = -1, found = -1;
	for (int i = 0; i < n; i++) {
		const dw_psn_console *k = &list[i];
		if (!k->duid_ok || !k->remote_play || k->platform != DW_PSN_PLATFORM_PS5)
			continue;
		usable++;
		last = i;
		if (found < 0 && name && name_eq(k->name, name))
			found = i;
	}
	if (found >= 0) {
		if (by_name)
			*by_name = true;
		return found;
	}
	return usable == 1 ? last : usable == 0 ? -1 : -2;
}

/* ------------------------------------------------------------ server push */

bool dw_psn_push_host_valid(const char *host)
{
	if (!host)
		return false;
	size_t n = strlen(host), dl = strlen(dw_psn_push_domain);
	if (n == 0 || n > 253 || n <= dl)
		return false;
	if (!ieq(host + n - dl, dw_psn_push_domain))
		return false;
	size_t label = 0;
	for (size_t i = 0; i < n; i++) {
		char c = host[i];
		if (c == '.') {
			if (label == 0 || host[i - 1] == '-')
				return false;
			label = 0;
			continue;
		}
		bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-';
		if (!ok || (label == 0 && c == '-') || ++label > 63)
			return false;
	}
	return label > 0 && host[n - 1] != '-';
}

dw_err dw_psn_parse_push_server(const char *json, size_t len, char *host, size_t cap,
                                uint16_t *port)
{
	char v[300];
	if (cap)
		host[0] = '\0';
	*port = 443;
	dw_err e = dw_json_get_string(json, len, "fqdn", v, sizeof(v), NULL);
	if (e != DW_OK)
		return e == DW_ERR_INVALID && dw_json_list_keys(json, len, NULL, 0) < 0 ? DW_ERR_PARSE : e;
	char *colon = strchr(v, ':');
	if (colon) {
		unsigned long p = 0;
		const char *d = colon + 1;
		if (!*d || strlen(d) > 5)
			return DW_ERR_INVALID;
		for (; *d; d++) {
			if (*d < '0' || *d > '9')
				return DW_ERR_INVALID;
			p = p * 10 + (unsigned long)(*d - '0');
		}
		if (p == 0 || p > 65535)
			return DW_ERR_INVALID;
		*port = (uint16_t)p;
		*colon = '\0';
	}
	if (!dw_psn_push_host_valid(v))
		return DW_ERR_INVALID;
	if (strlen(v) >= cap)
		return DW_ERR_BUFFER;
	dw_strlcpy(host, v, cap);
	return DW_OK;
}

int dw_psn_parse_retry_seconds(const char *value)
{
	if (!value)
		return -1;
	while (*value == ' ')
		value++;
	long v = 0;
	int digits = 0;
	for (; *value >= '0' && *value <= '9'; value++) {
		if (++digits > 7)
			return -1;
		v = v * 10 + (*value - '0');
	}
	while (*value == ' ')
		value++;
	return digits && !*value ? (int)v : -1;
}

/* ------------------------------------------------------------ sessione */

dw_err dw_psn_make_uuid4(char out[DW_PSN_UUID_LEN + 1])
{
	uint8_t b[16];
	char hex[33];
	if (dw_random_bytes(b, sizeof(b)) != DW_OK)
		return DW_ERR_CRYPTO;
	b[6] = (uint8_t)((b[6] & 0x0F) | 0x40); /* versione 4 */
	b[8] = (uint8_t)((b[8] & 0x3F) | 0x80); /* variante RFC 4122 */
	dw_hex_encode(b, sizeof(b), hex, sizeof(hex));
	snprintf(out, DW_PSN_UUID_LEN + 1, "%.8s-%.4s-%.4s-%.4s-%.12s", hex, hex + 8, hex + 12, hex + 16,
	         hex + 20);
	return DW_OK;
}

bool dw_psn_uuid_valid(const char *s)
{
	if (!s || strlen(s) != DW_PSN_UUID_LEN)
		return false;
	for (int i = 0; i < DW_PSN_UUID_LEN; i++) {
		bool dash = i == 8 || i == 13 || i == 18 || i == 23;
		if (dash ? s[i] != '-' : !is_hex(s[i]))
			return false;
	}
	return true;
}

int dw_psn_session_body(const char *push_context_id, char *out, size_t cap)
{
	if (!out || cap == 0 || !dw_psn_uuid_valid(push_context_id))
		return -1;
	/* stessa forma e stesso ordine dei campi dell'app ufficiale (note, par. 3.1) */
	int n = snprintf(out, cap,
	                 "{\"remotePlaySessions\":[{\"members\":[{\"accountId\":\"me\","
	                 "\"deviceUniqueId\":\"me\",\"platform\":\"me\","
	                 "\"pushContexts\":[{\"pushContextId\":\"%s\"}]}]}]}",
	                 push_context_id);
	if (n <= 0 || (size_t)n >= cap) {
		out[0] = '\0';
		return -1;
	}
	return n;
}

static bool session_id_safe(const char *s)
{
	size_t n = strlen(s);
	if (n < 8 || n > DW_PSN_SESSION_ID_MAX)
		return false;
	for (size_t i = 0; i < n; i++) {
		char c = s[i];
		if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-'))
			return false;
	}
	return true;
}

dw_err dw_psn_parse_session(const char *json, size_t len, dw_psn_session *out)
{
	memset(out, 0, sizeof(*out));
	if (dw_json_list_keys(json, len, NULL, 0) < 0)
		return DW_ERR_PARSE;
	const char *v;
	size_t vl;
	if (dw_json_pointer(json, len, "/remotePlaySessions/0", &v, &vl) == DW_OK &&
	    dw_json_value_kind(v, vl) == 'o')
		field_list(v, vl, out->fields, sizeof(out->fields));
	if (dw_json_pointer(json, len, "/remotePlaySessions/0/sessionId", &v, &vl) != DW_OK ||
	    dw_json_value_string(v, vl, out->session_id, sizeof(out->session_id), NULL) != DW_OK ||
	    !session_id_safe(out->session_id)) {
		dw_psn_wipe(out->session_id, sizeof(out->session_id));
		return DW_ERR_INVALID;
	}
	uint64_t acc = 0;
	if (dw_json_pointer(json, len, "/remotePlaySessions/0/members/0/accountId", &v, &vl) == DW_OK &&
	    dw_json_value_uint64(v, vl, &acc) == DW_OK && acc != 0) {
		out->account_id = acc;
		out->has_account_id = true;
	}
	return DW_OK;
}

int dw_psn_start_body(const char *console_duid, uint64_t account_id, const char *session_id,
                      const uint8_t data1[16], const uint8_t data2[16], char *out, size_t cap)
{
	if (!out || cap == 0)
		return -1;
	out[0] = '\0';
	if (!console_duid || !all_hex(console_duid, 16, DW_PSN_CONSOLE_DUID_MAX) || account_id == 0 ||
	    !session_id || !session_id_safe(session_id))
		return -1;
	char duid[DW_PSN_CONSOLE_DUID_MAX + 1];
	char d1[32], d2[32];
	char inner[512], escaped[640];
	int rc = -1;
	size_t dl = strlen(console_duid);
	for (size_t i = 0; i <= dl; i++)
		duid[i] = lower(console_duid[i]);
	if (dw_base64_encode(data1, 16, d1, sizeof(d1)) < 0 || dw_base64_encode(data2, 16, d2, sizeof(d2)) < 0)
		goto out;
	/* JSON interno (note, par. 3.2), poi messo come stringa: le virgolette diventano \" */
	int n = snprintf(inner, sizeof(inner),
	                 "{\"accountId\":%" PRIu64 ",\"roomId\":0,\"sessionId\":\"%s\","
	                 "\"clientType\":\"%s\",\"data1\":\"%s\",\"data2\":\"%s\"}",
	                 account_id, session_id, dw_psn_client_type, d1, d2);
	if (n <= 0 || (size_t)n >= sizeof(inner))
		goto out;
	size_t o = 0;
	for (int i = 0; i < n; i++) {
		char c = inner[i];
		if (o + 3 >= sizeof(escaped))
			goto out;
		if (c == '"' || c == '\\')
			escaped[o++] = '\\';
		escaped[o++] = c;
	}
	escaped[o] = '\0';
	n = snprintf(out, cap,
	             "{\"commandDetail\":{\"commandType\":\"%s\",\"duid\":\"%s\","
	             "\"messageDestination\":\"%s\",\"parameters\":{\"initialParams\":\"%s\"},"
	             "\"platform\":\"%s\"}}",
	             dw_psn_command_type, duid, dw_psn_command_destination, escaped,
	             dw_psn_command_platform);
	if (n > 0 && (size_t)n < cap)
		rc = n;
	else
		dw_psn_wipe(out, cap);
out:
	dw_psn_wipe(duid, sizeof(duid));
	dw_psn_wipe(d1, sizeof(d1));
	dw_psn_wipe(d2, sizeof(d2));
	dw_psn_wipe(inner, sizeof(inner));
	dw_psn_wipe(escaped, sizeof(escaped));
	return rc;
}

dw_err dw_psn_user_id_from_account_b64(const char *b64, uint64_t *user_id)
{
	uint8_t b[16];
	if (!b64 || strlen(b64) != DW_PSN_ACCOUNT_B64_LEN)
		return DW_ERR_INVALID;
	int n = dw_base64_decode(b64, strlen(b64), b, sizeof(b));
	if (n != 8)
		return DW_ERR_INVALID;
	uint64_t v = 0;
	for (int i = 7; i >= 0; i--)
		v = (v << 8) | b[i];
	dw_psn_wipe(b, sizeof(b));
	if (v == 0)
		return DW_ERR_INVALID;
	*user_id = v;
	return DW_OK;
}

/* ------------------------------------------------------------ notifiche push */

static bool data_type_chars_ok(const char *s)
{
	for (; *s; s++) {
		char c = *s;
		if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
		      c == ':' || c == '.' || c == '_' || c == '-'))
			return false;
	}
	return true;
}

void dw_psn_parse_push(const char *msg, size_t len, dw_psn_push_msg *out)
{
	memset(out, 0, sizeof(*out));
	if (dw_json_list_keys(msg, len, out->fields, sizeof(out->fields)) < 0) {
		out->kind = DW_PSN_PUSH_NOT_JSON;
		out->fields[0] = '\0';
		return;
	}
	dw_psn_sanitize_field_list(out->fields);
	out->kind = DW_PSN_PUSH_OTHER;

	char dt[128];
	dw_err e = dw_json_get_string(msg, len, "dataType", dt, sizeof(dt), NULL);
	if (e == DW_OK && dt[0] && data_type_chars_ok(dt) && strlen(dt) < sizeof(out->data_type)) {
		dw_strlcpy(out->data_type, dt, sizeof(out->data_type));
		const struct {
			const char *name;
			dw_psn_push_kind kind;
		} kinds[] = {
			{dw_psn_push_session_created, DW_PSN_PUSH_SESSION_CREATED},
			{dw_psn_push_member_created, DW_PSN_PUSH_MEMBER_CREATED},
			{dw_psn_push_custom_data1, DW_PSN_PUSH_CUSTOM_DATA1},
			{dw_psn_push_session_message, DW_PSN_PUSH_SESSION_MESSAGE},
			{dw_psn_push_member_deleted, DW_PSN_PUSH_MEMBER_DELETED},
			{dw_psn_push_session_deleted, DW_PSN_PUSH_SESSION_DELETED},
		};
		for (size_t i = 0; i < DW_ARRAY_LEN(kinds); i++)
			if (strcmp(dt, kinds[i].name) == 0)
				out->kind = kinds[i].kind;
	} else if (e == DW_OK || e == DW_ERR_BUFFER) {
		out->data_type_hidden = true;
	}
	dw_psn_wipe(dt, sizeof(dt));

	const char *v;
	size_t vl;
	if (dw_json_pointer(msg, len, "/body/data", &v, &vl) == DW_OK && dw_json_value_kind(v, vl) == 'o')
		field_list(v, vl, out->data_fields, sizeof(out->data_fields));
	if (dw_json_pointer(msg, len, "/body/data/customData1", &v, &vl) == DW_OK) {
		out->has_custom_data1 = true;
		if (dw_json_value_string(v, vl, out->custom_data1, sizeof(out->custom_data1),
		                         &out->custom_data1_len) != DW_OK)
			out->custom_data1_len = 0;
	}
	if (dw_json_pointer(msg, len, "/body/data/members/0/deviceUniqueId", &v, &vl) == DW_OK &&
	    dw_json_value_string(v, vl, out->member_duid, sizeof(out->member_duid), NULL) == DW_OK)
		out->has_member_duid = true;
	if (dw_json_pointer(msg, len, "/body/data/sessionId", &v, &vl) == DW_OK &&
	    dw_json_value_string(v, vl, out->session_id, sizeof(out->session_id), NULL) == DW_OK)
		out->has_session_id = true;
}

const char *dw_psn_push_kind_name(dw_psn_push_kind k)
{
	switch (k) {
	case DW_PSN_PUSH_NOT_JSON: return "non JSON";
	case DW_PSN_PUSH_SESSION_CREATED: return "sessione creata";
	case DW_PSN_PUSH_MEMBER_CREATED: return "membro entrato";
	case DW_PSN_PUSH_CUSTOM_DATA1: return "customData1";
	case DW_PSN_PUSH_SESSION_MESSAGE: return "messaggio della console";
	case DW_PSN_PUSH_MEMBER_DELETED: return "membro uscito";
	case DW_PSN_PUSH_SESSION_DELETED: return "sessione chiusa";
	default: return "altro";
	}
}

/* Base64 tollerante, come il decodificatore usato da chiaki-ng per customData1: il
 * primo '=' chiude i dati, un gruppo finale incompleto (2 o 3 caratteri) dà 1 o 2 byte,
 * un carattere fuori alfabeto è un errore. Ritorna i byte o -1. */
static int b64_lenient(const uint8_t *in, size_t len, uint8_t *out, size_t cap)
{
	uint32_t acc = 0;
	int iter = 0;
	size_t o = 0;
	for (size_t i = 0; i < len; i++) {
		uint8_t c = in[i];
		int v;
		if (c >= 'A' && c <= 'Z')
			v = c - 'A';
		else if (c >= 'a' && c <= 'z')
			v = c - 'a' + 26;
		else if (c >= '0' && c <= '9')
			v = c - '0' + 52;
		else if (c == '+')
			v = 62;
		else if (c == '/')
			v = 63;
		else if (c == '=')
			break;
		else
			return -1;
		acc = acc << 6 | (uint32_t)v;
		if (++iter == 4) {
			if (o + 3 > cap)
				return -1;
			out[o++] = (uint8_t)(acc >> 16);
			out[o++] = (uint8_t)(acc >> 8);
			out[o++] = (uint8_t)acc;
			acc = 0;
			iter = 0;
		}
	}
	if (iter == 3) {
		if (o + 2 > cap)
			return -1;
		out[o++] = (uint8_t)(acc >> 10);
		out[o++] = (uint8_t)(acc >> 2);
	} else if (iter == 2) {
		if (o + 1 > cap)
			return -1;
		out[o++] = (uint8_t)(acc >> 4);
	}
	return (int)o;
}

dw_err dw_psn_decode_custom_data1_ex(const char *s, uint8_t out[16], dw_psn_cd1_form *form, int *extra)
{
	uint8_t mid[64];
	uint8_t inner[48];
	dw_err rc = DW_ERR_INVALID;
	if (form)
		*form = DW_PSN_CD1_UNKNOWN;
	if (extra)
		*extra = 0;
	if (!s)
		return DW_ERR_INVALID;
	size_t l = strlen(s);
	/* 1. base64 di un testo che è a sua volta base64 di 16 byte (chiaki-ng); da marzo 2026
	 * il secondo livello può avere fino a 4 byte in più, da ignorare */
	int m = b64_lenient((const uint8_t *)s, l, mid, sizeof(mid));
	if (m > 0) {
		int k = b64_lenient(mid, (size_t)m, inner, sizeof(inner));
		if (k >= 16 && k <= 16 + 4) {
			memcpy(out, inner, 16);
			if (form)
				*form = DW_PSN_CD1_BASE64_TWICE;
			if (extra)
				*extra = k - 16;
			rc = DW_OK;
		}
	}
	/* 2. ripiego: 32 cifre esadecimali = 16 byte (forma vista come ipotesi alla prova
	 * del passo 3, da confermare) */
	if (rc != DW_OK && l == 32 && dw_hex_decode(s, l, inner, sizeof(inner)) == 16) {
		memcpy(out, inner, 16);
		if (form)
			*form = DW_PSN_CD1_HEX;
		rc = DW_OK;
	}
	dw_psn_wipe(mid, sizeof(mid));
	dw_psn_wipe(inner, sizeof(inner));
	return rc;
}

dw_err dw_psn_decode_custom_data1(const char *s, uint8_t out[16])
{
	return dw_psn_decode_custom_data1_ex(s, out, NULL, NULL);
}

void dw_psn_custom_data1_shape(const char *s, dw_psn_cd1_shape *sh)
{
	memset(sh, 0, sizeof(*sh));
	if (!s)
		return;
	sh->len = strlen(s);
	for (size_t i = 0; i < sh->len; i++) {
		char c = s[i];
		if (is_hex(c))
			sh->hex_chars++;
		if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '+' ||
		    c == '/')
			sh->b64_chars++;
		if (c == '=')
			sh->pad_chars++;
	}
	uint8_t mid[64];
	int m = b64_lenient((const uint8_t *)s, sh->len, mid, sizeof(mid));
	sh->level1_bytes = m;
	if (m > 0) {
		uint8_t inner[48];
		sh->level2_bytes = b64_lenient(mid, (size_t)m, inner, sizeof(inner));
		int ok = 0;
		for (int i = 0; i < m; i++)
			ok += (mid[i] >= 0x20 && mid[i] < 0x7f);
		sh->level1_printable = ok == m;
		dw_psn_wipe(inner, sizeof(inner));
	}
	dw_psn_wipe(mid, sizeof(mid));
}
