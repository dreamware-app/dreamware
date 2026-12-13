/* SPDX-License-Identifier: AGPL-3.0-or-later */
#include "dw/h264.h"

#include <string.h>

#define RBSP_MAX 512 /* un SPS reale è di 20-40 byte */

/* Byte di prevenzione dell'emulazione: nel NAL, dopo 00 00, un 03 si inserisce
 * davanti a ogni byte 00..03. Qui si tolgono (unescape) e si rimettono. */
static size_t unescape(const uint8_t *in, size_t n, uint8_t *out, size_t cap)
{
	size_t o = 0, zeros = 0;
	for (size_t i = 0; i < n; i++) {
		if (zeros >= 2 && in[i] == 3) {
			zeros = 0;
			continue;
		}
		if (o >= cap)
			return 0;
		out[o++] = in[i];
		zeros = in[i] == 0 ? zeros + 1 : 0;
	}
	return o;
}

static size_t escape(const uint8_t *in, size_t n, uint8_t *out, size_t cap)
{
	size_t o = 0, zeros = 0;
	for (size_t i = 0; i < n; i++) {
		if (zeros >= 2 && in[i] <= 3) {
			if (o >= cap)
				return 0;
			out[o++] = 3;
			zeros = 0;
		}
		if (o >= cap)
			return 0;
		out[o++] = in[i];
		zeros = in[i] == 0 ? zeros + 1 : 0;
	}
	return o;
}

/* Lettore di bit sull'RBSP (senza byte di prevenzione); pos in bit. */
typedef struct {
	const uint8_t *p;
	size_t nbits, pos;
	bool error;
} bits;

static unsigned read_bit(bits *b)
{
	if (b->pos >= b->nbits) {
		b->error = true;
		return 0;
	}
	unsigned v = (b->p[b->pos >> 3] >> (7 - (b->pos & 7))) & 1;
	b->pos++;
	return v;
}

static uint32_t read_bits(bits *b, unsigned n)
{
	uint32_t v = 0;
	for (unsigned i = 0; i < n; i++)
		v = v << 1 | read_bit(b);
	return v;
}

/* Exp-Golomb senza segno (ue(v)); limite di 31 zeri iniziali. */
static uint32_t read_ue(bits *b)
{
	unsigned zeros = 0;
	while (!b->error && read_bit(b) == 0) {
		if (++zeros > 31) {
			b->error = true;
			return 0;
		}
	}
	if (zeros == 0)
		return 0;
	return (uint32_t)((1ull << zeros) - 1 + read_bits(b, zeros));
}

static int32_t read_se(bits *b)
{
	uint32_t k = read_ue(b);
	return (k & 1) ? (int32_t)((k + 1) / 2) : -(int32_t)(k / 2);
}

static void skip_scaling_list(bits *b, unsigned size)
{
	int last = 8, next = 8;
	for (unsigned j = 0; j < size && !b->error; j++) {
		if (next != 0)
			next = (last + read_se(b) + 256) % 256;
		last = next == 0 ? last : next;
	}
}

static void skip_hrd(bits *b)
{
	unsigned cpb_cnt = read_ue(b) + 1;
	read_bits(b, 4 + 4); /* bit_rate_scale, cpb_size_scale */
	for (unsigned i = 0; i < cpb_cnt && i < 32 && !b->error; i++) {
		read_ue(b);   /* bit_rate_value_minus1 */
		read_ue(b);   /* cpb_size_value_minus1 */
		read_bit(b);  /* cbr_flag */
	}
	read_bits(b, 5 + 5 + 5 + 5); /* ritardi e lunghezze */
}

/* Posizioni in bit (nell'RBSP) dei campi riscrivibili e della fine dei dati. */
typedef struct {
	size_t refs_start, refs_end; /* max_num_ref_frames */
	size_t dfb_start, dfb_end;   /* max_dec_frame_buffering (0 se assente) */
	size_t end;                  /* dopo l'ultimo campo letto */
} sps_pos;

