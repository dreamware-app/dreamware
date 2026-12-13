/* SPDX-License-Identifier: AGPL-3.0-or-later
 * Dreamware — aggiornamenti OTA, tappa 3: indirizzi dei canali, condizioni dello scaricamento e stato
 * "pronto" (vedi dw/ota_piano.h). Niente I/O.
 */
#include "dw/ota_piano.h"

#include <stdio.h>
#include <string.h>

/* ---------- indirizzi ---------- */

#define GITHUB "https://github.com/"

/* Il repository delle prove è di chi sviluppa: DW_REPO_PROVA viene da locale.txt (CMakeLists.txt principale) e senza non
 * c'è nessun indirizzo. C'è sul PC e, sulla PSVITA, solo nelle build di sviluppo (core/CMakeLists.txt), come la chiave di
 * prova: nelle build pubbliche il testo non è nel binario. */
#ifdef DW_REPO_PROVA
static const char REPO_PROVA[] = GITHUB DW_REPO_PROVA;
#endif

const char *dw_ota_canale_repo(dw_ota_canale c)
{
	if (c == DW_OTA_CANALE_PROVA) {
#ifdef DW_REPO_PROVA
		return REPO_PROVA;
#else
		return NULL;
#endif
	}
	if (c == DW_OTA_CANALE_STABILE)
		return GITHUB "dreamware-app/dreamware";
	return NULL;
}

static bool car_url(char c)
{
	return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '.' || c == '_' ||
	       c == '-';
}

/* n caratteri di soli [A-Za-z0-9._-], almeno uno */
static bool parte_ok(const char *s, size_t n)
{
	if (n == 0)
		return false;
	for (size_t i = 0; i < n; i++)
		if (!car_url(s[i]))
			return false;
	return true;
}

/* "https://github.com/<proprietario>/<repository>": due parti di [A-Za-z0-9._-], niente altro */
static bool repo_ok(const char *repo)
{
	size_t gl = strlen(GITHUB);
	if (!repo || strncmp(repo, GITHUB, gl) != 0)
		return false;
	const char *p = repo + gl, *barra = strchr(p, '/');
	if (!barra || strchr(barra + 1, '/'))
		return false;
	return parte_ok(p, (size_t)(barra - p)) && parte_ok(barra + 1, strlen(barra + 1));
}

/* repo + mezzo + a [+ "/" + b]; false (out = "") se il testo non ci sta */
static bool componi(char *out, size_t cap, const char *repo, const char *mezzo, const char *a, const char *b)
{
	int n = b ? snprintf(out, cap, "%s%s%s/%s", repo, mezzo, a, b) : snprintf(out, cap, "%s%s%s", repo, mezzo, a);
	if (n < 0 || (size_t)n >= cap) {
		out[0] = '\0';
		return false;
	}
	return true;
}

bool dw_ota_url_ultimo(const char *repo, const char *nome, char *out, size_t cap)
{
	if (!out || cap == 0)
		return false;
	out[0] = '\0';
	if (!repo_ok(repo) || !nome || !parte_ok(nome, strlen(nome)))
		return false;
	return componi(out, cap, repo, "/releases/latest/download/", nome, NULL);
}

bool dw_ota_url_asset(const char *repo, const char *tag, const char *asset, char *out, size_t cap)
{
	if (!out || cap == 0)
		return false;
	out[0] = '\0';
	if (!repo_ok(repo) || !dw_ota_tag_ok(tag) || !asset || strlen(asset) >= DW_OTA_ASSET_MAX ||
	    !parte_ok(asset, strlen(asset)))
		return false;
	return componi(out, cap, repo, "/releases/download/", tag, asset);
}

/* ---------- cartella di scarico ---------- */

static char minuscola(char c)
{
	return c >= 'A' && c <= 'Z' ? (char)(c + 32) : c;
}

/* n byte uguali, maiuscole a parte (solo ASCII: i nomi dell'elenco chiuso sono ASCII) */
static bool uguali_ci(const char *x, const char *y, size_t n)
{
	for (size_t i = 0; i < n; i++)
		if (minuscola(x[i]) != minuscola(y[i]))
			return false;
	return true;
}

