/* SPDX-License-Identifier: AGPL-3.0-or-later
 * Accesso PSN (dw/psn_auth.h): esiti per l'interfaccia, decisione del rinnovo, scelta
 * della console per nome e token mai annullati a metà dalla sequenza (revisione della
 * tappa 2). Nessuna connessione vera.
 */
#include "dwtest.h"
#include "dw/net.h"
#include "dw/psn_auth.h"
#include "dw/psn_connect.h"

#include <stdlib.h>

TEST(test_psn_auth_pure)
{
	/* scambio del codice */
	CHECK(dw_psn_auth_classify(DW_OK, 200, true, "", true, false) == DW_PSN_AUTH_OK);
	CHECK(dw_psn_auth_classify(DW_OK, 200, true, "", false, false) == DW_PSN_AUTH_SERVER); /* senza token */
	CHECK(dw_psn_auth_classify(DW_OK, 400, true, "invalid_grant", false, false) == DW_PSN_AUTH_CODE_BAD);
	CHECK(dw_psn_auth_classify(DW_OK, 400, false, NULL, false, false) == DW_PSN_AUTH_CODE_BAD);
	CHECK(dw_psn_auth_classify(DW_OK, 401, true, "invalid_client", false, false) == DW_PSN_AUTH_CODE_BAD);
	CHECK(dw_psn_auth_classify(DW_OK, 503, false, NULL, false, false) == DW_PSN_AUTH_SERVER);
	CHECK(dw_psn_auth_classify(DW_OK, 429, false, NULL, false, false) == DW_PSN_AUTH_WAIT);
	CHECK(dw_psn_auth_classify(DW_OK, 429, true, "invalid_grant", false, true) == DW_PSN_AUTH_WAIT);
	CHECK(dw_psn_auth_to_err(DW_PSN_AUTH_WAIT) == DW_ERR_TIMEOUT);
	CHECK(dw_psn_auth_classify(DW_ERR_CLOCK, 0, false, NULL, false, false) == DW_PSN_AUTH_CLOCK);
	CHECK(dw_psn_auth_classify(DW_ERR_CRYPTO, 0, false, NULL, false, false) == DW_PSN_AUTH_CERT);
	CHECK(dw_psn_auth_classify(DW_ERR_NETWORK, 0, false, NULL, false, false) == DW_PSN_AUTH_NETWORK);
	CHECK(dw_psn_auth_classify(DW_ERR_TIMEOUT, 0, false, NULL, false, false) == DW_PSN_AUTH_NETWORK);
	CHECK(dw_psn_auth_classify(DW_ERR_BUFFER, 0, false, NULL, false, false) == DW_PSN_AUTH_ERROR);
	CHECK(dw_psn_auth_classify(DW_ERR_PARSE, 0, false, NULL, false, false) == DW_PSN_AUTH_SERVER);
	/* rinnovo: solo 400 invalid_grant vuol dire "accesso da rifare" */
	CHECK(dw_psn_auth_classify(DW_OK, 200, true, "", true, true) == DW_PSN_AUTH_OK);
	CHECK(dw_psn_auth_classify(DW_OK, 400, true, "invalid_grant", false, true) == DW_PSN_AUTH_REJECTED);
	CHECK(dw_psn_auth_classify(DW_OK, 400, true, "invalid_request", false, true) == DW_PSN_AUTH_SERVER);
	CHECK(dw_psn_auth_classify(DW_OK, 500, true, "invalid_grant", false, true) == DW_PSN_AUTH_SERVER);
	CHECK(dw_psn_auth_classify(DW_ERR_TIMEOUT, 0, false, NULL, false, true) == DW_PSN_AUTH_NETWORK);
	/* errori per la callback dei token: rete, ora e certificato non sono "accesso da rifare" */
	CHECK(dw_psn_auth_to_err(DW_PSN_AUTH_OK) == DW_OK);
	CHECK(dw_psn_auth_to_err(DW_PSN_AUTH_CLOCK) == DW_ERR_CLOCK);
	CHECK(dw_psn_auth_to_err(DW_PSN_AUTH_NETWORK) == DW_ERR_NETWORK);
	CHECK(dw_psn_auth_to_err(DW_PSN_AUTH_CERT) == DW_ERR_CRYPTO);
	CHECK(dw_psn_auth_to_err(DW_PSN_AUTH_SERVER) == DW_ERR_TIMEOUT);
	CHECK(dw_psn_auth_to_err(DW_PSN_AUTH_REJECTED) == DW_ERR_REFUSED);
	CHECK(dw_psnc_status_for(dw_psn_auth_to_err(DW_PSN_AUTH_NETWORK), 401, DW_PSNC_AUTH) == DW_PSNC_UNREACHABLE);
	CHECK(dw_psnc_status_for(dw_psn_auth_to_err(DW_PSN_AUTH_SERVER), 401, DW_PSNC_AUTH) == DW_PSNC_UNREACHABLE);
	CHECK(dw_psnc_status_for(dw_psn_auth_to_err(DW_PSN_AUTH_CLOCK), 401, DW_PSNC_AUTH) == DW_PSNC_CLOCK);
	CHECK(dw_psnc_status_for(dw_psn_auth_to_err(DW_PSN_AUTH_REJECTED), 401, DW_PSNC_AUTH) == DW_PSNC_AUTH);
	for (int s = DW_PSN_AUTH_OK; s <= DW_PSN_AUTH_WAIT; s++)
		CHECK(strcmp(dw_psn_auth_status_str((dw_psn_auth_status)s), "?") != 0);

	/* serve un rinnovo? */
	dw_psn_tokens *t = (dw_psn_tokens *)calloc(1, sizeof(*t));
	CHECK(t != NULL);
	if (!t)
		return;
	int64_t now = 1800000000, left = 0;
	strcpy(t->access_token, "x");
	t->issued_time = now - 600;
	t->expires_in = 3599;
	CHECK(!dw_psn_tokens_need_refresh(t, now, false, &left) && left == 2999);
	CHECK(dw_psn_tokens_need_refresh(t, now, true, NULL)); /* forzato */
	t->issued_time = now - 3500;
	CHECK(dw_psn_tokens_need_refresh(t, now, false, &left) && left == 99); /* meno di 2 minuti */
	t->issued_time = now + 600;
	CHECK(dw_psn_tokens_need_refresh(t, now, false, NULL)); /* emissione nel futuro: orologio spostato */
	t->issued_time = now;
	t->expires_in = -1; /* durata non detta: un'ora */
	CHECK(!dw_psn_tokens_need_refresh(t, now + 3000, false, &left) && left == 600);
	t->access_token[0] = '\0';
	CHECK(dw_psn_tokens_need_refresh(t, now, false, NULL));
	/* argomenti non validi per lo scambio: nessuna rete */
	dw_psn_token_response *tr = (dw_psn_token_response *)calloc(1, sizeof(*tr));
	dw_psn_http info;
	CHECK(tr && dw_psn_login_with_code(NULL, "abc123", "x", now, t, tr, &info) == DW_PSN_AUTH_ERROR);
	CHECK(tr && dw_psn_login_with_code((dw_https *)1, "", "x", now, t, tr, &info) == DW_PSN_AUTH_ERROR);
	free(tr);
	free(t);
}

