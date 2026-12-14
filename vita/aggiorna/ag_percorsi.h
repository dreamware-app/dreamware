/* SPDX-License-Identifier: AGPL-3.0-or-later
 * Dreamware Aggiornamento (DRMW00002), guardia dei percorsi degli aiuti ag_* (main.c): elenco chiuso dei file che il
 * percorso vero tocca da sé, uguale nella build di sviluppo e in quella pubblica. Nessuna funzione Sce: si prova anche
 * sul PC (core/tests/test_ag_percorsi.c).
 *
 * I file delle due app, il giornale, richiesta.txt e ota.log non passano di qui: li tocca solo
 * vita/common/ota_installa_vita.c, con la guardia di ota_percorsi.h. Qui restano:
 *  - ripristina.richiesta (la scrive dwboot): si guarda, si legge e si toglie all'avvio;
 *  - aggiornamento.in_corso: si toglie alla fine, o alla scadenza del guardiano;
 *  - lingua.txt: si legge;
 *  - versione.txt delle due app: si leggono (il proprio all'avvio, quello di Dreamware nel menu di emergenza).
 * Scrivere, creare e rinominare: niente. Il percorso vero non lo fa mai con gli aiuti ag_*, quindi quegli aiuti non
 * esistono fuori dalle prove (prove.c, SOLO SVILUPPO), che aggiungono anche i loro percorsi (agg_percorso_ok).
 */
#ifndef DW_AGGIORNA_PERCORSI_H
#define DW_AGGIORNA_PERCORSI_H

#include "dwboot_ota.h" /* plugins/dwboot: i segni e i titoli delle due app */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

/* versione installata di Dreamware (versione.txt nella radice dell'app): solo per il menu di emergenza */
#define AG_VERSIONE_DREAMWARE "ux0:app/" DW_DREAMWARE_TITLEID "/versione.txt"
/* la propria versione: mai compilata nei byte dell'eboot.bin (specifica OTA tappa 2, 7a) */
#define AG_VERSIONE_PROPRIA "ux0:app/" DW_AGG_TITLEID "/versione.txt"
/* la lingua scelta nel menu di Dreamware (DW_OI_LINGUA di ota_percorsi.h): si legge soltanto */
#define AG_LINGUA DW_OTA_DIR "/lingua.txt"

/* Guardare (stat) e leggere. */
static inline bool ag_lettura_ok(const char *p)
{
	return p && (strcmp(p, DW_OTA_RIPRISTINA) == 0 || strcmp(p, AG_VERSIONE_DREAMWARE) == 0 ||
	             strcmp(p, AG_VERSIONE_PROPRIA) == 0 || strcmp(p, AG_LINGUA) == 0);
}

/* Cancellare: solo i due segni. */
static inline bool ag_rimozione_ok(const char *p)
{
	return p && (strcmp(p, DW_OTA_RIPRISTINA) == 0 || strcmp(p, DW_OTA_IN_CORSO) == 0);
}

/* Il valore della riga "chiave=valore" di un testo (una per riga), troncato a cap - 1, senza il fine riga; vale la prima
 * riga con quella chiave. false = non c'è. Come ota_kv_str delle prove, ma senza le loro intestazioni, che nella build
 * pubblica questa app non include. */
static inline bool ag_riga(const char *testo, const char *chiave, char *out, size_t cap)
{
	size_t l = strlen(chiave);
	for (const char *p = testo; p && *p && cap;) {
		if (strncmp(p, chiave, l) == 0 && p[l] == '=') {
			size_t n = strcspn(p + l + 1, "\r\n");
			if (n >= cap)
				n = cap - 1;
			memcpy(out, p + l + 1, n);
			out[n] = '\0';
			return true;
		}
		p = strchr(p, '\n');
		if (p)
			p++;
	}
	return false;
}

/* I secondi dall'accensione nella riga "s=" di ripristina.richiesta ("dwboot\ns=<secondi>\n"); false = riga assente o
 * senza numero. */
static inline bool ag_ripristina_secondi(const char *testo, uint64_t *s)
{
	char v[32], *fine = NULL;
	if (!ag_riga(testo, "s", v, sizeof(v)))
		return false;
	unsigned long long x = strtoull(v, &fine, 0);
	if (fine == v)
		return false;
	*s = (uint64_t)x;
	return true;
}

#endif
