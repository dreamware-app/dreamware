/* SPDX-License-Identifier: AGPL-3.0-or-later
 * dwcli — strumenti per i rilasci degli aggiornamenti OTA (specifica OTA tappa 2, punto 6), sul PC e
 * senza segreti: nessuna chiave privata si legge mai (un file con "PRIVATE" è rifiutato).
 *
 *   dwcli ota-manifesto --dir CARTELLA --canale stabile|prova --data AAAA-MM-GG --tag TAG
 *                       --da-serie-minima N [--nota-it TESTO]... [--nota-en TESTO]... [--ritirate N,N]
 *                       [--revoca HEX]... [--chiave-pub FILE.pem] [--out FILE]
 *   dwcli ota-verifica --dir CARTELLA [--pubblica] [--serie-installata N]
 *   dwcli ota-chiave --pub FILE.pem
 *   dwcli ota-scarica ...  (tappa 3: prova dello scaricamento, l'unico con la rete; ota_scarica_cli.c)
 *
 * CARTELLA è la cartella di rilascio di scripts/rilascio.ps1: dreamware/ e aggiorna/ con i file estratti
 * dai due VPK (senza sce_sys), poi manifest.txt e manifest.sig. Tutti i controlli sono quelli del core
 * (dw/ota_manifesto.h), gli stessi della PSVITA e nello stesso ordine, con le chiavi sconosciute trattate
 * come errore. La firma si fa con openssl (docs/FIRMA.md), mai qui.
 * Uscita: 0 = va bene, 1 = rifiutato (o file non letti), 2 = errore d'uso.
 */
#include "ota_cli.h"

#include "dw/common.h"
#include "dw/crypto.h"
#include "dw/ota_manifesto.h"

#include <dirent.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#ifdef _WIN32
#include <windows.h>
#include <shellapi.h>
#endif

#define CLI_PERCORSO_MAX 1024
#define CLI_NOME_MAX 256  /* nome di un file relativo alla cartella dell'app */
#define CLI_FILE_MAX 256  /* file elencati in una cartella dell'app (il manifesto ne ammette 32) */
#define CLI_PROFONDITA 4  /* cartelle annidate esplorate al massimo (i file là dentro sono comunque in più) */
#define CLI_PEM_MAX 4096
#define CLI_VERSIONE_MAX 1024
#define CLI_MANIFESTO_LETTURA (64u * 1024u) /* oltre DW_OTA_MANIFESTO_MAX: le dimensioni le controlla il core */
#define CLI_FIRMA_LETTURA 4096u
#define CLI_PEZZO (64u * 1024u)

#define USCITA_OK 0
#define USCITA_RIFIUTO 1
#define USCITA_USO 2

/* "PRIVATE KEY" spezzato nel sorgente: chi cerca chiavi private nel repository non trova questo file */
static const char PRIVATA[] = "PRIV"
                              "ATE KEY";

typedef struct {
	char nome[CLI_NOME_MAX]; /* relativo alla cartella dell'app, con '/' */
	unsigned long long byte;
} voce;

typedef struct {
	voce v[CLI_FILE_MAX];
	size_t n;
} elenco;

/* grandi: non sullo stack */
static elenco g_el[DW_OTA_APP_N];
static dw_ota_manifesto g_m, g_m2;
static char g_testo[DW_OTA_MANIFESTO_TESTO_MAX];
static uint8_t g_pezzo[CLI_PEZZO + sizeof(PRIVATA)];

static void uso_ota(void)
{
	fprintf(stderr,
	        "Uso (aggiornamenti OTA, docs/FIRMA.md):\n"
	        "  dwcli ota-manifesto --dir CARTELLA --canale stabile|prova --data AAAA-MM-GG --tag TAG\n"
	        "        --da-serie-minima N [--nota-it TESTO]... [--nota-en TESTO]... [--ritirate N,N]\n"
	        "        [--revoca HEX]... [--chiave-pub FILE.pem] [--out FILE]\n"
	        "        scrive manifest.txt (LF, senza BOM) dai file di CARTELLA/dreamware e CARTELLA/aggiorna\n"
	        "  dwcli ota-verifica --dir CARTELLA [--pubblica] [--serie-installata N]\n"
	        "        rifà tutti i controlli della PSVITA su manifest.txt e manifest.sig e sui file\n"
	        "  dwcli ota-chiave --pub FILE.pem\n"
	        "        impronta (SHA-256 del DER) di una chiave pubblica\n"
	        "  dwcli ota-scarica --url URL --out FILE [--max N] [--range N] [--stop N] [--ca FILE.pem]\n"
	        "        [--timeout MS] [--annulla MS] [--memoria] [-v]\n"
	        "        prova dello scaricamento (solo github.com e *.githubusercontent.com, https)\n");
}

static void esadecimale(const uint8_t *b, size_t n, char *out)
{
	dw_hex_encode(b, n, out, 2 * n + 1);
}

static bool unisci(char *out, size_t cap, const char *a, const char *b)
{
	int r = snprintf(out, cap, "%s/%s", a, b);
	return r > 0 && (size_t)r < cap;
}

/* Tutto il file (al massimo max byte) in un buffer nuovo con il NUL finale.
 * 0 = letto, -1 = non letto, -2 = più grande di max. */
static int leggi_tutto(const char *p, size_t max, char **out, size_t *len)
{
	*out = NULL;
	*len = 0;
	FILE *f = fopen(p, "rb");
	if (!f)
		return -1;
	char *b = (char *)malloc(max + 2);
	if (!b) {
		fclose(f);
		return -1;
	}
	size_t n = fread(b, 1, max + 1, f);
	bool err = ferror(f) != 0;
	fclose(f);
	if (err || n > max) {
		free(b);
		return err ? -1 : -2;
	}
	b[n] = '\0';
	*out = b;
	*len = n;
	return 0;
}

/* nessun carattere di controllo ASCII (un a capo in un valore aggiungerebbe righe al manifesto) */
static bool senza_controllo(const char *s)
{
	for (; *s; s++)
		if ((unsigned char)*s < 0x20 || (unsigned char)*s == 0x7f)
			return false;
	return true;
}

