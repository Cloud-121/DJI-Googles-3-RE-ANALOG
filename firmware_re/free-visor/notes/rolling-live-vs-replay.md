# Why the fix5 replay win did not show live, and what the 1.3-5.4 ms disturbance is (2026-12-07)

Labels: MEASURED = numbers from files/binaries, ARGUED = follows from measured facts plus source, GUESSED = no test possible without touching the live setup.

## Q1. Why did the replay gain not show up live?
1. Is the vsync change in the fix5 binary? MEASURED yes. The running binary on the goggles (21:28) was fix3 (sha 5fa9ae89...), and /data/local/tmp/s2_sdr_daemon.fix5 is sha 2d50d2ec..., identical to bin/s2_sdr_daemon.colourfix5, 128384 B vs 128096 B for fix4 (different code). The replay.c header trap only hit my replay builds (wrong struct layout); the daemon build used one consistent copy.
2. Live feed vs replay.c: MEASURED from source (sim/s2_sdr_daemon_fix.c 879-890): same call order as replay (discontinuity, then strided process, 245760 pairs, slot with larger rms, DC from 4096 samples). Differences:
   - The live daemon unrolls the DMA ring (tail slice then head slice) using rsp.status. The run11 dumps were captured by `s2_usb3_ctl iq` and replayed with wrap=0; the status (IQ_CAPTURE st=) was never logged, so a ring seam in a live window is untested. GUESSED/untested.
   - Live uses amask 0x04 or 0x08 (follows diversity), and WAIT_ACTIVE|0xffff once in holdover (the hook then does a 1 ms probe capture first, up to 9 times). The dumps used amask 04, flag 0xffff. ARGUED: the start-up disturbance (Q2) repeats on every capture start, so it is the same live.
3. Canvas draw path: ARGUED no. replay.c runs the same blit, and the replay canvas looked right for fix5.
4. The real reason (ARGUED, strongest): a window is 16.0 ms but a field is 16.68 ms, the window start is asynchronous to the field, and 1.3-5.4 ms of each window is corrupted (Q2). A clean, complete V interval (1.44 ms) is inside the clean part (5.4-16 ms) in only about 55% of windows (geometry: 9.2 of 16.7 ms of start phases). In the rest, V is hidden or truncated and the decoder places the lines by whatever it saw: false V from the disturbance, or none. Replay scoring (evalv.py) only graded placement relative to the window's own true V, so it could not show the other windows.
   Also the judgement was made on a live canvas where fix3 and fix5 differ mainly in the 1-in-5 windows with a false V (fix3 4/18, fix5 1/18). This is a small share of the visual roll. UNPROVEN live; needs a canvas-per-window log (frames with V seen vs not).

## Q2. What is the disturbance at 1.35-5.4 ms of each window?
MEASURED (tools/replay/pos.py, env2.py over all 88 dumps in iq_run11 and iq_run9, ESP on, audio off, carrier only, and noise-only `probe.bin`):
- slot 1 (the second antenna word) is zero outside 1.30-5.30 ms and a copy of slot 0 inside it, in 86/86 dumps. Identical start and end in every dump.
- slot 0 shows a short low-level step, then a dropout to about 20% of the noise floor (noise-only: amplitude 5 -> 1) at 4.35-5.30 ms (0.9 ms, about 14 video lines), then recovery.
- It is present with the ESP not transmitting (probe.bin, amplitude 6 = noise only). So it is NOT from the ESP and not from anything in the signal. Amplitude steps in bars dumps (230 -> 145 -> 230 -> 39) are the same dropout seen through the signal.
- The spot is fixed to the START OF THE CAPTURE BUFFER, with the capture started asynchronously by a USB command each time.
Verdict on candidates (ARGUED from the above):
- Goggles TX/uplink bursts, antenna diversity switching, stock AGC steps: ARGUED unlikely. A TDD or radio-frame event would sit at a random place in an asynchronous window, not at the same 50 us in 86 dumps. The daemon was stopped for run11 (no diversity probes). OpenDJI forks write no TX registers (guard in s2_ap_hook.c) and have no AGC-disable option; the finding doc (rxdfe-and-iq-streaming.md l.92) says stock AGC is steady across a field and the CP gates the 5.8 GHz receiver on a ~110 ms cycle (51 ms on / 60 ms off) in idle search; that cycle is also not tied to buffer start. Nothing found in the forks that stops TX, antenna switch or AGC.
- DMA / RXDFE dump start-up transient: ARGUED most likely. The hook sets the dump control to enable and starts writing; slot 1 appearing for 4 ms only and a receiver dip at the start of every capture fits an RXDFE tap/FIFO/gain-mute settling after enable. Not proven (the hook source gives no direct sign; would need a capture with a longer length to see if the span stays at the buffer start or moves).
- LO retune: GUESSED no (the tune was done once before the dumps).
One idea (goggles transmit and corrupt the signal): not supported; the same pattern appears with the ESP off and at a fixed buffer offset.

## Q3. Smallest switchable fix (BANDAID: hides the symptom, root cause not found)
fix6 = fix5 decoder + daemon skips the first 5.4 ms of every capture buffer (82944 pairs) and calls fm_cvbs_discontinuity before a head slice that no longer follows the tail directly. Switch at run time: `echo "set-skip 0" >> /data/local/tmp/odji/analog.cmd` turns it off; `set-skip 54` (units 0.1 ms) is the default. Source sim/s2_sdr_daemon_fix6.c (only the feed block, g_skip_pairs, and the set-skip command differ from s2_sdr_daemon_fix.c; decoder = fm_cvbs_demod_fix5.c).
Replay check (tools/replay/evalv6.py, 18 dumps, tolerance 3 lines, MEASURED): fix5 mean wrong-placed lines 1.1% (1/18 windows over 5%), fix6 0.0% (0/18). Cost: V found in only part of the windows (in 6 of 8 sampled), the canvas keeps the old rows for the others; 34% less video per window. It will not stop rolling caused by windows with no V (Q1 point 4); that needs frame-position hold across windows (below).
Binary: bin/s2_sdr_daemon.colourfix6, sha256 69dbca2dc4e2c772d7b928dbe059a8698eed5055059bae226e900d7b545de21c, staged on the goggles as /data/local/tmp/s2_sdr_daemon.fix6 (sha verified there). NOT swapped, not live tested; replay only. Wrap path untested.
Revert: nothing installed; remove with `adb shell rm /data/local/tmp/s2_sdr_daemon.fix6`. SHA256SUMS backup SHA256SUMS.bak-20261207d.

## NEXT STEPS
1. Live: swap to fix6, check with the status log; compare fix3/fix5/fix6.
2. Log rsp.status (wrap) and per-window V count in the daemon: tells how many live windows have no V and whether the ring seam matters.
3. If windows without V are the cause: carry the line phase across windows (predict V from the previous window plus a 16.68 ms field period and the measured inter-window gap), or capture 21.5 ms and drop the first 5.4 ms at source (needs the ring size in the hook; guessed OK).
4. Test the source of the start-up transient: one capture at len 0x270000 with the daemon stopped; see whether the span stays at the buffer start.
5. Still open from task 1: colour comparison fix5 vs fix3, RP2040/ESP composite side lead.

