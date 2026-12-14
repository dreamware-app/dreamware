/* SPDX-License-Identifier: AGPL-3.0-or-later
 * Dreamware — salvataggio sicuro di un file intero (vedi file_sicuro.h). Il codice è quello di
 * file_save della tappa 1, prima in vita/client/main.c.
 */
#include "file_sicuro.h"

#include "dw/log.h"

#ifdef __vita__
#include <psp2/io/fcntl.h>
#include <psp2/io/stat.h>
#else
#include "finto_sceio.h" /* prove sul PC: core/tests */
#endif

#include <string.h>

/* Percorso per una riga del registro: il nome di un .dwreg è il MAC della PS5 (dw_log_riservato, dw/log.h) */
static const char *per_log(const char *path)
{
	return dw_log_riservato() && strstr(path, ".dwreg") ? "registrazione di una PS5" : path;
}

bool dwf_tmp_finisci(const char *tmp, const char *path)
{
	int r = sceIoRename(tmp, path);
	if (r < 0)
		DW_LOGW("file: %s non rinominato (0x%08x): resta il temporaneo", per_log(tmp), (unsigned)r);
	return r >= 0;
}

bool dwf_salva(const char *path, const void *data, size_t len)
{
	char tmp[DWF_PERCORSO_MAX];
	if ((size_t)snprintf(tmp, sizeof(tmp), "%s.tmp", path) >= sizeof(tmp))
		return false;
	/* il .tmp è ancora l'unica copia (rinomina non riuscita prima): al suo posto, prima di
	 * riscriverlo; se la rinomina non riesce neanche ora il .tmp non si tocca e il salvataggio
	 * non riesce (la lettura continua a usare il .tmp intero) */
	SceIoStat st;
	if (sceIoGetstat(path, &st) < 0 && sceIoGetstat(tmp, &st) >= 0 && !dwf_tmp_finisci(tmp, path))
		return false;
	SceUID fd = sceIoOpen(tmp, SCE_O_WRONLY | SCE_O_CREAT | SCE_O_TRUNC, 0666);
	if (fd < 0) {
		DW_LOGE("file: %s non scrivibile (0x%08x)", per_log(tmp), (unsigned)fd);
		return false;
	}
	const char *p = (const char *)data;
	size_t done = 0;
	while (done < len) {
		int w = sceIoWrite(fd, p + done, (SceSize)(len - done));
		if (w <= 0)
			break;
		done += (size_t)w;
	}
	int sync_r = sceIoSyncByFd(fd, 0);
	int close_r = sceIoClose(fd);
	if (done < len || close_r < 0) {
		sceIoRemove(tmp); /* il file vecchio resta com'era */
		DW_LOGE("file: %s non salvato (scritti %u byte su %u: memory card piena?)", per_log(path), (unsigned)done,
		        (unsigned)len);
		return false;
	}
	static bool sync_warned;
	if (sync_r < 0 && !sync_warned) {
		sync_warned = true;
		DW_LOGW("file: sync sulla memory card non riuscito (0x%08x)", (unsigned)sync_r);
	}
	sceIoRemove(path); /* se manca: errore innocuo */
	return dwf_tmp_finisci(tmp, path);
}

/* Il file vero o, se manca, il .tmp; con finisci si prova anche a finire la rinomina. */
static FILE *apri_lettura(const char *path, bool finisci)
{
	FILE *f = fopen(path, "rb");
	if (f)
		return f;
	char tmp[DWF_PERCORSO_MAX];
	SceIoStat st;
	if (sceIoGetstat(path, &st) >= 0 || (size_t)snprintf(tmp, sizeof(tmp), "%s.tmp", path) >= sizeof(tmp) ||
	    sceIoGetstat(tmp, &st) < 0)
		return NULL; /* il file c'è ma non si apre, o non c'è nessuno dei due */
	DW_LOGW("file: %s mancante, uso il file temporaneo", per_log(path));
	if (!finisci)
		return fopen(tmp, "rb");
	return fopen(dwf_tmp_finisci(tmp, path) ? path : tmp, "rb");
}

FILE *dwf_apri_lettura(const char *path)
{
	return apri_lettura(path, true);
}

FILE *dwf_apri_lettura_solo(const char *path)
{
	return apri_lettura(path, false);
}
