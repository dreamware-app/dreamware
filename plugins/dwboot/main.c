/* SPDX-License-Identifier: AGPL-3.0-or-later
 * Dreamware — plugin d'avvio dwboot: apre Dreamware all'accensione.
 *
 * Plugin utente per SceShell (sezione *main di ur0:tai/config.txt, riga
 * "ux0:app/DRMW00001/dwboot.suprx"). Scritto da zero, solo controlli periodici:
 * niente hook, niente rete (research_notes/Modalità appliance). Un solo punto tocca la shell: la
 * schermata di blocco di Sony, che non si apre più (dwboot 16, dwboot_blocco.h).
 *
 * - module_start alza il contatore delle accensioni non finite, toglie la schermata di blocco di Sony (va
 *   fatto prima che la shell la apra), crea un thread e ritorna subito.
 * - Il thread aspetta MIN_WAIT_US dalla partenza della shell. Sul 3.65 la lista
 *   delle app in esecuzione non contiene la LiveArea (prova del 2026-12-07: vuota
 *   per tutto l'avvio), quindi si aspetta un tempo fisso come gli altri plugin
 *   d'avvio (~8-10 s; qui 8).
 * - Apre Dreamware solo se esiste ux0:data/dreamware/autoboot.on (senza: prova a
 *   secco, solo registro), se SELECT non è stato premuto durante l'attesa, se il
 *   contatore boot_fail è sotto 3, se Dreamware è installato e se non c'è un'altra
 *   app aperta. Il contatore sale appena il plugin parte (dw_conta_prima) e torna com'era se non si
 *   apre niente; Dreamware lo azzera dopo 30 s di funzionamento.
 * - Registro di ogni accensione in ux0:data/dreamware/dwboot.log. La prima riga comincia con
 *   "dwboot N: partito" (N = DW_DWBOOT_NUMERO, il client lo legge da lì). La versione di Dreamware non
 *   c'è: resta fuori dai byte del plugin, così un aggiornamento che non cambia dwboot non lo sostituisce
 *   (specifica OTA tappa 2, 7a).
 * - Uscita di sicurezza: L tenuto all'accensione, taiHEN non legge config.txt e
 *   questo plugin non parte.
 * - Aggiornamenti OTA (dwboot 10, 11, 13, 14 e 15, strada B, segni e regola a) in dwboot_ota.h), solo nella
 *   sorveglianza:
 *   a) aggiornamento in corso: Dreamware chiuso non si riapre finché Dreamware Aggiornamento
 *      (DRMW00002) è presente, cioè in elenco o viva fuori dall'elenco (sospesa col tasto PS, in standby,
 *      col messaggio di crash di Sony), qualunque sia l'età del segno; chiusa davvero, Dreamware si riapre
 *      dopo 5-7 controlli (il Dreamware aperto da lei si trova per nome prima). Se lo stato di DRMW00002 è
 *      incerto, o prima che compaia, le regole di dwboot 11: presente se c'era in uno degli ultimi 3
 *      controlli, segno aggiornamento.in_corso con meno di 2 minuti (da solo solo nei primi 10 controlli
 *      senza Dreamware o se DRMW00002 è comparsa); dopo l'apertura del ripristino 15 controlli d'attesa
 *      finché non compare; oltre ~40 minuti senza Dreamware si torna comunque alla sorveglianza di prima;
 *   b) ripristino automatico: con il segno versione.in_prova, al posto di "mi fermo" (dopo 3
 *      riaperture senza un minuto di funzionamento, contando i crash quando si vedono, o con la riapertura
 *      rifiutata per 10 secondi) si apre DRMW00002 con la richiesta ripristina.richiesta (al massimo un
 *      ripristino comparso per accensione), solo con Dreamware chiuso o incerto, mai vivo (dopo un crash:
 *      quando l'utente ha chiuso il messaggio).
 *   Tolleranze contate in controlli riusciti e non in tempo (al risveglio dallo standby la lista
 *   delle app per un attimo è vuota e quei controlli non contano). A prova di guasto: qualunque
 *   errore lascia il comportamento di prima; nessun ciclo e nessuna attesa nuovi; si scrivono
 *   solo dwboot.log e ripristina.richiesta (tolta anche all'accensione: vale solo in quella).
 * - dwboot 13 = correzione dopo la misura di dwboot 12 (docs/OSSERVAZIONI.md, "dwboot 12 di misura"):
 *   un'app che manca dall'elenco delle app non è per forza chiusa.
 *   - Stato di Dreamware e di DRMW00002 fuori dall'elenco (dw_app_stato), solo con i valori misurati: viva
 *     se la ricerca per nome (sceAppMgrGetIdByName) dà 0x0 e un pid; chiusa con 0x80802012 per nome e
 *     l'ultimo pid sparito (0x80802002), mai visto, vuoto o di un'altra app; tutto il resto incerta, cioè
 *     come dwboot 11 (per DRMW00002 nel dubbio viva: mai Dreamware sopra l'aggiornamento). Chiamate solo
 *     con Dreamware fuori dall'elenco e solo se una decisione le usa: durante la partita e dopo l'uscita
 *     alla LiveArea niente lavoro in più.
 *   - Dreamware vivo fuori dall'elenco (standby, Impostazioni, messaggio di crash): niente riapertura, le
 *     assenze non contano; una riga quando esce dall'elenco. Rete di sicurezza: dopo ~5 minuti di
 *     controlli così senza nessun messaggio di crash conta incerto, come dwboot 11 (dw_vivo_fermo).
 *   - Crash: con Dreamware vivo fuori dall'elenco si legge lo stato del core dump
 *     (sceAppMgrGetCoredumpStateForShell, sola lettura, buffer statico azzerato): ritorno 0 con il pid di
 *     Dreamware = messaggio di crash di Sony su. Il crash conta subito per la regola b) (anche se poi
 *     l'utente riapre con "Avvia"); si aspetta che l'utente chiuda il messaggio (il processo sparisce), poi
 *     si riapre (la riapertura non conta) o si apre il ripristino (quando: dwboot 14 e 15, qui sotto).
 *   - Aperture perse: dopo un'apertura accettata di Dreamware (all'accensione o riapertura) o di DRMW00002
 *     per il ripristino, se l'app non compare in 10 controlli (la prima volta 3 dopo un crash, dwboot 14;
 *     Dreamware in elenco o in crash; vivo fuori dall'elenco il conto si ferma) si apre di nuovo, al massimo
 *     3 volte per apertura, senza contarle come riaperture, solo con l'app chiusa davvero e con il messaggio
 *     di crash giù. Un Dreamware visto vivo dopo l'apertura e chiuso prima di comparire in elenco conta come
 *     riapertura fallita.
 *   Mai sceAppMgrFinishCoredumpForShell, sceAppMgrDestroy*, sceAppMgrLaunchAppCancel,
 *   sceAppMgrReceiveShellEvent; il registro di sistema (/CONFIG/COREDUMP) non si tocca. Righe nuove al
 *   massimo VIVO_LINES_MAX e CRASH_LINES_MAX per accensione.
 * - dwboot 14 = rifinitura di dwboot 13 dopo le prove sulla Slim (docs/OSSERVAZIONI.md, "dwboot 13 sulla
 *   Slim"): dopo l'OK al messaggio di crash due aperture su sei si sono perse (~10 s di pagina LiveArea fino
 *   al nuovo tentativo), tutte e due partite 1 controllo dopo il crash visto (OK premuto subito); quelle
 *   partite 2 o più controlli dopo il crash sono arrivate, anche nello stesso secondo dell'OK.
 *   - Dopo OK si apriva (riapertura o ripristino) al primo controllo con Dreamware chiuso davvero, come
 *     dwboot 13, ma non prima del 2º controllo dal crash visto: con OK subito ~1-2 s dopo OK, con OK
 *     tardivo come prima (sostituito in dwboot 15).
 *   - Prima di aprire dopo un crash una lettura del core dump: con il messaggio ancora su per la shell si
 *     aspetta un controllo, al massimo 3 volte (dw_crash_su_aspetta); il ritorno e i controlli dal crash
 *     vanno in fondo alla riga "messaggio di crash chiuso".
 *   - L'apertura che segue un crash si verifica la prima volta dopo DW_RIPROVA_SCANS_DOPO_OK controlli (3)
 *     invece di DW_RIPROVA_SCANS (10); i nuovi tentativi e le altre aperture restano a 10. Le righe "non
 *     comparso N controlli" scrivono la soglia usata.
 *   - Un nuovo tentativo rimandato per il messaggio di Sony si ricontrolla a ogni controllo invece che dopo
 *     un'altra verifica, e parte al secondo controllo con il messaggio giù (dw_rimando).
 *   Nessun import, file o riga di registro nuova.
 * - dwboot 15 = rifinitura di dwboot 14 dopo le prove sulla Slim (docs/OSSERVAZIONI.md, "dwboot 14 sulla
 *   Slim"): la prima apertura dopo OK, fatta nello stesso secondo in cui l'utente preme OK (primo controllo
 *   con il processo sparito), si è persa 4 volte su 5, a qualunque distanza dal crash; il nuovo tentativo 3
 *   controlli dopo è arrivato sempre (5 su 5), e la riapertura di una chiusura normale (3ª assenza) funziona
 *   sempre.
 *   - Dopo OK la prima apertura (riapertura o ripristino) si fa al 3º controllo con Dreamware chiuso davvero,
 *     con le assenze contate dall'OK (dw_assenze), ~2-3 s dopo OK, come una chiusura normale: dw_riapri
 *     guarda solo le assenze, senza più la condizione dei controlli dal crash.
 *   - Restano come in dwboot 14 la lettura del core dump prima di aprire (dw_crash_su_aspetta), la prima
 *     verifica corta (3 controlli) dell'apertura che segue un crash, i nuovi tentativi, il conteggio della
 *     regola b) (il crash conta quando si vede) e i controlli dal crash in fondo alla riga "messaggio di crash
 *     chiuso", per la diagnosi.
 *   - In fondo alla prima riga del registro la versione di Dreamware della build ("(Dreamware 0.2)").
 *   Nessun import, file o riga di registro nuova.
 */
