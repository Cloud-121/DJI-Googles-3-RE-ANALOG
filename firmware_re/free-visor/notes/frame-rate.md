# Goggles decoder picture rate (2026-12-07)

Labels: MEASURED = from a timing build on the goggles; ARGUED = from source/fork notes; NOT RUN = not tested live.

## Time budget per 16 ms window, fix6 (MEASURED, instrumented copy of fix6, bars on air, 20-window averages, goggles CPU fixed 1.2 GHz)
First (best) run, locked: USB dump total 180.6 ms, demod 51.7 ms, canvas render 20.5 ms, loop gap 17.0 ms = about 270 ms/window = 3.8 windows/s (matches seq ~4/s).
Two later runs (same build, same bars) were slower: demod 115-133 ms, USB 250-270 ms, period 450 ms (2.4 seq/s). So the goggles themselves vary by 2x run to run (other load on the goggles; not found).
Unlocked (no picture): USB 138 ms (device capture wait to first header 19 ms), demod 32 ms, period 215-235 ms.
Reading: the daemon has NO sleeps when locked (source: "Zero artificial sleep"); the loop is strictly serial request -> 64 KB sync bulk reads (30 of them, 1,966,080 B) -> demod -> render. The goggle screen shows the same sdr-canvas.bin (not a separate rate; not measured separately).
USB ceiling (ARGUED, OpenDJI fork LAP87 findings/sdr/rxdfe-and-iq-streaming.md): ~27 MB/s link, so one 1.97 MB window costs >= 72 ms + 16 ms capture. Hard cap ~11 windows/s unless the dump is made smaller (firmware side, not touched).

## What fix7 tried (sim/s2_sdr_daemon_fix7.c; built; DID NOT WORK live, see Live results; do not deploy)
Capture prefetch with async URBs: the next dump request is sent and its header + 30 x 64 KB payload URBs are queued right after the previous window arrived, into the second buffer, so USB transfer and device capture run while the CPU demodulates and renders. Every other s2_cmd drains a pending prefetch first (single choke point), so scans/tunes/diversity probes stay correct. Expected period ARGUED: max(USB ~90-180 ms, demod+render ~70-150 ms) instead of their sum: roughly 1.5-2x (6-8 seq/s). Decoder maths and window content unchanged. Pattern credit: OpenDJI sdr/s2_usb3_ctl.c streamraw async (LAP87 fork, c140dbf).

## What went wrong (stop rule applied)
1. Bigger sync bulk reads (256 KB / 1 MB / 2 MB instead of 64 KB) in the timing build: after the first one the goggles' USB die did not enumerate, and then the goggles dropped off adb altogether ("Device not responding to setup address", dmesg, 15+ min). Cause: ARGUED (not proven), the Sparrow2 bulk path dislikes >64 KB sync reads; the die dropped and the goggles with it, so the failure was NOT harmless. Retry only with a person present to power-cycle. fix6 was not restored: the goggles are currently NOT on adb and need a power-cycle (notes/run-on-1600.md row 7); I cannot do that.
2. Because of that fix7 was never run on the goggles. Next helper after power-cycle: `tools/swap_daemon.sh fix6`, then push bin/s2_sdr_daemon.colourfix7_timing as s2_sdr_daemon.fix7t and read /data/local/tmp/odji/timing.txt under bars (period_us, wait_usb_us, demod_us), then push colourfix7 as .fix7.

## Build (reproduces fix6 byte-for-byte for fix6 source; sha 69dbca2d...)
S=(local data) (fm_cvbs_demod.c = sim/fm_cvbs_demod_fix5.c; fm_cvbs_demod.h and fm_cvbs_demod_fix5.h = sim/fm_cvbs_demod_fix5.h)
clang -fuse-ld=lld --target=aarch64-linux-gnu -mcpu=cortex-a53 -O3 -Wall -Wextra -fno-stack-protector -ffreestanding -fno-builtin -nostdlib -static -Wl,--build-id=none -Wl,-z,noseparate-code -Wl,-z,max-page-size=4096 -o d7 fix7.c fm_cvbs_demod.c   (add -DTIMING for the timing build)

## USB-bound or CPU-bound? (verdict from the measured numbers)
Both, and they ADD because the loop is serial. Unlocked (CPU idle, demod only 32 ms) the dump alone still takes 138 ms = 14 MB/s, below the 25-27 MB/s ceiling the OpenDJI notes give, so the sync 64 KB loop leaves headroom; locked, demod 52-133 + render 20 ms is added on top. fix7 attacks the serial add-up (overlap) and the sync-chunk bubbles (30 URBs in flight). Caveat from OpenDJI findings: an async SUBMITURB test there "stalled at 18 MB/s" vs 25.5 MB/s sync, so the USB part may not improve; the overlap should still help. The dump is 1,966,080 B per 16 ms = 123 MB/s of line rate requested, but only half is distinct (2 antenna slots, one duplicated, ZOH) per the research report: halving it needs the M7 side.

