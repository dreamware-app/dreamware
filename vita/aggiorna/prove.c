/* SPDX-License-Identifier: AGPL-3.0-or-later
 * Dreamware Aggiornamento (DRMW00002) — prove della strada B (SOLO SVILUPPO, vedi prove.h).
 *
 * - prova2d: nella cartella di Dreamware chiuso, solo otaprova.new e otaprova.dat: spostamento di un
 *   file di 64 KiB dalla cartella di prova (ux0:data) in otaprova.new, scrittura, rinomina sopra un
 *   file esistente (attesa 0x80010011), cancella+rinomina, verifica, pulizia.
 * - attendi (prova 5): SECONDI di tempo attivo con o senza i blocchi del sistema; annota tasti,
 *   eventi di sistema, segnali di alimentazione, richiami dei blocchi e pause (standby).
 * - ripristina (stub della prova 4, oggi solo da "otaprova seconda ripristina": la richiesta di dwboot la segue
 *   installa.c): annota e toglie i segni della prova (versione.in_prova, contatore dei crash,
 *   aggiornamento.in_corso).
 * - misura (tappa 4, M1): rinomine nelle sottocartelle di Dreamware, solo file di prova.
 *
 * Tutto quello che è solo di una prova sta qui: richiesta e opzioni, esito ed eventi nella cartella di prova, coda di
 * dwboot.log, fine con riavvio o riapertura (con le sue opzioni). Il percorso vero (main.c) non passa mai di qui. Ogni
 * file passa dalla guardia agg_percorso_ok. Nessuna riga di registro o di file dentro i tratti misurati.
 */
#include "prove.h"

#include "aggiorna.h"

#include "dwboot_ota.h"
#include "menu_logica.h"       /* AGM_NOME */
#include "ota_installa_vita.h" /* dwi_app_chiusa, dwi_log */
#include "otaprova_comune.h"
#include "otaprova_guardia.h"
#include "otaprova_tappa4.h"

#include "dw/log.h"

#include <psp2/appmgr.h>
#include <psp2/ctrl.h>
#include <psp2/io/fcntl.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/kernel/threadmgr.h>
#include <psp2/power.h>
#include <psp2/shellutil.h>

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define AG_TITOLO AGM_NOME
#define DWBOOT_CODA 2048 /* byte di dwboot.log copiati alla fine */
/* "shot" dal PC: la schermata attuale, RGBA 960x544 grezzo; nella cartella di prova la guardia vuole nomi che
 * cominciano con "otaprova" */
#define AG_SCHERMATA OTA_DIR "/otaprova_menu.rgba"

typedef enum { PM_NESSUNA, PM_PROVA2D, PM_ATTENDI, PM_RIPRISTINA, PM_MISURA } prova_modo;

/* la prova in corso: modo, opzioni della richiesta e righe della schermata durante l'attesa finale */
static struct {
	volatile bool attiva; /* da quando l'esito è cominciato (lo guarda anche il guardiano) */
	prova_modo modo;
	int riavvio, kb, pausa, secondi, blocchi, divieto, flag, attesa;
	const char *righe[4];
	int n_righe;
	bool fermata_dal_pc; /* "fine" o "stop" dal PC durante una prova */
} P;

static const char *sino(bool b)
{
	return b ? "sì" : "NO";
}

static const char *sino_l(bool b)
{
	return b ? "sì" : "no";
}

/* ------------------------------------------------------------ file con la guardia delle prove */

_Static_assert(OTA_IO_RDONLY == SCE_O_RDONLY && OTA_IO_WRONLY == SCE_O_WRONLY && OTA_IO_RDWR == SCE_O_RDWR &&
                   OTA_IO_APPEND == SCE_O_APPEND && OTA_IO_CREAT == SCE_O_CREAT && OTA_IO_TRUNC == SCE_O_TRUNC,
               "flag di apertura di otaprova_guardia.h diversi da quelli del VitaSDK");

/* la cartella di prova, i file di prova nella cartella di Dreamware e, solo con la sua richiesta, quelli della misura */
bool agg_percorso_ok(const char *p, bool scrive)
{
	return (scrive ? ota_seconda_write_ok(p) : ota_seconda_read_ok(p)) || (P.modo == PM_MISURA && ot4_m1_ok(p));
}

static SceUID ag_open(const char *p, int flags, int mode)
{
	if (!agg_percorso_ok(p, ota_apertura_scrive(flags))) {
		DW_LOGE("aggiorna: percorso rifiutato: %s", p ? p : "(nessuno)");
		return AG_RIFIUTATO;
	}
	return sceIoOpen(p, flags, (SceMode)mode);
}

static int ag_write(SceUID fd, const void *d, size_t n)
{
	return sceIoWrite(fd, d, (SceSize)n);
}

static int ag_read(SceUID fd, void *d, size_t n)
{
	return sceIoRead(fd, d, (SceSize)n);
}

static int ag_sync(SceUID fd)
{
	return sceIoSyncByFd(fd, 0);
}

static int ag_close(SceUID fd)
{
	return sceIoClose(fd);
}

static int ag_rename(const char *da, const char *a)
{
	if (!agg_percorso_ok(da, true) || !agg_percorso_ok(a, true)) {
		DW_LOGE("aggiorna: percorso rifiutato: %s -> %s", da ? da : "(nessuno)", a ? a : "(nessuno)");
		return AG_RIFIUTATO;
	}
	return sceIoRename(da, a);
}

static int ag_mkdir(const char *p) /* misura M1: la cartella di prova dentro quella di Dreamware */
{
	return P.modo == PM_MISURA && ot4_m1_cartella_ok(p) ? sceIoMkdir(p, 0777) : AG_RIFIUTATO;
}

static int ag_rmdir(const char *p)
{
	return P.modo == PM_MISURA && ot4_m1_cartella_ok(p) ? sceIoRmdir(p) : AG_RIFIUTATO;
}

/* scrive da capo (open, write, sync, close): byte scritti o codice d'errore */
static int ag_write_file(const char *p, const void *d, size_t n)
{
	SceUID fd = ag_open(p, SCE_O_WRONLY | SCE_O_CREAT | SCE_O_TRUNC, 0666);
	if (fd < 0)
		return fd;
	int w = sceIoWrite(fd, d, (SceSize)n);
	int s = sceIoSyncByFd(fd, 0);
	sceIoClose(fd);
	if (w < 0)
		return w;
	if (s < 0)
		return s;
	return (size_t)w == n ? w : (int)0x80010005; /* scrittura incompleta: errore di I/O */
}

static int ag_append(const char *p, const char *text)
{
	SceUID fd = ag_open(p, SCE_O_WRONLY | SCE_O_CREAT | SCE_O_APPEND, 0666);
	if (fd < 0)
		return fd;
	int w = sceIoWrite(fd, text, (SceSize)strlen(text));
	sceIoSyncByFd(fd, 0);
	sceIoClose(fd);
	return w;
}

/* ------------------------------------------------------------ esito ed eventi */

static void esito_v(bool tronca, const char *fmt, va_list ap)
{
	char b[1536];
	vsnprintf(b, sizeof(b), fmt, ap);
	if (tronca)
		ag_write_file(OTA_SECONDA_ESITO, b, strlen(b));
	else
		ag_append(OTA_SECONDA_ESITO, b);
}

