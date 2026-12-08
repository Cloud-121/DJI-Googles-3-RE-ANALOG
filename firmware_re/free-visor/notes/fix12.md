# fix12 = fix11 + set-gate, set-workers 1|2|3, t_req_hdr. STATUS: BUILT + HOST-TESTED (workers); set-gate NOT PROVEN (needs the live goggles)

Delivered: sim/s2_sdr_daemon_fix12.c, sim/build12.sh, sim/fix12_hosttest.c/.sh.
Defaults with no commands = fix11 (workers 2, gate 1). Build: aarch64 static, same flags; build12.sh rebuilds fix11 first and checks it equals the committed sha 2fb05a25 (it does).

## 1. set-gate 0|1
Flag = IQ_FLAG_WAIT_ACTIVE (bit31 of a3 of CMD_FM_DEMOD / CMD_IQ_CAPTURE). Per research/radio-turnaround.md: run_iq_capture
runs a "gate" loop on the radio, up to 9 x {1 ms probe capture + activity check}, before arming the real capture, so the window starts
only when the receiver is actually active. In fix11 the daemon sets it in every holdover/radio request (sf_arg, and the pre-send nsf).
set-gate 0 sends a3 = 0xffff in radio-demod requests only (both sites: the request built each pass, and the pre-sent next request;
they must match or the pre-send is thrown away as a miss). Raw I/Q requests (first lock, fallback) keep the flag. Gain expected: 2-3 ms if
the front end is not gated, up to 40+ ms if it is (the unexplained ~40-48 ms X in the research).
What could go wrong with 0: if the receiver really is gated (idle-scan style on/off cycle ~51/60 ms) the window may land in an off period:
empty/muted windows (low rms, radio-side rms-gate trims the reply => reply_bytes drops well below ~138-155 KB), stale-looking frames,
more holdover/stage-1/2 frames, locked share falling, rf_mute sleeps. If the signal is continuous nothing changes except being faster.
How to see it: timing.txt now has gate=0/1; compare reply_bytes, hdr_wait/t_req_hdr (should fall if the gate loop was costing time),
cap_step, period, and demod_radio_locked/frames in status. Revert live: `set-gate 1`.
STATUS: NOT PROVEN (no device offline). Only compile + logic read.

## 2. set-workers 1|2|3
Generalised, not special-cased: MAXW=3 slots/states/stacks; slot = ticket % nw; publish ticket order via g_pub unchanged; collect_oldest shifts a queue;
per-slot demod state g_dm[slot]; re-seeding via a bitmask g_seed (slot i copies g_dm[0] before its next job after a raw job or a worker-count change;
set_workers() first moves the latest state into g_dm[0]). I/Q buffers 3 -> 4 (nw jobs in flight + one being captured). Worker thread 2 is started
lazily at the first `set-workers 3`. set-workers outside 1..3 is ignored. Default stays 2.
Note: 3 workers on the 4-core A53 may well slow capture further (fix11 live: two threads already raised hdr_wait and demod time). Try only if the
decoder (job > ~2 windows) is the limit; timing shows job_t0/t1/t2 and join_wait / join_blocked / slot_busy.

## 3. t_req_hdr (timing.txt)
Average over 20 windows of: send start (s2_send entry) -> header fully read (s2_recv), measured by one subtraction (g_t_rh) taken right after the
header read, using the send time of that same request (with pre-send the send happened a pass earlier, so this includes the host work between;
that is the point: it is the true request->header turnaround). hdr_wait is still there (blocked time only). With presend on, t_req_hdr is about
the radio turnaround plus the time the host took before reading; it is not comparable with hdr_wait.
STATUS: compiled; logic only (host test does not run USB).

## Host test (sim/fix12_hosttest.sh [tsan]
`ht 240 40000 12000` (240 windows per run, runs workers 1,2,3,2,3,1; demod 41 ms, capture 12 ms):
w1 42.2 ms/window, w2 21.3, w3 14.3; publish_order_bad=0 seq_not_increasing=0 seq_step_not_1=0 in all six runs; overlap job k with k-1: 238-239/239,
with k-2 (needs 3 threads): 237/238 for workers 3, 0 for 1 and 2. Canvas poller: ~100k reads, 0 backwards seq. Mid-run switching 1->2->3->2->3->1 covered.
TSAN (same args): only 3 "thread leak" warnings, no data race. Also run with `240 25000 20000`: PASS both plain and tsan.
Not tested: set-gate, t_req_hdr values, real USB, raw-job interleave with 3 workers (same g_seed path as 2).

## Next steps
Live: push your fix12 build (sim/build12.sh) as /data/local/tmp/s2_sdr_daemon.fix12 (tools/swap_daemon.sh takes a daemon name; check it before use), A/B `set-gate 0` vs 1 at workers 2, read gate=, t_req_hdr, reply_bytes.
Undo: tools/swap_daemon.sh no args (fix11) / `set-gate 1`.

Reused: fix11 daemon + build recipe + host test. Adapted: slots/tickets/queue generalised to MAXW, seed flag -> bitmask. New: set-gate, t_req_hdr, set_workers().

## Live 2026-12-07 23:47 (notes/fix12_live_2347.txt), presend1 sleep0 win30, bars on
w2 gate1 11.19 seq/s, 155 KB/window, locked 217/270 = 80%   -> real video ~1.73 MB/s
w2 gate0 16.43 seq/s,  98 KB/window, locked 237/444 = 53%   -> ~1.60 MB/s
w3 gate0 17.64 seq/s,  73 KB/window, locked 197/475 = 41%   -> ~1.29 MB/s
w3 gate1 11.24 seq/s, 138 KB/window, locked 251/301 = 83%
Verdict: gate 0 = the win15 trap again (more, shorter, partial windows; LESS video per second, worse lock). Keep gate 1.
It also PROVES the receiver is gated: without the wait-for-active flag the radio returns partial windows, so the ~40 ms
request->header gap is the radio front end's own active/idle schedule, not our code. Next lever = keep the RX active
continuously (radio-side), not host tricks. Workers 3 = no change at gate 1 (radio-limited), kept available.
Goggles left on fix12 gate1 workers2 (== fix11 standard behaviour).
