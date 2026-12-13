/* SPDX-License-Identifier: AGPL-3.0-or-later
 * Dreamware — app di prova per PS Vita (solo sviluppo, title ID DRMWPROBE).
 *
 * Verifica il core sulla console vera: rete, discovery delle PS5, eco per il ping
 * UDP con cui si misura la latenza del Wi-Fi. Log e comandi passano via TCP dal PC
 * (protocollo in dw/probe.h):  dwcli vita --ip <Vita>   e   dwcli ping --ip <Vita>
 *
 * Schermo (niente testo per ora):
 *  - fascia in alto = stato: grigio avvio, giallo Wi-Fi assente, blu ricerca,
 *    verde PS5 trovate, viola nessuna PS5, rosso errore;
 *  - quadratino bianco in alto a destra = PC collegato al log;
 *  - un quadrato per ogni PS5 trovata: verde accesa, arancione rest mode;
 *  - barra azzurra in basso = ping ricevuti (si riempie ogni 1000).
 *  - fascia ciano = stream dalla PS5 in corso (comando stream).
 * Comandi dal PC (dwcli vita --cmd ...): test, wifi, discover, bench, clock MHz,
 * stream [secondi], video [secondi] [opzioni] (si gioca dalla Vita; stop o L+R+Start+Select
 * per uscire), exit.
 * Tasti: X ripete il test, START esce; durante lo stream L+R+Start+Select lo interrompe.
 */
#include "dw/discovery.h"
#include "dw/log.h"
#include "dw/net.h"
#include "dw/ping.h"
#include "dw/probe.h"
#include "stream_test.h"
#include "input_vita.h"
#include "xmb_demo.h"
#include "devlink.h"

#include <psp2/ctrl.h>
#include <psp2/display.h>
#include <psp2/io/fcntl.h>
#include <psp2/io/stat.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/kernel/sysmem.h>
#include <psp2/kernel/threadmgr.h>
#include <psp2/net/netctl.h>
#include <psp2/power.h>
#include <psp2/shellutil.h>

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define PROBE_VERSION "0.2"

/* ------------------------------------------------------------ stato condiviso */

typedef enum {
	ST_INIT,
	ST_NO_WIFI,
	ST_SEARCH,
	ST_FOUND,
	ST_NONE,
	ST_ERROR,
	ST_STREAM,
} probe_state;

#define MAX_HOSTS 8

static volatile bool g_quit = false;

/* solo thread principale */
static probe_state g_state = ST_INIT;
static dw_discovery_host g_hosts[MAX_HOSTS];
static int g_hosts_n = 0;
static bool g_dirty = true;

/* ------------------------------------------------------------ schermo */

#define SCR_W 960
#define SCR_H 544
#define FB_SIZE (2 * 1024 * 1024) /* 960*544*4 arrotondato a 256 KiB, come richiede la CDRAM */

static uint32_t *g_fb = NULL;

static uint32_t rgb(unsigned r, unsigned g, unsigned b)
{
	return 0xFF000000u | (b << 16) | (g << 8) | r; /* A8B8G8R8 */
}

static void fill_rect(int x, int y, int w, int h, uint32_t c)
{
	if (x < 0) { w += x; x = 0; }
	if (y < 0) { h += y; y = 0; }
	if (x + w > SCR_W) w = SCR_W - x;
	if (y + h > SCR_H) h = SCR_H - y;
	for (int j = 0; j < h; j++) {
		uint32_t *row = g_fb + (y + j) * SCR_W + x;
		for (int i = 0; i < w; i++)
			row[i] = c;
	}
}

