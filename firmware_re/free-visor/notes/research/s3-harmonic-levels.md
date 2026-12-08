# ESP32-S3 / C3 3rd harmonic near 5.8 GHz: how strong? (2026-12-07)
Marks: [FULL] read in full, [PART] grepped/partly read, [SNIP] search snippet only.
Searches blocked by a safety filter: none. FCC PDFs that failed before now work: a real browser (the fccid.io page URL gives only a shell; the pdf.php URL gives the text). Copies in (local scratch)

## Verdict
NOT PROVEN for the exact case (S3 LO at ~1.93 GHz, 3rd harmonic at 5.8 GHz): nobody has published it. Best cited bound: with the LO at 2.4 GHz, Espressif's lab scans of the S3 and C3 show the 3rd harmonic (7.2-7.4 GHz) at or below about 52 dBuV/m peak @3 m = about -43 dBm EIRP (about -53 dBc), mostly noise-floor readings; the 2nd harmonic is a real reading at -38 dBm EIRP peak (-48 dBc). Estimate at 1 m for a 2 dBi 5.8 GHz receiver: about -86 dBm centre case, -73 dBm optimistic, -107 dBm pessimistic. Verdict: marginal, "maybe a weak/snowy picture at 0.5 m; not reliable at 1 m"; only a 10-minute bench test settles it. Whole thing hinges on one unknown: how much the 2.4 GHz-tuned PA matching + PCB antenna suppress 5.8 GHz.

## 1. Measured radiated harmonics (FCC)
### ESP32-S3 (ESP32-S3-BOX-Lite containing module FCC ID 2AC7Z-ESPS3WROOM1; Sporton report FR1N0920-01B, 2022) [PART: Appendix B table read, rest grepped]
Source: https://fccid.io/pdf.php?id=6102610 ; PCB antenna gain 3.26 dBi (report line "PCB Antenna with gain 3.26 dBi"). Scan range stated 9 kHz to 10th harmonic.
- Fundamental, 802.11n HT20 ch1 2412: 105.3 dBuV/m peak, 97.7 avg (V pol, 3 m).
- 2nd harmonic 4830 MHz (ch1, 11g/11n): 57.14 dBuV/m peak (H), 57.17 (V), 45.4-45.8 avg.
- 3rd harmonic (~7236 MHz): not listed; table says "No other spurious found" = below the lab's noise/limit margin. No number given.
Arithmetic (EIRP dBm = E dBuV/m + 20log10(3 m) - 104.77 = E + 9.54 - 104.77 = E - 95.23):
- Fundamental 105.3 -> +10.1 dBm EIRP peak (consistent with conducted ~17-25 dBm peak minus losses/duty; sanity OK).
- 2nd harmonic 57.14 -> -38.1 dBm EIRP peak; 45.4 avg -> -49.8 dBm. So 2nd = -48 dBc peak.
### ESP32-C3 (ESP32-C3-MINI-1, FCC ID 2AC7Z-ESPC3MINI1, TA Technology R2103A0270-R1V2, 2021) [PART: 3-18 GHz tables grepped, not every page]
Source: https://fccid.io/pdf.php?id=5294404 (and 5294403). Conducted Wi-Fi power 18.52 dBm, BLE 6.80 dBm.
- 3-18 GHz scans list only a few points per mode: 2nd harmonic ~4825-4873 MHz up to 55.9 dBuV/m peak, 53.4 at 4834 (avg 51.8 once, margin 2 dB). -> 55.9-95.23 = -39.3 dBm EIRP peak.
- Around the 3rd harmonic (7.2-7.4 GHz): peaks 44-52.4 dBuV/m (max 52.38 at 7383.75 MHz) -> <= -42.9 dBm EIRP. These look like noise-floor points (corr factor changes, frequencies not exact multiples).
- 5.5-6.0 GHz: only 31-43 dBuV/m peak points, mostly average 31-34 -> floor about -52 to -64 dBm EIRP (not harmonics: LO was 2.4 GHz there).
Bound (both chips, LO 2.4 GHz): 3rd harmonic <= -43 dBm EIRP in 1 MHz = <= -53 dBc vs the +10 dBm peak fundamental. True level unknown, lower than that.
Caveat: these modules have a 2.4 GHz matching/filter network that attenuates 4.8 and 7.2 GHz. Nothing here covers the case where 5.8 GHz is the 3rd harmonic of a 1.93 GHz LO, where the PA is off-tune and the fundamental is lower.

