/* SPDX-License-Identifier: AGPL-3.0-or-later
 * Dreamware — prove OTA (SOLO SVILUPPO, research_notes/Aggiornamenti OTA, sezione 7):
 * nomi in comune fra i comandi "otaprova" del client (vita/client/otaprova.c) e il
 * programma di prova app0:otaprova.self (vita/otaprova/main.c). Il codice vero di
 * Dreamware (dwvita) non include questo file.
 *
 * Tutte le prove lavorano in una cartella a parte, mai in quella dei dati veri, e solo su
 * nomi che cominciano con "otaprova" (ota_nome_ok).
 *
 * File dell'esito (OTA_ESITO), scritto dal programma di prova, una chiave per riga:
 *   formato=1, pid=0x.., nome=0x.. <nome>, argc=N, arg0..arg9=..., primo_otaprova=0|1,
 *   fonte=argv|file|nessuna, appparam=0x.. <testo>, modo=ritorno|attendi|crash|esci|sconosciuto,
 *   secondi=N, blocchi=0|1, t0a=, t0= (assente con il ripiego), t1=, rtc1=, dwps=N;
 *   con attendi: blocco_init= blocco= sblocco= eventi= pause= pausa_max_ms= richiami= tick= font=;
 *   alla fine: fine=ritorno|crash|esci, tfine=, rtcfine=; se serve: errore_ritorno=0x..,0x..
 *   e ritorno_tornato=1; scritte dal client: errore_lancio=0x..,0x.. e lancio_tornato=1.
 * Tempi t* in µs dall'accensione (sceKernelGetSystemTimeWide), rtc* in µs dell'orologio
 * (sceRtcGetCurrentTick, va avanti anche in standby).
 *
 * Strada B, prove 2d, 5 e 4 (OTA_SECONDA_*, OTA_CRASH_*): i file della seconda app Dreamware
 * Aggiornamento (DRMW00002, vita/aggiorna) e dei comandi "otaprova seconda", "seconda-esito" e
 * "crashavvio" del client. Richiesta (client -> DRMW00002): formato=1, modo=prova2d|attendi|
 * ripristina, secondi, riavvio, kb, pausa, blocchi, divieto, flag=0x.., attesa, t0a, rtc0,
 * pid_client. Esito della seconda app: una chiave per riga (formato, app, pid, nome, argc, arg0..3,
 * appparam, dreamware_vivo, fonte, modo, opzioni, t0a, rtc0, tlancio, t1, rtc1, tschermo, le righe
 * della prova, esito, segno_tolto, fine, tfine, rtcfine...). Nella seconda app li usa solo prove.c, quando a chiederlo è
 * "otaprova seconda ...": un lavoro vero e il menu di emergenza scrivono solo ota.log.
 *
 * Tappa 4 (installazione vera): opzioni, guasti e misure M1 e M2 in otaprova_tappa4.h, solo nelle build di
 * sviluppo; qui c'è solo il segno con cui il client ripete la misura M2 all'avvio dopo (OTA_M2_AVVIO).
 */
#ifndef DW_OTAPROVA_COMUNE_H
#define DW_OTAPROVA_COMUNE_H

#include "dwps.h" /* DWPS_TITLEID */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

/* mai la cartella dei dati; nella cartella vera ux0:data/dreamware-ota le prove scrivono solo i tre
 * segni esatti di dwboot_ota.h, mai altri file */
#define OTA_DIR "ux0:data/dreamware-ota-prova"
#define OTA_APP_DIR "ux0:app/" DWPS_TITLEID
#define OTA_SELF "app0:otaprova.self"
#define OTA_SELF_ALT "app0:/otaprova.self"
#define OTA_EBOOT "app0:eboot.bin"
#define OTA_EBOOT_ALT "app0:/eboot.bin"
#define OTA_ARG0 "otaprova"            /* primo argomento, sacrificabile, in andata e in ritorno */
#define OTA_RET_ARG "otaprova-ritorno" /* il client riconosce il ritorno dal programma di prova */
#define OTA_ESITO OTA_DIR "/otaprova_esito.txt"
#define OTA_EVENTI OTA_DIR "/otaprova_eventi.txt"
#define OTA_ARGOMENTI OTA_DIR "/otaprova_argomenti.txt"
#define OTA_NOME_MAX 48
#define OTA_ESITO_MAX 4096   /* il file dell'esito si legge al massimo per 4 KiB */
#define OTA_EVENTI_RIGHE 300 /* righe di eventi scritte al massimo (oltre si contano soltanto) */