## NEXT (not done; each bigger than "speed only")
1. Run fix7_timing then fix7 on the goggles (goggles need power-cycle first), compare period_us with fix6.
2. M7-side reduction before USB (single-antenna only, 8-bit packing, or FM discriminator on the M7): halves or quarters the bytes per window; firmware work, biggest lever if USB-bound.
3. kepyur native/dsp/demod.cpp (GPL-2.0, gilankpam/kepyur bd401c4): branch-free atan2 and mixer table, 2.2-3.3x on their demod; borrow for our 32-130 ms demod (keep credit/SPDX). kepyur takes a continuous stream (20-40 MS/s), we take gapped 16 ms windows.
4. From research/fast-analog-decode-sdr.md: fpga-fpv-receiver sync DPLL (keeps line period and phase across the gaps), fpv-drone-analog-rs luma-only persistent demod buffer with matched-filter hsync, SDRangel O(1) chroma strip. Not used in fix7 (decoder changes, not speed-only).
5. Use more than one of the 4 A53 cores (demod in a worker thread): needs clone() in the freestanding build.

## Live results after the goggles came back (2026-12-07 22:0x)
Goggles recovered by themselves (adb back); first swap bring-up failed once ("fbflash modem-sparrow-dsp"), second worked. Goggles end state: fix6, sha 69dbca2d..., bars check 40 seq in 10 s (4.0/s; an earlier fix6 run the same session gave 4.7/s) - MEASURED. ESP stopped at gain 0.
fix7 attempt 1 (31 async 64 KB URBs queued at once, payload written straight into the window buffer): header URB came back with status -71 (EPROTO), no frames. MEASURED (fail.txt).
fix7 attempt 2 (header + 6 payload URBs in flight, reading into bounce slots): header OK, but payload URB 1 returned only 2048 B with status 0 - MEASURED: the device hands the payload over in short pieces (the sync loop tolerates it with `got += n`), so fixed-position URBs misalign. The bounce-slot rewrite (current source, adds copy + resubmit) then produced no frames at all: the daemon sat in D state in usb_start_wait_urb (a sync bulk transfer; wchan) - MEASURED, cause not found (ARGUED: leftover/unterminated data on the endpoint after the first run, or the sync OUT/IN in s2_cmd racing the queued URBs). Stopped after these 2 approaches per the stop rule. No fix7 seq rate exists; fix7 is not shipped. /data/local/tmp/s2_sdr_daemon.fix7 on the goggles is attempt 1's binary and must not be used (fix7t is attempt 2).
Next try for the overlap idea, cheaper and safer: keep sync reads but run the demod in a second thread (clone) while the main thread does the next sync dump; no USB change at all.

## fix8: demod+render in a worker thread (2026-12-07 22:xx)
Source sim/s2_sdr_daemon_fix8.c (fix6 + clone() worker, double I/Q buffer; thread idea after gilankpam/kepyur native/, GPL-2.0). USB side unchanged: same s2_cmd, same 64 KB sync reads. Main thread: dispatch window k-1 to the worker, run the sync dump of window k, join, then run the USB-touching follow-ups (diversity_probe, sleeps, status). Worker: process_iq_frame + render_canvas + holdover bookkeeping. Build: same clang recipe; demod sources fm_cvbs_demod_fix5.{c,h} (renamed fm_cvbs_demod.*); -DTIMING gives cap/wait/job/period in odji/timing.txt.
Live result (MEASURED, goggles, same session, ESP OFF so spectrum mode only, no picture-lock path exercised): spectrum-mode seq/s is NOT a throughput measure here, because with no signal frames are "RFIC mute" and render_canvas runs only every 250 ms (seq = render count). So the window period was timed instead (timing builds, 20-window averages, alternated 2x):
- fix6 serial: 136-146 ms/window (also 140-177 in earlier runs; goggles vary run to run).
- fix8 (cap 105 ms, worker job 22-45 ms, join wait ~0-15 ms): 128-148 ms, typical 128-132 ms.
Gain about 8% in spectrum mode, because there the dump is only 105 ms and demod+render 25-35 ms; the main thread still sleeps 15 ms. fix8 seq by canvas header: 4.75-5.15/s vs fix6 4.5/s (same 250 ms gate, so weak evidence). Spectrum canvas pulled from fix8 looks normal (spectrum, waterfall, discriminator panel).
NOT PROVEN: the locked-picture (colour bars) path. ESP is off, serial untouched. The expected gain there is larger (demod 52 + render 20 + gap 17 hidden behind the 181 ms dump -> ~181 ms/window, ~5.5/s), but it is untested; it was reported 3 seq/s in picture mode on fix6, which means picture mode costs more than the budget above. To test: ESP bars on, run rate20.sh with fix6 then fix8 (bin/s2_sdr_daemon.fix8; fix8t has timing).
Goggles left on fix6 (known good, picture path proven). Swap bring-up failed 2 times out of ~8 (known flakiness), retry works.
