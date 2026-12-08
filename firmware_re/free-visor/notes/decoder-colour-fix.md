# Decoder colour fix (receiver side), 2026-12-07

Fixed decoder: `decoder/colour-fix.patch` in this repo (patch against OpenDJI `sdr/fm_cvbs_demod.c`, `fm_cvbs_demod.h`, `s2_sdr_daemon.c`). Proven in the simulator first, then ON AIR on 2026-12-07 19:17: "NTSC CLR", correct bar order (see README).

Later fixes (interlace, vertical-interval lines, capture gaps) are in `decoder-fixes-2-to-4.md`; the patch now contains all of them. This note describes fix 1 only, so its build hashes belong to that first version.

## Cause (proven in sim)
1. Fixed burst threshold amp2 > 0.011. A +-5 MHz radio at 8 MHz dev leaves amp2 ~0.0049 (ideal 0.0159) -> killer fires -> BW.
2. ACC gain clamp 3.8 (needs ~5.7 at that level); 3-tap video FIR also cuts 3.58 MHz by ~29% (ACC compensates it; left alone, it keeps luma sharp).
3. Bug: color_locked was never cleared when sync was lost -> noise-only showed CLR on 73% of chunks.

## Open decoders consulted (ideas only, no code copied; OpenDJI is MIT, so ld-decode GPL-3 / sdrangel GPL-3 could not be copied anyway)
- ld-decode field.py (GPL-3): median burst level over lines, below 0.2x median = colourless -> relative-to-measured, not absolute.
- TVP5150 / ADV7180 datasheets (from knowledge, not re-fetched this session): colour kill = burst amplitude vs. programmable threshold, with hysteresis and a lock count over several lines/fields -> hysteresis counter.
- sdrangel ATV demod, GNU Radio: burst-lock PLL style, no per-line kill logic to borrow; not read in detail (NOT checked this session).

## Changes (diff: sim/out/fix.diff for decoder, sim/out/fix_daemon.diff for daemon)
- Noise reference: burst window correlated at fsc -/+ 1.25 MHz (no burst there); line is good if amp2 > 0.0012 (floor, was 0.011) AND amp2 > 6 x noise power.
- Hysteresis (NTSC): +2 per good line, -1 per bad, on at score>=8, off at 0 (cap 16). Bad line while on: hold last burst phase + gain.
- ACC gain: noise power subtracted from amp2 first; clamp raised 3.8 -> 8.0.
- color_locked/ck_on cleared when hsync lock is lost (the 73% noise bug).
- New telemetry: burst_amp2_avg / burst_noise2_avg (EMA ~50 lines). Daemon: HUD gets " B<amp2*10000>" (e.g. B159 = 0.0159, ideal 40 IRE; B49 = the +-5MHz/8MHz case), and analog.status gets burst_amp2_e4=, burst_noise2_e4=, color_locked=. Ratio to 159 = how much colour the air chain loses.
- PAL path unchanged (old thresholds). GUARD-type additions: the 0.0012 floor, 6x noise ratio, gain cap 8.0, hysteresis; each is part of the fix, proven by sim below, not a backstop.

## Sim table (burst 40, bars, 6 fields; clr_frac = fraction of chunks showing CLR; before = original, after = fix). From sim/out/fix_table_{before,after}.txt
| SNR | radio +- MHz | dev 4 | dev 6 | dev 8 | dev 10 | burst amp2 (4/6/8/10) |
|---|---|---|---|---|---|---|
| 35 dB | 5 | CLR 0.99 -> CLR 0.98 | CLR 0.99 -> CLR 0.98 | BW 0.00 -> CLR 0.98 | BW 0.00 -> CLR 0.98 | 0.0158/0.0128/0.0049/0.0043 |
| 35 dB | 6.5 | CLR 0.99 -> CLR 0.98 | CLR 0.99 -> CLR 0.98 | CLR 0.99 -> CLR 0.98 | CLR 0.99 -> CLR 0.98 | 0.0162/0.0159/0.0159/0.0157 |
| 15 dB | 5 | CLR 0.85 -> CLR 0.98 | CLR 0.71 -> CLR 0.98 | BW 0.00 -> CLR 0.98 | BW 0.00 -> CLR 0.98 | 0.0174/0.0133/0.0051/0.0046 |
| 15 dB | 6.5 | CLR 0.86 -> CLR 0.98 | CLR 0.90 -> CLR 0.98 | CLR 0.95 -> CLR 0.98 | CLR 0.97 -> CLR 0.98 | 0.0179/0.0164/0.0162/0.0160 |

Negative tests (after fix): burst=0 SNR 35 -> BW (0.00); burst=0 SNR 15 -> BW (0.00); noise only -> BW (0.00, before 0.73 CLR). Each with hsync/field counts unchanged vs before.
Done-criterion: CLR for burst 40 at dev 6 and 8, radio +-5 -> met (0.98 both, SNR 35 and 15).
PNGs: sim/out/fix_*.png; side-by-side sim/out/fix_montage.png (top-left original BW at dev 8 +-5 MHz, top-right fixed colour). Note the montage was made before the last telemetry-only edit; tables were rerun after.
Not tested: real PAL, real hardware, burst below ~20 IRE, a real analog VTX (hsync jitter, real chroma phase noise).

## Build and deploy
In an OpenDJI checkout prepared as in `notes/reproduce.md`:
  cd OpenDJI && patch -p1 < /path/to/free-visor/decoder/colour-fix.patch && cd sdr && ./build.sh
(build.sh's daemon line: clang --target=aarch64-linux-gnu ... -o s2_sdr_daemon s2_sdr_daemon.c fm_cvbs_demod.c)
Sim with the fixed decoder: put the patched fm_cvbs_demod.c/.h next to sim/sim.c, then
  gcc -O2 -I. -o sim_fix sim.c fm_cvbs_demod.c -lm ; ./table.sh ./sim_fix fix

On the goggles: back up the stock daemon, push the fixed one, start as before:
  adb shell 'cp /data/local/tmp/s2_sdr_daemon /data/local/tmp/s2_sdr_daemon.stock'
  adb push sdr/s2_sdr_daemon /data/local/tmp/s2_sdr_daemon && adb shell chmod 755 /data/local/tmp/s2_sdr_daemon
  watch: adb shell cat /data/local/tmp/odji/analog.status  (new keys burst_amp2_e4, burst_noise2_e4, color_locked; HUD shows B<burst>)
IMPORTANT: killing the running daemon (pkill s2_sdr_daemon) loses the Sparrow2 AP hook; neither the stock nor the fixed
daemon restarts ("Sparrow2 AP hook ping failed") until the bring-up (`python3 sdr/s2_ap_bringup.py`) is run again.
Undo: copy s2_sdr_daemon.stock back.
`color_locked` in analog.status lags; trust the on-screen CLR.

