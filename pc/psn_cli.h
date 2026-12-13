/* SPDX-License-Identifier: AGPL-3.0-or-later
 * dwcli — comandi di prova per il gioco fuori casa (solo PC, sviluppo):
 * accesso PSN e rinnovo del token (passo 0), certificati TLS, tipo di NAT (passo 0b),
 * elenco console, canale push e avvio della sessione (passi 1-3, psn_rp_cli.c).
 */
#ifndef DW_PSN_CLI_H
#define DW_PSN_CLI_H

#include "dw/https.h"
#include "dw/net.h"
#include "dw/psn.h"
#include "mic_cli.h"

/* ca_path NULL = file PEM predefinito del repository (DW_CA_DEFAULT). */
int dw_cli_psn_login(const char *ca_path);
int dw_cli_psn_refresh(const char *ca_path);
/* host NULL = i tre server PSN noti. Solo handshake, nessuna richiesta HTTP. */
int dw_cli_tls_check(const char *ca_path, const char *host, int timeout_ms);
int dw_cli_nat(int timeout_ms);

/* Passi 1-3 (psn_rp_cli.c) */
int dw_cli_psn_consoles(const char *ca_path);
/* seconds = durata dell'ascolto; bad_token = upgrade con un token finto (prova del rifiuto) */
int dw_cli_psn_ws(const char *ca_path, int seconds, bool bad_token);
/* console = posizione nell'elenco (da 1) o ultimi 4 caratteri dell'identificativo */
int dw_cli_psn_wake(const char *ca_path, const char *console, int seconds);

/* Passi 3-6 (psn_rp_cli.c, sopra la sequenza del core dw/psn_connect.h): avvio, holepunch
 * del canale CTRL, RUDP, registrazione PSN, init e ctrl fino al SESSION_ID, holepunch
 * DATA, "passa allo stream" e Takion fino al primo fotogramma.
 * until = "punch", "regist", "ctrl" o "frame" (NULL = ctrl);
 * hold_s = secondi di canale ctrl tenuto vivo dopo il SESSION_ID (ctrl) o di stream dopo
 * il primo fotogramma (frame); goto_bed = rimette la PS5 a riposo alla fine; yes = niente
 * domanda di conferma; out_path = file H.264 Annex-B per i frame (solo frame, può essere
 * NULL); mic = prova del microfono durante lo stream (solo frame, può essere NULL). */
int dw_cli_psn_connect(const char *ca_path, const char *console, const char *until, int hold_s,
                       bool goto_bed, bool yes, const char *out_path, const dw_mic_cli_opts *mic);

/* Servizi di psn_cli.c per psn_rp_cli.c */
dw_https *dw_cli_open_https(const char *ca_path);
/* Legge psn-token.dat dalla cartella corrente e, se l'access token è scaduto o quasi
 * (o se force), lo rinnova e salva SUBITO i token nuovi. DW_OK = t pronto; altrimenti
 * errore già spiegato a schermo (t azzerato): DW_ERR_CLOCK, DW_ERR_CRYPTO, DW_ERR_NETWORK,
 * DW_ERR_TIMEOUT se il motivo è l'ora, il certificato, la rete o Sony; DW_ERR_REFUSED se
 * l'accesso va rifatto (come vuole dw_psn_tokens_fn). */
dw_err dw_cli_psn_tokens_ready(dw_https *h, dw_psn_tokens *t, bool force);

#endif
