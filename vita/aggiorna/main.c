/* SPDX-License-Identifier: AGPL-3.0-or-later
 * Dreamware Aggiornamento (DRMW00002) — la seconda app della strada B (research_notes/Aggiornamenti
 * OTA, "Esiti della tappa 0" e piano_tappa4.md): un'app non scrive nella propria cartella mentre gira, quindi
 * Dreamware lo installa e lo rimette indietro questa app (installa.c), con Dreamware chiuso. In più il menu di
 * emergenza (menu.c) e, solo nella build di sviluppo, le prove (prove.c).
 *
 * Chi la apre, nell'ordine in cui le richieste valgono:
 *  1. dwboot, per il ritorno indietro (DW_OTA_RIPRISTINA, al massimo una volta per accensione, solo se fresca);
 *  2. il client, con richiesta.txt (modo installa, ripristina o menu, di meno di 10 minuti fa) e il segno
 *     aggiornamento.in_corso, che dice a dwboot di non riaprire Dreamware;
 *  3. l'utente dalla bolla, senza nessuna richiesta valida: menu di emergenza.
 * Le prime due si leggono e si tolgono tutte e due all'avvio. Nella build di sviluppo, senza nessuna delle due, si guarda
 * se c'è la richiesta di una prova ("otaprova seconda ..."): allora fa tutto prove.c, fino alla fine dell'app.
 * Nessun tasto cambia la scelta: un tasto già premuto quando l'app si apre il sistema non lo fa vedere (dwi_attesa_l).
 * Chi vuole fermare una ripresa automatica preme L in Dreamware, che gli mostra la finestra; il menu è nella bolla.
 *
 * Un lavoro vero (1 e 2) gira con i blocchi di base (tasto PS, menu rapido, menu di spegnimento), i tick contro
 * lo standby automatico (sveglia.c) e il guardiano a DW_OI_GUARDIANO_S secondi; poi riavvio della PSVITA
 * (installato), Dreamware riaperto (tornato indietro, o niente toccato) oppure menu di emergenza con un avviso
 * (scheda piena, serve l'utente). Nel menu niente blocchi (il tasto PS resta libero), niente tick e guardiano a 30
 * minuti; Continua e Ripristina fanno un lavoro vero se al tetto mancano almeno DW_OI_MARGINE_MENU_S secondi. Senza
 * schermata o senza guardiano: "Nessuna richiesta" (o il motivo) e Dreamware riaperto dopo 10 s (X: subito).
 *
 * Guardiano: tempo massimo di vita, perché un'app bloccata terrebbe chiuso Dreamware. Alla scadenza toglie blocchi
 * e segno ed esce, e dwboot riapre Dreamware; mai a metà di un file (ag_zona, al massimo 60 s in più). In più un
 * tetto assoluto di DW_OI_TETTO_S secondi dall'avvio, mai allungato, sull'orologio che conta anche dwboot
 * (sys_us): oltre i ~40 minuti dwboot aprirebbe Dreamware sopra un'installazione. Se il guardiano non parte,
 * niente lavori.
 *
 * Solo nella build di sviluppo (DW_AGG_SVILUPPO): prove.c con la cartella di prova, la rete e il registro dal PC sulla
 * porta 9960 (con i comandi "menu ...", "batt ..." e "shot" e la riapertura del registro al risveglio dallo standby).
 * Nella build pubblica la rete non si accende. Il percorso vero è lo stesso nelle due build e non tocca mai la cartella
 * di prova.
 *
 * File: l'installazione con la guardia di ota_percorsi.h (ota_installa_vita.c); tutto il resto con quella di
 * ag_percorsi.h (gli aiuti ag_* qui sotto): i due segni da togliere e i versione.txt delle due app da leggere (la
 * propria versione non è compilata nei byte, specifica OTA tappa 2, 7a). In ux0:data/dreamware legge solo dwboot.log,
 * mai i segreti, e non scrive niente (neanche boot_fail). Quello che resta di un lavoro è in
 * ux0:data/dreamware-ota/ota.log (dwi_log).
 */
#include "aggiorna.h"
#include "ag_percorsi.h"
#include "installa.h"
#include "lingua.h"
#include "menu.h"
#include "schermo.h"
#include "sveglia.h"

#include "dwboot_ota.h"

#include "devlink.h"
#include "dw/common.h"
#include "dw/log.h"
#include "dw/ota_manifesto.h" /* dw_ota_versione_analizza: la propria versione da versione.txt */

#if DW_AGG_SVILUPPO
#include "prove.h"

#include "dw/net.h"
#include "dw/probe.h"

#include <psp2/net/netctl.h>
#endif

#include <psp2/appmgr.h>
#include <psp2/ctrl.h>
#include <psp2/io/fcntl.h>
#include <psp2/io/stat.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/kernel/threadmgr.h>
#include <psp2/power.h>
#include <psp2/rtc.h>
#include <psp2/shellutil.h>

#include <stdarg.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define AG_TITOLO AGM_NOME
#define BLOCCHI_BASE                                                                                        \
	((SceShellUtilLockType)(SCE_SHELL_UTIL_LOCK_TYPE_PS_BTN_2 | SCE_SHELL_UTIL_LOCK_TYPE_QUICK_MENU |    \
	                        SCE_SHELL_UTIL_LOCK_TYPE_POWEROFF_MENU))
