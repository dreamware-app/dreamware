/* SPDX-License-Identifier: AGPL-3.0-or-later
 * Dreamware — testi a schermo che vengono da fuori (il nome della rete Wi-Fi): ripuliti e
 * adattati alla larghezza di una riga. Parte pura, senza GPU: la larghezza la misura chi
 * chiama (sulla PSVITA uig_text_width con il font della riga).
 */
#ifndef DW_UITEXT_H
#define DW_UITEXT_H

#include "dw/common.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Larghezza in pixel di un testo UTF-8. */
typedef int (*dw_text_measure_fn)(void *user, const char *text);

/* Copia text in out (cap byte, sempre terminato) con i caratteri di controllo (sotto lo spazio
 * e DEL) cambiati in '?': un nome di rete può contenere qualunque byte. Il resto (UTF-8) resta.
 * Se out è corto il taglio non lascia a metà una sequenza UTF-8. */
void dw_text_printable(char *out, size_t cap, const char *text);

/* Testo che sta in max_w pixel: intero se ci sta (anche nei cap byte di out), altrimenti
 * tagliato fra due caratteri (mai a metà di una sequenza UTF-8), senza spazi in coda, con "…"
 * alla fine. Se nemmeno "…" ci sta out è vuoto. Ritorna true se l'ha tagliato. */
bool dw_text_fit(char *out, size_t cap, const char *text, int max_w, dw_text_measure_fn measure, void *user);

#ifdef __cplusplus
}
#endif

#endif /* DW_UITEXT_H */