#include <psp2/appmgr.h>
#include <psp2/avconfig.h>
#include <psp2/ctrl.h>
#include <psp2/io/fcntl.h>
#include <psp2/io/stat.h>
#include <psp2/kernel/clib.h>
#include <psp2/kernel/modulemgr.h>
#include <psp2/kernel/threadmgr.h>
#include <psp2/power.h>
#include <psp2/registrymgr.h>
#include <taihen.h>

#include "dwboot_blocco.h"
#include "dwboot_ota.h"

#define TITLEID "DRMW00001"
#define DIR "ux0:data/dreamware"
#define LOG_PATH DIR "/dwboot.log"
#define ON_PATH DIR "/autoboot.on"
#define SKIP_PATH DIR "/autoboot.skip"
#define FAIL_PATH DIR "/boot_fail"
#define SETTINGS_PATH DIR "/settings.open" /* Dreamware ha aperto le Impostazioni di Sony */
#define EBOOT_PATH "ux0:app/" TITLEID "/eboot.bin"
#define LIVEAREA "NPXS10079"
#define MIN_WAIT_US 8000000ULL /* 8 s dalla shell: il minimo provato da altri (a 5 s il sistema si è bloccato) */
#define DARK_MAX_US 25000000ULL /* schermo spento al massimo per 25 s, poi si riaccende comunque */
#define MAX_APPS 16
#define RELAUNCH_MAX DW_RIAPERTURE_MAX /* riaperture di fila senza un minuto di funzionamento, poi basta fino al riavvio */
#define RELAUNCH_WINDOW_US 60000000ULL
#define ROLLBACK_HOLD_SCANS DW_RIPRISTINO_ATTESA_SCANS /* controlli di attesa dopo l'apertura del ripristino (15) */
#define UPD_LINES_MAX 40       /* righe "Dreamware Aggiornamento in elenco" per accensione */
#define VIVO_LINES_MAX 100     /* righe "fuori dall'elenco ma vivo" e della rete di sicurezza per accensione */
#define CRASH_LINES_MAX 20     /* righe di crash di Dreamware per accensione (a parte: gli standby non le consumano) */
#define RIGA_MAX 320           /* una riga del registro, senza l'istante */

static SceUID g_log = -1;
static SceUInt64 g_t0;
static int g_dark; /* schermo spento da noi (la LiveArea non si vede durante l'attesa) */
static int g_vol = -1; /* volume di sistema da rimettere (-1 = non toccato) */

static unsigned ms_since(SceUInt64 t)
{
	return (unsigned)((sceKernelGetSystemTimeWide() - t) / 1000);
}

static void log_line(const char *text)
{
	if (g_log < 0)
		return;
	/* statico: scrive solo il thread di dwboot; così lo stack piccolo non pesa */
	static char line[RIGA_MAX + 24];
	SceUInt64 up = sceKernelGetSystemTimeWide();
	int n = sceClibSnprintf(line, sizeof(line), "[%u,%u s] %s\n", (unsigned)(up / 1000000),
	                        (unsigned)(up / 100000 % 10), text);
	if (n > 0) {
		sceIoWrite(g_log, line, (SceSize)(n < (int)sizeof(line) ? n : (int)sizeof(line) - 1));
		sceIoSyncByFd(g_log, 0);
	}
}

static int exists(const char *path)
{
	SceIoStat st;
	return sceIoGetstat(path, &st) >= 0;
}

static int read_int(const char *path, int *out)
{
	SceUID fd = sceIoOpen(path, SCE_O_RDONLY, 0);
	if (fd < 0)
		return 0;
	char b[12];
	int n = sceIoRead(fd, b, sizeof(b) - 1);
	sceIoClose(fd);
	if (n <= 0)
		return -1; /* c'è ma non si legge: trattato come guasto */
	int v = 0, digits = 0;
	for (int i = 0; i < n && b[i] >= '0' && b[i] <= '9'; i++, digits++)
		v = v * 10 + (b[i] - '0');
	if (!digits)
		return -1;
	*out = v;
	return 1;
}

static void write_int(const char *path, int v)
{
	SceUID fd = sceIoOpen(path, SCE_O_WRONLY | SCE_O_CREAT | SCE_O_TRUNC, 0666);
	if (fd < 0)
		return;
	char b[12];
	int n = sceClibSnprintf(b, sizeof(b), "%d", v);
	if (n > 0)
		sceIoWrite(fd, b, (SceSize)n);
	sceIoSyncByFd(fd, 0); /* deve esserci anche se subito dopo qualcosa va in crash */
	sceIoClose(fd);
}

/* ------------------------------------------------------------ accensioni non finite (dw_conta_prima) */

/* boot_fail letto una volta sola, prima di qualunque altra cosa: poi nel file c'è il valore già alzato */
static struct {
	int letto, valore; /* read_int */
	int alzato;        /* in questa accensione */
} g_fail;

static void fail_alza(void)
{
	g_fail.letto = read_int(FAIL_PATH, &g_fail.valore);
	const int n = dw_conta_prima(exists(ON_PATH), exists(EBOOT_PATH), g_fail.letto, g_fail.valore);
	g_fail.alzato = n > 0;
	if (g_fail.alzato)
		write_int(FAIL_PATH, n);
}

/* non si è aperto niente: questa accensione non conta */
static void fail_rimetti(void)
{
	if (!g_fail.alzato)
		return;
	if (g_fail.letto > 0)
		write_int(FAIL_PATH, g_fail.valore);
	else
		sceIoRemove(FAIL_PATH);
}

static int fail_pieno(void) { return g_fail.letto < 0 || g_fail.valore >= DW_BOOT_FAIL_MAX; }

/* ------------------------------------------------------------ schermata di blocco di Sony (dwboot_blocco.h) */

static struct {
	unsigned nid; /* della shell, 0 = non letto o non conosciuto */
	SceUID modid;
	const uint16_t *punto[2];
	int vuole, prove; /* vuole: come in dw_blocco_da_fare */
	int nostro, errore; /* modifica fatta qui; codice dell'ultimo rifiuto, anche del registro di sistema */
} g_blocco;

/* Dove sono i due punti. Solo lettura. Qualunque dubbio: nid resta 0. */
static void blocco_trova(void)
{
	static const unsigned PUNTO[2] = {DW_BLOCCO_PUNTO_1, DW_BLOCCO_PUNTO_2};
	static tai_module_info_t info; /* statiche: in module_start lo stack è quello di chi carica i plugin */
	static SceKernelModuleInfo m;
	info.size = sizeof(info);
	if (g_blocco.nid || taiGetModuleInfo("SceShell", &info) < 0 || info.module_nid != DW_BLOCCO_NID)
		return;
	m.size = sizeof(m);
	if (sceKernelGetModuleInfo(info.modid, &m) < 0 || !m.segments[0].vaddr || m.segments[0].memsz < DW_BLOCCO_PUNTO_2 + 4)
		return;
	for (int i = 0; i < 2; i++)
		g_blocco.punto[i] = (const uint16_t *)((const char *)m.segments[0].vaddr + PUNTO[i]);
	g_blocco.modid = info.modid;
	g_blocco.nid = info.module_nid;
}

/* i 4 byte dei due punti, a metà parola */
static void blocco_guarda(unsigned adesso[2])
{
	for (int i = 0; i < 2; i++)
		adesso[i] = g_blocco.punto[i] ? (unsigned)g_blocco.punto[i][0] | (unsigned)g_blocco.punto[i][1] << 16 : 0;
}

/* La PSVITA non ha un codice di sblocco? Si guarda solo il primo byte, e il codice si cancella subito: non esce da qui e non va nel
 * registro. Se non si legge: 0, come se ci fosse. */
