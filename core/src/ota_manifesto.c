/* SPDX-License-Identifier: AGPL-3.0-or-later
 * Dreamware — aggiornamenti OTA: analisi del manifesto, verifica nell'ordine a)-i), stato salvato
 * (serie_vista.txt, revocate.txt) e versione.txt. Regole e ordine in dw/ota_manifesto.h; le chiavi
 * compilate in ota_chiavi.c. Niente I/O: solo byte in ingresso e testi in uscita.
 */
#include "dw/ota_manifesto.h"

#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#if defined(__GNUC__)
#define DW_FMT(a, b) __attribute__((format(printf, a, b)))
#else
#define DW_FMT(a, b)
#endif

/* ---------- piccole utilità ---------- */

static void DW_FMT(3, 4) motivo_set(char *out, size_t cap, const char *fmt, ...)
{
	if (!out || cap == 0)
		return;
	va_list ap;
	va_start(ap, fmt);
	vsnprintf(out, cap, fmt, ap);
	va_end(ap);
}

static bool cifra(uint8_t c) { return c >= '0' && c <= '9'; }
static bool lettera(uint8_t c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); }
static bool car_nome(uint8_t c) { return lettera(c) || cifra(c) || c == '.' || c == '_' || c == '-'; }
static bool car_chiave(uint8_t c) { return (c >= 'a' && c <= 'z') || c == '_'; }
static uint8_t minuscola(uint8_t c) { return (c >= 'A' && c <= 'Z') ? (uint8_t)(c + 32) : c; }

static bool uguale(const char *s, size_t n, const char *lit)
{
	return strlen(lit) == n && memcmp(s, lit, n) == 0;
}

/* Numero: solo cifre decimali, niente zeri iniziali ("0" da solo sì), niente segno né spazi; min..max. */
static bool numero(const char *s, size_t n, uint32_t min, uint32_t max, uint32_t *out)
{
	if (n == 0 || n > 10 || (n > 1 && s[0] == '0'))
		return false;
	uint64_t v = 0;
	for (size_t i = 0; i < n; i++) {
		if (!cifra((uint8_t)s[i]))
			return false;
		v = v * 10 + (uint64_t)(s[i] - '0');
	}
	if (v < min || v > max)
		return false;
	*out = (uint32_t)v;
	return true;
}

/* 64 cifre esadecimali minuscole -> 32 byte */
static bool hex64(const char *s, size_t n, uint8_t out[DW_SHA256_SIZE])
{
	if (n != 2 * DW_SHA256_SIZE)
		return false;
	for (size_t i = 0; i < n; i++) {
		uint8_t c = (uint8_t)s[i], v;
		if (cifra(c))
			v = (uint8_t)(c - '0');
		else if (c >= 'a' && c <= 'f')
			v = (uint8_t)(c - 'a' + 10);
		else
			return false;
		if (i & 1)
			out[i / 2] |= v;
		else
			out[i / 2] = (uint8_t)(v << 4);
	}
	return true;
}

static void hex_scrivi(const uint8_t *b, size_t n, char *out)
{
	static const char H[] = "0123456789abcdef";
	for (size_t i = 0; i < n; i++) {
		out[2 * i] = H[b[i] >> 4];
		out[2 * i + 1] = H[b[i] & 15];
	}
	out[2 * n] = '\0';
}

/* "maggiore.minore", ognuno 0..99 senza zeri iniziali (come DW_VERSIONE in vita/CMakeLists.txt) */
static bool versione_ok(const char *s, size_t n, char out[6])
{
	const char *p = memchr(s, '.', n);
	uint32_t x, y;
	if (!p || n > 5)
		return false;
	size_t a = (size_t)(p - s);
	if (!numero(s, a, 0, 99, &x) || !numero(p + 1, n - a - 1, 0, 99, &y))
		return false;
	memcpy(out, s, n);
	out[n] = '\0';
	return true;
}

/* AAAA-MM-GG, data valida del calendario gregoriano (anno da 0001) */
static bool data_ok(const char *s, size_t n)
{
	static const uint8_t GG[12] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
	if (n != 10 || s[4] != '-' || s[7] != '-')
		return false;
	for (size_t i = 0; i < 10; i++)
		if (i != 4 && i != 7 && !cifra((uint8_t)s[i]))
			return false;
	unsigned y = (unsigned)((s[0] - '0') * 1000 + (s[1] - '0') * 100 + (s[2] - '0') * 10 + (s[3] - '0'));
	unsigned mo = (unsigned)((s[5] - '0') * 10 + (s[6] - '0'));
	unsigned d = (unsigned)((s[8] - '0') * 10 + (s[9] - '0'));
	if (y < 1 || mo < 1 || mo > 12 || d < 1)
		return false;
	unsigned max = GG[mo - 1];
	if (mo == 2 && ((y % 4 == 0 && y % 100 != 0) || y % 400 == 0))
		max = 29;
	return d <= max;
}

/* tag: [A-Za-z0-9._-]{1,32}, primo carattere lettera o cifra, niente ".." */
static bool tag_ok(const char *s, size_t n)
{
	if (n < 1 || n > DW_OTA_TAG_MAX || (!lettera((uint8_t)s[0]) && !cifra((uint8_t)s[0])))
		return false;
	for (size_t i = 0; i < n; i++) {
		if (!car_nome((uint8_t)s[i]))
			return false;
		if (i > 0 && s[i] == '.' && s[i - 1] == '.')
			return false;
	}
	return true;
}

/* Valore di nota_it/nota_en: UTF-8 valido (niente forme lunghe, surrogati, oltre U+10FFFF), senza
 * caratteri di controllo C0, DEL e C1, senza BOM (U+FEFF). */
static bool nota_utf8_ok(const uint8_t *s, size_t n)
{
	size_t i = 0;
	while (i < n) {
		uint8_t c = s[i];
		if (c < 0x80) {
			if (c < 0x20 || c == 0x7f)
				return false;
			i++;
			continue;
		}
		size_t l;
		uint32_t cp;
		if (c >= 0xc2 && c <= 0xdf) {
			l = 2;
			cp = c & 0x1fu;
		} else if (c >= 0xe0 && c <= 0xef) {
			l = 3;
			cp = c & 0x0fu;
		} else if (c >= 0xf0 && c <= 0xf4) {
			l = 4;
			cp = c & 0x07u;
		} else {
			return false; /* continuazione isolata, forma lunga a 2 byte (C0, C1), F5 e oltre */
		}
		if (n - i < l)
			return false;
		for (size_t k = 1; k < l; k++) {
			if ((s[i + k] & 0xc0) != 0x80)
				return false;
			cp = (cp << 6) | (s[i + k] & 0x3fu);
		}
		if ((l == 3 && cp < 0x800) || (l == 4 && (cp < 0x10000 || cp > 0x10ffff)))
			return false;
		if ((cp >= 0xd800 && cp <= 0xdfff) || (cp >= 0x80 && cp <= 0x9f) || cp == 0xfeff)
			return false;
		i += l;
	}
	return true;
}

/* ---------- nomi ---------- */

const char *dw_ota_app_nome(dw_ota_app app)
{
	switch (app) {
	case DW_OTA_APP_DREAMWARE: return "dreamware";
	case DW_OTA_APP_AGGIORNA: return "aggiorna";
	}
	return "?";
}