#define GUARDIANO_BASE_S 120u   /* tempo attivo massimo fuori da un lavoro e dal menu */
#define GUARDIANO_MENU_S 1800u  /* nel menu di emergenza: 30 minuti, sotto i ~40 di dwboot */
#define GUARDIANO_ZONA_S 60u    /* in più, al massimo, se il tempo scade con un file a metà */
/* orologio avanti di almeno 1 s più del processo: c'è stato uno standby. In uso normale i due vanno pari
 * (qualche ms); prova sulla Slim del 2026-12-11: con 3 s uno standby con risveglio subito non si vedeva e la
 * conferma "Spegnere la PSVITA?" restava aperta (con standby di ~10 s vista due volte su due) */
#define RISVEGLIO_US 1000000ULL

_Static_assert(GUARDIANO_MENU_S < DW_OI_TETTO_S && DW_OI_TETTO_S + GUARDIANO_ZONA_S < DW_OTA_ATTESA_MAX_SCANS,
               "il guardiano deve chiudere l'app prima che dwboot smetta di aspettarla");

/* M_LAVORO: installazione o ritorno indietro veri; M_MENU: menu chiesto dal client */
typedef enum { M_NESSUNO, M_LAVORO, M_MENU } modo_t;

ag_stato AG = {"nessuno", "nessuna", false};
ags g_schermo;
static modo_t g_modo = M_NESSUNO;
static dw_oi_da g_da = DW_OI_R_NESSUNA;             /* M_LAVORO: chi lo chiede */
static dw_oi_causa g_causa = DW_OI_CAUSA_NESSUNA;   /* e perché */
static int g_avviso = -1;                           /* AGM_T_*: finestra all'apertura del menu */
static uint32_t g_serie;                            /* del proprio versione.txt, 0 = sconosciuta */
static unsigned g_risvegli;          /* risvegli dallo standby visti da ag_servizio */

/* ------------------------------------------------------------ orologi e formati */

uint64_t sys_us(void)
{
	return (uint64_t)sceKernelGetSystemTimeWide();
}

uint64_t rtc_us(void)
{
	SceRtcTick t;
	memset(&t, 0, sizeof(t));
	sceRtcGetCurrentTick(&t);
	return (uint64_t)t.tick;
}

uint64_t proc_us(void)
{
	return (uint64_t)sceKernelGetProcessTimeWide();
}

#define FMT_N 12
#define FMT_W 32
static char g_fmt[FMT_N][FMT_W];
static unsigned g_fmt_i;

const char *ms1(uint64_t us) /* solo dal thread principale */
{
	char *b = g_fmt[g_fmt_i++ % FMT_N];
	uint64_t t = (us + 50) / 100;
	snprintf(b, FMT_W, "%llu,%u", (unsigned long long)(t / 10), (unsigned)(t % 10));
	return b;
}

void stampabile(char *out, size_t cap, const char *in, size_t max)
{
	size_t n = 0;
	for (; in && in[n] && n < max && n + 1 < cap; n++) {
		unsigned char c = (unsigned char)in[n];
		out[n] = c >= 0x20 && c < 0x7f ? (char)c : '?';
	}
	out[n] = '\0';
}

/* prima riga stampabile di un testo */
static void prima_riga(char *out, size_t cap, const char *in)
{
	size_t n = strcspn(in, "\r\n");
	stampabile(out, cap, in, n);
}

/* ------------------------------------------------------------ file con la guardia */

/* Lettura (cancella = false) o cancellazione di p: l'elenco chiuso di ag_percorsi.h e, solo nella build di sviluppo,
 * i percorsi delle prove. */
static bool percorso_ok(const char *p, bool cancella)
{
	if (cancella ? ag_rimozione_ok(p) : ag_lettura_ok(p))
		return true;
#if DW_AGG_SVILUPPO
	if (agg_percorso_ok(p, cancella))
		return true;
#endif
	DW_LOGE("aggiorna: percorso rifiutato: %s", p ? p : "(nessuno)");
	return false;
}

int ag_remove(const char *p)
{
	return percorso_ok(p, true) ? sceIoRemove(p) : AG_RIFIUTATO;
}

int ag_stat(const char *p, SceIoStat *st)
{
	return st && percorso_ok(p, false) ? sceIoGetstat(p, st) : AG_RIFIUTATO;
}

int ag_read_small(const char *p, char *out, size_t cap)
{
	out[0] = '\0';
	if (!percorso_ok(p, false))
		return AG_RIFIUTATO;
	SceUID fd = sceIoOpen(p, SCE_O_RDONLY, 0);
	if (fd < 0)
		return fd;
	int n = sceIoRead(fd, out, (SceSize)(cap - 1));
	sceIoClose(fd);
	out[n > 0 ? n : 0] = '\0';
	return n;
}

/* ------------------------------------------------------------ versione */

/* Versione di questa app dal suo versione.txt (ux0:app/DRMW00002/versione.txt), letta all'avvio: non è
 * compilata nei byte della eboot.bin, così un aggiornamento che non cambia questa app non la sostituisce
 * (specifica OTA tappa 2, 7a). "" se il file manca o non è valido. */
static char g_versione[sizeof(((dw_ota_versione_txt *)0)->versione)];
static const char *g_build = "sconosciuta";