static int senza_codice(void)
{
	static char codice[64]; /* statico: niente sullo stack della shell */
	codice[0] = '0'; /* se la lettura dice "riuscita" senza scrivere niente, vale come se il codice ci fosse */
	const int r = sceRegMgrGetKeyStr("/CONFIG/SECURITY/SCREEN_LOCK", "passcode", codice, sizeof(codice));
	const int vuoto = codice[0] == '\0';
	for (volatile char *p = codice; p < codice + sizeof(codice); p++)
		*p = '\0';
	if (r < 0)
		g_blocco.errore = r;
	return r >= 0 && vuoto;
}

/* Da module_start, prima che la shell apra la schermata. Prima i contatori, poi tutto il resto: se una di queste chiamate bloccasse
 * l'accensione, dopo poche volte non si farebbe più. */
static void blocco_togli(void)
{
	static const unsigned CODICE = DW_BLOCCO_CODICE;
	if (read_int(DW_BLOCCO_PROVE, &g_blocco.prove) < 0)
		g_blocco.prove = -1;
	const int prove = dw_blocco_prove(g_blocco.prove, g_fail.letto, g_fail.valore, DW_BOOT_FAIL_MAX);
	if (prove != g_blocco.prove)
		write_int(DW_BLOCCO_PROVE, g_blocco.prove = prove); /* boot_fail si azzera da solo: il perché resta qui */
	if (prove < 0 || prove >= DW_BLOCCO_PROVE_MAX)
		return;
	if (!g_fail.alzato) { /* prova a secco: niente conterebbe un blocco, e si ripeterebbe a ogni accensione */
		g_blocco.vuole = -1;
		return;
	}
	g_blocco.vuole = senza_codice();
	if (!g_blocco.vuole)
		return;
	blocco_trova();
	unsigned adesso[2];
	blocco_guarda(adesso);
	if (!dw_blocco_da_fare(g_blocco.vuole, prove, g_blocco.nid, adesso))
		return;
	/* senza il contatore niente protezione, quindi niente modifica. Lo toglie boot_thread dopo 8 secondi */
	int scritto = -1;
	write_int(DW_BLOCCO_PROVE, prove + 1);
	if (read_int(DW_BLOCCO_PROVE, &scritto) <= 0 || scritto != prove + 1) {
		g_blocco.errore = -1;
		return;
	}
	SceUID a = taiInjectData(g_blocco.modid, 0, DW_BLOCCO_PUNTO_1, &CODICE, sizeof(CODICE));
	SceUID b = a < 0 ? a : taiInjectData(g_blocco.modid, 0, DW_BLOCCO_PUNTO_2, &CODICE, sizeof(CODICE));
	if (a >= 0 && b < 0)
		taiInjectRelease(a); /* tutti e due i punti o nessuno */
	g_blocco.nostro = b >= 0;
	if (b < 0)
		g_blocco.errore = (int)b;
}

/* Dopo 8 secondi: una riga nel registro con quello che c'è adesso in memoria. */
static void blocco_dopo(char *msg, SceSize cap)
{
	unsigned adesso[2];
	blocco_guarda(adesso);
	dw_blocco b = dw_blocco_stato(g_blocco.vuole, g_blocco.prove, g_blocco.nid, adesso, g_blocco.nostro);
	if (b != DW_BLOCCO_SOSPESO) /* sospeso: il contatore resta finché l'utente non lo richiede dal menu */
		sceIoRemove(DW_BLOCCO_PROVE);
	sceClibSnprintf(msg, cap, DW_BLOCCO_RIGA "%s", dw_blocco_parola(b));
	log_line(msg);
	if (g_blocco.errore) {
		sceClibSnprintf(msg, cap, "schermata di blocco: errore 0x%08x", (unsigned)g_blocco.errore);
		log_line(msg);
	}
}

/* app in esecuzione: c'è la LiveArea? c'è un'app che non è di sistema? */
static int g_dw_running;  /* ultimo scan: Dreamware fra le app in esecuzione */
static int g_upd_running; /* ultimo scan: Dreamware Aggiornamento (DRMW00002) fra le app in esecuzione */
static int g_altre;       /* ultimo scan: un'app non di sistema con un nome, diversa da Dreamware e DRMW00002 */
static SceUID g_dw_pid = -1;  /* ultimo pid di Dreamware visto in elenco (-1 = mai) */
static SceUID g_upd_pid = -1; /* ultimo pid di DRMW00002 visto in elenco (-1 = mai) */

static int scan_apps(int *livearea, int *others, char *names, SceSize cap)
{
	SceInt32 ids[MAX_APPS];
	*livearea = *others = 0;
	g_dw_running = 0;
	g_upd_running = 0;
	g_altre = 0;
	if (names && cap)
		names[0] = '\0';
	int n = sceAppMgrGetRunningAppIdListForShell(ids, MAX_APPS);
	if (n < 0)
		return n; /* il risultato va nel registro */
	SceSize used = 0;
	for (int i = 0; i < n && i < MAX_APPS; i++) {
		SceUID pid = sceAppMgrGetProcessIdByAppIdForShell(ids[i]);
		char name[32];
		sceClibMemset(name, 0, sizeof(name));
		if (pid < 0 || sceAppMgrGetNameById(pid, name) < 0)
			continue;
		name[sizeof(name) - 1] = '\0';
		int dw = sceClibStrncmp(name, TITLEID, sizeof(TITLEID)) == 0;
		int agg = sceClibStrncmp(name, DW_AGG_TITLEID, sizeof(DW_AGG_TITLEID)) == 0;
		if (dw) {
			g_dw_running = 1;
			g_dw_pid = pid;
		}
		if (agg) {
			g_upd_running = 1;
			g_upd_pid = pid;
		}
		if (sceClibStrncmp(name, LIVEAREA, sizeof(LIVEAREA)) == 0) {
			*livearea = 1;
		} else if (sceClibStrncmp(name, "NPXS", 4) != 0) {
			*others = 1;
			if (!dw && !agg && name[0] != '\0')
				g_altre = 1;
		}
		if (names && used + 12 < cap) {
			int w = sceClibSnprintf(names + used, cap - used, "%s%s", used ? " " : "", name);
			if (w > 0)
				used += (SceSize)w;
		}
	}
	return n;
}

static void display_off(void)
{
	if (!g_dark) {
		scePowerRequestDisplayOff();
		g_dark = 1;
		/* anche in silenzio: niente suoni della LiveArea durante l'attesa */
		int v = -1;
		if (sceAVConfigGetSystemVol(&v) >= 0 && v > 0 && sceAVConfigSetSystemVol(0) >= 0)
			g_vol = v;
		log_line("schermo spento e volume a zero in attesa di Dreamware");
	}
}

static void display_on(void)
{
	if (g_dark) {
		if (g_vol >= 0) {
			sceAVConfigSetSystemVol(g_vol);
			g_vol = -1;
		}
		scePowerRequestDisplayOn();
		g_dark = 0;
		log_line("volume rimesso e schermo riacceso");
	}
}

/* SELECT premuto adesso? (letto ogni 100 ms: un tocco veloce non sfugge) */
static int select_down(void)
{
	SceCtrlData pad;
	sceClibMemset(&pad, 0, sizeof(pad));
	return sceCtrlPeekBufferPositive(0, &pad, 1) > 0 && (pad.buttons & SCE_CTRL_SELECT);
}

/* ------------------------------------------------------------ stato delle app (dwboot 13) */
/* Tutto nel thread di dwboot: niente concorrenza; buffer statici, così lo stack del thread (0x2000) non
 * cresce. */

/* Dreamware o DRMW00002 in questo controllo (dw_app_stato in dwboot_ota.h) e i codici della decisione. */
typedef struct {
	int stato;       /* DW_APP_VIVA, DW_APP_CHIUSA, DW_APP_INCERTA */
	int in_lista;    /* nell'elenco delle app */
	int chiesto;     /* fuori dall'elenco: ricerca per nome e ultimo pid chiesti (0 = solo l'elenco) */
	int r_nome;      /* sceAppMgrGetIdByName: ritorno (0 se non chiesto) */
	SceUID pid_nome; /* e pid (-1 se non trovato) */
	SceUID ultimo;   /* ultimo pid visto in elenco (-1 = mai) */
	int r_ultimo;    /* sceAppMgrGetNameById(ultimo): ritorno (0 se non chiesto) */
	int nome;        /* nome dell'ultimo pid: DW_NOME_ALTRO, DW_NOME_STESSO, DW_NOME_VUOTO */
} app_vista;
static app_vista g_vdw, g_vagg;

/* Stato di un'app (titleid) adesso. In elenco, o con chiedi a 0, nessuna chiamata in più (fuori dall'elenco
 * conta chiusa: solo quando nessuna decisione usa lo stato); altrimenti la ricerca per nome e il nome
 * dell'ultimo pid visto. viva_se_dubbio: vedi dw_app_stato (1 per DRMW00002). */
