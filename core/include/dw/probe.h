/* SPDX-License-Identifier: AGPL-3.0-or-later
 * Dreamware — protocollo dell'app di prova per Vita (vita/probe), solo sviluppo.
 *
 * L'app ascolta in TCP sulla porta DW_PROBE_PORT, fino a 3 PC insieme
 * (vita/common/devlink.c). È il PC a
 * collegarsi (il firewall di Windows lascia passare le connessioni in uscita).
 *  - Vita -> PC: righe di log "[   12.345 I] testo\n"; alla connessione arriva
 *    prima tutto il log accumulato dall'avvio (fino a 256 KiB).
 *  - PC -> Vita: un comando per riga:
 *      test      stato Wi-Fi + discovery in broadcast
 *      wifi      stato della connessione Wi-Fi
 *      discover  discovery in broadcast
 *      exit      chiude l'app
 *    Al termine di ogni comando l'app scrive la riga "# fatto: <comando>".
 * In più l'app fa da eco per i ping UDP (dw/ping.h) sulla porta DW_PROBE_ECHO_PORT:
 * la latenza del Wi-Fi si misura dal PC con "dwcli ping --ip <Vita>".
 * Nessuna autenticazione: solo per la rete di casa, mai nell'app finale.
 */
#ifndef DW_PROBE_H
#define DW_PROBE_H

#define DW_PROBE_PORT 9960
#define DW_PROBE_ECHO_PORT 9961
#define DW_PROBE_DONE "# fatto: "
/* riga mandata dopo il log vecchio (ripetuto a ogni collegamento): da qui è nuovo */
#define DW_PROBE_LIVE "# dal vivo"

#endif /* DW_PROBE_H */
