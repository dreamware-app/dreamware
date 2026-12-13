/* SPDX-License-Identifier: AGPL-3.0-or-later
 * Dreamware — condizioni dello scaricamento degli aggiornamenti OTA sulla PSVITA (proposta 3.3 e 4.4,
 * punto 3; specifica della tappa 3, punto 4a): Wi-Fi collegato, batteria almeno al 50% o caricatore
 * collegato, spazio libero su ux0 almeno 3 volte il pacchetto e mai meno di 32 MB.
 *
 * Qui solo la lettura dalla console (SceNetCtl, ScePower, sceIoDevctl su ux0:); la regola è quella pura
 * del core (dw_ota_condizioni_valuta in dw/ota_piano.h), provata sul PC. La usa oggi "otaprova
 * scarica" (solo sviluppo), dalla tappa 6 il controllo degli aggiornamenti, prima dello scaricamento e di
 * nuovo prima dell'installazione. Letture veloci (pochi ms), niente rete: mai durante una partita
 * comunque, come tutto il resto degli aggiornamenti.
 */
#ifndef DW_VITA_OTA_CONDIZIONI_H
#define DW_VITA_OTA_CONDIZIONI_H

#include "dw/ota_piano.h"

#include <stdint.h>

/* Legge Wi-Fi, batteria, caricatore e spazio libero su ux0 in c (pacchetto = byte da scaricare, 0 se non
 * ancora noti) e li valuta. Con chi != NULL scrive una riga nel registro ("ota: condizioni (<chi>): ...")
 * con i valori e cosa manca. */
dw_ota_condizioni_esito dwo_condizioni_controlla(uint64_t pacchetto, dw_ota_condizioni *c, const char *chi);

/* Solo batteria e caricatore in c (il resto non cambia; poi dw_ota_condizioni_valuta): per Dreamware Aggiornamento,
 * che prima di installare non guarda il Wi-Fi e nella build pubblica non accende la rete. */
void dwo_batteria_leggi(dw_ota_condizioni *c);

#endif
