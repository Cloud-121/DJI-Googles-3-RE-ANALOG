# Interlace + 6.5 MHz audio subcarrier: design and sim evidence (2026-12-07)

Design for making the ESP32-S3 test transmitter look like a real camera + VTX: exact 525-line interlaced frames, a standard
6/6/6 vertical interval, and an unmodulated 6.5 MHz audio subcarrier. The firmware implements this (`app/src/main.c`,
`app/src/bars_gen.c`). On-air results are in `../notes/interlace-audio-and-moire.md`.

## Driver facts (esp-sdr-zephyr)
- ESP_SDR_BANKS = 2 (CONFIG_ESP_SDR_BANK1), each 64 KB = ESP_SDR_SAMPLES_MAX 16380 words (3.22 lines at 80 MS/s).
- esp_sdr_tx_loop_start(bank,count) replays the FIRST count words of that bank; restart cuts the running pass.
- CPU may write only the bank that is NOT playing (include/esp_sdr/esp_sdr_tx.h). No offset into a bank.
- Free internal heap in the build is only ~62 KB (_libc_heap_size 0xf2d0); PSRAM exists but not used here.

## Design (exact 525 lines, true 6/6/6 vertical interval)
Building blocks, each its own seamless loop (whole FM cycles, whole 6.5 MHz cycles, own offset solve), so ANY
concatenation is phase continuous: BARS (2 lines, as today), E (half line, 2.3 us sync), B (half line, 27.1 us
sync, serration), H (half line, 4.7 us hsync + blank), LB (one blank line with hsync).
Field (262.5 lines) = 120 BARS passes (240 L) | LB+H (1.5 L, bank 1) | E x6 (3 L, bank 0 head) | B x6 (3 L, bank 1)
 | E x6 (3 L, bank 0 head) | LB x12 (bank 1) = 240+1.5+9+12 = 262.5. Two fields = 525 lines; the half line gives the
