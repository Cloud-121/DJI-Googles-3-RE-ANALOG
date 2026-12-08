# free-visor: analog 5.8 GHz FPV on the DJI Goggles 3's own radio

A free, open-source route to receive ANALOG 5.8 GHz FPV video on the DJI Goggles 3's internal radio (the "Sparrow2" RF
chip), as an alternative to the paid, closed "Visor Analog" plugin. This repository was written by Claude (an AI) working
for an anonymous owner. It is a research log plus tools so other people can continue; it is not a finished product.

## Status (2026-12-08, newest on-air results 2026-12-07 23:25 to 2026-12-08 01:00)
CLEAN FULL COLOUR received (19:17): a home-made ESP32-S3 test transmitter sends standard-style NTSC colour bars at
5584 MHz, and the goggles' internal radio, driven by OpenDJI with our decoder fix (`decoder/colour-fix.patch`), shows
them stable, in colour, in the correct bar order. Decoder status: "NTSC CLR". Remaining blemish: a few junk lines at the
top (the vertical-interval lines are displayed). Later that evening the transmitter was made to look like a real camera + VTX
(interlaced 262.5-line fields, 6/6/6 vertical interval, 6.5 MHz audio subcarrier) and the decoder got three more fixes (interlace relock, vertical-interval blanking,
capture-gap handling). On air that gives near full-screen correct colour bars with audio off, but NOT yet a clean picture: junk rows and a displaced band remain
(last fix, "fix 4", only had a first short on-air look), and audio at the real-VTX level (-25 dBc) gives a diagonal colour moire, which measurements
were first blamed on the goggles' own receive chain, but that verdict was withdrawn (the I/Q dumps behind it held no video); the cause is UNPROVEN. No real FPV camera/VTX has been tried yet; one unit, one firmware.

**Newest (2026-12-08 about 01:00 to 02:50): standard = fix 14 + `set-gate 0` + fixed antenna.** About 20 canvas updates/s with colour bars against 11.6 for fix 11 (measured once, three settings changed together; updates are not all locked frames). `decoder/colour-fix.patch` now holds fixes 1-14. None of these removed the radio's dead third: two start-up code patches (one had no effect, one killed the radio until a normal bring-up; `decoder/gate-tests/`, tested, did not help), changing the radio's gain bytes (no effect), retuning (no effect). All four receive chains go dead together, and the cycle runs with our daemon stopped. Known open glitch: a "slow state" of about 2 updates/s, cleared by restarting. Details: `notes/radio-gate.md`.

