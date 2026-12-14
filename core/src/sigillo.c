/* SPDX-License-Identifier: AGPL-3.0-or-later
 * File sigillati (vedi dw/sigillo.h). Chiavi e numero della PSVITA passano solo nello heap e si azzerano subito. */
#include "dw/sigillo.h"
#include "dw/crypto.h"
#include "dw/psn.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const uint8_t INIZIO[4] = {0x89, 'D', 'W', 'S'};

/* Questi testi entrano nelle chiavi: cambiarne uno rende illeggibili i file di tutti. Li difendono i file congelati. */
#define SALE_SEGNO "dreamware/segno"
static const char *const SALE[] = {NULL, "dreamware/sigillo/1", "dreamware/sigillo/2"}; /* per ricetta */
static const char *const USO[] = {NULL, "registrazione", "token-psn", "account-psn"};    /* per tipo */
static const char *const USO_IMPRONTA[] = {NULL, "registrazione/impronta", "token-psn/impronta", "account-psn/impronta"};

#define IMPRONTA 8u
enum { B_FORMATO = 4, B_RICETTA = 5, B_TIPO = 6, B_ZERO = 7, B_LEN = 8, B_SEGNO = 12, B_IMPRONTA = 20, B_NONCE = 28 };

_Static_assert(B_NONCE + DW_GCM_NONCE_SIZE == DW_SIG_TESTA, "testa della busta");
_Static_assert(DW_SIG_TESTA + DW_GCM_TAG_SIZE == DW_SIG_EXTRA, "byte in più della busta");

/* tutto quello che è segreto, in un posto solo che si azzera e si libera */
typedef struct {
	uint8_t base[DW_SIG_NUMERO + DW_SIG_SEGRETO];
	uint8_t chiave[32];
	uint8_t impronta[IMPRONTA];
} lavoro;

static void lavoro_via(lavoro *l)
{
	if (!l)
		return;
	dw_psn_wipe(l, sizeof(*l));
	free(l);
}

static bool ricetta_nota(int r) { return r == DW_SIG_R_NUMERO || r == DW_SIG_R_SEGRETO; }
static bool tipo_noto(int t) { return t >= DW_SIG_REGISTRAZIONE && t <= DW_SIG_ACCOUNT; }

const char *dw_sig_esito_nome(dw_sig_esito e)
{
	static const char *const N[] = {"ok", "non adesso", "più nuovo", "chiave persa", "rovinato"};
	return (unsigned)e < DW_ARRAY_LEN(N) ? N[e] : "?";
}

bool dw_sig_numero_valido(const uint8_t numero[DW_SIG_NUMERO])
{
	uint8_t o = 0, a = 0xFF;
	for (size_t i = 0; numero && i < DW_SIG_NUMERO; i++) {
		o |= numero[i];
		a &= numero[i];
	}
	return numero && o != 0 && a != 0xFF;
}

static bool numero_ok(const dw_sig_fonte *f) { return f && f->numero_letto && dw_sig_numero_valido(f->numero); }

dw_err dw_sig_segno(const dw_sig_fonte *f, uint8_t segno[DW_SIG_SEGNO])
{
	if (!numero_ok(f) || !segno)
		return DW_ERR_INVALID;
	return dw_hkdf_sha256(SALE_SEGNO, strlen(SALE_SEGNO), f->numero, DW_SIG_NUMERO, NULL, 0, segno, DW_SIG_SEGNO);
}

dw_err dw_sig_segno_testo(const dw_sig_fonte *f, char out[DW_SIG_SEGNO_TESTO])
{
	uint8_t s[DW_SIG_SEGNO];
	out[0] = '\0';
	dw_err e = dw_sig_segno(f, s);
	if (e == DW_OK)
		dw_hex_encode(s, (DW_SIG_SEGNO_TESTO - 1) / 2, out, DW_SIG_SEGNO_TESTO);
	return e;
}

