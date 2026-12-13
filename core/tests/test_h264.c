/* SPDX-License-Identifier: AGPL-3.0-or-later */
#include "dw/h264.h"
#include "dwtest.h"

/* Video header reale di una PS5 (STREAMINFO, 960x540): SPS + PPS. */
static const uint8_t ps5_header[40] = {
	0x00, 0x00, 0x00, 0x01, 0x67, 0x4d, 0x40, 0x20, 0x91, 0x8a, 0x03, 0xc0, 0x45, 0xfb,
	0xc0, 0x5a, 0x80, 0x80, 0x80, 0xa0, 0x00, 0x00, 0xfa, 0x40, 0x00, 0x75, 0x30, 0x11,
	0x34, 0x38, 0x74, 0x54, 0x00, 0x00, 0x00, 0x01, 0x68, 0xee, 0x3c, 0x80,
};

/* SPS di x264 (Main, 960x540, 60 fps) con byte di prevenzione 00 00 03. */
static const uint8_t x264_header[] = {
	0x00, 0x00, 0x00, 0x01, 0x67, 0x4d, 0x40, 0x20, 0xd9, 0x00, 0xf0, 0x11, 0x7e, 0xf0, 0x11, 0x00, 0x00, 0x03,
	0x00, 0x01, 0x00, 0x00, 0x03, 0x00, 0x78, 0x8f, 0x18, 0x32, 0x48, 0x00, 0x00, 0x00, 0x01, 0x68, 0xeb, 0xc3,
};

TEST(test_h264_sps)
{
	dw_h264_sps s;
	CHECK(dw_h264_find_sps(ps5_header, sizeof(ps5_header), &s) == DW_OK);
	CHECK(s.profile_idc == 77 && s.constraint_flags == 0x40 && s.level_idc == 32 && s.sps_id == 0);
	CHECK(s.chroma_format_idc == 1 && s.bit_depth_luma == 8);
	CHECK(s.log2_max_frame_num == 7 && s.poc_type == 2);
	CHECK(s.max_num_ref_frames == 9 && !s.gaps_in_frame_num_allowed);
	CHECK(s.width_mbs == 60 && s.height_map_units == 34 && s.frame_mbs_only);
	CHECK(s.coded_width == 960 && s.coded_height == 544);
	CHECK(s.crop_left == 0 && s.crop_right == 0 && s.crop_top == 0 && s.crop_bottom == 4);
	CHECK(s.width == 960 && s.height == 540);
	CHECK(s.vui && s.colour_description && !s.full_range);
	CHECK(s.colour_primaries == 1 && s.transfer_characteristics == 1 && s.matrix_coefficients == 1); /* BT.709 */
	CHECK(s.timing && s.num_units_in_tick == 2002 && s.time_scale == 240000); /* 59,94 fps */
	CHECK(s.bitstream_restriction && s.max_num_reorder_frames == 0 && s.max_dec_frame_buffering == 9);

	CHECK(dw_h264_find_sps(x264_header, sizeof(x264_header), &s) == DW_OK);
	CHECK(s.profile_idc == 77 && s.level_idc == 32 && s.width == 960 && s.height == 540);
	CHECK(s.coded_height == 544 && s.crop_bottom == 4);
	CHECK(s.timing && s.num_units_in_tick > 0 && s.time_scale / (2 * s.num_units_in_tick) == 60);

	/* non un SPS, troncato, assente */
	CHECK(dw_h264_parse_sps(ps5_header + 36, 4, &s) == DW_ERR_PARSE);   /* PPS */
	CHECK(dw_h264_parse_sps(ps5_header + 4, 6, &s) == DW_ERR_PARSE);    /* troncato */
	static const uint8_t none[] = {0x00, 0x00, 0x01, 0x68, 0xee, 0x3c, 0x80};
	CHECK(dw_h264_find_sps(none, sizeof(none), &s) == DW_ERR_PARSE);
	/* ogni troncamento dell'SPS reale: mai un successo con valori a metà, mai un crash */
	for (size_t n = 4; n < 28; n++)
		CHECK(dw_h264_parse_sps(ps5_header + 4, n, &s) == DW_ERR_PARSE);
}

