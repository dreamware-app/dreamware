/* SPDX-License-Identifier: AGPL-3.0-or-later
 * dwcli ota-scarica — prova dal PC dello scaricamento degli aggiornamenti OTA (tappa 3), con lo stesso
 * codice della PSVITA (dw/scarico.h): solo github.com e *.githubusercontent.com, https, al massimo 3
 * rimandi, ripresa con Range, mai un byte oltre la dimensione dichiarata, SHA-256 mentre scrive.
 *
 *   dwcli ota-scarica --url URL --out FILE [--max N] [--range N] [--stop N] [--ca FILE.pem]
 *                     [--timeout MS] [--annulla MS] [--memoria] [-v]
 *
 *   --max N      dimensione dichiarata (come nel manifesto): il file deve avere proprio N byte, mai uno
 *                in più; senza, al massimo 64 MiB (in memoria 16 KiB)
 *   --range N    ripresa: il file --out deve avere almeno N byte; si accorcia a N e si chiede il resto
 *                ("Range: bytes=N-"; 206 = in coda, 200 = da capo)
 *   --stop N     si ferma apposta dopo N byte ricevuti (per provare la ripresa)
 *   --ca FILE    radici al posto di third_party/ca-certs/ota-ca.pem (un file sbagliato prova le radici
 *                di riserva compilate)
 *   --timeout MS attesa massima di ogni connessione e lettura (di serie 15 s)
 *   --annulla MS annullamento dopo MS millisecondi, come quando parte una partita (dice quanto ci
 *                mette a fermarsi)
 *   --memoria    in memoria, come manifesto e firma (al massimo --max byte, di serie 16 KiB); con --out
 *                il risultato si salva anche nel file
 * Nessun segreto: niente token, niente cookie; GitHub vede solo indirizzo IP, ora e "Dreamware".
 * Uscita: 0 = scaricato, 1 = non riuscito, 2 = errore d'uso.
 */
#include "ota_cli.h"

#include "dw/common.h"
#include "dw/log.h"
#include "dw/net.h"
#include "dw/scarico.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#include <io.h>
#else
#include <unistd.h>
#endif

#define MEMORIA_DI_SERIE 16384u

static void uso_scarica(void)
{
	fprintf(stderr,
	        "Uso (aggiornamenti OTA, prova dello scaricamento):\n"
	        "  dwcli ota-scarica --url URL --out FILE [--max N] [--range N] [--stop N] [--ca FILE.pem]\n"
	        "        [--timeout MS] [--annulla MS] [--memoria] [-v]\n"
	        "        --max N    dimensione dichiarata: proprio N byte, mai uno in più\n"
	        "        --range N  ripresa da N byte (il file si accorcia a N, poi \"Range: bytes=N-\")\n"
	        "        --stop N   si ferma apposta dopo N byte (prova della ripresa)\n"
	        "        --ca FILE  radici al posto di ota-ca.pem (un file sbagliato prova la riserva)\n"
	        "        --annulla MS  annullamento dopo MS ms (come una partita che parte)\n"
	        "        --memoria  in memoria come manifesto e firma (di serie al massimo 16 KiB)\n");
}

/* numero decimale senza segno, solo cifre */
static bool numero(const char *s, uint64_t *out)
{
	if (!s || !*s || strlen(s) > 18)
		return false;
	uint64_t v = 0;
	for (const char *p = s; *p; p++) {
		if (*p < '0' || *p > '9')
			return false;
		v = v * 10u + (uint64_t)(*p - '0');
	}
	*out = v;
	return true;
}

/* --annulla MS: l'annullamento arriva dopo MS millisecondi (come una partita che parte) */
static uint64_t g_annulla_alle;

static bool annulla_ora(void *user)
{
	(void)user;
	return g_annulla_alle && dw_time_ms() >= g_annulla_alle;
}

/* accorcia il file a n byte; false se non si può o se è più corto */
static bool accorcia(const char *path, uint64_t n)
{
	FILE *f = fopen(path, "r+b");
	if (!f)
		return false;
	bool ok = false;
	if (fseek(f, 0, SEEK_END) == 0) {
		long long len = (long long)ftell(f);
		if (len >= 0 && (uint64_t)len >= n) {
#ifdef _WIN32
			ok = _chsize_s(_fileno(f), (long long)n) == 0;
#else
			ok = ftruncate(fileno(f), (off_t)n) == 0;
#endif
		}
	}
	fclose(f);
	return ok;
}

static void esadecimale(const uint8_t *b, size_t n, char *out) { dw_hex_encode(b, n, out, 2 * n + 1); }

