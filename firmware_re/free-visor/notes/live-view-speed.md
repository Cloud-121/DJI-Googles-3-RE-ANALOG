# live_view.py speed (2026-12-07)

## Measured (PC <-> goggles over adb, fw 1600; pygame 2.5.2)
| item | before | after |
|---|---|---|
| one `adb exec-out cat canvas` (921 KB) | 0.22 s (so max 4.5 pulls/s) | - |
| `adb exec-out gzip -1 -c canvas` (34 KB when picture is mostly flat) | 0.127 s | - |
| header only (`head -c 64`) | 0.083 s | - |
| empty `adb exec-out true` (process start floor) | 0.033 s | - |
| persistent stream, gzip on each mtime change | - | ~6 frames/s capacity (8 s test, 931 KB decoded each) |
| numpy RGB unpack + make_surface | 0.73 ms | frombuffer BGRA: 0.02 ms |
| smoothscale 640x360 -> 1280x720 | 1.2 ms per loop | 1.2 ms only on a new frame / resize (scale() would be 0.45 ms) |
| UI loop blocked by adb? | YES: every loop did a 0.2 s adb pull in the UI thread (plus a sha256 adb call every 5 s, another ~0.1 s stall) | no: reader and build-name threads; UI loop 198 iterations/s, worst gap 5.5 ms |

Decode/scale cost is negligible (<2 ms); the cost was the blocking per-frame adb process and the 921 KB transfer.

## What changed
- `Frames` thread: ONE persistent `adb exec-out` runs a shell loop on the goggles (toybox `stat`, `gzip` -- both already there, nothing installed):
  when the canvas mtime (ns) changes, send `gzip -1 -c` of it; otherwise sleep 20 ms. PC splits the concatenated gzip members with zlib and keeps only the newest frame. Seq-unchanged frames are never sent (mtime check instead of a header pull, which costs 0.08 s per try).
- `Build` thread for the daemon sha256 (no more UI stall).
- Surface built straight from the buffer; scaled copy cached.
- All features kept: status line, STALE, build name, S/F/Q, "waiting for goggles" (shown when the adb stream is down; reconnect every 1 s).

## Live result (honest)
The goggles' daemon was running during my tests but wrote only ~2-3 new seq/s (bursty, another helper is swapping it). Over 12 s:
old method 2.0-2.5 distinct seq/s, new stream 2.0-2.8 distinct seq/s: equal, because the SOURCE is the limit at that rate.
Possible leftover cost: gzip on the goggles uses CPU (about 0.1 s per frame) next to the decoder. If the other helper sees decoder slowdown, change `gzip -1` to plain `cat` in `Frames.SH` (then ~0.2 s/frame, 4.5/s max).

## Borrowed / considered
- fpv-wtf/voc-poc (and voc-web): sends magic 0x524d5654 to the goggles' USB bulk endpoint, then reads the goggles' H.264 of the RECEIVED FPV video. Goggles V1/V2 era. Different data (not our canvas file) and needs the goggles' USB mode; not usable for the canvas. Verdict: skip.
- Ammaar-Alam/goggles-bridge, Bruhkay Goggles-3 streamer, gogglecast: PC -> goggles (screen into goggles) via libusb bulk; wrong direction. Skip.
- adb `screenrecord` / h264 of the goggles' own display: not tried (the canvas file is already the exact picture; H.264 would add encode latency and CPU on the goggles). Skip.
- adb forward socket + tiny streamer: equivalent to what I did with `exec-out` (one persistent pipe); no helper script or open port needed. Done in a lighter way.
- tinkerglass (tinkerglass-org/tinkerglass, fw 1600 validated) and eyepiece-pc: control link `host/core/src/link.ts` (protocol on two USB control interfaces, `ReadFile` pieces of 12 KB, topics/events) plus `mods/pcdisplay/bridge/usb_bulk.c` for video PC -> goggles. The control link has ReadFile, so it COULD read the canvas file over USB without adb, but it needs tinkerglass USB mode (conflicts with adb mode, not verified together) and 12 KB pieces are no faster than one adb stream. Verdict: not worth it for this; adb stream is enough. Only re-look if adb itself becomes the limit.
