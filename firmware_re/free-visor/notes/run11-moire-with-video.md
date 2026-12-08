# Run11: does the colour moire scale with the ESP 6.5 MHz audio level? (2026-12-07)

## Verdict
1. The dumps now really contain the ESP FM video: all 24 dumps show line-rate sync (autocorrelation peak at 976 samples = 63.54 us,
   normalised peak 0.91-0.975; the old run9 CW dumps had 0.02-0.06).
2. The ESP audio subcarrier is on air and does scale: in the FM-demodulated dumps the 6.5 MHz line stands (mid-gain dumps)
   off 3-8 dB, -45 dBc 10-14 dB, -25 dBc 30-31 dB, -15 dBc 39-43 dB over the neighbouring bins (about 1 dB per dB; the ESP setting took, each change was read back with `bars status`).
3. The 2.92 MHz beat (6.5 - 3.58) in the demodulated video does NOT scale. Absolute PSD at 2.92 MHz, mid-gain dumps: audio off -74.3/-73.7/-74.9/-74.8 dB,
   -45 -74.1/-73.3, -25 -73.8/-74.6/-73.7, -15 -73.9/-74.0 (all within +-1 dB). High-gain dumps: off -70.1/-69.0/-68.9, -45 -69.9, -25 -70.9/-71.3, -15 -70.8.
   The peak frequency jumps between 2.90 and 2.93 MHz = noise bins, not a line. So at the level of the goggles' FM demodulation the beat is not caused by the audio.
   => The earlier verdict "moire is not the ESP audio but later in the chain" is now supported WITH video (D23 closed for the RF/demod side).
   NOT tested: whether the goggles decoder (colourfix3) turns the visible 6.5 MHz line itself into stripes (aliasing/non-linear); the line is large (30-43 dB) at -25/-15 so that is the remaining candidate.
   Next step: feed these run11 dumps (off vs m25) through sim/replay.c and compare the pictures.

## Why run9 had only a carrier (found now)
After the watchdog reset the firmware boots with offset 16 MHz (LO 2776 + 16). `bars h2` then goes on air at offset 16 (nothing is received there, README line 34).
Run9 rows used `bars carrier`/`bars start` without ever checking `bars status`. Fix: after boot send `bars h2` ONCE, then `bars offset 0`, `bars gain 17`
(each restarts the loop), and read `bars status` (target 5584, offset 0.000, gain step 17, audio setting). No console wedge happened this run (one `bars h2`, one session, 6 audio changes).

## Method
- ESP reset: `esptool --chip esp32s3 -p /dev/ttyACM1 --after watchdog-reset chip-id` (no flash). One serial session (tools/run11_espctl.py, waits for the prompt, strips colour codes).
- Goggles: `adb shell pkill s2_sdr_daemon`; `s2_usb3_ctl bw 4`, `tune 095e` (carrier at DC), `iq ... 1e0000 00103100 04 ffff`. 4 dumps per setting, order off, -45, -25, -15, off again, -25 again (drift check). ESP stayed on air through the sequence (audio changes restart the loop).
- Goggles gain jumps between dumps as in run9 (three states: rms about 250, about 25, about 2 = gated; these gain classes are separate). So numbers are compared inside a gain class only (tools: high >100, mid 10-100; the gated dumps still have sync but are noise-level and are listed in meas.json only).
- Measures (tools/run11_meas.py, run11_audiosb.py, inline 6.5 line in meas.json "line65_db"): FM discriminator angle(x[n+1] conj x[n]), Welch 8192/16384 points; 2.92 beat = max PSD in 2.90-2.94 MHz (absolute dB and dB over median floor); 6.5 line = max PSD at 6.5 +-0.02 MHz over median at 6.5 +-(0.1..0.4) MHz.
- Caveat: the high-gain dumps show a 23-25 dB line at 6.5 MHz even with audio off (receiver overload spur), so the 6.5 MHz scaling is read from mid-gain dumps. IQ-side sidebands at +-6.5 MHz around the carrier were weak (0-9 dB) and are not used.
- Not done: a per-row stripe score on a rendered picture, and the decoder replay (see next step).

## Final state
ESP: stopped (`bars stop`), gain step 0, offset 0, amp 100, audio 1 -25 (readback confirmed). Goggles: s2_ap_bringup.py run, daemon restarted (pid 30236, md5 of /data/local/tmp/s2_sdr_daemon = colourfix3), `set-mode analog band D ch 7 freq 5584` appended.

- Reused: tools/replay/dem.py discriminator + line-lag idea (adapted: path argument, 900-1050 lag window, Welch beat measure); scratch run9d.py command/capture loop (adapted: one session, prompt wait, readback); notes/goggles-as-analyser.md command lines.
- New: run11_espctl.py, run11_cap.py, run11_meas.py, run11_audiosb.py (audio sidebands in the IQ, ended up unused). tools/iq_esp_quirks.py not changed (its PSD report was not needed for this question).
- tools/run11_espctl.py - ESP console session helper - kept
- tools/run11_cap.py - capture sequence with readback - kept
- tools/run11_meas.py - video check + 2.92 MHz beat - kept
- tools/run11_audiosb.py - IQ +-6.5 MHz sideband level - didn't work (weak/inconclusive, sidebands hide in the FM spectrum), kept for record
- captures/run11_iq/meas.json, capture.log - per-dump numbers and the ESP readbacks - kept
- (local data) - 24 sweep dumps (off_, m45_, m25_, m15_, off2_, m25b_ x 0-3) + probe*.bin - kept
