/* SPDX-License-Identifier: AGPL-3.0-or-later
 * Dreamware — risparmio energetico della radio Wi-Fi della Vita.
 *
 * SceWlan (modulo SceWlanBt) espone all'utente due funzioni senza struct
 * (research_notes, ricerca del 2026-12-07; interoperabilità, nessun codice
 * copiato): sceWlanGetConfiguration() restituisce una maschera di bit dello
 * stato del Wi-Fi, sceWlanSetConfiguration(codice) chiede un cambiamento. Qui si
 * usano SOLO i codici 6 (risparmio energetico spento) e 7 (acceso): gli altri
 * spengono la radio, attivano la modalità aereo o fermano l'interfaccia.
 * Bit di Get (fonte unica, da verificare): 0x100 = risparmio energetico attivo;
 * 0x4 driver occupato (le richieste dell'utente si ignorano), 0x10/0x20
 * accensione/spegnimento in corso, 0x40 errore. Niente si scrive nel registro:
 * un riavvio rimette tutto com'era.
 */
#ifndef DW_VITA_WIFI_VITA_H
#define DW_VITA_WIFI_VITA_H

#include <stdbool.h>

#define DWWIFI_PS_BIT 0x100u

/* Stato grezzo (maschera di bit); negativo = errore o funzione non disponibile. */
int dwwifi_get(void);
/* Scrive nel log lo stato grezzo e i bit noti, con un'etichetta. */
void dwwifi_log(const char *when);
typedef enum {
	DWWIFI_SKIPPED,     /* richiesta non fatta: driver occupato, in errore o in transizione */
	DWWIFI_UNCONFIRMED, /* richiesta fatta, ma lo stato non è cambiato entro 500 ms */
	DWWIFI_DONE,        /* il bit 0x100 corrisponde alla richiesta */
} dwwifi_result;

/* Chiede il risparmio energetico acceso o spento e rilegge lo stato ogni 10 ms
 * per al massimo 500 ms. Con DWWIFI_UNCONFIRMED la richiesta può ancora arrivare
 * più tardi (il driver la applica in modo asincrono). */
dwwifi_result dwwifi_set_powersave(bool on);
/* Il risparmio energetico risulta acceso (stato leggibile e bit 0x100). */
bool dwwifi_powersave_on(void);

#endif