static void versione_leggi(void)
{
	char b[1024], mot[128];
	dw_ota_versione_txt v;
	int n = ag_read_small(AG_VERSIONE_PROPRIA, b, sizeof(b));
	if (n > 0 && dw_ota_versione_analizza(b, (size_t)n, &v, mot, sizeof(mot))) {
		dw_strlcpy(g_versione, v.versione, sizeof(g_versione));
		g_serie = v.serie;
		g_build = v.build == 1 ? "sviluppo" : v.build == 0 ? "pubblica" : "non scritta";
		/* anche formato e build: dal registro si sa quale DRMW00002 è installata */
		DW_LOGI("Dreamware Aggiornamento %s (serie %u, formato_dati %u, build %s)", g_versione, (unsigned)v.serie,
		        (unsigned)v.formato_dati, g_build);
		return;
	}
	if (n < 0)
		DW_LOGW("Dreamware Aggiornamento, versione sconosciuta: %s non letto (0x%08x)", AG_VERSIONE_PROPRIA, (unsigned)n);
	else
		DW_LOGW("Dreamware Aggiornamento, versione sconosciuta: %s non valido (%s)", AG_VERSIONE_PROPRIA,
		        n == 0 ? "vuoto" : mot);
}

const char *ag_versione(void)
{
	return g_versione;
}

/* ------------------------------------------------------------ rete e comandi del PC (SOLO SVILUPPO) */

#if DW_AGG_SVILUPPO
static bool g_net_ok, g_dwl_started;
static char g_stato[128] = "avvio"; /* la riga più lunga del menu di emergenza è di 104 caratteri */
static bool g_menu_on;               /* menu di emergenza aperto: valgono i comandi "menu ..." e "batt ..." */
static int g_menu_cmd = AGC_NESSUNO; /* comando del PC per il menu, in attesa */
/* "batt ..." dal PC: batteria finta del menu di emergenza, per le catture */
static struct {
	bool finta, carica;
	int pct;
} g_batt;

void ag_stato_testo(const char *fmt, ...)
{
	va_list ap;
	va_start(ap, fmt);
	vsnprintf(g_stato, sizeof(g_stato), fmt, ap);
	va_end(ap);
}

void ag_menu_attivo(bool on)
{
	g_menu_on = on;
	g_menu_cmd = AGC_NESSUNO;
	g_batt.finta = false;
}

int ag_comando_menu(void)
{
	int c = g_menu_cmd;
	g_menu_cmd = AGC_NESSUNO;
	return c;
}

/* "menu su|giu|ok|indietro" dal PC: il menu lo prende al suo giro */
static void comando_menu(const char *a)
{
	int c = strcmp(a, "su") == 0                               ? AGC_SU
	        : strcmp(a, "giu") == 0 || strcmp(a, "giù") == 0 ? AGC_GIU
	        : strcmp(a, "ok") == 0                             ? AGC_OK
	        : strcmp(a, "indietro") == 0                       ? AGC_INDIETRO
	                                                           : AGC_NESSUNO;
	if (c == AGC_NESSUNO) {
		char shown[40];
		stampabile(shown, sizeof(shown), a, sizeof(shown) - 1);
		DW_LOGW("aggiorna: comando del menu sconosciuto: %s (su, giu, ok, indietro)", shown);
	} else if (!g_menu_on) {
		DW_LOGW("aggiorna: menu di emergenza non aperto: comando ignorato");
	} else {
		g_menu_cmd = c;
	}
}

/* "batt ..." dal PC: batteria finta del menu di emergenza per le catture (come "batt N [c]" del client): "batt 15",
 * "batt 5", "batt carica 40" (o "batt 40 c"), "batt" da solo o "batt vera" = di nuovo quella vera. Solo col menu
 * aperto; il menu la rilegge subito. */
static void comando_batt(const char *a)
{
	int pct = 0;
	bool carica = false;
	int r = agm_batt_comando(a, &pct, &carica);
	if (r < 0) {
		char shown[40];
		stampabile(shown, sizeof(shown), a, sizeof(shown) - 1);
		DW_LOGW("aggiorna: batt: argomenti sconosciuti:%s (batt, batt N, batt carica N; N da 0 a 100)", shown);
	} else if (!g_menu_on) {
		DW_LOGW("aggiorna: menu di emergenza non aperto: comando ignorato");
	} else {
		g_batt.finta = r == 1;
		g_batt.pct = pct;
		g_batt.carica = carica;
		if (g_batt.finta)
			DW_LOGI("aggiorna: batt: batteria finta %d%%%s", pct, carica ? " in carica" : "");
		else
			DW_LOGI("aggiorna: batt: di nuovo la batteria vera");
	}
}

bool ag_batt_finta(int *pct, bool *carica)
{
	if (!g_batt.finta)
		return false;
	*pct = g_batt.pct;
	*carica = g_batt.carica;
	return true;
}

int ag_rete_avvia(void)
{
	dw_err e = dw_net_init();
	g_net_ok = e == DW_OK;
	if (!g_net_ok)
		DW_LOGW("aggiorna: rete non avviata (0x%08x): niente registro dal PC", (unsigned)e);
	return (int)e;
}

