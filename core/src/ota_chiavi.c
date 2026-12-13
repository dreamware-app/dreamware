/* SPDX-License-Identifier: AGPL-3.0-or-later
 * Dreamware — aggiornamenti OTA: le chiavi pubbliche compilate nel programma e la lettura dei PEM.
 *
 * Le chiavi vengono dai file pubblici chiavi/ota-{principale,riserva,prova}.pub.pem, che CMake
 * (cmake/ota_chiavi.cmake) converte in DER nell'header generato dw_ota_chiavi.h. Un file che manca
 * vuol dire "chiave assente". La chiave di prova c'è sul PC sempre e sulla PSVITA solo nelle build
 * con DW_SVILUPPO: nelle build pubbliche per la PSVITA non è nel binario, non solo ignorata.
 */
#include "dw/ota_manifesto.h"

#include "dw_ota_chiavi.h" /* generato */

#include <string.h>

/* Impronte (SHA-256 del DER, 64 cifre esadecimali minuscole) delle chiavi revocate compilate nel
 * programma: valgono anche senza revocate.txt, per esempio dopo un'installazione a mano dal VPK.
 * Oggi nessuna. Per una chiave rubata (proposta OTA 5.3): la sua impronta qui e una riga revoca=
 * con la stessa impronta nel manifesto firmato con l'altra chiave. */
static const char *const REVOCHE_COMPILATE[] = {
	NULL /* fine dell'elenco */
};

static int hex_val(char c)
{
	if (c >= '0' && c <= '9')
		return c - '0';
	if (c >= 'a' && c <= 'f')
		return c - 'a' + 10;
	return -1;
}

bool dw_ota_revocata_compilata(const uint8_t impronta[DW_SHA256_SIZE])
{
	if (!impronta)
		return false;
	for (size_t i = 0; REVOCHE_COMPILATE[i]; i++) {
		const char *h = REVOCHE_COMPILATE[i];
		size_t j = 0;
		if (strlen(h) != 2 * DW_SHA256_SIZE)
			continue;
		for (; j < DW_SHA256_SIZE; j++) {
			int a = hex_val(h[2 * j]), b = hex_val(h[2 * j + 1]);
			if (a < 0 || b < 0 || (uint8_t)(a * 16 + b) != impronta[j])
				break;
		}
		if (j == DW_SHA256_SIZE)
			return true;
	}
	return false;
}

bool dw_ota_chiave_prova_compilata(void)
{
	return DW_OTA_CHIAVE_PROVA != 0;
}

dw_err dw_ota_chiave_da_der(dw_ota_ruolo ruolo, const uint8_t *der, size_t len, dw_ota_chiave *out)
{
	if (!out)
		return DW_ERR_INVALID;
	memset(out, 0, sizeof(*out));
	dw_err e = dw_spki_fingerprint(der, len, out->impronta);
	if (e != DW_OK)
		return e;
	out->ruolo = ruolo;
	out->der = der;
	out->der_len = len;
	return DW_OK;
}

/* solo se c'è almeno una chiave: la build pubblica senza chiavi stabili non la usa */
#if DW_OTA_CHIAVE_PRINCIPALE || DW_OTA_CHIAVE_RISERVA || DW_OTA_CHIAVE_PROVA
static dw_err aggiungi(dw_ota_ruolo ruolo, const uint8_t *der, size_t len, dw_ota_chiave *out, size_t *n)
{
	dw_err e = dw_ota_chiave_da_der(ruolo, der, len, &out[*n]);
	if (e == DW_OK)
		(*n)++;
	return e;
}
#endif

/* Seconda difesa dopo il controllo di cmake/ota_chiavi.cmake: due chiavi compilate uguali (anche la
 * chiave di prova, quando c'è nel binario, contro principale e riserva) = nessuna chiave. */