const char *dw_ota_app_titleid(dw_ota_app app)
{
	switch (app) {
	case DW_OTA_APP_DREAMWARE: return "DRMW00001";
	case DW_OTA_APP_AGGIORNA: return "DRMW00002";
	}
	return "?";
}

const char *dw_ota_canale_nome(dw_ota_canale c)
{
	switch (c) {
	case DW_OTA_CANALE_STABILE: return "stabile";
	case DW_OTA_CANALE_PROVA: return "prova";
	}
	return "?";
}

const char *dw_ota_ruolo_nome(dw_ota_ruolo r)
{
	switch (r) {
	case DW_OTA_RUOLO_PRINCIPALE: return "principale";
	case DW_OTA_RUOLO_RISERVA: return "riserva";
	case DW_OTA_RUOLO_PROVA: return "prova";
	}
	return "?";
}

const char *dw_ota_esito_nome(dw_ota_esito e)
{
	switch (e) {
	case DW_OTA_OK: return "ok";
	case DW_OTA_RIFIUTO_DIMENSIONI: return "dimensioni";
	case DW_OTA_RIFIUTO_FIRMA: return "firma";
	case DW_OTA_RIFIUTO_FORMATO: return "formato";
	case DW_OTA_RIFIUTO_CHIAVE: return "chiave";
	case DW_OTA_RIFIUTO_CANALE: return "canale";
	case DW_OTA_RIFIUTO_REVOCA: return "revoca";
	case DW_OTA_RIFIUTO_SERIE: return "serie";
	case DW_OTA_RIFIUTO_COMPATIBILE: return "compatibilita";
	case DW_OTA_ERRORE: return "errore";
	}
	return "?";
}

/* ---------- elenco chiuso dei nomi ---------- */

static const char *const RADICE_DREAMWARE[] = {"eboot.bin", "dwps.skprx", "dwboot.suprx", "versione.txt"};
static const char *const RADICE_AGGIORNA[] = {"eboot.bin", "versione.txt"};
/* file che ogni manifesto deve avere, per app */
static const char *const OBBLIGATORI_DREAMWARE[] = {"eboot.bin", "dwps.skprx", "dwboot.suprx", "versione.txt"};
static const char *const OBBLIGATORI_AGGIORNA[] = {"eboot.bin", "versione.txt"};
/* il programma di prova delle prove OTA: solo nel canale prova */
static const char OTAPROVA[] = "otaprova.self";
static const char *const SOTTOCARTELLE[] = {"certs/", "fonts/", "licenses/"};

static bool finisce_ci(const char *s, size_t n, const char *suf)
{
	size_t l = strlen(suf);
	if (n < l)
		return false;
	for (size_t i = 0; i < l; i++)
		if (minuscola((uint8_t)s[n - l + i]) != (uint8_t)suf[i])
			return false;
	return true;
}

/* nome dopo certs/, fonts/, licenses/ */
static bool sottonome_ok(const char *s)
{
	size_t n = strlen(s);
	if (n < 1 || n > DW_OTA_SOTTONOME_MAX || (!lettera((uint8_t)s[0]) && !cifra((uint8_t)s[0])))
		return false;
	for (size_t i = 0; i < n; i++) {
		if (!car_nome((uint8_t)s[i]))
			return false; /* compresi '/', '\\', ':' e gli spazi */
		if (i > 0 && s[i] == '.' && s[i - 1] == '.')
			return false;
	}
	if (s[n - 1] == '.')
		return false;
	return !finisce_ci(s, n, ".new") && !finisce_ci(s, n, ".old") && !finisce_ci(s, n, ".tmp");
}

bool dw_ota_nome_ammesso(dw_ota_app app, dw_ota_canale canale, const char *nome)
{
	if (!nome)
		return false;
	if (app == DW_OTA_APP_DREAMWARE) {
		for (size_t i = 0; i < DW_ARRAY_LEN(RADICE_DREAMWARE); i++)
			if (strcmp(nome, RADICE_DREAMWARE[i]) == 0)
				return true;
		if (canale == DW_OTA_CANALE_PROVA && strcmp(nome, OTAPROVA) == 0)
			return true;
	} else if (app == DW_OTA_APP_AGGIORNA) {
		for (size_t i = 0; i < DW_ARRAY_LEN(RADICE_AGGIORNA); i++)
			if (strcmp(nome, RADICE_AGGIORNA[i]) == 0)
				return true;
	} else {
		return false;
	}
	for (size_t i = 0; i < DW_ARRAY_LEN(SOTTOCARTELLE); i++) {
		size_t l = strlen(SOTTOCARTELLE[i]);
		if (strncmp(nome, SOTTOCARTELLE[i], l) == 0)
			return sottonome_ok(nome + l);
	}
	return false;
}

bool dw_ota_nome_asset(dw_ota_app app, dw_ota_canale canale, const char *nome, char *out, size_t cap)
{
	if (!out || cap == 0)
		return false;
	out[0] = '\0';
	if (!dw_ota_nome_ammesso(app, canale, nome))
		return false;
	const char *a = dw_ota_app_nome(app);
	size_t la = strlen(a), ln = strlen(nome);
	if (la + 1 + ln + 1 > cap)
		return false;
	memcpy(out, a, la);
	out[la] = '-';
	for (size_t i = 0; i < ln; i++)
		out[la + 1 + i] = nome[i] == '/' ? '.' : nome[i];
	out[la + 1 + ln] = '\0';
	return true;
}

bool dw_ota_data_ok(const char *s)
{
	return s && data_ok(s, strlen(s));
}

bool dw_ota_tag_ok(const char *s)
{
	return s && tag_ok(s, strlen(s));
}

const dw_ota_file *dw_ota_manifesto_file(const dw_ota_manifesto *m, dw_ota_app app, const char *nome)
{
	if (!m || !nome)
		return NULL;
	for (size_t i = 0; i < m->n_file; i++)
		if (m->file[i].app == app && strcmp(m->file[i].nome, nome) == 0)
			return &m->file[i];
	return NULL;
}

/* ---------- analisi del manifesto ---------- */

enum {
	K_FORMATO,
	K_PRODOTTO,
	K_CANALE,
	K_SERIE,
	K_VERSIONE,
	K_FORMATO_DATI,
	K_DATA,
	K_TAG,
	K_DA_SERIE_MINIMA,
	K_FIRMWARE,
	K_MODELLI,
	K_CHIAVE,
	K_SINGOLE_N
};
static const char *const SINGOLE[K_SINGOLE_N] = {"formato", "prodotto", "canale", "serie", "versione", "formato_dati",
                                                 "data", "tag", "da_serie_minima", "firmware", "modelli", "chiave"};

/* Prossimo elemento di un elenco separato da virgole: [*e, *el). false alla fine. Un elemento vuoto
 * (",," o virgola ai bordi) esce con lunghezza 0: chi chiama lo rifiuta. */
static bool elemento(const char *v, size_t n, size_t *pos, const char **e, size_t *el)
{
	if (*pos > n)
		return false;
	const char *p = v + *pos;
	const char *q = memchr(p, ',', n - *pos);
	size_t l = q ? (size_t)(q - p) : n - *pos;
	*e = p;
	*el = l;
	*pos += l + 1; /* oltre la virgola; dopo l'ultimo elemento *pos = n + 1 */
	return true;
}

