/* SPDX-License-Identifier: AGPL-3.0-or-later
 * dwcli: accesso PSN (psn-login), rinnovo del token (psn-refresh) e controllo dei
 * certificati TLS (tls-check). Solo PC, per lo sviluppo del gioco fuori casa (passo 0).
 *
 * REGOLA: il codice incollato, l'access token e il refresh token non vengono MAI
 * stampati né scritti nei log, nemmeno con -v/-vv: solo lunghezze, durate, nomi dei
 * campi e scope. I valori stanno solo in psn-token.dat (escluso da git).
 */
#include "psn_cli.h"
#include "dw/common.h"
#include "dw/https.h"
#include "dw/log.h"
#include "dw/psn.h"
#include "dw/psn_auth.h"
#include "dw/psn_net.h"
#include "psn_oauth.h"

#include <fcntl.h>
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#ifdef _WIN32
#include <io.h>
#include <windows.h>
#else
#include <termios.h>
#include <unistd.h>
#endif

#ifndef DW_CA_DEFAULT
#define DW_CA_DEFAULT "third_party/ca-certs/psn-ca.pem"
#endif

#define TOKEN_FILE "psn-token.dat"
#define TOKEN_TMP "psn-token.dat.tmp"
#define LOCK_FILE "psn-token.lock"
#define LINE_CAP 4096
#define TEXT_CAP (2 * DW_PSN_TOKEN_MAX + 4096)

/* ------------------------------------------------------------ formattazione */

static const char *yes_no(bool b) { return b ? "sì" : "no"; }

static void fmt_time(int64_t t, char *out, size_t cap)
{
	time_t tt = (time_t)t;
	struct tm *tm = t > 0 ? localtime(&tt) : NULL;
	if (!tm || strftime(out, cap, "%Y-%m-%d %H:%M:%S", tm) == 0)
		dw_strlcpy(out, "?", cap);
}

/* Una cifra decimale, con la virgola. */
static void fmt_tenths(double v, char *out, size_t cap)
{
	long long t = (long long)(v * 10.0 + (v >= 0 ? 0.5 : -0.5));
	long long a = t < 0 ? -t : t;
	snprintf(out, cap, "%s%lld,%lld", t < 0 ? "-" : "", a / 10, a % 10);
}

static void fmt_duration(int64_t s, char *out, size_t cap)
{
	char n[32];
	if (s < 0) {
		dw_strlcpy(out, "non indicata", cap);
	} else if (s < 2 * 3600) {
		fmt_tenths((double)s / 60.0, n, sizeof(n));
		snprintf(out, cap, "%" PRId64 " s (circa %s minuti)", s, n);
	} else if (s < 2 * 86400) {
		fmt_tenths((double)s / 3600.0, n, sizeof(n));
		snprintf(out, cap, "%" PRId64 " s (circa %s ore)", s, n);
	} else {
		fmt_tenths((double)s / 86400.0, n, sizeof(n));
		snprintf(out, cap, "%" PRId64 " s (circa %s giorni)", s, n);
	}
}

static void fmt_days_since(int64_t then, int64_t now, char *out, size_t cap)
{
	if (then <= 0) {
		dw_strlcpy(out, "?", cap);
		return;
	}
	fmt_tenths((double)(now - then) / 86400.0, out, cap);
}

/* ------------------------------------------------------------ terminale */

/* Legge una riga da stdin; con hide il testo digitato o incollato non compare
 * sullo schermo (se stdin è una console). false se la riga manca o è troppo lunga. */
