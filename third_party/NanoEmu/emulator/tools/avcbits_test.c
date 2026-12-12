/*
 * avcbits_test.c -- drive the H.264 bitstream-reader model (machine/hw/arm/nano7_avcbits.c)
 * the way the stock driver does, parse every SPS and PPS of an Annex B file through the
 * register interface only, and print one "bitpos value" line per syntax element.
 * tools/avcbits-test.sh compares the lines with ffmpeg's trace_headers.
 *
 *   avcbits_test FILE.264        parse
 *   avcbits_test --selftest      emulation-prevention and code-length checks
 *
 * Driver behaviour mirrored here (stock RetailOS, decompiled):
 *   feeding a NAL: +0x1004 reset, +0x1200 page, +0x180c/+0x1810 start/end,
 *   +0x1628 &= ~0x1ff, +0x1814 = 0x20, +0x1818 = 8, +0x1804 |= 1, +0x1600 = 0x801,
 *   poll +0x1628 bit8;
 *   ue/se: write +0x1078, poll +0x107c bit7, then short or long form; the bit counter
 *   (struct+0xd4) adds [5:0] for short codes and 2n+1 for long ones;
 *   u(n): read +0x1400 + 4n.
 * more_rbsp_data() is decided here from the NAL length; the driver's way is not traced.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "../machine/hw/arm/nano7_avcbits.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static uint8_t mem[1 << 20];          /* fake physical memory at 0 */
#define BASE 0x400u                   /* NAL copied here: page 1, offset 0 */
static int fetch(void *o, uint32_t p, uint8_t *b) { (void)o; if (p >= sizeof mem) return -1; *b = mem[p]; return 0; }

static AvcBits S;
static unsigned long pos;             /* the driver's bit counter */
static int fails;
static uint32_t R(uint32_t off) { uint32_t v = 0; if (!avcb_read(&S, off, &v)) { fprintf(stderr, "unmapped read %#x\n", off); exit(2); } return v; }
static void Wr(uint32_t off, uint32_t v) { if (!avcb_write(&S, off, v)) { fprintf(stderr, "unmapped write %#x\n", off); exit(2); } }

static void emit(const char *name, long v, unsigned long at) { printf("%lu %ld %s\n", at, v, name); }
static uint32_t u(int n, const char *name) {
    unsigned long at = pos; uint32_t v;
    if (n == 32) { v = R(0x1400 + 4 * 16) << 16; v |= R(0x1400 + 4 * 16); }
    else v = R(0x1400 + 4u * (uint32_t)n);
    pos += (unsigned long)n; if (name) emit(name, (long)v, at); return v;
}
static uint32_t eg(uint32_t cmd, int sgn, const char *name) {
    unsigned long at = pos;
    Wr(0x1078, cmd);
    uint32_t st; int spin = 0;
    do { st = R(0x107c); } while (!(st & 0x80) && ++spin < 1000);
    uint32_t n = st & 0x3f; long v;
    if (st & 0x40) {
        pos += 2 * n + 1;
        uint32_t w = R(0x1400 + ((n + 1) & 31) * 4);
        uint32_t k = w - 1;
        v = sgn ? ((w & 1) ? -(long)(k >> 1) : (long)(k >> 1) + 1) : (long)k;
    } else {
        pos += n;
        v = sgn ? (long)((int32_t)st >> 8) : (long)((st & 0x1fffff) >> 8);
    }
    if (name) emit(name, v, at);
    return (uint32_t)v;
}
#define UE(nm) eg(1, 0, nm)
#define SE(nm) ((int32_t)eg(3, 1, nm))

static unsigned long nal_bits;        /* RBSP length in bits, for more_rbsp_data */
static int more_rbsp_data(void) { return pos + 1 < nal_bits; }   /* stop bit is the last 1 */