static void app_guarda(app_vista *v, const char *titleid, int in_lista, SceUID ultimo, int viva_se_dubbio, int chiedi)
{
	v->in_lista = in_lista;
	v->chiesto = 0;
	v->r_nome = 0;
	v->pid_nome = -1;
	v->ultimo = ultimo;
	v->r_ultimo = 0;
	v->nome = DW_NOME_ALTRO;
	if (in_lista || !chiedi) {
		v->stato = in_lista ? DW_APP_VIVA : DW_APP_CHIUSA;
		return;
	}
	v->chiesto = 1;
	v->r_nome = sceAppMgrGetIdByName(&v->pid_nome, titleid);
	if (v->r_nome < 0)
		v->pid_nome = -1;
	if (ultimo >= 0) {
		char nm[32];
		sceClibMemset(nm, 0, sizeof(nm));
		v->r_ultimo = sceAppMgrGetNameById(ultimo, nm);
		nm[sizeof(nm) - 1] = '\0';
		v->nome = nm[0] == '\0'                              ? DW_NOME_VUOTO
		          : sceClibStrncmp(nm, titleid, 10) == 0 ? DW_NOME_STESSO /* 9 caratteri e lo zero */
		                                                 : DW_NOME_ALTRO;
	}
	v->stato = dw_app_stato(0, v->r_nome, (int)v->pid_nome, ultimo >= 0, v->r_ultimo, v->nome, viva_se_dubbio);
}

/* dopo un sceClibSnprintf in b + *u (b di cap byte): avanti, senza mai uscire dal buffer */
static void avanza(SceSize *u, SceSize cap, int w)
{
	if (w > 0)
		*u += (SceSize)w;
	if (*u >= cap)
		*u = cap - 1;
}

/* Codici di una decisione: "in elenco" oppure "[stato incerto, ]per nome 0x..[ pid 0x..], ultimo pid mai
 * visto | 0x.. errore 0x.. | 0x.. stesso titolo | nome vuoto | altro nome". Un buffer solo: una volta per
 * riga. */
static char g_cod[136];
static const char *app_codici(const app_vista *v)
{
	SceSize u = 0, cap = sizeof(g_cod);
	g_cod[0] = '\0';
	if (v->in_lista) {
		sceClibSnprintf(g_cod, cap, "in elenco");
		return g_cod;
	}
	if (!v->chiesto) {
		sceClibSnprintf(g_cod, cap, "fuori dall'elenco, non chiesto");
		return g_cod;
	}
	if (v->stato == DW_APP_INCERTA)
		avanza(&u, cap, sceClibSnprintf(g_cod + u, cap - u, "stato incerto, "));
	if (v->r_nome >= 0)
		avanza(&u, cap,
		       sceClibSnprintf(g_cod + u, cap - u, "per nome 0x%08x pid 0x%08x", (unsigned)v->r_nome,
		                       (unsigned)v->pid_nome));
	else
		avanza(&u, cap, sceClibSnprintf(g_cod + u, cap - u, "per nome 0x%08x", (unsigned)v->r_nome));
	if (v->ultimo < 0)
		avanza(&u, cap, sceClibSnprintf(g_cod + u, cap - u, ", ultimo pid mai visto"));
	else if (v->r_ultimo < 0)
		avanza(&u, cap,
		       sceClibSnprintf(g_cod + u, cap - u, ", ultimo pid 0x%08x errore 0x%08x", (unsigned)v->ultimo,
		                       (unsigned)v->r_ultimo));
	else
		avanza(&u, cap,
		       sceClibSnprintf(g_cod + u, cap - u, ", ultimo pid 0x%08x %s", (unsigned)v->ultimo,
		                       v->nome == DW_NOME_STESSO  ? "stesso titolo"
		                       : v->nome == DW_NOME_VUOTO ? "nome vuoto"
		                                                  : "altro nome"));
	return g_cod;
}

/* Righe di stato di Dreamware, ognuna col suo limite per accensione: "vivo" (una a ogni standby: in modalità
 * appliance un'accensione dura settimane) e "crash" (le più utili per capire un guasto: gli standby non le
 * consumano). */
static unsigned g_righe_vivo, g_righe_crash;
static void riga_limitata(unsigned *n, unsigned max, const char *text, const char *fine)
{
	if (*n >= max)
		return;
	log_line(text);
	if (++*n == max)
		log_line(fine);
}
static void riga_vivo(const char *text)
{
	riga_limitata(&g_righe_vivo, VIVO_LINES_MAX, text,
	              "righe di Dreamware vivo fuori dall'elenco: limite raggiunto, le altre non si scrivono");
}
static void riga_crash(const char *text)
{
	riga_limitata(&g_righe_crash, CRASH_LINES_MAX, text,
	              "righe di crash di Dreamware: limite raggiunto, le altre non si scrivono");
}

/* Stato del core dump: buffer più grande dei 0x428 byte dell'header (misurati sul 3.60), azzerato ogni
 * volta. Sola lettura: mai sceAppMgrFinishCoredumpForShell. */
static union {
	SceAppMgrCoredumpState s;
	char spazio[0x500];
} g_cd;

/* Lettura dello stato del core dump in g_cd; ritorno della chiamata (0x0 solo con un messaggio di crash di
 * Sony su, di qualunque app: misura di dwboot 12). */
static int core_dump_leggi(void)
{
	sceClibMemset(&g_cd, 0, sizeof(g_cd));
	return sceAppMgrGetCoredumpStateForShell(&g_cd.s);
}

/* Dreamware (v, fuori dall'elenco e vivo) è in crash con il messaggio di Sony su? *r: ritorno della lettura. */
static int dreamware_in_crash(const app_vista *v, int *r)
{
	*r = core_dump_leggi();
	return dw_crash_app(*r, (int)g_cd.s.pid, (int)v->pid_nome, (int)v->ultimo);
}

/* ------------------------------------------------------------ aperture */

static char g_riga[RIGA_MAX]; /* righe composte nella sorveglianza */
static char g_why[128];       /* motivo di un'apertura */

/* Apertura di Dreamware; cod: codici della decisione (0 se non servono), in fondo alla riga. */
static int launch_dreamware(const char *why, const char *cod, char *msg, SceSize cap)
{
	int r = sceAppMgrLaunchAppByUri(0x20000, "psgm:play?titleid=" TITLEID);
	if (cod)
		sceClibSnprintf(msg, cap, "%s: apertura di Dreamware 0x%08x (%s)", why, (unsigned)r, cod);
	else
		sceClibSnprintf(msg, cap, "%s: apertura di Dreamware 0x%08x", why, (unsigned)r);
	log_line(msg);
	return r;
}

/* Riga "messaggio di crash chiuso..." prima di aprire dopo un crash (dwboot 14): in fondo il ritorno della
 * lettura del core dump fatta adesso, i controlli dal crash visto e quelli aspettati col messaggio ancora su. */
static void riga_crash_chiuso(const char *testo, int cd_r, unsigned dal_crash, unsigned attese)
{
	if (attese)
		sceClibSnprintf(g_riga, sizeof(g_riga), "%s (core dump 0x%08x, %u controlli dal crash, %u d'attesa col "
		                "messaggio ancora su)", testo, (unsigned)cd_r, dal_crash, attese);
	else
		sceClibSnprintf(g_riga, sizeof(g_riga), "%s (core dump 0x%08x, %u controlli dal crash)", testo,
		                (unsigned)cd_r, dal_crash);
	log_line(g_riga);
}

/* Segno aggiornamento.in_corso (dwboot_ota.h): assente, recente (età in *eta_s), vecchio o
 * illeggibile. Una lettura di 24 byte; qualunque errore = non recente. */
static int segno_in_corso(SceUInt64 now, unsigned *eta_s)
{
	SceUID fd = sceIoOpen(DW_OTA_IN_CORSO, SCE_O_RDONLY, 0);
	if (fd < 0)
		return DW_OTA_SEGNO_ASSENTE;
	char b[24];
	int n = sceIoRead(fd, b, sizeof(b));
	sceIoClose(fd);
	unsigned long long eta = 0;
	int st = dw_ota_segno_stato(b, n, now, g_t0, DW_OTA_IN_CORSO_MAX_US, &eta);
	*eta_s = (unsigned)(eta / 1000000);
	return st;
}

/* Regola b): richiesta di ripristino per DRMW00002 e sua apertura (why: perché, nel registro; cod: codici
 * di Dreamware, in fondo alla riga). 0 = aperta; -1 = non possibile (motivo nel registro, la sorveglianza
 * fa come prima). */
