// SPDX-License-Identifier: MIT
// Standards timing tables, format helpers, PPM export, and NEON NV12 <-> BGRA conversion

#include "sa_internal.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

static const sa_timing_spec_t k_ntsc_spec = {
    .std                = SA_STD_NTSC,
    .total_lines        = 525,
    .active_height      = SA_NTSC_HEIGHT,
    .field_active_rows  = SA_NTSC_HEIGHT / 2, // 240
    .vbi_lines          = 20,
    .f_sc               = 315000000.0 / 88.0, // 3,579,545.454545 Hz
    .f_h                = (315000000.0 / 88.0) * (2.0 / 455.0), // 15,734.265734 Hz
    .line_us            = 1000000.0 / ((315000000.0 / 88.0) * (2.0 / 455.0)), // 63.555556 us
    .hsync_us           = 4.70,
    .eq_pulse_us        = 2.35,
    .vsync_broad_us     = 27.10,
    .burst_start_us     = 5.30,
    .burst_end_us       = 7.82,
    .backporch_start_us = 8.10,
    .backporch_end_us   = 9.20,
    .active_start_us    = 9.40,
    .active_dur_us      = 52.655556,
    .sync_level         = -0.40f,
    .burst_amp          = 0.20f,
};

static const sa_timing_spec_t k_pal_spec = {
    .std                = SA_STD_PAL,
    .total_lines        = 625,
    .active_height      = SA_PAL_HEIGHT,
    .field_active_rows  = SA_PAL_HEIGHT / 2, // 288
    .vbi_lines          = 23,
    .f_sc               = 4433618.75,
    .f_h                = 15625.0,
    .line_us            = 64.0,
    .hsync_us           = 4.70,
    .eq_pulse_us        = 2.35,
    .vsync_broad_us     = 27.30,
    .burst_start_us     = 5.60,
    .burst_end_us       = 7.86,
    .backporch_start_us = 8.20,
    .backporch_end_us   = 10.10,
    .active_start_us    = 10.50,
    .active_dur_us      = 51.95,
    .sync_level         = -0.42857143f, // -300 mV / 700 mV
    .burst_amp          = 0.21428572f,  // 150 mV peak / 700 mV
};

const sa_timing_spec_t *sa_get_timing_spec(sa_standard_t std) {
    return (std == SA_STD_PAL) ? &k_pal_spec : &k_ntsc_spec;
}

size_t sa_iq_bytes_per_sample(sa_iq_format_t fmt) {
    switch (fmt) {
        case SA_IQ_CS8:  return 2;
        case SA_IQ_CU8:  return 2;
        case SA_IQ_CS16: return 4;
        case SA_IQ_CF32: return 8;
        default:         return 2;
    }
}

const char *sa_iq_format_name(sa_iq_format_t fmt) {
    switch (fmt) {
        case SA_IQ_CS8:  return "cs8";
        case SA_IQ_CU8:  return "cu8";
        case SA_IQ_CS16: return "cs16";
        case SA_IQ_CF32: return "cf32";
        default:         return "unknown";
    }
}

bool sa_parse_iq_format(const char *s, sa_iq_format_t *out) {
    if (!s || !out) return false;
    if (strcasecmp(s, "cs8") == 0 || strcasecmp(s, "s8") == 0)   { *out = SA_IQ_CS8;  return true; }
    if (strcasecmp(s, "cu8") == 0 || strcasecmp(s, "u8") == 0)   { *out = SA_IQ_CU8;  return true; }
    if (strcasecmp(s, "cs16") == 0 || strcasecmp(s, "s16") == 0) { *out = SA_IQ_CS16; return true; }
    if (strcasecmp(s, "cf32") == 0 || strcasecmp(s, "f32") == 0) { *out = SA_IQ_CF32; return true; }
    return false;
}

const char *sa_standard_name(sa_standard_t std) {
    switch (std) {
        case SA_STD_NTSC: return "NTSC";
        case SA_STD_PAL:  return "PAL";
        case SA_STD_AUTO: return "AUTO";
        default:          return "UNKNOWN";
    }
}

bool sa_parse_standard(const char *s, sa_standard_t *out) {
    if (!s || !out) return false;
    if (strcasecmp(s, "ntsc") == 0) { *out = SA_STD_NTSC; return true; }
    if (strcasecmp(s, "pal") == 0)  { *out = SA_STD_PAL;  return true; }
    if (strcasecmp(s, "auto") == 0) { *out = SA_STD_AUTO; return true; }
    return false;
}