static bool display_init(void)
{
	SceUID blk = sceKernelAllocMemBlock("dw_fb", SCE_KERNEL_MEMBLOCK_TYPE_USER_CDRAM_RW, FB_SIZE, NULL);
	void *base = NULL;
	if (blk < 0 || sceKernelGetMemBlockBase(blk, &base) < 0)
		return false;
	g_fb = (uint32_t *)base;
	memset(g_fb, 0, FB_SIZE);
	SceDisplayFrameBuf fb;
	memset(&fb, 0, sizeof(fb));
	fb.size = sizeof(fb);
	fb.base = base;
	fb.pitch = SCR_W;
	fb.pixelformat = SCE_DISPLAY_PIXELFORMAT_A8B8G8R8;
	fb.width = SCR_W;
	fb.height = SCR_H;
	return sceDisplaySetFrameBuf(&fb, SCE_DISPLAY_SETBUF_NEXTFRAME) >= 0;
}

static uint32_t state_color(probe_state s)
{
	switch (s) {
	case ST_NO_WIFI: return rgb(230, 200, 40);
	case ST_SEARCH: return rgb(40, 110, 230);
	case ST_FOUND: return rgb(40, 190, 80);
	case ST_NONE: return rgb(150, 60, 200);
	case ST_ERROR: return rgb(220, 40, 40);
	case ST_STREAM: return rgb(40, 200, 200);
	default: return rgb(110, 110, 110);
	}
}

static void draw(uint32_t echoes)
{
	if (!g_fb)
		return;
	fill_rect(0, 0, SCR_W, SCR_H, rgb(16, 16, 24));
	fill_rect(0, 0, SCR_W, 72, state_color(g_state));
	if (dwl_client_connected())
		fill_rect(SCR_W - 40, 20, 24, 24, rgb(255, 255, 255));
	for (int i = 0; i < g_hosts_n; i++) {
		uint32_t c = g_hosts[i].state == DW_HOST_STATE_READY     ? rgb(40, 190, 80)
		             : g_hosts[i].state == DW_HOST_STATE_STANDBY ? rgb(240, 140, 30)
		                                                         : rgb(110, 110, 110);
		fill_rect(40 + i * 150, 140, 120, 120, c);
	}
	fill_rect(40, 440, 880, 40, rgb(40, 40, 52));
	fill_rect(40, 440, (int)((echoes % 1000u) * 880u / 1000u), 40, rgb(60, 200, 230));
}

/* ------------------------------------------------------------ test */

static void log_clocks(void)
{
	DW_LOGI("clock: CPU %d MHz, bus %d MHz, GPU %d MHz, GPU xbar %d MHz",
	        scePowerGetArmClockFrequency(), scePowerGetBusClockFrequency(),
	        scePowerGetGpuClockFrequency(), scePowerGetGpuXbarClockFrequency());
}

static bool wifi_connected(void)
{
	int st = 0;
	return sceNetCtlInetGetState(&st) >= 0 && st == SCE_NETCTL_STATE_CONNECTED;
}

static void log_wifi(void)
{
	int st = -1;
	int r = sceNetCtlInetGetState(&st);
	DW_LOGI("Wi-Fi: stato %d%s (ret 0x%08x)", st, st == SCE_NETCTL_STATE_CONNECTED ? " = connesso" : "",
	        (unsigned)r);
	SceNetCtlInfo info;
	if (sceNetCtlInetGetInfo(SCE_NETCTL_INFO_GET_SSID, &info) >= 0)
		DW_LOGI("  SSID       : %s", info.ssid);
	if (sceNetCtlInetGetInfo(SCE_NETCTL_INFO_GET_BSSID, &info) >= 0) {
		const unsigned char *m = info.bssid.data;
		DW_LOGI("  BSSID      : %02x:%02x:%02x:%02x:%02x:%02x", m[0], m[1], m[2], m[3], m[4], m[5]);
	}
	if (sceNetCtlInetGetInfo(SCE_NETCTL_INFO_GET_CHANNEL, &info) >= 0)
		DW_LOGI("  canale     : %u", info.channel);
	if (sceNetCtlInetGetInfo(SCE_NETCTL_INFO_GET_RSSI_DBM, &info) >= 0)
		DW_LOGI("  RSSI       : %u (dBm, valore grezzo)", info.rssi_dbm);
	if (sceNetCtlInetGetInfo(SCE_NETCTL_INFO_GET_RSSI_PERCENTAGE, &info) >= 0)
		DW_LOGI("  segnale    : %u%%", info.rssi_percentage);
	if (sceNetCtlInetGetInfo(SCE_NETCTL_INFO_GET_WIFI_SECURITY, &info) >= 0)
		DW_LOGI("  sicurezza  : %u", info.wifi_security);
	if (sceNetCtlInetGetInfo(SCE_NETCTL_INFO_GET_IP_ADDRESS, &info) >= 0)
		DW_LOGI("  IP         : %s", info.ip_address);
	if (sceNetCtlInetGetInfo(SCE_NETCTL_INFO_GET_NETMASK, &info) >= 0)
		DW_LOGI("  netmask    : %s", info.netmask);
	if (sceNetCtlInetGetInfo(SCE_NETCTL_INFO_GET_DEFAULT_ROUTE, &info) >= 0)
		DW_LOGI("  gateway    : %s", info.default_route);
	if (sceNetCtlInetGetInfo(SCE_NETCTL_INFO_GET_MTU, &info) >= 0)
		DW_LOGI("  MTU        : %u", info.mtu);
}

