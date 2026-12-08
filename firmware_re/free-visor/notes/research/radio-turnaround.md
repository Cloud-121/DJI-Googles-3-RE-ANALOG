# Why the radio is slow to hand over a 16 ms window, and how to shorten it (offline research, 2026-12-08)
Labels: [M] measured (live numbers in notes), [C] read in code, [G] guess. No device touched.
Hook source read: branch onradio-demod, commit f49cbcf, repo your OpenDJI checkout, file sdr/s2_ap_hook.c
(copy I dumped: (scratch file, not published); "H:" below = that file). Demod maths: sdr/s2_fm_disc.h
(scratch copy (scratch file, not published) "D:"). Daemon "F11:" = sim/s2_sdr_daemon_fix11.c.
Upstream (no CMD_FM_DEMOD): a clone of LAP87/OpenDJI/sdr/s2_ap_hook.c.

## 0. Headline
The radio runs ONE serial job per window: [arm + wait X] -> [16 ms DMA capture] -> [M7 demod interleaved with USB send].
Host is already fully hidden (period 103 ms ~= radio cycle ~100 ms). The 3.2 MB/s is NOT the USB link: it is the Cortex-M7
demod loop (uncached reads + atan2) running between 32 KB sends. And ~40 ms of the request->header time is unexplained
radio-side overhead (X) that nobody has timestamped yet.

## 1. Between request and header (radio side)
Order in run_fm_demod_cmd (H:646-735):
1. DEV_READ returns the 24 B request (H:~755 main loop) [C].
2. run_iq_capture (H:607-627): if a3 bit31 (WAIT_ACTIVE) set, a "gate" loop does up to 9 x {1 ms probe capture, quick_iq_ac_mag
   (64 uncached pairs), VTASK_DELAY(8)} until the front end is un-muted (H:618-624) [C]. The daemon sets bit31 for EVERY request
   while locked/holding (F11:1791 and presend F11:1829), i.e. always in radio mode [C].
3. run_iq_capture_once (H:528-602): MMIO arm of the DMA (dump_cfg 0x00103100 at base+0x24, len at +0x28, dump_dst 0x731d8000 at +0x2c,
   RXDFE_DUMP_CTL enable), then poll the DMA write pointer (base+0x5c) with VTASK_DELAY(1) per loop (H:~564-590) until it passes
   dst+len; freeze; re-read pointer [C]. 16 ms of data at 15.36 MS/s x 245,760 samples (rxdfe-and-iq-streaming.md:91) [C]. Poll
   granularity <= 1 tick (assuming 1 tick = 1 ms, as the hook assumes with VTASK_DELAY(35) = "35 ms") [G on tick length].
4. rms/DC scan: 2 x 1024 strided uncached pairs (H:~660-690): ~0.5 ms [G].
5. Header is sent (H:706) BEFORE the demod loop. So hdr_wait = everything above; the demod is NOT in hdr_wait, it is in payload (see 2).

Measured request->header, taking the host tail into account (the request is sent right after the previous payload, then the host
spends join_wait+post_join+probe before it starts waiting; fix11_live_2325.txt TIMING lines):
- w1: tail = period - cap_step = 103.6-68.0 = 35.6 ms, hdr_wait 26.8 -> 62.4 ms [M, computed]
- w2: 102.3-92.3 = 10.0 + 44.7 = 54.7 ms [M, computed]; w2b: 111.1-86.5 = 24.6 + 38.8 = 63.4 ms [M, computed]
=> request->header is ~55-64 ms in all three runs; capture itself is 16 ms. X = ~40-48 ms of unexplained radio-side time [M/computed].
CORRECTION to the "two threads made hdr_wait longer" reading (notes/fix11.md live section): hdr_wait grew only because the host tail
shrank (22 -> 3-10 ms join_wait); the sum is constant within ~8 ms. It is accounting, not contention in the capture [M, computed].
The payload rise 42 -> 48 ms (+14%) is real; likely A53 traffic (canvas writes 921 KB, demod buffers) competing with M7 uncached reads
on the same bus, or USB IRQ latency on busy cores [G].

What X could be (not decidable offline, each [G]):
a) gate loop (H:618-624). Only costly if the receiver is really gated (stock O4 idle scan: ~51 ms on / ~60 ms off, 110 ms cycle,
   rxdfe-and-iq-streaming.md:92; goggles-as-analyser.md:48 expects NO gating with the stock agent off). Up to 9 x ~10 ms = 90 ms if muted.
   Hint against it being the whole story: the RAW unlocked path (no bit31, F11:1791) took 138 ms for 1.97 MB (frame-rate.md:24) vs
   16 + 73 (at 27 MB/s) = 89 ms: ~49 ms extra with no gate. Note 138 ms also includes any host-loop inefficiency, so not clean.