/* firmware=: X.YY separati da virgole, senza ripetizioni, con 3.65 */
static bool firmware_ok(const char *v, size_t n, dw_ota_manifesto *m, char *motivo, size_t cap, unsigned riga)
{
	size_t pos = 0;
	const char *p;
	size_t l;
	bool c365 = false;
	m->n_firmware = 0;
	while (elemento(v, n, &pos, &p, &l)) {
		if (l != 4 || !cifra((uint8_t)p[0]) || p[1] != '.' || !cifra((uint8_t)p[2]) || !cifra((uint8_t)p[3])) {
			motivo_set(motivo, cap, "riga %u: firmware \"%.*s\" non nella forma X.YY", riga, (int)(l > 16 ? 16 : l),
			           p);
			return false;
		}
		uint16_t f = (uint16_t)((p[0] - '0') * 100 + (p[2] - '0') * 10 + (p[3] - '0'));
		for (size_t k = 0; k < m->n_firmware; k++) {
			if (m->firmware[k] == f) {
				motivo_set(motivo, cap, "riga %u: firmware %.4s ripetuto", riga, p);
				return false;
			}
		}
		if (m->n_firmware >= DW_OTA_FIRMWARE_MAX) {
			motivo_set(motivo, cap, "riga %u: troppi firmware", riga);
			return false;
		}
		m->firmware[m->n_firmware++] = f;
		c365 = c365 || f == DW_OTA_FIRMWARE_RICHIESTO;
	}
	if (!c365) {
		motivo_set(motivo, cap, "riga %u: firmware senza 3.65", riga);
		return false;
	}
	return true;
}

/* modelli=: sottoinsieme non vuoto di fat,slim senza ripetizioni */
static bool modelli_ok(const char *v, size_t n, dw_ota_manifesto *m, char *motivo, size_t cap, unsigned riga)
{
	size_t pos = 0;
	const char *p;
	size_t l;
	m->modelli = 0;
	while (elemento(v, n, &pos, &p, &l)) {
		unsigned b;
		if (uguale(p, l, "fat"))
			b = DW_OTA_MODELLO_FAT;
		else if (uguale(p, l, "slim"))
			b = DW_OTA_MODELLO_SLIM;
		else {
			motivo_set(motivo, cap, "riga %u: modello \"%.*s\" non ammesso (fat, slim)", riga,
			           (int)(l > 16 ? 16 : l), p);
			return false;
		}
		if (m->modelli & b) {
			motivo_set(motivo, cap, "riga %u: modello ripetuto", riga);
			return false;
		}
		m->modelli |= b;
	}
	return true;
}

/* ritirate=: da 0 a 64 serie separate da virgole (vuoto ammesso) */
static bool ritirate_ok(const char *v, size_t n, dw_ota_manifesto *m, char *motivo, size_t cap, unsigned riga)
{
	size_t pos = 0;
	const char *p;
	size_t l;
	m->n_ritirate = 0;
	if (n == 0)
		return true;
	while (elemento(v, n, &pos, &p, &l)) {
		uint32_t s;
		if (!numero(p, l, 1, DW_OTA_SERIE_MAX, &s)) {
			motivo_set(motivo, cap, "riga %u: serie ritirata \"%.*s\" non valida", riga, (int)(l > 16 ? 16 : l), p);
			return false;
		}
		if (m->n_ritirate >= DW_OTA_RITIRATE_MAX) {
			motivo_set(motivo, cap, "riga %u: più di %u serie ritirate", riga, DW_OTA_RITIRATE_MAX);
			return false;
		}
		m->ritirate[m->n_ritirate++] = s;
	}
	return true;
}

/* file=<app> <nome> <byte> <sha256>, separatori un solo spazio. Il nome si controlla alla fine
 * (serve il canale, che può venire dopo). */
static bool file_riga(const char *v, size_t n, dw_ota_manifesto *m, char *motivo, size_t cap, unsigned riga)
{
	const char *campo[4] = {NULL, NULL, NULL, NULL};
	size_t lung[4] = {0, 0, 0, 0};
	size_t k = 0, pos = 0;
	bool forma = true;
	while (pos <= n) {
		const char *p = v + pos;
		const char *q = memchr(p, ' ', n - pos);
		size_t l = q ? (size_t)(q - p) : n - pos;
		if (k == 4 || l == 0) {
			forma = false; /* un campo in più, o vuoto (due spazi di fila) */
			break;
		}
		campo[k] = p;
		lung[k] = l;
		k++;
		pos += l + 1;
	}
	if (!forma || k != 4) {
		motivo_set(motivo, cap, "riga %u: file= vuole \"app nome byte sha256\" separati da un solo spazio", riga);
		return false;
	}
	if (m->n_file >= DW_OTA_FILE_MAX) {
		motivo_set(motivo, cap, "riga %u: più di %u righe file=", riga, DW_OTA_FILE_MAX);
		return false;
	}
	dw_ota_file *f = &m->file[m->n_file];
	if (uguale(campo[0], lung[0], "dreamware"))
		f->app = DW_OTA_APP_DREAMWARE;
	else if (uguale(campo[0], lung[0], "aggiorna"))
		f->app = DW_OTA_APP_AGGIORNA;
	else {
		motivo_set(motivo, cap, "riga %u: app \"%.*s\" non ammessa (dreamware, aggiorna)", riga,
		           (int)(lung[0] > 16 ? 16 : lung[0]), campo[0]);
		return false;
	}
	if (lung[1] >= DW_OTA_NOME_MAX) {
		motivo_set(motivo, cap, "riga %u: nome fuori dall'elenco chiuso (troppo lungo)", riga);
		return false;
	}
	memcpy(f->nome, campo[1], lung[1]);
	f->nome[lung[1]] = '\0';
	if (!numero(campo[2], lung[2], 1, DW_OTA_FILE_BYTE_MAX, &f->byte)) {
		motivo_set(motivo, cap, "riga %u: dimensione \"%.*s\" non valida (da 1 a %u byte)", riga,
		           (int)(lung[2] > 16 ? 16 : lung[2]), campo[2], DW_OTA_FILE_BYTE_MAX);
		return false;
	}
	if (!hex64(campo[3], lung[3], f->sha256)) {
		motivo_set(motivo, cap, "riga %u: impronta non di 64 cifre esadecimali minuscole", riga);
		return false;
	}
	m->byte_totali += f->byte;
	m->n_file++;
	return true;
}