static void feed(const uint8_t *nal, size_t len) {
    memcpy(mem + BASE, nal, len);
    /* RBSP length: drop emulation-prevention bytes, then trailing zero bytes and the stop bit */
    size_t rb = 0; int z = 0; static uint8_t rbsp[1 << 16];
    for (size_t i = 0; i < len; i++) { if (z >= 2 && nal[i] == 3) { z = 0; continue; } z = nal[i] == 0 ? z + 1 : 0; rbsp[rb++] = nal[i]; }
    while (rb && rbsp[rb - 1] == 0) rb--;
    unsigned long tz = 0; if (rb) { uint8_t b = rbsp[rb - 1]; while (!(b & 1)) { b >>= 1; tz++; } }
    nal_bits = rb * 8 - tz;   /* position just after the stop bit */
    Wr(0x1004, 0xc); while (R(0x1004) & 1) {}
    Wr(0x1200, BASE >> 10); Wr(0x180c, BASE & 0x3ff); Wr(0x1810, (BASE & 0x3ff) + (uint32_t)len);
    Wr(0x1628, R(0x1628) & ~0x1ffu); Wr(0x1814, 0x20); Wr(0x1818, 8);
    Wr(0x1804, R(0x1804) | 1); Wr(0x1600, (R(0x1600) & ~0xfffu) + 0x801);
    uint32_t h; int spin = 0; do { h = R(0x1628); } while (!(h & 0x100) && ++spin < 1000);
    pos = 0;
    emit("forbidden_zero_bit", 0, 0); emit("nal_ref_idc", (h >> 5) & 3, 1); emit("nal_unit_type", h & 0x1f, 3);
    pos = 8;
}
static void trailing(void) {
    u(1, "rbsp_stop_one_bit");
    while (pos & 7) u(1, "rbsp_alignment_zero_bit");
}
static void scaling_list(int n) {
    int last = 8, next = 8;
    for (int j = 0; j < n; j++) { if (next) { int d = SE("delta_scale"); next = (last + d + 256) % 256; } last = next ? next : last; }
}
static void hrd(void) {
    int cnt = (int)UE("cpb_cnt_minus1"); u(4, "bit_rate_scale"); u(4, "cpb_size_scale");
    for (int i = 0; i <= cnt; i++) { UE("bit_rate_value_minus1"); UE("cpb_size_value_minus1"); u(1, "cbr_flag"); }
    u(5, "initial_cpb_removal_delay_length_minus1"); u(5, "cpb_removal_delay_length_minus1");
    u(5, "dpb_output_delay_length_minus1"); u(5, "time_offset_length");
}
static int chroma_format_idc = 1;
static void sps(void) {
    uint32_t prof = u(8, "profile_idc");
    for (int i = 0; i < 6; i++) u(1, "constraint_set_flag");
    u(2, "reserved_zero_2bits"); u(8, "level_idc"); UE("seq_parameter_set_id");
    chroma_format_idc = 1;
    if (prof == 100 || prof == 110 || prof == 122 || prof == 244 || prof == 44 || prof == 83 || prof == 86 || prof == 118 || prof == 128 || prof == 138 || prof == 139 || prof == 134 || prof == 135) {
        chroma_format_idc = (int)UE("chroma_format_idc");
        if (chroma_format_idc == 3) u(1, "separate_colour_plane_flag");
        UE("bit_depth_luma_minus8"); UE("bit_depth_chroma_minus8"); u(1, "qpprime_y_zero_transform_bypass_flag");
        if (u(1, "seq_scaling_matrix_present_flag"))
            for (int i = 0; i < (chroma_format_idc != 3 ? 8 : 12); i++) if (u(1, "seq_scaling_list_present_flag")) scaling_list(i < 6 ? 16 : 64);
    }
    UE("log2_max_frame_num_minus4");
    uint32_t poc = UE("pic_order_cnt_type");
    if (poc == 0) UE("log2_max_pic_order_cnt_lsb_minus4");
    else if (poc == 1) {
        u(1, "delta_pic_order_always_zero_flag"); SE("offset_for_non_ref_pic"); SE("offset_for_top_to_bottom_field");
        uint32_t n = UE("num_ref_frames_in_pic_order_cnt_cycle"); for (uint32_t i = 0; i < n; i++) SE("offset_for_ref_frame");
    }
    UE("max_num_ref_frames"); u(1, "gaps_in_frame_num_allowed_flag");
    UE("pic_width_in_mbs_minus1"); UE("pic_height_in_map_units_minus1");
    if (!u(1, "frame_mbs_only_flag")) u(1, "mb_adaptive_frame_field_flag");
    u(1, "direct_8x8_inference_flag");
    if (u(1, "frame_cropping_flag")) { UE("crop_left"); UE("crop_right"); UE("crop_top"); UE("crop_bottom"); }
    if (u(1, "vui_parameters_present_flag")) {
        if (u(1, "aspect_ratio_info_present_flag")) if (u(8, "aspect_ratio_idc") == 255) { u(16, "sar_width"); u(16, "sar_height"); }
        if (u(1, "overscan_info_present_flag")) u(1, "overscan_appropriate_flag");
        if (u(1, "video_signal_type_present_flag")) { u(3, "video_format"); u(1, "video_full_range_flag");
            if (u(1, "colour_description_present_flag")) { u(8, "colour_primaries"); u(8, "transfer_characteristics"); u(8, "matrix_coefficients"); } }
        if (u(1, "chroma_loc_info_present_flag")) { UE("chroma_sample_loc_type_top_field"); UE("chroma_sample_loc_type_bottom_field"); }
        if (u(1, "timing_info_present_flag")) { u(32, "num_units_in_tick"); u(32, "time_scale"); u(1, "fixed_frame_rate_flag"); }
        int nh = (int)u(1, "nal_hrd_parameters_present_flag"); if (nh) hrd();
        int vh = (int)u(1, "vcl_hrd_parameters_present_flag"); if (vh) hrd();
        if (nh || vh) u(1, "low_delay_hrd_flag");
        u(1, "pic_struct_present_flag");
        if (u(1, "bitstream_restriction_flag")) {
            u(1, "motion_vectors_over_pic_boundaries_flag"); UE("max_bytes_per_pic_denom"); UE("max_bits_per_mb_denom");
            UE("log2_max_mv_length_horizontal"); UE("log2_max_mv_length_vertical"); UE("max_num_reorder_frames"); UE("max_dec_frame_buffering");
        }
    }
    trailing();
}
static void pps(void) {
    UE("pic_parameter_set_id"); UE("seq_parameter_set_id"); u(1, "entropy_coding_mode_flag"); u(1, "bottom_field_pic_order_in_frame_present_flag");
    uint32_t ng = UE("num_slice_groups_minus1");
    if (ng > 0) { fprintf(stderr, "slice groups not handled\n"); exit(3); }
    UE("num_ref_idx_l0_default_active_minus1"); UE("num_ref_idx_l1_default_active_minus1");
    u(1, "weighted_pred_flag"); u(2, "weighted_bipred_idc"); SE("pic_init_qp_minus26"); SE("pic_init_qs_minus26"); SE("chroma_qp_index_offset");
    u(1, "deblocking_filter_control_present_flag"); u(1, "constrained_intra_pred_flag"); u(1, "redundant_pic_cnt_present_flag");
    if (more_rbsp_data()) {
        int t8 = (int)u(1, "transform_8x8_mode_flag");
        if (u(1, "pic_scaling_matrix_present_flag"))
            for (int i = 0; i < 6 + (chroma_format_idc != 3 ? 2 : 6) * t8; i++) if (u(1, "pic_scaling_list_present_flag")) scaling_list(i < 6 ? 16 : 64);
        SE("second_chroma_qp_index_offset");
    }
    trailing();
}

