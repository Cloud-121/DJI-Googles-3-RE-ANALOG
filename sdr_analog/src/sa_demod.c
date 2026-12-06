// SPDX-License-Identifier: MIT
// Streaming Analog Video Sync Separator, Flywheel H-PLL, V-Sync Interlace & QAM Decoder

#include "sa_internal.h"
#include <stdlib.h>
#include <string.h>

#define VID_BUF_CAP   32768
#define FE_SLICE      2048
#define BURST_SAMPLES 32

struct sa_demod {
    sa_config_t             cfg;
    sa_standard_t           active_std;
    const sa_timing_spec_t *spec;

    sa_frontend_state_t     fe;

    // Sliding baseband video buffer + global sample coordinate of vid_buf[0]
    float                  *vid_buf;
    size_t                  vid_len;
    int64_t                 vid_base_pos;

    // Dual-quantile bootstrap + gated sync-tip / back-porch DC & AGC trackers
    float                   q_tip;         // ~2% quantile / gated sync tip
    float                   q_blank;       // ~18% quantile / gated back-porch blanking
    bool                    levels_seeded;
    float                   rssi_env2_ema;

    // 2nd-order flywheel horizontal sync PLL
    bool                    hsync_locked;
    int                     hsync_lock_score;
    double                  next_hsync_pos; // Predicted global sample index of next 0H
    double                  line_samps;     // Tracked samples per horizontal line
    double                  prev_hsync_pos;

    // Vertical sync & interlaced field state
    bool                    in_vsync;
    bool                    vsync_locked;
    bool                    is_odd_field;
    int                     lines_since_vsync;
    int                     first_active_vline;
    int                     last_field_lines;
    int                     auto_std_confirm;
    uint64_t                field_counter;
    uint64_t                frame_counter;

    // Colorburst phase & PAL swinging-burst V-switch tracker
    float                   sin_carrier[SA_ACTIVE_WIDTH];
    float                   cos_carrier[SA_ACTIVE_WIDTH];
    float                   burst_sin[BURST_SAMPLES];
    float                   burst_cos[BURST_SAMPLES];
    bool                    has_prev_burst;
    float                   prev_bs;
    float                   prev_bc;
    float                   pal_v_sign;     // +1.0f or -1.0f, toggled each line & verified by burst
    float                   burst_amp_ema;
    float                   rot_cos_ema;
    float                   rot_sin_ema;
    bool                    color_locked;
    int                     color_lock_score;

    // 1H comb & PAL delay-line working buffers (per field)
    float                   comp_cur[SA_ACTIVE_WIDTH];
    float                   comp_prev[SA_ACTIVE_WIDTH];
    float                   u_delay[SA_ACTIVE_WIDTH];
    float                   v_delay[SA_ACTIVE_WIDTH];
    bool                    has_prev_active_line;

    // Output BT.601 NV12 frame buffer (allocated for SA_MAX_HEIGHT so NTSC<->PAL switch is zero-alloc)
    uint8_t                *frame_y;
    uint8_t                *frame_uv;

    sa_stats_t              stats;
};

static void build_carrier_tables(sa_demod_t *d) {
    const sa_timing_spec_t *sp = d->spec;
    d->line_samps = sp->line_us * 1e-6 * d->cfg.sample_rate;

    // Precompute active-line 2*sin(w_sc * tau) and 2*cos(w_sc * tau) referenced to 0H (t_hsync)
    for (int x = 0; x < SA_ACTIVE_WIDTH; x++) {
        double tau_us = sp->active_start_us + ((double)x / (double)SA_ACTIVE_WIDTH) * sp->active_dur_us;
        double ph     = 2.0 * M_PI * sp->f_sc * (tau_us * 1e-6);
        d->sin_carrier[x] = 2.0f * (float)sin(ph);
        d->cos_carrier[x] = 2.0f * (float)cos(ph);
    }

    // Precompute steady-state burst correlation table over inner burst window
    double b0 = sp->burst_start_us + 0.30;
    double b1 = sp->burst_end_us   - 0.30;
    for (int k = 0; k < BURST_SAMPLES; k++) {
        double tau_us = b0 + ((double)k / (double)(BURST_SAMPLES - 1)) * (b1 - b0);
        double ph     = 2.0 * M_PI * sp->f_sc * (tau_us * 1e-6);
        d->burst_sin[k] = 2.0f * (float)sin(ph);
        d->burst_cos[k] = 2.0f * (float)cos(ph);
    }
}

