/* SPDX-License-Identifier: AGPL-3.0-or-later
 * dwcli — strumento a riga di comando per provare il protocollo dal PC.
 *
 *   dwcli discover [--ip A.B.C.D] [--timeout MS]
 *   dwcli register --ip A.B.C.D --pin 12345678 --account-id BASE64 [--out FILE]
 *   dwcli wake --reg FILE
 *   dwcli wake --ip A.B.C.D --regist-key HEX
 *   dwcli ping --ip VITA [--count N] [--interval MS] [--size BYTE]
 *   dwcli vita --ip VITA [--cmd "COMANDO"] [--until TESTO] [--timeout MS]
 *   dwcli session --reg FILE [--ip A.B.C.D] [--seconds N] [--wake]
 *   dwcli play --reg FILE [--ip A.B.C.D] [--wake] [--seconds N] [--diag]
 *   dwcli stream --reg FILE [--ip A.B.C.D] [--seconds N] [--wake] [--out FILE.h264] [--audio FILE.opus]
 *   dwcli mic-file --mic FILE.opus
 *
 * Prova del microfono (play, stream e psn-connect --until frame; vedi mic_cli.h):
 *   --mic FILE.opus [--mic-byte 0|1] [--mic-iniziali] [--mic-buchi ON:OFF] [--mic-alterna S]
 *
 * Gioco fuori casa, solo PC (sviluppo, passi 0-6; vedi psn_cli.c, nat_cli.c, psn_rp_cli.c):
 *   dwcli psn-login [--ca FILE.pem]
 *   dwcli psn-refresh [--ca FILE.pem]
 *   dwcli tls-check [--host NOME] [--ca FILE.pem] [--timeout MS]
 *   dwcli nat [--timeout MS]
 *   dwcli psn-consoles [--ca FILE.pem]
 *   dwcli psn-ws [--seconds N] [--token-errato] [--ca FILE.pem]
 *   dwcli psn-wake --console XXXX [--seconds N] [--ca FILE.pem]
 *   dwcli psn-connect --console XXXX [--until punch|regist|ctrl|frame] [--seconds N] [--riposo] [--si]
 *                     [--out FILE.h264] [--ca FILE.pem]
 *
 * Aggiornamenti OTA, rilasci (ota_cli.c, docs/FIRMA.md; nessun segreto):
 *   dwcli ota-manifesto --dir CARTELLA --canale stabile|prova --data AAAA-MM-GG --tag TAG
 *                       --da-serie-minima N [--nota-it TESTO]... [--nota-en TESTO]... [--ritirate N,N]
 *                       [--revoca HEX]... [--chiave-pub FILE.pem] [--out FILE]
 *   dwcli ota-verifica --dir CARTELLA [--pubblica] [--serie-installata N]
 *   dwcli ota-chiave --pub FILE.pem
 *   dwcli ota-scarica --url URL --out FILE [--max N] [--range N] [--stop N] [--ca FILE.pem]
 *                     [--timeout MS] [--annulla MS] [--memoria] [-v]   (tappa 3, ota_scarica_cli.c)
 *
 * Solo PS5 (decisione D6).
 * Opzioni comuni: -v (debug), -vv (dettagliato, include dump dei pacchetti)
 */
#include "dw/common.h"
#include "dw/connect.h"
#include "dw/discovery.h"
#include "dw/log.h"
#include "dw/net.h"
#include "dw/ping.h"
#include "dw/probe.h"
#include "dw/regist.h"
#include "dw/session.h"
#include "dw/stream.h"
#include "dw/video.h"
#include "dw/audio.h"
#include "live.h"
#include "mic_cli.h"
#include "ogg_opus.h"
#include "ota_cli.h"
#include "stream_sink.h"
#include "psn_cli.h"
#include "dw/stats.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#include <windows.h> /* timeBeginPeriod */
#include <mmsystem.h>
#endif

static void usage(void)
{
	fprintf(stderr,
	        "Uso:\n"
	        "  dwcli discover [--ip A.B.C.D] [--timeout MS]\n"
	        "  dwcli register --ip A.B.C.D --pin 12345678 --account-id BASE64 [--out FILE]\n"
	        "  dwcli wake --reg FILE\n"
	        "  dwcli wake --ip A.B.C.D --regist-key HEX\n"
	        "  dwcli session --reg FILE [--ip A.B.C.D] [--seconds N] [--wake]\n"
	        "        avvia la sessione (init + ctrl) senza stream video\n"
	        "  dwcli play --reg FILE [--ip A.B.C.D] [--wake] [--seconds N] [--diag]\n"
	        "        stream dal vivo (finestra ffplay) con tastiera e controller del PC;\n"
	        "        --diag salva in logs/ le statistiche di ffplay e gli arretrati\n"
	        "  dwcli stream --reg FILE [--ip A.B.C.D] [--seconds N] [--wake]\n"
	        "        sessione + stream Takion (handshake, chiavi, video e audio cifrati)\n"
	        "  dwcli mic-file --mic FILE.opus\n"
	        "        controlla il file di prova del microfono (scripts\\mic-file.ps1) senza collegarsi\n"
	        "Prova del microfono (con play, stream e psn-connect --until frame):\n"
	        "  --mic FILE.opus        manda il file alla PS5 come voce del microfono (ricomincia da capo)\n"
	        "  --mic-byte 0|1         terzo byte di MIC_TOGGLE per \"attivo\" (0 di serie, come chiaki-ng)\n"
	        "  --mic-iniziali         due MIC_TOGGLE \"muto\" all'inizio, come chiaki-ng\n"
	        "  --mic-buchi ON:OFF     ON ms di pacchetti e OFF ms senza, a turno (come il gate)\n"
	        "  --mic-alterna S        attivo e muto a turno ogni S secondi (notifiche della PS5)\n"
	        "  dwcli ping --ip VITA [--count N] [--interval MS] [--size BYTE]\n"
	        "        latenza Wi-Fi: ping UDP verso l'app di prova sulla Vita (porta %d)\n"
	        "  dwcli vita --ip VITA [--cmd \"COMANDO\"] [--until TESTO] [--timeout MS]\n"
	        "        log e comandi dell'app di prova sulla Vita (porta %d)\n"
	        "Gioco fuori casa (solo sviluppo sul PC):\n"
	        "  dwcli psn-login [--ca FILE.pem]\n"
	        "        accesso PSN dal browser; salva i token in psn-token.dat (mai stampati)\n"
	        "  dwcli psn-refresh [--ca FILE.pem]\n"
	        "        rinnova i token di psn-token.dat e mostra durate e giorni passati\n"
	        "  dwcli tls-check [--host NOME] [--ca FILE.pem] [--timeout MS]\n"
	        "        solo handshake TLS con i server PSN (verifica dei certificati)\n"
	        "  dwcli nat [--timeout MS]\n"
	        "        tipo di NAT di questa rete: 4 richieste STUN (2 porte x 2 server)\n"
	        "  dwcli psn-consoles [--ca FILE.pem]\n"
	        "        console dell'account PSN: tipo, nome, stato, Remote Play (rinnova il token se serve)\n"
	        "  dwcli psn-ws [--seconds N] [--token-errato] [--ca FILE.pem]\n"
	        "        canale push PSN (WebSocket) per N secondi (60): handshake, tipi dei messaggi, ping;\n"
	        "        --token-errato prova il rifiuto con un token finto\n"
	        "  dwcli psn-wake --console XXXX [--seconds N] [--ca FILE.pem]\n"
	        "        sessione PSN + comando remotePlay (ACCENDE la PS5 a riposo, chiede conferma);\n"
	        "        XXXX = ultimi 4 caratteri dell'id o posizione nell'elenco; si ferma a customData1\n"
	        "  dwcli psn-connect --console XXXX [--until punch|regist|ctrl|frame] [--seconds N] [--riposo]\n"
	        "        [--si] [--out FILE.h264] [--ca FILE.pem]\n"
	        "        passi 3-6: avvio via PSN, holepunch del canale CTRL, RUDP, registrazione PSN senza\n"
	        "        PIN, sess/init e sess/ctrl fino al SESSION_ID (--until ctrl, predefinito); con\n"
	        "        --until frame anche holepunch DATA, \"passa allo stream\" e Takion fino al primo\n"
	        "        fotogramma (frame in --out). --seconds N: canale ctrl tenuto vivo N s dopo il\n"
	        "        SESSION_ID, oppure N s di stream dopo il primo fotogramma (riepilogo di frame e\n"
	        "        Mbit/s); --riposo rimette la PS5 a riposo (GOTO_BED) alla fine; --si non chiede\n"
	        "        conferma\n"
	        "Aggiornamenti OTA, rilasci:\n"
	        "  dwcli ota-manifesto --dir CARTELLA --canale stabile|prova --data AAAA-MM-GG --tag TAG\n"
	        "        --da-serie-minima N [--nota-it TESTO]... [--nota-en TESTO]... [--ritirate N,N]\n"
	        "        [--revoca HEX]... [--chiave-pub FILE.pem] [--out FILE]\n"
	        "  dwcli ota-verifica --dir CARTELLA [--pubblica] [--serie-installata N]\n"
	        "  dwcli ota-chiave --pub FILE.pem\n"
	        "  dwcli ota-scarica --url URL --out FILE [--max N] [--range N] [--stop N] [--ca FILE.pem]\n"
	        "        [--timeout MS] [--annulla MS] [--memoria] [-v]\n"
	        "        prova dello scaricamento OTA (solo github.com e *.githubusercontent.com, https)\n"
	        "Opzioni: -v (debug), -vv (dettagliato)\n",
	        DW_PROBE_ECHO_PORT, DW_PROBE_PORT);
}