## 2. esp-sdr-zephyr (cyber-murmel) docs [FULL: impairments.md and gain.md grepped for harmonic/spur/dBm, tuning-measurements read for the VCO limits]
- No RF harmonic measurement for the transmitter. "Third harmonic" in impairments.md (C5 -16 dBc at high drive, -46 dB at low; S31 third-order -31 to -20 dBc) means baseband distortion of the DAC/PA chain, not a 3xLO emission. "Crystal harmonics" are the 40 MHz crystal's lines seen by the receiver (60th harmonic at 2400 MHz).
- Useful: S3 "LO on air 1817 to 2793 MHz", "LO without -ERANGE 1828 to 2781" (PLL window 2193-2781, VCO end stop 2781). So LO 1882-1982 is inside what the S3 does. C6: LO 1774 to at least 2856.
- No dBm levels per frequency for the S3 TX; gain.md gives index steps (~1 dB per step, 18 power steps), no absolute dBm at 1.9 GHz.

## 3. ESP32-C3 VCO/LO limit
- z1000biker/esp32c3rxtx (C3TRX) README [FULL via local copy]: app control 2300-2500 MHz, TX refused above 2450 MHz; "firmware enforces its own limits". No measured VCO end stop.
- ok1cdj/ESP32-ATV README [PART]: C3 TX at 13 cm (2345 MHz beacon) only; 6 cm only with the C5 (and the C5 has no PA output).
- esp-sdr-zephyr measured C6 and S3 end stops (VCO window 2140-2884 C6, 2193-2781 S3) but its table has no C3 row. Nobody found measuring the C3. The C3 also lacks the S3's documented LO-divider behaviour in public docs: C3 reaching 1.93 GHz is UNKNOWN.

## 4. Hobby use of ESP32/ESP8266 harmonics on purpose
Queries (ddg/bing via a browser-based reader): "ESP32 harmonic 5.8 GHz third harmonic transmitter FPV"; "ESP8266 harmonic beacon 2nd harmonic 4.8 GHz WiFi chip"; "ESP32 Wi-Fi third harmonic spur 5.7 GHz ..."; "hackaday ESP32 WiFi harmonic used as 5.8GHz signal source"; "ESP32 transmit 1.9 GHz LO harmonic 5.7 GHz amateur 6cm beacon"; "ESP32-C3 VCO frequency range tuning limit". [SNIP all]
Found none using a harmonic on purpose. All 6 cm work is ESP32-C5 direct (ok1cdj ESP32-ATV 0.19 beta, BATC forum "DVB-S2 on 6 cm with the ESP32-C5", pdx DATV beacon, C5VRX receiver). Earlier report found the same (Hackaday/rtl-sdr). Searches were English only; no Chinese-language search done.

## 5. Estimated receive level at 5.8 GHz (S3, LO ~1.93 GHz, 3rd harmonic)
Free-space loss FSPL = 20log10(4*pi*d/lambda), lambda = 0.0517 m at 5.8 GHz: 1 m -> 47.7 dB; 0.5 m -> 41.7 dB. RX = EIRP - FSPL + G_rx (2 dBi FPV omni). Detector assumptions: signal fits in the RX 1 MHz-to-20 MHz view, same power (CW-like).
Fundamental EIRP at 1.93 GHz: assume +5 dBm (matched for 2.4 GHz; measured +10 dBm peak at 2.4 GHz in a Wi-Fi mode; SDR loop TX likely lower; unmeasured).
| Case | 3rd harmonic vs fundamental | EIRP | RX @0.5 m | RX @1 m |
|---|---|---|---|---|
| Optimistic (poor harmonic filtering, mixer square-wave LO 3rd is -9.5 dBc before PA filtering) | -35 dBc | -30 dBm | -69.7 | -75.7 |
| Centre (about the 2nd-harmonic measured -48 dBc, a bit better for the 3rd: -50) | -50 dBc | -45 dBm | -84.7 | -90.7 |
| Pessimistic (off-tune matching + filter) | -70 dBc | -65 dBm | -104.7 | -110.7 |
Same table with fundamental +10 dBm: centre -79.7 @0.5 m, -85.7 @1 m.
Verdict: centre case is at the -90 dBm sensitivity limit at 1 m (picture would be noise) and about -80 to -85 dBm at 0.5 m (barely a picture); only the optimistic case gives a clean picture at 1 m (-76 dBm). Treat as "snowy at 0.5 m, not usable at 1 m" unless the bench shows the optimistic case. An external antenna/amp on the board's 5.8 GHz is out of scope.
Side effects of using a harmonic (not measured, plain maths): frequency deviation and I/Q spacing are multiplied by 3, so an FM video signal needs only 1/3 of the deviation at the S3 (e.g. +-3 MHz at 1.93 GHz gives +-9 MHz at 5.8 GHz) and every spur/phase error is 3x (about 9.5 dB worse phase noise). The 1.93 GHz fundamental (about 1000x stronger) also radiates at the same time, and sits in licensed cellular (n2/B2 PCS) spectrum: a legal/interference problem to keep in mind.

## Next
- Bench: S3 + esp-sdr-zephyr carrier at LO 1932 MHz, read 5796 MHz with an FPV receiver RSSI or HackRF at 0.5 m/1 m; this is the only way to get the true number.
- Chinese-language search (CSDN/Zhihu) for ESP32 "三次谐波 5.8G" not done.