/* stessi campi a parte riferimenti e max_dec_frame_buffering */
static bool same_except_refs(const dw_h264_sps *a, const dw_h264_sps *b)
{
	return a->profile_idc == b->profile_idc && a->level_idc == b->level_idc && a->width == b->width &&
	       a->height == b->height && a->crop_bottom == b->crop_bottom && a->poc_type == b->poc_type &&
	       a->log2_max_frame_num == b->log2_max_frame_num && a->matrix_coefficients == b->matrix_coefficients &&
	       a->num_units_in_tick == b->num_units_in_tick && a->time_scale == b->time_scale &&
	       a->max_num_reorder_frames == b->max_num_reorder_frames && a->vui == b->vui &&
	       a->bitstream_restriction == b->bitstream_restriction;
}

TEST(test_h264_rewrite)
{
	uint8_t out[128];
	dw_h264_sps orig, s;
	CHECK(dw_h264_find_sps(ps5_header, sizeof(ps5_header), &orig) == DW_OK);

	/* stessi valori: identico byte per byte */
	size_t n = dw_h264_rewrite_header(ps5_header, sizeof(ps5_header), 16, 16, out, sizeof(out));
	CHECK(n == sizeof(ps5_header) && memcmp(out, ps5_header, n) == 0);

	/* 9 -> 8 riferimenti e max_dec_frame_buffering 9 -> 8 (limiti del decoder della Vita) */
	n = dw_h264_rewrite_header(ps5_header, sizeof(ps5_header), 8, 8, out, sizeof(out));
	CHECK(n > 0 && dw_h264_find_sps(out, n, &s) == DW_OK);
	CHECK(s.max_num_ref_frames == 8 && s.max_dec_frame_buffering == 8 && same_except_refs(&orig, &s));
	CHECK(n >= 8 && memcmp(out + n - 8, ps5_header + 32, 8) == 0); /* PPS intatto in coda */

	/* max_dec_frame_buffering a 1, riferimenti a 8 */
	n = dw_h264_rewrite_header(ps5_header, sizeof(ps5_header), 8, 1, out, sizeof(out));
	CHECK(n > 0 && dw_h264_find_sps(out, n, &s) == DW_OK);
	CHECK(s.max_num_ref_frames == 8 && s.max_dec_frame_buffering == 1 && same_except_refs(&orig, &s));

	/* SPS con byte di prevenzione: la riscrittura li rifà */
	dw_h264_sps xo;
	CHECK(dw_h264_find_sps(x264_header, sizeof(x264_header), &xo) == DW_OK);
	n = dw_h264_rewrite_header(x264_header, sizeof(x264_header), 16, 16, out, sizeof(out));
	CHECK(n == sizeof(x264_header) && memcmp(out, x264_header, n) == 0);
	n = dw_h264_rewrite_header(x264_header, sizeof(x264_header), 1, 1, out, sizeof(out));
	CHECK(n > 0 && dw_h264_find_sps(out, n, &s) == DW_OK);
	CHECK(s.max_num_ref_frames == (xo.max_num_ref_frames < 1 ? xo.max_num_ref_frames : 1) && same_except_refs(&xo, &s));

	/* errori: niente SPS, buffer piccolo */
	static const uint8_t none[] = {0x00, 0x00, 0x01, 0x68, 0xee, 0x3c, 0x80};
	CHECK(dw_h264_rewrite_header(none, sizeof(none), 8, 8, out, sizeof(out)) == 0);
	CHECK(dw_h264_rewrite_header(ps5_header, sizeof(ps5_header), 8, 8, out, 20) == 0);
}