/* numero da 1 a max: solo cifre, niente zeri iniziali (come nel manifesto) */
static bool numero(const char *s, uint32_t max, uint32_t *out)
{
	size_t n = strlen(s);
	if (n == 0 || n > 10 || (n > 1 && s[0] == '0'))
		return false;
	uint64_t v = 0;
	for (size_t i = 0; i < n; i++) {
		if (s[i] < '0' || s[i] > '9')
			return false;
		v = v * 10 + (uint64_t)(s[i] - '0');
	}
	if (v < 1 || v > max)
		return false;
	*out = (uint32_t)v;
	return true;
}

/* Argomento i (il valore di un'opzione) come testo UTF-8. Su Windows argv è nella codepage del sistema
 * ("più" non sarebbe UTF-8): si rilegge dalla riga di comando in UTF-16, ma solo se è divisa negli stessi
 * argomenti (stesso numero e stessa opzione subito prima: il CRT e CommandLineToArgvW trattano in modo
 * diverso le virgolette doppie); altrimenti va bene solo il testo ASCII, uguale in tutte le codepage.
 * NULL = testo non ASCII che non si può rileggere con certezza (errore d'uso). */
static const char *arg_testo(int argc, char **argv, int i)
{
#ifdef _WIN32
	int n = 0;
	LPWSTR *w = CommandLineToArgvW(GetCommandLineW(), &n);
	char *out = NULL, prima[64];
	if (w && n == argc && i > 0 && i < n &&
	    WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, w[i - 1], -1, prima, (int)sizeof(prima), NULL, NULL) > 0 &&
	    strcmp(prima, argv[i - 1]) == 0) {
		int l = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, w[i], -1, NULL, 0, NULL, NULL);
		if (l > 0 && (out = (char *)malloc((size_t)l)) != NULL &&
		    WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, w[i], -1, out, l, NULL, NULL) != l) {
			free(out);
			out = NULL;
		}
	}
	if (w)
		LocalFree(w);
	if (out)
		return out; /* resta fino all'uscita */
	for (const char *s = argv[i]; *s; s++)
		if ((unsigned char)*s >= 0x80)
			return NULL;
#endif
	(void)argc;
	return argv[i];
}

/* Opzione che si dà una volta sola: ripetuta = errore d'uso (non vince l'ultima in silenzio). */
static bool una_volta(const char **dove, const char *valore, const char *opzione)
{
	if (*dove) {
		fprintf(stderr, "Opzione ripetuta: %s (si dà una volta sola)\n", opzione);
		return false;
	}
	*dove = valore;
	return true;
}

/* ---------- file ---------- */

static int confronta_voci(const void *a, const void *b)
{
	return strcmp(((const voce *)a)->nome, ((const voce *)b)->nome);
}

/* File (con le sottocartelle) di base/rel in e. false = qualcosa non letto o troppi file (già scritto). */
static bool elenca(const char *base, const char *rel, int prof, elenco *e, const char *app)
{
	char dir[CLI_PERCORSO_MAX];
	if (rel[0] ? !unisci(dir, sizeof(dir), base, rel) : (size_t)snprintf(dir, sizeof(dir), "%s", base) >= sizeof(dir))
		return false;
	DIR *d = opendir(dir);
	if (!d) {
		fprintf(stderr, "Cartella non letta: %s\n", dir);
		return false;
	}
	bool ok = true;
	struct dirent *de;
	while ((de = readdir(d)) != NULL) {
		if (strcmp(de->d_name, ".") == 0 || strcmp(de->d_name, "..") == 0)
			continue;
		char r[CLI_NOME_MAX], p[CLI_PERCORSO_MAX];
		int k = rel[0] ? snprintf(r, sizeof(r), "%s/%s", rel, de->d_name) : snprintf(r, sizeof(r), "%s", de->d_name);
		if (k <= 0 || (size_t)k >= sizeof(r) || !unisci(p, sizeof(p), base, r)) {
			fprintf(stderr, "%s: nome troppo lungo in %s\n", app, rel[0] ? rel : ".");
			ok = false;
			continue;
		}
		struct stat st;
		if (stat(p, &st) != 0) {
			fprintf(stderr, "Non letto: %s\n", p);
			ok = false;
			continue;
		}
		if (S_ISDIR(st.st_mode)) {
			if (prof >= CLI_PROFONDITA) {
				fprintf(stderr, "%s/%s: cartelle troppo annidate\n", app, r);
				ok = false;
			} else if (!elenca(base, r, prof + 1, e, app)) {
				ok = false;
			}
			continue;
		}
		if (e->n >= CLI_FILE_MAX) {
			fprintf(stderr, "%s: più di %u file\n", app, CLI_FILE_MAX);
			ok = false;
			break;
		}
		memcpy(e->v[e->n].nome, r, (size_t)k + 1);
		e->v[e->n].byte = (unsigned long long)st.st_size;
		e->n++;
	}
	closedir(d);
	return ok;
}

/* I file di CARTELLA/<app>, in ordine di nome. */
static bool elenca_app(const char *dir, dw_ota_app a)
{
	char base[CLI_PERCORSO_MAX];
	struct stat st;
	g_el[a].n = 0;
	if (!unisci(base, sizeof(base), dir, dw_ota_app_nome(a)))
		return false;
	if (stat(base, &st) != 0 || !S_ISDIR(st.st_mode)) {
		fprintf(stderr, "Manca la cartella %s (scripts\\rilascio.ps1 la prepara)\n", base);
		return false;
	}
	if (!elenca(base, "", 0, &g_el[a], dw_ota_app_nome(a)))
		return false;
	qsort(g_el[a].v, g_el[a].n, sizeof(voce), confronta_voci);
	return true;
}

/* SHA-256 di un file letto a pezzi e ricerca di "PRIVATE KEY" (anche a cavallo di due pezzi).
 * false = non letto. */