b) L1C dump engine starts on a subframe/frame boundary of the stock radio frame (sf_count machinery, H:556-563): 0-10 ms [G].
c) stock AP tasks preempting the hook task (hook polls with VTASK_DELAY(1); priorities unknown) [G].
d) the hook only rearms the DMA after every command (stop, +0x38 latch, re-arm H:536-555): fixed MMIO cost small [G].
There is no radio-side timestamp anywhere (reply info = rms2, rms3, slot, nA only, H:709-714), so X is unproven.

## 2. Why the payload runs at ~3 MB/s
Evidence it is the M7 demod, not USB:
- Reply = 16 B + (245,760 - 82,944 skip) = ~162.8 KB int8 samples (F11:554 g_skip_pairs 82944 = 5.4 ms BANDAID for a capture-start
  transient; F11:1798 passes it as a2) [C]. Measured 138-155 KB (rms-gate/wrap trimming) [M].
- Payload 42-48 ms / ~155-163 K samples = ~260-300 ns per sample, ~3.5-3.9 MS/s [M, computed].
- The M7 loop fmd_run (D:52-72) per sample: 1 uncached 32-bit read from SHARERAM + ~6 mults + fmd_atan2_q6 (a 32-bit sdiv, clz, 3 polynomial
  steps, clip) [C]. SHARERAM region R12 is Normal NON-cacheable: RASR 0x1308002b = TEX=001,C=0,B=0, XN (H:141-143; rxdfe doc :27) [C].
- The same Cortex-M7 limit was measured on CMD_IQ_STREAM_I8: 8.23 MB/s at decim=1 (4.12 MS/s), 6.01 MB/s at decim=2, "capped by uncached
  Cortex-M7 AXI reads" (rxdfe-and-iq-streaming.md:82) [M, upstream]. Our 3.9 MS/s with atan2 on top is the same ceiling.
- The USB link itself: CMD_BENCH_TX 27.47 MB/s, CMD_IQ_STREAM_RAW 25.5 MB/s (rxdfe doc :5, :95) [M, upstream]. 163 KB at 27 MB/s = 6 ms.
- The hook sends in chunks of FMD_CHUNK = 32768 B (H:645), demod chunk -> usb_send_all (<=64 KB per DEV_WRITE, H:495-510) -> next chunk,
  strictly serial, so the payload phase = demod time + ~5 x ~1.2 ms of USB [C]. Read size / per-read round trip on the host (3 x 64 KB sync
  ioctls, F11:410-425) is irrelevant: the host just waits for the next chunk [C]. Negotiated mode: bench shows SuperSpeed class rates; no
  evidence of a fallback mode [M upstream].
- fix7 note: payload URB returned only 2048 B pieces (frame-rate.md:36): device hands over in short bursts, sync loop copes [M].
=> Payload phase is ~85-90% M7 compute, ~10-15% USB.

## 3. Ranked changes (gain = ms per window of ~103; every window is radio-limited)
Floor model: radio cycle = X + 16 + demod(42-48). Today ~100 ms = ~10 windows/s.

1. Daemon-only A/B: drop the gate flag in radio mode (F11:1791 and F11:1829: nsf = 0xffff instead of WAIT_ACTIVE|0xffff).
   Gain: [G] 2-3 ms if no gating, up to 40+ ms if the front end is gated. Risk: low (muted windows are rms-gated and
   dropped by the hook, H:~700 "rms[slot] < 80 -> a_cnt=0", and daemon holdover). No hook change. Do this FIRST: it tests cause (a)
   with an existing knob. Cost: 1 line, rebuild with sim/build11.sh.
2. Radio timestamps in the reply (hook change, 4 spare words in the 16 B info or extend FMD_INFO_BYTES): XTASK_GET_TICK at request received,
   after gate loop, capture armed, capture done, demod done. Gain: 0 by itself but turns X from guess into a number; needed to
   choose between 1, 5, 6. Risk: low (RAM hook, onradio blob rebuilt by sdr/build.sh; revert = push the old blob, bringup --onradio flag).
3. Make the M7 demod loop cheaper (hook change). Gain [G]: payload 45 -> 20-30 ms (-15..-25 ms/window, ~+2.5 windows/s). Options:
   a) read with LDM/LDRD (8 words per instruction) in a tight unrolled loop, instead of one volatile word per iteration: if the AXI master
      issues bursts for non-cacheable multi-word loads the 125-165 ns per read can drop a lot (notes/onradio-demod.md:39 assumed 125-165 ns/read);
      b) map a second MPU region over 0x731d8000.. as Normal write-back cacheable and DCIMVAC-invalidate before reading (DMA is frozen
         before demod, H:597-601, so coherence is easy). Line fills are 32 B bursts. Unknown: D-cache enabled on this M7 at all [unknown];
      c) cheaper atan2: the sdiv in fmd_atan2_q6 (D:~26) per sample is ~12 cycles; replace by a reciprocal-free form or a 256-entry LUT
         on (min/max) from the top bits; and skip atan2 when |z| is tiny. 
   Risk: medium. M7 hook bug can hang the radio task (needs power cycle); the demod already runs 40 ms without yielding to stock
   AP tasks (notes/onradio-demod.md:49). Borrow: FelipeCris d4fca1c (research/opendji-forks/SPEED-branches.md, host-side 1.5x by removing
   per-sample trig, same idea as c); SlayMedia 6e7d941 is the origin of CMD_FM_DEMOD (we rewrote it).