static int start_rollback(const char *why, const char *cod, char *msg, SceSize cap)
{
	if (!exists(DW_AGG_EBOOT)) {
		log_line("ripristino non possibile: Dreamware Aggiornamento non installato");
		return -1;
	}
	SceUID fd = sceIoOpen(DW_OTA_RIPRISTINA, SCE_O_WRONLY | SCE_O_CREAT | SCE_O_TRUNC, 0666);
	if (fd < 0) {
		sceClibSnprintf(msg, cap, "ripristino non possibile: richiesta non scritta (0x%08x)", (unsigned)fd);
		log_line(msg);
		return -1;
	}
	char b[32];
	int n = sceClibSnprintf(b, sizeof(b), "dwboot\ns=%u\n", (unsigned)(sceKernelGetSystemTimeWide() / 1000000));
	int w = n > 0 ? sceIoWrite(fd, b, (SceSize)(n < (int)sizeof(b) ? n : (int)sizeof(b) - 1)) : -1;
	sceIoSyncByFd(fd, 0); /* deve esserci quando DRMW00002 parte */
	sceIoClose(fd);
	if (w < 0) {
		sceIoRemove(DW_OTA_RIPRISTINA);
		sceClibSnprintf(msg, cap, "ripristino non possibile: richiesta non scritta (0x%08x)", (unsigned)w);
		log_line(msg);
		return -1;
	}
	int r = sceAppMgrLaunchAppByUri(DW_LANCIO_FLAG, DW_AGG_URI);
	sceClibSnprintf(msg, cap, "%s: apro Dreamware Aggiornamento per il ripristino 0x%08x (Dreamware: %s)", why,
	                (unsigned)r, cod);
	log_line(msg);
	if (r < 0) {
		sceIoRemove(DW_OTA_RIPRISTINA);
		log_line("ripristino non possibile: apertura rifiutata");
		return -1;
	}
	return 0;
}

/* Regola b) al posto di "mi fermo": solo con il segno versione.in_prova e se in questa accensione DRMW00002 non
 * è già comparsa per un ripristino (done: lo segna la verifica dell'apertura; un'apertura persa e abbandonata si
 * può ritentare, ma solo dopo altre 3 riaperture). 0 = DRMW00002 aperta; -1 = niente ripristino (il chiamante si
 * ferma come prima). */
static int try_rollback(int done, const char *why, const char *cod, char *msg, SceSize cap)
{
	if (!exists(DW_OTA_IN_PROVA))
		return -1;
	if (done) {
		log_line("ripristino già fatto in questa accensione");
		return -1;
	}
	return start_rollback(why, cod, msg, cap);
}

/* Dopo l'apertura all'accensione (modalità appliance): sorveglianza leggera.
 * - Tasto PS premuto mentre Dreamware ha aperto le Impostazioni di Sony
 *   (settings.open): Dreamware torna in primo piano.
 * - Dreamware si chiude (il suo processo non c'è più): si riapre, salvo l'uscita
 *   voluta alla LiveArea (autoboot.skip) e al massimo RELAUNCH_MAX volte in un
 *   minuto (poi basta fino al riavvio: niente cicli). Sospeso o col messaggio di crash
 *   di Sony (vivo fuori dall'elenco): si aspetta; dopo il crash, chiuso il messaggio, si
 *   riapre al 3º controllo con Dreamware chiuso, come una chiusura normale (dw_riapri,
 *   dwboot 15).
 * - Aggiornamenti OTA (dwboot 10, 11, 13, 14 e 15): regole a) e b) del commento in testa.
 * - Aperture perse (dwboot 13): fino a DW_RIPROVA_MAX aperture in più (dw_riprova), verificate dopo
 *   3 controlli la prima volta se l'apertura segue un crash, dopo 10 tutte le altre volte
 *   (dw_riprova_soglia, dwboot 14).
 * Tasti ogni 200 ms, app ogni secondo; niente se "Apri all'accensione" è No. */