bool dw_ota_manifesto_analizza(const uint8_t *buf, size_t len, bool sconosciute_rifiuto, dw_ota_manifesto *m,
                               char *motivo, size_t cap)
{
	if (motivo && cap)
		motivo[0] = '\0';
	if (!m || (!buf && len)) {
		motivo_set(motivo, cap, "parametri non validi");
		return false;
	}
	memset(m, 0, sizeof(*m));
	if (len < 1 || len > DW_OTA_MANIFESTO_MAX) {
		motivo_set(motivo, cap, "manifesto di %u byte (da 1 a %u)", (unsigned)len, DW_OTA_MANIFESTO_MAX);
		return false;
	}
	/* prima i difetti di tutto il file, con un messaggio chiaro */
	if (len >= 3 && buf[0] == 0xef && buf[1] == 0xbb && buf[2] == 0xbf) {
		motivo_set(motivo, cap, "BOM iniziale non ammesso");
		return false;
	}
	if (memchr(buf, '\r', len)) {
		motivo_set(motivo, cap, "a capo CR (Windows) non ammesso: solo LF");
		return false;
	}
	if (memchr(buf, '\0', len)) {
		motivo_set(motivo, cap, "byte NUL non ammesso");
		return false;
	}
	if (memchr(buf, '\t', len)) {
		motivo_set(motivo, cap, "TAB non ammesso");
		return false;
	}
	if (buf[len - 1] != '\n') {
		motivo_set(motivo, cap, "l'ultimo byte deve essere un a capo LF");
		return false;
	}

	bool vista[K_SINGOLE_N] = {false};
	bool vista_ritirate = false;
	uint16_t riga_file[DW_OTA_FILE_MAX];
	const uint8_t *p = buf, *fine = buf + len;
	unsigned riga = 0;
	while (p < fine) {
		const uint8_t *e = memchr(p, '\n', (size_t)(fine - p)); /* c'è sempre: l'ultimo byte è LF */
		size_t n = (size_t)(e - p);
		riga++;
		if (n == 0) {
			motivo_set(motivo, cap, "riga %u: riga vuota", riga);
			return false;
		}
		if (n > DW_OTA_RIGA_MAX) {
			motivo_set(motivo, cap, "riga %u: più di %u byte", riga, DW_OTA_RIGA_MAX);
			return false;
		}
		size_t kl = 0;
		while (kl < n && kl <= DW_OTA_CHIAVE_NOME_MAX && car_chiave(p[kl]))
			kl++;
		if (kl == 0 || kl > DW_OTA_CHIAVE_NOME_MAX || kl >= n || p[kl] != '=') {
			motivo_set(motivo, cap, "riga %u: non è chiave=valore (nome di [a-z_], da 1 a %u caratteri, poi '=')",
			           riga, DW_OTA_CHIAVE_NOME_MAX);
			return false;
		}
		const char *k = (const char *)p;
		const char *v = (const char *)p + kl + 1;
		size_t vl = n - kl - 1;
		bool nota_it = uguale(k, kl, "nota_it"), nota_en = uguale(k, kl, "nota_en");
		if (nota_it || nota_en) {
			if (!nota_utf8_ok((const uint8_t *)v, vl)) {
				motivo_set(motivo, cap, "riga %u: nota non in UTF-8 valido o con caratteri di controllo", riga);
				return false;
			}
		} else {
			for (size_t i = 0; i < vl; i++) {
				uint8_t c = (uint8_t)v[i];
				if (c < 0x20 || c > 0x7e) {
					motivo_set(motivo, cap, "riga %u: byte 0x%02x non ammesso (solo ASCII da 0x20 a 0x7E)", riga, c);
					return false;
				}
			}
		}
		if (vl > 0 && (v[0] == ' ' || v[vl - 1] == ' ')) {
			motivo_set(motivo, cap, "riga %u: spazi ai bordi del valore", riga);
			return false;
		}
		if (riga == 1 && !(n == 9 && memcmp(p, "formato=1", 9) == 0)) {
			motivo_set(motivo, cap, "riga 1: deve essere esattamente \"formato=1\"");
			return false;
		}

		/* chiavi singole */
		int s = -1;
		for (int i = 0; i < K_SINGOLE_N; i++)
			if (uguale(k, kl, SINGOLE[i]))
				s = i;
		if (s >= 0) {
			if (vista[s]) {
				motivo_set(motivo, cap, "riga %u: %s= ripetuta", riga, SINGOLE[s]);
				return false;
			}
			vista[s] = true;
			bool ok = true;
			const char *atteso = "";
			switch (s) {
			case K_FORMATO:
				ok = uguale(v, vl, "1");
				atteso = "1";
				break;
			case K_PRODOTTO:
				ok = uguale(v, vl, "dreamware");
				atteso = "dreamware";
				break;
			case K_CANALE:
				if (uguale(v, vl, "stabile"))
					m->canale = DW_OTA_CANALE_STABILE;
				else if (uguale(v, vl, "prova"))
					m->canale = DW_OTA_CANALE_PROVA;
				else
					ok = false;
				atteso = "stabile o prova";
				break;
			case K_SERIE:
				ok = numero(v, vl, 1, DW_OTA_SERIE_MAX, &m->serie);
				atteso = "da 1 a 999999999, senza zeri iniziali";
				break;
			case K_VERSIONE:
				ok = versione_ok(v, vl, m->versione);
				atteso = "maggiore.minore, ognuno da 0 a 99";
				break;
			case K_FORMATO_DATI:
				ok = numero(v, vl, 1, 9999, &m->formato_dati);
				atteso = "da 1 a 9999";
				break;
			case K_DATA:
				ok = data_ok(v, vl);
				if (ok) {
					memcpy(m->data, v, vl);
					m->data[vl] = '\0';
				}
				atteso = "AAAA-MM-GG valida";
				break;
			case K_TAG:
				ok = tag_ok(v, vl);
				if (ok) {
					memcpy(m->tag, v, vl);
					m->tag[vl] = '\0';
				}
				atteso = "[A-Za-z0-9._-], da 1 a 32, primo lettera o cifra, niente ..";
				break;
			case K_DA_SERIE_MINIMA:
				ok = numero(v, vl, 1, DW_OTA_SERIE_MAX, &m->da_serie_minima);
				atteso = "da 1 alla serie";
				break;
			case K_FIRMWARE:
				if (!firmware_ok(v, vl, m, motivo, cap, riga))
					return false;
				break;
			case K_MODELLI:
				if (!modelli_ok(v, vl, m, motivo, cap, riga))
					return false;
				break;
			case K_CHIAVE:
				ok = hex64(v, vl, m->chiave);
				atteso = "64 cifre esadecimali minuscole";
				break;
			}
			if (!ok) {
				motivo_set(motivo, cap, "riga %u: %s= \"%.*s\" non valido (%s)", riga, SINGOLE[s],
				           (int)(vl > 40 ? 40 : vl), v, atteso);
				return false;
			}
			p = e + 1;
			continue;
		}

		/* chiavi ripetibili */
		if (uguale(k, kl, "file")) {
			size_t prima = m->n_file;
			if (!file_riga(v, vl, m, motivo, cap, riga))
				return false;
			riga_file[prima] = (uint16_t)riga;
		} else if (nota_it || nota_en) {
			size_t *cnt = nota_it ? &m->n_nota_it : &m->n_nota_en;
			char(*dst)[DW_OTA_NOTA_BYTE_MAX + 1] = nota_it ? m->nota_it : m->nota_en;
			if (*cnt >= DW_OTA_NOTE_MAX) {
				motivo_set(motivo, cap, "riga %u: più di %u righe %.*s=", riga, DW_OTA_NOTE_MAX, (int)kl, k);
				return false;
			}
			if (vl < 1 || vl > DW_OTA_NOTA_BYTE_MAX) {
				motivo_set(motivo, cap, "riga %u: nota vuota o di più di %u byte", riga, DW_OTA_NOTA_BYTE_MAX);
				return false;
			}
			memcpy(dst[*cnt], v, vl);
			dst[*cnt][vl] = '\0';
			(*cnt)++;
		} else if (uguale(k, kl, "revoca")) {
			if (m->n_revoca >= DW_OTA_REVOCA_MAX) {
				motivo_set(motivo, cap, "riga %u: più di %u righe revoca=", riga, DW_OTA_REVOCA_MAX);
				return false;
			}
			if (!hex64(v, vl, m->revoca[m->n_revoca])) {
				motivo_set(motivo, cap, "riga %u: revoca= non di 64 cifre esadecimali minuscole", riga);
				return false;
			}
			m->n_revoca++;
		} else if (uguale(k, kl, "ritirate")) {
			if (vista_ritirate) {
				motivo_set(motivo, cap, "riga %u: ritirate= ripetuta", riga);
				return false;
			}
			vista_ritirate = true;
			m->ha_ritirate = true;
			if (!ritirate_ok(v, vl, m, motivo, cap, riga))
				return false;
		} else {
			/* chiave sconosciuta con un nome valido */
			if (sconosciute_rifiuto) {
				motivo_set(motivo, cap, "riga %u: chiave sconosciuta \"%.*s\"", riga, (int)kl, k);
				return false;
			}
			if (m->sconosciute == 0) {
				memcpy(m->sconosciuta, k, kl);
				m->sconosciuta[kl] = '\0';
			}
			m->sconosciute++;
		}
		/* (valori vuoti: le regole di ogni chiave li rifiutano già, tranne ritirate= e le chiavi
		 * sconosciute, che restano libere per i formati futuri) */
		p = e + 1;
	}

	/* --- controlli su tutto il manifesto --- */
	for (int i = 0; i < K_SINGOLE_N; i++) {
		if (!vista[i]) {
			motivo_set(motivo, cap, "manca la riga %s=", SINGOLE[i]);
			return false;
		}
	}
	if (m->da_serie_minima > m->serie) {
		motivo_set(motivo, cap, "da_serie_minima (%u) oltre la serie (%u)", (unsigned)m->da_serie_minima,
		           (unsigned)m->serie);
		return false;
	}
	if (m->n_file < DW_OTA_FILE_MIN) {
		motivo_set(motivo, cap, "meno di %u righe file=", DW_OTA_FILE_MIN);
		return false;
	}
	if (m->byte_totali > DW_OTA_TOTALE_BYTE_MAX) {
		motivo_set(motivo, cap, "file per %llu byte in tutto (al massimo %u)", (unsigned long long)m->byte_totali,
		           DW_OTA_TOTALE_BYTE_MAX);
		return false;
	}
	size_t per_app[DW_OTA_APP_N] = {0, 0};
	for (size_t i = 0; i < m->n_file; i++) {
		const dw_ota_file *f = &m->file[i];
		if (!dw_ota_nome_ammesso(f->app, m->canale, f->nome)) {
			motivo_set(motivo, cap, "riga %u: nome \"%s\" fuori dall'elenco chiuso di %s (canale %s)",
			           (unsigned)riga_file[i], f->nome, dw_ota_app_nome(f->app), dw_ota_canale_nome(m->canale));
			return false;
		}
		if (++per_app[f->app] > DW_OTA_FILE_MAX_APP) {
			motivo_set(motivo, cap, "più di %u file per %s", DW_OTA_FILE_MAX_APP, dw_ota_app_nome(f->app));
			return false;
		}
		/* lo stesso nome due volte nella stessa app, anche con maiuscole diverse */
		for (size_t j = 0; j < i; j++) {
			const dw_ota_file *g = &m->file[j];
			size_t l = strlen(f->nome), c = 0;
			if (g->app != f->app || strlen(g->nome) != l)
				continue;
			while (c < l && minuscola((uint8_t)f->nome[c]) == minuscola((uint8_t)g->nome[c]))
				c++;
			if (c == l) {
				motivo_set(motivo, cap, "\"%s\" ripetuto in %s (righe %u e %u, maiuscole a parte)", f->nome,
				           dw_ota_app_nome(f->app), (unsigned)riga_file[j], (unsigned)riga_file[i]);
				return false;
			}
		}
	}
	for (int a = 0; a < DW_OTA_APP_N; a++) {
		const char *const *ob = a == DW_OTA_APP_DREAMWARE ? OBBLIGATORI_DREAMWARE : OBBLIGATORI_AGGIORNA;
		size_t nob = a == DW_OTA_APP_DREAMWARE ? DW_ARRAY_LEN(OBBLIGATORI_DREAMWARE) : DW_ARRAY_LEN(OBBLIGATORI_AGGIORNA);
		for (size_t i = 0; i < nob; i++) {
			if (!dw_ota_manifesto_file(m, (dw_ota_app)a, ob[i])) {
				motivo_set(motivo, cap, "manca il file %s di %s", ob[i], dw_ota_app_nome((dw_ota_app)a));
				return false;
			}
		}
	}
	return true;
}