bool dw_ota_scontro_part(const dw_ota_manifesto *m, size_t *a, size_t *b)
{
	const size_t pl = strlen(DW_OTA_SUFFISSO_PART);
	if (!m)
		return false;
	for (size_t i = 0; i < m->n_file; i++) {
		size_t li = strlen(m->file[i].nome);
		for (size_t j = 0; j < m->n_file; j++) {
			const char *nj = m->file[j].nome;
			if (j == i || m->file[j].app != m->file[i].app || strlen(nj) != li + pl)
				continue;
			if (uguali_ci(nj, m->file[i].nome, li) && uguali_ci(nj + li, DW_OTA_SUFFISSO_PART, pl)) {
				if (a)
					*a = i;
				if (b)
					*b = j;
				return true;
			}
		}
	}
	return false;
}

/* ---------- condizioni ---------- */

uint64_t dw_ota_spazio_richiesto(uint64_t pacchetto)
{
	uint64_t v = pacchetto > UINT64_MAX / DW_OTA_SPAZIO_VOLTE ? UINT64_MAX : pacchetto * DW_OTA_SPAZIO_VOLTE;
	return v < DW_OTA_SPAZIO_MIN ? DW_OTA_SPAZIO_MIN : v;
}

dw_ota_condizioni_esito dw_ota_condizioni_valuta(const dw_ota_condizioni *c)
{
	dw_ota_condizioni_esito e;
	memset(&e, 0, sizeof(e));
	if (!c)
		return e;
	e.spazio_richiesto = dw_ota_spazio_richiesto(c->pacchetto);
	e.wifi = c->wifi;
	e.batteria = c->alimentatore || (c->batteria >= DW_OTA_BATTERIA_MIN && c->batteria <= 100);
	e.spazio = c->libero >= 0 && (uint64_t)c->libero >= e.spazio_richiesto;
	e.tutte = e.wifi && e.batteria && e.spazio;
	return e;
}

/* ---------- stato "pronto" ---------- */

static const char *const CANALI[DW_OTA_CANALI] = {"stabile", "prova"};

size_t dw_ota_pronto_testo(const dw_ota_pronto *p, char *out, size_t cap)
{
	static const char H[] = "0123456789abcdef";
	if (!out || cap == 0)
		return 0;
	out[0] = '\0';
	if (!p || (unsigned)p->canale >= DW_OTA_CANALI || p->serie < 1 || p->serie > DW_OTA_SERIE_MAX ||
	    !dw_ota_tag_ok(p->tag) || p->file > DW_OTA_FILE_MAX || p->byte > DW_OTA_TOTALE_BYTE_MAX)
		return 0;
	char hex[2 * DW_SHA256_SIZE + 1];
	for (size_t i = 0; i < DW_SHA256_SIZE; i++) {
		hex[2 * i] = H[p->manifesto[i] >> 4];
		hex[2 * i + 1] = H[p->manifesto[i] & 15];
	}
	hex[2 * DW_SHA256_SIZE] = '\0';
	int n = snprintf(out, cap, "formato=1\nmanifesto=%s\ncanale=%s\nserie=%u\ntag=%s\nfile=%u\nbyte=%llu\n", hex,
	                 CANALI[p->canale], (unsigned)p->serie, p->tag, (unsigned)p->file, (unsigned long long)p->byte);
	if (n < 0 || (size_t)n >= cap) {
		out[0] = '\0';
		return 0;
	}
	return (size_t)n;
}

/* numero decimale senza zeri iniziali, 0..max */
static bool numero64(const char *s, size_t n, uint64_t max, uint64_t *out)
{
	if (n == 0 || n > 19 || (n > 1 && s[0] == '0'))
		return false;
	uint64_t v = 0;
	for (size_t i = 0; i < n; i++) {
		if (s[i] < '0' || s[i] > '9')
			return false;
		v = v * 10u + (uint64_t)(s[i] - '0');
	}
	if (v > max)
		return false;
	*out = v;
	return true;
}

