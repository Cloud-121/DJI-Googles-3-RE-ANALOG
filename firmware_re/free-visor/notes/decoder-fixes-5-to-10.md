# Decoder fixes 5 to 10 and the frame-rate work (2026-12-07, late evening)

Labels: ON AIR = measured on the goggles with the ESP32-S3 test transmitter sending bars; REPLAY = real I/Q dumps through
`sim/replay.c`; OFFLINE = built/compiled only. The patch `decoder/colour-fix.patch` = fixes 1-9 (the standard build);
`decoder/onradio-hook.patch` = the radio-side half of fix 9; `decoder/experimental-fix10.patch` = fix 10 on top.

| fix | what | status |
|---|---|---|
| 5 | V-sync needs a TRAIN of broad pulses, not one long low run; confirmation half a line later; V cooldown 180 -> 20 lines. Cause of rolling: a fake V-sync inside a receiver disturbance (`rolling-cause.md`) | REPLAY: wrong-placed lines fell (fix3 4/18 windows with a false V, fix5 1/18). Not shown clearly on air |
| 6 | BANDAID: skip the first 5.4 ms of every capture window | REPLAY only for placement; part of the standard build; see below |
| 7 | async USB prefetch (overlap USB with demod) | NEGATIVE RESULT, does not work on this device |
| 8 | demod + render in a worker thread (double-buffered I/Q), USB side unchanged | ON AIR 128-132 ms/window vs 136-146 (spectrum mode); on bars it is the base of fix 9 |
| 9 | opt-in on-radio FM demod: the Sparrow2's M7 core computes the FM discriminator and returns 8-bit samples (`set-demod radio`), falls back to raw I/Q by itself | ON AIR: 10.37 seq/s vs 6.00 raw (fix 6: 4.30), 88 % of radio frames locked, colour locked. THE STANDARD |
| 10 | pre-send the next request, no radio sleep, optional shorter window (`set-presend`, `set-sleep`, `set-window`) | partly ON AIR, EXPERIMENTAL (patch layered on fix 9) |

## Fix 6 is a BANDAID
Symptom: every 16 ms I/Q window has a disturbance at a FIXED place, 1.3-5.4 ms after the start of the buffer (second antenna slot
copies the first one only inside 1.30-5.30 ms; the first slot dips to about 20 % of the noise floor at 4.35-5.30 ms). It is also
there with the transmitter off, so it is not the signal. Real cause unknown (most likely a receiver/DMA start-up transient; a
longer capture would tell). Workaround: the daemon drops the first 5.4 ms (82,944 pairs) of each window (`set-skip 0` turns it off,
`set-skip 54` = default). Cost: about a third less video per window. Proper fix: find the transient, or capture 21.5 ms and drop the
first 5.4 ms at source. Details and evidence: `rolling-live-vs-replay.md`.

## Fix 7: why prefetch fails here (negative result)
Attempt 1 queued 31 async 64 KB bulk URBs at once: the header URB returned -71 (EPROTO). Attempt 2 (header + 6 payload URBs):
the device hands the payload over in SHORT pieces (a 2048-byte first piece with status 0), so fixed-position URBs misalign; the
rewrite with bounce buffers then hung in a synchronous bulk transfer (task in D state). Separately, sync reads larger than 64 KB made
the Sparrow2 USB die vanish and the goggles dropped off adb until a power cycle. So: keep 64 KB sync reads, do not use async URBs.
The source `sim/s2_sdr_daemon_fix7.c` is kept as a record.

## Fix 9: on-radio demod
See `onradio-demod.md`. Build the hook from `decoder/onradio-hook.patch` (needs arm-none-eabi-gcc, the sdr/build.sh recipe), copy
the result to `sdr/s2_ap_hook_g3.onradio.bin`, bring up with `python3 sdr/s2_ap_bringup.py --onradio`, start the daemon, then
`echo "set-demod radio" >> /data/local/tmp/odji/analog.cmd`. `tools/swap_daemon.sh` with no arguments does the swap for you
(set `OPENDJI` to your OpenDJI checkout). The hook lives in RAM only: a power cycle undoes it. Open: reported signal level reads
-58 in radio mode vs -38 raw (reporting?), 12 % of radio frames do not lock.

## Fix 10 (experimental, partial live result)
Timing from `fix10-live-timing.txt` (bars on, radio demod, colour locked all steps, about 87 % frames locked): base 7.93 seq/s; no
radio sleep 9.51; pre-send 10.11; 15 ms window 20.14 BUT each reply is about 36 KB instead of 138 KB, so the counter doubles while
the picture content per second does not. The new limit is the goggles-side demod/render worker (about 70 ms per window). Next:
two worker threads, faster demod maths, the 3.2 MB/s payload read. Whether it is an improvement for the eye was not judged.

## Honest limits
Frame-rate numbers: the daemon's sequence counter, not the picture content; on bars the PC window showed up to 11.9 fps peak while
the daemon averaged 9.41 seq/s over 57 s. `frame-rate.md` has the time budgets; the viewer fix is `canvas-sender.md`
(`tools/canvas_tx/`, `tools/live_view.py`). Picture-quality verdicts for fixes 4-10 were mostly judged from stills by Claude;
a human look at the live picture is still needed. One unit, one firmware, no real VTX yet.