void sa_config_default(sa_config_t *cfg) {
    if (!cfg) return;
    memset(cfg, 0, sizeof(*cfg));
    cfg->sample_rate     = 16000000.0;
    cfg->standard        = SA_STD_AUTO;
    cfg->iq_format       = SA_IQ_CS8;
    cfg->fm_deviation_hz = 4000000.0;
    cfg->deemphasis_us   = 0.0;
    cfg->invert_polarity = false;
    cfg->enable_color    = true;
    cfg->enable_comb     = true;
    cfg->ntsc_pedestal   = false;
    cfg->deinterlace     = SA_DEINT_WEAVE;
    cfg->on_frame        = NULL;
    cfg->user            = NULL;
}

sa_demod_t *sa_demod_create(const sa_config_t *cfg) {
    if (!cfg || cfg->sample_rate < 4000000.0 || cfg->fm_deviation_hz < 100000.0) {
        return NULL;
    }
    sa_demod_t *d = (sa_demod_t *)calloc(1, sizeof(*d));
    if (!d) return NULL;

    d->cfg = *cfg;
    d->vid_buf  = (float *)calloc(VID_BUF_CAP, sizeof(float));
    d->frame_y  = (uint8_t *)calloc((size_t)SA_ACTIVE_WIDTH * SA_MAX_HEIGHT, 1);
    d->frame_uv = (uint8_t *)calloc((size_t)SA_ACTIVE_WIDTH * (SA_MAX_HEIGHT / 2), 1);
    if (!d->vid_buf || !d->frame_y || !d->frame_uv) {
        sa_demod_destroy(d);
        return NULL;
    }

    sa_demod_reset(d);
    return d;
}

void sa_demod_reset(sa_demod_t *d) {
    if (!d) return;
    d->active_std = (d->cfg.standard == SA_STD_PAL) ? SA_STD_PAL : SA_STD_NTSC;
    d->spec       = sa_get_timing_spec(d->active_std);

    // 5.5 MHz post-FM baseband cutoff preserves full PAL 4.43 MHz + sideband while rejecting
    // 6.0/6.5 MHz FM audio subcarriers and upper triangular FM noise.
    double vid_bw = 5500000.0;
    if (vid_bw > 0.44 * d->cfg.sample_rate) vid_bw = 0.44 * d->cfg.sample_rate;
    sa_frontend_init(&d->fe, d->cfg.sample_rate, vid_bw, d->cfg.deemphasis_us);

    d->vid_len          = 0;
    d->vid_base_pos     = 0;
    d->levels_seeded    = false;
    d->q_tip            = -0.70f;
    d->q_blank          = -0.30f;
    d->rssi_env2_ema    = 0.1f;

    build_carrier_tables(d);

    d->hsync_locked         = false;
    d->hsync_lock_score     = 0;
    d->next_hsync_pos       = 0.0;
    d->prev_hsync_pos       = -d->line_samps;
    d->in_vsync             = false;
    d->vsync_locked         = false;
    d->is_odd_field         = true;
    d->lines_since_vsync    = 1000;
    d->first_active_vline   = (d->active_std == SA_STD_PAL) ? 22 : 19;
    d->last_field_lines     = 0;
    d->auto_std_confirm     = 0;
    d->field_counter        = 0;
    d->frame_counter        = 0;

    d->has_prev_burst       = false;
    d->pal_v_sign           = 1.0f;
    d->burst_amp_ema        = 0.0f;
    d->rot_cos_ema          = 1.0f;
    d->rot_sin_ema          = 0.0f;
    d->color_locked         = false;
    d->color_lock_score     = 0;
    d->has_prev_active_line = false;

    memset(d->frame_y,  16,  (size_t)SA_ACTIVE_WIDTH * SA_MAX_HEIGHT);
    memset(d->frame_uv, 128, (size_t)SA_ACTIVE_WIDTH * (SA_MAX_HEIGHT / 2));
    memset(&d->stats,   0,   sizeof(d->stats));
}

