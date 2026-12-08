# OpenDJI forks / PRs / issues: any fix for our analog-decoder problems? (2026-12-07, read-only)

Upstream LAP87/OpenDJI: MIT, 162 stars, 43 forks, HEAD c140dbf (= our mirror, nothing newer). 13 issues/PRs, ALL open, no closed ones.
Branches upstream: main only. Method: gh api forks + compare (all branches of all 43 forks; table compare.tsv), then local clone diffs.

## Forks with commits ahead (everything else: 0 ahead; 12 forks are only behind)
| Fork / branch | Ahead | Relevant to 1-5? |
|---|---|---|
| SlayMedia/feat/sdr-safety-guards | 20 | YES, partly (below) |
| SlayMedia/feat/menu-bridge | 1 | no (menu) |
| FelipeCris/contrib/analog-v2-vop-and-sdr-improvements (PR #6) | 5 | partly (demod rewrite, no sync/interlace fix) |
| FelipeCris/contrib/vop-hardware-display-backend (#8), g3-1600-and-firmware-channel (#3), g3-menu-inject-support (#9), docs-dev (#7), g3-firmware-venc-usb-telemetry (#12) | 3-7 | no (docs, VOP display, menu) |
| MacieGx main, docs/g3-1600-recon (PR #5), fix/g3-1600-host-tools (#4), ui/mods-analog-chooser | 1-4 | no code for decoder; PR5 confirms live NTSC decode on 1600 at -38 dBm, falls back to FFT at -66 dBm. Issue comment asks for the build; none given |
| nomfpv/contrib/offline-elf-validation (#13) | 1 | no |
| lustered/main | 1 | no (1600 porting plan doc) |

Issues #1, #2 (questions), #10, #11 (SlayMedia safety guards) : nothing on decoder quality. No issue mentions moire, colour lock or vsync.

## Candidates (licence: all MIT, upstream licence; SlayMedia commits are Claude-authored)
### SlayMedia/feat/sdr-safety-guards (read in full: the 5 commits below; snippet only: the other 15 are safety/menu/root)
Diffs saved: slaymedia_<sha>.diff, slaymedia_sdr-safety-guards_demod_daemon.diff.
- 7f5dc50 scanline interpolation (fm_cvbs_demod.c/.h). Adds line_ok[y]; set in decode_scanline, cleared at each field start; blit fills a missing row with a weighted mix of nearest good rows above/below. Problem 1 (stale/missing rows): HIDES gaps cosmetically only (blit side). Our decoder-fix2 already clears the buffer and hides vertical-interval lines; line_ok + interpolation is a small, cheap add on top. Borrow: YES (tiny, ~35 lines), but it does not fix the cause (misplaced lines from window gaps).
- b85cd33 AGC override (s2_ap_hook.c on the M7 + daemon). New CMD_GAIN_CTL(15): M7 task rewrites a gain byte in g_link_ctx every 1 ms to beat the stock L1C AGC; daemon feedback every 4th frame aims rms_x10 1500..6000 (steps +-1..16). Problem 2 (level jumps): the idea is right (author states stock AGC targets 1554-1764/2047 and clips on wideband FM), but UNPROVEN: gain byte offset is a guess (default 0x11), G_LINK_CTX_BASE 0x712861ac is derived from 1400 scan-slot addresses, never verified on 1600, no measurements in the commit. Needs M7 hook changes (s2_ap_hook), i.e. new die image/patch. Borrow: the CONCEPT yes (probe g_link_ctx while the level jumps, see if byte 0x11 tracks); the code as-is NO (risky M7 writes, unverified).
- be8e853 drop overloaded frames: rms_x10 >= 10000 frames are not shown, last clean frame stays. Authors' own admission: ~3 fps of clean video "until real gain control works". Problem 2: masks it. Borrow: only as an optional filter (YES if we see clipped captures; cheap, 3 lines). Also adds TX write guard to GAIN_CTL (irrelevant to us).
- b4c44bb per-line antenna diversity + skip FFT in video + dual-antenna capture (amask 0x0c in AUTO). Chooses best antenna per ~976-sample chunk with a 4-sample I/Q crossfade. Might reduce level swings if the swings are antenna-chain differences/fades; does nothing for moire, vsync or gaps. The crossfade is a real hazard for FM (phase steps). Borrow: MAYBE; test-only, to check whether ANT2/ANT3 differ. Skip-FFT-in-video: yes if CPU matters.
- 1bcec10 capture window 16 ms -> 8 ms (0x1e0000 -> 0xf0000 B) and removing the 30 ms sleep. Problem 1: untested claim of "~120 fps". It halves the window (more edge gaps per second of video), the opposite of what we need. Borrow: NO.
- Moire (problem 4) and colour lock (3): no commit in this branch touches filters, burst or chroma.

### FelipeCris PR #6 (analog-v2) - read: commit messages, PR body, fm_cvbs_demod.h in full; the .c rewrite (475 lines) and daemon diff only skimmed (snippet only). Diffs: felipecris_pr6_*.diff
- d4fca1c demod rewrite: 5-tap linear-phase video FIR at >=12 MSPS, sync_h_ema (sync height tracking), sub-sample H-sync edge interpolation, precomputed timing thresholds, zero-copy strided API, SWAR vertical blend, PAL swinging-burst + 1-line delay. Claims NTSC +2.8 dB, +56% FPS (host test only: "ALL PASS"; no on-air proof). Problem 3/4/5: no NTSC colour-lock or interlace change visible in the header; the 5-tap FIR is a candidate to look at for the 2.92 MHz beat only if it has a notch (not checked: its coefficients were not read). Borrow: sub-sample edge interpolation + sync_h_ema = MAYBE for line jitter; PAL parts: no.
- 5f74f3e daemon: gate rms_x10 800 -> 80 (-65 -> -84 dBm), holdover with snow on fades (350 ms / 1500 ms), AUTO diversity, no sleep. IQ_FLAG_WAIT_ACTIVE (bit31 of capture sf_count) in s2_ap_hook: probes the O4 idle-scan active window before capture, plus a post-freeze out_st wrap fix ("no mid-frame seam"). This is the only upstream-side work aimed at problem 1 (windows with gaps / seams): YES worth reading closely (felipecris_pr6_ap_hook.diff ~lines 440-480) but it is "pending hardware test" and needs the M7 hook rebuilt.
- Vsync/interlace (problem 5): vsync detection at 13.5 us run + cooldown unchanged in spirit; nothing about field-2 half-line offset. Our decoder-fix2 is ahead here.

## Other sources
- Zeyphers/Rosiv-analog-rx: last push 2026-12-06 (d7208c5 "Related work", nothing since 12-04 code-wise; no licence; research dump, blocked at CP boundary). No decoder fixes.
- Same mirror memory note covers abdukir/mi9-wifi-fpv, shramko-analog, GxVRX: unchanged, not re-read.
- `gh search commits` partly done: fm_cvbs_demod, vsync, cvbs, colour/color burst, AGC gain, notch returned only unrelated repos (harrypm/MISRC-GUI + tbc-tools do FM/SECAM/NTSC chroma decode for tape RF: possible reference for chroma burst/dot-crawl filters, NOT read; AndriyYaremenko/fpv-video-stream has a synthetic CVBS+FM modulator test generator, NOT read). "6.5 MHz", "Sparrow2", "analog FPV decoder" searches hit the secondary rate limit twice -> stopped per the stop rule. NOT covered: those 3 queries.

## Verdict
Nothing fixes problems 3, 4 (colour lock, moire) or 5 (interlace/vsync). Problem 1 and 2 have partial/unproven ideas:
1. IQ_FLAG_WAIT_ACTIVE + wrap fix (FelipeCris 5f74f3e) - read before more gap work.
2. AGC concept (SlayMedia b85cd33): probe/override gain byte; unverified offsets.
3. line_ok + interpolation (7f5dc50) and overload-drop (be8e853): cheap cosmetic borrows.
Nobody (incl. Claude-written SlayMedia commits) has on-air proof; MacieGx PR5 is the only live on-air report (decode works at -38 dBm).

Files made:
- .../compare.tsv, forks.tsv - ahead/behind of every fork branch vs LAP87/main - kept
- .../slaymedia_*.diff, felipecris_pr6_*.diff, maciegx_pr5_recon_docs.diff - saved diffs of candidates - kept
