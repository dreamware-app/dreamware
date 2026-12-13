/* SPDX-License-Identifier: AGPL-3.0-or-later
 * Dreamware — diario di rete su file (SOLO SVILUPPO, vedi diario_rete.h). Si compila solo con DW_SVILUPPO. La parte senza
 * funzioni Sce (quali righe, indirizzi nascosti, tempi) è in vita/otaprova/otaprova_diario.h, provata sul PC.
 *
 * Una riga del diario (ora dell'orologio, secondi dall'accensione, secondi del registro, poi lo stato):
 *	18:50:14.501 up=2233.370 pr=1906.650 ctl=3/0ms wlan=00000109/0ms srv=ok menu=ok rete=corpo:1041140 mem=1980K scr=12ms
 * ctl = sceNetCtlInetGetState (3 = collegato), wlan = maschera di dwwifi_get, srv = server della porta 9960, rete = passo in
 * corso della connessione (con "corpo" i byte del file). "3/+5012ms" = la chiamata è ancora in corso da 5 s (il valore è
 * quello di prima); "3/vecchio-4200ms" = quel valore non si legge più da tanto. Le righe del registro seguono così come
 * sono: il loro tempo fra parentesi quadre è nella stessa scala di pr, e in ogni giro si scrivono per prime. Le durate sono
 * tutte nel tempo del processo, che in una sospensione sta fermo: una sospensione non sembra una chiamata appesa.
 */
#include "diario_rete.h"

#include "devlink.h"
#include "ota_rete.h" /* dwo_rete_prova_byte */
#include "wifi_vita.h"

#include "otaprova_diario.h"
#include "otaprova_guardia.h"

#include "dw/common.h"
#include "dw/log.h"
#include "dw/net.h" /* dw_time_us, dw_sleep_ms */

#include <psp2/io/fcntl.h>
#include <psp2/io/stat.h>
#include <psp2/kernel/cpu.h>
#include <psp2/kernel/threadmgr.h>
#include <psp2/net/net.h>
#include <psp2/net/netctl.h>
#include <psp2/rtc.h>

#include <stdarg.h>
#include <stdio.h>

#define FETTA_MS 25u      /* le attese si fanno a fette: la fermata e lo svuotamento si vedono subito */
#define GIRO_MS 250u
#define RITARDO_MS 1000u  /* fra due giri dello scrittore: GIRO_MS più 750 ms di ritardo */
#define APPESA_MS 300u    /* dwdia_ferma non aspetta un thread fermo in una chiamata da tanto */
#define MEMORIA_GIRI 8u   /* la memoria di sceNet ogni 2 s */
#define VECCHIO_MS 1000u  /* un valore letto ogni GIRO_MS, se è più vecchio di così, si segna */

/* Una chiamata che può restare appesa. La scrive solo il suo thread (max_ms lo azzera lo scrittore); 32 bit, così ogni
 * campo si legge intero. */
typedef struct {
	const char *nome;
	bool spesso; /* si legge ogni GIRO_MS: un valore vecchio vuol dire che il suo thread è fermo altrove */
	volatile uint32_t da_ms; /* quando è cominciata, 0 = non è in corso */
	volatile uint32_t fine_ms, ultimo_ms, max_ms, giri;
	volatile int esito;
	/* ultimo cambiamento dell'esito: che cosa era prima e quando; cambi per ultimo, è quello che guarda lo scrittore */
	volatile int prima;
	volatile uint32_t cambio_ms, cambi;
} posto;

enum { P_CTL = 0, P_MEM, P_WLAN, P_MENU, P_SEGNALE, P_N };
static posto g_posto[P_N] = {
	{.nome = "sceNetCtlInetGetState", .spesso = true},
	{.nome = "sceNetGetStatisticsInfo"},
	{.nome = "sceWlanGetConfiguration", .spesso = true},
	{.nome = "sceNetCtlInetGetState dal menu"},
	{.nome = "sceNetCtlInetGetInfo (segnale) dal menu"},
};

