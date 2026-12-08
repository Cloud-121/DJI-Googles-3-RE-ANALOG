# Real 5.8 GHz analog VTX on-air parameters (research only, 2026-12-07)
Marks: [FULL] read in full/extracted from the file itself, [SNIP] search snippet or fetch summary only, [CODE] read from source, [GUESS] forum/author assumption.

## 1. Deviation and RX bandwidth
- RTC6705 datasheet (RTC6705-DST-001 V0.2, https://wildlab.org/wp-content/uploads/2015/07/RTC6705-DST-001.pdf) [FULL, text-grepped]: NO video deviation figure at all. Gives only: video input 1 Vpp, 75 ohm (reference design); video carrier to audio carrier -30..-25 dBc; audio THD test at +-25 kHz audio deviation. The video deviation is set by the VCO gain plus the board's input network, so it differs per VTX.
- RTC6715 datasheet (https://s3.amazonaws.com/assets.flitetest.com/article_files/RTC6715_1420104047.pdf) [FULL, table read]: IF 479-480 MHz; sensitivity -85 dBm measured at SNR 43 dB with test modulation +-2.5 MHz deviation (15 kHz tone), LPF 20 kHz. NO IF bandwidth number in the datasheet (NOT FOUND). RX5808 spec sheet [SNIP]: video bandwidth 0-8 MHz.
- IF filter: rcexplorer.se SAW article [SNIP]: 2.4/5.8 GHz receiver modules ship with a 17 MHz 480 MHz SAW; video+audio need ~14 MHz. Not RTC6715-specific, treat as likely, [GUESS-level].
- Measured/claimed VTX numbers:
  - Thesis table for an ImmersionRC 600 mW VTX [SNIP, diva-portal PDF unreachable from here, not verified]: video deviation 4 MHz (10 kHz, 1 Vpp), audio dev 80 kHz, FM bandwidth ~20 MHz.
  - FPVRTX handoff.md [CODE/notes, https://github.com/crossan007/FPVRTX commit 4faed63]: author's real VTX measured at peak 2.2-2.9 MHz (sync tip / white), i.e. roughly 5 MHz p-p or less. Only real measurement found.
  - 5G8atv decoder default --dev 5e6 peak [CODE] (zubon2003/5G8atv-rf-hackrf-decoder, 41fcef9, src/dsp/fm_detector.hpp, src/config.hpp:56) - author's default, not a measurement.
  - fpv-fm-emulator config.py: "Verified on the bench: 20 MSPS with 7 MHz deviation is what gets recognised" [CODE] (detector bench, p-p meaning in fm.py: deviation_pp for 1 Vpp).
  - wsdr-studio PR #30 [SNIP]: example 8 MHz p-p; says all VTX values are assumptions; with pre-emphasis deviation reads ~half.
  - hacktv: PAL-FM default deviation 6 MHz (changelog) [SNIP]; hacktv-gui wiki suggests 10 MHz for satellite IF [SNIP], not FPV.
  - European ATV/broadcast reference 5.6 MHz peak [SNIP, mathison.freeshell.org], not FPV.
- Reading: real VTX = ~4-6 MHz p-p (sync tip to white) with pre-emphasis; the 8 MHz p-p (+-4) in our sim is on the high side but inside the 17 MHz IF.

## 2. Pre-emphasis and polarity
- Pre-emphasis: YES, typically a simple R/C network on the board, not a chip register. fm-atv.nl (https://fm-atv.nl/2025/04/19/2500mw-5-8ghz-transmitter-mods/) [FULL via fetch]: "some simple video pre-emphasis (R/C network)"; remove R28, C21 and bridge C26//R26 on their board. No curve/time constant given anywhere (NOT FOUND). RTC6705 datasheet's 12 kHz corner is the AUDIO pre-emphasis only.
- Polarity: NO VTX measurement found. Convention in FM-ATV: sync tip = lowest frequency [CODE comment, 5G8atv fm_detector.hpp:64]; fpv-fm-emulator does positive volts -> higher frequency (same) [CODE fm.py]. Decoders (OnAir PR #36, FPVRTX detect_polarity fpvrx.c:725, 5G8atv --invert "non-standard VTX") all keep an auto/flip option, so some units are reported inverted [GUESS].
## 3. Audio subcarrier
- RTC6705 datasheet [FULL]: two audio subcarriers 6.0 MHz (left) and 6.5 MHz (right), carrier ratio -30..-25 dBc, audio +-25 kHz in the reference design.
- fm-atv.nl [FULL]: "in all cases we saw the 6.5 MHz FM audio carrier enabled" (default ON, 6.5 MHz). ImmersionRC thesis row: audio dev 80 kHz [SNIP]. RX5808 spec: audio carrier 6.5 MHz [SNIP].
- For a test TX: audio can be omitted (it is ~-25..-30 dBc, narrow); if added use 6.5 MHz, small.
## 4. Camera NTSC signal - NOT FOUND for Caddx/RunCam/Foxeer
Searched: web (camera + sync + burst + progressive 262 + MAX7456), Oscar Liang search hit, getfpv analogue page (read, nothing on this). Only generic: NTSC 1 Vpp, sync -286 mV (40 IRE), burst 40 IRE p-p (20 IRE amp), black 7.5 IRE; Oscar Liang says cheap cameras have off-spec sync (scrolling). No source on interlaced vs 262 progressive for FPV cameras: needs a scope/capture of a real camera (a real camera + HackRF/capture card would settle it). Note the fpv-fm-emulator uses progressive 262 (NTSC60 240p) and FPVRTX gen_test uses equalising pulses (EQ 2.3 us, broad pulses) i.e. standard interlaced vertical interval; the pysdr chapter's decoder assumes 525-line interlaced frames [SNIP]. Standard CMOS/CCD analog FPV cameras are believed interlaced 59.94 Hz with MAX7456 OSD [GUESS].
## 5. Open-source SDR projects (cloned, commit)
- Zapadenec1982/fpv-fm-emulator (MIT) - TX HackRF/Pluto/Soapy: fpv_emulator/fm.py (iq=exp(j2pi int dev*v), deviation_pp_hz per 1 Vpp, mean removed), video.py (progressive frame, simple vsync no serrations, colour burst optional, range -0.3..+0.7 V), signal_gen.py, config.py. 13-15 MSPS recommended, 20 default. https://github.com/Zapadenec1982/fpv-fm-emulator
- fsphil hacktv (GPL-3, codeberg.org/fsphil/hacktv) - TX HackRF; -m pal-fm, 6.5 MHz audio, -D deviation, default 6 MHz [SNIP]. PAL only.
- zubon2003/5G8atv-rf-hackrf-decoder (41fcef9) RX NTSC: dev 5e6 default, 10 MSPS.
- crossan007/FPVRTX (4faed63) RX NTSC: fpvrx.c, gen_test.py (synthetic NTSC with equalising pulses, dev default 4 MHz, invert flag) - best reference for a TX waveform; handoff.md has the only real-VTX deviation.
- lukeswitz/fpv-sdr (43826de), RenderFPV/hackrf-fpv-still-decoder (7a517bb, --fm-deviation, --sync-polarity), martinbogo/hackrf-fpv-receiver (d7572c5, Swift, PAL/NTSC).
- adswill/OnAir PR #36 (F5OEO) 20 Msps, 18 MHz filter [SNIP]; snokvist/wsdr-studio PR #30 detector, scripts/fpv_sim.py [SNIP].
- pysdr.org/content/fpv_video.html [SNIP]: NTSC, 10 MHz sample rate, audio "might show up at 5.5, 6.0 or 6.5 MHz".
- Plain Python/GNU Radio: no dedicated TX flowgraph found; PlutoSDR only via emulator (needs freq unlock for 5.8 GHz).

## Recommendation
Deviation +-2.5 to +-3 MHz peak (5-6 MHz p-p), sync tip = lower frequency; keep 8 MHz p-p only as an upper test. Pre-emphasis: none is fine (real ones are mild R/C, curve unknown; it slightly boosts sync/burst edges). Audio: none, or 6.5 MHz at -25 dBc small deviation. Field structure: interlaced 262.5 lines with equalising/serrated vsync is the safe standard; our progressive 262 variant is untested against a real camera.
## Not done: IF bandwidth number from a datasheet; TBS/AKK/Foxeer specs (TBS Unify manual read: no deviation/audio data); thesis PDF unreachable; camera waveform.
Angles: English web, Bing, Chinese Bing (hit only a captcha page on 51cto), datasheets, GitHub code.
Reused/Adapted/New: all new research; reuses prior notes/test-transmitter-leads.md leads.
