// SPDX-License-Identifier: MIT
// Internal constants, timing tables, and SIMD DSP kernel prototypes
#ifndef SA_INTERNAL_H
#define SA_INTERNAL_H

#include "sdr_analog.h"
#include <math.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

#if defined(__ARM_NEON) || defined(__ARM_NEON__)
#define SA_USE_NEON 1
#include <arm_neon.h>
#else
#define SA_USE_NEON 0
#endif

// Standard composite timing specification (all times in microseconds from H-sync 0H)
typedef struct {
    sa_standard_t std;
    int           total_lines;       // 525 (NTSC) or 625 (PAL)
    int           active_height;     // 480 (NTSC) or 576 (PAL)
    int           field_active_rows; // 240 (NTSC) or 288 (PAL)
    int           vbi_lines;         // Lines from V-sync start to first active line
    double        f_sc;              // Color subcarrier frequency (Hz)
    double        f_h;               // Horizontal line frequency (Hz)
    double        line_us;           // 63.555556 (NTSC) or 64.000000 (PAL)
    double        hsync_us;          // 4.70 us
    double        eq_pulse_us;       // 2.35 us
    double        vsync_broad_us;    // 27.10 us (NTSC) / 27.30 us (PAL)
    double        burst_start_us;    // 5.30 us (NTSC) / 5.60 us (PAL)
    double        burst_end_us;      // 7.82 us (NTSC) / 7.86 us (PAL)
    double        backporch_start_us;// Quiet clamp sample window after burst
    double        backporch_end_us;
    double        active_start_us;   // 9.40 us (NTSC) / 10.50 us (PAL)
    double        active_dur_us;     // 52.6556 us (NTSC) / 51.9500 us (PAL)
    float         sync_level;        // -0.40f (NTSC) / -0.428571f (PAL)
    float         burst_amp;         // 0.20f (NTSC) / 0.214286f (PAL)
} sa_timing_spec_t;

const sa_timing_spec_t *sa_get_timing_spec(sa_standard_t std);

// ============================================================================
// Vectorized DSP Front-End Kernels (src/sa_dsp.c)
// ============================================================================

typedef struct {
    // 5-tap symmetric complex channel FIR delay line (4 prior samples)
    float ch_re_hist[4];
    float ch_im_hist[4];
    // Previous filtered I/Q sample for polar discriminator z[n]*conj(z[n-1])
    float prev_re;
    float prev_im;
    // 7-tap symmetric linear-phase post-FM video LPF delay line (6 prior samples)
    float vid_hist[6];
    float vid_taps[4]; // Symmetric taps: h0, h1, h2, h3 (center) -> [h0,h1,h2,h3,h2,h1,h0]
    // Optional 1-pole de-emphasis filter state
    float deemph_state;
    float deemph_alpha;
    bool  use_deemph;
} sa_frontend_state_t;

void sa_frontend_init(
    sa_frontend_state_t *st,
    double               sample_rate,
    double               video_bw_hz,
    double               deemphasis_us
);

// Unpack arbitrary I/Q -> 5-tap complex LPF -> polar FM discriminator + soft squelch
// -> 7-tap linear-phase video LPF -> optional de-emphasis.
// Outputs normalized instantaneous frequency: dphi * (sample_rate / (2*pi*fm_dev_hz))
// Also accumulates mean envelope squared into *out_mean_env2.
void sa_frontend_process_block(
    sa_frontend_state_t *st,
    sa_iq_format_t       fmt,
    const void          *iq_in,
    size_t               n_samples,
    float                freq_scale,   // (+/-) sample_rate / (2*pi*fm_dev_hz)
    float                squelch_env2, // Soft static click-suppression knee
    float               *video_out,
    float               *out_mean_env2
);

// Resample a single scanline from raw composite buffer onto a fixed-rate line buffer
void sa_resample_line_linear(
    const float *src,
    int          src_len,
    double       src_start,
    double       src_step,
    float       *dst,
    int          dst_len
);

// Vectorized NTSC/PAL QAM line demodulator + 1H comb + 9-tap chroma LPF + BT.601 NV12 pack
void sa_decode_color_line_nv12(
    const float *comp_line,      // Active composite samples [SA_ACTIVE_WIDTH], 0=blank, 1=white
    const float *prev_comp_line, // Previous same-field active composite line (or NULL)
    float       *u_line_io,      // Demodulated U [SA_ACTIVE_WIDTH] (blended w/ prev line in PAL)
    float       *v_line_io,      // Demodulated V [SA_ACTIVE_WIDTH]
    bool         has_prev_uv,    // True if u_line_io/v_line_io hold valid previous line U,V
    bool         is_pal,         // True = PAL delay-line blend, False = NTSC
    bool         use_comb,       // Enable 1H adaptive luma/chroma comb
    float        pedestal,       // 0.075f for NTSC w/ setup, else 0.0f
    const float *sin_carrier,    // 2*sin(w_sc * x) [SA_ACTIVE_WIDTH]
    const float *cos_carrier,    // 2*cos(w_sc * x) [SA_ACTIVE_WIDTH]
    float        rot_cos,        // Burst phase rotation cos(-phi_0)
    float        rot_sin,        // Burst phase rotation sin(-phi_0)
    float        v_sign,         // +1.0f (NTSC or PAL +V) or -1.0f (PAL -V)
    float        chroma_gain,    // Automatic chroma gain scale (1.0f nominal)
    bool         write_uv_row,   // True on even rows (or every field row in bob mode)
    uint8_t     *y_out,          // Output NV12 Y row [SA_ACTIVE_WIDTH]
    uint8_t     *uv_out          // Output NV12 interleaved Cb,Cr row [SA_ACTIVE_WIDTH]
);

void sa_decode_mono_line_nv12(
    const float *comp_line,
    float        pedestal,
    bool         write_uv_row,
    uint8_t     *y_out,
    uint8_t     *uv_out
);

#endif // SA_INTERNAL_H
