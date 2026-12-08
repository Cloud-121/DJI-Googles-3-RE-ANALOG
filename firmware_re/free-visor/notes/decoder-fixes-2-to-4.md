# Decoder fixes 2 to 4: interlace, vertical-interval lines, capture gaps (2026-12-07, evening)

Follow-up to `decoder-colour-fix.md` (fix 1 = colour killer). The patch `../decoder/colour-fix.patch` now contains all four fixes
for OpenDJI's `sdr/fm_cvbs_demod.c/.h` and `sdr/s2_sdr_daemon.c`. Status labels: SIM = proven in the offline simulator only,
AIR = seen on the goggles. Honest summary first: every fix below was proven in the simulator; on air the picture got better
step by step but is NOT yet clean, because of the capture-gap problem described in fix 3/4 (fix 4 had only its first on-air look).

## Why a transmitter that looks like a real camera exposed new problems
The first test signal was 262 progressive lines. Once the test transmitter was changed to real-camera timing (interlaced
262.5-line fields, 6/6/6 serrated vertical interval, 6.5 MHz audio; see `../transmitter/interlace-audio-design.md`), the decoder
showed faults that a real VTX would also cause. Rule used: fix each fault on the side that makes it, so a bought VTX works
without further goggle work; the transmitter is not allowed to "cheat" with oversized levels.

## Fix 2 (SIM): interlace field-2 relock, vertical-interval line blanking
- Field 2 of an interlaced signal has its H-syncs half a line off the decoder's line flywheel. The locked-mode phase gate
  rejected every one of them, the decoder free-ran and lost lock for about 250 lines (picture shifted/black). New: a relaxed
  accept window plus a short hold around the vertical interval (`vi_hold`/`vi_relax`).
- The frame buffer was never cleared, so rows not re-decoded kept old pixels, and a vertical-interval line landing in the
  picture was drawn (the junk at the top). New: lines whose sync/length does not look like an active line are blanked to black.
- Line-to-row map (measured in sim): after the vertical interval the line counter is field line - 3; first active line = row 0,
  field line 262 = row 239; both fields land on the same rows (no weave, fields are shown at field rate).
- 6.5 MHz audio at -25 dBc in the simulator did not need a fix (colour locks, luma ripple under 3 grey levels at 6.5 MHz
  bandwidth; 4.6 at 8 MHz). Test script: `sim/cases_fix2.sh` (4 pass/fail cases).

## Fix 3 (SIM, then AIR): reset the line count at each capture window
The daemon does not stream continuously: it captures 245,760 samples (16 ms, about 250 lines) and then spends an unknown time
(tens of ms) processing before the next capture. The demodulator kept counting lines across that gap, so every window was
drawn at a wrong phase: on air the bars started about 100 rows too low with a black band above. New function
`fm_cvbs_discontinuity()`, called by the daemon before each capture: the line counter is parked until the next V-sync, H-sync
is re-acquired at any phase, hold/cooldown state is cleared. Proven in sim with `capgap_ms` gaps (black or stale rows 0..48 per
field before). On air: with interlace and audio off, "NTSC CLR" and near full-screen correct bars (picture
`../captures/interlace_fix3_audio_off.png`), still with a few junk rows at the top and a seam band.

## Fix 4 (SIM; first look on air, not judged yet): re-phase H-sync after a capture gap, snap line count after V-sync
- Cause of the remaining whole-window failures (found by reading the code, then reproduced in sim): after the discontinuity the
  first H-sync edge was still gated by the phase test, and the 1.06-line flywheel wrap kept later edges out of phase, so sync
  was never re-acquired. New field `resync`: the first H-sync edge after a discontinuity is accepted unconditionally (no
  decode of the partial line, no unlocking).
- Row off-by-one: the first accepted H edge after the vertical interval got line 7 in a 262.5-line source but 6 in a steady
  262-line source. New field `vs_first`: the first H edge after a V-sync snaps the line counter to 7 (NTSC only; PAL untouched
  and not calibrated).
- Sim test `sim/junkrun.sh` (interlaced and progressive sources x capture gaps 5/20/40/60 ms, 360 fields): 33 junk windows
  before, 0 after. Reproduce it (about 2 minutes) after making the reference picture as the script header says.
- Built daemon (aarch64, command in `decoder-colour-fix.md`) has sha256
  `07e97d30d61aebf47d3bc3731ebb57b5af9d268f449529bf785bf71a29b88ea6`; building the patched OpenDJI tree with the unchanged
  `build.sh` daemon line reproduced exactly this hash.
- First on air look: `../captures/fix4_audio_off.png` (audio off) shows a recognisable colour picture but with junk rows and a
  displaced band, so the on-air picture is not clean yet; with audio -25 dBc `../captures/fix4_audio_m25dbc_moire.png`
  shows the moire of `interlace-audio-and-moire.md`. That was a single short run (5 snapshots per setting, received level
  jumping -33..-87 dBm between snapshots), so do not read it as a verdict for or against fix 4.

## Not done / open
- Windows that contain no V-sync at all (about 4 %) cannot be placed; their rows age to black.
- A decoder notch for the 6.5 MHz audio beat: not written; the moire cause is unproven (see the moire note).
- PAL path untested for all fixes. Real VTX untested.
- Daemon restarts lose the Sparrow2 hook: redo the bring-up after every daemon kill.

## Reproduce in the simulator
Apply the patch to an OpenDJI checkout, copy the patched `sdr/fm_cvbs_demod.c/.h` next to `sim/sim.c`, then
`gcc -O2 -I. -o sim_fix sim.c fm_cvbs_demod.c -lm; ./cases_fix2.sh ./sim_fix` (needs python3 with Pillow). The interlaced
frame sim, which uses the real transmitter generator: `sim/esp_il_run.sh` (numpy, matplotlib).