static bool read_line(char *buf, size_t cap, bool hide)
{
#ifdef _WIN32
	HANDLE in = GetStdHandle(STD_INPUT_HANDLE);
	DWORD mode = 0;
	bool console = hide && in != INVALID_HANDLE_VALUE && GetConsoleMode(in, &mode);
	if (console)
		SetConsoleMode(in, mode & ~(DWORD)ENABLE_ECHO_INPUT);
#else
	struct termios old, quiet;
	bool console = hide && tcgetattr(STDIN_FILENO, &old) == 0;
	if (console) {
		quiet = old;
		quiet.c_lflag &= ~(tcflag_t)ECHO;
		tcsetattr(STDIN_FILENO, TCSANOW, &quiet);
	}
#endif
	char *r = fgets(buf, (int)cap, stdin);
#ifdef _WIN32
	if (console)
		SetConsoleMode(in, mode);
#else
	if (console)
		tcsetattr(STDIN_FILENO, TCSANOW, &old);
#endif
	if (console)
		printf("\n"); /* l'Invio non è stato mostrato */
	if (!r) {
		buf[0] = '\0';
		return false;
	}
	size_t l = strlen(buf);
	if (l > 0 && buf[l - 1] != '\n' && !feof(stdin)) {
		int ch;
		while ((ch = getchar()) != '\n' && ch != EOF) {
		}
		dw_psn_wipe(buf, cap);
		return false;
	}
	while (l > 0 && (buf[l - 1] == '\n' || buf[l - 1] == '\r'))
		buf[--l] = '\0';
	return true;
}

/* Legge un testo incollato anche se il terminale lo spezza in più righe: unisce le
 * righe (senza spazi né a capo) finché arriva una riga vuota. false se non arriva
 * niente o il testo è troppo lungo. */
static bool read_pasted(char *buf, size_t cap)
{
	char *part = (char *)malloc(cap);
	if (!part)
		return false;
	size_t used = 0;
	bool ok = true;
	buf[0] = '\0';
	for (int i = 0; i < 16; i++) {
		if (!read_line(part, cap, true))
			break; /* fine dell'ingresso o riga troppo lunga */
		size_t added = 0;
		for (size_t k = 0; part[k]; k++) {
			char ch = part[k];
			if (ch == ' ' || ch == '\t' || ch == '\r' || ch == '\n')
				continue;
			if (used + 1 >= cap) {
				ok = false;
				break;
			}
			buf[used++] = ch;
			added++;
		}
		buf[used] = '\0';
		if (!ok || (added == 0 && used > 0))
			break; /* riga vuota dopo il testo: finito */
	}
	dw_psn_wipe(part, cap);
	free(part);
	if (!ok)
		dw_psn_wipe(buf, cap);
	return ok && used > 0;
}

/* ------------------------------------------------------------ file */

static bool file_exists(const char *path)
{
	FILE *f = fopen(path, "rb");
	if (!f)
		return false;
	fclose(f);
	return true;
}

static dw_err load_tokens(dw_psn_tokens *t)
{
	char *buf = (char *)malloc(TEXT_CAP);
	if (!buf)
		return DW_ERR_BUFFER;
	dw_err e = DW_ERR_INVALID;
	FILE *f = fopen(TOKEN_FILE, "rb");
	if (f) {
		size_t n = fread(buf, 1, TEXT_CAP - 1, f);
		bool too_big = n == TEXT_CAP - 1 && fgetc(f) != EOF;
		fclose(f);
		buf[n] = '\0';
		e = too_big ? DW_ERR_PARSE : dw_psn_tokens_from_text(buf, n, t);
	}
	dw_psn_wipe(buf, TEXT_CAP);
	free(buf);
	return e;
}

static FILE *open_private(const char *path)
{
#ifdef _WIN32
	return fopen(path, "wb");
#else
	int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0600);
	return fd >= 0 ? fdopen(fd, "wb") : NULL;
#endif
}

/* Scrive prima un file temporaneo e poi lo mette al posto di quello vecchio.
 * 0 = salvato; 1 = scritto solo in TOKEN_TMP (rinomina fallita); -1 = errore. */
