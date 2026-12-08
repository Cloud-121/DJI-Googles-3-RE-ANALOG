# fix11 = fix10 + two demod/render worker threads. STATUS: BUILT + HOST-TESTED (not run on the goggles)

Delivered: sim/s2_sdr_daemon_fix11.c, sim/build11.sh, sim/fix11_hosttest.c + fix11_hosttest.sh (host proof).

## Findings that shape the design (checked in fix10 source)
- Worker state shared with render: g_demod (fb, levels, colour lock), div, frames, ever_had_cvbs, last_cvbs_us, g_canvas (single global, holdover snow overlays the previous picture), g_psd/waterfall (raw path only).
- fm_cvbs_discontinuity() is called before every window, so only slow state (level tracking, colour lock, fb/row age) carries over.
- d4fca1c maths is ALREADY in fix9 demod (rotation recurrence in decode_scanline lines ~229 and ~403, strided zero-copy API). Nothing to port; the "faster demod" toggle is skipped for that reason (grep fast_sinf in fm_cvbs_demod_fix9.c vs felipecris_pr6 diff).
- No qemu-aarch64 on the PC: the aarch64 binary cannot run on host. Host proof must use a HOSTTEST build (x86 syscall numbers + pthread start_thread, ODJI_DIR overridable), which is in sim/fix11_hosttest.c.

## Chosen design (decided, code partly written)
1. Own demod state per thread (g_dm[2], g_dinit[2]); chosen over in-order hand-over because hand-over would serialise the 44-49 ms demod (bound 47 ms) while per-thread state keeps full parallelism; windows are already independent pieces (discontinuity). When state must be shared (first lock via raw path on slot 0, or set-workers 1->2) slot 1 is seeded by copy from slot 0 after a full quiesce (g_seed1).
2. Phase 1 (demod, parallel) / phase 2 (holdover+diversity decisions, render_canvas, write sdr-canvas.bin, frames++) strictly in ticket order (g_pub). So seq is monotonic and canvas never goes backwards; phase 2 keeps the single g_canvas.
3. 3 capture buffers rotate (g_wr = (g_wr+1)%3, presend buffer (g_wr+1)%3). No new USB code: sync reads <=64 KB as before, no URBs.
4. Capture loop: dispatch window k-1 at pass start, capture k, presend, then collect oldest until in-flight <= nw-1 (nw=2: one job stays in flight across the next capture; nw=1 = fix10 flow).
5. Quiesce (join all) before: raw-I/Q jobs and the first radio job after one, any menu/analog.cmd command, mode != analog, a diversity probe (retunes antennas). Raw path always on slot 0.
6. set-workers 1|2 (default 2); 2->1 copies latest demod state into slot 0.
7. timing.txt: keep all fix10 fields, add workers= job_t0= job_t1= jobs_t0= jobs_t1= join_blocked= slot_busy= (slot_busy loop carries a GUARD comment: normally 0; counts capture loop waiting for a busy thread).
8. process_iq_frame uses g_dm[0] explicitly; process_radio_frame(dm, dinit, ...) takes its state; g_rad_n/g_rad_ok atomic adds; `#define g_demod (*g_dp)` for render/status.

## RESULT (2026-12-07)
sha256 of the fix11 daemon (sim/build11.sh) = 2fb05a254b990555334cf8b667743a5ac5040b7087c89b7242137bad05b523d1 (static aarch64, same flags as build10; build11.sh also rebuilds fix10 = 5988a34d..., matches the build used on the goggles).
Host test (x86, -DHOSTTEST, pthreads; same daemon source; sim/fix11_hosttest.sh; synthetic CVBS FM-baseband windows through real process_radio_frame + render_canvas + write sdr-canvas.bin; modelled demod cost via g_host_spin_us, capture modelled as 20 ms sleep; run order 1,2,1,2):
- demod 45 ms model, 240 windows: workers=1 47.2 ms/window, workers=2 23.8 ms/window (both repeats). Job time 46.9 vs 46.9-47.0 ms (equal). Overlap: 239/239 job pairs overlap with 2, 0 with 1.
- demod 25 ms model: 27.4 vs 20.3 ms/window (limited by the 20 ms capture).
- seq: strictly +1 per window, never decreasing, publish times in ticket order, 0 violations in all runs (>=200 windows each). A separate polling thread read byte 12 of sdr-canvas.bin ~60-95k times: 0 backwards steps.
- TSAN (clang -fsanitize=thread, 200 windows): 0 data races; only 2 'thread leak' reports (test harness never joins the worker threads). First TSAN run before switching go/done/g_pub to __atomic acquire/release showed races on those flags (false positives of the plain-volatile handshake); fixed in source.
- Recorded dump captures/live_ab_audio/0_A.bin loads and runs (order/seq PASS) but its content does not look like clean I/Q, so hsync lock on real data is NOT PROVEN; real demod cost on the goggles (A53) is NOT PROVEN, only modelled.
NOT PROVEN: aarch64 binary never run (no qemu, offline); clone() thread start (host uses pthread_create instead); set-workers command, probe/command quiesce, mode switch, raw->radio transition paths are compiled but not exercised by the host test (only the steady radio path was).
Risks before pushing: BSS +~4.7 MB; each thread has its own colour-lock state (converges separately; first slot-1 job seeds from slot 0); a probe or a command quiesces (stalls one window); main thread reads div/frames/last_cvbs_us (aligned u32/u64, plain reads) while a job may be in phase 2: benign, not TSAN-tested. Revert: bin/s2_sdr_daemon.fix10 is untouched; use set-workers 1 for fix10 flow.

## Reused/Adapted/New
Reused: fix10 daemon + build recipe (unchanged flags), fix9 demod (unchanged), clone() thread start. Adapted: worker_job split into phase 1/2. New: slots/tickets/quiesce, set-workers.

## Live result 2026-12-07 23:25 (notes/fix11_live_2325.txt)
presend1 sleep0 window30, bars on: workers1 9.73 seq/s, workers2 9.92 / 9.97 seq/s. NO real gain.
Two workers removed join_wait (22 ms -> 0) but the capture itself got slower: hdr_wait 27 -> 39-45 ms, cap_step 68 -> 86-92 ms,
and per-job demod rose 43 -> 51-61 ms (CPU contention: the two threads slow each other / the USB side).
Verdict: the limit is now the radio turnaround per window (hdr_wait + payload ~ 70-90 ms per 16 ms window), not the decoder.
Goggles put back on the STANDARD (fix9, swap_daemon.sh --onradio fix9). fix11 kept for later (it later became the standard, see below).

## 23:35 made the STANDARD (it looked smoother watched live; may matter more later; checked: right)
Rate equal (9.7 vs 9.9 seq/s), but radio-locked share rose: workers1 184/248 = 74%, workers2 234/268 = 87% and 226/253 = 89%
(deltas of demod_radio_locked/frames in notes/fix11_live_2325.txt), reply_bytes 138 -> 155 KB per window. seq/s does not measure
frame spacing or lock, so "same rate" undersold it. And once the radio hand-over gets faster, the decoder is the limit again, which
is exactly what two workers fix. tools/swap_daemon.sh no args = fix11 + radio + presend1 sleep0 win30 workers2 (old script, not published:
undo = `swap_daemon.sh --onradio fix9` + `set-demod radio`).
