# fix13 (2026-12-08) - offline build, NOTHING run on the device (all live parts NOT PROVEN)
Base fix12 (sha 4c1f07c9, reproduced by sim/build13.sh). No new command = fix12 behaviour (gate 1, workers 2; timing line unchanged).
Hook unchanged (no radio-side change at all). Files: sim/s2_sdr_daemon_fix13.c, sim/build13.sh, sim/fix13_hosttest.{c,sh}.
Undo: tools/swap_daemon.sh with fix12 (check script first) / no args = fix11 standard.

## Commands (analog.cmd), all default off
- `gate-scan N` (100..5000 ms): at the next analog pass (quiesce + drain like a diversity probe) sends back-to-back CMD_SCAN_CH (11)
  with a1=0x1e000 = 1 ms (15360 samples). Same call diversity_probe sends already; the hook's own gate probe uses the same 1 ms length.
  Hook side: tune_5g_sync(nf) writes the L1C scan-slot words with the SAME nf (no-op value, returns at once since CUR_NF==nf, no 35 ms wait),
  1 ms two-antenna DMA capture into the existing buffer, rms in a 32 B reply. No bulk payload, nothing written elsewhere.
  Residual risk: ~500-1000 identical slot-word rewrites in 1 s (diversity does one per 6-18 frames). Step = USB round trip (unknown, logged per sample).
  Output /data/local/tmp/odji/gatecycle.txt: header (period, min/max period, active_us, off_us, last_rise abs + phase, edges) then
  `t_us_rel rtt_us rms2_x100 rms3_x100 nsamp st active`. Threshold = geometric mean of min/max rms; edge needs 2 samples. Also loads P and E into set-phase.
  Host unit test: recovers period/active within ~1.5 ms on a synthetic 107.3/51.2 ms series; continuous signal -> "no cycle".
- `set-phase 1` (+ `set-phase-margin US` 4000, `set-phase-sync N` 10, `set-phase-period US`): radio-demod path only (needs set-gate 1).
  Gated window = fix12 behaviour and teaches the edge estimate E (capture start = header - 16 ms - 1 ms, minus 4 ms mean gate lateness; P refined, clamp +-0.3 ms/sync).
  Between syncs the request has NO wait-for-active flag and is sent (sleep) so the capture starts at E+margin+kP. A reply <80% of the best length forces a gated re-sync.
  Reset on channel change / set-phase 0. timing.txt adds (only when on): phase=1 ph_sync ph_ungated ph_partial ph_err_us_avg ph_err_last_us ph_wait_us_avg ph_L_us ph_P_us ph_margin_us; t_req_hdr unchanged.
  Host model (400 windows, true P 103/110/98 ms): 90-100% full windows, wall/window = P. NOTE the model says the ceiling is ONE window per cycle (1/P), so
  the gain is only the removed probe/8 ms slack and fewer partials, not more windows; real P decides (gate-scan first). Guesses to tune live: PH_TAIL 1 ms, PH_LATE 4 ms, L learned.
- `mem-survey`: READ-ONLY CMD_READ_MEM, 64 KB blocks over 0x73000000..0x73400000 (allowed by s2_addr_guard.h), 3 reads/block (2 back-to-back, 1 after 100 ms);
  memsurvey.txt per block: zero words, FNV, words changed 1-2 and 2-3. ~13 s without video. A bus fault on an unmapped block would hang the radio (power-cycle); the range is the hook's own allow-list.

## set-double: NOT IMPLEMENTED (deliberately)
- No safe 2nd buffer address is known: capture buffer 0x731d8000..+0x1e8000 (max), only 0x40000 above it in SHARERAM; lower 0x73000000..0x731d8000 unknown ("FREE?" guess in research/radio-rx-gating.md).
- Reuse variant does not fit: after capture A the M7 demod+USB send takes ~42-48 ms (radio-turnaround.md) before the buffer is free, capture B would start >60 ms after A at best; ON is ~51 ms. Raw read-out 73 ms: worse. Also needs a hook command for two captures per request (hook change = new file copy only).
- To decide: run `mem-survey` (and gate-scan). A block all-zero and unchanged in all 3 reads, 0x1e0000 B contiguous (30 blocks) below 0x731d8000 would be a candidate; still must confirm stock L1C does not use it (check across a lock/unlock, over a minute). Then a hook copy with CMD_FM_DEMOD2 (capture A, immediate B into 2nd address, demod both) is the next build.

## Host test (sim/fix13_hosttest.sh [tsan]
`ht 240 40000 12000`: workers 1,2,3,2,3,1: publish_order_bad=0 seq_not_increasing=0 seq_step_not_1=0 all six; canvas poller 103k reads 0 backwards. TSAN: 3 thread-leak warnings only. Plus unit tests above PASS.
Not covered by host test: c_main wiring (presend/phase wait/triggers) - compiled only.

## Recommended live order
1. swap in fix13 (== fix12 behaviour). 2. `gate-scan 1500` while locked; read gatecycle.txt (period, active, step). 3. `mem-survey` (optional, for set-double). 4. `set-phase 1`, compare seq/s, locked share, ph_partial, ph_err vs set-phase 0 (workers 2, gate 1). 5. If ph_partial high: `set-phase-margin` 8000 / `set-phase-sync` 5.
