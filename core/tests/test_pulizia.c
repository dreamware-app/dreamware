/* SPDX-License-Identifier: AGPL-3.0-or-later
 * Le chiavi non restano in memoria. Quando un programma si blocca, la PSVITA salva sulla scheda la pila intera di ogni
 * thread: una chiave dimenticata lì finirebbe in quel file. Qui si sporca la pila, si chiama una funzione che maneggia una
 * chiave e si cerca se ne è rimasta una copia, come byte o come testo. Prova il codice compilato per il PC: sulla PSVITA
 * la stessa domanda la fa il comando di sviluppo che legge il file di un blocco vero. */
#include "dw/crypto.h"
#include "dw/discovery.h"
#include "dw/psn_push.h"
#include "dw/regist.h"
#include "dw/session.h"
#include "dw/sigillo.h"
#include "dwtest.h"

#include <stdlib.h>

#define PILA (48 * 1024)
#define LONTANO __attribute__((noinline, noclone))

/* tutta la zona sotto chi chiama, riempita: un resto di prima non conta */
static LONTANO void pila_sporca(void)
{
	uint8_t b[PILA];
	memset(b, 0xA5, sizeof(b));
	__asm__ volatile("" : : "r"(b) : "memory");
}

/* la copia sta fuori dalla pila: cercando non ci si trova da soli */
static uint8_t g_foto[PILA];
static LONTANO void pila_foto(void)
{
	uint8_t b[PILA];
	__asm__ volatile("" : "=m"(b));
	memcpy(g_foto, b, sizeof(g_foto));
}

static size_t g_dove; /* byte sotto chi ha chiamato: per capire di chi è la copia */
static bool in_foto(const void *cosa, size_t n)
{
	for (size_t i = sizeof(g_foto) - n; i > 0; i--)
		if (memcmp(g_foto + i, cosa, n) == 0) {
			g_dove = sizeof(g_foto) - i;
			return true;
		}
	return false;
}

/* i byte della chiave (bastano 8 di fila) o il suo testo esadecimale (12 cifre di fila) */
static bool rimasta(const uint8_t *k, size_t n)
{
	char hex[2 * 32 + 1];
	dw_hex_encode(k, n, hex, sizeof(hex));
	for (size_t i = 0; i + 8 <= n; i += 4)
		if (in_foto(k + i, 8))
			return true;
	for (size_t i = 0; i + 12 <= 2 * n; i += 4)
		if (in_foto(hex + i, 12))
			return true;
	return false;
}

/* fuori dalla pila, come li deve tenere chi chiama */
static dw_registration g_reg, g_reg2;
static char g_testo[1024];
static uint8_t g_busta[2048], g_aperto[2048], g_corpo[1024];
static dw_sig_fonte g_f;
static size_t g_n, g_on;
static int g_tl;
static uint64_t g_cred;
static dw_rpcrypt g_crypt;

static LONTANO void f_to_text(void) { g_tl = dw_registration_to_text(&g_reg, g_testo, sizeof(g_testo)); }
static LONTANO void f_from_text(void) { dw_registration_from_text(g_testo, (size_t)g_tl, &g_reg2); }
static LONTANO void f_cred(void) { dw_regist_key_to_credential(g_reg.regist_key_hex, &g_cred); }
static LONTANO void f_risposta(void) { dw_regist_parse_payload(&g_crypt, DW_TARGET_PS5_1, g_corpo, g_n, &g_reg2); }
static LONTANO void f_wakeup(void) { dw_discovery_wakeup("non valido", true, g_cred); }
static LONTANO void f_chiudi(void)
{
	dw_sig_chiudi(&g_f, DW_SIG_R_SEGRETO, DW_SIG_REGISTRAZIONE, g_testo, (size_t)g_tl, g_busta, sizeof(g_busta), &g_n);
}
static LONTANO void f_apri(void) { dw_sig_apri(&g_f, DW_SIG_REGISTRAZIONE, g_busta, g_n, g_aperto, sizeof(g_aperto), &g_on); }

