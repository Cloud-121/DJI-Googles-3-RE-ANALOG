# Why the picture rolls (2026-12-07): false V-sync, not the ESP

Status: cause PROVEN in replay on 18 real run11 dumps (with video). Fix5 fixes the vertical placement in replay.
Colour "no worse than fix3" is NOT PROVEN (not run). On air NOT PROVEN. Binary not installed anywhere.

## 1. ESP vertical timing (measured from (local data) off_1 as reference)
- Vertical interval on air is exactly the designed 6 E / 6 B / 6 E / 12 blank lines: pre-EQ run 8.84-9.07 ms, broad run
  9.07-9.25, post-EQ 9.25-9.45, 12 blank lines to 10.22 ms. Whole VI from last bars line to first bars line = 1.44 ms = 22.6 lines
  (design 1.5 + 9 + 12 = 22.5). Pulse spacing 31.8 us (half line). Broad pulse width 26.9-27.3 us on all 18 usable dumps (NTSC 27.1).
  H line period 63.55 us (976 samples). So the pulse pattern is standard and consistent; the ESP is NOT the cause.
- Lines per field: 240 bars + 22.5 = 262.5 by block design (main.c comment, cycle-timed restarts). NOT measurable from the dumps: a
  16.0 ms window never holds two VIs (field is 16.68 ms). Open point: one needs a >17 ms capture to measure field period and
  odd/even alternation. By design all fields are identical and the H grid jumps half a line at each VI (as in NTSC).
- Side lead (RP2040/ESP composite generators: pico-extras scanvideo, PicoVGA, bitluni ESP32CompositeVideo, ESP_8_BIT, TVout):
  NOT read, no time left (context budget). From memory TVout/ESP_8_BIT send non-interlaced 262-line fields with 3 EQ / 3 broad /
  3 EQ lines, i.e. the same pattern as ours; nothing in the measured pattern suggests an ESP fix. No ESP change made, nothing flashed.
- Surprise in every dump (daemon-format dumps, any ESP setting): a receiver disturbance at a FIXED place, about 1.35-5.4 ms into the
  window: |I/Q| steps 230 -> 145 -> 230 -> 40 -> 230 and the demodulated swing doubles for the first ~1 ms of it. It covers ~24 % of
  each window (~58 lines). Cause unknown (gain steps of the radio/capture path?). Plots: scratch/rolling/w2.png.

## 2. Decoder: how it holds vertical position
fix3/fix4 take cur_line = 0 at the first "sync run >= 13.5 us" and cut off further V-syncs for 180 lines (11.4 ms). Each 16 ms window is
decoded alone (cur_line reset at each window), so the picture row of every line = lines since the LAST accepted V-sync in that window.
The disturbance above creates sync-level plateaus and fake broad-like runs INSIDE the window. That fake V-sync wins whenever it comes
before the real VI, and the 180-line cooldown then blocks the real one (real VI position moves 0.68 ms+gap per window, so it is
sometimes blocked, sometimes not). Result: the whole window's content sits 70-90 rows off, and which windows are off flips with the
window phase = the picture rolls up and down.
Replay (build: copy sim/replay.c + matching .c/.h into one dir; NOTE replay.c picks up sim/fm_cvbs_demod_fix.h first, so a fix3 build
from another dir must have its own header copy, otherwise fix3 silently decodes 0 H-syncs). Method: tools/replay/vs.c prints each
V-sync detection of a fresh window; tools/replay/truth.py finds the true broad pulses from the demodulated dump; tools/replay/evalv.py
scores every decoded line: placed row error vs truth (> 3 lines = wrong).

Vertical position error per window (true first broad pulse P, V = decoder V-syncs, all ms into window):
| dump | P | fix3 | fix4 | fix5 |
| m25_2 | 12.58 | V 4.3 -> 73 % lines wrong | 73 % | 12.6 -> 0 % |
| m25_3 | 13.87 | V 2.2 then 13.9 -> 73 % | 73 % | 0 % |
| off2_1 | 11.58 | V 5.4 -> 67 % | 67 % | 0 % |
| off2_0 | 7.97 | V 1.7 -> 90 % | 90 % | V 4.8 then 8.0 -> 21 % |
| m45_2 | 6.91 | ok | V 5.5 -> 66 % | 0 % |
| probe2 | 7.47 | ok | V 4.2 -> 74 % | 0 % |
| other 12 | | 0 % | 0 % | 0 % |
Summary over 18 dumps: mean wrongly placed lines fix3 16.8 %, fix4 24.6 %, fix5 1.1 %; windows with > 5 % wrong: fix3 4/18, fix4 6/18,
fix5 1/18. (fix4 is worse than fix3 here: its fix does not touch V validation.) off_3 (true V at 5.61, inside the disturbance) is found by
nobody in steady state windows (fix5 finds it in window 0 only).

## 3. Fix5 (sim/fm_cvbs_demod_fix5.c/.h = fix4 + three changes)
1. A V-sync needs a TRAIN: one broad pulse (>= 13.5 us low) after a previous broad pulse of 20-36 us whose start was 0.5 line (+-12 %)
   earlier. A lone long plateau never confirms. Own raw low-run tracker (the leaky H integrator merges serrations).
2. Confirmation comes half a line later, so vi_hold 5.6 -> 5.1 lines (same line count afterwards).
3. V cooldown 180 -> 20 lines (H-sync counts only run after the VI), so a false train cannot hide the real one.
Method credit (from memory of the projects, files not re-read): ld-decode (Simon Inns / happycube) classifies sync pulses as HSYNC / EQ /
VSYNC by width and finds a field start from a run of VSYNC pulses, not from one long pulse; hacktv and SDRangel ATV demod likewise
detect vertical sync from the broad-pulse run (SDRangel: integrates sync length). Comment in the code states this; no code copied.
Not done: SDRangel/hacktv/ld-decode source not opened, SlayMedia line_ok and FelipeCris IQ_FLAG_WAIT_ACTIVE not evaluated.

## 4. Binary
bin/s2_sdr_daemon.colourfix5 sha256 2d50d2ecd98f81976e3282fde19db5e8837b8cc09a84d786cf9d99e81e4ebbf2 (clang line of decoder-colour-fix.md,
build dir (local data) from sim/s2_sdr_daemon_fix.c + fix5). Not run on the goggles. Revert = do not install; goggles keep colourfix3.
Backup: bin/SHA256SUMS.bak-20261207c.

## NEXT STEPS
- Run sim/junkrun.sh / cases_fix2.sh (include fix5 headers) and a colour check (sim.c table.sh) on fix5: colour not yet compared. Cooldown 20 and
  the half-line delay may change the synthetic-sim row placement (first_active=20 offset): verify rows in sim/out reference.
- Remaining miss: V inside the disturbance (off_3, off2_0 first window). Idea: also confirm by field line count when two V's seen.
- Find the disturbance cause (it costs 24 % of every window regardless of V-sync).
- Capture a >17 ms window to measure field period / interlace alternation.

New: sim/fm_cvbs_demod_fix5.c/.h, tools/replay/{vs.c,truth.py,evalv.py,vt.py}.
tools/replay/*.py, vs.c - vertical-position measurement - kept; (local data) - plots and scratch builds - kept.