/* ---------- scrittura del manifesto ---------- */

typedef struct {
	char *p;
	size_t cap, n;
	bool ok;
} scrittore;

static void DW_FMT(2, 3) sc_printf(scrittore *w, const char *fmt, ...)
{
	if (!w->ok)
		return;
	va_list ap;
	va_start(ap, fmt);
	int r = vsnprintf(w->p + w->n, w->cap - w->n, fmt, ap);
	va_end(ap);
	if (r < 0 || (size_t)r >= w->cap - w->n) {
		w->ok = false;
		return;
	}
	w->n += (size_t)r;
}

size_t dw_ota_manifesto_scrivi(const dw_ota_manifesto *m, char *out, size_t cap)
{
	if (!m || !out || cap == 0)
		return 0;
	scrittore w = {out, cap, 0, true};
	char hex[2 * DW_SHA256_SIZE + 1];
	out[0] = '\0';
	sc_printf(&w, "formato=1\nprodotto=dreamware\ncanale=%s\nserie=%u\nversione=%s\nformato_dati=%u\n",
	          dw_ota_canale_nome(m->canale), (unsigned)m->serie, m->versione, (unsigned)m->formato_dati);
	sc_printf(&w, "data=%s\ntag=%s\nda_serie_minima=%u\nfirmware=", m->data, m->tag, (unsigned)m->da_serie_minima);
	for (size_t i = 0; i < m->n_firmware; i++)
		sc_printf(&w, "%s%u.%02u", i ? "," : "", (unsigned)(m->firmware[i] / 100), (unsigned)(m->firmware[i] % 100));
	sc_printf(&w, "\nmodelli=");
	bool primo = true;
	if (m->modelli & DW_OTA_MODELLO_FAT) {
		sc_printf(&w, "fat");
		primo = false;
	}
	if (m->modelli & DW_OTA_MODELLO_SLIM)
		sc_printf(&w, "%sslim", primo ? "" : ",");
	hex_scrivi(m->chiave, DW_SHA256_SIZE, hex);
	sc_printf(&w, "\nchiave=%s\n", hex);
	for (size_t i = 0; i < m->n_file; i++) {
		hex_scrivi(m->file[i].sha256, DW_SHA256_SIZE, hex);
		sc_printf(&w, "file=%s %s %u %s\n", dw_ota_app_nome(m->file[i].app), m->file[i].nome,
		          (unsigned)m->file[i].byte, hex);
	}
	for (size_t i = 0; i < m->n_nota_it; i++)
		sc_printf(&w, "nota_it=%s\n", m->nota_it[i]);
	for (size_t i = 0; i < m->n_nota_en; i++)
		sc_printf(&w, "nota_en=%s\n", m->nota_en[i]);
	if (m->ha_ritirate) {
		sc_printf(&w, "ritirate=");
		for (size_t i = 0; i < m->n_ritirate; i++)
			sc_printf(&w, "%s%u", i ? "," : "", (unsigned)m->ritirate[i]);
		sc_printf(&w, "\n");
	}
	for (size_t i = 0; i < m->n_revoca; i++) {
		hex_scrivi(m->revoca[i], DW_SHA256_SIZE, hex);
		sc_printf(&w, "revoca=%s\n", hex);
	}
	if (!w.ok) {
		out[0] = '\0';
		return 0;
	}
	return w.n;
}

