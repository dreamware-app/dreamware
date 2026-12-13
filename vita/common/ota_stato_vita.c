/* SPDX-License-Identifier: AGPL-3.0-or-later
 * Dreamware — stato degli aggiornamenti OTA sulla PSVITA (vedi ota_stato_vita.h): i file di
 * ux0:data/dreamware-ota letti e scritti con la logica del core e il salvataggio sicuro.
 */
#include "ota_stato_vita.h"

#include "dwboot_ota.h" /* DW_OTA_DIR, DW_OTA_SERIE_VISTA, DW_OTA_REVOCATE */
#include "file_sicuro.h"

#include "dw/log.h"

#include <psp2/io/stat.h>

#include <stdio.h>
#include <stdlib.h>

/* testo letto al massimo da un file dello stato: revocate.txt intero ne usa meno di 5 KB */
#define TESTO_MAX 8192

#define TESTO_MANCA (-1)  /* né il file né il suo .tmp */
#define TESTO_ERRORE (-2) /* c'è, ma non si legge intero */

/* Testo del file (o del suo .tmp, se il file manca) in buf con il NUL, al massimo cap - 1 byte: i byte
 * letti; TESTO_MANCA se non c'è nessuno dei due; TESTO_ERRORE se c'è ma non si apre, la lettura non riesce
 * o è più lungo di cap - 1 byte (riga nel registro). finisci: un .tmp senza il suo file prende il nome
 * vero (è una scrittura: solo per chi può scrivere lo stato). */
static long testo_leggi(const char *path, char *buf, size_t cap, bool finisci)
{
	FILE *f = finisci ? dwf_apri_lettura(path) : dwf_apri_lettura_solo(path);
	if (!f) {
		char tmp[DWF_PERCORSO_MAX];
		SceIoStat st;
		if (sceIoGetstat(path, &st) < 0 &&
		    ((size_t)snprintf(tmp, sizeof(tmp), "%s.tmp", path) >= sizeof(tmp) || sceIoGetstat(tmp, &st) < 0))
			return TESTO_MANCA;
		DW_LOGE("ota: %s (o il suo .tmp) c'è ma non si apre", path);
		return TESTO_ERRORE;
	}
	size_t n = fread(buf, 1, cap - 1, f);
	bool errore = ferror(f) != 0;
	bool di_piu = !errore && n == cap - 1 && fgetc(f) != EOF;
	fclose(f);
	if (errore || di_piu) {
		DW_LOGE("ota: %s non letto intero (%s)", path, errore ? "errore di lettura" : "più lungo del massimo");
		return TESTO_ERRORE;
	}
	buf[n] = '\0';
	return (long)n;
}

bool dwo_stato_leggi(dw_ota_stato *s, uint32_t serie_installata, bool finisci_tmp)
{
	dw_ota_stato_iniziale(s, serie_installata);
	char *buf = (char *)malloc(TESTO_MAX);
	if (!buf) {
		DW_LOGE("ota: stato non letto (memoria): niente verifica né salvataggio");
		return false;
	}
	long n = testo_leggi(DW_OTA_SERIE_VISTA, buf, TESTO_MAX, finisci_tmp);
	if (n == TESTO_ERRORE)
		goto errore;
	unsigned ign = dw_ota_serie_vista_leggi(s, n >= 0 ? buf : NULL, n >= 0 ? (size_t)n : 0, serie_installata);
	if (n < 0)
		DW_LOGI("ota: %s mancante: serie vista = installata (%u)", DW_OTA_SERIE_VISTA, (unsigned)serie_installata);
	if (ign)
		DW_LOGW("ota: %s: %u righe non valide ignorate", DW_OTA_SERIE_VISTA, ign);
	n = testo_leggi(DW_OTA_REVOCATE, buf, TESTO_MAX, finisci_tmp);
	if (n == TESTO_ERRORE)
		goto errore;
	ign = dw_ota_revocate_leggi(s, n >= 0 ? buf : NULL, n >= 0 ? (size_t)n : 0);
	if (n < 0)
		DW_LOGI("ota: %s mancante: solo le revoche compilate", DW_OTA_REVOCATE);
	if (ign)
		DW_LOGW("ota: %s: %u righe non valide ignorate", DW_OTA_REVOCATE, ign);
	free(buf);
	DW_LOGI("ota: stato: serie vista stabile %u, prova %u (installata %u); chiavi revocate in revocate.txt: %u",
	        (unsigned)s->vista[DW_OTA_CANALE_STABILE], (unsigned)s->vista[DW_OTA_CANALE_PROVA],
	        (unsigned)serie_installata, (unsigned)s->n_revocate);
	return true;
errore:
	/* mai come "mancante": la verifica si fiderebbe di chiavi revocate e il salvataggio perderebbe revoche
	 * e serie viste (revocate.txt: si può solo aggiungere) */
	free(buf);
	DW_LOGE("ota: stato non letto: niente verifica né salvataggio");
	return false;
}

