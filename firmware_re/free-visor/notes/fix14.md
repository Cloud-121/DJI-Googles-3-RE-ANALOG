# fix14 - fix13 + analog.cmd `r32` / `w32` (offline-built, NOT run on the goggles)

Source: sim/s2_sdr_daemon_fix14.c (= fix13 + one block before c_main, one parser branch, one call in the gate-scan block).
Build: sim/build14.sh -> build14/d14. Host test: sim/fix14_hosttest.sh.

sha256 fix14: d6d2c0d4c52ba15d580fac46c407cdb398ede88abc3cddabb5809b6dae8db447
build13 still reproduces: fix13 = 9a9ddd76bafef907d8ed4c3d644a4023c9cd58c0e1ba9f8556c6da668fb8a74a, fix12 = 4c1f07c9... (cmp equal). No compiler warnings printed.

## Commands (write lines to /data/local/tmp/odji/analog.cmd like the other commands)
- `r32 ADDR [COUNT]`  hex ADDR (4-aligned), COUNT 1..64 (default 1). One CMD_R32 call. Appends `<unix-sec>.<ms> r32 0xADDR 0xVALUE` per word to /data/local/tmp/odji/peek.txt (append mode; same dir as gatecycle.txt).
- `w32 ADDR VAL`  hex. Accepted only if ADDR is 4-aligned, in 0x71200000..0x712FFFFF, and s2_is_write_forbidden(ADDR)==0 (TX chain 0x52080000..0x520A0000, CP/TX 0x50013150..0x50013160; copied from OpenDJI s2_addr_guard.h, MIT). Reads old via CMD_R32, writes via CMD_W32, reads back (the W32 reply) and re-reads via CMD_R32. Log line: `w32 0xADDR old 0x.. new 0x.. readback 0x.. reread 0x..`.
- Every refusal is logged: `REFUSED 'w32 71030124 1': outside 0x71200000..0x712FFFFF (L1C DTCM only)` (also: not 4-aligned, bad ADDR, bad or missing VAL, COUNT not 1..64, range wraps, peek queue full). Hook-side failure: `r32 FAILED ... status=0x..`, `w32 ABORTED`, `w32 FAILED`.
- The hook itself also refuses r32 outside its read windows (s2_addr_guard.h) with status 0xe0000002: logged as FAILED.
- Threading: the parser only queues (max 16). The queue runs on the USB-owning main thread in the same block as gate-scan/mem-survey, after quiesce_all() + drain_keep(fd), between windows. Capture request ordering/seq is not touched. With no r32/w32 line nothing new runs (g_peek_n == 0 and g_peek_dropped == 0 are the only added checks per pass).
- GUARD (added): PEEK_MAXCNT 64 = the per-command word limit; it sizes the stack/log buffers; over-limit lines are refused and logged, not clamped. 2026-12-08.

## Test result (host, x86, same source)
`sim/fix14_hosttest.sh` then `ht 40`: "fix14 peek parser tests: PASS" (24 line cases: accept r32/w32 incl. first and last DTCM word; refuse count 0/65, unaligned, 9-digit address, missing VAL, ITCM 0x71030124, 0x71300000, TXDFE 0x52080000, CP/TX 0x50013150; non-peek lines like `set-mode analog`, `gate-scan`, bare `r32` fall through; TX predicate edges; queue fills to 16 then counts drops), plus the fix13 unit tests and workers 1/2/3 order/seq run: "RESULT: PASS (order/seq)".
NOT tested: the USB part (run_peek_queue against a real hook) - needs the goggles.

## Does the hook rewrite the scan slots 0x71286ab0..0x71286ac8? (s2_ap_hook.c, TARGET_G3_1400 build; build.sh:34 builds the G3 blob with that define)
YES, but only on specific requests, not on every capture window:
- tune_5g_sync() lines 205-214 (writes at 211-214): 0x71286ab0 = bw0|nf, 0x71286ab8 = flg|(nf<<16), 0x71286ac4 = bw0|nf, 0x71286ac8 = bw1|nf. Called from CMD_TUNE_5G (line 905) and CMD_SCAN_CH (line 929). The gate-scan 1 ms probes are CMD_SCAN_CH, so each of them rewrites the nf halves (same value, no settle).
- set_bw_code() lines 171-186: rewrites bw halves of 0x71286ab0, ac4, ac8 and writes 0x71286abc whole. Called from CMD_SET_BW (917), run_iq_stream_raw (410) and restore_digital_stock (198, via 189-203 which also writes all five slots at ~191-196 constants).
- Consequence: a w32 to the nf halves of ab0/ab8/ac4/ac8 is overwritten at the next tune/scan_ch/set-bw/restore; the bw (upper) halves of ab0/ac4/ac8 survive tune (it re-reads and keeps them) but not SET_BW/restore. 0x71286abc survives tune. Plain IQ_CAPTURE windows do not rewrite them (grep: only the callers above).