static void print_host(const dw_discovery_host *h, void *user)
{
	(void)user;
	printf("\n%s  [%s]\n", h->host_name[0] ? h->host_name : "(senza nome)", h->addr);
	printf("  stato        : %s (HTTP %d)\n", dw_host_state_str(h->state), h->status_code);
	printf("  tipo         : %s  ->  protocollo %s, RP-Version %s%s\n",
	       h->host_type[0] ? h->host_type : "?", dw_target_name(h->target),
	       dw_target_rp_version(h->target) ? dw_target_rp_version(h->target) : "?",
	       dw_target_is_supported(h->target) ? "" : "  (NON supportato)");
	printf("  host-id      : %s\n", h->host_id);
	printf("  system-ver   : %s\n", h->system_version);
	printf("  ddp-ver      : %s\n", h->protocol_version);
	if (h->host_request_port)
		printf("  request-port : %u\n", h->host_request_port);
	if (h->running_app_titleid[0] || h->running_app_name[0])
		printf("  app in corso : %s %s\n", h->running_app_titleid, h->running_app_name);
}

/* Raccoglie il primo host trovato (per la discovery unicast). */
static void keep_host(const dw_discovery_host *h, void *user)
{
	*(dw_discovery_host *)user = *h;
}

static int read_file(const char *path, char *buf, size_t cap, size_t *len)
{
	FILE *f = fopen(path, "rb");
	if (!f)
		return -1;
	*len = fread(buf, 1, cap - 1, f);
	buf[*len] = '\0';
	fclose(f);
	return 0;
}

static int cmd_register(const char *ip, const char *pin_s, const char *account, const char *out_path)
{
	uint32_t pin;
	if (!ip || !pin_s || !account) {
		usage();
		return 2;
	}
	if (dw_regist_parse_pin(pin_s, &pin) != DW_OK) {
		fprintf(stderr, "Il PIN deve essere di 8 cifre.\n");
		return 2;
	}
	uint8_t acc[DW_PSN_ACCOUNT_ID_SIZE];
	if (dw_account_id_parse(account, acc) != DW_OK) {
		fprintf(stderr, "ID account non valido: serve il base64 di 8 byte (12 caratteri, es. \"ASNFZ4mrze8=\").\n"
		                "È l'ID dell'account PSN, lo stesso che Dreamware salva dopo l'accesso con il telefono\n");
		return 2;
	}

	/* Conferma via discovery che all'IP risponde una PS5 (solo PS5 è supportata). */
	dw_target target = DW_TARGET_PS5_1;
	dw_discovery_host host;
	memset(&host, 0, sizeof(host));
	if (dw_discovery_search(ip, 3000, keep_host, &host) > 0) {
		if (!dw_target_is_supported(host.target)) {
			fprintf(stderr, "La console a %s non è una PS5 supportata (%s).\n", ip,
			        dw_target_name(host.target));
			return 1;
		}
		target = host.target;
		printf("Console: %s (%s, %s)\n", host.host_name, dw_target_name(target),
		       dw_host_state_str(host.state));
		if (host.state != DW_HOST_STATE_READY)
			printf("Attenzione: la console non risulta accesa; la registrazione richiede la "
			       "schermata \"Collega dispositivo\" aperta.\n");
	} else {
		printf("La console non risponde alla discovery: provo comunque la registrazione come PS5.\n");
	}

	dw_registration reg;
	uint32_t reason = 0;
	static dw_regist_raw raw;
	dw_err e = dw_regist_run(ip, target, account, pin, &reg, &reason, &raw);
	if (e != DW_OK) {
		fprintf(stderr, "Registrazione fallita: %s", dw_err_str(e));
		if (reason)
			fprintf(stderr, " (0x%08lx: %s)", (unsigned long)reason, dw_rp_reason_str(reason));
		fprintf(stderr, "\n");
		if (raw.len > 0) {
			/* La console ha già accettato l'abbinamento: si conserva la risposta per
			 * ricavarne le chiavi senza consumare un altro PIN. */
			const char *rp = "regist-risposta.bin";
			FILE *rf = fopen(rp, "wb");
			bool saved = rf && fwrite(raw.data, 1, raw.len, rf) == raw.len;
			if (rf && fclose(rf) != 0)
				saved = false;
			if (saved)
				fprintf(stderr, "La console ha accettato l'abbinamento: risposta decifrata salvata in %s "
				                "(%zu byte, contiene chiavi private, non condividerla). Non serve un altro PIN.\n",
				        rp, raw.len);
			else
				fprintf(stderr, "Impossibile salvare %s: la risposta è persa.\n", rp);
		}
		return 1;
	}

	char path[64];
	char mac[13];
	dw_hex_encode(reg.mac, sizeof(reg.mac), mac, sizeof(mac));
	snprintf(path, sizeof(path), "%s.dwreg", mac);
	const char *dst = out_path ? out_path : path;

	char text[1024];
	int tl = dw_registration_to_text(&reg, text, sizeof(text));
	FILE *f = tl > 0 ? fopen(dst, "wb") : NULL;
	bool ok = f && fwrite(text, 1, (size_t)tl, f) == (size_t)tl;
	if (f && fclose(f) != 0)
		ok = false;
	if (!ok) {
		/* La console ha già accettato l'abbinamento: non perdere le chiavi. */
		fprintf(stderr, "Registrazione riuscita ma impossibile salvare %s.\n"
		                "Copia queste righe in un file .dwreg (dati privati):\n\n", dst);
		if (tl > 0)
			fwrite(text, 1, (size_t)tl, stdout);
		return 1;
	}
	printf("\nRegistrazione riuscita con %s.\n", reg.nickname[0] ? reg.nickname : ip);
	printf("Dati salvati in: %s  (contengono le chiavi della console: non condividerli)\n", dst);
	return 0;
}