static bool scandisci(const char *p, uint8_t sha[DW_SHA256_SIZE], unsigned long long *byte, bool *privata)
{
	const size_t al = sizeof(PRIVATA) - 1;
	FILE *f = fopen(p, "rb");
	*byte = 0;
	*privata = false;
	if (!f)
		return false;
	dw_sha256_ctx c;
	dw_sha256_init(&c);
	size_t riporto = 0;
	for (;;) {
		size_t n = fread(g_pezzo + riporto, 1, CLI_PEZZO, f);
		if (n == 0)
			break;
		dw_sha256_update(&c, g_pezzo + riporto, n);
		*byte += n;
		size_t tot = riporto + n;
		for (size_t i = 0; !*privata && i + al <= tot; i++)
			*privata = g_pezzo[i] == (uint8_t)PRIVATA[0] && memcmp(g_pezzo + i, PRIVATA, al) == 0;
		riporto = tot < al - 1 ? tot : al - 1;
		memmove(g_pezzo, g_pezzo + tot - riporto, riporto);
	}
	bool err = ferror(f) != 0;
	fclose(f);
	if (err)
		return false;
	dw_sha256_finish(&c, sha);
	return true;
}

static bool contiene_privata(const char *t, size_t n)
{
	const size_t al = sizeof(PRIVATA) - 1;
	for (size_t i = 0; i + al <= n; i++)
		if (memcmp(t + i, PRIVATA, al) == 0)
			return true;
	return false;
}

/* versione.txt di CARTELLA/<app> */
static bool versione_leggi(const char *dir, dw_ota_app a, dw_ota_versione_txt *v)
{
	char p[CLI_PERCORSO_MAX], mot[200];
	char *t = NULL;
	size_t l = 0;
	int r = snprintf(p, sizeof(p), "%s/%s/versione.txt", dir, dw_ota_app_nome(a));
	if (r <= 0 || (size_t)r >= sizeof(p))
		return false;
	r = leggi_tutto(p, CLI_VERSIONE_MAX, &t, &l);
	if (r < 0) {
		fprintf(stderr, "%s: %s\n", p, r == -2 ? "più di 1024 byte" : "non letto");
		return false;
	}
	bool ok = dw_ota_versione_analizza(t, l, v, mot, sizeof(mot));
	if (!ok)
		fprintf(stderr, "%s: %s\n", p, mot);
	free(t);
	return ok;
}

/* ---------- chiavi ---------- */

/* Chiave pubblica da un file PEM: DER e impronta. Un file con "PRIVATE" è rifiutato prima di tutto. */
static bool chiave_pem(const char *path, uint8_t der[DW_P256_SPKI_SIZE], uint8_t imp[DW_SHA256_SIZE])
{
	char *t = NULL;
	size_t l = 0;
	int r = leggi_tutto(path, CLI_PEM_MAX, &t, &l);
	if (r < 0) {
		fprintf(stderr, "%s: %s\n", path, r == -2 ? "troppo grande per una chiave pubblica" : "non letto");
		return false;
	}
	dw_err e = dw_ota_pem_pubblica(t, l, der);
	free(t);
	if (e == DW_ERR_REFUSED) {
		fprintf(stderr,
		        "%s: contiene \"PRIVATE\": RIFIUTATO. Qui va solo la chiave PUBBLICA (openssl pkey -in X.key.pem "
		        "-pubout -out X.pub.pem, docs/FIRMA.md)\n",
		        path);
		return false;
	}
	if (e != DW_OK || dw_spki_fingerprint(der, DW_P256_SPKI_SIZE, imp) != DW_OK) {
		fprintf(stderr, "%s: non è una chiave pubblica EC P-256 (un solo blocco \"-----BEGIN PUBLIC KEY-----\")\n",
		        path);
		return false;
	}
	return true;
}

/* Ruolo della chiave fra tutte quelle compilate in Dreamware (anche la prova): nome, o NULL se non c'è. */
static const char *ruolo_compilato(const uint8_t imp[DW_SHA256_SIZE], dw_ota_ruolo *ruolo)
{
	dw_ota_chiave k[DW_OTA_CHIAVI_MAX];
	size_t n = 0;
	if (dw_ota_chiavi_compilate(true, k, &n) != DW_OK)
		return NULL;
	for (size_t i = 0; i < n; i++) {
		if (memcmp(k[i].impronta, imp, DW_SHA256_SIZE) == 0) {
			if (ruolo)
				*ruolo = k[i].ruolo;
			return dw_ota_ruolo_nome(k[i].ruolo);
		}
	}
	return NULL;
}

/* ---------- ota-chiave ---------- */

static int ota_chiave(int argc, char **argv)
{
	const char *pub = NULL;
	for (int i = 2; i < argc; i++) {
		if (strcmp(argv[i], "--pub") == 0 && i + 1 < argc) {
			if (!una_volta(&pub, argv[i + 1], argv[i]))
				return USCITA_USO;
			i++;
		} else {
			fprintf(stderr, "Opzione sconosciuta o senza valore: %s\n", argv[i]);
			uso_ota();
			return USCITA_USO;
		}
	}
	if (!pub) {
		fprintf(stderr, "Serve --pub FILE.pem\n");
		uso_ota();
		return USCITA_USO;
	}
	uint8_t der[DW_P256_SPKI_SIZE], imp[DW_SHA256_SIZE];
	if (!chiave_pem(pub, der, imp))
		return USCITA_RIFIUTO;
	char h[2 * DW_SHA256_SIZE + 1];
	esadecimale(imp, DW_SHA256_SIZE, h);
	const char *r = ruolo_compilato(imp, NULL);
	printf("Impronta (SHA-256 del DER SubjectPublicKeyInfo, il valore di chiave= e revoca=):\n%s\n", h);
	if (r)
		printf("È la chiave %s%s compilata in Dreamware (chiavi/ota-%s.pub.pem).\n",
		       strcmp(r, "principale") == 0 ? "" : "di ", r, r);
	else
		printf("Non è fra le chiavi compilate in questo dwcli: dwcli e le build PSVITA la conoscono solo se il "
		       "suo .pub.pem era in chiavi/ quando sono stati compilati (scripts/build-pc.sh, poi le build "
		       "PSVITA).\n");
	return USCITA_OK;
}

/* ---------- ota-manifesto ---------- */

