// SPDX-License-Identifier: MIT
// Standards-accurate NTSC-M & PAL-B/G/I Composite + Wideband FM FPV I/Q Generator

#include "sa_internal.h"
#include <stdlib.h>
#include <string.h>

// Minimal crisp 5x7 bitmap font for FPV OSD characters (' ', '0'-'9', 'A'-'Z', ':', '.', '%', '-')
static uint8_t osd_glyph_col(char c, int col) {
    if (col < 0 || col >= 5) return 0;
    // Each entry packs 5 columns of 7-bit vertical masks (LSB = top row)
    static const struct { char ch; uint8_t cols[5]; } font[] = {
        {' ', {0x00,0x00,0x00,0x00,0x00}},
        {':', {0x00,0x00,0x14,0x00,0x00}},
        {'.', {0x00,0x00,0x40,0x00,0x00}},
        {'-', {0x08,0x08,0x08,0x08,0x08}},
        {'/', {0x40,0x20,0x10,0x08,0x04}},
        {'%', {0x43,0x23,0x10,0x08,0x64}},
        {'+', {0x08,0x08,0x3E,0x08,0x08}},
        {'0', {0x3E,0x51,0x49,0x45,0x3E}},
        {'1', {0x00,0x42,0x7F,0x40,0x00}},
        {'2', {0x42,0x61,0x51,0x49,0x46}},
        {'3', {0x21,0x41,0x45,0x4B,0x31}},
        {'4', {0x18,0x14,0x12,0x7F,0x10}},
        {'5', {0x27,0x45,0x45,0x45,0x39}},
        {'6', {0x3C,0x4A,0x49,0x49,0x30}},
        {'7', {0x01,0x71,0x09,0x05,0x03}},
        {'8', {0x36,0x49,0x49,0x49,0x36}},
        {'9', {0x06,0x49,0x49,0x29,0x1E}},
        {'A', {0x7E,0x11,0x11,0x11,0x7E}},
        {'B', {0x7F,0x49,0x49,0x49,0x36}},
        {'C', {0x3E,0x41,0x41,0x41,0x22}},
        {'D', {0x7F,0x41,0x41,0x22,0x1C}},
        {'E', {0x7F,0x49,0x49,0x49,0x41}},
        {'F', {0x7F,0x09,0x09,0x09,0x01}},
        {'G', {0x3E,0x41,0x49,0x49,0x7A}},
        {'H', {0x7F,0x08,0x08,0x08,0x7F}},
        {'I', {0x00,0x41,0x7F,0x41,0x00}},
        {'J', {0x20,0x40,0x41,0x3F,0x01}},
        {'K', {0x7F,0x08,0x14,0x22,0x41}},
        {'L', {0x7F,0x40,0x40,0x40,0x40}},
        {'M', {0x7F,0x02,0x0C,0x02,0x7F}},
        {'N', {0x7F,0x04,0x08,0x10,0x7F}},
        {'O', {0x3E,0x41,0x41,0x41,0x3E}},
        {'P', {0x7F,0x09,0x09,0x09,0x06}},
        {'Q', {0x3E,0x41,0x51,0x21,0x5E}},
        {'R', {0x7F,0x09,0x19,0x29,0x46}},
        {'S', {0x46,0x49,0x49,0x49,0x31}},
        {'T', {0x01,0x01,0x7F,0x01,0x01}},
        {'U', {0x3F,0x40,0x40,0x40,0x3F}},
        {'V', {0x1F,0x20,0x40,0x20,0x1F}},
        {'W', {0x3F,0x40,0x38,0x40,0x3F}},
        {'X', {0x63,0x14,0x08,0x14,0x63}},
        {'Y', {0x07,0x08,0x70,0x08,0x07}},
        {'Z', {0x61,0x51,0x49,0x45,0x43}},
    };
    if (c >= 'a' && c <= 'z') c = (char)(c - 'a' + 'A');
    for (size_t i = 0; i < sizeof(font) / sizeof(font[0]); i++) {
        if (font[i].ch == c) return font[i].cols[col];
    }
    return 0x00;
}

