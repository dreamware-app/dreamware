/* SPDX-License-Identifier: AGPL-3.0-or-later
 * Dreamware — plugin kernel dwps: il tasto PS della Vita per Dreamware.
 *
 * In modalità utente il tasto PS non si legge (sceCtrlPeekBufferPositive non lo
 * riporta mai, OSSERVAZIONI). Il plugin aggancia nel kernel l'implementazione di
 * sceCtrlPeekBufferPositive e, solo quando a leggere i tasti è il client
 * (DWPS_TITLEID), aggiunge DW_CTRL_PS se il tasto PS è premuto (letto da un
 * thread del kernel: nel contesto dell'app la maschera lo nasconde). Le altre
 * app e il sistema non vedono differenze. Dreamware non chiama funzioni del
 * plugin: lo carica (taiLoadStartKernelModule) e legge un bit in più.
 *
 * Il plugin non si scarica mai: una volta caricato resta fino al riavvio della
 * Vita, e Dreamware lo riusa (vede DW_CTRL_PLUGIN). Una versione nuova installata
 * vale quindi dal riavvio successivo; la versione attiva si legge in
 * reserved[0] (DWPS_VERSION).
 */
#ifndef DW_PLUGIN_DWPS_H
#define DW_PLUGIN_DWPS_H

#define DWPS_TITLEID "DRMW00001" /* l'unica app a cui il plugin risponde */
/* in SceCtrlData.reserved[0] (1 = senza numero di versione). Numero d'interfaccia del plugin, non la
 * versione di Dreamware (DW_VERSIONE, generata da CMake): il client lo confronta con quello del plugin
 * caricato, quindi cresce solo quando cambia dwps */
#define DWPS_VERSION 3
#ifdef DW_PROVA_DWPS
/* varianti di prova (solo sviluppo, CMakeLists.txt principale): numero vero + 100 */
enum { DWPS_VERSION_PROVA = DWPS_VERSION + 100 };
#undef DWPS_VERSION
#define DWPS_VERSION DWPS_VERSION_PROVA
#endif

/* bit liberi nei tasti di SceCtrlData (non usati dal sistema) */
#define DW_CTRL_PS 0x01000000u     /* tasto PS premuto */
#define DW_CTRL_PLUGIN 0x02000000u /* sempre, per Dreamware: il plugin è attivo */

#endif
