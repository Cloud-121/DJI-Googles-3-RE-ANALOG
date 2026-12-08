# Fast analog decode on DJI goggles: online research (2026-12-07/08)

Question: has anyone decoded analog FPV at 25-60 fps (or much faster than our 2-4 pictures/s) on DJI goggles, and how?
Method: WebSearch/WebFetch, gh API (issues, PRs, code search, repo trees/files). Angles used: English web, GitHub code/issue/PR search, press reviews, vendor site.
Not done (cap ~40 calls): fpv.wtf wiki deep-read, YouTube descriptions, Baidu/CN search. Forums: two WebSearch queries (N3 analog on reddit/rcgroups/intofpv; wtfos/Goggles 2 analog) returned only press and eBay, no forum thread on software analog; this says nothing about threads the search engine does not index, so a manual forum search is still open.
Local fork clones were not re-read.

## Short answer
1. YES on Goggles 3: a closed commercial plugin is reported (vendor-stated, unchecked) to do native analog at 50/60 fps DVR, ~20 ms average latency (8-12 ms claimed). No internals published, no source, so there is nothing to copy from it.
2. The FAST open decoder is not DJI: gilankpam/kepyur (GPL-2.0). It FM-demods + decodes NTSC/PAL colour from raw IQ at 20-40 MS/s at 50-60 fps, on a phone and a Quest 3S. Others reuse it (juliensnz Mac->Goggles 3 at 60 fps; abdukir Mi 9 phone Wi-Fi chip ~58 fps, 0.6 ms receiver latency). Its DSP takes IQ in and gives frames out; it does not care where IQ comes from. This is the one to borrow.
3. Nobody has N3/Goggles 2/Integra/V1/V2 analog receive in software. The commercial plugin (per press) does not support N3/G2/Integra/V2. OpenDJI is the only N3 work (I/Q capture, not a fast decoder).

## Likely cause of our 2-4 pictures/s (inference from OpenDJI numbers, check against our code)
- OpenDJI findings (sdr/rxdfe-and-iq-streaming.md, relevant lines read): single-antenna 15.36 MSPS is 245,760 samples per 16 ms capture, 32-bit words (16-bit I + 16-bit Q) = ~61 MB/s. USB path measured 25.5-27.5 MB/s (CMD_IQ_STREAM_RAW 25.52, bench 27.47). A continuous stream cannot fit: roughly 40% of the signal can reach the PC. The 16 ms window is about one NTSC field (16.7 ms), so back-to-back fields need gaps unless each window is a separate capture command (plus settle).
- The same doc: async SUBMITURB attempt stalled at 18 MB/s, sync 64 KiB USBDEVFS_BULK gave 25.5; pipelined async is listed as UNTESTED. 27 MB/s on a 5 Gbit link is low, so there may be headroom.
- Software decode is probably not the first bottleneck: kepyur decodes 1 s of 40 MS/s signal in ~75 ms CPU on a PC and ~500 ms on a Quest 3S core. At 15.36 MS/s that is about 2.6x cheaper. If ours is at 2-4 fps it is starved of data or slow code (other helper is profiling).

## Ranked finds

### 1. gilankpam/kepyur - docs/DEVELOPMENT.md + native/dsp/*  (commit bd401c4e0a0eed8d4669fdca9d3132200ed26568, GPL-2.0)
Read: DEVELOPMENT.md speed/latency sections and demod.cpp head = partial; README = snippet; rest of dsp/ not opened.
Verdict: MOST USABLE. C++ DSP, IQ in -> frames out, built for ARM64 (Android NDK), arm64 output checked under qemu. Our projects are private: copying is fine, keep GPL-2.0 header/credit.
Tricks to borrow:
- native/dsp/demod.cpp: block-wise (<=1024 samples), branch-free so the compiler auto-vectorises: DC removal by block mean, mix by precomputed rotation table (no per-sample sin/cos), halfband /2 decimation, discriminator with branch-free polynomial atan2 (err ~1e-4 rad). The old per-sample loop used a whole phone core at 40 MS/s.
- native/dsp/video.cpp, line_separator.cpp, sync_levels.cpp, burst_lock.cpp, deinterlace.cpp, field_rhythm.cpp, filter_colour.*: sync detection, colour-burst lock, field handling; float passes per line (luma, chroma, U/V, RGB as separate passes; old double arithmetic + ring masks per pixel were removed).
- Measured speedups (DEVELOPMENT.md): decode 226->89 ms/s (GCC), 248->75 (NDK clang) per second of 40 MS/s signal; Quest 3S cpu2 @1.65 GHz demod 309 ms, decode ~490-500 ms. Restructuring for vectorisation gave 2.2-3.3x.
- native/dsp/rings.h, acquire.cpp: ring/queue plumbing. kp_live --framed output (24-byte header KPF1, w, h, seq, decode time) and a latest-frame writer thread so a slow reader never stalls the decoder. Copy this for our canvas writer.
- channel_filter.h is credited to fpvDROID (another open analog decoder, not looked up).
- Caveat: lowest rate kepyur is tested at is 20 MS/s (web build). Ours is 15.36 MS/s (10 MHz filtered); untested whether its sync/colour logic holds. Colour subcarrier 3.58 MHz plus FM deviation likely wants wider RF bandwidth; 10 MHz may cost colour or cause moire (unverified guess, could relate to our moire issue).

