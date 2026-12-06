// SPDX-License-Identifier: MIT
// Vectorized C11 + ARM NEON Front-End FM Discriminator, Filters, Resampler & Color Decoder

#include "sa_internal.h"
#include <string.h>

void sa_frontend_init(
    sa_frontend_state_t *st,
    double               sample_rate,
    double               video_bw_hz,
    double               deemphasis_us
) {
    memset(st, 0, sizeof(*st));

    // Design 7-tap symmetric Hamming-windowed sinc FIR for post-FM baseband video LPF.
    // Linear phase guarantees identical group delay for sync pulses, luma edges, and QAM chroma.
    double fc = video_bw_hz / sample_rate;
    if (fc > 0.46) fc = 0.46;
    if (fc < 0.05) fc = 0.05;

    double raw[7];
    double sum = 0.0;
    for (int i = 0; i < 7; i++) {
        int n = i - 3;
        double sinc = (n == 0) ? (2.0 * fc) : (sin(2.0 * M_PI * fc * (double)n) / (M_PI * (double)n));
        double win  = 0.54 - 0.46 * cos(2.0 * M_PI * (double)i / 6.0);
        raw[i] = sinc * win;
        sum += raw[i];
    }
    for (int i = 0; i < 4; i++) {
        st->vid_taps[i] = (float)(raw[i] / sum);
    }

    if (deemphasis_us > 0.05) {
        double dt_us = 1000000.0 / sample_rate;
        st->deemph_alpha = (float)(dt_us / (deemphasis_us + dt_us));
        st->use_deemph   = true;
    } else {
        st->deemph_alpha = 1.0f;
        st->use_deemph   = false;
    }
}

// Fast polynomial atan2f accurate to < 0.0005 rad across [-pi, pi]
static inline float fast_atan2_scalar(float y, float x) {
    const float eps = 1e-20f;
    float ax = fabsf(x) + eps;
    float ay = fabsf(y);
    float mn = (ax < ay) ? ax : ay;
    float mx = (ax > ay) ? ax : ay;
    float a  = mn / mx;
    float s  = a * a;
    float r  = ((-0.0464964749f * s + 0.15931422f) * s - 0.327622764f) * s * a + a;
    if (ay > ax) r = 1.5707963268f - r;
    if (x < 0.0f) r = 3.1415926536f - r;
    return copysignf(r, y);
}

#if SA_USE_NEON
static inline float32x4_t fast_atan2_neon(float32x4_t y, float32x4_t x) {
    const float32x4_t v_eps  = vdupq_n_f32(1e-20f);
    const float32x4_t v_c3   = vdupq_n_f32(-0.0464964749f);
    const float32x4_t v_c2   = vdupq_n_f32(0.15931422f);
    const float32x4_t v_c1   = vdupq_n_f32(-0.327622764f);
    const float32x4_t v_pi2  = vdupq_n_f32(1.5707963268f);
    const float32x4_t v_pi   = vdupq_n_f32(3.1415926536f);
    const uint32x4_t  sign_m = vdupq_n_u32(0x80000000u);

    float32x4_t ax = vaddq_f32(vabsq_f32(x), v_eps);
    float32x4_t ay = vabsq_f32(y);
    float32x4_t mn = vminq_f32(ax, ay);
    float32x4_t mx = vmaxq_f32(ax, ay);
    float32x4_t a  = vdivq_f32(mn, mx);
    float32x4_t s  = vmulq_f32(a, a);

    float32x4_t p = vfmaq_f32(v_c2, v_c3, s);
    p = vfmaq_f32(v_c1, p, s);
    p = vmulq_f32(p, vmulq_f32(s, a));
    float32x4_t r = vaddq_f32(p, a);

    uint32x4_t swap_m = vcgtq_f32(ay, ax);
    r = vbslq_f32(swap_m, vsubq_f32(v_pi2, r), r);

    uint32x4_t negx_m = vcltq_f32(x, vdupq_n_f32(0.0f));
    r = vbslq_f32(negx_m, vsubq_f32(v_pi, r), r);

    // Copy sign bit of y onto r
    uint32x4_t r_bits = vbslq_u32(sign_m, vreinterpretq_u32_f32(y), vreinterpretq_u32_f32(r));
    return vreinterpretq_f32_u32(r_bits);
}
#endif

// Unpack up to CHUNK complex samples into float arrays with 4-sample history prefix
#define FE_CHUNK 512