void sa_demod_destroy(sa_demod_t *d) {
    if (!d) return;
    free(d->vid_buf);
    free(d->frame_y);
    free(d->frame_uv);
    free(d);
}

sa_stats_t sa_demod_get_stats(const sa_demod_t *d) {
    sa_stats_t empty;
    memset(&empty, 0, sizeof(empty));
    return d ? d->stats : empty;
}

static inline float sample_linear_at(const float *buf, size_t len, double idx) {
    if (idx <= 0.0) return buf[0];
    size_t i = (size_t)idx;
    if (i + 1 >= len) return buf[len - 1];
    float f = (float)(idx - (double)i);
    return buf[i] + f * (buf[i + 1] - buf[i]);
}

static void emit_completed_field(sa_demod_t *d) {
    d->field_counter++;
    if (!d->cfg.on_frame) return;

    // In WEAVE mode, emit once every complete 2-field interlaced frame (after bottom field)
    // except emit immediately in BOB mode for minimal 50/60 Hz latency.
    if (d->cfg.deinterlace == SA_DEINT_WEAVE) {
        if (d->is_odd_field && d->field_counter > 1) {
            return;
        }
    }

    d->frame_counter++;
    sa_frame_t f;
    f.width        = SA_ACTIVE_WIDTH;
    f.height       = d->spec->active_height;
    f.stride_y     = SA_ACTIVE_WIDTH;
    f.stride_uv    = SA_ACTIVE_WIDTH;
    f.y_plane      = d->frame_y;
    f.uv_plane     = d->frame_uv;
    f.frame_index  = d->frame_counter;
    f.field_index  = d->field_counter;
    f.is_odd_field = d->is_odd_field;
    f.standard     = d->active_std;
    f.stats        = d->stats;
    d->cfg.on_frame(&f, d->cfg.user);
}

static void switch_standard(sa_demod_t *d, sa_standard_t new_std) {
    d->active_std           = new_std;
    d->spec                 = sa_get_timing_spec(new_std);
    build_carrier_tables(d);
    d->has_prev_burst       = false;
    d->has_prev_active_line = false;
    d->color_locked         = false;
    d->color_lock_score     = 0;
    memset(d->frame_y,  16,  (size_t)SA_ACTIVE_WIDTH * SA_MAX_HEIGHT);
    memset(d->frame_uv, 128, (size_t)SA_ACTIVE_WIDTH * (SA_MAX_HEIGHT / 2));
}

// Search [lo_idx .. hi_idx] in vid_buf for a valid 4.7 us H-sync falling edge across v_slice.
// Rejects 2.35 us equalizing pulses (< 3.2 us) and > 10 us V-sync broad pulses.
static bool find_hsync_edge(
    const float *buf,
    size_t       buf_len,
    int          lo_idx,
    int          hi_idx,
    float        v_slice,
    double       fs,
    double      *out_edge_idx
) {
    int pre_samps = (int)llround(0.7e-6 * fs);
    int min_low   = (int)llround(3.3e-6 * fs);
    int max_low   = (int)llround(7.5e-6 * fs);
    if (pre_samps < 2) pre_samps = 2;
    if (min_low < 4)   min_low   = 4;

    if (lo_idx < pre_samps) lo_idx = pre_samps;
    if (hi_idx + max_low >= (int)buf_len) hi_idx = (int)buf_len - max_low - 1;

    for (int i = lo_idx; i <= hi_idx; i++) {
        if (buf[i - 1] >= v_slice && buf[i] < v_slice) {
            // Confirm preceding front porch was above v_slice
            bool pre_ok = true;
            for (int k = 1; k <= pre_samps; k += 2) {
                if (buf[i - k] < v_slice) { pre_ok = false; break; }
            }
            if (!pre_ok) continue;

            // Measure low duration to accept 4.7 us H-sync while rejecting 2.35 us eq & 27 us vsync
            int low_cnt = 0;
            for (int k = 0; k < max_low; k++) {
                if (buf[i + k] < v_slice) low_cnt++;
                else break;
            }
            if (low_cnt >= min_low && low_cnt < max_low) {
                double denom = (double)(buf[i - 1] - buf[i]);
                double frac  = (denom > 1e-9) ? ((double)(buf[i - 1] - v_slice) / denom) : 0.0;
                *out_edge_idx = (double)(i - 1) + frac;
                return true;
            }
            i += low_cnt;
        }
    }
    return false;
}