static dw_err parse_rbsp(const uint8_t *rbsp, size_t n, dw_h264_sps *s, sps_pos *o)
{
	memset(s, 0, sizeof(*s));
	memset(o, 0, sizeof(*o));
	bits b = {rbsp, n * 8, 0, false};
	s->profile_idc = read_bits(&b, 8);
	s->constraint_flags = read_bits(&b, 8);
	s->level_idc = read_bits(&b, 8);
	s->sps_id = read_ue(&b);
	s->chroma_format_idc = 1;
	s->bit_depth_luma = s->bit_depth_chroma = 8;
	unsigned p = s->profile_idc;
	if (p == 100 || p == 110 || p == 122 || p == 244 || p == 44 || p == 83 || p == 86 || p == 118 || p == 128 ||
	    p == 138 || p == 139 || p == 134 || p == 135) {
		s->chroma_format_idc = read_ue(&b);
		if (s->chroma_format_idc == 3)
			read_bit(&b); /* separate_colour_plane_flag */
		s->bit_depth_luma = read_ue(&b) + 8;
		s->bit_depth_chroma = read_ue(&b) + 8;
		read_bit(&b); /* qpprime_y_zero_transform_bypass_flag */
		if (read_bit(&b)) { /* seq_scaling_matrix_present_flag */
			unsigned cnt = s->chroma_format_idc != 3 ? 8 : 12;
			for (unsigned i = 0; i < cnt && !b.error; i++)
				if (read_bit(&b))
					skip_scaling_list(&b, i < 6 ? 16 : 64);
		}
	}
	s->log2_max_frame_num = read_ue(&b) + 4;
	s->poc_type = read_ue(&b);
	if (s->poc_type == 0) {
		read_ue(&b); /* log2_max_pic_order_cnt_lsb_minus4 */
	} else if (s->poc_type == 1) {
		read_bit(&b); /* delta_pic_order_always_zero_flag */
		read_se(&b);  /* offset_for_non_ref_pic */
		read_se(&b);  /* offset_for_top_to_bottom_field */
		unsigned cnt = read_ue(&b);
		for (unsigned i = 0; i < cnt && i < 256 && !b.error; i++)
			read_se(&b);
	}
	o->refs_start = b.pos;
	s->max_num_ref_frames = read_ue(&b);
	o->refs_end = b.pos;
	s->gaps_in_frame_num_allowed = read_bit(&b);
	s->width_mbs = read_ue(&b) + 1;
	s->height_map_units = read_ue(&b) + 1;
	s->frame_mbs_only = read_bit(&b);
	if (!s->frame_mbs_only)
		read_bit(&b); /* mb_adaptive_frame_field_flag */
	read_bit(&b);     /* direct_8x8_inference_flag */
	s->coded_width = s->width_mbs * 16;
	s->coded_height = s->height_map_units * 16 * (s->frame_mbs_only ? 1 : 2);
	if (read_bit(&b)) { /* frame_cropping_flag */
		/* unità di ritaglio per 4:2:0 (e frame progressivi): 2 pixel */
		unsigned cx = s->chroma_format_idc == 1 || s->chroma_format_idc == 2 ? 2 : 1;
		unsigned cy = (s->chroma_format_idc == 1 ? 2 : 1) * (s->frame_mbs_only ? 1 : 2);
		s->crop_left = read_ue(&b) * cx;
		s->crop_right = read_ue(&b) * cx;
		s->crop_top = read_ue(&b) * cy;
		s->crop_bottom = read_ue(&b) * cy;
	}
	s->vui = read_bit(&b);
	if (s->vui) {
		if (read_bit(&b) && read_bits(&b, 8) == 255) /* aspect ratio: Extended_SAR */
			read_bits(&b, 32);
		if (read_bit(&b)) /* overscan_info_present_flag */
			read_bit(&b);
		if (read_bit(&b)) { /* video_signal_type_present_flag */
			read_bits(&b, 3); /* video_format */
			s->full_range = read_bit(&b);
			s->colour_description = read_bit(&b);
			if (s->colour_description) {
				s->colour_primaries = read_bits(&b, 8);
				s->transfer_characteristics = read_bits(&b, 8);
				s->matrix_coefficients = read_bits(&b, 8);
			}
		}
		if (read_bit(&b)) { /* chroma_loc_info_present_flag */
			read_ue(&b);
			read_ue(&b);
		}
		s->timing = read_bit(&b);
		if (s->timing) {
			s->num_units_in_tick = read_bits(&b, 32);
			s->time_scale = read_bits(&b, 32);
			read_bit(&b); /* fixed_frame_rate_flag */
		}
		bool nal_hrd = read_bit(&b);
		if (nal_hrd)
			skip_hrd(&b);
		bool vcl_hrd = read_bit(&b);
		if (vcl_hrd)
			skip_hrd(&b);
		if (nal_hrd || vcl_hrd)
			read_bit(&b); /* low_delay_hrd_flag */
		read_bit(&b);     /* pic_struct_present_flag */
		s->bitstream_restriction = read_bit(&b);
		if (s->bitstream_restriction) {
			read_bit(&b); /* motion_vectors_over_pic_boundaries_flag */
			read_ue(&b);  /* max_bytes_per_pic_denom */
			read_ue(&b);  /* max_bits_per_mb_denom */
			read_ue(&b);  /* log2_max_mv_length_horizontal */
			read_ue(&b);  /* log2_max_mv_length_vertical */
			s->max_num_reorder_frames = read_ue(&b);
			o->dfb_start = b.pos;
			s->max_dec_frame_buffering = read_ue(&b);
			o->dfb_end = b.pos;
		}
	}
	o->end = b.pos;
	if (b.error || s->width_mbs > 1024 || s->height_map_units > 1024 || s->max_num_ref_frames > 16 ||
	    s->crop_left + s->crop_right >= s->coded_width || s->crop_top + s->crop_bottom >= s->coded_height)
		return DW_ERR_PARSE;
	s->width = s->coded_width - s->crop_left - s->crop_right;
	s->height = s->coded_height - s->crop_top - s->crop_bottom;
	return DW_OK;
}