static void unpack_iq_chunk(
    sa_iq_format_t fmt,
    const void    *iq_in,
    size_t         offset,
    size_t         count,
    float         *re_dst,
    float         *im_dst
) {
    size_t i = 0;
    switch (fmt) {
        case SA_IQ_CS8: {
            const int8_t *src = (const int8_t *)iq_in + 2 * offset;
            const float scale = 1.0f / 128.0f;
#if SA_USE_NEON
            const float32x4_t v_scale = vdupq_n_f32(scale);
            for (; i + 16 <= count; i += 16) {
                int8x16x2_t raw = vld2q_s8(src + 2 * i);
                int16x8_t re_lo = vmovl_s8(vget_low_s8(raw.val[0]));
                int16x8_t re_hi = vmovl_s8(vget_high_s8(raw.val[0]));
                int16x8_t im_lo = vmovl_s8(vget_low_s8(raw.val[1]));
                int16x8_t im_hi = vmovl_s8(vget_high_s8(raw.val[1]));

                vst1q_f32(re_dst + i +  0, vmulq_f32(vcvtq_f32_s32(vmovl_s16(vget_low_s16(re_lo))),  v_scale));
                vst1q_f32(re_dst + i +  4, vmulq_f32(vcvtq_f32_s32(vmovl_s16(vget_high_s16(re_lo))), v_scale));
                vst1q_f32(re_dst + i +  8, vmulq_f32(vcvtq_f32_s32(vmovl_s16(vget_low_s16(re_hi))),  v_scale));
                vst1q_f32(re_dst + i + 12, vmulq_f32(vcvtq_f32_s32(vmovl_s16(vget_high_s16(re_hi))), v_scale));

                vst1q_f32(im_dst + i +  0, vmulq_f32(vcvtq_f32_s32(vmovl_s16(vget_low_s16(im_lo))),  v_scale));
                vst1q_f32(im_dst + i +  4, vmulq_f32(vcvtq_f32_s32(vmovl_s16(vget_high_s16(im_lo))), v_scale));
                vst1q_f32(im_dst + i +  8, vmulq_f32(vcvtq_f32_s32(vmovl_s16(vget_low_s16(im_hi))),  v_scale));
                vst1q_f32(im_dst + i + 12, vmulq_f32(vcvtq_f32_s32(vmovl_s16(vget_high_s16(im_hi))), v_scale));
            }
#endif
            for (; i < count; i++) {
                re_dst[i] = (float)src[2 * i + 0] * scale;
                im_dst[i] = (float)src[2 * i + 1] * scale;
            }
            break;
        }
        case SA_IQ_CU8: {
            const uint8_t *src = (const uint8_t *)iq_in + 2 * offset;
            const float scale = 1.0f / 128.0f;
#if SA_USE_NEON
            const uint8x8_t   v_bias  = vdup_n_u8(128);
            const float32x4_t v_scale = vdupq_n_f32(scale);
            for (; i + 8 <= count; i += 8) {
                uint8x8x2_t raw = vld2_u8(src + 2 * i);
                int16x8_t re16 = vreinterpretq_s16_u16(vsubl_u8(raw.val[0], v_bias));
                int16x8_t im16 = vreinterpretq_s16_u16(vsubl_u8(raw.val[1], v_bias));
                vst1q_f32(re_dst + i + 0, vmulq_f32(vcvtq_f32_s32(vmovl_s16(vget_low_s16(re16))),  v_scale));
                vst1q_f32(re_dst + i + 4, vmulq_f32(vcvtq_f32_s32(vmovl_s16(vget_high_s16(re16))), v_scale));
                vst1q_f32(im_dst + i + 0, vmulq_f32(vcvtq_f32_s32(vmovl_s16(vget_low_s16(im16))),  v_scale));
                vst1q_f32(im_dst + i + 4, vmulq_f32(vcvtq_f32_s32(vmovl_s16(vget_high_s16(im16))), v_scale));
            }
#endif
            for (; i < count; i++) {
                re_dst[i] = ((float)src[2 * i + 0] - 128.0f) * scale;
                im_dst[i] = ((float)src[2 * i + 1] - 128.0f) * scale;
            }
            break;
        }
        case SA_IQ_CS16: {
            const int16_t *src = (const int16_t *)iq_in + 2 * offset;
            const float scale = 1.0f / 32768.0f;
#if SA_USE_NEON
            const float32x4_t v_scale = vdupq_n_f32(scale);
            for (; i + 8 <= count; i += 8) {
                int16x8x2_t raw = vld2q_s16(src + 2 * i);
                vst1q_f32(re_dst + i + 0, vmulq_f32(vcvtq_f32_s32(vmovl_s16(vget_low_s16(raw.val[0]))),  v_scale));
                vst1q_f32(re_dst + i + 4, vmulq_f32(vcvtq_f32_s32(vmovl_s16(vget_high_s16(raw.val[0]))), v_scale));
                vst1q_f32(im_dst + i + 0, vmulq_f32(vcvtq_f32_s32(vmovl_s16(vget_low_s16(raw.val[1]))),  v_scale));
                vst1q_f32(im_dst + i + 4, vmulq_f32(vcvtq_f32_s32(vmovl_s16(vget_high_s16(raw.val[1]))), v_scale));
            }
#endif
            for (; i < count; i++) {
                re_dst[i] = (float)src[2 * i + 0] * scale;
                im_dst[i] = (float)src[2 * i + 1] * scale;
            }
            break;
        }
        case SA_IQ_CF32: {
            const float *src = (const float *)iq_in + 2 * offset;
#if SA_USE_NEON
            for (; i + 4 <= count; i += 4) {
                float32x4x2_t raw = vld2q_f32(src + 2 * i);
                vst1q_f32(re_dst + i, raw.val[0]);
                vst1q_f32(im_dst + i, raw.val[1]);
            }
#endif
            for (; i < count; i++) {
                re_dst[i] = src[2 * i + 0];
                im_dst[i] = src[2 * i + 1];
            }
            break;
        }
    }
}