static void console(dw_psn_console *k, const char *name, bool rp, dw_psn_platform p)
{
	memset(k, 0, sizeof(*k));
	snprintf(k->name, sizeof(k->name), "%s", name);
	snprintf(k->duid, sizeof(k->duid), "%s", "00000007000a0000aabbccddeeff0011");
	k->duid_ok = true;
	k->remote_play = rp;
	k->platform = p;
}

TEST(test_psn_select_by_name)
{
	dw_psn_console l[4];
	bool by = true;
	console(&l[0], "PS5-Camera", true, DW_PSN_PLATFORM_PS5);
	console(&l[1], "PS5-Studio", true, DW_PSN_PLATFORM_PS5);
	console(&l[2], "PS4-Vecchia", true, DW_PSN_PLATFORM_PS4);
	console(&l[3], "PS5-Spenta", false, DW_PSN_PLATFORM_PS5);
	CHECK(dw_psn_select_console_by_name(l, 4, "PS5-Studio", &by) == 1 && by);
	CHECK(dw_psn_select_console_by_name(l, 4, "  ps5-camera ", &by) == 0 && by);
	CHECK(dw_psn_select_console_by_name(l, 4, "PS5", &by) == -2 && !by); /* nessun nome uguale, due PS5 */
	CHECK(dw_psn_select_console_by_name(l, 4, "PS4-Vecchia", &by) == -2); /* le PS4 non si usano */
	CHECK(dw_psn_select_console_by_name(l, 4, "PS5-Spenta", &by) == -2);  /* senza Remote Play */
	CHECK(dw_psn_select_console_by_name(l, 4, NULL, &by) == -2);
	/* una sola PS5 utilizzabile: si usa anche se il nome è cambiato */
	CHECK(dw_psn_select_console_by_name(l, 1, "Rinominata", &by) == 0 && !by);
	CHECK(dw_psn_select_console_by_name(&l[2], 2, "PS5-Spenta", &by) == -1); /* nessuna utilizzabile */
	l[1].duid_ok = false;
	CHECK(dw_psn_select_console_by_name(l, 2, "PS5-Studio", &by) == 0 && !by);
	CHECK(dw_psn_select_console_by_name(l, 0, "PS5-Camera", NULL) == -1);
}