/* chiave e impronta di una ricetta per un tipo di file; numero (e segreto) già controllati da chi chiama */
static lavoro *lavoro_nuovo(const dw_sig_fonte *f, dw_sig_ricetta ricetta, dw_sig_tipo tipo)
{
	lavoro *l = (lavoro *)calloc(1, sizeof(*l));
	if (!l)
		return NULL;
	size_t n = DW_SIG_NUMERO;
	memcpy(l->base, f->numero, DW_SIG_NUMERO);
	if (ricetta == DW_SIG_R_SEGRETO) {
		memcpy(l->base + n, f->segreto, DW_SIG_SEGRETO);
		n += DW_SIG_SEGRETO;
	}
	const char *sale = SALE[ricetta];
	if (dw_hkdf_sha256(sale, strlen(sale), l->base, n, USO[tipo], strlen(USO[tipo]), l->chiave, sizeof(l->chiave)) == DW_OK &&
	    dw_hkdf_sha256(sale, strlen(sale), l->base, n, USO_IMPRONTA[tipo], strlen(USO_IMPRONTA[tipo]), l->impronta,
	                   sizeof(l->impronta)) == DW_OK)
		return l;
	lavoro_via(l);
	return NULL;
}

bool dw_sig_e_busta(const void *file, size_t len) { return file && len >= sizeof(INIZIO) && memcmp(file, INIZIO, sizeof(INIZIO)) == 0; }

int dw_sig_ricetta_di(const void *file, size_t len)
{
	const uint8_t *b = (const uint8_t *)file;
	return dw_sig_e_busta(file, len) && len >= DW_SIG_EXTRA && b[B_FORMATO] == DW_SIG_FORMATO && ricetta_nota(b[B_RICETTA])
	           ? b[B_RICETTA]
	           : 0;
}

dw_err dw_sig_chiudi(const dw_sig_fonte *f, dw_sig_ricetta ricetta, dw_sig_tipo tipo, const void *testo, size_t len,
                     uint8_t *out, size_t cap, size_t *out_len)
{
	if (out_len)
		*out_len = 0;
	if (!out || !out_len || !ricetta_nota(ricetta) || !tipo_noto(tipo) || (!testo && len) || len > DW_SIG_TESTO_MAX)
		return DW_ERR_INVALID;
	if (!numero_ok(f) || (ricetta == DW_SIG_R_SEGRETO && f->segreto_stato != DW_SIG_SEG_BUONO))
		return DW_ERR_INVALID;
	if (cap < len + DW_SIG_EXTRA)
		return DW_ERR_BUFFER;
	memcpy(out, INIZIO, sizeof(INIZIO));
	out[B_FORMATO] = DW_SIG_FORMATO;
	out[B_RICETTA] = (uint8_t)ricetta;
	out[B_TIPO] = (uint8_t)tipo;
	out[B_ZERO] = 0;
	for (unsigned i = 0; i < 4; i++)
		out[B_LEN + i] = (uint8_t)(len >> (8 * i));
	dw_err e = dw_sig_segno(f, out + B_SEGNO);
	if (e == DW_OK)
		e = dw_random_bytes(out + B_NONCE, DW_GCM_NONCE_SIZE);
	lavoro *l = e == DW_OK ? lavoro_nuovo(f, ricetta, tipo) : NULL;
	if (l) {
		memcpy(out + B_IMPRONTA, l->impronta, IMPRONTA);
		e = dw_aes256_gcm_seal(l->chiave, out + B_NONCE, out, DW_SIG_TESTA, (const uint8_t *)testo, out + DW_SIG_TESTA, len,
		                       out + DW_SIG_TESTA + len);
	} else if (e == DW_OK) {
		e = DW_ERR_CRYPTO;
	}
	lavoro_via(l);
	if (e == DW_OK)
		*out_len = len + DW_SIG_EXTRA;
	else
		dw_psn_wipe(out, len + DW_SIG_EXTRA);
	return e;
}