static int save_tokens(const dw_psn_tokens *t)
{
	char *text = (char *)malloc(TEXT_CAP);
	if (!text)
		return -1;
	int rc = -1;
	int n = dw_psn_tokens_to_text(t, text, TEXT_CAP);
	if (n > 0) {
		FILE *f = open_private(TOKEN_TMP);
		bool written = f && fwrite(text, 1, (size_t)n, f) == (size_t)n && fflush(f) == 0;
#ifdef _WIN32
		if (written)
			written = _commit(_fileno(f)) == 0;
#else
		if (written)
			written = fsync(fileno(f)) == 0;
#endif
		if (f && fclose(f) != 0)
			written = false;
		if (written) {
#ifdef _WIN32
			bool moved = MoveFileExA(TOKEN_TMP, TOKEN_FILE,
			                         MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != 0;
#else
			bool moved = rename(TOKEN_TMP, TOKEN_FILE) == 0;
#endif
			rc = moved ? 0 : 1;
		} else {
			remove(TOKEN_TMP);
		}
	}
	dw_psn_wipe(text, TEXT_CAP);
	free(text);
	return rc;
}

static bool report_save(int r)
{
	if (r == 0)
		return true;
	if (r == 1)
		fprintf(stderr, "ATTENZIONE: i nuovi token sono solo in %s: rinominalo a mano in %s "
		                "prima di ogni altra prova.\n", TOKEN_TMP, TOKEN_FILE);
	else
		fprintf(stderr, "ATTENZIONE: impossibile salvare %s (cartella in sola lettura o disco pieno?). "
		                "I nuovi token sono persi: servirà un nuovo 'dwcli psn-login'.\n", TOKEN_FILE);
	return false;
}

/* Un solo rinnovo alla volta: Sony può annullare i token se lo stesso refresh token
 * viene presentato due volte. */
static bool lock_take(void)
{
	int fd = open(LOCK_FILE, O_WRONLY | O_CREAT | O_EXCL, 0600);
	if (fd < 0)
		return false;
	close(fd);
	return true;
}

static void lock_drop(void) { remove(LOCK_FILE); }

/* ------------------------------------------------------------ rete */

dw_https *dw_cli_open_https(const char *ca_path)
{
	const char *p = ca_path ? ca_path : DW_CA_DEFAULT;
	dw_https *h = dw_https_new(p);
	if (!h)
		fprintf(stderr, "Impossibile preparare TLS con i certificati di %s.\n"
		                "Indica un altro file PEM con --ca FILE.\n", p);
	else
		DW_LOGD("certificati CA: %d da %s", dw_https_ca_count(h), p);
	return h;
}

static dw_https *open_https(const char *ca_path) { return dw_cli_open_https(ca_path); }

/* ID account da GET /2.0/oauth/token/<access token> (core: dw_psn_fetch_account_id). Il
 * valore non si stampa. */
static bool derive_account_id(dw_https *h, const char *access_token, char *out, size_t cap)
{
	dw_psn_http info;
	dw_err e = dw_psn_fetch_account_id(h, access_token, out, cap, &info);
	if (e != DW_OK)
		DW_LOGD("lettura dell'ID account non riuscita: %s, HTTP %d", dw_err_str(e), info.status);
	return e == DW_OK;
}

/* il testo contiene un pezzo di almeno 8 caratteri del segreto? (allora non si stampa) */
static bool shares_piece(const char *text, const char *secret)
{
	if (!text || !secret)
		return false;
	size_t ls = strlen(secret), lt = strlen(text);
	if (ls == 0)
		return false;
	size_t piece = ls < 8 ? ls : 8;
	for (size_t i = 0; i + piece <= ls; i++)
		for (size_t j = 0; j + piece <= lt; j++)
			if (memcmp(secret + i, text + j, piece) == 0)
				return true;
	return false;
}

static void print_oauth_error(size_t body_len, const dw_psn_token_response *tr, bool json_ok,
                              const char *secret1, const char *secret2)
{
	if (!json_ok) {
		printf("  risposta              : non JSON (%zu byte, non mostrata)\n", body_len);
		return;
	}
	printf("  campi della risposta  : %s\n", tr->n_fields ? tr->fields : "(nessuno)");
	if (tr->error[0])
		printf("  errore OAuth          : %s\n", tr->error);
	if (tr->error_code >= 0)
		printf("  codice di Sony        : %" PRId64 "\n", tr->error_code);
	if (tr->error_description[0]) {
		bool leak = shares_piece(tr->error_description, secret1) || shares_piece(tr->error_description, secret2);
		printf("  descrizione           : %s\n",
		       leak ? "(omessa: conteneva un dato segreto)" : tr->error_description);
	}
}

static void print_scopes(const char *granted)
{
	int req = 0;
	int got = dw_psn_scopes_granted(granted, &req);
	printf("  scope ottenuti        : %s (%d dei %d richiesti)\n", granted[0] ? granted : "(non indicati)",
	       got, req);
}

/* ------------------------------------------------------------ psn-login */

int dw_cli_psn_login(const char *ca_path)
{
	int rc = 1;
	dw_https *h = NULL;
	bool login_locked = false;
	dw_psn_tokens *old = (dw_psn_tokens *)calloc(1, sizeof(*old));
	dw_psn_tokens *nt = (dw_psn_tokens *)calloc(1, sizeof(*nt));
	dw_psn_token_response *tr = (dw_psn_token_response *)calloc(1, sizeof(*tr));
	char *url = (char *)malloc(2048);
	char *line = (char *)malloc(LINE_CAP);
	char *code = (char *)malloc(DW_PSN_CODE_MAX);
	if (!old || !nt || !tr || !url || !line || !code)
		goto out;
	code[0] = '\0';

	h = open_https(ca_path);
	if (!h)
		goto out;
	if (!lock_take()) { /* niente accesso nuovo durante un rinnovo */
		fprintf(stderr, "Un altro rinnovo sembra in corso (esiste %s).\nSe nessun altro dwcli è "
		                "aperto, il file è rimasto da un'esecuzione interrotta: cancellalo e "
		                "riprova.\n", LOCK_FILE);
		goto out;
	}
	login_locked = true;

	bool have_old = false;
	if (file_exists(TOKEN_FILE)) {
		char when[32];
		have_old = load_tokens(old) == DW_OK;
		if (have_old) {
			fmt_time(old->login_time, when, sizeof(when));
			printf("Esiste già %s (primo accesso del %s, rinnovi: %" PRId64 ").\n", TOKEN_FILE, when,
			       old->refresh_count);
		} else {
			printf("Esiste già %s, ma non è leggibile.\n", TOKEN_FILE);
		}
		printf("Un nuovo accesso lo sostituisce e la misura della durata ricomincia. Continuare? [s/N] ");
		char ans[16];
		if (!read_line(ans, sizeof(ans), false) || (ans[0] != 's' && ans[0] != 'S')) {
			printf("Nessuna modifica.\n");
			rc = 0;
			goto out;
		}
	}

	/* duid: lo stesso della volta prima, se c'è (come VitaRPS5); altrimenti nuovo */
	char duid[DW_PSN_DUID_LEN + 1];
	if (have_old && dw_psn_duid_valid(old->duid))
		dw_strlcpy(duid, old->duid, sizeof(duid));
	else if (dw_psn_make_duid(duid) != DW_OK)
		goto out;
	if (dw_psn_authorize_url(duid, url, 2048) < 0)
		goto out;

	printf("\nAccesso PSN per il gioco fuori casa (client Remote Play).\n\n");
	printf("1. Apri questo indirizzo nel browser (va bene una finestra anonima) e accedi al tuo\n"
	       "   account PSN. La password la vede solo il sito di Sony.\n\n%s\n\n", url);
	printf("2. Alla fine il browser arriva su una pagina di remoteplay.dl.playstation.net,\n"
	       "   spesso bianca o con un errore: è normale.\n");
	printf("3. Copia dalla barra degli indirizzi il valore dopo \"code=\" (o l'intero indirizzo)\n"
	       "   e incollalo qui sotto entro pochi minuti: il codice vale una volta sola.\n\n");
	printf("Incolla il codice o l'indirizzo (non viene mostrato), premi Invio, poi ancora Invio\n"
	       "su una riga vuota per confermare (se il terminale spezza il testo, le righe si uniscono):\n");
	if (!read_pasted(line, LINE_CAP)) {
		fprintf(stderr, "Nessun testo letto (o testo troppo lungo).\n");
		goto out;
	}
	dw_err e = dw_psn_extract_code(line, code, DW_PSN_CODE_MAX);
	bool has_error_param = strstr(line, "error=") != NULL;
	dw_psn_wipe(line, LINE_CAP);
	if (e != DW_OK) {
		if (has_error_param)
			fprintf(stderr, "L'indirizzo contiene un errore di Sony al posto del codice "
			                "(accesso annullato o rifiutato): rifai l'accesso.\n");
		else
			fprintf(stderr, "Non trovo un codice nel testo incollato. Incolla il valore dopo "
			                "\"code=\" oppure l'intero indirizzo della pagina redirect.\n");
		goto out;
	}
	dw_psn_code_shape shape;
	dw_psn_code_shape_of(code, &shape);

	/* scambio nel core (dw_psn_login_with_code), uguale alla Vita */
	int64_t issued = (int64_t)time(NULL);
	dw_psn_http info;
	dw_psn_auth_status st = dw_psn_login_with_code(h, code, duid, issued, nt, tr, &info);
	if (info.status == 0) {
		fprintf(stderr, "Scambio del codice non riuscito (%s).\n"
		                "Il codice vale pochi minuti e una volta sola: se serve, rifai l'accesso.\n",
		        dw_psn_auth_status_str(st));
		goto out;
	}
	bool json_ok = tr->n_fields > 0 || tr->error[0];
	printf("\nRisposta di Sony: HTTP %d (%s, connessione in %u ms)\n", info.status, info.tls_version,
	       (unsigned)info.connect_ms);
	printf("  codice incollato      : %zu caratteri (inizia con \"v3.\": %s; maiuscole: %s, "
	       "minuscole: %s, cifre: %s, altri simboli: %s)\n",
	       shape.len, yes_no(shape.v3_prefix), yes_no(shape.upper), yes_no(shape.lower),
	       yes_no(shape.digit), yes_no(shape.other));
	if (st != DW_PSN_AUTH_OK) {
		print_oauth_error(info.body_len, tr, json_ok, code, NULL);
		fprintf(stderr, "Accesso non riuscito. Se il codice è scaduto o già usato, rifai l'accesso "
		                "dal punto 1 e incolla subito il nuovo codice.\n");
		goto out;
	}

	/* si salva SUBITO, prima di ogni altra richiesta */
	if (!report_save(save_tokens(nt)))
		goto out;

	bool account = derive_account_id(h, nt->access_token, nt->account_id, sizeof(nt->account_id));
	if (account && !report_save(save_tokens(nt)))
		goto out;

	char dur[128], when[32];
	printf("  campi della risposta  : %s\n", tr->fields);
	fmt_duration(tr->expires_in, dur, sizeof(dur));
	printf("  access token          : %zu caratteri, durata dichiarata %s\n", strlen(tr->access_token),
	       dur);
	fmt_duration(tr->refresh_expires_in, dur, sizeof(dur));
	printf("  refresh token         : %zu caratteri, durata dichiarata %s%s\n",
	       strlen(tr->refresh_token), dur,
	       tr->refresh_expires_in < 0 ? " (manca refresh_token_expires_in)" : "");
	print_scopes(tr->scope);
	fmt_time(issued, when, sizeof(when));
	printf("  ora di emissione      : %s (orologio del PC)\n", when);
	printf("  ID account ricavato   : %s\n", yes_no(account));
	printf("\nToken salvati in %s (contiene segreti: non condividerlo; è escluso da git).\n"
	       "Per misurare quanto dura l'accesso: lascia fermo il token qualche giorno, poi\n"
	       "'dwcli psn-refresh' (una sola volta per prova, mai due insieme).\n", TOKEN_FILE);
	rc = 0;

out:
	if (login_locked)
		lock_drop();
	if (code)
		dw_psn_wipe(code, DW_PSN_CODE_MAX);
	if (line)
		dw_psn_wipe(line, LINE_CAP);
	if (tr)
		dw_psn_wipe(tr, sizeof(*tr));
	if (nt)
		dw_psn_wipe(nt, sizeof(*nt));
	if (old)
		dw_psn_wipe(old, sizeof(*old));
	free(code);
	free(line);
	free(tr);
	free(nt);
	free(old);
	free(url);
	dw_https_free(h);
	return rc;
}

/* ------------------------------------------------------------ rinnovo condiviso */

typedef struct {
	dw_err net;           /* esito della richiesta HTTPS */
	bool json_ok;         /* risposta JSON (anche di errore OAuth) */
	bool ok;              /* rinnovato: t aggiornato e salvataggio tentato (save) */
	bool rejected;        /* HTTP 400 invalid_grant: t->rejected_time segnato e salvato */
	bool changed;         /* il refresh token è cambiato */
	bool has_new_refresh; /* la risposta conteneva un refresh token */
	int save;             /* esito di save_tokens: 0 salvato, 1 solo .tmp, -1 errore */
	dw_psn_auth_status status;
} refresh_outcome;

/* Un rinnovo con il refresh token di t (blocco già preso, file già letto). I token
 * nuovi si salvano SUBITO, prima di ogni altra richiesta: il vecchio refresh token
 * potrebbe non valere più. Usato da psn-refresh e dal rinnovo automatico. */
static void refresh_tokens(dw_https *h, dw_psn_tokens *t, dw_psn_token_response *tr, int64_t now,
                           refresh_outcome *o, dw_psn_http *info)
{
	memset(o, 0, sizeof(*o));
	dw_psn_refresh_result rr; /* il rinnovo vero è nel core, uguale alla Vita */
	dw_psn_tokens_refresh(h, t, tr, now, &rr, info);
	o->net = rr.net;
	o->json_ok = rr.json_ok;
	o->status = rr.status;
	if (rr.status == DW_PSN_AUTH_OK) {
		o->has_new_refresh = rr.has_new_refresh;
		o->changed = rr.changed;
		o->save = save_tokens(t);
		o->ok = true;
	} else if (rr.status == DW_PSN_AUTH_REJECTED) {
		o->save = save_tokens(t);
		o->rejected = true;
	}
}

/* ------------------------------------------------------------ psn-refresh */

int dw_cli_psn_refresh(const char *ca_path)
{
	int rc = 1;
	bool locked = false;
	dw_https *h = NULL;
	dw_psn_tokens *t = (dw_psn_tokens *)calloc(1, sizeof(*t));
	dw_psn_token_response *tr = (dw_psn_token_response *)calloc(1, sizeof(*tr));
	if (!t || !tr)
		goto out;

	if (!file_exists(TOKEN_FILE)) {
		fprintf(stderr, "Manca %s in questa cartella: prima serve 'dwcli psn-login'.\n", TOKEN_FILE);
		goto out;
	}
	/* il blocco PRIMA di leggere il file: un secondo rinnovo non deve leggere il
	 * refresh token che il primo sta per sostituire */
	if (!lock_take()) {
		fprintf(stderr, "Un altro rinnovo sembra in corso (esiste %s).\nSe nessun altro dwcli è "
		                "aperto, il file è rimasto da un'esecuzione interrotta: cancellalo e "
		                "riprova.\n", LOCK_FILE);
		goto out;
	}
	locked = true;
	if (load_tokens(t) != DW_OK) {
		fprintf(stderr, "%s non è leggibile o è incompleto: serve un nuovo 'dwcli psn-login'.\n",
		        TOKEN_FILE);
		goto out;
	}
	char when[32], days[32], days_login[32], dur[128];
	if (t->rejected_time > 0) {
		fmt_time(t->rejected_time, when, sizeof(when));
		fprintf(stderr, "Sony ha già rifiutato questo refresh token il %s: serve un nuovo "
		                "'dwcli psn-login'.\nNon lo ripresento (un token rifiutato resta "
		                "rifiutato).\n", when);
		goto out;
	}
	h = open_https(ca_path);
	if (!h)
		goto out;

	int64_t now = (int64_t)time(NULL);
	printf("Rinnovo del token PSN\n");
	fmt_time(t->issued_time, when, sizeof(when));
	fmt_days_since(t->issued_time, now, days, sizeof(days));
	printf("  ultima emissione      : %s, %s giorni fa\n", when, days);
	fmt_time(t->login_time, when, sizeof(when));
	fmt_days_since(t->login_time, now, days_login, sizeof(days_login));
	printf("  primo accesso         : %s, %s giorni fa (rinnovi finora: %" PRId64 ")\n", when,
	       days_login, t->refresh_count);

	refresh_outcome ro;
	dw_psn_http info;
	refresh_tokens(h, t, tr, now, &ro, &info);
	if (ro.net != DW_OK) {
		fprintf(stderr, "Nessuna risposta valida da Sony (%s).\nNon è chiaro se la richiesta sia "
		                "arrivata: riprova una volta sola più tardi. Se poi risponde HTTP 400, serve "
		                "un nuovo 'dwcli psn-login'.\n", dw_err_str(ro.net));
		goto out;
	}
	bool json_ok = ro.json_ok;
	printf("  esito                 : HTTP %d (%s, connessione in %u ms)\n", info.status,
	       info.tls_version, (unsigned)info.connect_ms);

	if (ro.ok) {
		/* già salvato SUBITO da refresh_tokens: il refresh token vecchio potrebbe non valere più */
		if (!report_save(ro.save)) {
			locked = false; /* il blocco resta: il file contiene ancora il refresh token vecchio */
			fprintf(stderr, "Il file di blocco %s resta: toglilo a mano solo dopo aver sistemato %s.\n",
			        LOCK_FILE, TOKEN_FILE);
			goto out;
		}

		printf("  refresh token cambiato: %s%s\n", yes_no(ro.changed),
		       ro.has_new_refresh ? "" : " (non presente nella risposta: resta quello di prima)");
		fmt_duration(tr->expires_in, dur, sizeof(dur));
		printf("  access token          : %zu caratteri, durata dichiarata %s\n",
		       strlen(tr->access_token), dur);
		fmt_duration(tr->refresh_expires_in, dur, sizeof(dur));
		printf("  refresh token         : durata dichiarata %s\n", dur);
		printf("  campi della risposta  : %s\n", tr->fields);
		print_scopes(t->scope);
		printf("  giorni dall'emissione : %s (dal primo accesso: %s)\n", days, days_login);
		printf("\nNuovi token salvati in %s.\n", TOKEN_FILE);
		rc = 0;
	} else {
		print_oauth_error(info.body_len, tr, json_ok, t->refresh_token, t->access_token);
		if (ro.rejected) {
			report_save(ro.save);
			printf("\nSony ha rifiutato il refresh token dopo %s giorni dall'ultima emissione "
			       "(%s dal primo accesso).\nL'accesso è scaduto o è stato annullato: serve un "
			       "nuovo 'dwcli psn-login'.\n%s resta come promemoria, segnato come rifiutato.\n",
			       days, days_login, TOKEN_FILE);
		} else {
			printf("\nRinnovo non riuscito. Se è un errore temporaneo di Sony (HTTP 5xx) riprova "
			       "più tardi, una volta sola.\n");
		}
	}

out:
	if (locked)
		lock_drop();
	if (tr)
		dw_psn_wipe(tr, sizeof(*tr));
	if (t)
		dw_psn_wipe(t, sizeof(*t));
	free(tr);
	free(t);
	dw_https_free(h);
	return rc;
}

/* ------------------------------------------------------------ token pronti (passi 1-3) */

dw_err dw_cli_psn_tokens_ready(dw_https *h, dw_psn_tokens *t, bool force)
{
	if (!file_exists(TOKEN_FILE)) {
		fprintf(stderr, "Manca %s in questa cartella: prima serve 'dwcli psn-login'.\n", TOKEN_FILE);
		return DW_ERR_REFUSED;
	}
	if (!lock_take()) {
		fprintf(stderr, "Un rinnovo sembra in corso (esiste %s).\nSe nessun altro dwcli è aperto, il "
		                "file è rimasto da un'esecuzione interrotta: cancellalo e riprova.\n", LOCK_FILE);
		return DW_ERR_TIMEOUT; /* non è un accesso da rifare */
	}
	dw_err rc = DW_ERR_REFUSED;
	bool keep_lock = false; /* token nuovi non salvati del tutto: il blocco resta */
	dw_psn_token_response *tr = NULL;
	if (load_tokens(t) != DW_OK) {
		fprintf(stderr, "%s non è leggibile o è incompleto: serve un nuovo 'dwcli psn-login'.\n",
		        TOKEN_FILE);
		goto out;
	}
	if (t->rejected_time > 0) {
		char when[32];
		fmt_time(t->rejected_time, when, sizeof(when));
		fprintf(stderr, "Sony ha già rifiutato il refresh token il %s: serve un nuovo "
		                "'dwcli psn-login'.\n", when);
		goto out;
	}
	int64_t now = (int64_t)time(NULL);
	int64_t left = 0;
	if (!dw_psn_tokens_need_refresh(t, now, force, &left)) {
		printf("Accesso PSN: access token ancora valido per circa %" PRId64 " minuti (nessun rinnovo).\n",
		       left / 60);
		rc = DW_OK;
		goto out;
	}
	printf("Accesso PSN: access token %s: rinnovo con il refresh token.\n",
	       force ? "rifiutato dal server" : (left <= 0 ? "scaduto" : "in scadenza"));
	tr = (dw_psn_token_response *)calloc(1, sizeof(*tr));
	if (!tr) {
		rc = DW_ERR_BUFFER;
		goto out;
	}
	refresh_outcome ro;
	dw_psn_http info;
	refresh_tokens(h, t, tr, now, &ro, &info);
	if (ro.net != DW_OK) {
		fprintf(stderr, "Rinnovo: nessuna risposta valida da Sony (%s). Riprova più tardi, una volta "
		                "sola.\n", dw_err_str(ro.net));
		rc = dw_psn_auth_to_err(ro.status); /* rete, ora, certificato: non è un accesso da rifare */
	} else if (ro.ok) {
		if (report_save(ro.save)) {
			printf("  rinnovato: HTTP %d in %u ms; refresh token cambiato: %s; salvato subito in %s.\n",
			       info.status, (unsigned)info.ms, yes_no(ro.changed), TOKEN_FILE);
			rc = DW_OK;
		} else {
			keep_lock = true; /* il file contiene ancora il refresh token vecchio */
			fprintf(stderr, "Il file di blocco %s resta: toglilo a mano solo dopo aver sistemato %s.\n",
			        LOCK_FILE, TOKEN_FILE);
		}
	} else {
		print_oauth_error(info.body_len, tr, ro.json_ok, t->refresh_token, t->access_token);
		if (ro.rejected) {
			report_save(ro.save);
			fprintf(stderr, "Sony ha rifiutato il refresh token: l'accesso è scaduto o annullato, serve "
			                "un nuovo 'dwcli psn-login'.\n");
		} else {
			fprintf(stderr, "Rinnovo non riuscito (HTTP %d). Se è un errore temporaneo di Sony riprova "
			                "più tardi, una volta sola.\n", info.status);
			rc = dw_psn_auth_to_err(ro.status);
		}
	}

out:
	if (!keep_lock)
		lock_drop();
	if (tr)
		dw_psn_wipe(tr, sizeof(*tr));
	free(tr);
	if (rc != DW_OK)
		dw_psn_wipe(t, sizeof(*t));
	return rc;
}

/* ------------------------------------------------------------ tls-check */

int dw_cli_tls_check(const char *ca_path, const char *host, int timeout_ms)
{
	const char *hosts[3] = {dw_psn_auth_host, dw_psn_web_host, dw_psn_push_host};
	int n = 3;
	if (host) {
		hosts[0] = host;
		n = 1;
	}
	dw_https *h = open_https(ca_path);
	if (!h)
		return 1;
	printf("Certificati CA caricati: %d (%s)\n", dw_https_ca_count(h), ca_path ? ca_path : DW_CA_DEFAULT);
	printf("Solo handshake TLS 1.2 con verifica dei certificati: nessuna richiesta HTTP, nessun "
	       "dato dell'account.\n");
	int failed = 0;
	for (int i = 0; i < n; i++) {
		dw_tls_info info;
		printf("\n%s\n", hosts[i]);
		dw_err e = dw_https_handshake(h, hosts[i], 443, timeout_ms, &info);
		if (e != DW_OK) {
			printf("  NON riuscito: %s%s\n", dw_err_str(e),
			       e == DW_ERR_CLOCK ? " (correggi data e ora del PC)" : "");
			failed++;
			continue;
		}
		printf("  riuscito              : %s, %s, %u ms (DNS %u ms, TCP %u ms)\n", info.tls_version,
		       info.ciphersuite, (unsigned)info.connect_ms, (unsigned)info.dns_ms,
		       (unsigned)info.tcp_ms);
		printf("  catena del server     :");
		for (int j = 0; j < info.chain_len; j++)
			printf("%s %s", j ? " <-" : "", info.chain[j]);
		printf("\n  scadenza del server   : %s\n", info.server_valid_to);
	}
	dw_https_free(h);
	return failed ? 1 : 0;
}