static void on_host(const dw_discovery_host *h, void *user)
{
	(void)user;
	DW_LOGI("PS5 trovata: %s [%s] %s (HTTP %d), host-id %s, system-version %s",
	        h->host_name[0] ? h->host_name : "(senza nome)", h->addr, dw_host_state_str(h->state),
	        h->status_code, h->host_id, h->system_version);
	if (g_hosts_n < MAX_HOSTS)
		g_hosts[g_hosts_n++] = *h;
}

static void run_discover(void)
{
	g_state = ST_SEARCH;
	g_hosts_n = 0;
	draw(dwl_echo_count());
	uint64_t t = dw_time_ms();
	int n = dw_discovery_search(NULL, 3000, on_host, NULL);
	if (n < 0) {
		DW_LOGE("discovery fallita: %s", dw_err_str((dw_err)n));
		g_state = ST_ERROR;
	} else {
		DW_LOGI("discovery: %d PS5 in %u ms", n, (unsigned)(dw_time_ms() - t));
		g_state = n > 0 ? ST_FOUND : ST_NONE;
	}
	g_dirty = true;
}

/* Interruzione di una prova lunga: "stop" dal PC oppure L+R+Start+Select (START
 * da solo durante lo stream è il tasto Options del gioco) */
static bool start_pressed(void)
{
	return dwl_stop_requested() || dwi_exit_combo();
}