dw_sig_esito dw_sig_apri(const dw_sig_fonte *f, dw_sig_tipo tipo, const void *file, size_t len, uint8_t *out, size_t cap,
                         size_t *out_len)
{
	const uint8_t *b = (const uint8_t *)file;
	*out_len = 0;
	/* i primi 28 byte valgono per ogni formato, anche futuro: più corto di così non è una busta di nessuno */
	if (!dw_sig_e_busta(file, len) || len < B_NONCE)
		return DW_SIG_ROVINATO;
	if (b[B_FORMATO] > DW_SIG_FORMATO || (b[B_FORMATO] == DW_SIG_FORMATO && b[B_RICETTA] > DW_SIG_R_SEGRETO))
		return DW_SIG_PIU_NUOVO;
	const size_t n = (size_t)b[B_LEN] | (size_t)b[B_LEN + 1] << 8 | (size_t)b[B_LEN + 2] << 16 | (size_t)b[B_LEN + 3] << 24;
	if (b[B_FORMATO] != DW_SIG_FORMATO || !ricetta_nota(b[B_RICETTA]) || !tipo_noto(tipo) || b[B_TIPO] != tipo || b[B_ZERO] != 0 ||
	    len < DW_SIG_EXTRA || n > DW_SIG_TESTO_MAX || n != len - DW_SIG_EXTRA || (n && !out) || cap < n)
		return DW_SIG_ROVINATO;
	const dw_sig_ricetta ricetta = (dw_sig_ricetta)b[B_RICETTA];
	if (!numero_ok(f))
		return DW_SIG_NON_ADESSO;
	uint8_t segno[DW_SIG_SEGNO];
	if (dw_sig_segno(f, segno) != DW_OK)
		return DW_SIG_NON_ADESSO;
	if (memcmp(segno, b + B_SEGNO, DW_SIG_SEGNO) != 0)
		return DW_SIG_ROVINATO; /* il nome del file dice già di chi è: qui ci si arriva solo con il proprio */
	if (ricetta == DW_SIG_R_SEGRETO && f->segreto_stato != DW_SIG_SEG_BUONO)
		return f->segreto_stato == DW_SIG_SEG_MANCA ? DW_SIG_CHIAVE_PERSA : DW_SIG_NON_ADESSO;
	lavoro *l = lavoro_nuovo(f, ricetta, tipo);
	if (!l)
		return DW_SIG_NON_ADESSO;
	dw_sig_esito e = DW_SIG_OK;
	if (memcmp(l->impronta, b + B_IMPRONTA, IMPRONTA) != 0)
		e = ricetta == DW_SIG_R_SEGRETO ? DW_SIG_CHIAVE_PERSA : DW_SIG_ROVINATO;
	else {
		const dw_err g = dw_aes256_gcm_open(l->chiave, b + B_NONCE, b, DW_SIG_TESTA, b + DW_SIG_TESTA, out, n, b + DW_SIG_TESTA + n);
		e = g == DW_OK ? DW_SIG_OK : g == DW_ERR_CRYPTO ? DW_SIG_ROVINATO : DW_SIG_NON_ADESSO;
	}
	lavoro_via(l);
	if (e == DW_SIG_OK)
		*out_len = n;
	return e;
}

/* ------------------------------------------------------------ segreto della memoria interna */

static const uint8_t COPIA_INIZIO[8] = {0x89, 'D', 'W', 'K', 1, 0, 0, 0};
#define COPIA_CONTROLLO (sizeof(COPIA_INIZIO) + DW_SIG_SEGRETO)
_Static_assert(COPIA_CONTROLLO + 16 == DW_SIG_COPIA, "copia del segreto");

dw_err dw_sig_copia_scrivi(const uint8_t segreto[DW_SIG_SEGRETO], uint8_t out[DW_SIG_COPIA])
{
	uint8_t h[DW_SHA256_SIZE];
	memcpy(out, COPIA_INIZIO, sizeof(COPIA_INIZIO));
	memcpy(out + sizeof(COPIA_INIZIO), segreto, DW_SIG_SEGRETO);
	dw_err e = dw_sha256(out, COPIA_CONTROLLO, h);
	if (e == DW_OK)
		memcpy(out + COPIA_CONTROLLO, h, DW_SIG_COPIA - COPIA_CONTROLLO);
	else
		dw_psn_wipe(out, DW_SIG_COPIA);
	return e;
}

