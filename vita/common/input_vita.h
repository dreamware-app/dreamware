/* SPDX-License-Identifier: AGPL-3.0-or-later
 * Dreamware — tasti, stick e touch della Vita come controller della PS5.
 *
 * Mappatura:
 *   croce, cerchio, quadrato, triangolo, croce direzionale -> uguali
 *   L / R                         -> L2 / R2 (grilletti premuti a fondo)
 *   stick sinistro / destro       -> stick (zona morta piccola)
 *   pannello posteriore           -> metà alta: L1 a sinistra, R1 a destra;
 *                                    metà bassa: niente (ci appoggiano le dita)
 *   schermo, metà alta            -> touchpad: dito nella stessa posizione
 *                                    (lato sinistro / destro) e clic, tenuto
 *                                    almeno 60 ms
 *   schermo, metà bassa           -> R3 a sinistra, L3 a destra (invertiti:
 *                                    R3 col pollice sinistro mentre si usa lo
 *                                    stick destro)
 *   Start / Select                -> Options / Share (dopo 120 ms, 100 con i
 *                                    gesti, o al rilascio se il tocco è più
 *                                    breve: così la combinazione d'uscita non
 *                                    apre menu; alla console per almeno 60 ms)
 *   tasto PS (plugin dwps)        -> tasto PS, diretto (dwi_set_ps_button)
 *   Start + Select insieme        -> con il tasto PS vero: menu di Dreamware,
 *                                    tenuti 1 s fine della partita. Senza:
 *                                    tasto PS; con i gesti (client, vedi
 *                                    dwi_set_gestures) premuti una volta = PS,
 *                                    tenuti = PS tenuto, due volte = menu di
 *                                    Dreamware. Una pressione va dal primo dei
 *                                    due tasti al rilascio di entrambi: dita
 *                                    sfalsate o un contatto perso per un attimo
 *                                    non la spezzano, e Options/Share non partono
 *   L + R + Start + Select        -> uscita dallo stream (dwi_read ritorna false)
 */
#ifndef DW_PROBE_INPUT_VITA_H
#define DW_PROBE_INPUT_VITA_H

#include "dw/input.h"

#include <stdbool.h>

void dwi_init(void);
/* Legge tasti, stick e pannelli e compone lo stato del controller. Ritorna
 * false se è tenuta la combinazione d'uscita. */
bool dwi_read(dw_controller_state *s);
/* Solo la combinazione d'uscita (per interrompere connessione e avvio). */
bool dwi_exit_combo(void);
/* Client: gesti di Start+Select. Senza il tasto PS vero (dwi_set_ps_button)
 * fanno da tasto PS: premuti = PS, tenuti = PS tenuto, due pressioni rapide =
 * menu di Dreamware (alla console niente); il PS breve parte dopo la finestra
 * della doppia pressione (~260 ms). Con il tasto PS vero vedi dwi_set_ps_button. */
void dwi_set_gestures(bool on);
/* true una volta quando si chiede il menu di Dreamware (Start+Select insieme
 * con il tasto PS vero, altrimenti due volte). */
bool dwi_take_menu_event(void);
#if DW_STRUMENTI
/* Prove dal PC: tasti della Vita (SCE_CTRL_*) premuti per finta fra
 * delay_ms e delay_ms + hold_ms da adesso, sommati a quelli veri. */
void dwi_inject(unsigned vita_buttons, unsigned delay_ms, unsigned hold_ms);
#endif
/* Tasti della Vita adesso (SCE_CTRL_*), compresi quelli simulati: per i menu. */
unsigned dwi_peek_buttons(void);
/* Questi tasti (SCE_CTRL_*), tenuti adesso, non arrivano alla console finché
 * non si rilasciano (es. il tasto che ha chiuso un menu); gli altri sì. */
void dwi_ignore_held(unsigned vita_buttons);
/* Le dita appoggiate adesso sullo schermo (es. sulla barra del volume quando si
 * chiude il menu) non arrivano alla console finché non si sollevano. Dopo
 * dwi_init. */
void dwi_ignore_touch_held(void);
#if DW_STRUMENTI
/* Mappa del pannello posteriore durante la partita (dove si appoggiano le dita,
 * per ridisegnare le zone L1/R1): azzerata all'inizio della partita, a fine partita
 * nel registro e sommata a quella delle partite precedenti nel file path. */
void dwi_back_map_reset(void);
void dwi_back_map_save(const char *path);
#endif
/* Tasti dorsali scambiati (Dreamware > In gioco): di serie L e R della Vita sono
 * L2/R2 e le zone dietro L1/R1; scambiati, L e R sono L1/R1 e le zone dietro L2/R2.
 * Resta valido anche dopo dwi_init. */
void dwi_set_swap_lr(bool swap);
/* Zone del pannello posteriore in millesimi: x0, y0, x1, y1 (vista dal davanti, y 0 =
 * bordo alto). Di serie in alto (fino a 2/6), a sinistra dal 10 al 35% e a destra dal
 * 65 al 90% (Dreamware > In gioco > Zone dietro le può spostare). */
#define DWI_ZONE_L_DEFAULT 100, 0, 350, 333
#define DWI_ZONE_R_DEFAULT 650, 0, 900, 333
void dwi_set_back_zones(const int left[4], const int right[4]);
/* Tasto PS vero (plugin kernel dwps caricato e PS bloccato per il sistema): il
 * PS della Vita va alla console così com'è; Start+Select insieme e rilasciati =
 * menu di Dreamware, tenuti 1 s = tornare a Dreamware (dwi_take_back_event). */
void dwi_set_ps_button(bool real);
bool dwi_take_back_event(void);

#endif
