# free-visor → djianalog port plan

Source: `firmware_re/free-visor/` (vendored 2026-12-08). Everything is MIT except
`transmitter/` + `sim/` (GPL-3.0-or-later). Patches target OpenDJI `sdr/`, which
our tree already carries as `firmware_re/OpenDJI/sdr/` (with local changes).

free-visor is the same project on the same firmware (`01.00.1600` / build 38460),
independently. It is ahead of us in specific, transferable places. This file
tracks what we port and in what order.

## Priority order

| # | Item | Where it lands | Status |
|---|---|---|---|
| 1 | **Colour killer fix** — relative-to-noise burst threshold + hysteresis + held reference | `fm_cvbs_demod.c` (fixed-grid path) | ✅ done |
| 2 | **On-radio FM demod** (`CMD_FM_DEMOD`=16) — FM demod on M7, 1.97 MB I/Q → ~163 KB baseband | `s2_ap_hook.c` + `s2_sdr_daemon.c` | ⬜ |
| 3 | **Capture-gap / discontinuity handling** (`fm_cvbs_discontinuity`, staged lines) | `fm_cvbs_demod.c` | ⬜ (fixed-grid already V-sync anchored; assess) |
| 4 | **Threaded demod + pre-send pipeline** (fixes 8/10/11) | `s2_sdr_daemon.c` | ⬜ |
| 5 | **gate-scan / set-gate / phase tracker** (objective RX-cycle measurement) | `s2_sdr_daemon.c` + hook | ⬜ (we have R32/W32 already) |
| 6 | **VBI blanking / interlace relock** (fixes 2–5) | `fm_cvbs_demod.c` | ⬜ (fixed-grid excludes VBI by construction) |
| 7 | **Test transmitter + simulator** | vendored as reference | ✅ vendored |

## Details

### 1. Colour killer (the fix that made them see CLR where we see BW)
Our fixed-grid decoder already has a colour path (`fm_cvbs_decode_fixed_grid`),
but its killer is **absolute**: `amp_n > 0.018 && amp_n < 0.400 && coh > 0.10`.
free-visor proved (sim + on-air) the stock decoder's fixed absolute threshold
fails on a real ±5 MHz radio chain (burst lands at ~0.4–1.0× ideal). Their fix:
- correlate the burst window off-frequency (fsc ∓ 1.25 MHz) → a **noise reference**;
- accept a line when `amp2 > K × nz2` (K=6) instead of an absolute level;
- **hysteresis** (+2 good / −1 bad, colour on at score ≥ 8, off at 0);
- hold the last good burst phase/gain across bad lines;
- clear colour lock on sync loss (their stock decoder held CLR on 73% of noise).

Ported into `fg_render_line`'s killer. Our field-coherent burst averaging
(parity-removed) is *better* than their per-line approach, so we keep it and
only replace the killer + add hysteresis + telemetry.

### 2. On-radio FM demod
Their `decoder/onradio-hook.patch` adds `CMD_FM_DEMOD` (16) to the hook: the M7
does the atan2 + FIR + DC removal, sends int8 baseband (64 counts/rad) instead
of raw I/Q. Reply = 16-byte info `{rms2, rms3, slot, nA}` + segment A + segment B.
Daemon side: `fm_cvbs_process_bb8()` feeds it to the decoder. 10.37 seq/s vs 6.00
raw. Their full review (`notes/onradio-demod.md`) lists 12 defects in the SlayMedia
origin they ported from — we inherit the corrected version.

We already have `CMD_IQ_STREAM_I8` (decim 2, 7.68 MSPS int8 I/Q) which is a
different (weaker) transport win: it still needs host-side FM demod. On-radio
demod removes the host FM demod *and* shrinks the transfer ~10×.

### 3–6. Gap / threading / gate / VBI
Assess against our fixed-grid architecture (already V-sync anchored, already
excludes VBI lines, already has `hold 1/0` + R32/W32 + state-6 gate patch).
Threading is the riskiest (their fix7 async-URB attempt took the goggles off adb
for 15 min); port only with the `clone()` worker approach (fix8), not async URBs.
