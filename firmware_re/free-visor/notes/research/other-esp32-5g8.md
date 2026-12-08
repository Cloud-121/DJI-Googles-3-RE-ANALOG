# Can a non-C5 ESP32 / ESP8266 put a signal in 5645-5945 MHz? (2026-12-07)
Method: local copies of esp-sdr-zephyr README + transmit.md; esp-sdr-zephyr doc/radio/tuning.md, doc/dev/tuning-measurements.md, doc/radio/impairments.md pulled with `gh api` (commit 268a2e7); kaboom748/ESP-AnalogRadio README + its three PDF bench reports; z1000biker/esp32c3rxtx README; web search (rtl-sdr.com article via WebFetch; Espressif product pages via search snippets).
Angles used: English web + GitHub only. No Chinese/JP sources searched (budget). No search blocked by a filter. fccid.io / fcc.report PDFs were blocked by a bot check (curl gave HTML; a browser-based reader returned page shell only, no table text): FCC harmonic numbers NOT obtained.
Mark: [FULL] read in full, [PART] grepped/partial, [SNIP] search snippet only.

## Verdicts
| Chip owned | Reach 5645-5945 MHz? | Source |
|---|---|---|
| classic ESP32 (WROOM-32) | NO. Tone window measured only 2384-2508 MHz; 2nd harmonic then 4768-5016, 3rd 7152-7524: neither touches 5645-5945. Measured 5.15-5.895 GHz: 0 of 18 comparisons detected. Also esp-sdr-zephyr cannot transmit on it (receive only). | kaboom748 ESP32_Classic_Out-of-Band_RF_Report.pdf [PART]; esp-sdr-zephyr README line 12 [PART] |
| ESP32-S3 | NOT PROVEN, only a theoretical route: 3rd harmonic of an LO at 1882-1982 MHz (inside the S3's measured LO range 1817-2793). Level never measured by anyone I found; my estimate says marginal-to-not receivable (see arithmetic). 2nd-harmonic route is closed: S3 LO tops out at 2793 MHz (PLL locks 2180-2793, nothing above), so 2nd harmonic max = 5586 MHz, 59 MHz short of 5645. | esp-sdr-zephyr doc/dev/tuning-measurements.md lines 13-14, 27, 51-54 [PART] |
| ESP32-C3 | NO (not shown). esp-sdr-zephyr does not list C3 at all. The only C3 TX project (esp32c3rxtx) works 2.3-2.5 GHz and its app refuses TX above 2450 MHz. C3 LO limits beyond that: unmeasured, NOT PROVEN. No divider evidence for C3 (S3/C6 have a 5/6 divider; that is what gives the S3 its 1.8 GHz reach). | esp32c3rxtx README lines 104, 145 [PART] |
Also ESP8266: no (2nd-harmonic peak tracked at 4943.9 MHz; 5.15-5.895 GHz 0 detections). Source: kaboom748 ESP8266 report [PART].

## 1. LO tuning limits (measured, esp-sdr-zephyr, [PART])
- S3: PLL window 2193-2781 MHz; locks on air 2180-2793; LO through divider (PLL/1.2) 1817-2793. "A search from 200 to 6000 MHz found nothing locking directly below 2180 or above 2793."
- C6: PLL 2140-2884; LO 1774 to "at least 2856" (limit was the S3 TX used as source; erratic 2888-2900, above 2908 code 0 = out of window; badge scan reached 1800-2890).
- C5: 2140-2716 and 4734-5900 (no divider). S31: 2200-~2900. ESP32 classic: "not measured". C3: not listed.
- Nobody reports S3/C3/classic at 2823-2973 MHz. The S3 hard top is 2793; the C6 (not owned) goes to ~2890, still short of 2822. So no chip reaches a fundamental high enough for a 2nd harmonic in 5645-5945 (needs 2822-2972).
- Note: the search for the S3 in the 3rd-harmonic region (1882-1982 MHz) is inside its range, but the low-edge sources conflict (1817 vs 1828-1865); 1882+ is above all of them, so the LO itself is fine.

## 2. Harmonic route and arithmetic
Measured harmonics exist but are bench-relative, not dBm:
- Classic ESP32 (kaboom748, HackRF, one board, [PART]): harmonics tracked to 3rd order (H3 of 2412 -> 7221-7244 MHz); NCO tone window 2384-2508 MHz. Report says values are "not power in dBm".
- ESP8266: 2nd harmonic seen at 4943.9 MHz.
- esp-sdr-zephyr impairments.md [PART]: only crystal harmonics (40 MHz xtal lines at 2400/2440) and LO leakage; no TX harmonic level at 2x/3x LO. FCC test report (S3 module 2AC7Z-ESPS3WROOM1, Sporton report 6102610): exists but table text not retrievable. NOT PROVEN.
Estimate (all assumptions marked):
- Hard ceiling: FCC 15.247(d) restricted band (4.5-5.15 GHz and above 5.35) limit is 74 dBuV/m peak @3 m = about -21 dBm EIRP. Certified modules must be at or below this, typically with margin (my assumption: -35 to -50 dBm, NOT PROVEN).
- Free space loss at 5.8 GHz, 1 m: 20*log10(4*pi*d/lambda), lambda = 51.7 mm -> 20*log10(243) = 47.7 dB.
- Received (0 dBi both antennas, ignoring the S3's PCB antenna pattern): harmonic -21 dBm -> -69 dBm (strong); -40 dBm -> -88 dBm (at the edge of -90 dBm sensitivity, picture would be noisy); -50 dBm -> -98 dBm (not receivable).
- For the S3 route it is the 3rd harmonic, not the 2nd, and the module's 2.4 GHz low-pass/balun adds extra loss at 5.7 GHz: so I rate it likely at or below the -40..-50 case: probably NOT receivable at 1 m without a close-in antenna or a preamp. NOT PROVEN either way; a HackRF/spectrum measurement of an S3 at LO 1900 MHz would settle it.
- Also the modulation: harmonic n multiplies FM deviation by n, and AM/IQ content is distorted; a usable analog video FM signal at that level is not shown by anyone.
- Legal side: a deliberately radiated spurious signal at 5.8 GHz is exactly what the emission limits forbid; keep it conducted/shielded or low-power testing only.

## 3. Other Espressif 5 GHz chips
- ESP32-C5 is the only mass-produced 5 GHz one (2.4+5 GHz Wi-Fi 6; Mouser stock March 2026) [SNIP, Espressif/Mouser pages].
- ESP32-C61: 2.4 GHz only. ESP32-E22 (tri-band co-processor, sampling): one third-party FAQ only (esp.run), no Espressif page seen [SNIP]. No SDR support seen for E22.
- ESP32-S31: LO 2200-~2900, no 5 GHz in esp-sdr-zephyr [PART].
- esp-sdr-zephyr supports 5 GHz only on C5 (4734-5900 TX loop, 80 MS/s loop; README table [PART]).

## 4. TX support
- esp-sdr-zephyr README line 12: "transmit DAC on all but the ESP32 (receive only)". README table: S3 80 MS/s loop TX, C6 250 kS/s paced, C5 80 MS/s loop, MCH2022 badge (classic ESP32): "none". Confirmed: classic ESP32 no TX there. C3: not in the table (not supported there).
- Other projects do transmit on classic ESP32 and ESP8266 (kaboom748 ESP-AnalogRadio, FM/AM/SSB, 2.4 GHz only) and C3 (esp32c3rxtx, 2.3-2.5 GHz).

## 5. Harmonic / multiplier projects for 5.8 GHz
None found. Hackaday (2026-11-23 "ESP Microcontrollers As Analog Radios", 2026-10-13 "ESP-SDR Can Now Transmit") and rtl-sdr.com roundup [SNIP + PART]: all stuck at 2.4 or (C5) 5 GHz; a commenter only suggests an external mixer + LO. 5.8 GHz projects found are C5 only: Twotoz/C5VRX (C5 receive of analog FPV video), cyber-murmel/esp-sdr-zephyr, sjunger/esp32-sdr-trx (C5). kaboom748 bench reports are the only measured-harmonic data (to 3rd order, 2.4 GHz source).

## Not done / NEXT
- Actual dBm of 2nd/3rd harmonic from FCC reports (blocked; try browser-based fccid.io with a real session or the Espressif module certificate bundle).
- Chinese-language search (CSDN/Zhihu) for ESP32 harmonic 5.8 GHz.
- Bench test: S3 with esp-sdr-zephyr TX at LO 1882-1982 MHz, 5.8 GHz receiver or HackRF at 1 m.