static int cmd_wake(const char *reg_path, const char *ip, const char *regist_key)
{
	char hex[64];
	char addr[46];
	if (reg_path) {
		char text[2048];
		size_t len = 0;
		dw_registration reg;
		if (read_file(reg_path, text, sizeof(text), &len) != 0 ||
		    dw_registration_from_text(text, len, &reg) != DW_OK) {
			fprintf(stderr, "File di registrazione non valido: %s\n", reg_path);
			return 2;
		}
		dw_strlcpy(hex, reg.regist_key_hex, sizeof(hex));
		dw_strlcpy(addr, ip ? ip : reg.host_addr, sizeof(addr));
	} else {
		if (!ip || !regist_key) {
			usage();
			return 2;
		}
		dw_strlcpy(hex, regist_key, sizeof(hex));
		dw_strlcpy(addr, ip, sizeof(addr));
	}
	uint64_t cred = 0;
	if (dw_regist_key_to_credential(hex, &cred) != DW_OK) {
		fprintf(stderr, "RegistKey non valida\n");
		return 2;
	}
	dw_err e = dw_discovery_wakeup(addr, true, cred);
	printf("Wake inviato a %s: %s\n", addr, dw_err_str(e));
	return e == DW_OK ? 0 : 1;
}

/* Legge la registrazione e si connette (dw_connect: discovery, wake se serve,
 * sessione e ID di sessione). cancel, se c'è, interrompe le attese. Ritorna 0
 * oppure il codice di uscita. */
static int open_session_ex(const char *reg_path, const char *ip, bool wake, dw_session *s, bool (*cancel)(void *),
                           void *cancel_user)
{
	if (!reg_path) {
		usage();
		return 2;
	}
	char text[2048];
	size_t tl = 0;
	dw_registration reg;
	if (read_file(reg_path, text, sizeof(text), &tl) != 0 || dw_registration_from_text(text, tl, &reg) != DW_OK) {
		fprintf(stderr, "File di registrazione non valido: %s\n", reg_path);
		return 2;
	}
	const char *addr = ip ? ip : reg.host_addr;
	dw_connect_opts o;
	dw_connect_opts_default(&o);
	o.wake = wake;
	o.cancel = cancel;
	o.cancel_user = cancel_user;
	dw_connect_result r;
	if (dw_connect(s, &reg, addr, &o, &r) != DW_OK) {
		switch (r.status) {
		case DW_CONNECT_WRONG_CONSOLE: {
			char mac[13];
			dw_hex_encode(reg.mac, sizeof(reg.mac), mac, sizeof(mac));
			fprintf(stderr, "La console a %s (%s, host-id %s) non è quella registrata in %s (MAC %s).\n", addr,
			        r.host.host_name, r.host.host_id, reg_path, mac);
			return 2;
		}
		case DW_CONNECT_UNSUPPORTED:
			fprintf(stderr, "La console a %s non è una PS5 supportata (%s).\n", addr, dw_target_name(r.host.target));
			return 2;
		case DW_CONNECT_STANDBY:
			fprintf(stderr, "La console è in rest mode: aggiungi --wake per accenderla.\n");
			return 1;
		case DW_CONNECT_BAD_REGIST_KEY:
			fprintf(stderr, "RegistKey non valida per il wake (%s)\n", reg_path);
			return 2;
		case DW_CONNECT_SESSION:
			fprintf(stderr, "Avvio della sessione fallito: %s", dw_err_str(r.err));
			if (r.reason)
				fprintf(stderr, " (0x%08lx: %s)", (unsigned long)r.reason, dw_rp_reason_str(r.reason));
			fprintf(stderr, "\n");
			return r.reason == DW_RP_REASON_IN_USE ? 3 : 1;
		case DW_CONNECT_CTRL:
			fprintf(stderr, "Errore sul canale ctrl prima dell'ID di sessione: %s\n", dw_err_str(r.err));
			return 1;
		default:
			fprintf(stderr, "Connessione a %s: %s\n", addr, dw_connect_status_str(r.status));
			return 1;
		}
	}
	if (r.woke)
		printf("Accesa in %.1f s\n", r.wake_ms / 1000.0);
	printf("Console: %s [%s]\n", r.host.host_name, addr);
	printf("Canale ctrl aperto (server type %d%s)\n", s->server_type, s->prohibit ? ", contenuto protetto" : "");
	if (s->session_id_fallback)
		printf("ID di sessione: non valido o assente, uso un ID di ripiego (%zu caratteri)\n", strlen(s->session_id));
	else
		printf("ID di sessione: %zu caratteri, tempo console %.10s\n", strlen(s->session_id), s->session_id);
	return 0;
}

static int open_session(const char *reg_path, const char *ip, bool wake, dw_session *s)
{
	return open_session_ex(reg_path, ip, wake, s, NULL, NULL);
}

/* Avvia una sessione (init + ctrl), attende l'ID di sessione e serve gli
 * heartbeat per qualche secondo. Niente stream Takion: serve a provare la fase 1. */
static int cmd_session(const char *reg_path, const char *ip, int seconds, bool wake)
{
	static dw_session sess; /* ~25 KB: fuori dallo stack */
	dw_session *s = &sess;
	int rc = open_session(reg_path, ip, wake, s);
	if (rc != 0)
		return rc;
	dw_err e = DW_OK;
	if (seconds > 0) {
		printf("Tengo aperto il canale ctrl per %d s (risposta agli heartbeat)...\n", seconds);
		e = dw_session_pump(s, seconds * 1000, false);
		if (e != DW_OK) {
			fprintf(stderr, "Canale ctrl terminato: %s\n", s->link == DW_SESSION_CLOSED_BY_CONSOLE
			                                                   ? "chiuso dalla console"
			                                                   : dw_err_str(e));
			rc = 1;
		}
	}
	const char *state = s->link == DW_SESSION_CLOSED_BY_CONSOLE ? "ha chiuso il canale"
	                    : s->link == DW_SESSION_BROKEN          ? "canale interrotto"
	                    : e == DW_OK                            ? "ancora collegata"
	                                                            : "stato sconosciuto";
	printf("Login %s, heartbeat ricevuti e risposti: %u, console: %s\n", s->login_ok ? "ok" : "non ricevuto",
	       (unsigned)s->heartbeats, state);
	dw_session_close(s);
	return rc;
}

