/*
 * fm_cvbs_demod.h — Real-time Analog FPV (NTSC / PAL) FM-CVBS demodulator
 *
 * Clean-room MIT implementation for OpenDJI Sparrow2 internal SDR.
 * Includes PAL swinging-burst + 1-line chroma delay, ACC, and zero-copy strided API.
 */

#ifndef ODJI_FM_CVBS_DEMOD_H
#define ODJI_FM_CVBS_DEMOD_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define CVBS_OUT_W      640
#define CVBS_STAGE_MAX  340   /* GUARD: buffer size for staged lines (one field + margin), 2026-12-07 */
#define CVBS_ROW_MAX_AGE 3    /* GUARD: brief route (c): a row not drawn for this many fields is painted black, 2026-12-07 */
#define CVBS_OUT_H_MAX  288   /* 240 active lines NTSC, 288 active lines PAL (single field) */

typedef enum {
    CVBS_STD_AUTO = 0,
    CVBS_STD_NTSC = 1,   /* 525i / 59.94 Hz, 15734.26 Hz H-rate, 3.579545 MHz chroma */
    CVBS_STD_PAL  = 2    /* 625i / 50.00 Hz, 15625.00 Hz H-rate, 4.433619 MHz chroma */
} cvbs_std_t;

typedef struct {
    /* Configuration */
    uint32_t sample_rate_hz;   /* e.g. 15360000 or 7680000 */
    int      enable_color;     /* 1 = quadrature chroma + color killer, 0 = luma only */
    int      invert_fm;        /* 0 = standard FPV (sync = lower freq), 1 = inverted */
    cvbs_std_t force_std;      /* CVBS_STD_AUTO, NTSC, or PAL */

    /* Discriminator & baseband filter state */
    int32_t  prev_i;
    int32_t  prev_q;
    float    fir_d[4];         /* 5-tap linear-phase video FIR delay line */
    int      use_5tap_fir;     /* 1 for fs >= 12 MSPS, 0 for 3-tap FIR @ <= 8 MSPS */
    float    lpf_y;            /* latest filtered video sample */
    float    lpf_alpha;        /* kept for struct compatibility */
    float    sync_lpf;         /* dedicated ~450 kHz sync-separator LPF (LM1881-style) */
    float    sync_lpf_alpha;
    float    sync_int;         /* leaky sync-pulse width integrator (noise/click immune) */

    /* Precomputed sample-rate timing thresholds */
    int      min_hsync_s;
    int      vsync_s;
    int      hsync_lead_s;

    /* Adaptive baseband level tracking (in discriminator radians/sample) */
    float    sync_level;       /* tracks 0 IRE sync tip */
    float    white_level;      /* tracks 100 IRE peak white */
    float    level_init;
    float    sync_thr_locked;  /* smoothed 20 IRE sync/blanking midpoint when locked */
    float    sync_h_ema;       /* smoothed 40 IRE sync pulse height (scene-brightness invariant) */

    /* Sync detector & flywheel PLL state */
    float    nom_line_samples; /* nominal samples per line (976.21 NTSC / 983.04 PAL @ 15.36M) */
    float    line_pos;         /* sample offset inside current line [0 .. nom_line_samples) */
    float    prev_sync_lpf;    /* previous sample of sync_lpf for sub-sample edge interpolation */
    float    sync_edge_frac;   /* sub-sample falling-edge fraction [0..1] of pending H-sync */
    float    cur_edge_frac;    /* sub-sample falling-edge fraction [0..1] of current scanline */
    int      in_sync;          /* currently below sync threshold */
    int      sync_run;         /* consecutive samples below sync threshold */
    int      hsync_locked;     /* 1 = flywheel PLL locked to H-sync phase, 0 = acquiring */
    int      missed_hsync;     /* consecutive free-run lines without H-sync */
    int      vsync_armed;      /* prevents re-triggering V-sync during same vertical interval */
    int      vsync_cooldown;   /* lines until next V-sync allowed */
    float    vi_hold;          /* samples left in which H-sync is ignored after a V-sync (rest of the vertical interval) */
    int      vi_relax;         /* 1 = next H-sync accepted at any phase (interlace: field 2 is half a line out) */
    int resync;
    int vs_first;
    int bp_latched;    /* fix5: this broad-pulse candidate already handled (cleared when the sync run ends) */
    int lowrun;        /* fix5: samples the sync LPF has been below the sync threshold */
    int bp_valid;      /* fix5: bp_prev holds the start of a previous broad-pulse candidate in this window */
    uint32_t smp;      /* fix5: sample counter */
    uint32_t bp_prev;  /* fix5: sample index at which the previous broad-pulse candidate began */
    uint32_t vbi_lines_blanked;/* telemetry: lines painted black as vertical-interval lines */
    int      cur_line;         /* current line index within field */
    int      lines_last_field; /* detected lines in previous field (for NTSC/PAL auto) */
    cvbs_std_t detected_std;

    /* PAL swinging-burst phase tracker & 1-line chroma delay line */
    float    pal_prev_bx;
    float    pal_prev_by;
    int      pal_burst_valid;
    int      pal_v_sign;       /* +1 or -1 alternating V sign on PAL lines */
    int      pal_parity_score; /* majority-voted parity of (cur_line & 1) vs +V */
    int      pal_prev_line;    /* y index of stored delay-line chroma */
    float    pal_u_prev[CVBS_OUT_W];
    float    pal_v_prev[CVBS_OUT_W];

    /* Current line scratch buffer (max 2048 samples @ 30.72 MSPS) */
    float    line_buf[2048];
    int      line_len;

    /* Output framebuffer (ARGB8888, 640 x active_h) */
    uint32_t fb[CVBS_OUT_W * CVBS_OUT_H_MAX];
    uint32_t stage[CVBS_OUT_W * CVBS_STAGE_MAX]; /* lines decoded before the first V-sync of a capture window */
    int      stage_n;          /* lines staged so far in this window */
    int      field_lines;      /* measured lines per field (cur_line at V-sync), 0 = unknown */
    uint8_t  row_age[CVBS_OUT_H_MAX]; /* fields since each fb row was last drawn */
    int      out_h;            /* 240 for NTSC, 288 for PAL */

    /* Telemetry / lock diagnostics */
    uint32_t hsync_count;
    uint32_t vsync_count;
    uint32_t frames_completed;
    int      color_locked;
    float    last_burst_amp;
    float    est_snr_db;

    /* colour-fix: burst SNR test + line-count hysteresis (NTSC) */
    float    burst_amp2_avg;   /* smoothed burst power amp^2 (status/HUD: how much colour reaches the decoder) */
    float    burst_noise2_avg; /* smoothed off-frequency noise power */
    float    burst_noise2;     /* off-frequency reference power in the burst window */
    float    ck_score;         /* hysteresis counter, 0..CK_MAX */
    int      ck_on;            /* colour killer state: 1 = colour on */
    float    hold_bc, hold_bs; /* last good burst unit vector (-U reference) */
    float    hold_gain;        /* last good chroma gain */
} fm_cvbs_demod_t;

