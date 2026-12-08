# RX gain control on Goggles 3 (Sparrow2) - offline research, 2026-12-08

Bottom line: NO confirmed runtime RX-gain knob exists in any source we could reach. The SlayMedia gain offsets are an
unmeasured guess. Best candidate knob is still the link-ctx bytes, but only as "apply at next retune" (untested) and
with low confidence (~15%). Real gain most likely sits in the RFIC/RXDFE or inside encrypted L1C, outside what fix14 w32 can reach.

## Q1 SlayMedia fork (commits b85cd33, be8e853, 7f5dc50; branch feat/sdr-safety-guards) - diffs READ in part (b85cd33 head+hook part, be8e853 grep, safety-guards daemon tail); commit messages read in full
- Measured nothing. Commits are by an AI web session ("Claude Opus 4.6", session link in message), dated 2026-12-08 04:18.
  The message says the G3 base "computed from scan slot addresses" = 0x71286ab0 (scan slot0) - 0x904 (O4 bw_cfg offset) = 0x712861ac.
  Our check: that arithmetic is consistent with OpenDJI's O4 layout, so the BASE is plausible.
- The gain-byte offsets (+0x11..+0x18, +0x2f..+0x30) are NOT from them: they come from upstream OpenDJI
  findings/sdr/rxdfe-and-iq-streaming.md:61 "written by 0x2c57e/0x2c5fc: per-antenna gain/control bytes (candidate for manual AGC lock)" and :14 lists
  "manual RX gain override via g_link_ctx" under "Untested". So: upstream guessed from code writing those bytes; fork copied it.
- be8e853 own admission: "~3 fps of clean video until real gain control is working" -> they did NOT get it working. No retune logic: lock task
  writes one byte value (g_agc_gain_val, default 0x40, feedback +-1..16 on rms_x10 1500..6000) to g_link_ctx+off..+off+cnt every 1 ms (and every CMD dispatch).
  No docs, no measurements, no later commits on gain (git log --grep gain/agc: only these two).
- Our own data agrees it is wrong: bytes read 07 00 08 00 | 05 00 06 00 | 07 00 08 00 at +0x10..+0x1b = six small u16 values 7,8,5,6,7,8: look like indices
  (antenna/chain/gain-step numbers), not 0..255 gain codes; never move (240 samples, 18 s); -4/+6 had no effect (../gain_step.txt; levels identical).
  Also unread so far: +0x2f..+0x30 (word 0x712861d8) and the rest of the first 0x40 bytes.
- Upstream says L1C writes those fields (0x2c57e/0x2c5fc) -> they are probably OUTPUT/state or config consumed only when L1C reconfigures the chain, which fits "no effect without retune".