static int ota_manifesto(int argc, char **argv)
{
	const char *dir = NULL, *canale = NULL, *data = NULL, *tag = NULL, *dsm = NULL, *ritirate = NULL, *pub = NULL,
	           *out = NULL;
	const char *note[2][DW_OTA_NOTE_MAX];
	const char *revoca[DW_OTA_REVOCA_MAX];
	size_t n_note[2] = {0, 0}, n_revoca = 0;
	for (int i = 2; i < argc; i++) {
		const char *a = argv[i];
		bool v = i + 1 < argc;
		int nota = strcmp(a, "--nota-it") == 0 ? 0 : strcmp(a, "--nota-en") == 0 ? 1 : -1;
		const char **una = strcmp(a, "--dir") == 0               ? &dir
		                   : strcmp(a, "--canale") == 0          ? &canale
		                   : strcmp(a, "--data") == 0            ? &data
		                   : strcmp(a, "--tag") == 0             ? &tag
		                   : strcmp(a, "--da-serie-minima") == 0 ? &dsm
		                   : strcmp(a, "--ritirate") == 0        ? &ritirate
		                   : strcmp(a, "--chiave-pub") == 0      ? &pub
		                   : strcmp(a, "--out") == 0             ? &out
		                                                         : NULL;
		if (una && v) {
			if (!una_volta(una, argv[i + 1], a))
				return USCITA_USO;
			i++;
		} else if (nota >= 0 && v) {
			if (n_note[nota] >= DW_OTA_NOTE_MAX) {
				fprintf(stderr, "Al massimo %u %s\n", DW_OTA_NOTE_MAX, a);
				return USCITA_USO;
			}
			i++;
			const char *t = arg_testo(argc, argv, i);
			if (!t) {
				fprintf(stderr, "%s: testo con accenti non riletto con certezza dalla riga di comando (virgolette "
				                "doppie nel testo?): riscriverlo senza \"\"\n",
				        a);
				return USCITA_USO;
			}
			note[nota][n_note[nota]++] = t;
		} else if (strcmp(a, "--revoca") == 0 && v) {
			if (n_revoca >= DW_OTA_REVOCA_MAX) {
				fprintf(stderr, "Al massimo %u --revoca\n", DW_OTA_REVOCA_MAX);
				return USCITA_USO;
			}
			revoca[n_revoca++] = argv[++i];
		} else {
			fprintf(stderr, "Opzione sconosciuta o senza valore: %s\n", a);
			uso_ota();
			return USCITA_USO;
		}
	}
	if (!dir || !canale || !data || !tag || !dsm) {
		fprintf(stderr, "Servono --dir, --canale, --data, --tag e --da-serie-minima\n");
		uso_ota();
		return USCITA_USO;
	}
	memset(&g_m, 0, sizeof(g_m));
	if (strcmp(canale, "stabile") == 0)
		g_m.canale = DW_OTA_CANALE_STABILE;
	else if (strcmp(canale, "prova") == 0)
		g_m.canale = DW_OTA_CANALE_PROVA;
	else {
		fprintf(stderr, "--canale vale stabile o prova\n");
		return USCITA_USO;
	}
	if (!numero(dsm, DW_OTA_SERIE_MAX, &g_m.da_serie_minima)) {
		fprintf(stderr, "--da-serie-minima: un numero da 1 a %u, senza zeri iniziali\n", DW_OTA_SERIE_MAX);
		return USCITA_USO;
	}
	/* le stesse regole dell'analisi del manifesto, prima di leggere i file: valore sbagliato = errore d'uso */
	if (!dw_ota_data_ok(data)) {
		fprintf(stderr, "--data vuole AAAA-MM-GG, una data vera del calendario\n");
		return USCITA_USO;
	}
	if (!dw_ota_tag_ok(tag)) {
		fprintf(stderr, "--tag: da 1 a %u caratteri [A-Za-z0-9._-], il primo lettera o cifra, senza \"..\"\n",
		        DW_OTA_TAG_MAX);
		return USCITA_USO;
	}
	memcpy(g_m.data, data, 11);
	memcpy(g_m.tag, tag, strlen(tag) + 1);
	for (int k = 0; k < 2; k++) {
		for (size_t i = 0; i < n_note[k]; i++) {
			size_t l = strlen(note[k][i]);
			if (l < 1 || l > DW_OTA_NOTA_BYTE_MAX || !senza_controllo(note[k][i])) {
				fprintf(stderr, "--nota-%s: da 1 a %u byte, senza a capo\n", k ? "en" : "it", DW_OTA_NOTA_BYTE_MAX);
				return USCITA_USO;
			}
			memcpy(k ? g_m.nota_en[i] : g_m.nota_it[i], note[k][i], l + 1);
		}
	}
	g_m.n_nota_it = n_note[0];
	g_m.n_nota_en = n_note[1];
	for (size_t i = 0; i < n_revoca; i++) {
		bool ok = strlen(revoca[i]) == 2 * DW_SHA256_SIZE;
		for (size_t j = 0; ok && revoca[i][j]; j++)
			ok = (revoca[i][j] >= '0' && revoca[i][j] <= '9') || (revoca[i][j] >= 'a' && revoca[i][j] <= 'f');
		if (!ok || dw_hex_decode(revoca[i], 2 * DW_SHA256_SIZE, g_m.revoca[i], DW_SHA256_SIZE) != DW_SHA256_SIZE) {
			fprintf(stderr, "--revoca vuole l'impronta di 64 cifre esadecimali minuscole (dwcli ota-chiave)\n");
			return USCITA_USO;
		}
	}
	g_m.n_revoca = n_revoca;
	if (ritirate) {
		g_m.ha_ritirate = true;
		const char *p = ritirate;
		while (*p) {
			char num[16];
			size_t l = strcspn(p, ",");
			if (l == 0 || l >= sizeof(num) || g_m.n_ritirate >= DW_OTA_RITIRATE_MAX) {
				fprintf(stderr, "--ritirate: da 0 a %u serie separate da virgole\n", DW_OTA_RITIRATE_MAX);
				return USCITA_USO;
			}
			memcpy(num, p, l);
			num[l] = '\0';
			if (!numero(num, DW_OTA_SERIE_MAX, &g_m.ritirate[g_m.n_ritirate++])) {
				fprintf(stderr, "--ritirate: \"%s\" non è una serie valida\n", num);
				return USCITA_USO;
			}
			p += l;
			if (*p == ',' && *++p == '\0') {
				fprintf(stderr, "--ritirate: virgola in fondo\n");
				return USCITA_USO;
			}
		}
	}

	/* versione.txt delle due app: serie, versione e formato_dati uguali, e il manifesto li riprende */
	dw_ota_versione_txt ver[DW_OTA_APP_N];
	for (int a = 0; a < DW_OTA_APP_N; a++)
		if (!versione_leggi(dir, (dw_ota_app)a, &ver[a]))
			return USCITA_RIFIUTO;
	if (ver[0].serie != ver[1].serie || strcmp(ver[0].versione, ver[1].versione) != 0 ||
	    ver[0].formato_dati != ver[1].formato_dati || ver[0].build != ver[1].build) {
		fprintf(stderr, "Le due app vengono da build diverse: versione.txt di dreamware e di aggiorna non uguali\n");
		return USCITA_RIFIUTO;
	}
	g_m.serie = ver[0].serie;
	if (g_m.da_serie_minima >= g_m.serie) {
		fprintf(stderr,
		        "--da-serie-minima %u: deve essere più bassa della serie del rilascio (%u, da versione.txt): si "
		        "aggiornano le PSVITA con una serie installata da da_serie_minima a serie-1\n",
		        (unsigned)g_m.da_serie_minima, (unsigned)g_m.serie);
		return USCITA_USO;
	}
	memcpy(g_m.versione, ver[0].versione, sizeof(g_m.versione));
	g_m.formato_dati = ver[0].formato_dati;
	g_m.firmware[0] = DW_OTA_FIRMWARE_RICHIESTO;
	g_m.n_firmware = 1;
	g_m.modelli = DW_OTA_MODELLO_FAT | DW_OTA_MODELLO_SLIM;

	/* chiave che firmerà */
	uint8_t der[DW_P256_SPKI_SIZE];
	dw_ota_ruolo ruolo = DW_OTA_RUOLO_PRINCIPALE;
	const char *r_nome;
	if (pub) {
		if (!chiave_pem(pub, der, g_m.chiave))
			return USCITA_RIFIUTO;
	} else if (g_m.canale == DW_OTA_CANALE_PROVA) {
		dw_ota_chiave k[DW_OTA_CHIAVI_MAX];
		size_t n = 0;
		bool trovata = false;
		if (dw_ota_chiavi_compilate(true, k, &n) == DW_OK)
			for (size_t i = 0; i < n && !trovata; i++)
				if (k[i].ruolo == DW_OTA_RUOLO_PROVA && k[i].der_len == DW_P256_SPKI_SIZE) {
					memcpy(g_m.chiave, k[i].impronta, DW_SHA256_SIZE);
					memcpy(der, k[i].der, DW_P256_SPKI_SIZE);
					trovata = true;
				}
		if (!trovata) {
			fprintf(stderr, "Chiave di prova non compilata (chiavi/ota-prova.pub.pem): serve --chiave-pub FILE.pem\n");
			return USCITA_USO;
		}
	} else {
		fprintf(stderr, "Canale stabile: serve --chiave-pub FILE.pem (la pubblica della chiave principale o di "
		                "riserva)\n");
		return USCITA_USO;
	}
	r_nome = ruolo_compilato(g_m.chiave, &ruolo);
	/* regole f) e g) della verifica già qui: niente firma (e passphrase) per un manifesto che ota-verifica e
	 * la PSVITA rifiuteranno sempre */
	if (r_nome && (ruolo == DW_OTA_RUOLO_PROVA) != (g_m.canale == DW_OTA_CANALE_PROVA)) {
		fprintf(stderr, "La chiave %s%s non firma il canale %s: %s\n", ruolo == DW_OTA_RUOLO_PRINCIPALE ? "" : "di ",
		        r_nome, canale,
		        ruolo == DW_OTA_RUOLO_PROVA ? "la chiave di prova firma solo il canale prova"
		                                    : "principale e riserva firmano solo il canale stabile");
		return USCITA_RIFIUTO;
	}
	if (g_m.n_revoca && g_m.canale == DW_OTA_CANALE_PROVA) {
		fprintf(stderr, "--revoca nel canale prova: un manifesto della chiave di prova non può revocare chiavi\n");
		return USCITA_RIFIUTO;
	}
	for (size_t i = 0; i < g_m.n_revoca; i++) {
		if (memcmp(g_m.revoca[i], g_m.chiave, DW_SHA256_SIZE) == 0) {
			fprintf(stderr, "--revoca: è l'impronta della chiave che firma. Un manifesto non può revocare la chiave "
			                "che lo firma: la principale la revoca la riserva, e viceversa\n");
			return USCITA_RIFIUTO;
		}
	}

	/* i file dell'elenco chiuso: tutti, nessuno in più */
	bool male = false;
	unsigned long long totale = 0;
	for (int a = 0; a < DW_OTA_APP_N; a++) {
		const char *an = dw_ota_app_nome((dw_ota_app)a);
		if (!elenca_app(dir, (dw_ota_app)a))
			return USCITA_RIFIUTO;
		for (size_t i = 0; i < g_el[a].n; i++) {
			const char *nome = g_el[a].v[i].nome;
			char p[CLI_PERCORSO_MAX];
			if (!dw_ota_nome_ammesso((dw_ota_app)a, g_m.canale, nome)) {
				fprintf(stderr, "%s/%s: file in più (fuori dall'elenco chiuso dei nomi del canale %s)%s\n", an, nome,
				        canale,
				        strcmp(nome, "otaprova.self") == 0 ? ": solo nel canale prova (scripts\\rilascio.ps1 -Pubblica "
				                                             "lo toglie)"
				                                           : "");
				male = true;
				continue;
			}
			if (g_m.n_file >= DW_OTA_FILE_MAX || snprintf(p, sizeof(p), "%s/%s/%s", dir, an, nome) >= (int)sizeof(p)) {
				fprintf(stderr, "%s/%s: troppi file o percorso troppo lungo\n", an, nome);
				return USCITA_RIFIUTO;
			}
			dw_ota_file *f = &g_m.file[g_m.n_file];
			unsigned long long byte = 0;
			bool privata = false;
			if (!scandisci(p, f->sha256, &byte, &privata)) {
				fprintf(stderr, "Non letto: %s\n", p);
				return USCITA_RIFIUTO;
			}
			if (privata) {
				fprintf(stderr, "%s/%s contiene \"%s\": RIFIUTATO\n", an, nome, PRIVATA);
				male = true;
				continue;
			}
			if (byte < 1 || byte > DW_OTA_FILE_BYTE_MAX) {
				fprintf(stderr, "%s/%s: %llu byte (da 1 a %u)\n", an, nome, byte, DW_OTA_FILE_BYTE_MAX);
				male = true;
				continue;
			}
			f->app = (dw_ota_app)a;
			dw_strlcpy(f->nome, nome, sizeof(f->nome));
			f->byte = (uint32_t)byte;
			g_m.n_file++;
			totale += byte;
		}
	}
	if (male)
		return USCITA_RIFIUTO;

	/* testo, poi di nuovo l'analisi severa (chiavi sconosciute = errore) e la coerenza con versione.txt */
	char mot[256];
	size_t n = dw_ota_manifesto_scrivi(&g_m, g_testo, sizeof(g_testo));
	if (n == 0 || n > DW_OTA_MANIFESTO_MAX) {
		fprintf(stderr, "Manifesto oltre i %u byte\n", DW_OTA_MANIFESTO_MAX);
		return USCITA_RIFIUTO;
	}
	if (!dw_ota_manifesto_analizza((const uint8_t *)g_testo, n, true, &g_m2, mot, sizeof(mot))) {
		fprintf(stderr, "Manifesto non valido: %s\n", mot);
		return USCITA_RIFIUTO;
	}
	for (int a = 0; a < DW_OTA_APP_N; a++) {
		if (!dw_ota_versione_coerente(&g_m2, (dw_ota_app)a, &ver[a], false, mot, sizeof(mot))) {
			fprintf(stderr, "%s\n", mot);
			return USCITA_RIFIUTO;
		}
	}

	/* scrittura in binario: a capo LF, nessun BOM */
	char outp[CLI_PERCORSO_MAX];
	bool out_dato = out != NULL; /* --out: il manifest.txt della cartella non si tocca */
	if (!out) {
		if (!unisci(outp, sizeof(outp), dir, "manifest.txt"))
			return USCITA_USO;
		out = outp;
	}
	FILE *f = fopen(out, "wb");
	if (!f) {
		fprintf(stderr, "Non scrivibile: %s\n", out);
		return USCITA_RIFIUTO;
	}
	bool scritto = fwrite(g_testo, 1, n, f) == n;
	if (fclose(f) != 0 || !scritto) {
		fprintf(stderr, "Scrittura non riuscita: %s\n", out);
		return USCITA_RIFIUTO;
	}

	/* riassunto da leggere prima di firmare */
	uint8_t sha[DW_SHA256_SIZE];
	char h[2 * DW_SHA256_SIZE + 1];
	dw_sha256(g_testo, n, sha);
	esadecimale(sha, DW_SHA256_SIZE, h);
	printf("manifest.txt scritto: %s (%u byte, a capo LF, senza BOM)\n", out, (unsigned)n);
	printf("  SHA-256 %s\n", h);
	printf("  canale %s, serie %u, versione %s, formato_dati %u, build %s\n", canale, (unsigned)g_m2.serie,
	       g_m2.versione, (unsigned)g_m2.formato_dati, ver[0].build == 1 ? "sviluppo" : ver[0].build == 0 ? "pubblica" : "?");
	printf("  data %s, tag %s, da_serie_minima %u, firmware 3.65, modelli fat,slim\n", g_m2.data, g_m2.tag,
	       (unsigned)g_m2.da_serie_minima);
	esadecimale(g_m2.chiave, DW_SHA256_SIZE, h);
	printf("  chiave %s (%s)\n", h,
	       r_nome ? r_nome
	              : "NON compilata in questo dwcli: va messa in chiavi/ e vanno ricompilati dwcli (scripts/build-pc.sh) "
	                "e le build PSVITA, altrimenti la firma sarà rifiutata");
	printf("  file: dreamware %u, aggiorna %u, %llu byte in tutto\n", (unsigned)g_el[0].n, (unsigned)g_el[1].n, totale);
	for (size_t i = 0; i < g_m2.n_nota_it; i++)
		printf("  nota_it: %s\n", g_m2.nota_it[i]);
	for (size_t i = 0; i < g_m2.n_nota_en; i++)
		printf("  nota_en: %s\n", g_m2.nota_en[i]);
	if (g_m2.ha_ritirate) {
		printf("  ritirate:");
		for (size_t i = 0; i < g_m2.n_ritirate; i++)
			printf("%s%u", i ? "," : " ", (unsigned)g_m2.ritirate[i]);
		printf("%s\n", g_m2.n_ritirate ? "" : " (nessuna)");
	}
	for (size_t i = 0; i < g_m2.n_revoca; i++) {
		esadecimale(g_m2.revoca[i], DW_SHA256_SIZE, h);
		printf("  revoca %s\n", h);
	}
	/* un manifest.sig già nella cartella vale ancora solo se il manifesto è rimasto uguale byte per byte
	 * (con -sigopt nonce-type:1 rifirmare lo stesso manifesto dà la stessa firma) */
	char sigp[CLI_PERCORSO_MAX];
	struct stat st;
	if (!out_dato && unisci(sigp, sizeof(sigp), dir, "manifest.sig") && stat(sigp, &st) == 0) {
		char *vs = NULL;
		size_t vl = 0;
		bool vale = leggi_tutto(sigp, CLI_FIRMA_LETTURA, &vs, &vl) == 0 && vl <= DW_OTA_FIRMA_MAX &&
		            dw_ecdsa_p256_verify(der, DW_P256_SPKI_SIZE, sha, (const uint8_t *)vs, vl) == DW_OK;
		free(vs);
		if (vale)
			printf("Il manifest.sig che c'è vale ancora: il manifesto è uguale a quello firmato.\n");
		else
			printf("ATTENZIONE: c'è un manifest.sig di prima: non vale per questo manifest.txt, va rifatto.\n");
	}
	printf("Se il riassunto è giusto, firmare (docs/FIRMA.md), sempre con -out e mai con '>':\n"
	       "  openssl dgst -sha256 -sign CHIAVE.key.pem -sigopt nonce-type:1 -out manifest.sig manifest.txt\n"
	       "poi: dwcli ota-verifica --dir CARTELLA%s\n",
	       g_m2.canale == DW_OTA_CANALE_STABILE ? " --pubblica" : "");
	return USCITA_OK;
}

