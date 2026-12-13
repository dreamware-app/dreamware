/* SPDX-License-Identifier: AGPL-3.0-or-later
 * Dreamware — lettura dell'SPS H.264 (ITU-T H.264 §7.3.2.1.1 ed E.1.1).
 *
 * Serve a configurare il decoder dai valori veri dello stream invece di
 * indovinarli: numero di frame di riferimento (un decoder dimensionato con meno
 * frame di quelli dichiarati li trattiene, aggiungendo latenza), riordino in
 * uscita, dimensioni con il ritaglio, matrice dei colori, frequenza.
 * Esempio reale (PS5, 960x540): Main@3.2, 9 frame di riferimento, nessun
 * riordino (max_num_reorder_frames 0), BT.709, 59,94 fps.
 */
#ifndef DW_H264_H
#define DW_H264_H

#include "dw/common.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
	unsigned profile_idc, constraint_flags, level_idc, sps_id;
	unsigned chroma_format_idc; /* 1 = 4:2:0 */
	unsigned bit_depth_luma, bit_depth_chroma;
	unsigned log2_max_frame_num, poc_type;
	unsigned max_num_ref_frames;
	bool gaps_in_frame_num_allowed;
	unsigned width_mbs, height_map_units;
	bool frame_mbs_only;
	unsigned coded_width, coded_height;     /* in pixel, multipli di 16 */
	unsigned crop_left, crop_right, crop_top, crop_bottom; /* in pixel */
	unsigned width, height;                 /* visibili, dopo il ritaglio */
	/* VUI */
	bool vui;
	bool colour_description;
	unsigned colour_primaries, transfer_characteristics, matrix_coefficients; /* 1 = BT.709, 6 = BT.601 */
	bool full_range;
	bool timing;
	uint32_t num_units_in_tick, time_scale; /* fps = time_scale / (2 * num_units_in_tick) */
	bool bitstream_restriction;
	unsigned max_num_reorder_frames, max_dec_frame_buffering;
} dw_h264_sps;

/* nal: un NAL SPS senza start code (primo byte = intestazione, tipo 7). */
dw_err dw_h264_parse_sps(const uint8_t *nal, size_t len, dw_h264_sps *out);
/* Cerca il primo SPS in un flusso Annex-B (es. il video header di STREAMINFO). */
dw_err dw_h264_find_sps(const uint8_t *annexb, size_t len, dw_h264_sps *out);

/* Riscrive un NAL SPS abbassando max_num_ref_frames a max_refs e (se c'è la
 * bitstream_restriction della VUI) max_dec_frame_buffering a max_dfb; i valori
 * già più bassi restano. Tutti gli altri campi sono copiati bit per bit e i
 * byte di prevenzione dell'emulazione si rifanno. Ritorna la lunghezza scritta
 * in out, 0 su errore. Serve ad allineare lo stream ai limiti del decoder della
 * Vita (al massimo 8 riferimenti a 960x544). */
size_t dw_h264_rewrite_sps(const uint8_t *nal, size_t len, unsigned max_refs, unsigned max_dfb, uint8_t *out,
                           size_t cap);
/* Come sopra su un flusso Annex-B (es. SPS + PPS del video header): copia tutto
 * e riscrive il primo SPS. */
size_t dw_h264_rewrite_header(const uint8_t *in, size_t len, unsigned max_refs, unsigned max_dfb, uint8_t *out,
                              size_t cap);

#ifdef __cplusplus
}
#endif

#endif /* DW_H264_H */