/* strada B: seconda app DRMW00002 (prove 2d, 5 e 4) */
#define OTA_SECONDA_RICHIESTA OTA_DIR "/otaprova_seconda.richiesta"
#define OTA_SECONDA_ESITO OTA_DIR "/otaprova_seconda_esito.txt"
#define OTA_SECONDA_EVENTI OTA_DIR "/otaprova_seconda_eventi.txt" /* al massimo OTA_EVENTI_RIGHE righe */
#define OTA_SECONDA_LANCIO OTA_DIR "/otaprova_seconda_lancio.txt" /* client: prima e dopo il lancio */
#define OTA_SECONDA_DWBOOT OTA_DIR "/otaprova_seconda_dwboot.txt" /* fine di dwboot.log copiata da DRMW00002 */
#define OTA_CRASH_CONTATORE OTA_DIR "/otaprova_crashavvio.txt"
#define OTA_CRASH_REGISTRO OTA_DIR "/otaprova_crashavvio.log"
#define OTA_CRASH_MAX 6
#define OTA_CRASH_ATTESA_US 4000000 /* crash voluto 4 s dopo l'apertura: dwboot deve vedere Dreamware aperto */
/* "otaprova crashavvio N ritardo=MS": ms fra l'apertura e il crash, da 0 (crash subito, prima che Dreamware compaia
 * fra le app: dwboot 13 deve riconoscerlo lo stesso) a 4000 (il valore di sempre). Nel contatore come riga "r=MS". */
#define OTA_CRASH_RITARDO_MAX_MS (OTA_CRASH_ATTESA_US / 1000)
#define OTA_APP_NEW OTA_APP_DIR "/otaprova.new"
#define OTA_APP_DAT OTA_APP_DIR "/otaprova.dat"
/* prova 2d, spostamento: scritto nella cartella di prova e rinominato in OTA_APP_NEW (come i .new
 * preparati in ux0:data/dreamware-ota dalla strada B) */
#define OTA_SPOSTA_NEW OTA_DIR "/otaprova_sposta.new"
#define OTA_SPOSTA_KB 64
/* tappa 4, misura M2 con avvio=1: al prossimo avvio del client la misura si rifà subito, appena aperto da
 * DRMW00002 (dopo quanto tempo risulta chiusa? R3 del piano); chi la fa toglie il segno */
#define OTA_M2_AVVIO OTA_DIR "/otaprova_m2.avvio"
#define OTA_SECONDA_RICHIESTA_MAX_US 600000000ULL /* 10 min: una richiesta più vecchia non vale */
#define OTA_SECONDA_SENZA_BLOCCHI_MAX_S 90 /* attendi con blocchi=0: dentro i 2 minuti del segno */

/* chiavi del file dell'esito (vedi sopra) */
#define OTA_K_FORMATO "formato"
#define OTA_K_PID "pid"
#define OTA_K_NOME "nome"
#define OTA_K_ARGC "argc"
#define OTA_K_PRIMO "primo_otaprova"
#define OTA_K_FONTE "fonte"
#define OTA_K_APPPARAM "appparam"
#define OTA_K_MODO "modo"
#define OTA_K_SECONDI "secondi"
#define OTA_K_BLOCCHI "blocchi"
#define OTA_K_T0A "t0a"
#define OTA_K_T0 "t0"
#define OTA_K_T1 "t1"
#define OTA_K_RTC1 "rtc1"
#define OTA_K_DWPS "dwps"
#define OTA_K_BLOCCO_INIT "blocco_init"
#define OTA_K_BLOCCO "blocco"
#define OTA_K_SBLOCCO "sblocco"
#define OTA_K_EVENTI "eventi"
#define OTA_K_PAUSE "pause"
#define OTA_K_PAUSA_MAX "pausa_max_ms"
#define OTA_K_RICHIAMI "richiami"
#define OTA_K_TICK "tick"
#define OTA_K_FONT "font"
#define OTA_K_FINE "fine"
#define OTA_K_TFINE "tfine"
#define OTA_K_RTCFINE "rtcfine"
#define OTA_K_ERR_RITORNO "errore_ritorno"
#define OTA_K_RIT_TORNATO "ritorno_tornato"
#define OTA_K_ERR_LANCIO "errore_lancio"
#define OTA_K_LAN_TORNATO "lancio_tornato"
#define OTA_K_PID_CLIENT "pid_client" /* solo nel file degli argomenti e nella richiesta della seconda app */
/* richiesta ed esito della seconda app (oltre a modo, secondi, blocchi, t0a, t1, rtc1, fonte, fine,
 * tfine, rtcfine, appparam) */
#define OTA_K_RIAVVIO "riavvio"
#define OTA_K_KB "kb"
#define OTA_K_PAUSA "pausa"
#define OTA_K_DIVIETO "divieto"
#define OTA_K_FLAG "flag"
#define OTA_K_ATTESA "attesa"
#define OTA_K_RTC0 "rtc0"
#define OTA_K_TLANCIO "tlancio"
#define OTA_K_TSCHERMO "tschermo"
#define OTA_K_ESITO_S "esito"