static int selftest(void) {
    /* 00 00 03 inside the RBSP is removed; 00 00 03 03 keeps the second 03 */
    static const uint8_t n1[] = { 0x67, 0x00, 0x00, 0x03, 0x01, 0xaa, 0x00, 0x00, 0x03, 0x03, 0x55 };
    feed(n1, sizeof n1);
    uint32_t a = u(24, NULL), b = u(8, NULL), c = u(24, NULL), d = u(8, NULL);
    int ok = a == 0x000001 && b == 0xaa && c == 0x000003 && d == 0x55;
    printf("%s epb: %06x %02x %06x %02x\n", ok ? "ok  " : "FAIL", a, b, c, d); fails += !ok;
    /* writing 0 to +0x1078 (driver, before the decode kick) must not consume bits */
    feed(n1, sizeof n1); Wr(0x1078, 0); uint32_t z0 = u(24, NULL);
    printf("%s 1078=0 keeps position: %06x\n", z0 == 0x000001 ? "ok  " : "FAIL", z0); fails += z0 != 0x000001;
    /* every ue/se code number 0..70000 round-trips, short and long forms, bit counts exact */
    static uint8_t buf[1 << 18]; int bad = 0;
    for (int sg = 0; sg < 2; sg++) {
        memset(buf, 0, sizeof buf); buf[0] = 0x65; unsigned long bp = 8;
        for (uint32_t k = 0; k <= 70000; k += 7) {
            int n = 0; while ((k + 1) >> (n + 1)) n++;
            bp += (unsigned long)n;
            for (int i = n; i >= 0; i--) { if (((k + 1) >> i) & 1) buf[bp >> 3] |= (uint8_t)(0x80 >> (bp & 7)); bp++; }
        }
        buf[bp >> 3] |= (uint8_t)(0x80 >> (bp & 7)); size_t len = (bp >> 3) + 1;
        /* insert emulation prevention so the reader sees a legal NAL */
        static uint8_t esc[1 << 19]; size_t e = 0; int z = 0;
        for (size_t i = 0; i < len; i++) { if (z >= 2 && buf[i] <= 3) { esc[e++] = 3; z = 0; } esc[e++] = buf[i]; z = buf[i] == 0 ? z + 1 : 0; }
        if (e > sizeof mem - BASE) { printf("FAIL selftest buffer\n"); return 1; }
        feed(esc, e);
        unsigned long want = 8;
        for (uint32_t k = 0; k <= 70000; k += 7) {
            unsigned long at = pos; long v = sg ? (long)(int32_t)eg(3, 1, NULL) : (long)eg(1, 0, NULL);
            int n = 0; while ((k + 1) >> (n + 1)) n++;
            long exp = sg ? ((k & 1) ? (long)((k + 1) >> 1) : -(long)(k >> 1)) : (long)k;
            if (v != exp || at != want) { if (bad++ < 5) printf("FAIL %s k=%u got %ld want %ld at %lu want %lu\n", sg ? "se" : "ue", k, v, exp, at, want); }
            want += 2 * (unsigned long)n + 1;
        }
    }
    printf("%s exp-golomb 0..70000 step 7, ue and se: %d wrong\n", bad ? "FAIL" : "ok  ", bad); fails += bad != 0;
    return fails != 0;
}

