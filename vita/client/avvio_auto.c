/* SPDX-License-Identifier: AGPL-3.0-or-later
 * Dreamware — la riga del plugin d'avvio nel config.txt dei plugin (vedi avvio_auto.h).
 */
#include "avvio_auto.h"

#include "dw/avvio_riga.h"
#include "dw/log.h"

#ifdef __vita__
#include <psp2/io/fcntl.h>
#include <psp2/io/stat.h>
#include <psp2/kernel/threadmgr.h>
#else
#include "finto_sceio.h" /* prove sul PC: core/tests */
#endif

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* i due posti dove guarda taiHEN, nel suo ordine */
static const char *const CONFIG[] = {"ux0:tai/config.txt", "ur0:tai/config.txt"};
#define CONFIG_N (sizeof(CONFIG) / sizeof(CONFIG[0]))
#define COPIA ".dreamware" /* né .bak né .tmp: quelli li usa AutoPlugin2 */

#define FILE_MANCA ((int)0x80010002) /* non c'è: ogni altro errore vuol dire "non si sa" */

/* Un config.txt non è tornato com'era: in questo avvio non si tocca più niente, se no un secondo tentativo metterebbe il file
 * rovinato al posto della copia buona */
static bool g_rovinato;

typedef struct {
	char *testo; /* NULL = questo file non c'è */
	size_t n;
	char aggiunta[DW_AVVIO_AGGIUNTA_MAX]; /* "" = la riga c'è già */
} config_txt;

/* Il file intero in memoria, da liberare: AVV_OK, o AVV_MANCA, AVV_STRANO (troppo grande), AVV_LETTURA con testo NULL. */
static avv_esito leggi(const char *path, char **testo, size_t *n)
{
	*testo = NULL;
	*n = 0;
	SceUID fd = sceIoOpen(path, SCE_O_RDONLY, 0);
	if (fd == FILE_MANCA)
		return AVV_MANCA;
	avv_esito e = AVV_LETTURA;
	int r = (int)fd;
	if (fd >= 0) {
		const SceOff lungo = sceIoLseek(fd, 0, SCE_SEEK_END);
		size_t letti = 0;
		r = (int)lungo;
		if (lungo > (SceOff)DW_AVVIO_FILE_MAX) {
			e = AVV_STRANO;
		} else if (lungo >= 0 && sceIoLseek(fd, 0, SCE_SEEK_SET) == 0 && (*testo = (char *)malloc((size_t)lungo + 1)) != NULL) {
			/* si chiede un byte in più: se arriva, il file non è quello che diceva di essere */
			while (letti <= (size_t)lungo && (r = sceIoRead(fd, *testo + letti, (SceSize)((size_t)lungo + 1 - letti))) > 0)
				letti += (size_t)r;
			if (r == 0 && letti == (size_t)lungo) {
				*n = letti;
				e = AVV_OK;
			}
		}
		sceIoClose(fd);
	}
	if (e != AVV_OK) {
		DW_LOGW("apertura automatica: %s non letto (0x%08x)", path, (unsigned)r);
		free(*testo);
		*testo = NULL;
	}
	return e;
}

/* Dopo una scrittura: se non si legge si insiste per poco più di un secondo. Appena dopo uno standby la scheda può non
 * rispondere, e un file sano sembrerebbe rovinato. */
static avv_esito rileggi(const char *path, char **testo, size_t *n)
{
	avv_esito e = leggi(path, testo, n);
	for (int i = 0; i < 4 && e != AVV_OK; i++) {
		sceKernelDelayThread(300 * 1000);
		e = leggi(path, testo, n);
	}
	return e;
}

/* Il file appena scritto, riletto adesso, è a seguito da b? */
static bool uguale(const char *path, const char *a, size_t na, const char *b, size_t nb)
{
	char *t;
	size_t n;
	const bool si = rileggi(path, &t, &n) == AVV_OK && n == na + nb && memcmp(t, a, na) == 0 && memcmp(t + na, b, nb) == 0;
	free(t);
	return si;
}

/* n byte in una scrittura sola, poi sulla scheda. true = nessun errore, neanche dal sync: la rilettura può venire dalla
 * memoria, e allora che i byte non sono sulla scheda lo dice solo lui. Che siano giusti lo dice la rilettura. */
static bool scrivi(const char *path, int modo, const char *p, size_t n)
{
	SceUID fd = sceIoOpen(path, modo, 0666);
	if (fd < 0) {
		DW_LOGW("apertura automatica: %s non si apre in scrittura (0x%08x)", path, (unsigned)fd);
		return false;
	}
	const int w = n > 0 ? (int)sceIoWrite(fd, p, (SceSize)n) : 0, s = sceIoSyncByFd(fd, 0), c = sceIoClose(fd);
	if (w != (int)n || s < 0 || c < 0)
		DW_LOGW("apertura automatica: %s: scritti %d byte su %u (0x%08x), sync 0x%08x, chiusura 0x%08x", path, w < 0 ? 0 : w,
		        (unsigned)n, (unsigned)w, (unsigned)s, (unsigned)c);
	return w == (int)n && s >= 0 && c >= 0;
}

/* Copia di sicurezza accanto al file. Quella che c'è resta se comincia con tutto il testo di adesso: o è uguale, o ha di più
 * perché config.txt ha perso la fine (corrente, scheda guasta) e quella è l'unica copia intera. Se no si toglie, ma solo quando
 * la nuova è scritta e riletta. */