static void run_command(const char *cmd)
{
	DW_LOGI("> %s", cmd);
	if (strcmp(cmd, "test") == 0) {
		log_clocks();
		log_wifi();
		run_discover();
		SceNetCtlInfo info;
		if (sceNetCtlInetGetInfo(SCE_NETCTL_INFO_GET_IP_ADDRESS, &info) >= 0)
			DW_LOGI("latenza Wi-Fi: dal PC  dwcli ping --ip %s", info.ip_address);
	} else if (strcmp(cmd, "wifi") == 0) {
		log_wifi();
	} else if (strcmp(cmd, "discover") == 0) {
		run_discover();
	} else if (strcmp(cmd, "bench") == 0) {
		log_clocks();
		dwt_bench();
	} else if (strncmp(cmd, "clock ", 6) == 0) {
		int mhz = atoi(cmd + 6);
		int r = scePowerSetArmClockFrequency(mhz);
		DW_LOGI("clock: richiesti %d MHz (ret 0x%08x)", mhz, (unsigned)r);
		log_clocks();
	} else if (strncmp(cmd, "xmbgpu", 6) == 0) {
		/* xmbgpu [secondi]: la schermata dimostrativa disegnata dalla GPU (vita2d) */
		int secs = atoi(cmd + 6);
		if (secs <= 0 || secs > 600)
			secs = 60;
		dwl_clear_stop();
		probe_state prev = g_state;
		g_state = ST_STREAM;
		xmb_gpu_run(secs, g_fb, start_pressed);
		g_state = prev;
		g_dirty = true;
	} else if (strcmp(cmd, "gputest") == 0) {
		xmb_gpu_test(g_fb);
	} else if (strcmp(cmd, "gfxbench") == 0) {
		log_clocks();
		xmb_bench();
	} else if (strncmp(cmd, "xmbdemo", 7) == 0) {
		/* xmbdemo [secondi]: interfaccia dimostrativa disegnata dal processore */
		int secs = atoi(cmd + 7);
		if (secs <= 0 || secs > 600)
			secs = 60;
		dwl_clear_stop();
		probe_state prev = g_state;
		g_state = ST_STREAM;
		xmb_demo_run(secs, g_fb, start_pressed);
		g_state = prev;
		g_dirty = true;
	} else if (strncmp(cmd, "psbtn", 5) == 0) {
		/* psbtn [secondi]: si può leggere il tasto PS? Lo si blocca per il sistema
		 * (niente LiveArea) e si registrano pressioni e rilasci */
		int secs = atoi(cmd + 5);
		if (secs <= 0 || secs > 120)
			secs = 20;
		int ri = sceShellUtilInitEvents(0);
		/* PS breve (LiveArea) e PS tenuto (menu rapido) */
		const SceShellUtilLockType lk = (SceShellUtilLockType)(SCE_SHELL_UTIL_LOCK_TYPE_PS_BTN | SCE_SHELL_UTIL_LOCK_TYPE_QUICK_MENU);
		int rl = sceShellUtilLock(lk);
		DW_LOGI("psbtn: InitEvents 0x%08x, Lock 0x%08x; premi PS (breve, lungo, due volte) per %d s", (unsigned)ri,
		        (unsigned)rl, secs);
		uint64_t t0 = dw_time_ms();
		/* tre funzioni di lettura: quale riporta il tasto PS? */
		unsigned prev[3] = {0, 0, 0}, presses[3] = {0, 0, 0};
		static const char *fname[3] = {"Positive", "Positive2", "PositiveExt2"};
		while (dw_time_ms() - t0 < (uint64_t)secs * 1000u) {
			for (int k = 0; k < 3; k++) {
				SceCtrlData pad;
				memset(&pad, 0, sizeof(pad));
				int r = k == 0 ? sceCtrlPeekBufferPositive(0, &pad, 1)
				        : k == 1 ? sceCtrlPeekBufferPositive2(0, &pad, 1)
				                 : sceCtrlPeekBufferPositiveExt2(0, &pad, 1);
				if (r < 0)
					continue;
				if (pad.buttons != prev[k]) {
					if ((pad.buttons & SCE_CTRL_PSBUTTON) && !(prev[k] & SCE_CTRL_PSBUTTON))
						presses[k]++;
					DW_LOGI("psbtn: %s a %u ms: tasti 0x%08x%s", fname[k], (unsigned)(dw_time_ms() - t0), pad.buttons,
					        (pad.buttons & SCE_CTRL_PSBUTTON) ? " (PS)" : "");
					prev[k] = pad.buttons;
				}
			}
			dw_sleep_ms(4);
		}
		unsigned presses_total = presses[0] + presses[1] + presses[2];
		DW_LOGI("psbtn: pressioni di PS lette: Positive %u, Positive2 %u, PositiveExt2 %u", presses[0], presses[1], presses[2]);
		int ru = sceShellUtilUnlock(lk);
		DW_LOGI("psbtn: totale %u, Unlock 0x%08x", presses_total, (unsigned)ru);
	} else if (strncmp(cmd, "cscscan", 7) == 0) {
		/* cscscan [frame] [max_csc]: prova dei colori sulla registrazione snap */
		unsigned frame = 60, max_csc = 7;
		sscanf(cmd + 7, "%u %u", &frame, &max_csc);
		if (max_csc > 15)
			max_csc = 15;
		dwt_cscscan(frame, max_csc, g_fb);
	} else if (strncmp(cmd, "stream", 6) == 0 || strncmp(cmd, "video", 5) == 0) {
		/* stream [secondi] | video [secondi] [opzioni]: vedi il messaggio d'uso */
		dwt_opts o;
		memset(&o, 0, sizeof(o));
		o.video = cmd[0] == 'v';
		o.low_delay = true;
		o.pull = o.video;  /* ritardo 2,6 frame invece di 3,5 (vedi OSSERVAZIONI) */
		o.input = o.video; /* con il video si gioca dalla Vita */
		o.audio = o.video; /* e si sente l'audio */
		o.audio_target = 2; /* frame da 10 ms in coda */
		o.seconds = 20;
		o.restore_fb = g_fb;
		const char *p = cmd + (o.video ? 5 : 6);
		bool bad = *p != '\0' && *p != ' ';
		while (!bad && *p == ' ') {
			while (*p == ' ')
				p++;
			if (!*p)
				break;
			if (strncmp(p, "vsync", 5) == 0 && (p[5] == ' ' || !p[5])) {
				o.vsync = true;
				p += 5;
			} else if (strncmp(p, "nolowdelay", 10) == 0 && (p[10] == ' ' || !p[10])) {
				o.low_delay = false;
				p += 10;
			} else if (strncmp(p, "pts", 3) == 0 && (p[3] == ' ' || !p[3])) {
				o.pts = true;
				p += 3;
			} else if (strncmp(p, "sync", 4) == 0 && (p[4] == ' ' || !p[4])) {
				o.sync = true;
				p += 4;
			} else if (strncmp(p, "noinput", 7) == 0 && (p[7] == ' ' || !p[7])) {
				o.input = false;
				p += 7;
			} else if (strncmp(p, "noaudio", 7) == 0 && (p[7] == ' ' || !p[7])) {
				o.audio = false;
				p += 7;
			} else if (strncmp(p, "abuf=", 5) == 0) {
				char *end = NULL;
				long n = strtol(p + 5, &end, 10);
				if (end == p + 5 || n < 1 || n > 6 || (*end && *end != ' '))
					bad = true;
				o.audio_target = (int)n;
				p = end;
			} else if (strncmp(p, "nopull", 6) == 0 && (p[6] == ' ' || !p[6])) {
				o.pull = false;
				p += 6;
			} else if (strncmp(p, "yuv", 3) == 0 && (p[3] == ' ' || !p[3])) {
				o.yuv = true;
				p += 3;
			} else if (strncmp(p, "pull", 4) == 0 && (p[4] == ' ' || !p[4])) {
				o.pull = true;
				p += 4;
			} else if (strncmp(p, "aud", 3) == 0 && (p[3] == ' ' || !p[3])) {
				o.aud = true;
				p += 3;
			} else if (strncmp(p, "snap", 4) == 0 && (p[4] == ' ' || !p[4])) {
				o.snap = 180; /* 3 s di AU dal primo IDR, per cscscan */
				p += 4;
			} else if (strncmp(p, "refs=", 5) == 0) {
				char *end = NULL;
				long n = strtol(p + 5, &end, 10);
				if (end == p + 5 || n < 1 || n > 8 || (*end && *end != ' '))
					bad = true;
				o.refs = (int)n;
				p = end;
			} else if (strncmp(p, "dfb=", 4) == 0) {
				char *end = NULL;
				long n = strtol(p + 4, &end, 10);
				if (end == p + 4 || n < 1 || n > 16 || (*end && *end != ' '))
					bad = true;
				o.dfb = (int)n;
				p = end;
			} else {
				char *end = NULL;
				long n = strtol(p, &end, 10);
				if (end == p || n < 1 || n > 3600 || (*end && *end != ' '))
					bad = true;
				o.seconds = (int)n;
				p = end;
			}
		}
		if (bad) {
			DW_LOGW("uso: stream [1..3600] | video [1..3600] [vsync] [nolowdelay] [dfb=1..16] [pts] [aud] [yuv] [pull|nopull] [refs=1..8] [sync] [noinput] [noaudio] [abuf=1..6] [snap]");
			DW_LOGI(DW_PROBE_DONE "%s", cmd);
			return;
		}
		dwl_clear_stop();
		log_clocks();
		probe_state prev = g_state;
		g_state = ST_STREAM;
		draw(dwl_echo_count());
		dwt_stream(&o, start_pressed);
		g_state = prev;
		g_dirty = true;
	} else if (strcmp(cmd, "exit") == 0) {
		g_quit = true;
	} else {
		DW_LOGW("comando sconosciuto: %s", cmd);
	}
	DW_LOGI(DW_PROBE_DONE "%s", cmd);
}

