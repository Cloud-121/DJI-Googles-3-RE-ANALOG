# Why does the spectrum view read ~2x the fps of the video view? (code reading only, 2026-12-08)
No hardware touched. Refs: S = sim/s2_sdr_daemon_fix9.c, D = sim/fm_cvbs_demod_fix9.c, V = tools/live_view.py.
Labels: CODE = proven by source; MEASURED = from notes/frame-rate.md etc.; GUESS; NOT PROVEN.

## Headline
1. In the daemon, seq is NOT a frame counter. It is `frames++` once per render_canvas() call (S:1262, 1269, 1279), and render runs once per 16 ms capture window in BOTH modes. A "video frame" is never waited for: the picture buffer (g_demod.fb) is filled continuously across windows and each render just blits whatever is there (S:650-651 -> D:780). So video does NOT need 2 fields / 33 ms per canvas write; spectrum does not render "per block" either. Both = 1 write per 1 USB capture (S:1608-1666).
2. From the code, the daemon cannot make spectrum 2x faster than radio-demod video. Spectrum's USB cost per window (raw 1.97 MB I/Q, 105-138 ms measured) is HIGHER than the radio-demod video window (reply ~163 KB, 3 reads of 64 KB). So a 2x gap in daemon seq is not supported by the source. NOT PROVEN either way: needs the live run below.
3. Most likely cause of the 2x in the viewer (GUESS, strong): the viewer's transport, not the daemon. V:38-90 runs on the goggles a shell loop `stat` + `gzip -1 -c canvas` (0.92 MB) every time mtime changes, sleep 0.02 s otherwise, pushed over `adb exec-out`. The viewer counts a frame only when it receives a new file and its seq differs (V:134-136), so any canvas it skips counts 0. Video canvas = photo-like noisy 640x360 ARGB (gzips poorly, more adb bytes, more goggles CPU for gzip, which also competes with the demod thread at 1.2 GHz); spectrum canvas = flat colours and a 120-row waterfall (gzips tiny and fast). Earlier note: adb pull of the canvas = 0.16-0.28 s (frame-rate.md), i.e. 4-6 transfers/s: same order as the numbers in question. So viewer fps in video mode is capped by gzip+adb of a hard-to-compress image, while 10.4 seq/s (rate20.sh, header polling) is the daemon's real rate.

## Per-render trace
Common (S:1587-1668, main thread, cur_mode==1): dispatch window k-1 to worker (S:1593), capture window k with s2_cmd (S:1608-1616, sync 64 KB reads, bulk_read_exact S:381), worker_join (S:1625), run diversity probe if flagged (S:1647-1648), sleep r.sleep (S:1655), status every 250 ms. Worker (S:1240-1288): demod + render_canvas, which ends in write_file_atomic of the whole 921,664-byte canvas (open/write/close/rename, S:420-434, S:696-761 end). Demod/render overlaps the next USB read (fix8 design), so period = max(USB capture, worker job) + join + sleep + probe.

### Spectrum mode (no lock, holdover expired after 1500 ms, S:116)
- Capture: raw CMD_IQ_CAPTURE, 0x1e0000 = 1,966,080 B = 16 ms of I/Q (S:503, 1615); sf_arg without WAIT_ACTIVE (S:1601). MEASURED: cap 105 ms (fix8, frame-rate.md), unlocked USB 138 ms incl. 19 ms wait to first header (fix6).
- Worker: process_iq_frame with skip_fft=1 (S:1246-1249): runs the full demod over the window anyway (S:905-909, ~32 ms MEASURED fix6), no lock, then the spectrum path: 16x256 FFT + waterfall + FM scope (S:935 on) and the spectrum render (S:700-761, 120x256 thermal_color pixels). MEASURED job 22-45 ms (fix8) = hidden behind the 105 ms capture.
- Gate: if RF is mute (rms_x10 < 50) render only every 250 ms (S:1278-1281) -> seq 4/s, not throughput; with ESP off this is what the earlier tests saw.
- Sleep 15 ms (S:1283). Probe every 4th window if AUTO antenna (S:1282; ~6 ms, no bulk).
- Budget (MEASURED fix8): period 128-148 ms -> ~7-8 renders/s ceiling. Bottleneck: USB reader (cap 105 of ~130 ms), worker has ~25 ms slack.