static void draw_osd_text_nv12(
    uint8_t *y_plane, int stride_y, int w, int h,
    int px, int py, int scale, const char *text
) {
    for (int idx = 0; text[idx] != '\0'; idx++) {
        int gx0 = px + idx * 6 * scale;
        for (int gc = -1; gc <= 5; gc++) {
            uint8_t mask = (gc >= 0 && gc < 5) ? osd_glyph_col(text[idx], gc) : 0;
            uint8_t mask_l = (gc > 0 && gc <= 5) ? osd_glyph_col(text[idx], gc - 1) : 0;
            uint8_t mask_r = (gc >= -1 && gc < 4) ? osd_glyph_col(text[idx], gc + 1) : 0;
            for (int gr = -1; gr <= 7; gr++) {
                bool fg = (gr >= 0 && gr < 7) && ((mask >> gr) & 1);
                bool outline = false;
                if (!fg) {
                    for (int dr = -1; dr <= 1; dr++) {
                        int rr = gr + dr;
                        if (rr < 0 || rr >= 7) continue;
                        if (((mask >> rr) & 1) || ((mask_l >> rr) & 1) || ((mask_r >> rr) & 1)) {
                            outline = true;
                        }
                    }
                }
                if (!fg && !outline) continue;
                uint8_t yv = fg ? 235 : 16; // Crisp MAX7456 white w/ black border
                for (int sy = 0; sy < scale; sy++) {
                    int yy = py + gr * scale + sy;
                    if (yy < 0 || yy >= h) continue;
                    for (int sx = 0; sx < scale; sx++) {
                        int xx = gx0 + gc * scale + sx;
                        if (xx < 0 || xx >= w) continue;
                        y_plane[yy * stride_y + xx] = yv;
                    }
                }
            }
        }
    }
}

struct sa_tx {
    sa_tx_config_t          cfg;
    const sa_timing_spec_t *spec;
    uint64_t                field_counter;
    uint64_t                line_counter;
    double                  sc_phase;      // Continuous color subcarrier phase [0, 2*pi)
    double                  fm_phase;      // Continuous RF FM phase [0, 2*pi)
    double                  sample_rem;    // Fractional sample accumulator across fields
    float                   preemph_prev;  // Previous baseband sample for pre-emphasis
    uint64_t                rng_state;     // SplitMix64 / XorShift64* PRNG for AWGN

    // Multipath circular delay buffer (complex float)
    float                  *mp_re;
    float                  *mp_im;
    size_t                  mp_len;
    size_t                  mp_pos;

    // Scratch NV12 buffer for procedural pattern rendering
    uint8_t                *pat_y;
    uint8_t                *pat_uv;
    float                  *line_y;
    float                  *line_u;
    float                  *line_v;
    float                  *line_u_filt;
    float                  *line_v_filt;
};

static inline double rng_uniform(uint64_t *s) {
    uint64_t x = (*s += 0x9E3779B97F4A7C15ULL);
    x = (x ^ (x >> 30)) * 0xBF58476D1CE4E5B9ULL;
    x = (x ^ (x >> 27)) * 0x94D049BB133111EBULL;
    x = x ^ (x >> 31);
    return (double)(x >> 11) * (1.0 / 9007199254740992.0);
}

static inline void rng_gauss2(uint64_t *s, float *n0, float *n1) {
    double u1 = rng_uniform(s);
    double u2 = rng_uniform(s);
    if (u1 < 1e-12) u1 = 1e-12;
    double r  = sqrt(-2.0 * log(u1));
    double th = 2.0 * M_PI * u2;
    *n0 = (float)(r * cos(th));
    *n1 = (float)(r * sin(th));
}

void sa_tx_config_default(sa_tx_config_t *cfg) {
    if (!cfg) return;
    memset(cfg, 0, sizeof(*cfg));
    cfg->sample_rate        = 16000000.0;
    cfg->standard           = SA_STD_NTSC;
    cfg->iq_format          = SA_IQ_CS8;
    cfg->fm_deviation_hz    = 4000000.0;
    cfg->cfo_hz             = 0.0;
    cfg->snr_db             = 120.0; // Clean RF by default
    cfg->multipath_gain     = 0.0;
    cfg->multipath_delay_us = 0.35;
    cfg->preemphasis_us     = 0.0;
    cfg->invert_polarity    = false;
    cfg->enable_color       = true;
    cfg->ntsc_pedestal      = false;
    cfg->pattern            = SA_PATTERN_FPV_OSD;
}

