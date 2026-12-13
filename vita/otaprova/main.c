/* SPDX-License-Identifier: AGPL-3.0-or-later
 * Dreamware — programma di prova delle prove OTA (SOLO SVILUPPO): app0:otaprova.self.
 *
 * Lo lancia il client con "otaprova lancia <modo>" (sceAppMgrLoadExec, prove 3, 4 e 5 di
 * research_notes/Aggiornamenti OTA). Gira con il title ID di Dreamware: è il "secondo
 * programma nello stesso titolo" della strada A. Annota nel file dell'esito (vedi
 * otaprova_comune.h) argomenti, pid, nome, parametro dell'app, tempi e orologio, poi:
 * - ritorno: torna subito a eboot.bin con sceAppMgrLoadExec;
 * - attendi: mostra una schermata per SECONDI (di tempo attivo), con o senza i blocchi del
 *   tasto PS e dei menu di Sony, annota tasti, eventi di sistema, segnali di alimentazione
 *   e pause, poi torna a eboot.bin;
 * - crash: un crash voluto (dwboot dovrebbe riaprire Dreamware);
 * - esci: sceKernelExitProcess.
 *
 * Niente rete, niente registro verso il PC, niente plugin: solo funzioni Sce, più gfx_* e
 * fnt_* di dwvita per la schermata. Scrive solo OTA_ESITO e OTA_EVENTI (prova_scrivi rifiuta
 * ogni altro percorso) e legge solo OTA_ARGOMENTI. Ogni scrittura è open, write, sync,
 * close: resta anche dopo un crash o uno spegnimento.
 */
#include "otaprova_comune.h"

#include "font_vita.h"
#include "gfx.h"

#include <psp2/appmgr.h>
#include <psp2/ctrl.h>
#include <psp2/display.h>
#include <psp2/io/fcntl.h>
#include <psp2/io/stat.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/kernel/sysmem.h>
#include <psp2/kernel/threadmgr.h>
#include <psp2/power.h>
#include <psp2/rtc.h>
#include <psp2/shellutil.h>

#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define SCR_W 960
#define SCR_H 544
#define FB_SIZE (2 * 1024 * 1024)
#define PROVA_LOCK                                                                                          \
	((SceShellUtilLockType)(SCE_SHELL_UTIL_LOCK_TYPE_PS_BTN_2 | SCE_SHELL_UTIL_LOCK_TYPE_QUICK_MENU |    \
	                        SCE_SHELL_UTIL_LOCK_TYPE_POWEROFF_MENU))
#define COL_BG GFX_RGB(52, 53, 56)     /* tema Grafite: fondo */
#define COL_TEXT GFX_RGB(242, 240, 234) /* tema Grafite: testo */

static uint64_t sys_us(void)
{
	return (uint64_t)sceKernelGetSystemTimeWide();
}

static uint64_t rtc_us(void)
{
	SceRtcTick t;
	memset(&t, 0, sizeof(t));
	sceRtcGetCurrentTick(&t);
	return (uint64_t)t.tick;
}

/* ------------------------------------------------------------ file (solo i due della prova) */

/* Aggiunge (o, con tronca, scrive da capo) testo a OTA_ESITO o OTA_EVENTI; ogni altro
 * percorso è rifiutato. */
static int prova_scrivi(const char *path, const char *text, bool tronca)
{
	if (strcmp(path, OTA_ESITO) != 0 && strcmp(path, OTA_EVENTI) != 0)
		return -1;
	SceUID fd = sceIoOpen(path, SCE_O_WRONLY | SCE_O_CREAT | (tronca ? SCE_O_TRUNC : SCE_O_APPEND), 0666);
	if (fd < 0)
		return fd;
	int n = (int)strlen(text);
	int w = sceIoWrite(fd, text, (SceSize)n);
	sceIoSyncByFd(fd, 0);
	sceIoClose(fd);
	return w;
}

static int prova_append(const char *path, const char *text)
{
	return prova_scrivi(path, text, false);
}