/* --- stream: frame video in un file .h264, audio in un file Ogg Opus --- */

/* finestra del video chiusa: interrompe la connessione */
static bool video_closed(void *user)
{
	return !dw_child_alive((const dw_child *)user);
}

/* Sessione + stream Takion per qualche secondo: handshake, BIG/BANG, STREAMINFO,
 * pacchetti AV verificati e decifrati, frame ricostruiti (con FEC), audio Opus.
 * Con --out il video va in un file H.264 Annex-B, con --audio l'audio in un file
 * Ogg Opus: entrambi riproducibili con ffplay. */
static int cmd_stream(const char *reg_path, const char *ip, int seconds, bool wake, const char *out_path,
                      const char *audio_path, const dw_mic_cli_opts *mic_o)
{
	static dw_session sess;
	static dw_stream st; /* grande: fuori dallo stack */
	static stream_ctx ctx;
	static dw_mic_cli mic;
	if (mic_o && !dw_mic_cli_open(&mic, mic_o))
		return 2;
	if (dw_cli_sink_init(&ctx, &st) != DW_OK) {
		if (mic_o)
			dw_mic_cli_close(&mic);
		return 1;
	}
	ctx.ogg_path = audio_path; /* il file si apre al primo frame audio */
	int rc = 0;
	if (out_path && !(ctx.out = fopen(out_path, "wb"))) {
		fprintf(stderr, "Impossibile creare %s\n", out_path);
		rc = 2;
	}
	if (rc == 0)
		rc = open_session(reg_path, ip, wake, &sess);
	dw_stream_config cfg;
	dw_stream_config_default(&cfg);
	dw_err e = DW_OK;
	if (rc == 0) {
		printf("Avvio lo stream Takion (%dx%d@%d, %d kbps)...\n", cfg.width, cfg.height, cfg.max_fps,
		       cfg.bitrate_kbps);
		e = dw_stream_start(&st, &sess, &cfg, dw_cli_sink_on_av, &ctx, 10000);
		if (e != DW_OK) {
			fprintf(stderr, "Avvio dello stream fallito: %s\n", dw_err_str(e));
			dw_session_close(&sess);
			rc = 1;
		}
	}
	if (rc != 0) {
		if (ctx.out)
			fclose(ctx.out);
		dw_cli_sink_free(&ctx);
		if (mic_o)
			dw_mic_cli_close(&mic);
		return rc;
	}
	if (mic_o)
		dw_mic_cli_attach(&mic, &st);
	dw_audio_header ah;
	bool ah_ok = dw_audio_header_parse(st.audio_header, &ah) == DW_OK;
	printf("Stream in corso: %dx%d, video header %zu byte, audio %u canali %u Hz. Ricevo per %d s...\n", st.width,
	       st.height, st.video_header_len, ah_ok ? ah.channels : 0, ah_ok ? ah.rate : 0, seconds);
	uint64_t t0 = dw_time_ms();
	while (dw_time_ms() - t0 < (uint64_t)seconds * 1000u && e == DW_OK) {
		/* col microfono un frame ogni 10 ms: attese brevi */
		e = dw_stream_poll(&st, mic_o ? 4 : 100);
		if (mic_o)
			dw_mic_cli_tick(&mic);
	}
	double secs = (dw_time_ms() - t0) / 1000.0;
	if (e != DW_OK)
		fprintf(stderr, "Stream interrotto: %s%s%s\n", dw_err_str(e), st.disconnected_by_console ? ", motivo: " : "",
		        st.disconnect_reason);
	/* prima la chiusura (che può ancora consegnare pacchetti), poi le statistiche */
	dw_stream_stop(&st);
	dw_session_close(&sess);
	dw_cli_sink_report(&ctx, &st, secs);
	if (mic_o) {
		dw_mic_cli_report(&mic, &st);
		dw_mic_cli_close(&mic);
	}
	bool write_ok = true;
	if (ctx.out) {
		bool ok = !ctx.out_error;
		if (fclose(ctx.out) != 0)
			ok = false;
		write_ok = write_ok && ok;
		printf("File %s: %u frame, %llu byte%s (ffplay -f h264 -framerate %d %s)\n", out_path, ctx.frames_written,
		       (unsigned long long)ctx.bytes_written, ok ? "" : ", ERRORE di scrittura", cfg.max_fps, out_path);
	}
	if (ctx.ogg_open) {
		bool ok = dw_ogg_close(&ctx.ogg);
		write_ok = write_ok && ok;
		/* i frame persi sono pacchetti di solo TOC: libopus li maschera (PLC) */
		printf("File %s: %u pacchetti audio (%u frame persi)%s (ffplay -acodec libopus %s)\n", audio_path,
		       ctx.ogg.packets, ctx.ogg.lost, ok ? "" : ", ERRORE di scrittura", audio_path);
	} else if (audio_path && !ctx.ogg_tried) {
		printf("Nessun frame audio ricevuto: %s non creato\n", audio_path);
	}
	dw_cli_sink_free(&ctx);
	return e == DW_OK && write_ok ? 0 : 1;
}

/* Riga di stato nella console: tasti premuti, stick, grilletti, pacchetti di
 * input inviati e arretrati (byte in attesa nel socket e nelle code verso
 * ffplay, frame scartati). Il thread della console la riscrive sul posto solo
 * quando cambia, tagliata alla larghezza del terminale. */