dw_err dw_h264_parse_sps(const uint8_t *nal, size_t len, dw_h264_sps *s)
{
	memset(s, 0, sizeof(*s));
	if (len < 4 || (nal[0] & 0x1f) != 7)
		return DW_ERR_PARSE;
	uint8_t rbsp[RBSP_MAX];
	size_t n = unescape(nal + 1, len - 1, rbsp, sizeof(rbsp));
	sps_pos o;
	return n ? parse_rbsp(rbsp, n, s, &o) : DW_ERR_PARSE;
}

/* inizio e fine del primo NAL SPS (senza start code) in un flusso Annex-B */
static bool find_sps_nal(const uint8_t *a, size_t len, size_t *start, size_t *end)
{
	for (size_t i = 0; i + 3 < len; i++) {
		if (a[i] != 0 || a[i + 1] != 0 || a[i + 2] != 1 || (a[i + 3] & 0x1f) != 7)
			continue;
		size_t s = i + 3, e = s + 1;
		while (e + 2 < len && !(a[e] == 0 && a[e + 1] == 0 && (a[e + 2] == 1 || a[e + 2] == 0)))
			e++;
		if (e + 2 >= len)
			e = len;
		*start = s;
		*end = e;
		return true;
	}
	return false;
}

dw_err dw_h264_find_sps(const uint8_t *a, size_t len, dw_h264_sps *out)
{
	size_t s, e;
	if (!find_sps_nal(a, len, &s, &e))
		return DW_ERR_PARSE;
	return dw_h264_parse_sps(a + s, e - s, out);
}

/* ---- riscrittura */

typedef struct {
	uint8_t *p;
	size_t cap, pos; /* pos in bit */
	bool error;
} wbits;

static void write_bit(wbits *w, unsigned v)
{
	if (w->pos >= w->cap * 8) {
		w->error = true;
		return;
	}
	if (v)
		w->p[w->pos >> 3] |= (uint8_t)(0x80 >> (w->pos & 7));
	w->pos++;
}

static void write_ue(wbits *w, uint32_t v)
{
	uint64_t x = (uint64_t)v + 1;
	unsigned n = 0;
	while ((x >> (n + 1)) != 0)
		n++;
	for (unsigned i = 0; i < n; i++)
		write_bit(w, 0);
	for (int i = (int)n; i >= 0; i--)
		write_bit(w, (unsigned)((x >> i) & 1));
}

static void copy_bits(wbits *w, const uint8_t *src, size_t from, size_t to)
{
	for (size_t i = from; i < to; i++)
		write_bit(w, (src[i >> 3] >> (7 - (i & 7))) & 1);
}

size_t dw_h264_rewrite_sps(const uint8_t *nal, size_t len, unsigned max_refs, unsigned max_dfb, uint8_t *out,
                           size_t cap)
{
	if (len < 4 || cap < 2 || (nal[0] & 0x1f) != 7)
		return 0;
	uint8_t rbsp[RBSP_MAX], neu[RBSP_MAX + 8];
	size_t n = unescape(nal + 1, len - 1, rbsp, sizeof(rbsp));
	dw_h264_sps s;
	sps_pos o;
	if (!n || parse_rbsp(rbsp, n, &s, &o) != DW_OK)
		return 0;
	unsigned refs = s.max_num_ref_frames > max_refs ? max_refs : s.max_num_ref_frames;
	memset(neu, 0, sizeof(neu));
	wbits w = {neu, sizeof(neu), 0, false};
	copy_bits(&w, rbsp, 0, o.refs_start);
	write_ue(&w, refs);
	if (s.bitstream_restriction) {
		unsigned dfb = s.max_dec_frame_buffering > max_dfb ? max_dfb : s.max_dec_frame_buffering;
		copy_bits(&w, rbsp, o.refs_end, o.dfb_start);
		write_ue(&w, dfb);
		copy_bits(&w, rbsp, o.dfb_end, o.end);
	} else {
		copy_bits(&w, rbsp, o.refs_end, o.end);
	}
	write_bit(&w, 1); /* rbsp_stop_one_bit, poi zeri fino al byte */
	if (w.error)
		return 0;
	size_t nb = (w.pos + 7) / 8;
	out[0] = nal[0];
	size_t m = escape(neu, nb, out + 1, cap - 1);
	return m ? m + 1 : 0;
}

size_t dw_h264_rewrite_header(const uint8_t *in, size_t len, unsigned max_refs, unsigned max_dfb, uint8_t *out,
                              size_t cap)
{
	size_t s, e;
	if (!find_sps_nal(in, len, &s, &e) || s > cap)
		return 0;
	memcpy(out, in, s); /* tutto ciò che precede l'SPS, start code compreso */
	size_t m = dw_h264_rewrite_sps(in + s, e - s, max_refs, max_dfb, out + s, cap - s);
	if (!m || s + m + (len - e) > cap)
		return 0;
	memcpy(out + s + m, in + e, len - e); /* PPS e il resto */
	return s + m + (len - e);
}