/* ------------------------------------------------------------ prova OTA 2c (solo sviluppo) */

/* Un'app può scrivere nella cartella di un'altra app (prova 2b), non nella propria. Qui
 * dwprobe prova a scrivere nella cartella di Dreamware, chiuso o sospeso: si fa solo se nella
 * cartella di prova c'è il file di richiesta, solo con due nomi di prova fissi, e l'esito va
 * in un file della cartella di prova (il PC lo legge via FTP). */
#define OTA2C_DIR "ux0:data/dreamware-ota-prova"
#define OTA2C_RICHIESTA OTA2C_DIR "/otaprova_scrivi.richiesta"
#define OTA2C_ESITO OTA2C_DIR "/otaprova_scrivi.esito"
#define OTA2C_NEW "ux0:app/DRMW00001/otaprova.new"
#define OTA2C_DAT "ux0:app/DRMW00001/otaprova.dat"

static int ota2c_write(const char *p, const char *text)
{
	SceUID fd = sceIoOpen(p, SCE_O_WRONLY | SCE_O_CREAT | SCE_O_TRUNC, 0666);
	if (fd < 0)
		return fd;
	int w = sceIoWrite(fd, text, strlen(text));
	sceIoClose(fd);
	return w;
}

static void ota2c_add(char *out, size_t cap, int *o, const char *fmt, ...) __attribute__((format(printf, 4, 5)));
static void ota2c_add(char *out, size_t cap, int *o, const char *fmt, ...)
{
	if (*o < 0 || (size_t)*o >= cap - 1)
		return;
	va_list ap;
	va_start(ap, fmt);
	int n = vsnprintf(out + *o, cap - (size_t)*o, fmt, ap);
	va_end(ap);
	if (n > 0)
		*o = (size_t)(*o + n) >= cap ? (int)cap - 1 : *o + n;
}