static void print_input_hud(const dw_controller_state *s, bool focus, const dw_stream *st, int sock_pending,
                            size_t vq, size_t aq, uint32_t dropped)
{
	static const char *names[DW_BTN_COUNT] = {"X",  "O",  "QUAD", "TRI", "SX",  "DX",    "SU",    "GIU",
	                                          "L1", "R1", "L3",   "R3",  "OPT", "SHARE", "TOUCH", "PS"};
	char line[400];
	int n = 0;
	if (!focus) {
		n = snprintf(line, sizeof(line), "[video non in primo piano: input a riposo]");
	} else {
		n = snprintf(line, sizeof(line), "Tasti:");
		bool any = false;
		for (int i = 0; i < DW_BTN_COUNT; i++)
			if (s->buttons & (1u << i)) {
				n += snprintf(line + n, sizeof(line) - (size_t)n, " %s", names[i]);
				any = true;
			}
		if (s->l2)
			n += snprintf(line + n, sizeof(line) - (size_t)n, " L2=%u", s->l2), any = true;
		if (s->r2)
			n += snprintf(line + n, sizeof(line) - (size_t)n, " R2=%u", s->r2), any = true;
		if (!any)
			n += snprintf(line + n, sizeof(line) - (size_t)n, " -");
		n += snprintf(line + n, sizeof(line) - (size_t)n, " | sx %+d,%+d dx %+d,%+d", s->lx * 100 / 32767,
		              s->ly * 100 / 32767, s->rx * 100 / 32767, s->ry * 100 / 32767);
	}
	/* il testo dei tasti è al massimo ~150 caratteri: c'è sempre spazio */
	n += snprintf(line + n, sizeof(line) - (size_t)n, " | stati %u eventi %u | socket %d KB, coda %u+%u KB, scartati %u",
	              st->feedback_seq, st->hist.next_seq, sock_pending < 0 ? -1 : sock_pending / 1024,
	              (unsigned)(vq / 1024), (unsigned)(aq / 1024), dropped);
	dw_mic_state ms = dw_stream_mic_state(st);
	if ((ms != DW_MIC_OFF || st->mic.packets) && n > 0 && (size_t)n < sizeof(line)) /* prova del microfono */
		snprintf(line + n, sizeof(line) - (size_t)n, " | mic %s %u", dw_mic_state_name(ms), (unsigned)st->mic.packets);
	dw_live_print_status(line); /* stampa (e taglio alla larghezza) nel thread della console */
}

/* Log del core durante lo stream: passano dal thread della console. */
static void play_log_cb(dw_log_level level, const char *msg, void *user)
{
	static const char tags[] = "EWIDV";
	(void)user;
	char line[1100];
	snprintf(line, sizeof(line), "[%c] %s", tags[level <= DW_LOG_VERBOSE ? level : DW_LOG_VERBOSE], msg);
	dw_live_print_log(line);
}

#ifndef _WIN32
#include <sys/stat.h>
#endif

static void mkdir_logs(void)
{
#ifdef _WIN32
	CreateDirectoryA("logs", NULL);
#else
	mkdir("logs", 0755);
#endif
}

/* Stream dal vivo sul PC: video e audio in due finestre ffplay, tastiera e
 * controller del PC come controller della PS5. */