static void watch_loop(char *msg, SceSize cap, char *names, SceSize ncap)
{
	int was_running = 0, ps_prev = 0, ps_logged = 0, stopped = 0, absent = 0, in_settings = 0, failures = 0;
	unsigned relaunches = 0;
	/* aggiornamenti OTA: tolleranze contate in controlli riusciti, non in tempo. upd_episode: attesa di
	 * un aggiornamento in corso (dal ripristino aperto o dalla prima attesa fino al ritorno di
	 * Dreamware); busy_logged: riga d'attesa già scritta; nota_logged: riga "come prima" già scritta;
	 * upd_seen_gone: DRMW00002 presente da quando Dreamware non c'è (o dall'apertura del ripristino);
	 * rollback_done: DRMW00002 comparsa per un ripristino in questa accensione */
	int busy_logged = 0, upd_episode = 0, nota_logged = 0, rollback_done = 0, upd_seen_gone = 0;
	unsigned upd_absent = 1000, hold_scans = 0, upd_lines = 0, gone_scans = 0, upd_chiusa = 0;
	/* dwboot 13: upd_prev: stato di DRMW00002 dell'ultima riga (3 = in elenco); upd_ep_vista: DRMW00002
	 * presente durante l'attesa (upd_episode); dw_prima: Dreamware in elenco al controllo riuscito di prima;
	 * crash_ep: crash di Dreamware visto, il processo in crash c'è ancora; crash_pend: crash visto e già
	 * contato per la regola b), riapertura ancora da fare (non si conta); vivo_fermo e fermo_logged: rete di
	 * sicurezza (dw_vivo_fermo); dwboot 14: dal_crash: controlli riusciti dopo quello in cui si è visto il
	 * crash (1000 = nessuno; da dwboot 15 solo per la riga "messaggio di crash chiuso", la decisione no);
	 * crash_su: controlli aspettati prima di aprire perché il messaggio di crash era ancora su
	 * (dw_crash_su_aspetta) */
	int upd_prev = DW_APP_CHIUSA, upd_ep_vista = 0, dw_prima = 0, crash_ep = 0, crash_pend = 0, fermo_logged = 0;
	unsigned vivo_fermo = 0, dal_crash = 1000, crash_su = 0;
	/* apertura da verificare (dw_riprova): 0 nessuna, 1 Dreamware, 2 DRMW00002; si comincia con quella
	 * dell'accensione. att_vivo: Dreamware visto vivo fuori dall'elenco dopo l'apertura (in avvio);
	 * rimando_logged: riga "rimando il nuovo tentativo" già scritta per questa apertura; att_crash: l'apertura
	 * segue un crash (con crash_pend: prima verifica in 3 controlli, dw_riprova_soglia); rimando_su: al
	 * controllo di prima il nuovo tentativo era rimandato col messaggio di Sony su (dw_rimando) */
	int att_chi = 1, att_vivo = 0, rimando_logged = 0, att_crash = 0, rimando_su = 0;
	unsigned att_scans = 0, att_prove = 0;
	SceUInt64 up_since = 0, next_scan = 0;
	log_line("sorveglianza attiva (Impostazioni e riapertura)");
	for (;;) {
		/* nelle Impostazioni il tasto PS si guarda ogni 30 ms (reazione rapida),
		 * altrimenti ogni 200 ms */
		sceKernelDelayThread(in_settings ? 30000 : 200000);
		SceCtrlData pad;
		sceClibMemset(&pad, 0, sizeof(pad));
		int ps = sceCtrlPeekBufferPositive(0, &pad, 1) > 0 && (pad.buttons & SCE_CTRL_PSBUTTON);
		if (ps && !ps_logged) {
			ps_logged = 1;
			log_line("tasto PS visto dalla shell");
		}
		if (ps && !ps_prev && in_settings && exists(ON_PATH) && !exists(SKIP_PATH)) {
			/* al buio e in silenzio: non si vedono la LiveArea né la transizione */
			display_off();
			launch_dreamware("PS nelle Impostazioni", 0, msg, cap);
			/* Dreamware cancella settings.open quando è di nuovo in primo piano */
			for (int k = 0; k < 30 && exists(SETTINGS_PATH); k++)
				sceKernelDelayThread(100000);
			sceIoRemove(SETTINGS_PATH);
			sceKernelDelayThread(250000);
			display_on();
			in_settings = 0;
		}
		ps_prev = ps;
		SceUInt64 now = sceKernelGetSystemTimeWide();
		if (now < next_scan)
			continue;
		next_scan = now + 1000000; /* una volta al secondo */
		in_settings = exists(SETTINGS_PATH);
		if (stopped || !exists(ON_PATH))
			continue;
		if (in_settings) {
			/* Dreamware è in pausa dietro le Impostazioni di Sony: sul 3.65 in quel
			 * momento non compare fra le app in esecuzione, ma non è chiuso */
			absent = 0;
			continue;
		}
		int la, oth;
		if (scan_apps(&la, &oth, names, ncap) < 0)
			continue; /* lista non letta (per esempio al risveglio): non conta */
		/* Stato di Dreamware e di DRMW00002 fuori dall'elenco: chiamate in più solo con Dreamware fuori
		 * dall'elenco e solo se una decisione le usa (Dreamware visto aperto, o un'apertura da verificare):
		 * durante la partita e dopo l'uscita alla LiveArea niente lavoro in più */
		int guarda = !g_dw_running && (was_running || att_chi);
		app_guarda(&g_vdw, TITLEID, g_dw_running, g_dw_pid, 0, guarda);
		app_guarda(&g_vagg, DW_AGG_TITLEID, g_upd_running, g_upd_pid, 1, guarda);
		int upd_st = g_vagg.stato;
		int upd_pres = upd_st == DW_APP_VIVA; /* presente: in elenco o viva fuori dall'elenco */
		/* Crash con il messaggio di Sony su (solo con Dreamware vivo fuori dall'elenco): si conta subito per la
		 * regola b), anche se poi l'utente riapre Dreamware da solo; la riapertura che segue non conta */
		int cd_r = 1; /* core dump non letto */
		if (!g_dw_running && g_vdw.stato == DW_APP_VIVA && !crash_ep && dreamware_in_crash(&g_vdw, &cd_r)) {
			crash_ep = 1;
			crash_pend = 1;
			relaunches++;
			dal_crash = 0;
			crash_su = 0;
			const SceAppMgrCoredumpState *s = &g_cd.s;
			sceClibSnprintf(g_riga, sizeof(g_riga),
			                "Dreamware in crash (core dump %s): aspetto che l'utente chiuda il messaggio di Sony, poi "
			                "riapro (core dump 0x%08x pid 0x%08x avanzamento %d finito %d; conteggio per il ripristino "
			                "%u)%s",
			                s->is_coredump_completed ? "finito" : "in corso", (unsigned)cd_r, (unsigned)s->pid,
			                s->progress, s->is_coredump_completed, relaunches,
			                was_running ? "" : "; mai visto in elenco dopo l'apertura");
			riga_crash(g_riga);
			was_running = 1; /* anche un Dreamware aperto e mai visto in elenco: chiuso il messaggio si riapre */
		} else if (dal_crash < 1000) {
			dal_crash++;
		}
		/* Rete di sicurezza: vivo fuori dall'elenco per DW_VIVO_MAX_SCANS controlli senza nessun messaggio di
		 * crash = incerto, cioè come dwboot 11 (si riapre dopo 3 assenze) */
		vivo_fermo = dw_vivo_fermo(vivo_fermo, g_dw_running, g_vdw.stato, crash_ep, cd_r);
		if (vivo_fermo >= DW_VIVO_MAX_SCANS) {
			if (!fermo_logged && was_running) {
				fermo_logged = 1;
				sceClibSnprintf(g_riga, sizeof(g_riga),
				                "Dreamware sospeso da %u controlli senza messaggio di crash: rete di sicurezza, lo tratto "
				                "come chiuso come dwboot 11 (%s)",
				                vivo_fermo, app_codici(&g_vdw));
				riga_vivo(g_riga);
			}
			g_vdw.stato = DW_APP_INCERTA;
		} else if (vivo_fermo == 0) {
			fermo_logged = 0;
		}
		int dw_vivo = g_vdw.stato == DW_APP_VIVA;
		/* Dreamware fuori dall'elenco ma vivo: una riga quando esce dall'elenco (standby, Impostazioni senza
		 * segno, messaggio di crash), non per un Dreamware che parte (si trova per nome un controllo prima di
		 * comparire in elenco) */
		if (!g_dw_running && dw_vivo && dw_prima && was_running && !crash_ep) {
			sceClibSnprintf(g_riga, sizeof(g_riga),
			                "Dreamware fuori dall'elenco ma vivo (sospeso, Impostazioni o messaggio di crash): niente "
			                "riapertura (%s)",
			                app_codici(&g_vdw));
			riga_vivo(g_riga);
		}
		dw_prima = g_dw_running;
		/* chiuso solo se manca per 3 controlli di fila (al risveglio dallo standby per un attimo
		 * non compare), contando solo i controlli con Dreamware chiuso o incerto; anche dopo un crash, con
		 * le assenze contate dall'OK al messaggio di Sony (dw_riapri, dwboot 15) */
		absent = dw_assenze(absent, g_vdw.stato);
		if (g_dw_running) {
			was_running = 1;
			failures = 0;
			crash_ep = 0;
			crash_pend = 0; /* di nuovo in elenco (anche aperto dall'utente con "Avvia"): il crash resta contato */
			if (!up_since)
				up_since = now;
			if (now - up_since >= RELAUNCH_WINDOW_US)
				relaunches = 0; /* un minuto intero acceso: il conteggio delle riaperture riparte */
		} else {
			up_since = 0;
			if (g_vdw.stato == DW_APP_CHIUSA)
				crash_ep = 0; /* il processo in crash non c'è più (OK premuto); crash_pend resta fino alla riapertura */
		}
		/* Dreamware Aggiornamento: da quanti controlli riusciti non è presente (1000 = mai visto) e da
		 * quanti è chiuso davvero */
		upd_absent = upd_pres ? 0 : (upd_absent < 1000 ? upd_absent + 1 : 1000);
		upd_chiusa = upd_st == DW_APP_CHIUSA ? (upd_chiusa < 1000 ? upd_chiusa + 1 : 1000) : 0;
		/* da quanti controlli manca Dreamware e se nel frattempo DRMW00002 è comparsa (regola a) */
		if (dw_vivo) {
			gone_scans = 0;
			upd_seen_gone = 0;
			nota_logged = 0;
		} else {
			if (gone_scans < DW_OTA_ATTESA_MAX_SCANS)
				gone_scans++;
			if (upd_pres)
				upd_seen_gone = 1;
		}
		if (upd_pres)
			hold_scans = 0; /* il ripristino è comparso: da qui conta la sua presenza */
		else if (hold_scans)
			hold_scans--;
		if (upd_pres && upd_episode)
			upd_ep_vista = 1;
		int upd_code = g_upd_running ? 3 : upd_st;
		if (!dw_vivo && was_running && upd_code != upd_prev && upd_lines < UPD_LINES_MAX) {
			upd_lines++;
			const char *coda = upd_lines < UPD_LINES_MAX ? "" : ", altre righe non scritte";
			if (upd_code == 3)
				sceClibSnprintf(g_riga, sizeof(g_riga), "Dreamware Aggiornamento in elenco: sì%s", coda);
			else
				sceClibSnprintf(g_riga, sizeof(g_riga), "Dreamware Aggiornamento in elenco: no, %s (%s)%s",
				                upd_code == DW_APP_VIVA     ? "ma vivo"
				                : upd_code == DW_APP_CHIUSA ? "chiuso"
				                                            : "stato incerto",
				                app_codici(&g_vagg), coda);
			log_line(g_riga);
		}
		upd_prev = upd_code;
		if (dw_vivo && upd_episode) {
			log_line(upd_ep_vista ? "Dreamware di nuovo aperto dopo l'aggiornamento"
			                      : "Dreamware di nuovo aperto (Dreamware Aggiornamento non comparso)");
			upd_episode = 0;
			upd_ep_vista = 0;
			busy_logged = 0;
		}
		/* Aperture perse (dw_riprova): l'app aperta da dwboot non compare. Dreamware conta comparso in elenco
		 * o in crash; vivo fuori dall'elenco (in avvio, o sospeso) il controllo non conta. Un nuovo tentativo
		 * solo con l'app chiusa davvero (codici misurati): qualunque dubbio = niente tentativo, come dwboot 11 */
		if (att_chi) {
			const char *chi = att_chi == 1 ? "Dreamware" : DW_AGG_NOME;
			int comparsa = att_chi == 1 ? g_dw_running || crash_ep : upd_pres;
			if (att_chi == 1 && !g_dw_running && dw_vivo)
				att_vivo = 1;
			if (att_chi == 1 && !comparsa && att_vivo && g_vdw.stato == DW_APP_CHIUSA) {
				/* visto vivo dopo l'apertura e chiuso senza mai comparire in elenco (uscito subito, o crash non
				 * riconosciuto): come una chiusura vista, la riapertura che segue conta (regola b) */
				riga_crash("Dreamware chiuso prima di comparire in elenco: lo riapro, conta come riapertura fallita");
				was_running = 1;
				att_chi = 0;
			} else {
				if (!(att_chi == 1 && dw_vivo))
					att_scans++;
				/* 3 controlli per la prima verifica di un'apertura che segue un crash, 10 per le altre e per i nuovi
				 * tentativi (dwboot 14) */
				unsigned soglia = dw_riprova_soglia(att_crash, att_prove);
				int d = dw_riprova(comparsa, att_scans, att_prove, soglia);
				if (d == DW_RIPROVA_COMPARSA) {
					if (att_prove) {
						sceClibSnprintf(g_riga, sizeof(g_riga), "%s comparso dopo il tentativo %u", chi, att_prove);
						log_line(g_riga);
					}
					if (att_chi == 2)
						rollback_done = 1; /* il ripristino è partito: non si ripete in questa accensione */
					att_chi = 0;
				} else if (d == DW_RIPROVA_BASTA) {
					sceClibSnprintf(g_riga, sizeof(g_riga),
					                "%s non comparso neanche dopo %d tentativi: sorveglianza come prima", chi,
					                DW_RIPROVA_MAX);
					log_line(g_riga);
					att_chi = 0;
				} else if (d == DW_RIPROVA_SI) {
					const char *no = 0;
					if (exists(SKIP_PATH)) {
						no = "uscita alla LiveArea";
					} else if (g_altre) {
						no = "un'altra app è aperta";
					} else if (att_chi == 1) {
						if (g_vdw.stato != DW_APP_CHIUSA) {
							no = "Dreamware in stato incerto";
						} else if (upd_st != DW_APP_CHIUSA) {
							no = upd_pres ? "Dreamware Aggiornamento presente" : "Dreamware Aggiornamento in stato incerto";
						} else {
							/* la stessa regola a) della riapertura normale */
							unsigned eta = 0;
							int seg = segno_in_corso(sceKernelGetSystemTimeWide(), &eta);
							if (dw_ota_attesa(upd_st, upd_absent, upd_chiusa, hold_scans, seg == DW_OTA_SEGNO_RECENTE,
							                  upd_seen_gone, gone_scans) == DW_OTA_ATTESA_SI)
								no = "aggiornamento in corso";
						}
					} else if (upd_st != DW_APP_CHIUSA) {
						no = "Dreamware Aggiornamento in stato incerto";
					} else if (g_vdw.stato != DW_APP_CHIUSA) {
						no = dw_vivo ? "Dreamware vivo" : "Dreamware in stato incerto";
					} else if (!exists(DW_OTA_IN_PROVA)) {
						no = "versione.in_prova tolto";
					}
					/* messaggio di crash di Sony (dw_rimando): letto solo se il tentativo si può fare */
					int rim = no ? DW_RIMANDO_VIA : dw_rimando(core_dump_leggi(), rimando_su);
					if (no) {
						sceClibSnprintf(g_riga, sizeof(g_riga),
						                "%s non comparso %u controlli dopo l'apertura: niente nuovo tentativo (%s)", chi,
						                soglia, no);
						log_line(g_riga);
						att_chi = 0;
					} else if (rim != DW_RIMANDO_VIA) {
						/* messaggio di crash di Sony su (un'apertura adesso si perderebbe) o appena chiuso (potrebbe
						 * perdersi, dw_rimando). Il tentativo non si consuma e si ricontrolla al prossimo controllo
						 * (soglia - 1: soglia è almeno 2); il ripristino in attesa tiene fermo Dreamware (mai le
						 * due app alternate) */
						rimando_su = rim == DW_RIMANDO_SU;
						att_scans = soglia - 1;
						if (att_chi == 2)
							hold_scans = ROLLBACK_HOLD_SCANS;
						if (rim == DW_RIMANDO_SU && !rimando_logged) {
							rimando_logged = 1;
							sceClibSnprintf(g_riga, sizeof(g_riga),
							                "%s non comparso %u controlli dopo l'apertura, messaggio di crash di Sony su "
							                "(core dump pid 0x%08x): rimando il nuovo tentativo",
							                chi, soglia, (unsigned)g_cd.s.pid);
							log_line(g_riga);
						}
					} else {
						att_prove++;
						att_scans = 0;
						att_vivo = 0;
						sceClibSnprintf(g_why, sizeof(g_why),
						                "%s non comparso %u controlli dopo l'apertura, riprovo (%u di %d)", chi, soglia,
						                att_prove, DW_RIPROVA_MAX);
						if (att_chi == 1) {
							/* non conta fra le riaperture: l'episodio è uno solo */
							launch_dreamware(g_why, app_codici(&g_vdw), msg, cap);
						} else if (start_rollback(g_why, app_codici(&g_vdw), msg, cap) == 0) {
							hold_scans = ROLLBACK_HOLD_SCANS;
							upd_seen_gone = 0;
							upd_chiusa = 0;
						}
					}
				}
			}
		}
		if (was_running && dw_riapri(absent)) {
			if (exists(SKIP_PATH)) {
				log_line("Dreamware chiuso per uscire alla LiveArea: niente riapertura");
				was_running = 0;
				crash_pend = 0;
				continue;
			}
			/* dopo un crash (dwboot 14): il messaggio di Sony dev'essere giù anche per la shell. Una lettura del
			 * core dump prima della prima apertura; col messaggio ancora su si aspetta un controllo, al massimo 3
			 * volte, poi si apre lo stesso (dw_crash_su_aspetta). Prima della regola a), che scrive righe */
			int cd_ora = 1; /* non letto */
			if (crash_pend && failures == 0) {
				cd_ora = core_dump_leggi();
				if (dw_crash_su_aspetta(cd_ora, crash_su)) {
					crash_su++;
					continue;
				}
			}
			/* regola a): aggiornamento in corso, niente riapertura (dw_ota_attesa in dwboot_ota.h) */
			unsigned eta = 0;
			int seg = segno_in_corso(sceKernelGetSystemTimeWide(), &eta);
			int att = dw_ota_attesa(upd_st, upd_absent, upd_chiusa, hold_scans, seg == DW_OTA_SEGNO_RECENTE,
			                        upd_seen_gone, gone_scans);
			if (att == DW_OTA_ATTESA_SI) {
				absent = 0; /* dopo l'aggiornamento servono di nuovo 3 controlli senza Dreamware */
				upd_episode = 1;
				if (upd_pres)
					upd_ep_vista = 1;
				if (!busy_logged) {
					busy_logged = 1;
					char app[40], sg[24];
					if (g_upd_running)
						sceClibSnprintf(app, sizeof(app), "in elenco");
					else if (upd_pres)
						sceClibSnprintf(app, sizeof(app), "vivo fuori dall'elenco");
					else if (upd_st == DW_APP_CHIUSA && upd_seen_gone)
						sceClibSnprintf(app, sizeof(app), "chiuso da %u controlli", upd_chiusa);
					else if (upd_absent < 1000)
						sceClibSnprintf(app, sizeof(app), "visto %u controlli fa", upd_absent);
					else
						sceClibSnprintf(app, sizeof(app), "non visto");
					if (seg == DW_OTA_SEGNO_RECENTE)
						sceClibSnprintf(sg, sizeof(sg), "recente di %u s", eta);
					else
						sceClibSnprintf(sg, sizeof(sg), "%s",
						                seg == DW_OTA_SEGNO_ASSENTE   ? "assente"
						                : seg == DW_OTA_SEGNO_VECCHIO ? "vecchio"
						                                              : "illeggibile");
					const char *cod = g_upd_running ? "" : app_codici(&g_vagg);
					sceClibSnprintf(msg, cap,
					                "aggiornamento in corso: niente riapertura (Dreamware Aggiornamento %s, segno "
					                "%s%s%s%s)",
					                app, sg, hold_scans > 0 ? ", attesa dopo il ripristino" : "", cod[0] ? "; " : "",
					                cod);
					log_line(msg);
				}
				continue;
			}
			if (att == DW_OTA_ATTESA_FINITA) {
				/* DRMW00002 chiusa davvero e Dreamware non comparso: niente attesa del segno */
				sceClibSnprintf(msg, cap,
				                "Dreamware Aggiornamento chiuso da %u controlli (%s): aggiornamento finito, apro "
				                "Dreamware senza aspettare il segno",
				                upd_chiusa, app_codici(&g_vagg));
				log_line(msg);
				upd_episode = 0;
				upd_ep_vista = 0;
				busy_logged = 0;
			} else if (att != DW_OTA_ATTESA_NO) {
				/* segno senza DRMW00002 o attesa troppo lunga: come prima (una riga per chiusura) */
				if (!nota_logged) {
					nota_logged = 1;
					if (att == DW_OTA_ATTESA_TROPPO_LUNGA) {
						log_line("aggiornamento troppo lungo (circa 40 minuti senza Dreamware): sorveglianza come prima");
					} else {
						sceClibSnprintf(msg, cap,
						                "segno aggiornamento.in_corso di %u s ignorato: Dreamware Aggiornamento mai "
						                "comparso, sorveglianza come prima",
						                eta);
						log_line(msg);
					}
				}
				upd_episode = 0;
				upd_ep_vista = 0;
				busy_logged = 0;
			} else if (upd_episode) {
				log_line("aggiornamento finito: sorveglianza come prima");
				upd_episode = 0;
				upd_ep_vista = 0;
				busy_logged = 0;
			}
			/* regola b): riaperture senza un minuto di funzionamento prima di questa chiusura (il crash che
			 * aspetta la sua riapertura non conta ancora: dw_riaperture_prima) */
			unsigned prima = dw_riaperture_prima(relaunches, crash_pend);
			if (prima >= RELAUNCH_MAX) {
				/* versione in prova che non parte, ripristino con DRMW00002; qui Dreamware non è vivo (le
				 * assenze contano solo così): dopo un crash l'utente ha già chiuso il messaggio */
				if (crash_pend)
					riga_crash_chiuso("messaggio di crash chiuso, ma troppe riaperture senza un minuto di funzionamento",
					                  cd_ora, dal_crash, crash_su);
				sceClibSnprintf(g_why, sizeof(g_why),
				                "versione in prova e %u riaperture senza un minuto di funzionamento", prima);
				if (try_rollback(rollback_done, g_why, app_codici(&g_vdw), msg, cap) == 0) {
					relaunches = 0;
					absent = 0;
					failures = 0;
					att_crash = crash_pend; /* dopo OK: prima verifica in 3 controlli */
					crash_pend = 0;
					hold_scans = ROLLBACK_HOLD_SCANS;
					upd_episode = 1; /* la riga d'attesa la scrive il ramo qui sopra, con "attesa dopo il ripristino" */
					upd_ep_vista = 0;
					upd_seen_gone = 0; /* da qui conta solo DRMW00002 comparsa dopo questa apertura */
					upd_chiusa = 0;
					att_chi = 2;
					att_scans = 0;
					att_prove = 0;
					att_vivo = 0;
					rimando_logged = 0;
					rimando_su = 0;
					continue; /* was_running resta 1 */
				}
				log_line("troppe riaperture senza un minuto di funzionamento: mi fermo fino al riavvio");
				stopped = 1;
				continue;
			}
			if (crash_pend && failures == 0)
				riga_crash_chiuso("messaggio di crash chiuso: riapro Dreamware", cd_ora, dal_crash, crash_su);
			if (launch_dreamware("Dreamware chiuso", app_codici(&g_vdw), msg, cap) >= 0) {
				if (!crash_pend)
					relaunches++; /* dopo un crash no: il crash è già contato */
				att_crash = crash_pend; /* dopo OK: prima verifica in 3 controlli */
				crash_pend = 0;
				was_running = 0;
				att_chi = 1;
				att_scans = 0;
				att_prove = 0;
				att_vivo = 0;
				rimando_logged = 0;
				rimando_su = 0;
			} else if (++failures >= 10) {
				/* regola b) anche qui: un eboot.bin che non si apre è il guasto più probabile di un
				 * aggiornamento */
				if (try_rollback(rollback_done, "versione in prova e riapertura di Dreamware rifiutata per 10 secondi",
				                 app_codici(&g_vdw), msg, cap) == 0) {
					relaunches = 0;
					absent = 0;
					failures = 0;
					att_crash = crash_pend;
					crash_pend = 0;
					hold_scans = ROLLBACK_HOLD_SCANS;
					upd_episode = 1;
					upd_ep_vista = 0;
					upd_seen_gone = 0;
					upd_chiusa = 0;
					att_chi = 2;
					att_scans = 0;
					att_prove = 0;
					att_vivo = 0;
					rimando_logged = 0;
					rimando_su = 0;
					continue;
				}
				log_line("riapertura rifiutata per 10 secondi: mi fermo fino al riavvio");
				stopped = 1;
			} /* altrimenti si riprova al prossimo controllo (ogni secondo) */
		}
	}
}