/* Ripiego dell'andata: il file degli argomenti scritto dal client prima del passaggio. */
static bool leggi_argomenti(char *buf, size_t cap)
{
	SceUID fd = sceIoOpen(OTA_ARGOMENTI, SCE_O_RDONLY, 0);
	if (fd < 0)
		return false;
	int n = sceIoRead(fd, buf, (SceSize)(cap - 1));
	sceIoClose(fd);
	buf[n > 0 ? n : 0] = '\0';
	return n > 0;
}

/* Copia stampabile (al massimo max caratteri): i caratteri non stampabili diventano '?'. */
static void stampabile(char *out, size_t cap, const char *in, size_t max)
{
	size_t n = 0;
	for (; in && in[n] && n < max && n + 1 < cap; n++) {
		unsigned char c = (unsigned char)in[n];
		out[n] = c >= 0x20 && c < 0x7f ? (char)c : '?';
	}
	out[n] = '\0';
}

/* ------------------------------------------------------------ esito in memoria */

static char g_esito[OTA_ESITO_MAX];
static size_t g_esito_len;

static void es_add(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
static void es_add(const char *fmt, ...)
{
	if (g_esito_len + 1 >= sizeof(g_esito))
		return;
	va_list ap;
	va_start(ap, fmt);
	int n = vsnprintf(g_esito + g_esito_len, sizeof(g_esito) - g_esito_len, fmt, ap);
	va_end(ap);
	if (n > 0)
		g_esito_len += (size_t)n < sizeof(g_esito) - g_esito_len ? (size_t)n : sizeof(g_esito) - g_esito_len - 1;
}

/* ------------------------------------------------------------ modo attendi */

static volatile int g_run;
static volatile int g_pw_ring[16];
static volatile unsigned g_pw_n;

static int prova_power_cb(int notify_id, int notify_count, int power_info, void *user)
{
	(void)notify_id;
	(void)notify_count;
	(void)user;
	g_pw_ring[g_pw_n % 16] = power_info;
	g_pw_n++;
	return 0;
}

/* i richiami arrivano solo a un thread che dorme "con richiami" (come power_thread del client) */
static int prova_power(SceSize args, void *argp)
{
	(void)args;
	(void)argp;
	SceUID cb = sceKernelCreateCallback("ota_power", 0, prova_power_cb, NULL);
	if (cb >= 0)
		scePowerRegisterCallback(cb);
	while (g_run)
		sceKernelDelayThreadCB(500000);
	return 0;
}

static unsigned g_ev_n, g_ev_scritti;

/* Una riga di eventi "[s,d s] testo" (tempo di sistema, come dwboot.log), al massimo
 * OTA_EVENTI_RIGHE; oltre si contano soltanto. */
static void evento(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
static void evento(const char *fmt, ...)
{
	g_ev_n++;
	if (g_ev_scritti >= OTA_EVENTI_RIGHE)
		return;
	char line[200];
	uint64_t up = sys_us();
	int n = snprintf(line, sizeof(line), "[%u,%u s] ", (unsigned)(up / 1000000), (unsigned)(up / 100000 % 10));
	va_list ap;
	va_start(ap, fmt);
	vsnprintf(line + n, sizeof(line) - (size_t)n - 1, fmt, ap);
	va_end(ap);
	size_t l = strlen(line);
	line[l] = '\n';
	line[l + 1] = '\0';
	prova_append(OTA_EVENTI, line);
	g_ev_scritti++;
}

typedef struct {
	uint32_t *fb;
	SceUID blk;
	gfx_surface ram, scr;
	fnt_face *title, *body;
	bool font;
} schermo;

static bool schermo_init(schermo *s)
{
	memset(s, 0, sizeof(*s));
	s->blk = sceKernelAllocMemBlock("ota_fb", SCE_KERNEL_MEMBLOCK_TYPE_USER_CDRAM_RW, FB_SIZE, NULL);
	void *base = NULL;
	if (s->blk < 0 || sceKernelGetMemBlockBase(s->blk, &base) < 0)
		return false;
	s->fb = (uint32_t *)base;
	s->ram.px = (uint32_t *)malloc((size_t)SCR_W * SCR_H * 4);
	if (!s->ram.px)
		return false;
	s->ram.w = s->scr.w = SCR_W;
	s->ram.h = s->scr.h = SCR_H;
	s->ram.stride = s->scr.stride = SCR_W;
	s->scr.px = s->fb;
	gfx_fill(&s->ram, 0, 0, SCR_W, SCR_H, COL_BG);
	gfx_copy(&s->scr, &s->ram);
	SceDisplayFrameBuf fb;
	memset(&fb, 0, sizeof(fb));
	fb.size = sizeof(fb);
	fb.base = base;
	fb.pitch = SCR_W;
	fb.pixelformat = SCE_DISPLAY_PIXELFORMAT_A8B8G8R8;
	fb.width = SCR_W;
	fb.height = SCR_H;
	sceDisplaySetFrameBuf(&fb, SCE_DISPLAY_SETBUF_NEXTFRAME);
	s->font = fnt_init();
	if (s->font) {
		s->title = fnt_open(28, true);
		s->body = fnt_open(22, false);
		s->font = s->title && s->body;
	}
	return true;
}

static void schermo_disegna(schermo *s, int restano_s, bool blocchi)
{
	if (!s->ram.px)
		return;
	gfx_fill(&s->ram, 0, 0, SCR_W, SCR_H, COL_BG);
	if (s->font) {
		char t[96];
		int y = 120;
		fnt_draw(&s->ram, s->title, 60, y, "Dreamware: programma di prova", COL_TEXT, 255);
		y += 60;
		snprintf(t, sizeof(t), "Torno a Dreamware tra %d s.", restano_s);
		fnt_draw(&s->ram, s->body, 60, y, t, COL_TEXT, 255);
		y += 48;
		fnt_draw(&s->ram, s->body, 60, y, "Prova il tasto PS, il menu rapido (PS tenuto)", COL_TEXT, 255);
		y += 34;
		fnt_draw(&s->ram, s->body, 60, y, "e il tasto di accensione.", COL_TEXT, 255);
		y += 48;
		if (blocchi) {
			fnt_draw(&s->ram, s->body, 60, y, "Tasto PS, menu rapido e menu di spegnimento bloccati.", COL_TEXT, 255);
		} else {
			fnt_draw(&s->ram, s->body, 60, y, "Nessun blocco: il tasto PS porta alla schermata della PSVITA.",
			         COL_TEXT, 255);
			y += 34;
			fnt_draw(&s->ram, s->body, 60, y, "Per tornare qui tocca la bolla di Dreamware.", COL_TEXT, 255);
		}
	}
	gfx_copy(&s->scr, &s->ram);
}

static void schermo_fine(schermo *s)
{
	free(s->ram.px);
	s->ram.px = NULL;
	if (s->blk >= 0) {
		sceDisplayWaitVblankStart();
		sceKernelFreeMemBlock(s->blk);
	}
	s->blk = -1;
}

/* Prove 4 e 5: SECONDI di tempo attivo con la schermata, poi si torna. */
static void run_wait(int secondi, int blocchi)
{
	char line[160];
	int r_init = 0, r_lock = 0, r_unlock = 0;
	if (blocchi) {
		r_init = sceShellUtilInitEvents(0);
		r_lock = sceShellUtilLock(PROVA_LOCK);
		snprintf(line, sizeof(line), OTA_K_BLOCCO_INIT "=0x%08x\n" OTA_K_BLOCCO "=0x%08x\n", (unsigned)r_init,
		         (unsigned)r_lock);
		prova_append(OTA_ESITO, line);
	}
	g_run = 1;
	SceUID pth = sceKernelCreateThread("ota_power", prova_power, 160, 16 * 1024, 0, SCE_KERNEL_CPU_MASK_USER_0, NULL);
	if (pth >= 0)
		sceKernelStartThread(pth, 0, NULL);
	evento("attendi %d s, blocchi %s", secondi, blocchi ? "sì" : "no");

	schermo sc;
	bool scr_ok = schermo_init(&sc);
	if (!scr_ok)
		evento("schermata non disponibile");
	uint64_t total = (uint64_t)secondi * 1000000ULL, active = 0, next_tick = 0;
	int shown = -1;
	unsigned pauses = 0, ticks = 0, pw_logged = 0;
	uint64_t pause_max_us = 0;
	uint32_t prev_buttons = 0xFFFFFFFFu;
	uint64_t s_prev = sys_us(), r_prev = rtc_us(), p_prev = (uint64_t)sceKernelGetProcessTimeWide();
	while (active < total) {
		sceKernelDelayThread(50000);
		uint64_t s_now = sys_us(), r_now = rtc_us(), p_now = (uint64_t)sceKernelGetProcessTimeWide();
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
		/* tempo attivo: il conto alla rovescia riprende da dove era dopo una sospensione,
		 * comunque si comporti l'orologio del processo */
		active += dp < 200000 ? dp : 200000;
		if (blocchi && active >= next_tick) {
			sceKernelPowerTick(SCE_KERNEL_POWER_TICK_DISABLE_AUTO_SUSPEND);
			ticks++;
			next_tick = active + 1000000;
		}
		SceCtrlData pad;
		memset(&pad, 0, sizeof(pad));
		if (sceCtrlPeekBufferPositive(0, &pad, 1) >= 0 && pad.buttons != prev_buttons) {
			if (prev_buttons != 0xFFFFFFFFu || pad.buttons != 0)
				evento("tasti 0x%08x (PS via dwps %s)", (unsigned)pad.buttons,
				       (pad.buttons & DW_CTRL_PS) ? "sì" : "no");
			prev_buttons = pad.buttons;
		}
		SceAppMgrSystemEvent ev;
		for (int k = 0; k < 16; k++) {
			memset(&ev, 0, sizeof(ev));
			if (sceAppMgrReceiveSystemEvent(&ev) < 0)
				break;
			evento("evento di sistema 0x%08x", (unsigned)ev.systemEvent);
		}
		while (pw_logged < g_pw_n) {
			evento("alimentazione 0x%08x", (unsigned)g_pw_ring[pw_logged % 16]);
			pw_logged++;
		}
		int left = (int)((total - (active < total ? active : total) + 999999) / 1000000);
		if (left != shown && scr_ok) { /* una volta al secondo */
			shown = left;
			schermo_disegna(&sc, left, blocchi != 0);
		}
	}
	if (blocchi)
		r_unlock = sceShellUtilUnlock(PROVA_LOCK);
	g_run = 0;
	evento("fine dell'attesa: tempo attivo %llu ms", (unsigned long long)(active / 1000));
	char fine[320];
	snprintf(fine, sizeof(fine),
	         OTA_K_EVENTI "=%u\n" OTA_K_PAUSE "=%u\n" OTA_K_PAUSA_MAX "=%llu\n" OTA_K_RICHIAMI "=%u\n" OTA_K_TICK
	         "=%u\n" OTA_K_FONT "=%d\n",
	         g_ev_n, pauses, (unsigned long long)(pause_max_us / 1000), (unsigned)g_pw_n, ticks,
	         scr_ok && sc.font ? 1 : 0);
	if (blocchi) {
		snprintf(line, sizeof(line), OTA_K_SBLOCCO "=0x%08x\n", (unsigned)r_unlock);
		prova_append(OTA_ESITO, line);
	}
	prova_append(OTA_ESITO, fine);
	schermo_fine(&sc);
}

/* ------------------------------------------------------------ main */

static const char *cerca(int argc, char *argv[], const char *key)
{
	size_t kl = strlen(key);
	for (int i = 0; i < argc; i++)
		if (argv[i] && strncmp(argv[i], key, kl) == 0)
			return argv[i] + kl;
	return NULL;
}

/* fine=..., tfine=, rtcfine= in una sola scrittura (un solo sync prima del passaggio) */
static uint64_t scrivi_fine(const char *come)
{
	uint64_t t = sys_us(), r = rtc_us();
	char line[128];
	snprintf(line, sizeof(line), OTA_K_FINE "=%s\n" OTA_K_TFINE "=%llu\n" OTA_K_RTCFINE "=%llu\n", come,
	         (unsigned long long)t, (unsigned long long)r);
	prova_append(OTA_ESITO, line);
	return t;
}

int main(int argc, char *argv[])
{
	uint64_t t1 = sys_us();
	SceRtcTick rtc1;
	memset(&rtc1, 0, sizeof(rtc1));
	sceRtcGetCurrentTick(&rtc1);

	sceIoMkdir(OTA_DIR, 0777); /* se c'è già: errore innocuo */
	SceUID pid = sceKernelGetProcessId();
	char nome[32];
	memset(nome, 0, sizeof(nome));
	int rn = sceAppMgrGetNameById(pid, nome);
	char tmp[128];
	stampabile(tmp, sizeof(tmp), nome, sizeof(nome) - 1);
	es_add(OTA_K_FORMATO "=1\n" OTA_K_PID "=0x%08x\n" OTA_K_NOME "=0x%08x %s\n" OTA_K_ARGC "=%d\n",
	       (unsigned)pid, (unsigned)rn, tmp, argc);

	/* argomenti grezzi (al massimo 10, 60 caratteri ciascuno) e ricerca delle chiavi in
	 * qualunque posizione: non si sa se LoadExec tiene il primo elemento */
	bool primo = false;
	for (int i = 0; i < argc; i++) {
		if (!argv[i])
			continue;
		if (strcmp(argv[i], OTA_ARG0) == 0)
			primo = true;
		if (i < 10) {
			stampabile(tmp, sizeof(tmp), argv[i], 60);
			es_add("arg%d=%s\n", i, tmp);
		}
	}
	char modo_s[24] = "", sec_s[16] = "", blk_s[8] = "", t0a_s[24] = "", t0_s[24] = "";
	const char *fonte = "nessuna";
	const char *v = cerca(argc, argv, "modo=");
	static char argf[1024];
	if (v) {
		fonte = "argv";
		stampabile(modo_s, sizeof(modo_s), v, sizeof(modo_s) - 1);
		if ((v = cerca(argc, argv, "secondi=")) != NULL)
			stampabile(sec_s, sizeof(sec_s), v, sizeof(sec_s) - 1);
		if ((v = cerca(argc, argv, "blocchi=")) != NULL)
			stampabile(blk_s, sizeof(blk_s), v, sizeof(blk_s) - 1);
		if ((v = cerca(argc, argv, "t0a=")) != NULL)
			stampabile(t0a_s, sizeof(t0a_s), v, sizeof(t0a_s) - 1);
		if ((v = cerca(argc, argv, "t0=")) != NULL)
			stampabile(t0_s, sizeof(t0_s), v, sizeof(t0_s) - 1);
	} else if (leggi_argomenti(argf, sizeof(argf)) && ota_kv_str(argf, OTA_K_MODO, modo_s, sizeof(modo_s))) {
		/* ripiego: niente t0, i tempi useranno t0a (che comprende la chiusura del client) */
		fonte = "file";
		ota_kv_str(argf, OTA_K_SECONDI, sec_s, sizeof(sec_s));
		ota_kv_str(argf, OTA_K_BLOCCHI, blk_s, sizeof(blk_s));
		ota_kv_str(argf, OTA_K_T0A, t0a_s, sizeof(t0a_s));
	} else {
		strcpy(modo_s, "ritorno"); /* il più sicuro */
	}
	int modo = strcmp(modo_s, "ritorno") == 0   ? 0
	           : strcmp(modo_s, "attendi") == 0 ? 1
	           : strcmp(modo_s, "crash") == 0   ? 2
	           : strcmp(modo_s, "esci") == 0    ? 3
	                                            : -1;
	if (modo < 0) {
		strcpy(modo_s, "sconosciuto");
		modo = 0; /* un modo sconosciuto vale ritorno */
	}
	long secondi = sec_s[0] ? strtol(sec_s, NULL, 10) : 30;
	if (secondi < 1 || secondi > 900)
		secondi = 30;
	int blocchi = blk_s[0] ? (strcmp(blk_s, "0") == 0 ? 0 : 1) : 1;
	es_add(OTA_K_PRIMO "=%d\n" OTA_K_FONTE "=%s\n", primo ? 1 : 0, fonte);

	static char ap[1024];
	memset(ap, 0, sizeof(ap));
	int ra = sceAppMgrGetAppParam(ap);
	stampabile(tmp, sizeof(tmp), ap, 100);
	es_add(OTA_K_APPPARAM "=0x%08x %s\n", (unsigned)ra, tmp);
	es_add(OTA_K_MODO "=%s\n" OTA_K_SECONDI "=%ld\n" OTA_K_BLOCCHI "=%d\n", modo_s, secondi, blocchi);
	if (t0a_s[0])
		es_add(OTA_K_T0A "=%s\n", t0a_s);
	if (t0_s[0])
		es_add(OTA_K_T0 "=%s\n", t0_s);
	es_add(OTA_K_T1 "=%llu\n" OTA_K_RTC1 "=%llu\n", (unsigned long long)t1, (unsigned long long)rtc1.tick);

	/* dwps risponde anche a questo programma (stesso title ID): si legge soltanto */
	SceCtrlData pad;
	memset(&pad, 0, sizeof(pad));
	unsigned dwps = 0;
	if (sceCtrlPeekBufferPositive(0, &pad, 1) >= 0 && (pad.buttons & DW_CTRL_PLUGIN))
		dwps = pad.reserved[0] ? pad.reserved[0] : 1; /* la prima versione non scriveva il numero */
	es_add(OTA_K_DWPS "=%u\n", dwps);
	prova_scrivi(OTA_ESITO, g_esito, true);

	switch (modo) {
	case 1:
		run_wait((int)secondi, blocchi);
		break;
	case 2:
		scrivi_fine("crash");
		sceKernelDelayThread(100000);
		*(volatile uint32_t *)0 = 0xDEAD; /* crash voluto */
		break;
	case 3:
		scrivi_fine("esci");
		sceKernelExitProcess(0);
		return 0;
	default:
		break;
	}

	/* ritorno a Dreamware: anche qui il primo elemento è sacrificabile */
	uint64_t t2 = scrivi_fine("ritorno");
	static char s_a0[] = OTA_ARG0, s_a1[] = OTA_RET_ARG, s_t2[32];
	snprintf(s_t2, sizeof(s_t2), "t2=%llu", (unsigned long long)t2);
	char *back[] = {s_a0, s_a1, s_t2, NULL};
	int r1 = sceAppMgrLoadExec(OTA_EBOOT, back, NULL), r2 = 0;
	if (r1 < 0)
		r2 = sceAppMgrLoadExec(OTA_EBOOT_ALT, back, NULL);
	int last = r1 < 0 ? r2 : r1;
	char line[96];
	if (last >= 0) {
		/* "riuscito" ma il processo non è stato (ancora) sostituito: si aspetta un poco prima
		 * di annotarlo, così un passaggio solo in ritardo non viene scritto come errore */
		for (int i = 0; i < 50; i++)
			sceKernelDelayThread(100000);
		snprintf(line, sizeof(line), OTA_K_ERR_RITORNO "=0x%08x,0x%08x\n" OTA_K_RIT_TORNATO "=1\n", (unsigned)r1,
		         (unsigned)r2);
	} else {
		snprintf(line, sizeof(line), OTA_K_ERR_RITORNO "=0x%08x,0x%08x\n", (unsigned)r1, (unsigned)r2);
	}
	prova_append(OTA_ESITO, line);
	sceKernelExitProcess(0);
	return 0;
}