static bool chiavi_compilate_ripetute(void)
{
	const uint8_t *der[DW_OTA_CHIAVI_MAX];
	size_t n = 0;
#if DW_OTA_CHIAVE_PRINCIPALE
	der[n++] = dw_ota_der_principale;
#endif
#if DW_OTA_CHIAVE_RISERVA
	der[n++] = dw_ota_der_riserva;
#endif
#if DW_OTA_CHIAVE_PROVA
	der[n++] = dw_ota_der_prova;
#endif
	for (size_t i = 0; i < n; i++)
		for (size_t j = i + 1; j < n; j++)
			if (memcmp(der[i], der[j], DW_P256_SPKI_SIZE) == 0)
				return true;
	(void)der;
	return false;
}

dw_err dw_ota_chiavi_compilate(bool sviluppo, dw_ota_chiave out[DW_OTA_CHIAVI_MAX], size_t *n)
{
	dw_err e = DW_OK, r;
	if (!out || !n)
		return DW_ERR_INVALID;
	*n = 0;
	(void)r;
	(void)sviluppo;
	if (chiavi_compilate_ripetute())
		return DW_ERR_INVALID;
#if DW_OTA_CHIAVE_PRINCIPALE
	r = aggiungi(DW_OTA_RUOLO_PRINCIPALE, dw_ota_der_principale, sizeof(dw_ota_der_principale), out, n);
	if (r != DW_OK)
		e = r;
#endif
#if DW_OTA_CHIAVE_RISERVA
	r = aggiungi(DW_OTA_RUOLO_RISERVA, dw_ota_der_riserva, sizeof(dw_ota_der_riserva), out, n);
	if (r != DW_OK)
		e = r;
#endif
#if DW_OTA_CHIAVE_PROVA
	if (sviluppo) {
		r = aggiungi(DW_OTA_RUOLO_PROVA, dw_ota_der_prova, sizeof(dw_ota_der_prova), out, n);
		if (r != DW_OK)
			e = r;
	}
#endif
	return e;
}

/* ---------- PEM "PUBLIC KEY" -> DER ---------- */

static const char *trova(const char *t, size_t n, const char *ago)
{
	size_t l = strlen(ago);
	if (l == 0 || n < l)
		return NULL;
	for (size_t i = 0; i + l <= n; i++)
		if (t[i] == ago[0] && memcmp(t + i, ago, l) == 0)
			return t + i;
	return NULL;
}

static bool spazio(char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n'; }

dw_err dw_ota_pem_pubblica(const char *pem, size_t len, uint8_t der[DW_P256_SPKI_SIZE])
{
	static const char INIZIO[] = "-----BEGIN PUBLIC KEY-----";
	static const char FINE[] = "-----END PUBLIC KEY-----";
	if (!pem || !der || len == 0 || len > 4096)
		return DW_ERR_INVALID;
	/* nessuna chiave privata, in nessuna forma */
	if (trova(pem, len, "PRIVATE"))
		return DW_ERR_REFUSED;
	const char *a = trova(pem, len, INIZIO);
	if (!a)
		return DW_ERR_INVALID;
	const char *corpo = a + sizeof(INIZIO) - 1;
	const char *b = trova(corpo, len - (size_t)(corpo - pem), FINE);
	if (!b)
		return DW_ERR_INVALID;
	const char *dopo = b + sizeof(FINE) - 1;
	/* un solo blocco e niente altro intorno, a parte gli spazi e gli a capo */
	for (const char *p = pem; p < a; p++)
		if (!spazio(*p))
			return DW_ERR_INVALID;
	for (const char *p = dopo; p < pem + len; p++)
		if (!spazio(*p) && *p != '\0')
			return DW_ERR_INVALID;
	char b64[256];
	size_t n = 0;
	for (const char *p = corpo; p < b; p++) {
		if (spazio(*p))
			continue;
		if (n >= sizeof(b64) - 1)
			return DW_ERR_INVALID;
		b64[n++] = *p;
	}
	b64[n] = '\0';
	uint8_t tmp[192];
	int l = dw_base64_decode(b64, n, tmp, sizeof(tmp));
	if (l != DW_P256_SPKI_SIZE || dw_p256_spki_check(tmp, (size_t)l) != DW_OK)
		return DW_ERR_INVALID;
	memcpy(der, tmp, DW_P256_SPKI_SIZE);
	return DW_OK;
}