## Q2 Other forks, upstream, web
- Upstream OpenDJI READ by grep of gain/agc/rfic/link_ctx in findings/, sdr/*.c|py|md: no gain register, no RFIC address, no gain table.
  Only: "L1C_RF_CUR_NF updates 15-30 ms before RFIC PLL/AGC unmutes", "stock AGC steady across a 16 ms field (amp 1554..1764)", and hook comments. Sparrow2 hook W32 itself is only blocked for TX windows (s2_addr_guard.h), so
  RX-chain MMIO writes are possible from the hook; the daemon (fix14) additionally limits to DTCM 0x71200000..0x712FFFFF.
- Forks (felipecris pr6, maciegx pr5, other diffs grep only): nothing on gain except SlayMedia.
- Earlier searches: nothing.
- Web (snippets only): 3 searches (English x2, Chinese x1); one search was refused by the tool's safety filter, so only two ran fully. Results: nothing on Sparrow/Sparrow2 gain registers.
  Hardware facts only: o-gs dji-firmware-tools wiki WM232 page: Sparrow Cortex-M SDR + IE1000 5.8 GHz PA and LNA parts (so a fixed external LNA exists on the drone; unverified for goggles).
  Possible lead (not read): 40c3 talk "From Silicon to Spectrum: Reverse Engineering DJI's Drone Security Stack" (recovers O4 PHY from firmware). Not checked: Gitee/CSDN/Zhihu code, patents, J-STAGE. "Found nothing" is limited to these queries.
- Local L1C image (captures/sparrow2_1600/l1c.img, 644 KB): entropy 7.96 bits/byte = still encrypted, cannot disassemble 0x2c57e/0x2c5fc offline (tried once, thumb disasm gives garbage). Route closed unless decrypted code appears.
- Observed gain states: 3 levels ~6 / ~230 / ~1800 counts (x38, x8 ~ 31 dB, 18 dB steps) repeat in the gate scan: typical of discrete LNA/VGA states cycled by stock L1C per scan slot, i.e. control lives in L1C/RFIC, consistent with the link-ctx bytes being inert.

## Q3 Can the L1C re-apply link-ctx values via an existing hook command?
- Existing: CMD_TUNE_5G (9) / CMD_SCAN_CH (11) -> tune_5g_sync() rewrites scan slots 0x71286ab0.. and waits for L1C_RF_CUR_NF (0x71248f7c) to match = forces an L1C retune (hook s2_ap_hook.c:205-230);
  CMD_SET_BW (10) -> set_bw_code(); CMD_RESTORE_DIGITAL (14) -> restore_digital_stock(). Retune to another nf and back = the most likely moment L1C re-reads per-chain config. Untested that it re-reads these bytes. The earlier "no retune" gap is exactly what is left open.
- No hook command writes gain; CMD_W32 (3) / W32_BATCH (8) can write any non-TX address from the hook if the daemon guard were widened (new code, not proposed blind).

## Best knob + minimal live test (all RAM, reversible; uses only r32/w32 and existing commands)
Candidate: link-ctx 0x712861ac + 0x10..0x1b (words 0x712861bc,c0,c4) and +0x2f..0x30 (word 0x712861d8). Confidence low.
Revert for everything: write the original words back (restore list printed by step 1) or retune/restore_digital (set-mode digital) which re-inits L1C state.
1. Map: `r32 0x712861ac 24` (96 bytes). Save it. Check +0x2f..0x30 content (word 0x712861d8) and anything varying.
2. Take a level baseline at a fixed ESP gain (signal_db thirds ~-87/-56/-35, plus rms in a raw capture).
3. Write big, not relative, values into ONE field at a time, e.g. all three words 0x00000000, then 0x000f000f (and separately word 0x712861d8 bytes 0x00 / 0xff). Do not wait for AGC; watch 5 s.
4. THEN force the retune with existing commands: channel change away and back in the daemon (analog.cmd channel switch -> CMD_TUNE_5G), or set-mode digital then analog (restore_digital + retune). Compare levels again. A change of the three levels' ratio or the dead third rising = real knob.
5. Restore original words (same w32) and confirm by r32. Success test: any signal_db level shift >= 6 dB that survives retune; failure after step 4 = close this road, next route is a decrypted L1C or the RFIC SPI/RXDFE MMIO (needs register map we do not have).

## Next routes (not done)
- Read the 40c3 talk material; search Gitee/CSDN/patents for Sparrow/OcuSync AGC; check the RXDFE block 0x520410b8.. for digital gain registers by r32 diff while the stock AGC steps (read-only, needs daemon widening of r32 which already allows known windows).
- Capture r32 of 0x712861ac..+0x80 at the moment the level changes (three thirds) to see which state word follows the gain state.

## Sources
- SlayMedia OpenDJI fork commits b85cd33, be8e853 and its sdr-safety-guards branch (MIT)
- https://github.com/o-gs/dji-firmware-tools/wiki/WM232-Main-Core-Processor-board (snippet via search)
- https://fahrplan.events.ccc.de/congress/2026/fahrplan/event/from-silicon-to-spectrum-reverse-engineering-djis- (snippet via search, unread)