/* Registro dal PC appena c'è il Wi-Fi (non si aspetta), e i comandi; true = "fine" o "stop". */
static bool servizio_pc(void)
{
	static uint64_t next_net;
	uint64_t now = sys_us();
	if (now >= next_net) {
		next_net = now + 500000;
		int st = -1;
		if (g_net_ok && !g_dwl_started && sceNetCtlInetGetState(&st) >= 0 && st == SCE_NETCTL_STATE_CONNECTED) {
			dwl_start(false);
			g_dwl_started = true;
			DW_LOGI("aggiorna: registro dal PC attivo (porta %d)", DW_PROBE_PORT);
		}
	}
	bool chiudi = false;
	char cmd[128];
	if (dwl_take_command(cmd, sizeof(cmd))) {
		if (strcmp(cmd, "stato") == 0) {
			DW_LOGI("aggiorna: stato: modo %s, %s", AG.modo, g_stato);
		} else if (strcmp(cmd, "fine") == 0) {
			DW_LOGI("aggiorna: fine chiesta dal PC: chiudo l'attesa in corso");
			chiudi = true;
		} else if (strncmp(cmd, "menu ", 5) == 0) {
			comando_menu(cmd + 5);
		} else if (strcmp(cmd, "batt") == 0 || strncmp(cmd, "batt ", 5) == 0) {
			comando_batt(cmd + 4);
		} else if (strcmp(cmd, "shot") == 0 || strncmp(cmd, "shot ", 5) == 0) {
			agg_schermata(cmd[4] == ' ');
		} else {
			char shown[64];
			stampabile(shown, sizeof(shown), cmd, sizeof(shown) - 1);
			DW_LOGW("aggiorna: comando sconosciuto: %s", shown);
		}
		DW_LOGI(DW_PROBE_DONE "%s", cmd);
	}
	if (dwl_stop_requested()) {
		dwl_clear_stop();
		DW_LOGI("aggiorna: stop dal PC: chiudo l'attesa in corso");
		chiudi = true;
	}
	return chiudi;
}
#endif

void ag_registro_chiudi(void)
{
#if DW_AGG_SVILUPPO
	dwl_stop(); /* 200 ms per mandare le ultime righe */
#else
	sceKernelDelayThread(200 * 1000); /* gli stessi 200 ms: i tempi della fine restano quelli provati */
#endif
}

/* ------------------------------------------------------------ attese */

/* Risveglio dallo standby: nello standby vero l'orologio (rtc_us) va avanti e il tempo del processo
 * (proc_us) no; sys_us si ferma anche lui, quindi qui non serve. Nella build di sviluppo si riapre il registro dal PC:
 * dopo uno standby la porta 9960 accettava il collegamento senza mandare niente (docs/OSSERVAZIONI.md, "dwboot 14
 * sulla Slim": nello standby il thread del server è fermo e non vede il Wi-Fi caduto). */
static void controlla_risveglio(void)
{
	static uint64_t rtc0, proc0;
	uint64_t rtc = rtc_us(), pr = proc_us();
	if (rtc0 && rtc >= rtc0 && pr >= proc0 && rtc - rtc0 >= pr - proc0 + RISVEGLIO_US) {
		g_risvegli++;
#if DW_AGG_SVILUPPO
		if (g_dwl_started) {
			DW_LOGI("aggiorna: risveglio dallo standby: riapro il registro dal PC");
			dwl_reopen();
		} else {
			DW_LOGI("aggiorna: risveglio dallo standby (registro dal PC non ancora partito)");
		}
#else
		DW_LOGI("aggiorna: risveglio dallo standby");
#endif
	}
	rtc0 = rtc;
	proc0 = pr;
}

unsigned ag_risvegli(void)
{
	return g_risvegli;
}

bool ag_servizio(void)
{
	/* a ogni giro: al risveglio la conferma del ritorno indietro si deve chiudere prima di un altro tasto */
	controlla_risveglio();
#if DW_AGG_SVILUPPO
	return servizio_pc();
#else
	return false;
#endif
}

void ag_attesa_conto(const char *const *prima, int n_prima, int secondi, const char *conto_fmt, bool x_chiude)
{
	char conto[96];
	const char *righe[6];
	int n = 0;
	for (int i = 0; i < n_prima && n < 4; i++)
		righe[n++] = prima[i];
	righe[n++] = conto;
	SceCtrlData pad;
	memset(&pad, 0, sizeof(pad));
	sceCtrlPeekBufferPositive(0, &pad, 1);
	uint32_t prev = pad.buttons; /* X già tenuto all'inizio non conta */
	uint64_t t0 = proc_us(), tot = (uint64_t)secondi * 1000000ULL;
	int shown = -1;
	for (;;) {
		uint64_t el = proc_us() - t0;
		if (el >= tot)
			break;
		int left = (int)((tot - el + 999999) / 1000000);
		if (left != shown) {
			shown = left;
			snprintf(conto, sizeof(conto), conto_fmt, left);
			ag_stato_testo("fine: %s", conto);
			ags_disegna_ora(&g_schermo, AG_TITOLO, righe, n);
		}
		if (ag_servizio())
			break;
		memset(&pad, 0, sizeof(pad));
		if (x_chiude && sceCtrlPeekBufferPositive(0, &pad, 1) >= 0) {
			if ((pad.buttons & SCE_CTRL_CROSS) && !(prev & SCE_CTRL_CROSS)) {
				DW_LOGI("aggiorna: X premuto: niente attesa");
				break;
			}
			prev = pad.buttons;
		}
		sceKernelDelayThread(50000);
	}
}

/* ------------------------------------------------------------ guardiano */

/* Tempo attivo (in standby i thread non girano), contato in secondi dall'avvio; il limite si sposta in avanti a
 * ogni lavoro e a ogni apertura del menu. Il tetto invece è fisso. */