static int cmd_play(const char *reg_path, const char *ip, bool wake, int seconds, bool diag,
                    const dw_mic_cli_opts *mic_o)
{
	static dw_session sess;
	static dw_stream st;
	static stream_ctx ctx;
	static dw_child kids[2];
	static dw_mic_cli mic;
	if (mic_o && !dw_mic_cli_open(&mic, mic_o))
		return 2;
	memset(&ctx, 0, sizeof(ctx));
	ctx.st = &st;
	dw_live_console_init();
	dw_live_install_quit_handler(); /* Ctrl+C: uscita pulita con il DISCONNECT */
	/* Diagnostica: le statistiche di ffplay (code dei pacchetti, ritardo del
	 * video rispetto all'orologio, frame scartati) vanno in logs/, e ogni 100 ms
	 * una riga con gli arretrati di dwcli va in logs/dwcli-diag.csv. */
	FILE *diag_csv = NULL;
	if (diag) {
		mkdir_logs();
		/* N: non ereditabile, i ffplay non lo tengono aperto */
		diag_csv = fopen("logs/dwcli-diag.csv", "wN");
		if (diag_csv)
			fprintf(diag_csv, "ms,socket_byte,coda_video_byte,coda_audio_byte,scartati_video,frame_video,"
			                  "frame_audio,fuoco\n");
		printf("Diagnostica: logs/ffplay-video.log, logs/ffplay-audio.log, logs/dwcli-diag.csv\n");
	}
	const char *stats = diag ? "-stats" : "-nostats";
	char cmd_video[512], cmd_audio[512];
	/* ffplay si avvia prima di aprire i socket: su Windows i figli erediterebbero
	 * anche quelli. Opzioni:
	 *  - niente "-fflags nobuffer": con l'input da pipe ffplay scarterebbe i
	 *    pacchetti letti durante l'analisi iniziale (SPS, PPS e il primo IDR, che
	 *    la PS5 manda una volta sola) e non mostrerebbe mai un frame;
	 *  - -use_wallclock_as_timestamps: l'H.264 grezzo non ha timestamp, e senza
	 *    ffplay mostrava i frame a ritmo fisso lasciando crescere la sua coda dei
	 *    pacchetti (misurati ~200 KB, circa mezzo secondo di ritardo permanente).
	 *    Con l'istante di lettura come timestamp e -sync ext i frame rimasti
	 *    indietro risultano in ritardo e vengono scartati: la coda si svuota;
	 *  - -autoexit: alla fine della pipe ffplay esce subito;
	 *  - -acodec libopus per l'audio: maschera i frame persi (pacchetti di solo
	 *    TOC) con il PLC, mentre il decoder Opus interno li rende come silenzio. */
	snprintf(cmd_video, sizeof(cmd_video),
	         "ffplay -hide_banner %s -loglevel error -autoexit -window_title Dreamware -flags low_delay -framedrop "
	         "-probesize 32 -analyzeduration 0 -sync ext -use_wallclock_as_timestamps 1 "
	         "-f h264 -framerate 60 -i -",
	         stats);
	snprintf(cmd_audio, sizeof(cmd_audio),
	         "ffplay -hide_banner %s -loglevel error -autoexit -nodisp -flags low_delay -probesize 32 "
	         "-analyzeduration 0 -f ogg -acodec libopus -i -",
	         stats);
	/* pipe piccole e anelli limitati: se ffplay resta indietro si scarta invece
	 * di accumulare ritardo (1 MB di video sono circa 2,5 s a 3,2 Mbit/s) */
	if (!dw_child_spawn(&kids[0], cmd_video, 256u << 10, 1u << 20, diag ? "logs/ffplay-video.log" : NULL)) {
		fprintf(stderr, "Impossibile avviare ffplay: serve ffmpeg nel PATH (winget install Gyan.FFmpeg).\n");
		if (diag_csv)
			fclose(diag_csv);
		return 2;
	}
	if (!dw_child_spawn(&kids[1], cmd_audio, 64u << 10, 64u << 10, diag ? "logs/ffplay-audio.log" : NULL))
		fprintf(stderr, "Audio non disponibile (ffplay non avviato)\n");
	dw_live_focus(kids, 2); /* l'hook riconosce subito le finestre di ffplay */
	if (!dw_live_start())
		fprintf(stderr, "Attenzione: tastiera non intercettata, ffplay userà Esc, Q, Spazio, P, S, F e le frecce\n");
	int rc = dw_cli_sink_init(&ctx, &st) == DW_OK ? 0 : 1;
	ctx.vout = &kids[0];
	ctx.aout = kids[1].started ? &kids[1] : NULL; /* l'Ogg si apre al primo frame audio */
	/* connessione e avvio sono bloccanti (fino a decine di secondi con il wake):
	 * intanto Ctrl+C chiude subito il processo, e la finestra del video chiusa si
	 * controlla dopo ogni passo */
	if (rc == 0)
		rc = open_session_ex(reg_path, ip, wake, &sess, video_closed, &kids[0]);
	if (rc == 0 && !dw_child_alive(&kids[0])) {
		fprintf(stderr, "Finestra del video chiusa durante la connessione\n");
		dw_session_close(&sess);
		rc = 1;
	}
	dw_stream_config cfg;
	dw_stream_config_default(&cfg);
	dw_err e = DW_OK;
	if (rc == 0 && (e = dw_stream_start(&st, &sess, &cfg, dw_cli_sink_on_av, &ctx, 10000)) != DW_OK) {
		fprintf(stderr, "Avvio dello stream fallito: %s\n", dw_err_str(e));
		dw_session_close(&sess);
		rc = 1;
	}
	if (rc != 0) {
		dw_live_console_restore();
		dw_live_stop();
		dw_child_close(&kids[0], 0);
		dw_child_close(&kids[1], 0);
		dw_cli_sink_free(&ctx);
		if (diag_csv)
			fclose(diag_csv);
		if (mic_o)
			dw_mic_cli_close(&mic);
		dw_live_quit_done();
		return rc;
	}
	if (mic_o)
		dw_mic_cli_attach(&mic, &st);
	printf("Stream dal vivo %dx%d. %s", st.width, st.height, dw_live_help());
	printf("Prova rapida: premi P (tasto PS) e in basso si apre il centro di controllo della PS5;\n"
	       "ripremi P o Backspace per chiuderlo prima di muovere il personaggio.\n\n");

	/* da qui la console si scrive solo dal suo thread, log del core compresi,
	 * e Ctrl+C chiede l'uscita al ciclo (DISCONNECT pulito) */
	dw_live_print_start();
	dw_log_set_callback(play_log_cb, NULL);
	dw_live_resync(); /* rilasci avvenuti durante l'avvio */
	dw_live_set_loop_active(true);
	uint64_t t0 = dw_time_ms(), next_input = 0, next_hud = 0;
	bool quit = false, focus = false;
	dw_controller_state cs;
	dw_controller_idle(&cs);
	while (e == DW_OK && !quit) {
		e = dw_stream_poll(&st, 4);
		if (mic_o)
			dw_mic_cli_tick(&mic);
		uint64_t now = dw_time_ms();
		if (now >= next_input) {
			next_input = now + 8; /* ~120 letture al secondo */
			focus = dw_live_focus(kids, 2);
			if (!dw_live_read_input(&cs, focus))
				quit = true;
			else if (e == DW_OK)
				e = dw_stream_set_controller(&st, &cs);
		}
		if (now >= next_hud) {
			next_hud = now + 100;
			int pending = dw_sock_pending(st.sock);
			size_t vq = dw_child_queued(&kids[0]), aq = dw_child_queued(&kids[1]);
			print_input_hud(&cs, focus, &st, pending, vq, aq, ctx.frames_dropped);
			if (diag_csv) {
				fprintf(diag_csv, "%llu,%d,%zu,%zu,%u,%u,%u,%d\n", (unsigned long long)(now - t0), pending, vq, aq,
				        ctx.frames_dropped, ctx.video.frames_ok, ctx.audio.frames, focus ? 1 : 0);
				fflush(diag_csv); /* leggibile mentre il visore gira */
			}
		}
		if (!dw_child_alive(&kids[0]) || ctx.out_error)
			quit = true; /* finestra del video chiusa */
		if (dw_live_quit_requested())
			quit = true; /* Ctrl+C o chiusura della console */
		if (seconds > 0 && now - t0 >= (uint64_t)seconds * 1000u)
			quit = true;
	}
	double secs = (dw_time_ms() - t0) / 1000.0;
	dw_live_print_stop();
	dw_log_set_callback(NULL, NULL);
	if (e != DW_OK)
		fprintf(stderr, "Stream interrotto: %s%s%s\n", dw_err_str(e), st.disconnected_by_console ? ", motivo: " : "",
		        st.disconnect_reason);
	dw_live_stop();
	if (e == DW_OK) {
		/* niente tasti rimasti premuti sulla console: il rilascio e le sue
		 * ripetizioni (fino a 200 ms) partono prima del DISCONNECT */
		dw_controller_idle(&cs);
		dw_stream_set_controller(&st, &cs);
		uint64_t until = dw_time_ms() + 250;
		while (dw_stream_history_pending(&st) && dw_time_ms() < until && dw_stream_poll(&st, 5) == DW_OK)
			;
	}
	printf("%.0f s, %u frame (%u con FEC, %u persi, %u scartati verso ffplay), audio %u frame (%u persi), "
	       "GMAC errati %u\n",
	       secs, ctx.video.frames_ok, ctx.video.frames_fec, ctx.video.frames_lost, ctx.frames_dropped,
	       ctx.audio.frames, ctx.audio.frames_lost, st.gmac_failures);
	dw_stream_stop(&st);
	dw_session_close(&sess);
	if (mic_o) {
		dw_mic_cli_report(&mic, &st);
		dw_mic_cli_close(&mic);
	}
	if (ctx.ogg_open)
		dw_ogg_close(&ctx.ogg);
	/* con -autoexit ffplay esce appena vede la fine della pipe */
	dw_child_close(&kids[0], 500);
	dw_child_close(&kids[1], 500);
	dw_cli_sink_free(&ctx);
	if (diag_csv)
		fclose(diag_csv);
	dw_live_console_restore();
	dw_live_quit_done(); /* il gestore della chiusura della finestra può tornare */
	return e == DW_OK ? 0 : 1;
}

static void print_ms(const char *label, uint32_t us)
{
	printf("  %-8s %4u.%02u ms\n", label, (unsigned)(us / 1000u), (unsigned)((us % 1000u) / 10u));
}

static int cmd_ping(const char *ip, int count, int interval_ms, int size)
{
	if (!ip) {
		usage();
		return 2;
	}
	uint32_t *samples = (uint32_t *)calloc((size_t)count, sizeof(uint32_t));
	uint32_t *work = (uint32_t *)calloc((size_t)count, sizeof(uint32_t));
	if (!samples || !work) {
		free(samples);
		free(work);
		return 1;
	}
	printf("Ping UDP verso %s:%d: %d datagrammi da %d byte, uno ogni %d ms...\n", ip,
	       DW_PROBE_ECHO_PORT, count, size, interval_ms);
	int n = dw_ping_run(ip, DW_PROBE_ECHO_PORT, count, interval_ms, (size_t)size, 1000, samples);
	int rc = 0;
	if (n < 0) {
		fprintf(stderr, "Errore: %s\n", dw_err_str((dw_err)n));
		rc = 1;
	} else {
		for (int i = 0; i < count; i++) {
			if (samples[i])
				printf("%6.1f", samples[i] / 1000.0);
			else
				printf("   ---");
			if (i % 10 == 9 || i == count - 1)
				printf("\n");
		}
		dw_stats st;
		dw_stats_compute(samples, count, true, work, &st);
		printf("\nRisposte: %d/%d (perse %d)\n", st.count, st.total, st.total - st.count);
		if (st.count > 0) {
			print_ms("min", st.min);
			print_ms("mediana", st.median);
			print_ms("media", st.mean);
			print_ms("p95", st.p95);
			print_ms("p99", st.p99);
			print_ms("max", st.max);
			print_ms("dev.std", st.stddev);
		} else {
			rc = 1;
		}
	}
	free(samples);
	free(work);
	return rc;
}