sa_tx_t *sa_tx_create(const sa_tx_config_t *cfg) {
    if (!cfg || cfg->sample_rate < 4000000.0) return NULL;
    sa_tx_t *tx = (sa_tx_t *)calloc(1, sizeof(*tx));
    if (!tx) return NULL;

    tx->cfg = *cfg;
    if (tx->cfg.standard != SA_STD_PAL) tx->cfg.standard = SA_STD_NTSC;
    tx->spec      = sa_get_timing_spec(tx->cfg.standard);
    tx->rng_state = 0xD71A4A106F973301ULL;

    int delay_samps = (int)llround(tx->cfg.multipath_delay_us * 1e-6 * tx->cfg.sample_rate);
    if (delay_samps < 1) delay_samps = 1;
    if (delay_samps > 16384) delay_samps = 16384;
    tx->mp_len = (size_t)delay_samps;
    tx->mp_re  = (float *)calloc(tx->mp_len, sizeof(float));
    tx->mp_im  = (float *)calloc(tx->mp_len, sizeof(float));

    int h = tx->spec->active_height;
    tx->pat_y       = (uint8_t *)calloc((size_t)SA_ACTIVE_WIDTH * (size_t)h, 1);
    tx->pat_uv      = (uint8_t *)calloc((size_t)SA_ACTIVE_WIDTH * (size_t)(h / 2), 1);
    tx->line_y      = (float *)calloc(SA_ACTIVE_WIDTH, sizeof(float));
    tx->line_u      = (float *)calloc(SA_ACTIVE_WIDTH, sizeof(float));
    tx->line_v      = (float *)calloc(SA_ACTIVE_WIDTH, sizeof(float));
    tx->line_u_filt = (float *)calloc(SA_ACTIVE_WIDTH, sizeof(float));
    tx->line_v_filt = (float *)calloc(SA_ACTIVE_WIDTH, sizeof(float));

    if (!tx->mp_re || !tx->mp_im || !tx->pat_y || !tx->pat_uv ||
        !tx->line_y || !tx->line_u || !tx->line_v || !tx->line_u_filt || !tx->line_v_filt) {
        sa_tx_destroy(tx);
        return NULL;
    }
    return tx;
}

void sa_tx_destroy(sa_tx_t *tx) {
    if (!tx) return;
    free(tx->mp_re);
    free(tx->mp_im);
    free(tx->pat_y);
    free(tx->pat_uv);
    free(tx->line_y);
    free(tx->line_u);
    free(tx->line_v);
    free(tx->line_u_filt);
    free(tx->line_v_filt);
    free(tx);
}

size_t sa_tx_max_field_samples(const sa_tx_t *tx) {
    if (!tx) return 0;
    double field_sec = (0.5 * tx->spec->total_lines) * (tx->spec->line_us * 1e-6);
    return (size_t)ceil(field_sec * tx->cfg.sample_rate) + 64;
}

static void rgb_to_bt601(uint8_t r, uint8_t g, uint8_t b, uint8_t *yo, uint8_t *cbo, uint8_t *cro) {
    int y  = ((66 * r + 129 * g + 25 * b + 128) >> 8) + 16;
    int cb = ((-38 * r - 74 * g + 112 * b + 128) >> 8) + 128;
    int cr = ((112 * r - 94 * g - 18 * b + 128) >> 8) + 128;
    *yo  = (uint8_t)(y < 16 ? 16 : (y > 235 ? 235 : y));
    *cbo = (uint8_t)(cb < 16 ? 16 : (cb > 240 ? 240 : cb));
    *cro = (uint8_t)(cr < 16 ? 16 : (cr > 240 ? 240 : cr));
}

