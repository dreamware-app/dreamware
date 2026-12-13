/* SPDX-License-Identifier: AGPL-3.0-or-later
 * dwcli — strumenti per i rilasci degli aggiornamenti OTA (specifica OTA tappa 2, punto 6; ota_cli.c):
 * ota-manifesto, ota-verifica, ota-chiave. Sul PC, senza segreti: nessuna chiave privata letta.
 * In più ota-scarica (tappa 3, ota_scarica_cli.c): l'unico con la rete, prova dello scaricamento.
 */
#ifndef DW_PC_OTA_CLI_H
#define DW_PC_OTA_CLI_H

/* cmd = argv[1] ("ota-manifesto", "ota-verifica", "ota-chiave", "ota-scarica"); argc e argv quelli di
 * main. Uscita: 0 = va bene, 1 = rifiutato o file non letti, 2 = errore d'uso. */
int dw_cli_ota(const char *cmd, int argc, char **argv);

/* dwcli ota-scarica (ota_scarica_cli.c). Uscita: 0 = scaricato, 1 = non riuscito, 2 = errore d'uso. */
int dw_cli_ota_scarica(int argc, char **argv);

#endif
