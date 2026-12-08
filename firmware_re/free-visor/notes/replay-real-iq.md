# Replay of real goggles I/Q through the decoder sim (2026-12-07)

## Headline (read first)
1. **The run9 "bars" dumps contain NO video.** Demodulated, every bars dump is a bare carrier: low-passed discriminator std 0.02-0.1 MHz (same as the carrier-only dumps; real bars would be MHz), no 15.7 kHz line (autocorrelation at 63.6 us equals the noise reference). So feeding them straight to the decoder gives 0 H-syncs (fix3) / 1-2 (fix4): `captures/replay/raw_*_fix{3,4}.log`. Cause not known: the ESP console wedged during run9 (results note item 1); probably `bars start` never left carrier mode or the ESP stopped modulating. This contradicts the brief ("raw I/Q of the ESP bars"); the dumps are still good real receiver recordings (gain, noise, CFO, DC, spurs). Proof: tools/replay/dem.py, hline.py logic (numbers in this note).
2. So the replay was done as **real-impairment replay**: ideal FM video phase (sim il=1, dev 6 MHz, clean) is multiplied onto each real dump: `out = (real - dc) * exp(j*phi_video) + dc` (tools/replay/inject.py). Everything the receiver does (gain steps, CFO, noise, spurs, DC, quantisation) is real; only the video is synthetic. Windows are fed like the daemon (whole 245,760-pair dump, slot by larger rms, DC = mean of 4096 strided samples, `rms_x10 >= 80` gate, `fm_cvbs_discontinuity()` before each window, strided process). Sequence per row: dump 0,1,2,0,1,2 (6 windows, video start offset 300000 samples apart); fix3 = commit d6cd080 source, fix4 = HEAD.
3. **It reproduces the on-air faults**: stale grey/BW block at the top, bars shifted down, junk bands (colour confetti rows), diagonal stripes with audio OFF. See `captures/replay/mont_t5584.png` (rows: ideal fix3, real fix3, ideal fix4, real fix4; windows 0,1,2) and `mont_flat.png`.

## What was measured (per dump, 3 captures per row)
Slot 0 always the active one. Clipping: **none** (fraction of |I|,|Q| >= 2040 is 0.0000 in every file); but the high-gain state peaks at 1850-1950 of 2048 (92-95 % of full scale).
- Receiver level state by capture: bars rows 3, 4, t5586: rms 6 / 1800 / 6; t5584: 220 / 1880 / 220; off row0: 85 / 2.4 / 84; row8 gain14: 1530 / 81 / 1530. The pattern is capture 0 = capture 2 and capture 1 different (20-50 dB apart).
- **Gain also jumps INSIDE one capture**, at the same place in every file (even row0 with no ESP): envelope steps at about sample 35k, 49k, 64k, 79k (2.3, 3.2, 4.2, 5.2 ms; 1 ms spacing). Example t5584_0 envelope 225 -> 150 (-3.5 dB) -> 232 (+3.8 dB) -> 42 (-14.8 dB) -> 233 (+14.8 dB). t5584_1: 1910 -> 1230 -> 1912. So a window holds a 1 ms block 15 dB weaker plus a 1 ms block 3.5 dB weaker. Steps are the stock radio's (see task 3). Scripts: tools/replay/fine.py, stats.py.
- Carrier offset (mean discriminator = carrier minus goggles LO): tune 5582: +1.7..+2.06 MHz (spur/PSD peak +1.653); tune 5584: -0.35 MHz (-0.43..-0.35); tune 5586: -2.35 (mean -2.66..-2.93). It is large but constant: the decoder tracks it as DC level; with t5584 (on-air tune) removing it changes nothing (replay `nocfo` = `real` in H-sync counts). **Hazard**: the daemon subtracts the complex mean as "DC"; a carrier within a few kHz of 0 Hz would be removed. Not the case here.
- 3.58 / 2.92 / 6.5 MHz lines in the demod of the dump itself: 220-state about 10-14 kHz rms (at floor, +2..3 dB); 1880-state 64 / 66 / 52 kHz rms (+12 / +11 / +4 dB over floor): ADC-near-full-scale products, about 20 dB under a colour burst. No video, no audio carrier visible (audio was "on" in row 4 but carrier-only anyway).