/* Si collega all'app di prova sulla Vita, stampa il log, invia un comando facoltativo
 * e termina quando compare il testo atteso (o allo scadere del timeout). */
static int cmd_vita(const char *ip, const char *command, const char *until, int timeout_ms)
{
	if (!ip) {
		usage();
		return 2;
	}
	char until_buf[300];
	if (!until && command) {
		/* il client non scrive mai nel log l'argomento di "ime" (ID account, PIN) */
		snprintf(until_buf, sizeof(until_buf), "%s%s", DW_PROBE_DONE, strncmp(command, "ime ", 4) == 0 ? "ime" : command);
		until = until_buf;
	}
	dw_socket s = dw_tcp_connect(ip, DW_PROBE_PORT, 3000);
	if (!dw_sock_valid(s)) {
		fprintf(stderr, "App di prova non raggiungibile su %s:%d (è aperta sulla Vita?)\n", ip,
		        DW_PROBE_PORT);
		return 1;
	}
	if (command) {
		char out[300];
		int n = snprintf(out, sizeof(out), "%s\n", command);
		if (n <= 0 || n >= (int)sizeof(out) || dw_sock_send_all(s, out, (size_t)n) != DW_OK) {
			fprintf(stderr, "Invio del comando fallito\n");
			dw_sock_close(s);
			return 1;
		}
	}
	char line[2048];
	size_t ll = 0;
	bool found = false;
	/* --until vale solo per le righe nuove: il log vecchio, ripetuto a ogni
	 * collegamento, finisce con DW_PROBE_LIVE. Un'app vecchia senza quella riga:
	 * dopo 5 s si cerca dappertutto. */
	bool live = false;
	uint64_t t_connect = dw_time_ms();
	uint64_t deadline = dw_time_ms() + (uint64_t)timeout_ms;
	while (!found) {
		uint64_t now = dw_time_ms();
		if (now >= deadline)
			break;
		char buf[4096];
		int n = dw_sock_recv_timeout(s, buf, sizeof(buf), (int)(deadline - now));
		if (n == DW_RECV_TIMEOUT)
			break;
		if (n <= 0) {
			fprintf(stderr, "\nConnessione chiusa dalla Vita\n");
			break;
		}
		fwrite(buf, 1, (size_t)n, stdout);
		for (int i = 0; i < n && !found; i++) {
			if (buf[i] == '\n') {
				line[ll] = '\0';
				if (strcmp(line, DW_PROBE_LIVE) == 0)
					live = true;
				else if (until && (live || dw_time_ms() - t_connect > 5000) && strstr(line, until))
					found = true;
				ll = 0;
			} else if (ll + 1 < sizeof(line)) {
				line[ll++] = buf[i];
			}
		}
	}
	dw_sock_close(s);
	if (until && !found) {
		fprintf(stderr, "\nTimeout: \"%s\" non ricevuto\n", until);
		return 1;
	}
	return 0;
}

