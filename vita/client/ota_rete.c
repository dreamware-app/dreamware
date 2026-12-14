/* SPDX-License-Identifier: AGPL-3.0-or-later
 * Dreamware: aggiornamenti OTA, tappa 6: ricerca e scaricamento (vedi ota_rete.h).
 *
 * Il giro dello scaricamento è quello provato con "otaprova scarica" nella tappa 3 e spostato qui: cambiano la fermata
 * (un flag), il registro, la guardia (ota_percorsi.h, come client) e i nuovi tentativi quando cade la rete. Ogni
 * percorso passa dalla guardia; dwf_* e dwo_stato_* scrivono con sceIo diretto, quindi i loro percorsi si controllano
 * prima. Le funzioni dwi_* sono del thread principale: qui serve solo dwi_svuota, chiamata prima di avviare il thread.
 */
#include "ota_rete.h"

#include "file_sicuro.h"
#include "ota_condizioni.h"    /* spazio libero */
#include "ota_installa_vita.h" /* dwi_svuota, guardia e nomi dei file (ota_percorsi.h) */
#include "ota_stato_vita.h"
#include "testi.h" /* dwt_file_accorda */
#include "tls_vita.h" /* DWTLS_STACK, DWTLS_OTA_CA_PATH */

#include "dw/crypto.h"
#include "dw/net.h" /* dw_time_ms, dw_sleep_ms */
#include "dw/ota_piano.h"
#include "dw/thread.h"

#include <psp2/io/fcntl.h>
#include <psp2/io/stat.h>
#include <psp2/kernel/threadmgr.h>
#include <psp2/net/netctl.h>
#include <psp2/rtc.h>

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define PERCORSO 192
#define FILE_RIFIUTATO (-1) /* percorso rifiutato dalla guardia, come DWI_RIFIUTATO */
#define FILE_MANCA ((int)0x80010002) /* non c'è: ogni altro errore vuol dire "non si sa" */
#define RIPROVA_MIN_MS 1000u /* fra una connessione persa e il nuovo tentativo, anche se il Wi-Fi c'è */
#define STANDBY_US 3000000   /* l'orologio corre più del processo di almeno tanto: c'è stato uno standby */

/* Quello che resta da una CERCA fino a dwo_rete_libera: SCARICA usa proprio questi byte. */
typedef struct {
	uint8_t testo[DW_OTA_MANIFESTO_MAX], firma[DW_OTA_FIRMA_MAX];
	size_t testo_n, firma_n;
	dw_ota_stato stato;
	dw_ota_manifesto m;
	dw_ota_verifica_out v;
	bool confronto; /* CERCA_FILE riuscita: i campi qui sotto valgono */
	bool cambia[DW_OTA_FILE_MAX];
	unsigned n;
	uint64_t byte, copie;
} pacco;

static struct {
	bool nato; /* mtx creato, la prima volta che serve */
	SceKernelLwMutexWork mtx;
	dw_thread *th;
	pacco *p;
	/* scritti dal thread del lavoro finché è vivo, poi solo da chi chiama */
	dwo_rete_esito esito;
	bool da_prendere;
	struct {
		bool revocate, serie, apposta;
		unsigned pronti, gia;
		uint64_t ricevuti;
		uint32_t ms;
	} num;
	/* avanzamento, sotto mtx: lo scrive il thread del lavoro, lo legge dwo_rete_stato */
	dwo_rete_fase fase;
	unsigned riprova, file;
	dw_ota_avanzamento av; /* byte_ora a parte, in g_byte_ora */
	uint64_t dopo;         /* byte già in scarico/ dei file non ancora guardati */
	uint64_t parte;        /* il .part del file in corso, finché non arriva niente di nuovo */
	uint32_t barra, inizio;
	uint64_t t0; /* da qui si stima il tempo */
	bool riparte; /* c'è stata una rilettura o un'interruzione: la stima ricomincia al primo byte nuovo */
} G;

static volatile int g_corre, g_ferma;
static volatile uint32_t g_byte_ora; /* un file ha al massimo 16 MB; lo scrive il thread prima di ogni lettura */

#if DW_BUILD_SVILUPPO
static const dwo_rete_prove *g_prova;
static uint32_t g_lento; /* dwo_rete_prova_lento: ms, 0 = niente */
#endif

static void blocca(void) { sceKernelLockLwMutex(&G.mtx, 1, NULL); }
static void sblocca(void) { sceKernelUnlockLwMutex(&G.mtx, 1); }

/* ------------------------------------------------------------ registro, fermata, canale */