### 2. abdukir/mi9-wifi-fpv (2026-12-07)
Read: README grep only (snippet).
Verdict: Closest architecture to ours: a vendor SoC's own radio exposes raw IQ via PHY debug capture, a continuous stream (120 MS/s complex summed to 40 MS/s) feeds kepyur's decoder; ~58 fps, receiver latency 0.6 ms mean (<2 ms max), display ~25 ms. Borrow: how it sums/decimates before the decoder and its capture ring. Proof that own-radio IQ -> kepyur decoder works at full rate.

### 3. juliensnz/goggles3-analog (2026-12-04)
Read: README via fetch (summary), kepyur/README.md in full.
Verdict: 60 fps, ~6 ms Mac-to-goggles, zero dropped frames via T3U Plus (RTL8812BU) -> kp_live -> x264 ultrafast zerolatency -> tinkerglass PC Display to Goggles 3. Not on-goggles decode, but relevant if we decode on the PC. Borrow: kepyur/kepyur-macos.patch (--rate 20 MS/s, latest-frame writer thread, --framed, --control retune over stdin), Sources/AnalogLink, BridgeKit. Lesson: 40 MS/s missed deadlines through libusb on macOS so 20 MS/s used; chip must be switched to USB3 (wsdr_usbmode). Patch is GPL-2.0.

### 4. LAP87/OpenDJI findings/sdr/rxdfe-and-iq-streaming.md + sdr/s2_ap_hook.c (CMD_IQ_STREAM_RAW=13)
Read: grep lines only (snippet); you already own this.
Verdict: our IQ source; states the limits: 25.52 MB/s zero-copy stream, ZOH duplication with 2 antennas (use single ant 0x04/0x08 for true samples), ring laps at 12.5 ms when writing a 14.22 MB/s stream file. Open PRs/issues (titles only via gh, 13 PRs + 2 issues) do not address throughput or decode speed.
Ideas (inference, nobody reported them): (a) pipeline 8-16 async URBs / larger transfers to pass 25.5 MB/s; (b) reduce on the Cortex-M7 before USB: decimate by 2 or pack 8-bit, or run the FM discriminator on the M7 and ship 16-bit real samples at 7.68 MS/s = ~15 MB/s, which fits (M7 cycle budget unknown); (c) pick a tap/bandwidth the link can carry continuously.

### 5. The commercial plugin (commercial closed plugin: press and review articles only)
Read: Oscar Liang x2 fetched (no technical detail); vendor page is login-only; fpvtopia returned 403; orcasfly/dronecamps via search summary.
Verdict: existence proof only: 50/60 fps, ~20 ms avg latency, 10-20 s start-up, Goggles 3 only. Same internal 5.8 GHz silicon, software demod. Nothing to borrow beyond "it is possible with this radio".

### 6. Skeptics: Twotoz/toz (page returned 404 on fetch, only seen via search summary), AndriiShramko/shramko-analog-fpv-link
Read: Shramko README snippet; docs/FEASIBILITY.md not opened. They claim raw IQ cannot be exported and USB is too slow. The first claim is contradicted by OpenDJI; the USB remark matches our arithmetic for full-rate 16-bit. Low value.

### 7. fpv-wtf/wtfos, Knifa/dji-moonlight-shim, IntoFPV threads
Snippet only. WTFOS: no software analog decode (V1/V2 use an external module; no plan for G2/Integra). dji-moonlight-shim feeds Annex-B H.264 into the goggles' hardware decoder via /dev/dmi_media_control: output path only.

## N3 / Goggles 2 / Integra / V1 / V2
No software analog decode found for any. N3: only OpenDJI (ZV300 root, IQ streaming). V1/V2: external module (hardware). G2/Integra: no analog.

## Suggested next steps
1. Measure what we receive: per 16 ms window, are all 245,760 samples valid and how long is the gap between windows? That separates USB/capture from DSP.
2. Try pipelined async bulk URBs (OpenDJI's untested item) or reduce on the M7.
3. Run our recorded captures through kepyur's decoder offline (resample to 20 MS/s if needed) for a quality and speed baseline, then port demod.cpp's blockwise structure.

Reused/Adapted/New: no code built; research only.
Files made:
