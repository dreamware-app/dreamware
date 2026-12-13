/* SPDX-License-Identifier: AGPL-3.0-or-later
 * Dreamware — API "asincrona" del decoder AVC della Vita (varianti Nongameapp,
 * il metodo del Remote Play di Sony secondo research_notes/Latenza decoder Vita).
 *
 * Le funzioni non sono nelle intestazioni di VitaSDK e la libreria in cui stanno
 * sul firmware 3.65 non è certa (un import statico irrisolto fa crashare l'app):
 * si cercano a runtime con taiHEN fra le esportazioni del modulo SceAvcodecUser.
 * Una funzione che manca è un "non trovata" nel log, mai un crash.
 *
 * Le firme sono SUPPOSTE (uguali alle pubbliche, più un puntatore a un timeout
 * in µs per invio e ritiro): vanno verificate sul dispositivo a gradini.
 */
#ifndef DW_VITA_VIDEODEC_ASYNC_H
#define DW_VITA_VIDEODEC_ASYNC_H

#include <psp2/videodec.h>

#include <stdbool.h>
#include <stdint.h>

typedef struct {
	int (*init_library)(SceVideodecType codec, const SceVideodecQueryInitInfoHwAvcdec *init);
	int (*query_mem)(SceVideodecType codec, const SceAvcdecQueryDecoderInfo *q, SceAvcdecDecoderInfo *info);
	int (*create_decoder)(SceVideodecType codec, SceAvcdecCtrl *ctrl, const SceAvcdecQueryDecoderInfo *q);
	int (*decode_au)(SceAvcdecCtrl *ctrl, const SceAvcdecAu *au, int *timeout_us);
	int (*get_picture)(SceAvcdecCtrl *ctrl, SceAvcdecArrayPicture *pictures, int *timeout_us);
	int (*set_config)(int key, int value);
	int (*low_delay)(SceVideodecType codec, int32_t mode);
	int (*available_size)(SceAvcdecCtrl *ctrl);
} dwa_api;

/* Cerca le funzioni (una volta sola) e scrive nel log dove le ha trovate.
 * I campi restano NULL per quelle che mancano. */
const dwa_api *dwa_get(void);
/* Ci sono tutte quelle che servono al metodo asincrono (init, query, create,
 * invio, ritiro)? */
bool dwa_complete(const dwa_api *a);

#endif