static void riga(dw_log_level l, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
static void riga(dw_log_level l, const char *fmt, ...)
{
	char t[920];
	va_list ap;
	va_start(ap, fmt);
	vsnprintf(t, sizeof(t), fmt, ap);
	va_end(ap);
#if DW_BUILD_SVILUPPO
	if (g_prova && g_prova->riga) {
		g_prova->riga(l, t);
		return;
	}
#endif
	dw_log(l, "ota: %s", t);
}

static bool fermata(void)
{
#if DW_BUILD_SVILUPPO
	if (g_prova && g_prova->ferma && g_prova->ferma())
		return true;
#endif
	return dw_flag_get(&g_ferma) != 0;
}

static dw_ota_canale canale(void)
{
#if DW_BUILD_SVILUPPO
	if (g_prova)
		return g_prova->canale;
#endif
	return dwo_rete_canale();
}

static bool salva_stato(void)
{
#if DW_BUILD_SVILUPPO
	if (g_prova)
		return g_prova->salva;
#endif
	return true;
}

dw_ota_canale dwo_rete_canale(void) { return DW_BUILD_SVILUPPO ? DW_OTA_CANALE_PROVA : DW_OTA_CANALE_STABILE; }

bool dwo_rete_possibile(void)
{
	static signed char si = -1; /* tutto compilato: si guarda una volta */
	if (si < 0) {
		const dw_ota_canale c = dwo_rete_canale();
		dw_ota_chiave ch[DW_OTA_CHIAVI_MAX];
		size_t n = 0;
		si = 0;
		if (dw_ota_canale_repo(c) && dw_ota_chiavi_compilate(DW_BUILD_SVILUPPO != 0, ch, &n) == DW_OK)
			for (size_t i = 0; i < n; i++)
				if ((ch[i].ruolo == DW_OTA_RUOLO_PROVA) == (c == DW_OTA_CANALE_PROVA)) /* una chiave, un canale */
					si = 1;
	}
	return si == 1;
}

static const char *lavoro_nome(dwo_rete_lavoro l)
{
	return l == DWO_RETE_CERCA ? "ricerca" : l == DWO_RETE_CERCA_FILE ? "ricerca e confronto" : "scaricamento";
}

static void hex32(const uint8_t h[DW_SHA256_SIZE], char out[65])
{
	static const char X[] = "0123456789abcdef";
	for (int i = 0; i < 32; i++) {
		out[2 * i] = X[h[i] >> 4];
		out[2 * i + 1] = X[h[i] & 15];
	}
	out[64] = '\0';
}

/* ------------------------------------------------------------ file, dietro la guardia */

static int rifiuta(const char *p)
{
	riga(DW_LOG_ERROR, "percorso rifiutato dalla guardia: %.200s", p);
	return FILE_RIFIUTATO;
}

static bool esiste(const char *p, SceIoStat *out)
{
	SceIoStat st;
	if (!dw_oi_lettura_ok(DW_OI_CLIENT, p) || sceIoGetstat(p, &st) < 0)
		return false;
	if (out)
		*out = st;
	return true;
}

static SceUID apri_lettura(const char *p)
{
	return dw_oi_lettura_ok(DW_OI_CLIENT, p) ? sceIoOpen(p, SCE_O_RDONLY, 0) : rifiuta(p);
}

static int togli(const char *p)
{
	return dw_oi_rimozione_ok(DW_OI_CLIENT, p) ? sceIoRemove(p) : rifiuta(p);
}

static int cartella(const char *p) /* se c'è già l'errore è innocuo */
{
	return dw_oi_cartella_ok(DW_OI_CLIENT, p) ? sceIoMkdir(p, 0777) : rifiuta(p);
}

static bool salvabile(const char *p) /* dwf_salva scrive anche <p>.tmp */
{
	char tmp[DWF_PERCORSO_MAX];
	if ((size_t)snprintf(tmp, sizeof(tmp), "%s.tmp", p) < sizeof(tmp) && dw_oi_scrittura_ok(DW_OI_CLIENT, p) &&
	    dw_oi_scrittura_ok(DW_OI_CLIENT, tmp))
		return true;
	rifiuta(p);
	return false;
}

static bool salva(const char *p, const void *d, size_t n) { return salvabile(p) && dwf_salva(p, d, n); }

/* byte liberi su ux0, -1 = non letti */
static int64_t libero(void)
{
	dw_ota_condizioni c;
	dwo_condizioni_controlla(0, &c, NULL);
	return c.libero;
}

int dwo_rete_sha(SceUID fd, uint8_t out[DW_SHA256_SIZE], uint64_t *byte, uint8_t *buf, bool (*ferma)(void))
{
	if (fd < 0)
		return fd;
	dw_sha256_ctx c;
	uint64_t tot = 0;
	int r = dw_sha256_init(&c) == DW_OK ? 0 : -1;
	while (r == 0) {
		if (ferma && ferma()) {
			r = 1;
			break;
		}
		int n = sceIoRead(fd, buf, DWO_RETE_PEZZO);
		if (n < 0)
			r = n;
		if (n <= 0)
			break;
		if (dw_sha256_update(&c, buf, (size_t)n) != DW_OK)
			r = -1;
		tot += (uint64_t)n;
	}
	sceIoClose(fd);
	if (r == 0 && dw_sha256_finish(&c, out) != DW_OK)
		r = -1;
	if (byte)
		*byte = tot;
	return r;
}

void dwo_rete_percorso(char *out, size_t cap, const dw_ota_file *f, const char *suffisso)
{
	snprintf(out, cap, "%s/%s/%s%s", DW_OTA_SCARICO, dw_ota_app_nome(f->app), f->nome, suffisso);
}

static void percorso_installato(char *out, size_t cap, const dw_ota_file *f)
{
	snprintf(out, cap, "%s/%s", f->app == DW_OTA_APP_DREAMWARE ? DW_OI_APP_DREAMWARE : DW_OI_APP_AGGIORNA, f->nome);
}

/* Le cartelle di scarico/<app>/<nome> (anche la sottocartella del nome). */
static void cartelle_di(dw_ota_app app, const char *nome)
{
	char p[PERCORSO];
	cartella(DW_OTA_DIR);
	cartella(DW_OTA_SCARICO);
	snprintf(p, sizeof(p), "%s/%s", DW_OTA_SCARICO, dw_ota_app_nome(app));
	cartella(p);
	const char *barra = strchr(nome, '/');
	if (barra) {
		snprintf(p, sizeof(p), "%s/%s/%.*s", DW_OTA_SCARICO, dw_ota_app_nome(app), (int)(barra - nome), nome);
		cartella(p);
	}
}

/* ------------------------------------------------------------ ricorda.txt */

bool dwo_ricorda_leggi(dw_ota_ricorda *r)
{
	char t[DW_OTA_RICORDA_TESTO_MAX + 1]; /* un byte in più: un file troppo lungo si riconosce */
	size_t n = 0;
	FILE *f = salvabile(DW_OI_RICORDA) ? dwf_apri_lettura(DW_OI_RICORDA) : NULL; /* può finire la rinomina del .tmp */
	if (f) {
		n = fread(t, 1, sizeof(t), f);
		if (ferror(f))
			n = 0;
		fclose(f);
	}
	bool ok = dw_ota_ricorda_leggi(f ? t : NULL, n, dwo_rete_canale(), r);
	DW_LOGI("ota: ricorda.txt %s: ultimo controllo %lld, trovata %u %s, avvisata %u, tornata indietro %u%s",
	        ok  ? "letto"
	        : f ? "non valido, si riparte da zero"
	            : "non c'è",
	        (long long)r->controllo, (unsigned)r->trovata, r->versione, (unsigned)r->avvisata, (unsigned)r->saltata,
	        r->saltata_mano ? " a mano" : "");
	return ok;
}

bool dwo_ricorda_salva(const dw_ota_ricorda *r)
{
	char t[DW_OTA_RICORDA_TESTO_MAX];
	size_t n = dw_ota_ricorda_testo(r, t, sizeof(t));
	cartella(DW_OTA_DIR);
	bool ok = n > 0 && salva(DW_OI_RICORDA, t, n);
	if (!ok)
		DW_LOGE("ota: ricorda.txt NON salvato");
	return ok;
}

/* ------------------------------------------------------------ lingua.txt */

void dwo_lingua_accorda(int scelta)
{
	char t[32] = "";
	FILE *f = salvabile(DW_OI_LINGUA) ? dwf_apri_lettura(DW_OI_LINGUA) : NULL;
	if (f) {
		t[fread(t, 1, sizeof(t) - 1, f)] = '\0';
		fclose(f);
	}
	const dwt_file_cosa c = dwt_file_accorda(scelta, f != NULL, t);
	if (c == DWT_FILE_NIENTE)
		return;
	bool ok;
	if (c == DWT_FILE_TOGLI) {
		ok = sceIoRemove(DW_OI_LINGUA) >= 0;
	} else {
		const int n = snprintf(t, sizeof(t), "lingua=%d\n", scelta);
		cartella(DW_OTA_DIR);
		ok = salva(DW_OI_LINGUA, t, (size_t)n);
	}
	if (ok)
		DW_LOGI("ota: lingua.txt %s", c == DWT_FILE_TOGLI ? "tolto" : "scritto");
	else
		DW_LOGW("ota: lingua.txt NON %s", c == DWT_FILE_TOGLI ? "tolto" : "scritto");
}

/* ------------------------------------------------------------ esito */

static void esito_inizia(dwo_rete_lavoro l)
{
	memset(&G.esito, 0, sizeof(G.esito));
	G.esito.lavoro = l;
	G.esito.libero = -1;
	G.esito.verifica = DW_OTA_ERRORE;
	memset(&G.num, 0, sizeof(G.num));
}

/* sempre falso: "return non_andato(...)". Lo spazio libero si legge solo per distinguere scheda piena e scheda rotta. */
static bool non_andato(bool file, dw_err e, dw_scarico_fine fine, uint64_t mancano)
{
	G.esito.fine = DWO_RETE_NON_ANDATO;
	G.esito.file = file;
	G.esito.err = e;
	G.esito.scarico = fine;
	G.esito.mancano = mancano;
	G.esito.libero = e == DW_ERR_UNKNOWN || fine == DW_SCARICO_FILE ? libero() : -1;
	return false;
}

dw_ota_avviso dwo_rete_avviso(const dwo_rete_esito *e)
{
	switch (e->fine) {
	case DWO_RETE_FATTO:
	case DWO_RETE_FERMATO:
		break;
	case DWO_RETE_NON_ANDATO:
		return dw_ota_avviso_scarico(e->file, e->err, e->scarico, e->libero, e->mancano);
	case DWO_RETE_VERIFICA:
		return dw_ota_avviso_verifica(e->verifica, e->serie, DW_SERIE, e->formato_ok);
	case DWO_RETE_ROVINATO:
		return DW_OTA_AV_FILE_ROVINATO;
	}
	return DW_OTA_AV_NESSUNO;
}

/* ------------------------------------------------------------ avanzamento */

static void fase_metti(dwo_rete_fase f, unsigned riprova)
{
	blocca();
	G.fase = f;
	G.riprova = riprova;
	sblocca();
}

/* Byte di f già in scarico/: il file intero o quelli del suo .part. */
static uint32_t gia_arrivati(const dw_ota_file *f, bool *intero)
{
	char q[PERCORSO];
	SceIoStat st;
	dwo_rete_percorso(q, sizeof(q), f, "");
	*intero = esiste(q, &st) && (uint64_t)st.st_size == f->byte;
	if (*intero)
		return f->byte;
	dwo_rete_percorso(q, sizeof(q), f, DW_OTA_SUFFISSO_PART);
	if (!esiste(q, &st))
		return 0;
	return (uint64_t)st.st_size < f->byte ? (uint32_t)st.st_size : f->byte;
}

/* Quello che è già in scarico/ all'inizio: la barra parte da lì e il tempo si stima solo su quello che manca. */
static void avanti_inizia(const pacco *p, uint32_t qui[DW_OTA_FILE_MAX])
{
	dw_ota_avanzamento a;
	memset(&a, 0, sizeof(a));
	a.byte = p->byte;
	a.file = p->n;
	uint64_t tutti = 0;
	for (size_t i = 0; i < p->m.n_file; i++) {
		bool intero = false;
		qui[i] = p->cambia[i] ? gia_arrivati(&p->m.file[i], &intero) : 0;
		if (intero) {
			a.byte_fatti += qui[i];
			a.file_fatti++;
		} else {
			a.byte_ora += qui[i];
		}
		tutti += qui[i];
	}
	blocca();
	G.inizio = G.barra = dw_ota_barra(&a, 0);
	a.byte_fatti = a.byte_ora = 0; /* i file si contano quando si sono riletti */
	a.file_fatti = 0;
	G.av = a;
	G.dopo = tutti;
	G.t0 = dw_time_ms();
	sblocca();
}

/* Un file comincia, o ricomincia dopo un'interruzione: parte = byte del suo .part. */
static void avanti_file(uint64_t parte, dwo_rete_fase fase)
{
	blocca();
	g_byte_ora = 0;
	G.parte = parte;
	G.riparte = G.riparte || fase != DWO_RETE_F_SCARICO;
	if (G.fase != DWO_RETE_F_RIPROVO) /* resta finché non arriva il primo byte */
		G.fase = fase;
	sblocca();
}

static void avanti_fatto(uint32_t byte)
{
	blocca();
	g_byte_ora = 0;
	G.parte = 0;
	G.av.byte_fatti += byte;
	G.av.file_fatti++;
	sblocca();
}

/* Finita la rilettura del .part (byte = false) e al primo byte nuovo: la riga torna quella del tempo, dopo
 * un'interruzione solo con il primo byte. Se prima c'è stata una rilettura o un'interruzione il tempo si stima da capo:
 * quei secondi, divisi per i pochi byte nuovi, darebbero minuti quando manca un attimo. */
static void avanti_rete(bool byte)
{
	blocca();
	if (G.riparte && byte) {
		dw_ota_avanzamento a = G.av;
		a.byte_ora = g_byte_ora;
		G.inizio = G.barra = dw_ota_barra(&a, G.barra);
		G.t0 = dw_time_ms();
		G.riparte = false;
	}
	if (G.fase != DWO_RETE_F_RIPROVO || byte)
		G.fase = DWO_RETE_F_SCARICO;
	sblocca();
}

void dwo_rete_stato(dwo_rete_avanti *a)
{
	memset(a, 0, sizeof(*a));
	if (!G.nato)
		return;
	blocca();
	if (G.th) {
		a->lavoro = G.esito.lavoro;
		a->fase = G.fase;
		a->ferma = dw_flag_get(&g_ferma) != 0;
		a->file = G.file;
		a->n_file = G.av.file;
		a->byte_tutti = G.av.byte;
		a->riprova = G.riprova;
		G.av.byte_ora = g_byte_ora;
		a->byte = G.av.byte_fatti + G.dopo + (G.av.byte_ora ? G.av.byte_ora : G.parte);
		a->barra = G.barra = dw_ota_barra(&G.av, G.barra);
		if (G.fase == DWO_RETE_F_SCARICO && !G.riparte)
			a->secondi = dw_ota_tempo(G.inizio, G.barra, dw_time_ms() - G.t0);
	}
	sblocca();
}

/* ------------------------------------------------------------ rete */

/* quello che serve alla funzione di annullamento, chiamata dal thread del lavoro prima di ogni lettura */
typedef struct {
	const dw_scarico_esito *es; /* del file in corso, NULL = manifesto e firma */
	bool in_rete, arriva;       /* in questo tentativo: finita la rilettura, arrivato almeno un byte */
} seguito;

static bool annullato(void *user)
{
	seguito *s = (seguito *)user;
	if (s->es && !s->in_rete && s->es->n_passi > 0) {
		s->in_rete = true;
		avanti_rete(false);
	}
	if (s->es && s->es->ricevuti > 0) {
		g_byte_ora = (uint32_t)(s->es->da + s->es->ricevuti);
		if (!s->arriva) {
			s->arriva = true;
			avanti_rete(true);
		}
	}
	return fermata();
}

/* Testo di un errore dello scaricamento: DW_ERR_REFUSED qui è un rifiuto del client o una risposta di GitHub
 * non accettata, non della console (dw_err_str lo dice per la PS5; revisione della tappa 3). */
static const char *err_str(dw_err e) { return e == DW_ERR_REFUSED ? "rifiutato" : dw_err_str(e); }

/* Una riga del registro per uno scaricamento: esito, rimandi, host e codici HTTP, byte, tempi, velocità.
 * Mai l'indirizzo intero (il link firmato del server dei file). */
static void registro(const char *cosa, dw_err e, const dw_scarico_esito *es)
{
	char passi[400];
	size_t n = 0;
	passi[0] = '\0';
	for (int i = 0; i < es->n_passi && n < sizeof(passi); i++) {
		const dw_scarico_passo *ps = &es->passi[i];
		int k = snprintf(passi + n, sizeof(passi) - n, "%s%s HTTP %d in %u ms%s", i ? " > " : "", ps->host, ps->status,
		                 (unsigned)ps->ms, ps->con_riserva ? " (radici di riserva)" : "");
		if (k < 0)
			break;
		n += (size_t)k;
	}
	char vel[32] = "-", ripresa[64] = "", motivo[96] = "";
	if (es->ms_dati > 0 && es->ricevuti > 0)
		snprintf(vel, sizeof(vel), "%llu KB/s",
		         (unsigned long long)(es->ricevuti * 1000u / es->ms_dati / 1024u));
	if (es->ripreso)
		snprintf(ripresa, sizeof(ripresa), "; ripreso da %llu byte (206)", (unsigned long long)es->da);
	else if (es->ricominciato)
		snprintf(ripresa, sizeof(ripresa), "; ricominciato da capo");
	else if (es->da > 0)
		snprintf(ripresa, sizeof(ripresa), "; %llu byte già nel file", (unsigned long long)es->da);
	if (e != DW_OK)
		snprintf(motivo, sizeof(motivo), " (%s%s%s)", err_str(e),
		         es->fine == DW_SCARICO_URL || es->fine == DW_SCARICO_RIMANDO ? ": " : "",
		         es->fine == DW_SCARICO_URL || es->fine == DW_SCARICO_RIMANDO ? dw_url_esito_testo(es->url_esito) : "");
	riga(e == DW_OK || es->fine == DW_SCARICO_FERMATO ? DW_LOG_INFO : DW_LOG_ERROR,
	     "%s: %s%s; rimandi seguiti %d; %s; %llu byte ricevuti, %llu nel file, in %u ms (dati %u ms, %s)%s", cosa,
	     dw_scarico_fine_testo(es->fine), motivo, es->n_passi > 0 ? es->n_passi - 1 : 0,
	     passi[0] ? passi : "nessuna richiesta", (unsigned long long)es->ricevuti, (unsigned long long)es->dimensione,
	     (unsigned)es->ms_totale, (unsigned)es->ms_dati, vel, ripresa);
}

/* manifest.txt o manifest.sig dell'ultima uscita in memoria (al massimo cap byte); *len i byte arrivati. false =
 * esito già scritto. */
static bool scarica_mem(dw_scarico_tls *t, const char *repo, const char *nome, uint8_t *buf, size_t cap, size_t *len)
{
	char url[DW_URL_MAX];
	*len = 0;
	if (!dw_ota_url_ultimo(repo, nome, url, sizeof(url))) {
		riga(DW_LOG_ERROR, "%s: indirizzo non composto", nome);
		return non_andato(false, DW_ERR_INVALID, DW_SCARICO_PARAMETRI, 0);
	}
	dw_scarico_req r;
	memset(&r, 0, sizeof(r));
	r.url = url;
	r.mem = buf;
	r.mem_cap = cap;
	dw_scarico_esito es;
	dw_err e = dw_https_scarica(t, &r, &es);
	char cosa[48];
	snprintf(cosa, sizeof(cosa), "%s (ultima uscita)", nome);
	registro(cosa, e, &es);
	if (e == DW_OK) {
		*len = (size_t)es.dimensione;
		G.esito.cosa = NULL; /* quelli del primo tentativo non valgono più */
		G.esito.http = 0;
		return true;
	}
	if (es.fine == DW_SCARICO_ANNULLATO) {
		G.esito.fine = DWO_RETE_FERMATO;
		return false;
	}
	G.esito.cosa = nome;
	G.esito.http = es.n_passi > 0 ? es.passi[es.n_passi - 1].status : 0;
	return non_andato(false, e, es.fine, 0);
}

static bool wifi(void)
{
	int st = -1;
	return sceNetCtlInetGetState(&st) >= 0 && st == SCE_NETCTL_STATE_CONNECTED;
}

/* Dopo una ricerca andata male: vale la pena di riprovare? Aspetta DWO_RETE_CERCA_MS; false = no, o fermata. Con l'ora
 * sbagliata o un certificato rifiutato (la pagina di accesso di un hotel) aspettare non serve; senza Wi-Fi non si prova mai. */
static bool cerca_riprova(void)
{
	const dw_ota_avviso av = dwo_rete_avviso(&G.esito);
	if (G.esito.riprovato || G.esito.fine != DWO_RETE_NON_ANDATO || (av != DW_OTA_AV_RISPOSTA && av != DW_OTA_AV_CONNESSIONE))
		return false;
	riga(DW_LOG_INFO, "ricerca: riprovo una volta fra %u s", DWO_RETE_CERCA_MS / 1000u);
	for (uint64_t t0 = dw_time_ms(); dw_time_ms() - t0 < DWO_RETE_CERCA_MS;) {
		if (fermata()) {
			G.esito.fine = DWO_RETE_FERMATO;
			return false;
		}
		dw_sleep_ms(50);
	}
	if (!wifi())
		return false; /* resta l'esito di prima */
	G.esito.riprovato = true;
	return true;
}

/* Prima di riprovare: il Wi-Fi, al massimo DWO_RETE_WIFI_MS (dopo uno standby ci mette qualche secondo).
 * 1 = c'è, 0 = scaduti senza: allora niente DNS né connessione, -1 = fermata. */
static int attesa_rete(void)
{
	uint64_t t0 = dw_time_ms(), ms = 0;
	bool su = false, ferma;
	DW_LOGD("rete: attesa: inizio");
	while (!(ferma = fermata()) && !su && ms < DWO_RETE_WIFI_MS) {
		dw_sleep_ms(50);
		ms = dw_time_ms() - t0;
		su = ms >= RIPROVA_MIN_MS && wifi();
	}
	DW_LOGD("rete: attesa: fine in %u ms: %s", (unsigned)ms, ferma ? "fermata" : su ? "Wi-Fi collegato" : "Wi-Fi assente");
	return ferma ? -1 : su;
}

/* quanto l'orologio è avanti rispetto al processo, che in standby sta fermo */
static int64_t orologio_avanti(void)
{
	SceRtcTick t;
	memset(&t, 0, sizeof(t));
	sceRtcGetCurrentTick(&t);
	return (int64_t)t.tick - (int64_t)dw_time_us();
}

/* ------------------------------------------------------------ CERCA */

dw_ota_esito dwo_rete_verifica(const uint8_t *testo, size_t testo_n, const uint8_t *firma, size_t firma_n,
                               dw_ota_canale can, const dw_ota_stato *st, dw_ota_manifesto *m, dw_ota_verifica_out *v)
{
	char hx[65];
	uint64_t t0 = dw_time_us();
	dw_ota_chiave ch[DW_OTA_CHIAVI_MAX];
	size_t nch = 0;
	if (dw_ota_chiavi_compilate(DW_BUILD_SVILUPPO != 0, ch, &nch) != DW_OK)
		riga(DW_LOG_WARN, "chiavi compilate non valide: nessuna chiave fidata");
	dw_ota_verifica_in in;
	memset(&in, 0, sizeof(in));
	in.chiavi = ch;
	in.n_chiavi = nch;
	in.stato = st;
	in.serie_installata = DW_SERIE;
	in.modello = dwo_modello();
	in.sviluppo = DW_BUILD_SVILUPPO != 0;
	in.sconosciute_rifiuto = false; /* sulla PSVITA le chiavi sconosciute si ignorano */
	dw_ota_esito e = dw_ota_verifica(testo, testo_n, firma, firma_n, &in, m, v);
	uint32_t us = (uint32_t)(dw_time_us() - t0);
	hex32(v->sha256, hx);
	riga(DW_LOG_INFO, "manifest.txt: %u byte, SHA-256 %s; manifest.sig %u byte; verifica in %u,%u ms (%u ECDSA)",
	     (unsigned)testo_n, hx, (unsigned)firma_n, (unsigned)(us / 1000), (unsigned)(us / 100 % 10), v->firme_provate);
	if (e != DW_OTA_OK)
		return e;
	if (m->canale != can) {
		snprintf(v->motivo, sizeof(v->motivo), "manifesto del canale %s, chiesto il canale %s",
		         dw_ota_canale_nome(m->canale), dw_ota_canale_nome(can));
		return v->esito = DW_OTA_RIFIUTO_CANALE;
	}
	size_t a = 0, b = 0;
	if (dw_ota_scontro_part(m, &a, &b)) {
		snprintf(v->motivo, sizeof(v->motivo), "%s %s e %s finirebbero sullo stesso file della cartella di scarico",
		         dw_ota_app_nome(m->file[a].app), m->file[a].nome, m->file[b].nome);
		return v->esito = DW_OTA_RIFIUTO_FORMATO;
	}
	hex32(v->impronta, hx);
	riga(DW_LOG_INFO,
	     "manifesto ACCETTATO con la chiave %s (%s): canale %s, serie %u, versione %s, tag %s, %u file (%llu byte)%s",
	     dw_ota_ruolo_nome(ch[v->chiave].ruolo), hx, dw_ota_canale_nome(m->canale), (unsigned)m->serie, m->versione,
	     m->tag, (unsigned)m->n_file, (unsigned long long)m->byte_totali,
	     v->ritirata ? "; serie installata RITIRATA" : "");
	if (m->sconosciute)
		riga(DW_LOG_WARN, "%u chiavi sconosciute ignorate (la prima: \"%s\")", m->sconosciute, m->sconosciuta);
	if (v->modello_ignoto)
		riga(DW_LOG_INFO, "modello di questa PSVITA non noto: modelli= non controllato");
	return DW_OTA_OK;
}

int dwo_rete_piano(const dw_ota_manifesto *m, bool *cambia, unsigned *n, uint64_t *byte, uint64_t *copie, uint8_t *buf)
{
	*byte = *copie = 0;
	*n = 0;
	uint64_t t0 = dw_time_us();
	for (size_t i = 0; i < m->n_file; i++) {
		const dw_ota_file *f = &m->file[i];
		char p[PERCORSO];
		percorso_installato(p, sizeof(p), f);
		if (!dw_oi_lettura_ok(DW_OI_CLIENT, p))
			return rifiuta(p);
		SceIoStat st;
		st.st_size = 0;
		const char *perche = NULL;
		char det[96];
		if (!esiste(p, &st)) {
			perche = "nuovo (non c'è fra gli installati)";
		} else if ((uint64_t)st.st_size != f->byte) {
			snprintf(det, sizeof(det), "cambia: installato %llu byte, nel manifesto %u", (unsigned long long)st.st_size,
			         (unsigned)f->byte);
			perche = det;
		} else {
			uint8_t h[DW_SHA256_SIZE];
			uint64_t sz = 0;
			int r = dwo_rete_sha(apri_lettura(p), h, &sz, buf, fermata);
			if (r == 1)
				return 1;
			if (r < 0) {
				snprintf(det, sizeof(det), "cambia: installato non letto (0x%08x)", (unsigned)r);
				perche = det;
			} else if (sz != f->byte || memcmp(h, f->sha256, 32) != 0) {
				perche = "cambia: stessa dimensione, impronta diversa";
			}
		}
		cambia[i] = perche != NULL;
		if (cambia[i]) {
			*byte += f->byte;
			*copie += (uint64_t)st.st_size;
			(*n)++;
			riga(DW_LOG_INFO, "%s %s (%u byte): %s", dw_ota_app_nome(f->app), f->nome, (unsigned)f->byte, perche);
		} else {
			riga(DW_LOG_INFO, "%s %s (%u byte): uguale all'installato, saltato", dw_ota_app_nome(f->app), f->nome,
			     (unsigned)f->byte);
		}
	}
	uint32_t us = (uint32_t)(dw_time_us() - t0);
	riga(DW_LOG_INFO, "confronto con gli installati in %u,%u ms: %u file cambiano su %u (%llu byte da scaricare)",
	     (unsigned)(us / 1000), (unsigned)(us / 100 % 10), *n, (unsigned)m->n_file, (unsigned long long)*byte);
	return 0;
}

/* scarico/manifest.txt è questo, byte per byte? 1 = sì, 0 = è un altro o non c'è, < 0 = non letto: allora non si sa di
 * chi sono i file accanto e non si tocca niente (R6). Niente malloc, così la memoria non può mancare. */
static int stesso_manifesto(const pacco *p)
{
	SceUID fd = apri_lettura(DW_OTA_SCARICO_MANIFESTO);
	if (fd < 0)
		return fd == FILE_MANCA ? 0 : fd;
	uint8_t b[1024];
	size_t n = 0;
	int k;
	bool uguale = true;
	while (uguale && (k = sceIoRead(fd, b, sizeof(b))) != 0) {
		if (k < 0) {
			sceIoClose(fd);
			return k;
		}
		uguale = (size_t)k <= p->testo_n - n && memcmp(b, p->testo + n, (size_t)k) == 0;
		n += (size_t)k;
	}
	sceIoClose(fd);
	return uguale && n == p->testo_n;
}

/* Byte liberi che servono adesso: il più grande fra la regola dello scaricamento e pacchetto + copie + margine
 * dell'installazione. Con ripresa (scarico/ è di questo manifesto) i byte già arrivati non si chiedono una seconda
 * volta: lo spazio libero è già sceso di tanto. */
static uint64_t spazio(const pacco *p, bool ripresa)
{
	uint64_t resta = 0;
	for (size_t i = 0; i < p->m.n_file; i++) {
		bool intero;
		if (p->cambia[i])
			resta += p->m.file[i].byte - (ripresa ? gia_arrivati(&p->m.file[i], &intero) : 0);
	}
	uint64_t scarico = dw_ota_spazio_richiesto(resta), installa = resta + p->copie + DW_OI_SPAZIO_MARGINE;
	return scarico > installa ? scarico : installa;
}

/* true = scaricati e verificati, o rifiutati; il resto è già nell'esito */
static bool cerca_manifesto(dw_scarico_tls *t, pacco *p)
{
	const char *repo = dw_ota_canale_repo(canale());
	dwo_rete_esito *e = &G.esito;
	for (int giro = 0;; giro++) {
		e->verifica = DW_OTA_ERRORE; /* finché non ci si arriva, anche al secondo giro */
		while (!scarica_mem(t, repo, DW_OTA_NOME_MANIFESTO, p->testo, sizeof(p->testo), &p->testo_n) ||
		       !scarica_mem(t, repo, DW_OTA_NOME_FIRMA, p->firma, sizeof(p->firma), &p->firma_n))
			if (!cerca_riprova())
				return false;
		e->verifica = dwo_rete_verifica(p->testo, p->testo_n, p->firma, p->firma_n, canale(), &p->stato, &p->m, &p->v);
		const bool nota = e->verifica == DW_OTA_OK || e->verifica == DW_OTA_RIFIUTO_SERIE ||
		                  e->verifica == DW_OTA_RIFIUTO_COMPATIBILE;
		e->serie = nota ? p->m.serie : 0;
		dw_strlcpy(e->versione, nota ? p->m.versione : "", sizeof(e->versione));
		e->formato_ok = nota && dw_ota_formato_ok(p->m.formato_dati, DW_FORMATO_DATI);
		e->fine = DWO_RETE_VERIFICA;
		dw_ota_avviso av = dwo_rete_avviso(e);
		if (av == DW_OTA_AV_NESSUNO)
			e->fine = DWO_RETE_FATTO;
		else /* già l'ultima versione: il caso di ogni giorno, non un avviso */
			riga(av == DW_OTA_AV_GIA_RECENTE || av == DW_OTA_AV_NIENTE_DI_NUOVO ? DW_LOG_INFO : DW_LOG_WARN,
			     "niente da installare da qui (%s): %s", dw_ota_esito_nome(e->verifica),
			     e->verifica == DW_OTA_OK ? "formato dei dati più basso di quello installato" : p->v.motivo);
		if (av != DW_OTA_AV_NON_AUTENTICO || giro > 0)
			return true;
		riga(DW_LOG_INFO, "può essere uscita una versione nuova fra manifesto e firma: li riscarico una volta");
	}
}

static void cerca(dw_scarico_tls *t, pacco *p, uint8_t *buf)
{
	dwo_rete_esito *e = &G.esito;
	if (!cerca_manifesto(t, p))
		return;
	if (e->verifica == DW_OTA_OK) {
		e->m = &p->m;
		e->ritirata = p->v.ritirata;
	}
	if (e->fine != DWO_RETE_FATTO || e->lavoro != DWO_RETE_CERCA_FILE)
		return;
	int r = dwo_rete_piano(&p->m, p->cambia, &p->n, &p->byte, &p->copie, buf);
	if (r != 0) {
		if (r == 1)
			e->fine = DWO_RETE_FERMATO;
		else
			non_andato(false, DW_ERR_INVALID, DW_SCARICO_PARAMETRI, 0);
		return;
	}
	p->confronto = true;
	e->n_file = p->n;
	e->byte = p->byte;
	e->a_meta = stesso_manifesto(p) > 0; /* non letto: si vedrà scaricando */
	e->spazio = spazio(p, e->a_meta);
	for (size_t i = 0; i < p->m.n_file; i++)
		if (p->cambia[i] && p->m.file[i].app == DW_OTA_APP_DREAMWARE &&
		    (strcmp(p->m.file[i].nome, DW_OI_DWPS) == 0 || strcmp(p->m.file[i].nome, DW_OI_DWBOOT) == 0))
			e->plugin = true;
}

/* ------------------------------------------------------------ SCARICA */

/* La cartella di scarico per questo manifesto, sul thread di chi chiama: se c'è già manifest.txt uguale i file e i
 * .part arrivati si tengono; altrimenti scarico/ si svuota e si salvano manifest.txt e manifest.sig così come sono
 * arrivati (salvataggio sicuro), prima dei file: un .part vale solo per il suo manifesto. pronto.txt si toglie in tutti
 * e due i casi (si riscrive alla fine). false = non preparata; se manifest.txt c'è ma non si legge, niente di toccato. */
static bool prepara_cartella(const pacco *p)
{
	int uguale = stesso_manifesto(p);
	if (uguale < 0) {
		riga(DW_LOG_ERROR, "%s non letto (0x%08x): %s resta com'è", DW_OTA_SCARICO_MANIFESTO, (unsigned)uguale,
		     DW_OTA_SCARICO);
		return false;
	}
	if (esiste(DW_OTA_PRONTO, NULL) && togli(DW_OTA_PRONTO) < 0) {
		riga(DW_LOG_ERROR, "%s non tolto", DW_OTA_PRONTO);
		return false;
	}
	if (esiste(DW_OTA_PRONTO ".tmp", NULL))
		togli(DW_OTA_PRONTO ".tmp");
	if (uguale) {
		riga(DW_LOG_INFO, "in %s c'è già questo manifesto: file e .part arrivati prima si tengono (ripresa)",
		     DW_OTA_SCARICO);
		if (!esiste(DW_OTA_SCARICO_FIRMA, NULL) && !salva(DW_OTA_SCARICO_FIRMA, p->firma, p->firma_n)) {
			riga(DW_LOG_ERROR, "manifest.sig non salvato in %s", DW_OTA_SCARICO);
			return false;
		}
		return true;
	}
	bool vuota;
#if DW_BUILD_SVILUPPO
	if (g_prova && g_prova->svuota)
		vuota = g_prova->svuota();
	else
#endif
		vuota = dwi_svuota(DW_OTA_SCARICO);
	riga(DW_LOG_INFO, "manifesto nuovo: %s %s", DW_OTA_SCARICO, vuota ? "svuotata" : "NON svuotata del tutto");
	cartella(DW_OTA_DIR);
	cartella(DW_OTA_SCARICO);
	if (!salva(DW_OTA_SCARICO_MANIFESTO, p->testo, p->testo_n) || !salva(DW_OTA_SCARICO_FIRMA, p->firma, p->firma_n)) {
		riga(DW_LOG_ERROR, "manifest.txt o manifest.sig non salvati in %s", DW_OTA_SCARICO);
		return false;
	}
	riga(DW_LOG_INFO, "manifest.txt (%u byte) e manifest.sig (%u byte) salvati in %s così come sono arrivati",
	     (unsigned)p->testo_n, (unsigned)p->firma_n, DW_OTA_SCARICO);
	return true;
}

/* byte ancora da scrivere, con qui già scritti del file in corso */
static uint64_t mancano(const pacco *p, uint64_t qui)
{
	uint64_t ci_sono = G.av.byte_fatti + G.dopo + qui; /* li scrive solo questo thread: niente blocco */
	return p->byte > ci_sono ? p->byte - ci_sono : 0;
}

/* Un file cambiato: scarico/<app>/<nome>.part con la ripresa, poi dimensione e SHA-256, poi il nome vero. true = in
 * scarico/ c'è, intero; il resto è già nell'esito (il .part resta: si riprende). */
static bool scarica_file(dw_scarico_tls *t, seguito *s, const pacco *p, const dw_ota_file *f, uint64_t stop_dopo,
                         uint8_t *buf)
{
	const char *repo = dw_ota_canale_repo(p->m.canale);
	char fin[PERCORSO], part[PERCORSO], asset[DW_OTA_ASSET_MAX], url[DW_URL_MAX], cosa[128];
	dwo_rete_percorso(fin, sizeof(fin), f, "");
	dwo_rete_percorso(part, sizeof(part), f, DW_OTA_SUFFISSO_PART);
	if (!dw_oi_scrittura_ok(DW_OI_CLIENT, part) || !dw_oi_sorgente_ok(DW_OI_CLIENT, part)) {
		rifiuta(part);
		return non_andato(true, DW_ERR_INVALID, DW_SCARICO_PARAMETRI, 0);
	}
	if (!dw_ota_nome_asset(f->app, p->m.canale, f->nome, asset, sizeof(asset)) ||
	    !dw_ota_url_asset(repo, p->m.tag, asset, url, sizeof(url))) {
		riga(DW_LOG_ERROR, "%s %s: indirizzo dell'asset non composto", dw_ota_app_nome(f->app), f->nome);
		return non_andato(true, DW_ERR_INVALID, DW_SCARICO_PARAMETRI, 0);
	}
	snprintf(cosa, sizeof(cosa), "%s (tag %s)", asset, p->m.tag);
	cartelle_di(f->app, f->nome);
	/* già arrivato in un giro di prima (stesso manifesto): si ricontrolla */
	if (esiste(fin, NULL)) {
		uint8_t h[DW_SHA256_SIZE];
		uint64_t sz = 0;
		avanti_file(f->byte, DWO_RETE_F_CONTROLLO);
		int r = dwo_rete_sha(apri_lettura(fin), h, &sz, buf, fermata);
		if (r == 1) {
			G.esito.fine = DWO_RETE_FERMATO;
			return false;
		}
		if (r == 0 && sz == f->byte && memcmp(h, f->sha256, 32) == 0) {
			riga(DW_LOG_INFO, "%s: già scaricato e giusto (%u byte)", cosa, (unsigned)f->byte);
			G.num.gia++;
			return true;
		}
		if (r < 0) { /* non letto non vuol dire rovinato: resta lì per la volta dopo */
			riga(DW_LOG_ERROR, "%s: il file già scaricato non si legge (0x%08x): resta com'è", cosa, (unsigned)r);
			return non_andato(true, DW_ERR_UNKNOWN, DW_SCARICO_FILE, mancano(p, f->byte));
		}
		riga(DW_LOG_WARN, "%s: il file già scaricato non torna (%llu byte): lo tolgo e lo riscarico", cosa,
		     (unsigned long long)sz);
		if (togli(fin) < 0) {
			riga(DW_LOG_ERROR, "%s non tolto", fin);
			return non_andato(true, DW_ERR_UNKNOWN, DW_SCARICO_FILE, mancano(p, 0));
		}
	}
	SceIoStat st;
	bool c_e = esiste(part, &st), rifatto = false;
	if (c_e)
		riga(DW_LOG_INFO, "%s: c'è un .part di %llu byte: lo riprendo", cosa, (unsigned long long)st.st_size);
	uint64_t nel_file = c_e ? (uint64_t)st.st_size : 0;
	for (unsigned riprova = 0;;) {
		dw_scarico_req r;
		memset(&r, 0, sizeof(r));
		r.url = url;
		r.file = part;
		r.riprendi = true;
		r.dimensione = f->byte;
		r.stop_dopo = stop_dopo;
		dw_scarico_esito es;
		memset(&es, 0, sizeof(es));
		avanti_file(nel_file, nel_file ? DWO_RETE_F_CONTROLLO : DWO_RETE_F_SCARICO); /* il .part si rilegge tutto */
		int64_t orologio = orologio_avanti();
		s->in_rete = s->arriva = false;
		s->es = &es;
		dw_err e = dw_https_scarica(t, &r, &es);
		s->es = NULL;
		G.num.ricevuti += es.ricevuti;
		nel_file = es.dimensione;
		registro(cosa, e, &es);
		if (e == DW_OK) {
			G.esito.cosa = NULL; /* quelli di un tentativo prima non valgono più */
			G.esito.http = 0;
			/* dimensione e SHA-256 del file intero prima del nome vero */
			if (es.dimensione == f->byte && memcmp(es.sha256, f->sha256, 32) == 0)
				break;
			/* dopo una ripresa può essere un .part rovinato: si toglie e si ricomincia da capo una volta */
			char hx[65];
			hex32(es.sha256, hx);
			bool da_capo = !rifatto && es.da > 0 && (!stop_dopo || es.ricevuti < stop_dopo);
			riga(DW_LOG_ERROR, "%s: NON torna con il manifesto (%llu byte, SHA-256 %s): .part tolto%s", cosa,
			     (unsigned long long)es.dimensione, hx, da_capo ? "; c'erano byte di prima: ricomincio da capo" : "");
			togli(part);
			if (!da_capo) {
				G.esito.fine = DWO_RETE_ROVINATO;
				return false;
			}
			rifatto = true;
			nel_file = 0;
		} else if (es.fine == DW_SCARICO_FERMATO) {
			riga(DW_LOG_INFO, "%s: fermato apposta (stop=) con %llu byte nel .part", cosa,
			     (unsigned long long)es.dimensione);
			G.num.apposta = true;
			G.esito.fine = DWO_RETE_FERMATO;
			return false;
		} else if (es.fine == DW_SCARICO_ANNULLATO) {
			G.esito.fine = DWO_RETE_FERMATO;
			return false;
		} else {
			G.esito.cosa = "un file";
			G.esito.http = es.n_passi > 0 ? es.passi[es.n_passi - 1].status : 0;
			non_andato(true, e, es.fine, mancano(p, es.dimensione));
			/* Si riprova da soli solo quando è caduta la rete. Uno standby lungo può anche chiudere il file aperto:
			 * allora l'errore sembra della scheda, ma riaprendolo si riprende */
			bool standby = orologio_avanti() - orologio > STANDBY_US;
			if ((dwo_rete_avviso(&G.esito) != DW_OTA_AV_INTERROTTO && !(standby && es.fine == DW_SCARICO_FILE)) ||
			    riprova == DWO_RETE_RIPROVE)
				return false;
			/* Senza Wi-Fi non si prova mai: non può riuscire, e DNS e connessione potrebbero disturbare il servizio di rete
			 * della PSVITA mentre si ricollega (blocco_wifi.md). Il tentativo si consuma lo stesso */
			int su;
			do {
				riprova++;
				riga(DW_LOG_WARN, "%s: connessione persa%s: riprovo (%u di %u)", cosa, standby ? " con uno standby" : "",
				     riprova, DWO_RETE_RIPROVE);
				fase_metti(DWO_RETE_F_RIPROVO, riprova);
				avanti_file(nel_file, DWO_RETE_F_RIPROVO);
				su = attesa_rete();
				if (su < 0) {
					G.esito.fine = DWO_RETE_FERMATO;
					return false;
				}
				if (su == 0)
					riga(DW_LOG_WARN, "%s: Wi-Fi assente dopo %u s: non provo la rete", cosa, DWO_RETE_WIFI_MS / 1000u);
			} while (su == 0 && riprova < DWO_RETE_RIPROVE);
			if (su == 0) /* "Download interrotto", anche se prima uno standby aveva chiuso il file */
				return non_andato(true, DW_ERR_NETWORK, DW_SCARICO_RETE, mancano(p, es.dimensione));
		}
		if (stop_dopo) /* mai zero, che vorrebbe dire senza fermata */
			stop_dopo = stop_dopo > es.ricevuti ? stop_dopo - es.ricevuti : 1;
	}
	/* come il salvataggio sicuro: i byte sulla memory card prima del nome vero (stdio chiude senza sync);
	 * aperto in sola scrittura senza CREAT né TRUNC, niente si scrive */
	SceUID sfd = sceIoOpen(part, SCE_O_WRONLY, 0);
	int sr = sfd >= 0 ? sceIoSyncByFd(sfd, 0) : sfd;
	if (sfd >= 0)
		sceIoClose(sfd);
	if (sr < 0)
		riga(DW_LOG_WARN, "%s: sync del .part non riuscito (0x%08x): rinomino lo stesso", cosa, (unsigned)sr);
	if (esiste(fin, NULL))
		togli(fin); /* la rinomina sopra un file che c'è non riesce (0x80010011) */
	int rr = sceIoRename(part, fin); /* fin è part senza .part: la guardia ha già detto di sì a part */
	if (rr < 0) {
		riga(DW_LOG_ERROR, "%s: .part non rinominato (0x%08x): resta, il giro dopo lo ricontrolla", cosa, (unsigned)rr);
		return non_andato(true, DW_ERR_UNKNOWN, DW_SCARICO_FILE, mancano(p, f->byte));
	}
	riga(DW_LOG_INFO, "%s: dimensione e SHA-256 giusti, salvato come %s", cosa, fin);
	return true;
}

/* pronto.txt: i file cambiati di questo manifesto sono in scarico/, interi */
bool dwo_rete_pronto(const dw_ota_manifesto *m, const uint8_t sha[DW_SHA256_SIZE], unsigned n, uint64_t byte)
{
	dw_ota_pronto p;
	memset(&p, 0, sizeof(p));
	memcpy(p.manifesto, sha, 32);
	p.canale = m->canale;
	p.serie = m->serie;
	dw_strlcpy(p.tag, m->tag, sizeof(p.tag));
	p.file = n;
	p.byte = byte;
	char pt[DW_OTA_PRONTO_TESTO_MAX];
	size_t pn = dw_ota_pronto_testo(&p, pt, sizeof(pt));
	return pn > 0 && salva(DW_OTA_PRONTO, pt, pn);
}

static void scarica(dw_scarico_tls *t, seguito *s, const pacco *p, uint8_t *buf)
{
	uint32_t qui[DW_OTA_FILE_MAX];
	uint64_t stop = 0, t0 = dw_time_ms();
#if DW_BUILD_SVILUPPO
	if (g_prova)
		stop = g_prova->stop;
#endif
	avanti_inizia(p, qui);
	unsigned k = 0;
	bool ok = true;
	for (size_t i = 0; i < p->m.n_file && ok; i++) {
		const dw_ota_file *f = &p->m.file[i];
		if (!p->cambia[i])
			continue;
		k++;
		if (stop && G.num.ricevuti >= stop) {
			G.num.apposta = true;
			G.esito.fine = DWO_RETE_FERMATO;
			ok = false;
			break;
		}
		blocca();
		G.file = k;
		G.riprova = 0;
		G.fase = DWO_RETE_F_SCARICO;
		G.dopo -= qui[i];
		G.parte = qui[i]; /* gli stessi byte, adesso del file in corso: il totale mostrato non cambia */
		sblocca();
		riga(DW_LOG_INFO, "file %u di %u: %s %s (%u byte)", k, p->n, dw_ota_app_nome(f->app), f->nome, (unsigned)f->byte);
		ok = scarica_file(t, s, p, f, stop ? stop - G.num.ricevuti : 0, buf);
		if (ok) {
			avanti_fatto(f->byte);
			G.num.pronti++;
		}
	}
	G.num.ms = (uint32_t)(dw_time_ms() - t0);
	if (!ok) {
		riga(DW_LOG_INFO, "%u file su %u pronti, %llu byte ricevuti: il .part resta per la ripresa", G.num.pronti, p->n,
		     (unsigned long long)G.num.ricevuti);
		return;
	}
	/* tutto verificato: pronto.txt con l'impronta del manifesto salvato accanto */
	if (!dwo_rete_pronto(&p->m, p->v.sha256, p->n, p->byte)) {
		riga(DW_LOG_ERROR, "%s non salvato (i file sono scaricati e verificati)", DW_OTA_PRONTO);
		non_andato(true, DW_ERR_UNKNOWN, DW_SCARICO_FILE, 0);
		return;
	}
	G.esito.fine = DWO_RETE_FATTO;
}

/* ------------------------------------------------------------ thread */

#if DW_BUILD_SVILUPPO
/* Prova del DNS che non risponde: niente rete; fermato il lavoro, per ms non se ne accorge. */
static void lento(uint32_t ms)
{
	uint64_t t0 = dw_time_ms();
	while (!fermata() && dw_time_ms() - t0 < 60000)
		dw_sleep_ms(5);
	if (fermata()) {
		riga(DW_LOG_INFO, "prova: fermata vista, resto vivo altri %u ms come con il DNS che non risponde", (unsigned)ms);
		dw_sleep_ms(ms);
	}
	G.esito.fine = DWO_RETE_FERMATO;
}
#endif

static void rete_main(void *arg)
{
	(void)arg;
	uint64_t t0 = dw_time_ms();
	uint8_t *buf = (uint8_t *)malloc(DWO_RETE_PEZZO);
	seguito s;
	memset(&s, 0, sizeof(s));
	dw_scarico_tls tls;
	memset(&tls, 0, sizeof(tls));
	dw_err e = buf ? dw_scarico_tls_apri(&tls, DWTLS_OTA_CA_PATH) : DW_ERR_BUFFER;
	if (e != DW_OK) {
		riga(DW_LOG_ERROR, "%s", buf ? "nessuna radice TLS, né nel file né di riserva" : "memoria insufficiente");
		non_andato(false, e, DW_SCARICO_FATTO, 0);
	} else {
		dw_scarico_tls_annulla(&tls, annullato, &s);
		riga(DW_LOG_INFO, "radici TLS: %s %s, %d di riserva compilate", DWTLS_OTA_CA_PATH,
		     tls.ca ? "caricate" : "NON caricate", dw_scarico_radici_riserva_n());
#if DW_BUILD_SVILUPPO
		const uint32_t lento_ms = g_lento;
		g_lento = 0;
		if (lento_ms && G.esito.lavoro != DWO_RETE_SCARICA)
			lento(lento_ms);
		else
#endif
		if (G.esito.lavoro == DWO_RETE_SCARICA)
			scarica(&tls, &s, G.p, buf);
		else
			cerca(&tls, G.p, buf);
		dw_scarico_tls_chiudi(&tls);
	}
	free(buf);
	static const char *const FINI[] = {"fatto", "fermato", "non riuscito", "manifesto rifiutato", "file rovinato"};
	_Static_assert(sizeof(FINI) / sizeof(FINI[0]) == DWO_RETE_ROVINATO + 1, "FINI: uno per dwo_rete_fine");
	riga(DW_LOG_INFO, "%s: %s in %u ms", lavoro_nome(G.esito.lavoro), FINI[G.esito.fine], (unsigned)(dw_time_ms() - t0));
	G.da_prendere = true;
	dw_flag_set(&g_corre, 0); /* da qui in poi niente: chi chiama può liberare tutto */
}

/* ------------------------------------------------------------ chi chiama */

bool dwo_rete_occupata(void)
{
	if (!G.nato)
		return false;
	blocca();
	if (G.th && !dw_flag_get(&g_corre)) { /* ha finito: non si aspetta */
		dw_thread_join(G.th);
		G.th = NULL;
		dw_flag_set(&g_ferma, 0);
	}
	bool si = G.th != NULL;
	sblocca();
	return si;
}

/* CERCA, sul thread di chi chiama: memoria e stato della verifica. false = esito già scritto. */
static bool prepara_cerca(void)
{
	free(G.p); /* il manifesto di prima non serve più */
	G.p = (pacco *)calloc(1, sizeof(*G.p));
	if (!G.p)
		return non_andato(false, DW_ERR_BUFFER, DW_SCARICO_FATTO, 0);
	if (!dw_ota_canale_repo(canale()))
		return non_andato(false, DW_ERR_INVALID, DW_SCARICO_PARAMETRI, 0);
	if (!salvabile(DW_OTA_SERIE_VISTA) || !salvabile(DW_OTA_REVOCATE))
		return non_andato(false, DW_ERR_INVALID, DW_SCARICO_PARAMETRI, 0);
	if (!dwo_stato_leggi(&G.p->stato, DW_SERIE, salva_stato()))
		return non_andato(false, DW_ERR_UNKNOWN, DW_SCARICO_FATTO, 0);
	return true;
}

bool dwo_rete_avvia(dwo_rete_lavoro lavoro)
{
	if (dwo_rete_occupata() || (lavoro == DWO_RETE_SCARICA && (!G.p || !G.p->confronto || G.p->n == 0)))
		return false;
	if (!G.nato)
		G.nato = sceKernelCreateLwMutex(&G.mtx, "dw_ota_rete", 0, 0, NULL) >= 0;
	if (!G.nato)
		return false;
	dw_flag_set(&g_ferma, 0);
	blocca();
	esito_inizia(lavoro);
	G.fase = lavoro == DWO_RETE_SCARICA ? DWO_RETE_F_SCARICO : DWO_RETE_F_CERCO;
	G.riprova = G.file = 0;
	memset(&G.av, 0, sizeof(G.av));
	G.dopo = G.parte = G.t0 = 0;
	G.barra = G.inizio = 0;
	G.riparte = false;
	g_byte_ora = 0;
	sblocca();
	G.da_prendere = true; /* se non si arriva al thread l'esito è già qui */
	riga(DW_LOG_INFO, "%s: canale %s, serie installata %d", lavoro_nome(lavoro), dw_ota_canale_nome(canale()), DW_SERIE);
	if (lavoro == DWO_RETE_SCARICA) {
		if (!prepara_cartella(G.p)) {
			non_andato(true, DW_ERR_UNKNOWN, DW_SCARICO_FILE, G.p->byte);
			return true;
		}
	} else if (!prepara_cerca()) {
		return true;
	}
	G.da_prendere = false;
	dw_flag_set(&g_corre, 1);
	dw_thread *th = dw_thread_start("dw_ota_rete", rete_main, NULL, DWTLS_STACK);
	if (!th) {
		dw_flag_set(&g_corre, 0);
		non_andato(false, DW_ERR_BUFFER, DW_SCARICO_FATTO, 0);
		G.da_prendere = true;
		return true;
	}
	blocca();
	G.th = th;
	sblocca();
	return true;
}

bool dwo_rete_prendi(dwo_rete_esito *e)
{
	if (dwo_rete_occupata() || !G.da_prendere)
		return false;
	G.da_prendere = false;
	/* il manifesto ha passato tutti i controlli: revoche e serie vista. Se non si salvano si va avanti, la prossima
	 * ricerca ci riprova */
	if (G.esito.lavoro != DWO_RETE_SCARICA && G.esito.verifica == DW_OTA_OK) {
		if (!salva_stato())
			riga(DW_LOG_INFO, "stato non toccato (salva=0)");
		else if (!dwo_stato_salva(&G.p->stato, &G.p->m, &G.num.revocate, &G.num.serie))
			riga(DW_LOG_WARN, "stato NON salvato (vedi registro): vado avanti");
	}
	if (G.esito.lavoro == DWO_RETE_SCARICA) /* per "Riprendi" senza una nuova ricerca */
		G.esito.spazio = spazio(G.p, stesso_manifesto(G.p) > 0);
	*e = G.esito;
	/* in ota.log, anche nella build pubblica: cosa non ha funzionato e il codice HTTP, mai un indirizzo. Non per le prove, che
	 * chiamano da un altro thread */
#if DW_BUILD_SVILUPPO
	if (g_prova)
		return true;
#endif
	if (e->fine == DWO_RETE_NON_ANDATO)
		dwi_log("%s non riuscit%s: %s, %s (%s), HTTP %d%s", e->lavoro == DWO_RETE_SCARICA ? "scaricamento" : "ricerca",
		        e->lavoro == DWO_RETE_SCARICA ? "o" : "a", e->cosa ? e->cosa : "preparazione", dw_scarico_fine_testo(e->scarico),
		        err_str(e->err), e->http, e->riprovato ? ", due tentativi" : "");
	else if (e->riprovato)
		dwi_log("ricerca: %s al secondo tentativo", e->fine == DWO_RETE_FERMATO ? "fermata" : "risposta arrivata");
	return true;
}

void dwo_rete_ferma(void)
{
	if (dwo_rete_occupata()) /* senza un lavoro resterebbe alzata per i pezzi usati da "otaprova scarica locale" */
		dw_flag_set(&g_ferma, 1);
}

bool dwo_rete_libera(void)
{
	if (dwo_rete_occupata())
		return false;
	free(G.p);
	G.p = NULL;
	G.esito.m = NULL;
	G.da_prendere = false;
	return true;
}

size_t dwo_rete_tenuti(void)
{
	return (G.p ? sizeof(*G.p) : 0) + (dwo_rete_occupata() ? DWTLS_STACK + DWO_RETE_PEZZO : 0);
}

#if DW_BUILD_SVILUPPO
bool dwo_rete_prova_imposta(const dwo_rete_prove *p)
{
	if (dwo_rete_occupata() || (p && (G.p || G.da_prendere))) /* il manifesto è di una pagina aperta */
		return false;
	g_prova = p;
	return true;
}

void dwo_rete_prova_lento(uint32_t ms)
{
	if (!dwo_rete_occupata())
		g_lento = ms;
}

void dwo_rete_prova_numeri(dwo_rete_numeri *n)
{
	memset(n, 0, sizeof(*n));
	n->v = G.p ? &G.p->v : NULL;
	n->revocate = G.num.revocate;
	n->serie = G.num.serie;
	n->apposta = G.num.apposta;
	n->pronti = G.num.pronti;
	n->gia = G.num.gia;
	n->ricevuti = G.num.ricevuti;
	n->ms = G.num.ms;
}

uint32_t dwo_rete_prova_byte(void) { return g_byte_ora; }
#endif