static void render_procedural_nv12(sa_tx_t *tx) {
    const int w = SA_ACTIVE_WIDTH;
    const int h = tx->spec->active_height;

    // 75% EBU/SMPTE primary bars: White, Yellow, Cyan, Green, Magenta, Red, Blue, Black
    static const uint8_t bars[8][3] = {
        {191, 191, 191},
        {191, 191,   0},
        {  0, 191, 191},
        {  0, 191,   0},
        {191,   0, 191},
        {191,   0,   0},
        {  0,   0, 191},
        {  0,   0,   0},
    };
    uint8_t bar_yuv[8][3];
    for (int i = 0; i < 8; i++) {
        rgb_to_bt601(bars[i][0], bars[i][1], bars[i][2],
                     &bar_yuv[i][0], &bar_yuv[i][1], &bar_yuv[i][2]);
    }

    if (tx->cfg.pattern == SA_PATTERN_SMPTE) {
        for (int y = 0; y < h; y++) {
            for (int x = 0; x < w; x++) {
                int bi = (x * 7) / w;
                if (y > (h * 3) / 4) bi = 7 - ((x * 8) / w);
                tx->pat_y[y * w + x] = bar_yuv[bi][0];
                if ((y & 1) == 0 && (x & 1) == 0) {
                    tx->pat_uv[(y / 2) * w + x + 0] = bar_yuv[bi][1];
                    tx->pat_uv[(y / 2) * w + x + 1] = bar_yuv[bi][2];
                }
            }
        }
        return;
    }

    if (tx->cfg.pattern == SA_PATTERN_ZONEPLATE) {
        double phase_t = (double)tx->field_counter * 0.12;
        memset(tx->pat_uv, 128, (size_t)w * (size_t)(h / 2));
        for (int y = 0; y < h; y++) {
            double dy = (double)(y - h / 2);
            for (int x = 0; x < w; x++) {
                double dx = (double)(x - w / 2);
                double r2 = (dx * dx + dy * dy) * 0.012;
                double v  = 0.5 + 0.45 * cos(r2 - phase_t);
                tx->pat_y[y * w + x] = (uint8_t)(16.0 + 219.0 * v);
            }
        }
        return;
    }

    // SA_PATTERN_FPV_OSD:
    // Top 22%: 75% SMPTE color bars for chroma phase/saturation verification
    // Middle 60%: Synthetic FPV sky/ground horizon with dynamic roll & pitch + center reticle
    // Bottom 18%: Luma frequency multiburst (0.5, 1.0, 2.0, 3.0, 4.0 MHz) + OSD telemetry
    double t_sec = (double)tx->field_counter / (tx->cfg.standard == SA_STD_PAL ? 50.0 : 59.94);
    double roll  = 0.28 * sin(2.0 * M_PI * 0.35 * t_sec);
    double pitch = 28.0 * sin(2.0 * M_PI * 0.22 * t_sec);
    double cr = cos(roll), sr = sin(roll);

    uint8_t sky_y, sky_cb, sky_cr, gnd_y, gnd_cb, gnd_cr;
    rgb_to_bt601(55, 130, 215, &sky_y, &sky_cb, &sky_cr);
    rgb_to_bt601(75, 125,  55, &gnd_y, &gnd_cb, &gnd_cr);

    int y_top = (h * 22) / 100;
    int y_bot = (h * 82) / 100;

    for (int y = 0; y < h; y++) {
        for (int x = 0; x < w; x++) {
            uint8_t yv = 16, cb = 128, crv = 128;
            if (y < y_top) {
                int bi = (x * 7) / w;
                yv  = bar_yuv[bi][0];
                cb  = bar_yuv[bi][1];
                crv = bar_yuv[bi][2];
            } else if (y < y_bot) {
                double dx = (double)(x - w / 2);
                double dy = (double)(y - (y_top + y_bot) / 2);
                double hz = -dx * sr + dy * cr + pitch;
                if (fabs(hz) < 1.6) {
                    yv = 235; cb = 128; crv = 128; // Horizon line
                } else if (hz < 0.0) {
                    yv = sky_y; cb = sky_cb; crv = sky_cr;
                } else {
                    // Subtle perspective grid on ground
                    int gx = ((int)floor((dx * cr + dy * sr) / 24.0 + t_sec * 4.0)) & 1;
                    int gy = ((int)floor(hz / 18.0 + t_sec * 6.0)) & 1;
                    yv  = (uint8_t)(gnd_y + ((gx ^ gy) ? 14 : -10));
                    cb  = gnd_cb;
                    crv = gnd_cr;
                }
            } else {
                // Multiburst resolution test (0.5, 1.5, 2.5, 3.5, 4.2 MHz on 13.5 MHz pixel grid)
                static const double freqs_mhz[5] = {0.5, 1.5, 2.5, 3.2, 4.2};
                int seg = (x * 5) / w;
                double f_px = freqs_mhz[seg] / 13.5;
                double s = 0.5 + 0.42 * sin(2.0 * M_PI * f_px * (double)x);
                yv  = (uint8_t)(16.0 + 219.0 * s);
                cb  = 128;
                crv = 128;
            }
            tx->pat_y[y * w + x] = yv;
            if ((y & 1) == 0 && (x & 1) == 0) {
                tx->pat_uv[(y / 2) * w + x + 0] = cb;
                tx->pat_uv[(y / 2) * w + x + 1] = crv;
            }
        }
    }

    // Draw Betaflight-style FPV OSD overlay
    char buf[64];
    snprintf(buf, sizeof(buf), "DJI G3 SDR %s", tx->cfg.standard == SA_STD_PAL ? "PAL" : "NTSC");
    draw_osd_text_nv12(tx->pat_y, w, w, h, 28, y_top + 14, 2, buf);

    snprintf(buf, sizeof(buf), "R1 5658MHZ");
    draw_osd_text_nv12(tx->pat_y, w, w, h, w - 160, y_top + 14, 2, buf);

    double vbat = 16.8 - fmod(t_sec * 0.05, 1.8);
    int mins = ((int)t_sec) / 60;
    int secs = ((int)t_sec) % 60;
    snprintf(buf, sizeof(buf), "BAT %.1FV   FLY %02d:%02d", vbat, mins, secs);
    draw_osd_text_nv12(tx->pat_y, w, w, h, 28, y_bot - 28, 2, buf);

    draw_osd_text_nv12(tx->pat_y, w, w, h, w / 2 - 18, (y_top + y_bot) / 2 - 7, 2, "-+-");
}