void sa_frontend_process_block(
    sa_frontend_state_t *st,
    sa_iq_format_t       fmt,
    const void          *iq_in,
    size_t               n_samples,
    float                freq_scale,
    float                squelch_env2,
    float               *video_out,
    float               *out_mean_env2
) {
    // Stack L1 buffers sized for zero cache thrashing on Cortex-A55 (32 KB L1D)
    float re_raw[4 + FE_CHUNK];
    float im_raw[4 + FE_CHUNK];
    float re_flt[1 + FE_CHUNK];
    float im_flt[1 + FE_CHUNK];
    float disc_buf[6 + FE_CHUNK];

    const float h0 = st->vid_taps[0];
    const float h1 = st->vid_taps[1];
    const float h2 = st->vid_taps[2];
    const float h3 = st->vid_taps[3];

    double env2_acc = 0.0;
    size_t pos = 0;

    while (pos < n_samples) {
        size_t cnt = n_samples - pos;
        if (cnt > FE_CHUNK) cnt = FE_CHUNK;

        // 1. Prepend 4-sample channel filter history and unpack I/Q
        memcpy(re_raw, st->ch_re_hist, 4 * sizeof(float));
        memcpy(im_raw, st->ch_im_hist, 4 * sizeof(float));
        unpack_iq_chunk(fmt, iq_in, pos, cnt, re_raw + 4, im_raw + 4);
        memcpy(st->ch_re_hist, re_raw + cnt, 4 * sizeof(float));
        memcpy(st->ch_im_hist, im_raw + cnt, 4 * sizeof(float));

        // 2. 5-tap symmetric channel FIR: [1, 4, 6, 4, 1] / 16
        re_flt[0] = st->prev_re;
        im_flt[0] = st->prev_im;

        size_t i = 0;
#if SA_USE_NEON
        const float32x4_t c_1_16 = vdupq_n_f32(0.0625f);
        const float32x4_t c_4_16 = vdupq_n_f32(0.25f);
        const float32x4_t c_6_16 = vdupq_n_f32(0.375f);
        for (; i + 4 <= cnt; i += 4) {
            float32x4_t r0 = vld1q_f32(re_raw + i + 0);
            float32x4_t r1 = vld1q_f32(re_raw + i + 1);
            float32x4_t r2 = vld1q_f32(re_raw + i + 2);
            float32x4_t r3 = vld1q_f32(re_raw + i + 3);
            float32x4_t r4 = vld1q_f32(re_raw + i + 4);
            float32x4_t rf = vmulq_f32(vaddq_f32(r0, r4), c_1_16);
            rf = vfmaq_f32(rf, vaddq_f32(r1, r3), c_4_16);
            rf = vfmaq_f32(rf, r2, c_6_16);
            vst1q_f32(re_flt + 1 + i, rf);

            float32x4_t q0 = vld1q_f32(im_raw + i + 0);
            float32x4_t q1 = vld1q_f32(im_raw + i + 1);
            float32x4_t q2 = vld1q_f32(im_raw + i + 2);
            float32x4_t q3 = vld1q_f32(im_raw + i + 3);
            float32x4_t q4 = vld1q_f32(im_raw + i + 4);
            float32x4_t qf = vmulq_f32(vaddq_f32(q0, q4), c_1_16);
            qf = vfmaq_f32(qf, vaddq_f32(q1, q3), c_4_16);
            qf = vfmaq_f32(qf, q2, c_6_16);
            vst1q_f32(im_flt + 1 + i, qf);
        }
#endif
        for (; i < cnt; i++) {
            re_flt[1 + i] = 0.0625f * (re_raw[i] + re_raw[i + 4])
                          + 0.25f   * (re_raw[i + 1] + re_raw[i + 3])
                          + 0.375f  * re_raw[i + 2];
            im_flt[1 + i] = 0.0625f * (im_raw[i] + im_raw[i + 4])
                          + 0.25f   * (im_raw[i + 1] + im_raw[i + 3])
                          + 0.375f  * im_raw[i + 2];
        }
        st->prev_re = re_flt[cnt];
        st->prev_im = im_flt[cnt];

        // 3. Polar FM discriminator + soft click-suppression squelch
        memcpy(disc_buf, st->vid_hist, 6 * sizeof(float));
        i = 0;
#if SA_USE_NEON
        const float32x4_t v_fscale = vdupq_n_f32(freq_scale);
        const float32x4_t v_sq     = vdupq_n_f32(squelch_env2);
        float32x4_t v_env_acc      = vdupq_n_f32(0.0f);
        for (; i + 4 <= cnt; i += 4) {
            float32x4_t r_prev = vld1q_f32(re_flt + i);
            float32x4_t q_prev = vld1q_f32(im_flt + i);
            float32x4_t r_cur  = vld1q_f32(re_flt + i + 1);
            float32x4_t q_cur  = vld1q_f32(im_flt + i + 1);

            float32x4_t dot   = vfmaq_f32(vmulq_f32(r_cur, r_prev), q_cur, q_prev);
            float32x4_t cross = vfmsq_f32(vmulq_f32(q_cur, r_prev), r_cur, q_prev);
            float32x4_t env2  = vfmaq_f32(vmulq_f32(r_cur, r_cur), q_cur, q_cur);
            v_env_acc = vaddq_f32(v_env_acc, env2);

            float32x4_t dphi = fast_atan2_neon(cross, dot);
            // Soft limiter on deep multipath fades suppresses FM static pop/click spikes
            float32x4_t w    = vdivq_f32(env2, vaddq_f32(env2, v_sq));
            float32x4_t fm   = vmulq_f32(vmulq_f32(dphi, v_fscale), w);
            vst1q_f32(disc_buf + 6 + i, fm);
        }
        env2_acc += (double)vaddvq_f32(v_env_acc);
#endif
        for (; i < cnt; i++) {
            float rp = re_flt[i],     qp = im_flt[i];
            float rc = re_flt[i + 1], qc = im_flt[i + 1];
            float dot   = rc * rp + qc * qp;
            float cross = qc * rp - rc * qp;
            float env2  = rc * rc + qc * qc;
            env2_acc += (double)env2;
            float dphi = fast_atan2_scalar(cross, dot);
            float w    = env2 / (env2 + squelch_env2);
            disc_buf[6 + i] = dphi * freq_scale * w;
        }
        memcpy(st->vid_hist, disc_buf + cnt, 6 * sizeof(float));

        // 4. 7-tap symmetric linear-phase post-discriminator video LPF
        float *out_p = video_out + pos;
        i = 0;
#if SA_USE_NEON
        const float32x4_t vh0 = vdupq_n_f32(h0);
        const float32x4_t vh1 = vdupq_n_f32(h1);
        const float32x4_t vh2 = vdupq_n_f32(h2);
        const float32x4_t vh3 = vdupq_n_f32(h3);
        for (; i + 4 <= cnt; i += 4) {
            float32x4_t x0 = vld1q_f32(disc_buf + i + 0);
            float32x4_t x1 = vld1q_f32(disc_buf + i + 1);
            float32x4_t x2 = vld1q_f32(disc_buf + i + 2);
            float32x4_t x3 = vld1q_f32(disc_buf + i + 3);
            float32x4_t x4 = vld1q_f32(disc_buf + i + 4);
            float32x4_t x5 = vld1q_f32(disc_buf + i + 5);
            float32x4_t x6 = vld1q_f32(disc_buf + i + 6);

            float32x4_t acc = vmulq_f32(x3, vh3);
            acc = vfmaq_f32(acc, vaddq_f32(x2, x4), vh2);
            acc = vfmaq_f32(acc, vaddq_f32(x1, x5), vh1);
            acc = vfmaq_f32(acc, vaddq_f32(x0, x6), vh0);
            vst1q_f32(out_p + i, acc);
        }
#endif
        for (; i < cnt; i++) {
            out_p[i] = h3 * disc_buf[i + 3]
                     + h2 * (disc_buf[i + 2] + disc_buf[i + 4])
                     + h1 * (disc_buf[i + 1] + disc_buf[i + 5])
                     + h0 * (disc_buf[i + 0] + disc_buf[i + 6]);
        }

        // 5. Optional 1-pole de-emphasis
        if (st->use_deemph) {
            float y = st->deemph_state;
            const float a = st->deemph_alpha;
            for (size_t k = 0; k < cnt; k++) {
                y += a * (out_p[k] - y);
                out_p[k] = y;
            }
            st->deemph_state = y;
        }

        pos += cnt;
    }

    if (out_mean_env2 && n_samples > 0) {
        *out_mean_env2 = (float)(env2_acc / (double)n_samples);
    }
}

void sa_resample_line_linear(
    const float *src,
    int          src_len,
    double       src_start,
    double       src_step,
    float       *dst,
    int          dst_len
) {
    const int max_idx = src_len - 2;
    if (max_idx < 0) {
        memset(dst, 0, (size_t)dst_len * sizeof(float));
        return;
    }

    // Fixed-point 16.16 index accumulator for fast sub-sample interpolation
    int64_t pos_q16  = (int64_t)llround(src_start * 65536.0);
    int64_t step_q16 = (int64_t)llround(src_step  * 65536.0);
    const float inv_65536 = 1.0f / 65536.0f;

    int x = 0;
#if SA_USE_NEON
    const float32x4_t v_inv = vdupq_n_f32(inv_65536);
    for (; x + 4 <= dst_len; x += 4) {
        int i0 = (int)(pos_q16 >> 16); int f0 = (int)(pos_q16 & 0xFFFF); pos_q16 += step_q16;
        int i1 = (int)(pos_q16 >> 16); int f1 = (int)(pos_q16 & 0xFFFF); pos_q16 += step_q16;
        int i2 = (int)(pos_q16 >> 16); int f2 = (int)(pos_q16 & 0xFFFF); pos_q16 += step_q16;
        int i3 = (int)(pos_q16 >> 16); int f3 = (int)(pos_q16 & 0xFFFF); pos_q16 += step_q16;

        if (i0 < 0) i0 = 0; else if (i0 > max_idx) i0 = max_idx;
        if (i1 < 0) i1 = 0; else if (i1 > max_idx) i1 = max_idx;
        if (i2 < 0) i2 = 0; else if (i2 > max_idx) i2 = max_idx;
        if (i3 < 0) i3 = 0; else if (i3 > max_idx) i3 = max_idx;

        float s0_arr[4] = {src[i0],     src[i1],     src[i2],     src[i3]};
        float s1_arr[4] = {src[i0 + 1], src[i1 + 1], src[i2 + 1], src[i3 + 1]};
        int32_t fr_arr[4] = {f0, f1, f2, f3};

        float32x4_t v0   = vld1q_f32(s0_arr);
        float32x4_t v1   = vld1q_f32(s1_arr);
        float32x4_t frac = vmulq_f32(vcvtq_f32_s32(vld1q_s32(fr_arr)), v_inv);
        vst1q_f32(dst + x, vfmaq_f32(v0, vsubq_f32(v1, v0), frac));
    }
#endif
    for (; x < dst_len; x++) {
        int idx = (int)(pos_q16 >> 16);
        float frac = (float)(pos_q16 & 0xFFFF) * inv_65536;
        pos_q16 += step_q16;
        if (idx < 0) idx = 0;
        if (idx > max_idx) idx = max_idx;
        dst[x] = src[idx] + frac * (src[idx + 1] - src[idx]);
    }
}