### Video mode, raw path (fix8, or fix9 without set-demod radio)
- Capture: same 1.97 MB, but sf_arg = WAIT_ACTIVE|0xffff once in holdover (S:1600-1601): device waits for active signal first. MEASURED fix6 locked: USB 181 ms (vs 138 unlocked); demod 52 ms, render 20 ms, gap 17 ms. fix8 hides demod+render, expected ~181 ms/window = 5.5/s; MEASURED today 6.0 seq/s -> USB-reader bound.
- Worker on lock: process_iq_frame (demod only, FFT skipped, S:920-931) + render_canvas with fm_cvbs_blit_640x360 (S:650; D:780-815, 2:3 line blend) + status; no FFT, so worker job is NOT the bottleneck. Sleep 0 on lock (S:11) but r.sleep=5 in holdover (S:1266, 1271).
- Extra: diversity probe every DIV_PROBE_SLOW_N windows when A-auto (S:1252-1254).

### Video mode, on-radio demod (fix9 + set-demod radio; current standard)
- Capture: CMD_FM_DEMOD (S:1611): the M7 demodulates and returns ~163 KB int8 baseband (info 16 B + segments A/B, S:1183-1196) instead of 1.97 MB, so about 3 sync reads instead of 30. Only used once locked/holding (S:1599-1600: first lock always via raw path). The 16 ms of RF is still acquired in real time and the M7 demod takes 25-60 ms (GUESS from onradio-demod.md, not measured).
- Worker: process_radio_frame (S:1183-1215) float demod on baseband 8-bit (D:824) + blit + write. 
- MEASURED 10.4 seq/s = ~96 ms/window. No timing build of fix9 has been run (fix9t exists): which of M7 time / worker job / 5 ms sleeps limits it is NOT PROVEN.

### Why "video needs two fields" does not apply
Canvas seq advances per window, so video seq/s = windows/s and one displayed picture is built from several windows (a 16 ms window = about one field; the picture memory fb is refreshed field by field inside process_baseband_sample, D:485). Real new-picture rate is the demod's field completion rate, up to ~60/s of fields if windows were contiguous, but windows are gaps of ~100+ ms apart, so only 16 ms in ~100-180 ms of signal is ever seen (duty 9-16 %). Seq/s therefore overstates how often the picture content truly changes (a spatial refresh of 1 field = half the lines) while spectrum seq/s also counts every window. Both views are limited by the same duty cycle problem.

## Same-gap explanation summary
| item | spectrum (raw, unlocked) | video raw | video radio |
|---|---|---|---|
| bytes/window | 1.97 MB | 1.97 MB | ~0.16 MB |
| capture flag | none | WAIT_ACTIVE | WAIT_ACTIVE |
| worker job | 22-45 ms (FFT + demod) | ~52+20 ms | ? (no timing run) |
| sleep | 15 ms | 0-5 ms | 0-5 ms |
| period (MEASURED) | 128-148 ms | ~165 ms (6.0/s) | ~96 ms (10.4/s) |
| canvas gzip (viewer) | flat, small (GUESS) | noisy, large (GUESS) | same |