static void ota2c_if_requested(void)
{
	SceIoStat st;
	if (sceIoGetstat(OTA2C_RICHIESTA, &st) < 0)
		return;
	sceIoRemove(OTA2C_RICHIESTA);
	char out[1024];
	int o = 0;
	int a = sceIoRemove(OTA2C_NEW), b = sceIoRemove(OTA2C_DAT);
	ota2c_add(out, sizeof(out), &o, "pulizia iniziale: 0x%08x 0x%08x (assente = 0x80010002)\n",
	              (unsigned)a, (unsigned)b);
	int w1 = ota2c_write(OTA2C_NEW, "nuovo\n");
	ota2c_add(out, sizeof(out), &o, "scrittura di %s: 0x%08x\n", OTA2C_NEW, (unsigned)w1);
	int r1 = sceIoRename(OTA2C_NEW, OTA2C_DAT);
	ota2c_add(out, sizeof(out), &o, "rinomina .new -> .dat: 0x%08x\n", (unsigned)r1);
	int w2 = ota2c_write(OTA2C_NEW, "nuovo 2\n");
	int d1 = sceIoRemove(OTA2C_DAT);
	int r2 = sceIoRename(OTA2C_NEW, OTA2C_DAT);
	ota2c_add(out, sizeof(out), &o, "sostituzione (scrittura, cancella, rinomina): 0x%08x 0x%08x 0x%08x\n",
	              (unsigned)w2, (unsigned)d1, (unsigned)r2);
	int d2 = sceIoRemove(OTA2C_DAT), d3 = sceIoRemove(OTA2C_NEW);
	ota2c_add(out, sizeof(out), &o, "pulizia finale: 0x%08x 0x%08x\n", (unsigned)d2, (unsigned)d3);
	bool rimasto = sceIoGetstat(OTA2C_NEW, &st) >= 0 || sceIoGetstat(OTA2C_DAT, &st) >= 0;
	ota2c_add(out, sizeof(out), &o, "ESITO scrittura nella cartella di Dreamware da dwprobe: %s; rimasti file di prova: %s\n",
	              w1 >= 0 && r1 >= 0 && r2 >= 0 ? "sì" : "NO", rimasto ? "SÌ, da togliere a mano" : "no");
	ota2c_write(OTA2C_ESITO, out);
	DW_LOGI("prova OTA 2c:\n%s", out);
}

