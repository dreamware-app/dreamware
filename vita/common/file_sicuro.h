/* SPDX-License-Identifier: AGPL-3.0-or-later
 * Dreamware — salvataggio sicuro di un file intero sulla memory card (come tokens_save in
 * vita/common/psn_vita.c). Spostato qui da vita/client/main.c (tappa 1 degli aggiornamenti OTA) per
 * usarlo anche fuori dal client: settings.txt, account.txt e i .dwreg del client, lo stato degli
 * aggiornamenti OTA in ux0:data/dreamware-ota (ota_stato_vita.c).
 *
 * Il testo va in "<percorso>.tmp", sincronizzato sulla memory card, poi il file vecchio si toglie e il
 * temporaneo prende il suo nome (sulla PSVITA la rinomina sopra un file che c'è fallisce con
 * 0x80010011). Se manca la corrente:
 * - mentre si scrive il .tmp: resta il file vecchio; il .tmp a metà si ignora e il salvataggio dopo
 *   lo sovrascrive;
 * - fra la cancellazione del vecchio e la rinomina: resta solo il .tmp, intero (scritto e
 *   sincronizzato prima), e la lettura usa quello e finisce la rinomina.
 * La cartella la crea chi chiama.
 */
#ifndef DW_VITA_FILE_SICURO_H
#define DW_VITA_FILE_SICURO_H

#include <stdbool.h>
#include <stddef.h>
#include <stdio.h>

#define DWF_PERCORSO_MAX 128 /* percorso del file, ".tmp" compreso */

/* Il .tmp al posto del file vero che manca; se la rinomina non riesce il .tmp resta (è l'unica copia
 * intera). */
bool dwf_tmp_finisci(const char *tmp, const char *path);
/* Salva len byte in path con il .tmp sincronizzato, la cancellazione e la rinomina. true = salvato. */
bool dwf_salva(const char *path, const void *data, size_t len);
/* Lettura di un file salvato con dwf_salva: il file vero; se manca e c'è il .tmp (corrente mancata fra
 * la cancellazione e la rinomina, o rinomina non riuscita), il .tmp, e si prova a finire la rinomina.
 * Un .tmp accanto al file vero è una scrittura interrotta: si ignora. NULL = nessuno dei due (o il file
 * c'è ma non si apre). */
FILE *dwf_apri_lettura(const char *path);
/* Come dwf_apri_lettura, ma in sola lettura: con il file vero mancante si apre il .tmp senza rinominarlo
 * (per chi non deve scrivere niente: "otaprova manifesto salva=0", dalla tappa 4 Dreamware Aggiornamento). */
FILE *dwf_apri_lettura_solo(const char *path);

#endif
