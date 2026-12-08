# Offline sim: why the S3 FM bars tear / go black-and-white in the OpenDJI analog decoder (2026-12-07)

Sim dir: `sim/` in this repo (sim.c, bars_gen_sim.c = copy of the transmitter bars_gen.c + 2 extra sim-only modes, chroma_check.py, tear.py, topng.py). Rebuild:
`gcc -O2 -o sim sim.c -I$OPENDJI/sdr $OPENDJI/sdr/fm_cvbs_demod.c -lm`; run `./sim key=val ...` (dev, burst, gap, gapmode 0 hold/1 zero/2 old-bank-continues, jit, bw, snr, pat="bank:loops,..." bank 0 bars/1 vsync/2 eq/4 eq+broad, fields, line_us, harm). Chain: bars_fill (real code) -> z^2 (2nd harmonic, quantised IQ) -> 601-tap LPF +-bw MHz -> 15.36 MS/s (the daemon's rate, s2_sdr_daemon.c:872) -> scaled to rms 3000, AWGN 35 dB -> fm_cvbs_demod (unmodified) in 1-line chunks.

## Verdict on the question: "is the ESP even transmitting colour?"
- YES, colour is generated: pre-FM composite, burst = 19.9 IRE peak (nominal 20), bar chroma yellow 15.5 / red 21.9 IRE (expected 15.5 / 21.9) (chroma_check.py).
- It survives FM + x2 + radio bandwidth: RF spectrum (dev 8 MHz p-p at 5584) holds 99% of power in -4.2..+5.0 MHz; only 0.01% outside +-7.68 MHz, 0.02% outside +-6.5, 0.6% outside +-5. So Carson is NOT exceeded for a 15.36 MS/s receiver.
- It ARRIVES but the decoder colour killer is on a knife edge: fm_cvbs_demod.c:194-196 sets colour only if burst power amp2 > 0.011 (burst amp > 0.105 of video_span). Ideal sequence, radio +-6.5 MHz: amp2 = 0.0159 (amp 0.126, i.e. ~63% of the 0.20 the decoder expects) -> CLR. Anything that costs ~25% more burst amplitude flips it to BW: radio passband +-5 MHz at dev 8 (amp2 0.0049, BW), +-4.5 MHz at dev 6, line-timing errors (below).
- So on air: colour present at the generator, mostly lost in the radio chain's real (unknown, narrower-than-assumed) bandwidth + the thin burst margin; decoder rejects it. Real receiver passband is UNMEASURED (my +-6.5 is an assumption): with no vsync at all the on-air picture was also BW (run3), which the sim only reproduces if passband <= ~5 MHz at dev 8.

## What makes CLR vs BW and what drives lock (code facts, fm_cvbs_demod.c)
- CLR printed iff `color_locked` of the LAST decoded line (s2_sdr_daemon.c:663); set per line at :244 when burst correlation amp2 in (0.011, 0.16) over 5.3-7.8 us after the sync edge (NTSC), else 0 (:246). So one bad/mistimed line = "BW".
- hsync: a sync of >= 2 us (min_hsync_s); when locked it is accepted only if line_pos > 0.78 line; unlock after 10 missed lines (:444-476, :507-516). A sync integrator (+1 per sync sample, -2 per non-sync) keeps `in_sync` set after broad pulses for ~40 us, so the first hsync after the vertical interval is missed and re-lock depends on timing.
- vsync = sync run >= 13.5 us; field counted if cur_line > 100; NTSC iff 200 < lines < 286 (:477-492).

## Reproduction of the on-air failure (partial, stop rule applied)
Ideal on-air sequence (129 bars loops + 2 VSYNC loops, no restart gap): decodes perfectly, NTSC CLR, H/V = 257 (out/r00.png). So bank-switching per se is fine; the problem needs a restart gap/jitter or a weaker burst.
- Restart gap (old bank held / zero / continues) >= 1.5 us with the current 2-bank design: hsync lock lost for good (hsync_locked 0, H count stuck at one field, "NTSC BW"), picture rigidly shifted sideways (out/g1_m2.png BW shifted, out/g5_m0.png shifted+colour); the lines are not individually torn. Gap <= 1 us: fine. Random jitter 1..3 us: lock lost / shifted (out/j3_*).
- Only partly reproduced: the on-air look (upper part shifted right per line, aligned band, noise at bottom) did not appear. Approach 1 = constant gap (3 gap types), approach 2 = random jitter; both give BW + lost lock + rigid shift, not per-line tearing (stopped there per the 2-approach rule; the cause of the per-line scatter is not proven). Consistent with the real esp_sdr_dac_loop (esp-sdr-zephyr lib/esp_sdr/src/esp_sdr_tx_dac.c:263: TRIG=0, then TRIG=ctrl, then TRIG|TRIGGER) restarting the DMA at an unknown latency and the CPU-timed switch (main.c field_thread) not being on a loop boundary (its t0 is taken after loop_start, so the first cut lands mid-loop by an unknown amount).
- Decoder says H6292 V62 on air = 101 lines per vsync vs 262 expected: vsyncs counted often or hsyncs lost; sim gives H/V 43-127 with a gap (lost hsync, vsync still found); with no gap 257.

## Tests that change the outcome (all with the exact generator; PNGs in sim/out/)
| change | result |
|---|---|
| restart delay 0 / 0.5 / 1 us | no effect, CLR, H/V 257 |
| restart delay 1.5 .. 20 us, current layout (0:129,1:2) | lock lost, BW or shifted picture (g1_m2, g5_m0, g3_m0) |
| 9-line style vertical interval (EQ,VS,EQ = 3 banks) | keeps lock for gap <= 5 us (CLR 0.97, picture shifted) but firmware has ESP_SDR_BANKS = 2 (esp_sdr.h:54), so not possible as is |
| 2-bank VI: bank1 = [equalising line, broad-pulse line], played 3x (`0:128,4:3`, 256+6 = 262 lines) | gap <= 1.5 us: lock kept, H/V 258, CLR 0.98 (lock was lost at 1.5 us with the current design); gap 5 us: lock kept, half the fields shifted, BW 0.49 |
| burst 40 -> 60 / 80 / 100 IRE p-p (radio +-5 MHz, dev 8) | amp2 0.0049 BW -> 0.0113 marginal -> 0.0207 CLR -> 0.034 CLR |
| deviation 10 / 8 / 6 / 4 MHz p-p (burst 40, radio +-5 MHz) | BW / BW / CLR (0.0128) / CLR (0.0157): lower deviation widens the margin at no cost; at +-6.5 MHz all fine |
| dev 6 + burst 80 (radio +-5 MHz) | amp2 0.050, CLR with ~4x margin (out/D_0_burst_80_dev_6.png) |
| radio +-4 / 3.5 MHz | BW whatever dev unless burst >= 80 IRE |
| fsc: 455 cycles per 2-line loop is exact (3579.6 kHz vs 3579.545, 11 ppm, line 63.556 us) | not an issue; not varied further: UNTESTED beyond the default |
| longer loops | UNTESTED (max 16380 samples = 3.2 lines, firmware limit) |
| SNR 35 .. 12 dB | CLR stays (0.90 at 12 dB) |
Montages: out/cmp1.png (on-air vs sim), out/cmp_B.png, out/cmp_fix.png (top-left ideal colour, top-right burst40 BW, bottom-left dev6+burst80 CLR, bottom-right gap 5).

## Recommendation (exact change, NOT applied)
(1) colour: burst margin is only 1.4x over the killer; fix = lower deviation and/or bigger burst. (2) tearing/lock: any restart gap >= 1.5 us in the current 2-bank layout loses H-lock; the real gap is UNKNOWN (must be measured) and a vertical interval with equalising pulses lets the demod keep lock.
```diff
--- app/src/bars_gen.c
+++ app/src/bars_gen.c
@@ bars_cfg_default
-	c->dev_pp_mhz = 8.0; /* from memory, unchecked */
+	c->dev_pp_mhz = 6.0; /* sim: more burst margin in the decoder, no loss of picture */
@@
-	c->burst_ire = 40.0;
+	c->burst_ire = 80.0; /* decoder ACC normalises to burst; sim: 4x killer margin at +-5 MHz */
@@ video_x(), before the final "else { return 0.0; }"
+	} else if (c->mode == BARS_MODE_VI) { /* line 0: equalising pulses, line 1: broad pulses */
+		double half = line_s / 2.0, th = tl - floor(tl / half) * half, w = c->edge_us * 1e-6;
+		int ln = ((int)floor(t / line_s)) & 1;
+
+		ire = -40.0 + 40.0 * sstep(th, (ln ? 27.1e-6 : 2.3e-6), w);
--- app/src/bars_gen.h
-enum bars_mode { BARS_MODE_BARS = 0, BARS_MODE_CARRIER = 1, BARS_MODE_VSYNC = 2 };
+enum bars_mode { BARS_MODE_BARS = 0, BARS_MODE_CARRIER = 1, BARS_MODE_VSYNC = 2, BARS_MODE_VI = 3 };
--- app/src/main.c
-#define FIELD_BARS_LOOPS 129
-#define FIELD_VS_LOOPS 2
+#define FIELD_BARS_LOOPS 128
+#define FIELD_VS_LOOPS 3   /* 3 x (EQ line + broad line) = 6 lines; 256 + 6 = 262 */
@@ cmd_fields setup: vc.mode = BARS_MODE_VSYNC;
+		vc.mode = BARS_MODE_VI;
```
The sim ran this VI as its mode 4 (bars_gen_sim.c); BARS_MODE_VI above is the same code. With burst 80 the decoder's ACC (chroma_gain = 0.40/amp, clamped 2.0..3.8) will pale the bars; if so use burst 60 or raise bar chroma.
Next measurements to close the open items: (a) real restart latency (scope or loopback), (b) real receiver bandwidth (CMD_SET_BW arg 4, s2_sdr_daemon.c:1023), (c) re-run `./sim` with those values.

Reused/Adapted/New:
- Reused: bars_gen.c via bars_gen_sim.c (adapted: +eq mode 3, +eq/broad mode 4); fm_cvbs_demod.c unmodified (compiled in place); host/bars_host.c unmodified (for chroma_check).
- Adapted: test_fm_cvbs.c idea only (15.36 MS/s int16 IQ into fm_cvbs_process_i16), not its synthesiser, since that makes a generic NTSC signal, not our generator.
- New: sim.c (sequence + harmonic + LPF/resample + demod harness; nothing existing chains the real generator to the real demod), chroma_check.py, tear.py, topng.py.
Files made: sim/sim.c - sequencer+radio model+demod harness - kept | sim/bars_gen_sim.c - generator copy + 2 modes - kept | sim/chroma_check.py - generator chroma + RF band check - kept (its "post-chain burst 0.30" line is unreliable: line-start detection too coarse, so use decoder amp2) | sim/tear.py, topng.py - kept | sim/out/*.png,*.ppm - results - kept | notes/sim-findings.md - kept