/* Nome valido nella cartella di prova: comincia con "otaprova", solo [A-Za-z0-9._-],
 * da 9 a 48 caratteri, nessuna '/', nessun "..". */
static inline bool ota_nome_ok(const char *n, size_t len)
{
	if (!n || len < 9 || len > OTA_NOME_MAX || strncmp(n, "otaprova", 8) != 0)
		return false;
	for (size_t i = 0; i < len; i++) {
		char c = n[i];
		bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '.' ||
		          c == '_' || c == '-';
		if (!ok || (c == '.' && i + 1 < len && n[i + 1] == '.'))
			return false;
	}
	return true;
}

/* Valore della chiave key in un testo "chiave=valore" (una per riga): puntatore al valore
 * e lunghezza fino alla fine della riga (senza '\r'). NULL se la chiave manca. */
static inline const char *ota_kv_find(const char *buf, const char *key, size_t *len)
{
	size_t kl = strlen(key);
	for (const char *p = buf; p && *p;) {
		if (strncmp(p, key, kl) == 0 && p[kl] == '=') {
			const char *v = p + kl + 1;
			size_t n = strcspn(v, "\r\n");
			if (len)
				*len = n;
			return v;
		}
		p = strchr(p, '\n');
		if (p)
			p++;
	}
	return NULL;
}

/* Il valore come testo (troncato a cap - 1). */
static inline bool ota_kv_str(const char *buf, const char *key, char *out, size_t cap)
{
	size_t n = 0;
	const char *v = ota_kv_find(buf, key, &n);
	if (!v || cap == 0)
		return false;
	if (n >= cap)
		n = cap - 1;
	memcpy(out, v, n);
	out[n] = '\0';
	return true;
}

/* Il valore come numero (decimale, o esadecimale con 0x). */
static inline bool ota_kv_u64(const char *buf, const char *key, uint64_t *out)
{
	char s[32];
	if (!ota_kv_str(buf, key, s, sizeof(s)) || !s[0])
		return false;
	char *end = NULL;
	unsigned long long v = strtoull(s, &end, 0);
	if (end == s)
		return false;
	*out = (uint64_t)v;
	return true;
}

/* Copia per il registro di al massimo max byte di in (si ferma al NUL), con il NUL finale in out (cap
 * byte): ASCII stampabile e caratteri UTF-8 validi passano interi (i registri di dwboot e della seconda
 * app sono in italiano); caratteri di controllo (anche U+0080-U+009F), surrogati, forme troppo lunghe e
 * byte non validi diventano '?'. Un carattere tagliato da max o che non sta in out chiude la copia. */
static inline void ota_testo_utf8(char *out, size_t cap, const char *in, size_t max)
{
	if (!out || cap == 0)
		return;
	size_t o = 0, i = 0;
	while (in && i < max && in[i] && o + 1 < cap) {
		unsigned char c = (unsigned char)in[i];
		if (c >= 0x20 && c < 0x7f) {
			out[o++] = (char)c;
			i++;
			continue;
		}
		size_t len = 0;
		uint32_t cp = 0;
		if (c >= 0xC2 && c <= 0xDF) {
			len = 2;
			cp = c & 0x1Fu;
		} else if (c >= 0xE0 && c <= 0xEF) {
			len = 3;
			cp = c & 0x0Fu;
		} else if (c >= 0xF0 && c <= 0xF4) {
			len = 4;
			cp = c & 0x07u;
		}
		if (len == 0) { /* controllo, DEL, continuazione isolata o byte mai valido */
			out[o++] = '?';
			i++;
			continue;
		}
		if (i + len > max || o + len >= cap)
			break; /* tagliato dal limite: meglio niente che mezzo carattere */
		size_t k = 1;
		for (; k < len; k++) {
			unsigned char d = (unsigned char)in[i + k];
			if ((d & 0xC0u) != 0x80u) /* anche il NUL: non si legge oltre */
				break;
			cp = (cp << 6) | (d & 0x3Fu);
		}
		if (k < len) { /* sequenza interrotta: '?' per il primo byte, il resto si guarda da capo */
			out[o++] = '?';
			i++;
			continue;
		}
		uint32_t min = len == 2 ? 0x80u : len == 3 ? 0x800u : 0x10000u;
		if (cp < min || cp > 0x10FFFFu || (cp >= 0xD800u && cp <= 0xDFFFu) || (cp >= 0x80u && cp <= 0x9Fu)) {
			out[o++] = '?'; /* intera ma non ammessa: un solo '?' */
		} else {
			memcpy(out + o, in + i, len);
			o += len;
		}
		i += len;
	}
	out[o] = '\0';
}

#endif
