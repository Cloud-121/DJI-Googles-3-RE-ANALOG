# fix10 = fix9 + shorter radio-mode loop (2026-12-07). OFFLINE ONLY: built, NOT PROVEN live

Files: sim/s2_sdr_daemon_fix10.c (demod unchanged: sim/fm_cvbs_demod_fix9.{c,h}), bin/s2_sdr_daemon.fix10
sha256 5988a34db2d879a827a2627750b2d860970cb7950e00999104f03adff70068e4 (fix9 = a0be6f67... rebuilt byte-identical by the same script).
Build: sim/build10.sh (fix9 recipe: clang aarch64 cortex-a53 -O3 ... freestanding, no warnings). Revert = keep using bin/s2_sdr_daemon.fix9 (nothing of fix9 was edited).

## 1. Per-render budget, RADIO mode (~96 ms; MEASURED = 9.4-10.4 seq/s; everything else CODE or GUESS)
Loop (main thread, S = sim/s2_sdr_daemon_fix9.c): poll cmds every 40 ms (S:1470) -> dispatch window k-1 to worker (S:1593) -> s2_cmd CMD_FM_DEMOD (S:1611) -> worker_join (S:1625) -> probe -> sleep r.sleep -> status every 250 ms -> next. The request for window k+1 was NOT sent until all of that finished, so the radio sat idle for the whole host tail.
| stage | ms | label |
|---|---|---|
| request OUT (24 B sync bulk) | <1 | GUESS |
| radio acquires 16 ms of RF (WAIT_ACTIVE) | 16+ | CODE (hook run_iq_capture) |
| M7 demod + discriminator, streamed in chunks (hook run_fm_demod_cmd) | 25-60 | GUESS (onradio-demod.md, never timed) |
| USB read 163 KB (3 x 64 KB sync reads) | 7-12 | GUESS from 14-25 MB/s seen on raw |
| join wait (worker demod float + blit + 921 KB canvas write > capture?) | 0-20 | unknown; worker job in radio mode never timed |
| sleep after window (r.sleep=5, S:1271) | 5 | CODE |
| poll files (1/3 passes), status write (every 250 ms), probe | 1-3 avg | GUESS |
Sum ~ 60-110: consistent with 96 but the split between "device side" and "host side" is NOT PROVEN. fix10 timing measures it.

## 2. Changes (each switchable live; default state shown)
| change | what | expected gain (GUESS) |
|---|---|---|
| A. sleep after radio window 5 -> 0 ms (`set-sleep N`, default 0) | same idea as fork 1bcec10 (removed 30 ms sleep). Raw/holdover/mute sleeps unchanged | -5 ms = +5% (about +0.5 renders/s) |
| B. pre-send (`set-presend 0|1`, default 1) | s2_cmd split in s2_send/s2_recv. After reading window k, request k+1 is sent at once (24 B sync OUT); the radio acquires+demods while the host joins/sleeps/polls; reply read next pass. Same sync ioctls, still max 64 KB reads, no async URBs. Before any other device command (new analog.cmd lines, diversity probe) the pending reply is read and kept (drain_keep); a pending reply whose command/args/freq/antenna no longer match is read and discarded (counted as miss) so lock transitions raw->radio behave as in fix9 | hides join wait + sleep + poll + status + probe: -10..-20 ms = +10-20% (10 -> 11-12.5/s). If device side is ~90 ms there is almost nothing to hide. |
| C. radio window `set-window N` (64 KB units, 30 = 16 ms = fix9 default; 15 = 8 ms like fork 1bcec10) | hook accepts any cap_bytes <= max (s2_ap_hook.c:649). Halves acquisition, M7 demod and USB bytes | 8 ms: -25..-40 ms per window = up to ~15/s renders, BUT each render then carries half a field, so new-picture content/s does not rise by the same factor (research/spectrum-vs-video-fps.md). Off by default; test as A/B. |
Not done (needs hook change or is LATER): faster demod maths (FelipeCris d4fca1c), smaller sample count at the radio, line_hold.

## 3. Timing (always on, no -DTIMING needed): /data/local/tmp/odji/timing.txt, rewritten every 20 windows
`fix10 windows=20 us_avg: period= cap_step= req_send= hdr_wait= payload= presend= join_wait= post_join= sleep= probe= job= demod= reply_bytes= presend_used=N/20 hit_total= miss_total= win_units= presend_on= sleep_radio_ms=`
Reading: period = start-to-start of the capture step (1e6/period = renders/s). hdr_wait = time blocked until the reply header arrives = radio acquisition + M7 demod (with presend it shrinks because the work overlaps host tail). payload = 163 KB read. join_wait > 0 means the worker (job) is slower than the radio. job-demod = render+canvas write. analog.status fields unchanged (no field added/removed).

## 4. Offline check
- Build clean; fix9 recipe reproduces fix9 sha a0be6f67.
- Demod file fm_cvbs_demod_fix9.c byte-identical (cmp), so the picture maths cannot differ. sim/replay.c (raw path, demod only) on 9 stored windows (iq_run9 row3 + row5): fix9-demod vs fix10-build-dir demod gave identical logs and 9/9 identical PPM. WEAK: none of those dumps lock with the current demod (known), and replay.c cannot exercise the daemon's USB loop. The USB ordering (B) is NOT tested offline: no fake-device harness exists. NOT PROVEN until live.

## 5. Live test (person present; undo = `swap_daemon.sh fix9` / power-cycle goggles)
adb push bin/s2_sdr_daemon.fix10 /data/local/tmp/, swap as for fix9 (standard script with fix10), wait lock, `set-demod radio`. Bars on air. Each step 30 s, read timing.txt twice + seq rate (rate20.sh / bars_60.py) + analog.status demod=radio, demod_radio_locked/frames (want ~88% like fix9), no `demod=raw-FALLBACK`:
1. baseline in fix10: `echo "set-presend 0" >> analog.cmd`, `echo "set-sleep 5" >> analog.cmd` (= fix9 behaviour) -> period, hdr_wait, payload, join_wait, job.
2. `set-sleep 0` -> expect period -5 ms.
3. `set-presend 1` -> expect period down, hdr_wait down, presend_used=20/20, miss_total small. Watch lock ratio.
4. `set-window 15` -> period, reply_bytes (~half), lock ratio, picture quality.
Failure signs: demod=raw-FALLBACK, miss_total growing, adb loss. Stop rule: if USB errors appear, `set-presend 0`; if still bad swap back to fix9.

## 6. LIVE 23:02 (notes/fix10_live_2302.txt), bars on, radio demod, all steps color_locked=1, ~87% radio frames locked
- base (presend 0, sleep 5) 7.93/s; sleep0 9.51/s; presend 10.11/s (cap_step 98->78 ms); win15 20.14/s (period 50 ms) BUT reply_bytes 36 KB vs 138 KB,
  so video carried per second ~halves: counter doubles, real picture content does not. Needs a human look at the live picture.
- New bottleneck at window 30: the goggles-side demod/render thread (worker) job ~69-72 ms (demod 44-49 ms + render ~25 ms) -> join_wait 14 ms with presend.
  Next: 2 worker threads on alternate windows and/or faster demod maths (FelipeCris d4fca1c); payload 43 ms for 140 KB (=3.2 MB/s) also slow.
- Left on goggles: fix10, presend 1, sleep 0, window 30.
