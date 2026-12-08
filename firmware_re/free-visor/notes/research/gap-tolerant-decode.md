# How others ride a video decoder through periodic receive gaps (2026-12-08)
Research only; our decoder not edited. Sources read (shallow clones: sdrangel 3723902d, ld-decode d6055b3, vhs-decode a801063, slowrx ca6d701, AnalogAscention 0a5e0c6).
Already covered elsewhere, not repeated: FPGA DPLL / learned line period / stream_gap reset (fast-analog-decode-sdr.md rank 1), AnalogAscention radio timestamps + diversity (web-closed-radio-sdr-tricks.md), Cloud-121 gate patch (notes/radio-gate.md).

## VERDICT
- The best find for OUR gap is AnalogAscention (GPL-3, same kind of "holes in the stream"): it keeps the line period learned over ~1 s through the hole, then pulls the first lines back with a 1/k averaging gain (not the slow loop gain). Code read in part.
- Our decoder does the opposite in the gap: fm_cvbs_demod.c:506-528 keeps counting fake lines/fields, after 10 missed lines drops lock and zeroes sync_thr_locked (line 514-517). A 169 ms gap is ~2600 lines. So every gap = lost lock + ~10 invented fields + a fresh re-acquire. This is a code reading, NOT PROVEN to be the main cause of the rolling.
- The old-TV answer (patents, SDRangel) is the same shape: a line-addressed frame store that keeps the old picture for rows that did not arrive, a free-running vertical counter, and a flywheel that only re-locks after N matches. All cheap to add.
- Nobody found has a decoder that SKIPS a known periodic gap by predicting it; the closest is "treat frozen/missing samples as gap" (AnalogAscention ardsp.h:13). Gap prediction from the 507 ms cycle is our own idea, NOT PROVEN.

## RANKED METHODS