static volatile unsigned g_attivi_s, g_scade_s = GUARDIANO_BASE_S;
static uint64_t g_inizio_us;               /* avvio, sull'orologio di dwboot (sys_us) */
static atomic_bool g_zona, g_esce;
#if DW_AGG_SVILUPPO
static volatile bool g_tetto_vale = true;  /* no solo nella prova "attendi" (fino a 1900 + 120 s di suo) */
static volatile bool g_ferma;              /* interruzione "attendi" o "standby" in corso */
#endif

/* da adesso ancora al massimo s secondi di tempo attivo */
static void guardiano_imposta(unsigned s)
{
	g_scade_s = g_attivi_s + s;
}

static unsigned tetto_manca_s(void)
{
	uint64_t s = (sys_us() - g_inizio_us) / 1000000;
	return s >= DW_OI_TETTO_S ? 0 : DW_OI_TETTO_S - (unsigned)s;
}

void ag_zona(bool critica)
{
	atomic_store(&g_zona, critica);
	if (critica && atomic_load(&g_esce)) { /* il guardiano sta già chiudendo l'app: nessun file nuovo */
		atomic_store(&g_zona, false);
		for (;;)
			sceKernelDelayThread(1000000);
	}
}

#if DW_AGG_SVILUPPO
void ag_guardiano_ferma(bool ferma)
{
	g_ferma = ferma;
}

void ag_guardiano_lungo(unsigned s)
{
	g_tetto_vale = false;
	g_scade_s = s;
}
#endif

/* Riga in ota.log dal thread del guardiano: scritta da sé, perché dwi_log è del thread principale (che qui può
 * essere fermo dentro un'operazione). */
static void guardiano_riga(const char *testo)
{
	char r[200];
	uint64_t up = sys_us();
	int n = snprintf(r, sizeof(r), "[%u,%u s] aggiorna guardiano: %s\n", (unsigned)(up / 1000000),
	                 (unsigned)(up / 100000 % 10), testo);
	if (n <= 0 || (size_t)n >= sizeof(r) || !dw_oi_scrittura_ok(DW_OI_AGGIORNA, DW_OI_LOG))
		return;
	SceUID fd = sceIoOpen(DW_OI_LOG, SCE_O_WRONLY | SCE_O_CREAT | SCE_O_APPEND, 0666);
	if (fd < 0)
		return;
	sceIoWrite(fd, r, (SceSize)n);
	sceIoSyncByFd(fd, 0);
	sceIoClose(fd);
}

/* Alla scadenza toglie i blocchi e il segno ed esce: dwboot riapre Dreamware, che riprende il lavoro a metà. Con un
 * file a metà (ag_zona) aspetta che finisca, al massimo GUARDIANO_ZONA_S secondi; il thread principale intanto vede
 * g_esce e non ne comincia un altro. */
static int guardiano(SceSize args, void *argp)
{
	(void)args;
	(void)argp;
	unsigned in_piu = 0;
	for (;;) {
		sceKernelDelayThread(1000000);
		g_attivi_s++;
		bool tetto = tetto_manca_s() == 0;
#if DW_AGG_SVILUPPO
		if (g_ferma)
			g_scade_s++;
		tetto = tetto && g_tetto_vale;
#endif
		if (g_attivi_s < g_scade_s && !tetto) {
			/* anche dopo un lavoro finito proprio alla scadenza, con il tempo del menu già partito */
			atomic_store(&g_esce, false);
			in_piu = 0;
			continue;
		}
		atomic_store(&g_esce, true);
		if (atomic_load(&g_zona) && in_piu < GUARDIANO_ZONA_S) {
			in_piu++;
			continue;
		}
		char t[120];
		snprintf(t, sizeof(t), "tempo massimo superato (%u s di tempo attivo%s%s): esco", g_attivi_s,
		         tetto ? ", tetto" : "", in_piu ? ", aspettato un file a metà" : "");
		if (AG.blocchi_base)
			sceShellUtilUnlock(BLOCCHI_BASE);
		guardiano_riga(t);
		DW_LOGW("aggiorna: guardiano: %s", t);
#if DW_AGG_SVILUPPO
		agg_prova_guardiano(t); /* nell'esito, se è in corso una prova */
#endif
		ag_remove(DW_OTA_IN_CORSO);
		sceKernelExitProcess(0);
	}
	return 0;
}

/* ------------------------------------------------------------ richieste */

/* richiesta.txt del client (dwi_richiesta_prendi la legge e la toglie). gia: c'era quella di dwboot. */
static void richiesta_client(bool gia)
{
	dw_oi_richiesta r;
	static const char *const ESITI[] = {"assente", "buona", "vecchia", "illeggibile", "non tolta"};
	dwi_richiesta_esito e = dwi_richiesta_prendi(&r);
	if (e == DWI_RICHIESTA_NESSUNA)
		return;
	if (e != DWI_RICHIESTA_BUONA) {
		dwi_log("richiesta.txt %s: ignorata", ESITI[e]);
		if (e == DWI_RICHIESTA_NON_TOLTA && !gia) { /* la scheda non si scrive (R1): decide l'utente */
			g_modo = M_MENU;
			g_avviso = AGM_T_PIENA;
			AG.fonte = "client";
			AG.modo = "menu";
		}
		return;
	}
	dwi_log("richiesta.txt: modo %s%s%s, id %02x%02x%02x%02x%s", dw_oi_modo_nome(r.modo),
	        r.causa != DW_OI_CAUSA_NESSUNA ? ", causa " : "", dw_oi_causa_nome(r.causa), r.id[0], r.id[1], r.id[2],
	        r.id[3], gia ? ": ignorata, c'era quella di dwboot" : "");
	if (gia)
		return;
	AG.fonte = "client";
	AG.modo = dw_oi_modo_nome(r.modo);
	g_causa = r.causa;
	g_modo = r.modo == DW_OI_MODO_MENU ? M_MENU : M_LAVORO;
	g_da = r.modo == DW_OI_MODO_INSTALLA ? DW_OI_R_INSTALLA : r.modo == DW_OI_MODO_RIPRISTINA ? DW_OI_R_RIPRISTINA : DW_OI_R_MENU;
}