## Ranked changes to raise VIDEO rate (estimates are GUESSES unless noted)
1. Viewer transport (cheapest, zero daemon risk): measure and, if it's the cause, fix it. e.g. fetch only changes via `adb exec-out` raw cat of a ~230 KB 4x downscaled/palettised copy, or ship the canvas as RGB565 / half-height, or make the daemon write a second tiny file. Gain: whatever the viewer shows could move from ~5 to ~10 fps = up to 2x displayed; zero effect on decode. Risk none. Also stop gzip from competing with the daemon on the goggles CPU.
2. Fix9 timing run (fix9t, no code change): confirm cap/wait/job per mode. Free.
3. Cut sleeps in the video path: r.sleep 5 in holdover and 15 in no-lock (S:1266, 1271, 1283) and 12 ms etc. Gain ~5-15 ms of ~96 = 5-15 %. Risk low (USB flaky only above 64 KB reads).
4. Skip full-canvas rewrite: write_file_atomic of 0.92 MB per window (open+write+rename). Writing only the 640x360 region changed or writing in place with seq last (no rename, tmpfs) saves maybe 3-8 ms/window (GUESS). Risk: torn reads in the viewer (use seq-before/after check).
5. Smaller radio-mode work: render only every 2nd window while the next capture is running (render is hidden anyway in the worker, so no gain unless worker-bound). NOT worth it until fix9t shows worker-bound.
6. Shorter capture (SlayMedia 1bcec10: 0x0f0000 = 8 ms windows): raw path USB halves (~90 ms) = ~2x raw seq; in radio mode the M7 demods 8 ms so reply is 80 KB and the M7 time maybe halves. Picture builds from half-field windows: needs decoder tolerance of sync loss at window edges. Gain up to 1.5-1.8x seq but each window carries half the picture: real picture rate may not change. Risk medium (decoder discontinuity handling, start-up skip g_skip_pairs 5.4 ms eats most of an 8 ms window: must shrink to ~2 ms).
7. Overlap USB read with M7 demod (pipelined CMD_FM_DEMOD: arm next while reading previous): large possible gain, needs hook protocol change; risk high.
Cheapest safe: 1 (viewer) after step 2 confirms. Cheapest daemon change: 3 (sleeps).

## Fork tricks (SPEED-branches.md)
- 1bcec10 (8 ms window, no post-frame sleep, viewer poll 500 Hz): the only one touching the capture window; hits the USB-bound raw case, partly this gap's capture side. Its "sdr_view poll 20 Hz -> 500 Hz" is a viewer-side change on the goggles screen, not our PC viewer. Does not address a gzip/adb viewer cap.
- b4c44bb (skip FFT when video active): already in ours (S:920, skip_fft); explains why video worker is light, does not help the gap.
- d4fca1c (faster demod, host +54 %): only worker CPU, which is hidden behind USB; negligible for seq.
None targets the viewer transport.

## What a live run must show (the main chat)
a) Same moment, both modes: daemon seq/s from the header by polling on-device (not through the viewer) AND the viewer's number. If daemon seq/s are about equal (spectrum 7, video 10) but the viewer differs 2x -> transport is the cause (explains NOT PROVEN item 3).
b) fix9t timing.txt in each mode (cap_us/wait_us/job_us/period_us).
c) `gzip -1 -c canvas | wc -c` on the goggles for a spectrum and a video canvas, and `time` of it.
d) Note: an earlier note says spectrum unlocked is raw/105 ms path: ~7/s max by code, so "2x video" in daemon seq would need video < 4/s, contradicting the 10.4 measure: another reason to suspect the viewer or a different measurement basis.

Reused/Adapted/New: Reused notes/frame-rate.md timings and SPEED-branches.md; New: code trace.

# ADDENDUM (observation: PC window showed ~5 fps spectrum, 3-4 fps bars; daemon seq on bars = 10.4/s)
## Revised answer
- Spectrum ~5 fps is plausibly the DAEMON's own rate: raw path window 105-148 ms (7-9/s ceiling) and, when RF is mute (rms_x10 < 50), render only every 250 ms = 4/s (S:1278-1281). seq 4.75-5.15/s was measured in spectrum (frame-rate.md).
- Bars 3-4 fps in the window vs 10.4 seq/s at the daemon = the VIEWER PATH loses about 2/3 of the frames. So the "2x" is spectrum (daemon-bound, small canvas, viewer keeps up) vs video (daemon makes 10/s, viewer drops to 3-4). Fix the viewer and bars could show ~10. NOT PROVEN until the live measurement below.