void sa_decode_mono_line_nv12(
    const float *comp_line,
    float        pedestal,
    bool         write_uv_row,
    uint8_t     *y_out,
    uint8_t     *uv_out
) {
    const float y_gain = 219.0f / (1.0f - pedestal);
    int x = 0;
#if SA_USE_NEON
    const float32x4_t v_ped  = vdupq_n_f32(pedestal);
    const float32x4_t v_gain = vdupq_n_f32(y_gain);
    const float32x4_t v_16   = vdupq_n_f32(16.5f);
    const float32x4_t v_min  = vdupq_n_f32(16.0f);
    const float32x4_t v_max  = vdupq_n_f32(235.0f);
    for (; x + 8 <= SA_ACTIVE_WIDTH; x += 8) {
        float32x4_t c0 = vfmaq_f32(v_16, vsubq_f32(vld1q_f32(comp_line + x),     v_ped), v_gain);
        float32x4_t c1 = vfmaq_f32(v_16, vsubq_f32(vld1q_f32(comp_line + x + 4), v_ped), v_gain);
        c0 = vminq_f32(vmaxq_f32(c0, v_min), v_max);
        c1 = vminq_f32(vmaxq_f32(c1, v_min), v_max);
        uint16x4_t u0 = vmovn_u32(vcvtq_u32_f32(c0));
        uint16x4_t u1 = vmovn_u32(vcvtq_u32_f32(c1));
        vst1_u8(y_out + x, vmovn_u16(vcombine_u16(u0, u1)));
    }
#endif
    for (; x < SA_ACTIVE_WIDTH; x++) {
        float y = 16.5f + (comp_line[x] - pedestal) * y_gain;
        if (y < 16.0f)  y = 16.0f;
        if (y > 235.0f) y = 235.0f;
        y_out[x] = (uint8_t)y;
    }
    if (write_uv_row && uv_out) {
        memset(uv_out, 128, SA_ACTIVE_WIDTH);
    }
}