/* Lettura delle richieste (dwboot, poi il client; si tolgono tutte e due, vale la prima buona): riempie AG, g_modo,
 * g_da, g_causa e g_avviso. */
static void leggi_richieste(uint64_t t1)
{
	SceIoStat st;
	bool dwb = false;
	/* a) richiesta di dwboot (ripristino): vale solo se fresca (s= in secondi dall'accensione, meno di
	 * 5 minuti fa); una rimasta da prima (DRMW00002 aperta ma mai arrivata qui) si toglie e basta */
	memset(&st, 0, sizeof(st));
	if (ag_stat(DW_OTA_RIPRISTINA, &st) >= 0) {
		char b[128];
		ag_read_small(DW_OTA_RIPRISTINA, b, sizeof(b));
		char riga[48];
		prima_riga(riga, sizeof(riga), b);
		int rr = ag_remove(DW_OTA_RIPRISTINA);
		uint64_t s = 0, ora = t1 / 1000000ULL;
		bool hs = ag_ripristina_secondi(b, &s);
		if (dw_ota_ripristina_fresca(hs, s, ora)) {
			dwb = true;
			AG.fonte = "dwboot";
			AG.modo = "ripristina";
			g_modo = M_LAVORO;
			g_da = DW_OI_R_DWBOOT;
			g_causa = DW_OI_CAUSA_DWBOOT;
			dwi_log("richiesta di dwboot \"%s\" di %llu s fa: ritorno indietro (tolta 0x%08x)", riga,
			        (unsigned long long)(ora - s), (unsigned)rr);
		} else {
			dwi_log("richiesta di dwboot vecchia: ignorata (s=%s%llu, adesso %llu s; tolta 0x%08x)", hs ? "" : "assente ",
			        (unsigned long long)s, (unsigned long long)ora, (unsigned)rr);
		}
	}
	/* b) richiesta del client */
	richiesta_client(dwb);
}

/* ------------------------------------------------------------ blocchi di base */

void ag_blocchi_prendi(int *ri, int *rl)
{
	*ri = sceShellUtilInitEvents(0);
	*rl = sceShellUtilLock(BLOCCHI_BASE);
	AG.blocchi_base = *rl >= 0;
}

int ag_blocchi_togli(void)
{
	int r = sceShellUtilUnlock(BLOCCHI_BASE);
	AG.blocchi_base = false;
	return r;
}

/* blocchi di base (tasto PS, menu rapido, menu di spegnimento), con la riga del registro */
static void blocchi_base_prendi(void)
{
	int ri = 0, rl = 0;
	ag_blocchi_prendi(&ri, &rl);
	dwi_log("tasti di sistema %s: 0x%08x, 0x%08x", AG.blocchi_base ? "bloccati" : "NON bloccati", (unsigned)ri, (unsigned)rl);
}

/* blocchi di base tolti, se presi (prima del menu, di un riavvio e di riaprire Dreamware) */
static void blocchi_base_togli(void)
{
	if (!AG.blocchi_base)
		return;
	int r = ag_blocchi_togli();
	dwi_log("tasti di sistema sbloccati: 0x%08x", (unsigned)r);
}

/* ------------------------------------------------------------ fine */

/* Via aggiornamento.in_corso: da qui dwboot conta solo DRMW00002 in elenco. Che non ci sia è normale (menu dalla bolla,
 * o già tolto prima del messaggio finale). */
static void segno_togli(void)
{
	int r = ag_remove(DW_OTA_IN_CORSO);
	DW_LOGI("aggiorna: segno aggiornamento.in_corso tolto: 0x%08x", (unsigned)r);
	if (r < 0 && r != AG_ASSENTE)
		dwi_log("aggiornamento.in_corso NON tolto (0x%08x)", (unsigned)r);
}

/* Riapertura di Dreamware, l'ultima cosa di ogni fine: lancio con DW_LANCIO_FLAG (se rifiutato, l'altro flag), la
 * riga in ota.log e uscita subito, perché chi lancia viene congelato appena il lancio è accettato. */
static void riapri_dreamware(void) __attribute__((noreturn));
static void riapri_dreamware(void)
{
	int r1 = sceAppMgrLaunchAppByUri(DW_LANCIO_FLAG, DW_DREAMWARE_URI);
	if (r1 < 0) {
		sceKernelDelayThread(10000);
		int r2 = sceAppMgrLaunchAppByUri(DW_LANCIO_FLAG_RIPIEGO, DW_DREAMWARE_URI);
		dwi_log("lancio di Dreamware: 0x%08x, poi 0x%08x", (unsigned)r1, (unsigned)r2);
	} else {
		dwi_log("lancio di Dreamware: 0x%08x", (unsigned)r1);
	}
	sceKernelExitProcess(0);
	for (;;)
		sceKernelDelayThread(1000000);
}