bool sa_has_neon(void) {
#if SA_USE_NEON
    return true;
#else
    return false;
#endif
}

static inline uint8_t clamp_u8(int v) {
    return (uint8_t)(v < 0 ? 0 : (v > 255 ? 255 : v));
}

// ITU-R BT.601 studio swing (Y: 16..235, Cb/Cr: 16..240) NV12 -> BGRA8888
// Fixed-point Q6 coefficients:
//   Y_lin = 74 * max(Y - 16, 0)         (255/219 * 64 = 74.52 -> 75)
//   R = (75*(Y-16) + 102*(Cr-128) + 32) >> 6
//   G = (75*(Y-16) -  25*(Cb-128) - 52*(Cr-128) + 32) >> 6
//   B = (75*(Y-16) + 129*(Cb-128) + 32) >> 6
void sa_nv12_to_bgra(
    const uint8_t *y_plane,  int stride_y,
    const uint8_t *uv_plane, int stride_uv,
    uint8_t       *bgra_out, int stride_bgra,
    int            width,    int height
) {
    for (int row = 0; row < height; row++) {
        const uint8_t *yp  = y_plane  + (size_t)row * (size_t)stride_y;
        const uint8_t *uvp = uv_plane + (size_t)(row >> 1) * (size_t)stride_uv;
        uint8_t       *dst = bgra_out + (size_t)row * (size_t)stride_bgra;

        int x = 0;
#if SA_USE_NEON
        const uint8x16_t v_y16   = vdupq_n_u8(16);
        const uint8x8_t  v_uv128 = vdup_n_u8(128);
        const int16x8_t  c_y     = vdupq_n_s16(75);
        const int16x8_t  c_rv    = vdupq_n_s16(102);
        const int16x8_t  c_gu    = vdupq_n_s16(-25);
        const int16x8_t  c_gv    = vdupq_n_s16(-52);
        const int16x8_t  c_bu    = vdupq_n_s16(129);
        const uint8x16_t v_alpha = vdupq_n_u8(255);

        for (; x + 16 <= width; x += 16) {
            uint8x16_t y_raw = vld1q_u8(yp + x);
            uint8x16_t y_sub = vqsubq_u8(y_raw, v_y16);
            int16x8_t  y_lo  = vreinterpretq_s16_u16(vmovl_u8(vget_low_u8(y_sub)));
            int16x8_t  y_hi  = vreinterpretq_s16_u16(vmovl_u8(vget_high_u8(y_sub)));

            uint8x8x2_t uv_raw = vld2_u8(uvp + x);
            int16x8_t u8 = vreinterpretq_s16_u16(vsubl_u8(uv_raw.val[0], v_uv128));
            int16x8_t v8 = vreinterpretq_s16_u16(vsubl_u8(uv_raw.val[1], v_uv128));

            // Duplicate each chroma sample horizontally (4:2:0 -> 4:4:4)
            int16x8x2_t u_dup = vzipq_s16(u8, u8);
            int16x8x2_t v_dup = vzipq_s16(v8, v8);

            int16x8_t r_c_lo = vmulq_s16(v_dup.val[0], c_rv);
            int16x8_t r_c_hi = vmulq_s16(v_dup.val[1], c_rv);
            int16x8_t g_c_lo = vmlaq_s16(vmulq_s16(u_dup.val[0], c_gu), v_dup.val[0], c_gv);
            int16x8_t g_c_hi = vmlaq_s16(vmulq_s16(u_dup.val[1], c_gu), v_dup.val[1], c_gv);
            int16x8_t b_c_lo = vmulq_s16(u_dup.val[0], c_bu);
            int16x8_t b_c_hi = vmulq_s16(u_dup.val[1], c_bu);

            int16x8_t y_s_lo = vmulq_s16(y_lo, c_y);
            int16x8_t y_s_hi = vmulq_s16(y_hi, c_y);

            uint8x8_t r_lo = vqrshrun_n_s16(vaddq_s16(y_s_lo, r_c_lo), 6);
            uint8x8_t r_hi = vqrshrun_n_s16(vaddq_s16(y_s_hi, r_c_hi), 6);
            uint8x8_t g_lo = vqrshrun_n_s16(vaddq_s16(y_s_lo, g_c_lo), 6);
            uint8x8_t g_hi = vqrshrun_n_s16(vaddq_s16(y_s_hi, g_c_hi), 6);
            uint8x8_t b_lo = vqrshrun_n_s16(vaddq_s16(y_s_lo, b_c_lo), 6);
            uint8x8_t b_hi = vqrshrun_n_s16(vaddq_s16(y_s_hi, b_c_hi), 6);

            uint8x16x4_t bgra;
            bgra.val[0] = vcombine_u8(b_lo, b_hi);
            bgra.val[1] = vcombine_u8(g_lo, g_hi);
            bgra.val[2] = vcombine_u8(r_lo, r_hi);
            bgra.val[3] = v_alpha;
            vst4q_u8(dst + 4 * x, bgra);
        }
#endif
        for (; x < width; x++) {
            int yv = (int)yp[x] - 16;
            if (yv < 0) yv = 0;
            int cb = (int)uvp[(x & ~1) + 0] - 128;
            int cr = (int)uvp[(x & ~1) + 1] - 128;
            int yl = 75 * yv + 32;
            dst[4 * x + 0] = clamp_u8((yl + 129 * cb) >> 6);
            dst[4 * x + 1] = clamp_u8((yl -  25 * cb - 52 * cr) >> 6);
            dst[4 * x + 2] = clamp_u8((yl + 102 * cr) >> 6);
            dst[4 * x + 3] = 255;
        }
    }
}