### 1. Coast through the gap: freeze lock state, keep period, no fake fields  (AnalogAscention gap_coast)
- Source: AnalogAscention engine/ardsp.c:3978-3990 (gap_coast, read; comment 3960-3977 explains why: over a 400-frame hole the fast loop's line length drifted up to 61 samples = 7 us and the lock was lost). Uses slow line length ll_slow = lines' own spacing averaged ~16384 lines, applied only to lines inside the hole, only if it is within 0.1% of the loop value and has >=4096 lines. Hole is signalled by gap_gen/gap_ps/gap_pe (ardsp.c:83-85). GPL-3.0.
- Ours: s2_sdr_daemon.c already knows when a window is missing (its holdover code, lines 9-19, 112) -> add a call like fm_cvbs_gap(d, nsamples_or_unknown). In fm_cvbs_demod.c add the state: during gap do NOT run lines 506-528 (no missed_hsync++, no cur_line++, no frames_completed++, keep hsync_locked and sync_thr_locked). Keep nom_line_samples learned (separate slow average, new field).
- If radio gives a time stamp per window: advance line_pos by gap_len mod line. If not (we have none): just keep period and re-find phase (method 2).
- Test: sim with gap pattern 338 ms on / 169 ms off on a recorded IQ (idea from FPGA tb -DGAPEVERY, already in notes). Count lock losses per gap, before/after. NOT PROVEN.

### 2. Fast re-acquire after the gap: 1/k phase averaging  (AnalogAscention gap_rec)
- Source: ardsp.c:4158-4170 (read): after the hole, the k-th used sync edge is taken with gain 1/k (first edge = full correction, then running mean) with the period (ki=0) untouched, until 1/k falls to the normal loop gain. Reason in the comment: without it the loop needed ~100 lines to pull in a ~3-column offset = rows shifted sideways for half a field after each dropped frame (matches our "torn/rolling" symptom). Also ARDSP_GAPREC knob (0 off).
- Ours: in process_baseband_sample around the sync-edge phase update (find with fcat fm_cvbs_demod.c:379-505); add gap_rec counter set when a window starts after a gap.
- Companion: CA1139426 (TBC patent, snippet only): after a missed sync the mask window is removed ~80 us after the previous pulse so the next pulse only has to be inside a wide (15 us) window - i.e. open the sync search window right after a gap, close it again after N good pulses. Same idea as US5444743 (flywheel strobes replace missing pulses; re-sync to input after a set interval of no matching pulses; snippet only).
- NOT PROVEN for us.

### 3. Line-addressed persistent frame store: missing rows keep the previous picture, never snow  (SDRangel ATV, old dropout compensators)
- Source: SDRangel plugins/channelrx/demodatv/atvdemodsink.h:366-420 (processEOLClassic / processEOLHSkip, read): lines are written into the TV screen by row index (selectRow(rowIndex, subpixel offset)), swapBuffers only at the frame start; a row not written keeps its old pixels. GPL-3.
- Patents (snippets only): US2996576 (one bad line -> substitute last good line; several -> repeat last good line until fault ends), US5471250 / US5587804 / US5666458 (replace by line 1H earlier with chroma phase inverted 180 deg so NTSC colour stays right), US4731675 (chroma phase fix when interpolating 1H back), WO1987000383.
- Ours: fm_cvbs_blit_640x360 (line 608) and avg_argb_50_50 (603) and the apply_holdover_snow overlay in the daemon (notes/radio-gate.md says the snow on misses is a fake overlay). Replace snow by: keep the last good field in the buffer, overwrite only rows actually decoded, mark rows with a age counter; show the frame (or blend 50/50 old/new at the seam) at the end of each window rather than at each V-sync. Colour caveat: copying a row from the previous FRAME (525 lines) keeps NTSC chroma phase; copying from the line above (1H) needs the 180 deg inversion per the patents; do not copy from previous field of other parity without checking.
- Same family, "show last picture on fade": AnalogAscention aa_engine.h:96-103 aa_set_fade_hold(ms), (shows last picture instead of noise up to N ms), implementation track_fade/fade_vote ardsp.c:4447-4500 (a vote history of 32 lines; >=24 good = take a snapshot of levels/template every 32 lines, <=6 good + signal gone = enter fade flywheel, back when >=16 pulses in place; fade too long -> lose lock). Snapshot of the last good sync levels is what lets the loop restart at once. Ours: snapshot sync_thr, back-porch level, nom_line_samples, phase at gap start; restore at window start.
- Low effort, certain visible gain on freeze; does not fix tearing by itself. NOT PROVEN.

### 4. Vertical flywheel: free-running V counter + match/mismatch counters, ignore V-sync candidates that disagree  (TV patents)
- Sources (snippets only, not opened in full): US7362380 (vertical sync PLL goes free-running when line count cannot be decoded), EP0091445 / US4402011 (a number of matches to lock, a number of mismatches to drop), US5436668 / EP0592518 (horizontal line counter stabilised against V/H jitter), SDRangel processEOLClassic 374-385 (V-sync accepted only if the count of sync samples in the V window passes a threshold and the line index is outside the current V area, atvdemodsink.h:374-375).
- Ours: fm_cvbs_demod.c:489-496 (vsync handling, vsync_cooldown=180, line 494) and 518-527. Past report (fast-analog-decode-sdr.md) already says a fake V-sync from the gap disturbance wins and the 180-line cooldown then blocks the real one. Fix by: accept a V-sync only within +-N lines of the predicted place while locked; after a gap predict V from the field period instead of cooldown.
- NOT PROVEN.

### 5. Hold lines, then place them by a sync fit after the fact  (SSTV decoders)
- Sources: OE5XRX/station-manager PR #228 (snippet: regression over recent syncs places pixels at measured line length; lines with missing sync are held until a later good sync confirms; after relock re-renders held lines at corrected timing; fuzz-tested 40-100 sample drops); slowrx sync.c:10-52 and video.c:14-19 (read in part, BSD-style licence): decode with a rate, keep the HasSync record, Hough transform for slant, then Redraw from cached data; sdroxide PR #587 (snippet) is the warning: a 10 ms dropout without this leaves every later row ~22 px off, sheared even before the gap.
- Ours: since one 16 ms window is ~ one field and windows are 169 ms apart, per-window decode could keep a small ring of the last window's lines and only commit rows to the frame store after the first 3-5 syncs of the next window agree with the learned period (acts as a late fix for the first rows). More work than 1-3; useful if 1+2 still leave a shifted band at the top of each window. NOT PROVEN.

### 6. Detect the gap  
- Do not use signal_db (flips -64/-97 by itself, from your memory notes). Better: window boundaries from the radio (the active-window flag 0x8000ffffu already used by the daemon, s2_sdr_daemon.c:11), AnalogAscention treats frozen/repeated tap samples as gaps (ardsp.h:13, one-line comment, snippet), SDRangel uses running magSq average m_magSqAverage (atvdemodsink.cpp:217-219) - weak detector.
- Phase-lock a cycle timer to the 507 ms cycle (measure gap onset times, predict next) so the decoder can start the coast before noise arrives and avoid the fake V-sync; our own idea, NOT PROVEN, no source.

## Tried and dropped
- ld-decode / vhs-decode dropout correction (GPL-3): lddecode/core.py has dropout lists; the replace-from-other-line logic lives in ld-dropout-correct, which is NOT in the ld-decode (d6055b3) or vhs-decode clones (moved to decode-orc, decode-orc/decode-orc dropout_correct_stage.cpp, not opened). Doc only: tool replaces dropouts intrafield (default for single fields) or interfield; offline TBC tool, so only the idea (replace marked spans from the other field) is useful - same as method 3.
- gr-analog-tv: no such project found (2 searches); old GNU Radio tv_sync_adv thread 2011 only. SDR++ / SDR# video plugins: no source with gap handling found in search. rtl-sdr TV projects: not searched deeper (offline, no gaps).
- Radar / TDD blanking interpolation: not searched beyond the general idea (hole filling by neighbours); dropped after 0 relevant hits in the combined queries, nothing video-specific.
- fpv-analog-restoration (limitlessprojects, cloned, not read): pilot template per-line sync, vsync ring template, frame-loss detection, dropout masks filled from warped neighbours; simulated-only results. Lead, not followed.
- EEVblog "image synthesizing DSP receiver for analog FPV video" thread: URL found in Chorus32 issue #61, not opened (a lead: sync synthesis idea).
- fpvDROID (GPL-2) holds picture when sync is not found: already in analog-speed-other-projects.md.

## Licences
AnalogAscention, SDRangel, ld-decode, vhs-decode: GPL-3.0. slowrx: ISC/BSD-style copyright notice (Oona Raisanen). fpvDROID GPL-2. Patents quoted are old (1960s-1990s, expired) except US7362380 (2008, likely expired or near; use the idea only). Our projects are private; copying is fine with credit lines kept, but the methods above are small enough to re-write from the description.

## Exact queries run (WebSearch)
1. ld-dropout-correct source dropoutcorrect.cpp intra-field inter-field replacement line github
2. patent video dropout compensator line memory substitution previous line delay 1H NTSC chroma phase inversion
3. time base corrector sync flywheel holdover during dropout horizontal sync regenerate missing sync flywheel patent
4. GNU Radio analog TV decoder sync lost free-running line counter gr-tv/gr-analog-tv/gr-atv hsync PLL github
5. FPV analog receiver video dropout hold last frame frame store sync regeneration vsync ... open source
6. EEVblog "image synthesizing DSP receiver for analog FPV video"
7. SSTV OR fax decoder missing samples signal dropout gap keep line timing hold slant correction interpolate missing lines open source
Also: recall "decoder ride through periodic receive gap sync flywheel dropout compensation" (nothing relevant), gh api code search (404), shallow git clones, fsearch/fcat on the clones.
Angles NOT used: Chinese/Japanese sources (JP patents, Baidu/CSDN), SDR++/SDR# plugin source, decode-orc source.
No safety-filter blocks hit. Privacy: nothing leaked.

## Read-in-full vs snippet
Read (parts): atvdemodsink.h:225-420, atvdemodsink.cpp:215-345, AnalogAscention ardsp.c 75-90, 3970-3990, 4158-4172, 4435-4500, aa_engine.h:96-103, slowrx sync.c 36-52. Our fm_cvbs_demod.c 480-540. Patents and PR pages: search snippets only.
