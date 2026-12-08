# Canvas sender odji_canvas_tx (2026-12-07)
Cause (given): viewer's goggles loop gzips 921,664 B per frame (gzip -1 = 195 ms, raw adb = 158 ms) -> 3-4 fps.
Fix: tools/canvas_tx/odji_canvas_tx.c (freestanding aarch64, static, 7.3 KB, raw syscalls, no libc; same clang recipe as the daemon, notes/frame-rate.md:21; build.sh). Pushed to /data/local/tmp/odji_canvas_tx (daemon etc. untouched).
Loop: poll 64 B header every 3 ms; new seq -> read frame (re-checks seq after read, retries a torn read) -> RGB565 -> LZ4 block -> record `CTX1, seq, w, h, 64 B hdr, clen, data` on stdout. Test mode `-f FILE -n N` resends a file with bumped seq (full convert+compress each time).
No vendored lz4.c: none on the PC as source (only headers/.so), and a libc-free build needs own memcpy anyway; the encoder is ~40 lines following the public LZ4 block spec (credit Yann Collet, BSD-2 noted in the file). PC decode uses python `lz4` (already installed, /usr/lib/python3/dist-packages).
Changed-rows-only: NOT tried (not needed, target met).

## Measured (goggles, 50 frames, test mode)
| canvas | ms/frame | convert | compress | bytes/frame |
|---|---|---|---|---|
| t_bars.bin | 13.0 | 1.0 | 12.0 | 295,290 (raw 921,664; gzip-1 was 554 KB) |
| live sdr-canvas.bin (spectrum) | 2.9 | 1.0 | 1.9 | 423,836 (compresses worse than expected: noisy waterfall) |

## End-to-end on the PC (adb exec-out stream, same decode as live_view, 150 frames each, scratch/canvas-tx/e2e.py)
- t_bars-like: 19.1 frames/s; spectrum canvas: 16.9 frames/s. Target >= 10/s met. Link-bound (~5.8 MB/s / bytes).
- live_view.py own instance, 10 s, SDL dummy, live canvas, fast path: fps 4-7 (avg ~5.2). That equals the daemon's real spectrum-mode rate (seq 4454 -> 4479 in 5 s = 5.0/s); viewer is no longer the limit. NOT PROVEN at 10/s on live video: the ESP is off, so the daemon cannot produce 10/s video now; the viewer path has 17-19/s headroom.

## live_view.py changes
Fast path used if python lz4 imports AND `test -x /data/local/tmp/odji_canvas_tx` on the goggles (checked at each (re)connect); else old gzip path unchanged. RGB565 expanded to ARGB via a 65536-entry LUT on the PC (colours are 5/6-bit: slight quantisation vs the gzip path). Keys, status line unchanged. Added env LIVE_VIEW_LOG=1 printing fps each second. Fallback path not re-tested (code untouched, only selected by the check).

## Revert
live_view.py: `cp tools/live_view.py.bak-20261207 tools/live_view.py`. Goggles: `adb shell rm /data/local/tmp/odji_canvas_tx` (viewer then uses gzip). Running viewers must be restarted to pick it up.

Reused/Adapted/New: Reused daemon clang/lld recipe; python lz4 module; viewer reader-thread structure. New: sender + LZ4 encoder (spec-based, avoids libc), LUT expand, record framing.
Files made:
- tools/canvas_tx/odji_canvas_tx.c, build.sh, odji_canvas_tx (binary) - sender - kept
- tools/live_view.py (edited), tools/live_view.py.bak-20261207 - kept
Possible next: send 4-bit-per-channel or delta vs previous frame if noisy video stays over ~400 KB (link-bound); not needed at 10/s.
