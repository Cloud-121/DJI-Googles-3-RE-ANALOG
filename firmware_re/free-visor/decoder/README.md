# OpenDJI colour-decoder fix

`colour-fix.patch` changes OpenDJI (https://github.com/LAP87/OpenDJI) files `sdr/fm_cvbs_demod.c`, `sdr/fm_cvbs_demod.h`
and `sdr/s2_sdr_daemon.c`. Apply in an OpenDJI checkout prepared as in `../notes/reproduce.md`:

```
cd OpenDJI && patch -p1 < /path/to/free-visor/decoder/colour-fix.patch && cd sdr && ./build.sh
```

`colour-fix.patch` is the STANDARD build (private sync 4, 2026-12-08): fixes 1-14, details and proof level in `../notes/decoder-colour-fix.md`, `../notes/decoder-fixes-2-to-4.md`, `../notes/decoder-fixes-5-to-10.md`, `../notes/decoder-fixes-11-to-14.md`:
1. colour killer compares the burst with measured noise, hysteresis, higher chroma gain cap (on air: full colour);
2-4. interlace field-2 relock, vertical-interval blanking, line counter reset per capture window, H-sync re-phase after a gap;
5. V-sync from a train of broad pulses (cures a rolling picture caused by false V-syncs);
6. BANDAID: the first 5.4 ms of every window are skipped (unexplained start-up disturbance), `set-skip 0` disables;
8. demod + render in a worker thread;
9. opt-in on-radio FM demod (`set-demod radio`), which needs the hook from `onradio-hook.patch`: 10.37 seq/s vs 6.00 raw on air;
10. radio-mode pre-send / no sleep / window length options (`set-presend`, `set-sleep`, `set-window`);
11. two demod/render worker threads (`set-workers`, default 2): on air the frame rate is the same (about 9.7-10 seq/s) but the share of radio frames that lock rose from 74 % to 87-89 %, and it looked smoother watched live.
12-14. optional commands, which do nothing unless used:
    - fix 12: `set-gate 0|1`, `set-workers 1|2|3`. `set-gate 0` gives more but partial windows (about 16-17 refreshes/s in the first test, less video per second, worse lock). 3 workers: no gain.
    - fix 13: `gate-scan N` measures the receiver's listen cycle (run live: 507 ms, see `../notes/radio-gate.md`); `set-phase` and `mem-survey` are host-tested only, never run on the goggles.
    - fix 14: `r32 ADDR [COUNT]` / `w32 ADDR VAL`, radio data memory only, refused for code/TX addresses; used live for the slot-flag and gain-byte tests.

(Fix 7, async USB prefetch, did not work and is not in the patch.) After applying, push the built daemon to the goggles as `/data/local/tmp/s2_sdr_daemon.fix14` and run `../tools/swap_daemon.sh` (no arguments = the standard: fix 14, on-radio demod, `set-gate 0`, antenna fixed to the diversity pick; 20.2 canvas updates/s against 11.6 for the earlier fix 11 settings, measured once, three settings changed together). Known glitch: now and then the daemon drops to about 2 updates/s; run the script again (restart, not a fix; `../notes/radio-gate.md`).

`gate-tests/` holds two bring-up patches that were TESTED AND DID NOT HELP (one kills the radio until the next normal bring-up). Do not apply them for normal use.

Older patches, kept for reference: `older/colour-fix-fix11.patch` (fixes 1-11, the previous standard), `older/colour-fix-fix9.patch` (fixes 1-9, the one before) and `older/experimental-fix10.patch` (layered on that one; fix 10 is now inside `colour-fix.patch`).

Checks (2026-12-08): against the OpenDJI tree used here (main + PR #4/#5/#6 + PR #11 guards, files `sdr/fm_cvbs_demod.{c,h}`, `sdr/s2_sdr_daemon.c`), `colour-fix.patch` applies with `patch -p1` (dry run clean, result identical to `sim/s2_sdr_daemon_fix14.c` + `sim/fm_cvbs_demod_fix9.*` with the includes renamed). The patched demod compiles on the host with gcc. Building the daemon with OpenDJI's `build.sh` clang flags gives sha256 `edc797b0d90ab1f3a57b6d22cea9caf10e45a8a84598ed87f19630ffa9d22408`; `../sim/build14.sh` gives `d6d2c0d4c52ba15d580fac46c407cdb398ede88abc3cddabb5809b6dae8db447`, the same file as run on the goggles (the two differ only in file names in the symbol table; stripped they are byte-identical). The hook from `onradio-hook.patch` is unchanged (byte-identical to the blob used on air, sha256 `1474af3c78992ad6cc75171d50a88d7d4026d6ac7c5df51335b05ae1e7737cb9`). No fix has been tried with a real analog VTX.
`../tools/swap_daemon.sh` swaps a pushed daemon on the goggles and redoes the bring-up (needs `OPENDJI` set to your OpenDJI checkout).

The patched files remain under OpenDJI's MIT licence:

```
MIT License

Copyright (c) 2026 LAP87

Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to deal
in the Software without restriction, including without limitation the rights
to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is
furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all
copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
SOFTWARE.
```