## Viewer pipeline per frame (V:38-90, shell loop at V:40-41)
Per loop turn on the goggles: `stat -c %y` (fork+exec toybox); if mtime string changed: `gzip -1 -c` the whole 921,664 B file; else `sleep 0.02` (fork+exec). Output goes over `adb exec-out`. PC: zlib decompress per 64 KB chunk, rebuild surface. Steps run strictly in series; canvases written while gzip runs are never seen (only the newest mtime is picked at the next stat).
Measured on the PC today (python zlib level 1; canvases from captures/, PNGs resized to 640x360 BGRA):
| image | gzip -1 size | PC compress time |
|---|---|---|
| run1/sdr-canvas.bin (real canvas, flat UI) | 21.9 KB (2 %) | 1.2 ms |
| run3 f5584_off (no signal) | 32 KB (3 %) | 1.4 ms |
| run3 f5584_on / BARS_FIRST (bars picture) | 143.5 KB (16 %) | 3.5 ms |
| run10_fix4 au25_0 / off_0 (noisy picture, snow) | 506 / 460 KB (50-55 %) | 10-12 ms |
Goggles gzip time (GUESS, unmeasured): core at 1.2 GHz shared with the demod threads, maybe 6-10x slower than this PC: ~10 ms spectrum, ~25-35 ms bars, ~70-120 ms noisy picture. Transfer (GUESS): adb pull of the raw file took 0.16-0.28 s for 0.9 MB, about 4-6 MB/s incl. overhead: 22 KB ~5 ms, 143 KB ~25-35 ms, 500 KB ~90-120 ms. Sum per frame: spectrum ~20-30 ms, bars ~60-80 ms, noisy ~170-240 ms, plus ~10-20 ms fork/exec per turn. That alone would allow ~12/s on bars, not 3-4, so a larger unknown cost probably exists (gzip starved by the daemon threads; adb exec-out throughput; PC pygame frombuffer+convert+scale at V:121-124 on the main loop; none measured). NOT PROVEN.

## Ranked viewer fixes (gains are GUESSES)
1. Tiny goggles-side sender (best): ~60-line static C program in the daemon's raw-syscall style (adb push to /data/local/tmp) that waits for a new seq (read 16 bytes, compare byte 12) and streams [seq][pixels] to stdout (`adb exec-out`) or to TCP via `adb forward`. Removes the 2 fork/exec per turn and the gzip CPU. Risk low (viewer helper, not the daemon).
2. Compress cheaper: lz4 block compression in that sender (lz4.c BSD-2; roughly 5-10x faster than gzip -1 at a lower ratio). Saves ~20-60 ms/frame on the goggles.
3. Row-delta: keep the previous frame in the sender, send only changed rows (HUD, spectrum, picture tails). Fewer bytes; on noisy pictures little gain.
4. Smaller pixels: RGB565 (460 KB raw) is SLOWER than gzip on bars (143 KB) at 4-6 MB/s; only useful with 2 or 3, or crop to the picture area (the 640x360 canvas is the picture; spectrum mode is not needed in video mode).
5. Daemon side: write a second small file (picture only, e.g. 320x180 565) each window so the viewer follows the daemon at full rate. Needs a daemon change (hidden in the worker).
6. PC side: decode/convert on a thread, scale cheaply (pygame.transform.scale not smoothscale); check CPU (not measured).
7. Read seq first (`dd bs=16 count=1`) instead of `stat` string compare: no real gain (mtime already works).
Cheapest safe: 1+2 first; the quickest check is the live timing below.

## Live measurements that settle this (main chat)
1. Goggles, bars on air: read seq (16-byte dd, od) for 10 s: daemon seq/s (expect ~10).
2. Copy a bars canvas and a spectrum canvas to /data/local/tmp/odji/t_bars.bin / t_spec.bin; `time gzip -1 -c t_bars.bin | wc -c` x5: goggles gzip time and size.
3. `adb exec-out cat t_bars.bin | pv > /dev/null` vs `cat` of the gz: raw adb throughput.
4. Compare with the viewer fps (V:143-144) in the same minute.