// Convert one BT.601 NV12 row into normalized [0..1] Y and ~1.3 MHz bandlimited (U, V)
static void prepare_active_line_yuv(
    sa_tx_t       *tx,
    const uint8_t *y_row,
    const uint8_t *uv_row
) {
    float ped = (tx->cfg.standard == SA_STD_NTSC && tx->cfg.ntsc_pedestal) ? 0.075f : 0.0f;
    float y_scale = (1.0f - ped) / 219.0f;

    for (int x = 0; x < SA_ACTIVE_WIDTH; x++) {
        float y_lin = ((float)y_row[x] - 16.0f);
        if (y_lin < 0.0f) y_lin = 0.0f;
        if (y_lin > 219.0f) y_lin = 219.0f;
        tx->line_y[x] = ped + y_lin * y_scale;

        int ux = x & ~1;
        float cb = ((float)uv_row[ux + 0] - 128.0f) * (1.772f / 224.0f); // B' - Y'
        float cr = ((float)uv_row[ux + 1] - 128.0f) * (1.402f / 224.0f); // R' - Y'
        tx->line_u[x] = 0.492111f * cb;
        tx->line_v[x] = 0.877283f * cr;
    }

    // 9-tap Gaussian-like horizontal chroma LPF (~1.3 MHz on 13.5 MHz pixel clock)
    static const float k_ch[5] = {0.227027f, 0.194595f, 0.121622f, 0.054054f, 0.016216f};
    for (int x = 0; x < SA_ACTIVE_WIDTH; x++) {
        float su = k_ch[0] * tx->line_u[x];
        float sv = k_ch[0] * tx->line_v[x];
        for (int k = 1; k <= 4; k++) {
            int xl = (x - k < 0) ? 0 : (x - k);
            int xr = (x + k >= SA_ACTIVE_WIDTH) ? (SA_ACTIVE_WIDTH - 1) : (x + k);
            su += k_ch[k] * (tx->line_u[xl] + tx->line_u[xr]);
            sv += k_ch[k] * (tx->line_v[xl] + tx->line_v[xr]);
        }
        tx->line_u_filt[x] = su;
        tx->line_v_filt[x] = sv;
    }
}