/* il controllo vede davvero? Una funzione che lascia la chiave sulla pila si deve trovare */
static LONTANO void f_distratta(void)
{
	uint8_t k[16];
	memcpy(k, g_reg.rp_key, sizeof(k));
	__asm__ volatile("" : : "r"(k) : "memory");
}

/* un po' di spazio sopra la funzione: la cima della zona la usa anche pila_foto */
static LONTANO void sotto(void (*f)(void))
{
	uint8_t vuoto_sopra[1024];
	__asm__ volatile("" : "=m"(vuoto_sopra));
	f();
	__asm__ volatile("" : : "m"(vuoto_sopra));
}

/* qui niente copie locali delle chiavi: un registro salvato da una funzione chiamata sembrerebbe una copia sua */
static LONTANO void prova(const char *nome, void (*f)(void), bool atteso)
{
	pila_sporca();
	sotto(f);
	pila_foto();
	const bool si = rimasta(g_reg.rp_key, 16) || in_foto(g_reg.regist_key, 8) || in_foto(g_reg.regist_key_hex, 12) ||
	                (g_f.numero_letto && (rimasta(g_f.numero, 16) || rimasta(g_f.segreto, 32)));
	if (si != atteso)
		fprintf(stderr, "  %s: una chiave %s sulla pila (a %u byte)\n", nome, si ? "è rimasta" : "non si trova", (unsigned)g_dove);
	CHECK(si == atteso);
}

TEST(test_pulizia_pila)
{
	memset(&g_f, 0, sizeof(g_f));
	memset(&g_reg, 0, sizeof(g_reg));
	g_reg.target = DW_TARGET_PS5_1;
	g_reg.key_type = 2;
	CHECK(dw_random_bytes(g_reg.rp_key, 16) == DW_OK && dw_random_bytes(g_reg.mac, 6) == DW_OK);
	uint8_t otto[4];
	CHECK(dw_random_bytes(otto, 4) == DW_OK);
	dw_hex_encode(otto, 4, (char *)g_reg.regist_key, 9); /* la RegistKey è testo esadecimale di 8 caratteri */
	dw_hex_encode(g_reg.regist_key, 8, g_reg.regist_key_hex, sizeof(g_reg.regist_key_hex));
	dw_strlcpy(g_reg.nickname, "PS5 finta", sizeof(g_reg.nickname));

	prova("funzione distratta", f_distratta, true);
	prova("dw_registration_to_text", f_to_text, false);
	CHECK(g_tl > 100);
	prova("dw_registration_from_text", f_from_text, false);
	CHECK(memcmp(g_reg2.rp_key, g_reg.rp_key, 16) == 0);
	prova("dw_regist_key_to_credential", f_cred, false);
	CHECK(g_cred != 0);
	prova("dw_discovery_wakeup", f_wakeup, false);

	/* la risposta di una registrazione vera */
	static const uint8_t AMB[16] = {9, 8, 7, 6, 5, 4, 3, 2, 1, 0, 1, 2, 3, 4, 5, 6};
	static char chiaro[512], rp[33], mac[13];
	dw_hex_encode(g_reg.rp_key, 16, rp, sizeof(rp));
	dw_hex_encode(g_reg.mac, 6, mac, sizeof(mac));
	int n = snprintf(chiaro, sizeof(chiaro), "PS5-Mac: %s\r\nPS5-RegistKey: %s\r\nRP-KeyType: 2\r\nRP-Key: %s\r\n", mac,
	                 g_reg.regist_key_hex, rp);
	CHECK(dw_rpcrypt_init_regist(&g_crypt, DW_TARGET_PS5_1, AMB, 1, 87654321) == DW_OK);
	CHECK(dw_rpcrypt_encrypt(&g_crypt, 0, (const uint8_t *)chiaro, g_corpo, (size_t)n) == DW_OK);
	g_n = (size_t)n;
	memset(&g_reg2, 0, sizeof(g_reg2));
	prova("dw_regist_parse_payload", f_risposta, false);
	CHECK(memcmp(g_reg2.rp_key, g_reg.rp_key, 16) == 0);

	/* la busta: numero della PSVITA, segreto e testo */
	g_f.numero_letto = true;
	g_f.segreto_stato = DW_SIG_SEG_BUONO;
	CHECK(dw_random_bytes(g_f.numero, 16) == DW_OK && dw_random_bytes(g_f.segreto, 32) == DW_OK);
	prova("dw_sig_chiudi", f_chiudi, false);
	prova("dw_sig_apri", f_apri, false);
	CHECK(g_on == (size_t)g_tl && memcmp(g_aperto, g_testo, g_on) == 0);
}

