// SPDX-License-Identifier: MIT
// Standalone C11 + ARM NEON Wideband FM + NTSC/PAL Analog Video Transceiver
#ifndef SDR_ANALOG_H
#define SDR_ANALOG_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// Active output horizontal resolution (ITU-R BT.601 13.5 MHz digital line width)
#define SA_ACTIVE_WIDTH   720
#define SA_NTSC_HEIGHT    480
#define SA_PAL_HEIGHT     576
#define SA_MAX_HEIGHT     576

typedef enum {
    SA_STD_AUTO = 0,
    SA_STD_NTSC = 1, // 525 lines, 59.94 fields/s (29.97 fps), f_sc = 3,579,545.00 Hz
    SA_STD_PAL  = 2, // 625 lines, 50.00 fields/s (25.00 fps), f_sc = 4,433,618.75 Hz
} sa_standard_t;

typedef enum {
    SA_IQ_CS8  = 0, // Interleaved signed 8-bit I, Q   (HackRF One)
    SA_IQ_CU8  = 1, // Interleaved unsigned 8-bit I, Q (offset 128, RTL-SDR/raw)
    SA_IQ_CS16 = 2, // Interleaved signed 16-bit LE    (PlutoSDR / BladeRF / LimeSDR)
    SA_IQ_CF32 = 3, // Interleaved IEEE-754 float32 LE (GNU Radio / SoapySDR)
} sa_iq_format_t;

typedef enum {
    SA_DEINT_BOB   = 0, // Zero-latency field line-doubling (59.94 / 50.00 Hz output!)
    SA_DEINT_WEAVE = 1, // Interlaced field weave into full 480i / 576i frame buffer
} sa_deinterlace_t;

typedef struct {
    float rssi_dbfs;       // Mean complex envelope power relative to full scale (dBFS)
    float cfo_hz;          // Estimated carrier frequency offset from sync/blanking DC (Hz)
    float sync_amplitude;  // Measured blanking-to-sync-tip swing prior to AGC
    float burst_amplitude; // Measured colorburst amplitude (normalized IRE units)
    float hsync_period_us; // Tracked horizontal line period from flywheel PLL (us)
    bool  hsync_locked;    // Horizontal flywheel PLL lock state
    bool  vsync_locked;    // Vertical sync frame lock state
    bool  color_locked;    // Colorburst phase lock state (false -> clean monochrome killer)
    uint64_t lines_decoded;
    uint64_t sync_dropouts;
} sa_stats_t;

typedef struct {
    int           width;         // 720
    int           height;        // 480 (NTSC) or 576 (PAL)
    int           stride_y;      // Bytes per row in y_plane (>= width)
    int           stride_uv;     // Bytes per row in uv_plane (>= width)
    const uint8_t *y_plane;      // BT.601 luma plane [height * stride_y]
    const uint8_t *uv_plane;     // BT.601 interleaved Cb,Cr 4:2:0 [(height/2) * stride_uv]
    uint64_t      frame_index;   // Increments every emitted frame/field
    uint64_t      field_index;   // Raw field counter
    bool          is_odd_field;  // True = top field, false = bottom field
    sa_standard_t standard;      // Active standard (SA_STD_NTSC or SA_STD_PAL)
    sa_stats_t    stats;         // Live RF & sync telemetry
} sa_frame_t;

typedef void (*sa_frame_cb_t)(const sa_frame_t *frame, void *user);

typedef struct {
    double           sample_rate;      // Input complex I/Q rate in Hz (e.g. 16e6 or 20e6)
    sa_standard_t    standard;         // SA_STD_NTSC, SA_STD_PAL, or SA_STD_AUTO
    sa_iq_format_t   iq_format;        // Input I/Q sample encoding
    double           fm_deviation_hz;  // Nominal peak FM deviation (default 4.0e6 Hz)
    double           deemphasis_us;    // Post-FM de-emphasis tau in us (0 = disabled)
    bool             invert_polarity;  // Invert FM polarity (swap I/Q or negative deviation)
    bool             enable_color;     // Enable NTSC/PAL QAM chroma decoding
    bool             enable_comb;      // Enable 1H delay-line comb / PAL delay-line filter
    bool             ntsc_pedestal;    // Subtract 7.5 IRE black setup in NTSC mode
    sa_deinterlace_t deinterlace;      // SA_DEINT_BOB (50/60 Hz low latency) or SA_DEINT_WEAVE
    sa_frame_cb_t    on_frame;         // Invoked as soon as each field/frame completes
    void            *user;             // Opaque user pointer passed to on_frame
} sa_config_t;

typedef struct sa_demod sa_demod_t;