enum { T_CTL = 0, T_WLAN, T_SCR, T_N };
static volatile int g_vivo[T_N], g_ferma;
static volatile unsigned g_battito, g_svuota, g_svuotato;
static volatile uint32_t g_pausa_da, g_pausa_ms; /* dwdia_pausa; 0 ms = nessuna */

/* solo dello scrittore; dim, errori, scritto e scrivo_da li legge anche "stato" */
static struct {
	uint32_t base; /* ora_ms quando il tempo del registro era zero */
	uint32_t pos; /* nell'anello del registro */
	dia_filtro filtro;
	char riga[1300]; /* riga del registro che sta arrivando */
	size_t riga_n;
	char buf[8192]; /* da scrivere */
	size_t n;
	uint32_t perse, fallite; /* righe di stato e scritture, dall'ultima scrittura buona */
	int codice;              /* dell'ultima scrittura fallita */
	volatile uint32_t dim, errori, sync_ko, scritto_ms, scrivo_da;
	bool gira_ko; /* il file pieno non si rinomina: avviso già dato */
} W;

static struct { /* server della porta 9960 (devlink.c), visto dallo scrittore */
	uint32_t giri, da_ms;
	int dove;
} g_srv;

static uint32_t ora_ms(void) /* tempo del processo, mai 0 */
{
	uint32_t m = (uint32_t)dw_time_ms();
	return m ? m : 1;
}

/* da ora_ms al tempo fra parentesi quadre delle righe del registro */
static uint32_t nel_registro(uint32_t ms) { return ms - W.base; }

static int64_t sistema_us(void) { return (int64_t)sceKernelGetSystemTimeWide(); }

static int64_t orologio_us(void)
{
	SceRtcTick t;
	memset(&t, 0, sizeof(t));
	sceRtcGetCurrentTick(&t);
	return (int64_t)t.tick;
}

static void posto_inizio(posto *p) { p->da_ms = ora_ms(); }

static void posto_fine(posto *p, int esito)
{
	const uint32_t da = p->da_ms, ora = ora_ms(), ms = da ? ora - da : 0;
	if (p->giri && esito != p->esito) {
		p->prima = p->esito;
		p->cambio_ms = ora;
		p->esito = esito;
		p->cambi++;
	} else {
		p->esito = esito;
	}
	p->ultimo_ms = ms;
	if (ms > p->max_ms)
		p->max_ms = ms;
	p->fine_ms = ora;
	p->giri++;
	p->da_ms = 0;
}

/* ------------------------------------------------------------ i due campionatori */

static void pausa(uint32_t ms)
{
	for (uint32_t t = 0; t < ms && !g_ferma; t += FETTA_MS)
		dw_sleep_ms(FETTA_MS);
}

static int finito(int quale)
{
	g_vivo[quale] = 0;
	sceKernelExitDeleteThread(0);
	return 0;
}

static int ctl_thread(SceSize args, void *argp)
{
	(void)args;
	(void)argp;
	for (unsigned giro = 0; !g_ferma; giro++) {
		int st = -1;
		posto_inizio(&g_posto[P_CTL]);
		int r = sceNetCtlInetGetState(&st);
		posto_fine(&g_posto[P_CTL], r < 0 ? r : st);
		if (giro % MEMORIA_GIRI == 0 && !g_ferma) {
			SceNetStatisticsInfo si;
			memset(&si, 0, sizeof(si));
			posto_inizio(&g_posto[P_MEM]);
			r = sceNetGetStatisticsInfo(&si, 0);
			posto_fine(&g_posto[P_MEM], r < 0 ? -1 : si.libnet_mem_free_size / 1024);
		}
		pausa(GIRO_MS);
	}
	return finito(T_CTL);
}

static int wlan_thread(SceSize args, void *argp)
{
	(void)args;
	(void)argp;
	while (!g_ferma) {
		posto_inizio(&g_posto[P_WLAN]);
		posto_fine(&g_posto[P_WLAN], dwwifi_get());
		pausa(GIRO_MS);
	}
	return finito(T_WLAN);
}

/* ------------------------------------------------------------ file, dietro la guardia delle prove */

static SceUID apri(const char *p, int flags) { return ota_open_ok(p, flags) ? sceIoOpen(p, flags, 0666) : -1; }
static int togli(const char *p) { return ota_write_ok(p) ? sceIoRemove(p) : -1; }