static void esito_inizio(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
static void esito_inizio(const char *fmt, ...)
{
	va_list ap;
	va_start(ap, fmt);
	esito_v(true, fmt, ap);
	va_end(ap);
}

/* aggiunge testo al file dell'esito (una scrittura con sync) */
static void esito_add(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
static void esito_add(const char *fmt, ...)
{
	va_list ap;
	va_start(ap, fmt);
	esito_v(false, fmt, ap);
	va_end(ap);
}

static volatile unsigned g_ev_n, g_ev_scritti;

/* riga "[s,d s] testo" nel file degli eventi (al massimo OTA_EVENTI_RIGHE) e nel registro */
static void evento(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
static void evento(const char *fmt, ...)
{
	g_ev_n++;
	char body[200];
	va_list ap;
	va_start(ap, fmt);
	vsnprintf(body, sizeof(body), fmt, ap);
	va_end(ap);
	DW_LOGI("aggiorna: evento: %s", body);
	if (g_ev_scritti >= OTA_EVENTI_RIGHE)
		return;
	char line[240];
	uint64_t up = sys_us();
	snprintf(line, sizeof(line), "[%u,%u s] %s\n", (unsigned)(up / 1000000), (unsigned)(up / 100000 % 10), body);
	ag_append(OTA_SECONDA_EVENTI, line);
	g_ev_scritti++;
}

static unsigned eventi_contati(void)
{
	return g_ev_n;
}

void agg_prova_guardiano(const char *testo)
{
	if (!P.attiva)
		return;
	evento("guardiano: %s", testo);
	esito_add("guardiano=1\n");
}

/* Fine di dwboot.log (ultimi DWBOOT_CODA byte, dalla prima riga intera) in OTA_SECONDA_DWBOOT:
 * byte scritti o codice d'errore. Solo lettura di dwboot.log. */
static int ag_copia_coda_dwboot(void)
{
	static char buf[DWBOOT_CODA + 1];
	SceIoStat st;
	memset(&st, 0, sizeof(st));
	int rs = ag_stat(OTA_DWBOOT_LOG, &st);
	SceUID fd = ag_open(OTA_DWBOOT_LOG, SCE_O_RDONLY, 0);
	if (fd < 0)
		return fd;
	bool intero = rs < 0 || st.st_size <= DWBOOT_CODA;
	if (!intero)
		sceIoLseek(fd, (SceOff)(st.st_size - DWBOOT_CODA), SCE_SEEK_SET);
	int got = 0;
	while (got < DWBOOT_CODA) {
		int k = sceIoRead(fd, buf + got, (SceSize)(DWBOOT_CODA - got));
		if (k <= 0)
			break;
		got += k;
	}
	sceIoClose(fd);
	buf[got] = '\0';
	const char *p = buf;
	if (!intero) { /* partiti a metà file: la prima riga è incompleta */
		const char *e = strchr(p, '\n');
		p = e ? e + 1 : p + strlen(p);
	}
	return ag_write_file(OTA_SECONDA_DWBOOT, p, strlen(p));
}

/* s->ram è sempre uguale allo schermo: ogni disegno finisce con la copia */
void agg_schermata(bool con_percorso)
{
	const gfx_surface *r = &g_schermo.ram;
	if (con_percorso)
		DW_LOGW("aggiorna: shot: il percorso dato non vale, salvo in %s", AG_SCHERMATA);
	if (!r->px) {
		DW_LOGW("aggiorna: shot: nessuna schermata");
		return;
	}
	sceIoMkdir(OTA_DIR, 0777); /* solo la cartella di prova; se c'è già l'errore è innocuo */
	int w = ag_write_file(AG_SCHERMATA, r->px, (size_t)r->stride * (size_t)r->h * 4);
	if (w >= 0)
		DW_LOGI("aggiorna: shot: schermata salvata in %s (%d byte, RGBA %dx%d)", AG_SCHERMATA, w, r->w, r->h);
	else
		DW_LOGE("aggiorna: shot: schermata non salvata (0x%08x)", (unsigned)w);
}

void agg_guasto(uint32_t serie)
{
	char t[OT4_TESTO_MAX + 1];
	if (ag_read_small(OT4_AGG_GUASTO, t, sizeof(t)) <= 0)
		return;
	unsigned s = ot4_agg_guasto_leggi(t, true);
	if (s == 0 || s != serie)
		return;
	dwi_log("PROVA: guasto di Dreamware Aggiornamento, serie %u: esco subito", s);
	sceKernelExitProcess(0);
}

/* pausa di ms con rete e comandi; false se chiusa prima da "fine" o "stop" */
static bool ag_pausa_ms(unsigned ms)
{
	for (unsigned done = 0; done < ms; done += 50) {
		if (ag_servizio())
			return false;
		unsigned step = ms - done < 50 ? ms - done : 50;
		sceKernelDelayThread(step * 1000);
	}
	return true;
}

/* testo dell'esito raccolto in memoria e scritto in una volta (fuori dai tratti misurati) */
typedef struct {
	char b[1536];
	size_t o;
} esbuf;

static void es_add(esbuf *e, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
static void es_add(esbuf *e, const char *fmt, ...)
{
	if (e->o + 1 >= sizeof(e->b))
		return;
	va_list ap;
	va_start(ap, fmt);
	int k = vsnprintf(e->b + e->o, sizeof(e->b) - e->o, fmt, ap);
	va_end(ap);
	if (k > 0)
		e->o += (size_t)k < sizeof(e->b) - e->o ? (size_t)k : sizeof(e->b) - e->o - 1;
}

/* ------------------------------------------------------------ prova 2d */

#define P2_PEZZO (64 * 1024)
static uint8_t g_pezzo[P2_PEZZO];

/* byte i del file di prova */
static uint8_t motivo(uint32_t i)
{
	return (uint8_t)((i * 31u + 7u) & 0xFFu);
}

/* file di prova p di kb KiB con il motivo, a pezzi di 64 KiB, sync, close: byte scritti o codice
 * d'errore */
static int scrivi_motivo(const char *p, int kb)
{
	SceUID fd = ag_open(p, SCE_O_WRONLY | SCE_O_CREAT | SCE_O_TRUNC, 0666);
	if (fd < 0)
		return fd;
	uint32_t tot = (uint32_t)kb * 1024u, fatto = 0;
	int err = 0;
	while (fatto < tot) {
		uint32_t n = tot - fatto < P2_PEZZO ? tot - fatto : P2_PEZZO;
		for (uint32_t j = 0; j < n; j++)
			g_pezzo[j] = motivo(fatto + j);
		int w = ag_write(fd, g_pezzo, n);
		if (w < 0) {
			err = w;
			break;
		}
		if ((uint32_t)w != n) {
			err = (int)0x80010005; /* scrittura incompleta */
			break;
		}
		fatto += n;
	}
	int s = ag_sync(fd);
	ag_close(fd);
	if (err < 0)
		return err;
	if (s < 0)
		return s;
	return (int)fatto;
}

/* il file p ha la dimensione giusta e il motivo giusto, riletto tutto? */
static bool verifica_motivo(const char *p, int kb)
{
	uint32_t tot = (uint32_t)kb * 1024u;
	SceIoStat st;
	memset(&st, 0, sizeof(st));
	if (ag_stat(p, &st) < 0 || st.st_size != (SceOff)tot)
		return false;
	SceUID fd = ag_open(p, SCE_O_RDONLY, 0);
	if (fd < 0)
		return false;
	uint32_t letti = 0;
	bool ok = true;
	while (ok) {
		int n = ag_read(fd, g_pezzo, P2_PEZZO);
		if (n < 0)
			ok = false;
		if (n <= 0)
			break;
		for (int j = 0; j < n && ok; j++)
			ok = g_pezzo[j] == motivo(letti + (uint32_t)j);
		letti += (uint32_t)n;
		if (letti > tot)
			ok = false;
	}
	ag_close(fd);
	return ok && letti == tot;
}

static void agg_prova2d(void)
{
	static char riga_esito[64];
	P.righe[0] = "Prova 2d: file di prova nella cartella di Dreamware.";
	P.n_righe = 1;
	const char *in_corso[] = {P.righe[0], "Prova in corso..."};
	ags_disegna_ora(&g_schermo, AG_TITOLO, in_corso, 2);

	/* 0. Dreamware deve essere chiuso: con Dreamware aperto la cartella è bloccata (0x8001000d). Chi
	 * lancia può restare vivo qualche istante: si aspetta al massimo 5 s. */
	SceUID pd = 0;
	int vivo = sceAppMgrGetIdByName(&pd, DW_DREAMWARE_TITLEID);
	uint64_t t_att = sys_us();
	while (vivo >= 0 && sys_us() - t_att < 5000000) {
		if (!ag_pausa_ms(100))
			break;
		pd = 0;
		vivo = sceAppMgrGetIdByName(&pd, DW_DREAMWARE_TITLEID);
	}
	if (vivo >= 0) {
		DW_LOGW("aggiorna: prova2d: Dreamware ancora aperto (pid 0x%08x dopo %s ms): nessuna scrittura",
		        (unsigned)pd, ms1(sys_us() - t_att));
		esito_add("dreamware_ancora_vivo=0x%08x\n" OTA_K_ESITO_S "=NO Dreamware ancora aperto\n", (unsigned)pd);
		DW_LOGI("aggiorna: prova2d: ESITO scrittura nella cartella di Dreamware chiuso: NO (Dreamware ancora aperto)");
		P.righe[1] = "Esito: NON riuscita (vedi il registro).";
		P.n_righe = 2;
		return;
	}
	esito_add("dreamware_chiuso=0x%08x dopo %s ms\n", (unsigned)vivo, ms1(sys_us() - t_att));

	const int kb = P.kb;
	uint64_t d[9];
	memset(d, 0, sizeof(d));
	esbuf e;
	e.o = 0;
	e.b[0] = '\0';

	/* 1. pulizia */
	uint64_t t = sys_us();
	int pn = ag_remove(OTA_APP_NEW), pdat = ag_remove(OTA_APP_DAT), psp = ag_remove(OTA_SPOSTA_NEW);
	d[1] = sys_us() - t;
	DW_LOGI("aggiorna: prova2d: pulizia 0x%08x, 0x%08x, 0x%08x (0x80010002 = assente), %s ms", (unsigned)pn,
	        (unsigned)pdat, (unsigned)psp, ms1(d[1]));
	es_add(&e, "pulizia=0x%08x,0x%08x,0x%08x\n", (unsigned)pn, (unsigned)pdat, (unsigned)psp);

	/* 2. otaprova.dat "vecchio" */
	t = sys_us();
	int vecchio = ag_write_file(OTA_APP_DAT, "vecchio\n", 8);
	d[2] = sys_us() - t;
	DW_LOGI("aggiorna: prova2d: otaprova.dat vecchio 0x%08x in %s ms", (unsigned)vecchio, ms1(d[2]));
	es_add(&e, "vecchio=0x%08x\nvecchio_ms=%s\n", (unsigned)vecchio, ms1(d[2]));

	/* 2b. spostamento da ux0:data (la strada B prepara i .new in ux0:data/dreamware-ota): file di
	 * OTA_SPOSTA_KB KiB nella cartella di prova, rinominato in otaprova.new nella cartella di
	 * Dreamware, verificato e tolto. Solo informazione: non cambia l'esito della prova. */
	t = sys_us();
	int sp_w = scrivi_motivo(OTA_SPOSTA_NEW, OTA_SPOSTA_KB);
	uint64_t sp_w_us = sys_us() - t, sp_r_us = 0;
	int sp_r = AG_ASSENTE;
	bool sp_ver = false, sp_resta = false;
	if (sp_w >= 0) {
		t = sys_us();
		sp_r = ag_rename(OTA_SPOSTA_NEW, OTA_APP_NEW);
		sp_r_us = sys_us() - t;
		SceIoStat so;
		memset(&so, 0, sizeof(so));
		sp_resta = ag_stat(OTA_SPOSTA_NEW, &so) >= 0;
		sp_ver = sp_r >= 0 && !sp_resta && verifica_motivo(OTA_APP_NEW, OTA_SPOSTA_KB);
	}
	int sp_t = ag_remove(OTA_APP_NEW); /* il passo 3 lo crea da capo */
	bool sp_ok = sp_w >= 0 && sp_r >= 0 && sp_ver;
	DW_LOGI("aggiorna: prova2d: spostamento da %s a %s: scrittura di %d KiB 0x%08x in %s ms, rinomina 0x%08x in %s "
	        "ms, verifica %s%s, tolto 0x%08x",
	        OTA_SPOSTA_NEW, OTA_APP_NEW, OTA_SPOSTA_KB, (unsigned)sp_w, ms1(sp_w_us), (unsigned)sp_r, ms1(sp_r_us),
	        sino(sp_ver), sp_resta ? " (il file di partenza è rimasto)" : "", (unsigned)sp_t);
	es_add(&e, "sposta_scrittura=0x%08x\nsposta=0x%08x\nsposta_ms=%s\nsposta_verifica=%s\nsposta_esito=%s\n",
	       (unsigned)sp_w, (unsigned)sp_r, ms1(sp_r_us), sino(sp_ver), sp_ok ? "ok" : "NO");

	/* 3. otaprova.new di kb KiB */
	t = sys_us();
	int nuovo = scrivi_motivo(OTA_APP_NEW, kb);
	d[3] = sys_us() - t;
	bool nuovo_ok = nuovo >= 0 && (uint32_t)nuovo == (uint32_t)kb * 1024u;
	DW_LOGI("aggiorna: prova2d: otaprova.new %d KiB 0x%08x in %s ms", kb, (unsigned)nuovo, ms1(d[3]));
	es_add(&e, "nuovo=0x%08x\nkb=%d\nnuovo_ms=%s\n", (unsigned)nuovo, kb, ms1(d[3]));

	/* 4. rinomina sopra il file esistente (attesa 0x80010011) */
	t = sys_us();
	int sopra = ag_rename(OTA_APP_NEW, OTA_APP_DAT);
	d[4] = sys_us() - t;
	if (sopra >= 0) {
		DW_LOGI("aggiorna: prova2d: sopra=0x00000000 (la rinomina sopra un file esistente funziona qui), %s ms",
		        ms1(d[4]));
		es_add(&e, "sopra=0x00000000 (la rinomina sopra un file esistente funziona qui)\nsopra_ms=%s\n", ms1(d[4]));
	} else {
		DW_LOGI("aggiorna: prova2d: rinomina sopra otaprova.dat 0x%08x (0x80010011 = atteso), %s ms", (unsigned)sopra,
		        ms1(d[4]));
		es_add(&e, "sopra=0x%08x\nsopra_ms=%s\n", (unsigned)sopra, ms1(d[4]));
	}

	/* 5-6. cancella e rinomina (solo se la rinomina sopra non è riuscita) */
	int cancella = 0, rinomina = 0;
	if (sopra < 0) {
		t = sys_us();
		cancella = ag_remove(OTA_APP_DAT);
		d[5] = sys_us() - t;
		t = sys_us();
		rinomina = ag_rename(OTA_APP_NEW, OTA_APP_DAT);
		d[6] = sys_us() - t;
		DW_LOGI("aggiorna: prova2d: cancella 0x%08x in %s ms, rinomina 0x%08x in %s ms", (unsigned)cancella, ms1(d[5]),
		        (unsigned)rinomina, ms1(d[6]));
		es_add(&e, "cancella=0x%08x\ncancella_ms=%s\nrinomina=0x%08x\nrinomina_ms=%s\n", (unsigned)cancella, ms1(d[5]),
		       (unsigned)rinomina, ms1(d[6]));
	} else {
		es_add(&e, "cancella=non provato\nrinomina=non provato\n");
	}

	/* 7. verifica: dimensione e motivo rileggendo tutto otaprova.dat */
	t = sys_us();
	bool ver = verifica_motivo(OTA_APP_DAT, kb);
	d[7] = sys_us() - t;
	DW_LOGI("aggiorna: prova2d: verifica %s in %s ms", sino(ver), ms1(d[7]));
	es_add(&e, "verifica=%s\nverifica_ms=%s\n", sino(ver), ms1(d[7]));

	/* 8. pulizia finale */
	t = sys_us();
	int f1 = ag_remove(OTA_APP_DAT), f2 = ag_remove(OTA_APP_NEW), f3 = ag_remove(OTA_SPOSTA_NEW);
	SceIoStat st;
	bool rimasti = ag_stat(OTA_APP_DAT, &st) >= 0 || ag_stat(OTA_APP_NEW, &st) >= 0 || ag_stat(OTA_SPOSTA_NEW, &st) >= 0;
	d[8] = sys_us() - t;
	DW_LOGI("aggiorna: prova2d: pulizia finale 0x%08x, 0x%08x, 0x%08x, rimasti %s", (unsigned)f1, (unsigned)f2,
	        (unsigned)f3, sino_l(rimasti));
	es_add(&e, "finale=0x%08x,0x%08x,0x%08x\nrimasti=%d\n", (unsigned)f1, (unsigned)f2, (unsigned)f3, rimasti ? 1 : 0);

	/* 9. tempi */
	uint64_t sost = sopra >= 0 ? d[4] : d[5] + d[6], tot = 0;
	for (int i = 2; i <= 8; i++)
		tot += d[i];
	char sost_s[24];
	snprintf(sost_s, sizeof(sost_s), "%s", ms1(sost));
	es_add(&e, "sostituzione_ms=%s\ntotale_ms=%s\n", sost_s, ms1(tot));

	/* 10. esito */
	const char *passo = vecchio < 0                ? "vecchio"
	                    : !nuovo_ok                ? "nuovo"
	                    : sopra < 0 && cancella < 0 ? "cancella"
	                    : sopra < 0 && rinomina < 0 ? "rinomina"
	                    : !ver                     ? "verifica"
	                    : rimasti                  ? "rimasti"
	                                               : NULL;
	if (passo)
		es_add(&e, OTA_K_ESITO_S "=NO %s\n", passo);
	else
		es_add(&e, OTA_K_ESITO_S "=ok\n");
	esito_add("%s", e.b);
	DW_LOGI("aggiorna: prova2d: ESITO scrittura nella cartella di Dreamware chiuso: %s (sostituzione in %s ms, rinomina "
	        "sopra 0x%08x, spostamento da ux0:data %s)",
	        passo ? "NO" : "sì", sost_s, (unsigned)sopra, sino(sp_ok));
	snprintf(riga_esito, sizeof(riga_esito), "%s", passo ? "Esito: NON riuscita (vedi il registro)." : "Esito: riuscita.");
	P.righe[1] = riga_esito;
	P.n_righe = 2;
}

/* ------------------------------------------------------------ misura M1 (tappa 4) */

#define M1_KB 64

/* Sorgente nuova in ux0:data, (se sopra) cancella la destinazione, rinomina, verifica: una riga "m1_<nome>=" con i
 * codici e i millisecondi. true se il file è arrivato intero. */
static bool m1_passo(esbuf *e, const char *nome, const char *dest, bool sopra)
{
	int w = scrivi_motivo(OT4_M1_NEW, M1_KB), c = 0;
	uint64_t dc = 0, t = sys_us();
	if (sopra) {
		c = ag_remove(dest);
		dc = sys_us() - t;
	}
	t = sys_us();
	int r = ag_rename(OT4_M1_NEW, dest);
	uint64_t dr = sys_us() - t;
	SceIoStat st;
	bool ok = w >= 0 && c >= 0 && r >= 0 && ag_stat(OT4_M1_NEW, &st) < 0 && verifica_motivo(dest, M1_KB);
	es_add(e, "m1_%s=%s scrittura 0x%08x, cancella 0x%08x in %s ms, rinomina 0x%08x in %s ms\n", nome, ok ? "ok" : "NO",
	       (unsigned)w, (unsigned)c, ms1(dc), (unsigned)r, ms1(dr));
	DW_LOGI("aggiorna: misura: %s: %s; cancella 0x%08x in %s ms, rinomina 0x%08x in %s ms", nome, sino(ok), (unsigned)c,
	        ms1(dc), (unsigned)r, ms1(dr));
	return ok;
}

static void m1_pulisci(void)
{
	ag_remove(OT4_M1_NEW);
	ag_remove(OT4_M1_LICENZE);
	ag_remove(OT4_M1_DENTRO);
	ag_rmdir(OT4_M1_DIR);
}

/* Rinomine da ux0:data nelle sottocartelle di Dreamware chiuso, una cartella creata, cancella e rinomina
 * (piano_tappa4.md, 25); solo file di prova (OT4_M1_* di otaprova_tappa4.h). */
static void agg_misura(void)
{
	P.righe[0] = "Misura: file di prova nella cartella di Dreamware.";
	P.righe[1] = "Esito: NON riuscita (vedi il registro).";
	P.n_righe = 2;
	if (!dwi_app_chiusa(DW_DREAMWARE_TITLEID, 10000)) {
		esito_add(OTA_K_ESITO_S "=NO Dreamware ancora aperto\n");
		return;
	}
	esbuf e;
	e.o = 0;
	e.b[0] = '\0';
	m1_pulisci();
	/* 1. da ux0:data in licenses/, che c'è già; 2. cancella e rinomina lì sopra; 3. in una cartella appena creata */
	bool a = m1_passo(&e, "licenze", OT4_M1_LICENZE, false);
	bool b = m1_passo(&e, "sostituisci", OT4_M1_LICENZE, true);
	uint64_t t = sys_us();
	int rd = ag_mkdir(OT4_M1_DIR);
	uint64_t dd = sys_us() - t;
	es_add(&e, "m1_mkdir=0x%08x in %s ms\n", (unsigned)rd, ms1(dd));
	bool c = m1_passo(&e, "cartella_nuova", OT4_M1_DENTRO, false);
	m1_pulisci();
	SceIoStat st;
	bool rimasti = ag_stat(OT4_M1_LICENZE, &st) >= 0 || ag_stat(OT4_M1_DENTRO, &st) >= 0 || ag_stat(OT4_M1_NEW, &st) >= 0;
	bool ok = a && b && rd >= 0 && c && !rimasti;
	es_add(&e, "m1_rimasti=%d\n" OTA_K_ESITO_S "=%s\n", rimasti ? 1 : 0, ok ? "ok" : "NO");
	esito_add("%s", e.b);
	dwi_log("misura M1: licenses/ %s, sostituzione %s, cartella nuova 0x%08x e rinomina %s, rimasti %s", sino(a), sino(b),
	        (unsigned)rd, sino(c), sino_l(rimasti));
	if (ok)
		P.righe[1] = "Esito: riuscita.";
}

/* ------------------------------------------------------------ attendi (prova 5) */

#define PW_RING 32
#define BL_RING 16

static volatile int g_run;
static volatile int g_pw_ring[PW_RING];
static volatile unsigned g_pw_n;
static volatile int g_bl_r[BL_RING], g_bl_mode[BL_RING], g_bl_type[BL_RING];
static volatile unsigned g_bl_n;
static volatile int g_cb_r = 1, g_gestore_r = 1, g_gestore_fatto;
static volatile bool g_gestore_chiesto;

static int cb_alimentazione(int notify_id, int notify_count, int power_info, void *user)
{
	(void)notify_id;
	(void)notify_count;
	(void)user;
	g_pw_ring[g_pw_n % PW_RING] = power_info;
	g_pw_n++;
	return 0;
}

static void gestore_blocco(int result, SceShellUtilLockMode mode, SceShellUtilLockType type, void *user)
{
	(void)user;
	unsigned i = g_bl_n % BL_RING;
	g_bl_r[i] = result;
	g_bl_mode[i] = (int)mode;
	g_bl_type[i] = (int)type;
	g_bl_n++;
}

/* I richiami arrivano solo a un thread che dorme "con richiami": qui quelli di alimentazione e,
 * con i blocchi, il gestore degli eventi del blocco (solo osservazione). */
static int thread_richiami(SceSize args, void *argp)
{
	(void)args;
	(void)argp;
	SceUID cb = sceKernelCreateCallback("agg_power", 0, cb_alimentazione, NULL);
	g_cb_r = cb >= 0 ? scePowerRegisterCallback(cb) : cb;
	if (g_gestore_chiesto)
		g_gestore_r = sceShellUtilRegisterEventHandler(gestore_blocco, NULL);
	g_gestore_fatto = 1;
	while (g_run)
		sceKernelDelayThreadCB(500000);
	if (cb >= 0) {
		scePowerUnregisterCallback(cb);
		sceKernelDeleteCallback(cb);
	}
	return 0;
}

/* nomi dei bit dei segnali di alimentazione (psp2common/power.h) */
static void nomi_alimentazione(unsigned v, char *out, size_t cap)
{
	static const struct {
		unsigned bit;
		const char *nome;
	} PW[] = {
		{0x80000000u, "accensione breve"},
		{0x40000000u, "accensione tenuta"},
		{0x20000000u, "PS breve"},
		{0x10000000u, "PS tenuto"},
		{0x08000000u, "PS+accensione"},
		{0x04000000u, "PS+Start"},
		{0x00800000u, "app in ripresa"},
		{0x00400000u, "app sospesa"},
		{0x00200000u, "app ripresa"},
		{0x00100000u, "cambio schermo"},
		{0x00040000u, "sistema ripreso"},
		{0x00020000u, "sistema in ripresa"},
		{0x00010000u, "sistema in sospensione"},
		{0x00001000u, "alimentatore"},
		{0x00000800u, "batteria scarica"},
		{0x00000400u, "sospensione per batteria"},
		{0x00000200u, "sospensione per calore"},
		{0x00000100u, "batteria"},
		{0x00000080u, "dopo la ripresa"},
	};
	size_t o = 0;
	unsigned resto = v;
	out[0] = '\0';
	for (size_t i = 0; i < sizeof(PW) / sizeof(PW[0]); i++) {
		if (!(v & PW[i].bit))
			continue;
		resto &= ~PW[i].bit;
		int k = snprintf(out + o, cap - o, "%s%s", o ? ", " : "", PW[i].nome);
		if (k > 0)
			o += (size_t)k < cap - o ? (size_t)k : cap - o - 1;
	}
	if (resto && o + 1 < cap)
		snprintf(out + o, cap - o, "%saltri 0x%08x", o ? ", " : "", resto);
	if (!out[0])
		snprintf(out, cap, "nessun bit");
}

static const char *nome_sistema(int ev)
{
	switch ((unsigned)ev) {
	case 0x10000003u:
		return "ripresa";
	case 0x10000004u:
		return "acquisto nello Store";
	case 0x10000005u:
		return "messaggio NP";
	case 0x10000006u:
		return "riscatto nello Store";
	default:
		return "sconosciuto";
	}
}

#define N_BLOCCHI 6

static void agg_attendi(void)
{
	static const char *const NOMI[N_BLOCCHI] = {"ps", "menu_rapido", "spegnimento", "usb", "scheda_dentro", "scheda_fuori"};
	const SceShellUtilLockType TIPI[N_BLOCCHI] = {
		P.divieto ? SCE_SHELL_UTIL_LOCK_TYPE_PS_BTN : SCE_SHELL_UTIL_LOCK_TYPE_PS_BTN_2,
		SCE_SHELL_UTIL_LOCK_TYPE_QUICK_MENU,
		SCE_SHELL_UTIL_LOCK_TYPE_POWEROFF_MENU,
		SCE_SHELL_UTIL_LOCK_TYPE_USB_CONNECTION,
		SCE_SHELL_UTIL_LOCK_TYPE_MC_INSERTED,
		SCE_SHELL_UTIL_LOCK_TYPE_MC_REMOVED,
	};
	const bool blocchi = P.blocchi != 0;
	const int secondi = P.secondi;

	/* 1. batteria e alimentatore all'inizio */
	int bat0 = scePowerGetBatteryLifePercent();
	bool ac = scePowerIsPowerOnline() != 0;
	esbuf e;
	e.o = 0;
	e.b[0] = '\0';
	es_add(&e, "batteria_inizio=%d%%\nalimentatore=%s\n", bat0, sino_l(ac));

	/* 2. blocchi, uno per tipo */
	int r_init = 0, blk[N_BLOCCHI], sbl[N_BLOCCHI];
	for (int i = 0; i < N_BLOCCHI; i++)
		blk[i] = sbl[i] = 0;
	if (blocchi) {
		r_init = sceShellUtilInitEvents(0);
		for (int i = 0; i < N_BLOCCHI; i++)
			blk[i] = sceShellUtilLock(TIPI[i]);
		DW_LOGI("aggiorna: attendi: InitEvents 0x%08x, blocchi PS 0x%08x, menu rapido 0x%08x, spegnimento 0x%08x, USB "
		        "0x%08x, scheda inserita 0x%08x, scheda tolta 0x%08x",
		        (unsigned)r_init, (unsigned)blk[0], (unsigned)blk[1], (unsigned)blk[2], (unsigned)blk[3],
		        (unsigned)blk[4], (unsigned)blk[5]);
		es_add(&e, "init=0x%08x\n", (unsigned)r_init);
		for (int i = 0; i < N_BLOCCHI; i++)
			es_add(&e, "blocco_%s=0x%08x\n", NOMI[i], (unsigned)blk[i]);
	} else {
		DW_LOGI("aggiorna: attendi: nessun blocco (blocchi=0)");
	}
	esito_add("%s", e.b);
	e.o = 0;
	e.b[0] = '\0';

	/* 3. thread dei richiami (alimentazione e, con i blocchi, gestore degli eventi del blocco) */
	g_run = 1;
	g_gestore_chiesto = blocchi && r_init >= 0;
	SceUID th = sceKernelCreateThread("agg_richiami", thread_richiami, 160, 16 * 1024, 0, 0, NULL);
	int rth = th >= 0 ? sceKernelStartThread(th, 0, NULL) : th;
	if (rth < 0)
		DW_LOGE("aggiorna: attendi: thread dei richiami non avviato (0x%08x)", (unsigned)rth);
	evento("attendi %d s, blocchi %s, divieto %s", secondi, sino_l(blocchi), sino_l(P.divieto != 0));

	/* 4. ciclo ogni 50 ms fino a `secondi` di tempo attivo */
	char l_restano[48];
	const char *righe[8];
	int nr = 0;
	righe[nr++] = "Prova 5: protezioni dell'aggiornamento";
	righe[nr++] = l_restano;
	righe[nr++] = "Prova il tasto PS (breve e tenuto) e il tasto di accensione";
	righe[nr++] = "(tenuto 2-3 secondi, mai più di 5).";
	if (blocchi) {
		righe[nr++] = "Tasto PS, menu rapido e menu di spegnimento bloccati.";
	} else {
		righe[nr++] = "Nessun blocco: il tasto PS porta alla schermata della PSVITA.";
		righe[nr++] = "Per tornare qui tocca la bolla di " AGM_NOME ".";
	}
	righe[nr++] = "Alla fine riapro Dreamware.";

	uint64_t total = (uint64_t)secondi * 1000000ULL, active = 0, next_tick = 0, pause_max_us = 0;
	unsigned pauses = 0, ticks = 0, tasti = 0, pw_logged = 0, bl_logged = 0;
	int tick_r[3] = {0, 0, 0};
	bool tick_first = true, gestore_logged = false;
	int shown = -1;
	uint32_t prev_buttons = 0xFFFFFFFFu;
	uint64_t s_prev = sys_us(), r_prev = rtc_us(), p_prev = proc_us();
	while (active < total) {
		sceKernelDelayThread(50000);
		uint64_t s_now = sys_us(), r_now = rtc_us(), p_now = proc_us();
		uint64_t ds = s_now - s_prev, dr = r_now >= r_prev ? r_now - r_prev : 0, dp = p_now - p_prev;
		s_prev = s_now;
		r_prev = r_now;
		p_prev = p_now;
		if (dr > 500000) { /* l'orologio è andato avanti più del previsto: app sospesa o standby */
			pauses++;
			if (dr > pause_max_us)
				pause_max_us = dr;
			evento("pausa: orologio +%llu ms, sistema +%llu ms, processo +%llu ms", (unsigned long long)(dr / 1000),
			       (unsigned long long)(ds / 1000), (unsigned long long)(dp / 1000));
		}
		/* tempo attivo: il conto alla rovescia riprende da dove era dopo una sospensione */
		active += dp < 200000 ? dp : 200000;
		if (blocchi && active >= next_tick) {
			int a = sceKernelPowerTick(SCE_KERNEL_POWER_TICK_DISABLE_AUTO_SUSPEND);
			int b = sceKernelPowerTick(SCE_KERNEL_POWER_TICK_DISABLE_OLED_OFF);
			int c = sceKernelPowerTick(SCE_KERNEL_POWER_TICK_DISABLE_OLED_DIMMING);
			if (tick_first) {
				tick_first = false;
				tick_r[0] = a;
				tick_r[1] = b;
				tick_r[2] = c;
				DW_LOGI("aggiorna: attendi: tick contro lo standby 0x%08x, schermo 0x%08x, attenuazione 0x%08x",
				        (unsigned)a, (unsigned)b, (unsigned)c);
			}
			ticks++;
			next_tick = active + 1000000;
		}
		/* tasti (0x00010000 = SCE_CTRL_INTERCEPTED: input preso dal sistema) */
		SceCtrlData pad;
		memset(&pad, 0, sizeof(pad));
		if (sceCtrlPeekBufferPositive(0, &pad, 1) >= 0 && pad.buttons != prev_buttons) {
			if (prev_buttons != 0xFFFFFFFFu || pad.buttons != 0) {
				tasti++;
				evento("tasti 0x%08x", (unsigned)pad.buttons);
			}
			prev_buttons = pad.buttons;
		}
		/* eventi di sistema */
		for (int k = 0; k < 16; k++) {
			SceAppMgrSystemEvent ev;
			memset(&ev, 0, sizeof(ev));
			if (sceAppMgrReceiveSystemEvent(&ev) < 0)
				break;
			evento("sistema 0x%08x (%s)", (unsigned)ev.systemEvent, nome_sistema(ev.systemEvent));
		}
		/* segnali di alimentazione */
		while (pw_logged < g_pw_n) {
			if (g_pw_n - pw_logged > PW_RING)
				pw_logged = g_pw_n - PW_RING; /* persi: troppi in un giro */
			unsigned v = (unsigned)g_pw_ring[pw_logged % PW_RING];
			char nomi[200];
			nomi_alimentazione(v, nomi, sizeof(nomi));
			evento("alimentazione 0x%08x (%s)", v, nomi);
			pw_logged++;
		}
		/* gestore e richiami del blocco */
		if (!gestore_logged && g_gestore_fatto) {
			gestore_logged = true;
			DW_LOGI("aggiorna: attendi: richiami di alimentazione 0x%08x, gestore degli eventi del blocco %s",
			        (unsigned)g_cb_r, g_gestore_chiesto ? "registrato" : "non registrato (nessun blocco)");
			if (g_gestore_chiesto)
				DW_LOGI("aggiorna: attendi: gestore degli eventi del blocco 0x%08x", (unsigned)g_gestore_r);
		}
		while (bl_logged < g_bl_n) {
			if (g_bl_n - bl_logged > BL_RING)
				bl_logged = g_bl_n - BL_RING;
			unsigned i = bl_logged % BL_RING;
			evento("richiamo del blocco: esito 0x%08x, modo %d, tipo 0x%08x", (unsigned)g_bl_r[i], g_bl_mode[i],
			       (unsigned)g_bl_type[i]);
			bl_logged++;
		}
		/* rete e comandi del PC */
		if (ag_servizio()) {
			P.fermata_dal_pc = true;
			evento("fermata dal PC dopo %llu ms di tempo attivo", (unsigned long long)(active / 1000));
			break;
		}
		/* schermata una volta al secondo */
		int left = (int)((total - (active < total ? active : total) + 999999) / 1000000);
		if (left != shown) {
			shown = left;
			snprintf(l_restano, sizeof(l_restano), "Restano %d s.", left);
			ag_stato_testo("attendi: restano %d s, blocchi %s", left, sino_l(blocchi));
			ags_disegna_ora(&g_schermo, AG_TITOLO, righe, nr);
		}
	}

	/* 5. sblocchi in ordine inverso, solo dei tipi bloccati */
	bool ok = true;
	if (blocchi) {
		ok = r_init >= 0;
		for (int i = N_BLOCCHI - 1; i >= 0; i--) {
			if (blk[i] < 0) {
				ok = false;
				continue;
			}
			sbl[i] = sceShellUtilUnlock(TIPI[i]);
			if (sbl[i] < 0)
				ok = false;
		}
		for (int i = 0; i < N_BLOCCHI; i++)
			es_add(&e, "sblocco_%s=%s0x%08x\n", NOMI[i], blk[i] < 0 ? "non bloccato " : "", (unsigned)sbl[i]);
	}
	g_run = 0;
	evento("fine dell'attesa: tempo attivo %llu ms", (unsigned long long)(active / 1000));
	int bat1 = scePowerGetBatteryLifePercent();
	es_add(&e,
	       "attivo_ms=%llu\neventi=%u\ntasti=%u\npause=%u\npausa_max_ms=%llu\nrichiami=%u\nrichiami_blocco=%u\ntick=%u\n"
	       "tick_sospensione=0x%08x\ntick_schermo=0x%08x\ntick_attenuazione=0x%08x\nrichiami_alimentazione=0x%08x\n"
	       "gestore=%s0x%08x\nbatteria_fine=%d%%\nfermata_dal_pc=%d\n",
	       (unsigned long long)(active / 1000), eventi_contati(), tasti, pauses,
	       (unsigned long long)(pause_max_us / 1000), (unsigned)g_pw_n, (unsigned)g_bl_n, ticks, (unsigned)tick_r[0],
	       (unsigned)tick_r[1], (unsigned)tick_r[2], (unsigned)g_cb_r, g_gestore_chiesto ? "" : "non registrato ",
	       (unsigned)g_gestore_r, bat1, P.fermata_dal_pc ? 1 : 0);
	es_add(&e, OTA_K_ESITO_S "=%s\n", ok ? "ok" : "NO");
	esito_add("%s", e.b);
	DW_LOGI("aggiorna: attendi: ESITO blocchi %s, %u eventi, %u pause (max %u ms), tempo attivo %u ms",
	        blocchi ? (ok ? "ok" : "NO") : "non chiesti", eventi_contati(), pauses, (unsigned)(pause_max_us / 1000),
	        (unsigned)(active / 1000));
	P.righe[0] = "Prova 5: protezioni dell'aggiornamento";
	P.righe[1] = "Alla fine riapro Dreamware.";
	P.n_righe = 2;
}

/* ------------------------------------------------------------ ripristina (stub della prova 4) */

static void agg_ripristina(void)
{
	char b[96], riga[64], in_prova[96], contatore[24];
	/* 1. segni trovati */
	if (ag_read_small(DW_OTA_IN_PROVA, b, sizeof(b)) >= 0) {
		size_t n = strcspn(b, "\r\n");
		stampabile(riga, sizeof(riga), b, n);
		snprintf(in_prova, sizeof(in_prova), "presente \"%s\"", riga);
	} else {
		snprintf(in_prova, sizeof(in_prova), "assente");
	}
	SceIoStat st;
	memset(&st, 0, sizeof(st));
	bool in_corso = ag_stat(DW_OTA_IN_CORSO, &st) >= 0;
	if (ag_read_small(OTA_CRASH_CONTATORE, b, sizeof(b)) >= 0) {
		size_t n = strspn(b, "0123456789");
		if (n > 0 && n < sizeof(contatore)) {
			memcpy(contatore, b, n);
			contatore[n] = '\0';
		} else {
			snprintf(contatore, sizeof(contatore), "illeggibile");
		}
	} else {
		snprintf(contatore, sizeof(contatore), "assente");
	}
	DW_LOGI("aggiorna: ripristina: aperto dal comando; versione.in_prova %s, aggiornamento.in_corso %s, contatore dei "
	        "crash %s",
	        in_prova, in_corso ? "presente" : "assente", contatore);
	/* 2. segni tolti */
	int t_prova = ag_remove(DW_OTA_IN_PROVA), t_cont = ag_remove(OTA_CRASH_CONTATORE), t_corso = ag_remove(DW_OTA_IN_CORSO);
	bool ok = (t_prova >= 0 || t_prova == AG_ASSENTE) && (t_cont >= 0 || t_cont == AG_ASSENTE) &&
	          (t_corso >= 0 || t_corso == AG_ASSENTE);
	esito_add("in_prova=%s\nin_corso=%s\ncontatore=%s\ntolto_in_prova=0x%08x\ntolto_contatore=0x%08x\n"
	          "tolto_in_corso=0x%08x\n" OTA_K_ESITO_S "=%s\n",
	          in_prova, in_corso ? "presente" : "assente", contatore, (unsigned)t_prova, (unsigned)t_cont, (unsigned)t_corso,
	          ok ? "ok" : "NO");
	/* 3. registro e schermata */
	DW_LOGI("aggiorna: ripristina: ESITO segni tolti %s (versione.in_prova 0x%08x, contatore 0x%08x, "
	        "aggiornamento.in_corso 0x%08x)",
	        sino(ok), (unsigned)t_prova, (unsigned)t_cont, (unsigned)t_corso);
	P.righe[0] = "Ripristino (prova): aperto dal comando.";
	P.n_righe = 1;
}

/* ------------------------------------------------------------ richiesta e opzioni */

static int opz(esbuf *es, const char *req, const char *key, int def, int min, int max)
{
	uint64_t v = 0;
	if (!req || !ota_kv_u64(req, key, &v))
		return def;
	if (v < (uint64_t)min || v > (uint64_t)max) {
		DW_LOGW("aggiorna: %s=%llu fuori intervallo (%d-%d): uso %d", key, (unsigned long long)v, min, max, def);
		es_add(es, "nota=%s fuori intervallo, uso %d\n", key, def);
		return def;
	}
	return (int)v;
}

bool agg_prova_chiesta(void)
{
	SceIoStat st;
	memset(&st, 0, sizeof(st));
	return ag_stat(OTA_SECONDA_RICHIESTA, &st) >= 0;
}

/* Legge e toglie la richiesta: P e AG.modo; in es le righe per l'esito iniziale, in tempi t0a= e rtc0=. */
static void richiesta_leggi(const agg_avvio *a, esbuf *es, esbuf *tempi)
{
	static char req[1024];
	int rl = ag_read_small(OTA_SECONDA_RICHIESTA, req, sizeof(req));
	int rr = ag_remove(OTA_SECONDA_RICHIESTA);
	es_add(es, "richiesta_tolta=0x%08x\n", (unsigned)rr);
	AG.fonte = "comando";
	P.modo = PM_NESSUNA;
	if (rr < 0) {
		DW_LOGW("aggiorna: richiesta non tolta (0x%08x): per sicurezza niente prova", (unsigned)rr);
		es_add(es, "nota=richiesta non tolta: niente prova\n");
	} else if (rl <= 0) {
		DW_LOGW("aggiorna: richiesta vuota o illeggibile (0x%08x): niente prova", (unsigned)rl);
		es_add(es, "nota=richiesta illeggibile: niente prova\n");
	} else {
		uint64_t t0a = 0, rtc0 = 0;
		bool h_t0a = ota_kv_u64(req, OTA_K_T0A, &t0a), h_rtc0 = ota_kv_u64(req, OTA_K_RTC0, &rtc0);
		if (h_t0a)
			es_add(tempi, OTA_K_T0A "=%llu\n", (unsigned long long)t0a);
		if (h_rtc0)
			es_add(tempi, OTA_K_RTC0 "=%llu\n", (unsigned long long)rtc0);
		bool fresca = h_rtc0 ? (rtc0 <= a->rtc1 && a->rtc1 - rtc0 <= OTA_SECONDA_RICHIESTA_MAX_US)
		                     : (h_t0a && t0a <= a->t1 && a->t1 - t0a <= OTA_SECONDA_RICHIESTA_MAX_US);
		char m[24] = "";
		ota_kv_str(req, OTA_K_MODO, m, sizeof(m));
		if (!fresca) {
			DW_LOGW("aggiorna: richiesta vecchia: niente prova");
			es_add(es, "nota=richiesta vecchia: niente prova\n");
		} else if (strcmp(m, "prova2d") == 0) {
			P.modo = PM_PROVA2D;
			AG.modo = "prova2d";
		} else if (strcmp(m, "attendi") == 0) {
			P.modo = PM_ATTENDI;
			AG.modo = "attendi";
		} else if (strcmp(m, "ripristina") == 0) {
			P.modo = PM_RIPRISTINA;
			AG.modo = "ripristina";
		} else if (strcmp(m, OT4_MODO_MISURA) == 0) {
			P.modo = PM_MISURA;
			AG.modo = OT4_MODO_MISURA;
		} else {
			char shown[24];
			stampabile(shown, sizeof(shown), m, sizeof(shown) - 1);
			DW_LOGW("aggiorna: modo \"%s\" sconosciuto: niente prova", shown);
			AG.modo = "sconosciuto";
		}
	}
	if (a->guardiano < 0 && P.modo != PM_NESSUNA) {
		/* senza guardiano nessuno limita la vita dell'app: niente blocchi né prova, solo la fine */
		DW_LOGW("aggiorna: guardiano non avviato (0x%08x): niente prova (modo chiesto %s)", (unsigned)a->guardiano, AG.modo);
		es_add(es, "nota=guardiano non avviato (0x%08x): niente prova (modo chiesto %s)\n", (unsigned)a->guardiano, AG.modo);
		P.modo = PM_NESSUNA;
		AG.modo = "nessuno";
	}
	/* opzioni (di serie senza una prova da fare) */
	const char *r = P.modo != PM_NESSUNA ? req : NULL;
	P.riavvio = opz(es, r, OTA_K_RIAVVIO, 1, 0, 1);
	P.kb = opz(es, r, OTA_K_KB, 1024, 1, 8192);
	P.pausa = opz(es, r, OTA_K_PAUSA, 5, 0, 30);
	/* secondi solo per attendi (il client scrive secondi=0 negli altri modi: niente avviso) */
	P.secondi = P.modo == PM_ATTENDI ? opz(es, r, OTA_K_SECONDI, 60, 5, 1900) : 0;
	P.blocchi = opz(es, r, OTA_K_BLOCCHI, 1, 0, 1);
	P.divieto = opz(es, r, OTA_K_DIVIETO, 0, 0, 1);
	P.attesa = opz(es, r, OTA_K_ATTESA, 0, 0, 3000);
	P.flag = DW_LANCIO_FLAG;
	uint64_t f = 0;
	if (r && ota_kv_u64(r, OTA_K_FLAG, &f)) {
		if (f == DW_LANCIO_FLAG || f == DW_LANCIO_FLAG_RIPIEGO) {
			P.flag = (int)f;
		} else {
			DW_LOGW("aggiorna: flag=0x%llx non previsto (0x20000 o 0xfffff): uso 0x%x", (unsigned long long)f,
			        DW_LANCIO_FLAG);
			es_add(es, "nota=flag non previsto: 0x%x\n", DW_LANCIO_FLAG);
		}
	}
}

/* ------------------------------------------------------------ fine di una prova */

/* Come riapri_dreamware di main.c, con il flag e l'attesa della richiesta e i codici nell'esito. */
static void prova_riapri(void) __attribute__((noreturn));
static void prova_riapri(void)
{
	int altro = P.flag == DW_LANCIO_FLAG ? DW_LANCIO_FLAG_RIPIEGO : DW_LANCIO_FLAG;
	int r1 = sceAppMgrLaunchAppByUri(P.flag, DW_DREAMWARE_URI), r2 = 0;
	bool prova2 = r1 < 0;
	if (prova2) {
		sceKernelDelayThread(10000);
		r2 = sceAppMgrLaunchAppByUri(altro, DW_DREAMWARE_URI);
	}
	char codici[32];
	if (prova2)
		snprintf(codici, sizeof(codici), "0x%08x,0x%08x", (unsigned)r1, (unsigned)r2);
	else
		snprintf(codici, sizeof(codici), "0x%08x", (unsigned)r1);
	if (P.attesa > 0) {
		/* chi lancia resta vivo? (nessuna scrittura prima della fine dell'attesa) */
		uint64_t t0 = sys_us();
		for (int ms = 0; ms < P.attesa; ms += 100)
			sceKernelDelayThread(100000);
		SceUID pd = 0;
		int vis = sceAppMgrGetIdByName(&pd, DW_DREAMWARE_TITLEID);
		esito_add("dreamware_lancio=%s\nancora_vivo=1 dopo %u ms\ndreamware_visto=0x%08x\n", codici,
		          (unsigned)((sys_us() - t0) / 1000), (unsigned)vis);
	} else {
		esito_add("dreamware_lancio=%s\n", codici);
	}
	sceKernelExitProcess(0);
	for (;;)
		sceKernelDelayThread(1000000);
}

static void prova_fine(void) __attribute__((noreturn));
static void prova_fine(void)
{
	/* a) il segno: da qui dwboot conta solo DRMW00002 in elenco */
	int r = ag_remove(DW_OTA_IN_CORSO);
	esito_add("segno_tolto=0x%08x\n", (unsigned)r);
	DW_LOGI("aggiorna: segno aggiornamento.in_corso tolto: 0x%08x", (unsigned)r);
	bool riavvio = P.modo == PM_PROVA2D && P.riavvio;
	/* b) attesa con il conto alla rovescia */
	int pausa = P.modo == PM_NESSUNA ? 10 : P.modo == PM_ATTENDI ? 0 : P.pausa;
	if (pausa > 0)
		ag_attesa_conto(P.righe, P.n_righe, pausa,
		                riavvio                  ? "Riavvio della PSVITA tra %d s."
		                : P.modo == PM_NESSUNA   ? "Riapro Dreamware tra %d s (X: subito)."
		                                         : "Riapro Dreamware tra %d s.",
		                P.modo == PM_NESSUNA);
	/* c) fine del registro di dwboot (contiene già le righe d'attesa scritte dopo la chiusura del client) */
	int rc = ag_copia_coda_dwboot();
	if (rc >= 0)
		esito_add("dwboot_copia=%d byte\n", rc);
	else
		esito_add("dwboot_copia=0x%08x\n", (unsigned)rc);
	/* d) sblocchi e riga finale (una scrittura) */
	char sb[40] = "";
	if (AG.blocchi_base)
		snprintf(sb, sizeof(sb), "sblocchi_base=0x%08x\n", (unsigned)ag_blocchi_togli());
	esito_add("%s" OTA_K_FINE "=%s\n" OTA_K_TFINE "=%llu\n" OTA_K_RTCFINE "=%llu\n", sb, riavvio ? "riavvio" : "dreamware",
	          (unsigned long long)sys_us(), (unsigned long long)rtc_us());
	DW_LOGI("%s", riavvio ? "aggiorna: fine: riavvio della PSVITA" : "aggiorna: fine: riapro Dreamware");
	ag_registro_chiudi();
	/* e) riavvio (solo prova2d) */
	if (riavvio) {
		int rr = scePowerRequestColdReset();
		for (int i = 0; i < 100; i++)
			sceKernelDelayThread(100000);
		esito_add("riavvio_tornato=1\nriavvio_codice=0x%08x\n", (unsigned)rr);
	}
	/* f) riapertura di Dreamware */
	prova_riapri();
}

/* ------------------------------------------------------------ la prova intera */

/* argc, arg0..3 e parametro dell'app nell'esito: com'è arrivato il lancio */
static void esito_comincia(const agg_avvio *a, const esbuf *es, const esbuf *tempi)
{
	SceUID pid = sceKernelGetProcessId(), pid_dw = 0;
	char nome_raw[32], nome[40], apt[104];
	memset(nome_raw, 0, sizeof(nome_raw));
	int rn = sceAppMgrGetNameById(pid, nome_raw);
	nome_raw[sizeof(nome_raw) - 1] = '\0';
	stampabile(nome, sizeof(nome), nome_raw, sizeof(nome_raw) - 1);
	static char ap[1024];
	memset(ap, 0, sizeof(ap));
	int ra = sceAppMgrGetAppParam(ap);
	ap[sizeof(ap) - 1] = '\0';
	stampabile(apt, sizeof(apt), ap, 100);
	int rdw = sceAppMgrGetIdByName(&pid_dw, DW_DREAMWARE_TITLEID);
	DW_LOGI("aggiorna: pid 0x%08x, nome 0x%08x %s, argc %d, parametro dell'app 0x%08x \"%s\", Dreamware in esecuzione "
	        "0x%08x",
	        (unsigned)pid, (unsigned)rn, nome, a->argc, (unsigned)ra, apt, (unsigned)rdw);
	esbuf args = {.o = 0};
	for (int i = 0; i < a->argc && i < 4; i++) {
		char s[72];
		stampabile(s, sizeof(s), a->argv && a->argv[i] ? a->argv[i] : "(NULL)", 64);
		es_add(&args, "arg%d=%s\n", i, s);
	}
	const char *ver = ag_versione();
	esito_inizio(OTA_K_FORMATO "=1\napp=" DW_AGG_TITLEID " %s\n" OTA_K_PID "=0x%08x\n" OTA_K_NOME
	                           "=0x%08x %s\n" OTA_K_ARGC "=%d\n%s" OTA_K_APPPARAM "=0x%08x %s\ndreamware_vivo=0x%08x\n" OTA_K_FONTE
	                           "=%s\n" OTA_K_MODO "=%s\n%sopzioni=riavvio=%d kb=%d pausa=%d secondi=%d blocchi=%d divieto=%d "
	                           "flag=0x%x attesa=%d\n%s" OTA_K_T1 "=%llu\n" OTA_K_RTC1 "=%llu\n",
	             ver[0] ? ver : "?", (unsigned)pid, (unsigned)rn, nome, a->argc, args.b, (unsigned)ra, apt, (unsigned)rdw, AG.fonte,
	             AG.modo, es->b, P.riavvio, P.kb, P.pausa, P.secondi, P.blocchi, P.divieto, (unsigned)P.flag, P.attesa, tempi->b,
	             (unsigned long long)a->t1, (unsigned long long)a->rtc1);
	P.attiva = true;
}

void agg_prova(const agg_avvio *a)
{
	esbuf es = {.o = 0}, tempi = {.o = 0};
	richiesta_leggi(a, &es, &tempi);
	/* il guardiano parte a 120 s; "attendi" dura di suo e può superare il tetto del percorso vero */
	if (P.modo == PM_ATTENDI)
		ag_guardiano_lungo((unsigned)P.secondi + 120u);
	uint64_t tlancio = 0;
	char lan[256];
	if (ag_read_small(OTA_SECONDA_LANCIO, lan, sizeof(lan)) > 0 && ota_kv_u64(lan, OTA_K_TLANCIO, &tlancio))
		es_add(&tempi, OTA_K_TLANCIO "=%llu\n", (unsigned long long)tlancio);
	DW_LOGI("aggiorna: fonte %s, modo %s; opzioni riavvio=%d kb=%d pausa=%d secondi=%d blocchi=%d divieto=%d "
	        "flag=0x%x attesa=%d",
	        AG.fonte, AG.modo, P.riavvio, P.kb, P.pausa, P.secondi, P.blocchi, P.divieto, (unsigned)P.flag, P.attesa);
	dwi_log("PROVA: %s (otaprova seconda)", AG.modo);
	esito_comincia(a, &es, &tempi);

	/* blocchi di base (attendi li fa da sé, o niente con blocchi=0; niente blocchi senza guardiano) */
	if (P.modo != PM_ATTENDI && a->guardiano >= 0) {
		int ri = 0, rl = 0;
		ag_blocchi_prendi(&ri, &rl);
		esito_add("blocchi_base=0x%08x,0x%08x\n", (unsigned)ri, (unsigned)rl);
		DW_LOGI("aggiorna: blocchi di base 0x%08x, 0x%08x", (unsigned)ri, (unsigned)rl);
	}

	const char *prima = P.modo == PM_PROVA2D      ? "Prova 2d: file di prova nella cartella di Dreamware."
	                    : P.modo == PM_ATTENDI    ? "Prova 5: protezioni dell'aggiornamento"
	                    : P.modo == PM_RIPRISTINA ? "Ripristino (prova)."
	                    : P.modo == PM_MISURA     ? "Misura: file di prova nella cartella di Dreamware."
	                    : a->guardiano < 0        ? "Guardiano non avviato: niente lavoro."
	                                              : "Nessuna richiesta.";
	ags_init(&g_schermo);
	ags_disegna_ora(&g_schermo, AG_TITOLO, &prima, 1);
	esito_add(OTA_K_TSCHERMO "=%llu\n", (unsigned long long)sys_us());
	esito_add("rete=0x%08x\n", (unsigned)ag_rete_avvia());
	ag_servizio();
	ag_stato_testo("%s in corso", AG.modo);
	switch (P.modo) {
	case PM_PROVA2D:
		agg_prova2d();
		break;
	case PM_ATTENDI:
		agg_attendi();
		break;
	case PM_RIPRISTINA:
		agg_ripristina();
		break;
	case PM_MISURA:
		agg_misura();
		break;
	default:
		P.righe[0] = prima;
		P.n_righe = 1;
		break;
	}
	prova_fine(); /* sempre, anche dopo un errore della prova */
}
