/* SPDX-License-Identifier: AGPL-3.0-or-later
 * Dreamware — diario di rete su file (SOLO SVILUPPO). Il registro vive in memoria e uno spegnimento forzato lo cancella:
 * questo scrive sulla memory card lo stato del Wi-Fi e i passi della rete, per capire che cosa si blocca (blocco del
 * 2026-12-12, research_notes/Aggiornamenti OTA/blocco_wifi.md).
 *
 * Dal PC: "otaprova diario on | off | stato | segna TESTO | togli". Con on resta acceso anche alle aperture dopo, finché
 * non c'è off. File in ux0:data/dreamware-ota-prova: otaprova_diario.log e, quando è pieno, otaprova_diario_prima.log
 * (256 KB ciascuno; per quante ore bastano è in otaprova_diario.h).
 *
 * Tre thread sul core 1, priorità 160: uno chiama solo sceNetCtlInetGetState (e ogni 2 s la memoria di sceNet), uno solo
 * dwwifi_get, uno scrive. Una chiamata che resta appesa ferma solo chi la fa: lo scrittore la vede e lo scrive. Guarda
 * anche le due chiamate di rete del menu, i giri del server della porta 9960 e i passi di ogni connessione HTTPS. Con il
 * diario spento non c'è nessun thread.
 *
 * Mai in partita: play() chiama dwdia_ferma prima della connessione, e non riparte fino alla prossima apertura o a "on".
 * Limite: se Dreamware è sospesa (sotto le Impostazioni di Sony, in standby) non scrive niente; al ritorno dice per quanto.
 *
 * Nella build pubblica sono tutte funzioni vuote e diario_rete.c non si compila.
 */
#ifndef DW_VITA_CLIENT_DIARIO_RETE_H
#define DW_VITA_CLIENT_DIARIO_RETE_H

#include "dw_versione.h" /* DW_BUILD_SVILUPPO */

#include <stdbool.h>

/* le due chiamate di rete del menu (net_poll) */
typedef enum { DWDIA_STATO, DWDIA_SEGNALE } dwdia_chiamata;

#if DW_BUILD_SVILUPPO
/* All'apertura, prima della rete: parte solo con il segno otaprova_diario.on (senza, una stat), e solo lo scrittore. Così
 * una rete che si blocca già all'avvio lascia una traccia. */
void dwdia_avvio(void);
/* Dopo l'avvio della rete: partono anche i due thread che la interrogano. Con il diario spento non fa niente. */
void dwdia_campiona(void);
/* Quello che segue "otaprova diario", dal thread principale. */
void dwdia_comando(const char *args);
/* Acceso, anche se adesso è fermo per una partita: "otaprova pulisci" lascia i suoi file. */
bool dwdia_acceso(void);
/* A ogni fotogramma del menu: una scrittura in memoria. Se non cambia più, il menu è fermo. */
void dwdia_battito(unsigned fotogramma);
/* Intorno alle chiamate di rete del menu: se è una di quelle a restare appesa, il menu è fermo lì. */
void dwdia_menu_inizio(dwdia_chiamata c);
void dwdia_menu_fine(dwdia_chiamata c, int esito);
/* Scrive adesso quello che c'è nel registro; aspetta al massimo ms. */
void dwdia_svuota(unsigned ms);
/* Per tanti ms la scheda non si tocca: la PSVITA si sta spegnendo, o Dreamware sta per essere sospesa. Le righe si
 * raccolgono lo stesso e, se dopo Dreamware è ancora viva, si scrivono tutte. */
void dwdia_pausa(unsigned ms);
/* Ultima scrittura e fine dei thread: al massimo 1 s, e mai ad aspettare una chiamata appesa. */
void dwdia_ferma(void);
#else
static inline void dwdia_avvio(void) {}
static inline void dwdia_campiona(void) {}
static inline void dwdia_battito(unsigned fotogramma) { (void)fotogramma; }
static inline void dwdia_menu_inizio(dwdia_chiamata c) { (void)c; }
static inline void dwdia_menu_fine(dwdia_chiamata c, int esito) { (void)c, (void)esito; }
static inline void dwdia_svuota(unsigned ms) { (void)ms; }
static inline void dwdia_pausa(unsigned ms) { (void)ms; }
static inline void dwdia_ferma(void) {}
#endif

#endif