4. Shrink X by fixing the 5.4 ms transient / skip (F11:554 BANDAID; root cause unknown, F11:8). The DMA writes the 5.4 ms and the M7 throws
   it away: costs 5.4 ms of the 16 ms capture, ~34% of capture time. If it were removed the same video could come from an ~11 ms window.
   Gain [G]: ~5 ms/window and lets set-window 15 become useful. Risk: root cause work, no code yet.
5. Smaller window (set-window 15 = 8 ms; F11:1735 allows 4..30). Capture and demod halve: ~ -8 -21 = -29 ms/window (~14 windows/s) [G],
   BUT the 5.4 ms skip stays, so only ~2.6 ms of video per window is left (vs 10.6 ms now). notes/fix10.md:25 did not account for the skip.
   Useful only after item 4, or with set-skip lowered (F11:1749, argument in 0.1 ms) and the start-up transient tolerated. Daemon-only test.
6. Overlap capture with demod on the radio (double buffer: DMA fills B while M7 demods A). Gain [G]: up to 16 ms + X part. Blockers: the
   SHARERAM region R12 is 4 MiB mapped, the dump area 0x731d8000..0x733bffff holds ONE 1.97 MB window (rxdfe doc :27); two buffers fit only
   for windows <= ~15 units; DMA re-arm per window still has the transient (item 4). Risk: high, hook rewrite. Not before 2/3/4.
7. Things that will NOT help (evidence): more host threads (fix11: no gain, host already hidden), bigger/other USB read patterns (USB is
   ~6 ms of the 45), async URBs (fix7 -71, short pieces), a continuous ring + raw stream (CMD_IQ_STREAM_RAW, H:400-490): DMA writes 123 MB/s
   at 15.36 MS/s x 8 B vs 25.5 MB/s USB, so only ~20% of airtime can be shipped; raw 1.97 MB window = 77 ms of USB alone (the hook header
   comment says the same, H:1-9); on-radio continuous demod CMD_FM_DEMOD_STREAM needs 15.36 M reads/s vs ~4-6 M/s possible
   (notes/onradio-demod.md:15). Decimating on the radio: bw=3 (7.68 MS/s) is forbidden on G3 (assert/reset, rxdfe doc :81; hook safety
   guard H:~3-4 header comment); stride-2 reads halve M7 time but 7.68 MS/s cannot carry +-6 MHz deviation FM [G].
   M7 ceiling for any fully-demodulating design is ~4 MS/s = ~26% of the 15.36 MS/s air stream, so even a perfect pipeline gives one
   ~10 ms usable slice per ~40 ms: ~22-25 windows/s at the very best, not continuous video.

## 4. What I could not settle (stopped per stop rule)
- X (the ~40-48 ms): no radio-side timestamps; two readings (gate loop vs engine start vs task preemption) fit the code. Items 1+2 settle it.
  Line of inquiry "raw path extra 49 ms" tried once: 138 ms measure mixes USB inefficiency and arm latency, cannot separate offline.
- Tick length of VTASK_DELAY: assumed 1 ms from hook usage; not verified.
- Whether the M7 D-cache is enabled: not found in any note or source.
- research/spectrum-vs-video-fps.md, fast-analog-decode-*.md, analog-speed-other-projects.md: only grepped for ring/decimation/rxdfe; they
  concern host decode and other projects (kepyur continuous 20-40 MS/s USB3 streaming via a chip-side LA ring, analog-speed-other-projects.md:11),
  not radio turnaround. Searches run: local searches of
  WAIT_ACTIVE, g_skip, s2_recv, presend in F11; grep gating/duty/mute/ring/cacheable/DCIMVAC in notes, research, OpenDJI findings.

Reused/Adapted/New: Reused fix11_live_2325.txt numbers and onradio-demod.md (arguments) and OpenDJI rxdfe doc (USB/M7 limits); New: the
tail-corrected request->header sums and the skip/usable-window catch; the hook read from branch onradio-demod via git show.
Files made:
research/radio-turnaround.md - this report - kept
(scratch file, not published) - git-show copy of onradio-demod sdr/s2_ap_hook.c (f49cbcf) for line refs - kept
Revert: nothing else changed.
