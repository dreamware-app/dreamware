/* SPDX-License-Identifier: AGPL-3.0-or-later
 * Dreamware — il client (title ID DRMW00001).
 *
 * Interfaccia tipo XMB disegnata dalla GPU (ui_gpu): categorie orizzontali,
 * voci verticali. Le console sono quelle registrate (file .dwreg in
 * ux0:data/dreamware) più quelle trovate in rete; lo stato si aggiorna da solo.
 * X su una console accesa o a riposo: connessione (con risveglio) e gioco, con
 * la stessa sessione dell'app di prova (stream_run). Se la PS5 non risponde in casa e
 * l'Account PSN è collegato (QR + codice, Console > Account PSN), si gioca via Internet
 * con la sequenza PSN del core (psn_vita, dw/psn_connect.h). Durante il gioco la GPU è
 * ferma: il video va dal decoder allo schermo. Tasto PS della Vita (plugin
 * dwps) = tasto PS della console; Start+Select insieme = menu di Dreamware,
 * tenuti 1 s = fine della partita (senza plugin vedi input_vita.h).
 * Nella build di sviluppo il log va al PC con dwcli vita (devlink), come nell'app di prova.
 *
 * Strumenti di sviluppo (comandi e registro dal PC, prove, misure, cose finte, catture): tutti dentro
 * "#if DW_STRUMENTI" (vita/CMakeLists.txt), 0 nella build pubblica. Un comando nuovo, o una variabile che solo un
 * comando può cambiare, va lì dentro: scripts/build-vita.ps1 cerca le loro parole nella build pubblica e si ferma.
 */
#include "devlink.h"
#include "file_sicuro.h"       /* salvataggio sicuro (.tmp, cancella, rinomina) */
#include "input_vita.h"
#include "mic_vita.h"
#include "stream_run.h"
#include "ui_gpu.h"
#include "audio_vita.h"
#include "wifi_vita.h"
#include "tls_vita.h"
#include "video_vita.h"
#include "dwps.h"
#include "uisound.h"
#include "psn_vita.h"
#include "segreti.h"           /* registrazioni, accesso PSN e ID account: cifrati sulla scheda */
#include "avvio_auto.h"        /* la riga del plugin d'avvio in config.txt: Dreamware > Apertura automatica */
#include "otaprova.h"          /* prove OTA, solo sviluppo: nella build pubblica sono risposte "niente" */
#include "dwboot_blocco.h"     /* la schermata di blocco di Sony, tolta da dwboot all'accensione */
#include "dwboot_ota.h"        /* Dreamware Aggiornamento e segni degli aggiornamenti (plugins/dwboot) */
#include "ota_installa.h"      /* installazione degli aggiornamenti OTA (tappa 4) */
#include "ota_rete.h"          /* ricerca e download degli aggiornamenti OTA (tappa 6) */
#include "ota_testi.h"         /* tutti i testi degli aggiornamenti */
#include "testi_client.h"      /* tutti gli altri */
#include "lingua_vita.h"       /* in che lingua si scrivono */
#include "segreti_testi.h"     /* le finestre sui dati salvati */
#include "installa_update.h"   /* Dreamware Update installata da qui, se manca */
#include "diario_rete.h"       /* diario di rete su file: nella build pubblica sono funzioni vuote */
#include "dw_versione.h"       /* DW_VERSIONE e DW_SERIE, generato da CMake (vita/dw_versione.h.in) */
#if DW_STRUMENTI
#include "asynctest.h"
#include "otaprova_comune.h"   /* OTA_SELF (vita/otaprova) */
#include "videodec_async.h"    /* asyncscan */
#endif

#include "dw/discovery.h"
#include "dw/lista.h"          /* il menu principale che si muove: voci, tasti, dito */
#include "dw/misure.h"         /* misure di voci, finestre e pulsanti, angoli */
#include "dw/https.h"          /* dw_clock_now_unix */
#include "dw/log.h"
#include "dw/net.h"
#include "dw/ota_piano.h"      /* indirizzi dei canali degli aggiornamenti OTA (tappa 3) */
#include "dw/psn.h"
#include "dw/qr.h"
#include "dw/portale.h"        /* la rete ha una pagina di accesso (hotel, bar)? */
#include "dw/regist.h"
#include "dw/risveglio.h"      /* dopo uno standby: partita viva? Wi-Fi tornato? */
#include "dw/sysuri.h"
#include "dw/thread.h"
#include "dw/toast.h"
#include "dw/uitext.h"

#include <psp2/appmgr.h>
#include <psp2/shellutil.h>
#include <taihen.h>
#include <psp2/avconfig.h>
#include <psp2/ctrl.h>
#include <psp2/display.h>
#include <psp2/gxm.h>
#include <psp2/ime_dialog.h>
#include <psp2/io/dirent.h>
#include <psp2/io/fcntl.h>
#include <psp2/io/stat.h>
#include <psp2/kernel/cpu.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/kernel/sysmem.h>
#include <psp2/kernel/threadmgr.h>
#include <psp2/net/netctl.h>
#include <psp2/power.h>
#include <psp2/registrymgr.h>
#include <psp2/rtc.h>
#include <psp2/touch.h>

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* i due interruttori vengono dalla stessa opzione (DW_SVILUPPO): uno solo dei due sarebbe una build a metà */
_Static_assert(DW_STRUMENTI == DW_BUILD_SVILUPPO, "DW_STRUMENTI e DW_BUILD_SVILUPPO diversi: vedi vita/CMakeLists.txt");

/* Ogni frase sullo schermo sta in testi.def (o in ota_testi.def e segreti_testi.h), in italiano e in inglese: qui c'è solo
 * il suo nome. Il registro è in italiano (TXT_IT), tranne i popup e i messaggi, che ci finiscono come si vedono. */
#define TXT(id) tx(lng_lingua(), id)
#define TXT_IT(id) tx(DWT_IT, id)

#define DATA_DIR "ux0:data/dreamware"
#define SETTINGS_FILE DATA_DIR "/settings.txt"
#define GAME_LOG_FILE DATA_DIR "/ultima_partita.log" /* registro dell'ultima partita, sovrascritto a ogni partita */
/* prima riga di quel file: chi legge una segnalazione deve sapere da che versione viene */
#define GAME_LOG_PRIMA "# " DW_VERSIONE_TESTO ", registro dell'ultima partita\n"
#define MAX_CONSOLES 8
#define SEEN_TIMEOUT_MS 65000 /* senza risposte da tanto (3 aggiornamenti): "non trovata" */
#define UNLOCK_GUARD_MS 800 /* dopo lo sblocco X e tocchi non aprono niente */
#define SEARCH_EVERY_MS 20000 /* aggiornamento silenzioso dello stato, solo con l'elenco console in vista */

#if DW_STRUMENTI
/* Comandi dal PC: "# fatto: CMD" per dwcli, ma l'argomento di "ime" (ID account,
 * PIN) non va mai nel log. */
static const char *cmd_for_log(const char *cmd)
{
	return strncmp(cmd, "ime ", 4) == 0 ? "ime" : strncmp(cmd, "retefinta", 9) == 0 ? "retefinta" : cmd;
}

static void log_done(const char *cmd)
{
	DW_LOGI("# fatto: %s", cmd_for_log(cmd));
}
#endif

/* ux0:data esiste sempre; la cartella di Dreamware no, su una Vita appena installata */
static void ensure_data_dir(void)
{
	sceIoMkdir(DATA_DIR, 0777); /* se c'è già: errore innocuo */
}

/* Salvataggio sicuro di settings.txt: .tmp sincronizzato, cancellazione e rinomina
 * (vita/common/file_sicuro.h, prima qui); la lettura con file_open_read usa il .tmp se manca il file.
 * Registrazioni, accesso PSN e ID account passano solo da vita/common/segreti.h. */
#define SAFE_PATH_MAX DWF_PERCORSO_MAX

static bool file_save(const char *path, const void *data, size_t len)
{
	ensure_data_dir();
	return dwf_salva(path, data, len);
}

static FILE *file_open_read(const char *path)
{
	return dwf_apri_lettura(path);
}

/* Temi "secchi", ispirati alla prima PlayStation e al suo 30° anniversario (originali:
 * nessun logo né schermata di Sony): fondo grigio piatto con un motivo tono su tono di
 * D, colori pieni e opachi solo su piccoli segni, bordi netti, niente luci né sfumature.
 * I quattro colori del logo della PS1 per le categorie, quelli dei tasti per i simboli.
 * Grafite (scuro, di serie) e Grigio PS1 (chiaro), da Dreamware > Tema. */
typedef struct {
	int name, sub; /* TX_* */
	uig_theme bg;                   /* fondo, motivo, fascia in basso */
	uint32_t text, text_dim, sub_c; /* titoli e icona scelta, voci non scelte, sottotitoli */
	uint32_t bar, bar_text, bar_sub; /* barra di selezione opaca e testo sopra */
	uint32_t accent[4];             /* categorie: blu, verde, giallo, rosso del logo */
	uint32_t ok, standby, offline;  /* stato delle PS5 */
	uint32_t warn, danger;          /* avvisi (segni: batteria, riquadri), batteria quasi a zero */
	uint32_t warn_text;             /* avvisi scritti sul fondo e sulle finestre (leggibili sul chiaro) */
	uint32_t glyph[4];              /* simboli su fondo e finestre: croce, cerchio, triangolo, quadrato */
	uint32_t band_text, band_glyph[4]; /* sulla fascia in basso e sui pulsanti */
	uint32_t panel, panel_edge, dim, button, button_text;
	unsigned dim_a; /* scurimento dietro le finestre */
	float sopra[2]; /* trasparenza della voce prima, sopra la fila delle categorie, e di quella accanto all'ora */
} theme_t;

static const theme_t THEMES[2] = {
	{TX_GRAFITE, TX_SCURO_DI_SERIE,
	 {GFX_RGB(52, 53, 56), GFX_RGB(58, 59, 62), GFX_RGB(40, 41, 44)},
	 GFX_RGB(242, 240, 234), GFX_RGB(200, 200, 196), GFX_RGB(160, 161, 158),
	 GFX_RGB(194, 194, 190), GFX_RGB(42, 43, 45), GFX_RGB(74, 76, 80),
	 {GFX_RGB(64, 128, 216), GFX_RGB(0, 172, 150), GFX_RGB(243, 195, 0), GFX_RGB(226, 36, 60)},
	 GFX_RGB(0, 196, 140), GFX_RGB(243, 195, 0), GFX_RGB(128, 130, 134),
	 GFX_RGB(243, 195, 0), GFX_RGB(234, 60, 72), GFX_RGB(243, 195, 0),
	 {GFX_RGB(96, 136, 232), GFX_RGB(234, 60, 72), GFX_RGB(0, 196, 140), GFX_RGB(232, 128, 190)},
	 GFX_RGB(242, 240, 234),
	 {GFX_RGB(96, 136, 232), GFX_RGB(234, 60, 72), GFX_RGB(0, 196, 140), GFX_RGB(232, 128, 190)},
	 GFX_RGB(66, 68, 72), GFX_RGB(194, 194, 190), GFX_RGB(24, 25, 27), GFX_RGB(88, 90, 95), GFX_RGB(242, 240, 234),
	 170, {0.64f, 0.36f}},
	{TX_GRIGIO_PS1, TX_CHIARO_IL_GRIGIO_DELLA_PRIMA,
	 {GFX_RGB(184, 184, 179), GFX_RGB(178, 178, 173), GFX_RGB(102, 104, 108)},
	 GFX_RGB(42, 43, 45), GFX_RGB(58, 59, 62), GFX_RGB(72, 74, 78),
	 GFX_RGB(58, 59, 62), GFX_RGB(242, 240, 234), GFX_RGB(196, 196, 192),
	 {GFX_RGB(46, 109, 180), GFX_RGB(0, 160, 146), GFX_RGB(226, 166, 0), GFX_RGB(216, 20, 52)},
	 GFX_RGB(0, 176, 120), GFX_RGB(226, 166, 0), GFX_RGB(110, 112, 116),
	 GFX_RGB(168, 100, 0), GFX_RGB(196, 20, 44), GFX_RGB(116, 64, 0), /* ~4,5:1 sul grigio */
	 {GFX_RGB(46, 96, 200), GFX_RGB(210, 40, 56), GFX_RGB(0, 150, 110), GFX_RGB(200, 80, 150)},
	 GFX_RGB(236, 236, 232),
	 {GFX_RGB(150, 180, 255), GFX_RGB(255, 120, 128), GFX_RGB(80, 220, 170), GFX_RGB(255, 150, 210)},
	 GFX_RGB(208, 208, 204), GFX_RGB(58, 59, 62), GFX_RGB(60, 61, 64), GFX_RGB(58, 59, 62), GFX_RGB(242, 240, 234),
	 120, {0.82f, 0.52f}}, /* sul chiaro servono valori più alti per leggere uguale (piano dell'interfaccia, 3.1) */
};
static const theme_t *g_th = &THEMES[0];

/* nomi brevi usati nel disegno (tutti dal tema corrente) */
#define WHITE (g_th->text)
#define SUBTLE (g_th->sub_c)
#define PS_BLUE (g_th->glyph[0])
#define PS_RED (g_th->glyph[1])
#define PS_GREEN (g_th->glyph[2])
#define PS_PINK (g_th->glyph[3])
#define PS_YELLOW (g_th->warn)

/* ------------------------------------------------------------ console */

enum { ST_UNKNOWN, ST_READY, ST_STANDBY };

typedef struct {
	bool registered;
	char name[64];
	char addr[46];
	char host_id[32]; /* MAC in esadecimale maiuscolo, come nella discovery */
	dw_target target; /* dalla discovery (per la registrazione) */
	bool reg_unsaved; /* registrata in questa sessione ma non salvata */
	int state;
	uint64_t seen_ms;
} console_t;

static struct {
	SceKernelLwMutexWork mtx;
	console_t c[MAX_CONSOLES];
	int n;
	volatile bool search_now, searching;
	volatile bool search_manual; /* ricerca chiesta a mano (triangolo): solo questa si mostra */
	/* "Aggiungi una PS5" aspetta una ricerca partita dopo la sua richiesta:
	 * search_req = richieste fatte, search_served = richieste coperte da una ricerca finita */
	volatile unsigned search_req, search_served;
} C;

/* Le chiavi non stanno nell'elenco, accanto a variabili lette di continuo, ma nel blocco isolato di segreti.c: sgr_posto(i) è la
 * registrazione di C.c[i] (vale se registered), POSTO_PIN quella che sta arrivando dalla PS5. Le usa solo il ciclo principale, e
 * dw_regist mentre lui aspetta. Nessuna copia sulla pila. */
#define POSTO_PIN MAX_CONSOLES
_Static_assert(POSTO_PIN < SGR_POSTI, "posti delle registrazioni");

/* Come stanno i dati salvati (segreti.h) */
static struct {
	bool cifra;     /* si salva già cifrato: la versione di prima non può più tornare da sola */
	unsigned cambi; /* dwo_cambi() dell'ultima volta che si è guardato */
	bool detto;     /* le finestre di questa apertura sono già uscite */
	bool altri;     /* ci sono solo dati di un'altra PSVITA */
	sgr_esito ps5;  /* il caso peggiore fra le registrazioni che non si aprono */
	uint8_t rotte[SGR_PS5_MAX][6]; /* quelle che non si apriranno più */
	int n_rotte;
} SD;

static void cons_lock(void)
{
	sceKernelLockLwMutex(&C.mtx, 1, NULL);
}

static void cons_unlock(void)
{
	sceKernelUnlockLwMutex(&C.mtx, 1);
}

/* Una registrazione nell'elenco. mac o strano (un .dwreg con un nome qualunque, copiato dal PC); testo: SGR_TESTO_MAX byte. */
static sgr_esito registrazione_carica(const uint8_t *mac, const char *strano, char *testo)
{
	size_t n = 0;
	const sgr_esito e = strano ? sgr_leggi_strano(strano, testo, SGR_TESTO_MAX, &n)
	                           : sgr_leggi(DW_SIG_REGISTRAZIONE, mac, testo, SGR_TESTO_MAX, &n);
	if (e != SGR_OK)
		return e;
	dw_registration *reg = sgr_posto(C.n);
	const dw_err pe = dw_registration_from_text(testo, n, reg);
	dw_psn_wipe(testo, n);
	console_t *c = &C.c[C.n];
	memset(c, 0, sizeof(*c));
	for (int i = 0; i < 6; i++)
		snprintf(c->host_id + 2 * i, sizeof(c->host_id) - 2 * i, "%02X", reg->mac[i]);
	bool doppia = false; /* la stessa PS5 anche in un file copiato dal PC */
	for (int i = 0; i < C.n; i++)
		doppia = doppia || strcmp(C.c[i].host_id, c->host_id) == 0;
	if (pe != DW_OK || doppia) {
		memset(c, 0, sizeof(*c));
		dw_psn_wipe(reg, sizeof(*reg));
		return pe != DW_OK ? SGR_ROVINATO : SGR_OK;
	}
	c->registered = true;
	dw_strlcpy(c->name, reg->nickname[0] ? reg->nickname : "PS5", sizeof(c->name));
	dw_strlcpy(c->addr, reg->host_addr, sizeof(c->addr));
	C.n++;
	DW_LOGI("console: registrata %s (%s)", dw_log_nome(c->name), dw_log_ip(c->addr));
	return SGR_OK;
}

/* All'apertura. Un file che non si apre non si tocca: lo dice dati_finestre. */
static void load_registrations(void)
{
	sgr_elenco *e = (sgr_elenco *)malloc(sizeof(*e));
	char *testo = (char *)malloc(SGR_TESTO_MAX);
	if (e && testo) {
		sgr_guarda(e);
		for (int i = 0; i < e->n && C.n < MAX_CONSOLES; i++) {
			const sgr_esito r = registrazione_carica(e->mac[i], NULL, testo);
			if (r == SGR_OK || r == SGR_MANCA)
				continue;
			if (r > SD.ps5)
				SD.ps5 = r;
			if (r == SGR_ROVINATO || r == SGR_CHIAVE_PERSA)
				memcpy(SD.rotte[SD.n_rotte++], e->mac[i], 6);
		}
		for (int i = 0; i < e->strani && C.n < MAX_CONSOLES; i++)
			if (registrazione_carica(NULL, e->strano[i], testo) != SGR_OK)
				DW_LOGW("console: un file .dwreg copiato sulla scheda non è valido");
		if ((!e->intero || (e->altri > 0 && !sgr_pronto())) && SD.ps5 == SGR_OK)
			SD.ps5 = SGR_NON_ADESSO; /* può mancare una PS5: non è "da registrare" */
		SD.altri = e->intero && sgr_pronto() && e->altri > 0 && !e->n && !e->token && !e->account;
	}
	free(testo);
	free(e);
}

/* I dati si possono già cifrare? Dopo un aggiornamento no, finché la versione di prima può tornare da sola (dwo_dati_nuovi); poi i
 * file in chiaro si convertono, anche a Dreamware già aperto. Sempre prima di load_registrations o nel ciclo del menu, mai in
 * partita. Costa qualche decina di millisecondi una volta sola. */
static void dati_cifra(void)
{
	SD.cambi = dwo_cambi();
	SD.cifra = dwo_dati_nuovi() && sgr_prova();
	sgr_modo(SD.cifra);
	if (SD.cifra)
		sgr_sistema();
}

/* A ogni giro del menu: di solito è un confronto */
static void dati_passo(void)
{
	if (!SD.cifra && SD.cambi != dwo_cambi())
		dati_cifra();
}

static void on_host(const dw_discovery_host *h, void *user)
{
	(void)user;
	if (!h->is_ps5)
		return;
	cons_lock();
	console_t *c = NULL;
	for (int i = 0; i < C.n && !c; i++)
		if (strcmp(C.c[i].host_id, h->host_id) == 0)
			c = &C.c[i];
	if (!c && C.n < MAX_CONSOLES) { /* trovata in rete, non ancora registrata */
		c = &C.c[C.n++];
		memset(c, 0, sizeof(*c));
		snprintf(c->host_id, sizeof(c->host_id), "%s", h->host_id);
	}
	/* Elenco pieno (8): si riusa sul posto una voce non registrata che non risponde più. Prima chi rispondeva alla
	 * ricerca con host-id inventati riempiva l'elenco e la PS5 vera non entrava fino al riavvio (controllo 1.0, A5). Le
	 * voci non si tolgono e non si spostano: play() e register_console lavorano con il loro numero */
	for (int i = 0; i < C.n && !c; i++)
		if (!C.c[i].registered && C.c[i].state == ST_UNKNOWN) {
			DW_LOGI("ui: elenco delle PS5 pieno, posto %d riusato per una PS5 nuova", i);
			c = &C.c[i];
			memset(c, 0, sizeof(*c));
			snprintf(c->host_id, sizeof(c->host_id), "%s", h->host_id);
		}
	if (c) {
		snprintf(c->name, sizeof(c->name), "%s", h->host_name[0] ? h->host_name : "PS5");
		snprintf(c->addr, sizeof(c->addr), "%s", h->addr);
		c->state = h->state == DW_HOST_STATE_READY ? ST_READY : h->state == DW_HOST_STATE_STANDBY ? ST_STANDBY : ST_UNKNOWN;
		c->target = h->target;
		c->seen_ms = dw_time_ms();
	}
	cons_unlock();
}

static volatile bool g_quit, g_streaming, g_registering;
#if DW_STRUMENTI
static bool g_lat_done; /* misura della latenza finita: si chiude la partita */
#endif
static bool g_ps_plugin; /* plugin kernel dwps attivo: tasto PS vero in gioco */
#define WIFI_PS_MARK DATA_DIR "/wifi_ps.restore" /* risparmio energetico del Wi-Fi da riaccendere */
static bool g_wifi_restore_pending; /* il promemoria c'è: riprovare a riaccendere */

/* Riaccende il risparmio energetico del Wi-Fi se il promemoria lo chiede. Il
 * promemoria si cancella solo quando risulta davvero acceso: se il driver è
 * occupato (per esempio si sta ricollegando) si riprova più tardi. */
static void wifi_restore_try(const char *when)
{
	if (!g_wifi_restore_pending)
		return;
	int st = dwwifi_get();
	if (st < 0 || ((unsigned)st & 0x9u) != 0x9u)
		return; /* radio spenta o non collegata: si riprova quando torna (niente attese nel menu) */
	if (dwwifi_powersave_on() || dwwifi_set_powersave(true) == DWWIFI_DONE || dwwifi_powersave_on()) {
		sceIoRemove(WIFI_PS_MARK);
		g_wifi_restore_pending = false;
		DW_LOGI("wifi: risparmio energetico riacceso (%s)", when);
	}
}
static bool g_ps_ingame; /* in questa partita il tasto PS vero è in uso (sistema bloccato) */

/* Plugin kernel dwps (plugins/dwps). Si carica solo se non è già attivo (il bit
 * DW_CTRL_PLUGIN nei tasti letti da Dreamware): un plugin kernel resta caricato
 * fino al riavvio della Vita e non si scarica mai mentre le altre app possono
 * essere dentro il suo aggancio. Una versione nuova vale dal riavvio successivo. */
#define DWPS_PATH "ux0:app/" DWPS_TITLEID "/dwps.skprx"

static bool ps_plugin_active(unsigned *version)
{
	SceCtrlData pad;
	memset(&pad, 0, sizeof(pad));
	bool on = sceCtrlPeekBufferPositive(0, &pad, 1) >= 0 && (pad.buttons & DW_CTRL_PLUGIN);
	*version = pad.reserved[0] ? pad.reserved[0] : 1; /* la prima versione non lo scriveva */
	return on;
}

/* File promemoria scritti davvero sulla memoria (sync prima della chiusura):
 * devono sopravvivere anche a un crash che arriva subito dopo (protezioni per
 * l'avvio automatico, research_notes/Modalità appliance). */
#define DWPS_PENDING DATA_DIR "/dwps.pending" /* impronta del dwps che si sta caricando, poi "fatto" */
#define BOOT_FAIL DATA_DIR "/boot_fail"       /* avvii automatici senza arrivare a 30 s (plugin d'avvio) */
#define AUTOBOOT_SKIP DATA_DIR "/autoboot.skip" /* uscita alla LiveArea: niente riapertura automatica */
#define AUTOBOOT_ON DATA_DIR "/autoboot.on"     /* interruttore del plugin d'avvio (lo tiene Dreamware: dwboot_check) */

static bool marker_write(const char *path, const char *text)
{
	SceUID fd = sceIoOpen(path, SCE_O_WRONLY | SCE_O_CREAT | SCE_O_TRUNC, 0666);
	if (fd < 0)
		return false;
	int n = (int)strlen(text);
	bool ok = sceIoWrite(fd, text, (SceSize)n) == n;
	sceIoSyncByFd(fd, 0);
	sceIoClose(fd);
	return ok;
}

static bool marker_read(const char *path, char *out, size_t cap)
{
	SceUID fd = sceIoOpen(path, SCE_O_RDONLY, 0);
	if (fd < 0)
		return false;
	int n = sceIoRead(fd, out, (SceSize)(cap - 1));
	sceIoClose(fd);
	out[n > 0 ? n : 0] = '\0';
	return n >= 0;
}

static bool g_ps_plugin_blocked; /* dwps non caricato: il tentativo precedente non è finito */

/* dwps.pending scritto e riletto uguale: prima di un caricamento che può non tornare non basta averlo scritto */
static bool dwps_pending_scrivi(const char *testo)
{
	char l[80];
	return marker_write(DWPS_PENDING, testo) && marker_read(DWPS_PENDING, l, sizeof(l)) && strcmp(l, testo) == 0;
}

/* Lo chiede dwo_avvio: un plugin nuovo non va e indietro non si può tornare, dwps da adesso si salta. */
static bool dwps_salta(void *ctx, const char *testo)
{
	(void)ctx;
	bool ok = dwps_pending_scrivi(testo);
	dwi_log("un plugin nuovo non va e indietro non si può: %s",
	        ok ? "dwps da adesso si salta" : "dwps.pending NON scritto, si riprova alla prossima apertura");
	return ok;
}

/* sceShellUtilInitEvents una volta sola (serve a qualunque blocco del tasto PS) */
static int shell_events_init(void)
{
	static int r = 1;
	if (r == 1)
		r = sceShellUtilInitEvents(0);
	return r;
}

/* Modalità appliance ("Apri all'accensione" = Sì): nel menu di Dreamware il
 * tasto PS e il menu rapido di Sony non portano fuori (alla LiveArea). Si
 * sbloccano prima di aprire le Impostazioni di Sony (altrimenti da lì non si
 * esce) e si ribloccano al ritorno. */
#define MENU_PS_LOCK ((SceShellUtilLockType)(SCE_SHELL_UTIL_LOCK_TYPE_PS_BTN_2 | SCE_SHELL_UTIL_LOCK_TYPE_QUICK_MENU))
static bool g_menu_ps_locked;
static bool g_relock_on_return; /* riblocca quando Dreamware torna in primo piano */

/* Apertura all'accensione: niente più voce per spegnerla (decisione dell'utente,
 * 2026-12-08: per uscire c'è l'easter egg, per saltarla L all'accensione o SELECT
 * tenuto durante l'avvio). È attiva quando il plugin d'avvio è installato: Dreamware
 * crea autoboot.on quando ha messo la riga in config.txt (apertura_automatica), o se
 * dwboot ha girato in questa accensione (riga scritta a mano: la prima accensione con
 * il plugin resta una prova a secco). Con 15 min di margine: dopo
 * l'installazione deve nascere anche con uno standby in mezzo. Non lo toglie mai: lo
 * legge solo dwboot, e dopo un'accensione con L l'apertura deve tornare da sola. */
static bool g_appliance; /* il tasto PS nel menu si blocca: calcolato una volta (dwboot_check) */

static void dwboot_check(void)
{
	bool on = sceIoGetstat(AUTOBOOT_ON, &(SceIoStat){0}) >= 0;
	if (!on && dwi_dwboot_di_adesso(15ULL * 60 * 1000000)) {
		on = marker_write(AUTOBOOT_ON, "1");
		DW_LOGI("avvio: plugin d'avvio presente: apertura all'accensione attiva");
	}
	/* senza dwboot in questa accensione il tasto PS resta libero: nessuno riporterebbe in Dreamware */
	g_appliance = on && dwo_dwboot_acceso();
	if (on && !g_appliance) {
		/* con il tasto PS libero si esce alla LiveArea: un dwboot che invece è vivo (dopo uno standby la data del suo
		 * registro non torna) riaprirebbe Dreamware ogni volta, anche sopra un'altra app. Il segno lo tolgono dwo_avvio
		 * alla prossima apertura e dwboot alla prossima accensione */
		marker_write(AUTOBOOT_SKIP, "1");
		DW_LOGI("avvio: plugin d'avvio non visto in questa accensione: tasto PS libero nel menu, niente riapertura");
	}
}

static bool appliance_mode(void) { return g_appliance; }

static void menu_ps_lock(bool on)
{
	if (on == g_menu_ps_locked || shell_events_init() < 0)
		return;
	int r = on ? sceShellUtilLock(MENU_PS_LOCK) : sceShellUtilUnlock(MENU_PS_LOCK);
	DW_LOGI("ui: tasto PS nel menu %s: 0x%08x", on ? "bloccato (appliance)" : "libero", (unsigned)r);
	if (r >= 0)
		g_menu_ps_locked = on;
}

/* Menu di spegnimento di Sony (tasto di accensione tenuto ~2 s): bloccato mentre
 * Dreamware è in primo piano; al suo posto la finestra di Dreamware (Spegni /
 * Riavvia / Annulla, in gioco Spegni con la casella del riposo della PS5).
 * Provato sulla Vita (2026-12-08): il blocco toglie solo il menu (nessun simbolo
 * di divieto), la pressione breve manda ancora in riposo, l'app riceve
 * SCE_POWER_CB_BUTTON_POWER_HOLD, il blocco sparisce da solo se Dreamware si
 * chiude o va in crash, lo spegnimento di emergenza (tasto tenuto ~10 s) resta.
 * Si toglie prima delle Impostazioni di Sony (lì Dreamware è sospeso e non
 * potrebbe rispondere) e si riafferma al ritorno e dopo il riposo. */
static bool g_power_locked;

static void power_menu_lock(bool on, bool force)
{
	if ((on == g_power_locked && !force) || shell_events_init() < 0)
		return;
	int r = on ? sceShellUtilLock(SCE_SHELL_UTIL_LOCK_TYPE_POWEROFF_MENU)
	           : sceShellUtilUnlock(SCE_SHELL_UTIL_LOCK_TYPE_POWEROFF_MENU);
	if (on != g_power_locked || r < 0)
		DW_LOGI("ui: menu di spegnimento di Sony %s: 0x%08x", on ? "bloccato" : "libero", (unsigned)r);
	if (r >= 0)
		g_power_locked = on;
}

static void ps_plugin_load(void)
{
	sceIoRemove(DATA_DIR "/dwps.id"); /* resto delle versioni che lo scaricavano */
	unsigned ver = 0;
	dwo_dwps_esito esito = DWO_DWPS_SALTATO;
	int codice = 0;
	g_ps_plugin = ps_plugin_active(&ver);
	if (g_ps_plugin) {
		DW_LOGI("tasto PS: plugin dwps già attivo, versione %u%s", ver,
		        ver == DWPS_VERSION ? "" : " (quella installata vale dal prossimo riavvio della Vita)");
	} else {
		/* Protezione: L all'accensione non ferma dwps (lo carica Dreamware, non taiHEN). Prima
		 * di caricarlo si segna la sua impronta: se alla prossima apertura c'è ancora, il
		 * caricamento non è mai tornato (crash del kernel) e quel file non si riprova. Senza
		 * il segno riletto non si carica: con la scheda piena un blocco si ripeterebbe a ogni
		 * accensione. */
		uint8_t sha[DW_SHA256_SIZE] = {0};
		char segno[DW_OI_DWPS_PENDING_TESTO], pend[80];
		codice = dwi_sha_file(DWPS_PATH, NULL, sha);
		dw_oi_dwps_pending_testo(sha, segno);
		if (codice != 0) {
			DW_LOGW("tasto PS: plugin dwps non letto (0x%08x): non caricato (in gioco PS = Start+Select)", (unsigned)codice);
		} else if (marker_read(DWPS_PENDING, pend, sizeof(pend)) && dw_oi_dwps_pending_di(pend, sha)) {
			DW_LOGW("tasto PS: il caricamento precedente del plugin dwps non è finito: saltato (in gioco PS = Start+Select)");
			g_ps_plugin_blocked = true;
		} else if (!dwps_pending_scrivi(segno)) {
			sceIoRemove(DWPS_PENDING); /* alla prossima apertura sembrerebbe un blocco */
			DW_LOGW("tasto PS: dwps.pending non scritto (scheda piena?): plugin dwps non caricato (in gioco PS = Start+Select)");
		} else {
#if DW_BUILD_SVILUPPO
			dwota_guasto(DWOTA_DWPS, 0);
#endif
			codice = taiLoadStartKernelModule(DWPS_PATH, 0, NULL, 0);
			g_ps_plugin = ps_plugin_active(&ver);
			/* tornata anche la prima lettura dei tasti, con o senza il bit: niente crash. Non si cancella: una
			 * cancellazione persa per uno spegnimento sembrerebbe un blocco */
			if (!dwps_pending_scrivi("fatto"))
				sceIoRemove(DWPS_PENDING);
			/* il bit manca anche quando la lettura torna senza campioni */
			for (int i = 1; !g_ps_plugin && i < 10; i++) {
				sceKernelDelayThread(20000);
				g_ps_plugin = ps_plugin_active(&ver);
			}
			esito = DWO_DWPS_NON_ATTIVO;
			DW_LOGI("tasto PS: plugin dwps 0x%08x, %s", (unsigned)codice,
			        g_ps_plugin ? "attivo" : "non attivo (in gioco PS = Start+Select)");
		}
	}
	if (g_ps_plugin) {
		esito = ver == DWPS_VERSION ? DWO_DWPS_ATTIVO : DWO_DWPS_VECCHIO;
		codice = (int)ver;
	}
	dwo_dwps(esito, codice);
	if (g_ps_plugin) {
		int r = shell_events_init();
		if (r < 0) {
			DW_LOGW("tasto PS: eventi della shell non disponibili: 0x%08x (in gioco PS = Start+Select)",
			        (unsigned)r);
			g_ps_plugin = false;
		}
	}
}

#if DW_STRUMENTI
/* Prova del decoder dal PC: "dectest SECONDI CONSOLE [chiave=valore ...]" con
 * pull=N bo=N flip=0|1 cdram=0|1 nv12=0|1 trace=0|1. Gioca per SECONDI e
 * riassume il decoder su tutti i frame (ritardo dal pts, durate separate). */
static struct {
	int seconds;
	int pull, bo, flip, cdram; /* -1 = di serie */
	bool nv12, trace;
	int snap; /* AU da registrare per la prova da banco (asynctest), 0 = niente */
	int rp;   /* configurazione 2 + low-delay 6: -1 = di serie */
	int wlan; /* 0 = risparmio energetico del Wi-Fi lasciato com'è; -1 = di serie (spento in gioco) */
	int kbps; /* bitrate chiesto alla console, 0 = di serie */
	int vsync; /* flip al vblank: -1 = di serie */
	bool keys; /* tasti automatici: Options due volte (via la pausa di Tekken), poi movimenti */
	uint32_t flips0;
	char desc[96];
} D;

/* Registrazione per la prova da banco (dectest ... snap=N): SPS+PPS e N AU dal
 * primo IDR in DATA_DIR/snap.h264 e snap.idx (lunghezze uint32: [0] =
 * intestazione, poi una per AU), lo stesso formato dell'app di prova. */
#define SNAP_BYTES (8 * 1024 * 1024)
#define SNAP_AU_MAX 1500
static struct {
	uint8_t *data;
	SceUID uid;
	size_t used;
	uint32_t len[SNAP_AU_MAX + 1];
	unsigned n, want;
	bool on, full;
} SN = {.uid = -1};

static void snap_au(void *user, const uint8_t *hdr, size_t hlen, const uint8_t *au, size_t len, bool idr)
{
	(void)user;
	if (!SN.data || SN.full)
		return;
	if (!SN.on && idr && hlen > 0 && hlen < SNAP_BYTES) {
		SN.on = true;
		memcpy(SN.data, hdr, hlen);
		SN.used = hlen;
		SN.len[0] = (uint32_t)hlen;
		SN.n = 1;
	}
	if (!SN.on)
		return;
	if (SN.n > SN.want || SN.n > SNAP_AU_MAX || SN.used + len > SNAP_BYTES) {
		SN.full = true;
		return;
	}
	memcpy(SN.data + SN.used, au, len);
	SN.used += len;
	SN.len[SN.n++] = (uint32_t)len;
}

static void snap_finish(void)
{
	if (!SN.data)
		return;
	bool ok = SN.n > 1;
	FILE *f = ok ? fopen(DATA_DIR "/snap.h264", "wb") : NULL;
	ok = f && fwrite(SN.data, 1, SN.used, f) == SN.used;
	if (f)
		fclose(f);
	f = ok ? fopen(DATA_DIR "/snap.idx", "wb") : NULL;
	ok = f && fwrite(SN.len, sizeof(uint32_t), SN.n, f) == SN.n;
	if (f)
		fclose(f);
	DW_LOGI("dectest: registrazione %s: %u AU, %u byte", ok ? "salvata" : "NON salvata", SN.n ? SN.n - 1 : 0,
	        (unsigned)SN.used);
	sceKernelFreeMemBlock(SN.uid);
	SN.data = NULL;
	SN.uid = -1;
}
#endif
static bool g_account_set; /* ID account PSN salvato */
static volatile uint32_t g_main_ticks; /* giri del ciclo principale (riga dello standby, diagnosi dei blocchi) */

#if DW_STRUMENTI
/* diagnosi dei blocchi: giri delle callback del gioco */
static volatile uint32_t g_game_ticks, g_input_ticks;

/* Scrive ogni secondo in DATA_DIR/wd.txt (senza log, senza malloc) lo stato
 * delle parti dell'app: dopo un blocco si legge via FTP. */
static int watchdog_thread(SceSize args, void *argp)
{
	(void)args;
	(void)argp;
	char line[256];
	while (!g_quit) {
		int where = 0;
		uint32_t loops = 0, logb = 0;
		dwl_debug_state(&where, &loops, &logb);
		const dwv_stats *vs = dwv_get_stats();
		int n = snprintf(line, sizeof(line),
		                 "t=%u main=%u game=%u input=%u srv_where=%d srv_loops=%u log=%u streaming=%d dec=%u\n",
		                 (unsigned)(dw_time_ms() / 1000), (unsigned)g_main_ticks, (unsigned)g_game_ticks,
		                 (unsigned)g_input_ticks, where, (unsigned)loops, (unsigned)logb, g_streaming ? 1 : 0,
		                 (unsigned)(vs ? vs->submitted : 0));
		SceUID fd = sceIoOpen(DATA_DIR "/wd.txt", SCE_O_WRONLY | SCE_O_CREAT | SCE_O_APPEND, 0666);
		if (fd >= 0) {
			sceIoWrite(fd, line, (SceSize)n);
			sceIoClose(fd);
		}
		dw_sleep_ms(1000);
	}
	return 0;
}
#endif

static volatile bool g_console_view = true; /* l'XMB mostra l'elenco delle console */
static volatile bool g_wifi_su;             /* Wi-Fi collegato (net_poll) */

/* PS5 senza risposte da tanto: "non trovata" */
static void cons_invecchia(uint64_t now)
{
	cons_lock();
	for (int i = 0; i < C.n; i++)
		if (C.c[i].state != ST_UNKNOWN && now - C.c[i].seen_ms > SEEN_TIMEOUT_MS)
			C.c[i].state = ST_UNKNOWN;
	cons_unlock();
}

/* Ricerca delle console (mai durante il gioco): all'avvio, dopo ogni partita,
 * con il triangolo o "Aggiungi una PS5" e, in silenzio, ogni SEARCH_EVERY_MS solo
 * mentre si guarda l'elenco delle console (niente ricerca continua altrove). Quella in silenzio
 * senza Wi-Fi non tocca la rete (non può riuscire, blocco_wifi.md) e parte appena si collega. */
static int search_thread(SceSize args, void *argp)
{
	(void)args;
	(void)argp;
	uint64_t next = 0;
	while (!g_quit) {
		uint64_t now = dw_time_ms();
		if (!g_streaming && !g_registering && !C.search_now && now >= next && g_console_view && !g_wifi_su) {
			cons_invecchia(now);
			next = now + 1000;
		} else if (!g_streaming && !g_registering && (C.search_now || (now >= next && g_console_view))) {
			C.searching = true;
			C.search_now = false;
			__sync_synchronize(); /* la richiesta letta qui sotto è almeno quella che ha acceso search_now */
			unsigned req = C.search_req; /* richieste già fatte: questa ricerca le copre */
			dw_discovery_search(NULL, 1500, on_host, NULL);
			now = dw_time_ms();
			cons_invecchia(now);
			__sync_synchronize(); /* elenco aggiornato prima di dirlo */
			C.search_served = req;
			C.searching = false;
			if (!C.search_now) /* un'altra richiesta a mano è già in coda: resta "in corso" */
				C.search_manual = false;
			next = now + SEARCH_EVERY_MS;
		}
		dw_sleep_ms(100);
	}
	return 0;
}

/* ------------------------------------------------------------ impostazioni */

enum { Q_SAVER, Q_BALANCED, Q_HIGH, Q_ULTRA, Q_COUNT };
static const struct {
	int name, sub; /* TX_* */
	int kbps;
} k_quality[Q_COUNT] = {
	{TX_RISPARMIO, TX_RISPARMIO_6_MBIT_S_MENO, 6000},
	{TX_BILANCIATA, TX_BILANCIATA_10_MBIT_S, 10000},
	{TX_ALTA, TX_ALTA_15_MBIT_S_PIU_DETTAGLIO_E, 15000},
	/* la PS5 ne manda fino a ~14,5 (GTA); immagine "praticamente nativa" per l'utente, ma un po'
	 * più di latenza e più frame persi nei secondi pesanti (Wi-Fi a 2,4 GHz). 25: no (OSSERVAZIONI) */
	{TX_ULTRA, TX_ULTRA_20_MBIT_S_ULTRA_DETTAGLIO, 20000},
};

static struct {
	bool stats;    /* statistiche a schermo durante il gioco */
	bool animated; /* sfondo animato */
	int quality;   /* qualità video: bitrate chiesto alla console (k_quality) */
	bool vsync;    /* immagine al vblank: niente tearing, ~8 ms medi in più */
	bool sounds;   /* suoni dei menu (XMB, menu in gioco, blocco) */
	bool rest;     /* Disconnetti mette anche la PS5 in riposo (casella della conferma) */
	int theme;     /* 0 Grafite (di serie), 1 Grigio PS1 */
	bool swap_lr;  /* tasti dorsali scambiati: L/R della Vita = L1/R1, zone dietro = L2/R2 */
	int zone[2][4]; /* zone dietro in millesimi (x0, y0, x1, y1; vista dal davanti): sinistra, destra */
	bool mic;      /* microfono verso la chat della PS5: spento di serie, poi come lo lascia l'utente */
	int mic_thr;   /* soglia del microfono 1..10 (dw/voice.h): più alta, serve una voce più forte;
	                * 5 di serie (-40 dBFS; 3 fino al 2026-12-10) */
	bool ota_auto; /* controllo automatico degli aggiornamenti: una volta al giorno, solo nel menu */
	int lingua;    /* DWT_AUTO (come la PSVITA), DWT_SOLO_IT, DWT_SOLO_EN */
	bool avvio_chiesto; /* "Attivare l'apertura automatica?" ha già avuto risposta: da sola non torna più */
} S = {false, true, Q_BALANCED, true, true, false, 0, false, {{DWI_ZONE_L_DEFAULT}, {DWI_ZONE_R_DEFAULT}}, false,
       DW_VOICE_THR_DEFAULT, true, DWT_AUTO, false};

static const int k_zone_default[2][4] = {{DWI_ZONE_L_DEFAULT}, {DWI_ZONE_R_DEFAULT}};

/* zona valida: dentro il pannello e non più piccola di un decimo per lato */
static bool zone_ok(const int z[4])
{
	return z[0] >= 0 && z[1] >= 0 && z[2] <= 1000 && z[3] <= 1000 && z[2] - z[0] >= 100 && z[3] - z[1] >= 100;
}

static bool zones_default(void)
{
	return memcmp(S.zone, k_zone_default, sizeof(k_zone_default)) == 0;
}

static void settings_load(void)
{
	FILE *f = file_open_read(SETTINGS_FILE);
	if (!f)
		return;
	char line[96];
	while (fgets(line, sizeof(line), f)) {
		int v, z[4];
		if (sscanf(line, "stats=%d", &v) == 1)
			S.stats = v != 0;
		else if (sscanf(line, "animated=%d", &v) == 1)
			S.animated = v != 0;
		else if (sscanf(line, "quality=%d", &v) == 1 && v >= 0 && v < Q_COUNT)
			S.quality = v;
		else if (sscanf(line, "vsync=%d", &v) == 1)
			S.vsync = v != 0;
		else if (sscanf(line, "sounds=%d", &v) == 1)
			S.sounds = v != 0;
		else if (sscanf(line, "rest=%d", &v) == 1)
			S.rest = v != 0;
		else if (sscanf(line, "theme=%d", &v) == 1 && v >= 0 && v < 2)
			S.theme = v;
		else if (sscanf(line, "swaplr=%d", &v) == 1)
			S.swap_lr = v != 0;
		else if (sscanf(line, "mic=%d", &v) == 1)
			S.mic = v != 0;
		else if (sscanf(line, "ota_auto=%d", &v) == 1)
			S.ota_auto = v != 0;
		else if (dwt_riga_lingua(line, &v))
			S.lingua = v;
		else if (sscanf(line, "avvio_chiesto=%d", &v) == 1)
			S.avvio_chiesto = v != 0;
		else if (strncmp(line, "mic_soglia=", 11) == 0) /* non valida: quella di serie */
			S.mic_thr = sscanf(line + 11, "%d", &v) == 1 && v >= 1 && v <= DW_VOICE_THR_LEVELS ? v : DW_VOICE_THR_DEFAULT;
		else if (sscanf(line, "zl=%d,%d,%d,%d", &z[0], &z[1], &z[2], &z[3]) == 4 && zone_ok(z))
			memcpy(S.zone[0], z, sizeof(z));
		else if (sscanf(line, "zr=%d,%d,%d,%d", &z[0], &z[1], &z[2], &z[3]) == 4 && zone_ok(z))
			memcpy(S.zone[1], z, sizeof(z));
	}
	fclose(f);
}

/* testo intero in memoria, poi file_save: mai un settings.txt vuoto o a metà */
static void settings_save(void)
{
	char text[512];
	int n = snprintf(text, sizeof(text),
	                 "stats=%d\nanimated=%d\nquality=%d\nvsync=%d\nsounds=%d\nrest=%d\ntheme=%d\nswaplr=%d\n"
	                 "zl=%d,%d,%d,%d\nzr=%d,%d,%d,%d\n"
	                 "mic=%d\nmic_soglia=%d\nota_auto=%d\navvio_chiesto=%d\nlingua=%d\n",
	                 S.stats ? 1 : 0, S.animated ? 1 : 0, S.quality, S.vsync ? 1 : 0, S.sounds ? 1 : 0, S.rest ? 1 : 0,
	                 S.theme, S.swap_lr ? 1 : 0, S.zone[0][0], S.zone[0][1], S.zone[0][2], S.zone[0][3], S.zone[1][0],
	                 S.zone[1][1], S.zone[1][2], S.zone[1][3], S.mic ? 1 : 0, S.mic_thr, S.ota_auto ? 1 : 0, S.avvio_chiesto ? 1 : 0, S.lingua);
	if (n <= 0 || (size_t)n >= sizeof(text) || !file_save(SETTINGS_FILE, text, (size_t)n))
		DW_LOGW("impostazioni: non salvate");
}

/* ------------------------------------------------------------ voci dell'interfaccia */

enum {
	ACT_NONE,
	ACT_CONNECT, /* arg: indice della console */
	ACT_REGISTER, /* arg: indice della console da registrare */
	ACT_NEW_CONSOLE,
	ACT_ACCOUNT,
	ACT_STATS,
	ACT_MIC,     /* microfono verso la chat della PS5 */
	ACT_MIC_THR, /* soglia del microfono: barra a 10 livelli */
	ACT_ANIMATED,
	ACT_QUALITY,
	ACT_VSYNC,
	ACT_SOUNDS,
	ACT_SWAP_LR, /* tasti dorsali: L/R della Vita e zone dietro scambiati */
	ACT_ZONES,   /* zone dietro: dove stanno (editor) */
	ACT_BRIGHT, /* barra della luminosità */
	ACT_THEME,  /* Grafite / Grigio PS1 */
	ACT_LINGUA, /* Automatica / Italiano / English */
	ACT_SYSTEM_SETTINGS, /* Impostazioni di Sony, pagina principale (SYSTEM_SETTINGS_URI) */
	ACT_POWEROFF,
	ACT_REBOOT,
	ACT_OTA,        /* pagina Aggiornamenti */
	ACT_OTA_AUTO,   /* controllo automatico sì o no */
	ACT_APERTURA,   /* la riga del plugin d'avvio manca, o dwboot non si è visto */
	ACT_BLOCCO,     /* dwboot non è riuscito a togliere la schermata di blocco di Sony: si riprova */
	ACT_PS_RIPROVA, /* tasto PS spento dopo un blocco: si riprova */
	ACT_CANCELLA,   /* via PS5 registrate e accesso PSN, poi riavvio */
	ACT_LICENSE,
	ACT_CREDITS,
};

typedef struct {
	char title[64], sub[112];
	uint32_t chiave; /* sempre la stessa per la stessa cosa (dw_lista_voci): la scelta segue la voce quando l'elenco cambia */
	int icon;   /* UIG_IT_*: icona della voce */
	int status; /* 0 nessuno, 1 accesa, 2 a riposo, 3 non registrata, 4 non trovata */
	int action, arg;
} item_t;

#define MAX_ITEMS 16 /* Console: fino a 8 PS5 + 2 voci fisse (e margine) */
typedef struct {
	const char *name;
	int icon;
	item_t items[MAX_ITEMS];
	int n;
	bool pallino; /* c'è una voce con qualcosa da fare (oggi solo Aggiornamenti): punto giallo sull'icona */
} category_t;

#define N_CATS 4
static category_t g_cat[N_CATS];
/* Il menu che si muove (dw/lista.h): categoria e voce scelte, posizioni, molle, dito */
static dw_lista g_lista;

/* PS5: dal MAC, uguale prima e dopo la registrazione (FNV-1a, il bit alto la separa dalle altre voci) */
static uint32_t chiave_ps5(const char *mac)
{
	uint32_t h = 2166136261u;
	for (const unsigned char *p = (const unsigned char *)mac; *p; p++)
		h = (h ^ *p) * 16777619u;
	return 0x80000000u | h;
}

/* le voci della categoria c a dw_lista: dopo ogni build_model, e dopo chi toglie una voce a mano */
static void lista_voci(int c)
{
	uint32_t k[MAX_ITEMS];
	for (int j = 0; j < g_cat[c].n; j++)
		k[j] = g_cat[c].items[j].chiave;
	dw_lista_voci(&g_lista, c, k, g_cat[c].n);
}
/* livello di luminosità 1..10 per il sottotitolo (-1 = non letto); si legge dal registro
 * solo all'avvio e al ritorno dalle Impostazioni di Sony (g_bright_stale), non a ogni frame */
static int g_bright_level = -1;
static volatile bool g_bright_stale = true;

/* Atmosfera PS1: ogni categoria ha uno dei quattro colori del logo della prima
 * PlayStation (Console blu, In gioco verde, Vita giallo, Dreamware rosso). Si usa per la
 * luce dietro l'icona scelta, la tinta delle icone lontane, la barra di selezione e i
 * quattro quadratini. */
static uint32_t cat_accent(int i)
{
	return g_th->accent[i < 0 ? 0 : i >= N_CATS ? N_CATS - 1 : i];
}
#define PANEL_BG (g_th->panel)

/* i quattro colori in fila, pieni (mai a blocco o sovrapposti); sotto quello attivo un trattino */
static void draw_chips_sized(int x, int y, int active, int sz)
{
	int step = sz + sz * 2 / 5; /* 10 -> 14, 12 -> 16 */
	for (int i = 0; i < N_CATS; i++)
		uig_tondo(x + i * step, y, sz, sz, DW_R_QUAD, cat_accent(i), 255);
	if (active >= 0 && active < N_CATS)
		uig_tondo(x + active * step, y + sz + 4, sz, 3, 1, WHITE, 255);
}

static void draw_chips(int x, int y, int active)
{
	draw_chips_sized(x, y, active, 10);
}

/* barra di selezione opaca, arrotondata, con la linguetta del colore della categoria che segue la curva */
static void draw_select_bar(int x, int y, int w, int h, uint32_t accent, unsigned alpha)
{
	uig_tondo_striscia(x, y, w, h, DW_R_BARRA, g_th->bar, accent, 6, alpha);
}

/* pannello opaco con il bordo chiaro in alto, che segue la curva degli angoli */
static void draw_pannello(int x, int y, int w, int h)
{
	uig_tondo(x, y, w, h - DW_R_FIN, DW_R_FIN, g_th->panel_edge, 255);
	uig_tondo(x, y + 4, w, h - 4, DW_R_FIN, g_th->panel, 255);
}

/* finestra: fondo scurito dietro, pannello */
static void draw_window(int x, int y, int w, int h)
{
	uig_rect(0, 0, UIG_W, UIG_H, g_th->dim, g_th->dim_a);
	draw_pannello(x, y, w, h);
}

static item_t *add_item(category_t *c, int icon, const char *title, const char *sub, int status, int action, int arg)
{
	if (c->n >= MAX_ITEMS)
		return NULL;
	item_t *it = &c->items[c->n++];
	snprintf(it->title, sizeof(it->title), "%s", title);
	snprintf(it->sub, sizeof(it->sub), "%s", sub);
	it->icon = icon;
	it->status = status;
	it->action = action;
	it->arg = arg;
	it->chiave = ((uint32_t)action + 1u) << 16 | ((uint32_t)arg & 0xffffu); /* le PS5 la cambiano: build_model */
	return it;
}

/* Nome della rete Wi-Fi (SSID) a cui è collegata la PSVITA, con i caratteri di controllo
 * cambiati in '?' ("" = non collegata o nome non letto). Lo usa solo il pannello del menu in
 * gioco ("Wi-Fi: NOME", con uig_text: il nome così com'è). Si legge all'inizio della partita,
 * prima dello stream, e col comando di prova menuprev (anteprima del menu fuori dal gioco): mai
 * nel ciclo dello stream né in quello dell'XMB (fino al 2026-12-10 net_poll lo rileggeva ogni
 * 10 s per la voce PSVITA > Wi-Fi, tolta). Fuori casa è il nome dell'hotspot. Dato personale:
 * a schermo sì, nel registro mai. */
static char g_net_name[SCE_NETCTL_INFO_SSID_LEN_MAX + 1];
static unsigned g_net_name_gen;   /* cambia con il nome: il menu in gioco rifà il taglio */
#if DW_STRUMENTI
/* "retefinta NOME" dal PC: con il Wi-Fi collegato si vede questo nome al posto di quello vero, per le foto pubbliche (quello
 * di un hotspot può contenere il nome di una persona). "retefinta" da solo torna al nome vero. */
static char g_rete_finta[40];
#endif

/* st: stato di sceNetCtl appena letto; il nome si chiede solo con la rete collegata */
static void net_name_refresh(int st)
{
	char name[sizeof(g_net_name)];
	name[0] = '\0';
	if (st == SCE_NETCTL_STATE_CONNECTED) {
		SceNetCtlInfo info;
		memset(&info, 0, sizeof(info));
		if (sceNetCtlInetGetInfo(SCE_NETCTL_INFO_GET_SSID, &info) >= 0) {
			info.ssid[SCE_NETCTL_INFO_SSID_LEN_MAX] = '\0';
			dw_text_printable(name, sizeof(name), info.ssid);
		}
#if DW_STRUMENTI
		if (g_rete_finta[0])
			dw_strlcpy(name, g_rete_finta, sizeof(name));
#endif
	}
	if (strcmp(name, g_net_name) != 0) {
		memcpy(g_net_name, name, sizeof(name));
		g_net_name_gen++;
		DW_LOGI("wifi: nome della rete %s", name[0] ? "letto" : "non disponibile"); /* il nome no */
	}
}

static const char *settings_sub(void); /* più sotto: misura il testo con le misure dell'XMB */

/* Voce Aggiornamenti (piano_tappa6.md, S1): sottotitolo e pallino, dalla stessa funzione che sceglie la finestra. Lo stato
 * si rilegge dalla memory card solo quando può essere cambiato, mai a ogni fotogramma. */
static struct {
	unsigned cambi;         /* dwo_cambi() dell'ultima lettura */
	uint64_t conto_ms;      /* ultima volta che si sono contate le 24 ore di "è la più recente" */
	bool vale;              /* disco è buono */
	dw_ota_ricorda ricorda; /* copia di ricorda.txt, solo da leggere: chi lo cambia lo rilegge (dwo_ricorda_leggi) */
	dw_ota_disco disco;     /* punta a ricorda */
	char sotto[112];
	bool pallino;
	uint32_t serie;         /* versione di cui parla la pagina (dw_ota_scelta.serie), 0 = nessuna */
} VO;

static void ota_voce_scrivi(void)
{
	VO.conto_ms = dw_time_ms();
	VO.disco.ora = dw_clock_now_unix();
	const dw_ota_scelta e = dw_ota_scegli(&VO.disco);
	ott_sottotitolo(VO.sotto, sizeof(VO.sotto), lng_lingua(), &e, DW_VERSIONE);
	VO.pallino = e.pallino;
	VO.serie = e.serie;
}

/* Prima del ciclo del menu e ogni volta che lo stato è cambiato per mano di questo file (pagina, controllo automatico) */
static void ota_voce_rileggi(void)
{
	VO.cambi = dwo_cambi();
	dwo_ricorda_leggi(&VO.ricorda);
	VO.vale = dwo_situazione(&VO.disco, &VO.ricorda, false);
	if (VO.vale)
		ota_voce_scrivi();
	else if (!VO.sotto[0]) /* memoria insufficiente: almeno la versione */
		ott_componi(VO.sotto, sizeof(VO.sotto), lng_lingua(), OTT_T_SOTTO_VERSIONE, DW_VERSIONE, NULL, 0, 0);
}

/* La lingua è cambiata, o può essere cambiata: X sulla voce Lingua, o il ritorno dalle Impostazioni di Sony. Quasi tutti i testi
 * si prendono a ogni fotogramma; qui si rifà il solo che si tiene in memoria, e la scelta arriva a Dreamware Update. */
static void lingua_cambia(void)
{
	lng_scegli(S.lingua);
	dwo_lingua_accorda(S.lingua);
	if (!VO.vale)
		VO.sotto[0] = '\0';
	ota_voce_rileggi();
}

/* Com'è messa l'apertura automatica (avvio_auto.h): si guarda all'avvio e quando si apre la sua voce, mai a ogni fotogramma */
static avv_stato g_apertura = AVV_ATTIVA;
static dw_blocco g_blocco;      /* la schermata di blocco di Sony in questa accensione, da dwboot.log (blocco_leggi) */
static bool g_blocco_aspetta;   /* richiesto di nuovo: si riprova al prossimo riavvio */

/* A ogni giro del ciclo del menu: di solito è un confronto */
static void ota_voce_passo(void)
{
	if (VO.cambi != dwo_cambi())
		ota_voce_rileggi();
	else if (VO.vale && dw_time_ms() - VO.conto_ms > 60000)
		ota_voce_scrivi();
}

#if DW_STRUMENTI
static char g_vetrina[32]; /* "vetrina NOME" dal PC: al posto delle PS5 vere una con questo nome */
#else
static const char g_vetrina[1] = "";
#endif

/* Il modello si ricostruisce a ogni frame dallo stato attuale. Quattro
 * categorie, ognuna un oggetto, e la sua icona dice cosa c'è sotto: le PS5
 * (Console), la partita che arriva sullo schermo (In gioco), la console in mano
 * (Vita), l'app stessa (Dreamware). Proposta e motivi: research_notes/Icone e
 * impostazioni. */
static void build_model(void)
{
	static const struct {
		int name; /* TX_* */
		int icon;
	} cats[N_CATS] = {{TX_CONSOLE, UIG_ICON_CONSOLE}, {TX_IN_GIOCO, UIG_ICON_GAME}, {TX_PSVITA, UIG_ICON_VITA},
	                  {TX_DREAMWARE, UIG_ICON_DREAMWARE}};
	for (int i = 0; i < N_CATS; i++) {
		g_cat[i].name = TXT(cats[i].name);
		g_cat[i].icon = cats[i].icon;
		g_cat[i].n = 0;
		g_cat[i].pallino = false;
	}
	/* Console: prima le PS5 (indice della voce = indice della console, come vuole
	 * register_*), poi aggiungerne una e l'ID account. Cercarle subito: triangolo
	 * (l'elenco si aggiorna comunque da solo). "Registra di nuovo" non è una voce:
	 * si offre quando la PS5 rifiuta la connessione (offer_reregister). */
	category_t *c = &g_cat[0];
	cons_lock();
	for (int i = 0; i < C.n && !g_vetrina[0]; i++) {
		const console_t *k = &C.c[i];
		char sub[112];
		const char *st = k->state == ST_READY ? TXT(TX_ACCESA) : k->state == ST_STANDBY ? TXT(TX_A_RIPOSO) : TXT(TX_NON_TROVATA);
		int status = k->state == ST_READY ? 1 : k->state == ST_STANDBY ? 2 : 4;
		if (k->registered) {
			dwt_componi(sub, sizeof(sub), TXT(TX_REGISTRATA), (dwt_valori){.s = {st, k->addr[0] ? " · " : "", k->addr}});
			item_t *it = add_item(c, UIG_IT_PS5, k->name, sub, status, ACT_CONNECT, i);
			if (it)
				it->chiave = chiave_ps5(k->host_id);
		} else {
			dwt_componi(sub, sizeof(sub), TXT(TX_DA_REGISTRARE), (dwt_valori){.s = {st, k->addr}});
			item_t *it = add_item(c, UIG_IT_PS5, k->name, sub, 3, ACT_REGISTER, i);
			if (it)
				it->chiave = chiave_ps5(k->host_id);
		}
	}
	cons_unlock();
	if (g_vetrina[0]) { /* prove dal PC: una PS5 d'esempio per le foto del README; X non fa niente */
		char sub[112];
		dwt_componi(sub, sizeof(sub), TXT(TX_REGISTRATA), (dwt_valori){.s = {TXT(TX_ACCESA), " · ", "192.168.1.20"}});
		add_item(c, UIG_IT_PS5, g_vetrina, sub, 1, ACT_NONE, 0);
	}
	add_item(c, UIG_IT_ADD_PS5, TXT(TX_AGGIUNGI_UNA_PS5), TXT(TX_LA_CERCA_IN_RETE_POI_IL_PIN), 0,
	         ACT_NEW_CONSOLE, 0);
	{
		/* Account PSN: accesso con il telefono (QR + codice) per giocare fuori casa; l'ID
		 * account scritto a mano resta come ripiego dentro la voce */
		dwp_state ps = dwp_get_state();
		const char *sub = ps == DWP_LINKED     ? (dwp_refresh_busy() ? TXT(TX_COLLEGATO_CONTROLLO_L_ACCESSO)
		                                                             : TXT(TX_COLLEGATO_SI_GIOCA_ANCHE_FUORI))
		                  : ps == DWP_REJECTED ? SGT_TESTI[SGT_PSN_DA_RIFARE][lng_lingua()]
		                  : ps == DWP_CHIUSO
		                      ? SGT_TESTI[dwp_perche() == SGR_ROVINATO || dwp_perche() == SGR_CHIAVE_PERSA ? SGT_PSN_DA_RIFARE
		                                                                                                   : SGT_PSN_CHIUSO][lng_lingua()]
		                      : TXT(TX_NON_COLLEGATO_SERVE_PER_GIOCARE);
		add_item(c, UIG_IT_ACCOUNT, TXT(TX_ACCOUNT_PSN), sub, 0, ACT_ACCOUNT, 0);
	}

	/* In gioco: come arriva la partita e cosa le mandiamo (microfono, tasti dorsali) */
	c = &g_cat[1];
	add_item(c, UIG_IT_QUALITY, TXT(TX_QUALITA_VIDEO), TXT(k_quality[S.quality].sub), 0, ACT_QUALITY, 0);
	add_item(c, UIG_IT_TEARING, TXT(TX_IMMAGINE_SENZA_TEARING),
	         S.vsync ? TXT(TX_SI_CIRCA_8_MS_IN_PIU) : TXT(TX_NO_LATENZA_MINIMA_A_VOLTE), 0, ACT_VSYNC, 0);
	add_item(c, UIG_IT_STATS, TXT(TX_STATISTICHE_A_SCHERMO), S.stats ? TXT(TX_SI_FPS_DATI_FRAME_PERSI_WI_FI) : TXT(TX_NO), 0,
	         ACT_STATS, 0);
	add_item(c, S.mic ? UIG_IT_MIC : UIG_IT_MIC_OFF, TXT(TX_MICROFONO),
	         S.mic ? TXT(TX_SI_TI_SENTONO_NELLA_CHAT_DELLA) : TXT(TX_NO_LA_PS5_NON_TI_SENTE),
	         0, ACT_MIC, 0);
	{
		char thr[112];
		dwt_componi(thr, sizeof(thr), TXT(TX_LIVELLO_SU_PIU_ALTA_SERVE_UNA), (dwt_valori){.n = {S.mic_thr, DW_VOICE_THR_LEVELS}});
		/* stessa icona della voce sopra: acceso o barrato, mai due stati diversi vicini */
		add_item(c, S.mic ? UIG_IT_MIC : UIG_IT_MIC_OFF, TXT(TX_SOGLIA_DEL_MICROFONO), thr, 0, ACT_MIC_THR, 0);
	}
	{
		/* "in alto" solo con le zone di serie (che stanno lì) */
		const char *dz = zones_default() ? TXT(TX_DIETRO_IN_ALTO) : TXT(TX_TOUCH_POSTERIORE);
		char sw[112];
		if (S.swap_lr)
			dwt_componi(sw, sizeof(sw), TXT(TX_ALTERNATIVO_L_E_R_L1_E_R1_L2_E), (dwt_valori){.s = {dz}});
		else
			dwt_componi(sw, sizeof(sw), TXT(TX_PREDEFINITO_L_E_R_L2_E_R2_L1_E), (dwt_valori){.s = {dz}});
		add_item(c, UIG_IT_SWAP, TXT(TX_TASTI_DORSALI), sw, 0, ACT_SWAP_LR, 0);
		add_item(c, UIG_IT_REAR, TXT(TX_TOUCH_POSTERIORE_2),
		         zones_default() ? TXT(TX_PREDEFINITO_ZONE_IN_ALTO_A) : TXT(TX_ZONE_SPOSTATE_PER_CAMBIARLE_O), 0,
		         ACT_ZONES, 0);
	}

	/* Vita: la console in mano; spegnerla per prima, si fa ogni giorno. Voci 0 Spegni, 1 Riavvia,
	 * 2 Luminosità, 3 Impostazioni della PSVITA ("sel 2 N" dal PC): la voce Wi-Fi è stata tolta il
	 * 2026-12-10 (nessun indirizzo apre l'elenco delle reti; il Wi-Fi si cambia dalle Impostazioni) */
	c = &g_cat[2];
	add_item(c, UIG_IT_POWER, TXT(TX_SPEGNI_LA_PSVITA), TXT(TX_SI_SPEGNE_DEL_TUTTO), 0, ACT_POWEROFF, 0);
	add_item(c, UIG_IT_RESTART, TXT(TX_RIAVVIA_LA_PSVITA), TXT(TX_SI_SPEGNE_E_SI_RIACCENDE), 0, ACT_REBOOT, 0);
	char bri[64];
	if (g_bright_level > 0)
		dwt_componi(bri, sizeof(bri), TXT(TX_LIVELLO_SU_10), (dwt_valori){.n = {g_bright_level}});
	else
		snprintf(bri, sizeof(bri), "%s", TXT(TX_LO_SCHERMO_DELLA_PSVITA));
	add_item(c, UIG_IT_BRIGHT, TXT(TX_LUMINOSITA), bri, 0, ACT_BRIGHT, 0);
	add_item(c, UIG_IT_GEAR, TXT(TX_IMPOSTAZIONI_DELLA_PSVITA), settings_sub(), 0, ACT_SYSTEM_SETTINGS, 0);

	/* Dreamware: l'app, come suona e si muove, i suoi aggiornamenti e chi l'ha fatta. Voci 0 Tema, 1 Lingua, 2 Suoni,
	 * 3 Sfondo, 4 Aggiornamenti ("sel 3 N" dal PC); poi Controllo automatico, solo se questa build ha un canale da cui
	 * aggiornarsi, Apertura automatica, solo finché non è attiva, Blocco della PSVITA, solo se quello di Sony non si è tolto,
	 * Tasto PS, solo se dwps è stato saltato, Cancella i miei dati, Licenza e Crediti
	 * (le ultime tre, quindi, si spostano) */
	c = &g_cat[3];
	char th[96];
	snprintf(th, sizeof(th), "%s: %s", TXT(g_th->name), TXT(g_th->sub));
	add_item(c, UIG_IT_ANIM, TXT(TX_TEMA), th, 0, ACT_THEME, 0);
	add_item(c, UIG_IT_LINGUA, TXT(TX_LINGUA_LANGUAGE), TXT(S.lingua == DWT_AUTO ? TX_AUTOMATICA_ITALIANO_COME_LA : TX_ITALIANO), 0,
	         ACT_LINGUA, 0);
	add_item(c, S.sounds ? UIG_IT_SOUND : UIG_IT_SOUND_OFF, TXT(TX_SUONI_DEI_MENU), S.sounds ? TXT(TX_SI) : TXT(TX_NO), 0, ACT_SOUNDS, 0);
	add_item(c, UIG_IT_ANIM, TXT(TX_SFONDO_ANIMATO), S.animated ? TXT(TX_SI_IL_MOTIVO_DELLO_SFONDO) : TXT(TX_NO), 0,
	         ACT_ANIMATED, 0);
	c->pallino = VO.pallino;
	add_item(c, UIG_IT_VERSION, ott_testo(lng_lingua(), OTT_T_AGGIORNAMENTI), VO.sotto, VO.pallino ? 2 : 0, ACT_OTA, 0);
	if (dwo_rete_possibile())
		add_item(c, UIG_IT_SEARCH, ott_testo(lng_lingua(), OTT_T_AUTO), ott_testo(lng_lingua(), S.ota_auto ? OTT_T_AUTO_SI : OTT_T_AUTO_NO),
		         0, ACT_OTA_AUTO, 0);
	if (g_apertura != AVV_ATTIVA) /* attiva non c'è: per spegnerla niente voce (decisione dell'utente, 2026-12-08) */
		add_item(c, UIG_IT_AUTOSTART, ott_testo(lng_lingua(), OTT_T_AP_VOCE), ott_testo(lng_lingua(), ott_apertura_sotto(g_apertura)), 0,
		         ACT_APERTURA, 0);
	if (ott_blocco_voce(g_blocco))
		add_item(c, UIG_IT_RESTART, ott_testo(lng_lingua(), OTT_T_BL_VOCE),
		         ott_testo(lng_lingua(), g_blocco_aspetta ? OTT_T_BL_SOTTO_ASPETTA : OTT_T_BL_SOTTO_NO), 0, ACT_BLOCCO, 0);
	if (g_ps_plugin_blocked)
		add_item(c, UIG_IT_RESTART, ott_testo(lng_lingua(), OTT_T_PS_VOCE), ott_testo(lng_lingua(), OTT_T_PS_SOTTO), 0, ACT_PS_RIPROVA, 0);
	add_item(c, UIG_IT_REKEY, SGT_TESTI[SGT_VOCE][lng_lingua()], SGT_TESTI[SGT_VOCE_SOTTO][lng_lingua()], 0, ACT_CANCELLA, 0);
	add_item(c, UIG_IT_LICENSE, ott_testo(lng_lingua(), OTT_T_LICENZA), ott_testo(lng_lingua(), OTT_T_LIC_SOTTO), 0, ACT_LICENSE, 0);
	add_item(c, UIG_IT_CREDITS, TXT(TX_CREDITI), TXT(TX_COMPONENTI_DI_TERZI_VEDI_THIRD), 0, ACT_CREDITS, 0); /* X 20 volte: LiveArea */
	for (int i = 0; i < N_CATS; i++)
		lista_voci(i);
}

/* ------------------------------------------------------------ disegno */

/* Le misure sono in dw/misure.h, raggi degli angoli compresi; il movimento del menu in dw/lista.h */

static struct {
	uint64_t t0;
	int net_state; /* ultimo stato di sceNetCtl (-1 = non letto) */
	int net_rssi;  /* segnale Wi-Fi in % (-1 = non letto) */
	/* schermata di blocco di Dreamware (all'accensione e al risveglio): X tre
	 * volte o tre tocchi sullo schermo */
	bool lock;
#if DW_STRUMENTI
	bool menu_preview; /* prove dal PC: il menu in gioco sopra l'XMB, per le catture */
#endif
	unsigned lock_taps;
	uint64_t lock_last_ms;
	uint64_t unlock_ms; /* sblocco: per UNLOCK_GUARD_MS X e tocchi non aprono niente */
} V = {.net_state = -1, .net_rssi = -1};
static int g_wifi_x = DW_SCHERMO_W; /* dove comincia in alto il gruppo del Wi-Fi (draw_top): la voce accanto all'ora si ferma prima */

static float clampf(float v, float lo, float hi)
{
	return v < lo ? lo : v > hi ? hi : v;
}

/* ------------------------------------------------------------ popup rapidi
 * Un messaggio breve sulla fascia in basso, al posto dei suggerimenti (che intanto si
 * dissolvono): non copre mai l'elenco né le finestre. Sale dal fondo con una dissolvenza
 * (tempi e durata in dw/toast.h, legati al tempo dei frame). Tre tipi, con l'icona e la
 * striscia del loro colore:
 *   riuscito     = quello che si è chiesto è fatto (PS5 messa in riposo, ID salvato);
 *   avviso       = non è andata come chiesto, o manca qualcosa (Wi-Fi, account, errori);
 *   informazione = uno stato o un consiglio, niente di sbagliato (annullata, scegli...).
 * I messaggi degli aggiornamenti (toast_centro) escono poco più grandi e al centro dello
 * schermo: arrivano da soli, senza che l'utente abbia chiesto niente. */
enum { TOAST_OK, TOAST_WARN, TOAST_INFO };

#define TOAST_H 36              /* una riga: dentro la fascia da 44 px, 4 px d'aria sopra e sotto */
#define TOAST_H2 58             /* due righe (testi lunghi, di solito mai): sporge sopra la fascia */
#define TOAST_GAP 4             /* dal fondo dello schermo */
#define TOAST_MAX_W (UIG_W - 96) /* margini di 48 px come la barra in alto e i suggerimenti */
#define TOAST_PAD 62            /* striscia, icona e margini attorno al testo */
#define TOAST_RISE 12           /* px dello scorrimento in entrata e in uscita */
/* al centro: sotto la barra della voce scelta, in colonna con lei (dw_msg_rett) */
#define TOAST_C_MAX_W DW_MSG_MAX_W
#define TOAST_C_PAD 76
#define TOAST_STALE_MS 10000    /* chiesto e mai disegnato da tanto (in gioco): non si mostra più */

typedef struct {
	char text[128];
	char l1[128], l2[128]; /* righe (l2 vuota con una riga sola) */
	int kind, lines, tw;   /* tipo, righe, larghezza del testo (lines 0 = da misurare) */
	bool centro;           /* al centro dello schermo e più grande */
} toast_msg_t;

static struct {
	toast_msg_t cur, old;  /* in vista, e quello che lascia il posto (cambio senza scatti) */
	toast_msg_t dopo;      /* messaggio al centro a cui un popup in basso ha preso il posto: torna intero nel menu */
	int old_w, old_h;      /* misura del pannello all'inizio del cambio */
	dw_toast_anim anim;
	uint64_t asked_ms;     /* chiamata di toast() */
	uint64_t shown_ms;     /* primo frame disegnato (0 = non ancora): i tempi partono da qui */
	float level;           /* visibilità dell'ultimo frame disegnato (0 = niente in vista) */
	uint64_t level_ms;     /* quando: senza frame da un po' (partita) non è più in vista */
	float last_old_a, last_new_a;
	int last_x, last_y, last_w, last_h; /* posto e misura dell'ultimo frame disegnato */
} T;
#if DW_STRUMENTI
static int g_toast_fermo = -1; /* prove dal PC ("toastfermo MS"): animazione ferma a MS (-1 = no) */
#endif

/* visibilità del popup sullo schermo adesso (quella dell'ultimo frame, se è recente) */
static float toast_level(void)
{
	return dw_time_ms() - T.level_ms < 200 ? T.level : 0.0f;
}

/* Senza la riga nel registro: solo per un testo con il nome di una PS5, che lì si scrive con dw_log_nome */
static void toast_muto(int kind, const char *msg, bool centro)
{
	/* un popup ancora da disegnare si sostituisce e basta; uno in vista lascia il posto */
	bool pending = T.cur.text[0] && !T.shown_ms;
	if (!pending) {
		float lv = toast_level();
		T.anim.swap = T.cur.text[0] && lv > 0.01f && T.cur.centro == centro; /* altro posto: si ricomincia */
		T.anim.vis0 = T.anim.swap ? lv : 0.0f;
		if (T.anim.swap) {
			/* a metà di un altro cambio resta quello che si vede di più */
			T.old = T.last_new_a < T.last_old_a ? T.old : T.cur;
			T.old_w = T.last_w;
			T.old_h = T.last_h;
		}
	}
	if (!centro && T.cur.centro && T.cur.text[0] &&
	    (!T.shown_ms || dw_time_ms() - T.shown_ms + DW_TOAST_OUT_MS < T.anim.hold_ms))
		T.dopo = T.cur; /* non ancora letto tutto */
	if (T.cur.centro != centro)
		T.level = 0.0f; /* il livello era di un popup in un altro posto: la fascia in basso non c'entra */
	memset(&T.cur, 0, sizeof(T.cur));
	snprintf(T.cur.text, sizeof(T.cur.text), "%s", msg);
	T.cur.kind = kind;
	T.cur.centro = centro;
	T.asked_ms = dw_time_ms();
	T.shown_ms = 0;
	/* quelli al centro (aggiornamenti) restano il doppio: nelle prove a 5 s non si riuscivano a leggere; un tocco li
	 * chiude prima */
	T.anim.hold_ms = dw_toast_hold_ms(msg) * (centro ? 2 : 1);
}

static void toast_in(int kind, const char *msg, bool centro)
{
	toast_muto(kind, msg, centro);
	DW_LOGI("ui: %s", msg);
}

static void toast(int kind, const char *msg) { toast_in(kind, msg, false); }

static void toast_centro(int kind, const char *msg) { toast_in(kind, msg, true); }

/* Testo con i simboli veri dei tasti: {X} croce, {O} cerchio, {+} frecce,
 * {#} quadrato, {^} triangolo; {V} / {v} casella spuntata / vuota. */
static int hint_icon(char c)
{
	return c == 'X'   ? UIG_ICON_BTN_CROSS
	       : c == 'O' ? UIG_ICON_BTN_CIRCLE
	       : c == '+' ? UIG_ICON_BTN_DPAD
	       : c == '#' ? UIG_ICON_BTN_SQUARE
	       : c == '^' ? UIG_ICON_BTN_TRIANGLE
	       : c == 'V' ? UIG_ICON_CHECK_ON
	       : c == 'v' ? UIG_ICON_CHECK_OFF
	                  : -1;
}

#define HINT_ICON_W 24 /* posto di un simbolo: 18 px più il margine */

/* colore di un simbolo: i tasti nei colori della prima PlayStation, il resto
 * (frecce, caselle) come il testo */
static bool g_on_band; /* si disegna sulla fascia in basso (o su un pulsante): simboli per fondi scuri */
static int g_search_hint_x = -1; /* "{^} cerca le PS5" sulla fascia (zona del tocco; -1 = non si tocca) */
static bool g_glyph_plain; /* sulla barra di selezione: simboli del colore del testo */

static uint32_t hint_color(char c, uint32_t text)
{
	if (g_glyph_plain && (c == 'X' || c == 'O' || c == '^' || c == '#'))
		return text;
	const uint32_t *g = g_on_band ? g_th->band_glyph : g_th->glyph;
	return c == 'X' ? g[0] : c == 'O' ? g[1] : c == '^' ? g[2] : c == '#' ? g[3] : text;
}

static int hint_run(int fid, int x, int y, const char *s, uint32_t color, unsigned a, bool draw)
{
	static const int px[UIG_F_COUNT] = {22, 25, 25, 16, 17, 34, 104, 21}; /* come in uig_init */
	fnt_face *f = uig_font(fid);
	int mid = (int)(px[fid] * 0.36f + 0.5f); /* metà dell'altezza delle maiuscole sopra la riga */
	char seg[160];
	size_t n = 0;
	int cx = x;
	for (const char *p = s;; p++) {
		bool tok = p[0] == '{' && p[1] && p[2] == '}' && hint_icon(p[1]) >= 0;
		if (*p == '\0' || tok || n + 1 >= sizeof(seg)) {
			seg[n] = '\0';
			if (n) {
				if (draw)
					uig_text(f, cx, y, seg, color, a);
				cx += uig_text_width(f, seg);
			}
			n = 0;
			if (*p == '\0')
				break;
			if (tok) {
				if (draw)
					uig_icon(hint_icon(p[1]), (float)(cx + HINT_ICON_W / 2 - 1), (float)(y - mid), 30, hint_color(p[1], color), a);
				cx += HINT_ICON_W;
				p += 2;
				continue;
			}
		}
		seg[n++] = *p;
	}
	return cx - x;
}

static int hint_width(int fid, const char *s)
{
	return hint_run(fid, 0, 0, s, 0, 0, false);
}

static void draw_hint(int fid, int x, int y, const char *s, uint32_t color, unsigned a)
{
	hint_run(fid, x, y, s, color, a, true);
}

/* Sottotitolo di "Impostazioni della PSVITA": il Wi-Fi nominato per primo, perché dal
 * 2026-12-10 si cambia solo da lì (voce Wi-Fi tolta). Misurato una volta per lingua come lo disegna l'XMB
 * (draw_hint nel font dei sottotitoli, che non cambia col tema); se non sta nella barra di
 * selezione, la versione senza "e altro". Stima dalle catture: ~410 px su DW_XMB_TESTO_W (506). */
static const char *settings_sub(void)
{
	static const char *full, *sub; /* full: il testo misurato, uno per lingua */
	if (full != TXT(TX_WI_FI_CUFFIE_BLUETOOTH_PIU)) {
		full = TXT(TX_WI_FI_CUFFIE_BLUETOOTH_PIU);
		int w = hint_width(UIG_F_SUB, full);
		sub = w <= DW_XMB_TESTO_W ? full : TXT(TX_WI_FI_CUFFIE_BLUETOOTH_PIU_2);
		DW_LOGI("ui: sottotitolo di Impostazioni della PSVITA: %d px su %d, %s", w, DW_XMB_TESTO_W,
		        sub == full ? "intero" : "senza \"e altro\"");
	}
	return sub;
}

#if DW_STRUMENTI
/* solo per le prove degli avvisi, dal PC: "batt N [c]" = batteria finta al N% (0 = vera; c = in
 * carica), "netfake N" = stato del Wi-Fi finto nella barra in alto (-1 = vero; 0 staccato, 1 in
 * collegamento) */
static int g_bat_fake;
static bool g_bat_fake_chg;
static int g_net_fake = -1;
#endif

/* icona della batteria: contorno, piolo e riempimento secondo la carica (verde in carica,
 * giallo sotto il 20%, rosso sotto il 10%) */
static void draw_battery(int x, int y, int pct, bool charging)
{
	const int w = 32, h = 16, t = 2; /* barra in alto più grande (richiesta dell'utente) */
	/* contorno con gli angoli smussati: i lati si fermano un pixel prima dell'angolo */
	uig_rect(x + 1, y, w - 2, t, WHITE, 230);
	uig_rect(x + 1, y + h - t, w - 2, t, WHITE, 230);
	uig_rect(x, y + 1, t, h - 2, WHITE, 230);
	uig_rect(x + w - t, y + 1, t, h - 2, WHITE, 230);
	uig_tondo(x + w, y + 5, 3, h - 10, 1, WHITE, 230); /* piolo */
	int fw = (w - 2 * t - 2) * (pct < 0 ? 0 : pct > 100 ? 100 : pct) / 100;
	uint32_t fc = charging ? g_th->ok : pct <= 10 ? g_th->danger : pct <= 20 ? g_th->warn : WHITE;
	if (fw > 0)
		uig_tondo(x + t + 1, y + t + 1, fw, h - 2 * t - 2, 1, fc, 255);
}

/* "20:05"; in inglese "8:05 PM" se la PSVITA è su 12 ore */
static void ora_testo(char *out, size_t cap, const SceDateTime *clk)
{
	char n[12];
	bool pm;
	if (dwt_ora(n, sizeof(n), lng_dodici(), clk->hour, clk->minute, &pm))
		dwt_componi(out, cap, TXT(pm ? TX_ORA_PM : TX_ORA_AM), (dwt_valori){.s = {n}});
	else
		snprintf(out, cap, "%s", n);
}

static int menu_text_width(void *user, const char *t); /* più sotto: la larghezza per dw_text_fit */

static void draw_top(void)
{
	fnt_face *f = uig_font(UIG_F_STATUS);
	const int base = 42; /* riga di base dei testi della barra */
	int bat = scePowerGetBatteryLifePercent();
	bool charging = scePowerIsBatteryCharging() != 0;
	int net = V.net_state;
#if DW_STRUMENTI
	if (g_bat_fake > 0) {
		bat = g_bat_fake;
		charging = g_bat_fake_chg;
	}
	if (g_net_fake >= 0)
		net = g_net_fake;
#endif
	bat = bat >= 0 && bat <= 100 ? bat : 0;
	char pct[16], clock[16] = "";
	snprintf(pct, sizeof(pct), "%d%%", bat);
	SceDateTime clk;
	if (sceRtcGetCurrentClockLocalTime(&clk) >= 0)
		ora_testo(clock, sizeof(clock), &clk);
	/* da destra: percentuale, icona della batteria, orologio, Wi-Fi */
	int xp = UIG_W - DW_XMB_DESTRA - uig_text_width(f, pct);
	uig_text(f, xp, base, pct, WHITE, 230);
	const int gap = DW_XMB_GRUPPI; /* stesso spazio fra Wi-Fi e ora e fra ora e batteria */
	int xb = xp - 7 - 35; /* la percentuale vicina all'icona (larga 32 + 3 di piolo) */
	draw_battery(xb, base - 16, bat, charging);
	int xl = xb; /* bordo sinistro del gruppo della batteria */
	if (charging) { /* in carica: fulmine giallo (del logo della PS1) accanto all'icona */
		uig_icon(UIG_ICON_BOLT, (float)(xb - 12), (float)(base - 8), 30, g_th->accent[2], 255);
		xl = xb - 20;
	}
	int xr = xl - gap - uig_text_width(f, clock);
	uig_text(f, xr, base, clock, WHITE, 230);
	draw_chips_sized(DW_XMB_SINISTRA, base - 14, (int)lroundf(g_lista.cat_pos), 12); /* la categoria in cui si è */
	if (net == SCE_NETCTL_STATE_CONNECTED) {
		/* tacche del segnale, come sui telefoni: 4 sopra il 75%, 1 sotto il 25% */
		int bars = V.net_rssi < 0 ? 4 : V.net_rssi > 75 ? 4 : V.net_rssi > 50 ? 3 : V.net_rssi > 25 ? 2 : 1;
		int bx = xr - gap - (3 * 7 + 5); /* le 4 tacche sono larghe 26 */
		for (int i = 0; i < 4; i++) {
			int h = 6 + i * 4;
			uig_tondo(bx + i * 7, base - h, 5, h, 1, WHITE, i < bars ? 230 : 70);
		}
		g_wifi_x = bx;
		/* nome della rete a sinistra delle tacche (richiesta dell'utente, 2026-12-12), tagliato con "…": rifatto solo quando
		 * cambia. Lo legge net_name_refresh quando la rete si collega o cambia, mai qui */
		static char nome[96];
		static unsigned nome_gen = ~0u;
		fnt_face *fs = f; /* lo stesso carattere dell'ora e della batteria (richiesta dell'utente, 2026-12-15) */
		if (nome_gen != g_net_name_gen) {
			nome_gen = g_net_name_gen;
			nome[0] = '\0';
			if (g_net_name[0])
				dw_text_fit(nome, sizeof(nome), g_net_name, DW_XMB_RETE_W, menu_text_width, fs);
		}
		if (nome[0]) {
			g_wifi_x = bx - DW_XMB_RETE_ARIA - uig_text_width(fs, nome);
			uig_text(fs, g_wifi_x, base, nome, WHITE, 230); /* poggia sulla riga delle tacche e dell'ora */
		}
	} else {
		const char *w = net == SCE_NETCTL_STATE_CONNECTING || net == SCE_NETCTL_STATE_FINALIZING
		                    ? TXT(TX_WI_FI_COLLEGAMENTO)
		                    : TXT(TX_WI_FI_NON_COLLEGATO);
		g_wifi_x = xr - gap - uig_text_width(f, w);
		uig_text(f, g_wifi_x, base, w, g_th->warn_text, 255);
	}
}

/* Una voce: icona, pallino dello stato, nome e sottotitolo. barra = nei colori della barra; stretta da 0 a 1 = sale verso la
 * riga dell'ora lasciando il sottotitolo (dw_lista_riga) */
static void xmb_voce(const item_t *it, int base, unsigned a, bool barra, bool grassetto, float stretta)
{
	const uint32_t tc = barra ? g_th->bar_text : g_th->text_dim, sc = barra ? g_th->bar_sub : SUBTLE;
	const uint32_t st[5] = {0, g_th->ok, g_th->standby, g_th->offline, g_th->offline}; /* accesa, a riposo, da registrare, non trovata */
	const int ix = DW_XMB_X + 18, iy = base - 4 - (int)lroundf(2.0f * stretta); /* icona centrata sulle due righe di testo */
	uig_icon(it->icon, (float)ix, (float)iy, 40, tc, a);
	if (it->status > 0 && it->status < 5)
		uig_icon(UIG_ICON_DISC, (float)(ix + UIG_IT_DOT_X), (float)(iy + UIG_IT_DOT_Y), 30, st[it->status], a);
	fnt_face *ft = uig_font(grassetto ? UIG_F_TITLE_B : UIG_F_TITLE);
	const char *nome = it->title;
	char corto[sizeof(it->title) + 4];
	if (stretta > 0.5f) { /* accanto all'ora: si ferma dove finisce la sua zona da toccare, prima del Wi-Fi */
		dw_text_fit(corto, sizeof(corto), it->title, dw_lista_alto_fine(g_wifi_x) - DW_XMB_TESTO_X, menu_text_width, ft);
		nome = corto;
	}
	uig_text(ft, DW_XMB_TESTO_X, base - 6 + (int)lroundf(9.0f * stretta), nome, tc, a);
	if (stretta < 0.4f) {
		g_glyph_plain = barra;
		draw_hint(UIG_F_SUB, DW_XMB_TESTO_X, base + 16, it->sub, sc, (unsigned)lroundf((float)a * (1.0f - 2.5f * stretta)));
		g_glyph_plain = false;
	}
}

/* Menu come la PS3 (piano dell'interfaccia, sezione 3): la barra della voce scelta non si muove mai, scorrono le voci. Prima le
 * righe fuori dalla barra (sotto, ritagliate fra la barra e la fascia; sopra la fila delle categorie, in trasparenza), poi la
 * barra, poi dentro la barra le stesse righe nei suoi colori, con un solo ritaglio. */
static void draw_xmb(void)
{
	fnt_face *fl = uig_font(UIG_F_LABEL);
	/* categorie */
	for (int i = 0; i < N_CATS; i++) {
		float off = (float)i - g_lista.cat_pos;
		float near = clampf(1.0f - fabsf(off), 0.0f, 1.0f);
		int size = (int)(DW_XMB_ICONA * (0.62f + 0.38f * near));
		int cx = DW_XMB_CAT_X + (int)(off * DW_XMB_CAT_PASSO) + (int)g_lista.mx.p; /* + fine corsa elastico */
		if (cx < -DW_XMB_ICONA || cx > UIG_W + DW_XMB_ICONA)
			continue;
		/* icone piene nel colore della categoria; quella scelta prende il colore del testo */
		uig_icon(g_cat[i].icon, (float)cx, (float)DW_XMB_FILA, (float)size, uig_mix(cat_accent(i), WHITE, near), 255);
		if (g_cat[i].pallino) /* lo stesso della voce; fuori dalla curva della D, in alto a destra */
			uig_icon(UIG_ICON_DISC, (float)cx + 0.32f * (float)size, (float)DW_XMB_FILA - 0.32f * (float)size, 30, g_th->standby, 255);
		if (near > 0.05f) {
			int lw = uig_text_width(fl, g_cat[i].name), lx = cx - lw / 2;
			uig_text(fl, lx, DW_XMB_NOME, g_cat[i].name, WHITE, (unsigned)(255 * near));
			uig_tondo(lx, DW_XMB_NOME + 8, lw, 4, 2, cat_accent(i), (unsigned)(255 * near)); /* tacca del colore della categoria */
		}
	}
	/* voci della categoria più vicina */
	float fade;
	const int ci = dw_lista_cat_vista(&g_lista, &fade);
	const category_t *c = &g_cat[ci];
	const unsigned a = (unsigned)(255 * fade);
	if (a > 0 && c->n > 0) {
		/* prima le voci sopra la fila, senza ritaglio; poi quelle sotto, con un ritaglio solo fra la barra e la fascia */
		for (int sotto = 0; sotto < 2; sotto++) {
			if (sotto)
				uig_clip(0, DW_XMB_BARRA_Y, UIG_W, DW_XMB_FASCIA);
			for (int j = 0; j < c->n; j++) {
				dw_lista_riga r;
				if (!dw_lista_posto(&g_lista, ci, j, g_th->sopra, &r) || r.sopra == (sotto != 0))
					continue;
				if (ci == g_lista.cat && g_lista.premuta == j) { /* il dito sopra una voce che non è quella scelta */
					const bool alto = r.stretta > 0.5f;
					uig_tondo(DW_XMB_BARRA_X, r.base - DW_XMB_SU + (alto ? 4 : 0),
					          alto ? dw_lista_alto_fine(g_wifi_x) - DW_XMB_BARRA_X : DW_XMB_BARRA_W, alto ? 50 : DW_XMB_BARRA_H,
					          DW_R_BARRA, g_th->bar, (unsigned)lroundf((float)a * 0.28f));
				}
				xmb_voce(&c->items[j], r.base, (unsigned)lroundf((float)a * r.vede), false, false, r.stretta);
			}
		}
		uig_clip_off();
		draw_select_bar(DW_XMB_BARRA_X, DW_XMB_BARRA_Y, DW_XMB_BARRA_W, DW_XMB_BARRA_H, cat_accent(ci), a);
		/* dentro la barra i colori della barra: il cambio cade esatto sul bordo */
		uig_clip(DW_XMB_BARRA_X + 6, DW_XMB_BARRA_Y, DW_XMB_BARRA_X + DW_XMB_BARRA_W, DW_XMB_BARRA_Y + DW_XMB_BARRA_H);
		for (int j = 0; j < c->n; j++) {
			int base;
			if (dw_lista_in_barra(&g_lista, ci, j, &base))
				xmb_voce(&c->items[j], base, a, true, fabsf((float)j - g_lista.pos[ci]) <= 0.5f, 0.0f);
		}
		uig_clip_off();
	}
	uig_rect(0, DW_XMB_FASCIA, UIG_W, UIG_H - DW_XMB_FASCIA, g_th->bg.band, 255); /* la fascia copre la voce che sporge in basso */
	/* suggerimenti sulla fascia in basso; con un popup in vista gli lasciano il posto
	 * (dissolvenza con lo stesso andamento del popup, dal frame prima) */
	unsigned ha = (unsigned)lroundf(230.0f * (1.0f - dw_ease_out(T.cur.centro ? 0.0f : toast_level())));
	g_on_band = true;
	if (ha > 0)
		draw_hint(UIG_F_SMALL, DW_XMB_FASCIA_X, UIG_H - 18, TXT(TX_MUOVI_O_TOCCO_SCEGLI), g_th->band_text, ha);
	g_search_hint_x = -1; /* senza il suggerimento in vista niente tocco, neanche sul bordo */
	if (g_lista.cat == 0 && ha > 0) { /* a destra: si tocca anche */
		/* la scritta finisce sempre al margine destro, in tutte e due le lingue; quando comincia la ricerca il triangolo si
		 * sposta con la scritta più larga o più stretta (fino alla 1.5 restava fermo e "cerca le PS5" finiva prima) */
		const char *ht = C.searching && C.search_manual ? TXT(TX_RICERCA_IN_CORSO) : TXT(TX_CERCA_LE_PS5);
		int hx = DW_XMB_FASCIA_FINE - hint_width(UIG_F_SMALL, ht);
		draw_hint(UIG_F_SMALL, hx, UIG_H - 18, ht, g_th->band_text, ha);
		if (ha > 115)
			g_search_hint_x = hx; /* coperto dal popup non si tocca */
	}
	g_on_band = false;
}

/* colore e icona del tipo: verde dello stato "accesa", giallo degli avvisi, blu del logo */
static uint32_t toast_color(int kind)
{
	return kind == TOAST_OK ? g_th->ok : kind == TOAST_WARN ? g_th->warn : g_th->accent[0];
}

static int toast_icon(int kind)
{
	return kind == TOAST_OK ? UIG_ICON_NOTE_OK : kind == TOAST_WARN ? UIG_ICON_NOTE_WARN : UIG_ICON_NOTE_INFO;
}

static int toast_font(const toast_msg_t *m) { return m->centro ? UIG_F_LABEL : UIG_F_SUB; }

static int toast_pad(const toast_msg_t *m) { return m->centro ? TOAST_C_PAD : TOAST_PAD; }

/* Righe del testo: una sola se sta in TOAST_MAX_W (TOAST_C_MAX_W al centro), altrimenti due, spezzate allo spazio
 * che le rende più simili. Si misura una volta, al primo frame. */
static void toast_layout(toast_msg_t *m)
{
	const int max_tw = m->centro ? TOAST_C_MAX_W - TOAST_C_PAD : TOAST_MAX_W - TOAST_PAD, fid = toast_font(m);
	snprintf(m->l1, sizeof(m->l1), "%s", m->text);
	m->l2[0] = '\0';
	m->lines = 1;
	m->tw = hint_width(fid, m->text);
	if (m->tw <= max_tw)
		return;
	int best = -1, best_w = 0;
	for (const char *p = m->text; *p; p++) {
		if (*p != ' ')
			continue;
		char a[128];
		size_t n = (size_t)(p - m->text);
		memcpy(a, m->text, n);
		a[n] = '\0';
		int wa = hint_width(fid, a), wb = hint_width(fid, p + 1);
		int wm = wa > wb ? wa : wb;
		if (best < 0 || wm < best_w) {
			best = (int)n;
			best_w = wm;
		}
	}
	if (best < 0)
		return; /* nessuno spazio: una riga sola, anche se larga */
	memcpy(m->l1, m->text, (size_t)best);
	m->l1[best] = '\0';
	snprintf(m->l2, sizeof(m->l2), "%s", m->text + best + 1);
	m->lines = 2;
	m->tw = best_w;
}

/* icona a sinistra dopo la striscia, centrata in altezza; testo come nelle finestre (riga
 * di base a 24 px dall'alto: il centro delle maiuscole sta a metà dei 36 px) */
static void toast_content(const toast_msg_t *m, int x, int y, int h, unsigned a)
{
	if (m->centro) {
		uig_icon(toast_icon(m->kind), (float)(x + 30), (float)(y + h / 2), 30, toast_color(m->kind), a);
		draw_hint(UIG_F_LABEL, x + 54, m->lines == 2 ? y + h / 2 - 7 : y + h / 2 + 8, m->l1, WHITE, a);
		if (m->lines == 2)
			draw_hint(UIG_F_LABEL, x + 54, y + h / 2 + 23, m->l2, WHITE, a);
		return;
	}
	uig_icon(toast_icon(m->kind), (float)(x + 24), (float)(y + h / 2), 30, toast_color(m->kind), a);
	draw_hint(UIG_F_SUB, x + 44, m->lines == 2 ? y + 24 : y + h / 2 + 6, m->l1, WHITE, a);
	if (m->lines == 2)
		draw_hint(UIG_F_SUB, x + 44, y + 46, m->l2, WHITE, a);
}

/* Popup rapido: pannello piatto del colore delle finestre a spigoli vivi, con la striscia
 * e l'icona del colore del tipo (come l'avviso della batteria in gioco), largo quanto il
 * testo, centrato fra x0 e x1 in fondo allo schermo (nell'XMB tutta la fascia in basso; nel
 * menu in gioco, dove la fascia non c'è, sotto il pannello delle statistiche, così non copre
 * i suggerimenti del menu), da cui sale ritagliato; se è più largo, resta dentro lo schermo.
 * Un popup nuovo prende il posto di quello in vista: la misura passa alla nuova e i testi si
 * danno il cambio (dw/toast.h). Niente attese: ogni frame calcola lo stato dal tempo.
 * Un messaggio degli aggiornamenti (T.cur.centro) sta invece al centro dello schermo. */
static void draw_toast(int x0, int x1)
{
	if (!T.cur.text[0]) {
		T.level = 0.0f;
		return;
	}
	uint64_t now = dw_time_ms();
	if (!T.shown_ms) {
		if (!T.cur.centro && now - T.asked_ms > TOAST_STALE_MS) { /* chiesto in gioco e mai visto: ormai è vecchio */
			T.cur.text[0] = '\0';
			T.level = 0.0f;
			return;
		}
		T.shown_ms = now; /* la durata parte dal primo frame in cui si vede */
		toast_layout(&T.cur);
	}
	uint32_t t = (uint32_t)(now - T.shown_ms);
#if DW_STRUMENTI
	if (g_toast_fermo >= 0)
		t = (uint32_t)g_toast_fermo;
#endif
	dw_toast_frame f;
	dw_toast_at(&T.anim, t, &f);
	if (f.done) {
		T.cur.text[0] = '\0';
		T.level = 0.0f;
		return;
	}
	const bool centro = T.cur.centro;
	/* al centro copre voci intere, mai a metà, ed è largo almeno quanto la barra (piano dell'interfaccia, sezione 6) */
	const dw_rett mr = dw_msg_rett(T.cur.lines, T.cur.tw);
	int w = centro ? mr.w : T.cur.tw + toast_pad(&T.cur), h = centro ? mr.h : T.cur.lines == 2 ? TOAST_H2 : TOAST_H;
	if (T.anim.swap) {
		w = T.old_w + (int)lroundf((float)(w - T.old_w) * f.morph);
		h = T.old_h + (int)lroundf((float)(h - T.old_h) * f.morph);
	}
	const int base = centro ? mr.y + mr.h : UIG_H - TOAST_GAP; /* bordo d'appoggio: il popup sale da qui */
	if (centro) {
		x0 = DW_XMB_BARRA_X;
		x1 = DW_XMB_BARRA_X + DW_XMB_BARRA_W;
	}
	int x = (x0 + x1 - w) / 2, y = base - h + (int)lroundf((1.0f - f.vis) * TOAST_RISE);
	if (x + w > UIG_W - 8)
		x = UIG_W - 8 - w;
	if (x < 0)
		x = 0;
	unsigned a = (unsigned)lroundf(255.0f * f.vis);
	/* solo dentro il pannello e sopra il bordo d'appoggio: sale da lì, e un testo vecchio
	 * più lungo non esce dal pannello che si stringe */
	/* striscia, icona e testo: nel cambio quelli vecchi sfumano, poi compaiono i nuovi (i
	 * colori dei tipi non si mescolano: fra blu e giallo verrebbe un verde spento). La striscia è la stessa forma arrotondata
	 * ritagliata ai primi px: segue la curva */
	const int sw = centro ? 6 : 4;
	uig_clip(x, y, x + w, base);
	uig_tondo(x, y, w, h, DW_R_BARRA, g_th->panel, a);
	for (int k = 0; k < 2; k++) {
		const bool vecchio = k == 0;
		const float va = vecchio ? (T.anim.swap ? f.old_a : 0.0f) : f.new_a;
		if (va <= 0.0f)
			continue;
		const unsigned av = (unsigned)lroundf((float)a * va);
		uig_clip(x, y, x + sw, base);
		uig_tondo(x, y, w, h, DW_R_BARRA, toast_color(vecchio ? T.old.kind : T.cur.kind), av);
		uig_clip(x, y, x + w, base);
		toast_content(vecchio ? &T.old : &T.cur, x, y, h, av);
	}
	uig_clip_off();
	T.level = f.level;
	T.level_ms = now;
	T.last_old_a = T.anim.swap ? f.old_a : 0.0f;
	T.last_new_a = f.new_a;
	T.last_x = x;
	T.last_y = y;
	T.last_w = w;
	T.last_h = h;
}

/* Un messaggio al centro non copre mai una finestra, il menu in gioco o la schermata di blocco: lì non si disegna, e
 * ricomincia intero quando si torna al menu (se era già stato letto tutto non torna). true = rimandato. */
static bool toast_rimanda(void)
{
	if (!T.cur.text[0] || !T.cur.centro)
		return false;
	if (T.shown_ms && dw_time_ms() - T.shown_ms + DW_TOAST_OUT_MS >= T.anim.hold_ms)
		T.cur.text[0] = '\0';
	T.shown_ms = 0;
	T.level = 0.0f;
	T.anim.swap = false;
	T.anim.vis0 = 0.0f;
	return true;
}

/* Zona del messaggio al centro in vista (w = 0: non c'è). Sotto ci sono le voci del menu: un tocco lì chiude il messaggio,
 * anche accanto, dove la voce coperta non si vede (dw_msg_zona). */
static dw_rett toast_centro_zona(void)
{
	if (!T.cur.text[0] || !T.cur.centro || !T.shown_ms || toast_level() <= 0.0f)
		return (dw_rett){0, 0, 0, 0};
	return dw_msg_zona((dw_rett){T.last_x, T.last_y, T.last_w, T.last_h});
}

static void toast_centro_chiudi(void)
{
	uint64_t now = dw_time_ms();
	if (T.cur.centro && T.shown_ms && now - T.shown_ms + DW_TOAST_OUT_MS < T.anim.hold_ms)
		T.shown_ms = now - (T.anim.hold_ms - DW_TOAST_OUT_MS); /* parte l'uscita di sempre */
}

/* Si apre la pagina Aggiornamenti, che dice lo stato vero: il messaggio già visto, anche quello a cui un popup in basso ha
 * preso il posto, alla chiusura non torna ("È disponibile..." appena letto lì, o "Download annullato" quando ormai è
 * arrivato tutto). Uno mai uscito sullo schermo invece esce dopo. */
static void toast_centro_basta(void)
{
	toast_centro_chiudi();
	T.dopo.text[0] = '\0';
}

static void draw_button(int bx, int by, int bw, int bh, int icon, const char *label, bool pressed);

/* riquadro al centro con titolo, riga e pulsante O (Annulla, NULL = senza), da premere o toccare (DW_FIN_ATTESA) */
static bool g_cancel_pressed; /* dito sul pulsante */

static void draw_dialog(const char *title, const char *line, const char *cancel)
{
	fnt_face *fb = uig_font(UIG_F_BIG), *fs = uig_font(UIG_F_SUB);
	const dw_rett r = dw_fin_rett(DW_FIN_ATTESA);
	const dw_fin_mis *m = &DW_FIN[DW_FIN_ATTESA];
	draw_window(r.x, r.y, r.w, r.h);
	uig_text(fb, r.x + (r.w - uig_text_width(fb, title)) / 2, r.y + m->titolo, title, WHITE, 255);
	uig_text(fs, r.x + (r.w - uig_text_width(fs, line)) / 2, r.y + m->riga1, line, SUBTLE, 230);
	if (cancel) {
		const dw_rett b = dw_fin_pulsante(DW_FIN_ATTESA, 1, 0);
		draw_button(b.x, b.y, b.w, b.h, UIG_ICON_BTN_CIRCLE, cancel, g_cancel_pressed);
	}
}

/* Schermata di blocco: orologio, data, batteria; X tre volte o tre tocchi
 * ravvicinati (entro 1,5 s l'uno dall'altro) per entrare. */
static void overlay_lock(void *arg)
{
	(void)arg;
	static const short days[7] = {TX_DOMENICA, TX_LUNEDI, TX_MARTEDI, TX_MERCOLEDI, TX_GIOVEDI, TX_VENERDI, TX_SABATO};
	static const short months[12] = {TX_GENNAIO, TX_FEBBRAIO, TX_MARZO,     TX_APRILE,  TX_MAGGIO,   TX_GIUGNO,
	                                 TX_LUGLIO,  TX_AGOSTO,   TX_SETTEMBRE, TX_OTTOBRE, TX_NOVEMBRE, TX_DICEMBRE};
	fnt_face *fb = uig_font(UIG_F_CLOCK), *ft = uig_font(UIG_F_TITLE), *fs = uig_font(UIG_F_SUB);
	SceDateTime clk;
	char t[32] = "", d[64] = "";
	if (sceRtcGetCurrentClockLocalTime(&clk) >= 0) {
		ora_testo(t, sizeof(t), &clk);
		int wd = sceRtcGetDayOfWeek(clk.year, clk.month, clk.day);
		const char *giorno = wd >= 0 && wd < 7 ? TXT(days[wd]) : "";
		const char *mese = clk.month >= 1 && clk.month <= 12 ? TXT(months[clk.month - 1]) : "";
		if (lng_mese_prima()) /* "Wednesday, September 30" */
			dwt_componi(d, sizeof(d), TXT(TX_DATA_USA), (dwt_valori){.s = {giorno, mese}, .n = {clk.day}});
		else
			dwt_componi(d, sizeof(d), TXT(TX_DATA), (dwt_valori){.s = {giorno, mese}, .n = {clk.day}});
	}
	uig_text(fb, (UIG_W - uig_text_width(fb, t)) / 2, 250, t, WHITE, 225);
	uig_text(ft, (UIG_W - uig_text_width(ft, d)) / 2, 300, d, WHITE, 210);
	/* tre quadratini, le pressioni fatte, nei tre colori classici del logo della PS1 (giallo,
	 * rosso, blu: richiesta dell'utente): tenui finché non si preme, pieni a ogni pressione */
	const uint32_t dot[3] = {g_th->accent[2], g_th->accent[3], g_th->accent[0]};
	int cx = UIG_W / 2 - 36;
	for (int i = 0; i < 3; i++)
		uig_tondo(cx + i * 30, 352, 12, 12, DW_R_QUAD, dot[i], i < (int)V.lock_taps ? 255 : 70);
	const char *hint = TXT(TX_PREMI_TRE_VOLTE_O_TOCCA_LO);
	(void)fs;
	draw_hint(UIG_F_SUB, (UIG_W - hint_width(UIG_F_SUB, hint)) / 2, 450, hint, WHITE, 160);
}

/* ------------------------------------------------------------ touch
 * Gesti sullo schermo anteriore, in pixel dello schermo (960x544, il pannello è
 * 1920x1088): pressione, trascinamento (asse deciso dai primi 20 px) e tocco,
 * che vale al sollevarsi del dito (un trascinamento non è un tocco). */
enum { TG_NONE, TG_PRESS, TG_DRAG, TG_TAP, TG_END };

typedef struct {
	bool down, ignore, moved;
	char axis;          /* 'h' o 'v' dopo i primi 20 px */
	int x0, y0, x, y;   /* inizio e posizione attuale */
	int base_a, base_b; /* stato all'inizio del gesto (a scelta di chi lo usa) */
	bool on_item;       /* la pressione è caduta su una voce */
	bool on_bar;        /* menu in gioco: la pressione è caduta sui segmenti di una barra */
} touch_t;

#if DW_STRUMENTI
/* Dito finto dal PC, per provare il tocco senza mani: "provadito X Y [MS]" appoggia il dito in X,Y per MS ms (60 di serie) e
 * lo solleva; "provatrascina X0 Y0 X1 Y1 MS" lo fa scorrere da un punto all'altro in MS ms e poi lo solleva. Intanto il
 * pannello vero non conta. In gioco arriva solo al menu Start+Select. */
static struct {
	bool c_e, visto;
	uint64_t t0;
	unsigned ms;
	int x0, y0, x1, y1;
} g_dito_finto;
#endif

static bool touch_read(int *x, int *y)
{
#if DW_STRUMENTI
	if (g_dito_finto.c_e) {
		const uint64_t t = dw_time_ms() - g_dito_finto.t0;
		const bool ultimo = t > g_dito_finto.ms;
		if (ultimo && g_dito_finto.visto) { /* sollevato */
			g_dito_finto.c_e = false;
			return false;
		}
		/* un dito più breve di un giro si vede lo stesso, una volta, dov'è arrivato */
		const int k = ultimo || !g_dito_finto.ms ? 1000 : (int)(t * 1000 / g_dito_finto.ms);
		*x = g_dito_finto.x0 + (g_dito_finto.x1 - g_dito_finto.x0) * k / 1000;
		*y = g_dito_finto.y0 + (g_dito_finto.y1 - g_dito_finto.y0) * k / 1000;
		g_dito_finto.visto = g_dito_finto.visto || ultimo;
		return true;
	}
#endif
	SceTouchData td;
	if (sceTouchPeek(SCE_TOUCH_PORT_FRONT, &td, 1) <= 0 || td.reportNum == 0)
		return false;
	*x = td.report[0].x / 2;
	*y = td.report[0].y / 2;
	return true;
}

/* Un tocco nel punto dove un tocco ha appena aperto una voce (entro 1,2 s): in una finestra appena aperta non preme il pulsante
 * finito lì sotto, se no due tocchi su "Riavvia la PSVITA" la riavvierebbero */
static bool tocco_ripetuto(const touch_t *t)
{
	return dw_lista_tocco_ripetuto(&g_lista, (uint32_t)dw_time_ms(), t->x0, t->y0);
}

/* il dito appoggiato adesso non vale per il menu finché non si solleva (dopo una finestra, uno sblocco...) */
static void lista_dito_via(void)
{
	int x = 0, y = 0;
	dw_lista_dito_via(&g_lista, touch_read(&x, &y));
}

/* il dito appoggiato adesso non conta finché non si solleva */
static void touch_ignore(touch_t *t)
{
	int x, y;
	t->down = t->ignore = touch_read(&x, &y);
}

static int touch_update(touch_t *t)
{
	int x, y, ev = TG_NONE;
	bool down = touch_read(&x, &y);
	if (down && !t->down) {
		t->x0 = t->x = x;
		t->y0 = t->y = y;
		t->moved = false;
		t->axis = 0;
		t->on_item = false;
		ev = TG_PRESS;
	} else if (down && !t->ignore) {
		t->x = x;
		t->y = y;
		int dx = x - t->x0, dy = y - t->y0;
		if (!t->moved && (dx * dx + dy * dy) > 20 * 20) {
			t->moved = true;
			t->axis = abs(dx) > abs(dy) ? 'h' : 'v';
		}
		ev = t->moved ? TG_DRAG : TG_NONE;
	} else if (!down && t->down) {
		ev = t->ignore ? TG_NONE : t->moved ? TG_END : TG_TAP;
		t->ignore = false;
	}
	t->down = down;
	if (t->ignore)
		ev = TG_NONE;
	return ev;
}

static bool in_rect(int x, int y, int rx, int ry, int rw, int rh)
{
	return x >= rx && x < rx + rw && y >= ry && y < ry + rh;
}

static void lock_tap(void)
{
	uint64_t now = dw_time_ms();
	if (now - V.lock_last_ms > 1500)
		V.lock_taps = 0;
	V.lock_last_ms = now;
	if (++V.lock_taps >= 3) {
		V.lock = false;
		V.lock_taps = 0;
		V.unlock_ms = now;
		uisnd_play(UISND_UNLOCK);
		DW_LOGI("ui: sbloccato");
	} else {
		uisnd_play(UISND_TICK);
	}
}

/* input della schermata di blocco: X e tocchi sullo schermo (un tocco = il dito
 * che si appoggia) */
static void lock_input(unsigned pressed)
{
	if (pressed & SCE_CTRL_CROSS)
		lock_tap();
	static bool was_down;
	int tx = 0, ty = 0;
	bool down = touch_read(&tx, &ty);
	if (down && !was_down)
		lock_tap();
	was_down = down;
}

#if DW_STRUMENTI
/* Comandi dal PC che valgono dovunque, anche con una finestra aperta: dito finto e nome di rete finto. Al posto di
 * dwl_take_command: questi li esegue e li consuma (cmd vuoto, false), gli altri li passa a chi chiama. */
static bool comando_pc(char *cmd, size_t cap)
{
	while (dwl_take_command(cmd, cap)) {
		int a[4];
		unsigned ms = 60;
		if (strncmp(cmd, "provadito ", 10) == 0 && sscanf(cmd + 10, "%d %d %u", &a[0], &a[1], &ms) >= 2) {
			g_dito_finto = (__typeof__(g_dito_finto)){true, false, dw_time_ms(), ms > 10000 ? 10000 : ms, a[0], a[1], a[0], a[1]};
		} else if (strncmp(cmd, "provatrascina ", 14) == 0 && sscanf(cmd + 14, "%d %d %d %d %u", &a[0], &a[1], &a[2], &a[3], &ms) == 5) {
			g_dito_finto = (__typeof__(g_dito_finto)){true, false, dw_time_ms(), ms > 10000 ? 10000 : ms, a[0], a[1], a[2], a[3]};
		} else if (strcmp(cmd, "retefinta") == 0 || strncmp(cmd, "retefinta ", 10) == 0) {
			dw_strlcpy(g_rete_finta, cmd[9] ? cmd + 10 : "", sizeof(g_rete_finta));
			net_name_refresh(V.net_state);
		} else {
			return true;
		}
		log_done(cmd);
	}
	cmd[0] = '\0';
	return false;
}
#endif

/* Risveglio dallo standby: il segnale ufficiale del sistema (callback di
 * scePowerRegisterCallback, SCE_POWER_CB_SYSTEM_RESUME). Un confronto fra
 * l'orologio e il tempo del processo scambiava per risveglio il ritorno dalle
 * Impostazioni di sistema (Dreamware in pausa) e non vedeva lo standby vero. */
static volatile bool g_resumed;
static volatile int g_resume_info;
/* Rinnovo dell'accesso PSN da fare: a ogni accensione e a ogni risveglio dal riposo (per
 * l'utente sono tutte e due "accendere la Vita"), appena c'è il Wi-Fi */
/* rinnovo dell'accesso PSN da fare appena c'è il Wi-Fi: 1 = forzato (accensione),
 * 2 = solo se all'access token restano meno di 30 minuti (risveglio: chi accende e spegne
 * spesso non fa un rinnovo a ogni giro), 0 = niente */
static int g_psn_refresh_wanted = 1;
static volatile bool g_settings_open; /* Dreamware ha aperto le Impostazioni di Sony */
static uint64_t g_settings_us;        /* quando (tempo di sistema) */
static volatile int g_power_seen[8];
static volatile unsigned g_power_n;
static volatile bool g_power_hold; /* tasto di accensione tenuto (SCE_POWER_CB_BUTTON_POWER_HOLD) */
static volatile unsigned g_resume_n; /* risvegli dal riposo: le finestre aperte prima si chiudono */
/* Standby (tasto o riposo automatico): la schermata di blocco va su subito, al prossimo frame(),
 * non al risveglio (si vedeva per un attimo l'XMB di prima); le finestre aperte si chiudono come
 * Annulla appena g_suspend_n cambia. Messi da power_cb; g_lock_pending lo consuma frame(). */
static volatile unsigned g_suspend_n;
static volatile bool g_lock_pending;
static volatile bool g_sospesa; /* dall'annuncio dello standby al risveglio (cb_suspended) */
/* Schermo nero allo standby (power_cb), per il registro: quando l'avviso è arrivato, ora dell'orologio */
static volatile bool g_standby_nero;
static SceDateTime g_standby_ora;
/* Wi-Fi dopo il risveglio (wifi_giudizio): quando, e se da allora lo si è visto non collegato. Senza
 * risvegli il "collegato" del sistema è vero. */
static volatile uint64_t g_sveglia_ms;
static volatile bool g_wifi_caduto = true;

/* Standby da quando una finestra fuori dal gioco si è aperta (s0, r0: g_suspend_n e g_resume_n
 * di allora; il risveglio come riserva) o arrivato e non ancora disegnato (g_lock_pending, anche
 * se è arrivato appena prima dell'apertura): la finestra si chiude come Annulla */
static bool standby_since(unsigned s0, unsigned r0)
{
	return g_suspend_n != s0 || g_resume_n != r0 || g_lock_pending;
}

/* schermata di blocco su o in arrivo (standby non ancora consumato da lock_take_pending): una
 * finestra adesso si chiuderebbe da sola, un avviso da dare una volta va rimandato */
static bool lock_up(void)
{
	return V.lock || g_lock_pending;
}

static bool g_in_power_dialog;       /* "Spegnere la Vita?" aperta: un altro tasto tenuto non la chiude */
static volatile uint64_t g_power_hold_ms;

static int power_cb(int notify_id, int notify_count, int power_info, void *user)
{
	(void)notify_id;
	(void)notify_count;
	(void)user;
	g_power_seen[g_power_n % 8] = power_info; /* per il registro (dal ciclo principale) */
	g_power_n++;
	if (power_info & SCE_POWER_CB_BUTTON_POWER_HOLD) {
		g_power_hold_ms = dw_time_ms();
		g_power_hold = true;
	}
	/* Sulla Vita lo standby arriva all'app come "app sospesa" insieme a "tasto
	 * di accensione premuto" (0x80400000), il risveglio come "app ripresa"
	 * (0x00a00000); le Impostazioni di Sony sospendono l'app senza il tasto. */
	static bool standby;
	/* sospensione con il tasto di accensione, o senza Impostazioni aperte da
	 * Dreamware (standby automatico); g_settings_open è vero già prima del lancio delle
	 * Impostazioni, quindi la loro sospensione (senza tasto) non è uno standby */
	bool suspend = ((power_info & SCE_POWER_CB_APP_SUSPEND) &&
	                ((power_info & SCE_POWER_CB_BUTTON_POWER_PRESS) || !g_settings_open)) ||
	               (power_info & SCE_POWER_CB_SYSTEM_SUSPEND);
	if (suspend) {
		standby = true;
		/* blocco subito e finestre chiuse: solo due scritture, il registro lo scrive frame() */
		g_suspend_n++;
		g_lock_pending = true;
		g_sospesa = true;
		/* Schermo nero subito: se no al risveglio si vede per un attimo quello che c'era prima dello standby (una finestra, il
		 * menu), anche se la schermata di blocco era già stata disegnata (provato sulla Slim il 2026-12-15). Tre volte, a ogni
		 * vblank: vita2d tiene in coda fino a due immagini, che la coda dello schermo mostrerebbe al vblank dopo. Il primo frame()
		 * dopo il risveglio rimette l'immagine, con la schermata di blocco (piano dell'interfaccia, sezione 8). Mai in partita,
		 * dove lo schermo è del decoder, né nel passaggio a Dreamware Update, dove deve restare l'immagine di dwi_fondo. */
		if (!g_streaming && !g_quit) {
			sceRtcGetCurrentClockLocalTime(&g_standby_ora);
			g_standby_nero = true;
			for (int v = 0; v < 3; v++) {
				sceDisplaySetFrameBuf(NULL, SCE_DISPLAY_SETBUF_IMMEDIATE);
				if (v < 2)
					sceDisplayWaitVblankStart();
			}
		}
	}
	if ((power_info & (SCE_POWER_CB_APP_RESUME | SCE_POWER_CB_SYSTEM_RESUME)) && standby) {
		standby = false;
		g_resume_info = power_info;
		g_sveglia_ms = dw_time_ms();
		g_wifi_caduto = false;
		g_resumed = true;
		g_resume_n++;
		g_sospesa = false;
	}
	return 0;
}

/* i callback arrivano solo a un thread che dorme "con callback" */
static int power_thread(SceSize args, void *argp)
{
	(void)args;
	(void)argp;
	SceUID cb = sceKernelCreateCallback("dw_power", 0, power_cb, NULL);
	int r = cb >= 0 ? scePowerRegisterCallback(cb) : cb;
	if (r < 0)
		DW_LOGW("ui: callback di risveglio non registrato: 0x%08x", (unsigned)r);
	while (!g_quit)
		sceKernelDelayThreadCB(500000);
	return 0;
}

/* Tasto di accensione tenuto da poco (non più di 3 s fa: uno arrivato mentre era
 * aperta un'altra finestra non apre la nostra in ritardo), solo con il menu di
 * Sony bloccato (altrimenti compare già quello). */
/* Tasto tenuto in attesa, senza consumarlo: le altre finestre si chiudono (come
 * Annulla) e il ciclo dell'XMB apre subito la nostra, entro i 3 s */
static bool power_hold_pending(void)
{
	return g_power_hold && g_power_locked && !g_in_power_dialog && dw_time_ms() - g_power_hold_ms < 3000;
}

static bool take_power_hold(void)
{
	if (!g_power_hold)
		return false;
	g_power_hold = false;
	return g_power_locked && dw_time_ms() - g_power_hold_ms < 3000;
}

/* Ora dell'orologio della PSVITA (hh:mm:ss.mmm), per il registro: va avanti anche in standby,
 * a differenza del tempo del processo davanti a ogni riga */
static void rtc_hms(char *out, size_t cap)
{
	SceDateTime c;
	if (sceRtcGetCurrentClockLocalTime(&c) < 0) {
		dw_strlcpy(out, "?", cap);
		return;
	}
	snprintf(out, cap, "%02u:%02u:%02u.%03u", c.hour, c.minute, c.second, (c.microsecond / 1000) % 1000);
}

#if DW_STRUMENTI
static bool g_dwl_started; /* log e comandi dal PC avviati (net_poll) */
#endif

static void lock_on_resume(void)
{
	static unsigned logged;
	while (logged < g_power_n) { /* segnali di alimentazione arrivati */
		DW_LOGI("ui: segnale di alimentazione 0x%08x", (unsigned)g_power_seen[logged % 8]);
		logged++;
	}
	/* ritorno in primo piano dopo un'altra app (Impostazioni): il tempo del
	 * processo si è fermato mentre quello di sistema andava avanti (il tempo di
	 * sistema non cambia se l'utente sposta l'orologio) */
	static uint64_t sys0, proc0;
	uint64_t sys = (uint64_t)sceKernelGetSystemTimeWide(), proc = dw_time_us();
	if (sys0 && sys > sys0 && sys - sys0 > (proc - proc0) + 1000000ULL && g_settings_open) {
		DW_LOGI("ui: ritorno dalle Impostazioni di Sony dopo %u s (processo fermo %u s)",
		        (unsigned)((sys - g_settings_us) / 1000000), (unsigned)((sys - sys0 - (proc - proc0)) / 1000000));
		g_settings_open = false;
		sceIoRemove(DATA_DIR "/settings.open");
		g_bright_stale = true; /* la luminosità si può cambiare anche lì, e la lingua con i formati di data e ora */
		lng_sistema_leggi();
		lingua_cambia();
		power_menu_lock(true, false);
		if (g_relock_on_return) {
			g_relock_on_return = false;
			menu_ps_lock(appliance_mode());
		}
	}
	sys0 = sys;
	proc0 = proc;
	if (!g_resumed)
		return;
	g_resumed = false;
	char hms[32];
	rtc_hms(hms, sizeof(hms));
	/* "già su": messa da frame() allo standby (il caso normale); se no la si mette qui (riserva) */
	DW_LOGI("ui: risveglio dallo standby (0x%08x, ora %s): schermata di blocco%s", (unsigned)g_resume_info, hms,
	        V.lock ? " (già su)" : "");
	if (g_standby_nero) {
		g_standby_nero = false;
		DW_LOGI("ui: schermo nero allo standby, alle %02u:%02u:%02u.%03u", g_standby_ora.hour, g_standby_ora.minute, g_standby_ora.second,
		        (unsigned)(g_standby_ora.microsecond / 1000) % 1000);
	}
#if DW_STRUMENTI
	/* registro dal PC (solo sviluppo): nello standby il thread del server era fermo e non ha visto
	 * il Wi-Fi caduto, la porta 9960 accettava i PC senza mandare niente; la si riapre */
	if (g_dwl_started)
		dwl_reopen();
#endif
	power_menu_lock(true, true); /* dopo il riposo si riafferma */
	/* con il blocco già su i tocchi li ha azzerati lock_take_pending allo standby (chiamata prima
	 * di questa nel ciclo dell'XMB, anche se il segnale dello standby arriva solo al risveglio) */
	if (!V.lock || g_lock_pending)
		V.lock_taps = 0;
	V.lock = true;
	if (g_psn_refresh_wanted == 0)
		g_psn_refresh_wanted = 2;
}

static unsigned g_ui_frames; /* frame() chiamati: per la riga dello standby */

/* Standby arrivato (g_lock_pending, da power_cb): schermata di blocco su, tocchi dello sblocco
 * azzerati, una riga di registro con l'ora dell'orologio (contro quella della riga del risveglio
 * dice se il callback gira prima che il processo si fermi, blocco già sullo schermo, o solo al
 * risveglio). Da frame() e dal ciclo dell'XMB prima di lock_on_resume e della lettura dei tasti:
 * uno standby arrivato durante lo swap non lascia un giro di tasti all'XMB, e la riga dello
 * standby esce sempre prima di quella del risveglio. true = messa adesso. */
static bool lock_take_pending(void)
{
	if (!g_lock_pending)
		return false;
	g_lock_pending = false;
	V.lock = true;
	V.lock_taps = 0;
	char hms[32];
	rtc_hms(hms, sizeof(hms));
	DW_LOGI("ui: standby (n. %u): schermata di blocco subito (frame %u, giro %u dell'XMB, ora %s)",
	        (unsigned)g_suspend_n, g_ui_frames, (unsigned)g_main_ticks, hms);
	return true;
}

/* Attese fuori dal gioco che non leggono i tasti (accesso PSN, registrazione, ricerca): con la
 * schermata di blocco su (standby durante l'attesa) X e tocchi vanno allo sblocco come nel ciclo
 * dell'XMB; sbloccata, frame() torna a disegnare l'attesa. I tasti tenuti quando il blocco va su
 * non contano. */
static void wait_lock_input(void)
{
	static unsigned prev = ~0u;
	if (!V.lock) {
		prev = ~0u;
		return;
	}
	SceCtrlData pad;
	unsigned b = sceCtrlPeekBufferPositive(0, &pad, 1) >= 0 ? pad.buttons : 0;
	lock_input(b & ~prev);
	prev = b;
}

static void draw_menu(void);
static void draw_toast_menu(void);

/* Un frame dell'interfaccia fuori dal gioco: il punto unico di tutti i cicli (XMB, finestre,
 * attese, fine della partita; durante lo stream non si usa). Standby arrivato (g_lock_pending):
 * schermata di blocco da subito. Con il blocco su si disegnano solo lo sfondo, la schermata di
 * blocco e i popup: niente XMB, finestre né anteprima del menu, anche se il ciclo che chiama è
 * un altro (le finestre si chiudono da sole come Annulla, la connessione si annulla allo standby,
 * le altre attese vanno avanti dietro e lo sblocco risponde: wait_lock_input). Unica
 * eccezione "Spegnere la PSVITA?" (tasto di accensione tenuto), che si apre anche sopra il
 * blocco, come prima: ma non nel frame in cui arriva lo standby. */
static void frame(void (*overlay)(void *), void *arg)
{
	dwdia_battito(++g_ui_frames);
	{ /* il menu va al suo posto anche dietro una finestra (prima restava a metà strada) */
		if (overlay) /* anche una finestra arrivata da sola mentre il dito tirava la lista: il dito ora è suo */
			dw_lista_dito_via(&g_lista, true);
		static uint64_t prima_us;
		const uint64_t ora_us = dw_time_us();
		dw_lista_muovi(&g_lista, prima_us ? clampf((float)(ora_us - prima_us) / 1e6f, 0.0f, 0.1f) : 0.0f);
		prima_us = ora_us;
	}
	bool fresh_lock = lock_take_pending();
	float t = (float)(dw_time_us() - V.t0) / 1e6f;
	uig_begin(t, S.animated);
	if (V.lock && (fresh_lock || !g_in_power_dialog)) {
		overlay_lock(NULL);
		if (!toast_rimanda())
			draw_toast(0, UIG_W);
		uig_end();
		return;
	}
	if (!V.lock) { /* "Spegnere la PSVITA?" sopra il blocco: solo lo sfondo animato sotto */
		draw_top();
		draw_xmb();
	}
#if DW_STRUMENTI
	if (V.menu_preview) {
		uig_rect(0, 0, UIG_W, UIG_H, GFX_RGB(0, 0, 0), 150);
		draw_menu();
	}
#endif
	if (overlay)
		overlay(arg);
#if DW_STRUMENTI
	if (V.menu_preview)
		draw_toast_menu(); /* come nel menu in gioco */
	else
#endif
	if (!overlay || !toast_rimanda())
		draw_toast(0, UIG_W);
	uig_end();
}

/* Niente da disegnare, ma un messaggio al centro aspetta come sotto una finestra: tastiera di sistema, fine partita. */
static void overlay_vuoto(void *arg) { (void)arg; }

/* finestra al centro con titolo, due righe e suggerimento */
/* finestra al centro con titolo, due righe e suggerimento, oppure due pulsanti
 * (yes = X, no = O) da premere o toccare */
typedef struct {
	const char *title, *l1, *l2, *hint;
	const char *yes, *no;
	const char *check; /* casella da spuntare al posto di l2 (NULL = nessuna) */
	bool checked;
	const char *alt; /* terzo pulsante, in mezzo, con il triangolo (NULL = due pulsanti) */
	bool single;     /* un solo pulsante (yes, al centro): X e O chiudono tutti e due */
} dialog4_t;

#define BTN_SPENTO 120 /* simbolo e scritta di un pulsante che adesso non risponde; il fondo resta pieno */

/* pulsante a pillola con il simbolo del tasto (UIG_ICON_BTN_*) e la scritta; a = quanto si vedono (255 di solito) */
static void draw_button_a(int bx, int by, int bw, int bh, int icon, const char *label, bool pressed, unsigned a)
{
	fnt_face *fs = uig_font(UIG_F_SUB);
	const uint32_t *g = g_th->band_glyph; /* il pulsante è scuro in tutti e due i temi */
	uint32_t ic = icon == UIG_ICON_BTN_CROSS    ? g[0]
	              : icon == UIG_ICON_BTN_CIRCLE ? g[1]
	              : icon == UIG_ICON_BTN_TRIANGLE ? g[2]
	              : icon == UIG_ICON_BTN_SQUARE ? g[3]
	                                            : g_th->button_text;
	uig_tondo(bx, by, bw, bh, DW_R_PULS, pressed ? ic : g_th->button, 255); /* pieno; premuto: del colore del suo tasto */
	int kw = 18, lw = uig_text_width(fs, label), gap = 10;
	int tx = bx + (bw - kw - gap - lw) / 2;
	uig_icon(icon, (float)(tx + kw / 2), (float)(by + bh / 2), 30, pressed ? GFX_RGB(30, 31, 33) : ic, a);
	uig_text(fs, tx + kw + gap, by + bh / 2 + 6, label, pressed ? GFX_RGB(30, 31, 33) : g_th->button_text, a); /* premuto: testo scuro sul colore del tasto */
}

static void draw_button(int bx, int by, int bw, int bh, int icon, const char *label, bool pressed)
{
	draw_button_a(bx, by, bw, bh, icon, label, pressed, 255);
}

static int g_dlg_pressed; /* pulsante sotto il dito: 1 = X, 2 = O, 3 = triangolo */

/* Pulsanti delle finestre da sinistra: uno (X), due (X, O) o tre (X, triangolo, O). Codice del pulsante i di n */
static int dlg_codice(int n, int i)
{
	return i < 0 ? 0 : i == 0 ? 1 : n == 3 && i == 1 ? 3 : 2;
}

/* pulsante della finestra fin sotto il punto: 1 = X, 2 = O, 3 = triangolo, 0 = nessuno */
static int dlg_pulsante_a(int fin, int n, int x, int y)
{
	return dlg_codice(n, dw_fin_pulsante_a(fin, n, x, y));
}

static void dlg_pulsanti(int fin, int n, const char *const testo[3], int premuto, unsigned a0)
{
	for (int i = 0; i < n; i++) {
		const int k = dlg_codice(n, i);
		const dw_rett b = dw_fin_pulsante(fin, n, i);
		draw_button_a(b.x, b.y, b.w, b.h, k == 1 ? UIG_ICON_BTN_CROSS : k == 3 ? UIG_ICON_BTN_TRIANGLE : UIG_ICON_BTN_CIRCLE, testo[i],
		              premuto == k, i == 0 ? a0 : 255);
	}
}

/* zone per finestra_ciclo, una per forma */
static int dialog_button_at1(int x, int y) { return dlg_pulsante_a(DW_FIN_NORMALE, 1, x, y); }
static int dialog_button_at(int x, int y) { return dlg_pulsante_a(DW_FIN_NORMALE, 2, x, y); }
static int dialog_button_at3(int x, int y) { return dlg_pulsante_a(DW_FIN_NORMALE, 3, x, y); }
static int dialog_casella_at(int x, int y) { return dlg_pulsante_a(DW_FIN_CASELLA, 2, x, y); }

static void overlay_dialog4(void *arg)
{
	const dialog4_t *d = (const dialog4_t *)arg;
	fnt_face *fb = uig_font(UIG_F_BIG), *fs = uig_font(UIG_F_SUB);
	const int fin = d->check ? DW_FIN_CASELLA : DW_FIN_NORMALE;
	const dw_rett r = dw_fin_rett(fin);
	const dw_fin_mis *m = &DW_FIN[fin];
	const int w = r.w, h = r.h, x = r.x, y = r.y;
	draw_window(x, y, w, h);
	uig_text(fb, x + (w - uig_text_width(fb, d->title)) / 2, y + m->titolo, d->title, WHITE, 255);
	uig_text(fs, x + (w - uig_text_width(fs, d->l1)) / 2, y + m->riga1, d->l1, SUBTLE, 235);
	if (d->check) {
		/* casella e testo, poi più tenue il tasto che la cambia (o il tocco sulla riga) */
		char row[128];
		snprintf(row, sizeof(row), "%s  %s", d->checked ? "{V}" : "{v}", d->check);
		const char *key = TXT(TX_CAMBIA);
		int rw = hint_width(UIG_F_SUB, row), kw = hint_width(UIG_F_SMALL, key), gap = 28;
		int rx = x + (w - rw - gap - kw) / 2;
		draw_hint(UIG_F_SUB, rx, y + DW_CASELLA_RIGA, row, WHITE, 235);
		draw_hint(UIG_F_SMALL, rx + rw + gap, y + DW_CASELLA_RIGA, key, WHITE, 140);
	} else if (d->l2) {
		uig_text(fs, x + (w - uig_text_width(fs, d->l2)) / 2, y + m->riga2, d->l2, SUBTLE, 235);
	}
	const char *no = d->no ? d->no : TXT(TX_ANNULLA);
	if (d->yes && d->single) {
		const char *const t[3] = {d->yes};
		dlg_pulsanti(fin, 1, t, g_dlg_pressed, 255);
	} else if (d->yes && d->alt) {
		const char *const t[3] = {d->yes, d->alt, no};
		dlg_pulsanti(fin, 3, t, g_dlg_pressed, 255);
	} else if (d->yes) {
		const char *const t[3] = {d->yes, no};
		dlg_pulsanti(fin, 2, t, g_dlg_pressed, 255);
	} else if (d->hint) {
		uig_text(fs, x + (w - uig_text_width(fs, d->hint)) / 2, y + h - 30, d->hint, WHITE, 150);
	}
}

/* ------------------------------------------------------------ gioco */

static struct {
	const char *name;
	uint64_t t0;
	uint64_t t_start; /* scelta della console (X o "play"): per il tempo fino al primo fotogramma */
	bool cancel;
	/* g_suspend_n e g_resume_n all'inizio della connessione: uno standby prima del primo
	 * fotogramma la annulla (connect_standby_check) */
	unsigned suspend0, resume0;
	unsigned prev_buttons;
	touch_t touch;   /* pulsante Annulla durante la connessione */
	bool input_live; /* primo frame del gioco sullo schermo: i comandi vanno alla console */
	bool goto_bed;   /* Disconnetti con la casella "riposo": la PS5 va in riposo */
	int quality;     /* qualità chiesta alla PS5 (k_quality) */
	bool vsync;      /* immagine al vblank in questa partita */
	bool menu_exit;      /* uscita dal menu di Dreamware (Disconnetti) */
#if DW_STRUMENTI
	bool test_quit;      /* prova dal PC: "riposo" in gioco, Disconnetti con la PS5 in riposo */
#endif
	bool poweroff;       /* Spegni dal gioco (tasto di accensione tenuto): a fine partita si spegne */
	bool power_ask;      /* tasto tenuto durante la connessione: annullata, poi la domanda */
	bool settings_dirty; /* impostazioni cambiate in gioco: da salvare a fine partita */
	/* statistiche, aggiornate ogni secondo */
	unsigned fps, kbps, lost, lost_sec, seconds;
	/* frame persi da mostrare: nell'ultimo minuto (finestra mobile di 60 s) e millesimi
	 * della partita; il totale crescerebbe senza fine (resta nel registro) */
	uint16_t lost_ring[60];
	unsigned lost_ri, lost_min, lost_pm;
	int rssi_pct, rssi_dbm; /* segnale Wi-Fi della Vita (-1 = non letto) */
	uint32_t gaps30, gaps50, gaps100, gap_max_us; /* buchi nella ricezione, da dw_stream */
	unsigned kbps_max;            /* secondo con più dati */
	uint64_t net_bytes, us_crypto, us_receiver; /* totali della sessione, per il riepilogo */
	/* la PS5 dice "un'altra sessione è attiva" (di solito la nostra appena chiusa):
	 * si riprova fino a retry_until */
	bool retrying;
	unsigned retries;
	uint64_t retry_until;
	uint32_t prev_frames;
	uint64_t prev_bytes;
	uint32_t prev_urx, prev_ulost, prev_fec, prev_late; /* contatori del video al secondo prima */
	/* avvisi della batteria: soglia più bassa già avvisata (0 = nessuna), fine
	 * dell'avviso a schermo (per le prove la batteria finta è g_bat_fake) */
	int bat_warned;
	uint64_t notice_until;
	int notice_kind; /* avviso in vista: 1 batteria, 2 microfono */
	/* microfono: avviso d'inizio già dato in questa partita; totali dell'ultima riga del secondo
	 * (registro) */
	bool mic_announced;
	dw_voice_tally mic_last;
	/* audio: contatori della riga del secondo prima (stats: audio) */
	dwa_stats audio_prev;
	/* partita via Internet (PSN): fase della sequenza, per la finestra di avanzamento */
	bool via_psn;
	int psn_phase; /* dw_psnc_phase */
	bool searching_home; /* ricerca in casa prima di decidere la strada */
	bool aspetta_wifi;   /* Wi-Fi non ancora tornato dopo uno standby (wifi_aspetta) */
	/* standby durante il gioco (gioco_risveglio): risvegli già visti, giudizio in corso; persa = la PS5
	 * non manda più niente, si chiude; dietro = la chiusura gira in un altro thread */
	unsigned risvegli;
	dw_risveglio risveglio;
	bool persa, dietro;
} G;

/* finestra di connessione in vista, per la zona del pulsante Annulla: quella in casa (draw_dialog) o quella via Internet,
 * più alta */
static int g_cb_fin = DW_FIN_ATTESA;

/* batteria: percentuale (-1 se non letta), in carica, minuti stimati (<= 0 = non noti) */
static int battery_read(bool *charging, int *mins)
{
#if DW_STRUMENTI
	if (g_bat_fake > 0) {
		*charging = g_bat_fake_chg;
		*mins = 0;
		return g_bat_fake;
	}
#endif
	int pct = scePowerGetBatteryLifePercent();
	*charging = scePowerIsBatteryCharging() != 0;
	*mins = scePowerGetBatteryLifeTime();
	return pct >= 0 && pct <= 100 ? pct : -1;
}

static uint64_t g_last_stream_end_ms; /* fine dell'ultima partita giocata (0 = nessuna) */

static void overlay_connecting(void *arg)
{
	(void)arg;
	char title[96], line[96];
	dwt_componi(title, sizeof(title), TXT(TX_CONNESSIONE_A), (dwt_valori){.s = {G.name}});
	unsigned secs = (unsigned)((dw_time_ms() - G.t0) / 1000);
	static const char *dots[4] = {"", ".", "..", "..."};
	if (G.aspetta_wifi)
		dwt_componi(line, sizeof(line), TXT(TX_ASPETTO_IL_WI_FI), (dwt_valori){.s = {dots[(dw_time_ms() / 400) % 4]}});
	else if (G.retrying)
		dwt_componi(line, sizeof(line), TXT(TX_LA_PS5_STA_CHIUDENDO_LA_PARTITA), (dwt_valori){.s = {dots[(dw_time_ms() / 400) % 4]}});
	else if (G.searching_home)
		dwt_componi(line, sizeof(line), TXT(TX_CERCO_LA_PS5_SULLA_RETE_DI_CASA), (dwt_valori){.s = {dots[(dw_time_ms() / 400) % 4]}});
	else
		snprintf(line, sizeof(line), "%s%s", secs < 3 ? TXT(TX_COLLEGAMENTO_IN_CORSO) : TXT(TX_ACCENSIONE_DELLA_CONSOLE_IN),
		         dots[(dw_time_ms() / 400) % 4]);
	g_cb_fin = DW_FIN_ATTESA;
	draw_dialog(title, line, TXT(TX_ANNULLA));
}

/* Via Internet: quattro fasi semplici al posto delle dodici della sequenza */
static const short k_psn_steps[4] = {TX_MI_COLLEGO_A_PSN, TX_ACCENDO_LA_PS5, TX_APRO_IL_COLLEGAMENTO, TX_AVVIO_LO_STREAMING};

static int psn_step_of(int phase)
{
	switch (phase) {
	case DW_PSNC_PH_WAKE:
	case DW_PSNC_PH_WAKE_AGAIN: return 1;
	case DW_PSNC_PH_PUNCH:
	case DW_PSNC_PH_REGIST:
	case DW_PSNC_PH_SESSION:
	case DW_PSNC_PH_PUNCH_DATA: return 2;
	case DW_PSNC_PH_STREAM:
	case DW_PSNC_PH_PLAYING: return 3;
	default: return 0;
	}
}

static void overlay_connecting_psn(void *arg)
{
	(void)arg;
	fnt_face *fb = uig_font(UIG_F_BIG), *fs = uig_font(UIG_F_SUB);
	const dw_rett r = dw_fin_rett(DW_FIN_INTERNET);
	const dw_fin_mis *m = &DW_FIN[DW_FIN_INTERNET];
	const int x = r.x, y = r.y, w = r.w;
	draw_window(r.x, r.y, r.w, r.h);
	char title[96], line[96];
	dwt_componi(title, sizeof(title), TXT(TX_CONNESSIONE_A), (dwt_valori){.s = {G.name ? G.name : "PS5"}});
	uig_text(fb, x + (w - uig_text_width(fb, title)) / 2, y + m->titolo, title, WHITE, 255);
	unsigned secs = (unsigned)((dw_time_ms() - G.t0) / 1000);
	dwt_componi(line, sizeof(line), TXT(TX_VIA_INTERNET_S_DI_SOLITO_CIRCA), (dwt_valori){.n = {(int)secs}});
	uig_text(fs, x + (w - uig_text_width(fs, line)) / 2, y + m->riga1, line, SUBTLE, 235);
	/* le fasi: fatte con la spunta, quella in corso piena con i puntini, le altre tenui */
	static const char *dots[4] = {"", ".", "..", "..."};
	int cur = psn_step_of(G.psn_phase), lx = x + 170;
	for (int i = 0; i < 4; i++) {
		char row[96];
		snprintf(row, sizeof(row), "%s  %s%s", i < cur ? "{V}" : "{v}", TXT(k_psn_steps[i]),
		         i == cur ? dots[(dw_time_ms() / 400) % 4] : "");
		draw_hint(UIG_F_SUB, lx, y + DW_FASI_Y + i * DW_FASI_PASSO, row, i == cur ? WHITE : SUBTLE, i <= cur ? 255 : 120);
	}
	/* secondo comando di avvio (la PS5 non è entrata in 30 s): una riga sotto le fasi,
	 * allineata ai loro testi, finché la PS5 non risponde */
	if (G.psn_phase == DW_PSNC_PH_WAKE_AGAIN)
		uig_text(fs, lx + hint_width(UIG_F_SUB, "{v}  "), y + DW_FASI_Y + 4 * DW_FASI_PASSO, TXT(TX_LA_PS5_NON_RISPONDE_ANCORA),
		         g_th->warn_text, 255);
	g_cb_fin = DW_FIN_INTERNET;
	const dw_rett b = dw_fin_pulsante(DW_FIN_INTERNET, 1, 0);
	draw_button(b.x, b.y, b.w, b.h, UIG_ICON_BTN_CIRCLE, TXT(TX_ANNULLA), g_cancel_pressed);
}

/* chiusura del collegamento via Internet (di solito sotto 1 s, non interrompibile) */
static void overlay_psn_closing(void *arg)
{
	(void)arg;
	dialog4_t d = {TXT(TX_CHIUDO_IL_COLLEGAMENTO), TXT(TX_ANCORA_UN_ATTIMO), NULL, NULL, NULL, NULL, NULL, false, NULL, false};
	overlay_dialog4(&d);
}

static void menu_tick(void);

/* Standby prima del primo fotogramma del gioco (connessione, ricerca in casa, rinnovo PSN, attesa
 * fra un tentativo e l'altro, stream partito ma gioco non ancora sullo schermo): la connessione
 * si annulla, senza suono, come le finestre. Al risveglio si torna così al ciclo dell'XMB, dove la
 * schermata di blocco risponde; il gioco non parte da dietro il blocco. Anche a connessione finita
 * con un errore senza un altro giro di cb_should_stop (play). Fuori dal gioco: nessuna latenza. */
static void connect_standby_check(void)
{
	if (G.cancel || !standby_since(G.suspend0, G.resume0))
		return;
	G.cancel = true;
	g_cancel_pressed = false;
	DW_LOGI("gioco: connessione annullata dallo standby");
}

/* Finestra "Connessione a...": O o il tocco sul pulsante Annulla (vale al
 * sollevarsi del dito sopra di lui; non nei primi 350 ms: il secondo tocco di un
 * doppio tocco sulla console). Attiva finché il primo frame del gioco non è
 * sullo schermo (anche dopo l'avvio dello stream: la finestra resta visibile).
 * Con la schermata di blocco su (play dal PC con il blocco, o lo standby appena arrivato) frame()
 * mostra solo il blocco: X e tocchi vanno allo sblocco, il pulsante Annulla nascosto non risponde,
 * O annulla ancora. */
static void connecting_input(void)
{
	connect_standby_check();
	bool cancel = false;
	SceCtrlData pad;
	unsigned pressed = 0;
	if (sceCtrlPeekBufferPositive(0, &pad, 1) >= 0) {
		pressed = pad.buttons & ~G.prev_buttons;
		G.prev_buttons = pad.buttons;
		if (pressed & SCE_CTRL_CIRCLE)
			cancel = true;
	}
	if (V.lock) {
		lock_input(pressed);
		touch_ignore(&G.touch); /* il dito dello sblocco non vale per Annulla */
		g_cancel_pressed = false;
	} else {
		int ev = touch_update(&G.touch);
		if (ev == TG_PRESS && (dw_time_ms() - G.t0 < 350 || tocco_ripetuto(&G.touch))) {
			G.touch.ignore = true;
			ev = TG_NONE;
		}
		const dw_rett zb = dw_fin_pulsante_zona(g_cb_fin, 1, 0);
		bool on = dw_dentro(zb, G.touch.x, G.touch.y);
		g_cancel_pressed = G.touch.down && !G.touch.ignore && on;
		if ((ev == TG_TAP || ev == TG_END) && on &&
		    dw_dentro(zb, G.touch.x0, G.touch.y0))
			cancel = true;
	}
	if (cancel && !G.cancel) {
		G.cancel = true;
		g_cancel_pressed = false;
		uisnd_play(UISND_BACK);
	}
	if (take_power_hold()) { /* tasto di accensione tenuto: si annulla, poi la domanda */
		G.cancel = true;
		G.power_ask = true;
		g_cancel_pressed = false;
	}
}

static bool cb_lost(void *user)
{
	(void)user;
	return G.persa;
}

static bool cb_suspended(void *user)
{
	(void)user;
	return g_sospesa;
}

/* Standby durante il gioco. Se al risveglio la PS5 manda ancora (standby breve) si resta nel gioco e la
 * schermata di blocco, già chiesta da power_cb, si toglie: se no comparirebbe a fine partita, anche
 * minuti dopo (decisione dell'utente, 2026-12-13). Se la partita cade, resta il blocco come sempre. Ogni
 * giro, senza un risveglio, sono due confronti. */
static void gioco_risveglio(void)
{
	const uint32_t falliti = dws_get_state()->st->send_errors;
	if (G.risvegli != g_resume_n) {
		G.risvegli = g_resume_n;
		dw_risveglio_inizia(&G.risveglio, dw_time_ms(), falliti);
		DW_LOGI("gioco: risveglio dallo standby: guardo se la PS5 manda ancora");
	}
	if (!G.risveglio.attivo || g_sospesa) /* un altro standby proprio adesso: si giudica dopo quello */
		return;
	const uint64_t inizio = G.risveglio.inizio_ms;
	const dw_rsv_esito r = dw_risveglio_guarda(&G.risveglio, dw_time_ms(), dws_video_packets(), falliti);
	if (r == DW_RSV_VIVA) {
		g_lock_pending = false;
		g_resumed = false; /* il resto di lock_on_resume, qui sotto */
		power_menu_lock(true, true);
#if DW_STRUMENTI
		if (g_dwl_started)
			dwl_reopen();
#endif
		if (g_psn_refresh_wanted == 0)
			g_psn_refresh_wanted = 2;
		DW_LOGI("gioco: la PS5 manda ancora %u ms dopo il risveglio: si resta nel gioco", (unsigned)(dw_time_ms() - inizio));
	} else if (r == DW_RSV_PERSA) {
		G.persa = true;
		DW_LOGW("gioco: niente dalla PS5 in %u ms dal risveglio: chiudo", (unsigned)(dw_time_ms() - inizio));
	}
}

#if DW_STRUMENTI
/* Misure dopo uno standby in partita: per 15 s dal risveglio una riga ogni 250 ms con Wi-Fi, pacchetti e
 * invii falliti. */
static void sveglia_traccia(void)
{
	static unsigned visti;
	static uint64_t partita, t0, dopo, giro;
	static uint32_t pk0, er0;
	const dws_state *s = dws_get_state();
	const uint64_t ora = dw_time_ms();
	if (partita != G.t_start) { /* i risvegli di prima della partita non contano */
		partita = G.t_start;
		visti = g_resume_n;
		t0 = 0;
		giro = ora;
	}
	if (ora - giro > 200)
		DW_LOGW("sveglia: ciclo della partita fermo %u ms", (unsigned)(ora - giro));
	giro = ora;
	if (visti != g_resume_n) {
		visti = g_resume_n;
		t0 = dopo = ora;
		pk0 = dws_video_packets();
		er0 = s->st->send_errors;
	}
	if (!t0 || ora < dopo)
		return;
	if (ora - t0 > 15000) {
		t0 = 0;
		return;
	}
	dopo = ora + 250;
	int net = -1;
	sceNetCtlInetGetState(&net);
	DW_LOGI("sveglia: +%u ms: Wi-Fi stato %d, pacchetti video +%u, invii falliti +%u, canale ctrl %s", (unsigned)(ora - t0), net,
	        (unsigned)(dws_video_packets() - pk0), (unsigned)(s->st->send_errors - er0), s->st->sess ? "su" : "no");
}

#endif

static bool cb_should_stop(void *user)
{
	(void)user;
#if DW_STRUMENTI
	g_game_ticks++;
#endif
	if (!g_streaming) {
		/* connessione in corso: interfaccia viva e O (o Annulla) per annullare */
		connecting_input();
		static uint64_t next_frame;
		uint64_t now = dw_time_ms();
		if (now >= next_frame) {
			next_frame = now + 30;
			frame(G.via_psn ? overlay_connecting_psn : overlay_connecting, NULL);
		}
	} else {
		menu_tick(); /* menu di Dreamware aperto: un frame ogni ~16 ms */
		if (G.input_live)
			gioco_risveglio();
#if DW_STRUMENTI
		sveglia_traccia();
#endif
	}
#if DW_STRUMENTI
	if (dwl_stop_requested() || g_lat_done) /* "stop" dal PC, misura finita */
		return true;
#endif
	return G.cancel || G.persa;
}

static void cb_streaming(void *user, const dw_stream *st)
{
	(void)user;
	g_streaming = true; /* da qui lo schermo è del decoder: la GPU si ferma */
	DW_LOGI("gioco: stream %dx%d", st->width, st->height);
	dwl_game_keep_head(); /* la connessione, per il file anche se la partita è lunga */
}

#if DW_STRUMENTI
/* Prove dal PC: cattura dello schermo durante il gioco (il frame del decoder
 * che si vede adesso), RGBA con righe da pitch pixel */
/* cattura dello schermo: la copia in RAM è immediata (pochi ms), la scrittura
 * del file si può fare dopo (per le prove: niente pause nel thread della rete) */
static uint8_t *g_cap_buf;
static unsigned g_cap_second;
static size_t g_cap_n;
static SceDisplayFrameBuf g_cap_fb;

static bool capture_grab(void)
{
	memset(&g_cap_fb, 0, sizeof(g_cap_fb));
	g_cap_fb.size = sizeof(g_cap_fb);
	if (sceDisplayGetFrameBuf(&g_cap_fb, SCE_DISPLAY_SETBUF_NEXTFRAME) < 0 || !g_cap_fb.base) {
		DW_LOGW("gioco: cattura non riuscita");
		return false;
	}
	size_t n = (size_t)g_cap_fb.pitch * g_cap_fb.height * 4;
	if (!g_cap_buf)
		g_cap_buf = malloc(2 * 1024 * 1024);
	if (!g_cap_buf || n > 2 * 1024 * 1024)
		return false;
	memcpy(g_cap_buf, g_cap_fb.base, n); /* subito, prima che il decoder riusi il buffer */
	g_cap_n = n;
	return true;
}

static void capture_write(const char *path)
{
	if (!g_cap_n)
		return;
	SceDisplayFrameBuf fb = g_cap_fb;
	size_t n = g_cap_n;
	uint8_t *buf = g_cap_buf;
	g_cap_n = 0;
	FILE *f = fopen(path, "wb");
	if (f) {
		fwrite(buf, 1, n, f);
		fclose(f);
	}
	DW_LOGI("gioco: cattura %s %s (%ux%u, pitch %u)", path, f ? "salvata" : "NON salvata", (unsigned)fb.width,
	        (unsigned)fb.height, (unsigned)fb.pitch);
}

static void capture_display(const char *path)
{
	if (capture_grab())
		capture_write(path);
}
#endif

#if DW_STRUMENTI
/* ------------------------------------------------------------ microfono: prove dal PC */

static void menu_toggle_mic(bool sound);
static void menu_mic_thr_set(int level);

/* argomento di "micsoglia N": solo un numero intero da 1 a 10; un testo, niente o un numero
 * fuori intervallo non cambiano la soglia (né quella salvata) */
static bool mic_thr_parse(const char *s, int *level)
{
	int n = 0, used = 0;
	if (sscanf(s, "%d %n", &n, &used) != 1 || s[used] != '\0' || n < 1 || n > DW_VOICE_THR_LEVELS) {
		DW_LOGW("micsoglia: serve un numero da 1 a %d, soglia non cambiata", DW_VOICE_THR_LEVELS);
		return false;
	}
	*level = n;
	return true;
}

static void mic_cfg_log(const dwm_config *c)
{
	DW_LOGI("microfono: configurazione Opus %d kHz %s, complessità %d; guadagno %.1f, passa-alto %.0f Hz, apertura "
	        "+%.0f dB sul fondo (mai sotto %.0f dBFS), chiusura -%.0f dB, tenuta %u ms, recupero %u frame; terzo "
	        "byte di \"attivo\" %d",
	        c->rate / 1000, c->channels == 2 ? "stereo" : "mono", c->complexity, (double)c->voice.gain,
	        (double)c->voice.hpf_hz, (double)c->voice.open_above_db, (double)c->voice.open_min_dbfs,
	        (double)c->voice.hyst_db, c->voice.hold_ms, c->voice.preroll, c->active_byte ? 1 : 0);
}

/* micset chiave=valore ...: fmt=48s|48m|16m|16s cx=N gain=X hpf=HZ open=DB min=DBFS hyst=DB
 * hold=MS preroll=N byte=0|1 (il thread in corso riparte; con il solo min= no: la soglia
 * cambia dal vivo, come dal menu, ma non si salva) */
static void mic_set_from(const char *args)
{
	dwm_config c;
	dwm_get_config(&c);
	char key[16], val[16];
	int used = 0;
	const char *p = args;
	while (sscanf(p, " %15[^= ]=%15s%n", key, val, &used) == 2) {
		p += used;
		if (strcmp(key, "fmt") == 0) {
			c.rate = val[0] == '1' ? 16000 : 48000;
			c.channels = strchr(val, 'm') ? 1 : 2;
		} else if (strcmp(key, "cx") == 0)
			c.complexity = atoi(val);
		else if (strcmp(key, "gain") == 0)
			c.voice.gain = strtof(val, NULL);
		else if (strcmp(key, "hpf") == 0)
			c.voice.hpf_hz = strtof(val, NULL);
		else if (strcmp(key, "open") == 0)
			c.voice.open_above_db = strtof(val, NULL);
		else if (strcmp(key, "min") == 0)
			c.voice.open_min_dbfs = strtof(val, NULL);
		else if (strcmp(key, "hyst") == 0)
			c.voice.hyst_db = strtof(val, NULL);
		else if (strcmp(key, "hold") == 0)
			c.voice.hold_ms = (unsigned)atoi(val);
		else if (strcmp(key, "preroll") == 0)
			c.voice.preroll = (unsigned)atoi(val);
		else if (strcmp(key, "byte") == 0)
			c.active_byte = atoi(val) ? 1 : 0;
		else
			DW_LOGW("micset: chiave sconosciuta \"%s\"", key);
	}
	dwm_set_config(&c);
	dwm_get_config(&c);
	mic_cfg_log(&c);
}

static void mic_stat_log(void)
{
	dwm_stats ms = dwm_get_stats();
	const dws_state *ds = dws_get_state();
	DW_LOGI("microfono: impostazione %s, richiesto %s; thread %s%s%s; via %s%s; %u blocchi, %u frame (%u col gate "
	        "aperto, %u aperture), %u codificati, Opus %u µs medi (massimo %u); core %s, %u pacchetti",
	        S.mic ? "acceso" : "spento", dwm_requested() ? "sì" : "no", ms.running ? "vivo" : "fermo",
	        ms.ready ? ", pronto" : "", ms.failed ? ", NON disponibile" : "", dwm_route_name(ms.route),
	        ms.headphones ? ", cuffie" : "", (unsigned)ms.blocks,
	        (unsigned)ms.frames, (unsigned)ms.frames_open, (unsigned)ms.opens, (unsigned)ms.encoded,
	        ms.encoded ? (unsigned)(ms.enc_us_total / ms.encoded) : 0u, (unsigned)ms.enc_us_max,
	        g_streaming && ds->st ? dw_mic_state_name(dw_stream_mic_state(ds->st)) : "fuori dal gioco",
	        ds->st ? (unsigned)ds->st->mic.packets : 0u);
	if (ms.last_error)
		DW_LOGI("microfono: ultimo codice d'errore 0x%08x", (unsigned)ms.last_error);
	float mdb, mthr;
	bool mopen;
	if (dwm_get_meter(&mdb, &mopen, &mthr))
		DW_LOGI("microfono: barra %.1f dBFS, gate %s, soglia d'apertura vera %.1f dBFS; rumore di fondo %.1f dBFS",
		        (double)mdb, mopen ? "aperto" : "chiuso", (double)mthr, (double)ms.noise_db);
	DW_LOGI("microfono: soglia del menu %d su %d (%.0f dBFS)", S.mic_thr, DW_VOICE_THR_LEVELS,
	        (double)dw_voice_thr_level_dbfs(S.mic_thr));
	dwm_config c;
	dwm_get_config(&c);
	mic_cfg_log(&c);
}

/* prova dal PC "audiomodo [0|1]", dentro e fuori dal gioco: 0 = audio di gioco come prima del
 * 2026-12-10, 1 = niente frame tenuti dopo le pause, mai dietro al modo 0, dissolvenze, silenzi
 * morbidi (di serie). Vale dal frame dopo anche in partita e per le partite dopo; non si salva. Da
 * solo scrive il modo in uso. */
static void audio_mode_cmd(const char *cmd)
{
	if (cmd[9] == ' ') {
		const char *v = cmd + 10;
		if ((v[0] == '0' || v[0] == '1') && v[1] == '\0') {
			dwa_set_mode(v[0] - '0');
			return;
		}
		DW_LOGW("prova: audiomodo \"%.8s\" non accettato (0 = comportamento di prima, 1 = nuovo): niente cambio", v);
	}
	int m = dwa_get_mode();
	DW_LOGI("prova: audio modo %d (%s)", m, dwa_mode_name(m));
}

/* comandi dal PC durante il gioco (prove): tap, hold MS, double, menu, back, batt N, shot PERCORSO,
 * mic on|off, micstat, micset ..., micsoglia N, audiomodo [0|1] */
static void game_command(void)
{
	char cmd[128];
	if (!comando_pc(cmd, sizeof(cmd)))
		return;
	/* tap/hold/double provano il tasto PS: quello vero se c'è il plugin */
	const unsigned combo = g_ps_ingame ? DW_CTRL_PS : SCE_CTRL_START | SCE_CTRL_SELECT;
	if (strcmp(cmd, "tap") == 0)
		dwi_inject(combo, 0, 120);
	else if (strncmp(cmd, "hold", 4) == 0)
		dwi_inject(combo, 0, cmd[4] == ' ' ? (unsigned)atoi(cmd + 5) : 800);
	else if (strcmp(cmd, "double") == 0) {
		dwi_inject(combo, 0, 90);
		dwi_inject(combo, 180, 90);
	} else if (strncmp(cmd, "batt ", 5) == 0) { /* batteria finta (0 = vera): prova degli avvisi */
		g_bat_fake = atoi(cmd + 5);
		g_bat_fake_chg = strstr(cmd + 5, " c") != NULL;
		DW_LOGI("gioco: batteria finta %d%%%s", g_bat_fake, g_bat_fake_chg ? " in carica" : "");
	} else if (strcmp(cmd, "menu") == 0) { /* menu di Dreamware */
		dwi_inject(SCE_CTRL_START | SCE_CTRL_SELECT, 0, 120);
		if (!g_ps_ingame) /* senza il PS vero il menu è la doppia pressione */
			dwi_inject(SCE_CTRL_START | SCE_CTRL_SELECT, 300, 120);
	} else if (strcmp(cmd, "back") == 0) { /* Start+Select tenuti: torna a Dreamware */
		dwi_inject(SCE_CTRL_START | SCE_CTRL_SELECT, 0, 1100);
	} else if (strcmp(cmd, "riposo") == 0) { /* come Disconnetti con la PS5 in riposo (prove: "stop" la lascia accesa) */
		G.goto_bed = true;
		G.test_quit = true;
	} else if (strncmp(cmd, "btn ", 4) == 0) { /* btn MASCHERA_HEX RITARDO DURATA [...]: tasti SCE_CTRL_* */
		const char *p = cmd + 4;
		unsigned mask, delay, hold;
		int used;
		while (sscanf(p, "%x %u %u%n", &mask, &delay, &hold, &used) == 3) {
			dwi_inject(mask, delay, hold);
			p += used;
		}
	} else if (strncmp(cmd, "shot", 4) == 0)
		capture_display(cmd[4] == ' ' && cmd[5] ? cmd + 5 : DATA_DIR "/game.rgba");
	else if (strcmp(cmd, "mic on") == 0 || strcmp(cmd, "mic off") == 0) { /* come la riga del menu in gioco */
		if ((cmd[5] == 'n') != S.mic)
			menu_toggle_mic(false);
	} else if (strcmp(cmd, "micstat") == 0)
		mic_stat_log();
	else if (strncmp(cmd, "micset", 6) == 0)
		mic_set_from(cmd + 6);
	else if (strncmp(cmd, "micsoglia ", 10) == 0) { /* come la riga "Soglia del microfono" del menu */
		int lv;
		if (mic_thr_parse(cmd + 10, &lv))
			menu_mic_thr_set(lv);
	} else if (strcmp(cmd, "audiomodo") == 0 || strncmp(cmd, "audiomodo ", 10) == 0)
		audio_mode_cmd(cmd);
	else
		DW_LOGW("comando sconosciuto in gioco: %s", cmd_for_log(cmd));
	log_done(cmd);
}
#endif

/* ------------------------------------------------------------ menu in gioco */

/* Menu di Dreamware sopra il gioco (Start+Select insieme). Il gioco
 * continua sotto, dal vivo: il decoder smette di mettere i frame sullo schermo
 * e la GPU disegna l'ultimo, scurito, con il menu sopra. Alla console arriva
 * il controller fermo finché il menu è aperto. */
/* Impostazioni di sistema NON sono qui (scelta dell'utente, 2026-12-07): dal gioco
 * bisognava chiudere la partita, e la Vita non dice alle app quando le
 * impostazioni si chiudono (provati ON_RESUME di AppMgr, la sospensione dell'app,
 * SCE_CTRL_INTERCEPTED e isSystemUiOverlaid): tornare in partita costava come
 * ricollegarsi dall'elenco. Restano nella categoria Sistema dell'XMB. */
/* i suoni dei menu solo nell'XMB; il microfono subito dopo il volume (l'audio sta insieme),
 * la sua soglia subito sotto */
enum { MI_RESUME, MI_VOLUME, MI_MIC, MI_MIC_THR, MI_BRIGHT, MI_STATS, MI_DISCONNECT, MI_COUNT };
/* volume di sistema 0..30 (altoparlante, cuffie, Bluetooth): 10 passi da 3,
 * 0 = silenzio */
#define VOLUME_MAX 30
#define VOLUME_LEVELS 10
#define BRIGHT_LEVELS 10
#define MENU_FRAME_US 16000

static struct {
	bool open;
	bool closing; /* chiuso, in attesa che l'ultimo frame della GPU sia sullo schermo */
	uint64_t closing_until;
	int sel, frames;
	float sel_pos;
	dw_molla sp; /* fine corsa elastico del riquadro di selezione */
	unsigned prev, prev_dirs, last_vcount;
	uint64_t next_repeat, t_last_us;
	void *fb[4];
	int nfb;
	bool mapped[4], all_mapped;
	int bright_max, level; /* luminosità: massimo del sistema e livello 1..BRIGHT_LEVELS */
	int volume;            /* volume di sistema 0..VOLUME_MAX (-1 = non letto) */
	uint64_t volume_read_ms; /* ultima lettura: i tasti del volume della Vita lo cambiano anche col menu aperto */
	int volume_req;          /* ultimo volume chiesto (-1 = nessuno): se il sistema lo limita (AVLS) non si richiede */
	touch_t touch;
	/* conferma di Disconnetti, dentro il menu (il ciclo della rete non si ferma) */
	bool confirm;
	uint64_t confirm_ms;
	int confirm_pressed; /* pulsante sotto il dito: 1 = sì, 2 = no */
	int confirm_kind;    /* 0 Disconnetti, 1 Spegnere la Vita (tasto di accensione tenuto) */
	bool confirm_only;   /* menu aperto solo per "Spegnere la Vita?": Annulla torna al gioco */
	/* g_resume_n e g_suspend_n all'apertura: allo standby (o al risveglio) la conferma si chiude */
	unsigned confirm_resume0, confirm_suspend0;
} M;

#if DW_STRUMENTI
/* prove dal PC, fuori dal gioco: livello della voce finto per la riga della soglia
 * nell'anteprima del menu (micbarprova; dw_voice_meter_pack, 0 = niente barra) e rumore di
 * fondo finto, da cui la soglia d'apertura vera come la calcola il gate */
#define MIC_FAKE_NOISE_DB (-85.0f) /* stanza tranquilla dopo la porta VOICE (prova del 2026-12-09) */
static int g_meter_fake;
static float g_meter_fake_noise = MIC_FAKE_NOISE_DB;
#endif

/* geometria del menu (disegno e tocchi) */
/* le misure sono in dw/misure.h: 7 voci da 60 px (6,9 mm), il nome della PS5 a destra del titolo */
#define MENU_PX DW_GIOCO_X
#define MENU_PY DW_GIOCO_Y
#define MENU_PW DW_GIOCO_W
#define MENU_PH DW_GIOCO_H
#define MENU_Y0 DW_GIOCO_RIGA /* riga della prima voce */
#define MENU_STEP DW_GIOCO_PASSO /* una riga per voce: il riquadro di selezione la copre tutta */
#define MENU_SEL_UP DW_GIOCO_SU
#define MENU_SEL_H DW_GIOCO_PASSO
#define MENU_BAR_X DW_GIOCO_BARRA_X /* barre a 10 segmenti da 20 px + 4 */
#define MENU_SEG DW_GIOCO_SEG
#define MENU_STATS_X 560 /* pannello delle statistiche, a destra; sotto, i popup */
#define MENU_STATS_W 344

/* popup col menu in gioco aperto (anche nell'anteprima): sotto il pannello delle statistiche,
 * lontano dai suggerimenti in fondo al pannello delle voci */
static void draw_toast_menu(void)
{
	if (!toast_rimanda())
		draw_toast(MENU_STATS_X, MENU_STATS_X + MENU_STATS_W);
}

/* voce del menu sotto il punto (-1 = nessuna) */
static int menu_row_at(int x, int y)
{
	const int r = dw_gioco_riga_a(x, y);
	return r < MI_COUNT ? r : -1;
}

/* righe con la barra a 10 segmenti: sinistra/destra e il dito regolano, X non fa niente */
static bool menu_bar_row(int r)
{
	return r == MI_VOLUME || r == MI_MIC_THR || r == MI_BRIGHT;
}

/* livello di una riga con la barra (il volume al segmento più vicino) */
static int menu_bar_value(int r)
{
	return r == MI_BRIGHT ? M.level : r == MI_MIC_THR ? S.mic_thr : M.volume < 0 ? 0 : (M.volume + 1) / 3;
}

/* livello della barra sotto la x del dito (segmento l = livello l) */
static int menu_bar_level(int x, int min_level)
{
	int l = x < MENU_BAR_X ? 0 : (x - MENU_BAR_X) / MENU_SEG + 1;
	return l < min_level ? min_level : l > 10 ? 10 : l;
}

static void volume_read(void)
{
	int v = -1;
	if (sceAVConfigGetSystemVol(&v) < 0 || v < 0 || v > VOLUME_MAX)
		v = -1;
	if (v != M.volume) {
		DW_LOGI("menu: volume di sistema %d", v);
		M.volume_req = -1; /* cambiato (anche dai tasti della Vita): si può richiedere tutto */
	}
	M.volume = v;
	M.volume_read_ms = dw_time_ms();
}

/* volume a uno dei VOLUME_LEVELS livelli della barra (0 = muto) */
static void volume_set_level(int lv)
{
	if (M.volume < 0)
		return;
	lv = lv < 0 ? 0 : lv > VOLUME_LEVELS ? VOLUME_LEVELS : lv;
	int v = lv * VOLUME_MAX / VOLUME_LEVELS;
	if (v == M.volume || v == M.volume_req)
		return; /* agli estremi, o già chiesto e limitato dal sistema: niente chiamate inutili */
	int old = M.volume;
	int r = sceAVConfigSetSystemVol(v);
	DW_LOGI("menu: volume %d -> %d (0x%08x)", M.volume, v, (unsigned)r);
	volume_read(); /* il valore vero (es. limite delle cuffie AVLS); azzera volume_req se è cambiato */
	M.volume_req = v;
	if (M.volume != old)
		uisnd_play(UISND_TICK); /* si sente il volume nuovo */
}

static void volume_step(int dir)
{
	if (M.volume < 0)
		return;
	/* al passo di 3 più vicino nella direzione scelta (il volume può essere a
	 * qualsiasi valore 0..30, cambiato con i tasti della Vita) */
	volume_set_level(dir > 0 ? M.volume / 3 + 1 : (M.volume + 2) / 3 - 1);
}

/* Soglia del microfono (menu principale, menu in gioco, comando micsoglia): subito al
 * thread del microfono, se c'è (dal frame dopo, senza ripartire né pause) */
static void mic_thr_set(int level)
{
	S.mic_thr = dw_voice_thr_level_clamp(level);
	dwm_set_threshold(S.mic_thr);
	DW_LOGI("ui: soglia del microfono %d su %d (%.0f dBFS)", S.mic_thr, DW_VOICE_THR_LEVELS,
	        (double)dw_voice_thr_level_dbfs(S.mic_thr));
}

/* soglia cambiata nel menu in gioco: salvata a fine partita, come le altre scelte del menu */
static void menu_mic_thr_set(int level)
{
	int nl = dw_voice_thr_level_clamp(level);
	if (nl == S.mic_thr)
		return; /* agli estremi niente da fare */
	mic_thr_set(nl);
	G.settings_dirty = true;
	uisnd_play(UISND_TICK);
}

static void brightness_read(void)
{
	int max = 0, cur = 0;
	if (sceAVConfigGetDisplayMaxBrightness(&max) < 0 || max <= 0)
		max = 65536;
	int r = sceRegMgrGetKeyInt("/CONFIG/DISPLAY", "brightness", &cur);
	M.bright_max = max;
	M.level = r >= 0 && cur > 0 ? (int)lroundf((float)cur * BRIGHT_LEVELS / (float)max) : BRIGHT_LEVELS / 2;
	M.level = M.level < 1 ? 1 : M.level > BRIGHT_LEVELS ? BRIGHT_LEVELS : M.level;
	DW_LOGI("menu: luminosità %d su %d (registro 0x%08x), livello %d", cur, max, (unsigned)r, M.level);
	g_bright_level = M.level;
}

static void brightness_set(int level)
{
	M.level = level < 1 ? 1 : level > BRIGHT_LEVELS ? BRIGHT_LEVELS : level;
	int v = M.bright_max * M.level / BRIGHT_LEVELS;
	int r = sceAVConfigSetDisplayBrightness(v);
	int w = sceRegMgrSetKeyInt("/CONFIG/DISPLAY", "brightness", v); /* resta anche fuori da Dreamware */
	DW_LOGI("menu: luminosità livello %d = %d (0x%08x, registro 0x%08x)", M.level, v, (unsigned)r, (unsigned)w);
	g_bright_level = M.level;
}

static void menu_open(void)
{
	size_t size = 0;
	M.nfb = dwv_frame_buffers(M.fb, &size, 4);
	M.all_mapped = M.nfb > 0;
	for (int i = 0; i < M.nfb; i++) {
		int r = sceGxmMapMemory(M.fb[i], (SceSize)size, SCE_GXM_MEMORY_ATTRIB_READ);
		M.mapped[i] = r >= 0;
		M.all_mapped = M.all_mapped && M.mapped[i];
		if (r < 0)
			DW_LOGW("menu: sceGxmMapMemory del buffer %d: 0x%08x", i, (unsigned)r);
	}
	brightness_read();
	volume_read();
	dwv_set_overlay(true);
	M.open = true;
	M.sel = MI_RESUME;
	M.sel_pos = 0.0f;
	memset(&M.sp, 0, sizeof(M.sp));
	M.frames = 0;
	M.prev = ~0u; /* i tasti già premuti (Start+Select) non contano */
	/* le frecce già tenute non muovono il cursore (né si ripetono) finché non si
	 * premono di nuovo */
	M.prev_dirs = SCE_CTRL_UP | SCE_CTRL_DOWN | SCE_CTRL_LEFT | SCE_CTRL_RIGHT;
	M.next_repeat = UINT64_MAX;
	touch_ignore(&M.touch); /* il dito già appoggiato (sul gioco) non conta */
	M.volume_req = -1;
	M.confirm = false;
	M.confirm_pressed = 0;
	M.confirm_kind = 0;
	M.confirm_only = false;
	M.last_vcount = ~0u;
	M.t_last_us = dw_time_us();
	DW_LOGI("menu: aperto");
}

/* Il decoder riprende a mostrare i frame solo quando l'ultimo frame della GPU
 * è sullo schermo (due vblank), altrimenti il menu potrebbe ricomparire per un
 * frame. L'attesa non blocca il ciclo della rete (il buffer di ricezione è
 * piccolo: 33 ms fermi costano frame persi): la chiusura finisce in menu_tick. */
static void menu_release_gpu(void)
{
	uig_finish(); /* la GPU non legge più i buffer del video */
	for (int i = 0; i < M.nfb; i++)
		if (M.mapped[i]) {
			sceGxmUnmapMemory(M.fb[i]);
			M.mapped[i] = false;
		}
	M.all_mapped = false;
}

static void osd_update(void);

static void menu_finish_close(void)
{
	menu_release_gpu();
	osd_update(); /* statistiche a schermo accese o spente dal menu: subito */
	dwv_set_overlay(false);
	M.closing = false;
	DW_LOGI("menu: chiuso");
}

static void menu_close(void)
{
	if (!M.open)
		return;
	M.open = false;
	M.closing = true;
	M.closing_until = dw_time_us() + 2 * MENU_FRAME_US + 2000;
	/* alla console riparte tutto subito (stick, touch, tasti nuovi), tranne i
	 * tasti tenuti adesso (quello che ha chiuso il menu, una freccia, R...),
	 * ognuno finché non si rilascia; gesti e touch ripartono da zero */
	unsigned held = dwi_peek_buttons();
	dwi_init();
	dwi_ignore_held(held);
	dwi_ignore_touch_held(); /* anche il dito ancora sullo schermo (es. sulla barra del volume) */
}

/* larghezza di un testo nel font user (dw_text_fit) */
static int menu_text_width(void *user, const char *t)
{
	return uig_text_width((fnt_face *)user, t);
}

static void draw_menu(void)
{
	fnt_face *fb = uig_font(UIG_F_BIG), *ft = uig_font(UIG_F_TITLE), *ftb = uig_font(UIG_F_TITLE_B),
	         *fs = uig_font(UIG_F_SUB), *fsm = uig_font(UIG_F_SMALL);
	static const short titles[MI_COUNT] = {TX_RIPRENDI,   TX_VOLUME, TX_MICROFONO, TX_SOGLIA_DEL_MICROFONO,
	                                       TX_LUMINOSITA, TX_STATISTICHE_A_SCHERMO, TX_DISCONNETTI};
	const char *mic_sub = !S.mic ? TXT(TX_SPENTO_NON_TI_SENTONO)
	                      : dwm_get_stats().failed ? TXT(TX_NON_DISPONIBILE)
	                                               : TXT(TX_ACCESO_TI_SENTONO_NELLA_CHAT);
	const char *subs[MI_COUNT] = {TXT(TX_TORNA_AL_GIOCO), "", mic_sub, "", "", S.stats ? TXT(TX_SI_FPS_DATI_FRAME_PERSI_WI_FI) : TXT(TX_NO),
	                              TXT(TX_CHIUDE_LA_PARTITA_E_TORNA_A)};
	/* livello della voce dal vivo per la riga della soglia: solo col microfono acceso e
	 * pronto (lo scrive il thread del microfono in un int, con la soglia d'apertura vera
	 * dello stesso frame; qui si legge e basta). Nelle anteprime dal PC (micbarprova), e solo
	 * fuori dal gioco, uno finto, con la soglia calcolata come il gate dal rumore finto. */
	float mdb = 0.0f, mthr = 0.0f;
	bool mopen = false, meter;
#if DW_STRUMENTI
	if (V.menu_preview && !g_streaming) {
		meter = dw_voice_meter_unpack(g_meter_fake, &mdb, &mopen, &mthr);
		dwm_config mc;
		dwm_get_config(&mc);
		mthr = fmaxf(g_meter_fake_noise + mc.voice.open_above_db, mc.voice.open_min_dbfs);
	} else
#endif
	{
		meter = S.mic && dwm_get_meter(&mdb, &mopen, &mthr);
	}
	/* pannello delle voci, centrato in altezza (544) */
	int px = MENU_PX, py = MENU_PY, pw = MENU_PW, ph = MENU_PH;
	draw_pannello(px, py, pw, ph);
	uig_text(fb, px + 32, DW_GIOCO_TITOLO, TXT(TX_DREAMWARE), WHITE, 255);
	const int chips = px + 32 + uig_text_width(fb, TXT(TX_DREAMWARE)) + 16;
	draw_chips(chips, DW_GIOCO_TITOLO - 17, 1); /* si gioca: acceso il triangolo verde */
	{
		/* il nome della PS5 a destra del titolo, tagliato se è lungo; "via Internet" sta con il tempo di gioco */
		char who[96];
		const int spazio = px + pw - 32 - (chips + 4 * 14 + 16);
		dw_text_fit(who, sizeof(who), G.name ? G.name : "", spazio, menu_text_width, fs);
		uig_text(fs, px + pw - 32 - uig_text_width(fs, who), DW_GIOCO_TITOLO - 1, who, SUBTLE, 220);
	}
	int y0 = MENU_Y0, step = MENU_STEP;
	/* fine corsa, la metà che nell'XMB e mai oltre 5 px dalla prima e dall'ultima riga: le
	 * righe sono vicine, e così il riquadro non copre il nome della PS5 né la riga dei
	 * suggerimenti (anche con le frecce premute di fila) */
	int hb = y0 + (int)(M.sel_pos * step) + (int)(M.sp.p * 0.5f);
	const int hb_min = y0 - 5, hb_max = y0 + (MI_COUNT - 1) * step + 5;
	hb = hb < hb_min ? hb_min : hb > hb_max ? hb_max : hb;
	draw_select_bar(px + 14, hb - MENU_SEL_UP, pw - 28, MENU_SEL_H, cat_accent(1), 255); /* come l'XMB, colore di In gioco */
	int on = (int)lroundf(M.sel_pos); /* la riga sotto la barra: testo nei colori della barra */
	for (int i = 0; i < MI_COUNT; i++) {
		int base = y0 + i * step;
		bool sel = i == M.sel, onb = i == on;
		unsigned a = 255;
		uint32_t tc = onb ? g_th->bar_text : g_th->text_dim, sc = onb ? g_th->bar_sub : SUBTLE;
		const char *title = TXT(titles[i]);
		if (i == MI_MIC_THR && uig_text_width(sel ? ftb : ft, title) > pw - 36 - 28)
			title = TXT(TX_SOGLIA); /* non dovrebbe servire: "Soglia del microfono" sta largo nei 406 px */
		uig_text(sel ? ftb : ft, px + 36, base - 6, title, tc, a);
		if (menu_bar_row(i)) {
			/* barra a 10 segmenti; il volume si mostra al segmento più vicino */
			int filled = menu_bar_value(i);
			int bx = px + 36, by = base + 8, seg = 20, gap = 4; /* 240 px: ~70% della prima versione */
			for (int l = 1; l <= 10; l++)
				uig_tondo(bx + (l - 1) * (seg + gap), by, seg, DW_GIOCO_BARRA_H, DW_R_SEG / 2, onb ? tc : (l <= filled ? cat_accent(1) : sc),
				          l <= filled ? a : (onb ? 60 : 90)); /* sulla barra: pieno scuro, vuoto tenue */
			if (i == MI_MIC_THR && meter) {
				/* livello della voce sulla stessa scala della soglia (il livello N finisce col
				 * segmento N): una linea sotto i segmenti, verde (In gioco) col gate aperto,
				 * e un segno sulla soglia d'apertura vera, quella che il gate confronta: in una
				 * stanza tranquilla quella del livello (alla fine della parte piena; anche
				 * quella di micset min=), col rumore di fondo alto più su (oltre la parte
				 * piena: la soglia l'ha alzata il rumore, abbassarla non cambia niente) */
				const int span = 10 * (seg + gap) - gap, my = by + DW_GIOCO_BARRA_H + 3, mh = 4;
				int mw = (int)lroundf(dw_voice_thr_scale(mdb) * (float)(seg + gap)) - gap / 2;
				mw = mw < 0 ? 0 : mw > span ? span : mw;
				uig_rect(bx, my, span, mh, onb ? tc : sc, onb ? 40 : 50); /* la scala, tenue */
				if (mw > 0 && mopen) {
					uig_rect(bx, my, mw, mh, cat_accent(1), 255);
					/* sulla barra di selezione il verde a metà verso il testo della barra: sul
					 * grigio chiaro di Grafite il verde pieno si leggeva poco (~1,6:1, ora
					 * ~3,5:1); su Grigio PS1 (barra scura) diventa più chiaro, ~5,7:1 */
					if (onb)
						uig_rect(bx, my, mw, mh, tc, 128);
				} else if (mw > 0) {
					uig_rect(bx, my, mw, mh, onb ? tc : sc, onb ? 120 : 160);
				}
				int tx = bx + (int)lroundf(dw_voice_thr_scale(mthr) * (float)(seg + gap)) - gap / 2 - 1;
				uig_rect(tx, by - 3, 2, my + mh - (by - 3), onb ? tc : WHITE, 255);
			}
			char lv[24];
			if (i == MI_BRIGHT)
				snprintf(lv, sizeof(lv), "%d/%d", M.level, BRIGHT_LEVELS);
			else if (i == MI_MIC_THR)
				snprintf(lv, sizeof(lv), "%d/%d", S.mic_thr, DW_VOICE_THR_LEVELS);
			else if (M.volume == 0)
				snprintf(lv, sizeof(lv), "%s", TXT(TX_MUTO));
			else if (M.volume > 0)
				snprintf(lv, sizeof(lv), "%d/%d", M.volume, VOLUME_MAX);
			else
				snprintf(lv, sizeof(lv), "?");
			uig_text(fsm, bx + 10 * (seg + gap) + 8, by + DW_GIOCO_BARRA_H, lv, tc, a);
		} else {
			uig_text(fs, px + 36, base + 16, subs[i], sc, a);
		}
	}
	/* statistiche dal vivo: in alto alla pari del pannello delle voci, il titolo
	 * sulla stessa riga di "Dreamware". Il nome della rete c'è sempre, anche nelle anteprime
	 * dal PC senza partita: in partita sopra il segnale ("Wi-Fi: NOME", "Segnale 88% (-56
	 * dBm)"; senza nome la riga di prima, "Wi-Fi 88% (-56 dBm)"), senza partita sotto la
	 * batteria. */
	const dws_state *st = dws_get_state();
	bool live = st && st->st;
	int sx = MENU_STATS_X, sy = py, sw = MENU_STATS_W, line_step = 30, ly0 = sy + 90;
	/* "Wi-Fi: NOME" tagliato con "…" alla larghezza del pannello: una volta per nome (in
	 * cache, letto fuori dal ciclo dello stream: qui nessuna chiamata di sistema) */
	static char net_line[96];
	static unsigned net_line_gen = ~0u;
	if (net_line_gen != g_net_name_gen) {
		net_line_gen = g_net_name_gen;
		net_line[0] = '\0';
		if (g_net_name[0]) {
			char full[sizeof("Wi-Fi: ") + sizeof(g_net_name)];
			snprintf(full, sizeof(full), "Wi-Fi: %s", g_net_name);
			dw_text_fit(net_line, sizeof(net_line), full, sw - 56, menu_text_width, fs);
		}
	}
	bool has_net = net_line[0] != '\0';
	/* righe: batteria, in partita le cinque della partita e il segnale, il nome della rete;
	 * il pannello si allunga solo con otto righe (30 px sotto l'ultima, come prima) */
	int lines = 1 + (live ? 6 : 0) + (has_net ? 1 : 0);
	int sh = 90 + (lines - 1) * line_step + 30;
	if (sh < 300)
		sh = 300;
	draw_pannello(sx, sy, sw, sh);
	uig_text(ftb, sx + 28, sy + 50, TXT(TX_STATISTICHE), WHITE, 255);
	char line[96], num[16];
	/* batteria per prima (anche senza statistiche): in carica o tempo stimato */
	bool charging;
	int mins, bat = battery_read(&charging, &mins);
	if (bat < 0)
		snprintf(line, sizeof(line), "%s", TXT(TX_BATTERIA_NON_DISPONIBILE));
	else if (charging)
		dwt_componi(line, sizeof(line), TXT(TX_BATTERIA_PERCENTO_IN_CARICA), (dwt_valori){.n = {bat}});
	else if (mins > 0 && mins < 24 * 60)
		snprintf(num, sizeof(num), "%02d", mins % 60), dwt_componi(line, sizeof(line), TXT(TX_BATTERIA_PERCENTO_CIRCA_H_MIN), (dwt_valori){.s = {num}, .n = {bat, mins / 60}});
	else
		dwt_componi(line, sizeof(line), TXT(TX_BATTERIA_PERCENTO), (dwt_valori){.n = {bat}});
	uig_text(fs, sx + 28, ly0, line, bat >= 0 && bat <= 20 && !charging ? g_th->warn_text : WHITE, 255);
	if (bat >= 0 && charging) /* in carica: lo stesso fulmine della barra in alto */
		uig_icon(UIG_ICON_BOLT, (float)(sx + 28 + uig_text_width(fs, line) + 16), (float)(ly0 - 7), 30, g_th->accent[2], 255);
	int ly = ly0 + line_step;
	if (live) {
		dwt_componi(line, sizeof(line), TXT(TX_VIDEO_X_FPS), (dwt_valori){.n = {st->st->width, st->st->height, (int)G.fps}});
		uig_text(fs, sx + 28, ly, line, WHITE, 230);
		ly += line_step;
		/* qualità chiesta alla PS5 per questa partita (Impostazioni > In gioco > Qualità video) */
		dwt_componi(line, sizeof(line), TXT(TX_QUALITA_MBIT_S),
		            (dwt_valori){.s = {TXT(k_quality[G.quality].name), G.vsync ? "" : TXT(TX_TEARING)}, .n = {k_quality[G.quality].kbps / 1000}});
		uig_text(fs, sx + 28, ly, line, WHITE, 230);
		ly += line_step;
		dwt_componi(line, sizeof(line), TXT(TX_DATI_MBIT_S), (dwt_valori){.s = {dwt_decimi(num, sizeof(num), lng_lingua(), G.kbps / 100)}});
		uig_text(fs, sx + 28, ly, line, WHITE, 230);
		ly += line_step;
		dwt_componi(line, sizeof(line), TXT(TX_FRAME_PERSI_MIN_PERCENTO_TOTALE),
		            (dwt_valori){.s = {dwt_decimi(num, sizeof(num), lng_lingua(), G.lost_pm)}, .n = {(int)G.lost_min}});
		uig_text(fs, sx + 28, ly, line, WHITE, 230);
		ly += line_step;
		snprintf(num, sizeof(num), "%02u", G.seconds % 60);
		dwt_componi(line, sizeof(line), TXT(TX_IN_GIOCO_DA), (dwt_valori){.s = {num}, .n = {(int)(G.seconds / 60)}});
		if (G.via_psn) /* " · via Internet": prima stava sotto il titolo, accanto al nome della PS5 */
			dw_strlcpy(line + strlen(line), TXT(TX_VIA_INTERNET), sizeof(line) - strlen(line));
		uig_text(fs, sx + 28, ly, line, WHITE, 230);
		ly += line_step;
		if (has_net) {
			uig_text(fs, sx + 28, ly, net_line, WHITE, 230);
			ly += line_step;
			if (G.rssi_pct >= 0)
				dwt_componi(line, sizeof(line), TXT(TX_SEGNALE_PERCENTO_DBM), (dwt_valori){.n = {G.rssi_pct, G.rssi_dbm}});
			else
				snprintf(line, sizeof(line), "%s", TXT(TX_SEGNALE_NON_DISPONIBILE));
		} else if (G.rssi_pct >= 0) {
			dwt_componi(line, sizeof(line), TXT(TX_WI_FI_PERCENTO_DBM), (dwt_valori){.n = {G.rssi_pct, G.rssi_dbm}});
		} else {
			snprintf(line, sizeof(line), "%s", TXT(TX_WI_FI_SEGNALE_NON_DISPONIBILE));
		}
		uig_text(fs, sx + 28, ly, line, WHITE, 230);
	} else if (has_net) {
		uig_text(fs, sx + 28, ly, net_line, WHITE, 230);
	}
	(void)fsm;
	uig_rect(px + 28, py + ph - 44, pw - 56, 1, WHITE, 40); /* separa i suggerimenti dalle voci */
	draw_hint(UIG_F_SMALL, px + 32, py + ph - 16,
	          menu_bar_row(M.sel) ? TXT(TX_REGOLA_MICROFONO_RIPRENDI)
	                              : TXT(TX_SCEGLI_MICROFONO_RIPRENDI),
	          WHITE, 140);
	if (M.confirm) {
		uig_rect(0, 0, UIG_W, UIG_H, GFX_RGB(0, 0, 0), 110);
		bool off = M.confirm_kind == 1;
		dialog4_t d = {off ? TXT(TX_SPEGNERE_LA_PSVITA) : TXT(TX_DISCONNETTERE),
		               off ? TXT(TX_LA_PARTITA_SI_CHIUDE_E_LA) : TXT(TX_LA_PARTITA_SI_CHIUDE_E_TORNI_A),
		               NULL,
		               NULL,
		               off ? TXT(TX_SPEGNI) : TXT(TX_DISCONNETTI),
		               TXT(TX_ANNULLA),
		               TXT(TX_METTI_ANCHE_LA_PS5_IN_RIPOSO),
		               S.rest, NULL, false};
		g_dlg_pressed = M.confirm_pressed;
		overlay_dialog4(&d);
		g_dlg_pressed = 0;
	}
}

static void menu_frame(void)
{
	uint64_t now_us = dw_time_us();
	float dt = clampf((float)(now_us - M.t_last_us) / 1e6f, 0.0f, 0.1f);
	M.t_last_us = now_us;
	float k = 1.0f - expf(-dt * 14.0f);
	M.sel_pos += ((float)M.sel - M.sel_pos) * k;
	dw_molla_passo(&M.sp, dt);
	if (fabsf(M.sel_pos - (float)M.sel) < 0.002f)
		M.sel_pos = (float)M.sel;
	void *fb = dwv_lock_latest();
	if (!fb && M.frames > 0) {
		/* il decoder sta riscrivendo l'unico frame pronto: resta sullo schermo
		 * il frame del menu di prima, si riprova al prossimo giro */
		dwv_unlock();
		M.last_vcount = ~0u;
		return;
	}
	uig_begin_plain();
	if (fb && M.all_mapped)
		uig_video(fb, 105); /* il gioco sotto, scurito */
	else
		uig_rect(0, 0, UIG_W, UIG_H, GFX_RGB(0, 0, 0), 255);
	draw_menu();
	draw_toast_menu(); /* in gioco niente fascia: sotto il pannello delle statistiche */
	uig_end();
	uig_finish(); /* la GPU ha letto il frame: il decoder può riusarlo */
	dwv_unlock();
	if (++M.frames == 2)
		dwv_overlay_shown(); /* il primo frame del menu è sullo schermo */
}

static void menu_tick(void)
{
	if (M.closing && dw_time_us() >= M.closing_until)
		menu_finish_close();
	if (!M.open)
		return;
	/* un frame per ogni refresh dello schermo, senza mai aspettare il vblank:
	 * il ciclo della rete non si ferma */
	unsigned vc = (unsigned)sceDisplayGetVcount();
	if (vc != M.last_vcount) {
		M.last_vcount = vc;
		menu_frame();
	}
	if (dw_time_ms() - M.volume_read_ms >= 500)
		volume_read(); /* cambiato con i tasti del volume della Vita */
}


/* conferma chiusa come O (sound: con il suono del tasto) */
static void menu_confirm_back(bool sound)
{
	if (sound)
		uisnd_play(UISND_BACK);
	M.confirm = false;
	M.confirm_pressed = 0;
	if (M.confirm_only) { /* aperto dal tasto di accensione: si torna al gioco */
		M.confirm_only = false;
		menu_close();
	}
}

/* Conferma di Disconnetti, dentro il menu: X o il pulsante di sinistra chiude
 * la partita, O o il pulsante di destra torna al menu. Per i primi 350 ms niente
 * risposte (un doppio X o un doppio tocco su Disconnetti). false = chiudere. */
static bool menu_confirm_input(unsigned pressed)
{
	/* standby (o risveglio) con la conferma aperta, Disconnetti o "Spegnere la PSVITA?": come O,
	 * prima di guardare i tasti (un X dopo il risveglio non chiude la partita e non spegne) */
	if (g_suspend_n != M.confirm_suspend0 || g_resume_n != M.confirm_resume0) {
		DW_LOGI("menu: conferma chiusa come Annulla (standby)");
		menu_confirm_back(false);
		return true;
	}
	bool young = dw_time_ms() - M.confirm_ms < 350;
	int ev = touch_update(&M.touch);
	if (ev == TG_PRESS && young) {
		M.touch.ignore = true;
		ev = TG_NONE;
	}
	M.confirm_pressed = M.touch.down && !M.touch.ignore ? dialog_casella_at(M.touch.x, M.touch.y) : 0;
	unsigned p = young ? 0 : pressed;
	if (ev == TG_TAP || ev == TG_END) {
		int bt = dialog_casella_at(M.touch.x, M.touch.y);
		if (bt != 0 && bt == dialog_casella_at(M.touch.x0, M.touch.y0))
			p |= bt == 1 ? SCE_CTRL_CROSS : SCE_CTRL_CIRCLE;
	}
	/* casella "metti la PS5 in riposo": triangolo o tocco sulla riga */
	if (ev == TG_TAP && dw_dentro(dw_fin_casella(), M.touch.x0, M.touch.y0))
		p |= SCE_CTRL_TRIANGLE;
	if (p & SCE_CTRL_TRIANGLE) {
		S.rest = !S.rest;
		G.settings_dirty = true; /* salvato a fine partita */
		uisnd_play(UISND_TICK);
		DW_LOGI("menu: PS5 in riposo all'uscita: %s", S.rest ? "sì" : "no");
	}
	if (p & SCE_CTRL_CROSS) {
		uisnd_play(UISND_SELECT);
		M.confirm = false;
		M.confirm_pressed = 0;
		G.goto_bed = S.rest;
		G.poweroff = M.confirm_kind == 1;
		menu_close();
		G.menu_exit = true;
		return false;
	}
	if (p & SCE_CTRL_CIRCLE)
		menu_confirm_back(true);
	return true;
}

/* Microfono acceso o spento dal menu in gioco (riga "Microfono" o quadrato da qualunque
 * riga): vale subito (il thread parte o si ferma al giro dopo, la PS5 lo sa dal core) e si
 * salva a fine partita, come le altre scelte del menu. */
static void menu_toggle_mic(bool sound)
{
	S.mic = !S.mic;
	G.settings_dirty = true;
	G.mic_announced = true; /* lo dice già il popup: niente avviso sul gioco dopo */
	dwm_request(S.mic);
	if (sound)
		uisnd_play(UISND_SELECT);
	toast(S.mic ? TOAST_OK : TOAST_INFO, S.mic ? TXT(TX_MICROFONO_ACCESO) : TXT(TX_MICROFONO_SPENTO));
	DW_LOGI("menu: microfono %s", S.mic ? "acceso" : "spento");
}

/* tasti del menu; false = chiudere la partita */
static bool menu_input(void)
{
	unsigned b = dwi_peek_buttons();
	unsigned pressed = b & ~M.prev;
	M.prev = b;
	unsigned dirs = b & (SCE_CTRL_UP | SCE_CTRL_DOWN | SCE_CTRL_LEFT | SCE_CTRL_RIGHT);
	unsigned step = dirs & ~M.prev_dirs;
	unsigned fresh = step; /* senza le ripetizioni */
	uint64_t now = dw_time_ms();
	if (step)
		M.next_repeat = now + 320;
	else if (dirs && now >= M.next_repeat) {
		step = dirs;
		M.next_repeat = now + 110;
	}
	M.prev_dirs = dirs;
	if (M.confirm)
		return menu_confirm_input(pressed);
	int old_sel = M.sel;
	if ((step & SCE_CTRL_DOWN) && M.sel + 1 < MI_COUNT)
		M.sel++;
	if ((step & SCE_CTRL_UP) && M.sel > 0)
		M.sel--;
	if (M.sel != old_sel)
		uisnd_play(UISND_MOVE);
	if ((fresh & SCE_CTRL_DOWN) && old_sel == MI_COUNT - 1)
		dw_molla_colpo(&M.sp, 380.0f); /* contro la fine: colpetto elastico */
	if ((fresh & SCE_CTRL_UP) && old_sel == 0)
		dw_molla_colpo(&M.sp, -380.0f);
	if (M.sel == MI_BRIGHT && (step & (SCE_CTRL_LEFT | SCE_CTRL_RIGHT))) {
		int nl = M.level + ((step & SCE_CTRL_RIGHT) ? 1 : -1);
		if (nl >= 1 && nl <= BRIGHT_LEVELS) { /* agli estremi niente scritture inutili */
			brightness_set(nl);
			uisnd_play(UISND_TICK);
		}
	}
	if (M.sel == MI_VOLUME && (step & (SCE_CTRL_LEFT | SCE_CTRL_RIGHT)))
		volume_step((step & SCE_CTRL_RIGHT) ? 1 : -1);
	if (M.sel == MI_MIC_THR && (step & (SCE_CTRL_LEFT | SCE_CTRL_RIGHT)))
		menu_mic_thr_set(S.mic_thr + ((step & SCE_CTRL_RIGHT) ? 1 : -1)); /* dal vivo, anche col microfono spento */
	/* Tocchi: il dito sceglie la voce subito; sulle altre voci il tocco vale X
	 * al sollevarsi del dito. Le barre: toccate sui segmenti (con un piccolo
	 * margine: a sinistra del primo = muto) vanno al livello sotto il dito, anche
	 * trascinando; un trascinamento orizzontale da un altro punto della riga
	 * sposta il livello di un passo ogni segmento percorso. */
	int tev = touch_update(&M.touch);
	if (tev == TG_PRESS) {
		int r = menu_row_at(M.touch.x0, M.touch.y0);
		M.touch.on_item = r >= 0;
		M.touch.base_a = r;
		if (r >= 0 && r != M.sel) {
			M.sel = r;
			uisnd_play(UISND_MOVE);
		}
		/* sui segmenti il livello va sotto il dito; sulla scritta no: "Volume" sceglie solo la riga */
		M.touch.on_bar = r >= 0 && menu_bar_row(r) && dw_dentro(dw_gioco_barra(r), M.touch.x0, M.touch.y0);
		M.touch.base_b = menu_bar_value(r); /* livello all'inizio */
		M.volume_req = -1;
	}
	bool bar_row = M.touch.on_item && menu_bar_row(M.touch.base_a);
	bool adjust = false;
	int want = 0;
	if (bar_row && M.touch.on_bar && (tev == TG_PRESS || tev == TG_DRAG)) {
		adjust = true;
		want = menu_bar_level(M.touch.x, M.touch.base_a == MI_VOLUME ? 0 : 1); /* a sinistra del primo: muto solo il volume */
	} else if (bar_row && tev == TG_DRAG && M.touch.axis == 'h') {
		adjust = true;
		want = M.touch.base_b + (M.touch.x - M.touch.x0) / MENU_SEG;
	}
	if (adjust) {
		if (M.touch.base_a == MI_VOLUME)
			volume_set_level(want); /* limitato a 0..VOLUME_LEVELS */
		else if (M.touch.base_a == MI_MIC_THR)
			menu_mic_thr_set(want); /* limitato a 1..10 */
		else {
			int nl = want < 1 ? 1 : want > BRIGHT_LEVELS ? BRIGHT_LEVELS : want;
			if (nl != M.level) {
				brightness_set(nl);
				uisnd_play(UISND_TICK);
			}
		}
	}
	if (tev == TG_TAP && M.touch.on_item && !bar_row && menu_row_at(M.touch.x, M.touch.y) == M.touch.base_a)
		pressed |= SCE_CTRL_CROSS;
	if (pressed & SCE_CTRL_CIRCLE) {
		uisnd_play(UISND_BACK);
		menu_close();
		return true;
	}
	if (pressed & SCE_CTRL_SQUARE) { /* microfono da qualunque riga: Start+Select, quadrato, cerchio */
		menu_toggle_mic(true);
		return true;
	}
	if (pressed & SCE_CTRL_CROSS) {
		if (!menu_bar_row(M.sel))
			uisnd_play(M.sel == MI_RESUME ? UISND_BACK : UISND_SELECT);
		switch (M.sel) {
		case MI_RESUME:
			menu_close();
			break;
		case MI_MIC:
			menu_toggle_mic(false);
			break;
		case MI_STATS:
			S.stats = !S.stats;
			G.settings_dirty = true; /* salvato a fine partita: niente scritture su ux0 nel ciclo della rete */
			break;
		case MI_DISCONNECT: /* prima la conferma */
			M.confirm = true;
			M.confirm_kind = 0;
			M.confirm_resume0 = g_resume_n;
			M.confirm_suspend0 = g_suspend_n;
			M.confirm_ms = dw_time_ms();
			M.confirm_pressed = 0;
			touch_ignore(&M.touch);
			break;
		default:
			break;
		}
	}
	return true;
}

/* Statistiche a schermo: un riquadro piccolo nell'angolo in alto a sinistra,
 * disegnato dal processore una volta al secondo in RAM e copiato dal decoder in
 * ogni frame prima di mostrarlo (la GPU resta ferma: nessuna latenza in più).
 * Due buffer: si scrive in quello libero e poi lo si passa al decoder. */
#define OSD_W 480
#define OSD_H 28
static uint32_t g_osd[2][OSD_W * OSD_H];
static int g_osd_cur;

static void osd_update(void)
{
	if (!S.stats) {
		dwv_set_osd(DWV_OSD_STATS, NULL, 0, 0, 0, 0, 0);
		return;
	}
	char line[128], num[16];
	dwt_componi(line, sizeof(line), TXT(TX_FPS_MBIT_S_PERSI_MIN),
	            (dwt_valori){.s = {dwt_decimi(num, sizeof(num), lng_lingua(), G.kbps / 100)}, .n = {(int)G.fps, (int)G.lost_min}});
	size_t n = strlen(line);
	if (G.rssi_pct >= 0)
		dwt_componi(line + n, sizeof(line) - n, TXT(TX_WI_FI_PERCENTO), (dwt_valori){.n = {G.rssi_pct}});
	fnt_face *f = uig_font(UIG_F_SMALL);
	int w = fnt_measure(f, line) + 24;
	if (w > OSD_W)
		w = OSD_W;
	int b = 1 - g_osd_cur;
	gfx_surface srf = {g_osd[b], w, OSD_H, w, 0};
	gfx_fill(&srf, 0, 0, w, OSD_H, GFX_RGB(12, 14, 28));
	/* il riquadro è sempre scuro e sta sopra il gioco: colori chiari fissi, non quelli del tema */
	fnt_draw(&srf, f, 12, 19, line, G.lost_sec ? THEMES[0].warn : THEMES[0].text, 240);
	dwv_set_osd(DWV_OSD_STATS, g_osd[b], w, OSD_H, w, 12, 12);
	g_osd_cur = b;
}

/* Avviso in gioco quando la batteria scende sotto il 20, il 10 e il 5%: un
 * riquadro in alto a destra per NOTICE_MS, disegnato come le statistiche (dal
 * processore, copiato in ogni frame). Una volta per soglia e per partita; in
 * carica niente avvisi, e staccando il caricatore le soglie ripartono. */
#define NOTICE_W 560
#define NOTICE_H 46
#define NOTICE_MS 6000
static uint32_t g_notice[2][NOTICE_W * NOTICE_H]; /* due buffer: si scrive in quello libero */
static int g_notice_cur;

static void battery_notice(int pct, int level)
{
	char msg[96];
	if (level <= 5)
		dwt_componi(msg, sizeof(msg), TXT(TX_BATTERIA_QUASI_ESAURITA), (dwt_valori){.n = {pct}});
	else if (level <= 10)
		dwt_componi(msg, sizeof(msg), TXT(TX_BATTERIA_AL_PERCENTO_COLLEGA_IL), (dwt_valori){.n = {pct}});
	else
		dwt_componi(msg, sizeof(msg), TXT(TX_BATTERIA_AL_PERCENTO), (dwt_valori){.n = {pct}});
	uint32_t accent = level <= 5 ? g_th->danger : PS_YELLOW;
	fnt_face *f = uig_font(UIG_F_SUB);
	int icon_w = 30, w = 16 + icon_w + 12 + fnt_measure(f, msg) + 18;
	if (w > NOTICE_W)
		w = NOTICE_W;
	int nb = 1 - g_notice_cur;
	gfx_surface srf = {g_notice[nb], w, NOTICE_H, w, 0};
	gfx_fill(&srf, 0, 0, w, NOTICE_H, PANEL_BG);
	gfx_fill(&srf, 0, 0, 4, NOTICE_H, accent); /* striscia di colore a sinistra */
	/* pila: contorno, polo e carica rimasta */
	int bx = 16, by = (NOTICE_H - 16) / 2, bw = 26, bh = 16;
	gfx_fill(&srf, bx, by, bw, bh, accent);
	gfx_fill(&srf, bx + 2, by + 2, bw - 4, bh - 4, PANEL_BG);
	gfx_fill(&srf, bx + bw, by + 5, 3, bh - 10, accent);
	int fill = (bw - 8) * (pct < 0 ? 0 : pct > 100 ? 100 : pct) / 100;
	gfx_fill(&srf, bx + 4, by + 4, fill > 2 ? fill : 2, bh - 8, accent);
	fnt_draw(&srf, f, 16 + icon_w + 12, 30, msg, WHITE, 245);
	dwv_set_osd(DWV_OSD_NOTICE, g_notice[nb], w, NOTICE_H, w, UIG_W - 12 - w, 12);
	g_notice_cur = nb;
	G.notice_until = dw_time_ms() + NOTICE_MS;
	G.notice_kind = 1;
	DW_LOGI("batteria: avviso a schermo, %d%% (soglia %d%%)", pct, level);
}

/* Avviso del microfono nello stesso riquadro (processore, copiato in ogni frame: nessuna
 * latenza), con un microfono stilizzato. Non copre un avviso della batteria in vista. */
#define MIC_NOTICE_MS 5000
static void mic_notice(const char *msg, bool warn)
{
	if (G.notice_until && G.notice_kind == 1 && dw_time_ms() < G.notice_until) {
		DW_LOGI("microfono: avviso \"%s\" non mostrato (in vista quello della batteria)", msg);
		return;
	}
	uint32_t accent = warn ? PS_YELLOW : cat_accent(1);
	fnt_face *f = uig_font(UIG_F_SUB);
	int icon_w = 26, w = 16 + icon_w + 12 + fnt_measure(f, msg) + 18;
	if (w > NOTICE_W)
		w = NOTICE_W;
	int nb = 1 - g_notice_cur;
	gfx_surface srf = {g_notice[nb], w, NOTICE_H, w, 0};
	gfx_fill(&srf, 0, 0, w, NOTICE_H, PANEL_BG);
	gfx_fill(&srf, 0, 0, 4, NOTICE_H, accent);
	/* capsula, forcella, asta e base */
	int x = 16, y = (NOTICE_H - 32) / 2;
	gfx_fill(&srf, x + 9, y, 8, 18, accent);
	gfx_fill(&srf, x + 5, y + 10, 2, 12, accent);
	gfx_fill(&srf, x + 19, y + 10, 2, 12, accent);
	gfx_fill(&srf, x + 5, y + 22, 16, 2, accent);
	gfx_fill(&srf, x + 12, y + 24, 2, 6, accent);
	gfx_fill(&srf, x + 7, y + 30, 12, 2, accent);
	fnt_draw(&srf, f, 16 + icon_w + 12, 30, msg, WHITE, 245);
	dwv_set_osd(DWV_OSD_NOTICE, g_notice[nb], w, NOTICE_H, w, UIG_W - 12 - w, 12);
	g_notice_cur = nb;
	G.notice_until = dw_time_ms() + MIC_NOTICE_MS;
	G.notice_kind = 2;
	DW_LOGI("microfono: avviso a schermo \"%s\"", msg);
}

/* Eventi del microfono (una volta al secondo, dal ciclo della partita): all'inizio della
 * partita un avviso con la via (cuffie / microfono della Vita / Bluetooth); se non parte,
 * "Microfono non disponibile". Col menu aperto un popup al posto dell'avviso. */
static void mic_events(void)
{
	int ev = dwm_take_event();
	if (ev == DWM_EV_READY && !G.mic_announced) {
		G.mic_announced = true;
		dwm_stats ms = dwm_get_stats();
		const char *msg = ms.route == DWM_ROUTE_BLUETOOTH                ? TXT(TX_MICROFONO_ACCESO_BLUETOOTH)
		                  : ms.headphones || ms.route == DWM_ROUTE_HEADSET ? TXT(TX_MICROFONO_ACCESO_CUFFIE)
		                  : ms.route == DWM_ROUTE_INTERNAL                 ? TXT(TX_MICROFONO_ACCESO_MICROFONO)
		                                                                   : TXT(TX_MICROFONO_ACCESO);
		if (M.open)
			toast(TOAST_OK, msg);
		else
			mic_notice(msg, false);
	} else if (ev == DWM_EV_FAILED) {
		if (M.open)
			toast(TOAST_WARN, TXT(TX_MICROFONO_NON_DISPONIBILE));
		else
			mic_notice(TXT(TX_MICROFONO_NON_DISPONIBILE), true);
	}
}

/* ogni secondo in gioco: soglie della batteria e fine dell'avviso */
static void battery_check(void)
{
	if (G.notice_until && dw_time_ms() >= G.notice_until) {
		dwv_set_osd(DWV_OSD_NOTICE, NULL, 0, 0, 0, 0, 0);
		G.notice_until = 0;
		G.notice_kind = 0;
	}
	bool charging;
	int mins, pct = battery_read(&charging, &mins);
	if (pct < 0)
		return;
	if (charging) {
		G.bat_warned = 0;
		return;
	}
	static const int levels[] = {5, 10, 20};
	for (int i = 0; i < 3; i++)
		if (pct <= levels[i]) {
			if (!G.bat_warned || levels[i] < G.bat_warned) {
				G.bat_warned = levels[i];
				battery_notice(pct, levels[i]);
			}
			break;
		}
}

#if DW_STRUMENTI
/* Riepilogo della prova del decoder (su tutti i frame) */
static void dectest_summary(unsigned secs)
{
	const dwv_stats *vs = dwv_get_stats();
	const dws_state *ds = dws_get_state();
	unsigned lag100 = vs->lag_count ? (unsigned)(vs->lag_total * 100 / vs->lag_count) : 0;
	unsigned pulls = vs->pull_full_n + vs->pull_empty_n;
#define AVG10(us, n) ((n) ? (unsigned)((us) / (n) / 100) : 0) /* decimi di ms */
	unsigned ai = AVG10(vs->au_img_us, vs->au_img_n), an = AVG10(vs->au_noimg_us, vs->au_noimg_n),
	         pf = AVG10(vs->pull_full_us, vs->pull_full_n), pe = AVG10(vs->pull_empty_us, vs->pull_empty_n);
#undef AVG10
	DW_LOGI("dectest: %s: ritardo decoder %u,%02u frame (max %u) su %u immagini, %u immagini/s, AU scartati %u",
	        D.desc, lag100 / 100, lag100 % 100, vs->lag_max, vs->lag_count,
	        secs ? (unsigned)((vs->flips - D.flips0) / secs) : 0, ds ? ds->dropped : 0);
	DW_LOGI("dectest: %s: AU con immagine %u (%u,%u ms), senza %u (%u,%u ms); pull pieni %u (%u,%u ms), vuoti %u "
	        "(%u,%u ms), saltati %u, errori %u; pull per AU %u,%02u",
	        D.desc, vs->au_img_n, ai / 10, ai % 10, vs->au_noimg_n, an / 10, an % 10, vs->pull_full_n, pf / 10, pf % 10,
	        vs->pull_empty_n, pe / 10, pe % 10, vs->pull_skipped, vs->pull_errors,
	        vs->submitted ? pulls * 100 / vs->submitted / 100 : 0, vs->submitted ? pulls * 100 / vs->submitted % 100 : 0);
	if (D.trace) {
		char path[96];
		snprintf(path, sizeof(path), DATA_DIR "/dectrace.csv");
		DW_LOGI("dectest: traccia %d righe in %s", dwv_trace_save(path), path);
	}
}
#endif

/* micro = valore x 1e6 (dw_micro): testo con la virgola e decimals cifre, senza printf in
 * virgola mobile */
static void fixed_str(char *out, size_t cap, long long micro, int decimals)
{
	unsigned long long a = micro < 0 ? (unsigned long long)(-(micro + 1)) + 1u : (unsigned long long)micro;
	unsigned long long div = 1;
	for (int i = decimals; i < 6; i++)
		div *= 10;
	a /= div; /* in unità di 10^-decimals */
	unsigned long long scale = 1;
	for (int i = 0; i < decimals; i++)
		scale *= 10;
	if (decimals > 0)
		snprintf(out, cap, "%s%llu,%0*llu", micro < 0 ? "-" : "", a / scale, decimals, a % scale);
	else
		snprintf(out, cap, "%s%llu", micro < 0 ? "-" : "", a);
}

static void cb_second(void *user, const dws_state *s)
{
	(void)user;
	G.fps = s->frames - G.prev_frames;
	G.prev_frames = s->frames;
	uint64_t bytes = s->st ? s->st->video_bytes + s->st->audio_bytes : 0;
	G.kbps = (unsigned)((bytes - G.prev_bytes) * 8 / 1000);
	G.prev_bytes = bytes;
	unsigned lost = s->video ? s->video->frames_lost : 0;
	G.lost_sec = lost - G.lost;
	G.lost = lost;
	G.lost_min -= G.lost_ring[G.lost_ri];
	G.lost_ring[G.lost_ri] = (uint16_t)(G.lost_sec > 65535 ? 65535 : G.lost_sec);
	G.lost_min += G.lost_ring[G.lost_ri];
	G.lost_ri = (G.lost_ri + 1) % 60;
	G.lost_pm = s->frames + lost ? (unsigned)((uint64_t)lost * 1000 / (s->frames + lost)) : 0;
	G.seconds = (unsigned)(s->elapsed_ms / 1000);
	SceNetCtlInfo info;
	G.rssi_pct = sceNetCtlInetGetInfo(SCE_NETCTL_INFO_GET_RSSI_PERCENTAGE, &info) >= 0 ? (int)info.rssi_percentage : -1;
	G.rssi_dbm = sceNetCtlInetGetInfo(SCE_NETCTL_INFO_GET_RSSI_DBM, &info) >= 0 ? (int)info.rssi_dbm : -1;
	/* una riga al secondo nel log: per capire i buchi del Wi-Fi (roaming, distanza) */
	unsigned rtt = s->st ? s->st->rtt_last_us / 100 : 0; /* decimi di ms */
	if (G.kbps > G.kbps_max && G.seconds > 2)
		G.kbps_max = G.kbps;
	if (s->st) {
		G.net_bytes = s->st->video_bytes + s->st->audio_bytes;
		G.us_crypto = s->st->us_crypto;
		G.us_receiver = s->st->us_receiver;
		G.gaps30 = s->st->rx_gaps_30ms;
		G.gaps50 = s->st->rx_gaps_50ms;
		G.gaps100 = s->st->rx_gaps_100ms;
		G.gap_max_us = s->st->rx_gap_max_us;
	}
	/* nel secondo: unità video perse grezze (anche quelle che la FEC ripara) sul totale,
	 * frame riparati dalla FEC, pacchetti di frame già chiusi, andata e ritorno minimo e
	 * massimo, coda più lunga letta di fila; poi l'ultimo CONNECTIONQUALITY della PS5.
	 * Solo contatori raccolti dallo stream: questa riga resta una al secondo. */
	const dw_video *v = s->video;
	uint32_t urx = v ? v->units_received : 0, ulost = v ? v->units_lost : 0, fec = v ? v->frames_fec : 0,
	         late = v ? v->packets_late : 0;
	unsigned d_ulost = ulost - G.prev_ulost, d_units = (urx - G.prev_urx) + d_ulost;
	unsigned d_fec = fec - G.prev_fec, d_late = late - G.prev_late;
	G.prev_urx = urx;
	G.prev_ulost = ulost;
	G.prev_fec = fec;
	G.prev_late = late;
	unsigned rmin = s->win.rtt_min_us / 100, rmax = s->win.rtt_max_us / 100; /* decimi di ms */
	char ps5[128] = "";
	if (s->st && s->st->cq_n) {
		/* obiettivo in kbit/s, unità perse sul totale che le abbiamo segnalato (campi 6 e 8)
		 * con la percentuale (campo 7), rtt della PS5 (unità sconosciuta: non torna con il
		 * nostro a/r, si scrive per confronto) */
		const dw_conn_quality *q = &s->st->cq;
		char qrtt[24], pct3[24];
		fixed_str(qrtt, sizeof(qrtt), dw_micro(q->rtt), 1);
		fixed_str(pct3, sizeof(pct3), dw_micro(q->loss_pct), 3);
		snprintf(ps5, sizeof(ps5), "; PS5 obiettivo %llu kbit/s, perdita %llu/%llu (%s%%), rtt %s",
		         (unsigned long long)(q->target_bitrate / 1000), (unsigned long long)q->loss,
		         (unsigned long long)q->units, pct3, qrtt);
	}
	DW_LOGI("stats: %u fps, %u kbit/s, persi %u (+%u), Wi-Fi %d%% %d dBm, rete a/r %u,%u ms, pause>=50ms %u; unità perse "
	        "%u/%u, FEC %u, tardi %u, a/r %u,%u-%u,%u ms, coda %u KB%s",
	        G.fps, G.kbps, G.lost, G.lost_sec, G.rssi_pct, G.rssi_dbm, rtt / 10, rtt % 10, (unsigned)G.gaps50, d_ulost,
	        d_units, d_fec, d_late, rmin / 10, rmin % 10, rmax / 10, rmax % 10, (unsigned)(s->win.run_max_bytes / 1024),
	        ps5);
	if (G.seconds % 30 == 0) /* consumo: capacità rimasta ogni 30 s */
	{
		int temp = scePowerGetBatteryTemp(); /* centesimi di grado */
		DW_LOGI("batteria: %d%%, %d mAh, %d mV, %d,%d gradi%s", scePowerGetBatteryLifePercent(),
		        scePowerGetBatteryRemainCapacity(), scePowerGetBatteryVolt(), temp / 100, (temp % 100) / 10,
		        scePowerIsBatteryCharging() ? ", in carica" : "");
	}
	if (s->audio_on) {
		/* audio di gioco, una riga al secondo: variazioni dei contatori (anche quelli per il
		 * confronto audiomodo 0/1; "dietro" = tolti dal modo 1 perché il modo 0 li avrebbe già
		 * suonati) ed età al prelievo (adesso - arrivo dei frame veri suonati) minima, mediana e
		 * p90 del secondo, a 0,5 ms. Le differenze ripartono a ogni avvio dell'audio (gen),
		 * anche se la partita si riconnette. */
		static dwa_stats as; /* ~1 KB con l'istogramma dell'età: fuori dallo stack */
		as = dwa_get_stats();
		if (as.gen != G.audio_prev.gen) {
			memset(&G.audio_prev, 0, sizeof(G.audio_prev));
			G.audio_prev.gen = as.gen;
		}
		const dw_aplay_stats *p = &as.p, *q = &G.audio_prev.p;
		uint32_t age[3];
		char ages[64] = "-";
		if (dw_aplay_age_pct(p, q, age)) {
			char a0[16], a1[16], a2[16];
			fixed_str(a0, sizeof(a0), (long long)age[0] * 1000, 1);
			fixed_str(a1, sizeof(a1), (long long)age[1] * 1000, 1);
			fixed_str(a2, sizeof(a2), (long long)age[2] * 1000, 1);
			snprintf(ages, sizeof(ages), "%s/%s/%s ms", a0, a1, a2);
		}
		DW_LOGI("stats: audio modo %u: underrun +%u, stale +%u, raffica +%u/+%u, deriva +%u, tenuti tardi +%u, "
		        "dietro +%u, dissolvenze +%u, secchi +%u, PLC->vero +%u, PLC->silenzio +%u, gradini +%u, xrun +%u, "
		        "età %s",
		        (unsigned)p->mode, (unsigned)(p->underruns - q->underruns), (unsigned)(p->stale - q->stale),
		        (unsigned)(p->burst_stale - q->burst_stale), (unsigned)(p->burst_live - q->burst_live),
		        (unsigned)(p->trimmed - q->trimmed), (unsigned)(p->kept_late - q->kept_late),
		        (unsigned)(p->behind - q->behind), (unsigned)(p->xfades - q->xfades),
		        (unsigned)(p->hard_drops - q->hard_drops),
		        (unsigned)(p->plc_to_real - q->plc_to_real), (unsigned)(p->plc_to_silence - q->plc_to_silence),
		        (unsigned)(p->steps - q->steps), (unsigned)(as.xruns - G.audio_prev.xruns), ages);
		G.audio_prev = as;
	}
	if (!M.open)
		osd_update();
	battery_check();
	mic_events();
	{
		/* microfono, una riga al secondo: pacchetti mandati, frame codificati, gate aperto e
		 * tempo medio di Opus nell'ultimo secondo. I contatori sono totali della partita (anche
		 * quelli del gate, sommati fra un avvio del thread e l'altro), quindi le differenze non
		 * attraversano due avvii; la riga c'è anche nel secondo dopo lo spegnimento se il thread
		 * ha ancora codificato o mandato qualcosa (prima quella coda finiva nella prima riga
		 * dell'avvio dopo, col gate "aperto 100%" sul silenzio). Microfono mai acceso: niente.
		 * Quando scrivere e le differenze: dw_voice_second (core, provata sul PC). */
		dwm_stats ms = dwm_get_stats();
		dw_voice_tally now = {
			.packets = s->st ? s->st->mic.packets : G.mic_last.packets,
			.frames = ms.frames,
			.frames_open = ms.frames_open,
			.opens = ms.opens,
			.encoded = ms.encoded,
			.enc_us = ms.enc_us_total,
		};
		dw_voice_line ln;
		if (dw_voice_second(&G.mic_last, &now, S.mic || ms.running, &ln))
			DW_LOGI("stats: microfono %s: +%u pacchetti, +%u frame codificati, gate aperto %u%%, Opus %u µs medi, "
			        "livello %d dB (fondo %d)",
			        s->st ? dw_mic_state_name(dw_stream_mic_state(s->st)) : "?", (unsigned)ln.packets,
			        (unsigned)ln.encoded, ln.open_pct, ln.enc_us_avg, (int)ms.level_db, (int)ms.noise_db);
	}
#if DW_STRUMENTI
	if (D.seconds > 0 && D.keys && !M.open) {
		/* prova da banco con un'immagine che si muove: alla ripresa della
		 * partita Tekken mostra "premi Options" e la pausa */
		if (G.seconds == 1) {
			dwi_inject(SCE_CTRL_START, 0, 150);
			dwi_inject(SCE_CTRL_START, 1500, 150);
		} else if (G.seconds == 20 || G.seconds == 41) {
			capture_grab(); /* stessa fase dei movimenti in ogni prova: confronto della qualità */
			g_cap_second = G.seconds;
		} else if (G.seconds >= 4 && G.seconds % 3 == 1) {
			dwi_inject(SCE_CTRL_RIGHT, 0, 700);
			dwi_inject(SCE_CTRL_SQUARE, 900, 100);
			dwi_inject(SCE_CTRL_LEFT, 1300, 700);
			dwi_inject(SCE_CTRL_TRIANGLE, 2200, 100);
		}
	}
	if (D.seconds > 0 && !g_lat_done) {
		if (G.seconds == 2)
			D.flips0 = dwv_get_stats()->flips; /* le immagini mostrate si contano dopo l'avvio */
		if ((int)G.seconds >= D.seconds + 2) {
			dectest_summary(G.seconds - 2);
			g_lat_done = true; /* cb_should_stop chiude la partita */
		}
	}
#endif
}

/* Disconnetti con la casella "metti anche la PS5 in riposo" spuntata */
static bool cb_goto_bed(void *user)
{
	(void)user;
	return G.goto_bed;
}

/* Fine del gioco, prima che i buffer del video vengano liberati: il decoder non
 * deve più metterli sullo schermo (overlay acceso fino alla fine, lo spegne il
 * prossimo dwv_init), la GPU non deve più leggerli, e sullo schermo ci deve
 * essere un frame della GPU (l'interfaccia), non un buffer che sta per sparire. */
static void cb_before_teardown(void *user)
{
	(void)user;
	bool was_menu = M.open || M.closing;
	M.open = M.closing = false;
	dwv_set_overlay(true);
	if (was_menu)
		menu_release_gpu();
	frame(overlay_vuoto, NULL); /* partita chiusa dallo standby: è già la schermata di blocco (g_lock_pending) */
	uig_finish();
	sceDisplayWaitVblankStartMulti(2); /* il frame dell'interfaccia è sullo schermo */
}

/* Partita caduta con uno standby: schermata di blocco su (l'ha messa il frame qui sopra) e rete sparita.
 * Chiudere può volere secondi (6 visti dall'utente nella 1.0): si fa dietro, e intanto lo sblocco risponde. */
static bool cb_closing_behind(void *user)
{
	(void)user;
	G.dietro = V.lock;
	return G.dietro;
}

static void power_dialog(void);

static void cb_closing_tick(void *user)
{
	(void)user;
	lock_on_resume(); /* prima dello sblocco: il ciclo dell'XMB, dopo, rimetterebbe il blocco */
	wait_lock_input();
	if (take_power_hold()) /* se la chiusura non finisse mai (rete sparita) si può sempre spegnere */
		power_dialog();
	frame(overlay_psn_closing, NULL); /* sbloccata prima della fine: "Chiudo il collegamento" */
}

#if DW_STRUMENTI
/* ------------------------------------------------------------ misura della latenza */

/* Prova dal PC: "latplay N CONSOLE". Si gioca su CONSOLE; dopo 4 s Dreamware
 * preme da solo destra e sinistra, N volte in tutto, con la PS5 sulla schermata
 * Home (si sposta la selezione dei giochi), e misura il tempo dall'invio del
 * tasto alla prima immagine decodificata in cui la zona della selezione cambia
 * davvero (oltre 6 volte il "rumore" delle immagini senza tasti). Divisione:
 * rete + PS5 (fino all'arrivo dell'AU di quell'immagine) e decoder (coda,
 * frame trattenuti, decodifica). Il flip è immediato (subito dopo); restano
 * fuori il refresh dello schermo e la lettura del tasto vero (vedi OSSERVAZIONI). */
#define LAT_MAX 64
#define LAT_X0 40 /* fila dei giochi della Home della PS5, lontano dallo sfondo animato */
#define LAT_Y0 40
#define LAT_X1 540
#define LAT_Y1 140
#define LAT_STEP 8

static struct {
	int want, done, missed;
	int phase; /* 0 attesa iniziale, 1 rumore, 2 tasto, 3 pausa */
	uint64_t t_phase, t_input;
	bool right, pressing, finished;
	uint32_t cursor, thr, samples;
	uint32_t noise[64];
	int nnoise;
	uint32_t total[LAT_MAX], net[LAT_MAX], dec[LAT_MAX];
	int nnet;
	uint64_t rtt_sum0;
	uint32_t rtt_count0;
	int arm, pull; /* prova: frequenza del processore (0 = di serie) e AU vuoti per frame */
	bool nv12;     /* prova: uscita NV12 del decoder (niente immagine sullo schermo) */
	bool pause;    /* modo gioco: Options apre/chiude il menu di pausa, si guarda tutto lo schermo */
	int bo, cdram, flip, rp, wlan; /* esperimenti del decoder e del Wi-Fi: -1 = di serie */
	int kbps;                      /* bitrate chiesto alla console, 0 = di serie */
	int vsync;                     /* flip al vblank: -1 = di serie */
	bool bed;                      /* riposo=1: a misura finita, chiude con la PS5 a riposo */
} L;

static void sort_u32(uint32_t *a, int n)
{
	for (int i = 1; i < n; i++)
		for (int j = i; j > 0 && a[j - 1] > a[j]; j--) {
			uint32_t t = a[j];
			a[j] = a[j - 1];
			a[j - 1] = t;
		}
}

static uint32_t pct(const uint32_t *sorted, int n, int p)
{
	return n > 0 ? sorted[(n - 1) * p / 100] : 0;
}

static void lat_summary(void)
{
	sort_u32(L.total, L.done);
	sort_u32(L.net, L.nnet);
	sort_u32(L.dec, L.nnet);
	DW_LOGI("latenza: %d misure (%d senza cambiamento visto)", L.done, L.missed);
	if (L.done > 0)
		DW_LOGI("latenza: tasto -> immagine pronta: min %u, mediana %u, p90 %u, max %u ms", L.total[0] / 1000,
		        pct(L.total, L.done, 50) / 1000, pct(L.total, L.done, 90) / 1000, L.total[L.done - 1] / 1000);
	if (L.nnet > 0)
		DW_LOGI("latenza: di cui rete + PS5 mediana %u ms (min %u, max %u), decoder mediana %u ms (min %u, max %u)",
		        pct(L.net, L.nnet, 50) / 1000, L.net[0] / 1000, L.net[L.nnet - 1] / 1000, pct(L.dec, L.nnet, 50) / 1000,
		        L.dec[0] / 1000, L.dec[L.nnet - 1] / 1000);
	const dws_state *ds = dws_get_state();
	if (ds && ds->st && ds->st->rtt_count > L.rtt_count0)
		DW_LOGI("latenza: rete andata e ritorno media %u,%u ms (%u campioni)",
		        (unsigned)((ds->st->rtt_sum_us - L.rtt_sum0) / (ds->st->rtt_count - L.rtt_count0) / 1000),
		        (unsigned)((ds->st->rtt_sum_us - L.rtt_sum0) / (ds->st->rtt_count - L.rtt_count0) / 100 % 10),
		        ds->st->rtt_count - L.rtt_count0);
	const dwv_stats *vs = dwv_get_stats();
	if (vs && vs->submitted)
		DW_LOGI("latenza: decoder: decodifica media %u,%u ms, %u AU vuoti (%u con immagine, %u,%u ms medi), %u saltati per "
		        "la coda, AU scartati %u, %u fps",
		        (unsigned)(vs->decode_us_total / vs->submitted / 1000), (unsigned)(vs->decode_us_total / vs->submitted / 100 % 10),
		        vs->pulls, vs->pulled, (unsigned)(vs->pulls ? vs->pull_us_total / vs->pulls / 1000 : 0),
		        (unsigned)(vs->pulls ? vs->pull_us_total / vs->pulls / 100 % 10 : 0), vs->pull_skipped,
		        ds ? ds->dropped : 0, G.fps);
	DW_LOGI("latenza: fuori dalla misura: refresh dello schermo (~8 ms medi) e lettura del tasto vero (ogni 4 ms, ~2 ms medi)");
}

static void lat_tick(dw_controller_state *s)
{
	if (L.want <= 0 || L.finished)
		return;
	uint64_t now = dw_time_us();
	dwv_probe_rec r;
	switch (L.phase) {
	case 0: /* attesa: video stabile */
		if (G.seconds >= 4) {
			if (L.pause) /* tutto lo schermo, griglia di 16 px (~2000 punti) */
				dwv_probe_set(0, 0, 960, 540, 16);
			else
				dwv_probe_set(LAT_X0, LAT_Y0, LAT_X1, LAT_Y1, LAT_STEP);
			{
				const dws_state *ds = dws_get_state();
				if (ds && ds->st) {
					L.rtt_sum0 = ds->st->rtt_sum_us;
					L.rtt_count0 = ds->st->rtt_count;
				}
			}
			L.cursor = 0;
			L.phase = 1;
			L.t_phase = now;
			L.nnoise = 0;
			DW_LOGI("latenza: inizio, %d misure (%s)", L.want,
			        L.pause ? "in gioco: Options apre e chiude il menu di pausa" : "PS5 sulla schermata Home");
		}
		break;
	case 1: /* rumore: immagini senza tasti */
		while (dwv_probe_read(&L.cursor, &r)) {
			L.samples = r.samples;
			if (L.nnoise < 64)
				L.noise[L.nnoise++] = r.sad;
		}
		if (now - L.t_phase >= 800000 && L.nnoise >= 10) {
			sort_u32(L.noise, L.nnoise);
			uint32_t med = L.noise[L.nnoise / 2], floor = 3 * L.samples;
			L.thr = med * 6 > floor ? med * 6 : floor;
			L.right = !L.right;
			L.t_input = 0;
			L.pressing = true;
			L.phase = 2;
		}
		break;
	case 2: /* tasto premuto 100 ms; si cerca la prima immagine cambiata */
		if (L.pressing) {
			if (!L.t_input)
				L.t_input = now; /* questo stato va alla console subito dopo */
			s->buttons |= L.pause ? DW_BTN_OPTIONS : L.right ? DW_BTN_RIGHT : DW_BTN_LEFT;
			if (now - L.t_input >= 100000)
				L.pressing = false;
		}
		while (dwv_probe_read(&L.cursor, &r)) {
			if (r.t_decoded_us <= L.t_input || r.sad < L.thr)
				continue;
			uint32_t total = (uint32_t)(r.t_decoded_us - L.t_input);
			if (L.done < LAT_MAX)
				L.total[L.done] = total;
			L.done++;
			if (r.t_arrival_us > L.t_input && L.nnet < LAT_MAX) {
				L.net[L.nnet] = (uint32_t)(r.t_arrival_us - L.t_input);
				L.dec[L.nnet] = (uint32_t)(r.t_decoded_us - r.t_arrival_us);
				L.nnet++;
			}
			DW_LOGI("latenza: #%d %s: %u ms (rete+PS5 %d, decoder %d; cambiamento %u, soglia %u)", L.done,
			        L.pause ? (L.right ? "pausa" : "ripresa") : L.right ? "destra" : "sinistra", total / 1000,
			        r.t_arrival_us > L.t_input ? (int)((r.t_arrival_us - L.t_input) / 1000) : -1,
			        r.t_arrival_us ? (int)((r.t_decoded_us - r.t_arrival_us) / 1000) : -1, r.sad, L.thr);
			L.phase = 3;
			L.t_phase = now;
			break;
		}
		if (L.phase == 2 && now - L.t_input > 800000) {
			L.missed++;
			DW_LOGW("latenza: nessun cambiamento visto (soglia %u)", L.thr);
			L.phase = 3;
			L.t_phase = now;
		}
		break;
	default: /* pausa: l'animazione della PS5 finisce */
		while (dwv_probe_read(&L.cursor, &r))
			;
		if (now - L.t_phase >= 1000000) {
			if (L.done + L.missed >= L.want || L.done >= LAT_MAX) {
				lat_summary();
				dwv_probe_off();
				L.finished = true;
				if (L.bed) { /* come "riposo": Disconnetti con la PS5 a riposo */
					G.goto_bed = true;
					G.test_quit = true;
				} else {
					g_lat_done = true; /* cb_should_stop chiude la partita */
				}
			} else {
				L.phase = 1;
				L.t_phase = now;
				L.nnoise = 0;
			}
		}
		break;
	}
}
#endif

/* ------------------------------------------------------------ tasti durante il gioco */

static bool cb_read_input(void *user, dw_controller_state *s)
{
	(void)user;
#if DW_STRUMENTI
	g_input_ticks++;
	game_command();
	if (G.test_quit) {
		dw_controller_idle(s);
		return false; /* chiusa dal PC ("riposo"): come Disconnetti */
	}
#endif
	if (!G.input_live) {
		/* stream partito ma il primo frame non è ancora sullo schermo: si vede
		 * ancora la finestra di connessione. Alla console niente, Annulla attivo. */
		const dwv_stats *vs = dwv_get_stats();
		if (!vs || vs->flips == 0) {
			dw_controller_idle(s);
			connecting_input();
			return true; /* G.cancel ferma la partita da cb_should_stop */
		}
		G.input_live = true;
		g_cancel_pressed = false;
		dwi_ignore_touch_held(); /* il dito rimasto su Annulla non arriva alla console */
		uint64_t ms = dw_time_ms() - G.t_start;
		DW_LOGI("gioco: primo fotogramma sullo schermo %u,%u s dopo la scelta della console (%s)", (unsigned)(ms / 1000),
		        (unsigned)(ms % 1000 / 100), G.via_psn ? "via Internet" : "in casa");
	}
	if (!M.closing && take_power_hold()) {
		/* tasto di accensione tenuto (il menu di Sony è bloccato): Spegnere la Vita? */
		dw_controller_idle(s);
		bool was_open = M.open;
		if (!was_open)
			menu_open();
		M.confirm_only = !was_open;
		M.confirm_resume0 = g_resume_n;
		M.confirm_suspend0 = g_suspend_n;
		M.confirm = true;
		M.confirm_kind = 1;
		M.confirm_ms = dw_time_ms();
		M.confirm_pressed = 0;
		touch_ignore(&M.touch);
		uisnd_play(UISND_SELECT);
		DW_LOGI("gioco: tasto di accensione tenuto: Spegnere la Vita?");
		return true;
	}
	if (M.open) {
		dw_controller_idle(s); /* alla console niente finché il menu è aperto */
		return menu_input();
	}
	if (!dwi_read(s))
		return false; /* L+R+Start+Select: uscita d'emergenza */
#if DW_STRUMENTI
	lat_tick(s);
#endif
	if (dwi_take_back_event()) {
		G.menu_exit = true; /* Start+Select tenuti: torna a Dreamware */
		toast(TOAST_INFO, TXT(TX_START_SELECT_PARTITA_CHIUSA));
		return false;
	}
	if (dwi_take_menu_event() && !M.closing) {
		dw_controller_idle(s);
		uisnd_play(UISND_SELECT);
		menu_open();
	}
	return true;
}

static bool save_registration(const dw_registration *reg);

/* Spegnimento, riavvio, uscita e passaggio a un altro programma: un lavoro di rete degli aggiornamenti (il controllo
 * automatico) si ferma prima, di solito in 5 ms; al massimo si aspetta 1 s, poi si va avanti lo stesso. L'esito si butta:
 * niente scritture mentre la PSVITA si spegne. A metà restano solo i .part. */
static void ota_rete_chiudi(void)
{
	const uint64_t t0 = dw_time_ms();
	dwo_rete_ferma();
	while (dwo_rete_occupata() && dw_time_ms() - t0 < 1000)
		sceKernelDelayThread(5000);
	if (dwota_busy()) /* solo sviluppo: il manifesto lo sta leggendo una prova */
		return;
	if (!dwo_rete_libera())
		DW_LOGW("ota: rete non ancora ferma dopo %u ms: si va avanti lo stesso", (unsigned)(dw_time_ms() - t0));
}

/* Ultima cosa prima di chiedere alla PSVITA di spegnersi o di riavviarsi. Il diario di rete (solo sviluppo) scrive quello
 * che ha e per 5 s non tocca la scheda, che si sta chiudendo; se dopo Dreamware è ancora viva lo spegnimento non è riuscito,
 * e il diario continua da solo: così si vede dove è rimasto. */
static void spegnimento_chiedo(void)
{
	DW_LOGI("ui: lo chiedo alla PSVITA");
	dwdia_svuota(300);
	dwdia_pausa(5000);
}

/* Spegnimento completo e riavvio (voci della categoria Vita, finestra del tasto di
 * accensione, Spegni dal gioco) */
static void do_poweroff(void)
{
	DW_LOGI("ui: spegnimento");
	ota_rete_chiudi();
	wifi_restore_try("spegnimento");
	sceIoRemove(BOOT_FAIL); /* uscita pulita */
	dwo_uscita_pulita();    /* anche per una versione appena installata e non ancora confermata */
	spegnimento_chiedo();
	int r = scePowerRequestStandby(); /* spegnimento completo (la "sospensione" è scePowerRequestSuspend) */
	DW_LOGI("ui: spegnimento chiesto: 0x%08x", (unsigned)r);
}

static void do_reboot(void)
{
	DW_LOGI("ui: riavvio");
	ota_rete_chiudi();
	wifi_restore_try("riavvio");
	sceIoRemove(BOOT_FAIL); /* uscita pulita */
	dwo_uscita_pulita();
	spegnimento_chiedo();
	int r = scePowerRequestColdReset();
	DW_LOGI("ui: riavvio chiesto: 0x%08x", (unsigned)r);
}

static bool confirm(const dialog4_t *d);
static int choose(const dialog4_t *d);
static void register_console(int idx, bool again);
static int finestra_ott(const ott_finestra *f);

/* La PS5 ha risposto ma non accetta questa Vita (inizializzata, o la Vita tolta
 * dai suoi dispositivi): si offre di registrarla di nuovo, con il PIN. */
static void offer_reregister(int idx, const char *why)
{
	dialog4_t d = {TXT(TX_CONNESSIONE_NON_RIUSCITA), why, TXT(TX_SE_LA_PS5_NON_RICONOSCE_PIU),
	               NULL, TXT(TX_REGISTRA_DI_NUOVO), TXT(TX_CHIUDI), NULL, false, NULL, false};
	if (confirm(&d))
		register_console(idx, true);
}

static void psn_login_flow(void);
static bool account_c_e(void);
#if DW_STRUMENTI
static bool g_force_psn; /* prova dal PC (playpsn N): percorso via Internet anche in casa */
/* prova dal PC "rcvbuf N": buffer di ricezione dello stream (0 = il più grande, di serie;
 * -1 = quello del sistema, come prima; > 0 = byte), per le prove A/B */
static int g_rcvbuf_test;
/* prova dal PC "mtu N": MTU della launch spec e dei nostri invii nelle partite dopo, in casa
 * e via PSN (0 = di serie: DW_STREAM_MTU_HOME in casa, DW_STREAM_MTU_REMOTE via PSN; valori
 * accettati da dw_stream_mtu_test_ok). Non si salva: vale fino a "mtu 0" o al riavvio. */
static int g_mtu_test;
/* prova dal PC "nopsn 1": la scelta casa/Internet fa come se l'account PSN non fosse
 * collegato (prove in casa senza consumare partite via PSN); "nopsn 0" torna normale */
static bool g_no_psn_test;
#endif

/* PS5 messa a riposo da Dreamware (GOTO_BED confermato, partita in casa): mentre scende a
 * riposo per un po' non risponde alla ricerca in casa (buchi da 0-8 s e 18-45 s dopo il
 * GOTO_BED, OSSERVAZIONI 2026-12-09) e Dreamware passava a Internet (~60 s invece di ~15, e
 * PSN). Entro DW_BED_RECENT_MS, con la stessa PS5 e la stessa rete, si resta in casa e la
 * si sveglia anche se non risponde (dw_connect_opts.wake_blind). Solo in memoria. */
static dw_bed_memo g_bed;
#define BED_WAKE_MS 60000u /* attesa dell'accensione in questo caso (di serie 25 s) */

/* Orologio della memoria del riposo, in ms: l'ora vera della Vita (UTC), che va avanti
 * anche mentre la Vita è in standby. dw_time_ms (tempo del processo) potrebbe non
 * contarlo: un riposo di ore prima risulterebbe "di poco fa". Se l'ora cambia
 * (impostazioni) all'indietro dw_bed_memo_recent dà false, in avanti scade: mai bloccati.
 * 0 = non disponibile: niente memoria. */
static uint64_t bed_clock_ms(void)
{
	SceRtcTick t;
	if (sceRtcGetCurrentTick(&t) < 0 || t.tick < 1000)
		return 0;
	return t.tick / 1000;
}

/* Identità della rete Wi-Fi di adesso: SSID e gateway (non il BSSID: nella rete mesh
 * dell'utente la Vita passa da un nodo all'altro). Solo per il confronto: mai nel registro. */
static bool net_identity(char *out, size_t cap)
{
	SceNetCtlInfo info;
	char ssid[SCE_NETCTL_INFO_SSID_LEN_MAX + 1], gw[sizeof(info.default_route)];
	memset(&info, 0, sizeof(info));
	if (sceNetCtlInetGetInfo(SCE_NETCTL_INFO_GET_SSID, &info) < 0)
		return false;
	dw_strlcpy(ssid, info.ssid, sizeof(ssid));
	memset(&info, 0, sizeof(info));
	if (sceNetCtlInetGetInfo(SCE_NETCTL_INFO_GET_DEFAULT_ROUTE, &info) < 0)
		return false;
	dw_strlcpy(gw, info.default_route, sizeof(gw));
	if (!ssid[0] || !gw[0])
		return false;
	int n = snprintf(out, cap, "%s|%s", ssid, gw);
	return n > 0 && (size_t)n < cap;
}

/* Ricerca in casa adesso, per una PS5 che la ricerca in sottofondo non vede da un po'
 * (Dreamware appena aperto, o fuori casa): fino a ~4 s con la finestra di connessione, O
 * annulla. 1 = vista (accesa o a riposo), 0 = non vista, -1 = annullata. */
static int home_search(int idx)
{
	unsigned my = C.search_req + 1;
	C.search_req = my;
	__sync_synchronize(); /* la richiesta prima del via */
	C.search_now = true;
	uint64_t t0 = dw_time_ms();
	while (!g_quit && !G.cancel && (int)(C.search_served - my) < 0 && dw_time_ms() - t0 < 4000) {
		connecting_input();
		frame(overlay_connecting, NULL);
	}
	if (G.cancel || g_quit)
		return -1;
	cons_lock();
	int st = idx < C.n ? C.c[idx].state : ST_UNKNOWN;
	cons_unlock();
	return st != ST_UNKNOWN;
}

/* fase della sequenza PSN (dws_config.on_psn_phase); alla chiusura un frame "Chiudo il
 * collegamento" resta sullo schermo finché il core non ha finito (di solito sotto 1 s) */
static void cb_psn_phase(void *user, dw_psnc_phase ph)
{
	(void)user;
	G.psn_phase = (int)ph;
	if (ph == DW_PSNC_PH_CLOSING && !G.dietro) /* dietro: da un altro thread, e disegna cb_closing_tick */
		frame(overlay_psn_closing, NULL);
}

/* Partita via Internet: la sequenza PSN del core dentro dws_run (tappa 2), con i token di
 * psn_vita. Bitrate e tutto il resto come in casa (cfg). */
static dw_err play_psn(const console_t *k, const char *nome_psn, dws_config *cfg, dw_connect_result *r)
{
	/* rinnovo prima della partita se all'access token restano meno di 30 minuti (decisione
	 * dell'utente: rinnovo all'accensione e prima di una partita via Internet); quello
	 * all'accensione, se è ancora in corso, finisce prima (stesso file dei token) */
	dwp_refresh_start_if(30 * 60);
	while (dwp_refresh_busy() && !G.cancel && !g_quit) {
		cb_should_stop(NULL); /* interfaccia viva e O per annullare */
		sceKernelDelayThread(10000);
	}
	if (G.cancel || g_quit) {
		r->status = DW_CONNECT_CANCELLED;
		return DW_ERR_CANCELLED;
	}
	dw_https *h = dwtls_new(); /* una configurazione TLS per la partita, liberata alla fine */
	if (!h) {
		r->status = DW_CONNECT_SESSION;
		r->err = DW_ERR_BUFFER;
		return DW_ERR_BUFFER;
	}
	dw_psnc_opts po;
	dw_psnc_opts_default(&po);
	po.https = h;
	po.tokens = dwp_tokens;
	po.tokens_user = h;
	/* la PS5 dell'elenco PSN con lo stesso nome di quella registrata in casa */
	po.console_name = nome_psn[0] ? nome_psn : k->name;
	cfg->psn = &po;
	cfg->on_psn_phase = cb_psn_phase;
	DW_LOGI("gioco: %s via Internet, %d kbit/s", dw_log_nome(k->name), cfg->bitrate_kbps);
	dw_err e = dws_run(NULL, cfg, r);
	cfg->psn = NULL;
	dw_https_free(h);
	return e;
}

/* Testi usati in più punti. Sullo schermo la console si chiama sempre "PSVITA"
 * (decisione dell'utente, 2026-12-09); la via è quella dell'XMB: categoria PSVITA. */
#define CLOCK_TITLE TXT(TX_L_ORA_DELLA_PSVITA_NON_E_GIUSTA)
#define CLOCK_FIX TXT(TX_CORREGGILA_IN_PSVITA)
#define WIFI_OFF_TOAST TXT(TX_WI_FI_NON_COLLEGATO_COLLEGALO)
/* certificato rifiutato, e la rete non ha una pagina di accesso (finestra_accesso) */
#define CERT_TITLE TXT(TX_NON_RIESCO_A_RAGGIUNGERE_PSN)
#define CERT_L1 TXT(TX_PROVA_UN_ALTRA_RETE_WI_FI)
#define CERT_L2 TXT(TX_SE_SUCCEDE_ANCHE_A_CASA)
/* LOGIN_PIN_REQ della PS5 (il core torna DW_ERR_UNSUPPORTED): l'utente registrato ha un codice di accesso */
#define CODICE_TITLE TXT(TX_LA_PS5_CHIEDE_IL_CODICE)
#define CODICE_L1 TXT(TX_DREAMWARE_NON_LO_SUPPORTA)
#define CODICE_L2 TXT(TX_NELLE_IMPOSTAZIONI_DELLA_PS5)

/* Perché la PS5 ha rifiutato, e com'è finita una connessione: le stesse frasi di dw_rp_reason_str e dw_connect_status_str, che
 * restano per il registro, nella lingua dello schermo. */
static const char *motivo_testo(uint32_t motivo)
{
	switch (motivo) {
	case DW_RP_REASON_REGIST_FAILED: return TXT(TX_REGISTRAZIONE_RIFIUTATA_PIN);
	case DW_RP_REASON_INVALID_PSN_ID: return TXT(TX_ID_ACCOUNT_PSN_NON_VALIDO);
	case DW_RP_REASON_IN_USE: return TXT(TX_UN_ALTRA_SESSIONE_REMOTE_PLAY_E);
	case DW_RP_REASON_CRASH: return TXT(TX_REMOTE_PLAY_SI_E_BLOCCATO_SULLA);
	case DW_RP_REASON_RP_VERSION: return TXT(TX_VERSIONE_DI_PROTOCOLLO_NON);
	case DW_RP_REASON_UNKNOWN: return TXT(TX_ERRORE_NON_SPECIFICATO_DELLA);
	default: return TXT(TX_MOTIVO_SCONOSCIUTO);
	}
}

static const char *stato_testo(dw_connect_status st)
{
	switch (st) {
	case DW_CONNECT_NO_REPLY: return TXT(TX_LA_CONSOLE_NON_RISPONDE_ALLA);
	case DW_CONNECT_WRONG_CONSOLE: return TXT(TX_ALL_INDIRIZZO_RISPONDE_UN_ALTRA);
	case DW_CONNECT_UNSUPPORTED: return TXT(TX_NON_E_UNA_PS5_SUPPORTATA);
	case DW_CONNECT_STANDBY: return TXT(TX_LA_CONSOLE_E_IN_RIPOSO_WAKE_NON);
	case DW_CONNECT_CTRL: return TXT(TX_CANALE_CTRL_CADUTO_PRIMA_DELL);
	case DW_CONNECT_OK: /* gli altri hanno già un messaggio loro in play() */
	case DW_CONNECT_WAKE_FAILED:
	case DW_CONNECT_BAD_REGIST_KEY:
	case DW_CONNECT_CANCELLED:
	case DW_CONNECT_SESSION: break;
	}
	return TXT(TX_AVVIO_DELLA_SESSIONE_FALLITO);
}

static void net_poll(void);

/* ------------------------------------------------------------ reti con una pagina di accesso */

static struct {
	dw_thread *th;
	volatile int finita;
	bool si;
#if DW_STRUMENTI
	char host[64]; /* prova "accesso IP PORTA": un server finto al posto di quelli veri */
	unsigned porta;
#endif
} AC;

static void accesso_thread(void *arg)
{
	(void)arg;
#if DW_STRUMENTI
	AC.si = dw_prt_controlla(AC.host[0] ? AC.host : NULL, (uint16_t)AC.porta);
#else
	AC.si = dw_prt_controlla(NULL, 0);
#endif
	dw_flag_set(&AC.finita, 1);
}

static void overlay_accesso(void *arg)
{
	static const char *dots[4] = {"", ".", "..", "..."};
	char riga[64];
	dwt_componi(riga, sizeof(riga), TXT(TX_CONTROLLO_LA_RETE), (dwt_valori){.s = {dots[(dw_time_ms() / 400) % 4]}});
	dialog4_t d = {(const char *)arg, riga, NULL, NULL, NULL, NULL, NULL, false, NULL, false};
	overlay_dialog4(&d);
}

/* Dopo un errore che può venire da una rete di hotel o bar, mai durante il gioco e mai a tempo: se la rete ha una
 * pagina di accesso lo dice, con il consiglio dell'hotspot (decisione dell'utente, 2026-12-14), e torna true. Di solito
 * dura meno di un secondo, al massimo circa 7 se la rete non risponde proprio. */
static bool finestra_accesso(const char *titolo)
{
	if (lock_up()) /* dietro il blocco la finestra si chiuderebbe da sola */
		return false;
	net_poll();
	if (V.net_state != SCE_NETCTL_STATE_CONNECTED) /* senza Wi-Fi mai DNS né connessioni */
		return false;
	AC.finita = 0;
	AC.si = false;
	AC.th = dw_thread_start("dw_accesso", accesso_thread, NULL, 32 * 1024);
	if (!AC.th)
		return false;
	while (!dw_flag_get(&AC.finita)) {
		lock_on_resume(); /* uno standby qui: il risveglio si segna prima dello sblocco, se no il blocco torna */
		wait_lock_input();
		frame(overlay_accesso, (void *)titolo);
	}
	dw_thread_join(AC.th);
	AC.th = NULL;
	if (!AC.si || g_quit)
		return false;
	dialog4_t d = {TXT(TX_QUESTA_RETE_CHIEDE_UN_ACCESSO), TXT(TX_HA_UNA_PAGINA_DI_ACCESSO_COME), TXT(TX_USA_L_HOTSPOT_DEL_TELEFONO), NULL,
	               TXT(TX_HO_CAPITO), NULL, NULL, false, NULL, true};
	choose(&d);
	return true;
}

/* Messaggio utile per una connessione via Internet non riuscita (stato del core) */
static void psn_fail_message(const dws_state *s)
{
	const dw_psnc_result *pr = &s->psn;
	DW_LOGI("gioco: via Internet non riuscita: %s (fase \"%s\")", dw_psnc_status_str(pr->status),
	        dw_psnc_phase_name(pr->phase));
	const char *t = TXT(TX_CONNESSIONE_VIA_INTERNET_NON), *l1 = TXT(TX_RIPROVA_FRA_POCO), *l2 = NULL;
	char wait[96];
	switch (pr->status) {
	case DW_PSNC_AUTH: {
		/* dietro la schermata di blocco la finestra si chiuderebbe da sola: l'avviso resta per
		 * quella dell'XMB, dopo lo sblocco */
		if (lock_up())
			return;
		dwp_take_rejected_notice(); /* lo dice questa finestra: non anche quella dell'XMB */
		const int q = dwp_get_state() == DWP_CHIUSO ? sgt_per_psn(dwp_perche()) : -1;
		if (q >= 0) { /* Sony non c'entra: è il file salvato che non si apre */
			ott_finestra f;
			sgt_finestra(&f, lng_lingua(), q);
			if (finestra_ott(&f) == 1 && f.o[0])
				psn_login_flow();
			return;
		}
		/* Accesso ancora buono (nessun rinnovo rifiutato da Sony): un 403 da una rete filtrata, o un 401 con il rinnovo
		 * fallito per la rete, non vuol dire che l'accesso sia da rifare. Il tasto resta (controllo 1.0, B7) */
		const bool buono = dwp_get_state() == DWP_LINKED;
		dialog4_t d = {TXT(buono ? TX_PSN_NON_HA_ACCETTATO_LA : TX_RIFAI_L_ACCESSO_ALL_ACCOUNT_PSN),
		               TXT(buono ? TX_L_ACCESSO_SALVATO_C_E_ANCORA : TX_SONY_NON_ACCETTA_PIU_L_ACCESSO),
		               TXT(buono ? TX_SE_SUCCEDE_ANCORA_CAMBIA_RETE : TX_RIFALLO_CON_IL_TELEFONO_CI), NULL, TXT(TX_RIFAI_L_ACCESSO),
		               TXT(TX_PIU_TARDI), NULL, false, NULL, false};
		DW_LOGI("gioco: PSN ha rifiutato la richiesta, accesso salvato %s", buono ? "ancora buono" : "da rifare");
		if (confirm(&d))
			psn_login_flow();
		return;
	}
	case DW_PSNC_CLOCK:
		t = CLOCK_TITLE;
		l1 = CLOCK_FIX;
		l2 = TXT(TX_POI_RIPROVA_SE_L_ORA_E_GIUSTA);
		break;
	case DW_PSNC_UNREACHABLE:
		if (pr->phase == DW_PSNC_PH_LOGIN && dwp_refreshed() && dwp_refresh_result() == DW_PSN_AUTH_WAIT) {
			t = TXT(TX_SONY_CHIEDE_DI_ASPETTARE); /* rinnovo dell'accesso con HTTP 429 */
			l1 = TXT(TX_TROPPE_RICHIESTE_IN_POCO_TEMPO);
			break;
		}
		if (finestra_accesso(TXT(TX_NON_RIESCO_A_RAGGIUNGERE_PSN)))
			return;
		t = TXT(TX_NON_RIESCO_A_RAGGIUNGERE_PSN);
		l1 = TXT(TX_CONTROLLA_CHE_QUESTA_RETE_WI_FI);
		l2 = TXT(TX_RIPROVA_FRA_POCO);
		break;
	case DW_PSNC_CERT:
		if (finestra_accesso(TXT(TX_NON_RIESCO_A_RAGGIUNGERE_PSN)))
			return;
		t = CERT_TITLE;
		l1 = CERT_L1;
		l2 = CERT_L2;
		break;
	case DW_PSNC_NO_CONSOLE:
		t = TXT(TX_LA_PS5_NON_RISULTA_NEL_TUO);
		l1 = TXT(TX_CONTROLLA_CHE_ABBIA_LA);
		l2 = TXT(TX_LO_STESSO_ACCOUNT_PSN_E_LO);
		break;
	case DW_PSNC_COOLDOWN:
		t = TXT(TX_PSN_CHIEDE_DI_ASPETTARE);
		if (pr->retry_min_s > 0 && pr->retry_min_s <= 60)
			snprintf(wait, sizeof(wait), "%s", TXT(TX_RIPROVA_FRA_UN_MINUTO_NON_PRIMA));
		else if (pr->retry_min_s > 0)
			dwt_componi(wait, sizeof(wait), TXT(TX_RIPROVA_FRA_MINUTI_NON_PRIMA), (dwt_valori){.n = {(pr->retry_min_s + 59) / 60}});
		else
			snprintf(wait, sizeof(wait), "%s", TXT(TX_RIPROVA_FRA_QUALCHE_MINUTO_NON));
		l1 = wait;
		break;
	case DW_PSNC_NO_ANSWER:
		t = TXT(TX_LA_PS5_NON_HA_RISPOSTO);
		l1 = TXT(TX_DA_FUORI_SI_ACCENDE_SOLO_DALLA);
		l2 = TXT(TX_RESTA_CONNESSO_A_INTERNET_E_L);
		break;
	case DW_PSNC_PUNCH:
		t = TXT(TX_COLLEGAMENTO_DIRETTO_NON);
		l1 = TXT(TX_QUESTA_RETE_NON_LO_PERMETTE);
		l2 = TXT(TX_E_RETI_PUBBLICHE_PROVA_UN_ALTRA);
		break;
	case DW_PSNC_IN_USE:
		t = TXT(TX_PS5_GIA_IN_USO);
		l1 = TXT(TX_C_E_UN_ALTRA_SESSIONE);
		l2 = TXT(TX_OPPURE_RIPROVA_FRA_UN_MINUTO);
		break;
	case DW_PSNC_PSN:
		t = TXT(TX_PSN_HA_RISPOSTO_IN_MODO);
		l1 = TXT(TX_RIPROVA_FRA_QUALCHE_MINUTO);
		break;
	default:
		if (pr->status == DW_PSNC_SESSION && pr->ctrl_ok && pr->err == DW_ERR_UNSUPPORTED) {
			t = CODICE_TITLE;
			l1 = CODICE_L1;
			l2 = CODICE_L2;
			break;
		}
		l1 = TXT(TX_RIPROVA_FRA_POCO_SE_SUCCEDE);
		break;
	}
	dialog4_t d = {t, l1, l2, NULL, TXT(TX_HO_CAPITO), NULL, NULL, false, NULL, true};
	choose(&d);
}

#define PARTITA_BUONA_MS 60000 /* stream di almeno tanto: i plugin nuovi di un aggiornamento hanno retto una partita */

/* Prima del primo pacchetto di una partita la rete degli aggiornamenti deve essere finita: play() l'ha fermata come prima
 * cosa, qui si aspetta la fine del suo thread e si restituisce la memoria (piano_tappa6.md, sezione 9). Senza un lavoro in
 * corso, cioè quasi sempre, sono pochi confronti in memoria: nessuna attesa e nessun fotogramma. Con un controllo
 * automatico a metà di solito sono 5 ms, fino a circa 4 s solo se il DNS non risponde: intanto si vede "Connessione a..." e
 * O annulla. Si allunga la connessione, mai il gioco, e la partita non si rifiuta mai. false = annullata. */
static bool ota_rete_via(void)
{
	const uint64_t t0 = dw_time_ms();
	uint64_t disegno = 0;
	while (dwo_rete_occupata() && !G.cancel && !g_quit) {
		connecting_input();
		if (dw_time_ms() >= disegno) {
			if (dw_time_ms() - G.t0 > 2000)
				G.t0 = dw_time_ms() - 2000; /* "Accensione della console" non ancora: non si è mandato niente */
			frame(overlay_connecting, NULL);
			disegno = dw_time_ms() + 30; /* come cb_should_stop: fra un disegno e l'altro si guarda se ha finito */
		} else {
			sceKernelDelayThread(1000);
		}
	}
	if (G.cancel || g_quit)
		return false; /* il thread finisce da solo, dietro: l'esito lo guarda ota_auto_passo */
	dwo_rete_libera();
	G.t0 = dw_time_ms();
	DW_LOGI("ota: rete ferma, %u byte tenuti, attesa %u ms", (unsigned)dwo_rete_tenuti(), (unsigned)(G.t0 - t0));
	return true;
}

/* Millisecondi dal risveglio, o dall'accensione se è più vicina */
static uint32_t ms_da_sveglia(void)
{
	const uint64_t su = (uint64_t)sceKernelGetSystemTimeWide() / 1000, ora = dw_time_ms(), sv = g_sveglia_ms;
	const uint64_t ms = sv && ora - sv < su ? ora - sv : su;
	return ms < UINT32_MAX ? (uint32_t)ms : UINT32_MAX;
}

static dw_wifi_esito wifi_giudizio(uint32_t ms_attesa)
{
	return dw_wifi_giudica(V.net_state, ms_da_sveglia(), g_wifi_caduto, ms_attesa);
}

/* Dopo uno standby vero il Wi-Fi torna da solo in 4-6 s (e subito dopo l'accensione può volere un
 * attimo): chi ha già premuto X lo aspetta con "Connessione a..." a schermo, O annulla. Con il Wi-Fi
 * pronto, cioè quasi sempre, è un confronto. Mai durante il gioco. false = annullata, o la rete non c'è. */
static bool wifi_aspetta(void)
{
	const uint64_t t0 = dw_time_ms();
	dw_wifi_esito w = wifi_giudizio(0);
	if (w == DW_WIFI_PRONTO)
		return true;
	G.aspetta_wifi = true;
	while (w == DW_WIFI_ASPETTA && !G.cancel && !g_quit) {
		connecting_input();
		net_poll();
		frame(overlay_connecting, NULL);
		w = wifi_giudizio((uint32_t)(dw_time_ms() - t0));
	}
	G.aspetta_wifi = false;
	G.t0 = dw_time_ms();
	DW_LOGI("gioco: Wi-Fi %s dopo %u ms di attesa", w == DW_WIFI_PRONTO ? "pronto" : G.cancel ? "non aspettato (annullata)" : "non tornato",
	        (unsigned)(G.t0 - t0));
	return w == DW_WIFI_PRONTO && !G.cancel && !g_quit;
}

/* play() lasciata prima della connessione: O, standby o tasto di accensione tenuto */
static void play_annullata(const char *quando)
{
	DW_LOGI("gioco: annullata %s", quando);
	dwl_game_save(GAME_LOG_FILE, GAME_LOG_PRIMA);
	if (G.power_ask)
		power_dialog();
	else
		toast(TOAST_INFO, TXT(TX_CONNESSIONE_ANNULLATA));
}

/* Account PSN collegato: la via Internet c'è */
static bool psn_collegato(void)
{
#if DW_STRUMENTI
	if (g_no_psn_test) /* "nopsn 1": come senza account */
		return false;
#endif
	return dwp_get_state() == DWP_LINKED;
}

static void play(int idx)
{
	/* aggiornamenti: un controllo automatico in corso si ferma subito; la fine si aspetta più sotto (ota_rete_via), con
	 * "Connessione a..." già a schermo. Senza un lavoro in corso è un confronto */
	dwo_rete_ferma();
#if DW_STRUMENTI
	/* prove OTA (solo sviluppo): senza una prova in corso è una lettura; una prova che non si
	 * ferma in 2 s non deve girare durante il gioco, quindi la partita non parte */
	if (!dwota_stop_for_game()) {
		DW_LOGW("gioco: partita non avviata: una prova otaprova è ancora in corso");
		toast(TOAST_WARN, "Prova di sviluppo ancora in corso: riprova fra poco");
		return;
	}
#endif
	if (idx < 0 || idx >= C.n)
		return;
#if DW_STRUMENTI
	const bool force_psn = g_force_psn;
	g_force_psn = false;
#else
	const bool force_psn = false; /* via Internet si va solo quando la PS5 non è in casa */
#endif
	if (wifi_giudizio(0) == DW_WIFI_NO) {
		toast(TOAST_WARN, WIFI_OFF_TOAST);
		return;
	}
	cons_lock();
	console_t k = C.c[idx];
	cons_unlock();
	if (!k.registered) {
		toast(TOAST_INFO, TXT(TX_CONSOLE_DA_REGISTRARE_SULLA));
		return;
	}
	dw_registration *reg = sgr_posto(idx); /* resta lì per tutta la partita: nessuna copia */
	if (k.reg_unsaved && save_registration(reg)) {
		cons_lock();
		C.c[idx].reg_unsaved = false;
		cons_unlock();
		DW_LOGI("ui: registrazione di %s salvata al secondo tentativo", dw_log_nome(k.name));
	}
	const bool psn_ok = psn_collegato();
#if DW_STRUMENTI
	if (force_psn && !psn_ok) {
		toast(TOAST_WARN, TXT(TX_ACCOUNT_PSN_NON_COLLEGATO));
		return;
	}
#endif
	/* diario di rete (solo sviluppo): mai durante una partita. Qui e non in cima, così una partita rifiutata (niente Wi-Fi,
	 * console da registrare) non lo spegne */
	dwdia_ferma();
	/* da qui il registro va anche in ultima_partita.log: ogni uscita più sotto lo salva */
	dwl_game_begin();
	uig_mem_log("prima della partita");
	uig_frames_log(true); /* fluidità del menu prima della partita */
	memset(&G, 0, sizeof(G));
#if DW_STRUMENTI
	/* anteprime dal PC finite (menuprev, micbarprova): durante la connessione e nel menu in
	 * gioco si vedono le cose vere */
	V.menu_preview = false;
	g_meter_fake = 0;
	g_meter_fake_noise = MIC_FAKE_NOISE_DB;
#endif
	G.name = k.name;
	G.t0 = G.t_start = dw_time_ms();
	G.suspend0 = g_suspend_n;
	g_sospesa = false; /* chi sceglie una PS5 è sveglio: un annuncio senza il suo risveglio non resta appeso */
	G.resume0 = G.risvegli = g_resume_n;
	G.prev_buttons = ~0u; /* il tasto X appena premuto non conta */
	touch_ignore(&G.touch); /* né il dito che ha toccato la console */
	g_cancel_pressed = false;
#if DW_STRUMENTI
	dwi_back_map_reset();
	dwl_clear_stop();
#endif
	if (!ota_rete_via()) {
		play_annullata("mentre si fermava la rete degli aggiornamenti");
		return;
	}
	if (!wifi_aspetta()) {
		if (G.cancel || g_quit) {
			play_annullata("mentre aspettavo il Wi-Fi");
		} else {
			dwl_game_save(GAME_LOG_FILE, GAME_LOG_PRIMA);
			toast(TOAST_WARN, WIFI_OFF_TOAST);
		}
		return;
	}
	/* nome della rete per il menu in gioco (fuori casa: l'hotspot), letto adesso e non più
	 * fino alla fine della partita: nel ciclo dello stream niente sceNetCtl in più */
	net_name_refresh(V.net_state);

	/* In casa o via Internet: se la ricerca in casa vede la PS5 si gioca in casa; se non
	 * la vede e l'Account PSN è collegato, via Internet (decisione dell'utente). Eccezione:
	 * la PS5 messa a riposo da Dreamware da poco, sulla stessa rete (g_bed): in casa,
	 * svegliata anche se non risponde. */
	G.via_psn = force_psn;
	uint8_t mac[6];
	memcpy(mac, reg->mac, sizeof(mac));
	char net_id[DW_BED_NET_MAX];
	uint64_t bed_ago = 0, bed_now = bed_clock_ms();
	bool bed_recent = !force_psn && bed_now && net_identity(net_id, sizeof(net_id)) &&
	                  dw_bed_memo_recent(&g_bed, mac, net_id, bed_now, &bed_ago);
	if (bed_recent) {
		DW_LOGI("gioco: %s messa a riposo da Dreamware %u,%u s fa, stessa rete: in casa, la sveglio anche se non "
		        "risponde (fino a %u s)",
		        dw_log_nome(k.name), (unsigned)(bed_ago / 1000), (unsigned)(bed_ago % 1000 / 100), BED_WAKE_MS / 1000);
	} else if (!G.via_psn && k.state == ST_UNKNOWN && psn_ok) {
		G.searching_home = true;
		int hs = home_search(idx);
		G.searching_home = false;
		if (hs < 0) {
			play_annullata("durante la ricerca in casa");
			return;
		}
		cons_lock();
		k.state = C.c[idx].state;
		dw_strlcpy(k.addr, C.c[idx].addr, sizeof(k.addr));
		cons_unlock();
		G.via_psn = hs == 0;
		DW_LOGI("gioco: %s %s", dw_log_nome(k.name), hs ? "trovata in casa adesso" : "non trovata in casa: via Internet");
		G.t0 = dw_time_ms();
	}
	/* La PS5 ha cambiato indirizzo (DHCP, router riavviato): vale quello trovato
	 * dalla ricerca, che la riconosce dal MAC (e dw_connect ricontrolla il MAC a
	 * quell'indirizzo). Le chiavi restano valide: niente nuovo PIN. */
	if (!G.via_psn && k.addr[0] && strcmp(k.addr, reg->host_addr) != 0) {
		DW_LOGI("gioco: %s ora è a %s (registrata a %s): uso il nuovo indirizzo", dw_log_nome(k.name), dw_log_ip(k.addr),
		        dw_log_ip(reg->host_addr));
		dw_strlcpy(reg->host_addr, k.addr, sizeof(reg->host_addr));
		if (!save_registration(reg)) {
			cons_lock();
			C.c[idx].reg_unsaved = true; /* si riprova alla prossima partita */
			cons_unlock();
		}
	}
	/* versione appena installata: un avvio arrivato a una partita è riuscito, e una partita cominciata con un plugin
	 * nuovo si conta. Di solito è la lettura di una variabile; nessun'altra scrittura degli aggiornamenti fino alla fine
	 * della partita. Da qui in poi play() ha una sola uscita, e dwo_dopo_partita arriva sempre */
	dwo_prima_di_giocare();
	DW_LOGI("gioco: connessione a %s (%s)", dw_log_nome(k.name), G.via_psn ? "via Internet" : dw_log_ip(k.addr));

	dws_config cfg;
	dws_config_default(&cfg);
	cfg.bitrate_kbps = k_quality[S.quality].kbps;
#if DW_STRUMENTI
	cfg.rcvbuf = g_rcvbuf_test;
	cfg.mtu = g_mtu_test;
#endif
	cfg.wake_blind = bed_recent;
	cfg.wake_timeout_ms = bed_recent ? BED_WAKE_MS : 0;
	G.quality = S.quality; /* per il menu in gioco: la qualità di questa partita */
	G.vsync = S.vsync;
	cfg.vsync = S.vsync;
	cfg.should_stop = cb_should_stop;
	cfg.on_streaming = cb_streaming;
	cfg.read_input = cb_read_input;
	cfg.on_second = cb_second;
#if DW_STRUMENTI
	cfg.pts = L.want > 0; /* misura della latenza: il pts dice da quale AU viene ogni immagine */
	if (L.want > 0 && L.pull > 0)
		cfg.pull_max = L.pull;
	if (L.want > 0 && L.nv12)
		cfg.yuv = true;
	if (L.want > 0) {
		if (L.bo >= 0)
			cfg.pull_backoff = L.bo;
		if (L.cdram >= 0)
			cfg.decmem_cdram = L.cdram != 0;
		if (L.flip >= 0)
			cfg.flip_early = L.flip != 0;
		if (L.rp >= 0)
			cfg.rp_mode = L.rp != 0;
		if (L.kbps > 0)
			cfg.bitrate_kbps = L.kbps;
		if (L.vsync >= 0)
			cfg.vsync = L.vsync != 0;
		DW_LOGI("latenza: decoder bo=%d cdram=%d flip=%d rp=%d", cfg.pull_backoff, cfg.decmem_cdram, cfg.flip_early,
		        cfg.rp_mode);
	}
	if (D.seconds > 0) {
		cfg.pts = true; /* il ritardo del decoder si legge dal pts */
		if (D.pull > 0)
			cfg.pull_max = D.pull;
		if (D.bo >= 0)
			cfg.pull_backoff = D.bo;
		if (D.flip >= 0)
			cfg.flip_early = D.flip != 0;
		if (D.cdram >= 0)
			cfg.decmem_cdram = D.cdram != 0;
		cfg.yuv = D.nv12;
		cfg.trace = D.trace;
		if (D.rp >= 0)
			cfg.rp_mode = D.rp != 0;
		if (D.kbps > 0)
			cfg.bitrate_kbps = D.kbps;
		if (D.vsync >= 0)
			cfg.vsync = D.vsync != 0;
		if (D.snap > 0) {
			SN.uid = sceKernelAllocMemBlock("dw_snap", SCE_KERNEL_MEMBLOCK_TYPE_USER_RW, SNAP_BYTES, NULL);
			void *base = NULL;
			if (SN.uid >= 0 && sceKernelGetMemBlockBase(SN.uid, &base) >= 0) {
				SN.data = base;
				SN.used = SN.n = 0;
				SN.on = SN.full = false;
				SN.want = (unsigned)D.snap;
				cfg.on_au = snap_au;
			}
		}
		DW_LOGI("dectest: inizio %s, %d s", D.desc, D.seconds);
	}
#endif
	int arm0 = scePowerGetArmClockFrequency();
#if DW_STRUMENTI
	if (L.want > 0 && L.arm > 0) {
		int rc = scePowerSetArmClockFrequency(L.arm);
		DW_LOGI("latenza: processore %d -> %d MHz (0x%08x), bus %d, GPU %d, AU vuoti per frame %d", arm0,
		        scePowerGetArmClockFrequency(), (unsigned)rc, scePowerGetBusClockFrequency(), scePowerGetGpuClockFrequency(),
		        cfg.pull_max ? cfg.pull_max : 1);
	}
#endif
	cfg.before_teardown = cb_before_teardown;
	cfg.closing_behind = cb_closing_behind;
	cfg.closing_tick = cb_closing_tick;
	cfg.suspended = cb_suspended;
	cfg.lost = cb_lost;
	cfg.goto_bed = cb_goto_bed;
	/* microfono: solo se l'utente l'ha acceso; parte dopo l'avvio dello stream (dws_run) */
	dwm_request(S.mic);
	memset(&M, 0, sizeof(M));
	M.volume = -1;
	G.rssi_pct = G.rssi_dbm = -1;
	dwi_init();
	dwi_set_gestures(true);
	dwi_set_swap_lr(S.swap_lr);
	dwi_set_back_zones(S.zone[0], S.zone[1]);
	/* con il tasto PS vero: in gioco il sistema non lo usa (niente LiveArea né
	 * menu rapido: volume e luminosità sono nel menu di Dreamware). Se il blocco
	 * non riesce il PS resta al sistema e in gioco vale Start+Select. PS_BTN_2:
	 * come PS_BTN ma senza il simbolo di divieto che il sistema mostra a ogni
	 * pressione (con PS_BTN compariva ogni volta che si usava il PS in gioco). */
	const SceShellUtilLockType ps_lock =
		(SceShellUtilLockType)(SCE_SHELL_UTIL_LOCK_TYPE_PS_BTN_2 | SCE_SHELL_UTIL_LOCK_TYPE_QUICK_MENU);
	g_ps_ingame = false;
	if (g_ps_plugin) {
		int rl = sceShellUtilLock(ps_lock);
		if (rl < 0)
			DW_LOGW("tasto PS: blocco del sistema non riuscito: 0x%08x (in gioco PS = Start+Select)", (unsigned)rl);
		else
			g_ps_ingame = true;
	}
	dwi_set_ps_button(g_ps_ingame);
	dw_connect_result r;
	memset(&r, 0, sizeof(r));
	int cap0 = scePowerGetBatteryRemainCapacity();
	uint64_t tcap0 = dw_time_ms();
	/* Risparmio energetico della radio spento per la partita (ping a 2 s: mediana
	 * 56 -> 2 ms; OSSERVAZIONI), solo se era acceso, e riacceso alla fine. Il file
	 * promemoria fa riaccendere all'avvio dopo un'uscita brusca. */
	bool wifi_ps_restore = false;
#if DW_STRUMENTI
	const bool wifi_off = !((D.seconds > 0 && D.wlan == 0) || (L.want > 0 && L.wlan == 0));
#else
	const bool wifi_off = true;
#endif
	if (wifi_off) {
		int w = dwwifi_get();
		if (w >= 0 && ((unsigned)w & DWWIFI_PS_BIT)) {
			FILE *mf = fopen(WIFI_PS_MARK, "w");
			if (mf)
				fclose(mf);
			/* anche se non confermata, la richiesta può arrivare dopo: allora a fine
			 * partita si riaccende comunque (era acceso, quindi è sempre giusto) */
			wifi_ps_restore = dwwifi_set_powersave(false) != DWWIFI_SKIPPED;
			if (!wifi_ps_restore)
				sceIoRemove(WIFI_PS_MARK);
		} else {
			dwwifi_log("inizio partita (risparmio energetico già spento)");
		}
	} else {
		dwwifi_log("inizio partita (lasciato com'è)");
	}
#if DW_STRUMENTI
	g_cap_n = 0;
#endif
	/* "Un'altra sessione Remote Play è attiva" (HTTP 403, 0x80108b10): dopo
	 * l'uscita la PS5 tiene aperta la sessione per qualche secondo, fino a ~1 min
	 * dopo un'uscita brusca. Si riprova ogni 2 s: fino a 60 s se l'ultima partita
	 * di Dreamware è finita da poco, altrimenti 20 s (forse è davvero un altro
	 * dispositivo). O annulla. Via Internet niente ripetizioni automatiche: ogni tentativo
	 * rifà tutta la sequenza (~30 s), il messaggio dice di riprovare fra poco. */
	dw_err e;
	bool tried_psn_fallback = false;
	for (;;) {
		if (G.via_psn) {
			char nome_psn[sizeof(reg->nickname)]; /* una copia: l'indirizzo del posto, accanto alle chiavi, non gira per la partita */
			dw_strlcpy(nome_psn, reg->nickname, sizeof(nome_psn));
			e = play_psn(&k, nome_psn, &cfg, &r);
			break;
		}
		e = dws_run(reg, &cfg, &r);
		if (!g_streaming)
			connect_standby_check(); /* niente ripiego via Internet né altri tentativi dopo uno standby */
		/* sveglia alla cieca senza nessuna risposta in BED_WAKE_MS: la PS5 non è solo in
		 * discesa a riposo (spenta, staccata, altrove). Si dimentica il riposo, così il
		 * prossimo tentativo non rifà l'attesa e segue la regola di sempre. */
		if (r.blind && !r.first_reply_ms && r.status == DW_CONNECT_NO_REPLY && g_bed.valid &&
		    memcmp(g_bed.mac, mac, sizeof(mac)) == 0) {
			memset(&g_bed, 0, sizeof(g_bed));
			DW_LOGI("gioco: %s non ha mai risposto alla sveglia: riposo dimenticato", dw_log_nome(k.name));
		}
		/* la PS5 non risponde in casa (era vista da poco, o la ricerca era fallita): se
		 * l'Account PSN è collegato, via Internet */
		if (!g_streaming && !G.cancel && !g_quit && r.status == DW_CONNECT_NO_REPLY && !tried_psn_fallback &&
		    psn_ok) {
			DW_LOGI("gioco: %s non risponde in casa: provo via Internet", dw_log_nome(k.name));
			tried_psn_fallback = true;
			G.via_psn = true;
			G.psn_phase = DW_PSNC_PH_NONE;
			G.t0 = dw_time_ms();
			memset(&r, 0, sizeof(r));
			continue;
		}
		if (g_streaming || G.cancel || g_quit || r.status != DW_CONNECT_SESSION || r.reason != DW_RP_REASON_IN_USE)
			break;
		uint64_t now = dw_time_ms();
		if (!G.retry_until) {
			bool recent = g_last_stream_end_ms && now - g_last_stream_end_ms < 90000;
			G.retry_until = now + (recent ? 60000 : 20000);
		}
		if (now >= G.retry_until)
			break;
		G.retrying = true;
		G.retries++;
		DW_LOGI("gioco: la PS5 dice che un'altra sessione è attiva: riprovo fra 2 s (tentativo %u)", G.retries);
		uint64_t until = now + 2000;
		while (dw_time_ms() < until && !G.cancel && !g_quit) {
			cb_should_stop(NULL); /* interfaccia viva e O per annullare */
			sceKernelDelayThread(10000);
		}
		if (G.cancel || g_quit)
			break;
		memset(&r, 0, sizeof(r));
	}
	/* standby durante la connessione finita con un errore senza un altro giro di cb_should_stop: come
	 * annullata (niente finestre dell'errore, che dietro il blocco si chiuderebbero da sole) */
	if (!g_streaming)
		connect_standby_check();
	G.retrying = false;
	if (g_streaming)
		g_last_stream_end_ms = dw_time_ms();
#if DW_STRUMENTI
	if (D.seconds > 0 && D.keys && g_cap_n) {
		char cpath[96];
		snprintf(cpath, sizeof(cpath), DATA_DIR "/br%d_%u.rgba", cfg.bitrate_kbps ? cfg.bitrate_kbps : 6000,
		         g_cap_second);
		capture_write(cpath);
	}
#endif
	if (wifi_ps_restore) {
		g_wifi_restore_pending = true;
		wifi_restore_try("fine partita");
		if (g_wifi_restore_pending)
			DW_LOGW("wifi: risparmio energetico non ancora riacceso: riprovo fra poco");
	}
#if DW_STRUMENTI
	snap_finish();
#endif
	if (g_ps_ingame)
		sceShellUtilUnlock(ps_lock); /* fuori dal gioco il tasto PS torna al sistema */
	g_ps_ingame = false;
	dwi_set_ps_button(false);
	if (g_menu_ps_locked) { /* l'Unlock della partita ha tolto anche quello del menu */
		g_menu_ps_locked = false;
		menu_ps_lock(appliance_mode());
	}
	int cap1 = scePowerGetBatteryRemainCapacity();
	if (scePowerGetArmClockFrequency() != arm0)
		scePowerSetArmClockFrequency(arm0); /* frequenza di serie fuori dal gioco */
	uint64_t mins10 = (dw_time_ms() - tcap0) / 6000; /* decimi di minuto */
	if (cap0 > 0 && cap1 > 0 && mins10 >= 10 && !scePowerIsBatteryCharging())
		DW_LOGI("batteria: %d mAh in %u,%u min = consumo medio %d mA", cap0 - cap1, (unsigned)(mins10 / 10),
		        (unsigned)(mins10 % 10), (int)((int64_t)(cap0 - cap1) * 600 / (int64_t)mins10));
	if (G.settings_dirty)
		settings_save();
#if DW_STRUMENTI
	if (g_streaming)
		dwi_back_map_save(DATA_DIR "/retro_mappa.bin"); /* zone L1/R1: dati per ridisegnarle */
#endif
	bool streamed = g_streaming;
	g_streaming = false;
	const dws_state *s = dws_get_state();
	DW_LOGI("gioco: fine (%s), %u s, %u frame, %u persi", dw_err_str(e), (unsigned)(s->elapsed_ms / 1000), s->frames,
	        s->video ? s->video->frames_lost : 0u); /* NULL se play_psn è tornata prima della prima dws_run */
	if (streamed) {
		/* i frame qui sopra sono quelli arrivati dalla rete: questi sono quelli del decoder */
		const dwv_stats *vs = dwv_get_stats();
		DW_LOGI("gioco: video: decoder %s, %u AU decodificati, %u immagini, %u mostrate, %u errori",
		        s->decoder ? "pronto" : "NON pronto (niente video)", (unsigned)vs->submitted, (unsigned)vs->output,
		        (unsigned)vs->flips, (unsigned)vs->errors);
		DW_LOGI("gioco: Wi-Fi: pause nella ricezione >=30 ms %u, >=50 ms %u, >=100 ms %u, la più lunga %u ms",
		        (unsigned)G.gaps30, (unsigned)G.gaps50, (unsigned)G.gaps100, (unsigned)(G.gap_max_us / 1000));
		uint64_t ms = s->elapsed_ms ? s->elapsed_ms : 1;
		unsigned avg_kbps = (unsigned)(G.net_bytes * 8 / ms);
		unsigned crypto10 = (unsigned)(G.us_crypto / ms), recv10 = (unsigned)(G.us_receiver / ms); /* decimi di % */
		DW_LOGI("gioco: rete: %u,%u Mbit/s medi, secondo più carico %u,%u Mbit/s; decifratura %u,%u%% di un core, "
		        "ricevitore %u,%u%%",
		        avg_kbps / 1000, (avg_kbps % 1000) / 100, G.kbps_max / 1000, (G.kbps_max % 1000) / 100, crypto10 / 10,
		        crypto10 % 10, recv10 / 10, recv10 % 10);
		dwm_stats mst = dwm_get_stats();
		if (mst.starts && s->st) {
			/* microfono: riepilogo della partita */
			const dw_stream *ss = s->st;
			DW_LOGI("gioco: microfono: %u pacchetti alla PS5 (%u,%u s di voce), MIC_CONNECT %s, MIC_TOGGLE %u; %u frame "
			        "codificati, gate aperto %u%% del tempo (%u aperture); Opus %u µs medi (massimo %u), pulizia %u µs per "
			        "blocco; scartati: %u di misura sbagliata, %u per la coda piena, %u in ritardo, %u da spento; via %s%s",
			        (unsigned)ss->mic.packets, (unsigned)(ss->mic.packets / 100), (unsigned)(ss->mic.packets / 10 % 10),
			        ss->mic.connected ? "sì" : "no", (unsigned)ss->mic.toggles, (unsigned)mst.encoded,
			        mst.frames ? (unsigned)((uint64_t)mst.frames_open * 100u / mst.frames) : 0u, (unsigned)mst.opens,
			        mst.encoded ? (unsigned)(mst.enc_us_total / mst.encoded) : 0u, (unsigned)mst.enc_us_max,
			        mst.blocks ? (unsigned)(mst.dsp_us_total / mst.blocks) : 0u, (unsigned)mst.bad_size,
			        (unsigned)mst.refused, (unsigned)ss->mic.late, (unsigned)ss->mic.muted,
			        dwm_route_name(mst.route), mst.headphones ? " (cuffie)" : "");
		}
	}
	/* PS5 messa a riposo in casa con il GOTO_BED confermato: la si ricorda (g_bed); ogni
	 * altra fine di una partita con questa PS5 la dimentica */
	if (streamed) {
		uint64_t bed_at = bed_clock_ms();
		if (!G.via_psn && G.goto_bed && s->bed_confirmed && bed_at && net_identity(net_id, sizeof(net_id))) {
			dw_bed_memo_set(&g_bed, mac, net_id, bed_at);
			DW_LOGI("gioco: riposo di %s ricordato: per %u minuti, su questa rete, la sveglio in casa anche se non "
			        "risponde",
			        dw_log_nome(k.name), DW_BED_RECENT_MS / 60000u);
		} else if (g_bed.valid && memcmp(g_bed.mac, mac, sizeof(mac)) == 0) {
			memset(&g_bed, 0, sizeof(g_bed));
		}
	}
	uig_mem_log("dopo la partita");
	uig_frames_log(false); /* la finestra di connessione si disegna apposta ogni 30 ms: non conta */
	/* una sola scrittura, a partita finita: per le prove fuori casa, da leggere dopo via FTP */
	dwl_game_save(GAME_LOG_FILE, GAME_LOG_PRIMA);
	/* prima delle finestre e dello spegnimento: la PSVITA è tornata, anche se è caduta la rete o ha chiuso la PS5 */
	dwo_dopo_partita(streamed && s->elapsed_ms >= PARTITA_BUONA_MS);
	if (!streamed && G.via_psn && !G.cancel && r.status != DW_CONNECT_CANCELLED && !G.power_ask) {
		psn_fail_message(s); /* un messaggio per ogni esito della sequenza PSN */
	} else if (!streamed && !G.cancel && r.status == DW_CONNECT_NO_REPLY && dwp_get_state() == DWP_REJECTED) {
		if (!lock_up()) { /* dietro il blocco l'avviso resta per la finestra dell'XMB, dopo lo sblocco */
			dwp_take_rejected_notice();
			dialog4_t d = {TXT(TX_PS5_NON_TROVATA_IN_QUESTA_RETE), TXT(TX_PER_GIOCARE_FUORI_CASA_RIFAI_L),
			               TXT(TX_CON_IL_TELEFONO_SONY_NON), NULL, TXT(TX_RIFAI_L_ACCESSO),
			               TXT(TX_CHIUDI), NULL, false, NULL, false};
			if (confirm(&d))
				psn_login_flow();
		}
	} else if (!streamed && !G.cancel && r.status == DW_CONNECT_NO_REPLY && !psn_collegato()) {
		/* chi non ha collegato l'account di solito è in casa: prima il consiglio per la casa */
		dialog4_t d = {TXT(TX_PS5_NON_TROVATA_IN_QUESTA_RETE), TXT(TX_IN_CASA_CONTROLLA_CHE_LA_PS5),
		               TXT(TX_FUORI_CASA_COLLEGA_PRIMA), NULL, TXT(TX_HO_CAPITO), NULL, NULL,
		               false, NULL, true};
		choose(&d);
	} else if (!streamed && !G.cancel && r.status == DW_CONNECT_CTRL && r.err == DW_ERR_UNSUPPORTED) {
		dialog4_t d = {CODICE_TITLE, CODICE_L1, CODICE_L2, NULL, TXT(TX_HO_CAPITO), NULL, NULL, false, NULL, true};
		choose(&d);
	} else if (!streamed) {
		char msg[128];
		if (G.cancel || r.status == DW_CONNECT_CANCELLED)
			snprintf(msg, sizeof(msg), "%s", TXT(TX_CONNESSIONE_ANNULLATA));
		else if (r.status == DW_CONNECT_SESSION && r.reason == DW_RP_REASON_IN_USE)
			snprintf(msg, sizeof(msg), "%s", TXT(TX_LA_PS5_HA_UN_ALTRA_SESSIONE));
		else if (r.status == DW_CONNECT_WAKE_FAILED) /* se non accetta più questa Vita, al tentativo dopo lo dice */
			snprintf(msg, sizeof(msg), "%s", TXT(TX_LA_PS5_NON_SI_E_ACCESA));
		else if (r.status == DW_CONNECT_SESSION && r.err == DW_ERR_REFUSED &&
		         (r.reason == DW_RP_REASON_CRASH || r.reason == DW_RP_REASON_RP_VERSION))
			dwt_componi(msg, sizeof(msg), TXT(TX_CONNESSIONE_RIFIUTATA), (dwt_valori){.s = {motivo_testo(r.reason)}});
		else
			dwt_componi(msg, sizeof(msg), TXT(TX_CONNESSIONE_NON_RIUSCITA_2), (dwt_valori){.s = {stato_testo(r.status)}});
		/* rifiuto della PS5 (HTTP diverso da 200) o chiavi salvate inutilizzabili:
		 * forse non riconosce più questa Vita */
		const char *why = NULL;
		if (G.cancel || r.status == DW_CONNECT_CANCELLED || r.reason == DW_RP_REASON_IN_USE ||
		    r.reason == DW_RP_REASON_CRASH || r.reason == DW_RP_REASON_RP_VERSION)
			why = NULL;
		else if (r.status == DW_CONNECT_SESSION && r.err == DW_ERR_REFUSED)
			why = TXT(TX_LA_PS5_HA_RIFIUTATO_LA);
		else if (r.status == DW_CONNECT_BAD_REGIST_KEY)
			why = TXT(TX_I_DATI_SALVATI_DI_QUESTA_PS5);
		if (why) {
			DW_LOGI("gioco: rifiutata (%s, motivo 0x%08x): offro di registrarla di nuovo", dw_connect_status_str(r.status),
			        (unsigned)r.reason);
			offer_reregister(idx, why);
		} else {
			toast(G.cancel || r.status == DW_CONNECT_CANCELLED ? TOAST_INFO : TOAST_WARN, msg);
		}
	} else if (s->standby_lost) {
		toast(TOAST_INFO, TXT(TX_PARTITA_CHIUSA_DALLO_STANDBY)); /* non è un errore: l'ha voluto chi ha spento */
	} else if (e != DW_OK) {
		toast(TOAST_WARN, s->st->disconnected_by_console || s->psn_terminated ? TXT(TX_LA_CONSOLE_HA_CHIUSO_LA)
		                                                                      : TXT(TX_COLLEGAMENTO_CON_LA_CONSOLE));
	} else if (G.goto_bed) {
		toast(TOAST_OK, TXT(TX_PS5_MESSA_IN_RIPOSO));
	}
	C.search_now = true; /* stato aggiornato al ritorno */
	if (G.poweroff) {
		DW_LOGI("gioco: Spegni dal gioco: spengo la Vita");
		do_poweroff();
	} else if (G.power_ask) {
		power_dialog();
	}
}

/* ------------------------------------------------------------ registrazione con il PIN */

/* ID account PSN (base64 di 8 byte). Lo dà l'accesso con il telefono, o si scrive a mano (su 3.65 la PSVITA non si collega a PSN e
 * nel suo registro l'ID è vuoto). out si azzera con dw_psn_wipe. */
static sgr_esito g_account_esito; /* dell'ultima account_load */

static bool account_load(char *out, size_t cap)
{
	uint8_t acc[DW_PSN_ACCOUNT_ID_SIZE];
	size_t n = 0;
	char *testo = (char *)malloc(SGR_TESTO_MAX);
	out[0] = '\0';
	if (!testo)
		return false;
	g_account_esito = sgr_leggi(DW_SIG_ACCOUNT, NULL, testo, SGR_TESTO_MAX, &n);
	bool ok = g_account_esito == SGR_OK;
	while (ok && n > 0 && (testo[n - 1] == '\n' || testo[n - 1] == '\r' || testo[n - 1] == ' '))
		testo[--n] = '\0';
	ok = ok && n < cap && dw_account_id_parse(testo, acc) == DW_OK;
	if (ok)
		memcpy(out, testo, n + 1);
	dw_psn_wipe(acc, sizeof(acc));
	dw_psn_wipe(testo, SGR_TESTO_MAX);
	free(testo);
	return ok;
}

static bool account_save(const char *b64)
{
	return sgr_salva(DW_SIG_ACCOUNT, NULL, b64, strlen(b64), true);
}

/* Testo scritto -> base64. Si accettano i 12 caratteri in base64 (con '=' finale)
 * o il numero dell'ID (fino a 20 cifre, più facile da scrivere): 8 byte
 * little-endian come gli altri client. 12 sole cifre non sono un base64 valido
 * da 8 byte (ne darebbero 9): nessuna ambiguità. */
static bool account_normalizza(const char *in, char *b64, size_t cap, char t[48], uint8_t acc[DW_PSN_ACCOUNT_ID_SIZE])
{
	size_t n = 0;
	for (const char *p = in; *p && n + 1 < 48; p++)
		if (*p != ' ')
			t[n++] = *p;
	t[n] = '\0';
	if (dw_account_id_parse(t, acc) == DW_OK) {
		dw_strlcpy(b64, t, cap);
		return true;
	}
	if (n == 0 || n > 20)
		return false;
	uint64_t v = 0;
	for (size_t i = 0; i < n; i++) {
		if (t[i] < '0' || t[i] > '9')
			return false;
		uint64_t d = (uint64_t)(t[i] - '0');
		if (v > (UINT64_MAX - d) / 10)
			return false;
		v = v * 10 + d;
	}
	if (v == 0)
		return false;
	for (int i = 0; i < DW_PSN_ACCOUNT_ID_SIZE; i++)
		acc[i] = (uint8_t)(v >> (8 * i));
	return dw_base64_encode(acc, DW_PSN_ACCOUNT_ID_SIZE, b64, cap) > 0;
}

static bool account_normalize(const char *in, char *b64, size_t cap)
{
	char t[48];
	uint8_t acc[DW_PSN_ACCOUNT_ID_SIZE];
	const bool ok = account_normalizza(in, b64, cap, t, acc);
	dw_psn_wipe(t, sizeof(t));
	dw_psn_wipe(acc, sizeof(acc));
	return ok;
}

static void utf8_to_utf16(const char *s, SceWChar16 *w, size_t cap)
{
	size_t n = 0;
	while (*s && n + 1 < cap) {
		unsigned c = fnt_next_code(&s);
		w[n++] = (SceWChar16)(c > 0xFFFF ? '?' : c);
	}
	w[n] = 0;
}

/* Tastiera di sistema (sceImeDialog), modale. Dal PC (solo sviluppo): "ime TESTO"
 * risponde al posto dell'utente, "back" annulla. */
static bool ime_text(const char *title, bool numeric, unsigned maxlen, const char *initial, char *out, size_t cap)
{
	/* fino a 256 caratteri: il codice dell'accesso PSN si può scrivere anche con
	 * l'indirizzo intero della pagina di ritorno */
	static SceWChar16 wtitle[128], winit[64], wbuf[260];
	unsigned resume0 = g_resume_n, suspend0 = g_suspend_n;
	/* dietro la schermata di blocco (un'attesa finita mentre la PSVITA era bloccata) la
	 * tastiera di sistema comparirebbe sopra il blocco: annullata */
	if (lock_up()) {
		DW_LOGI("ui: tastiera non aperta: schermata di blocco");
		return false;
	}
	if (maxlen > 256)
		maxlen = 256;
	utf8_to_utf16(title, wtitle, sizeof(wtitle) / sizeof(wtitle[0]));
	utf8_to_utf16(initial ? initial : "", winit, sizeof(winit) / sizeof(winit[0]));
	memset(wbuf, 0, sizeof(wbuf));
	SceImeDialogParam p;
	sceImeDialogParamInit(&p);
	p.type = numeric ? SCE_IME_TYPE_NUMBER : SCE_IME_TYPE_BASIC_LATIN;
	p.option = numeric ? 0 : SCE_IME_OPTION_NO_AUTO_CAPITALIZATION | SCE_IME_OPTION_NO_ASSISTANCE;
	p.dialogMode = SCE_IME_DIALOG_DIALOG_MODE_WITH_CANCEL;
	p.textBoxMode = SCE_IME_DIALOG_TEXTBOX_MODE_WITH_CLEAR;
	p.title = wtitle;
	p.maxTextLength = maxlen;
	p.initialText = winit;
	p.inputTextBuffer = wbuf;
	int r = sceImeDialogInit(&p);
	if (r < 0) {
		DW_LOGW("ui: tastiera di sistema non disponibile: 0x%08x", (unsigned)r);
		toast(TOAST_WARN, TXT(TX_TASTIERA_NON_DISPONIBILE));
		return false;
	}
	uig_set_dialog(true);
	bool ok = false, aborted = false;
#if DW_STRUMENTI
	bool injected = false; /* la risposta è arrivata dal PC ("ime TESTO") */
	char inj[64] = "";
#else
	const bool injected = false;
#endif
	while (!g_quit) {
		/* standby (o risveglio) con la tastiera aperta: chiusa come Annulla, anche se intanto è
		 * arrivata una risposta dal PC ("ime TESTO"); V.lock qui può venire solo da uno standby */
		if (!aborted && (standby_since(suspend0, resume0) || V.lock)) {
			if (!injected)
				sceImeDialogAbort();
			aborted = true;
#if DW_STRUMENTI
			injected = false;
#endif
			DW_LOGI("ui: tastiera chiusa come Annulla (standby)");
		}
#if DW_STRUMENTI
		char cmd[128];
		if (comando_pc(cmd, sizeof(cmd))) {
			if (strncmp(cmd, "ime ", 4) == 0 && !aborted) { /* già annullata: la risposta non vale */
				dw_strlcpy(inj, cmd + 4, sizeof(inj));
				injected = true;
				sceImeDialogAbort();
			} else if (strcmp(cmd, "back") == 0) {
				sceImeDialogAbort();
			} else if (strncmp(cmd, "shot ", 5) == 0) {
				uig_capture(cmd + 5);
			}
			log_done(cmd);
		}
#endif
		if (!aborted && !injected && power_hold_pending()) {
			aborted = true;
			sceImeDialogAbort(); /* tasto di accensione tenuto: si chiude (annullata), poi "Spegnere la Vita?" */
		}
		frame(overlay_vuoto, NULL);
		SceCommonDialogStatus st = sceImeDialogGetStatus();
		if (st == SCE_COMMON_DIALOG_STATUS_FINISHED) {
			SceImeDialogResult res;
			memset(&res, 0, sizeof(res));
			sceImeDialogGetResult(&res);
#if DW_STRUMENTI
			if (injected) {
				dw_strlcpy(out, inj, cap);
				ok = true;
			} else
#endif
			if (!aborted && res.button == SCE_IME_DIALOG_BUTTON_ENTER) {
				size_t n = 0;
				for (size_t i = 0; wbuf[i] && n + 1 < cap; i++)
					if (wbuf[i] < 128)
						out[n++] = (char)wbuf[i];
				out[n] = '\0';
				ok = true;
			}
			break;
		}
		if (st != SCE_COMMON_DIALOG_STATUS_RUNNING)
			break;
	}
	sceImeDialogTerm();
	uig_set_dialog(false);
	memset(wbuf, 0, sizeof(wbuf)); /* può contenere un codice o un PIN */
#if DW_STRUMENTI
	memset(inj, 0, sizeof(inj));
#endif
	return ok;
}

/* Il ciclo di tutte le finestre modali con i pulsanti: choose(), qr_window() e finestra_testo() dicono solo cosa si
 * disegna e dove stanno i pulsanti. */
typedef struct {
	const char *nome;          /* per il registro; mai il titolo: può contenere il nome di una PS5 */
	void (*disegna)(void *arg);
	void *arg;
	int (*zona)(int x, int y); /* pulsante sotto il punto: 1 = X, 2 = O, 3 = triangolo, 0 = nessuno; NULL = niente da toccare */
	int *premuto;              /* pulsante sotto il dito: lo legge il disegno */
	bool triangolo;            /* c'è il terzo pulsante */
	unsigned attesa_ms;        /* X resta spento per tanto da quando la finestra è aperta (0 = mai) */
	int *attesa_s;             /* quanti secondi mancano, per il disegno; serve con attesa_ms */
} finestra_t;

/* 1 con X (o il tocco sul suo pulsante), 2 con O, 3 con il triangolo. Dal PC (prove): "ok", "back", "tri". */
static int finestra_ciclo(const finestra_t *f)
{
	unsigned prev = ~0u; /* il tasto appena premuto non conta */
	touch_t t;
	touch_ignore(&t);
	*f->premuto = 0;
	/* per i primi 350 ms niente risposte: un doppio tocco (o un doppio X) sulla
	 * voce che apre la finestra non deve confermare senza che la si sia letta */
	uint64_t open_ms = dw_time_ms();
	unsigned resume0 = g_resume_n, suspend0 = g_suspend_n;
	while (!g_quit) {
		/* standby (o risveglio) con la finestra aperta (al ritorno vale la schermata di blocco,
		 * non un X che spegne), tasto di accensione tenuto, o finestra aperta dietro la
		 * schermata di blocco (un'attesa finita mentre la PSVITA era bloccata: frame() non la
		 * mostra e gli X dello sblocco non devono rispondere alla cieca): come Annulla. Solo
		 * "Spegnere la PSVITA?" si apre anche sopra il blocco. */
		bool standby = standby_since(suspend0, resume0);
		if (standby || power_hold_pending() || (!g_in_power_dialog && V.lock)) {
			if (standby || V.lock)
				DW_LOGI("ui: %s chiusa come Annulla (%s)", f->nome, standby ? "standby" : "schermata di blocco");
			*f->premuto = 0;
			return 2;
		}
		uint64_t aperta_ms = dw_time_ms() - open_ms;
		bool young = aperta_ms < 350;
		bool x_spento = aperta_ms < f->attesa_ms;
		if (f->attesa_s)
			*f->attesa_s = x_spento ? (int)((f->attesa_ms - aperta_ms + 999) / 1000) : 0;
		SceCtrlData pad;
		unsigned b = sceCtrlPeekBufferPositive(0, &pad, 1) >= 0 ? pad.buttons : 0;
		unsigned pressed = young ? 0 : b & ~prev;
		prev = b;
		/* pulsante acceso sotto il dito; vale se il dito si solleva sopra di lui */
		int ev = touch_update(&t);
		if (ev == TG_PRESS && (young || tocco_ripetuto(&t) || (x_spento && f->zona && f->zona(t.x, t.y) == 1))) {
			t.ignore = true; /* tutto il gesto */
			ev = TG_NONE;
		}
		*f->premuto = t.down && !t.ignore && f->zona ? f->zona(t.x, t.y) : 0;
		if (ev == TG_TAP || ev == TG_END) {
			int bt = f->zona ? f->zona(t.x, t.y) : 0;
			if (bt != 0 && bt == f->zona(t.x0, t.y0))
				pressed |= bt == 1 ? SCE_CTRL_CROSS : bt == 3 ? SCE_CTRL_TRIANGLE : SCE_CTRL_CIRCLE;
		}
#if DW_STRUMENTI
		char cmd[128];
		if (comando_pc(cmd, sizeof(cmd))) {
			if (strcmp(cmd, "ok") == 0)
				pressed |= SCE_CTRL_CROSS;
			else if (strcmp(cmd, "back") == 0)
				pressed |= SCE_CTRL_CIRCLE;
			else if (strcmp(cmd, "tri") == 0)
				pressed |= SCE_CTRL_TRIANGLE;
			else if (strncmp(cmd, "shot ", 5) == 0)
				uig_capture(cmd + 5);
			log_done(cmd);
		}
#endif
		if ((pressed & SCE_CTRL_CROSS) && !x_spento) {
			*f->premuto = 0;
			uisnd_play(UISND_SELECT);
			return 1;
		}
		if ((pressed & SCE_CTRL_TRIANGLE) && f->triangolo) {
			*f->premuto = 0;
			uisnd_play(UISND_SELECT);
			return 3;
		}
		if (pressed & SCE_CTRL_CIRCLE) {
			*f->premuto = 0;
			uisnd_play(UISND_BACK);
			return 2;
		}
		frame(f->disegna, f->arg);
	}
	return 2;
}

/* Finestra modale: 1 con X (o il tocco sul pulsante di sinistra), 2 con O, 3 con
 * il triangolo se c'è il terzo pulsante (d->alt). */
static int choose(const dialog4_t *d)
{
	/* le zone della stessa forma che disegna overlay_dialog4: con la casella i pulsanti stanno più in basso (due, X e O) */
	int (*hit)(int, int) = d->check ? dialog_casella_at : d->single ? dialog_button_at1 : d->alt ? dialog_button_at3 : dialog_button_at;
	const finestra_t f = {"finestra", overlay_dialog4, (void *)d, d->yes ? hit : NULL, &g_dlg_pressed, d->alt != NULL, 0, NULL};
	return finestra_ciclo(&f);
}

static bool confirm(const dialog4_t *d)
{
	return choose(d) == 1;
}

/* Tasto di accensione tenuto, fuori dal gioco: la finestra di Dreamware al posto
 * del menu di Sony (bloccato) */
static void power_dialog(void)
{
	DW_LOGI("ui: tasto di accensione tenuto: Spegnere la Vita?");
	dialog4_t d = {TXT(TX_SPEGNERE_LA_PSVITA), TXT(TX_PER_METTERLA_A_RIPOSO_BASTA_UNA), NULL, NULL,
	               TXT(TX_SPEGNI), TXT(TX_ANNULLA), NULL, false, TXT(TX_RIAVVIA), false};
	g_in_power_dialog = true;
	int c = choose(&d);
	g_in_power_dialog = false;
	g_power_hold = false; /* un altro tasto tenuto con la finestra aperta non la riapre */
	if (c == 1)
		do_poweroff();
	else if (c == 3)
		do_reboot();
}

/* Luminosità e Soglia del microfono dall'XMB: la barra a 10 segmenti del menu in gioco,
 * in una finestra. Frecce sinistra/destra (con ripetizione) o il dito sui segmenti (anche
 * trascinando); X, O o un tocco fuori dalla finestra la chiudono. Stesso codice del menu
 * in gioco (brightness_set, mic_thr_set). */
#define BR_SEG DW_BARRA_SEG
#define BR_GAP DW_BARRA_SPAZIO
#define BR_W DW_BARRA_W
#define BR_X ((UIG_W - BR_W) / 2)
#define BR_Y (dw_fin_rett(DW_FIN_BARRA).y + DW_BARRA_Y)
#define BR_H DW_BARRA_H
#define BR_LEVELS 10

typedef struct {
	const char *title;
	int icon;
	int level;            /* 1..BR_LEVELS */
	int std_level;        /* livello di serie, detto accanto al numero (0 = niente) */
	const char *note;     /* riga sotto la barra (NULL = nessuna) */
	const char *note_short; /* al posto di note se questa non sta nella finestra */
	void (*set)(int level); /* applica il livello nuovo (già nell'intervallo) */
	bool premuto;           /* il dito sul pulsante Fatto */
} bar_dlg_t;

static void overlay_bar_dialog(void *arg)
{
	const bar_dlg_t *d = (const bar_dlg_t *)arg;
	fnt_face *fb = uig_font(UIG_F_BIG), *fs = uig_font(UIG_F_SUB);
	const dw_rett r = dw_fin_rett(DW_FIN_BARRA);
	const dw_fin_mis *m = &DW_FIN[DW_FIN_BARRA];
	const int x = r.x, y = r.y, w = r.w;
	draw_window(r.x, r.y, r.w, r.h);
	int tw = uig_text_width(fb, d->title);
	uig_icon(d->icon, (float)(x + (w - tw) / 2 - 30), (float)(y + m->titolo - 12), 40, WHITE, 255);
	uig_text(fb, x + (w - tw) / 2 + 4, y + m->titolo, d->title, WHITE, 255);
	char lv[40];
	dwt_componi(lv, sizeof(lv), TXT(TX_LIVELLO_SU),
	            (dwt_valori){.s = {d->std_level > 0 && d->level == d->std_level ? TXT(TX_DI_SERIE) : ""}, .n = {d->level, BR_LEVELS}});
	uig_text(fs, x + (w - uig_text_width(fs, lv)) / 2, y + m->riga1, lv, SUBTLE, 235);
	for (int l = 1; l <= BR_LEVELS; l++)
		uig_tondo(BR_X + (l - 1) * (BR_SEG + BR_GAP), BR_Y, BR_SEG, BR_H, DW_R_SEG, l <= d->level ? WHITE : SUBTLE,
		         l <= d->level ? 255 : 60);
	if (d->note) {
		const char *n = d->note_short && uig_text_width(fs, d->note) > w - 48 ? d->note_short : d->note;
		uig_text(fs, x + (w - uig_text_width(fs, n)) / 2, y + DW_BARRA_SOTTO, n, SUBTLE, 235);
	}
	/* il pulsante per chiudere col dito: prima c'erano solo X, O e il tocco fuori */
	const char *const t[3] = {TXT(TX_FATTO)};
	dlg_pulsanti(DW_FIN_BARRA, 1, t, d->premuto ? 1 : 0, 255);
}

static void bar_dialog(bar_dlg_t *d)
{
	unsigned prev = ~0u, prev_dirs = SCE_CTRL_LEFT | SCE_CTRL_RIGHT;
	uint64_t next_repeat = UINT64_MAX, open_ms = dw_time_ms();
	unsigned resume0 = g_resume_n, suspend0 = g_suspend_n;
	touch_t t;
	touch_ignore(&t);
	while (!g_quit) {
		/* standby (o risveglio) con la finestra aperta: si chiude come con O (il livello è già
		 * applicato), senza suono; al ritorno la schermata di blocco. Si apre solo dall'XMB
		 * sbloccato: V.lock qui può venire solo da uno standby */
		if (standby_since(suspend0, resume0) || V.lock) {
			DW_LOGI("ui: finestra della barra chiusa (standby)");
			return;
		}
		bool young = dw_time_ms() - open_ms < 350; /* come in confirm(): niente doppie pressioni */
		SceCtrlData pad;
		unsigned b = sceCtrlPeekBufferPositive(0, &pad, 1) >= 0 ? pad.buttons : 0;
		unsigned pressed = young ? 0 : b & ~prev;
		prev = b;
		unsigned dirs = b & (SCE_CTRL_LEFT | SCE_CTRL_RIGHT), step = dirs & ~prev_dirs;
		uint64_t now = dw_time_ms();
		if (step)
			next_repeat = now + 320;
		else if (dirs && now >= next_repeat) {
			step = dirs;
			next_repeat = now + 110;
		}
		prev_dirs = dirs;
		int nl = d->level + ((step & SCE_CTRL_RIGHT) ? 1 : 0) - ((step & SCE_CTRL_LEFT) ? 1 : 0);
		int ev = touch_update(&t);
		if (ev == TG_PRESS && (young || tocco_ripetuto(&t))) {
			t.ignore = true;
			ev = TG_NONE;
		}
		if ((ev == TG_PRESS || ev == TG_DRAG) && dw_dentro(dw_fin_barra_zona(), t.x0, t.y0))
			nl = dw_fin_barra_livello(t.x);
		const dw_rett fatto = dw_fin_pulsante_zona(DW_FIN_BARRA, 1, 0);
		d->premuto = t.down && !t.ignore && dw_dentro(fatto, t.x0, t.y0) && dw_dentro(fatto, t.x, t.y);
		if ((ev == TG_TAP || ev == TG_END) && dw_dentro(fatto, t.x0, t.y0) && dw_dentro(fatto, t.x, t.y))
			pressed |= SCE_CTRL_CROSS;
		if (ev == TG_TAP && !dw_dentro(dw_fin_rett(DW_FIN_BARRA), t.x0, t.y0))
			pressed |= SCE_CTRL_CIRCLE; /* tocco fuori dalla finestra: chiude */
		if (nl != d->level && nl >= 1 && nl <= BR_LEVELS) {
			d->set(nl);
			d->level = nl;
			uisnd_play(UISND_TICK);
		}
#if DW_STRUMENTI
		char cmd[128];
		if (comando_pc(cmd, sizeof(cmd))) {
			if (strcmp(cmd, "ok") == 0 || strcmp(cmd, "back") == 0)
				pressed |= SCE_CTRL_CIRCLE;
			else if (strncmp(cmd, "shot ", 5) == 0)
				uig_capture(cmd + 5);
			log_done(cmd);
		}
#endif
		if (power_hold_pending())
			pressed |= SCE_CTRL_CIRCLE; /* tasto di accensione tenuto: si chiude, poi "Spegnere la Vita?" */
		if (pressed & (SCE_CTRL_CROSS | SCE_CTRL_CIRCLE)) {
			uisnd_play(UISND_BACK);
			return;
		}
		frame(overlay_bar_dialog, d);
	}
}

static void brightness_dialog(void)
{
	brightness_read();
	bar_dlg_t d = {TXT(TX_LUMINOSITA), UIG_IT_BRIGHT, M.level, 0, NULL, NULL, brightness_set, false};
	bar_dialog(&d);
}

/* Soglia del microfono dall'XMB (fuori dal gioco: nessun thread del microfono), salvata
 * alla chiusura se è cambiata */
static void mic_threshold_dialog(void)
{
	int before = S.mic_thr;
	bar_dlg_t d = {TXT(TX_SOGLIA_DEL_MICROFONO),
	               S.mic ? UIG_IT_MIC : UIG_IT_MIC_OFF, /* come la voce dell'XMB */
	               S.mic_thr,
	               DW_VOICE_THR_DEFAULT,
	               TXT(TX_PIU_ALTA_SERVE_UNA_VOCE_PIU),
	               TXT(TX_PIU_ALTA_SERVE_UNA_VOCE_PIU_2),
	               mic_thr_set,
	               false};
	bar_dialog(&d);
	if (S.mic_thr != before)
		settings_save();
}

/* ------------------------------------------------------------ zone dietro */

/* Editor delle zone del pannello posteriore: il disegno del pannello visto dal
 * davanti (come le pensano le mani: sinistra = mano sinistra) con le due zone.
 * Un tocco breve dietro (o sul disegno) sposta lì la zona di quel lato; con il dito
 * dentro una zona questa si accende (si prova se ci si arriva comodi). X salva,
 * triangolo ripristina le predefinite (poi X per salvare), O annulla. */
#define ZE_X DW_ZONE_PAN_X
#define ZE_Y (dw_fin_rett(DW_FIN_ZONE).y + DW_ZONE_PAN_Y)
#define ZE_W DW_ZONE_PAN_W
#define ZE_H DW_ZONE_PAN_H /* il pannello attivo è circa 2,46 volte più largo che alto */
#define ZE_TAP_MS 450
#define ZE_MOVE 60 /* millesimi: oltre, il dito si è spostato e non è un tocco */

typedef struct {
	int z[2][4];
	bool lit[2];
	int ndots, dot[SCE_TOUCH_MAX_REPORT][2]; /* dita dietro adesso, in millesimi */
	int premuto; /* pulsante sotto il dito: 1 = Salva, 3 = Ripristina, 2 = Annulla */
} zone_ed_t;

static void zone_move(int z[4], int cx, int cy)
{
	int w = z[2] - z[0], h = z[3] - z[1];
	int x0 = cx - w / 2, y0 = cy - h / 2;
	x0 = x0 < 0 ? 0 : x0 > 1000 - w ? 1000 - w : x0;
	y0 = y0 < 0 ? 0 : y0 > 1000 - h ? 1000 - h : y0;
	z[0] = x0;
	z[1] = y0;
	z[2] = x0 + w;
	z[3] = y0 + h;
}

static void overlay_zones(void *arg)
{
	const zone_ed_t *e = (const zone_ed_t *)arg;
	fnt_face *fb = uig_font(UIG_F_BIG), *fs = uig_font(UIG_F_SUB);
	const dw_rett r = dw_fin_rett(DW_FIN_ZONE);
	const dw_fin_mis *m = &DW_FIN[DW_FIN_ZONE];
	const int x = r.x, y = r.y, w = r.w;
	draw_window(r.x, r.y, r.w, r.h);
	const char *title = TXT(TX_TOUCH_POSTERIORE_2);
	int tw = uig_text_width(fb, title);
	uig_icon(UIG_IT_REAR, (float)(x + (w - tw) / 2 - 30), (float)(y + m->titolo - 12), 40, WHITE, 255);
	uig_text(fb, x + (w - tw) / 2 + 4, y + m->titolo, title, WHITE, 255);
	const char *l1 = TXT(TX_TIENILA_COME_QUANDO_GIOCHI_UN);
	const char *l2 = TXT(TX_CON_IL_DITO_DENTRO_UNA_ZONA_LA);
	uig_text(fs, x + (w - uig_text_width(fs, l1)) / 2, y + m->riga1, l1, SUBTLE, 235);
	uig_text(fs, x + (w - uig_text_width(fs, l2)) / 2, y + m->riga2, l2, SUBTLE, 235);
	/* il pannello visto dal davanti, con i bordi della Vita */
	uig_tondo(ZE_X, ZE_Y, ZE_W, ZE_H, DW_R_PULS, g_th->button, 255);
	fnt_face *fl = uig_font(UIG_F_LABEL);
	for (int i = 0; i < 2; i++) {
		int zx = ZE_X + e->z[i][0] * ZE_W / 1000, zy = ZE_Y + e->z[i][1] * ZE_H / 1000;
		int zw = (e->z[i][2] - e->z[i][0]) * ZE_W / 1000, zh = (e->z[i][3] - e->z[i][1]) * ZE_H / 1000;
		uig_tondo(zx, zy, zw, zh, DW_R_PULS, cat_accent(1), e->lit[i] ? 255 : 110);
		const char *lab = i == 0 ? (S.swap_lr ? "L2" : "L1") : (S.swap_lr ? "R2" : "R1");
		uig_text(fl, zx + (zw - uig_text_width(fl, lab)) / 2, zy + zh / 2 + 9, lab, g_th->button_text, 255);
	}
	for (int i = 0; i < e->ndots; i++)
		uig_icon(UIG_ICON_DISC, (float)(ZE_X + e->dot[i][0] * ZE_W / 1000), (float)(ZE_Y + e->dot[i][1] * ZE_H / 1000),
		         30, WHITE, 230);
	const char *st = memcmp(e->z, k_zone_default, sizeof(k_zone_default)) == 0 ? TXT(TX_ZONE_PREDEFINITE) : TXT(TX_ZONE_SPOSTATE);
	uig_text(fs, ZE_X, y + DW_ZONE_STATO, st, SUBTLE, 200);
	/* pulsanti veri al posto della riga dei tasti: col dito prima non si salvava */
	const char *const t[3] = {TXT(TX_SALVA), TXT(TX_RIPRISTINA), TXT(TX_ANNULLA)};
	dlg_pulsanti(DW_FIN_ZONE, 3, t, e->premuto, 255);
}

static void zone_editor(void)
{
	zone_ed_t e;
	memset(&e, 0, sizeof(e));
	memcpy(e.z, S.zone, sizeof(e.z));
	SceTouchPanelInfo pi;
	memset(&pi, 0, sizeof(pi));
	if (sceTouchGetPanelInfo(SCE_TOUCH_PORT_BACK, &pi) < 0 || pi.maxAaX <= pi.minAaX || pi.maxAaY <= pi.minAaY) {
		pi.minAaX = 0;
		pi.maxAaX = 1919;
		pi.minAaY = 108;
		pi.maxAaY = 889;
	}
	sceTouchSetSamplingState(SCE_TOUCH_PORT_BACK, SCE_TOUCH_SAMPLING_STATE_START);
	struct {
		uint8_t id;
		bool moved;
		uint64_t t0;
		int x0, y0;
	} f[SCE_TOUCH_MAX_REPORT];
	unsigned nf = 0;
	unsigned prev = ~0u;
	uint64_t open_ms = dw_time_ms();
	unsigned resume0 = g_resume_n, suspend0 = g_suspend_n;
	touch_t t;
	touch_ignore(&t);
	DW_LOGI("ui: touch posteriore: editor delle zone aperto");
	for (;;) {
		if (g_quit)
			break;
		/* standby (o risveglio) con l'editor aperto: come O, senza salvare né suono (V.lock come
		 * in bar_dialog) */
		if (standby_since(suspend0, resume0) || V.lock) {
			DW_LOGI("ui: touch posteriore: editor delle zone chiuso senza salvare (standby)");
			break;
		}
		bool young = dw_time_ms() - open_ms < 350;
		SceCtrlData pad;
		unsigned b = sceCtrlPeekBufferPositive(0, &pad, 1) >= 0 ? pad.buttons : 0;
		unsigned pressed = young ? 0 : b & ~prev;
		prev = b;
		int tap[2] = {-1, -1}; /* tocco breve: dove, in millesimi */
		/* dita dietro: posizione, zona accesa, tocchi brevi al sollevarsi */
		SceTouchData td;
		memset(&td, 0, sizeof(td));
		bool got = sceTouchPeek(SCE_TOUCH_PORT_BACK, &td, 1) > 0;
		__typeof__(f) nfv;
		unsigned nn = 0;
		e.ndots = 0;
		e.lit[0] = e.lit[1] = false;
		for (unsigned i = 0; got && i < td.reportNum && i < SCE_TOUCH_MAX_REPORT; i++) {
			const SceTouchReport *r = &td.report[i];
			int px = (r->x - pi.minAaX) * 1000 / (pi.maxAaX - pi.minAaX);
			int py = (r->y - pi.minAaY) * 1000 / (pi.maxAaY - pi.minAaY);
			px = px < 0 ? 0 : px > 1000 ? 1000 : px;
			py = py < 0 ? 0 : py > 1000 ? 1000 : py;
			e.dot[e.ndots][0] = px;
			e.dot[e.ndots][1] = py;
			e.ndots++;
			for (int k = 0; k < 2; k++)
				if (px >= e.z[k][0] && px < e.z[k][2] && py >= e.z[k][1] && py < e.z[k][3])
					e.lit[k] = true;
			int j = -1;
			for (unsigned q = 0; q < nf && j < 0; q++)
				if (f[q].id == r->id)
					j = (int)q;
			nfv[nn].id = r->id;
			if (j < 0) {
				nfv[nn].t0 = dw_time_ms();
				nfv[nn].x0 = px;
				nfv[nn].y0 = py;
				nfv[nn].moved = young; /* appoggiato all'apertura: non è un tocco */
			} else {
				nfv[nn] = f[j];
				if (abs(px - f[j].x0) > ZE_MOVE || abs(py - f[j].y0) > ZE_MOVE)
					nfv[nn].moved = true;
			}
			nn++;
		}
		for (unsigned q = 0; q < nf; q++) { /* dita sollevate */
			bool still = false;
			for (unsigned k = 0; k < nn && !still; k++)
				still = nfv[k].id == f[q].id;
			if (!still && !f[q].moved && dw_time_ms() - f[q].t0 < ZE_TAP_MS) {
				tap[0] = f[q].x0;
				tap[1] = f[q].y0;
			}
		}
		memcpy(f, nfv, nn * sizeof(nfv[0]));
		nf = nn;
		/* sullo schermo: un tocco sul disegno */
		int ev = touch_update(&t);
		if (ev == TG_PRESS && (young || tocco_ripetuto(&t))) {
			t.ignore = true;
			ev = TG_NONE;
		}
		if (ev == TG_TAP && in_rect(t.x0, t.y0, ZE_X, ZE_Y, ZE_W, ZE_H)) {
			tap[0] = (t.x0 - ZE_X) * 1000 / ZE_W;
			tap[1] = (t.y0 - ZE_Y) * 1000 / ZE_H;
		}
		/* pulsanti: valgono se il dito si solleva sullo stesso su cui si è appoggiato */
		const int sotto = dlg_pulsante_a(DW_FIN_ZONE, 3, t.x, t.y);
		e.premuto = t.down && !t.ignore && sotto == dlg_pulsante_a(DW_FIN_ZONE, 3, t.x0, t.y0) ? sotto : 0;
		if ((ev == TG_TAP || ev == TG_END) && sotto && sotto == dlg_pulsante_a(DW_FIN_ZONE, 3, t.x0, t.y0))
			pressed |= sotto == 1 ? SCE_CTRL_CROSS : sotto == 3 ? SCE_CTRL_TRIANGLE : SCE_CTRL_CIRCLE;
#if DW_STRUMENTI
		char cmd[128];
		if (comando_pc(cmd, sizeof(cmd))) {
			int ax, ay;
			if (strcmp(cmd, "ok") == 0)
				pressed |= SCE_CTRL_CROSS;
			else if (strcmp(cmd, "back") == 0)
				pressed |= SCE_CTRL_CIRCLE;
			else if (strcmp(cmd, "tri") == 0)
				pressed |= SCE_CTRL_TRIANGLE;
			else if (sscanf(cmd, "zonetap %d %d", &ax, &ay) == 2) { /* prova: tocco breve dietro in millesimi */
				tap[0] = ax;
				tap[1] = ay;
			} else if (strncmp(cmd, "shot ", 5) == 0)
				uig_capture(cmd + 5);
			log_done(cmd);
		}
#endif
		if (tap[0] >= 0) {
			int side = tap[0] < 500 ? 0 : 1;
			zone_move(e.z[side], tap[0], tap[1]);
			uisnd_play(UISND_TICK);
		}
		if (power_hold_pending())
			pressed |= SCE_CTRL_CIRCLE; /* tasto di accensione tenuto: si chiude, poi "Spegnere la Vita?" */
		if (pressed & SCE_CTRL_TRIANGLE) {
			memcpy(e.z, k_zone_default, sizeof(e.z));
			uisnd_play(UISND_SELECT);
		}
		if (pressed & SCE_CTRL_CROSS) {
			memcpy(S.zone, e.z, sizeof(S.zone));
			settings_save();
			uisnd_play(UISND_SELECT);
			DW_LOGI("ui: touch posteriore, zone salvate: sinistra %d,%d-%d,%d, destra %d,%d-%d,%d (millesimi)%s", S.zone[0][0],
			        S.zone[0][1], S.zone[0][2], S.zone[0][3], S.zone[1][0], S.zone[1][1], S.zone[1][2], S.zone[1][3],
			        zones_default() ? ", predefinite" : "");
			toast(TOAST_OK, zones_default() ? TXT(TX_TOUCH_POSTERIORE_ZONE) : TXT(TX_TOUCH_POSTERIORE_ZONE_SALVATE));
			break;
		}
		if (pressed & SCE_CTRL_CIRCLE) {
			uisnd_play(UISND_BACK);
			break;
		}
		frame(overlay_zones, &e);
	}
	sceTouchSetSamplingState(SCE_TOUCH_PORT_BACK, SCE_TOUCH_SAMPLING_STATE_STOP);
}

/* Chiede l'ID account e lo salva; true se c'è un ID valido. */
static bool ask_account(void)
{
	char in[64], b64[24];
	/* campo vuoto: quello salvato non si mostra (la PSVITA può fotografare lo schermo dopo un blocco) */
	if (!ime_text(TXT(TX_ID_ACCOUNT_PSN_12_CARATTERI_O), false, 24, NULL, in, sizeof(in)))
		return false;
	const bool valido = account_normalize(in, b64, sizeof(b64));
	dw_psn_wipe(in, sizeof(in));
	if (!valido) {
		toast(TOAST_WARN, TXT(TX_ID_ACCOUNT_NON_VALIDO_12));
		return false;
	}
	const bool salvato = account_save(b64);
	dw_psn_wipe(b64, sizeof(b64));
	if (!salvato) {
		toast(TOAST_WARN, TXT(TX_ID_ACCOUNT_SALVATAGGIO_NON));
		return false;
	}
	g_account_set = true;
	toast(TOAST_OK, TXT(TX_ID_ACCOUNT_PSN_SALVATO)); /* il valore non va mai nel log */
	return true;
}

/* "Registra di nuovo" rimandato dalla schermata di blocco: PS5 da cui riprendere le domande dopo lo
 * sblocco (ciclo dell'XMB), -1 = niente */
static int g_rereg_next = -1;

/* L'ID account è cambiato (scritto a mano o ricavato dall'accesso): le PS5 già registrate
 * aprono ancora l'utente di prima, si offre di registrarle di nuovo, dalla PS5 from. Con la
 * schermata di blocco su (un accesso finito dietro il blocco) o una finestra chiusa dallo standby
 * le domande non si perdono: riprendono da quella PS5 dopo lo sblocco. */
static void offer_reregister_all(int from)
{
	g_rereg_next = -1;
	for (int i = from; i < MAX_CONSOLES; i++) {
		char name[64] = "";
		cons_lock();
		bool reg = i < C.n && C.c[i].registered;
		if (reg)
			dw_strlcpy(name, C.c[i].name, sizeof(name));
		cons_unlock();
		if (!reg)
			continue;
		if (!lock_up()) {
			char l1[112];
			dwt_componi(l1, sizeof(l1), TXT(TX_APRE_ANCORA_L_UTENTE_PSN_DI), (dwt_valori){.s = {name}});
			dialog4_t d = {TXT(TX_ID_ACCOUNT_CAMBIATO), l1, TXT(TX_REGISTRALA_DI_NUOVO_PER_USARE), NULL,
			               TXT(TX_REGISTRA_DI_NUOVO), TXT(TX_NON_ORA), NULL, false, NULL, false};
			if (confirm(&d)) {
				register_console(i, true);
				continue;
			}
			if (!lock_up())
				continue; /* "Non ora" */
		}
		g_rereg_next = i;
		DW_LOGI("ui: \"Registra di nuovo\" rimandato a dopo lo sblocco (schermata di blocco)");
		return;
	}
}

/* ID account salvato, in forma confrontabile (false se non c'è) */
static bool account_bytes(uint8_t out[DW_PSN_ACCOUNT_ID_SIZE])
{
	char b64[48] = "";
	bool ok = account_load(b64, sizeof(b64)) && dw_account_id_parse(b64, out) == DW_OK;
	dw_psn_wipe(b64, sizeof(b64));
	return ok;
}

/* Ripiego: l'ID account scritto a mano (serve solo alla registrazione in casa con il PIN) */
static void account_manual(void)
{
	uint8_t a0[DW_PSN_ACCOUNT_ID_SIZE], a1[DW_PSN_ACCOUNT_ID_SIZE];
	bool had = account_bytes(a0);
	bool changed = ask_account() && had && account_bytes(a1) && memcmp(a0, a1, sizeof(a0)) != 0;
	memset(a0, 0, sizeof(a0));
	memset(a1, 0, sizeof(a1));
	if (changed)
		offer_reregister_all(0);
}

/* ------------------------------------------------------------ accesso PSN con il QR */

/* Finestra del QR: il codice a sinistra, nero su bianco con il margine di 4 moduli; a
 * destra le istruzioni e i pulsanti. Il simbolo sta nella texture di uig_qr_set. */
#define QRW_X ((UIG_W - DW_FIN[DW_FIN_QR].w) / 2)
#define QRW_Y ((UIG_H - DW_FIN[DW_FIN_QR].h) / 2)
#define QRW_W (DW_FIN[DW_FIN_QR].w)
#define QRW_H (DW_FIN[DW_FIN_QR].h)
#define QR_AREA DW_QR_LATO /* lato massimo del quadrato bianco (margine compreso) */
#define QRW_COL_X (QRW_X + DW_QR_COL_X) /* colonna di destra */
#define QRW_COL_W DW_QR_COL_W

typedef struct {
	int size, px; /* moduli per lato, pixel per modulo */
	int pressed;  /* pulsante sotto il dito: 1 = scrivi il codice, 2 = annulla */
	const char *note; /* riga in più (esito del tentativo prima), NULL = nessuna */
} qr_view_t;

/* testo a capo sulle parole dentro w pixel; ritorna la riga di base dopo l'ultima (a = 0: si misura soltanto) */
static int draw_wrapped(int fid, int x, int y, int w, int step, const char *text, uint32_t color, unsigned a)
{
	fnt_face *f = uig_font(fid);
	char line[192], test[192];
	line[0] = '\0';
	const char *p = text;
	while (*p) {
		/* parola successiva (fino allo spazio) */
		const char *e = strchr(p, ' ');
		size_t wl = e ? (size_t)(e - p) : strlen(p);
		snprintf(test, sizeof(test), "%s%s%.*s", line, line[0] ? " " : "", (int)wl, p);
		if (line[0] && uig_text_width(f, test) > w) { /* non sta: a capo prima della parola */
			if (a)
				uig_text(f, x, y, line, color, a);
			y += step;
			snprintf(line, sizeof(line), "%.*s", (int)wl, p);
		} else {
			memcpy(line, test, sizeof(line));
		}
		p += wl;
		while (*p == ' ')
			p++;
	}
	if (line[0]) {
		if (a)
			uig_text(f, x, y, line, color, a);
		y += step;
	}
	return y;
}

static void overlay_qr(void *arg)
{
	const qr_view_t *v = (const qr_view_t *)arg;
	/* password e codice a due fattori si scrivono sul telefono: intanto niente standby automatico, come in partita */
	static uint64_t sveglia;
	if (dw_time_ms() >= sveglia) {
		sceKernelPowerTick(SCE_KERNEL_POWER_TICK_DISABLE_AUTO_SUSPEND);
		sveglia = dw_time_ms() + 1000;
	}
	draw_window(QRW_X, QRW_Y, QRW_W, QRW_H);
	int side = (v->size + 2 * DW_QR_QUIET) * v->px;
	int qx = QRW_X + 14 + (QR_AREA - side) / 2, qy = QRW_Y + (QRW_H - side) / 2;
	/* bianco pieno, margine compreso; gli angoli tondi stanno nel margine, mai sul codice */
	uig_tondo(qx, qy, side, side, DW_R_FIN * 3 / 5 < 2 * v->px ? DW_R_FIN * 3 / 5 : 2 * v->px, GFX_RGB(255, 255, 255), 255);
	uig_qr_draw(qx + DW_QR_QUIET * v->px, qy + DW_QR_QUIET * v->px, v->px);
	fnt_face *fb = uig_font(UIG_F_BIG);
	int x = QRW_COL_X, y = QRW_Y + DW_FIN[DW_FIN_QR].titolo;
	uig_text(fb, x, y, TXT(TX_ACCOUNT_PSN), WHITE, 255);
	draw_chips(x, y + 16, 0); /* categoria Console */
	y = QRW_Y + DW_QR_TESTO;
	y = draw_wrapped(UIG_F_SUB, x, y, QRW_COL_W, DW_QR_PASSO,
	                 TXT(TX_INQUADRA_CON_IL_TELEFONO_ACCEDI), WHITE,
	                 245);
	y += DW_QR_STACCO;
	y = draw_wrapped(UIG_F_SMALL, x, y, QRW_COL_W, DW_QR_PASSO2,
	                 TXT(TX_IL_CODICE_E_NELLA_BARRA_DELL), SUBTLE, 235);
	if (v->note) {
		y += DW_QR_STACCO;
		draw_wrapped(UIG_F_SMALL, x, y, QRW_COL_W, DW_QR_PASSO2, v->note, g_th->warn_text, 255);
	}
	const char *const t[3] = {TXT(TX_SCRIVI_IL_CODICE), TXT(TX_ANNULLA)};
	dlg_pulsanti(DW_FIN_QR, 2, t, v->pressed, 255);
}

static int qr_button_at(int x, int y)
{
	return dlg_pulsante_a(DW_FIN_QR, 2, x, y);
}

/* Finestra del QR, modale: 1 = scrivi il codice (X o il pulsante), 2 = annulla (O, il
 * pulsante, tasto di accensione tenuto o risveglio dal riposo). Dal PC: "ok", "back", "shot". */
static int qr_window(qr_view_t *v)
{
	const finestra_t f = {"finestra del QR", overlay_qr, v, qr_button_at, &v->pressed, false, 0, NULL};
	return finestra_ciclo(&f);
}

/* ------------------------------------------------------------ finestra con un testo lungo */

/* Novità di un aggiornamento, avviso "Aggiornamento delicato" e Licenza: finestra alta con titolo, una riga sotto (se
 * c'è), i paragrafi e due pulsanti, o uno solo in mezzo. Niente scorrimento: se il testo è lungo le righe si stringono
 * finché sta tutto. */
#define TST_W (DW_FIN[DW_FIN_PAGINA].w)
#define TST_H (DW_FIN[DW_FIN_PAGINA].h)
#define TST_X ((UIG_W - TST_W) / 2)
#define TST_Y ((UIG_H - TST_H) / 2)
#define TST_MARGINE DW_PAGINA_MARGINE /* restano 770 px, circa 105 caratteri */
#define TST_PASSO DW_PAGINA_PASSO /* fra una riga e l'altra */
#define TST_PASSO_MIN DW_PAGINA_PASSO_MIN

typedef struct {
	const char *titolo, *riga; /* riga: NULL = non c'è */
	const ott_paragrafo *p;
	int n, avvisi;             /* quanti paragrafi; gli ultimi "avvisi" nel colore d'avviso */
	const char *x, *o;         /* scritte dei pulsanti; o = NULL: solo X, al centro, e anche O chiude */
	/* da qui in poi li usa finestra_testo */
	int passo, premuto;
	int attesa_s; /* X ancora spento: secondi che mancano */
} testo_t;

/* Scrive i paragrafi e ritorna la riga di base dell'ultima riga (a = 0: si misura soltanto) */
static int testo_paragrafi(const testo_t *t, unsigned a)
{
	int y = TST_Y + (t->riga ? DW_PAGINA_TESTO : DW_PAGINA_TESTO_SOLO);
	for (int i = 0; i < t->n; i++) {
		if (t->p[i].stacco)
			y += t->passo / 2;
		y = draw_wrapped(UIG_F_SUB, TST_X + TST_MARGINE, y, TST_W - 2 * TST_MARGINE, t->passo, t->p[i].testo,
		                 i < t->n - t->avvisi ? WHITE : g_th->warn_text, a);
	}
	return y - t->passo;
}

static void overlay_testo(void *arg)
{
	const testo_t *t = (const testo_t *)arg;
	fnt_face *fb = uig_font(UIG_F_BIG), *fs = uig_font(UIG_F_SUB);
	draw_window(TST_X, TST_Y, TST_W, TST_H);
	uig_text(fb, (UIG_W - uig_text_width(fb, t->titolo)) / 2, TST_Y + DW_FIN[DW_FIN_PAGINA].titolo, t->titolo, WHITE, 255);
	if (t->riga)
		uig_text(fs, (UIG_W - uig_text_width(fs, t->riga)) / 2, TST_Y + DW_FIN[DW_FIN_PAGINA].riga1, t->riga, SUBTLE, 235);
	testo_paragrafi(t, 245);
	if (!t->o) {
		const char *const p[3] = {t->x};
		dlg_pulsanti(DW_FIN_PAGINA, 1, p, t->premuto, 255);
		return;
	}
	char conta[48];
	if (t->attesa_s > 0)
		ott_delicata_x(conta, sizeof(conta), lng_lingua(), t->attesa_s);
	const char *const p[3] = {t->attesa_s > 0 ? conta : t->x, t->o};
	dlg_pulsanti(DW_FIN_PAGINA, 2, p, t->premuto, t->attesa_s > 0 ? BTN_SPENTO : 255);
}

static int testo_button_at(int x, int y)
{
	return dlg_pulsante_a(DW_FIN_PAGINA, 2, x, y);
}

/* con un solo pulsante, al centro: 1 */
static int testo_button_at1(int x, int y)
{
	return dlg_pulsante_a(DW_FIN_PAGINA, 1, x, y);
}

/* 1 = X, 2 = O o chiusa come Annulla. attesa_s: X resta spento per tanti secondi e lo dice; O funziona subito. */
static int finestra_testo(testo_t *t, unsigned attesa_s)
{
	const int fine = TST_Y + DW_PAGINA_FINE;
	for (t->passo = TST_PASSO; t->passo > TST_PASSO_MIN && testo_paragrafi(t, 0) > fine; t->passo--)
		;
	DW_LOGI("ui: finestra \"%s\": righe a %d px, l'ultima a %d su %d", t->titolo, t->passo, testo_paragrafi(t, 0), fine);
	const finestra_t f = {"finestra", overlay_testo, t, t->o ? testo_button_at : testo_button_at1, &t->premuto, false,
	                      attesa_s * 1000u, &t->attesa_s};
	return finestra_ciclo(&f);
}

/* Dreamware > Licenza */
static void licenza_apri(void)
{
	ott_paragrafo p[OTT_LICENZA_MAX];
	char riga[64], codice[160];
	testo_t t;
	memset(&t, 0, sizeof(t));
	ott_componi(riga, sizeof(riga), lng_lingua(), OTT_T_LIC_RIGA, DW_VERSIONE, NULL, 0, 0);
	t.titolo = ott_testo(lng_lingua(), OTT_T_LICENZA);
	t.riga = riga;
	t.p = p;
	t.n = ott_licenza(p, lng_lingua(), dw_ota_canale_repo(DW_OTA_CANALE_STABILE), codice, sizeof(codice));
	t.x = ott_testo(lng_lingua(), OTT_T_CHIUDI);
	finestra_testo(&t, 0);
}

/* arg: testo della riga (NULL = "Collego l'account PSN") */
static void overlay_login_wait(void *arg)
{
	static const char *dots[4] = {"", ".", "..", "..."};
	char line[64];
	snprintf(line, sizeof(line), "%s%s", arg ? (const char *)arg : TXT(TX_COLLEGO_L_ACCOUNT_PSN),
	         dots[(dw_time_ms() / 400) % 4]);
	dialog4_t d = {TXT(TX_ACCOUNT_PSN), line, NULL, TXT(TX_ATTENDI_QUALCHE_SECONDO), NULL, NULL, NULL, false, NULL, false};
	overlay_dialog4(&d);
}

/* Messaggio di una sola riga o due con il pulsante "Ho capito". Dietro la schermata di blocco (un
 * accesso PSN finito mentre la PSVITA era bloccata) la finestra si chiuderebbe da sola: resta il
 * titolo in un popup. */
static void info_dialog(const char *title, const char *l1, const char *l2)
{
	if (lock_up()) {
		DW_LOGI("ui: messaggio come popup (schermata di blocco)");
		toast(TOAST_WARN, title);
		return;
	}
	dialog4_t d = {title, l1, l2, NULL, TXT(TX_HO_CAPITO), NULL, NULL, false, NULL, true};
	choose(&d);
}

/* QR da inquadrare con il telefono, codice scritto con la tastiera, scambio con i token
 * (core), ID account salvato dove lo cerca la registrazione con il PIN. */
static void psn_login_flow(void)
{
	if (V.net_state != SCE_NETCTL_STATE_CONNECTED) {
		toast(TOAST_WARN, WIFI_OFF_TOAST);
		return;
	}
	if (!dwtls_clock_ok()) {
		info_dialog(CLOCK_TITLE, CLOCK_FIX, TXT(TX_POI_RIFAI_L_ACCESSO));
		return;
	}
	/* un rinnovo all'accensione ancora in corso tiene il file dei token: si aspetta qui con la
	 * finestra, non dentro dwp_login_duid con l'interfaccia ferma. E mai due TLS insieme: un controllo automatico degli
	 * aggiornamenti si ferma e si aspetta; finché si è qui dentro non ne parte un altro (il ciclo del menu è fermo) */
	dwo_rete_ferma();
	while ((dwp_refresh_busy() || dwo_rete_occupata()) && !g_quit) {
		lock_on_resume(); /* risveglio segnato prima dello sblocco: se no il menu rimette il blocco (controllo 1.0, E7) */
		wait_lock_input();
		frame(overlay_login_wait, (void *)TXT(TX_CONTROLLO_L_ACCESSO));
	}
	char duid[DW_PSN_DUID_LEN + 1];
	char *url = (char *)malloc(2048);
	dw_qr *q = (dw_qr *)malloc(sizeof(*q));
	qr_view_t v;
	memset(&v, 0, sizeof(v));
	bool ready = url && q && dwp_login_duid(duid) && dw_psn_authorize_url(duid, url, 2048) > 0;
	if (ready) {
		/* livello M (più robusto ai riflessi dello schermo) se sta con moduli da 5 px, se no L;
		 * mai sotto i 4 px */
		size_t len = strlen(url);
		ready = false;
		static const dw_qr_ecc levels[2] = {DW_QR_ECC_M, DW_QR_ECC_L};
		for (int i = 0; i < 2 && !ready; i++) {
			if (dw_qr_encode((const uint8_t *)url, len, levels[i], 1, 40, -1, q) != DW_OK)
				continue;
			v.size = q->size;
			v.px = QR_AREA / (q->size + 2 * DW_QR_QUIET);
			ready = v.px >= (i == 0 ? 5 : 4);
		}
		if (ready) {
			DW_LOGI("psn: QR dell'accesso: indirizzo di %u caratteri, versione %d, livello %c, maschera %d, %d moduli "
			        "da %d px",
			        (unsigned)len, q->version, q->ecc == DW_QR_ECC_M ? 'M' : 'L', q->mask, q->size, v.px);
			ready = uig_qr_set(q->mod, q->size);
		}
	}
	if (url) {
		memset(url, 0, 2048);
		free(url);
	}
	if (q) {
		memset(q, 0, sizeof(*q));
		free(q);
	}
	if (!ready) {
		memset(duid, 0, sizeof(duid));
		toast(TOAST_WARN, TXT(TX_CODICE_QR_NON_DISPONIBILE));
		return;
	}
	bool linked = false;
	for (;;) {
		if (qr_window(&v) != 1)
			break;
		char in[260];
		if (!ime_text(TXT(TX_CODICE_DELL_ACCESSO_PSN_6), false, 256, NULL, in, sizeof(in)))
			continue;
		char code[DW_PSN_CODE_MAX];
		dw_err ce = dw_psn_extract_code(in, code, sizeof(code));
		bool sony_error = strstr(in, "error=") != NULL;
		dw_psn_wipe(in, sizeof(in));
		if (ce != DW_OK) {
			v.note = sony_error ? TXT(TX_SONY_HA_ANNULLATO_L_ACCESSO)
			                    : TXT(TX_NON_TROVO_IL_CODICE_SCRIVI_I_6);
			continue;
		}
		/* un rinnovo all'accensione ancora in corso finisce prima (stesso file) */
		while (dwp_refresh_busy() && !g_quit) {
			lock_on_resume(); /* risveglio segnato prima dello sblocco: se no il menu rimette il blocco (controllo 1.0, E7) */
			wait_lock_input();
			frame(overlay_login_wait, NULL);
		}
		bool started = dwp_login_start(code, duid);
		dw_psn_wipe(code, sizeof(code));
		if (!started) {
			v.note = TXT(TX_ACCESSO_NON_AVVIATO_RIPROVA);
			continue;
		}
		while (dwp_login_busy() && !g_quit) {
			lock_on_resume(); /* risveglio segnato prima dello sblocco: se no il menu rimette il blocco (controllo 1.0, E7) */
			wait_lock_input(); /* standby durante lo scambio: lo sblocco risponde anche qui */
			frame(overlay_login_wait, NULL);
		}
		dwp_login_result res;
		if (!dwp_login_take(&res))
			break;
		if (res.status == DW_PSN_AUTH_OK) {
			if (res.account_ok) {
				uint8_t a0[DW_PSN_ACCOUNT_ID_SIZE], a1[DW_PSN_ACCOUNT_ID_SIZE];
				bool had = account_bytes(a0);
				bool saved_acc = account_save(res.account_b64);
				g_account_set = g_account_set || saved_acc;
				bool changed = had && saved_acc && account_bytes(a1) && memcmp(a0, a1, sizeof(a0)) != 0;
				memset(a0, 0, sizeof(a0));
				memset(a1, 0, sizeof(a1));
				dw_psn_wipe(res.account_b64, sizeof(res.account_b64));
				DW_LOGI("psn: ID account dall'accesso %s%s", saved_acc ? "salvato" : "NON salvato",
				        changed ? " (diverso da quello di prima)" : "");
				if (changed) {
					uig_qr_clear();
					/* dietro la schermata di blocco (accesso finito durante uno standby) un popup al
					 * posto della finestra, e le domande dopo lo sblocco (offer_reregister_all) */
					info_dialog(TXT(TX_ACCOUNT_DIVERSO_DA_PRIMA), TXT(TX_L_ACCOUNT_DEL_TELEFONO_NON_E),
					            TXT(TX_HAI_REGISTRATO_LE_PS5_ORA_TI));
					offer_reregister_all(0);
				}
			}
			if (res.saved && !res.account_ok && !account_c_e())
				/* Sony non ha dato l'ID subito dopo l'accesso: senza, la registrazione con il PIN chiederebbe di nuovo
				 * l'account. Prima diceva solo "collegato" (controllo 1.0, B4) */
				toast(TOAST_WARN, TXT(TX_ACCESSO_RIUSCITO_SENZA_L_ID));
			else if (res.saved)
				toast(TOAST_OK, TXT(TX_ACCOUNT_PSN_COLLEGATO_ORA_PUOI));
			else
				toast(TOAST_WARN, TXT(TX_ACCESSO_RIUSCITO_MA_NON_SALVATO));
			linked = res.saved;
			break;
		}
		dw_psn_wipe(res.account_b64, sizeof(res.account_b64));
		if (res.status == DW_PSN_AUTH_CODE_BAD) {
			v.note = TXT(TX_CODICE_NON_ACCETTATO_E_SCADUTO);
			continue;
		}
		uig_qr_clear();
		if (res.status == DW_PSN_AUTH_CLOCK)
			info_dialog(CLOCK_TITLE, CLOCK_FIX, TXT(TX_POI_RIFAI_L_ACCESSO));
		else if ((res.status == DW_PSN_AUTH_NETWORK || res.status == DW_PSN_AUTH_CERT) &&
		         finestra_accesso(TXT(TX_NON_RIESCO_A_RAGGIUNGERE_PSN)))
			; /* già detto */
		else if (res.status == DW_PSN_AUTH_NETWORK)
			info_dialog(TXT(TX_NON_RIESCO_A_RAGGIUNGERE_PSN), TXT(TX_CONTROLLA_CHE_QUESTA_RETE_WI_FI_2),
			            TXT(TX_POI_RIFAI_L_ACCESSO));
		else if (res.status == DW_PSN_AUTH_CERT)
			info_dialog(CERT_TITLE, CERT_L1, CERT_L2);
		else if (res.status == DW_PSN_AUTH_WAIT)
			info_dialog(TXT(TX_SONY_CHIEDE_DI_ASPETTARE), TXT(TX_TROPPI_TENTATIVI_IN_POCO_TEMPO), TXT(TX_RIFAI_L_ACCESSO_FRA_QUALCHE));
		else
			info_dialog(TXT(TX_PSN_HA_RISPOSTO_IN_MODO), TXT(TX_RIPROVA_FRA_QUALCHE_MINUTO), NULL);
		break;
	}
	uig_qr_clear();
	memset(duid, 0, sizeof(duid));
	DW_LOGI("psn: finestra dell'accesso chiusa (%s)", linked ? "account collegato" : "nessun accesso nuovo");
	uig_mem_log("dopo la finestra del QR");
}

static void psn_unlink_confirm(void)
{
	dialog4_t d = {TXT(TX_SCOLLEGARE_L_ACCOUNT_PSN), TXT(TX_NON_POTRAI_GIOCARE_FUORI_CASA),
	               TXT(TX_IL_GIOCO_IN_CASA_RESTA_COME), NULL, TXT(TX_SCOLLEGA), TXT(TX_ANNULLA), NULL, false, NULL, false};
	if (confirm(&d)) {
		/* il rinnovo in corso finisce prima (dwp_unlink aspetta lo stesso blocco) */
		while (dwp_refresh_busy() && !g_quit) {
			lock_on_resume(); /* risveglio segnato prima dello sblocco: se no il menu rimette il blocco (controllo 1.0, E7) */
			wait_lock_input();
			frame(overlay_login_wait, (void *)TXT(TX_CONTROLLO_L_ACCESSO));
		}
		if (dwp_unlink())
			toast(TOAST_OK, TXT(TX_ACCOUNT_PSN_SCOLLEGATO));
		else
			toast(TOAST_WARN, SGT_TESTI[SGT_NON_SCOLLEGATO][lng_lingua()]);
	}
}

/* Console > Account PSN */
static void account_menu(void)
{
	int c;
	sgr_segreto_riprova(); /* di solito è un confronto */
	switch (dwp_get_state()) {
	case DWP_LINKED: {
		dialog4_t d = {TXT(TX_ACCOUNT_PSN_COLLEGATO), TXT(TX_PUOI_GIOCARE_ANCHE_FUORI_CASA),
		               sgr_protezione_ridotta() ? SGT_TESTI[SGT_RIDOTTA][lng_lingua()] : TXT(TX_IL_GIOCO_IN_CASA_NON_CAMBIA), NULL, TXT(TX_RIFAI_L_ACCESSO), TXT(TX_CHIUDI), NULL, false, TXT(TX_SCOLLEGA), false};
		c = choose(&d);
		if (c == 1)
			psn_login_flow();
		else if (c == 3)
			psn_unlink_confirm();
		break;
	}
	case DWP_CHIUSO: {
		dwp_rileggi(); /* forse la scheda adesso risponde */
		if (dwp_get_state() != DWP_CHIUSO) {
			account_menu();
			return;
		}
		const int q = sgt_per_psn(dwp_perche());
		ott_finestra f;
		sgt_finestra(&f, lng_lingua(), q < 0 ? SGT_F_NON_ADESSO_PSN : q);
		dialog4_t d = {f.titolo, f.riga1, f.riga2, NULL, TXT(TX_RIFAI_L_ACCESSO), TXT(TX_CHIUDI), NULL, false, TXT(TX_SCOLLEGA), false};
		c = choose(&d);
		if (c == 1)
			psn_login_flow();
		else if (c == 3)
			psn_unlink_confirm();
		break;
	}
	case DWP_REJECTED: {
		dialog4_t d = {TXT(TX_RIFAI_L_ACCESSO_ALL_ACCOUNT_PSN), TXT(TX_SONY_NON_ACCETTA_PIU_L_ACCESSO),
		               TXT(TX_RIFALLO_CON_IL_TELEFONO_CI), NULL, TXT(TX_RIFAI_L_ACCESSO), TXT(TX_PIU_TARDI), NULL, false,
		               TXT(TX_SCOLLEGA), false};
		c = choose(&d);
		if (c == 1)
			psn_login_flow();
		else if (c == 3)
			psn_unlink_confirm();
		break;
	}
	default: {
		dialog4_t d = {TXT(TX_ACCOUNT_PSN), TXT(TX_COLLEGALO_UNA_VOLTA_CON_IL),
		               TXT(TX_SERVE_PER_GIOCARE_FUORI_CASA), NULL, TXT(TX_COLLEGA), TXT(TX_ANNULLA), NULL, false,
		               TXT(TX_SCRIVI_L_ID), false};
		c = choose(&d);
		if (c == 1)
			psn_login_flow();
		else if (c == 3)
			account_manual(); /* ripiego: solo l'ID, per la registrazione in casa */
		break;
	}
	}
	uig_mem_log("dopo Account PSN");
}

static struct {
	volatile bool done;
	dw_err e;
	uint32_t reason; /* la registrazione arriva in sgr_posto(POSTO_PIN) */
	char ip[46], account[24];
	uint32_t pin;
	dw_target target;
} R;

static int regist_thread(SceSize args, void *argp)
{
	(void)args;
	(void)argp;
	/* NULL: la risposta decifrata della console (chiavi in chiaro) non si tiene e non si scrive mai, si azzera lì */
	R.e = dw_regist_run(R.ip, R.target, R.account, R.pin, sgr_posto(POSTO_PIN), &R.reason, NULL);
	R.done = true;
	return 0;
}

typedef struct {
	const char *name;
	uint64_t t0;
} regist_wait_t;

static void overlay_regist_wait(void *arg)
{
	const regist_wait_t *w = (const regist_wait_t *)arg;
	static const char *dots[4] = {"", ".", "..", "..."};
	char title[96], line[64];
	dwt_componi(title, sizeof(title), TXT(TX_REGISTRAZIONE_DI), (dwt_valori){.s = {w->name}});
	dwt_componi(line, sizeof(line), TXT(TX_ABBINAMENTO_IN_CORSO), (dwt_valori){.s = {dots[(dw_time_ms() / 400) % 4]}});
	dialog4_t d = {title, line, NULL, TXT(TX_ATTENDI_QUALCHE_SECONDO), NULL, NULL, NULL, false, NULL, false};
	overlay_dialog4(&d);
}

/* reg sta in sgr_posto. Mai un file a metà: segreti.h. */
static bool save_registration(const dw_registration *reg)
{
	char *testo = (char *)malloc(1024);
	const int n = testo ? dw_registration_to_text(reg, testo, 1024) : 0;
	const bool ok = n > 0 && sgr_salva(DW_SIG_REGISTRAZIONE, reg->mac, testo, (size_t)n, true);
	if (testo)
		dw_psn_wipe(testo, 1024); /* contiene le chiavi */
	free(testo);
	return ok;
}

static bool account_c_e(void)
{
	uint8_t id[DW_PSN_ACCOUNT_ID_SIZE];
	const bool si = account_bytes(id);
	dw_psn_wipe(id, sizeof(id));
	return si;
}

/* Registra la console idx: ID account (se manca), istruzioni, PIN, abbinamento. */
static void register_console(int idx, bool again)
{
	cons_lock();
	bool valid = idx >= 0 && idx < C.n && (again || !C.c[idx].registered);
	console_t k;
	if (valid)
		k = C.c[idx];
	cons_unlock();
	if (!valid)
		return;
	if (!account_c_e() && g_account_esito == SGR_MANCA) {
		/* l'ID ricavato con un rinnovo dopo un accesso senza ID sta solo con i token: si copia qui, dove la registrazione lo
		 * legge (controllo 1.0, E5) */
		char b64[48];
		if (dwp_account_id(b64, sizeof(b64))) {
			const bool salvato = account_save(b64);
			g_account_set = g_account_set || salvato;
			DW_LOGI("psn: ID account preso dall'accesso PSN per la registrazione: %s", salvato ? "salvato" : "NON salvato");
		}
		dw_psn_wipe(b64, sizeof(b64));
	}
	if (!account_c_e()) {
		if (g_account_esito == SGR_NON_ADESSO) { /* c'è: rifare l'accesso non serve */
			ott_finestra f;
			sgt_finestra(&f, lng_lingua(), SGT_F_NON_ADESSO_PSN); /* dice anche dove rifarlo, se non si legge mai */
			finestra_ott(&f);
			return;
		}
		/* niente ID account: l'accesso PSN con il telefono lo dà da solo (e serve anche fuori
		 * casa); scriverlo a mano resta il ripiego */
		dialog4_t d = {TXT(TX_SERVE_IL_TUO_ACCOUNT_PSN), TXT(TX_COLLEGALO_CON_IL_TELEFONO_SERVE),
		               TXT(TX_OPPURE_SCRIVI_SOLO_L_ID_ACCOUNT), NULL, TXT(TX_COLLEGA), TXT(TX_ANNULLA), NULL, false, TXT(TX_SCRIVI_L_ID), false};
		int c = choose(&d);
		if (c == 1)
			psn_login_flow();
		else if (c == 3)
			ask_account();
		if (!account_c_e())
			return;
	}
	char title[96];
	dwt_componi(title, sizeof(title), TXT(again ? TX_REGISTRA_DI_NUOVO_2 : TX_REGISTRA), (dwt_valori){.s = {k.name}});
	dialog4_t d = {title, TXT(TX_SULLA_PS5_APRI_IMPOSTAZIONI),
	               TXT(TX_COLLEGA_DISPOSITIVO_COMPARIRA), NULL, TXT(TX_INSERISCI_IL_PIN), TXT(TX_ANNULLA), NULL, false, NULL, false};
	if (!confirm(&d))
		return;
	char pin_s[16];
	uint32_t pin;
	if (!ime_text(TXT(TX_PIN_DI_8_CIFRE_MOSTRATO_DALLA), true, 8, NULL, pin_s, sizeof(pin_s)))
		return;
	const dw_err pin_e = dw_regist_parse_pin(pin_s, &pin);
	dw_psn_wipe(pin_s, sizeof(pin_s));
	if (pin_e != DW_OK) {
		toast(TOAST_WARN, TXT(TX_IL_PIN_DEVE_AVERE_8_CIFRE));
		return;
	}
	/* abbinamento in un thread: l'interfaccia resta viva (qualche secondo) */
	dw_registration *nuova = sgr_posto(POSTO_PIN);
	memset(&R, 0, sizeof(R));
	dw_psn_wipe(nuova, sizeof(*nuova));
	dw_strlcpy(R.ip, k.addr, sizeof(R.ip));
	if (!account_load(R.account, sizeof(R.account))) { /* c'era un attimo fa: la scheda adesso non risponde */
		toast(TOAST_WARN, TXT(TX_REGISTRAZIONE_NON_AVVIATA));
		return;
	}
	R.pin = pin;
	dw_psn_wipe(&pin, sizeof(pin));
	R.target = dw_target_is_ps5(k.target) ? k.target : DW_TARGET_PS5_1;
	g_registering = true;
	DW_LOGI("ui: registrazione di %s (%s)", dw_log_nome(k.name), dw_log_ip(k.addr));
	SceUID th = sceKernelCreateThread("dw_regist", regist_thread, 160, 64 * 1024, 0, SCE_KERNEL_CPU_MASK_USER_0, NULL);
	if (th < 0 || sceKernelStartThread(th, 0, NULL) < 0) {
		g_registering = false;
		dw_psn_wipe(&R, sizeof(R));
		toast(TOAST_WARN, TXT(TX_REGISTRAZIONE_NON_AVVIATA));
		return;
	}
	regist_wait_t w = {k.name, dw_time_ms()};
	while (!R.done && !g_quit) {
		lock_on_resume(); /* risveglio segnato prima dello sblocco: se no il menu rimette il blocco (controllo 1.0, E7) */
		wait_lock_input();
		frame(overlay_regist_wait, &w);
	}
	sceKernelWaitThreadEnd(th, NULL, NULL);
	sceKernelDeleteThread(th);
	g_registering = false;
	dw_psn_wipe(R.account, sizeof(R.account));
	R.pin = 0;
	DW_LOGI("ui: registrazione: %s, motivo 0x%08x", dw_err_str(R.e), (unsigned)R.reason);
	if (R.e != DW_OK) {
		char msg[128];
		if (R.e == DW_ERR_PARSE || R.e == DW_ERR_CRYPTO) {
			/* la console ha risposto, ma la risposta non si legge: quel PIN è consumato e le chiavi sono perse */
			DW_LOGW("ui: registrazione: risposta della PS5 non letta, serve un PIN nuovo");
			snprintf(msg, sizeof(msg), "%s", TXT(TX_ABBINAMENTO_NON_RIUSCITO));
		} else if (R.reason == DW_RP_REASON_REGIST_FAILED) {
			snprintf(msg, sizeof(msg), "%s", TXT(TX_PIN_ERRATO_O_SCADUTO_RIPROVA));
		} else if (R.reason == DW_RP_REASON_INVALID_PSN_ID) {
			snprintf(msg, sizeof(msg), "%s", TXT(TX_ID_ACCOUNT_PSN_NON_VALIDO_PER));
		} else if (R.reason) {
			dwt_componi(msg, sizeof(msg), TXT(TX_REGISTRAZIONE_RIFIUTATA), (dwt_valori){.s = {motivo_testo(R.reason)}});
		} else {
			snprintf(msg, sizeof(msg), "%s", TXT(TX_LA_PS5_NON_RISPONDE_E_APERTA));
		}
		dw_psn_wipe(nuova, sizeof(*nuova)); /* può avere già una delle due chiavi */
		toast(TOAST_WARN, msg);
		return;
	}
	/* La PS5 ha già accettato l'abbinamento: anche se il salvataggio fallisce
	 * (memory card piena) la console resta usabile in questa sessione e il
	 * salvataggio si riprova al prossimo gioco. */
	bool saved = save_registration(nuova);
	cons_lock();
	if (idx < C.n) {
		console_t *c = &C.c[idx];
		memcpy(sgr_posto(idx), nuova, sizeof(*nuova));
		c->registered = true;
		c->reg_unsaved = !saved;
		if (nuova->nickname[0])
			dw_strlcpy(c->name, nuova->nickname, sizeof(c->name));
		/* sale al posto della prima da registrare, com'è dopo una riapertura */
		int su = 0;
		while (su < idx && C.c[su].registered)
			su++;
		if (su < idx) {
			const console_t t = C.c[su];
			C.c[su] = *c;
			*c = t;
			memcpy(sgr_posto(su), sgr_posto(idx), sizeof(*nuova));
			dw_psn_wipe(sgr_posto(idx), sizeof(*nuova));
			idx = su;
		}
	}
	cons_unlock();
	dw_psn_wipe(nuova, sizeof(*nuova));
	char msg[128];
	if (saved)
		dwt_componi(msg, sizeof(msg), TXT(TX_REGISTRATA_PER_GIOCARE), (dwt_valori){.s = {k.name}});
	else
		dwt_componi(msg, sizeof(msg), TXT(TX_REGISTRATA_MA_NON_SALVATA), (dwt_valori){.s = {k.name}});
	toast_muto(saved ? TOAST_OK : TOAST_WARN, msg, false); /* nel registro il nome della PS5 passa da dw_log_nome */
	DW_LOGI("ui: %s registrata%s", dw_log_nome(k.name),
	        saved ? ": {X} per giocare" : " ma NON salvata: libera spazio sulla memory card");
	build_model(); /* la PS5 appena registrata nell'elenco, poi il cursore su di lei */
	dw_lista_vai(&g_lista, 0, idx);
}

/* Cerca le PS5 adesso (triangolo nell'elenco Console o tocco sulla scritta in basso):
 * l'elenco si aggiorna comunque da solo ogni SEARCH_EVERY_MS mentre lo si guarda */
static void console_search(void)
{
	if (C.searching && C.search_manual)
		return;
	C.search_manual = true;
	C.search_now = true;
	uisnd_play(UISND_SELECT);
}

static void overlay_search_wait(void *arg)
{
	(void)arg;
	static const char *dots[4] = {"", ".", "..", "..."};
	char line[64];
	dwt_componi(line, sizeof(line), TXT(TX_CERCO_LE_PS5_SULLA_RETE_WI_FI), (dwt_valori){.s = {dots[(dw_time_ms() / 400) % 4]}});
	dialog4_t d = {TXT(TX_AGGIUNGI_UNA_PS5), line, NULL, TXT(TX_UN_PAIO_DI_SECONDI), NULL, NULL, NULL, false, NULL, false};
	overlay_dialog4(&d);
}

/* "Aggiungi una PS5": prima una ricerca nuova (una PS5 appena accesa compare
 * subito), poi la PS5 da registrare (se più d'una si sceglie nell'elenco) */
static void register_new(void)
{
	if (wifi_giudizio(0) == DW_WIFI_NO) { /* prima diceva "Nessuna PS5 nuova trovata" (controllo 1.0, E7) */
		toast(TOAST_WARN, WIFI_OFF_TOAST);
		return;
	}
	unsigned my = C.search_req + 1;
	C.search_req = my;
	__sync_synchronize(); /* la richiesta prima del via */
	C.search_manual = true;
	C.search_now = true;
	uint64_t t0 = dw_time_ms();
	while (!g_quit && (int)(C.search_served - my) < 0 && dw_time_ms() - t0 < 8000 && !power_hold_pending()) {
		lock_on_resume(); /* risveglio segnato prima dello sblocco: se no il menu rimette il blocco (controllo 1.0, E7) */
		wait_lock_input();
		frame(overlay_search_wait, NULL);
	}
	if (power_hold_pending())
		return; /* tasto di accensione tenuto: prima "Spegnere la Vita?" */
	int first = -1, count = 0;
	cons_lock();
	for (int i = 0; i < C.n; i++)
		if (!C.c[i].registered) {
			if (first < 0)
				first = i;
			count++;
		}
	cons_unlock();
	if (count == 0) {
		toast(TOAST_WARN, TXT(TX_NESSUNA_PS5_NUOVA_TROVATA));
	} else if (count == 1) {
		register_console(first, false);
	} else {
		build_model();
		dw_lista_vai(&g_lista, 0, first);
		toast(TOAST_INFO, TXT(TX_SCEGLI_LA_PS5_DA_REGISTRARE_E));
	}
}

/* ------------------------------------------------------------ azioni */

/* Pagina delle Impostazioni di Sony aperta dalla voce "Impostazioni della PSVITA": la principale,
 * dove c'è anche il Wi-Fi. Una pagina diretta dell'elenco delle reti non c'è: provati sulla
 * PSVITA (3.65, 2026-12-10, OSSERVAZIONI) col comando impuri tutti i nomi dell'elenco di
 * core/src/sysuri.c; "wifi", "network" e i dieci ipotizzati aprono la pagina principale,
 * "wifi::manual" il modulo manuale, "wifi::wps" il WPS. Per questo la voce Wi-Fi, che doveva
 * aprire l'elenco, è stata tolta (decisione dell'utente). */
#define SYSTEM_SETTINGS_URI DW_SETTINGS_URI_PREFIX /* "settings_dlg:" */

/* Prima di aprire le Impostazioni di Sony, che sospendono Dreamware e possono cambiare rete: una connessione a metà
 * resterebbe aperta e congelata. Un controllo automatico degli aggiornamenti si ferma (di solito 5 ms; l'esito "fermato" lo
 * prende ota_auto_passo al ritorno, e si rifà), un rinnovo dell'accesso PSN si aspetta: al massimo 1 s in tutto, perché il
 * menu intanto è fermo, poi si apre lo stesso. Senza lavori (quasi sempre) sono due confronti. */
static void settings_rete_via(void)
{
	const bool ota = dwo_rete_occupata(), psn = dwp_refresh_busy();
	if (!ota && !psn)
		return;
	const uint64_t t0 = dw_time_ms();
	dwo_rete_ferma();
	while ((dwo_rete_occupata() || dwp_refresh_busy()) && dw_time_ms() - t0 < 1000)
		sceKernelDelayThread(5000);
	DW_LOGI("ui: prima delle Impostazioni di Sony: controllo degli aggiornamenti %s, rinnovo PSN %s (attesa %u ms)",
	        !ota ? "no" : dwo_rete_occupata() ? "NON ancora fermo" : "fermato",
	        !psn ? "no" : dwp_refresh_busy() ? "NON ancora finito" : "finito", (unsigned)(dw_time_ms() - t0));
}

/* Apre le Impostazioni di Sony con l'URI dato (voce Impostazioni della PSVITA, comando di prova
 * impuri, che controlla prima il suffisso con dw_settings_uri). Nelle Impostazioni il tasto PS
 * è libero (niente icona di divieto): lo "sente" il plugin d'avvio dwboot, che al buio riporta
 * in primo piano Dreamware (segno settings.open, cancellato da Dreamware al ritorno:
 * lock_on_resume); lì Dreamware è sospeso e vale il menu di spegnimento di Sony. Se l'apertura
 * non riesce torna tutto com'era e un popup lo dice. Ritorna il codice di
 * sceAppMgrLaunchAppByUri. */
static int system_settings_open(const char *uri)
{
	const unsigned standby = g_suspend_n;
	settings_rete_via();
	if (g_suspend_n != standby) { /* standby proprio durante l'attesa: al risveglio c'è la schermata di blocco */
		DW_LOGI("ui: standby mentre aspettavo: Impostazioni di Sony non aperte");
		return -1;
	}
	if (g_menu_ps_locked) {
		marker_write(DATA_DIR "/settings.open", "1");
		menu_ps_lock(false);
		g_relock_on_return = true;
	}
	g_settings_open = true;
	power_menu_lock(false, false);
	DW_LOGI("ui: apro le Impostazioni di Sony (lavori: aggiornamenti %s, rinnovo PSN %s, ricerca delle PS5 %s)",
	        dwo_rete_occupata() ? "sì" : "no", dwp_refresh_busy() ? "sì" : "no", C.searching ? "sì" : "no");
	dwdia_svuota(300); /* da qui Dreamware può essere sospesa: meglio non a metà di una scrittura */
	dwdia_pausa(1000);
	g_settings_us = (uint64_t)sceKernelGetSystemTimeWide();
	int r = sceAppMgrLaunchAppByUri(0xFFFFF, uri);
	DW_LOGI("ui: impostazioni di sistema (%s): 0x%08x", uri, (unsigned)r);
	if (r < 0) {
		toast(TOAST_WARN, TXT(TX_IMPOSTAZIONI_DI_SISTEMA_NON));
		g_settings_open = false;
		power_menu_lock(true, false);
		sceIoRemove(DATA_DIR "/settings.open");
		if (g_relock_on_return) {
			g_relock_on_return = false;
			menu_ps_lock(appliance_mode());
		}
	}
	return r;
}

static void ota_pagina_apri(void);
static void ps_riprova(void);
static void apertura_automatica(void);
static void blocco_menu(void);
static void dati_cancella(void);

static void activate(const item_t *it)
{
	switch (it->action) {
	case ACT_CONNECT:
		play(it->arg);
		break;
	case ACT_REGISTER:
		register_console(it->arg, false);
		break;
	case ACT_NEW_CONSOLE:
		register_new();
		break;
	case ACT_ACCOUNT: /* Account PSN: accesso con il telefono, scollegare, ID a mano come ripiego */
		account_menu();
		break;
	case ACT_STATS:
		S.stats = !S.stats;
		settings_save();
		break;
	case ACT_MIC: /* X: acceso <-> spento, salvato; vale dalla prossima partita */
		S.mic = !S.mic;
		settings_save();
		DW_LOGI("ui: microfono %s", S.mic ? "acceso" : "spento");
		toast(S.mic ? TOAST_OK : TOAST_INFO,
		      S.mic ? TXT(TX_MICROFONO_ACCESO_TI_SENTONO) : TXT(TX_MICROFONO_SPENTO_LA_PS5_NON_TI));
		break;
	case ACT_ANIMATED:
		S.animated = !S.animated;
		settings_save();
		break;
	case ACT_VSYNC:
		S.vsync = !S.vsync;
		settings_save();
		DW_LOGI("ui: immagine senza tearing %s", S.vsync ? "sì" : "no");
		break;
	case ACT_QUALITY: /* X: Risparmio -> Bilanciata -> Alta -> Ultra -> Risparmio */
		S.quality = (S.quality + 1) % Q_COUNT;
		settings_save();
		DW_LOGI("ui: qualità video %s (%d kbit/s)", TXT_IT(k_quality[S.quality].name), k_quality[S.quality].kbps);
		break;
	case ACT_BRIGHT:
		brightness_dialog();
		break;
	case ACT_MIC_THR: /* X: la barra della soglia in una finestra, come la luminosità */
		mic_threshold_dialog();
		break;
	case ACT_THEME: /* X: Grafite <-> Grigio PS1, subito e salvato */
		S.theme = (S.theme + 1) % 2;
		g_th = &THEMES[S.theme];
		uig_set_theme(&g_th->bg);
		settings_save();
		DW_LOGI("ui: tema %s", TXT_IT(g_th->name));
		break;
	case ACT_LINGUA: /* X: Automatica -> Italiano -> English -> Automatica, subito e salvata */
		S.lingua = (S.lingua + 1) % DWT_SCELTE;
		settings_save();
		lingua_cambia();
		break;
	case ACT_ZONES:
		zone_editor();
		break;
	case ACT_SWAP_LR:
		S.swap_lr = !S.swap_lr;
		settings_save();
		DW_LOGI("ui: tasti dorsali %s", S.swap_lr ? "scambiati (L/R = L1/R1, dietro = L2/R2)" : "di serie (L/R = L2/R2, dietro = L1/R1)");
		break;
	case ACT_SOUNDS:
		S.sounds = !S.sounds;
		uisnd_set_enabled(S.sounds);
		if (S.sounds)
			uisnd_play(UISND_SELECT);
		settings_save();
		DW_LOGI("ui: suoni dei menu %s", S.sounds ? "sì" : "no");
		break;
	case ACT_POWEROFF: {
		dialog4_t d = {TXT(TX_SPEGNERE_LA_PSVITA), TXT(TX_LA_PSVITA_SI_SPEGNE_DEL_TUTTO), NULL, NULL, TXT(TX_SPEGNI), TXT(TX_ANNULLA), NULL, false, NULL, false};
		if (confirm(&d))
			do_poweroff();
		break;
	}
	case ACT_REBOOT: {
		dialog4_t d = {TXT(TX_RIAVVIARE_LA_PSVITA), TXT(TX_LA_PSVITA_SI_SPEGNE_E_SI), NULL, NULL, TXT(TX_RIAVVIA), TXT(TX_ANNULLA), NULL, false, NULL, false};
		if (confirm(&d))
			do_reboot();
		break;
	}
	case ACT_CANCELLA:
		dati_cancella();
		break;
	case ACT_LICENSE:
		licenza_apri();
		break;
	case ACT_CREDITS: { /* easter egg: 20 pressioni ravvicinate = uscita alla LiveArea */
		static unsigned taps;
		static uint64_t last_tap;
		uint64_t now = dw_time_ms();
		if (now - last_tap > 3000)
			taps = 0;
		last_tap = now;
		taps++;
		if (taps >= 20) {
			DW_LOGI("ui: uscita alla LiveArea (crediti)");
			marker_write(AUTOBOOT_SKIP, "1"); /* il plugin d'avvio non riapre Dreamware */
			sceIoRemove(BOOT_FAIL);
			dwo_uscita_pulita();
			g_quit = true;
		} else if (taps >= 12) {
			char t[64];
			dwt_componi(t, sizeof(t), TXT(TX_ANCORA), (dwt_valori){.n = {(int)(20 - taps)}});
			toast(TOAST_INFO, t);
		}
		break;
	}
	case ACT_SYSTEM_SETTINGS:
		system_settings_open(SYSTEM_SETTINGS_URI);
		break;
	case ACT_OTA:
		ota_pagina_apri();
		break;
	case ACT_OTA_AUTO:
		S.ota_auto = !S.ota_auto;
		settings_save();
		if (!S.ota_auto)
			dwo_rete_ferma(); /* da adesso solo quando lo chiede l'utente: anche quello in corso */
		DW_LOGI("ui: controllo automatico degli aggiornamenti %s", S.ota_auto ? "sì" : "no");
		break;
	case ACT_APERTURA:
		apertura_automatica();
		break;
	case ACT_BLOCCO:
		blocco_menu();
		break;
	case ACT_PS_RIPROVA:
		ps_riprova();
		break;
	default:
		break;
	}
}

#if DW_STRUMENTI
/* Prova dal PC "larghezze": quanti pixel occupa ogni lettera da U+0020 a U+00FF, e U+2026, nei font di sistema dell'interfaccia.
 * I numeri vanno in core/tests/testi_larghezze.h. */
static void larghezze_log(void)
{
	static const struct {
		int font;
		const char *nome;
	} F[] = {{UIG_F_SUB, "16"}, {UIG_F_SMALL, "17"}, {UIG_F_STATUS, "21"}, {UIG_F_TITLE, "25"}, {UIG_F_TITLE_B, "25B"}};
	for (size_t i = 0; i < sizeof(F) / sizeof(F[0]); i++) {
		for (int da = 32; da <= 256; da += 32) {
			char riga[256];
			int n = 0;
			for (int c = da; c < da + 32 && c <= 256; c++) {
				const unsigned u = c == 256 ? 0x2026u : (unsigned)c;
				const char t[4] = {(char)(u < 0x80 ? u : u < 0x800 ? 0xC0 | u >> 6 : 0xE0 | u >> 12),
				                   (char)(u < 0x80 ? 0 : u < 0x800 ? 0x80 | (u & 63) : 0x80 | (u >> 6 & 63)),
				                   (char)(u < 0x800 ? 0 : 0x80 | (u & 63)), 0};
				n += snprintf(riga + n, sizeof(riga) - (size_t)n, " %d", uig_text_width(uig_font(F[i].font), t));
			}
			DW_LOGI("larghezze %s %d:%s", F[i].nome, da, riga);
		}
	}
}

/* Prova dal PC "guastofinto N [MINUTI]": la finestra di una connessione via Internet non riuscita, con lo stato N */
static void guasto_finto(const char *arg)
{
	dws_state *s = (dws_state *)calloc(1, sizeof(*s));
	if (!s)
		return;
	int n = 0, minuti = 10;
	sscanf(arg, "%d %d", &n, &minuti);
	s->psn.status = (dw_psnc_status)n;
	s->psn.retry_min_s = minuti * 60;
	if (n == 100) { /* il codice di accesso dell'utente PS5 */
		s->psn.status = DW_PSNC_SESSION;
		s->psn.ctrl_ok = true;
		s->psn.err = DW_ERR_UNSUPPORTED;
	}
	psn_fail_message(s);
	free(s);
}

/* Prova dal PC "psnfake [SECONDI]": la finestra di avanzamento via Internet con le fasi
 * finte (niente rete né PS5), O o "back" annullano, "shot NOME" cattura; alla fine la
 * schermata "Chiudo il collegamento" per un secondo. */
static void psn_fake_progress(int secs)
{
	static const dw_psnc_phase seq[] = {DW_PSNC_PH_LOGIN,   DW_PSNC_PH_FIND,       DW_PSNC_PH_PSN,
	                                    DW_PSNC_PH_WAKE,    DW_PSNC_PH_WAKE_AGAIN, DW_PSNC_PH_PUNCH,
	                                    DW_PSNC_PH_REGIST,  DW_PSNC_PH_SESSION,    DW_PSNC_PH_PUNCH_DATA,
	                                    DW_PSNC_PH_STREAM};
	const int n = (int)(sizeof(seq) / sizeof(seq[0]));
	if (secs < 2 || secs > 120)
		secs = 20;
	memset(&G, 0, sizeof(G));
	G.name = "PS5 di prova";
	G.via_psn = true;
	G.t0 = dw_time_ms();
	G.suspend0 = g_suspend_n; /* uno standby annulla la prova come una connessione vera */
	G.resume0 = g_resume_n;
	G.prev_buttons = ~0u;
	touch_ignore(&G.touch);
	g_cancel_pressed = false;
	DW_LOGI("prova: avanzamento via Internet finto per %d s", secs);
	uint64_t span = (uint64_t)secs * 1000;
	while (!G.cancel && !g_quit) {
		uint64_t el = dw_time_ms() - G.t0;
		if (el >= span)
			break;
		G.psn_phase = seq[(int)(el * (uint64_t)n / span)];
		char cmd[128];
		if (comando_pc(cmd, sizeof(cmd))) {
			if (strcmp(cmd, "back") == 0)
				G.cancel = true;
			else if (strncmp(cmd, "shot ", 5) == 0)
				uig_capture(cmd + 5);
			log_done(cmd);
		}
		connecting_input();
		frame(overlay_connecting_psn, NULL);
	}
	uint64_t until = dw_time_ms() + 1000;
	while (dw_time_ms() < until && !g_quit) {
		char cmd[128];
		if (comando_pc(cmd, sizeof(cmd))) {
			if (strncmp(cmd, "shot ", 5) == 0)
				uig_capture(cmd + 5);
			log_done(cmd);
		}
		frame(overlay_psn_closing, NULL);
	}
	toast(TOAST_INFO, G.cancel ? "Prova annullata" : "Prova finita");
	uig_mem_log("dopo l'avanzamento via Internet di prova");
	bool ask = G.power_ask;
	memset(&G, 0, sizeof(G));
	if (ask)
		power_dialog();
}
#endif

/* ------------------------------------------------------------ main */

/* stato della rete ogni 500 ms: cambiamenti nel log con il tempo
 * dall'accensione, log dal PC al primo collegamento (solo sviluppo) */
static void net_poll(void)
{
	static uint64_t next;
	uint64_t now = dw_time_ms();
	if (now < next)
		return;
	next = now + 500;
	int st = -1;
	dwdia_menu_inizio(DWDIA_STATO);
	if (sceNetCtlInetGetState(&st) < 0)
		st = -1;
	dwdia_menu_fine(DWDIA_STATO, st);
	g_wifi_su = st == SCE_NETCTL_STATE_CONNECTED;
	if (!g_wifi_su)
		g_wifi_caduto = true;
	if (st != V.net_state) {
		uint64_t up = (uint64_t)sceKernelGetSystemTimeWide();
		DW_LOGI("wifi: stato %d -> %d a %u,%u s dall'accensione", V.net_state, st, (unsigned)(up / 1000000),
		        (unsigned)(up / 100000 % 10));
		V.net_state = st;
		net_name_refresh(st); /* il nome della rete in alto: solo quando cambia lo stato */
	}
	static uint64_t next_rssi;
	if (st == SCE_NETCTL_STATE_CONNECTED && now >= next_rssi) {
		next_rssi = now + 2000;
		SceNetCtlInfo info;
		dwdia_menu_inizio(DWDIA_SEGNALE);
		V.net_rssi = sceNetCtlInetGetInfo(SCE_NETCTL_INFO_GET_RSSI_PERCENTAGE, &info) >= 0 ? (int)info.rssi_percentage : -1;
		dwdia_menu_fine(DWDIA_SEGNALE, V.net_rssi);
	}
#if DW_STRUMENTI
	if (st == SCE_NETCTL_STATE_CONNECTED && !g_dwl_started) {
		dwl_start(true); /* log e comandi dal PC, eco per dwcli ping (misure del Wi-Fi) */
		g_dwl_started = true;
	}
#endif
}

static bool g_boot_ok_done; /* i primi 30 s sono passati (boot_fail tolto) */
static bool g_riattivato;   /* "Avvio automatico riattivato" da mostrare */

/* 30 s di funzionamento normale: l'avvio automatico è riuscito. Si guarda nel ciclo del menu e nelle attese degli
 * aggiornamenti, che lo tengono fermo: se no chi installa appena aperto Dreamware aspetterebbe un conto che non va avanti */
static void avvio_riuscito(void)
{
	if (g_boot_ok_done || dw_time_us() - V.t0 <= 30000000)
		return;
	g_boot_ok_done = true;
	char bf[16];
	if (marker_read(BOOT_FAIL, bf, sizeof(bf))) {
		sceIoRemove(BOOT_FAIL);
		g_riattivato = atoi(bf) >= 3;
	}
}

/* ------------------------------------------------------------ aggiornamenti OTA
 * Quello che ota_installa.c chiede al client: messaggi, finestra, quando si può e la chiusura. */

static bool g_ota_finestra;             /* una finestra degli aggiornamenti si è appena chiusa: tasti da capo */
#if DW_STRUMENTI
static const char *g_passaggio_cmd;     /* comando dal PC che ha chiesto il passaggio: "# fatto" prima di chiudere */
#endif

static void ota_messaggio(bool avviso, const char *testo)
{
	toast_centro(avviso ? TOAST_WARN : TOAST_OK, testo);
}

static bool ota_finestra(bool illeggibile)
{
	const dialog4_t d = {ott_testo(lng_lingua(), illeggibile ? OTT_T_N_TITOLO : OTT_T_G_TITOLO),
	                     ott_testo(lng_lingua(), illeggibile ? OTT_T_N_1 : OTT_T_G_1),
	                     ott_testo(lng_lingua(), illeggibile ? OTT_T_N_2 : OTT_T_G_2),
	                     NULL,
	                     ott_testo(lng_lingua(), illeggibile ? OTT_T_TOGLI : OTT_T_APRI),
	                     ott_testo(lng_lingua(), OTT_T_PIU_TARDI),
	                     NULL,
	                     false,
	                     NULL,
	                     false};
	g_ota_finestra = true;
	return confirm(&d);
}

/* Il processo non deve chiudersi mentre si scrive un file vero; rinnovo e accesso PSN partono solo da questo
 * thread, quindi dopo il controllo non possono cominciare */
static const char *ota_occupato(bool installazione)
{
	if (g_streaming)
		return ott_testo(lng_lingua(), OTT_T_OCC_PARTITA);
	if (g_registering)
		return ott_testo(lng_lingua(), OTT_T_OCC_REGISTRA);
	if (dwp_refresh_busy() || dwp_login_busy())
		return ott_testo(lng_lingua(), OTT_T_OCC_PSN);
	if (dwota_busy())
		return ott_testo(lng_lingua(), OTT_T_OCC_PROVA);
	if (dwo_rete_occupata()) /* riserva: con la pagina Aggiornamenti aperta non c'è mai un lavoro in corso */
		return ott_testo(lng_lingua(), OTT_T_OCCUPATO_1);
	if (installazione && (!g_boot_ok_done || sceIoGetstat(BOOT_FAIL, &(SceIoStat){0}) >= 0))
		return ott_testo(lng_lingua(), OTT_T_OCC_POCO);
	return NULL;
}

/* Chiusura come all'uscita prima di passare a un altro programma (Wi-Fi, grafica, registro), senza i blocchi del
 * client. boot_fail resta com'è: un passaggio dell'aggiornamento non è un avvio riuscito. */
static void chiudi_per_passaggio(const char *perche)
{
#if DW_STRUMENTI
	if (g_passaggio_cmd)
		log_done(g_passaggio_cmd); /* dwcli finisce bene prima che il collegamento cada */
#endif
	menu_ps_lock(false);
	power_menu_lock(false, true);
	g_quit = true; /* ferma dw_search e dw_power, come all'uscita */
	ota_rete_chiudi(); /* di solito non c'è niente: ota_occupato aspetta già la fine di un controllo automatico */
	wifi_restore_try(perche);
	dwdia_ferma();
	uig_fini();
	dwl_stop(); /* 200 ms per mandare le ultime righe */
}

/* Finestra già composta da ota_testi.h: 1 con X, 2 con O o chiusa come Annulla, 3 con il triangolo. Con un pulsante solo
 * X e O lo premono tutti e due. */
static int finestra_ott(const ott_finestra *f)
{
	const dialog4_t d = {f->titolo, f->riga1, f->riga2[0] ? f->riga2 : NULL, NULL, f->x, f->o[0] ? f->o : NULL, NULL, false,
	                     f->triangolo[0] ? f->triangolo : NULL, !f->o[0]};
	DW_LOGI("ota: finestra \"%s\": %s", f->titolo, f->riga1);
	return choose(&d);
}

/* ---- attese: ricerca (S3), download (S5), prima di installare o di tornare indietro (S6, S7). Le S e le sezioni sono
 * quelle di piano_tappa6.md. */

typedef struct {
	char titolo[64], riga[128];
	bool barra;            /* S5: finestra più alta, con la barra e una riga sotto */
	uint32_t pieno;        /* 0..DW_OTA_BARRA_PIENA */
	char sotto[64];
	bool pulsante, spento; /* "Annulla" c'è; c'è ma non risponde più */
	bool annulla, spegni;  /* chiesti dall'utente: O, tocco, tasto di accensione tenuto; spegni solo con l'ultimo */
	uint64_t t0;
	unsigned prev;
	touch_t dito;
	bool premuto;
#if DW_BUILD_SVILUPPO
	bool risposta; /* "ok", "back" o "tri" dal PC: lo guarda solo aggfinto, per chiudere */
#endif
} attesa_t;

/* titolo: OTT_T_*, con la sua versione (NULL = non ne vuole) */
static void attesa_inizia(attesa_t *a, int titolo, const char *versione)
{
	memset(a, 0, sizeof(*a));
	ott_componi(a->titolo, sizeof(a->titolo), lng_lingua(), titolo, versione, NULL, 0, 0);
	a->pulsante = true;
	a->t0 = dw_time_ms();
	a->prev = ~0u; /* il tasto appena premuto non conta, né il dito */
	touch_ignore(&a->dito);
}

/* S5 nella finestra della barra (più in alto: titolo, barra, riga sotto), le altre in quella delle attese */
static int attesa_fin(const attesa_t *a) { return a->barra ? DW_FIN_BARRA : DW_FIN_ATTESA; }

static void overlay_attesa(void *arg)
{
	const attesa_t *a = (const attesa_t *)arg;
	if (a->barra) {
		fnt_face *fb = uig_font(UIG_F_BIG), *fs = uig_font(UIG_F_SUB);
		const dw_rett r = dw_fin_rett(DW_FIN_BARRA);
		draw_window(r.x, r.y, r.w, r.h);
		uig_text(fb, (UIG_W - uig_text_width(fb, a->titolo)) / 2, r.y + DW_FIN[DW_FIN_BARRA].titolo, a->titolo, WHITE, 255);
		uig_text(fs, (UIG_W - uig_text_width(fs, a->riga)) / 2, r.y + DW_FIN[DW_FIN_BARRA].riga1, a->riga, SUBTLE, 235);
		/* come i segmenti di Luminosità; mai i colori "button" e "bar": in Grigio PS1 sono lo stesso grigio */
		const int pieno = BR_W * (int)a->pieno / (int)DW_OTA_BARRA_PIENA;
		uig_tondo(BR_X, BR_Y, BR_W, BR_H, DW_R_SEG, SUBTLE, 60);
		if (pieno > 0)
			uig_tondo(BR_X, BR_Y, pieno, BR_H, DW_R_SEG, WHITE, 255);
		uig_text(fs, (UIG_W - uig_text_width(fs, a->sotto)) / 2, r.y + DW_BARRA_SOTTO, a->sotto, SUBTLE, 235);
	} else {
		draw_dialog(a->titolo, a->riga, NULL);
	}
	if (a->pulsante) {
		const dw_rett b = dw_fin_pulsante(attesa_fin(a), 1, 0);
		draw_button_a(b.x, b.y, b.w, b.h, UIG_ICON_BTN_CIRCLE, ott_testo(lng_lingua(), OTT_T_ANNULLA), a->premuto,
		              a->spento ? BTN_SPENTO : 255);
	}
}

/* Un giro: disegno, "Annulla" con O e con il tocco, schermata di blocco, tasto di accensione tenuto, comandi dal PC.
 * Schema di connecting_input, ma dietro il blocco non si annulla niente alla cieca. Le attese possono durare minuti e il
 * ciclo del menu intanto è fermo: quello che fa a ogni giro per la rete, per i primi 30 s e per i risvegli si fa qui (un
 * risveglio lasciato in sospeso rimetterebbe il blocco alla fine, dopo che l'utente ha già sbloccato). */
static void attesa_giro(attesa_t *a)
{
	net_poll();
	avvio_riuscito();
	const bool bloccato = V.lock; /* il dito che sblocca non vale per "Annulla" */
	lock_take_pending();
	lock_on_resume();
	wait_lock_input();
	const uint64_t ora = dw_time_ms();
	SceCtrlData pad;
	unsigned b = sceCtrlPeekBufferPositive(0, &pad, 1) >= 0 ? pad.buttons : 0;
	unsigned pressed = b & ~a->prev;
	a->prev = b;
	const bool risponde = a->pulsante && !a->spento;
	bool no = false;
	a->premuto = false;
	if (!risponde || bloccato || V.lock || (V.unlock_ms && ora - V.unlock_ms < UNLOCK_GUARD_MS)) {
		touch_ignore(&a->dito);
	} else {
		int ev = touch_update(&a->dito);
		if (ev == TG_PRESS && (ora - a->t0 < 350 || tocco_ripetuto(&a->dito))) { /* il secondo tocco di un doppio tocco */
			a->dito.ignore = true;
			ev = TG_NONE;
		}
		const dw_rett zb = dw_fin_pulsante_zona(attesa_fin(a), 1, 0);
		const bool sopra = dw_dentro(zb, a->dito.x, a->dito.y);
		a->premuto = a->dito.down && !a->dito.ignore && sopra;
		no = (pressed & SCE_CTRL_CIRCLE) || ((ev == TG_TAP || ev == TG_END) && sopra && dw_dentro(zb, a->dito.x0, a->dito.y0));
	}
#if DW_STRUMENTI
	char cmd[128];
	if (comando_pc(cmd, sizeof(cmd))) {
		if (strcmp(cmd, "back") == 0)
			no = no || risponde;
		else if (strncmp(cmd, "shot ", 5) == 0)
			uig_capture(cmd + 5);
		a->risposta = a->risposta || strcmp(cmd, "ok") == 0 || strcmp(cmd, "back") == 0 || strcmp(cmd, "tri") == 0;
		log_done(cmd);
	}
#endif
	if (no) {
		a->annulla = true;
		a->premuto = false;
		uisnd_play(UISND_BACK);
	}
	if (take_power_hold()) /* prima finisce quello che si aspetta, poi "Spegnere la PSVITA?" */
		a->annulla = a->spegni = true;
	frame(overlay_attesa, a);
}

/* S6 e S7 prima di un lavoro che tiene fermo lo schermo 1-3 s: due fotogrammi, così la scritta c'è di sicuro */
static void attesa_ferma(int titolo, const char *versione)
{
	attesa_t a;
	attesa_inizia(&a, titolo, versione);
	a.pulsante = false;
	ott_componi(a.riga, sizeof(a.riga), lng_lingua(), OTT_T_NON_SPEGNERE, NULL, NULL, 0, 0);
	for (int i = 0; i < 2; i++)
		frame(overlay_attesa, &a);
}

#if DW_BUILD_SVILUPPO
static bool g_ota_dal_pc; /* "otaprova installa": si va avanti senza la pagina */
#endif

/* La pagina "Aggiornamento delicato": 1 = "Ho capito", che si accende dopo attesa_s secondi; 2 = "Più tardi" */
static int finestra_delicata(bool dwps, bool dwboot, unsigned attesa_s)
{
	ott_paragrafo p[OTT_DELICATA_MAX];
	testo_t t;
	memset(&t, 0, sizeof(t));
	t.titolo = ott_testo(lng_lingua(), OTT_T_DEL_TITOLO);
	t.p = p;
	t.n = ott_delicata(p, lng_lingua(), dwps, dwboot);
	t.x = ott_testo(lng_lingua(), OTT_T_DEL_CAPITO);
	t.o = ott_testo(lng_lingua(), OTT_T_DEL_TARDI);
	return finestra_testo(&t, attesa_s);
}

/* Gancio di dwo_installa: l'aggiornamento cambia il tasto PS (dwps), l'apertura all'accensione (dwboot) o tutti e due: si
 * va avanti? La pagina "Aggiornamento delicato" sta tutta qui, quindi non c'è un altro punto che possa decidere diverso.
 * Più tardi, standby e tasto di accensione tenuto valgono no, e il pacchetto resta pronto. */
static bool ota_delicato(bool dwps, bool dwboot, const char *versione)
{
	(void)versione;
#if DW_BUILD_SVILUPPO
	if (g_ota_dal_pc)
		return true;
#endif
	if (finestra_delicata(dwps, dwboot, OTT_DELICATA_ATTESA_S) != 1)
		return false;
	attesa_ferma(OTT_T_PREPARO, NULL);
	return !lock_up(); /* standby arrivato proprio adesso */
}

/* ---- la pagina Dreamware > Aggiornamenti */

typedef enum {
	PG_CHIUDI = 0,
	PG_STATO,    /* S2: si rilegge lo stato e si apre la sua finestra */
	PG_CERCA,    /* S3 */
	PG_NOVITA,   /* S4 */
	PG_SCARICA,  /* S5 */
	PG_AVVISO,   /* un messaggio della sezione 7 */
	PG_INSTALLA, /* S6 */
	PG_TORNA,    /* S7 */
} pg_passo;

static struct {
	dwo_rete_esito cerca;    /* l'ultima ricerca riuscita: le novità e cosa scaricare; cerca.m vale solo a pagina aperta */
	uint64_t spazio;         /* byte liberi che servono al download */
	dw_ota_avviso avviso;    /* per PG_AVVISO, come i due sotto */
	uint64_t servono, liberi;
	char precedente[6];      /* la versione P, "" = non c'è */
	bool riavvio;            /* tornando a P la PSVITA si riavvia */
	bool perde;              /* P non legge i dati cifrati: PS5 e accesso PSN da rifare */
	bool spegni;             /* tasto di accensione tenuto: chiusa la pagina, "Spegnere la PSVITA?" */
	pg_passo dopo;           /* da mostrare dopo lo sblocco (ciclo del menu); PG_CHIUDI = niente */
} PG;

static pg_passo pg_avviso(dw_ota_avviso a, uint64_t servono, uint64_t liberi)
{
	/* il server non risponde o non è lui: forse è la pagina di accesso della rete */
	if ((a == DW_OTA_AV_SERVER || a == DW_OTA_AV_CONNESSIONE) && finestra_accesso(TXT(TX_CONNESSIONE_NON_RIUSCITA)))
		return PG_CHIUDI;
	PG.avviso = a;
	PG.servono = servono;
	PG.liberi = liberi;
	/* la schermata B2. Non DW_OTA_AV_REINSTALLA, che ha i testi di L: in prova rileggendo lo stato si tornerebbe a F, e
	 * "Torna alla P" sembrerebbe non fare niente */
	if (a == DW_OTA_AV_GIA_RECENTE)
		return PG_STATO;
	return a == DW_OTA_AV_NESSUNO ? PG_CHIUDI : PG_AVVISO;
}

/* perché no di dwo_installa, dwo_ripristina o dwo_condizioni */
static pg_passo pg_perche_no(void)
{
	const dwo_esito *e = dwo_esito_ultimo();
	return pg_avviso(e->avviso, e->servono, e->liberi);
}

/* L'utente ha questa versione davanti agli occhi: il messaggio al centro non serve più. r appena letto da ricorda.txt. */
static void pg_vista(dw_ota_ricorda *r, uint32_t serie)
{
	if (r->avvisata >= serie)
		return;
	r->avvisata = serie;
	dwo_ricorda_salva(r);
}

/* Prima di leggere lo stato: un controllo automatico in corso si ferma e il suo esito si butta, così con la pagina aperta
 * non c'è un altro lavoro di rete e la serie vista non cambia mentre si legge "pronta". Di solito sono 5 ms: la finestra
 * si vede solo se il DNS non risponde (fino a circa 4 s). */
static void pg_rete_via(void)
{
	attesa_t a;
	attesa_inizia(&a, OTT_T_AGGIORNAMENTI, NULL);
	a.spento = true;
	dwo_rete_ferma();
	while (!g_quit && dwo_rete_occupata()) {
		if (dw_time_ms() - a.t0 < 100) {
			sceKernelDelayThread(5000);
			continue;
		}
		ott_attesa(a.riga, sizeof(a.riga), lng_lingua(), OTT_T_ASPETTA, (unsigned)(dw_time_ms() / 400));
		attesa_giro(&a);
	}
	PG.spegni = a.spegni;
	dwo_rete_libera();
}

/* Le righe che si muovono in S3 e S5. partito = false: si aspetta ancora la fine di un accesso PSN */
static void rete_righe(attesa_t *a, const dwo_rete_avanti *s, bool partito)
{
	const unsigned passo = (unsigned)(dw_time_ms() / 400);
	char *riga = a->barra ? a->sotto : a->riga;
	const size_t cap = a->barra ? sizeof(a->sotto) : sizeof(a->riga);
	if (a->barra) {
		a->pieno = s->barra;
		a->riga[0] = '\0';
		if (s->n_file)
			ott_download(a->riga, sizeof(a->riga), lng_lingua(), s->byte, s->byte_tutti, (int)(s->file ? s->file : 1), (int)s->n_file);
	}
	if (a->annulla)
		ott_attesa(riga, cap, lng_lingua(), OTT_T_ANNULLO, passo);
	else if (!a->barra)
		ott_attesa(riga, cap, lng_lingua(), OTT_T_CERCO, passo);
	else if (!partito)
		ott_attesa(riga, cap, lng_lingua(), OTT_T_ASPETTA, passo);
	else if (s->fase == DWO_RETE_F_CONTROLLO)
		ott_attesa(riga, cap, lng_lingua(), OTT_T_SCARICO_CONTROLLO, passo);
	else if (s->fase == DWO_RETE_F_RIPROVO)
		ott_componi(riga, cap, lng_lingua(), OTT_T_SCARICO_RIPROVO, NULL, NULL, (int)s->riprova, (int)DWO_RETE_RIPROVE);
	else
		ott_tempo(riga, cap, lng_lingua(), s->secondi);
}

typedef enum {
	RF_ESITO = 0, /* finito, o fermato: l'esito c'è */
	RF_MAI,       /* annullato prima di partire */
	RF_NO,        /* dwo_rete_avvia ha detto di no */
} rete_fine;

/* S3 e S5: un lavoro di ota_rete.h con la sua finestra, fino alla fine del thread (dopo "Annulla" di solito 5 ms). Il nome
 * è obbligato: core/tests/test_ota_rete.c controlla che dwo_rete_avvia parta solo da qui e dal ciclo del menu. */
static rete_fine ota_rete_finestra(dwo_rete_lavoro lavoro, dwo_rete_esito *e, bool *annullata)
{
	const bool scarica = lavoro == DWO_RETE_SCARICA;
	attesa_t a;
	attesa_inizia(&a, scarica ? OTT_T_SCARICO : OTT_T_AGGIORNAMENTI, scarica ? PG.cerca.versione : NULL);
	a.barra = scarica;
	uint64_t sveglia = 0;
	bool partito = false;
	rete_fine fine = RF_ESITO;
	while (!g_quit) {
		dwo_rete_avanti s;
		memset(&s, 0, sizeof(s));
		if (!partito && a.annulla) {
			fine = RF_MAI;
			break;
		}
		if (!partito && !dwp_refresh_busy() && !dwp_login_busy()) { /* mai due TLS insieme */
			if (!dwo_rete_avvia(lavoro)) {
				fine = RF_NO;
				break;
			}
			partito = true;
		}
		if (partito) {
			if (!dwo_rete_occupata())
				break;
			if (a.annulla)
				dwo_rete_ferma();
			dwo_rete_stato(&s);
		}
		a.spento = a.annulla;
		rete_righe(&a, &s, partito);
		if (scarica && dw_time_ms() >= sveglia) { /* niente standby automatico, come in partita */
			sceKernelPowerTick(SCE_KERNEL_POWER_TICK_DISABLE_AUTO_SUSPEND);
			sveglia = dw_time_ms() + 1000;
		}
		attesa_giro(&a);
	}
	PG.spegni = a.spegni;
	*annullata = a.annulla;
	if (fine == RF_ESITO && !dwo_rete_prendi(e))
		fine = RF_NO;
	return fine;
}

/* S2 */
static pg_passo pg_stato(void)
{
	dw_ota_ricorda r;
	dw_ota_disco d;
	ott_finestra f;
	dwo_rete_libera(); /* quello che c'era da scaricare è arrivato, o si ricomincia dalla ricerca */
	dwo_ricorda_leggi(&r);
	if (!dwo_situazione(&d, &r, true))
		return pg_avviso(DW_OTA_AV_MEMORIA, 0, 0);
	const dw_ota_scelta s = dw_ota_scegli(&d);
	if (s.togli_pacchetto)
		dwo_pacchetto_togli();
	if (s.schermata == DW_OTA_SC_NON_FINITO || s.schermata == DW_OTA_SC_ILLEGGIBILE) {
		dwo_continua(); /* apre lei la sua finestra (ota_finestra); il seguito lo fa dwo_passo_menu */
		return PG_CHIUDI;
	}
	dwo_precedente(PG.precedente, sizeof(PG.precedente), &PG.riavvio, &PG.perde);
	if (s.pallino)
		pg_vista(&r, s.serie);
	ott_schermata(&f, lng_lingua(), &s, DW_VERSIONE, PG.precedente);
	const int c = finestra_ott(&f);
	if (c == 3)
		return PG_TORNA;
	if (c != 1)
		return PG_CHIUDI;
	switch (s.x) {
	case DW_OTA_P_CERCA:
	case DW_OTA_P_AGGIORNA:
	case DW_OTA_P_RIPRENDI:
	case DW_OTA_P_RIMETTI:
		return PG_CERCA;
	case DW_OTA_P_RIPROVA: /* M cerca di nuovo, I2 riprova la chiusura: fra 5 s il messaggio di dwo_passo_menu */
		if (s.schermata != DW_OTA_SC_CHIUSURA_FERMA)
			return PG_CERCA;
		dwo_continua();
		return PG_CHIUDI;
	case DW_OTA_P_INSTALLA:
		return PG_INSTALLA;
	default:
		return PG_CHIUDI;
	}
}

static bool pg_wifi(void)
{
	net_poll(); /* con una finestra aperta il ciclo del menu non guarda la rete */
	return V.net_state == SCE_NETCTL_STATE_CONNECTED;
}

/* S3 */
static pg_passo pg_cerca(void)
{
	if (!dwo_rete_possibile()) { /* build senza canale, ma una versione tolta da riprovare: la schermata A */
		ott_finestra f;
		dw_ota_scelta s;
		memset(&s, 0, sizeof(s));
		s.schermata = DW_OTA_SC_SENZA_CANALE;
		s.x = DW_OTA_P_HO_CAPITO;
		ott_schermata(&f, lng_lingua(), &s, DW_VERSIONE, "");
		finestra_ott(&f);
		return PG_CHIUDI;
	}
	if (!pg_wifi())
		return pg_avviso(DW_OTA_AV_WIFI, 0, 0);
	if (!dwo_scarico_libero()) /* R8 */
		return pg_avviso(DW_OTA_AV_OCCUPATO, 0, 0);
	dwo_rete_esito e;
	bool annullata;
	const rete_fine fine = ota_rete_finestra(DWO_RETE_CERCA_FILE, &e, &annullata);
	if (fine != RF_ESITO)
		return fine == RF_MAI ? PG_CHIUDI : pg_avviso(DW_OTA_AV_OCCUPATO, 0, 0);
	/* quello che si è trovato si ricorda anche se l'utente ha annullato nel frattempo */
	dw_ota_ricorda r;
	dwo_ricorda_leggi(&r);
	const bool salvato = !dw_ota_ricorda_cercato(&r, e.verifica, e.serie, e.versione, dw_clock_now_unix()) ||
	                     dwo_ricorda_salva(&r);
	if (annullata)
		return PG_CHIUDI;
	const dw_ota_avviso av = dwo_rete_avviso(&e);
	if (av == DW_OTA_AV_A_MANO)
		pg_vista(&r, e.serie); /* anche questa finestra dice che c'è */
	if (av != DW_OTA_AV_NESSUNO || e.fine != DWO_RETE_FATTO) {
		const pg_passo p = pg_avviso(av, 0, 0);
		return salvato ? p : PG_AVVISO; /* rileggendo lo stato non si saprebbe di aver cercato */
	}
	if (e.n_file == 0) /* un rilascio vero cambia sempre versione.txt */
		return pg_avviso(DW_OTA_AV_NIENTE_DI_NUOVO, 0, 0);
	PG.cerca = e;
	PG.spazio = e.spazio;
	return PG_NOVITA;
}

/* S4, la finestra: 1 = scarica */
static int finestra_novita(const dwo_rete_esito *e)
{
	ott_paragrafo p[DW_OTA_NOTE_MAX + 3];
	testo_t t;
	ott_finestra f;
	memset(&t, 0, sizeof(t));
	memset(p, 0, sizeof(p));
	t.p = p;
	/* in inglese le note inglesi; se mancano quelle italiane, e una riga lo dice */
	const bool inglesi = lng_lingua() != DWT_IT && e->m->n_nota_en > 0;
	const size_t n_note = inglesi ? e->m->n_nota_en : e->m->n_nota_it;
	if (lng_lingua() != DWT_IT && !inglesi && n_note > 0)
		p[t.n++].testo = TXT(TX_NOVITA_SCRITTE_SOLO_IN_ITALIANO);
	for (size_t i = 0; i < n_note && i < DW_OTA_NOTE_MAX; i++)
		p[t.n++].testo = inglesi ? e->m->nota_en[i] : e->m->nota_it[i];
	if (t.n == 0)
		p[t.n++].testo = ott_testo(lng_lingua(), OTT_T_NOVITA_VUOTE);
	const int note = t.n;
	if (e->ritirata)
		p[t.n++].testo = ott_testo(lng_lingua(), OTT_T_NOVITA_RITIRATA);
	if (e->plugin)
		p[t.n++].testo = ott_testo(lng_lingua(), OTT_T_NOVITA_DELICATA);
	t.avvisi = t.n - note;
	if (t.avvisi)
		p[note].stacco = true;
	ott_novita(&f, lng_lingua(), e->versione, DW_VERSIONE, e->byte, e->a_meta);
	t.titolo = f.titolo;
	t.riga = f.riga1;
	t.x = f.x;
	t.o = f.o;
	return finestra_testo(&t, 0);
}

static pg_passo pg_novita(void)
{
	dw_ota_ricorda r;
	dwo_ricorda_leggi(&r);
	pg_vista(&r, PG.cerca.serie);
	return finestra_novita(&PG.cerca) == 1 ? PG_SCARICA : PG_CHIUDI;
}

/* S5 */
static pg_passo pg_scarica(void)
{
	if (!pg_wifi())
		return pg_avviso(DW_OTA_AV_WIFI, 0, 0);
	if (!dwo_condizioni(PG.spazio)) /* le stesse dell'installazione: non si scarica per niente */
		return pg_perche_no();
	dwo_rete_esito e;
	bool annullata;
	const rete_fine fine = ota_rete_finestra(DWO_RETE_SCARICA, &e, &annullata);
	if (fine != RF_ESITO)
		return fine == RF_MAI ? PG_CHIUDI : PG_CERCA; /* il manifesto non c'è più (finestra mostrata dopo uno sblocco) */
	PG.spazio = e.spazio;
	if (e.fine == DWO_RETE_FATTO)
		return PG_STATO; /* "La X.Y è pronta da installare" */
	if (annullata || e.fine == DWO_RETE_FERMATO) {
		toast_centro(TOAST_INFO, ott_testo(lng_lingua(), OTT_T_MSG_ANNULLATO));
		return PG_CHIUDI;
	}
	return pg_avviso(dwo_rete_avviso(&e), 0, 0);
}

/* Sezione 7 */
static pg_passo pg_messaggio(void)
{
	ott_finestra f;
	if (!ott_avviso(&f, lng_lingua(), PG.avviso, DW_VERSIONE, PG.servono, PG.liberi))
		return PG_CHIUDI;
	const bool si = finestra_ott(&f) == 1;
	switch (PG.avviso) {
	case DW_OTA_AV_INTERROTTO:
	case DW_OTA_AV_FILE_ROVINATO:
		return si ? PG_SCARICA : PG_CHIUDI; /* lo stesso manifesto, senza cercare di nuovo */
	case DW_OTA_AV_RISCARICA:
		return si ? PG_CERCA : PG_CHIUDI;
	case DW_OTA_AV_NON_RIUSCITO: /* un pulsante solo, quindi anche con O */
		return PG_STATO; /* del pacchetto può mancare qualche file: si rivede cosa resta */
	default:
		return PG_CHIUDI;
	}
}

/* Prima di S6 e S7: aspetta che Dreamware si possa chiudere, al massimo 60 s: un accesso PSN o una registrazione finiti e,
 * solo per installare, i primi 30 s passati. Uno standby annulla, come nelle finestre: al risveglio non si deve chiudere
 * tutto da dietro la schermata di blocco. true = adesso si può; false = in *no cosa fare. */
static bool pg_libero(bool installazione, int titolo, const char *versione, pg_passo *no)
{
	attesa_t a;
	attesa_inizia(&a, titolo, versione);
	const unsigned suspend0 = g_suspend_n, resume0 = g_resume_n;
	*no = PG_CHIUDI;
	while (!g_quit && ota_occupato(installazione)) {
		if (dw_time_ms() - a.t0 > 60000) {
			*no = pg_avviso(DW_OTA_AV_OCCUPATO, 0, 0);
			return false;
		}
		ott_attesa(a.riga, sizeof(a.riga), lng_lingua(), OTT_T_ASPETTA, (unsigned)(dw_time_ms() / 400));
		attesa_giro(&a);
		if (a.annulla || V.lock || standby_since(suspend0, resume0)) {
			PG.spegni = a.spegni;
			return false;
		}
	}
	attesa_ferma(titolo, versione);
	return !g_quit && !standby_since(suspend0, resume0);
}

/* S6: sempre in quest'ordine (6.1). Pronto il passaggio non torna; se non riesce il messaggio lo dà dwo_passo_menu. */
static pg_passo pg_installa(void)
{
	pg_passo no;
	if (!pg_libero(true, OTT_T_PREPARO, NULL, &no))
		return no;
	if (!dwo_installa(NULL, 0)) /* con un plugin che cambia apre anche l'avviso delicato (ota_delicato) */
		return pg_perche_no();
	dwo_passa(DW_OI_MODO_INSTALLA, DW_OI_CAUSA_NESSUNA);
	return PG_CHIUDI;
}

/* S7 */
static pg_passo pg_torna(void)
{
	ott_finestra f;
	pg_passo no;
	ott_ritorno(&f, lng_lingua(), PG.precedente, PG.riavvio, PG.perde);
	if (finestra_ott(&f) != 1)
		return PG_CHIUDI;
	if (!pg_libero(false, OTT_T_TORNO, PG.precedente, &no))
		return no;
	if (!dwo_ripristina(NULL, 0))
		return pg_perche_no();
	dwo_passa(DW_OI_MODO_RIPRISTINA, DW_OI_CAUSA_MANO);
	return PG_CHIUDI;
}

/* Tutta la pagina, da un passo alla chiusura. Solo dal ciclo del menu (activate e "dopo lo sblocco"), mai in partita. Fuori
 * da qui non resta niente: né un lavoro di rete né il suo manifesto. */
static void ota_pagina(pg_passo p)
{
	const bool mia = !dwota_busy(); /* solo sviluppo: la rete degli aggiornamenti la sta usando una prova */
	toast_centro_basta();
	PG.dopo = PG_CHIUDI;
	PG.spegni = false;
	if (mia)
		pg_rete_via();
	else
		p = pg_avviso(DW_OTA_AV_OCCUPATO, 0, 0);
	while (p != PG_CHIUDI && !PG.spegni && !g_quit) {
		if (lock_up()) {
			/* finito dietro la schermata di blocco: la finestra si chiuderebbe da sola senza che nessuno la veda. La mostra
			 * il ciclo del menu dopo lo sblocco; al posto delle novità "È disponibile la X.Y" */
			PG.dopo = p == PG_AVVISO ? PG_AVVISO : PG_STATO;
			DW_LOGI("ota: pagina: il seguito dopo lo sblocco (schermata di blocco)");
			break;
		}
		switch (p) {
		case PG_STATO: p = pg_stato(); break;
		case PG_CERCA: p = pg_cerca(); break;
		case PG_NOVITA: p = pg_novita(); break;
		case PG_SCARICA: p = pg_scarica(); break;
		case PG_AVVISO: p = pg_messaggio(); break;
		case PG_INSTALLA: p = pg_installa(); break;
		case PG_TORNA: p = pg_torna(); break;
		case PG_CHIUDI: break;
		}
	}
	if (mia)
		dwo_rete_libera();
	ota_voce_rileggi();
	uig_mem_log("dopo la pagina Aggiornamenti");
	if (PG.spegni) {
		PG.spegni = false;
		power_dialog();
	}
}

static void ota_pagina_apri(void) { ota_pagina(PG_STATO); }

/* ---- controllo automatico (piano_tappa6.md, sezione 4): una volta al giorno, solo nel menu. A schermo, se non c'è niente
 * di nuovo o se non riesce, non mostra niente: lo dice solo il registro. */

static struct {
	dw_ota_auto giro;  /* il minuto di menu e Wi-Fi di fila */
	bool mio;          /* il lavoro di ota_rete.h in corso, o appena finito, l'ha avviato lui */
	unsigned risvegli; /* g_resume_n quando è partito */
	bool ritirata;     /* ultima ricerca: la versione installata è fra quelle ritirate */
	uint32_t detta;    /* serie annunciata da quando Dreamware è aperto: se ricorda.txt non si salva non si ripete */
#if DW_BUILD_SVILUPPO
	bool subito;       /* prove: parte al prossimo giro, senza guardare le condizioni */
#endif
} AU;

/* Il lavoro è finito: quello che ha trovato si ricorda. */
static void ota_auto_esito(void)
{
	dwo_rete_esito e;
	AU.mio = false;
	if (!dwo_rete_prendi(&e)) { /* l'ha buttato la pagina o una partita: si rifà fra un minuto di menu */
		DW_LOGI("ota: controllo automatico: lasciato a metà");
		return;
	}
	dw_ota_ricorda r;
	dwo_ricorda_leggi(&r);
	const bool cercato = dw_ota_ricorda_cercato(&r, e.verifica, e.serie, e.versione, dw_clock_now_unix());
	const bool salvato = cercato && dwo_ricorda_salva(&r);
	if (cercato)
		AU.ritirata = e.ritirata;
	/* Non riuscito (o non salvato: se no ricomincerebbe ogni minuto): basta fino al prossimo risveglio. Fermato apposta, o
	 * caduto con uno standby, non conta */
	if (!salvato && e.fine != DWO_RETE_FERMATO && AU.risvegli == g_resume_n)
		AU.giro.fallito = true;
	dwo_rete_libera();
	DW_LOGI("ota: controllo automatico: %s", e.fine == DWO_RETE_FERMATO       ? "fermato"
	                                         : !cercato                       ? "non riuscito"
	                                         : !salvato                       ? "riuscito, ma ricorda.txt non salvato"
	                                         : r.trovata > (uint32_t)DW_SERIE ? "c'è una versione nuova"
	                                                                          : "niente di nuovo");
	ota_voce_rileggi(); /* sottotitolo e pallino, subito */
}

/* La versione trovata si annuncia una volta sola per serie, quando il messaggio si può leggere e solo se è proprio quella
 * di cui parla la pagina */
static void ota_auto_annuncia(bool appena_sbloccato)
{
	if (!S.ota_auto || !dw_ota_da_annunciare(&VO.ricorda, DW_SERIE) || VO.ricorda.trovata != VO.serie || VO.serie == AU.detta)
		return;
	if (lock_up() || appena_sbloccato || PG.dopo != PG_CHIUDI || T.cur.text[0] || T.dopo.text[0] || g_riattivato ||
	    dwo_messaggio_in_arrivo())
		return;
	char t[128];
	ott_componi(t, sizeof(t), lng_lingua(), AU.ritirata ? OTT_T_MSG_RITIRATA : OTT_T_MSG_DISPONIBILE,
	            AU.ritirata ? DW_VERSIONE : VO.ricorda.versione, NULL, 0, 0);
	AU.detta = VO.serie;
	dw_ota_ricorda r;
	dwo_ricorda_leggi(&r);
	pg_vista(&r, AU.detta); /* prima la scrittura, poi l'animazione del messaggio */
	ota_voce_rileggi();
	toast_centro(AU.ritirata ? TOAST_WARN : TOAST_INFO, t);
}

/* A ogni giro del ciclo del menu, e solo lì: una partita, una finestra e le Impostazioni lo fermano da sole. Il nome è
 * obbligato (core/tests/test_ota_rete.c). Di solito sono pochi confronti in memoria. */
static void ota_auto_passo(bool appena_sbloccato)
{
	if (!dwo_rete_possibile() || dwota_busy()) /* schermata A; solo sviluppo: la rete è di una prova */
		return;
	if (AU.mio) {
		if (AU.risvegli != g_resume_n) /* uno standby: quella connessione è caduta, e il rinnovo PSN aspetta lei */
			dwo_rete_ferma();
		if (!dwo_rete_occupata())
			ota_auto_esito();
		return;
	}
	static int64_t compilata;
	if (!compilata)
		compilata = dw_build_date_unix(__DATE__);
	const int64_t ora = dw_clock_now_unix();
	const dw_ota_auto_in in = {
	    .ora_us = dw_time_us(),
	    .risvegli = g_resume_n,
	    .acceso = S.ota_auto,
	    .canale = true,
	    .wifi = V.net_state == SCE_NETCTL_STATE_CONNECTED,
	    .avviato = g_boot_ok_done,
	    .ora_ok = dw_clock_plausible(ora, compilata),
	    /* mai due TLS insieme; e prima si vede la finestra rimandata dalla schermata di blocco */
	    .occupato = g_psn_refresh_wanted || dwp_refresh_busy() || dwp_login_busy() || PG.dopo != PG_CHIUDI,
	    .ora = ora,
	    .controllo = VO.ricorda.controllo,
	};
	bool parte = dw_ota_auto_giro(&AU.giro, &in) && dwo_scarico_libero(); /* R8 legge la scheda: solo quando è il momento */
#if DW_BUILD_SVILUPPO
	parte = parte || AU.subito;
	AU.subito = false;
#endif
	if (parte && dwo_rete_avvia(DWO_RETE_CERCA)) {
		AU.mio = true;
		AU.risvegli = g_resume_n;
		DW_LOGI("ota: controllo automatico: partito");
		return;
	}
	ota_auto_annuncia(appena_sbloccato);
}

/* Dreamware > Tasto PS (S9): dwps è stato saltato perché l'ultima volta il suo caricamento non è mai tornato. Tolto il
 * segno si rifà lo stesso giro dell'avvio, qui nel menu; se blocca ancora la PSVITA alla prossima apertura si salta di
 * nuovo. */
static void ps_riprova(void)
{
	ott_finestra f;
	ott_tasto_ps(&f, lng_lingua());
	if (finestra_ott(&f) != 1)
		return;
	DW_LOGI("tasto PS: si riprova il plugin dwps, chiesto dall'utente");
	sceIoRemove(DWPS_PENDING);
	g_ps_plugin_blocked = false;
	ps_plugin_load(); /* se il segno non si è tolto lo salta ancora, e la voce resta */
	toast(g_ps_plugin ? TOAST_OK : TOAST_WARN, ott_testo(lng_lingua(), g_ps_plugin ? OTT_T_PS_BENE : OTT_T_PS_MALE));
}

/* ---- Dreamware > Blocco della PSVITA (plugins/dwboot/dwboot_blocco.h): quello di Sony lo toglie dwboot a ogni accensione, senza
 * chiedere. Qui solo il caso in cui ha smesso di provarci. */
static void blocco_leggi(void)
{
	char t[4096]; /* la riga è fra le prime del registro */
	g_blocco = DW_BLOCCO_IGNOTO;
	if (dwo_dwboot_acceso() && marker_read(DATA_DIR "/dwboot.log", t, sizeof(t)))
		g_blocco = dw_blocco_dal_registro(t);
	g_blocco_aspetta = ott_blocco_aspetta(g_blocco, sceIoGetstat(DW_BLOCCO_PROVE, &(SceIoStat){0}) >= 0);
}

static void blocco_menu(void)
{
	ott_finestra f;
	if (!g_blocco_aspetta) {
		ott_blocco(&f, lng_lingua(), OTT_BL_RIPROVA);
		if (finestra_ott(&f) != 1)
			return;
		DW_LOGI("ui: blocco della PSVITA: si riprova, chiesto dall'utente");
		sceIoRemove(DW_BLOCCO_PROVE);
		blocco_leggi();
	}
	ott_blocco(&f, lng_lingua(), OTT_BL_FATTO);
	if (finestra_ott(&f) == 1)
		do_reboot();
}

/* ---- dati salvati (segreti.h): quelli che non si aprono, e Dreamware > Cancella i miei dati */

/* "Togli i dati", con la seconda conferma. ps5 = le registrazioni che non si apriranno più; se no l'accesso PSN (esito) */
static void dati_togli(bool ps5, sgr_esito esito)
{
	ott_finestra f;
	sgt_finestra(&f, lng_lingua(), SGT_F_TOGLI);
	if (finestra_ott(&f) != 1)
		return;
	bool ok = true;
	if (ps5) {
		int restano = 0;
		for (int i = 0; i < SD.n_rotte; i++)
			if (!sgr_togli_se(DW_SIG_REGISTRAZIONE, SD.rotte[i], SGR_ROVINATO) &&
			    !sgr_togli_se(DW_SIG_REGISTRAZIONE, SD.rotte[i], SGR_CHIAVE_PERSA))
				memmove(SD.rotte[restano++], SD.rotte[i], sizeof(SD.rotte[i]));
		SD.n_rotte = restano;
		ok = restano == 0;
	} else if (esito == SGR_MANCA) {
		ok = sgr_togli_altri();
	} else {
		ok = sgr_togli_se(DW_SIG_TOKEN, NULL, esito);
		dwp_rileggi();
	}
	toast(ok ? TOAST_OK : TOAST_WARN, SGT_TESTI[ok ? SGT_TOLTI : SGT_NON_TOLTI][lng_lingua()]);
}

/* Una volta per apertura, fuori dalla schermata di blocco: una finestra per ogni cosa che non si è aperta. Torna alla prossima
 * apertura finché non si risolve. true = c'è stata una finestra. */
static bool dati_finestre(bool appena_sbloccato)
{
	if (SD.detto || dw_time_us() - V.t0 < 1000000 || lock_up() || appena_sbloccato || PG.dopo != PG_CHIUDI || T.cur.text[0] ||
	    T.dopo.text[0] || dwo_messaggio_in_arrivo())
		return false;
	SD.detto = true;
	const unsigned s0 = g_suspend_n, r0 = g_resume_n;
	ott_finestra f;
	const int ps5 = sgt_per_ps5(SD.ps5);
	const int psn = dwp_get_state() == DWP_CHIUSO ? sgt_per_psn(dwp_perche()) : -1;
	if (ps5 >= 0) {
		sgt_finestra(&f, lng_lingua(), ps5);
		if (finestra_ott(&f) == 3)
			dati_togli(true, SGR_OK);
	}
	if (SD.altri) {
		sgt_finestra(&f, lng_lingua(), SGT_F_ALTRA_PSVITA);
		if (finestra_ott(&f) == 3)
			dati_togli(false, SGR_MANCA);
	}
	if (psn >= 0 && psn != ps5) { /* "versione più nuova" una volta sola */
		sgt_finestra(&f, lng_lingua(), psn);
		const int c = finestra_ott(&f);
		if (c == 1 && f.o[0])
			psn_login_flow();
		else if (c == 3)
			dati_togli(false, dwp_perche());
	}
	if (V.lock || standby_since(s0, r0) || power_hold_pending())
		SD.detto = false; /* chiuse da uno standby o dal tasto di accensione: non lette, si ripetono */
	return ps5 >= 0 || SD.altri || psn >= 0;
}

static void dati_cancella(void)
{
	ott_finestra f;
	sgt_finestra(&f, lng_lingua(), SGT_F_CANCELLA);
	if (finestra_ott(&f) != 1)
		return;
	DW_LOGI("ui: cancella i miei dati, chiesto dall'utente");
	/* chi può riscrivere l'accesso finisce prima */
	dwo_rete_ferma();
	while ((dwp_refresh_busy() || dwp_login_busy() || dwo_rete_occupata()) && !g_quit) {
		lock_on_resume(); /* risveglio segnato prima dello sblocco: se no il menu rimette il blocco (controllo 1.0, E7) */
		wait_lock_input();
		frame(overlay_login_wait, (void *)SGT_TESTI[SGT_CANCELLO][lng_lingua()]);
	}
	cons_lock(); /* prima la memoria: una registrazione non salvata non deve tornare */
	for (int i = 0; i < C.n; i++)
		C.c[i].registered = C.c[i].reg_unsaved = false;
	cons_unlock();
	const bool ok = sgr_cancella_tutto();
	sceIoRemove(GAME_LOG_FILE);
	g_account_set = false;
	dwp_rileggi();
	sgt_finestra(&f, lng_lingua(), ok ? SGT_F_CANCELLATI : SGT_F_NON_TUTTI);
	finestra_ott(&f);
	do_reboot(); /* anche se la finestra l'ha chiusa uno standby: in memoria non deve restare niente */
}

/* ---- Dreamware > Apertura automatica (avvio_auto.h): la domanda, la riga in config.txt, il riavvio. Anche da sola alla prima
 * apertura (apertura_proponi). */
static void apertura_automatica(void)
{
	ott_finestra f;
	avv_esito e;
	g_apertura = avv_guarda(dwo_dwboot_acceso(), &e);
	if (g_apertura == AVV_ATTIVA)
		return;
	const bool cera = g_apertura == AVV_DA_RIAVVIARE;
	if (g_apertura == AVV_DA_ATTIVARE) {
		const unsigned s0 = g_suspend_n, r0 = g_resume_n;
		ott_apertura(&f, lng_lingua(), OTT_AP_CHIEDE, AVV_OK);
		const int c = finestra_ott(&f);
		if (c != 1 && (g_quit || V.lock || standby_since(s0, r0) || power_hold_pending()))
			return; /* chiusa da uno standby o dal tasto di accensione: non è una risposta */
		if (!S.avvio_chiesto) {
			S.avvio_chiesto = true;
			settings_save();
		}
		if (c != 1) {
			DW_LOGI("ui: apertura automatica: non ora");
			return;
		}
		e = avv_attiva();
		g_apertura = avv_guarda(false, NULL);
	}
	/* Anche autoboot.on, così Dreamware si apre già al primo riavvio: dwboot ha le sue protezioni anche lì (L e SELECT
	 * all'accensione, boot_fail dopo 3 aperture) e autoboot.skip lo toglie da solo appena parte */
	if (e == AVV_OK) {
		/* prima il segno, come in dwboot_check: un dwboot vivo ma non visto, con autoboot.on, riaprirebbe Dreamware sopra le
		 * altre app fino al riavvio */
		marker_write(AUTOBOOT_SKIP, "1");
		if (!marker_write(AUTOBOOT_ON, "1"))
			DW_LOGW("ui: apertura automatica: autoboot.on non scritto: Dreamware si apre da solo dalla seconda accensione");
	}
	ott_apertura(&f, lng_lingua(), e != AVV_OK ? OTT_AP_NO : cera ? OTT_AP_CERA : OTT_AP_FATTA, e);
	if (finestra_ott(&f) == 1 && e == AVV_OK)
		do_reboot();
}

/* Alla prima apertura, nel ciclo del menu, se la riga manca: una volta sola (S.avvio_chiesto) e da sola, mai sopra la schermata
 * di blocco, insieme a un altro avviso o con un aggiornamento aperto. true = c'è stata una finestra. */
static bool apertura_proponi(bool appena_sbloccato)
{
	static bool aggiornamento; /* ce n'è uno aperto: se ne riparla alla prossima apertura */
	if (g_apertura != AVV_DA_ATTIVARE || S.avvio_chiesto || aggiornamento || iup_in_volo() || dw_time_us() - V.t0 < 1000000 || lock_up() ||
	    appena_sbloccato || PG.dopo != PG_CHIUDI || T.cur.text[0] || T.dopo.text[0] || g_riattivato || dwo_messaggio_in_arrivo())
		return false;
	aggiornamento = !dwo_scarico_libero(); /* legge la scheda: solo quando è il momento */
	if (aggiornamento)
		return false;
	apertura_automatica();
	return true;
}

/* ---- Dreamware Update installata da qui, se manca (installa_update.h): alla prima apertura dopo dreamware.vpk, prima della
 * domanda sull'apertura automatica, che porta al riavvio. Non si chiede niente: solo l'attesa, e una finestra se non riesce. */
static void update_giro(void *a)
{
	sceKernelPowerTick(SCE_KERNEL_POWER_TICK_DISABLE_AUTO_SUSPEND);
	attesa_giro((attesa_t *)a);
}

/* Nel ciclo del menu, con le stesse attenzioni di apertura_proponi; si guarda una volta per apertura. true = si è visto
 * qualcosa. */
static bool update_prepara(bool appena_sbloccato)
{
	static bool guardato;
	static iup_esito esito; /* quello ancora da dire: aspetta che la schermata di blocco non ci sia */
	if ((guardato && !iup_da_dire(esito)) || dw_time_us() - V.t0 < 1000000 || lock_up() || appena_sbloccato ||
	    PG.dopo != PG_CHIUDI || T.cur.text[0] || T.dopo.text[0] || g_riattivato || dwo_messaggio_in_arrivo())
		return false;
	if (!guardato) {
		guardato = true;
		if (!iup_serve() || !dwo_scarico_libero())
			return false;
		attesa_t a;
		attesa_inizia(&a, OTT_T_UP_PREPARO, NULL);
		a.pulsante = false;
		ott_componi(a.riga, sizeof(a.riga), lng_lingua(), OTT_T_NON_SPEGNERE, NULL, NULL, 0, 0);
		menu_ps_lock(true); /* come VitaShell: non si esce mentre il sistema installa */
		uig_mem_log("prima di Dreamware Update");
		esito = iup_installa(update_giro, &a);
		uig_mem_log("dopo Dreamware Update");
		menu_ps_lock(appliance_mode());
		ota_voce_rileggi();
		if (a.spegni)
			power_dialog();
		return true;
	}
	ott_finestra f;
	ott_update(&f, lng_lingua(), esito);
	esito = IUP_OK;
	finestra_ott(&f);
	return true;
}

#if DW_BUILD_SVILUPPO
/* ---- aggfinto (solo sviluppo: esce con gli altri strumenti, docs/DA_FARE.md)
 * "aggfinto elenco" scrive nel registro tutti i nomi; "aggfinto NOME [N]" mostra quella finestra, quella voce del menu o
 * quel messaggio con dati finti, disegnati dal codice vero, senza toccare la memory card né la rete: per le immagini da
 * mostrare all'utente. N: il percento del download, o i secondi prima che X si accenda nell'avviso delicato. Dentro valgono
 * "shot PERCORSO", "ok", "back", "tri" e i tasti; "# fatto" esce appena prima che la finestra si apra, così dal PC si può
 * mandare il comando dopo. In coda a un nome "-solo" = senza versione precedente, "-lungo" = i casi più lunghi (versione
 * 99.99, 6 note da 160 byte, 64 file).
 * "aggfinto dnslento [pagina]" invece fa partire un lavoro di ota_rete.h, senza rete, che dopo la fermata resta vivo 4 s
 * come quando il DNS non risponde: come controllo automatico, o con la pagina già sulla ricerca. */

#define FINTO_SOLO 1u
#define FINTO_LUNGO 2u
#define FINTO_BYTE 2306867u /* 2,2 MB */

typedef struct {
	int n; /* -1 = non detto */
	bool solo, lungo;
	char nuova[6];
	const char *installata, *precedente;
} finto_dati;

/* Uno stato inventato che porta alla schermata sc: pulsanti, sottotitolo e pallino li decide dw_ota_scegli, come sempre */
static dw_ota_scelta finto_scelta(int sc, const finto_dati *o)
{
	const uint32_t nuova = (uint32_t)DW_SERIE + 1u;
	dw_ota_ricorda r;
	dw_ota_disco d;
	memset(&d, 0, sizeof(d));
	dw_ota_ricorda_iniziale(&r, DW_OTA_CANALE_PROVA);
	d.ricorda = &r;
	d.ora = dw_clock_now_unix();
	d.serie_installata = DW_SERIE;
	d.canale = sc != DW_OTA_SC_SENZA_CANALE;
	d.aggiorna_installata = sc != DW_OTA_SC_REINSTALLA;
	d.precedente = !o->solo;
	switch (sc) {
	case DW_OTA_SC_AGGIORNATA:
		r.controllo = d.ora;
		break;
	case DW_OTA_SC_A_META:
		d.manifesto_serie = nuova;
		/* fall through */
	case DW_OTA_SC_DISPONIBILE:
		dw_ota_ricorda_cercato(&r, DW_OTA_OK, nuova, o->nuova, d.ora);
		break;
	case DW_OTA_SC_PRONTA:
		d.pacchetto = DW_OTA_PK_BUONO;
		d.pacchetto_serie = nuova;
		dw_strlcpy(d.pacchetto_versione, o->nuova, sizeof(d.pacchetto_versione));
		break;
	case DW_OTA_SC_TORNATA_GUASTO:
	case DW_OTA_SC_TORNATA_MANO:
		dw_ota_ricorda_tornata(&r, nuova, o->nuova, sc == DW_OTA_SC_TORNATA_MANO);
		break;
	case DW_OTA_SC_IN_PROVA:
	case DW_OTA_SC_IN_PROVA_RIAVVIA:
		d.giornale = 1;
		d.fase = DW_OI_PROVA;
		d.avvii = 1;
		d.plugin_non_visti = sc == DW_OTA_SC_IN_PROVA_RIAVVIA;
		break;
	case DW_OTA_SC_NON_FINITO:
		d.giornale = 1;
		d.fase = DW_OI_INSTALLA;
		break;
	case DW_OTA_SC_SI_CHIUDE:
	case DW_OTA_SC_CHIUSURA_FERMA:
	case DW_OTA_SC_RIAVVIA:
		d.giornale = 1;
		d.fase = DW_OI_ANNULLATO;
		d.al_lavoro = sc == DW_OTA_SC_SI_CHIUDE;
		d.aggiorna_aperta = sc == DW_OTA_SC_RIAVVIA;
		break;
	case DW_OTA_SC_ILLEGGIBILE:
	case DW_OTA_SC_ILLEGGIBILE_FERMO:
		d.giornale = -1;
		d.scartabile = sc == DW_OTA_SC_ILLEGGIBILE;
		break;
	default: /* senza canale, riposo, reinstalla */
		break;
	}
	const dw_ota_scelta e = dw_ota_scegli(&d);
	if ((int)e.schermata != sc)
		DW_LOGW("aggfinto: chiesta la schermata %d, è uscita la %d", sc, (int)e.schermata);
	return e;
}

/* S2 */
static int finto_stato(int k, const finto_dati *o)
{
	ott_finestra f;
	if (k == DW_OTA_SC_NON_FINITO || k == DW_OTA_SC_ILLEGGIBILE)
		return ota_finestra(k == DW_OTA_SC_ILLEGGIBILE) ? 1 : 2;
	const dw_ota_scelta e = finto_scelta(k, o);
	ott_schermata(&f, lng_lingua(), &e, o->installata, o->solo ? "" : o->precedente); /* come pg_stato */
	return finestra_ott(&f);
}

/* Sezione 7 */
static int finto_avviso(int k, const finto_dati *o)
{
	ott_finestra f;
	ott_avviso(&f, lng_lingua(), (dw_ota_avviso)k, o->installata, (o->lungo ? 9999ull : 90ull) * OTT_MB,
	           (o->lungo ? 9998ull : 12ull) * OTT_MB);
	return finestra_ott(&f);
}

/* Il menu vero finché non si risponde, sulla voce con quell'azione (ACT_NONE = dov'è adesso). canale = false: la build senza
 * canale, dove la voce Controllo automatico non c'è */
static int finto_menu(int cat, int azione, bool canale)
{
	const dw_lista prima = g_lista; /* si rimette com'era alla fine */
	const uint64_t t0 = dw_time_ms();
	unsigned prev = ~0u;
	int risposta = 0;
	while (!g_quit && !risposta && !lock_up() && !power_hold_pending()) {
		build_model();
		category_t *c = &g_cat[cat];
		for (int i = 0; i < c->n; i++) {
			if (!canale && c->items[i].action == ACT_OTA_AUTO)
				memmove(&c->items[i], &c->items[i + 1], (size_t)(--c->n - i) * sizeof(c->items[0]));
			if (azione != ACT_NONE && c->items[i].action == azione)
				dw_lista_vai(&g_lista, cat, i);
		}
		lista_voci(cat);
		if (g_lista.cat != cat)
			dw_lista_vai(&g_lista, cat, g_lista.voce[cat]);
		SceCtrlData pad;
		unsigned b = sceCtrlPeekBufferPositive(0, &pad, 1) >= 0 ? pad.buttons : 0;
		unsigned pressed = dw_time_ms() - t0 < 350 ? 0 : b & ~prev;
		prev = b;
		char cmd[128] = "";
		if (comando_pc(cmd, sizeof(cmd))) {
			if (strncmp(cmd, "shot ", 5) == 0)
				uig_capture(cmd + 5);
			log_done(cmd);
		}
		if ((pressed & SCE_CTRL_CROSS) || strcmp(cmd, "ok") == 0)
			risposta = 1;
		else if ((pressed & SCE_CTRL_CIRCLE) || strcmp(cmd, "back") == 0)
			risposta = 2;
		else if ((pressed & SCE_CTRL_TRIANGLE) || strcmp(cmd, "tri") == 0)
			risposta = 3;
		frame(NULL, NULL);
	}
	g_lista = prima;
	return risposta;
}

/* S1 e la voce di S9: i sottotitoli (k: dw_ota_sottotitolo) e, da FINTO_SENZA in poi, gli altri casi */
enum { FINTO_SENZA = DW_OTA_SOTTOTITOLI, FINTO_AUTO_SI, FINTO_AUTO_NO, FINTO_TASTO_PS, FINTO_PALLINO, FINTO_APERTURA /* + avv_stato */,
	FINTO_BLOCCO = FINTO_APERTURA + 8, FINTO_BLOCCO_ASPETTA };

static int finto_voce(int k, const finto_dati *o)
{
	static const int SC[DW_OTA_SOTTOTITOLI] = {
		[DW_OTA_ST_VERSIONE] = DW_OTA_SC_SENZA_CANALE, [DW_OTA_ST_CERCA] = DW_OTA_SC_RIPOSO,
		[DW_OTA_ST_RECENTE] = DW_OTA_SC_AGGIORNATA,    [DW_OTA_ST_DISPONIBILE] = DW_OTA_SC_DISPONIBILE,
		[DW_OTA_ST_PRONTA] = DW_OTA_SC_PRONTA,         [DW_OTA_ST_IN_PROVA] = DW_OTA_SC_IN_PROVA,
		[DW_OTA_ST_NON_FINITO] = DW_OTA_SC_NON_FINITO, [DW_OTA_ST_INTERVENTO] = DW_OTA_SC_REINSTALLA,
		[DW_OTA_ST_TOLTA] = DW_OTA_SC_TORNATA_GUASTO,
	};
	char sotto0[sizeof(VO.sotto)];
	const bool pallino0 = VO.pallino, auto0 = S.ota_auto, ps0 = g_ps_plugin_blocked;
	const avv_stato apertura0 = g_apertura;
	const dw_blocco blocco0 = g_blocco;
	const bool aspetta0 = g_blocco_aspetta;
	memcpy(sotto0, VO.sotto, sizeof(sotto0));
	dw_ota_scelta e = finto_scelta(k < DW_OTA_SOTTOTITOLI ? SC[k]
	                               : k == FINTO_SENZA     ? DW_OTA_SC_PRONTA
	                                                      : DW_OTA_SC_DISPONIBILE,
	                               o);
	if (k == FINTO_SENZA) /* pronto.txt letto all'avvio, il nome della versione ancora no */
		e.versione[0] = '\0';
	ott_sottotitolo(VO.sotto, sizeof(VO.sotto), lng_lingua(), &e, o->installata);
	VO.pallino = e.pallino;
	if (k == FINTO_AUTO_SI || k == FINTO_AUTO_NO)
		S.ota_auto = k == FINTO_AUTO_SI; /* settings.txt non si tocca */
	g_ps_plugin_blocked = k == FINTO_TASTO_PS;
	if (k >= FINTO_BLOCCO) {
		g_blocco = DW_BLOCCO_SOSPESO;
		g_blocco_aspetta = k == FINTO_BLOCCO_ASPETTA;
	} else if (k >= FINTO_APERTURA) {
		g_apertura = (avv_stato)(k - FINTO_APERTURA);
	}
	const int r = k == FINTO_PALLINO    ? finto_menu(2, ACT_NONE, true)
	              : k == FINTO_TASTO_PS ? finto_menu(3, ACT_PS_RIPROVA, true)
	              : k >= FINTO_BLOCCO   ? finto_menu(3, ACT_BLOCCO, true)
	              : k >= FINTO_APERTURA ? finto_menu(3, ACT_APERTURA, true)
	              : k >= FINTO_AUTO_SI  ? finto_menu(3, ACT_OTA_AUTO, true)
	                                    : finto_menu(3, ACT_OTA, k != DW_OTA_ST_VERSIONE);
	memcpy(VO.sotto, sotto0, sizeof(sotto0));
	VO.pallino = pallino0;
	S.ota_auto = auto0;
	g_ps_plugin_blocked = ps0;
	g_apertura = apertura0;
	g_blocco = blocco0;
	g_blocco_aspetta = aspetta0;
	return r;
}

/* S8: i messaggi al centro (k: dw_oi_messaggio; da FINTO_DISPONIBILE quelli della pagina) e i due popup di S9 */
enum { FINTO_DISPONIBILE = DW_OI_M_RIAVVIA + 1, FINTO_RITIRATA, FINTO_ANNULLATO, FINTO_PS_BENE, FINTO_PS_MALE };

static int finto_messaggio(int k, const finto_dati *o)
{
	char t[128];
	const int fermo0 = g_toast_fermo;
	g_toast_fermo = 1000; /* del tutto in vista finché non si risponde */
	if (k < FINTO_DISPONIBILE) {
		const char *v = k == DW_OI_M_AGGIORNATO ? o->nuova : k == DW_OI_M_RIMASTO ? o->installata : o->precedente;
		const bool avviso = ott_messaggio(t, sizeof(t), lng_lingua(), (dw_oi_messaggio)k, v);
		ota_messaggio(avviso, t);
	} else if (k <= FINTO_ANNULLATO) {
		ott_componi(t, sizeof(t), lng_lingua(),
		            k == FINTO_DISPONIBILE ? OTT_T_MSG_DISPONIBILE : k == FINTO_RITIRATA ? OTT_T_MSG_RITIRATA : OTT_T_MSG_ANNULLATO,
		            k == FINTO_DISPONIBILE ? o->nuova : o->installata, NULL, 0, 0);
		toast_centro(k == FINTO_RITIRATA ? TOAST_WARN : TOAST_INFO, t);
	} else {
		toast(k == FINTO_PS_BENE ? TOAST_OK : TOAST_WARN, ott_testo(lng_lingua(), k == FINTO_PS_BENE ? OTT_T_PS_BENE : OTT_T_PS_MALE));
	}
	const int r = finto_menu(g_lista.cat, ACT_NONE, true);
	g_toast_fermo = fermo0;
	T.cur.text[0] = '\0';
	T.level = 0.0f;
	return r;
}

/* S3, S5, S6 e S7 */
enum {
	FINTO_RICERCA, FINTO_RICERCA_ANNULLO, FINTO_RICERCA_FERMA, /* pg_rete_via */
	FINTO_SCARICO, FINTO_SCARICO_MINUTI, FINTO_SCARICO_CONTROLLO, FINTO_SCARICO_RIPROVO, FINTO_SCARICO_ANNULLO,
	FINTO_SCARICO_ASPETTA, /* accesso PSN in corso */
	FINTO_PREPARO_ASPETTA, FINTO_PREPARO, FINTO_TORNO_ASPETTA, FINTO_TORNO,
};

/* Un download a metà con file tutti uguali: barra e tempo li fa il codice vero */
static void finto_avanti(dwo_rete_avanti *s, int k, const finto_dati *o)
{
	const uint64_t tutti = o->lungo ? DW_OTA_TOTALE_BYTE_MAX : FINTO_BYTE;
	const unsigned n_file = o->lungo ? DW_OTA_FILE_MAX : 4u, pct = o->n < 0 ? 45u : o->n > 100 ? 100u : (unsigned)o->n;
	const unsigned fatti = n_file * pct / 100u;
	const uint32_t durata_ms = k == FINTO_SCARICO_MINUTI ? 300000u : o->lungo ? 160000u : 15000u;
	dw_ota_avanzamento a;
	memset(&a, 0, sizeof(a));
	memset(s, 0, sizeof(*s));
	s->fase = k == FINTO_SCARICO_CONTROLLO ? DWO_RETE_F_CONTROLLO : k == FINTO_SCARICO_RIPROVO ? DWO_RETE_F_RIPROVO : DWO_RETE_F_SCARICO;
	s->riprova = 1;
	s->n_file = n_file;
	s->file = fatti < n_file ? fatti + 1u : n_file;
	s->byte_tutti = tutti;
	s->byte = tutti * pct / 100u;
	a.byte = tutti;
	a.file = n_file;
	a.file_fatti = fatti;
	a.byte_fatti = tutti * fatti / n_file;
	a.byte_ora = s->byte - a.byte_fatti;
	s->barra = dw_ota_barra(&a, 0);
	s->secondi = dw_ota_tempo(0, s->barra, (uint64_t)durata_ms * s->barra / DW_OTA_BARRA_PIENA);
}

static int finto_attesa(int k, const finto_dati *o)
{
	const bool barra = k >= FINTO_SCARICO && k <= FINTO_SCARICO_ASPETTA, torno = k >= FINTO_TORNO_ASPETTA;
	const bool annullata = k == FINTO_RICERCA_ANNULLO || k == FINTO_SCARICO_ANNULLO;
	attesa_t a;
	dwo_rete_avanti s;
	attesa_inizia(&a, barra ? OTT_T_SCARICO : torno ? OTT_T_TORNO : k >= FINTO_PREPARO_ASPETTA ? OTT_T_PREPARO : OTT_T_AGGIORNAMENTI,
	              barra ? o->nuova : torno ? o->precedente : NULL);
	a.barra = barra;
	a.annulla = annullata;
	a.spento = annullata || k == FINTO_RICERCA_FERMA;
	a.pulsante = k != FINTO_PREPARO && k != FINTO_TORNO;
	finto_avanti(&s, k, o);
	while (!g_quit && !a.risposta && !a.spegni && a.annulla == annullata && !lock_up()) {
		if (!a.pulsante)
			ott_componi(a.riga, sizeof(a.riga), lng_lingua(), OTT_T_NON_SPEGNERE, NULL, NULL, 0, 0);
		else if (k == FINTO_RICERCA_FERMA || k == FINTO_PREPARO_ASPETTA || k == FINTO_TORNO_ASPETTA)
			ott_attesa(a.riga, sizeof(a.riga), lng_lingua(), OTT_T_ASPETTA, (unsigned)(dw_time_ms() / 400));
		else
			rete_righe(&a, &s, k != FINTO_SCARICO_ASPETTA);
		attesa_giro(&a);
		if (dw_time_ms() - a.t0 > 350 && (a.prev & (SCE_CTRL_CROSS | SCE_CTRL_CIRCLE | SCE_CTRL_TRIANGLE)))
			break; /* anche dove "Annulla" non c'è o è spento */
	}
	if (a.spegni)
		power_dialog();
	return 0;
}

/* S4 */
enum { FINTO_NOVITA, FINTO_VUOTE, FINTO_RIPRENDI, FINTO_NOVITA_RITIRATA, FINTO_NOVITA_DELICATA };

static int finto_novita(int k, const finto_dati *o)
{
	static const char *const NOTE[] = {"Tasto PS più reattivo.", "Nuova barra del download negli aggiornamenti.",
	                                   "Il microfono non si spegne più dopo una pausa lunga: prima bisognava riaprire la partita "
	                                   "per farsi sentire di nuovo."};
	static const char *const NOTE_EN[] = {"Faster PS button.", "New download bar for updates.",
	                                      "The microphone no longer turns off after a long pause: before, you had to start the session "
	                                      "again to be heard."};
	static const char LUNGA[] = "Corretto un errore che in certe partite faceva sparire il suono per qualche secondo: ora "
	                            "continua anche quando il Wi-Fi è debole, e se manca lo dice un avviso."; /* 160 byte */
	_Static_assert(sizeof(LUNGA) - 1 == DW_OTA_NOTA_BYTE_MAX, "la nota più lunga");
	dw_ota_manifesto *m = (dw_ota_manifesto *)calloc(1, sizeof(*m));
	if (!m)
		return 0;
	dwo_rete_esito e;
	memset(&e, 0, sizeof(e));
	m->n_nota_it = k == FINTO_VUOTE ? 0 : o->lungo ? DW_OTA_NOTE_MAX : sizeof(NOTE) / sizeof(NOTE[0]);
	for (size_t i = 0; i < m->n_nota_it; i++) {
		size_t n = 0;
		const char *t = o->lungo ? LUNGA : NOTE[i];
		dwt_accoda(m->nota_it[i], sizeof(m->nota_it[i]), &n, t, strlen(t));
	}
	for (size_t i = 0; i < m->n_nota_it && !o->lungo; i++, m->n_nota_en++) /* lunghe: senza inglese, per vedere la riga che lo dice */
		dw_strlcpy(m->nota_en[i], NOTE_EN[i], sizeof(m->nota_en[i]));
	e.m = m;
	dw_strlcpy(e.versione, o->nuova, sizeof(e.versione));
	e.byte = o->lungo ? DW_OTA_TOTALE_BYTE_MAX : FINTO_BYTE;
	e.a_meta = k == FINTO_RIPRENDI;
	e.ritirata = o->lungo || k == FINTO_NOVITA_RITIRATA;
	e.plugin = o->lungo || k == FINTO_NOVITA_DELICATA;
	const int c = finestra_novita(&e);
	free(m);
	return c;
}

/* 6.3; k: 1 = dwps, 2 = dwboot, 3 = tutti e due */
static int finto_delicata(int k, const finto_dati *o)
{
	return finestra_delicata((k & 1) != 0, (k & 2) != 0, o->n < 0 ? OTT_DELICATA_ATTESA_S : o->n > 99 ? 99u : (unsigned)o->n);
}

/* S7 (k: con il riavvio) e la finestra di S9 */
static int finto_ritorno(int k, const finto_dati *o)
{
	ott_finestra f;
	ott_ritorno(&f, lng_lingua(), o->precedente, k != 0, false);
	return finestra_ott(&f);
}

static int finto_tasto_ps(int k, const finto_dati *o)
{
	(void)k;
	(void)o;
	ott_finestra f;
	ott_tasto_ps(&f, lng_lingua());
	return finestra_ott(&f);
}

/* Dreamware > Apertura automatica: ott_apertura_quale, o OTT_AP_NO + il perché (avv_esito) */
static int finto_apertura(int k, const finto_dati *o)
{
	(void)o;
	ott_finestra f;
	ott_apertura(&f, lng_lingua(), k < OTT_AP_NO ? (ott_apertura_quale)k : OTT_AP_NO, k < OTT_AP_NO ? AVV_OK : (avv_esito)(k - OTT_AP_NO));
	return finestra_ott(&f);
}

/* Dreamware > Blocco della PSVITA: ott_blocco_quale */
static int finto_blocco(int k, const finto_dati *o)
{
	(void)o;
	ott_finestra f;
	ott_blocco(&f, lng_lingua(), (ott_blocco_quale)k);
	return finestra_ott(&f);
}

#define FINTO_TUTTE (FINTO_SOLO | FINTO_LUNGO)
static const struct {
	const char *nome;
	int (*mostra)(int k, const finto_dati *o); /* 1 = X, 2 = O, 3 = triangolo, 0 = chiusa e basta */
	int k;
	unsigned varianti;
} FINTI[] = {
	/* le voci del menu */
	{"voce-versione", finto_voce, DW_OTA_ST_VERSIONE, FINTO_LUNGO},
	{"voce-cerca", finto_voce, DW_OTA_ST_CERCA, FINTO_LUNGO},
	{"voce-recente", finto_voce, DW_OTA_ST_RECENTE, FINTO_LUNGO},
	{"voce-disponibile", finto_voce, DW_OTA_ST_DISPONIBILE, FINTO_LUNGO},
	{"voce-pronta", finto_voce, DW_OTA_ST_PRONTA, FINTO_LUNGO},
	{"voce-pronta-senza-nome", finto_voce, FINTO_SENZA, FINTO_LUNGO},
	{"voce-in-prova", finto_voce, DW_OTA_ST_IN_PROVA, FINTO_LUNGO},
	{"voce-non-finito", finto_voce, DW_OTA_ST_NON_FINITO, FINTO_LUNGO},
	{"voce-intervento", finto_voce, DW_OTA_ST_INTERVENTO, FINTO_LUNGO},
	{"voce-tolta", finto_voce, DW_OTA_ST_TOLTA, FINTO_LUNGO},
	{"voce-auto-si", finto_voce, FINTO_AUTO_SI, 0},
	{"voce-auto-no", finto_voce, FINTO_AUTO_NO, 0},
	{"voce-tasto-ps", finto_voce, FINTO_TASTO_PS, 0},
	{"voce-pallino", finto_voce, FINTO_PALLINO, 0},
	{"voce-apertura-no", finto_voce, FINTO_APERTURA + AVV_DA_ATTIVARE, 0},
	{"voce-apertura-riavvia", finto_voce, FINTO_APERTURA + AVV_DA_RIAVVIARE, 0},
	{"voce-apertura-a-mano", finto_voce, FINTO_APERTURA + AVV_NON_SI_PUO, 0},
	{"voce-blocco-no", finto_voce, FINTO_BLOCCO, 0},
	{"voce-blocco-aspetta", finto_voce, FINTO_BLOCCO_ASPETTA, 0},
	{"blocco-riprova", finto_blocco, OTT_BL_RIPROVA, 0},
	{"blocco-fatto", finto_blocco, OTT_BL_FATTO, 0},
	/* la finestra principale: A, B, B2... */
	{"senza-canale", finto_stato, DW_OTA_SC_SENZA_CANALE, FINTO_TUTTE},
	{"riposo", finto_stato, DW_OTA_SC_RIPOSO, FINTO_TUTTE},
	{"aggiornata", finto_stato, DW_OTA_SC_AGGIORNATA, FINTO_TUTTE},
	{"disponibile", finto_stato, DW_OTA_SC_DISPONIBILE, FINTO_TUTTE},
	{"a-meta", finto_stato, DW_OTA_SC_A_META, FINTO_TUTTE},
	{"pronta", finto_stato, DW_OTA_SC_PRONTA, FINTO_TUTTE},
	{"in-prova", finto_stato, DW_OTA_SC_IN_PROVA, FINTO_TUTTE},
	{"in-prova-riavvia", finto_stato, DW_OTA_SC_IN_PROVA_RIAVVIA, FINTO_TUTTE},
	{"non-finito", finto_stato, DW_OTA_SC_NON_FINITO, 0},
	{"si-chiude", finto_stato, DW_OTA_SC_SI_CHIUDE, FINTO_LUNGO},
	{"chiusura-ferma", finto_stato, DW_OTA_SC_CHIUSURA_FERMA, FINTO_LUNGO},
	{"riavvia", finto_stato, DW_OTA_SC_RIAVVIA, 0},
	{"reinstalla", finto_stato, DW_OTA_SC_REINSTALLA, FINTO_LUNGO},
	{"tornata-guasto", finto_stato, DW_OTA_SC_TORNATA_GUASTO, FINTO_TUTTE},
	{"tornata-mano", finto_stato, DW_OTA_SC_TORNATA_MANO, FINTO_TUTTE},
	{"illeggibile", finto_stato, DW_OTA_SC_ILLEGGIBILE, 0},
	{"illeggibile-fermo", finto_stato, DW_OTA_SC_ILLEGGIBILE_FERMO, FINTO_LUNGO},
	/* ricerca, novità, download */
	{"ricerca", finto_attesa, FINTO_RICERCA, 0},
	{"ricerca-annullo", finto_attesa, FINTO_RICERCA_ANNULLO, 0},
	{"ricerca-ferma", finto_attesa, FINTO_RICERCA_FERMA, 0},
	{"novita", finto_novita, FINTO_NOVITA, FINTO_LUNGO},
	{"novita-vuote", finto_novita, FINTO_VUOTE, 0},
	{"novita-riprendi", finto_novita, FINTO_RIPRENDI, 0},
	{"novita-ritirata", finto_novita, FINTO_NOVITA_RITIRATA, 0},
	{"novita-delicata", finto_novita, FINTO_NOVITA_DELICATA, 0},
	{"scarico", finto_attesa, FINTO_SCARICO, FINTO_LUNGO},
	{"scarico-minuti", finto_attesa, FINTO_SCARICO_MINUTI, 0},
	{"scarico-controllo", finto_attesa, FINTO_SCARICO_CONTROLLO, 0},
	{"scarico-riprovo", finto_attesa, FINTO_SCARICO_RIPROVO, FINTO_LUNGO},
	{"scarico-annullo", finto_attesa, FINTO_SCARICO_ANNULLO, 0},
	{"scarico-aspetta", finto_attesa, FINTO_SCARICO_ASPETTA, 0},
	/* installazione e ritorno indietro */
	{"preparo-aspetta", finto_attesa, FINTO_PREPARO_ASPETTA, 0},
	{"preparo", finto_attesa, FINTO_PREPARO, 0},
	{"delicato-dwps", finto_delicata, 1, 0},
	{"delicato-dwboot", finto_delicata, 2, 0},
	{"delicato-tutti", finto_delicata, 3, 0},
	{"ritorno", finto_ritorno, 0, FINTO_LUNGO},
	{"ritorno-riavvio", finto_ritorno, 1, FINTO_LUNGO},
	{"torno-aspetta", finto_attesa, FINTO_TORNO_ASPETTA, FINTO_LUNGO},
	{"torno", finto_attesa, FINTO_TORNO, FINTO_LUNGO},
	{"tasto-ps", finto_tasto_ps, 0, 0},
	{"apertura-chiede", finto_apertura, OTT_AP_CHIEDE, 0},
	{"apertura-fatta", finto_apertura, OTT_AP_FATTA, 0},
	{"apertura-cera", finto_apertura, OTT_AP_CERA, 0},
	{"apertura-no-manca", finto_apertura, OTT_AP_NO + AVV_MANCA, 0},
	{"apertura-no-strano", finto_apertura, OTT_AP_NO + AVV_STRANO, 0},
	{"apertura-no-lettura", finto_apertura, OTT_AP_NO + AVV_LETTURA, 0},
	{"apertura-no-copia", finto_apertura, OTT_AP_NO + AVV_COPIA, 0},
	{"apertura-no-scrittura", finto_apertura, OTT_AP_NO + AVV_SCRITTURA, 0},
	{"apertura-no-rovinato", finto_apertura, OTT_AP_NO + AVV_ROVINATO, 0},
	/* gli avvisi della sezione 7 */
	{"avviso-wifi", finto_avviso, DW_OTA_AV_WIFI, 0},
	{"avviso-ora", finto_avviso, DW_OTA_AV_ORA, 0},
	{"avviso-server", finto_avviso, DW_OTA_AV_SERVER, 0},
	{"avviso-connessione", finto_avviso, DW_OTA_AV_CONNESSIONE, 0},
	{"avviso-risposta", finto_avviso, DW_OTA_AV_RISPOSTA, 0},
	{"avviso-non-autentico", finto_avviso, DW_OTA_AV_NON_AUTENTICO, 0},
	{"avviso-gia-recente", finto_avviso, DW_OTA_AV_GIA_RECENTE, 0},
	{"avviso-niente-di-nuovo", finto_avviso, DW_OTA_AV_NIENTE_DI_NUOVO, 0},
	{"avviso-a-mano", finto_avviso, DW_OTA_AV_A_MANO, 0},
	{"avviso-batteria", finto_avviso, DW_OTA_AV_BATTERIA, 0},
	{"avviso-spazio", finto_avviso, DW_OTA_AV_SPAZIO, FINTO_LUNGO},
	{"avviso-scheda-piena", finto_avviso, DW_OTA_AV_SCHEDA_PIENA, 0},
	{"avviso-scheda-errore", finto_avviso, DW_OTA_AV_SCHEDA_ERRORE, 0},
	{"avviso-interrotto", finto_avviso, DW_OTA_AV_INTERROTTO, 0},
	{"avviso-file-rovinato", finto_avviso, DW_OTA_AV_FILE_ROVINATO, 0},
	{"avviso-riscarica", finto_avviso, DW_OTA_AV_RISCARICA, 0},
	{"avviso-reinstalla", finto_avviso, DW_OTA_AV_REINSTALLA, 0},
	{"avviso-aggiornamento-aperta", finto_avviso, DW_OTA_AV_AGG_APERTA, 0},
	{"avviso-dwboot", finto_avviso, DW_OTA_AV_DWBOOT, 0},
	{"avviso-dwboot-mai", finto_avviso, DW_OTA_AV_DWBOOT_MAI, 0},
	{"avviso-memoria", finto_avviso, DW_OTA_AV_MEMORIA, 0},
	{"avviso-non-riuscito", finto_avviso, DW_OTA_AV_NON_RIUSCITO, 0},
	{"avviso-occupato", finto_avviso, DW_OTA_AV_OCCUPATO, 0},
	{"avviso-senza-precedente", finto_avviso, DW_OTA_AV_SENZA_PRECEDENTE, 0},
	/* i messaggi al centro, e i due in basso del tasto PS */
	{"msg-disponibile", finto_messaggio, FINTO_DISPONIBILE, FINTO_LUNGO},
	{"msg-ritirata", finto_messaggio, FINTO_RITIRATA, FINTO_LUNGO},
	{"msg-annullato", finto_messaggio, FINTO_ANNULLATO, 0},
	{"msg-aggiornato", finto_messaggio, DW_OI_M_AGGIORNATO, FINTO_LUNGO},
	{"msg-tornato-guasto", finto_messaggio, DW_OI_M_TORNATO_GUASTO, FINTO_LUNGO},
	{"msg-tornato-mano", finto_messaggio, DW_OI_M_TORNATO_MANO, FINTO_LUNGO},
	{"msg-rimasto", finto_messaggio, DW_OI_M_RIMASTO, FINTO_LUNGO},
	{"msg-interrotto", finto_messaggio, DW_OI_M_INTERROTTO, 0},
	{"msg-non-riuscito", finto_messaggio, DW_OI_M_NON_RIUSCITO, 0},
	{"msg-non-valido", finto_messaggio, DW_OI_M_NON_VALIDO, 0},
	{"msg-piena", finto_messaggio, DW_OI_M_PIENA, 0},
	{"msg-reinstalla", finto_messaggio, DW_OI_M_REINSTALLA, 0},
	{"msg-senza-ritorno", finto_messaggio, DW_OI_M_SENZA_RITORNO, 0},
	{"msg-riavvia", finto_messaggio, DW_OI_M_RIAVVIA, 0},
	{"msg-ps-bene", finto_messaggio, FINTO_PS_BENE, 0},
	{"msg-ps-male", finto_messaggio, FINTO_PS_MALE, 0},
};
#define FINTI_N (sizeof(FINTI) / sizeof(FINTI[0]))

/* Da "pronta-lungo" alla riga di FINTI e alle varianti; -1 = non c'è */
static int finto_cerca(const char *nome, finto_dati *o)
{
	for (size_t i = 0; i < FINTI_N; i++) {
		const size_t l = strlen(FINTI[i].nome);
		if (strncmp(nome, FINTI[i].nome, l) != 0)
			continue;
		const char *q = nome + l;
		o->solo = (FINTI[i].varianti & FINTO_SOLO) && strncmp(q, "-solo", 5) == 0;
		q += o->solo ? 5 : 0;
		o->lungo = (FINTI[i].varianti & FINTO_LUNGO) && strcmp(q, "-lungo") == 0;
		if (o->lungo || !*q)
			return (int)i;
	}
	return -1;
}

static void finto_elenco(void)
{
	unsigned n = 0;
	for (size_t i = 0; i < FINTI_N; i++)
		for (unsigned v = 0; v <= FINTO_TUTTE; v++) /* v: le varianti chieste, da nessuna a tutte e due */
			if ((v & ~FINTI[i].varianti) == 0) {
				DW_LOGI("aggfinto: nome %s%s%s", FINTI[i].nome, v & FINTO_SOLO ? "-solo" : "", v & FINTO_LUNGO ? "-lungo" : "");
				n++;
			}
	DW_LOGI("aggfinto: %u nomi; in più \"aggfinto NOME N\" (percento del download, secondi dell'avviso delicato) e "
	        "\"aggfinto dnslento [pagina]\"", n);
}

/* true = "# fatto" già scritto */
static bool finto_comando(const char *cmd)
{
	char nome[48] = "";
	finto_dati o;
	memset(&o, 0, sizeof(o));
	if (sscanf(cmd + 8, " %47s %d", nome, &o.n) < 2)
		o.n = -1;
	if (!nome[0] || strcmp(nome, "elenco") == 0) {
		finto_elenco();
		return false;
	}
	if (lock_up()) {
		DW_LOGW("aggfinto: schermata di blocco: prima \"ok\" tre volte");
		return false;
	}
	if (strcmp(nome, "dnslento") == 0) {
		if (!dwo_rete_possibile() || dwo_rete_occupata() || dwota_busy()) {
			DW_LOGW("aggfinto: dnslento: c'è già un lavoro di rete degli aggiornamenti, o una prova");
			return false;
		}
		dwo_rete_prova_lento(4000);
		if (!strstr(cmd, " pagina")) {
			AU.subito = true; /* parte da ota_auto_passo, come il controllo automatico */
			return false;
		}
		log_done(cmd);
		ota_pagina(PG_CERCA);
		dwo_rete_prova_lento(0); /* se la ricerca non è partita (Wi-Fi, R8) */
		return true;
	}
	const int i = finto_cerca(nome, &o);
	if (i < 0) {
		DW_LOGW("aggfinto: \"%s\" sconosciuto: aggfinto elenco", nome);
		return false;
	}
	snprintf(o.nuova, sizeof(o.nuova), "%s", o.lungo ? "99.99" : "1.1");
	o.installata = o.lungo ? "99.98" : DW_VERSIONE;
	o.precedente = o.lungo ? "99.97" : "0.9";
	log_done(cmd);
	const int c = FINTI[i].mostra(FINTI[i].k, &o);
	DW_LOGI("aggfinto: %s: chiusa%s", nome, c == 1 ? " con X" : c == 2 ? " con O" : c == 3 ? " con il triangolo" : "");
	return true;
}
#endif

#if DW_BUILD_SVILUPPO
/* "otaprova installa ..." e "otaprova ripristina ..." (solo sviluppo): quello che fa Dreamware > Aggiornamenti, senza
 * finestre. Pronto il passaggio non torna; "# fatto" esce prima della chiusura, o qui se non si passa. */
static void ota_installa_cmd(const char *cmd, const char *args, bool indietro)
{
	char perche[128] = "";
	dw_oi_modo modo = DW_OI_MODO_INSTALLA;
	dw_oi_causa causa = DW_OI_CAUSA_NESSUNA;
	ota_rete_chiudi(); /* un controllo automatico in corso farebbe rispondere "occupato" */
	g_ota_dal_pc = true;
	bool pronta = dwota_installa(args, indietro, &modo, &causa, perche, sizeof(perche));
	g_ota_dal_pc = false;
	if (pronta) {
		g_passaggio_cmd = cmd;
		dwo_passa(modo, causa);
		g_passaggio_cmd = NULL;
		dwota_installa_fermata();
	} else if (perche[0]) {
		ota_messaggio(true, perche);
	}
	log_done(cmd);
}
#endif

#if DW_STRUMENTI
/* Prove OTA 3, 4 e 5 (solo sviluppo): "otaprova lancia <modo>" chiude il client come
 * all'uscita e passa al programma di prova app0:otaprova.self con sceAppMgrLoadExec. Qui e
 * non in otaprova.c perché usa lo stato e le funzioni di questo file. Non scrive
 * autoboot.skip e non tocca boot_fail: la prova 4 deve vedere dwboot così com'è. Se il
 * passaggio riesce non torna. */
static void ota_launch(const char *cmd, const char *args)
{
	/* rifiuti: il processo non deve essere sostituito mentre si scrive un file vero; il
	 * rinnovo PSN parte solo da questo thread, quindi dopo il controllo non può cominciare */
	const char *why = dwota_busy()         ? "una prova è in corso"
	                  : dwp_refresh_busy() ? "rinnovo dell'accesso PSN in corso, riprova fra un minuto"
	                  : g_registering      ? "registrazione di una console in corso"
	                  : g_streaming        ? "partita in corso"
	                                       : NULL;
	if (why) {
		DW_LOGW("otaprova: lancia rifiutato: %s", why);
		log_done(cmd);
		return;
	}
	uint64_t t0a = (uint64_t)sceKernelGetSystemTimeWide();
	static char *av[12];
	int n = dwota_launch_prepare(args, av, 10, t0a);
	if (n < 0) {
		log_done(cmd);
		return;
	}
	char nome[32];
	memset(nome, 0, sizeof(nome));
	SceUID pid = sceKernelGetProcessId();
	int rn = sceAppMgrGetNameById(pid, nome);
	nome[sizeof(nome) - 1] = '\0';
	DW_LOGI("otaprova: lancia: pid del client 0x%08x, nome per AppMgr 0x%08x \"%s\"", (unsigned)pid, (unsigned)rn,
	        rn >= 0 ? nome : "");
	DW_LOGI("otaprova: lancia: chiusura come all'uscita (Wi-Fi, grafica, registro), poi sceAppMgrLoadExec(%s, modo %s)",
	        OTA_SELF, av[1] + 5); /* av[1] = "modo=<m>" */
	/* il programma di prova parte senza i blocchi del client (non si sa se sopravvivono a LoadExec) */
	g_passaggio_cmd = cmd;
	chiudi_per_passaggio("otaprova");
	uint64_t t0 = (uint64_t)sceKernelGetSystemTimeWide();
	av[n++] = (char *)dwota_launch_t0(t0);
	av[n] = NULL;
	int r1 = sceAppMgrLoadExec(OTA_SELF, av, NULL), r2 = 0;
	if (r1 < 0)
		r2 = sceAppMgrLoadExec(OTA_SELF_ALT, av, NULL);
	/* LoadExec è tornato: si annota nel file dell'esito e Dreamware si chiude (dwboot lo
	 * riapre se è in sorveglianza, altrimenti si apre dalla bolla). Con un errore si scrive
	 * subito; con un successo il processo dovrebbe essere sostituito: nessuna scrittura (cadrebbe
	 * nel tempo misurato t1 - t0), e solo se dopo 5 s c'è ancora si annotano i codici */
	if ((r1 < 0 ? r2 : r1) < 0) {
		dwota_launch_failed(r1, r2);
	} else {
		for (int i = 0; i < 50; i++)
			sceKernelDelayThread(100000);
		dwota_launch_returned(r1, r2);
	}
	sceKernelExitProcess(0);
}

/* Prove OTA 2d, 5 e 4 della strada B (solo sviluppo): "otaprova seconda <modo>" scrive la
 * richiesta e il segno aggiornamento.in_corso (dwota_seconda_prepare: dwboot 11 non riapre
 * Dreamware), chiude il client come all'uscita e apre Dreamware Aggiornamento (DRMW00002) con
 * sceAppMgrLaunchAppByUri. Il file del lancio si scrive prima del lancio (il sistema può chiudere
 * subito chi lancia); di serie si esce subito dopo. Niente autoboot.skip (dwboot deve restare in
 * sorveglianza); boot_fail si toglie come in do_reboot: il passaggio alla seconda app è un'uscita
 * voluta, e il riavvio della prova 2d lo fa la seconda app. Non torna. */
static void ota_seconda(const char *cmd, const char *args)
{
	const char *why = dwota_busy()         ? "una prova è in corso"
	                  : dwp_refresh_busy() ? "rinnovo dell'accesso PSN in corso, riprova fra un minuto"
	                  : g_registering      ? "registrazione di una console in corso"
	                  : g_streaming        ? "partita in corso"
	                                       : NULL;
	if (why) {
		DW_LOGW("otaprova: seconda rifiutato: %s", why);
		log_done(cmd);
		return;
	}
	uint64_t t0a = (uint64_t)sceKernelGetSystemTimeWide();
	int flag = DW_LANCIO_FLAG, attesa = 0;
	if (dwota_seconda_prepare(args, t0a, &flag, &attesa) < 0) {
		log_done(cmd); /* Dreamware resta aperto: niente è stato toccato, o è stato tolto */
		return;
	}
	DW_LOGI("otaprova: seconda: chiusura come all'uscita (Wi-Fi, grafica, registro), poi apertura di Dreamware "
	        "Aggiornamento (%s, flag 0x%x)",
	        DW_AGG_URI, (unsigned)flag);
	g_passaggio_cmd = cmd;
	chiudi_per_passaggio("otaprova");
	sceIoRemove(BOOT_FAIL); /* uscita pulita: qui è una prova chiesta dal PC, non un aggiornamento vero */
	dwota_seconda_before_launch((uint64_t)sceKernelGetSystemTimeWide(), flag);
	int r1 = sceAppMgrLaunchAppByUri(flag, DW_AGG_URI), r2 = 0;
	bool tried2 = r1 < 0;
	if (tried2) { /* ripiego solo su errore, con l'altro flag */
		sceKernelDelayThread(10000);
		r2 = sceAppMgrLaunchAppByUri(flag == DW_LANCIO_FLAG ? DW_LANCIO_FLAG_RIPIEGO : DW_LANCIO_FLAG, DW_AGG_URI);
	}
	if (dwota_seconda_after_launch(r1, r2, tried2) && attesa > 0) {
		/* misura: chi lancia resta vivo? (nessuna scrittura prima della fine dell'attesa) */
		for (int ms = 0; ms < attesa; ms += 100)
			sceKernelDelayThread(100000);
		dwota_seconda_alive(attesa);
	}
	sceKernelExitProcess(0);
}
#endif

int main(int argc, char *argv[])
{
	uint64_t t_main = (uint64_t)sceKernelGetSystemTimeWide(); /* prove OTA: ritorno dal programma di prova */
	dwl_init_log();
	DW_LOGI("Dreamware %s (serie %d)", DW_VERSIONE, DW_SERIE);
	dw_lista_inizia(&g_lista); /* prima di ogni build_model: velocità e "nessuna voce premuta" */
#if DW_BUILD_SVILUPPO
	dwota_guasto(DWOTA_PRIMA, 0); /* "otaprova guasto": di solito un file che non c'è */
#endif
	/* aggiornamenti OTA, prima di tutto il resto: con un'installazione a metà i file di Dreamware possono essere
	 * misti, e si deve passare a Dreamware Aggiornamento prima di font, certificati, rete e dwps. Senza niente in
	 * sospeso (il caso normale) costa qualche stat; con un passaggio da fare non torna */
	char pend[80], bf[16] = ""; /* ux0:data/dreamware è fuori dalla guardia degli aggiornamenti: il segno lo legge main */
	dwo_avvio(dwota_tieni_in_prova(), marker_read(DWPS_PENDING, pend, sizeof(pend)) ? pend : NULL, dwps_salta,
	          marker_read(BOOT_FAIL, bf, sizeof(bf)) ? atoi(bf) : 0);
#if DW_BUILD_SVILUPPO
	dwota_guasto(DWOTA_DOPO, 0);
#endif
	/* aggiornamenti OTA (specifica tappa 3, punto 3): il canale stabile non ha ancora un indirizzo (il
	 * repository dei rilasci non esiste): nessuna ricerca, e il registro lo dice */
	if (!dw_ota_canale_repo(DW_OTA_CANALE_STABILE))
		DW_LOGI("ota: canale stabile senza indirizzo (repository dei rilasci non ancora creato): nessuna ricerca "
		        "degli aggiornamenti");
	dwota_on_start(argc, argv, t_main, DW_VERSIONE); /* senza argomenti (il caso normale) non fa niente */
	dwota_start_checks(); /* prove OTA: crash voluti della prova 4 (prima di dati, grafica e rete) */
	sceKernelCreateLwMutex(&C.mtx, "dw_cons", 0, 0, NULL);
	ensure_data_dir();
	settings_load();
	lng_scegli(S.lingua);
	lng_sistema_leggi(); /* prima di ogni scritta */
	dwo_lingua_accorda(S.lingua);
	dwm_set_threshold(S.mic_thr); /* soglia del microfono scelta dall'utente (vale per ogni partita) */
	V.t0 = dw_time_us();
	uig_mem_log("avvio, prima dell'interfaccia");
	if (!uig_init()) {
		DW_LOGE("interfaccia non disponibile");
		dw_sleep_ms(3000);
		sceKernelExitProcess(0);
		return 0;
	}
	dwota_on_ui_ready(); /* solo dopo un ritorno dal programma di prova */
	sceCtrlSetSamplingMode(SCE_CTRL_MODE_ANALOG_WIDE);
	uisnd_init();
	uisnd_set_enabled(S.sounds);
	g_th = &THEMES[S.theme]; /* tema salvato: colori e fondo */
	uig_set_theme(&g_th->bg);
	uig_mem_log("avvio, interfaccia pronta");
	/* memoria del video, presa ora che la CDRAM è libera e tenuta fino all'uscita:
	 * decoder 12 MiB (quanto chiede con la configurazione 2, 11 MiB senza), 4
	 * framebuffer da 2 MiB e il buffer degli AU */
	dwv_reserve(12 * 1024 * 1024);
	uig_mem_log("avvio, memoria del video riservata");
	{
		/* tempi dall'accensione (per l'avvio automatico) e stato della radio
		 * all'apertura: solo letture, il registro non si scrive mai */
		uint64_t up = (uint64_t)sceKernelGetSystemTimeWide();
		int wifi_flag = -1, flight = -1;
		sceRegMgrGetKeyInt("/CONFIG/NET", "wifi_flag", &wifi_flag);
		sceRegMgrGetKeyInt("/CONFIG/SYSTEM", "flight_mode", &flight);
		DW_LOGI("avvio: Dreamware aperto %u,%u s dopo l'accensione; registro: wifi_flag %d, flight_mode %d",
		        (unsigned)(up / 1000000), (unsigned)(up / 100000 % 10), wifi_flag, flight);
	}
	/* autoboot.skip e settings.open li ha già tolti dwo_avvio */
	sceTouchSetSamplingState(SCE_TOUCH_PORT_FRONT, SCE_TOUCH_SAMPLING_STATE_START);
	/* aperto subito dopo l'accensione (dall'avvio automatico): schermata di blocco
	 * di Dreamware al posto di quella di Sony */
	if ((uint64_t)sceKernelGetSystemTimeWide() < 120000000ULL)
		V.lock = true;
	ps_plugin_load();
	if (g_ps_plugin_blocked)
		toast(TOAST_WARN, ott_testo(lng_lingua(), OTT_T_PS_MALE)); /* si riprova da Dreamware > Tasto PS */
	dwboot_check();
	g_apertura = avv_guarda(dwo_dwboot_acceso(), NULL); /* di solito dwboot c'è: allora non legge niente */
	blocco_leggi();
	menu_ps_lock(appliance_mode());
	power_menu_lock(true, false);
	dwdia_avvio(); /* solo sviluppo: il diario di rete, se è stato acceso con "otaprova diario on" */
	DW_LOGD("rete: avvio: inizio");
	if (dw_net_init() != DW_OK)
		DW_LOGE("rete non disponibile");
	/* Niente attese: l'XMB parte subito anche senza Wi-Fi (in alto lo stato, la
	 * partita chiede il Wi-Fi). Log e comandi dal PC partono al collegamento. */
	net_poll(); /* stato della rete subito (e log dal PC se c'è già il Wi-Fi) */
	DW_LOGD("rete: avvio: fine");
	dwdia_campiona();
	if (sceIoGetstat(WIFI_PS_MARK, &(SceIoStat){0}) >= 0) {
		/* l'ultima partita non ha riacceso il risparmio energetico del Wi-Fi */
		DW_LOGW("wifi: la partita precedente non si è chiusa bene: riaccendo il risparmio energetico");
		g_wifi_restore_pending = true;
		wifi_restore_try("avvio");
	}
	sgr_avvio();
	dati_cifra();
	load_registrations();
	g_account_set = account_c_e();
	dwp_init(); /* Account PSN: solo lo stato del file, il rinnovo parte con il Wi-Fi */
#if DW_STRUMENTI
	SceIoStat wst;
	if (sceIoGetstat(DATA_DIR "/debug_wd", &wst) >= 0) { /* solo per le diagnosi: crea il file per attivarlo */
		sceIoRemove(DATA_DIR "/wd.txt");
		SceUID wd = sceKernelCreateThread("dw_watchdog", watchdog_thread, 100, 16 * 1024, 0, 0, NULL);
		if (wd >= 0)
			sceKernelStartThread(wd, 0, NULL);
		DW_LOGI("diagnosi: registro di emergenza attivo (%s/wd.txt)", DATA_DIR);
	}
#endif
	SceUID pth = sceKernelCreateThread("dw_power", power_thread, 160, 16 * 1024, 0, SCE_KERNEL_CPU_MASK_USER_0, NULL);
	if (pth >= 0)
		sceKernelStartThread(pth, 0, NULL);
	SceUID th = sceKernelCreateThread("dw_search", search_thread, 160, 64 * 1024, 0, SCE_KERNEL_CPU_MASK_USER_0, NULL);
	if (th >= 0)
		sceKernelStartThread(th, 0, NULL);
	static const dwo_ganci GANCI = {ota_messaggio, ota_finestra, ota_occupato, ota_delicato, chiudi_per_passaggio};
	dwo_imposta(&GANCI);
	ota_voce_rileggi(); /* voce Aggiornamenti: di solito qualche stat */

	unsigned prev = 0;
	uint64_t last = dw_time_us(), next_repeat = 0;
	lista_dito_via(); /* il dito già appoggiato all'apertura non conta */
	while (!g_quit) {
		g_main_ticks++;
		net_poll();
		if (g_bright_stale) { /* all'avvio e al ritorno dalle Impostazioni di Sony */
			g_bright_stale = false;
			brightness_read();
		}
		g_console_view = g_lista.cat == 0;
		avvio_riuscito();
		/* un popup alla volta: prima il messaggio di un aggiornamento, se c'è, e finché è in vista si aspetta */
		if (T.dopo.text[0] && !T.cur.text[0]) {
			toast_centro(T.dopo.kind, T.dopo.text);
			T.dopo.text[0] = '\0';
		}
		if (g_riattivato && !T.cur.text[0] && !dwo_messaggio_in_arrivo()) {
			g_riattivato = false;
			toast(TOAST_OK, TXT(TX_AVVIO_AUTOMATICO_RIATTIVATO));
		}
#if DW_BUILD_SVILUPPO
		dwota_guasto(DWOTA_MENU, dw_time_us() - V.t0);
#endif
		uint64_t now_us = dw_time_us();
		float dt = clampf((float)(now_us - last) / 1e6f, 0.0f, 0.1f);
		last = now_us;
		build_model();
		SceCtrlData pad;
		memset(&pad, 0, sizeof(pad));
		pad.lx = pad.ly = 128;
		unsigned b = sceCtrlPeekBufferPositive(0, &pad, 1) >= 0 ? pad.buttons : 0;
		unsigned pressed = b & ~prev;
		prev = b;
#if DW_STRUMENTI
		static bool fake_x; /* comando "ok" dal PC (prove): come premere X */
		if (fake_x) {
			pressed |= SCE_CTRL_CROSS;
			fake_x = false;
		}
#endif
		lock_take_pending(); /* standby arrivato durante lo swap: blocco su prima di guardare i tasti */
		lock_on_resume();
		if (take_power_hold()) { /* tasto di accensione tenuto: la nostra finestra al posto di quella di Sony */
			power_dialog();
			prev = ~0u;
			pressed = 0;
			b = 0;
			lista_dito_via();
			last = dw_time_us();
		}
		bool was_locked = V.lock; /* il dito del tocco che sblocca non vale per l'XMB */
		if (V.lock) { /* bloccato: niente navigazione, solo lo sblocco */
			lock_input(pressed);
			pressed = 0;
			b = 0;
			pad.lx = pad.ly = 128;
		}
		/* appena sbloccato: per un attimo X e tocchi non aprono niente (una pressione
		 * di troppo dopo le tre dello sblocco non deve collegarsi a una PS5) */
		bool just_unlocked = V.unlock_ms && dw_time_ms() - V.unlock_ms < UNLOCK_GUARD_MS;
		if (just_unlocked)
			pressed &= ~(SCE_CTRL_CROSS | SCE_CTRL_TRIANGLE);
		/* frecce con ripetizione, anche dalla levetta sinistra */
		if (pad.lx < 50)
			b |= SCE_CTRL_LEFT;
		else if (pad.lx > 205)
			b |= SCE_CTRL_RIGHT;
		if (pad.ly < 50)
			b |= SCE_CTRL_UP;
		else if (pad.ly > 205)
			b |= SCE_CTRL_DOWN;
		unsigned dirs = b & (SCE_CTRL_LEFT | SCE_CTRL_RIGHT | SCE_CTRL_UP | SCE_CTRL_DOWN);
		static unsigned prev_dirs;
		static uint64_t dirs_since; /* freccia tenuta da: dopo 1,2 s la ripetizione accelera */
		unsigned step = dirs & ~prev_dirs;
		unsigned fresh = step; /* frecce appena premute (senza le ripetizioni) */
		uint64_t now = dw_time_ms();
		if (step) {
			next_repeat = now + 320;
			dirs_since = now;
		} else if (dirs && now >= next_repeat) {
			step = dirs;
			next_repeat = now + (now - dirs_since > 1200 ? 50 : 95);
		}
		prev_dirs = dirs;
		/* tasti e dito al menu (dw/lista.h); con il blocco su, o appena tolto, il dito non conta */
		static const unsigned FRECCE[4][2] = {{SCE_CTRL_UP, DW_LISTA_SU}, {SCE_CTRL_DOWN, DW_LISTA_GIU}, {SCE_CTRL_LEFT, DW_LISTA_SINISTRA},
		                                      {SCE_CTRL_RIGHT, DW_LISTA_DESTRA}};
		unsigned frecce = 0, nuove = 0;
		for (int i = 0; i < 4; i++) {
			frecce |= step & FRECCE[i][0] ? FRECCE[i][1] : 0u;
			nuove |= fresh & FRECCE[i][0] ? FRECCE[i][1] : 0u;
		}
		int dx = 0, dy = 0;
		const bool dito = touch_read(&dx, &dy);
		const dw_lista_giro giro = {
		    .ms = (uint32_t)dw_time_ms(),
		    .dt = dt,
		    .frecce = frecce,
		    .nuove = nuove,
		    .conferma = (pressed & SCE_CTRL_CROSS) != 0,
		    .altro = (pressed & ~(SCE_CTRL_CROSS | SCE_CTRL_UP | SCE_CTRL_DOWN | SCE_CTRL_LEFT | SCE_CTRL_RIGHT)) != 0,
		    .giu = dito,
		    .x = dx,
		    .y = dy,
		    .senza_dito = was_locked || V.lock || just_unlocked,
		    .wifi_x = g_wifi_x,
		    .cerca_x = g_search_hint_x >= 0 ? g_search_hint_x - 16 : -1,
		    .messaggio = toast_centro_zona(),
		};
		const unsigned ev = dw_lista_comandi(&g_lista, &giro);
		if (ev & DW_LISTA_E_CATEGORIA)
			uisnd_play(UISND_CATEGORY);
		else if (ev & DW_LISTA_E_VOCE)
			uisnd_play(UISND_MOVE);
		if ((pressed & SCE_CTRL_CIRCLE) || (ev & DW_LISTA_E_MESSAGGIO))
			toast_centro_chiudi(); /* O nel menu non fa altro */
		const int n = g_cat[g_lista.cat].n;
		if ((ev & DW_LISTA_E_APRI) && n > 0) {
			item_t it = g_cat[g_lista.cat].items[g_lista.voce[g_lista.cat]];
			if (it.action != ACT_NONE && it.action != ACT_SOUNDS) /* "Suoni dei menu" suona da sé, se acceso */
				uisnd_play(UISND_SELECT);
			activate(&it);
			prev = ~0u; /* i tasti tenuti al ritorno non contano come nuove pressioni */
			lista_dito_via(); /* né il dito appoggiato */
			last = dw_time_us();
		} else if ((ev & DW_LISTA_E_CERCA) || ((pressed & SCE_CTRL_TRIANGLE) && g_lista.cat == 0)) {
			console_search(); /* triangolo, o il tocco su "{^} cerca le PS5" */
		}
		/* Account PSN: rinnovo dell'accesso a ogni accensione (e al risveglio se l'access token
		 * sta per scadere), in un thread, appena c'è il Wi-Fi (l'XMB non aspetta); se Sony lo
		 * rifiuta, una finestra lo dice una volta */
		if (g_psn_refresh_wanted && V.net_state == SCE_NETCTL_STATE_CONNECTED && !dwo_rete_occupata()) {
			/* mai due TLS insieme: prima finisce un controllo automatico degli aggiornamenti (al risveglio si ferma) */
			/* niente se l'account non è collegato */
			if (g_psn_refresh_wanted == 1)
				dwp_refresh_start();
			else
				dwp_refresh_start_if(30 * 60);
			g_psn_refresh_wanted = 0;
		}
		if (!V.lock && !just_unlocked && dwp_take_rejected_notice()) {
			dialog4_t d = {TXT(TX_RIFAI_L_ACCESSO_ALL_ACCOUNT_PSN), TXT(TX_SONY_NON_ACCETTA_PIU_L_ACCESSO),
			               TXT(TX_PER_GIOCARE_FUORI_CASA_RIFALLO), NULL, TXT(TX_RIFAI_L_ACCESSO), TXT(TX_PIU_TARDI), NULL,
			               false, NULL, false};
			if (confirm(&d))
				psn_login_flow();
			prev = ~0u;
			lista_dito_via();
			last = dw_time_us();
		}
		/* "Registra di nuovo" rimandato dalla schermata di blocco (ID account cambiato da un accesso
		 * finito dietro il blocco): le domande riprendono dopo lo sblocco */
		if (!V.lock && !just_unlocked && g_rereg_next >= 0) {
			offer_reregister_all(g_rereg_next);
			prev = ~0u;
			lista_dito_via();
			last = dw_time_us();
		}
		/* aggiornamenti OTA: messaggi, finestra "Aggiornamento non finito", conferma della versione nuova. Senza niente
		 * in sospeso è un confronto; mai in partita (play() è dentro questo stesso ciclo) */
		dwo_passo_menu(dw_time_us(), V.t0, g_resume_n,
		               lock_up() || just_unlocked || T.cur.text[0] != '\0' || T.dopo.text[0] != '\0');
		if (g_ota_finestra) {
			g_ota_finestra = false;
			prev = ~0u;
			lista_dito_via();
			last = dw_time_us();
		}
		dati_passo(); /* dopo la conferma di un aggiornamento: da qui i dati si cifrano */
		if (dati_finestre(just_unlocked)) {
			prev = ~0u;
			lista_dito_via();
			last = dw_time_us();
		}
		if (update_prepara(just_unlocked) || apertura_proponi(just_unlocked)) {
			prev = ~0u;
			lista_dito_via();
			last = dw_time_us();
		}
		ota_voce_passo();
		ota_auto_passo(just_unlocked); /* dopo la riga sopra: usa la copia di ricorda.txt appena riletta */
		/* un download finito dietro la schermata di blocco: la sua finestra dopo lo sblocco */
		if (!V.lock && !just_unlocked && PG.dopo != PG_CHIUDI) {
			ota_pagina(PG.dopo);
			prev = ~0u;
			lista_dito_via();
			last = dw_time_us();
		}
		static uint64_t wifi_retry_ms;
		if (g_wifi_restore_pending && dw_time_ms() >= wifi_retry_ms) {
			wifi_retry_ms = dw_time_ms() + 5000; /* ogni 5 s finché non riesce */
			wifi_restore_try("riprovando");
		}
#if DW_STRUMENTI
		char cmd[128];
		if (comando_pc(cmd, sizeof(cmd))) { /* dal PC, per le prove */
			bool done_later = false; /* "# fatto" lo scrive la prova stessa, alla fine */
			if (strncmp(cmd, "play ", 5) == 0) {
				play(atoi(cmd + 5));
				prev = ~0u; /* come dopo X: i tasti tenuti al ritorno non sono pressioni nuove */
				last = dw_time_us();
			}
			else if (strncmp(cmd, "playpsn ", 8) == 0) { /* playpsn N: la console N via Internet anche se è in casa */
				g_force_psn = true;
				play(atoi(cmd + 8));
				g_force_psn = false;
				prev = ~0u;
				last = dw_time_us();
			}
			else if (strncmp(cmd, "appcheck ", 9) == 0) /* il codice del sistema per un'app che c'è o che non c'è (installa_update.c) */
				iup_chiedi(cmd + 9);
			else if (strncmp(cmd, "lingua ", 7) == 0) { /* lingua 0|1|2: come la voce Lingua (0 = Automatica) */
				S.lingua = atoi(cmd + 7) == 1 ? DWT_SOLO_IT : atoi(cmd + 7) == 2 ? DWT_SOLO_EN : DWT_AUTO;
				settings_save();
				lingua_cambia();
			}
			else if (strcmp(cmd, "vetrina") == 0 || strncmp(cmd, "vetrina ", 8) == 0) /* vetrina [NOME]: PS5 d'esempio per le foto */
				dw_strlcpy(g_vetrina, cmd[7] ? cmd + 8 : "", sizeof(g_vetrina));
			else if (strcmp(cmd, "larghezze") == 0) /* font di sistema, per core/tests/testi_larghezze.h */
				larghezze_log();
			else if (strncmp(cmd, "guastofinto ", 12) == 0) { /* guastofinto N [MINUTI]: la finestra di psn_fail_message per lo stato N */
				guasto_finto(cmd + 12);
				prev = ~0u;
				last = dw_time_us();
			}
			else if (strcmp(cmd, "psnlogin") == 0) { /* la finestra del QR (Console > Account PSN > Collega) */
				psn_login_flow();
				prev = ~0u;
				last = dw_time_us();
			}
			else if (strncmp(cmd, "psnfake", 7) == 0) { /* psnfake [SECONDI]: avanzamento via Internet finto */
				psn_fake_progress(cmd[7] == ' ' ? atoi(cmd + 8) : 20);
				prev = ~0u;
				last = dw_time_us();
			}
#if DW_BUILD_SVILUPPO
			else if (strncmp(cmd, "aggfinto", 8) == 0 && (cmd[8] == ' ' || cmd[8] == '\0')) {
				/* aggfinto elenco | NOME [N] | dnslento [pagina]: finestre e messaggi degli aggiornamenti con dati finti */
				done_later = finto_comando(cmd);
				prev = ~0u;
				lista_dito_via();
				last = dw_time_us();
			}
#endif
			else if (strncmp(cmd, "nopsn", 5) == 0) { /* nopsn [1|0]: prove in casa senza ripiego via Internet */
				if (cmd[5] == ' ')
					g_no_psn_test = atoi(cmd + 6) != 0;
				DW_LOGI("prova: ripiego via Internet %s", g_no_psn_test ? "spento (come senza account PSN)" : "normale");
			}
			else if (strncmp(cmd, "rcvbuf", 6) == 0) { /* rcvbuf [N]: buffer di ricezione delle prossime partite */
				if (cmd[6] == ' ')
					g_rcvbuf_test = atoi(cmd + 7);
				DW_LOGI("prova: buffer di ricezione delle prossime partite: %s (%d)",
				        g_rcvbuf_test == 0 ? "il più grande accettato" : g_rcvbuf_test < 0 ? "quello del sistema" : "chiesto",
				        g_rcvbuf_test);
			}
			else if (strcmp(cmd, "mtu") == 0 || strncmp(cmd, "mtu ", 4) == 0) { /* mtu [N]: MTU delle prossime partite (0 = di serie) */
				if (cmd[3] == ' ') {
					char *end;
					long v = strtol(cmd + 4, &end, 10);
					while (*end == ' ')
						end++;
					if (end != cmd + 4 && *end == '\0' && v >= 0 && v <= DW_STREAM_MTU_TEST_MAX &&
					    (v == 0 || dw_stream_mtu_test_ok((int)v)))
						g_mtu_test = (int)v;
					else
						DW_LOGW("prova: mtu \"%.16s\" non accettato (0 = di serie, oppure da %d a %d): niente cambio",
						        cmd + 4, DW_STREAM_MTU_TEST_MIN, DW_STREAM_MTU_TEST_MAX);
				}
				if (g_mtu_test)
					DW_LOGI("prova: MTU delle prossime partite %d, in casa e via PSN (mtu 0 = di serie)", g_mtu_test);
				else
					DW_LOGI("prova: MTU delle prossime partite di serie: %d in casa, %d via PSN", DW_STREAM_MTU_HOME,
					        DW_STREAM_MTU_REMOTE);
			}
			else if (strcmp(cmd, "audiomodo") == 0 || strncmp(cmd, "audiomodo ", 10) == 0) /* audiomodo [0|1]: audio di gioco di prima o nuovo */
				audio_mode_cmd(cmd);
			else if (strcmp(cmd, "mem") == 0) { /* memoria libera, glifi creati, fluidità dal comando precedente */
				uig_mem_log("comando");
				uig_frames_log(true);
			}
			else if (strncmp(cmd, "logsrv", 6) == 0) { /* logsrv [riapri]: stato del server del registro; riapri = come un cambio di rete */
				dwl_server_log();
				if (strcmp(cmd + 6, " riapri") == 0)
					dwl_reopen();
			}
			else if (strcmp(cmd, "psnstate") == 0) /* stato dell'accesso PSN (mai i token) */
				DW_LOGI("prova: account PSN %s%s; ultimo rinnovo: %s",
				        dwp_get_state() == DWP_LINKED     ? "collegato"
				        : dwp_get_state() == DWP_REJECTED ? "da ricollegare"
				                                          : "non collegato",
				        dwp_refresh_busy() ? " (rinnovo in corso)" : "",
				        dwp_refreshed() ? dw_psn_auth_status_str(dwp_refresh_result()) : "nessuno");
			else if (strncmp(cmd, "tlscheck", 8) == 0) /* tlscheck [GIRI] [ora=GIORNI] [host=NOME|github] [attesa=MS] [ca=..] [riserva=..]: TLS, in un thread (tls_vita.c) */
				done_later = dwtls_check_start(cmd);
			else if (strncmp(cmd, "otaprova", 8) == 0 && (cmd[8] == ' ' || cmd[8] == '\0')) { /* otaprova ...: prove OTA, solo sviluppo (otaprova.c) */
				if (strncmp(cmd + 8, " lancia", 7) == 0 && (cmd[15] == ' ' || cmd[15] == '\0')) {
					ota_launch(cmd, cmd[15] == ' ' ? cmd + 16 : ""); /* se il passaggio riesce non torna */
					done_later = true;                             /* "# fatto" lo scrive ota_launch */
				} else if (strncmp(cmd + 8, " seconda", 8) == 0 && (cmd[16] == ' ' || cmd[16] == '\0')) {
					ota_seconda(cmd, cmd[16] == ' ' ? cmd + 17 : ""); /* preparato, non torna */
					done_later = true;                              /* "# fatto" lo scrive ota_seconda */
#if DW_BUILD_SVILUPPO
				} else if (strncmp(cmd + 8, " installa", 9) == 0 && (cmd[17] == ' ' || cmd[17] == '\0')) {
					ota_installa_cmd(cmd, cmd[17] == ' ' ? cmd + 18 : "", false); /* pronto, non torna */
					done_later = true;
					last = dw_time_us();
				} else if (strncmp(cmd + 8, " ripristina", 11) == 0 && (cmd[19] == ' ' || cmd[19] == '\0')) {
					ota_installa_cmd(cmd, cmd[19] == ' ' ? cmd + 20 : "", true);
					done_later = true;
					last = dw_time_us();
#endif
				} else
					done_later = dwota_command(cmd);
			}
			else if (strcmp(cmd, "exit") == 0)
				g_quit = true;
			else if (strcmp(cmd, "ok") == 0)
				fake_x = true;
			else if (strcmp(cmd, "lock") == 0) /* prova: schermata di blocco */
				V.lock = true;
			else if (strncmp(cmd, "batt ", 5) == 0) { /* prova degli avvisi: batteria finta (0 = vera; c = in carica) */
				g_bat_fake = atoi(cmd + 5);
				g_bat_fake_chg = strstr(cmd + 5, " c") != NULL;
			}
			else if (strncmp(cmd, "netfake ", 8) == 0) /* prova degli avvisi: Wi-Fi finto in alto (-1 = vero) */
				g_net_fake = atoi(cmd + 8);
			else if (strncmp(cmd, "toast ", 6) == 0 || strncmp(cmd, "toastcentro ", 12) == 0) {
				/* prova dei popup: toast ok|avviso|info TESTO; toastcentro = come quelli degli aggiornamenti */
				const bool centro = cmd[5] == 'c';
				const char *q = cmd + (centro ? 12 : 6);
				int kind = strncmp(q, "ok ", 3) == 0 ? TOAST_OK : strncmp(q, "avviso ", 7) == 0 ? TOAST_WARN : TOAST_INFO;
				const char *sp = strchr(q, ' ');
				toast_in(kind, sp ? sp + 1 : q, centro);
			}
			else if (strncmp(cmd, "toastfermo ", 11) == 0) /* prova dei popup: animazione ferma a MS ms (-1 = no) */
				g_toast_fermo = atoi(cmd + 11);
			else if (strcmp(cmd, "mic on") == 0 || strcmp(cmd, "mic off") == 0) { /* come In gioco > Microfono */
				S.mic = cmd[5] == 'n';
				settings_save();
				DW_LOGI("prova: microfono %s", S.mic ? "acceso" : "spento");
			}
			else if (strcmp(cmd, "micstat") == 0) /* stato, contatori e configurazione del microfono */
				mic_stat_log();
			else if (strncmp(cmd, "micset", 6) == 0) /* micset chiave=valore ...: configurazione del microfono */
				mic_set_from(cmd + 6);
			else if (strncmp(cmd, "micsoglia ", 10) == 0) { /* come In gioco > Soglia del microfono */
				int lv;
				if (mic_thr_parse(cmd + 10, &lv)) {
					mic_thr_set(lv);
					settings_save();
				}
			}
			else if (strncmp(cmd, "micbarprova", 11) == 0) {
				/* micbarprova [DBFS [aperto] [rumore DBFS]]: barra finta in menuprev; il rumore di
				 * fondo finto (di serie -85) sposta il segno come in partita */
				const char *a = cmd + 11, *rn = strstr(a, "rumore");
				float db = 0.0f, nz = MIC_FAKE_NOISE_DB;
				if (rn && sscanf(rn + 6, "%f", &nz) != 1)
					nz = MIC_FAKE_NOISE_DB;
				g_meter_fake_noise = nz;
				/* la soglia del pacchetto non conta: draw_menu la calcola dal rumore finto */
				g_meter_fake = sscanf(a, "%f", &db) == 1 ? dw_voice_meter_pack(db, strstr(a, "aperto") != NULL, 0.0f) : 0;
				DW_LOGI("prova: barra della soglia %s, rumore di fondo finto %.0f dBFS", g_meter_fake ? "finta" : "tolta",
				        (double)g_meter_fake_noise);
			}
			else if (strcmp(cmd, "micinfo") == 0) { /* via d'ingresso e cuffie adesso, senza aprire la porta */
				int route = 0;
				bool hp = false;
				dwm_probe_route(&route, &hp);
				DW_LOGI("microfono: via %s (%d), cuffie %s", dwm_route_name(route), route,
				        hp ? "sì" : "no (o il sistema non lo dice alle app)");
			}
			else if (strncmp(cmd, "micbench", 8) == 0) { /* micbench [FRAME] [MHZ]: tempo di Opus e della pulizia */
				int frames = 200, mhz = 0;
				sscanf(cmd + 8, "%d %d", &frames, &mhz);
				dwm_bench(frames, mhz);
				prev = ~0u;
				last = dw_time_us();
			}
			else if (strcmp(cmd, "micporte") == 0) { /* porte di sceAudioIn che si aprono, con i codici */
				dwm_probe_ports();
				prev = ~0u;
				last = dw_time_us();
			}
			else if (strncmp(cmd, "micrec", 6) == 0) { /* micrec [SECONDI] [raw]: WAV dal microfono (al massimo 10 s) */
				bool raw = strstr(cmd + 6, "raw") != NULL;
				dwm_record(cmd[6] == ' ' ? atoi(cmd + 7) : 5, raw, raw ? DATA_DIR "/mic_raw48.wav" : DATA_DIR "/mic_voice.wav");
				prev = ~0u;
				last = dw_time_us();
			}
			else if (strncmp(cmd, "forza", 5) == 0) { /* prova: il pannello posteriore misura la pressione? (forza N secondi) */
				int secs = atoi(cmd + 5);
				if (secs <= 0 || secs > 60)
					secs = 20;
				sceTouchSetSamplingState(SCE_TOUCH_PORT_BACK, SCE_TOUCH_SAMPLING_STATE_START);
				DW_LOGI("prova: pressione del pannello posteriore per %d s", secs);
				static uint8_t fmax_id[256];
				static uint64_t t0_id[256];
				static int x0_id[256], y0_id[256], x1_id[256], y1_id[256];
				SceTouchPanelInfo pi;
				memset(&pi, 0, sizeof(pi));
				if (sceTouchGetPanelInfo(SCE_TOUCH_PORT_BACK, &pi) < 0 || pi.maxAaX <= pi.minAaX || pi.maxAaY <= pi.minAaY) {
					pi.minAaX = 0; pi.maxAaX = 1919; pi.minAaY = 108; pi.maxAaY = 889;
				}
				static bool on_id[256];
				memset(on_id, 0, sizeof(on_id));
				unsigned samples = 0, logged = 0;
				uint8_t fmin = 255, fmax = 0;
				uint64_t until = dw_time_ms() + (uint64_t)secs * 1000;
				while (dw_time_ms() < until && !g_quit) {
					SceTouchData t;
					bool now_on[256] = {false};
					if (sceTouchPeek(SCE_TOUCH_PORT_BACK, &t, 1) > 0)
						for (unsigned i = 0; i < t.reportNum && i < SCE_TOUCH_MAX_REPORT; i++) {
							uint8_t id = t.report[i].id, f = t.report[i].force;
							samples++;
							fmin = f < fmin ? f : fmin;
							fmax = f > fmax ? f : fmax;
							if (!on_id[id]) {
								on_id[id] = true;
								fmax_id[id] = 0;
								t0_id[id] = dw_time_ms();
								x0_id[id] = t.report[i].x;
								y0_id[id] = t.report[i].y;
							}
							x1_id[id] = t.report[i].x;
							y1_id[id] = t.report[i].y;
							if (f > fmax_id[id])
								fmax_id[id] = f;
							now_on[id] = true;
						}
					for (int id = 0; id < 256; id++)
						if (on_id[id] && !now_on[id]) { /* dito sollevato */
							on_id[id] = false;
							if (logged++ < 30)
								DW_LOGI("prova: tocco %u: da x %d%% y %d%% a x %d%% y %d%% (vista dal davanti, y 0 = bordo alto), "
								        "forza %u, durata %u ms", logged,
								        (x0_id[id] - pi.minAaX) * 100 / (pi.maxAaX - pi.minAaX), (y0_id[id] - pi.minAaY) * 100 / (pi.maxAaY - pi.minAaY),
								        (x1_id[id] - pi.minAaX) * 100 / (pi.maxAaX - pi.minAaX), (y1_id[id] - pi.minAaY) * 100 / (pi.maxAaY - pi.minAaY),
								        fmax_id[id], (unsigned)(dw_time_ms() - t0_id[id]));
						}
					frame(NULL, NULL);
				}
				DW_LOGI("prova: pressione: %u letture, forza da %u a %u, %u tocchi", samples, samples ? fmin : 0, fmax, logged);
				sceTouchSetSamplingState(SCE_TOUCH_PORT_BACK, SCE_TOUCH_SAMPLING_STATE_STOP);
			}
			else if (strncmp(cmd, "pwrlock ", 8) == 0) { /* prova: menu di spegnimento di Sony bloccato (1) o libero (0) */
				power_menu_lock(cmd[8] == '1', true);
			}
			else if (strncmp(cmd, "rekeyprev ", 10) == 0) /* prova: finestra "Registra di nuovo" della console N */
				offer_reregister(atoi(cmd + 10), TXT(TX_LA_PS5_HA_RIFIUTATO_LA));
			else if (strcmp(cmd, "accesso") == 0 || strncmp(cmd, "accesso ", 8) == 0) { /* accesso [IP PORTA]: la rete ha una pagina di accesso? */
				AC.host[0] = '\0';
				if (cmd[7] && sscanf(cmd + 8, "%63s %u", AC.host, &AC.porta) != 2)
					AC.host[0] = '\0';
				DW_LOGI("prova: accesso: %s", finestra_accesso(TXT(TX_NON_RIESCO_A_RAGGIUNGERE_PSN)) ? "sì, finestra mostrata" : "no");
				AC.host[0] = '\0';
			}
			else if (strcmp(cmd, "oraprev") == 0) /* prova: finestra "ora sbagliata" dell'accesso PSN (nessuna rete) */
				info_dialog(CLOCK_TITLE, CLOCK_FIX, TXT(TX_POI_RIFAI_L_ACCESSO));
			else if (strncmp(cmd, "menuprev", 8) == 0) { /* menuprev [VOCE|c]: anteprima del menu in gioco (c = conferma di Disconnetti); senza argomento la toglie */
				V.menu_preview = cmd[8] == ' ';
				M.confirm = V.menu_preview && (cmd[9] == 'c' || cmd[9] == 'p'); /* p = Spegnere la Vita? */
				M.confirm_kind = V.menu_preview && cmd[9] == 'p';
				if (V.menu_preview) {
					int si = M.confirm ? MI_DISCONNECT : atoi(cmd + 9);
					M.sel = si >= 0 && si < MI_COUNT ? si : 0;
					M.sel_pos = (float)M.sel;
					volume_read();
					brightness_read();
					net_name_refresh(V.net_state); /* "Wi-Fi: NOME" sotto la batteria: fuori dal gioco solo qui */
				}
			}
			else if (strncmp(cmd, "dectest ", 8) == 0) { /* dectest SECONDI CONSOLE [chiave=valore ...] */
				int secs = 0, ci = 0, used = 0;
				if (sscanf(cmd + 8, "%d %d%n", &secs, &ci, &used) == 2 && secs > 0) {
					memset(&D, 0, sizeof(D));
					D.seconds = secs;
					D.bo = D.flip = D.cdram = D.rp = D.wlan = D.vsync = -1;
					const char *q = cmd + 8 + used;
					char key[16];
					int val, u;
					while (sscanf(q, " %15[a-z]=%d%n", key, &val, &u) == 2) {
						if (strcmp(key, "pull") == 0)
							D.pull = val;
						else if (strcmp(key, "bo") == 0)
							D.bo = val;
						else if (strcmp(key, "flip") == 0)
							D.flip = val != 0;
						else if (strcmp(key, "cdram") == 0)
							D.cdram = val != 0;
						else if (strcmp(key, "nv12") == 0)
							D.nv12 = val != 0;
						else if (strcmp(key, "trace") == 0)
							D.trace = val != 0;
						else if (strcmp(key, "snap") == 0)
							D.snap = val;
						else if (strcmp(key, "keys") == 0)
							D.keys = val != 0;
						else if (strcmp(key, "rp") == 0)
							D.rp = val != 0;
						else if (strcmp(key, "wlan") == 0)
							D.wlan = val != 0;
						else if (strcmp(key, "kbps") == 0)
							D.kbps = val;
						else if (strcmp(key, "vsync") == 0)
							D.vsync = val != 0;
						q += u;
					}
					snprintf(D.desc, sizeof(D.desc), "[pull=%d bo=%d flip=%d cdram=%d nv12=%d rp=%d]", D.pull ? D.pull : 1,
					         D.bo < 0 ? 0 : D.bo, D.flip < 0 ? 1 : D.flip, D.cdram < 0 ? 1 : D.cdram, D.nv12,
					         D.rp < 0 ? 1 : D.rp);
					g_lat_done = false;
					play(ci);
					memset(&D, 0, sizeof(D));
					g_lat_done = false;
					prev = ~0u;
					last = dw_time_us();
				}
			}
			else if (strncmp(cmd, "latplay ", 8) == 0) { /* latplay N CONSOLE: misura della latenza */
				/* latplay N CONSOLE [MHZ] [AU_VUOTI] [NV12] [PAUSA] */
				int nl = 0, ci = 0, arm = 0, pull = 0, nv12 = 0, pause = 0, used = 0;
				int na = sscanf(cmd + 8, "%d %d %d %d %d %d%n", &nl, &ci, &arm, &pull, &nv12, &pause, &used);
				if (na >= 2 && nl > 0) {
					memset(&L, 0, sizeof(L));
					g_lat_done = false;
					L.want = nl;
					L.arm = arm;
					L.pull = pull;
					L.nv12 = nv12 != 0;
					L.pause = pause != 0;
					L.bo = L.cdram = L.flip = L.rp = L.wlan = L.vsync = -1;
					if (na == 6) { /* dopo i 6 numeri: chiave=valore (bo, cdram, flip) */
						const char *q = cmd + 8 + used;
						char key[16];
						int val, u;
						while (sscanf(q, " %15[a-z]=%d%n", key, &val, &u) == 2) {
							if (strcmp(key, "bo") == 0)
								L.bo = val;
							else if (strcmp(key, "cdram") == 0)
								L.cdram = val != 0;
							else if (strcmp(key, "flip") == 0)
								L.flip = val != 0;
							else if (strcmp(key, "rp") == 0)
								L.rp = val != 0;
							else if (strcmp(key, "wlan") == 0)
								L.wlan = val != 0;
							else if (strcmp(key, "kbps") == 0)
								L.kbps = val;
							else if (strcmp(key, "vsync") == 0)
								L.vsync = val != 0;
							else if (strcmp(key, "riposo") == 0)
								L.bed = val != 0;
							q += u;
						}
					}
					play(ci);
					memset(&L, 0, sizeof(L));
					g_lat_done = false;
					prev = ~0u;
					last = dw_time_us();
				}
			}
			else if (strncmp(cmd, "asynctest", 9) == 0) { /* prova da banco del decoder asincrono: asynctest [chiave=valore ...] */
				dwat_opts ao;
				dwat_defaults(&ao);
				const char *q = cmd + 9;
				char key[16];
				int val, used;
				while (sscanf(q, " %15[a-z]=%d%n", key, &val, &used) == 2) {
					if (!dwat_set(&ao, key, val))
						DW_LOGW("asynctest: opzione sconosciuta %s", key);
					q += used;
				}
				dwat_run(&ao);
				prev = ~0u;
				last = dw_time_us();
			}
			else if (strncmp(cmd, "wifi", 4) == 0) { /* prova: wifi = stato; wifi ps=0|1 = risparmio energetico della radio */
				int ps = -1;
				if (sscanf(cmd + 4, " ps=%d", &ps) == 1)
					dwwifi_set_powersave(ps != 0);
				else
					dwwifi_log("comando");
			}
			else if (strcmp(cmd, "asyncscan") == 0) { /* prova: dove sono le funzioni del decoder asincrono (nessuna chiamata) */
				DW_LOGI("decoder asincrono: funzioni per il metodo completo %s",
				        dwa_complete(dwa_get()) ? "TUTTE trovate" : "NON tutte trovate");
			}
			else if (strcmp(cmd, "acct") == 0) { /* prova: c'è un account PSN nella Vita? (il valore non si stampa) */
				uint8_t id[8];
				memset(id, 0, sizeof(id));
				int r = sceRegMgrGetKeyBin("/CONFIG/NP", "account_id", id, sizeof(id));
				bool any = false;
				for (int q = 0; q < 8; q++)
					any = any || id[q];
				DW_LOGI("prova: registro NP account_id 0x%08x, presente: %s", (unsigned)r, any ? "sì" : "no");
				memset(id, 0, sizeof(id));
			}
			else if (strcmp(cmd, "impuri") == 0 || strncmp(cmd, "impuri ", 7) == 0) {
				/* impuri [SUFFISSO]: apre "settings_dlg:" + SUFFISSO come la voce Impostazioni della
				 * PSVITA (stessa funzione), per provare quale pagina si apre; vuoto = pagina
				 * principale. Solo minuscole, cifre, ':' e '_', mai reset, debug, format e le altre
				 * parole vietate, e solo le pagine dell'elenco di core/src/sysuri.c: un suffisso
				 * rifiutato non apre niente. Provati tutti il 2026-12-10 (OSSERVAZIONI): nessuno
				 * apre l'elenco delle reti, solo "wifi::manual" e "wifi::wps" una pagina diversa
				 * dalla principale; voce Wi-Fi tolta. Strumento di sviluppo: si toglie con gli altri
				 * nella build pubblica. */
				const char *suf = cmd[6] == ' ' ? cmd + 7 : "";
				char uri[sizeof(DW_SETTINGS_URI_PREFIX) + DW_SETTINGS_SUFFIX_MAX];
				dw_settings_uri_result ck = dw_settings_uri(suf, uri, sizeof(uri));
				if (ck != DW_SETTINGS_URI_OK) {
					DW_LOGW("prova: impuri \"%s\" rifiutato (%s): Impostazioni non aperte", suf,
					        dw_settings_uri_result_str(ck));
				} else {
					int r = system_settings_open(uri);
					DW_LOGI("prova: impuri (%s): 0x%08x (%s)", uri, (unsigned)r,
					        r < 0 ? "non aperte" : "aperte: guardare la pagina, poi tasto PS per tornare");
				}
				prev = ~0u; /* come dopo X: i tasti tenuti al ritorno non sono pressioni nuove */
				lista_dito_via(); /* né il dito appoggiato */
				last = dw_time_us();
			}
			else if (strncmp(cmd, "shot", 4) == 0) /* shot [nome]: cattura in ux0:data/dreamware */
				uig_capture(cmd[4] == ' ' && cmd[5] ? cmd + 5 : "ux0:data/dreamware/client.rgba");
			else if (strncmp(cmd, "sel ", 4) == 0) { /* sel C I: va alla categoria C, voce I */
				int ci = 0, ii = 0;
				if (sscanf(cmd + 4, "%d %d", &ci, &ii) >= 1 && ci >= 0 && ci < N_CATS)
					dw_lista_vai(&g_lista, ci, ii);
			}
			else
				DW_LOGW("comando sconosciuto: %s", cmd_for_log(cmd));
			if (!done_later)
				log_done(cmd);
		}
#endif
		frame(NULL, NULL); /* con il blocco frame() disegna la schermata di blocco */
	}
	g_quit = true;
	ota_rete_chiudi();
	wifi_restore_try("uscita");
	dwdia_ferma();
	uig_fini();
	dwl_stop();
	sceKernelExitProcess(0);
	return 0;
}