/* ---------- ota-verifica ---------- */

/* Dopo un rifiuto: gli errori tipici di docs/FIRMA.md (solo stampe, niente viene accettato). */
static void suggerimenti(dw_ota_esito e, bool pubblica, size_t n_chiavi, const uint8_t *sig, size_t sl,
                         const uint8_t sha[DW_SHA256_SIZE], const char *dir)
{
	if (e == DW_OTA_RIFIUTO_DIMENSIONI && sl > DW_OTA_FIRMA_MAX)
		printf("Suggerimento: una firma oltre %u byte di solito è stata scritta con il '>' di PowerShell: rifirmare "
		       "con -out manifest.sig.\n",
		       (unsigned)DW_OTA_FIRMA_MAX);
	if (e != DW_OTA_RIFIUTO_FIRMA || !pubblica)
		return;
	if (n_chiavi == 0)
		printf("Suggerimento: con --pubblica valgono solo la principale e la riserva, e questo dwcli non ne ha: "
		       "dwcli le conosce solo se i loro .pub.pem erano in chiavi/ quando è stato compilato "
		       "(scripts/build-pc.sh).\n");
	dw_ota_chiave k[DW_OTA_CHIAVI_MAX];
	size_t n = 0;
	if (dw_ota_chiavi_compilate(true, k, &n) == DW_OK)
		for (size_t i = 0; i < n; i++)
			if (k[i].ruolo == DW_OTA_RUOLO_PROVA && dw_ecdsa_p256_verify(k[i].der, k[i].der_len, sha, sig, sl) == DW_OK)
				printf("Suggerimento: è firmato con la chiave di prova, cioè un rilascio di sviluppo, che una build "
				       "pubblica rifiuta.\n");
	for (int a = 0; a < DW_OTA_APP_N; a++) {
		dw_ota_versione_txt v;
		if (versione_leggi(dir, (dw_ota_app)a, &v) && v.build == 1)
			printf("Suggerimento: %s/versione.txt dice build=sviluppo. Un rilascio pubblico vuole la build "
			       "pubblica: powershell -ExecutionPolicy Bypass -File scripts\\build-vita.ps1 -Pubblica, poi "
			       "scripts\\rilascio.ps1 -Pubblica (nello stesso modo).\n",
			       dw_ota_app_nome((dw_ota_app)a));
	}
}