static inline void store_iq_sample(
    sa_iq_format_t fmt,
    void          *buf,
    size_t         idx,
    float          re,
    float          im
) {
    if (re >  0.999f) re =  0.999f;
    if (re < -0.999f) re = -0.999f;
    if (im >  0.999f) im =  0.999f;
    if (im < -0.999f) im = -0.999f;

    switch (fmt) {
        case SA_IQ_CS8: {
            int8_t *p = (int8_t *)buf + 2 * idx;
            p[0] = (int8_t)lrintf(re * 120.0f);
            p[1] = (int8_t)lrintf(im * 120.0f);
            break;
        }
        case SA_IQ_CU8: {
            uint8_t *p = (uint8_t *)buf + 2 * idx;
            p[0] = (uint8_t)lrintf(128.0f + re * 120.0f);
            p[1] = (uint8_t)lrintf(128.0f + im * 120.0f);
            break;
        }
        case SA_IQ_CS16: {
            int16_t *p = (int16_t *)buf + 2 * idx;
            p[0] = (int16_t)lrintf(re * 28000.0f);
            p[1] = (int16_t)lrintf(im * 28000.0f);
            break;
        }
        case SA_IQ_CF32: {
            float *p = (float *)buf + 2 * idx;
            p[0] = re;
            p[1] = im;
            break;
        }
    }
}