int main(int argc, char **argv)
{
#ifdef _WIN32
	/* timer di sistema a 1 ms: altrimenti attese e select arrotondano a ~15,6 ms */
	timeBeginPeriod(1);
	/* i messaggi sono in UTF-8: la console li mostra giusti (altrimenti "è" diventa "├¿") */
	SetConsoleOutputCP(CP_UTF8);
#endif
	/* stdout senza buffer: l'ordine con i log su stderr resta leggibile */
	setvbuf(stdout, NULL, _IONBF, 0);
	if (argc < 2) {
		usage();
		return 2;
	}
	const char *cmd = argv[1];
	/* aggiornamenti OTA: opzioni proprie (ota_cli.c); la rete solo in ota-scarica */
	if (strncmp(cmd, "ota-", 4) == 0)
		return dw_cli_ota(cmd, argc, argv);
	const char *ip = NULL, *regist_key = NULL, *pin = NULL, *account = NULL;
	const char *reg_path = NULL, *out_path = NULL, *probe_cmd = NULL, *until = NULL, *audio_path = NULL;
	const char *ca_path = NULL, *host = NULL, *console = NULL;
	int timeout_ms = 3000, count = 100, interval_ms = 20, size = 64;
	bool timeout_set = false, wake = false, diag = false, bad_token = false, go_rest = false, yes = false;
	int seconds = 12;
	bool seconds_set = false;
	dw_mic_cli_opts mic_o;
	memset(&mic_o, 0, sizeof(mic_o));

	for (int i = 2; i < argc; i++) {
		const char *a = argv[i];
		bool has_val = i + 1 < argc;
		if (strcmp(a, "--ip") == 0 && has_val)
			ip = argv[++i];
		else if (strcmp(a, "--timeout") == 0 && has_val) {
			char *end = NULL;
			long v = strtol(argv[++i], &end, 10);
			if (!end || *end != '\0' || v <= 0 || v > 600000) {
				fprintf(stderr, "--timeout non valido (1..600000 ms)\n");
				return 2;
			}
			timeout_ms = (int)v;
			timeout_set = true;
		} else if (strcmp(a, "--count") == 0 && has_val) {
			char *end = NULL;
			long v = strtol(argv[++i], &end, 10);
			if (!end || *end != '\0' || v <= 0 || v > 100000) {
				fprintf(stderr, "--count non valido (1..100000)\n");
				return 2;
			}
			count = (int)v;
		} else if (strcmp(a, "--size") == 0 && has_val) {
			char *end = NULL;
			long v = strtol(argv[++i], &end, 10);
			if (!end || *end != '\0' || v < DW_PING_MIN_SIZE || v > DW_PING_MAX_SIZE) {
				fprintf(stderr, "--size non valido (%d..%d byte)\n", DW_PING_MIN_SIZE, DW_PING_MAX_SIZE);
				return 2;
			}
			size = (int)v;
		} else if (strcmp(a, "--interval") == 0 && has_val) {
			char *end = NULL;
			long v = strtol(argv[++i], &end, 10);
			if (!end || *end != '\0' || v < 0 || v > 60000) {
				fprintf(stderr, "--interval non valido (0..60000 ms)\n");
				return 2;
			}
			interval_ms = (int)v;
		} else if (strcmp(a, "--seconds") == 0 && has_val) {
			char *end = NULL;
			long v = strtol(argv[++i], &end, 10);
			if (!end || *end != '\0' || v < 0 || v > 3600) {
				fprintf(stderr, "--seconds non valido (0..3600)\n");
				return 2;
			}
			seconds = (int)v;
			seconds_set = true;
		} else if (strcmp(a, "--wake") == 0) {
			wake = true;
		} else if (strcmp(a, "--diag") == 0) {
			diag = true;
		} else if (strcmp(a, "--cmd") == 0 && has_val)
			probe_cmd = argv[++i];
		else if (strcmp(a, "--audio") == 0 && has_val)
			audio_path = argv[++i];
		else if (strcmp(a, "--until") == 0 && has_val)
			until = argv[++i];
		else if (strcmp(a, "--regist-key") == 0 && has_val)
			regist_key = argv[++i];
		else if (strcmp(a, "--pin") == 0 && has_val)
			pin = argv[++i];
		else if (strcmp(a, "--account-id") == 0 && has_val)
			account = argv[++i];
		else if (strcmp(a, "--reg") == 0 && has_val)
			reg_path = argv[++i];
		else if (strcmp(a, "--out") == 0 && has_val)
			out_path = argv[++i];
		else if (strcmp(a, "--ca") == 0 && has_val)
			ca_path = argv[++i];
		else if (strcmp(a, "--host") == 0 && has_val)
			host = argv[++i];
		else if (strcmp(a, "--console") == 0 && has_val)
			console = argv[++i];
		else if (strcmp(a, "--token-errato") == 0)
			bad_token = true;
		else if (strcmp(a, "--riposo") == 0)
			go_rest = true;
		else if (strcmp(a, "--si") == 0)
			yes = true;
		else if (strcmp(a, "--mic") == 0 && has_val)
			mic_o.path = argv[++i];
		else if (strcmp(a, "--mic-byte") == 0 && has_val) {
			const char *v = argv[++i];
			if (strcmp(v, "0") != 0 && strcmp(v, "1") != 0) {
				fprintf(stderr, "--mic-byte vale 0 o 1\n");
				return 2;
			}
			mic_o.active_byte = v[0] - '0';
		} else if (strcmp(a, "--mic-iniziali") == 0)
			mic_o.startup_mutes = true;
		else if (strcmp(a, "--mic-buchi") == 0 && has_val) {
			int on = 0, off = 0;
			char tail = 0;
			if (sscanf(argv[++i], "%d:%d%c", &on, &off, &tail) != 2 || on < 10 || off < 10 || on > 60000 ||
			    off > 60000) {
				fprintf(stderr, "--mic-buchi vuole ON:OFF in ms (10..60000), per esempio 2000:1000\n");
				return 2;
			}
			mic_o.gap_on_ms = on;
			mic_o.gap_off_ms = off;
		} else if (strcmp(a, "--mic-alterna") == 0 && has_val) {
			char *end = NULL;
			long v = strtol(argv[++i], &end, 10);
			if (!end || *end != '\0' || v < 2 || v > 3600) {
				fprintf(stderr, "--mic-alterna non valido (2..3600 s)\n");
				return 2;
			}
			mic_o.toggle_s = (int)v;
		}
		else if (strcmp(a, "-v") == 0)
			dw_log_set_level(DW_LOG_DEBUG);
		else if (strcmp(a, "-vv") == 0)
			dw_log_set_level(DW_LOG_VERBOSE);
		else {
			fprintf(stderr, "Opzione sconosciuta o senza valore: %s\n", a);
			usage();
			return 2;
		}
	}

	if ((mic_o.active_byte || mic_o.startup_mutes || mic_o.gap_on_ms || mic_o.toggle_s) && !mic_o.path) {
		fprintf(stderr, "Le opzioni --mic-* valgono solo con --mic FILE.opus\n");
		return 2;
	}
	const dw_mic_cli_opts *mic = mic_o.path ? &mic_o : NULL;
	if (mic && strcmp(cmd, "play") != 0 && strcmp(cmd, "stream") != 0 && strcmp(cmd, "psn-connect") != 0 &&
	    strcmp(cmd, "mic-file") != 0) {
		fprintf(stderr, "--mic vale solo con play, stream, psn-connect --until frame e mic-file\n");
		return 2;
	}
	if (dw_net_init() != DW_OK)
		return 1;
	int rc = 0;

	if (strcmp(cmd, "discover") == 0) {
		printf("Cerco console %s per %d ms...\n", ip ? ip : "in broadcast", timeout_ms);
		int n = dw_discovery_search(ip, timeout_ms, print_host, NULL);
		if (n < 0) {
			fprintf(stderr, "Errore: %s\n", dw_err_str((dw_err)n));
			rc = 1;
		} else {
			printf("\nConsole trovate: %d\n", n);
			if (n == 0)
				printf("Suggerimenti: console e PC sulla stessa rete? Remote Play attivo?\n"
				       "Firewall di Windows: consentire dwcli sulle reti private.\n"
				       "Se conosci l'IP della console prova: dwcli discover --ip A.B.C.D\n");
		}
	} else if (strcmp(cmd, "register") == 0) {
		rc = cmd_register(ip, pin, account, out_path);
	} else if (strcmp(cmd, "wake") == 0) {
		rc = cmd_wake(reg_path, ip, regist_key);
	} else if (strcmp(cmd, "session") == 0) {
		rc = cmd_session(reg_path, ip, seconds, wake);
	} else if (strcmp(cmd, "play") == 0) {
		rc = cmd_play(reg_path, ip, wake, seconds_set ? seconds : 0, diag, mic);
	} else if (strcmp(cmd, "stream") == 0) {
		rc = cmd_stream(reg_path, ip, seconds, wake, out_path, audio_path, mic);
	} else if (strcmp(cmd, "mic-file") == 0) {
		static dw_mic_cli m;
		if (!mic) {
			fprintf(stderr, "Serve --mic FILE.opus\n");
			rc = 2;
		} else if (dw_mic_cli_open(&m, mic)) {
			printf("Il file va bene per la prova del microfono.\n");
			dw_mic_cli_close(&m);
		} else {
			rc = 1;
		}
	} else if (strcmp(cmd, "ping") == 0) {
		rc = cmd_ping(ip, count, interval_ms, size);
	} else if (strcmp(cmd, "vita") == 0) {
		rc = cmd_vita(ip, probe_cmd, until, timeout_set ? timeout_ms : 60000);
	} else if (strcmp(cmd, "psn-login") == 0) {
		rc = dw_cli_psn_login(ca_path);
	} else if (strcmp(cmd, "psn-refresh") == 0) {
		rc = dw_cli_psn_refresh(ca_path);
	} else if (strcmp(cmd, "tls-check") == 0) {
		rc = dw_cli_tls_check(ca_path, host, timeout_set ? timeout_ms : 15000);
	} else if (strcmp(cmd, "nat") == 0) {
		rc = dw_cli_nat(timeout_set ? timeout_ms : 2500);
	} else if (strcmp(cmd, "psn-consoles") == 0) {
		rc = dw_cli_psn_consoles(ca_path);
	} else if (strcmp(cmd, "psn-ws") == 0) {
		rc = dw_cli_psn_ws(ca_path, seconds_set ? seconds : 60, bad_token);
	} else if (strcmp(cmd, "psn-wake") == 0) {
		rc = dw_cli_psn_wake(ca_path, console, seconds_set ? seconds : 5);
	} else if (strcmp(cmd, "psn-connect") == 0) {
		rc = dw_cli_psn_connect(ca_path, console, until, seconds_set ? seconds : 0, go_rest, yes, out_path, mic);
	} else {
		usage();
		rc = 2;
	}

	dw_net_shutdown();
	return rc;
}