void sa_decode_color_line_nv12(
    const float *comp_line,
    const float *prev_comp_line,
    float       *u_line_io,
    float       *v_line_io,
    bool         has_prev_uv,
    bool         is_pal,
    bool         use_comb,
    float        pedestal,
    const float *sin_carrier,
    const float *cos_carrier,
    float        rot_cos,
    float        rot_sin,
    float        v_sign,
    float        chroma_gain,
    bool         write_uv_row,
    uint8_t     *y_out,
    uint8_t     *uv_out
) {
    // Padded buffers for 9-tap symmetric chroma LPF (~1.3 MHz on 13.5 MHz BT.601 line grid)
    float u_mix[4 + SA_ACTIVE_WIDTH + 4];
    float v_mix[4 + SA_ACTIVE_WIDTH + 4];
    float luma_pre[SA_ACTIVE_WIDTH];
    float comb_w_buf[SA_ACTIVE_WIDTH];

    // Pre-rotate local carrier scalars:
    //   u_osc(x) =  cos(a)*2*sin(w*x) + sin(a)*2*cos(w*x)
    //   v_osc(x) = v_sign * (-sin(a)*2*sin(w*x) + cos(a)*2*cos(w*x))
    const float cu_s =  rot_cos * chroma_gain;
    const float cu_c =  rot_sin * chroma_gain;
    const float cv_s = -rot_sin * v_sign * chroma_gain;
    const float cv_c =  rot_cos * v_sign * chroma_gain;

    const bool ntsc_comb = (!is_pal && use_comb && prev_comp_line != NULL);

    int x = 0;
#if SA_USE_NEON
    const float32x4_t v_cus   = vdupq_n_f32(cu_s);
    const float32x4_t v_cuc   = vdupq_n_f32(cu_c);
    const float32x4_t v_cvs   = vdupq_n_f32(cv_s);
    const float32x4_t v_cvc   = vdupq_n_f32(cv_c);
    const float32x4_t v_half  = vdupq_n_f32(0.5f);
    const float32x4_t v_one   = vdupq_n_f32(1.0f);
    const float32x4_t v_zero  = vdupq_n_f32(0.0f);
    const float32x4_t v_inv_t = vdupq_n_f32(1.0f / 0.18f);

    for (; x + 4 <= SA_ACTIVE_WIDTH; x += 4) {
        float32x4_t c_cur = vld1q_f32(comp_line + x);
        float32x4_t sn    = vld1q_f32(sin_carrier + x);
        float32x4_t cs    = vld1q_f32(cos_carrier + x);

        float32x4_t ch_src = c_cur;
        if (ntsc_comb) {
            // Adjacent same-field NTSC lines have 180-deg subcarrier inversion:
            //   sum/2 = pure luma, diff/2 = pure chroma (gated on vertical similarity)
            float32x4_t c_prv = vld1q_f32(prev_comp_line + x);
            float32x4_t c_sum = vmulq_f32(vaddq_f32(c_cur, c_prv), v_half);
            float32x4_t c_dif = vmulq_f32(vsubq_f32(c_cur, c_prv), v_half);
            // Edge detector on 2-line sum difference rejects false combing on horizontal edges
            float32x4_t w = vsubq_f32(v_one, vmulq_f32(vabsq_f32(vsubq_f32(c_cur, c_sum)), v_inv_t));
            w = vminq_f32(vmaxq_f32(w, v_zero), v_one);
            ch_src = vfmaq_f32(vmulq_f32(c_cur, vsubq_f32(v_one, w)), c_dif, w);
            vst1q_f32(luma_pre + x, vfmaq_f32(vmulq_f32(c_cur, vsubq_f32(v_one, w)), c_sum, w));
            vst1q_f32(comb_w_buf + x, w);
        } else {
            vst1q_f32(luma_pre + x, c_cur);
            vst1q_f32(comb_w_buf + x, v_zero);
        }

        float32x4_t u_osc = vfmaq_f32(vmulq_f32(sn, v_cus), cs, v_cuc);
        float32x4_t v_osc = vfmaq_f32(vmulq_f32(sn, v_cvs), cs, v_cvc);
        vst1q_f32(u_mix + 4 + x, vmulq_f32(ch_src, u_osc));
        vst1q_f32(v_mix + 4 + x, vmulq_f32(ch_src, v_osc));
    }
#endif
    for (; x < SA_ACTIVE_WIDTH; x++) {
        float c_cur  = comp_line[x];
        float ch_src = c_cur;
        float w      = 0.0f;
        if (ntsc_comb) {
            float c_prv = prev_comp_line[x];
            float c_sum = 0.5f * (c_cur + c_prv);
            float c_dif = 0.5f * (c_cur - c_prv);
            w = 1.0f - fabsf(c_cur - c_sum) * (1.0f / 0.18f);
            if (w < 0.0f) w = 0.0f;
            if (w > 1.0f) w = 1.0f;
            ch_src      = (1.0f - w) * c_cur + w * c_dif;
            luma_pre[x] = (1.0f - w) * c_cur + w * c_sum;
        } else {
            luma_pre[x] = c_cur;
        }
        comb_w_buf[x] = w;
        float sn = sin_carrier[x], cs = cos_carrier[x];
        u_mix[4 + x] = ch_src * (cu_s * sn + cu_c * cs);
        v_mix[4 + x] = ch_src * (cv_s * sn + cv_c * cs);
    }

    for (int k = 0; k < 4; k++) {
        u_mix[k] = u_mix[4];
        v_mix[k] = v_mix[4];
        u_mix[4 + SA_ACTIVE_WIDTH + k] = u_mix[4 + SA_ACTIVE_WIDTH - 1];
        v_mix[4 + SA_ACTIVE_WIDTH + k] = v_mix[4 + SA_ACTIVE_WIDTH - 1];
    }

    // 9-tap symmetric chroma LPF (cutoff ~1.2 MHz, -42 dB at f_sc and 2*f_sc!)
    // Normalized taps: [0.028, 0.067, 0.124, 0.179, 0.204, 0.179, 0.124, 0.067, 0.028]
    const float k0 = 0.204f, k1 = 0.179f, k2 = 0.124f, k3 = 0.067f, k4 = 0.028f;
    const float y_gain  = 219.0f / (1.0f - pedestal);
    const float cb_gain = 224.0f / (1.772f * 0.492111f); // 256.875
    const float cr_gain = 224.0f / (1.402f * 0.877283f); // 182.121
    const float inv_gain = (chroma_gain > 0.05f) ? (1.0f / chroma_gain) : 1.0f;
    const bool  pal_dl   = (is_pal && use_comb && has_prev_uv);

    x = 0;
#if SA_USE_NEON
    const float32x4_t vk0     = vdupq_n_f32(k0);
    const float32x4_t vk1     = vdupq_n_f32(k1);
    const float32x4_t vk2     = vdupq_n_f32(k2);
    const float32x4_t vk3     = vdupq_n_f32(k3);
    const float32x4_t vk4     = vdupq_n_f32(k4);
    const float32x4_t v_ped   = vdupq_n_f32(pedestal);
    const float32x4_t v_yg    = vdupq_n_f32(y_gain);
    const float32x4_t v_y16   = vdupq_n_f32(16.5f);
    const float32x4_t v_ymin  = vdupq_n_f32(16.0f);
    const float32x4_t v_ymax  = vdupq_n_f32(235.0f);
    const float32x4_t v_invg  = vdupq_n_f32(0.5f * inv_gain);

    for (; x + 4 <= SA_ACTIVE_WIDTH; x += 4) {
        float32x4_t uf = vmulq_f32(vld1q_f32(u_mix + 4 + x), vk0);
        uf = vfmaq_f32(uf, vaddq_f32(vld1q_f32(u_mix + 3 + x), vld1q_f32(u_mix + 5 + x)), vk1);
        uf = vfmaq_f32(uf, vaddq_f32(vld1q_f32(u_mix + 2 + x), vld1q_f32(u_mix + 6 + x)), vk2);
        uf = vfmaq_f32(uf, vaddq_f32(vld1q_f32(u_mix + 1 + x), vld1q_f32(u_mix + 7 + x)), vk3);
        uf = vfmaq_f32(uf, vaddq_f32(vld1q_f32(u_mix + 0 + x), vld1q_f32(u_mix + 8 + x)), vk4);

        float32x4_t vf = vmulq_f32(vld1q_f32(v_mix + 4 + x), vk0);
        vf = vfmaq_f32(vf, vaddq_f32(vld1q_f32(v_mix + 3 + x), vld1q_f32(v_mix + 5 + x)), vk1);
        vf = vfmaq_f32(vf, vaddq_f32(vld1q_f32(v_mix + 2 + x), vld1q_f32(v_mix + 6 + x)), vk2);
        vf = vfmaq_f32(vf, vaddq_f32(vld1q_f32(v_mix + 1 + x), vld1q_f32(v_mix + 7 + x)), vk3);
        vf = vfmaq_f32(vf, vaddq_f32(vld1q_f32(v_mix + 0 + x), vld1q_f32(v_mix + 8 + x)), vk4);

        float32x4_t u_out = uf;
        float32x4_t v_out = vf;
        if (pal_dl) {
            // PAL delay-line decoder: average current & previous line U/V to cancel Hanover phase errors
            u_out = vmulq_f32(vaddq_f32(uf, vld1q_f32(u_line_io + x)), v_half);
            v_out = vmulq_f32(vaddq_f32(vf, vld1q_f32(v_line_io + x)), v_half);
        }
        vst1q_f32(u_line_io + x, uf);
        vst1q_f32(v_line_io + x, vf);

        // Subtract remodulated clean chroma on un-combed pixels to eliminate residual dot crawl
        float32x4_t sn    = vld1q_f32(sin_carrier + x);
        float32x4_t cs    = vld1q_f32(cos_carrier + x);
        float32x4_t u_osc = vfmaq_f32(vmulq_f32(sn, v_cus), cs, v_cuc);
        float32x4_t v_osc = vfmaq_f32(vmulq_f32(sn, v_cvs), cs, v_cvc);
        float32x4_t c_rem = vmulq_f32(vfmaq_f32(vmulq_f32(u_out, u_osc), v_out, v_osc), v_invg);
        float32x4_t uncomb = vsubq_f32(v_one, vld1q_f32(comb_w_buf + x));
        float32x4_t y_lin  = vfmsq_f32(vld1q_f32(luma_pre + x), c_rem, uncomb);

        float32x4_t yb = vfmaq_f32(v_y16, vsubq_f32(y_lin, v_ped), v_yg);
        yb = vminq_f32(vmaxq_f32(yb, v_ymin), v_ymax);
        uint32x4_t yi = vcvtq_u32_f32(yb);
        y_out[x + 0] = (uint8_t)vgetq_lane_u32(yi, 0);
        y_out[x + 1] = (uint8_t)vgetq_lane_u32(yi, 1);
        y_out[x + 2] = (uint8_t)vgetq_lane_u32(yi, 2);
        y_out[x + 3] = (uint8_t)vgetq_lane_u32(yi, 3);

        if (write_uv_row && uv_out) {
            float u0 = 0.5f * (vgetq_lane_f32(u_out, 0) + vgetq_lane_f32(u_out, 1));
            float v0 = 0.5f * (vgetq_lane_f32(v_out, 0) + vgetq_lane_f32(v_out, 1));
            float u1 = 0.5f * (vgetq_lane_f32(u_out, 2) + vgetq_lane_f32(u_out, 3));
            float v1 = 0.5f * (vgetq_lane_f32(v_out, 2) + vgetq_lane_f32(v_out, 3));

            int cb0 = (int)(128.5f + u0 * cb_gain);
            int cr0 = (int)(128.5f + v0 * cr_gain);
            int cb1 = (int)(128.5f + u1 * cb_gain);
            int cr1 = (int)(128.5f + v1 * cr_gain);
            uv_out[x + 0] = (uint8_t)(cb0 < 16 ? 16 : (cb0 > 240 ? 240 : cb0));
            uv_out[x + 1] = (uint8_t)(cr0 < 16 ? 16 : (cr0 > 240 ? 240 : cr0));
            uv_out[x + 2] = (uint8_t)(cb1 < 16 ? 16 : (cb1 > 240 ? 240 : cb1));
            uv_out[x + 3] = (uint8_t)(cr1 < 16 ? 16 : (cr1 > 240 ? 240 : cr1));
        }
    }
#endif
    for (; x < SA_ACTIVE_WIDTH; x++) {
        float uf = k0 * u_mix[4 + x]
                 + k1 * (u_mix[3 + x] + u_mix[5 + x])
                 + k2 * (u_mix[2 + x] + u_mix[6 + x])
                 + k3 * (u_mix[1 + x] + u_mix[7 + x])
                 + k4 * (u_mix[0 + x] + u_mix[8 + x]);
        float vf = k0 * v_mix[4 + x]
                 + k1 * (v_mix[3 + x] + v_mix[5 + x])
                 + k2 * (v_mix[2 + x] + v_mix[6 + x])
                 + k3 * (v_mix[1 + x] + v_mix[7 + x])
                 + k4 * (v_mix[0 + x] + v_mix[8 + x]);

        float u_out = pal_dl ? (0.5f * (uf + u_line_io[x])) : uf;
        float v_out = pal_dl ? (0.5f * (vf + v_line_io[x])) : vf;
        u_line_io[x] = uf;
        v_line_io[x] = vf;

        float sn = sin_carrier[x], cs = cos_carrier[x];
        float u_osc = cu_s * sn + cu_c * cs;
        float v_osc = cv_s * sn + cv_c * cs;
        float c_rem = 0.5f * inv_gain * (u_out * u_osc + v_out * v_osc);
        float y_lin = luma_pre[x] - (1.0f - comb_w_buf[x]) * c_rem;

        float yb = 16.5f + (y_lin - pedestal) * y_gain;
        if (yb < 16.0f)  yb = 16.0f;
        if (yb > 235.0f) yb = 235.0f;
        y_out[x] = (uint8_t)yb;

        if (write_uv_row && uv_out && ((x & 1) == 1)) {
            int cb = (int)(128.5f + u_out * cb_gain);
            int cr = (int)(128.5f + v_out * cr_gain);
            uv_out[x - 1] = (uint8_t)(cb < 16 ? 16 : (cb > 240 ? 240 : cb));
            uv_out[x + 0] = (uint8_t)(cr < 16 ? 16 : (cr > 240 ? 240 : cr));
        }
    }
}