void sa_bgra_to_nv12(
    const uint8_t *bgra_in,  int stride_bgra,
    uint8_t       *y_plane,  int stride_y,
    uint8_t       *uv_plane, int stride_uv,
    int            width,    int height
) {
    for (int row = 0; row < height; row++) {
        const uint8_t *src = bgra_in + (size_t)row * (size_t)stride_bgra;
        uint8_t       *yp  = y_plane + (size_t)row * (size_t)stride_y;
        for (int x = 0; x < width; x++) {
            int b = src[4 * x + 0];
            int g = src[4 * x + 1];
            int r = src[4 * x + 2];
            int y = ((66 * r + 129 * g + 25 * b + 128) >> 8) + 16;
            yp[x] = (uint8_t)(y < 16 ? 16 : (y > 235 ? 235 : y));
        }
        if ((row & 1) == 0) {
            const uint8_t *src2 = (row + 1 < height)
                ? (bgra_in + (size_t)(row + 1) * (size_t)stride_bgra)
                : src;
            uint8_t *uvp = uv_plane + (size_t)(row >> 1) * (size_t)stride_uv;
            for (int x = 0; x + 1 < width; x += 2) {
                int b = (src[4*x+0] + src[4*(x+1)+0] + src2[4*x+0] + src2[4*(x+1)+0] + 2) >> 2;
                int g = (src[4*x+1] + src[4*(x+1)+1] + src2[4*x+1] + src2[4*(x+1)+1] + 2) >> 2;
                int r = (src[4*x+2] + src[4*(x+1)+2] + src2[4*x+2] + src2[4*(x+1)+2] + 2) >> 2;
                int cb = ((-38 * r -  74 * g + 112 * b + 128) >> 8) + 128;
                int cr = ((112 * r -  94 * g -  18 * b + 128) >> 8) + 128;
                uvp[x + 0] = (uint8_t)(cb < 16 ? 16 : (cb > 240 ? 240 : cb));
                uvp[x + 1] = (uint8_t)(cr < 16 ? 16 : (cr > 240 ? 240 : cr));
            }
        }
    }
}

bool sa_write_ppm(
    const char    *path,
    const uint8_t *bgra,
    int            stride_bgra,
    int            width,
    int            height
) {
    FILE *fp = fopen(path, "wb");
    if (!fp) return false;
    fprintf(fp, "P6\n%d %d\n255\n", width, height);
    uint8_t *row_rgb = (uint8_t *)malloc((size_t)width * 3);
    if (!row_rgb) {
        fclose(fp);
        return false;
    }
    bool ok = true;
    for (int y = 0; y < height; y++) {
        const uint8_t *src = bgra + (size_t)y * (size_t)stride_bgra;
        for (int x = 0; x < width; x++) {
            row_rgb[3 * x + 0] = src[4 * x + 2];
            row_rgb[3 * x + 1] = src[4 * x + 1];
            row_rgb[3 * x + 2] = src[4 * x + 0];
        }
        if (fwrite(row_rgb, 1, (size_t)width * 3, fp) != (size_t)width * 3) {
            ok = false;
            break;
        }
    }
    free(row_rgb);
    fclose(fp);
    return ok;
}
