# OpenDJI forks/branches/PRs: anything that raises the analog picture rate? (2026-12-07/08)

Answer: YES, one real lead, plus two minor ones. Nothing is measured on hardware by anyone.

## Coverage (gh read-only)
- Upstream LAP87/OpenDJI: 1 branch (main, c140dbf 2026-12-07 11:56Z). 13 PRs (#3-#13 open, no closed), 2 issues, Discussions disabled. Only PR comments 5, 9, 12 and issue 2: none about speed.
- Forks: 45 listed now (the 12-07 report had 43; new: Riebart/OpenDJI, savas8008/OpenDJI, both 0 commits ahead). All 45 branch lists pulled (58 branches total, branches.tsv).
- Compared every branch to upstream main (compare API). Branches ahead of main: SlayMedia feat/sdr-safety-guards (22 ahead), feat/menu-bridge (1); FelipeCris 6 contrib/* (3-7 each); MacieGx main+3 branches (1-4); nomfpv contrib/offline-elf-validation (1); lustered main (1, docs only). All other forks: 0 ahead (plain mirrors).
- Note: AndriiShramko has only main (the recon/phase1-goggles3 branch is not there now; mulasnet/OpenDJI returns 404). GitHub code search for CMD_FM_DEMOD found nothing outside these.
- Not reachable: none failed. Not read in full: MacieGx/nomfpv/lustered/FelipeCris docs-only branches (checked by commit titles + file lists: recon docs, menu RE, ELF validation, firmware research; no SDR speed content).
- Freshness: SlayMedia pushed 2026-12-08 05:20Z, after the earlier default-branch pass; those commits are on the NON-default branch feat/sdr-safety-guards (PR #11), so the earlier pass missed them.

## Hits
### 1. BORROW (idea) / MAYBE (code): SlayMedia/OpenDJI, branch feat/sdr-safety-guards (PR #11), MIT
Commits 6e7d941 and 7f7c9fd (2026-12-08), read in full for the hook part.
- sdr/s2_ap_hook.c (in 6e7d941): new M7 commands CMD_FM_DEMOD=16 (capture I/Q, FM-demod on the Cortex-M7, send int8 baseband, optional decim 1/2) and CMD_FM_DEMOD_STREAM=17 (continuous DMA ring at 0x00180000 bytes read live, cross-product discriminator `pi*cq - pq*ci >> shift`, int8 out, usb_send_all in chunks). Function run_fm_demod_capture at diff line 56, run_fm_demod_stream at ~line 135.
- sdr/fm_cvbs_demod.c: fm_cvbs_process_bb8() feeds int8 baseband straight into the CVBS pipeline (skips ARM discriminator).
- 7f7c9fd sdr/s2_sdr_daemon.c: g_radio_demod flag, "set-demod radio|arm" in analog.cmd; sends CMD_FM_DEMOD instead of CMD_IQ_CAPTURE.
- Why it matters: it attacks our dominant cost (USB 181 ms). 4 B I/Q per sample becomes 1 B (0.5 B at decim 2), so the same window is 4-8x fewer bytes. Rough arithmetic from our numbers, NOT measured: 16 ms window = 245760 samples -> 245 KB (decim1) or 123 KB (decim2) = ~10-25 ms at 10-14 MB/s, i.e. the cycle could fall from ~255 ms to ~60-80 ms (12-16 pictures/s) even in capture mode; STREAM mode removes the capture gap altogether.
- Claimed: "real-time 60 fps streaming at 7.68 MB/s". Measured: nothing; commit authored by an AI session (Claude-Session trailer), no hardware log. Treat as untested.
- Risks: runs on the radio's M7 hook (flash/inject path, not just ARM daemon); decim 2 from 15.36 MSPS halves bandwidth (7.68 MSPS FM-CVBS is tight for colour, our BW3 tests exist); the cross-product has no amplitude normalisation in stream mode (AGC/level changes scale the output); capture variant divides by energy. The M7 must keep up (they claim ~8 cycles/sample). ring reads use word_off for antenna select (single antenna only; diversity disabled in this mode).
- Verdict: BORROW the architecture (move discriminator + decimation to the M7, int8 over USB). MAYBE for the exact code: review before flashing, test CMD_FM_DEMOD (capture) first, measure USB bytes/s and M7 load. Compare against our own fast-analog-decode-sdr.md rxdfe/decimation notes before duplicating.

### 2. MAYBE: SlayMedia same branch, 1bcec10 (read in full) + b4c44bb (snippet)
- 1bcec10: ANALOG_IQ_BYTES 0x1e0000 -> 0x0f0000 (16 ms -> 8 ms window), removes the 30 ms sleep after each frame, sdr_view poll 20 Hz -> 500 Hz (mods/mods/sdr-view/sdr_view.c). Claimed "~120 fps theoretical" - wrong for us: that ignores USB (983 KB at our ~11 MB/s is ~90 ms), so it would roughly halve the cycle, not give 120 fps. But halving the window is a legit quick test: half a field per capture, picture rate up, and the existing "WAIT_ACTIVE" ideas apply. Our daemon still has 0x1e0000 at s2_sdr_daemon.c:501 and the 30 ms sleep is worth checking.
- b4c44bb: skips FFT spectrum + FM scope when video is active ("saves 8-36 ms per frame"), reuses a 4096-sample DC estimate instead of the full-capture DC loop, per-line antenna diversity (dual-antenna capture amask 0x0c doubles USB bytes: slower, not faster).
- 7f5dc50: interpolates missing scanlines in the blit (picture quality, not rate).
- Licence MIT. Verdict: maybe for sleep removal, skip-FFT, DC estimate (cheap, safe). Window-halving is a test, not a fix.

### 3. MAYBE: FelipeCris, branch contrib/analog-v2-vop-and-sdr-improvements (PR #6), MIT
- d4fca1c sdr/fm_cvbs_demod.c: removes per-sample fast_sinf/cosf in chroma, zero-copy fm_cvbs_process_i16_strided() with inline DC subtraction. Measured on HOST x86 (gcc -O3): 212 -> 326 fps NTSC 15.36M (+54%), 539 -> 610 fps 7.68M. Not on-device; does not touch USB. Our demod is 52 ms of 255, so a 1.5x gain here saves ~17 ms.
- 5f74f3e sdr/s2_sdr_daemon.c: removes sleep_ms(30), skips FFT/waterfall when locked, -2.95 MiB BSS by dropping g_demod_iq/rot_tmp. IQ_FLAG_WAIT_ACTIVE=0x80000000 capture flag in s2_ap_hook.c (aligns capture to active video; helps quality/usable window).
- Verdict: maybe for the strided/no-trig demod (diff already in opendji-forks/felipecris_pr6_analogv2_demod_daemon.diff). Not a USB fix.

## Searched, nothing found
Terms checked across all branch diffs/PR text/issues: fps, frame rate, async/bulk URB, libusb, prefetch, double buffer, ring buffer, DMA, NEON/SIMD, atan2, threads, CIC/decimation/rxdfe. Only hit 1 (decimation + ring DMA on M7) and the sleeps/FFT-skip above. No fork uses async URBs, double buffering, threads or NEON for the analog path. Other forks (mirrors) have nothing ahead of upstream. Issues #1, #2 and PR comments are unrelated (RCE probe, bind question, hardware-verify advice).
Beyond OpenDJI: no links to external RCGroups/Discord threads in the PRs/issues read.

## Next steps (not done, goggles untouched)
1. Diff SlayMedia 6e7d941 hook code against our sdr/s2_ap_hook.c; port CMD_FM_DEMOD (capture) first; measure bytes and ms per window.
2. Try 8 ms window + no sleep in our daemon.
3. Pull Felipe's strided demod for the 52 ms stage.

Reused/Adapted/New: New (gh API listing, compare); reused the earlier REPORT.md/forks.tsv fork list and the .diff files there as the baseline.
Files made:
Revert: nothing changed except adding files; delete the files above to undo.