static int boot_thread(SceSize args, void *argp)
{
	(void)args;
	(void)argp;
	static char msg[RIGA_MAX]; /* statico: lo usa anche la sorveglianza, lo stack resta piccolo */
	g_log = sceIoOpen(LOG_PATH, SCE_O_WRONLY | SCE_O_CREAT | SCE_O_TRUNC, 0666);
	/* l'inizio "dwboot N: partito" non si cambia: il client legge il numero da lì (dwboot_number in
	 * vita/client/otaprova.c); niente versione di Dreamware (fuori dai byte del plugin) */
	sceClibSnprintf(msg, sizeof(msg), "dwboot %d: partito, %s", DW_DWBOOT_NUMERO,
	                exists(ON_PATH) ? "apertura attiva" : "prova a secco (manca autoboot.on)");
	log_line(msg);
	sceIoRemove(SKIP_PATH); /* l'uscita alla LiveArea vale fino al riavvio */
	sceIoRemove(SETTINGS_PATH); /* all'accensione nessuno è nelle Impostazioni */
	sceIoRemove(DW_OTA_RIPRISTINA); /* una richiesta di ripristino vale solo nell'accensione che l'ha scritta */
	/* apertura prevista: lo schermo resta spento durante l'attesa, così dopo il
	 * logo di avvio si vede direttamente Dreamware e non la LiveArea */
	int launched = 0;
	const int armed = g_fail.alzato;
	/* subito, non dopo l'attesa: il client cerca questa riga anche se poi si esce per un altro motivo (SELECT) */
	if (fail_pieno()) {
		sceClibSnprintf(msg, sizeof(msg), "contatore boot_fail %s: " DW_RIGA_RINUNCIA, g_fail.letto < 0 ? "illeggibile" : ">= 3");
		log_line(msg);
	}

	int select_seen = 0, livearea = 0, others = 0, la_logged = 0;
	char names[128], prev[128];
	prev[0] = '\0';
	int prev_n = -12345;
	for (;;) {
		/* un secondo di attesa, con SELECT letto ogni 100 ms */
		for (int k = 0; k < 10; k++) {
			sceKernelDelayThread(100000);
			if (!select_seen && select_down()) {
				select_seen = 1;
				log_line("SELECT premuto: niente apertura a questa accensione");
				display_on();
			}
		}
		if (armed && !select_seen)
			display_off();
		int n = scan_apps(&livearea, &others, names, sizeof(names));
		if (n != prev_n || sceClibStrncmp(names, prev, sizeof(prev)) != 0) {
			/* cosa vede il plugin (per capire su 3.65 quando la LiveArea è pronta) */
			sceClibSnprintf(msg, sizeof(msg), "app: 0x%08x [%s] dopo %u ms", (unsigned)n, names, ms_since(g_t0));
			log_line(msg);
			prev_n = n;
			sceClibSnprintf(prev, sizeof(prev), "%s", names);
		}
		if (livearea && !la_logged) {
			la_logged = 1;
			sceClibSnprintf(msg, sizeof(msg), "LiveArea vista dopo %u ms dal plugin", ms_since(g_t0));
			log_line(msg);
		}
		if (sceKernelGetSystemTimeWide() - g_t0 >= MIN_WAIT_US)
			break;
	}
	blocco_dopo(msg, sizeof(msg));
	scan_apps(&livearea, &others, names, sizeof(names));
	sceClibSnprintf(msg, sizeof(msg), "app in esecuzione: %s", names);
	log_line(msg);

	if (!exists(ON_PATH)) {
		log_line("prova a secco: non apro niente");
		goto out;
	}
	if (select_seen || select_down())
		goto out;
	if (fail_pieno())
		goto out;
	if (!exists(EBOOT_PATH)) {
		log_line("Dreamware non installato: niente apertura");
		goto out;
	}
	if (others) {
		log_line("un'altra app è aperta: niente apertura");
		goto out;
	}
	for (int i = 0; i < 10; i++) {
		if (select_down()) {
			log_line("SELECT premuto: niente apertura a questa accensione");
			break;
		}
		int r = sceAppMgrLaunchAppByUri(0x20000, "psgm:play?titleid=" TITLEID);
		sceClibSnprintf(msg, sizeof(msg), "apertura di Dreamware: 0x%08x", (unsigned)r);
		log_line(msg);
		if (r >= 0) {
			launched = 1;
			if (!armed) /* autoboot.on comparso durante l'attesa */
				write_int(FAIL_PATH, g_fail.valore + 1);
			/* lo schermo si riaccende quando Dreamware è fra le app in esecuzione
			 * (al massimo DARK_MAX_US dalla partenza) */
			while (g_dark && sceKernelGetSystemTimeWide() - g_t0 < DARK_MAX_US) {
				int la, oth;
				scan_apps(&la, &oth, names, sizeof(names));
				if (oth) { /* Dreamware è partito */
					sceKernelDelayThread(700000);
					break;
				}
				sceKernelDelayThread(250000);
			}
			break;
		}
		sceKernelDelayThread(500000);
	}
	display_on();
	if (launched)
		watch_loop(msg, sizeof(msg), names, sizeof(names)); /* non ritorna */
out:
	display_on(); /* in ogni caso, prima di finire */
	if (!launched)
		fail_rimetti();
	if (g_log >= 0) {
		sceIoClose(g_log);
		g_log = -1;
	}
	return sceKernelExitDeleteThread(0);
}

int module_start(SceSize args, void *argp);
int _start(SceSize args, void *argp) __attribute__((weak, alias("module_start")));

int module_start(SceSize args, void *argp)
{
	(void)args;
	(void)argp;
#ifdef DW_PROVA_DWBOOT_MUTO
	/* variante di prova: niente thread, quindi niente registro. volatile: il resto del codice rimane nel file con
	 * le sue importazioni (un modulo che non importa niente vita-elf-create lo rifiuta) */
	static volatile int prova = 1;
	if (prova)
		return SCE_KERNEL_START_SUCCESS;
#endif
	g_t0 = sceKernelGetSystemTimeWide();
	fail_alza();
	blocco_togli();
	/* priorità bassa, stack piccolo: nella shell si pesa il meno possibile */
	SceUID th = sceKernelCreateThread("dwboot", boot_thread, 0xBF, 0x2000, 0, 0, NULL);
	if (th < 0 || sceKernelStartThread(th, 0, NULL) < 0)
		fail_rimetti(); /* niente apertura: non c'è niente da contare */
	return SCE_KERNEL_START_SUCCESS;
}

int module_stop(SceSize args, void *argp)
{
	(void)args;
	(void)argp;
	return SCE_KERNEL_STOP_SUCCESS;
}