## Do the replayed pictures show the faults? Cause of each
Test = same injection with variants: `real`; `flat` (envelope divided out, 512-sample = gain steps removed, noise kept); `nocfo`. Metric: bad rows vs the ideal replay (captures/replay/*.log and cmp.py). Pictures real vs flat look the same (mont_flat.png).
| fault | in replay | cause (evidence) |
|---|---|---|
| windows with no picture / stale picture | yes. rows 3, 4, t5586: windows 0 and 2 (rms 6 counts = 55 x10 < 80) are **GATED by the daemon** (`rms_x10>=80`) so nothing is decoded and the previous picture stays; of the decoded windows only some reach 20 H-syncs (`cvbs_ok`). Only t5584 locks in all 6 windows. | receiver level state (goggles side). Weak state = SNR too low, not a decoder bug. Logs: inj/*_fix?.log, copied to captures/replay/. |
| stale grey/BW block at top, bars shifted down (fix4) | yes, fix4 real window 1 (montage row 4): a grey (colour-killer off) strip at the top left from an earlier window, bars start lower. | fix4 logic: it paints lines staged from a window with no colour lock and does not clear rows it did not redraw in this window (row ageing = 3 fields). Cold first window of fix4 never locks (even ideal: hsync +1, `ideal_fix4.log` w00), fix3 locks at once (`ideal_fix3.log`). So fix4 = decoder-side. Not a receiver fault. |
| junk bands (confetti rows), fix4 | yes, fix4 w1,w2,w4,w5 of t5584 (bad rows 66/17/65/13 vs 0 for fix3). **Identical in the `flat` variant** (gain steps removed) and absent with ideal carrier. | not caused by gain steps or CFO. Triggered by real noise/spurs + fix4's unconditional H-sync re-phase after the gap (decoder-side; hypothesis consistent with fix4's `82acf35` change, NOT proven by a code-level trace). fix3 shows only a thin 1-2 row band. |
| diagonal stripes, audio off | yes: hatching in all bars in real fix3/fix4 windows (and in `flat`), clean in ideal. Synthetic video has no audio, so this is not the 6.5 MHz carrier. | receiver chain noise/spur at the burst frequency: demod of the dump shows lines at 3.58 and 2.92 MHz (above) and moire noted earlier as goggles-chain (STATUS). NOT isolated to a single spur in this run (see next steps). |
Would a 6.5 MHz notch help? No evidence it would: the stripes appear with no 6.5 MHz content in the replay, and the real 6.5 MHz line in the demod is at the floor (14 kHz rms at 220-state). Not tested (not added, per the brief).

## Task 3: gain jumps and AGC
- Inside one capture AND between captures (above). Step times fixed relative to the capture start.
- Our code sets **no gain at all**: `grep -in "gain\|agc\|lna\|rssi"` in OpenDJI/sdr/s2_sdr_daemon.c, s2_sdr_agent.c, s2_ap_hook.c, s2_usb3_ctl.c finds only the daemon's own `h_gain` (H-sync count) and a 2 ms RSSI probe via CMD_SCAN_CH (daemon line 16); the hook (s2_ap_hook.c:726) only runs `run_iq_capture` on the RXDFE dump of the stock Sparrow2 radio. Receiver gain = stock radio firmware's AGC/scan scheduler (1 ms slots, fixed in the window).
- So a gain-fix would be on the goggles side, and a real analog VTX would meet the same jumps (the stock radio AGC would also be moved by its own scan). But the jumps by themselves are NOT what breaks fix3/fix4 pictures (`flat` = `real`); the level state mostly decides whether the daemon's gate (`rms>=8`) or the hsync count (>=20) lets a window through.

## Recommended next steps
1. Re-capture bars dumps that really contain video: confirm with `bars status` and with the demod std check (tools/replay/dem.py, expect MHz deviation) before saving. Replay then needs no injection.
2. Decoder (fix4, receiver side): do not draw staged lines from a window without lock/H-sync count; clear or age rows not redrawn; make the first window after init lock (fix3 does, fix4 does not); require a minimum H-sync count before the unconditional re-phase. Use `sim/replay.c` with `real` impairments as the test (bad rows must be 0 on t5584 sequences) before another air test. Until then keep fix3 on the goggles.
3. Do not touch gain; read it instead (the daemon already measures rms; log it per window) and show "gated" on screen when `rms<8`.
4. Isolate the stripes: inject only gaussian noise at the dump's SNR vs only the dump's DC/spur lines to see which makes the hatch.

## Reused / Adapted / New
- Reused: sim/il_gen.c + sim.c (`dump=`) to make the clean video; fm_cvbs_demod_fix.c/.h unchanged (fix3 from d6cd080, fix4 HEAD); daemon window logic copied from s2_sdr_daemon_fix.c process_iq_frame (lines 836-890); dump layout from tools/iq_esp_quirks.py.
- Adapted: injection idea from the daemon sim's CFO/harmonic stage (phase multiply).
- New: sim/replay.c; tools/replay/*.py, drive.sh. codefind found nothing similar.
- sim/replay.c - replay real dumps as daemon windows, saves canvas per window - kept
- tools/replay/inject.py - puts ideal video phase on a real dump - kept
- tools/replay/drive.sh - runs all bars sequences x variants x fix3/fix4 (needs scratch dirs (local data) with syn/il1_clean.iq, ideal.bin, replay_fix3/4) - kept
- tools/replay/stats.py fine.py cmp.py dem.py - per-dump level/step/CFO, picture diff, demod check - kept
- tools/replay/fix3_fm_cvbs_demod_fix.c.txt - fix3 source (d6cd080) used for the fix3 build - kept
- captures/replay/*.png, *.log, mont_*.png - pictures (320x180) and per-window H-sync/gate logs - kept
- direct replay of the raw bars dumps (no injection): worked mechanically but shows nothing (no video in the dumps) - didn't work: dumps are CW.