/* ---------- stato salvato ---------- */

static bool impronta_in(const uint8_t (*elenco)[DW_SHA256_SIZE], size_t n, const uint8_t imp[DW_SHA256_SIZE])
{
	for (size_t i = 0; i < n; i++)
		if (memcmp(elenco[i], imp, DW_SHA256_SIZE) == 0)
			return true;
	return false;
}

void dw_ota_stato_iniziale(dw_ota_stato *s, uint32_t serie_installata)
{
	if (!s)
		return;
	memset(s, 0, sizeof(*s));
	for (int c = 0; c < DW_OTA_CANALI; c++)
		s->vista[c] = serie_installata;
}

/* la serie vista vale fra l'installata e installata+1000 (proposta 5.5: si può sempre pubblicare) */
static uint32_t vista_nei_limiti(uint32_t v, uint32_t installata)
{
	uint64_t tetto = (uint64_t)installata + DW_OTA_SALTO_MAX;
	if (v < installata)
		return installata;
	if ((uint64_t)v > tetto)
		return (uint32_t)tetto;
	return v;
}

/* Prossima riga di un testo tollerante: [*r, *rl), a capo LF o CRLF, l'ultima anche senza a capo. */
static bool riga_dopo(const char *t, size_t len, size_t *pos, const char **r, size_t *rl)
{
	if (*pos >= len)
		return false;
	const char *p = t + *pos;
	const char *e = memchr(p, '\n', len - *pos);
	size_t n = e ? (size_t)(e - p) : len - *pos;
	*pos += n + (e ? 1 : 0);
	if (n > 0 && p[n - 1] == '\r')
		n--;
	*r = p;
	*rl = n;
	return true;
}

unsigned dw_ota_serie_vista_leggi(dw_ota_stato *s, const char *testo, size_t len, uint32_t serie_installata)
{
	unsigned ignorate = 0;
	if (!s)
		return 0;
	if (testo) {
		size_t pos = 0;
		const char *r;
		size_t rl;
		while (riga_dopo(testo, len, &pos, &r, &rl)) {
			uint32_t v;
			int c = -1;
			size_t kl = 0;
			if (rl > 8 && memcmp(r, "stabile=", 8) == 0) {
				c = DW_OTA_CANALE_STABILE;
				kl = 8;
			} else if (rl > 6 && memcmp(r, "prova=", 6) == 0) {
				c = DW_OTA_CANALE_PROVA;
				kl = 6;
			}
			if (c < 0 || !numero(r + kl, rl - kl, 1, DW_OTA_SERIE_MAX, &v)) {
				ignorate++;
				continue;
			}
			if (v > s->vista[c])
				s->vista[c] = v;
		}
	}
	for (int c = 0; c < DW_OTA_CANALI; c++)
		s->vista[c] = vista_nei_limiti(s->vista[c], serie_installata);
	return ignorate;
}

unsigned dw_ota_revocate_leggi(dw_ota_stato *s, const char *testo, size_t len)
{
	unsigned ignorate = 0;
	if (!s || !testo)
		return 0;
	size_t pos = 0;
	const char *r;
	size_t rl;
	while (riga_dopo(testo, len, &pos, &r, &rl)) {
		uint8_t imp[DW_SHA256_SIZE];
		if (rl < 7 || memcmp(r, "revoca=", 7) != 0 || !hex64(r + 7, rl - 7, imp)) {
			ignorate++;
			continue;
		}
		if (impronta_in((const uint8_t (*)[DW_SHA256_SIZE])s->revocate, s->n_revocate, imp))
			continue;
		if (s->n_revocate >= DW_OTA_REVOCATE_MAX) {
			ignorate++;
			continue;
		}
		memcpy(s->revocate[s->n_revocate++], imp, DW_SHA256_SIZE);
	}
	return ignorate;
}

bool dw_ota_revocata(const dw_ota_stato *s, const uint8_t impronta[DW_SHA256_SIZE])
{
	if (!impronta)
		return false;
	if (dw_ota_revocata_compilata(impronta))
		return true;
	return s && impronta_in((const uint8_t (*)[DW_SHA256_SIZE])s->revocate, s->n_revocate, impronta);
}

/* quante revoche avrebbe revocate.txt dopo l'unione con quelle del manifesto */
static size_t revoche_unite(const dw_ota_stato *s, const dw_ota_manifesto *m)
{
	size_t n = s->n_revocate;
	for (size_t i = 0; i < m->n_revoca; i++) {
		if (impronta_in((const uint8_t (*)[DW_SHA256_SIZE])s->revocate, s->n_revocate, m->revoca[i]))
			continue;
		if (impronta_in((const uint8_t (*)[DW_SHA256_SIZE])m->revoca, i, m->revoca[i]))
			continue; /* doppione nello stesso manifesto */
		n++;
	}
	return n;
}

bool dw_ota_stato_dopo(const dw_ota_stato *s, const dw_ota_manifesto *m, dw_ota_stato *nuovo,
                       bool *revocate_cresciute, bool *serie_cresciuta)
{
	bool rc = false, sc = false;
	if (revocate_cresciute)
		*revocate_cresciute = false;
	if (serie_cresciuta)
		*serie_cresciuta = false;
	if (!s || !m || !nuovo || (unsigned)m->canale >= DW_OTA_CANALI)
		return false;
	if (revoche_unite(s, m) > DW_OTA_REVOCATE_MAX)
		return false;
	if (nuovo != s)
		memcpy(nuovo, s, sizeof(*nuovo));
	for (size_t i = 0; i < m->n_revoca; i++) {
		if (impronta_in((const uint8_t (*)[DW_SHA256_SIZE])nuovo->revocate, nuovo->n_revocate, m->revoca[i]))
			continue;
		memcpy(nuovo->revocate[nuovo->n_revocate++], m->revoca[i], DW_SHA256_SIZE);
		rc = true;
	}
	if (m->serie > nuovo->vista[m->canale]) {
		nuovo->vista[m->canale] = m->serie;
		sc = true;
	}
	if (revocate_cresciute)
		*revocate_cresciute = rc;
	if (serie_cresciuta)
		*serie_cresciuta = sc;
	return true;
}