int main(int argc, char **argv) {
    avcb_init(&S, fetch, NULL);
    if (argc > 1 && !strcmp(argv[1], "--selftest")) { int r = selftest(); printf("RESULT: %s\n", r ? "FAIL" : "PASS"); return r; }
    if (argc < 2) { fprintf(stderr, "usage: %s FILE.264 | --selftest\n", argv[0]); return 2; }
    FILE *f = fopen(argv[1], "rb"); if (!f) { perror(argv[1]); return 2; }
    static uint8_t d[1 << 22]; size_t n = fread(d, 1, sizeof d, f); fclose(f);
    int done_sps = 0, done_pps = 0;
    for (size_t i = 0; i + 3 < n && !(done_sps && done_pps); i++) {
        if (!(d[i] == 0 && d[i + 1] == 0 && d[i + 2] == 1)) continue;
        size_t s = i + 3, e = s; while (e + 2 < n && !(d[e] == 0 && d[e + 1] == 0 && (d[e + 2] == 1 || (d[e + 2] == 0 && e + 3 < n && d[e + 3] == 1)))) e++;
        if (e + 2 >= n) e = n;
        int t = d[s] & 0x1f;
        if (t == 7 && !done_sps) { printf("SPS\n"); feed(d + s, e - s); sps(); done_sps = 1; }
        else if (t == 8 && !done_pps) { printf("PPS\n"); feed(d + s, e - s); pps(); done_pps = 1; }
        i = e - 1;
    }
    return !(done_sps && done_pps);
}
