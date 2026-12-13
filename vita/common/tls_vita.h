/* SPDX-License-Identifier: AGPL-3.0-or-later
 * Dreamware — TLS sulla Vita per il gioco fuori casa: il file delle CA dentro il VPK
 * (scripts/build-vita.ps1 lo mette in certs/), l'ora della Vita e la prova dal PC
 * "tlscheck" (handshake con i server PSN, nessun dato dell'account).
 *
 * Il client HTTPS vero è nel core (dw/https.h): qui solo ciò che è proprio della Vita.
 * Memoria: la configurazione con le CA lette costa poche decine di KiB, ogni
 * connessione TLS ~40 KiB (due buffer da 16 KiB di Mbed TLS), tutto nello heap.
 * Le chiamate bloccano (DNS, TCP, handshake): mai dal thread dell'interfaccia; pila
 * del thread: vedi DWTLS_STACK.
 */
#ifndef DW_VITA_TLS_VITA_H
#define DW_VITA_TLS_VITA_H

#include "dw/https.h"

#include <stdbool.h>

/* Certificati CA dei server PSN (copia di third_party/ca-certs/psn-ca.pem). */
#define DWTLS_CA_PATH "app0:certs/psn-ca.pem"
/* Radici dei server delle Release di GitHub per gli aggiornamenti OTA (copia di
 * third_party/ca-certs/ota-ca.pem; si aggiorna anche via OTA). Si usano con dw_scarico_tls_apri
 * (dw/scarico.h), che aggiunge le radici di riserva compilate. */
#define DWTLS_OTA_CA_PATH "app0:certs/ota-ca.pem"

/* Pila per i thread che usano TLS: l'uso massimo misurato con tlscheck sta nel log
 * ("pila usata al massimo"), qui con un buon margine. */
#define DWTLS_STACK (64 * 1024)

/* Configurazione TLS con le CA di Dreamware. NULL se il file manca o non è valido
 * (motivo nel log). Da liberare con dw_https_free. */
dw_https *dwtls_new(void);

/* L'ora della Vita è credibile per controllare i certificati? Se no, nel log
 * "ora della Vita sbagliata" con la data letta. */
bool dwtls_clock_ok(void);

#if DW_STRUMENTI
/* Prova dal PC: "tlscheck [GIRI] [ora=GIORNI] [host=NOME|github] [attesa=MS]
 * [ca=psn|NOME] [riserva=psn|NOME]". In un thread a
 * parte (l'interfaccia resta viva) fa l'handshake TLS con i tre server PSN (o solo con
 * NOME), GIRI volte (di serie 1), e scrive nel log esito, versione TLS, verifica del
 * certificato, tempi (DNS, TCP, TLS, processore), memoria e pila; alla fine
 * "# fatto: <cmd>". ora=GIORNI sposta l'ora vista dal controllo di Dreamware (per
 * provare il messaggio "ora sbagliata" senza toccare le impostazioni della Vita): vale
 * per tutte le connessioni TLS del processo finché la prova non finisce, quindi è
 * rifiutata se c'è una connessione PSN in corso (dw_psnc_active);
 * attesa=MS è l'attesa massima di ogni connessione (di serie 15 s; con pochi ms si
 * prova la connessione TCP non bloccante). false se una prova è già in corso o
 * rifiutata.
 * Strumenti di sviluppo per le prove OTA (prova 7, research_notes/Aggiornamenti OTA): host=github prova github.com,
 * objects.githubusercontent.com e release-assets.githubusercontent.com; ca=NOME usa le
 * radici del file NOME (otaprova*.pem) della cartella di prova
 * ux0:data/dreamware-ota-prova/ al posto di psn-ca.pem (ca=psn: quelle di serie);
 * riserva=NOME (stesse regole) è il file di riserva, provato solo se il certificato è
 * rifiutato con il primo. */
bool dwtls_check_start(const char *cmd);
#endif

#endif