bool dwo_stato_salva(const dw_ota_stato *s, const dw_ota_manifesto *m, bool *revocate_scritte,
                     bool *serie_scritta)
{
	if (revocate_scritte)
		*revocate_scritte = false;
	if (serie_scritta)
		*serie_scritta = false;
	dw_ota_stato *nuovo = (dw_ota_stato *)malloc(sizeof(*nuovo));
	char *testo = (char *)malloc(DW_OTA_REVOCATE_TESTO_MAX);
	bool ok = false, rc = false, sc = false;
	if (!nuovo || !testo) {
		DW_LOGE("ota: stato non salvato (memoria)");
		goto fine;
	}
	if (!s || !m || !dw_ota_stato_dopo(s, m, nuovo, &rc, &sc)) {
		DW_LOGE("ota: stato non salvato (revoche oltre il massimo o parametri)");
		goto fine;
	}
	if (rc || sc)
		sceIoMkdir(DW_OTA_DIR, 0777); /* se c'è già: errore innocuo */
	/* prima la revoca, poi la serie */
	if (rc) {
		size_t n = dw_ota_revocate_testo(nuovo, testo, DW_OTA_REVOCATE_TESTO_MAX);
		if (n == 0 || !dwf_salva(DW_OTA_REVOCATE, testo, n)) {
			DW_LOGE("ota: %s NON salvato: serie vista lasciata com'era", DW_OTA_REVOCATE);
			goto fine;
		}
		if (revocate_scritte)
			*revocate_scritte = true;
		DW_LOGI("ota: %s salvato (%u chiavi revocate)", DW_OTA_REVOCATE, (unsigned)nuovo->n_revocate);
	}
	if (sc) {
		char sv[DW_OTA_SERIE_VISTA_TESTO_MAX];
		size_t n = dw_ota_serie_vista_testo(nuovo, sv, sizeof(sv));
		if (n == 0 || !dwf_salva(DW_OTA_SERIE_VISTA, sv, n)) {
			DW_LOGE("ota: %s NON salvato", DW_OTA_SERIE_VISTA);
			goto fine;
		}
		if (serie_scritta)
			*serie_scritta = true;
		DW_LOGI("ota: %s salvato (stabile %u, prova %u)", DW_OTA_SERIE_VISTA,
		        (unsigned)nuovo->vista[DW_OTA_CANALE_STABILE], (unsigned)nuovo->vista[DW_OTA_CANALE_PROVA]);
	}
	if (!rc && !sc)
		DW_LOGI("ota: stato invariato (niente revoche nuove, serie non più alta di quella vista)");
	ok = true;
fine:
	free(testo);
	free(nuovo);
	return ok;
}

unsigned dwo_modello(void)
{
	return 0; /* non si sa: vedi ota_stato_vita.h */
}