static bool copia(const char *path, const config_txt *f)
{
	char buona[48], nuova[48];
	snprintf(buona, sizeof(buona), "%s" COPIA, path);
	snprintf(nuova, sizeof(nuova), "%s" COPIA ".tmp", path);
	char *t;
	size_t n;
	const bool tieni = leggi(buona, &t, &n) == AVV_OK && n >= f->n && memcmp(t, f->testo, f->n) == 0;
	free(t);
	if (tieni)
		return true;
	if (!scrivi(nuova, SCE_O_WRONLY | SCE_O_CREAT | SCE_O_TRUNC, f->testo, f->n) || !uguale(nuova, f->testo, f->n, "", 0)) {
		sceIoRemove(nuova);
		return false;
	}
	sceIoRemove(buona); /* la rinomina sopra un file che c'è non riesce; se manca: errore innocuo */
	return sceIoRename(nuova, buona) >= 0;
}

/* L'aggiunta non è venuta bene: il contenuto di prima, dalla memoria. Di solito quello che c'era è intatto (si è scritto solo in
 * fondo) e basta accorciare il file. Mai troncarlo per riscriverlo: senza corrente resterebbe vuoto. true = è com'era. */
static bool rimetti(const char *path, const config_txt *f)
{
	char *ora;
	size_t n;
	if (rileggi(path, &ora, &n) != AVV_OK)
		return false;
	const bool intatto = n >= f->n && memcmp(ora, f->testo, f->n) == 0;
	free(ora);
	if (intatto && n == f->n)
		return true;
	if (!intatto)
		scrivi(path, SCE_O_WRONLY, f->testo, f->n);
	if (n > f->n) {
		SceUID fd = sceIoOpen(path, SCE_O_WRONLY, 0666);
		SceIoStat st;
		memset(&st, 0, sizeof(st));
		st.st_size = (SceOff)f->n;
		if (fd >= 0) {
			sceIoChstatByFd(fd, &st, SCE_CST_SIZE); /* com'è andata lo dice la rilettura */
			sceIoSyncByFd(fd, 0);
			sceIoClose(fd);
		}
	}
	return uguale(path, f->testo, f->n, "", 0);
}

static avv_esito aggiungi(const char *path, const config_txt *f)
{
	const size_t l = strlen(f->aggiunta);
	if (scrivi(path, SCE_O_WRONLY | SCE_O_APPEND, f->aggiunta, l) && uguale(path, f->testo, f->n, f->aggiunta, l)) {
		DW_LOGI("apertura automatica: riga aggiunta in fondo a %s (%u byte, ora %u)", path, (unsigned)f->n, (unsigned)(f->n + l));
		return AVV_OK;
	}
	const bool com_era = rimetti(path, f);
	g_rovinato = !com_era;
	DW_LOGE("apertura automatica: %s: aggiunta non riuscita, %s", path,
	        com_era ? "è com'era prima" : "e NON è com'era: la copia è " COPIA);
	return com_era ? AVV_SCRITTURA : AVV_ROVINATO;
}

static void libera(config_txt f[CONFIG_N])
{
	for (size_t i = 0; i < CONFIG_N; i++)
		free(f[i].testo);
}

/* Tutti e due i file, poi libera(f). AVV_OK = ce n'è almeno uno e tutti quelli che ci sono vanno bene; manca: in almeno uno la
 * riga non c'è. */
static avv_esito leggi_tutti(config_txt f[CONFIG_N], bool *manca)
{
	avv_esito male = AVV_OK;
	bool uno = false;
	*manca = false;
	memset(f, 0, CONFIG_N * sizeof(f[0]));
	if (g_rovinato)
		return AVV_ROVINATO;
	for (size_t i = 0; i < CONFIG_N; i++) {
		avv_esito e = leggi(CONFIG[i], &f[i].testo, &f[i].n);
		if (e == AVV_MANCA)
			continue;
		if (e == AVV_OK) {
			static const char *const COME[] = {"la riga c'è", "la riga manca", "è vuoto, non è un testo o è troppo grande",
			                                   "taiHEN smette di leggerlo prima della fine"};
			const dw_avvio_esito r = dw_avvio_guarda(f[i].testo, f[i].n, f[i].aggiunta);
			DW_LOGI("apertura automatica: %s, %u byte: %s", CONFIG[i], (unsigned)f[i].n, COME[r]);
			*manca = *manca || r == DW_AVVIO_MANCA;
			e = r == DW_AVVIO_ATTIVA || r == DW_AVVIO_MANCA ? AVV_OK : AVV_STRANO;
		}
		uno = true;
		if (e != AVV_OK)
			male = e;
	}
	return male != AVV_OK ? male : uno ? AVV_OK : AVV_MANCA;
}

avv_stato avv_guarda(bool dwboot_visto, avv_esito *perche)
{
	avv_esito e = AVV_OK;
	avv_stato s = AVV_ATTIVA;
	if (!dwboot_visto) {
		config_txt f[CONFIG_N];
		bool manca;
		e = leggi_tutti(f, &manca);
		libera(f);
		s = e != AVV_OK ? AVV_NON_SI_PUO : manca ? AVV_DA_ATTIVARE : AVV_DA_RIAVVIARE;
	}
	if (perche)
		*perche = e;
	return s;
}

avv_esito avv_attiva(void)
{
	config_txt f[CONFIG_N];
	bool manca;
	avv_esito e = leggi_tutti(f, &manca); /* riletti adesso: possono essere cambiati da quando si è guardato */
	/* prima tutte le copie: se una non riesce non si è ancora toccato nessun config.txt */
	for (size_t i = 0; i < CONFIG_N && e == AVV_OK; i++)
		if (f[i].aggiunta[0] && !copia(CONFIG[i], &f[i]))
			e = AVV_COPIA;
	for (size_t i = 0; i < CONFIG_N && e == AVV_OK; i++)
		if (f[i].aggiunta[0])
			e = aggiungi(CONFIG[i], &f[i]);
	libera(f);
	return e;
}