/* ------------------------------------------------------------ token mai annullati */

typedef struct {
	dw_https *h;
	int calls;
	bool pending_seen; /* durante la callback una richiesta HTTPS sarebbe stata annullata */
} tok_ctx;

static dw_err tok_cb(void *user, dw_psn_tokens *t, bool force)
{
	(void)force;
	tok_ctx *k = (tok_ctx *)user;
	k->calls++;
	k->pending_seen = k->pending_seen || dw_https_cancel_pending(k->h);
	memset(t, 0, sizeof(*t));
	return DW_ERR_NETWORK; /* fermo qui: niente rete */
}

static bool always_cancel(void *user)
{
	(void)user;
	return true;
}

TEST(test_psnc_tokens_not_cancelled)
{
	CHECK(dw_net_init() == DW_OK);
	dw_https *h = dw_https_new(DW_TEST_CA_PEM);
	CHECK(h != NULL);
	if (!h)
		return;
	tok_ctx k = {h, 0, false};
	dw_psnc_opts o;
	dw_psnc_opts_default(&o);
	o.https = h;
	o.tokens = tok_cb;
	o.tokens_user = &k;
	o.console_name = "PS5-Camera"; /* scelta per nome (client della Vita) */
	o.goal = DW_PSNC_UNTIL_CTRL;
	o.cancel = always_cancel; /* l'utente ha già premuto O */
	dw_psnc *c = dw_psnc_new(&o);
	CHECK(c != NULL);
	if (c) {
		dw_psnc_connect(c);
		/* il rinnovo dei token va fino in fondo anche se l'utente annulla */
		CHECK(k.calls == 1 && !k.pending_seen);
		CHECK(dw_https_cancel_pending(h)); /* fuori dalla callback l'annullamento vale */
		CHECK(c->r.status == DW_PSNC_CANCELLED || c->r.status == DW_PSNC_UNREACHABLE);
		dw_psnc_link_lost(c);
		dw_psnc_close(c, false);
		CHECK(!dw_https_cancel_pending(h)); /* la chiusura toglie l'annullamento */
		dw_psnc_free(c);
	}
	dw_https_free(h);
}