static uint32_t dimensione(const char *p)
{
	SceIoStat st;
	return sceIoGetstat(p, &st) >= 0 ? (uint32_t)st.st_size : 0;
}

/* Pieno: il file diventa "prima", al posto di quello che c'era. */
static bool gira(void)
{
	togli(DIA_FILE_PRIMA);
	if (!ota_write_ok(DIA_FILE) || !ota_write_ok(DIA_FILE_PRIMA) || sceIoRename(DIA_FILE, DIA_FILE_PRIMA) < 0)
		return false;
	W.dim = 0;
	return true;
}

/* dwdia_pausa: in questi momenti la scheda non si tocca */
static bool in_pausa(void)
{
	const uint32_t ms = g_pausa_ms;
	return ms && ora_ms() - g_pausa_da < ms;
}

/* Tutto il buffer: apri in coda, scrivi, sync, chiudi. Il file non resta mai aperto: uno standby lungo può chiuderlo e uno
 * spegnimento forzato trova quasi sempre la scheda ferma. false = non tutto è scritto: quello che manca resta nel buffer e
 * si riprova al giro dopo. Un file pieno che non si rinomina (per esempio aperto via FTP) si allunga intanto fino alle due
 * metà, poi si aspetta: le righe restano nel registro. */
static bool scrivi(void)
{
	if (W.n == 0)
		return true;
	if (in_pausa())
		return false;
	const uint32_t t0 = ora_ms();
	W.scrivo_da = t0;
	if (dia_gira(W.dim, (uint32_t)W.n)) {
		const bool girato = gira();
		if (!girato && !W.gira_ko)
			DW_LOGW("otaprova: diario: il file pieno non si rinomina: continuo nello stesso e riprovo");
		W.gira_ko = !girato;
	}
	int r = dia_troppo(W.dim, (uint32_t)W.n) ? -1 : apri(DIA_FILE, SCE_O_WRONLY | SCE_O_CREAT | SCE_O_APPEND);
	if (r >= 0) {
		const SceUID fd = r;
		r = sceIoWrite(fd, W.buf, (SceSize)W.n);
		const int s = sceIoSyncByFd(fd, 0);
		sceIoClose(fd);
		W.dim += r > 0 ? (uint32_t)r : 0;
		W.n = dia_resto(W.buf, W.n, r);
		if (r >= 0 && s < 0 && W.sync_ko++ == 0) /* scritti, ma forse non ancora sulla scheda: riscriverli li farebbe doppi */
			DW_LOGW("otaprova: diario: sync non riuscito (0x%08x): uno spegnimento forzato può perdere le ultime righe", (unsigned)s);
	}
	if (W.n) {
		W.errori++;
		W.fallite++;
		W.codice = r;
	}
	W.scritto_ms = ora_ms() - t0;
	W.scrivo_da = 0;
	return W.n == 0;
}

/* ------------------------------------------------------------ righe */

static void metti(const char *s, size_t n)
{
	if (W.n + n + 1 > sizeof(W.buf))
		scrivi();
	if (W.n + n + 1 > sizeof(W.buf)) {
		W.perse++;
		return;
	}
	memcpy(W.buf + W.n, s, n);
	W.n += n;
	W.buf[W.n++] = '\n';
}

/* "3/0ms", "3/+5012ms" se la chiamata è ancora in corso, "3/vecchio-4200ms" se è il suo thread a non tornare a farla;
 * "?" = mai finita una volta */
static void valore(char *out, size_t cap, const posto *p, bool esa)
{
	char v[16];
	const uint32_t da = p->da_ms, eta = ora_ms() - p->fine_ms;
	const int e = p->esito;
	if (p->giri == 0)
		dw_strlcpy(v, "?", sizeof(v));
	else if (esa || e < 0)
		snprintf(v, sizeof(v), "%08x", (unsigned)e);
	else
		snprintf(v, sizeof(v), "%d", e);
	if (da)
		snprintf(out, cap, "%s/+%ums", v, (unsigned)(ora_ms() - da));
	else if (p->spesso && p->giri && eta >= VECCHIO_MS && eta < 0x80000000u)
		snprintf(out, cap, "%s/vecchio-%ums", v, (unsigned)eta);
	else
		snprintf(out, cap, "%s/%ums", v, (unsigned)p->ultimo_ms);
}