int dw_cli_ota_scarica(int argc, char **argv)
{
	const char *url = NULL, *out_path = NULL, *ca = DW_OTA_CA_DEFAULT;
	uint64_t max = 0, range = 0, stop = 0, timeout = 0, annulla = 0;
	bool memoria = false, con_range = false;
	for (int i = 2; i < argc; i++) {
		const char *a = argv[i];
		bool v = i + 1 < argc;
		if (strcmp(a, "--url") == 0 && v)
			url = argv[++i];
		else if (strcmp(a, "--out") == 0 && v)
			out_path = argv[++i];
		else if (strcmp(a, "--ca") == 0 && v)
			ca = argv[++i];
		else if (strcmp(a, "--max") == 0 && v) {
			if (!numero(argv[++i], &max) || max == 0) {
				uso_scarica();
				return 2;
			}
		} else if (strcmp(a, "--range") == 0 && v) {
			if (!numero(argv[++i], &range)) {
				uso_scarica();
				return 2;
			}
			con_range = true;
		} else if (strcmp(a, "--stop") == 0 && v) {
			if (!numero(argv[++i], &stop) || stop == 0) {
				uso_scarica();
				return 2;
			}
		} else if (strcmp(a, "--timeout") == 0 && v) {
			if (!numero(argv[++i], &timeout) || timeout == 0 || timeout > 600000) {
				uso_scarica();
				return 2;
			}
		} else if (strcmp(a, "--annulla") == 0 && v) {
			if (!numero(argv[++i], &annulla) || annulla == 0) {
				uso_scarica();
				return 2;
			}
		} else if (strcmp(a, "--memoria") == 0)
			memoria = true;
		else if (strcmp(a, "-v") == 0)
			dw_log_set_level(DW_LOG_DEBUG);
		else {
			fprintf(stderr, "Opzione sconosciuta o senza valore: %s\n", a);
			uso_scarica();
			return 2;
		}
	}
	if (!url || (!out_path && !memoria) || (memoria && (con_range || stop))) {
		uso_scarica();
		return 2;
	}
	if (con_range && !accorcia(out_path, range)) {
		fprintf(stderr, "--range %lu: %s non c'è o è più corto\n", (unsigned long)range, out_path);
		return 2;
	}

	/* i comandi ota- partono prima dell'inizializzazione della rete di main.c */
	if (dw_net_init() != DW_OK) {
		fprintf(stderr, "Rete non inizializzata.\n");
		return 1;
	}
	dw_scarico_tls t;
	if (dw_scarico_tls_apri(&t, ca) != DW_OK) {
		fprintf(stderr, "Nessuna radice TLS caricata.\n");
		dw_net_shutdown();
		return 1;
	}
	printf("Radici TLS: %d da %s, %d di riserva compilate\n", t.ca ? dw_https_ca_count(t.ca) : 0, ca,
	       t.riserva ? dw_https_ca_count(t.riserva) : 0);

	uint8_t *mem = NULL;
	dw_scarico_req q;
	memset(&q, 0, sizeof(q));
	q.url = url;
	q.timeout_ms = (int)timeout;
	q.stop_dopo = stop;
	if (memoria) {
		size_t cap = max ? (size_t)max : MEMORIA_DI_SERIE;
		mem = (uint8_t *)malloc(cap);
		if (!mem) {
			dw_scarico_tls_chiudi(&t);
			dw_net_shutdown();
			return 1;
		}
		q.mem = mem;
		q.mem_cap = cap;
	} else {
		q.file = out_path;
		q.riprendi = con_range;
		q.dimensione = max;
	}

	if (annulla) {
		g_annulla_alle = dw_time_ms() + annulla;
		dw_scarico_tls_annulla(&t, annulla_ora, NULL);
	}
	dw_scarico_esito es;
	dw_err e = dw_https_scarica(&t, &q, &es);
	uint64_t fermo = dw_time_ms();
	dw_scarico_tls_chiudi(&t);
	dw_net_shutdown();
	if (annulla && es.fine == DW_SCARICO_ANNULLATO)
		printf("Annullato: fermo %lu ms dopo la richiesta di annullamento\n",
		       (unsigned long)(fermo > g_annulla_alle ? fermo - g_annulla_alle : 0));

	for (int i = 0; i < es.n_passi; i++) {
		const dw_scarico_passo *p = &es.passi[i];
		printf("  passo %d: %-40s HTTP %d  %5u ms%s\n", i + 1, p->host, p->status, (unsigned)p->ms,
		       p->con_riserva ? "  (radici di riserva)" : "");
	}
	printf("Rimandi seguiti: %d\n", es.n_passi > 0 ? es.n_passi - 1 : 0);
	printf("Esito: %s", dw_scarico_fine_testo(es.fine));
	if (es.fine == DW_SCARICO_RETE)
		printf(" (%s)", dw_err_str(e));
	if (es.fine == DW_SCARICO_URL || es.fine == DW_SCARICO_RIMANDO || es.fine == DW_SCARICO_TROPPI_RIMANDI)
		printf(": %s", dw_url_esito_testo(es.url_esito));
	if (es.fine == DW_SCARICO_HTTP && es.n_passi > 0)
		printf(": HTTP %d", es.passi[es.n_passi - 1].status);
	printf("\n");
	printf("Byte: %lu già presenti, %lu ricevuti, %lu in tutto%s%s\n", (unsigned long)es.da,
	       (unsigned long)es.ricevuti, (unsigned long)es.dimensione, es.ripreso ? " (ripreso: 206)" : "",
	       es.ricominciato ? " (ricominciato da capo)" : "");
	double kib_s = es.ms_dati ? (double)es.ricevuti / 1024.0 / ((double)es.ms_dati / 1000.0) : 0.0;
	printf("Tempi: %u ms in tutto, %u ms di dati (%.0f KiB/s)\n", (unsigned)es.ms_totale, (unsigned)es.ms_dati,
	       kib_s);
	int rc = e == DW_OK ? 0 : 1;
	if (e == DW_OK) {
		char hex[2 * DW_SHA256_SIZE + 1];
		esadecimale(es.sha256, DW_SHA256_SIZE, hex);
		printf("SHA-256: %s\n", hex);
		if (memoria && out_path) {
			FILE *f = fopen(out_path, "wb");
			if (!f || fwrite(mem, 1, (size_t)es.dimensione, f) != (size_t)es.dimensione) {
				fprintf(stderr, "%s non scritto\n", out_path);
				rc = 1;
			}
			if (f && fclose(f) != 0)
				rc = 1;
		}
	}
	free(mem);
	return rc;
}