/* Initialize demodulator state for a given sample rate (e.g. 15360000 or 7680000). */
/* Call when the IQ stream jumps (e.g. before each separate capture window): line count becomes 'unplaced'
 * (nothing drawn) until the next V-sync, H-sync is re-acquired at any phase. */
void fm_cvbs_discontinuity(fm_cvbs_demod_t *d);
void fm_cvbs_init(fm_cvbs_demod_t *d, uint32_t sample_rate_hz, int enable_color);

/* Process interleaved signed 16-bit I/Q pairs (count = number of complex samples).
 * Returns number of complete video fields finished during this call. */
int fm_cvbs_process_i16(fm_cvbs_demod_t *d, const int16_t *iq, uint32_t count);

/* Zero-copy strided int16 I/Q processor with inline DC subtraction (e.g. stride_i16=4 for
 * 8-byte Sparrow2 SHARERAM pairs). Avoids de-interleave & unroll scratch buffers. */
int fm_cvbs_process_i16_strided(fm_cvbs_demod_t *d, const int16_t *iq, uint32_t count,
                                uint32_t stride_i16, int32_t dc_i, int32_t dc_q);

/* Process interleaved signed 8-bit I/Q pairs (count = number of complex samples).
 * Returns number of complete video fields finished during this call. */
int fm_cvbs_process_i8(fm_cvbs_demod_t *d, const int8_t *iq, uint32_t count);

/* fix9: process int8 baseband from the on-radio demod (CMD_FM_DEMOD): 64 counts per radian of phase
 * step per sample (sdr/s2_fm_disc.h FMD_COUNTS_PER_RAD), DC already removed. Same level as the
 * float atan2 path of fm_cvbs_process_i16_strided(). Returns fields finished. */
int fm_cvbs_process_bb8(fm_cvbs_demod_t *d, const int8_t *bb, uint32_t count);

/* Scale active field (640 x out_h) into a target 640x360 ARGB canvas with SWAR 50/50 vertical blend. */
void fm_cvbs_blit_640x360(const fm_cvbs_demod_t *d, uint32_t *dst_argb, int dst_stride_px);

#ifdef __cplusplus
}
#endif

#endif /* ODJI_FM_CVBS_DEMOD_H */