/* Uscita dal menu di emergenza con APRI, RIAVVIA o SPEGNI: segno tolto, riga in ota.log, registro chiuso, ma
 * senza conto alla rovescia e senza sblocchi (il menu non prende blocchi); poi riavvio o spegnimento completo
 * (scePowerRequestSuspend sarebbe lo standby), oppure Dreamware riaperto, anche se il riavvio o lo spegnimento non
 * partono entro 10 s. */
static void menu_fine(int esci) __attribute__((noreturn));
static void menu_fine(int esci)
{
	bool spegni = esci == AGM_ESCI_SPEGNI, riavvia = esci == AGM_ESCI_RIAVVIA;
	segno_togli();
	dwi_log("menu di emergenza: %s", riavvia ? "riavvio della PSVITA"
	                                 : spegni ? "spegnimento della PSVITA"
	                                          : "riapro Dreamware");
	dwi_libera();
	ag_registro_chiudi();
	if (riavvia || spegni) {
		int rr = riavvia ? scePowerRequestColdReset() : scePowerRequestStandby();
		for (int i = 0; i < 100; i++)
			sceKernelDelayThread(100000);
		dwi_log("%s non è partito (0x%08x): riapro Dreamware", riavvia ? "il riavvio" : "lo spegnimento", (unsigned)rr);
	}
	riapri_dreamware();
}

/* Un lavoro vero (installa.c) con le sue protezioni: blocchi, tick contro lo standby automatico, guardiano a 300 s.
 * Le protezioni restano fino a lavoro_fine o al menu. */
static agi_dopo lavoro(dw_oi_da da, dw_oi_causa causa, bool a_mano, int *avviso)
{
	if (!AG.blocchi_base)
		blocchi_base_prendi();
	ag_sveglia(true);
	guardiano_imposta(DW_OI_GUARDIANO_S);
	return agi_esegui(da, causa, a_mano, avviso);
}

/* Fine di un lavoro vero: segno tolto, sblocchi, poi riavvio della PSVITA (versione nuova in prova, o plugin rimessi
 * com'erano) o Dreamware riaperto, anche se il riavvio non parte entro 10 s. Il messaggio e i suoi 5 s li ha già fatti
 * agi_esegui. */
static void lavoro_fine(bool riavvio) __attribute__((noreturn));
static void lavoro_fine(bool riavvio)
{
	segno_togli();
	dwi_log("%s", riavvio ? "riavvio della PSVITA" : "riapro Dreamware");
	dwi_libera();
	ag_registro_chiudi();
	blocchi_base_togli();
	if (riavvio) {
		int rr = scePowerRequestColdReset();
		for (int i = 0; i < 100; i++)
			sceKernelDelayThread(100000);
		dwi_log("il riavvio non è partito (0x%08x): riapro Dreamware", (unsigned)rr);
	}
	riapri_dreamware();
}

/* Menu di emergenza fino a una scelta che chiude l'app; Continua e Ripristina fanno un lavoro vero, e se ha bisogno
 * dell'utente si torna qui con il suo avviso. */
static void menu_ciclo(int avviso) __attribute__((noreturn));
static void menu_ciclo(int avviso)
{
	for (;;) {
		ag_stato_testo("menu di emergenza");
		guardiano_imposta(GUARDIANO_MENU_S);
		int esci = agm_menu(avviso);
		avviso = -1;
		if (esci == AGM_ESCI_APRI)
			agi_apri_dreamware();
		if (esci != AGM_ESCI_CONTINUA && esci != AGM_ESCI_RIPRISTINA)
			menu_fine(esci);
		unsigned manca = tetto_manca_s();
		if (manca < DW_OI_MARGINE_MENU_S) {
			/* menu aperto da troppo: il lavoro potrebbe non finire prima che dwboot apra Dreamware */
			dwi_log("menu di emergenza: mancano solo %u s al tetto: niente lavoro, riapro Dreamware", manca);
			/* chiesto il ritorno: con fermo=1 il client non riparte da solo in avanti, mostra la finestra. Continua
			 * invece può ripartire subito: è quello che ha scelto l'utente */
			if (esci == AGM_ESCI_RIPRISTINA)
				agi_apri_dreamware();
			menu_fine(AGM_ESCI_APRI);
		}
		/* Continua segue la direzione del giornale: all'indietro se era già un ritorno */
		agi_dopo d = esci == AGM_ESCI_CONTINUA ? lavoro(DW_OI_R_INSTALLA, DW_OI_CAUSA_NESSUNA, true, &avviso)
		                                       : lavoro(DW_OI_R_RIPRISTINA, DW_OI_CAUSA_MANO, true, &avviso);
		if (d != AGI_MENU)
			lavoro_fine(d == AGI_RIAVVIA);
		blocchi_base_togli();
		ag_sveglia(false);
	}
}

/* Niente lavoro e niente menu (guardiano non avviato, menu senza schermata): la riga data e 10 s, poi Dreamware
 * riaperto. */
static void fine(const char *riga) __attribute__((noreturn));
static void fine(const char *riga)
{
	segno_togli();
	ag_attesa_conto(&riga, 1, 10, agm_testo(ag_lingua(), AGM_T_RIAPRO), true);
	blocchi_base_togli();
	DW_LOGI("aggiorna: fine: riapro Dreamware");
	ag_registro_chiudi();
	riapri_dreamware();
}

/* ------------------------------------------------------------ main */