static void process_buffered_lines(sa_demod_t *d) {
    const double fs = d->cfg.sample_rate;

    while (true) {
        const sa_timing_spec_t *sp = d->spec;
        const double nom_line = sp->line_us * 1e-6 * fs;

        // Require at least ~1.35 lines past predicted 0H before processing this scanline
        double rel_pred = d->next_hsync_pos - (double)d->vid_base_pos;
        if (rel_pred < 0.0) {
            d->next_hsync_pos = (double)d->vid_base_pos + 0.15 * nom_line;
            rel_pred = d->next_hsync_pos - (double)d->vid_base_pos;
        }
        if (rel_pred + 1.35 * d->line_samps >= (double)d->vid_len) {
            break;
        }

        float sync_span = d->q_blank - d->q_tip;
        if (sync_span < 0.05f) sync_span = 0.05f;
        float v_slice = d->q_tip + 0.50f * sync_span;

        // 1. Horizontal Flywheel PLL update
        int win_rad = d->hsync_locked
            ? (int)llround(0.14 * d->line_samps)
            : (int)llround(0.55 * nom_line);
        int search_lo = (int)llround(rel_pred) - win_rad;
        int search_hi = (int)llround(rel_pred) + win_rad;

        double found_rel_edge = 0.0;
        bool edge_ok = find_hsync_edge(
            d->vid_buf, d->vid_len, search_lo, search_hi, v_slice, fs, &found_rel_edge
        );

        double line_0h_rel = rel_pred;
        if (edge_ok) {
            double err = found_rel_edge - rel_pred;
            if (!d->hsync_locked) {
                line_0h_rel    = found_rel_edge;
                d->line_samps  = nom_line;
                d->hsync_lock_score += 2;
                if (d->hsync_lock_score >= 8) d->hsync_locked = true;
            } else {
                // Critically damped 2nd-order flywheel PLL (alpha=0.18, beta=0.006)
                line_0h_rel    = rel_pred + 0.18 * err;
                d->line_samps += 0.006 * err;
                if (d->line_samps < 0.97 * nom_line) d->line_samps = 0.97 * nom_line;
                if (d->line_samps > 1.03 * nom_line) d->line_samps = 1.03 * nom_line;
                if (d->hsync_lock_score < 30) d->hsync_lock_score++;
            }
        } else {
            // Coast smoothly on flywheel! Do not penalize lock during expected V-sync interval
            if (!d->in_vsync && (d->lines_since_vsync > 12 && d->lines_since_vsync < 250)) {
                d->stats.sync_dropouts++;
                if (d->hsync_lock_score > 0) d->hsync_lock_score--;
                if (d->hsync_lock_score == 0) d->hsync_locked = false;
            }
        }

        double cur_hsync_global = (double)d->vid_base_pos + line_0h_rel;
        double actual_dt_samps  = cur_hsync_global - d->prev_hsync_pos;
        d->prev_hsync_pos       = cur_hsync_global;
        d->next_hsync_pos       = cur_hsync_global + d->line_samps;

        int l0 = (int)llround(line_0h_rel);
        if (l0 < 0) l0 = 0;
        int half_len = (int)llround(0.5 * d->line_samps);
        if (l0 + 2 * half_len >= (int)d->vid_len) break;

        // 2. Vertical Sync Integrator & Half-Line Odd/Even Field Interlace Detection
        int low_h0 = 0, low_h1 = 0;
        for (int k = 0; k < half_len; k++) {
            if (d->vid_buf[l0 + k] < v_slice)            low_h0++;
            if (d->vid_buf[l0 + half_len + k] < v_slice) low_h1++;
        }
        float duty0 = (float)low_h0 / (float)(half_len > 0 ? half_len : 1);
        float duty1 = (float)low_h1 / (float)(half_len > 0 ? half_len : 1);

        bool broad_present = (duty0 > 0.55f) || (duty1 > 0.55f);
        if (broad_present && !d->in_vsync && d->lines_since_vsync > 180) {
            // Completed previous field -> emit!
            if (d->vsync_locked) {
                emit_completed_field(d);
            }

            int field_lines = d->lines_since_vsync;
            d->last_field_lines = field_lines;

            // Auto NTSC (262.5 lines/field) <-> PAL (312.5 lines/field) detection
            if (d->cfg.standard == SA_STD_AUTO) {
                if (d->active_std == SA_STD_NTSC && field_lines >= 295 && field_lines <= 330) {
                    if (++d->auto_std_confirm >= 2) {
                        switch_standard(d, SA_STD_PAL);
                        sp = d->spec;
                        d->auto_std_confirm = 0;
                    }
                } else if (d->active_std == SA_STD_PAL && field_lines >= 248 && field_lines <= 278) {
                    if (++d->auto_std_confirm >= 2) {
                        switch_standard(d, SA_STD_NTSC);
                        sp = d->spec;
                        d->auto_std_confirm = 0;
                    }
                } else {
                    d->auto_std_confirm = 0;
                }
            }

            d->in_vsync           = true;
            d->vsync_locked       = true;
            d->lines_since_vsync  = 0;
            d->has_prev_active_line = false;

            // Exact half-line V-sync phase distinguishes Top (Odd) vs Bottom (Even) field:
            //   NTSC: first-half onset -> Odd field (+19 lines), second-half -> Even field (+20 lines)
            //   PAL:  second-half onset -> Odd field (+22 lines), first-half -> Even field (+22 lines)
            bool first_half_onset = (duty0 > 0.55f);
            if (sp->std == SA_STD_PAL) {
                d->is_odd_field       = !first_half_onset;
                d->first_active_vline = 22;
            } else {
                d->is_odd_field       = first_half_onset;
                d->first_active_vline = first_half_onset ? 19 : 20;
            }
        } else {
            if (!broad_present && d->in_vsync && d->lines_since_vsync >= 3) {
                d->in_vsync = false;
            }
            d->lines_since_vsync++;
        }

        // 3. Gated Sync-Tip & Back-Porch Clamp + Sync-Amplitude AGC (on normal non-V-sync lines)
        if (edge_ok && !d->in_vsync && d->lines_since_vsync >= 8) {
            int tip_a = (int)llround(line_0h_rel + (1.2 / sp->line_us) * d->line_samps);
            int tip_b = (int)llround(line_0h_rel + (3.5 / sp->line_us) * d->line_samps);
            int bp_a  = (int)llround(line_0h_rel + (sp->backporch_start_us / sp->line_us) * d->line_samps);
            int bp_b  = (int)llround(line_0h_rel + (sp->backporch_end_us   / sp->line_us) * d->line_samps);

            if (tip_b > tip_a && bp_b > bp_a && bp_b < (int)d->vid_len) {
                float tip_sum = 0.0f, bp_sum = 0.0f;
                for (int k = tip_a; k < tip_b; k++) tip_sum += d->vid_buf[k];
                for (int k = bp_a;  k < bp_b;  k++) bp_sum  += d->vid_buf[k];
                float tip_mean = tip_sum / (float)(tip_b - tip_a);
                float bp_mean  = bp_sum  / (float)(bp_b  - bp_a);
                if (bp_mean - tip_mean > 0.04f) {
                    d->q_tip   += 0.08f * (tip_mean - d->q_tip);
                    d->q_blank += 0.08f * (bp_mean  - d->q_blank);
                }
            }
        }

        // Normalize composite scale so blanking = 0.0 and sync_tip = sp->sync_level (-0.40 or -0.4286)
        float raw_sync_amp = d->q_blank - d->q_tip;
        if (raw_sync_amp < 0.05f) raw_sync_amp = 0.05f;
        const float agc_gain = (-sp->sync_level) / raw_sync_amp;
        const float dc_blank = d->q_blank;

        // Toggle PAL V-switch sign every scanline; burst correlation below corrects polarity if needed
        d->pal_v_sign = -d->pal_v_sign;

        // 4. Colorburst Phase & Amplitude Correlation (on post-equalizing lines)
        if (d->cfg.enable_color && !d->in_vsync && d->lines_since_vsync >= 9) {
            double b0_tau = sp->burst_start_us + 0.30;
            double b1_tau = sp->burst_end_us   - 0.30;
            float bs = 0.0f, bc = 0.0f, bdc = 0.0f;
            float b_vals[BURST_SAMPLES];

            for (int k = 0; k < BURST_SAMPLES; k++) {
                double tau_us = b0_tau + ((double)k / (double)(BURST_SAMPLES - 1)) * (b1_tau - b0_tau);
                double idx    = line_0h_rel + (tau_us / sp->line_us) * d->line_samps;
                float  v      = (sample_linear_at(d->vid_buf, d->vid_len, idx) - dc_blank) * agc_gain;
                b_vals[k]     = v;
                bdc          += v;
            }
            bdc /= (float)BURST_SAMPLES;
            for (int k = 0; k < BURST_SAMPLES; k++) {
                float ac = b_vals[k] - bdc;
                bs += ac * d->burst_sin[k];
                bc += ac * d->burst_cos[k];
            }
            bs /= (float)BURST_SAMPLES;
            bc /= (float)BURST_SAMPLES;

            float b_amp = sqrtf(bs * bs + bc * bc);
            d->burst_amp_ema += 0.10f * (b_amp - d->burst_amp_ema);

            if (b_amp > 0.045f) {
                float r_cos = 1.0f, r_sin = 0.0f;
                if (sp->std == SA_STD_PAL) {
                    if (d->has_prev_burst && actual_dt_samps > 0.5 * nom_line && actual_dt_samps < 1.5 * nom_line) {
                        // Advance previous line's burst reference by continuous subcarrier phase step
                        double d_alpha = 2.0 * M_PI * sp->f_sc * (actual_dt_samps / fs);
                        float  ca = (float)cos(d_alpha), sa = (float)sin(d_alpha);
                        float  pbs = d->prev_bs * ca - d->prev_bc * sa;
                        float  pbc = d->prev_bs * sa + d->prev_bc * ca;
                        float  cross_b = pbs * bc - pbc * bs;
                        // cross_b < 0 -> +135 deg (+V line); cross_b > 0 -> -135 deg (-V line)
                        if (fabsf(cross_b) > 0.25f * b_amp * b_amp) {
                            d->pal_v_sign = (cross_b < 0.0f) ? 1.0f : -1.0f;
                        }
                    }
                    d->prev_bs = bs;
                    d->prev_bc = bc;
                    d->has_prev_burst = true;

                    const float inv_s2 = 0.70710678f / b_amp;
                    r_cos = (-bs + d->pal_v_sign * bc) * inv_s2;
                    r_sin = (-d->pal_v_sign * bs - bc) * inv_s2;
                } else {
                    r_cos = -bs / b_amp;
                    r_sin = -bc / b_amp;
                }

                // Note: per-line carrier phase steps each line (180 deg in NTSC, ~-90 deg in PAL),
                // so r_cos/r_sin is exact FOR THIS LINE directly from its burst!
                d->rot_cos_ema = r_cos;
                d->rot_sin_ema = r_sin;
                if (d->color_lock_score < 20) d->color_lock_score += 2;
                if (d->color_lock_score >= 6) d->color_locked = true;
            } else {
                if (d->color_lock_score > 0) d->color_lock_score--;
                if (d->color_lock_score == 0) d->color_locked = false;
            }
        }

        // 5. Active Scanline Resampling & NTSC/PAL Color Decode -> BT.601 NV12
        int active_field_row = d->lines_since_vsync - d->first_active_vline;
        if (d->vsync_locked && active_field_row >= 0 && active_field_row < sp->field_active_rows) {
            double act_start = line_0h_rel + (sp->active_start_us / sp->line_us) * d->line_samps;
            double act_step  = ((sp->active_dur_us / sp->line_us) * d->line_samps) / (double)SA_ACTIVE_WIDTH;

            sa_resample_line_linear(
                d->vid_buf, (int)d->vid_len, act_start, act_step, d->comp_cur, SA_ACTIVE_WIDTH
            );

            // Apply blanking clamp & sync AGC across the 720 resampled pixels
            int x = 0;
#if SA_USE_NEON
            const float32x4_t v_dcb = vdupq_n_f32(dc_blank);
            const float32x4_t v_agc = vdupq_n_f32(agc_gain);
            for (; x + 4 <= SA_ACTIVE_WIDTH; x += 4) {
                float32x4_t v = vmulq_f32(vsubq_f32(vld1q_f32(d->comp_cur + x), v_dcb), v_agc);
                vst1q_f32(d->comp_cur + x, v);
            }
#endif
            for (; x < SA_ACTIVE_WIDTH; x++) {
                d->comp_cur[x] = (d->comp_cur[x] - dc_blank) * agc_gain;
            }

            int frame_row = active_field_row * 2 + (d->is_odd_field ? 0 : 1);
            if (frame_row >= 0 && frame_row < sp->active_height) {
                uint8_t *y_dst  = d->frame_y  + (size_t)frame_row * SA_ACTIVE_WIDTH;
                uint8_t *uv_dst = d->frame_uv + (size_t)(frame_row / 2) * SA_ACTIVE_WIDTH;
                bool write_uv   = (d->cfg.deinterlace == SA_DEINT_BOB) || d->is_odd_field;
                float ped       = (sp->std == SA_STD_NTSC && d->cfg.ntsc_pedestal) ? 0.075f : 0.0f;

                if (d->cfg.enable_color && d->color_locked) {
                    float c_gain = (d->burst_amp_ema > 0.06f) ? (sp->burst_amp / d->burst_amp_ema) : 1.0f;
                    if (c_gain < 0.5f) c_gain = 0.5f;
                    if (c_gain > 2.2f) c_gain = 2.2f;

                    sa_decode_color_line_nv12(
                        d->comp_cur,
                        d->has_prev_active_line ? d->comp_prev : NULL,
                        d->u_delay,
                        d->v_delay,
                        d->has_prev_active_line,
                        (sp->std == SA_STD_PAL),
                        d->cfg.enable_comb,
                        ped,
                        d->sin_carrier,
                        d->cos_carrier,
                        d->rot_cos_ema,
                        d->rot_sin_ema,
                        (sp->std == SA_STD_PAL) ? d->pal_v_sign : 1.0f,
                        c_gain,
                        write_uv,
                        y_dst,
                        uv_dst
                    );
                } else {
                    sa_decode_mono_line_nv12(d->comp_cur, ped, write_uv, y_dst, uv_dst);
                }

                // In BOB mode, duplicate each decoded field row to its adjacent interlaced row
                // so every 50/60 Hz field callback delivers a complete tear-free progressive frame!
                if (d->cfg.deinterlace == SA_DEINT_BOB) {
                    int pair_row = frame_row ^ 1;
                    if (pair_row < sp->active_height) {
                        memcpy(d->frame_y + (size_t)pair_row * SA_ACTIVE_WIDTH, y_dst, SA_ACTIVE_WIDTH);
                    }
                }

                memcpy(d->comp_prev, d->comp_cur, sizeof(d->comp_cur));
                d->has_prev_active_line = true;
            }
        }

        d->stats.lines_decoded++;

        // Fallback safety emit if V-sync is completely obliterated during heavy static
        if (!d->vsync_locked && d->lines_since_vsync >= sp->total_lines / 2) {
            d->lines_since_vsync = 0;
        }
    }

    // Compact sliding buffer, retaining 1.5 lines behind next_hsync_pos
    double keep_from = d->next_hsync_pos - 1.5 * d->line_samps - (double)d->vid_base_pos;
    if (keep_from > 2048.0 && (size_t)keep_from < d->vid_len) {
        size_t drop = (size_t)keep_from;
        memmove(d->vid_buf, d->vid_buf + drop, (d->vid_len - drop) * sizeof(float));
        d->vid_len      -= drop;
        d->vid_base_pos += (int64_t)drop;
    } else if (d->vid_len > VID_BUF_CAP - FE_SLICE - 64) {
        size_t drop = d->vid_len / 2;
        memmove(d->vid_buf, d->vid_buf + drop, (d->vid_len - drop) * sizeof(float));
        d->vid_len      -= drop;
        d->vid_base_pos += (int64_t)drop;
    }
}