static bool vuoto(const void *p, size_t n)
{
	const uint8_t *b = (const uint8_t *)p;
	while (n--)
		if (*b++)
			return false;
	return true;
}

static int g_chieste;
static dw_err token_finti(void *user, dw_psn_tokens *t, bool force)
{
	(void)force;
	g_chieste++;
	if (*(const bool *)user) {
		snprintf(t->access_token, sizeof(t->access_token), "breve%d", g_chieste);
		return DW_ERR_REFUSED; /* riempito a metà e poi rifiutato */
	}
	CHECK(vuoto(t->refresh_token, sizeof(t->refresh_token))); /* chi rinnova non lo trova qui: rilegge il file */
	snprintf(t->access_token, sizeof(t->access_token), "breve%d", g_chieste);
	snprintf(t->refresh_token, sizeof(t->refresh_token), "lungo");
	return DW_OK;
}

TEST(test_pulizia_strutture)
{
	/* chiusa la sessione, o avvio non riuscito: niente da cui risalire alla RP-Key */
	static dw_session s;
	memset(&s, 0, sizeof(s));
	s.sock = DW_INVALID_SOCKET;
	memset(&s.crypt, 0x5A, sizeof(s.crypt));
	memset(&s.ctrl.crypt, 0x5A, sizeof(s.ctrl.crypt));
	dw_session_close(&s);
	CHECK(vuoto(&s.crypt, sizeof(s.crypt)) && vuoto(&s.ctrl.crypt, sizeof(s.ctrl.crypt)));
	memset(&s.crypt, 0x5A, sizeof(s.crypt));
	CHECK(dw_session_start(&s, NULL, "127.0.0.1", NULL) == DW_ERR_INVALID && vuoto(&s.crypt, sizeof(s.crypt)));

	/* partita via Internet: in memoria solo l'access token, anche dopo il rinnovo che segue un 401 */
	dw_psn_out out;
	dw_psn_out_init(&out, NULL, NULL);
	dw_psn_account a;
	bool rifiuta = false;
	g_chieste = 0;
	CHECK(dw_psn_account_open(&a, (dw_https *)&out /* mai usata */, token_finti, &rifiuta, &out) == DW_OK);
	CHECK_STR(a.t->access_token, "breve1");
	CHECK(vuoto(a.t->refresh_token, sizeof(a.t->refresh_token)));
	CHECK(dw_psn_account_retry_401(&a, DW_ERR_REFUSED, 401));
	CHECK_STR(a.t->access_token, "breve2");
	CHECK(vuoto(a.t->refresh_token, sizeof(a.t->refresh_token)));
	CHECK(!dw_psn_account_retry_401(&a, DW_ERR_REFUSED, 401) && g_chieste == 2); /* una volta sola */
	dw_psn_account_close(&a);
	rifiuta = true;
	CHECK(dw_psn_account_open(&a, (dw_https *)&out, token_finti, &rifiuta, &out) == DW_ERR_REFUSED);
	CHECK(vuoto(a.t, sizeof(*a.t)));
	dw_psn_account_close(&a);
}