size_t sa_tx_generate_field(
    sa_tx_t       *tx,
    void          *out_iq_buf,
    size_t         max_complex_samples,
    const uint8_t *y_plane,
    int            stride_y,
    const uint8_t *uv_plane,
    int            stride_uv
) {
    if (!tx || !out_iq_buf) return 0;

    const sa_timing_spec_t *sp = tx->spec;
    const bool is_pal = (sp->std == SA_STD_PAL);
    const bool is_odd_field = ((tx->field_counter & 1) == 0); // Field 0 = top/odd, Field 1 = bottom/even

    if (!y_plane || !uv_plane) {
        if (is_odd_field || tx->field_counter == 0) {
            render_procedural_nv12(tx);
        }
        y_plane   = tx->pat_y;
        stride_y  = SA_ACTIVE_WIDTH;
        uv_plane  = tx->pat_uv;
        stride_uv = SA_ACTIVE_WIDTH;
    }

    const int total_half_lines = sp->total_lines; // 525 half-lines (NTSC) or 625 half-lines (PAL)
    const int eq_halves        = is_pal ? 5 : 6;
    const int vsync_start_h    = eq_halves;
    const int vsync_end_h      = 2 * eq_halves;
    const int posteq_end_h     = 3 * eq_halves; // 18 (NTSC) or 15 (PAL)

    // First full H-sync half-line index after post-equalizing:
    // NTSC (posteq_end_h=18): Field 0 -> even h (18..522, + half-line 524), Field 1 -> odd h (19..523)
    // PAL  (posteq_end_h=15): Field 0 -> even h (16..622, + half-line 624), Field 1 -> odd h (15..623)
    const int first_full_h = is_pal
        ? (is_odd_field ? 16 : 15)
        : (is_odd_field ? 18 : 19);

    const int active_start_h = first_full_h + 2 * (is_pal ? 16 : 13);

    const double fs          = tx->cfg.sample_rate;
    const double dt_us       = 1000000.0 / fs;
    const double half_us     = 0.5 * sp->line_us;
    const double d_sc_phase  = 2.0 * M_PI * sp->f_sc / fs;
    const double pol_sign    = tx->cfg.invert_polarity ? -1.0 : 1.0;
    const double fm_mid      = 0.30; // Center composite level around ~30 IRE so +/- swing is symmetric
    const double fm_rad_per_v = pol_sign * 2.0 * M_PI * tx->cfg.fm_deviation_hz / fs;
    const double cfo_dphase  = 2.0 * M_PI * tx->cfg.cfo_hz / fs;

    const bool   use_noise   = (tx->cfg.snr_db < 99.0);
    // Carrier amplitude = 0.80 -> signal power = 0.64 -> noise_std per I/Q = sqrt(0.64 / (2 * 10^(snr/10)))
    const float  carrier_amp = 0.78f;
    const float  noise_std   = use_noise
        ? (float)sqrt((double)(carrier_amp * carrier_amp) / (2.0 * pow(10.0, tx->cfg.snr_db / 10.0)))
        : 0.0f;
    const float  mp_gain     = (float)tx->cfg.multipath_gain;
    const bool   use_preemph = (tx->cfg.preemphasis_us > 0.05);
    const float  pre_k       = use_preemph ? (float)(tx->cfg.preemphasis_us / dt_us) * 0.25f : 0.0f;

    size_t out_idx = 0;
    int current_loaded_line_h = -100;
    float current_v_sign = 1.0f;

    // Exact field sample count preserving sub-sample fractional remainder across fields
    double exact_field_samples = (double)total_half_lines * half_us * 1e-6 * fs + tx->sample_rem;
    size_t field_samples = (size_t)floor(exact_field_samples);
    tx->sample_rem = exact_field_samples - (double)field_samples;
    if (field_samples > max_complex_samples) field_samples = max_complex_samples;

    for (size_t s = 0; s < field_samples; s++) {
        double t_field_us = (double)s * dt_us;
        int    h          = (int)(t_field_us / half_us);
        if (h >= total_half_lines) h = total_half_lines - 1;
        double t_half_us  = t_field_us - (double)h * half_us;

        float comp = 0.0f;

        if (h < vsync_start_h || (h >= vsync_end_h && h < posteq_end_h)) {
            // Pre- or post-equalizing half-line
            comp = (t_half_us < sp->eq_pulse_us) ? sp->sync_level : 0.0f;
        } else if (h >= vsync_start_h && h < vsync_end_h) {
            // Vertical sync broad serration pulse
            comp = (t_half_us < sp->vsync_broad_us) ? sp->sync_level : 0.0f;
        } else if (h < first_full_h) {
            // Trailing half-line of blanking right after post-equalizing (PAL Field 0 h=15)
            comp = 0.0f;
        } else {
            int rel_h   = h - first_full_h;
            int line_h0 = first_full_h + (rel_h & ~1);
            double t_line_us = t_field_us - (double)line_h0 * half_us;

            if (line_h0 != current_loaded_line_h) {
                current_loaded_line_h = line_h0;
                tx->line_counter++;
                current_v_sign = is_pal ? ((tx->line_counter & 1) ? -1.0f : 1.0f) : 1.0f;

                int active_field_row = (line_h0 - active_start_h) / 2;
                if (active_field_row >= 0 && active_field_row < sp->field_active_rows) {
                    int frame_row = active_field_row * 2 + (is_odd_field ? 0 : 1);
                    if (frame_row >= sp->active_height) frame_row = sp->active_height - 1;
                    prepare_active_line_yuv(
                        tx,
                        y_plane  + (size_t)frame_row * (size_t)stride_y,
                        uv_plane + (size_t)(frame_row / 2) * (size_t)stride_uv
                    );
                }
            }

            bool is_trailing_half = (line_h0 + 1 >= total_half_lines);
            int  active_field_row = (line_h0 - active_start_h) / 2;
            bool is_active_line   = !is_trailing_half &&
                                    (active_field_row >= 0 && active_field_row < sp->field_active_rows);

            if (t_line_us < sp->hsync_us) {
                comp = sp->sync_level;
            } else if (tx->cfg.enable_color &&
                       t_line_us >= sp->burst_start_us && t_line_us < sp->burst_end_us) {
                // Smooth 0.20 us raised-cosine burst envelope
                double env = 1.0;
                double d_in  = t_line_us - sp->burst_start_us;
                double d_out = sp->burst_end_us - t_line_us;
                if (d_in < 0.20)  env = 0.5 * (1.0 - cos(M_PI * d_in / 0.20));
                if (d_out < 0.20) env *= 0.5 * (1.0 - cos(M_PI * d_out / 0.20));

                float sn = (float)sin(tx->sc_phase);
                float cs = (float)cos(tx->sc_phase);
                if (is_pal) {
                    const float inv_s2 = 0.70710678f;
                    comp = (float)env * sp->burst_amp * (-inv_s2 * sn + current_v_sign * inv_s2 * cs);
                } else {
                    comp = (float)env * (-sp->burst_amp * sn);
                }
            } else if (is_active_line &&
                       t_line_us >= sp->active_start_us &&
                       t_line_us < sp->active_start_us + sp->active_dur_us) {
                double fx = ((t_line_us - sp->active_start_us) / sp->active_dur_us) * (double)SA_ACTIVE_WIDTH;
                int ix = (int)fx;
                if (ix < 0) ix = 0;
                if (ix >= SA_ACTIVE_WIDTH - 1) ix = SA_ACTIVE_WIDTH - 2;
                float frac = (float)(fx - (double)ix);

                float yv = tx->line_y[ix] + frac * (tx->line_y[ix + 1] - tx->line_y[ix]);
                comp = yv;
                if (tx->cfg.enable_color) {
                    float uv = tx->line_u_filt[ix] + frac * (tx->line_u_filt[ix + 1] - tx->line_u_filt[ix]);
                    float vv = tx->line_v_filt[ix] + frac * (tx->line_v_filt[ix + 1] - tx->line_v_filt[ix]);
                    float sn = (float)sin(tx->sc_phase);
                    float cs = (float)cos(tx->sc_phase);
                    comp += uv * sn + current_v_sign * vv * cs;
                }
            } else {
                comp = 0.0f;
            }
        }

        // Advance continuous subcarrier oscillator
        tx->sc_phase += d_sc_phase;
        if (tx->sc_phase >= 2.0 * M_PI) tx->sc_phase -= 2.0 * M_PI;

        // Optional video pre-emphasis (clamped to realistic VTX modulator swing)
        float mod_sig = comp;
        if (use_preemph) {
            float hp = comp - tx->preemph_prev;
            tx->preemph_prev = comp;
            mod_sig = comp + pre_k * hp;
            if (mod_sig >  1.45f) mod_sig =  1.45f;
            if (mod_sig < -0.75f) mod_sig = -0.75f;
        }

        // Wideband FM phase integration + simulated VTX crystal CFO
        tx->fm_phase += ((double)mod_sig - fm_mid) * fm_rad_per_v + cfo_dphase;
        if (tx->fm_phase >=  M_PI) tx->fm_phase = fmod(tx->fm_phase + M_PI, 2.0 * M_PI) - M_PI;
        if (tx->fm_phase <  -M_PI) tx->fm_phase = fmod(tx->fm_phase - M_PI, 2.0 * M_PI) + M_PI;

        float re = carrier_amp * (float)cos(tx->fm_phase);
        float im = carrier_amp * (float)sin(tx->fm_phase);

        // Optional two-ray multipath echo
        if (mp_gain > 0.001f) {
            float d_re = tx->mp_re[tx->mp_pos];
            float d_im = tx->mp_im[tx->mp_pos];
            tx->mp_re[tx->mp_pos] = re;
            tx->mp_im[tx->mp_pos] = im;
            tx->mp_pos++;
            if (tx->mp_pos >= tx->mp_len) tx->mp_pos = 0;
            re += mp_gain * d_re;
            im += mp_gain * d_im;
        }

        // Optional complex AWGN
        if (use_noise) {
            float n0, n1;
            rng_gauss2(&tx->rng_state, &n0, &n1);
            re += noise_std * n0;
            im += noise_std * n1;
        }

        store_iq_sample(tx->cfg.iq_format, out_iq_buf, out_idx++, re, im);
    }

    tx->field_counter++;
    return out_idx;
}