size_t dw_ota_serie_vista_testo(const dw_ota_stato *s, char *out, size_t cap)
{
	if (!s || !out || cap == 0)
		return 0;
	int r = snprintf(out, cap, "stabile=%u\nprova=%u\n", (unsigned)s->vista[DW_OTA_CANALE_STABILE],
	                 (unsigned)s->vista[DW_OTA_CANALE_PROVA]);
	if (r < 0 || (size_t)r >= cap) {
		out[0] = '\0';
		return 0;
	}
	return (size_t)r;
}

size_t dw_ota_revocate_testo(const dw_ota_stato *s, char *out, size_t cap)
{
	if (!s || !out || cap == 0)
		return 0;
	scrittore w = {out, cap, 0, true};
	char hex[2 * DW_SHA256_SIZE + 1];
	out[0] = '\0';
	for (size_t i = 0; i < s->n_revocate && i < DW_OTA_REVOCATE_MAX; i++) {
		hex_scrivi(s->revocate[i], DW_SHA256_SIZE, hex);
		sc_printf(&w, "revoca=%s\n", hex);
	}
	if (!w.ok) {
		out[0] = '\0';
		return 0;
	}
	return w.n;
}

/* ---------- verifica completa ---------- */

static dw_ota_esito DW_FMT(3, 4) esci(dw_ota_verifica_out *out, dw_ota_esito e, const char *fmt, ...)
{
	out->esito = e;
	va_list ap;
	va_start(ap, fmt);
	vsnprintf(out->motivo, sizeof(out->motivo), fmt, ap);
	va_end(ap);
	return e;
}

dw_ota_esito dw_ota_verifica(const uint8_t *manifesto, size_t len, const uint8_t *firma, size_t firma_len,
                             const dw_ota_verifica_in *in, dw_ota_manifesto *m, dw_ota_verifica_out *out)
{
	if (!out)
		return DW_OTA_ERRORE;
	memset(out, 0, sizeof(*out));
	out->chiave = -1;
	if (!in || !m || (!manifesto && len) || (!firma && firma_len) || (in->n_chiavi && !in->chiavi) ||
	    in->n_chiavi > DW_OTA_CHIAVI_MAX)
		return esci(out, DW_OTA_ERRORE, "parametri non validi");
	/* chiavi fidate tutte diverse: una stessa chiave con due ruoli (per esempio la chiave di prova anche
	 * come principale) aggirerebbe il controllo f) */
	for (size_t i = 0; i < in->n_chiavi; i++)
		for (size_t j = i + 1; j < in->n_chiavi; j++)
			if (memcmp(in->chiavi[i].impronta, in->chiavi[j].impronta, DW_SHA256_SIZE) == 0)
				return esci(out, DW_OTA_ERRORE, "chiavi fidate ripetute (%s e %s sono la stessa chiave)",
				            dw_ota_ruolo_nome(in->chiavi[i].ruolo), dw_ota_ruolo_nome(in->chiavi[j].ruolo));
	memset(m, 0, sizeof(*m));
	dw_ota_stato iniziale;
	const dw_ota_stato *st = in->stato;
	if (!st) {
		dw_ota_stato_iniziale(&iniziale, in->serie_installata);
		st = &iniziale;
	}

	/* a) dimensioni */
	if (len < 1 || len > DW_OTA_MANIFESTO_MAX)
		return esci(out, DW_OTA_RIFIUTO_DIMENSIONI, "manifesto di %u byte (da 1 a %u)", (unsigned)len,
		            DW_OTA_MANIFESTO_MAX);
	if (firma_len < DW_OTA_FIRMA_MIN || firma_len > DW_OTA_FIRMA_MAX)
		return esci(out, DW_OTA_RIFIUTO_DIMENSIONI, "firma di %u byte (da %u a %u)", (unsigned)firma_len,
		            DW_OTA_FIRMA_MIN, DW_OTA_FIRMA_MAX);

	/* b) SHA-256 dei byte grezzi */
	if (dw_sha256(manifesto, len, out->sha256) != DW_OK)
		return esci(out, DW_OTA_ERRORE, "SHA-256 del manifesto non riuscito");

	/* c) firma: ogni chiave fidata non revocata */
	int usata = -1;
	for (size_t i = 0; i < in->n_chiavi && usata < 0; i++) {
		const dw_ota_chiave *c = &in->chiavi[i];
		if (dw_ota_revocata(st, c->impronta))
			continue;
		out->firme_provate++;
		if (dw_ecdsa_p256_verify(c->der, c->der_len, out->sha256, firma, firma_len) == DW_OK)
			usata = (int)i;
	}
	if (usata < 0) {
		/* solo per il motivo: era firmato con una chiave fidata ma revocata? (non accetta niente) */
		for (size_t i = 0; i < in->n_chiavi; i++) {
			const dw_ota_chiave *c = &in->chiavi[i];
			if (!dw_ota_revocata(st, c->impronta))
				continue;
			out->firme_provate++;
			if (dw_ecdsa_p256_verify(c->der, c->der_len, out->sha256, firma, firma_len) == DW_OK)
				return esci(out, DW_OTA_RIFIUTO_REVOCA, "firmato con la chiave %s, che è revocata",
				            dw_ota_ruolo_nome(c->ruolo));
		}
		if (in->n_chiavi == 0)
			return esci(out, DW_OTA_RIFIUTO_FIRMA, "nessuna chiave fidata in questa build");
		return esci(out, DW_OTA_RIFIUTO_FIRMA, "firma non valida per le chiavi fidate di questa build (%u provate)",
		            out->firme_provate);
	}
	const dw_ota_chiave *ch = &in->chiavi[usata];
	out->chiave = usata;
	memcpy(out->impronta, ch->impronta, DW_SHA256_SIZE);

	/* d) solo ora l'analisi, dello stesso buffer */
	char mot[sizeof(out->motivo)];
	if (!dw_ota_manifesto_analizza(manifesto, len, in->sconosciute_rifiuto, m, mot, sizeof(mot)))
		return esci(out, DW_OTA_RIFIUTO_FORMATO, "%s", mot);

	/* e) chiave= è la chiave che ha verificato */
	if (memcmp(m->chiave, ch->impronta, DW_SHA256_SIZE) != 0)
		return esci(out, DW_OTA_RIFIUTO_CHIAVE, "chiave= non è l'impronta della chiave che ha firmato (%s)",
		            dw_ota_ruolo_nome(ch->ruolo));

	/* f) una chiave, un canale */
	if (m->canale == DW_OTA_CANALE_PROVA && !in->sviluppo)
		return esci(out, DW_OTA_RIFIUTO_CANALE, "canale prova rifiutato da una build pubblica");
	if (ch->ruolo == DW_OTA_RUOLO_PROVA && m->canale != DW_OTA_CANALE_PROVA)
		return esci(out, DW_OTA_RIFIUTO_CANALE, "la chiave di prova firma solo il canale prova (qui: %s)",
		            dw_ota_canale_nome(m->canale));
	if (ch->ruolo != DW_OTA_RUOLO_PROVA && m->canale != DW_OTA_CANALE_STABILE)
		return esci(out, DW_OTA_RIFIUTO_CANALE, "la chiave %s firma solo il canale stabile (qui: %s)",
		            dw_ota_ruolo_nome(ch->ruolo), dw_ota_canale_nome(m->canale));

	/* g) revoche */
	if (ch->ruolo == DW_OTA_RUOLO_PROVA && m->n_revoca > 0)
		return esci(out, DW_OTA_RIFIUTO_REVOCA, "un manifesto della chiave di prova non può revocare chiavi");
	for (size_t i = 0; i < m->n_revoca; i++)
		if (memcmp(m->revoca[i], ch->impronta, DW_SHA256_SIZE) == 0)
			return esci(out, DW_OTA_RIFIUTO_REVOCA, "il manifesto revoca la chiave che lo ha firmato (%s)",
			            dw_ota_ruolo_nome(ch->ruolo));
	if (revoche_unite(st, m) > DW_OTA_REVOCATE_MAX)
		return esci(out, DW_OTA_RIFIUTO_REVOCA, "più di %u chiavi revocate in tutto", DW_OTA_REVOCATE_MAX);

	/* h) serie e compatibilità */
	uint32_t inst = in->serie_installata;
	uint32_t vista = vista_nei_limiti(st->vista[m->canale], inst);
	if (m->serie <= inst)
		return esci(out, DW_OTA_RIFIUTO_SERIE, "serie %u non più alta di quella installata (%u)", (unsigned)m->serie,
		            (unsigned)inst);
	if (m->serie < vista)
		return esci(out, DW_OTA_RIFIUTO_SERIE, "serie %u sotto la più alta già vista sul canale %s (%u)",
		            (unsigned)m->serie, dw_ota_canale_nome(m->canale), (unsigned)vista);
	if ((uint64_t)m->serie > (uint64_t)inst + DW_OTA_SALTO_MAX)
		return esci(out, DW_OTA_RIFIUTO_SERIE, "serie %u oltre il tetto (installata %u + %u)", (unsigned)m->serie,
		            (unsigned)inst, DW_OTA_SALTO_MAX);
	if (m->da_serie_minima > inst)
		return esci(out, DW_OTA_RIFIUTO_COMPATIBILE, "serve almeno la serie %u installata (qui %u): aggiornare a mano",
		            (unsigned)m->da_serie_minima, (unsigned)inst);
	bool fw = false;
	for (size_t i = 0; i < m->n_firmware; i++)
		fw = fw || m->firmware[i] == DW_OTA_FIRMWARE_RICHIESTO;
	if (!fw)
		return esci(out, DW_OTA_RIFIUTO_COMPATIBILE, "firmware 3.65 non fra quelli del manifesto");
	if (in->modello == DW_OTA_MODELLO_FAT || in->modello == DW_OTA_MODELLO_SLIM) {
		if (!(m->modelli & in->modello))
			return esci(out, DW_OTA_RIFIUTO_COMPATIBILE, "non per questo modello (%s)",
			            in->modello == DW_OTA_MODELLO_FAT ? "fat" : "slim");
	} else {
		out->modello_ignoto = true;
	}

	/* i) versione installata ritirata: solo un avviso */
	for (size_t i = 0; i < m->n_ritirate; i++)
		out->ritirata = out->ritirata || m->ritirate[i] == inst;

	out->esito = DW_OTA_OK;
	out->motivo[0] = '\0';
	return DW_OTA_OK;
}