size_t sa_demod_process(sa_demod_t *d, const void *iq_samples, size_t num_complex_samples) {
    if (!d || !iq_samples || num_complex_samples == 0) return 0;

    const size_t bps       = sa_iq_bytes_per_sample(d->cfg.iq_format);
    const uint8_t *iq_byte = (const uint8_t *)iq_samples;
    const float pol        = d->cfg.invert_polarity ? -1.0f : 1.0f;
    const float freq_scale = pol * (float)(d->cfg.sample_rate / (2.0 * M_PI * d->cfg.fm_deviation_hz));

    size_t consumed = 0;
    while (consumed < num_complex_samples) {
        size_t room = VID_BUF_CAP - d->vid_len;
        size_t chunk = num_complex_samples - consumed;
        if (chunk > FE_SLICE) chunk = FE_SLICE;
        if (chunk > room)     chunk = room;
        if (chunk == 0) break;

        // Soft click-suppression knee at ~6% of tracked carrier envelope power
        float sq_knee = 0.06f * d->rssi_env2_ema;
        if (sq_knee < 1e-5f) sq_knee = 1e-5f;

        float mean_env2 = 0.0f;
        sa_frontend_process_block(
            &d->fe,
            d->cfg.iq_format,
            iq_byte + consumed * bps,
            chunk,
            freq_scale,
            sq_knee,
            d->vid_buf + d->vid_len,
            &mean_env2
        );
        d->rssi_env2_ema += 0.05f * (mean_env2 - d->rssi_env2_ema);

        // Bootstrap dual-quantile sync/blanking estimators prior to H-PLL lock
        if (!d->hsync_locked) {
            const float *vp = d->vid_buf + d->vid_len;
            if (!d->levels_seeded && chunk > 0) {
                d->q_tip         = vp[0] - 0.2f;
                d->q_blank       = vp[0];
                d->levels_seeded = true;
            }
            float qt = d->q_tip;
            float qb = d->q_blank;
            for (size_t k = 0; k < chunk; k += 4) {
                float v = vp[k];
                qt += (v < qt ? 0.025f : 0.0005f) * (v - qt); // ~2% quantile (sync tip)
                qb += (v < qb ? 0.018f : 0.0040f) * (v - qb); // ~18% quantile (blanking)
            }
            d->q_tip   = qt;
            d->q_blank = qb;
        }

        d->vid_len += chunk;
        consumed   += chunk;

        process_buffered_lines(d);
    }

    // Update live telemetry snapshot
    d->stats.rssi_dbfs       = 10.0f * log10f(d->rssi_env2_ema + 1e-12f);
    // Expected blanking level at zero CFO is -0.30 (since TX centers 0.30 IRE at 0 Hz deviation)
    d->stats.cfo_hz          = (d->q_blank - (-0.30f)) * (float)d->cfg.fm_deviation_hz * pol;
    d->stats.sync_amplitude  = d->q_blank - d->q_tip;
    d->stats.burst_amplitude = d->burst_amp_ema;
    d->stats.hsync_period_us = (float)(d->line_samps * 1e6 / d->cfg.sample_rate);
    d->stats.hsync_locked    = d->hsync_locked;
    d->stats.vsync_locked    = d->vsync_locked;
    d->stats.color_locked    = d->color_locked;

    return consumed;
}