bool dw_sig_copia_leggi(const void *file, size_t len, uint8_t segreto[DW_SIG_SEGRETO])
{
	const uint8_t *b = (const uint8_t *)file;
	uint8_t h[DW_SHA256_SIZE];
	memset(segreto, 0, DW_SIG_SEGRETO);
	if (len != DW_SIG_COPIA || memcmp(b, COPIA_INIZIO, sizeof(COPIA_INIZIO)) != 0 || dw_sha256(b, COPIA_CONTROLLO, h) != DW_OK ||
	    memcmp(h, b + COPIA_CONTROLLO, DW_SIG_COPIA - COPIA_CONTROLLO) != 0)
		return false;
	memcpy(segreto, b + sizeof(COPIA_INIZIO), DW_SIG_SEGRETO);
	return true;
}

bool dw_sig_copia_altra(const void *file, size_t len)
{
	const uint8_t *b = (const uint8_t *)file;
	return len > 4 && memcmp(b, COPIA_INIZIO, 4) == 0 && b[4] > COPIA_INIZIO[4];
}

/* ------------------------------------------------------------ nomi */

static const char *const PRIMA[] = {NULL, "", "psn-token", "account"};          /* prima del segno */
static const char *const DOPO[] = {NULL, ".dwreg", ".dat", ".dat"};             /* dopo il segno */
static const char *const CHIARO[] = {NULL, ".dwreg", "psn-token.dat", "account.txt"}; /* 1.0; per le PS5 dopo il MAC */

bool dw_sig_nome(dw_sig_tipo tipo, const uint8_t mac[6], const char *segno, char *out, size_t cap)
{
	char m[13] = "";
	if (!tipo_noto(tipo) || (tipo == DW_SIG_REGISTRAZIONE && !mac) || !out || !cap)
		return false;
	if (tipo == DW_SIG_REGISTRAZIONE)
		dw_hex_encode(mac, 6, m, sizeof(m));
	int n = segno && segno[0] ? snprintf(out, cap, "%s%s-%s%s", m, PRIMA[tipo], segno, DOPO[tipo])
	                          : snprintf(out, cap, "%s%s", m, CHIARO[tipo]);
	if (n > 0 && (size_t)n < cap)
		return true;
	out[0] = '\0';
	return false;
}

bool dw_sig_nome_leggi(const char *nome, dw_sig_nome_letto *n)
{
	char t[DW_SIG_NOME_MAX];
	memset(n, 0, sizeof(*n));
	size_t l = nome ? strlen(nome) : 0;
	if (l == 0 || l >= sizeof(t))
		return false;
	for (size_t i = 0; i <= l; i++)
		t[i] = nome[i] >= 'A' && nome[i] <= 'Z' ? (char)(nome[i] - 'A' + 'a') : nome[i];
	if (l > 4 && strcmp(t + l - 4, ".tmp") == 0) {
		n->tmp = true;
		t[l - 4] = '\0';
	}
	for (int tipo = DW_SIG_REGISTRAZIONE; tipo <= DW_SIG_ACCOUNT; tipo++) {
		const char *p = t;
		if (tipo == DW_SIG_REGISTRAZIONE) {
			if (strlen(t) < 12 || dw_hex_decode(t, 12, n->mac, sizeof(n->mac)) != 6)
				continue;
			p += 12;
		}
		if (strcmp(p, CHIARO[tipo]) == 0) {
			n->tipo = (dw_sig_tipo)tipo;
			return true;
		}
		const size_t lp = strlen(PRIMA[tipo]);
		uint8_t s[(DW_SIG_SEGNO_TESTO - 1) / 2];
		if (strncmp(p, PRIMA[tipo], lp) != 0 || p[lp] != '-' || strlen(p + lp + 1) < DW_SIG_SEGNO_TESTO - 1 ||
		    dw_hex_decode(p + lp + 1, DW_SIG_SEGNO_TESTO - 1, s, sizeof(s)) < 0 ||
		    strcmp(p + lp + DW_SIG_SEGNO_TESTO, DOPO[tipo]) != 0)
			continue;
		n->tipo = (dw_sig_tipo)tipo;
		n->sigillato = true;
		memcpy(n->segno, p + lp + 1, DW_SIG_SEGNO_TESTO - 1);
		return true;
	}
	memset(n, 0, sizeof(*n));
	return false;
}