static int ota_verifica(int argc, char **argv)
{
	const char *dir = NULL, *si = NULL;
	bool pubblica = false;
	for (int i = 2; i < argc; i++) {
		const char *a = argv[i];
		bool v = i + 1 < argc;
		const char **una = strcmp(a, "--dir") == 0 ? &dir : strcmp(a, "--serie-installata") == 0 ? &si : NULL;
		if (una && v) {
			if (!una_volta(una, argv[i + 1], a))
				return USCITA_USO;
			i++;
		} else if (strcmp(a, "--pubblica") == 0)
			pubblica = true;
		else {
			fprintf(stderr, "Opzione sconosciuta o senza valore: %s\n", a);
			uso_ota();
			return USCITA_USO;
		}
	}
	uint32_t inst = 0;
	if (!dir || (si && !numero(si, DW_OTA_SERIE_MAX, &inst))) {
		fprintf(stderr, "Servono --dir CARTELLA e, se c'è, --serie-installata N (da 1 a %u)\n", DW_OTA_SERIE_MAX);
		uso_ota();
		return USCITA_USO;
	}

	char pm[CLI_PERCORSO_MAX], ps[CLI_PERCORSO_MAX], h[2 * DW_SHA256_SIZE + 1];
	char *mt = NULL, *sg = NULL;
	size_t ml = 0, sl = 0;
	if (!unisci(pm, sizeof(pm), dir, "manifest.txt") || !unisci(ps, sizeof(ps), dir, "manifest.sig"))
		return USCITA_USO;
	int r1 = leggi_tutto(pm, CLI_MANIFESTO_LETTURA, &mt, &ml), r2 = leggi_tutto(ps, CLI_FIRMA_LETTURA, &sg, &sl);
	if (r1 < 0 || r2 < 0) {
		printf("RIFIUTATO: %s %s\n", r1 < 0 ? pm : ps,
		       (r1 < 0 ? r1 : r2) == -2 ? "troppo grande (dimensioni)" : "non letto");
		free(mt);
		free(sg);
		return USCITA_RIFIUTO;
	}

	/* chiavi di una build pubblica (principale e riserva) o di sviluppo (anche la prova) */
	dw_ota_chiave k[DW_OTA_CHIAVI_MAX];
	size_t nk = 0;
	if (dw_ota_chiavi_compilate(!pubblica, k, &nk) != DW_OK) {
		printf("RIFIUTATO: chiavi compilate non valide (due chiavi uguali in chiavi/?)\n");
		return USCITA_RIFIUTO;
	}
	printf("Build %s, chiavi fidate:", pubblica ? "pubblica" : "di sviluppo");
	for (size_t i = 0; i < nk; i++)
		printf("%s%s", i ? ", " : " ", dw_ota_ruolo_nome(k[i].ruolo));
	printf("%s\n", nk ? "" : " nessuna");
	/* serie installata simulata: di serie la più vecchia che il rilascio dice di aggiornare (da_serie_minima):
	 * lì valgono tutte le regole della serie (tetto dei 1000 compreso). Per sceglierla soltanto il manifesto
	 * si legge prima della firma: la verifica vera, qui sotto, rifà tutto nell'ordine della PSVITA. */
	const char *fonte = "--serie-installata";
	if (!si) {
		inst = dw_ota_manifesto_analizza((const uint8_t *)mt, ml, false, &g_m2, NULL, 0) ? g_m2.da_serie_minima : 1;
		fonte = "da_serie_minima del manifesto; --serie-installata per un'altra";
	}
	printf("Serie installata simulata: %u (%s)\n", (unsigned)inst, fonte);

	dw_ota_verifica_in in;
	memset(&in, 0, sizeof(in));
	in.chiavi = k;
	in.n_chiavi = nk;
	in.stato = NULL; /* PSVITA senza stato: serie vista = installata */
	in.serie_installata = inst;
	in.modello = 0; /* il modello della PSVITA non si sa: modelli= non si controlla */
	in.sviluppo = !pubblica;
	in.sconosciute_rifiuto = true;
	dw_ota_verifica_out o;
	dw_ota_esito e = dw_ota_verifica((const uint8_t *)mt, ml, (const uint8_t *)sg, sl, &in, &g_m, &o);
	esadecimale(o.sha256, DW_SHA256_SIZE, h);
	printf("manifest.txt: %u byte, SHA-256 %s; manifest.sig: %u byte\n", (unsigned)ml,
	       e == DW_OTA_RIFIUTO_DIMENSIONI ? "non calcolato" : h, (unsigned)sl);
	bool m_privata = contiene_privata(mt, ml) || contiene_privata(sg, sl);
	free(mt);
	if (e != DW_OTA_OK) {
		printf("RIFIUTATO (%s): %s\n", dw_ota_esito_nome(e), o.motivo);
		suggerimenti(e, pubblica, nk, (const uint8_t *)sg, sl, o.sha256, dir);
		free(sg);
		return USCITA_RIFIUTO;
	}
	free(sg);
	esadecimale(o.impronta, DW_SHA256_SIZE, h);
	printf("Firma verificata con la chiave %s, impronta %s\n", dw_ota_ruolo_nome(k[o.chiave].ruolo), h);
	printf("Canale %s, serie %u, versione %s, formato_dati %u, data %s, tag %s, da_serie_minima %u, %u file\n",
	       dw_ota_canale_nome(g_m.canale), (unsigned)g_m.serie, g_m.versione, (unsigned)g_m.formato_dati, g_m.data,
	       g_m.tag, (unsigned)g_m.da_serie_minima, (unsigned)g_m.n_file);

	unsigned male = 0;
	if (m_privata) {
		printf("PROBLEMA: manifest.txt o manifest.sig contiene \"%s\"\n", PRIVATA);
		male++;
	}
	/* ogni file del manifesto: dimensioni e impronta, niente chiavi private */
	for (size_t i = 0; i < g_m.n_file; i++) {
		const dw_ota_file *f = &g_m.file[i];
		const char *an = dw_ota_app_nome(f->app);
		char p[CLI_PERCORSO_MAX];
		uint8_t sha[DW_SHA256_SIZE];
		unsigned long long byte = 0;
		bool privata = false;
		if (snprintf(p, sizeof(p), "%s/%s/%s", dir, an, f->nome) >= (int)sizeof(p) || !scandisci(p, sha, &byte, &privata)) {
			printf("PROBLEMA: %s/%s manca o non si legge\n", an, f->nome);
			male++;
			continue;
		}
		if (byte != f->byte || memcmp(sha, f->sha256, DW_SHA256_SIZE) != 0) {
			printf("PROBLEMA: %s/%s diverso dal manifesto (%llu byte, il manifesto dice %u%s)\n", an, f->nome, byte,
			       (unsigned)f->byte, byte == f->byte ? ", impronta diversa" : "");
			male++;
		}
		if (privata) {
			printf("PROBLEMA: %s/%s contiene \"%s\"\n", an, f->nome, PRIVATA);
			male++;
		}
	}
	/* nessun file in più: nelle cartelle delle app (nomi esatti, maiuscole comprese) e nella cartella */
	for (int a = 0; a < DW_OTA_APP_N; a++) {
		const char *an = dw_ota_app_nome((dw_ota_app)a);
		if (!elenca_app(dir, (dw_ota_app)a)) {
			male++;
			continue;
		}
		for (size_t i = 0; i < g_el[a].n; i++) {
			if (!dw_ota_manifesto_file(&g_m, (dw_ota_app)a, g_el[a].v[i].nome)) {
				printf("PROBLEMA: %s/%s: file in più, non nel manifesto\n", an, g_el[a].v[i].nome);
				male++;
			}
		}
	}
	DIR *d = opendir(dir);
	if (!d) {
		printf("PROBLEMA: cartella %s non letta\n", dir);
		male++;
	} else {
		struct dirent *de;
		while ((de = readdir(d)) != NULL) {
			const char *n = de->d_name;
			if (strcmp(n, ".") == 0 || strcmp(n, "..") == 0 || strcmp(n, "manifest.txt") == 0 ||
			    strcmp(n, "manifest.sig") == 0 || strcmp(n, "dreamware") == 0 || strcmp(n, "aggiorna") == 0)
				continue;
			printf("PROBLEMA: %s: in più nella cartella di rilascio (solo manifest.txt, manifest.sig, dreamware/, "
			       "aggiorna/)\n",
			       n);
			male++;
		}
		closedir(d);
	}
	/* versione.txt delle due app coerente con il manifesto */
	for (int a = 0; a < DW_OTA_APP_N; a++) {
		dw_ota_versione_txt v;
		char mot[200];
		if (!versione_leggi(dir, (dw_ota_app)a, &v)) {
			male++;
			continue;
		}
		if (!dw_ota_versione_coerente(&g_m, (dw_ota_app)a, &v, pubblica, mot, sizeof(mot))) {
			printf("PROBLEMA: %s\n", mot);
			male++;
		}
	}
	if (o.ritirata)
		printf("AVVISO: la serie installata simulata (%u) è fra le ritirate\n", (unsigned)inst);
	if (male) {
		printf("RIFIUTATO: %u %s (sopra)\n", male, male == 1 ? "problema" : "problemi");
		return USCITA_RIFIUTO;
	}
	printf("Asset della Release (nomi):\n  manifest.txt\n  manifest.sig\n");
	for (size_t i = 0; i < g_m.n_file; i++) {
		char asset[DW_OTA_ASSET_MAX];
		if (dw_ota_nome_asset(g_m.file[i].app, g_m.canale, g_m.file[i].nome, asset, sizeof(asset)))
			printf("  %s\n", asset);
	}
	printf("pronto da pubblicare\n");
	return USCITA_OK;
}

int dw_cli_ota(const char *cmd, int argc, char **argv)
{
	if (strcmp(cmd, "ota-manifesto") == 0)
		return ota_manifesto(argc, argv);
	if (strcmp(cmd, "ota-verifica") == 0)
		return ota_verifica(argc, argv);
	if (strcmp(cmd, "ota-chiave") == 0)
		return ota_chiave(argc, argv);
	if (strcmp(cmd, "ota-scarica") == 0)
		return dw_cli_ota_scarica(argc, argv);
	uso_ota();
	return USCITA_USO;
}
