# Decoder fixes 11-14 (private sync 3, 2026-12-07 evening to 2026-12-08 01:00)

Continues `decoder-fixes-5-to-10.md`. Patches: `../decoder/colour-fix.patch` = STANDARD, includes fix 11;
Update (sync 4): the standard is now fix 14 with `set-gate 0` and a fixed antenna, and `../decoder/colour-fix.patch`
holds fixes 1-14 (fix 11 patch: `../decoder/older/colour-fix-fix11.patch`). See `radio-gate.md`. Per-fix detail notes: `fix11.md` ... `fix14.md`.
What is proven where is spelled out per line: "live" = run on the goggles with the ESP32 test transmitter sending bars,
"host" = run as an x86 test build, "built" = only compiled.

| Fix | What | Proof |
|---|---|---|
| 11 | two demod/render worker threads (`set-workers 1\|2`), atomic hand-shakes, 3-buffer rotation | host: order/seq tests pass for workers 1 and 2, thread sanitizer clean; live: see below |
| 12 | `set-gate 0\|1`, `set-workers 1..3` | host: workers 1-3 pass; live: see below |
| 13 | `gate-scan N`, `set-phase`, `mem-survey` | `gate-scan`: host + live; `set-phase`, `mem-survey`: host/built only |
| 14 | `r32` / `w32` memory peek/poke, data memory only | host parser tests pass (24 line cases); live: used for the slot-flag test only |

## Live results (bars on air, presend 1, sleep 0, window 30, radio demod)
- Fix 11 (`fix11_live_2325.txt`): workers 1: 9.73 seq/s; workers 2: 9.92 and 9.97 seq/s. No real gain in rate: the two
  threads removed the join wait (22 ms to 0), but capture and demod each got slower (CPU/USB contention). The limit is the
  radio turnaround per window, not the decoder. Radio-locked share rose from 74 % (184/248) to 87-89 % and the picture
  looked smoother watched live, so two workers became the STANDARD (`tools/swap_daemon.sh` with no arguments; the old
  fix 9 standard is `swap_daemon.sh --onradio fix9`).
- Fix 12 (`fix12_live_2347.txt`): workers 2, gate 1: 11.19 seq/s, 155 KB per window, 80 % locked. Gate 0: 16.43 seq/s but only
  98 KB per window and 53 % locked, i.e. less video per second. Workers 3, gate 0: 17.64 seq/s, 73 KB, 41 % locked.
  Workers 3, gate 1: 11.24 seq/s, no change. Verdict: `set-gate 0` only makes more partial windows (it looked smoother watched live,
  so it is kept as a switchable option, not the default). It also shows the receiver really is gated (see below).
- Fix 13 (`gatecycle_bars_on.txt`, `_off.txt`, `gatecycle_live1.txt`): the receiver's listen cycle is 507 ms, three parts of
  about 169 ms (dead / weak / strong). Full discussion, the other leads and the plan: `radio-gate.md`.
- Fix 14 (`peek_slot_live1.txt`): reading the live scan-slot words worked; clearing the slot-1 flag word (read-back
  verified) changed nothing measurable (21.85 to 22.39 seq/s, noise level).

## Not proven / not done
- `set-phase` (time the capture to the cycle) has only a host model: it says the ceiling is one window per cycle anyway.
- `mem-survey` (find free radio RAM for a second capture buffer) was never run live.
- `set-double` (back-to-back double capture) was left out: the free radio RAM it needs was not found.
- No fix here has been tried with a real analog camera and VTX.

## How to repeat
1. Patch an OpenDJI checkout as described in `../decoder/README.md`, build the daemon (or `sim/build11.sh`, `sim/build14.sh`,
   which also check the toolchain by rebuilding the earlier steps), push it as `/data/local/tmp/s2_sdr_daemon.fix11` (resp. `.fix14`).
2. `OPENDJI=/path/to/OpenDJI tools/swap_daemon.sh` for the standard.
3. Live scripts with the test transmitter attached: `tools/live_fix11.py`, `live_fix12.py`, `live_fix13_scan.py`,
   `live_fix13_scan2.py`, `live_fix14_slot.py` (run from the repo root; they call `tools/swap_daemon.sh`).
4. Host tests: `sim/fix11_hosttest.sh` ... `fix14_hosttest.sh` build a test binary (`WORK=dir` for the output place), then run
   `dir/ht 40` (fix 14) or see the script comment of each.