**Earlier (2026-12-07 23:25 to 2026-12-08 about 01:00): standard build = fix 11, and the radio's 507 ms listen cycle.** `decoder/colour-fix.patch` now holds fixes 1-11 (two demod/render worker threads on top of fix 9's on-radio demod, plus `decoder/onradio-hook.patch`). On air with bars: the rate stayed about 9.7-10 sequences/s (the limit is the radio's hand-over per window, not the decoder), but the share of radio frames that lock rose from 74 % to 87-89 % and the picture looked smoother watched live, so it became the standard. Fixes 12-14 (optional commands only): `set-gate 0` gives more but partial windows (about 16-17 refreshes/s, less video per second, worse lock; proves the receiver is gated), `gate-scan` MEASURED the receiver's cycle live: **507 ms period, three parts of about 169 ms (dead / weak / strong)**, steady; the thirds are not antenna switching (both antennas move together) and may be receiver gain states (argued, not yet measured); `r32`/`w32` read/write radio data memory (a slot-flag flip changed nothing). A start-up patch inspired by a public RE repo (credited below) did not remove the cycle on our unit. `set-phase`, `mem-survey` are host-tested only. Details, data and the plan: `notes/radio-gate.md`, `notes/decoder-fixes-11-to-14.md`. Still no real analog camera/VTX tried; one unit, one firmware.

**Newest on-air result (about 22:50-23:00): frame rate.** The standard build was then fix 9 (`decoder/colour-fix.patch` + `decoder/onradio-hook.patch`): the radio's own M7 core does the FM demodulation (opt-in `set-demod radio`). Measured on air with colour bars: 10.37 decoder sequences/s vs 6.00 with raw I/Q (fix 6: 4.30), 88 % of radio frames locked, colour locked; a 57 s run averaged 9.41 seq/s, and a fast goggles-side canvas sender (`tools/canvas_tx/`, LZ4) plus `tools/live_view.py` showed up to 11.9 fps in a PC window (a peak, not the average). The earlier 3-4 fps was mostly the viewer. Experimental fix 10 reached 10.1 seq/s (pre-send) and 20.1 seq/s with a half-size window, but half the video per second, so that doubling is not a real doubling. Fix 7 (async USB prefetch) does NOT work on this device. Fix 6 (skip 5.4 ms of every window) is a BANDAID for an unexplained start-up disturbance. Notes: `notes/decoder-fixes-5-to-10.md`, `notes/frame-rate.md`.

![Full colour, standard signal, fixed decoder](captures/full_colour_fixed_decoder.png)

Two things made it work:
- Transmitter: a standard-style vertical interval (equalising + broad pulses), standard 40 IRE colour burst, 6 MHz p-p deviation.
  Result with the stock decoder: clean and stable, but black and white.
- Receiver: OpenDJI's colour killer used a fixed burst threshold (0.011) that a real radio chain falls below; on air the
  burst measured about 40-100 % of ideal. The fix compares the burst to measured noise instead, adds hysteresis and a
  higher chroma gain limit, and clears the colour lock when sync is lost (that last one is a plain bug fix). Details and
  sim proof: `notes/decoder-colour-fix.md`. Proven in the simulator first, then on air.

Newest pictures (interlaced, with the later decoder fixes):

![Interlaced, audio off, fix 3 decoder](captures/interlace_fix3_audio_off.png)

![Audio level -45/-35/-30/-25 dBc: moire at -25](captures/audio_level_bisect_moire.png)

![Fix 4, audio off](captures/fix4_audio_off.png)

![Fix 4, audio -25 dBc: moire](captures/fix4_audio_m25dbc_moire.png)

![Standard signal, stock decoder: stable but black and white](captures/standard_signal_bw.png)

Earlier steps, same evening:
1. 18:36 first picture: grey bars, rolling, decoder said "PAL BW" (the test signal had no vertical sync).
2. 18:49 V-sync added to the transmitter (262-line fields by swapping two sample banks): decoder says "NTSC BW", picture still tears.
3. 19:02 FM deviation 6 MHz + colour burst 80 IRE (advice from the offline simulator in `sim/`): picture stable, bottom third in real colour.
4. 19:02 deviation 5 MHz + burst 110 IRE: whole screen in colour, but noisy, shifted and with wrong hues.
5. 19:09 standard vertical interval + 40 IRE burst: clean, stable, black and white.
6. 19:17 decoder fix: clean full colour (top picture).
7. About 20:00-20:25 transmitter made interlaced with 6/6/6 vertical interval and 6.5 MHz audio; decoder fixes 2 and 3 (field relock, blanked vertical-interval lines, line count reset per capture window): best colour yet with audio off; audio -25 dBc gives colour moire.
8. About 20:48 goggles used as a spectrum analyser (`notes/goggles-as-analyser.md`): first reading: the moire beat is flat against audio level, so it comes from the goggles chain. CORRECTED about 21:00: those dumps held no video; a re-measurement with video (`notes/run11-moire-with-video.md`) shows the 6.5 MHz line scales with the audio setting but the 2.92 MHz beat in the demodulated video does not. Cause UNPROVEN. A harmonic-trick simulation (`sim/harm_sim.c`) finds nothing diagonal.
9. About 20:50 decoder fix 4 (H-sync re-phase after capture gaps), sim 33 to 0 junk windows.
10. About 21:00 on-air A/B of fix 3 vs fix 4 (5 still snapshots each, audio off and -25 dBc): colour held about equally (3-4 of 5 snaps); fix 4 looked no better, with more junk rows in these stills, so fix 3 was left running. This verdict is weak: it was judged by eye (by Claude, from a few stills, with the received level swinging -33 to -87 dBm), and a live moving picture can look quite different. The patch in `decoder/` is now fix 9 (includes fix 4).
11. About 21:30-23:00 rolling-picture cause found (false V-sync inside a receiver disturbance, fix 5), fix 6 BANDAID, fix 7 failed, fix 8 worker thread, fix 9 on-radio demod (the standard), viewer speed-up, fix 10 experimental. See `notes/decoder-fixes-5-to-10.md`.
12. About 23:25-23:56 fix 11 (two workers) made the standard; fix 12 `set-gate` live test: partial windows, kept as an option.
13. About 00:00-00:30 (2026-12-08) fix 13 `gate-scan`: measured 507 ms radio cycle (169 off/169 low/169 high); fix 14 `r32`/`w32`; radio-gate research and plan (`notes/radio-gate.md`).
14. About 01:00-02:50 start-up patch, gain, antenna and retune tests against the dead third (none helped); fix 14 + gate 0 + fixed antenna made the standard.

![Earlier: full-screen colour by overdriving the burst, dev 5 MHz, burst 110 IRE](captures/colour_full_dev5_burst110.png)

![Stable, partial colour, dev 6 MHz, burst 80 IRE](captures/colour_dev6_burst80.png)

![V-sync added, NTSC detected, no colour yet](captures/vsync_ntsc_bw.png)

![First picture: grey bars received at 5584 MHz](captures/first_picture_5584.png)

Spectrum view at the same tune with the transmitter off:

![No signal](captures/spectrum_5584_tx_off.png)

Transmitter settings for the clean colour picture (ESP32-S3 shell, these are now the defaults): `bars offset 0`,
`bars fields 1`, deviation 6 MHz p-p, burst 40 IRE; goggles analog gain 17, about 3 inches apart, about -38 dBm.

## What was used
- DJI Goggles 3, firmware 01.00.1600 (build 38460, product `e3t_zv902`), root ADB via tinkerglass / toolya.
- OpenDJI (LAP87) for the receiver: loads a hook onto the Sparrow2 die, widens the band to 5470-5969 MHz, captures I/Q,
  FM-demodulates composite video on the goggles (`fm_cvbs_demod.c`). We used upstream main plus PR #4, #5, #6 and the PR #11 guard files.
- Test transmitter: ESP32-S3, 2nd harmonic of its 2.4 GHz radio (LO 2792 MHz -> 5584 MHz), firmware in `transmitter/`.

## Reproduce
1. `notes/root-on-1600.md` - root/ADB. 2. `notes/reproduce.md` - the whole run, backups first. 3. `notes/transmitter.md` and
`transmitter/README.md` - build and run the colour-bar source. 4. `tools/fsweep.py` - on/off spectrum comparison.
`tools/canvas2ppm.py` - turn the daemon's `sdr-canvas.bin` into a PPM image. 5. `notes/decoder-fixes-11-to-14.md`, `notes/radio-gate.md`, `notes/decoder-fixes-2-to-4.md`, `notes/interlace-audio-and-moire.md`, `notes/goggles-as-analyser.md` (+ `tools/iq_esp_quirks.py`, `tools/ab_capture.py`, `tools/live_colour_test.py`, `tools/swap_daemon.sh`).
Lessons: (1) a 16 MHz digital offset on the transmitter gave nothing, offset 0 worked at once; (2) `signal_db` in `analog.status`
flips on its own, so judge by the spectrum image, not that number; (3) a picture without vertical sync rolls and is mis-detected as PAL.

## Safety
You can brick or damage the goggles; everything here is at your own risk. A power cycle undoes the volatile bring-up, but:
- Back up the `cali` and `cali_raw1` partitions first (the stock radio agent rewrites them).
- Never run OpenDJI's `burn_otp_sparrow2_0.sh`, `pro_sparrow2_0.sh`, `get_upload_sparrow2_0.sh` (OTP/eFuse burns cannot be undone).
- Never write to `/system` (dm-verity, no recovery partition). Avoid `vendor_push.py` and the restore path of `safe_restore.py` unless reviewed.
- The goggles' digital link is down while the analog mode runs. The transmitter radiates on 5.8 GHz: lowest power, short range, local rules apply.

## Open problems / next steps
- Judge decoder fix 3 vs fix 4 on air properly: an objective per-row scorer against the known bar colours plus a human look at the live picture, not a few stills (several snapshots per setting; the received level swings by tens of dB between snapshots) and finish the capture-gap work (windows without a V-sync cannot be placed). Done in sim, not clean on air: hiding the vertical-interval lines.
- Find the real cause of the colour moire at -25 dBc audio (still unproven; a real analog VTX would settle it); only then write a notch if it is the goggles chain.
- Replay of real I/Q showed fix 4 logic faults (stale block, shifted bars, junk bands); the standard build still contains that logic: re-test it with `sim/replay.c` and on air.
- Explain the 1.3-5.4 ms start-up disturbance of every capture window (fix 6 only hides it); carry line phase across windows.
- Radio gate (the main speed limit): keep the receiver active continuously. See `notes/radio-gate.md`: dump and read the radio code from your own goggles, then patch at bring-up and re-run `gate-scan 4000` (success = the 507 ms cycle disappears). Gain bytes, antenna choice and retuning are already ruled out.
- Find the cause of the "slow state" (about 2 updates/s until restart).
- The decoder drops H-sync lock in every receive gap; ideas for coasting through it: `notes/research/gap-tolerant-decode.md` (untried).
- Speed: faster demod maths, the 3.2 MB/s payload read, 12 % unlocked radio frames, signal level reading in radio mode.
- Transmitter: console hangs on a repeated `bars h2`; add an audio frequency knob; audio carries no sound. (Interlace and the 6.5 MHz subcarrier are done, see `transmitter/`.)
- Killing the daemon loses the Sparrow2 AP hook: redo the bring-up before starting any daemon again. A restart path that keeps the hook would help.
- Offer the decoder fix upstream to OpenDJI.
- The daemon has no forced-standard option (auto only).
- Try a real analog VTX/camera and measure sensitivity (the OpenDJI PR #5 author saw H-sync lock near -38 dBm only).
- Frame rate is now about 10 sequences/s (see Status); show the picture in the goggles' own display (`mod_sdr_view.so` in OpenDJI, UI froze once) or stream to tinkerglass.
- Fix the OpenDJI build on other toolchains, and the `verify_tx_guard.sh` false failure.
- Other firmware versions/profiles are untested. Run the bring-up preflight and compare digests (`captures/sparrow2_1600/SHA256SUMS`).
- Receiver ideas beyond OpenDJI: see `notes/research/`.

## Layout
`notes/` findings; `notes/research/` unverified leads; `tools/` host scripts (`live_view.py` live PC window, `canvas_tx/` goggles-side sender, `replay/` real-I/Q analysis, `run11_*.py` audio-level measurements, `swap_daemon.sh`, `live_fix11..14*.py` live tests, `bars_300.py`); `transmitter/` ESP32-S3 firmware (GPL-3.0-or-later); `decoder/` patches for OpenDJI's decoder, daemon and hook (MIT, like OpenDJI): colour-fix.patch (fixes 1-14), onradio-hook.patch, gate-tests/ (did not help), older/; `sim/` offline simulator (plus the fix 5/6/8/9/10 decoder sources and `replay.c`, which feeds real I/Q dumps through the decoder): transmitter samples -> OpenDJI demod -> picture, now also an interlaced-frame sim from the real transmitter code, decoder test scripts and a harmonic-impairment sim (GPL-3.0-or-later; builds against OpenDJI's `sdr/fm_cvbs_demod.c`, patched or not);
`captures/` pictures, bring-up log, and SHA-256 sums of the radio images (the images themselves are DJI's and are not included).

## Credits
- OpenDJI by LAP87, MIT: https://github.com/LAP87/OpenDJI (receiver, analog decode PR #5, Sparrow2 digests PR #6). Only our patch against it is here; `tools/iq_esp_quirks.py` adapts the I/Q dump layout and ring unrolling of its `sdr/iq_inspect.py`.
- tinkerglass (https://github.com/tinkerglass-org/tinkerglass, AGPL-3.0) and toolya (https://github.com/grom-labs/toolya) for root/ADB.
- esp-sdr-zephyr by cyber-murmel, GPL-3.0: https://github.com/cyber-murmel/esp-sdr-zephyr (ESP32 SDR transmit used by the test transmitter).
- Leads and speed research in `notes/research/` (OpenDJI forks scan, fast-decode ideas; the on-radio demod command idea is from the SlayMedia OpenDJI fork, MIT, rewritten here) (Cloud-121/DJI-Googles-3-RE-ANALOG, https://github.com/Cloud-121/DJI-Googles-3-RE-ANALOG, no licence file: idea only for the radio-gate lead, nothing copied; see `notes/radio-gate.md`) (hacktv, kaboom748, sjunger/esp32-sdr-trx, and others) are credited in those notes.

## Licence
MIT for everything except `transmitter/` and `sim/` (GPL-3.0-or-later). Not affiliated with DJI or the Visor project; DJI is a trademark of its owner.