static uint32_t g_menu_da; /* ultimo fotogramma visto, tempo del processo */

/* Una riga con i tempi e lo stato; cosa = "" per il battito */
static void riga(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
static void riga(const char *fmt, ...)
{
	char cosa[200], t[560], ora[32], ctl[40], wlan[40], srv[40], menu[40], rete[32], mem[16];
	va_list ap;
	va_start(ap, fmt);
	vsnprintf(cosa, sizeof(cosa), fmt, ap);
	va_end(ap);
	SceDateTime c;
	if (sceRtcGetCurrentClockLocalTime(&c) >= 0)
		snprintf(ora, sizeof(ora), "%02u:%02u:%02u.%03u", c.hour, c.minute, c.second, (c.microsecond / 1000) % 1000);
	else
		dw_strlcpy(ora, "??:??:??.???", sizeof(ora));
	const uint64_t up = (uint64_t)sistema_us();
	const uint32_t adesso = ora_ms(), pr = nel_registro(adesso);
	valore(ctl, sizeof(ctl), &g_posto[P_CTL], false);
	valore(wlan, sizeof(wlan), &g_posto[P_WLAN], true);
	if (g_srv.giri == 0)
		dw_strlcpy(srv, "-", sizeof(srv)); /* non ancora partito: mai avuto il Wi-Fi */
	else if (adesso - g_srv.da_ms >= DIA_SRV_FERMO_MS)
		snprintf(srv, sizeof(srv), "%d/fermo-%ums", g_srv.dove, (unsigned)(adesso - g_srv.da_ms));
	else
		dw_strlcpy(srv, "ok", sizeof(srv));
	const uint32_t fermo = adesso - g_menu_da;
	if (g_posto[P_MENU].da_ms)
		dw_strlcpy(menu, "in-stato", sizeof(menu));
	else if (g_posto[P_SEGNALE].da_ms)
		dw_strlcpy(menu, "in-segnale", sizeof(menu));
	else if (g_battito == 0)
		dw_strlcpy(menu, "avvio", sizeof(menu));
	else if (fermo >= DIA_FERMO_MS)
		snprintf(menu, sizeof(menu), "fermo-%ums", (unsigned)fermo);
	else
		dw_strlcpy(menu, "ok", sizeof(menu));
	if (g_posto[P_MEM].giri && g_posto[P_MEM].esito >= 0)
		snprintf(mem, sizeof(mem), "%dK", g_posto[P_MEM].esito);
	else
		dw_strlcpy(mem, "?", sizeof(mem));
	if (strcmp(W.filtro.passo, "corpo") == 0) /* se i byte non crescono più la ricezione, o la scrittura del .part, è ferma */
		snprintf(rete, sizeof(rete), "corpo:%u", (unsigned)dwo_rete_prova_byte());
	else
		dw_strlcpy(rete, W.filtro.passo[0] ? W.filtro.passo : "-", sizeof(rete));
	int n = snprintf(t, sizeof(t), "%s up=%u.%03u pr=%u.%03u ctl=%s wlan=%s srv=%s menu=%s rete=%s mem=%s scr=%ums%s%s", ora,
	                 (unsigned)(up / 1000000), (unsigned)(up / 1000 % 1000), (unsigned)(pr / 1000), (unsigned)(pr % 1000), ctl,
	                 wlan, srv, menu, rete, mem, (unsigned)W.scritto_ms, cosa[0] ? " " : "", cosa);
	if (n > 0)
		metti(t, (size_t)n < sizeof(t) ? (size_t)n : sizeof(t) - 1);
}

/* Le righe nuove del registro. Se il file non si scrive restano nell'anello (256 KB) e si riprendono al giro dopo: si legge
 * un pezzo solo quando c'è posto per tutte le sue righe. */
static void registro(void)
{
	static char pezzo[2048], pulita[sizeof(W.riga) + 8];
	_Static_assert(sizeof(W.buf) / 2 > sizeof(pezzo) + sizeof(W.riga) + 1, "mezzo buffer: un pezzo e la riga a metà di prima");
	uint32_t k;
	while ((W.n <= sizeof(W.buf) / 2 || scrivi()) && (k = dwl_log_leggi(&W.pos, pezzo, sizeof(pezzo))) > 0)
		for (uint32_t i = 0; i < k; i++) {
			if (pezzo[i] != '\n') {
				if (W.riga_n < sizeof(W.riga))
					W.riga[W.riga_n++] = pezzo[i];
				continue;
			}
			if (dia_serve(&W.filtro, W.riga, W.riga_n))
				metti(pulita, dia_copia(pulita, sizeof(pulita), W.riga, W.riga_n));
			W.riga_n = 0;
		}
}

/* ------------------------------------------------------------ lo scrittore */

/* Cambiamento del valore di una chiamata letta spesso (con il momento in cui si è visto, nella scala di pr), chiamata lenta,
 * chiamata ancora in corso. true = c'era qualcosa da scrivere. */
static bool guarda(posto *p, uint32_t *cambi, dia_occhio *o, uint32_t ora, bool esa)
{
	bool novita = false;
	const uint32_t c = p->cambi, lenta = p->max_ms;
	if (p->spesso && c != *cambi) {
		const uint32_t q = nel_registro(p->cambio_ms);
		char piu[40] = "";
		if (c - *cambi > 1) /* lo scrittore era in ritardo: qui c'è solo l'ultimo */
			snprintf(piu, sizeof(piu), " (%u cambiamenti, l'ultimo)", (unsigned)(c - *cambi));
		riga(esa ? "CAMBIO %s %08x -> %08x a %u.%03u%s" : "CAMBIO %s %d -> %d a %u.%03u%s", p->nome, p->prima, p->esito,
		     (unsigned)(q / 1000), (unsigned)(q % 1000), piu);
		novita = true;
	}
	*cambi = c;
	if (lenta >= DIA_LENTA_MS) {
		p->max_ms = 0;
		riga("LENTA %s: finita dopo %u ms", p->nome, (unsigned)lenta);
		novita = true;
	}
	const uint32_t s = dia_in_corso(o, p->da_ms, ora);
	if (s) {
		riga("ANCORA IN CORSO %s da %u s", p->nome, (unsigned)s);
		novita = true;
	}
	return novita;
}

/* Il server della porta 9960 fa ancora i suoi giri? Se no, dove si è fermato: anche lui chiama sceNetCtl e chiude socket. */
static bool guarda_server(dia_occhio *o, uint32_t ora)
{
	static const char *const DOVE[] = {"attesa", "invio", "ricezione", "registro", "stato del Wi-Fi", "apertura o chiusura"};
	uint32_t giri = 0, b;
	dwl_debug_state(&g_srv.dove, &giri, &b);
	if (giri != g_srv.giri) {
		g_srv.giri = giri;
		g_srv.da_ms = ora;
	}
	const bool fermo = giri && ora - g_srv.da_ms >= DIA_SRV_FERMO_MS;
	const uint32_t s = dia_in_corso(o, fermo ? g_srv.da_ms : 0, ora);
	if (s)
		riga("ANCORA IN CORSO server 9960 (%s) da %u s",
		     g_srv.dove >= 0 && (size_t)g_srv.dove < sizeof(DOVE) / sizeof(DOVE[0]) ? DOVE[g_srv.dove] : "?", (unsigned)s);
	return s != 0;
}

static int scr_thread(SceSize args, void *argp)
{
	(void)args;
	(void)argp;
	uint32_t cambi[P_N] = {0};
	dia_occhio occhio[P_N], occhio_menu, occhio_srv;
	memset(occhio, 0, sizeof(occhio));
	memset(&occhio_menu, 0, sizeof(occhio_menu));
	memset(&occhio_srv, 0, sizeof(occhio_srv));
	int64_t sis = sistema_us(), pro = (int64_t)dw_time_us(), oro = orologio_us();
	unsigned battito = g_battito;
	uint32_t novita = ora_ms(), scritta = novita;
	bool menu_fermo = false;
	SceDateTime c;
	char data[24] = "?";
	if (sceRtcGetCurrentClockLocalTime(&c) >= 0)
		snprintf(data, sizeof(data), "%04u-%02u-%02u", c.year, c.month, c.day);
	char inizio[120];
	int in = snprintf(inizio, sizeof(inizio), "\n===== avvio %s, Dreamware %s (serie %d)", data, DW_VERSIONE, DW_SERIE);
	metti(inizio, (size_t)in);
	riga("diario acceso");
	for (;;) {
		const bool fine = g_ferma != 0; /* letti prima del registro: le righe scritte fin qui ci sono tutte */
		const unsigned svuota = g_svuota;
		const int64_t s1 = sistema_us(), p1 = (int64_t)dw_time_us(), o1 = orologio_us();
		const uint32_t ora = ora_ms();
		bool nuovo = false;

		registro(); /* per prime le righe già scritte: così l'ordine del file è quello dei fatti */
		const uint64_t fermo = dia_fermo_ms(s1 - sis, p1 - pro, o1 - oro);
		if (fermo) {
			riga("SALTO: processo fermo %u,%u s (sistema +%d ms, orologio +%d ms, processo +%d ms)", (unsigned)(fermo / 1000),
			     (unsigned)(fermo / 100 % 10), (int)((s1 - sis) / 1000), (int)((o1 - oro) / 1000), (int)((p1 - pro) / 1000));
			nuovo = true;
		}
		if (p1 - pro > (int64_t)RITARDO_MS * 1000) {
			riga("RITARDO: giro di %u ms (ultima scrittura %u ms)", (unsigned)((p1 - pro) / 1000), (unsigned)W.scritto_ms);
			nuovo = true;
		}
		sis = s1;
		pro = p1;
		oro = o1;

		for (int i = 0; i < P_N; i++)
			nuovo |= guarda(&g_posto[i], &cambi[i], &occhio[i], ora, i == P_WLAN);
		nuovo |= guarda_server(&occhio_srv, ora);

		if (g_battito != battito) {
			if (menu_fermo)
				riga("MENU RIPARTITO dopo %u ms", (unsigned)(ora - g_menu_da));
			battito = g_battito;
			g_menu_da = ora;
			menu_fermo = false;
		}
		const uint32_t sm = dia_in_corso(&occhio_menu, g_menu_da, ora);
		if (sm) {
			riga(g_battito ? "MENU FERMO da %u s" : "AVVIO: menu non ancora partito, da %u s", (unsigned)sm);
			nuovo = menu_fermo = true;
		}

		if (nuovo)
			novita = ora;
		const posto *ctl = &g_posto[P_CTL];
		const bool collegato = ctl->giri && ctl->esito == SCE_NETCTL_STATE_CONNECTED;
		if (nuovo) {
			scritta = ora;
		} else if (ora - scritta >= dia_battito_ms(collegato, ora - novita)) {
			riga("%s", "");
			scritta = ora;
		}
		if (fine)
			riga("diario fermo");
		if (scrivi() && (W.perse || W.fallite)) {
			const uint32_t perse = W.perse, fallite = W.fallite;
			W.perse = W.fallite = 0;
			riga("SCRITTURA di nuovo buona: prima fallita %u volte (codice 0x%08x), %u righe di stato perse", (unsigned)fallite,
			     (unsigned)W.codice, (unsigned)perse);
			if (fine)
				scrivi();
		}
		g_svuotato = svuota;
		if (fine)
			break;
		for (uint32_t t = 0; t < GIRO_MS && !g_ferma && g_svuota == svuota; t += FETTA_MS)
			dw_sleep_ms(FETTA_MS);
	}
	return finito(T_SCR);
}

/* ------------------------------------------------------------ accendere e spegnere, dal thread principale */

static bool thread_vivo(void) { return g_vivo[T_CTL] || g_vivo[T_WLAN] || g_vivo[T_SCR]; }

static bool parte(int quale, const char *nome, SceKernelThreadEntry fn)
{
	g_vivo[quale] = 1;
	SceUID t = sceKernelCreateThread(nome, fn, 160, 16 * 1024, 0, SCE_KERNEL_CPU_MASK_USER_1, NULL);
	int r = t < 0 ? t : sceKernelStartThread(t, 0, NULL);
	if (r >= 0)
		return true;
	g_vivo[quale] = 0;
	if (t >= 0)
		sceKernelDeleteThread(t);
	DW_LOGE("otaprova: diario: thread %s non avviato (0x%08x)", nome, (unsigned)r);
	return false;
}

/* Solo lo scrittore; i due campionatori chiamano la rete e vengono dopo (dwdia_campiona). da = posizione del registro da
 * cui cominciare */
static bool accendi(uint32_t da)
{
	if (thread_vivo()) {
		DW_LOGW("otaprova: diario: %s", g_ferma ? "un thread è ancora fermo in una chiamata di rete: riprova o riapri Dreamware"
		                                      : "già acceso");
		return !g_ferma;
	}
	sceIoMkdir(OTA_DIR, 0777); /* se c'è già l'errore è innocuo */
	memset(&W, 0, sizeof(W));
	memset(&g_srv, 0, sizeof(g_srv));
	W.base = ora_ms() - (uint32_t)(dwl_log_us() / 1000);
	W.pos = da;
	W.dim = dimensione(DIA_FILE);
	for (int i = 0; i < P_N; i++)
		g_posto[i].da_ms = g_posto[i].ultimo_ms = g_posto[i].max_ms = g_posto[i].giri = g_posto[i].cambi = 0;
	g_menu_da = ora_ms();
	g_svuotato = g_svuota;
	g_pausa_ms = 0;
	g_ferma = 0;
	return parte(T_SCR, "dw_dia_scr", scr_thread);
}

void dwdia_campiona(void)
{
	if (!g_vivo[T_SCR] || g_ferma || g_vivo[T_CTL] || g_vivo[T_WLAN])
		return;
	if (!parte(T_CTL, "dw_dia_ctl", ctl_thread) || !parte(T_WLAN, "dw_dia_wlan", wlan_thread))
		dwdia_ferma();
}

void dwdia_ferma(void)
{
	if (!thread_vivo() || g_ferma)
		return;
	DW_LOGI("otaprova: diario: lo fermo");
	g_pausa_ms = 0; /* le ultime righe si scrivono */
	g_ferma = 1;
	const uint32_t t0 = ora_ms();
	for (;;) {
		const uint32_t ora = ora_ms(), ctl = g_posto[P_CTL].da_ms, mem = g_posto[P_MEM].da_ms, wlan = g_posto[P_WLAN].da_ms;
		const bool ctl_appeso = (ctl && ora - ctl > APPESA_MS) || (mem && ora - mem > APPESA_MS);
		const bool wlan_appeso = wlan && ora - wlan > APPESA_MS;
		if ((!g_vivo[T_SCR] && (!g_vivo[T_CTL] || ctl_appeso) && (!g_vivo[T_WLAN] || wlan_appeso)) || ora - t0 >= 1000)
			break;
		dw_sleep_ms(5);
	}
	if (thread_vivo())
		DW_LOGW("otaprova: diario: non si è fermato tutto (scrittore %d, sceNetCtl %d, wlan %d)", g_vivo[T_SCR], g_vivo[T_CTL],
		        g_vivo[T_WLAN]);
}

void dwdia_svuota(unsigned ms)
{
	if (!g_vivo[T_SCR] || g_ferma)
		return;
	const unsigned chiesto = ++g_svuota;
	const uint32_t t0 = ora_ms();
	while (g_svuotato != chiesto && g_vivo[T_SCR] && ora_ms() - t0 < ms)
		dw_sleep_ms(5);
}

void dwdia_pausa(unsigned ms)
{
	g_pausa_ms = 0;
	g_pausa_da = ora_ms();
	g_pausa_ms = ms;
}

void dwdia_battito(unsigned fotogramma) { g_battito = fotogramma; }

void dwdia_menu_inizio(dwdia_chiamata c) { posto_inizio(&g_posto[c == DWDIA_SEGNALE ? P_SEGNALE : P_MENU]); }
void dwdia_menu_fine(dwdia_chiamata c, int esito) { posto_fine(&g_posto[c == DWDIA_SEGNALE ? P_SEGNALE : P_MENU], esito); }

static bool segno(void)
{
	SceIoStat st;
	return sceIoGetstat(DIA_SEGNO, &st) >= 0;
}

bool dwdia_acceso(void) { return thread_vivo() || segno(); }

void dwdia_avvio(void)
{
	if (segno() && accendi(0)) /* 0: anche le righe dall'apertura */
		DW_LOGI("otaprova: diario: acceso (%s)", DIA_FILE);
}

/* ------------------------------------------------------------ comandi */

static void stato(void)
{
	const bool vivo = thread_vivo();
	DW_LOGI("otaprova: diario: %s; alle prossime aperture %s; %s %u byte, %s %u byte",
	        !vivo ? "spento" : g_ferma ? "fermato, ma un thread è ancora vivo" : "acceso", segno() ? "riparte da solo" : "no",
	        DIA_FILE, (unsigned)dimensione(DIA_FILE), DIA_FILE_PRIMA, (unsigned)dimensione(DIA_FILE_PRIMA));
	if (!vivo)
		return;
	for (int i = 0; i < P_N; i++) {
		char v[40];
		valore(v, sizeof(v), &g_posto[i], i == P_WLAN);
		DW_LOGI("otaprova: diario: %s = %s (%u giri)", g_posto[i].nome, v, (unsigned)g_posto[i].giri);
	}
	const uint32_t da = W.scrivo_da;
	DW_LOGI("otaprova: diario: ultima scrittura %u ms, errori %u, sync falliti %u%s%s", (unsigned)W.scritto_ms,
	        (unsigned)W.errori, (unsigned)W.sync_ko, W.gira_ko ? ", il file pieno NON si rinomina" : "",
	        da && ora_ms() - da > DIA_FERMO_MS ? ", una scrittura è ANCORA IN CORSO" : "");
}

static void spegni(void)
{
	togli(DIA_SEGNO);
	dwdia_ferma();
}

void dwdia_comando(const char *args)
{
	const size_t l = strcspn(args, " ");
	const char *resto = args + l + strspn(args + l, " ");
	const bool solo = *resto == '\0';
	if (solo && l == 2 && strncmp(args, "on", l) == 0) {
		sceIoMkdir(OTA_DIR, 0777);
		SceUID fd = apri(DIA_SEGNO, SCE_O_WRONLY | SCE_O_CREAT | SCE_O_TRUNC);
		if (fd >= 0) {
			sceIoWrite(fd, "1\n", 2);
			sceIoSyncByFd(fd, 0);
			sceIoClose(fd);
		} else {
			DW_LOGE("otaprova: diario: %s non scritto (0x%08x)", DIA_SEGNO, (unsigned)fd);
		}
		if (accendi(dwl_log_pos())) {
			dwdia_campiona();
			stato();
		}
	} else if (solo && l == 3 && strncmp(args, "off", l) == 0) {
		spegni();
		stato();
	} else if (solo && l == 5 && strncmp(args, "stato", l) == 0) {
		stato();
	} else if (solo && l == 5 && strncmp(args, "togli", l) == 0) {
		spegni();
		if (g_vivo[T_SCR]) {
			DW_LOGW("otaprova: diario: sta ancora scrivendo: i file restano, riprova");
			return;
		}
		togli(DIA_FILE);
		togli(DIA_FILE_PRIMA);
		stato();
	} else if (!solo && l == 5 && strncmp(args, "segna", l) == 0) {
		char t[64];
		ota_testo_utf8(t, sizeof(t), resto, 60);
		if (!thread_vivo() || g_ferma) {
			DW_LOGW("otaprova: diario: spento, segno non scritto (otaprova diario on)");
			return;
		}
		DW_LOGI("otaprova: diario: SEGNO %s", t); /* una riga I del registro: nel file ci va come le altre */
		dwdia_svuota(1000);
	} else {
		DW_LOGW("otaprova: diario: sintassi: otaprova diario on | off | stato | segna TESTO | togli");
	}
}