/* ------------------------------------------------------------ main */

int main(void)
{
	dwl_init_log();
	DW_LOGI("Dreamware probe %s", PROBE_VERSION);
	ota2c_if_requested();

	if (!display_init())
		DW_LOGE("display non inizializzato");
	sceCtrlSetSamplingMode(SCE_CTRL_MODE_DIGITAL);
	draw(0);

	if (dw_net_init() != DW_OK) {
		g_state = ST_ERROR;
	} else {
		/* Il Wi-Fi può non essere ancora connesso (al riavvio va ricollegato a mano). */
		uint64_t warn_at = 0;
		while (!wifi_connected()) {
			if (g_state != ST_NO_WIFI) {
				g_state = ST_NO_WIFI;
				draw(0);
			}
			if (dw_time_ms() >= warn_at) {
				DW_LOGW("Wi-Fi non connesso, attendo...");
				warn_at = dw_time_ms() + 10000;
			}
			SceCtrlData pad;
			sceCtrlPeekBufferPositive(0, &pad, 1);
			if (pad.buttons & SCE_CTRL_START)
				sceKernelExitProcess(0);
			dw_sleep_ms(250);
		}
		dwl_start(true); /* log e comandi dal PC, eco per dwcli ping */
		run_command("test");
	}

	uint32_t prev = 0, drawn_echoes = UINT32_MAX;
	uint64_t next_tick = 0;
	bool drawn_client = false;
	char cmd[128];
	while (!g_quit) {
		SceCtrlData pad;
		sceCtrlPeekBufferPositive(0, &pad, 1);
		uint32_t pressed = pad.buttons & ~prev;
		prev = pad.buttons;
		if (pressed & SCE_CTRL_START)
			break;
		if ((pressed & SCE_CTRL_CROSS) && g_state != ST_ERROR)
			run_command("test");
		if (dwl_take_command(cmd, sizeof(cmd))) {
			run_command(cmd);
			/* un tasto tenuto durante il comando (START per interrompere lo stream)
			 * non conta come nuova pressione */
			sceCtrlPeekBufferPositive(0, &pad, 1);
			prev = pad.buttons;
		}
		if (dw_time_ms() >= next_tick) {
			sceKernelPowerTick(SCE_KERNEL_POWER_TICK_DISABLE_AUTO_SUSPEND); /* niente standby automatico */
			next_tick = dw_time_ms() + 1000;
		}
		uint32_t echoes = dwl_echo_count();
		bool client = dwl_client_connected();
		if (g_dirty || echoes != drawn_echoes || client != drawn_client) {
			draw(echoes);
			drawn_echoes = echoes;
			drawn_client = client;
			g_dirty = false;
		}
		sceDisplayWaitVblankStart();
	}
	g_quit = true;
	DW_LOGI("uscita");
	dwl_stop();
	sceKernelExitProcess(0);
	return 0;
}