/* ---------- versione.txt ---------- */

bool dw_ota_versione_analizza(const char *testo, size_t len, dw_ota_versione_txt *v, char *motivo, size_t cap)
{
	if (motivo && cap)
		motivo[0] = '\0';
	if (!v || (!testo && len)) {
		motivo_set(motivo, cap, "parametri non validi");
		return false;
	}
	memset(v, 0, sizeof(*v));
	v->build = -1;
	if (len == 0 || len > 1024) {
		motivo_set(motivo, cap, "versione.txt di %u byte", (unsigned)len);
		return false;
	}
	bool hv = false, hs = false, hf = false, hb = false;
	size_t pos = 0;
	const char *r;
	size_t rl;
	unsigned riga = 0;
	while (riga_dopo(testo, len, &pos, &r, &rl)) {
		riga++;
		const char *eq = memchr(r, '=', rl);
		if (!eq)
			continue; /* righe sconosciute ignorate */
		size_t kl = (size_t)(eq - r);
		const char *val = eq + 1;
		size_t vl = rl - kl - 1;
		bool *gia;
		bool ok = true;
		if (uguale(r, kl, "versione")) {
			gia = &hv;
			ok = versione_ok(val, vl, v->versione);
		} else if (uguale(r, kl, "serie")) {
			gia = &hs;
			ok = numero(val, vl, 1, DW_OTA_SERIE_MAX, &v->serie);
		} else if (uguale(r, kl, "formato_dati")) {
			gia = &hf;
			ok = numero(val, vl, 1, 9999, &v->formato_dati);
		} else if (uguale(r, kl, "build")) {
			gia = &hb;
			if (uguale(val, vl, "sviluppo"))
				v->build = 1;
			else if (uguale(val, vl, "pubblica"))
				v->build = 0;
			else
				ok = false;
		} else {
			continue;
		}
		if (*gia) {
			motivo_set(motivo, cap, "versione.txt, riga %u: %.*s= ripetuta", riga, (int)kl, r);
			return false;
		}
		*gia = true;
		if (!ok) {
			motivo_set(motivo, cap, "versione.txt, riga %u: valore di %.*s= non valido", riga, (int)kl, r);
			return false;
		}
	}
	if (!hv || !hs || !hf) {
		motivo_set(motivo, cap, "versione.txt senza %s", !hv ? "versione=" : !hs ? "serie=" : "formato_dati=");
		return false;
	}
	return true;
}

bool dw_ota_versione_coerente(const dw_ota_manifesto *m, dw_ota_app app, const dw_ota_versione_txt *v,
                              bool pubblica, char *motivo, size_t cap)
{
	if (motivo && cap)
		motivo[0] = '\0';
	if (!m || !v) {
		motivo_set(motivo, cap, "parametri non validi");
		return false;
	}
	const char *a = dw_ota_app_nome(app);
	if (v->serie != m->serie) {
		motivo_set(motivo, cap, "versione.txt di %s: serie %u, il manifesto dice %u", a, (unsigned)v->serie,
		           (unsigned)m->serie);
		return false;
	}
	if (strcmp(v->versione, m->versione) != 0) {
		motivo_set(motivo, cap, "versione.txt di %s: versione %s, il manifesto dice %s", a, v->versione, m->versione);
		return false;
	}
	if (v->formato_dati != m->formato_dati) {
		motivo_set(motivo, cap, "versione.txt di %s: formato_dati %u, il manifesto dice %u", a,
		           (unsigned)v->formato_dati, (unsigned)m->formato_dati);
		return false;
	}
	if (v->build < 0) {
		motivo_set(motivo, cap, "versione.txt di %s senza la riga build=", a);
		return false;
	}
	if (m->canale == DW_OTA_CANALE_STABILE && v->build != 0) {
		motivo_set(motivo, cap, "canale stabile con una build di sviluppo (%s)", a);
		return false;
	}
	if (pubblica && v->build != 0) {
		motivo_set(motivo, cap, "build di sviluppo (%s) rifiutata per un rilascio pubblico", a);
		return false;
	}
	return true;
}

bool dw_ota_formato_ok(uint32_t nuovo, uint32_t installato) { return nuovo >= installato; }
