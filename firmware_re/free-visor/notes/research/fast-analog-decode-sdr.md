# How open-source receivers decode analog FM video fast on small CPUs (general SDR world)
Angles used: GitHub API search (repos, trees, raw files), Google Patents via WebSearch. NOT done: Chinese-language/J-STAGE sources, theses (none found by repo search; no paper read), hacktv source (TX only, not opened).

## HONEST HEADLINE
No project found that does NEON-tuned analog video RX on an ARM CPU. Most are PC-class (numba, Rust, GNU Radio) or FPGA. The fast-ARM tricks below are therefore a mix of what these projects do and standard practice. The closest project to OUR problem (gapped I/Q "islands" -> picture) is the FPGA one at rank 1.

## RANKED FINDS

### 1. ewener-daniil131/fpga-fpv-receiver (MIT) - README + docs/engineering-log.md read in part; ntsc_sync_dpll.v header and gap handling read (352 lines, not all)
HackRF over USB host into FPGA; I/Q arrives as islands of 8192 samples with real time missing between them - the same situation as our 16 ms windows. Tricks:
- Demod = conj(z[n]*conj(z[n-1])) then CORDIC atan2 (10 stages). No filtering before demod at 8-20 MS/s.
- Sync slicer level = midpoint of two MEASURED levels (sync tip, back porch). Back-porch window is armed by the sync pulse's own trailing edge, not by loop phase (a loop-phase window slips into picture, level rises, loop never recovers). Their old "fast attack, slow leak" tip tracker sliced inside dark picture: line jitter 154 samples -> 0.20 after fix. CHECK OUR sync_thr / sync_level tracker for this exact failure.
- Line-locked NCO with a LEARNED period (integrator, KI shift 12, +-1.6% clamp) plus proportional phase nudge (KP shift 3); each sync pulse nudges phase, never resets it. Noise averages out; real line period (1269-1272 vs nominal 1271) is learned. Bug note: a dropped NCO increment on correction cycles biased the loop by KP samples and dropped lock every LOSS_N lines.
- Vertical lock by integrating sync over one line (not measuring one serration). LOSS_N=8 missed lines to drop lock.
- Their stream_gap input RESETS lock and period on a hole (contrast: for us, if gaps are short and the period is known, DON'T reset - keep period, and only re-find phase; that is a design choice to test).
- Output via elastic line FIFO + genlock instead of a frame buffer.
- Test bench tb_sync_dpll.v can punch gaps every 8192 samples (-DGAPEVERY): copy the idea for our sim (--gap-every/--gap-len).
Verdict: BORROW the algorithm (slicer from measured levels, trailing-edge-armed porch window, learned period, line-integrated vsync). Port from Verilog to C ~100 lines. File: fpga_ulpi_test/src/ntsc_sync_dpll.v, tools/sync_model.py (Python reference model of same arithmetic - port from that). MIT.

### 2. isaacbentley/fpv-drone-analog-rs (GPL-3.0-or-later) - DESIGN.md sec 9, 12 read; demod.rs read in part
Pure Rust FPV decode, luma only. Tricks:
- Quadrature discriminator arg(z[n]*conj(z[n-1])). Authors tried fast_math::atan2 and went back to exact atan2 (precision near +-pi hurts picture) - warning for LUT/poly atan: check the wrap region.
- Luma only: colour dropped on purpose (burst-phase recovery is a big extra pipeline); subcarrier notch used for dot-crawl. = "skip chroma".
- De-emphasis applied ONCE stream-side right after demod, into a persistent buffer; the frame builder re-reads the unconsumed tail and advances a cursor. = buffer design for windowed capture.
- Matched-filter H-sync (correlate with zero-mean sync template; exact integer phase), fallback robust tip-centre search.
- OLS line-locked clock: least-squares fit of line period over all sync positions of a field, then drop points with residual > 3x MAD and refit (Domesday86-style TBC). Good for recovering line position across our gaps: fit across windows rather than lock within one.
- Smoothed AGC from per-line tip/porch (alpha 0.2, gain clamp 0.25-4x). Searching a full line width at the anchor so row-0 locks (NTSC nominal period error pitfall, sec 9.1).
- VBI parse: pulses classified by width (equalising/broad/H); field parity.
Verdict: BORROW ideas (OLS period fit, matched sync, full-line anchor search, tail-cursor buffer). Code is GPL-3: copying into a private project is fine, keep credit/SPDX; if we ever publish, GPL applies. Files: src/video.rs (FrameReconstructor), src/vbi.rs, src/demod.rs, src/timing.rs.

### 3. happycube/ld-decode (GPL-3.0) - dsp.py and pulses.py read in part
- dsp.py scale(buf,begin,end,tgtlen): per-line resample to a fixed pixel count with 4-point Catmull-Rom cubic - this is the cheap line-locked resampler (one line start/end -> fixed width; no global clock). Even cheaper for us: linear interpolation (SDRangel/ours) since picture is only displayed 640x360.
- dsp.py scale_positions/build_kaiser_lut: 256-phase x 16-tap float32 windowed-sinc table (16 KiB, sits in L1), linear interp between rows. Pattern for a NEON-friendly resampler if cubic is not enough.
- pulses.py findpulses_numba_raw: sync = threshold-crossing state machine, 2 states, pulse length range filter (min/max synclen). Simple and O(N) - what our sync_run counter already does.
- Everything is numba-jit; offline, not real-time on ARM. Nothing here is flywheel-like in real time.
Verdict: BORROW scale() cubic and the Kaiser LUT idea only. Not a source of real-time tricks.

### 4. f4exb/sdrangel plugins/channelrx/demodatv/atvdemodsink.cpp (GPL-3.0) - ~100 of 747 lines read
Real-time ATV demod on x86/ARM (SDRangel runs on Pi). Tricks seen:
- FM3 mode: phaseDiscriminatorDelta (phase delta, no per-sample sqrt for FM mode; sqrt only for AM/AGC meter).
- Sync sliced after a moving-average filter (m_syncFilter ring + running sum, O(1)/sample) that removes colour subcarrier "as a TV's sync separator does" - cheaper than a biquad.
- AGC from min/max extrema over TWO full images, applied slowly.
- Line = fixed samples-per-line with sub-sample fractional offset (m_sampleOffsetFrac) and hSyncShift correction; no per-line resample; picture pixel = decimation by m_pixelStep.
- Colour decoded a whole line at a time, only when enabled. Hsync crop % of line empirical.
Verdict: BORROW the O(1) sliding-sum sync filter and "phase delta without sqrt/ atan lookups". Snippet-level read.

### 5. Twotoz/C5VRX (GPL-3.0) docs/FINDINGS.md - grep only
ESP32-C5 receiver using WBFM via phase difference in a BitScrambler. Their SYNC FLYWHEEL was tried and REMOVED (2026-10-25): operator saw extreme desyncs/rolling picture and no range gain. Lesson: a flywheel that free-runs through loss must re-acquire fast and must not hold a stale phase; keep ours bounded (few lines) and prefer re-locking on first good H-sync. Related repos (names only, not read): zubon2003/fpv-band-monitor-c5 (MIT), xxxcrayon/esp32-fpv-receiver (GPL-3), isaacbentley/fpv-viewer-rs (GPL-3), adiyabat0325/usrp-fpv-video-receiver (GNU Radio, no sync - nothing to borrow). AndriiShramko/shramko-analog-fpv-link (AGPL) targets Goggles 3: belongs to the other helper.

### 6. Expired patents (titles/abstract level via search only; expiry status is Google's assumption, verify)
US5181115A (digital PLL / digital sync separator, stable against non-line-periodic pulses), US4860090A (line-locked clock, switched clock), US5574406A (PLL with error measurement in alternate periods), US6317161B1 (horizontal PLL for video decoder, pixel-count sync test), US5189515A (sync separator), US6169581B1. Not opened. Verdict: likely nothing beyond rank 1's DPLL; US5181115A is the one worth opening if rank 1 is not enough. No patent named "flywheel" found.
hacktv (fsphil, GPL-2): transmit only; not opened, no RX tricks expected. No theses found.

## TRICK CHECKLIST
- Continuous vs windowed: nobody does windowed well by magic. The two that face gaps (rank 1, rank 2) keep the period/phase model across gaps (rank 2: persistent buffer + cursor; rank 1: resets on gap but re-locks inside 1-2 lines). Our 2-4 fps on 16 ms windows is likely sync-search cost + too few lines per window, not demod cost: one 16 ms window = ~250 lines (NTSC) ~ one field = 262; only ~1 field per window max.
- Decimate before demod: the FPGA and Rust projects demod at full rate; none decimate first. For us: channel filter + decimate to ~2x video bandwidth before atan would cut per-sample cost 2-3x - standard practice, not verified in these repos.
- atan: exact atan2 in rank 2 (they warn approximations hurt near +-pi); FPGA uses CORDIC. For NEON: use a polynomial atan2 with range reduction, test around +-pi. volk's volk_32fc_s32f_atan2_32f has NEON kernels (GPL-3; not opened, from memory - verify).
- Skip chroma: rank 2 does luma only; SDRangel decodes colour per line only if enabled.
- Cheap line-locked resample: rank 3 scale() (cubic per line) or SDRangel fixed pixel step with fractional offset.
- Flywheel: rank 1 NCO with learned period; rank 5 warns against stale free-run.

## WHAT I WOULD TRY FIRST (for the lead)
1. Profile our decoder per stage on the A-core before borrowing anything.
2. Port rank-1 slicer + learned-period NCO, and test with their gap-punching idea in sim/replay.c.
3. Add OLS period fit across windows (rank 2) so each 16 ms window lands in the right place.

Reused/Adapted/New: all findings are pointers to others' code; nothing new written.
Files made:
Privacy: no leak noted.
