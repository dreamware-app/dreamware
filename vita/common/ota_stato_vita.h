/* SPDX-License-Identifier: AGPL-3.0-or-later
 * Dreamware — stato degli aggiornamenti OTA sulla PSVITA (specifica OTA tappa 2, punto 5), in
 * ux0:data/dreamware-ota: serie_vista.txt ("stabile=N", "prova=N") e revocate.txt ("revoca=<64
 * esadecimali>", al massimo 64), percorsi DW_OTA_SERIE_VISTA e DW_OTA_REVOCATE di
 * plugins/dwboot/dwboot_ota.h.
 *
 * La logica (leggere, unire, scrivere il testo) è quella pura del core (dw/ota_manifesto.h), provata
 * sul PC; qui solo i file, con il salvataggio sicuro (file_sicuro.h). Lo usa oggi "otaprova manifesto"
 * (solo sviluppo), dalla tappa 3 il controllo degli aggiornamenti.
 */
#ifndef DW_VITA_OTA_STATO_VITA_H
#define DW_VITA_OTA_STATO_VITA_H

#include "dw/ota_manifesto.h"

#include <stdbool.h>
#include <stdint.h>

/* Stato letto dai due file (o dal loro .tmp, se il file manca). File mancante (né il file né il .tmp) =
 * serie installata per i due canali e solo le revoche compilate nel programma; righe non valide ignorate
 * con una riga nel registro; la serie vista letta non supera mai installata+1000. false = un file (o il
 * suo .tmp) c'è ma non si legge intero, oppure manca la memoria: lo stato in s non vale, chi chiama non
 * verifica e non salva. finisci_tmp: un .tmp rimasto senza il suo file prende il nome vero (è una
 * scrittura: false per chi non può scrivere lo stato, come "otaprova manifesto salva=0"). */
bool dwo_stato_leggi(dw_ota_stato *s, uint32_t serie_installata, bool finisci_tmp);

/* Dopo un manifesto che ha passato TUTTI i controlli (dw_ota_verifica == DW_OTA_OK, con s di un
 * dwo_stato_leggi riuscito e finisci_tmp=true): stato nuovo con
 * dw_ota_stato_dopo, poi prima revocate.txt e poi serie_vista.txt, ognuno riscritto intero solo se
 * cresce (revoche: unione; serie: il massimo). Se revocate.txt non si salva, serie_vista.txt non si
 * tocca. revocate_scritte e serie_scritta (possono essere NULL) dicono cosa è stato scritto.
 * true = tutto salvato (o niente da salvare). */
bool dwo_stato_salva(const dw_ota_stato *s, const dw_ota_manifesto *m, bool *revocate_scritte,
                     bool *serie_scritta);

/* Modello di questa PSVITA per la riga modelli= del manifesto: DW_OTA_MODELLO_FAT, DW_OTA_MODELLO_SLIM
 * oppure 0 = non si sa (la verifica accetta e lo dice nel registro, specifica punto 3h). Oggi sempre 0:
 * sceKernelGetModel distingue solo PSVITA e PSTV, e nessun'altra API per Fat e Slim è stata provata
 * sulle due console. */
unsigned dwo_modello(void);

#endif