int main(int argc, char *argv[])
{
	/* 1. avvio */
	uint64_t t1 = sys_us();
	g_inizio_us = t1; /* il tetto del guardiano si conta da qui */
#if DW_AGG_SVILUPPO
	agg_avvio prova = {.argc = argc, .argv = argv, .t1 = t1, .rtc1 = rtc_us()};
#endif
	dwl_init_log();
	versione_leggi(); /* riga "Dreamware Aggiornamento <versione> (serie N)" */
	sceCtrlSetSamplingMode(SCE_CTRL_MODE_DIGITAL);
	dwi_fs(DW_OI_AGGIORNA); /* da qui ota.log e la guardia sanno che è questa app (senza memoria ci pensa agi_esegui) */
	char sono[96];
	snprintf(sono, sizeof(sono), "Dreamware Aggiornamento %s (serie %u, build %s)", g_versione[0] ? g_versione : "?",
	         (unsigned)g_serie, g_build);
	dwi_log_chi_sono(sono); /* esce prima di "avvio" */
	dwi_log("avvio");
#ifdef DW_AGG_PROVA_SERIE
	/* scripts/build-vita.ps1 -ProvaSerie N -ProvaAggiorna: l'eboot.bin diverso delle prove d'installazione */
	dwi_log("build di prova serie %d", DW_AGG_PROVA_SERIE);
#endif
#if DW_AGG_SVILUPPO
	agg_guasto(g_serie); /* "otaprova agg-guasto": di solito un file che non c'è */
#endif

	/* 2. guardiano: 120 s finché non si conosce il modo */
	SceUID gth = sceKernelCreateThread("agg_guardiano", guardiano, 0xBF, 32 * 1024, 0, 0, NULL);
	int rg = gth >= 0 ? sceKernelStartThread(gth, 0, NULL) : gth;
	if (rg < 0)
		DW_LOGE("aggiorna: guardiano non avviato (0x%08x)", (unsigned)rg);

	/* 3. richieste */
	leggi_richieste(t1);
#if DW_AGG_SVILUPPO
	/* "otaprova seconda ...": solo se non c'è una richiesta vera, e allora fa tutto prove.c (non torna) */
	if (g_modo == M_NESSUNO && agg_prova_chiesta()) {
		prova.guardiano = rg;
		agg_prova(&prova);
	}
#endif
	if (rg < 0 && g_modo != M_NESSUNO) {
		/* senza guardiano nessuno limita la vita dell'app: niente blocchi né lavoro, solo la fine (segno
		 * tolto e Dreamware riaperto; il client conta la ripresa) */
		dwi_log("guardiano non avviato (0x%08x): niente lavoro (modo chiesto %s), riapro Dreamware", (unsigned)rg, AG.modo);
		g_modo = M_NESSUNO;
		AG.modo = "nessuno";
	}
	/* Menu di emergenza: chiesto dal client, oppure aperta dalla bolla senza nessuna richiesta valida (le
	 * richieste vecchie di dwboot e del client si ignorano), e con il guardiano partito; serve anche la schermata
	 * (punto 5). */
	bool menu = rg >= 0 && g_modo != M_LAVORO;
	unsigned limite = g_modo == M_LAVORO ? DW_OI_GUARDIANO_S : menu ? GUARDIANO_MENU_S : GUARDIANO_BASE_S;
	g_scade_s = limite; /* dall'avvio; un lavoro e il menu poi ripartono da capo (guardiano_imposta) */
	DW_LOGI("aggiorna: fonte %s, modo %s; guardiano %u s%s", AG.fonte, AG.modo, limite, menu ? "; menu di emergenza" : "");

	/* 4. blocchi di base (niente blocchi senza guardiano né nel menu di emergenza: lì il tasto PS resta libero, non è
	 * un'installazione) */
	if (rg >= 0 && !menu)
		blocchi_base_prendi();

	/* 5. schermata (il menu disegna la sua) */
	const char *nessuna = agm_testo(ag_lingua(), rg < 0 ? AGM_T_NIENTE_TIMER : AGM_T_NESSUNA_RICHIESTA);
	bool schermata = ags_init(&g_schermo) && g_schermo.font;
	if (menu && !schermata) {
		/* menu senza schermata (o senza font): 10 s e Dreamware riaperto, con i blocchi di base */
		dwi_log("schermata non disponibile: niente menu di emergenza, riapro Dreamware");
		menu = false;
		g_modo = M_NESSUNO;
		guardiano_imposta(GUARDIANO_BASE_S);
		blocchi_base_prendi();
	}
	if (!menu && g_modo != M_LAVORO) /* il lavoro disegna la sua, nella lingua di ag_lingua */
		ags_disegna_ora(&g_schermo, AG_TITOLO, &nessuna, 1);

	/* 6. rete (SOLO SVILUPPO; il Wi-Fi non si aspetta: il registro dal PC parte quando c'è) */
#if DW_AGG_SVILUPPO
	ag_rete_avvia();
#endif
	ag_servizio();

	/* 7. modo (nessuno torna) */
	if (g_modo == M_LAVORO) {
		agi_dopo d = lavoro(g_da, g_causa, false, &g_avviso);
		if (d != AGI_MENU || !schermata) /* senza schermata niente menu: resta solo Dreamware */
			lavoro_fine(d == AGI_RIAVVIA);
		blocchi_base_togli();
		ag_sveglia(false);
		menu_ciclo(g_avviso);
	}
	if (menu) /* fino alla scelta (o al guardiano) */
		menu_ciclo(g_avviso);
	fine(nessuna);
	return 0;
}