// Fill config with sensible 5.8 GHz analog FPV defaults (16 MSPS, CS8, ±4 MHz FM, color+comb on)
void sa_config_default(sa_config_t *cfg);

// Create / reset / destroy streaming demodulator instance
sa_demod_t *sa_demod_create(const sa_config_t *cfg);
void        sa_demod_reset(sa_demod_t *d);
void        sa_demod_destroy(sa_demod_t *d);

// Process a chunk of interleaved I/Q samples; invokes on_frame synchronously when fields complete
size_t sa_demod_process(sa_demod_t *d, const void *iq_samples, size_t num_complex_samples);

// Query current receiver telemetry without waiting for a frame boundary
sa_stats_t sa_demod_get_stats(const sa_demod_t *d);

// Bytes per complex sample for a given I/Q format (2, 2, 4, or 8)
size_t sa_iq_bytes_per_sample(sa_iq_format_t fmt);
const char *sa_iq_format_name(sa_iq_format_t fmt);
bool sa_parse_iq_format(const char *s, sa_iq_format_t *out);
const char *sa_standard_name(sa_standard_t std);
bool sa_parse_standard(const char *s, sa_standard_t *out);

// ============================================================================
// Synthetic Analog FPV Composite + Wideband FM I/Q Generator (TX)
// ============================================================================

typedef enum {
    SA_PATTERN_FPV_OSD   = 0, // SMPTE bars + animated FPV artificial horizon + OSD + multiburst
    SA_PATTERN_SMPTE     = 1, // Static SMPTE / EBU 75% color bars (ideal for color accuracy QA)
    SA_PATTERN_ZONEPLATE = 2, // 2D frequency sweep / resolution & luma-chroma crosstalk test
} sa_test_pattern_t;

typedef struct {
    double            sample_rate;        // Output I/Q sample rate in Hz (e.g. 16e6 or 20e6)
    sa_standard_t     standard;           // SA_STD_NTSC or SA_STD_PAL
    sa_iq_format_t    iq_format;          // Output I/Q sample encoding
    double            fm_deviation_hz;    // Peak deviation from mid-range (default 4.0e6 Hz)
    double            cfo_hz;             // Simulated VTX crystal frequency error (Hz)
    double            snr_db;             // AWGN SNR in dB (>= 100.0 = clean noiseless RF)
    double            multipath_gain;     // Two-ray echo relative amplitude (0.0 .. 0.8)
    double            multipath_delay_us; // Two-ray echo delay in microseconds (e.g. 0.35)
    double            preemphasis_us;     // Optional FM video pre-emphasis tau in us (0 = off)
    bool              invert_polarity;    // Invert FM frequency deviation polarity
    bool              enable_color;       // Modulate NTSC/PAL colorburst + QAM subcarrier
    bool              ntsc_pedestal;      // Add 7.5 IRE setup in NTSC mode
    sa_test_pattern_t pattern;            // Built-in pattern when custom NV12 frame is NULL
} sa_tx_config_t;

typedef struct sa_tx sa_tx_t;

void     sa_tx_config_default(sa_tx_config_t *cfg);
sa_tx_t *sa_tx_create(const sa_tx_config_t *cfg);
void     sa_tx_destroy(sa_tx_t *tx);

// Synthesize exactly one interlaced field of RF I/Q samples into out_iq_buf.
// If y_plane/uv_plane are NULL, renders the built-in procedural pattern for the current field.
// Returns the number of complex I/Q samples written (<= max_complex_samples).
size_t sa_tx_generate_field(
    sa_tx_t       *tx,
    void          *out_iq_buf,
    size_t         max_complex_samples,
    const uint8_t *y_plane,
    int            stride_y,
    const uint8_t *uv_plane,
    int            stride_uv
);

// Maximum complex samples needed for one field at the configured sample_rate
size_t sa_tx_max_field_samples(const sa_tx_t *tx);

// ============================================================================
// SIMD Color Conversion & Diagnostic Image Helpers (Scalar + ARM NEON)
// ============================================================================

void sa_nv12_to_bgra(
    const uint8_t *y_plane,  int stride_y,
    const uint8_t *uv_plane, int stride_uv,
    uint8_t       *bgra_out, int stride_bgra,
    int            width,    int height
);

void sa_bgra_to_nv12(
    const uint8_t *bgra_in,  int stride_bgra,
    uint8_t       *y_plane,  int stride_y,
    uint8_t       *uv_plane, int stride_uv,
    int            width,    int height
);

bool sa_write_ppm(
    const char    *path,
    const uint8_t *bgra,
    int            stride_bgra,
    int            width,
    int            height
);

// Returns true if compiled with ARM NEON intrinsics active
bool sa_has_neon(void);

#ifdef __cplusplus
}
#endif

#endif // SDR_ANALOG_H