interlace by itself (VI of field 2 lands half a line off VI of field 1, the bars lines follow on the VI's own grid).
Bank juggling (CPU writes the idle bank while the other plays): E image lives in heap and is copied over the head of
bank 0 (bars head saved, restored during the LB x12 pass); B, H images live in the tail of bank 1; LB image in heap.
Interlace off: LB only (no H) -> 262 lines per field.
Audio: unmodulated 6.5 MHz subcarrier added to the modulating signal, -25 dBc => beta = 2*10^(-25/20) = 0.1125,
peak deviation at target = 0.1125*6.5 MHz = 731 kHz, at the ESP /harmonic = 366 kHz; frequency NOT divided.

## Sim evidence (host/bars_frame.c + sim/esp_il_sim.c; nothing here was measured on air)
Chain: the REAL app/src/bars_gen.c (unchanged, no bug found) -> blocks BARS,E,B,H,LB assembled per field as
120 BARS | LB | H | 6E | 6B | 6E | 12 LB (host/bars_frame.c writes the same 80 MS/s IQ, byte-identical to what the sim feeds)
-> harmonic x2 (dev 6 MHz p-p at target, ESP amp 100) -> 8 MHz radio LPF, 15.36 MS/s -> measured with an ideal FM discriminator
and then the fixed decoder (the colour-fixed `fm_cvbs_demod.c` (decoder/colour-fix.patch)). Reproduce: `cd sim && ./esp_il_run.sh`; report: sim/out/esp_il_report.txt.
| item | result | target |
|---|---|---|
| field length | 1334670 samples = 262.500 lines (VI to VI over 8 fields: 262.500..262.501) | 262.5 |
| vertical interval per field | H x2, E x6, B x6, E x6, H x12; identical in all 8 fields | 6/6/6 |
| pulse widths (-20 IRE crossing, blank lines) | E 2.307 us (sd 0.011), broad 27.115 us (sd 0.015), hsync 4.714 us (sd 0.017) | 2.3 / 27.1 / 4.7 |
| half-line offset | bars-line grid shifts 0.500 line field to field; VI pulses every 0.500 line | 0.5 |
| FM phase at the 1519 block seams (pre-harmonic) | max 1.96 deg (BARS->BARS), E/B/H/LB seams <= 0.24 deg without audio, <= 1.5 deg with audio; estimator bias at a no-seam control point is 1.4-2.9 deg, so no seam stands out (limit: +-100-count DAC quantisation) | 0 |
| 6.5 MHz level | squared IQ (as the radio's x2 harmonic) over blank lines: +6.5 -24.9 dBc, -6.5 -24.9 dBc; demod tone 634 kHz peak after discriminator-loss correction (design 731, -26.2 dBc by the beta/2 formula; the correction is approximate) | -25 dBc |
| colour decode | CLR locked, hsync locked, 10/10 fields, clr_frac 0.99, NTSC, at bw 6.5 and 8, snr 35 and 15; 75% bars decode as 196,196,196 / 186,184,109 / 90,167,163 / 79,154,76 / 136,61,139 / 125,49,52 / 30,31,106 (expected 75% bars within a few counts) | colour |
| luma ripple in bars (stddev, grey levels) | audio off 0.9-1.5; audio on bw 6.5: 2.5-2.8; audio on bw 8: 4.6-4.8 (above the fix2 criterion of 3 at bw 8); snr 15: 5.5-5.8 | <3 |
| interlace 0 (262 lines) | also decodes, CLR | - |
Sync tip measures -38 IRE (LPF/edge), blank-line noise is about +-5 IRE: that is the 100-count DAC quantisation, not a bug.
Findings: (1) generator blocks are correct and seamless as designed; no change to bars_gen.c. (2) Per-block offset solves differ
(baseband +3.9, +12.7, -10.7, +14.5, -1.8 kHz for BARS,E,B,H,LB; x2 at target) = up to 50 kHz = ~1.2 IRE level step between blocks; harmless,
could be removed by solving m toward the common offset with a longer H/E block. (3) The 6.5 MHz pitch differs per block (6.4982 BARS, 6.5146 E/B/H,
6.4988 LB), still phase continuous. (4) Luma ripple with audio at bw 8 is the 6.5 MHz beat visible in the decoder; at the radio's 6.5 MHz bandwidth it passes.

Not covered by the sim: real software-timed bank switching gaps (a restart cuts the running pass), burst absent on blank lines, audio is unmodulated, the real DAC.

## Audio on air = no picture at first (investigated)
- bars_gen.c scaling is as designed and checked: au = adev*sin(2 pi acyc k/n) in Hz added to the FM modulating frequency, adev = 2*10^(dBc/20)*6.5e6/harmonic
  (= 365.5 kHz at the ESP, 731 kHz at target after x2): that IS sideband/carrier = -25 dB (sim: -24.9 dBc on squared IQ), peak dev 12% of the
  6 MHz p-p video (about 17 IRE peak, 6.5 MHz ripple). Not "-25 dB of the video deviation" (that would be 337 kHz, 2.2x SMALLER). No clipping (phase only,
  DAC amplitude fixed); seam solve holds (acyc whole cycles, sin integrates to 0; seams <= 1.5 deg). Real-VTX note: RTC6705 (VTX chip) "carrier ratio -30..-25 dBc,
  audio +-25 kHz", ImmersionRC audio dev 80 kHz: ambiguous (carrier of RF or of video?), and real VTX subcarriers carry ~tens of kHz FM audio, so ours may be
  stronger than real ones.
- Sim cannot reproduce it: fixed decoder (sim) CLR, hsync locked at bw 4/5/6.5, snr 35/15/10, audio on or off. Power on air the same (-56 vs -57 dBm), so the
  goggles decoder/radio chain reacts to the 6.5 MHz tone (cause unknown, not found offline).
- Change: no change to bars_gen.c. In main.c `bars audio 1 <dBc>` sets the level (-60..-10) so it can be bisected on air (-45, -35, -30, -25). Default is -25. If -40 works but -25 does not, the real VTX is weaker than -25 dBc of the RF carrier; use the working value.