static bool hex64(const char *s, size_t n, uint8_t out[DW_SHA256_SIZE])
{
	if (n != 2 * DW_SHA256_SIZE)
		return false;
	for (size_t i = 0; i < n; i++) {
		char c = s[i];
		uint8_t v;
		if (c >= '0' && c <= '9')
			v = (uint8_t)(c - '0');
		else if (c >= 'a' && c <= 'f')
			v = (uint8_t)(c - 'a' + 10);
		else
			return false;
		out[i / 2] = (i & 1) ? (uint8_t)(out[i / 2] | v) : (uint8_t)(v << 4);
	}
	return true;
}

bool dw_ota_pronto_leggi(const char *testo, size_t len, dw_ota_pronto *p)
{
	enum { K_FORMATO, K_MANIFESTO, K_CANALE, K_SERIE, K_TAG, K_FILE, K_BYTE, K_N };
	static const char *const CHIAVI[K_N] = {"formato", "manifesto", "canale", "serie", "tag", "file", "byte"};
	if (!testo || !p || len == 0 || len > DW_OTA_PRONTO_TESTO_MAX || testo[len - 1] != '\n')
		return false;
	memset(p, 0, sizeof(*p));
	bool visto[K_N] = {false};
	size_t i = 0;
	while (i < len) {
		const char *riga = testo + i;
		const char *fine = memchr(riga, '\n', len - i);
		size_t rl = (size_t)(fine - riga);
		i += rl + 1;
		const char *uguale = memchr(riga, '=', rl);
		if (!uguale || uguale == riga)
			return false;
		size_t kl = (size_t)(uguale - riga), vl = rl - kl - 1;
		const char *v = uguale + 1;
		for (size_t k = 0; k < kl; k++)
			if (!((riga[k] >= 'a' && riga[k] <= 'z') || riga[k] == '_'))
				return false;
		for (size_t k = 0; k < vl; k++)
			if ((unsigned char)v[k] < 0x21 || (unsigned char)v[k] > 0x7e)
				return false;
		int chi = -1;
		for (int k = 0; k < K_N; k++)
			if (strlen(CHIAVI[k]) == kl && memcmp(riga, CHIAVI[k], kl) == 0)
				chi = k;
		if (chi < 0)
			continue; /* chiave di una versione successiva: ignorata */
		if (visto[chi])
			return false;
		visto[chi] = true;
		uint64_t n = 0;
		switch (chi) {
		case K_FORMATO:
			if (vl != 1 || v[0] != '1')
				return false;
			break;
		case K_MANIFESTO:
			if (!hex64(v, vl, p->manifesto))
				return false;
			break;
		case K_CANALE:
			if (vl == 7 && memcmp(v, "stabile", 7) == 0)
				p->canale = DW_OTA_CANALE_STABILE;
			else if (vl == 5 && memcmp(v, "prova", 5) == 0)
				p->canale = DW_OTA_CANALE_PROVA;
			else
				return false;
			break;
		case K_SERIE:
			if (!numero64(v, vl, DW_OTA_SERIE_MAX, &n) || n < 1)
				return false;
			p->serie = (uint32_t)n;
			break;
		case K_TAG:
			if (vl > DW_OTA_TAG_MAX)
				return false;
			memcpy(p->tag, v, vl);
			p->tag[vl] = '\0';
			if (!dw_ota_tag_ok(p->tag))
				return false;
			break;
		case K_FILE:
			if (!numero64(v, vl, DW_OTA_FILE_MAX, &n))
				return false;
			p->file = (uint32_t)n;
			break;
		default: /* K_BYTE */
			if (!numero64(v, vl, DW_OTA_TOTALE_BYTE_MAX, &n))
				return false;
			p->byte = n;
			break;
		}
	}
	for (int k = 0; k < K_N; k++)
		if (!visto[k])
			return false;
	return true;
}
