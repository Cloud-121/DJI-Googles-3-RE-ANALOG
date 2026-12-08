# Analog FPV colour-bar TX: leads (2026-12-07)
Method: web search + page fetch (snippet-level unless stated), GitHub API for dates/licence. No code downloaded or run. Angles: English, one Chinese query (no Chinese-specific hit). Nothing proven on air.

## Ranked routes
1. **fpv-fm-emulator + HackRF One (or Pluto with AD9361 mod)** - NOT PROVEN (README read via fetch, not run)
   https://github.com/Zapadenec1982/fpv-fm-emulator  MIT, pushed 2026-10-21. Pipeline: colour bars (75%/100%) -> PAL50/NTSC60 composite -> FM -> IQ -> HackRF (native libhackrf) / Pluto (libiio) / SoapySDR (Lime, BladeRF, USRP) / file. Meant for testing FPV detectors, mentions 5.8 GHz mode. Closest match to the goal. HackRF 2-20 MSPS; README recommends 13-15 MSPS. Deviation default not stated. Pluto stock 325 MHz-3.8 GHz only.
2. **hacktv (Codeberg) + HackRF** - NOT PROVEN
   https://codeberg.org/fsphil/hacktv (GitHub copy archived 2026-10; last commit 2026-06-20). Licence GPL-3 (from memory, unchecked; F5OEO fork API shows GPL-3.0). Outputs: hackrf, soapysdr, fl2k, file. HackRF -f up to 7250 MHz. `test:colourbars` exists (man page: https://manpages.ubuntu.com/manpages/noble/man1/hacktv.1.html). FM modes: only pal-fm (6.5 MHz audio subcarrier), apollo-fm, apollo-fsc-fm. NO NTSC-FM mode in that man page (older Ubuntu noble version; current Codeberg may differ, unchecked). -D sets deviation. Candidate command (assembled, untested): `hacktv -o hackrf -m pal-fm -f 5800000000 -a -g 20 -D <Hz> --noaudio test:colourbars`. Needs deviation tuning (typical VTX about 5 MHz, from a web snippet).
3. **ESP32 composite + RTC6705 VTX module (wired composite into a real 5.8 GHz VTX)** - NOT PROVEN, cheapest, most "exactly like a drone"
   - Colour bars from plain ESP32 DAC: https://github.com/hatanart/esp32-fubk  CC0, pushed 2026-12-07; PAL FuBK + NTSC SMPTE bars, internal DAC 20 MS/s, ESP-IDF. Read as snippet only.
   - Alternatives: https://github.com/Roger-random/ESP_8_BIT_composite (MIT, 2026-03, Arduino lib, NTSC/PAL colour, GPIO25), https://github.com/rossumur/esp_8_bit, https://github.com/marciot/ESP32CompositeColorVideo, https://github.com/bitluni/ESP32CompositeVideo (no colour).
   - Set VTX channel: Betaflight RTC6705 drivers (GPL-3, from memory) https://github.com/betaflight/betaflight/blob/master/src/main/drivers/vtx_rtc6705_soft_spi.c (bit-banged, easy ESP32 port); https://github.com/cloidnerux/VTXFirmware (Arduino, 2016, no licence); https://github.com/vigilcoma/analog-vtx-control-lib (ESP32, SmartAudio/Tramp UART only, no licence, 2026-09). Many VTX boards also set channel by button, so no SPI needed.
   - The ESP32 itself does NOT radiate 5.8 GHz; the VTX does. Needs 5V supply and antenna on VTX (never power a VTX without antenna).
4. **Pluto/Pluto+ (AD9363 needs freq unlock to AD9364/9361 range, up to 6 GHz) via fpv-fm-emulator or hacktv soapysdr** - NOT PROVEN. Pluto TX about 7 dBm per a snippet; USB limits ~8 Msps on some setups (lukeswitz/fpv-sdr notes) vs emulator claims 30 MSPS for Pluto+. https://github.com/OpenResearchInstitute/pluto-tx-fm (FM from deviation stream, only 0.26-2.08 MSPS - too narrow for video, unlicensed, 2024).
5. **fpv-fm-emulator/hacktv on LimeSDR/BladeRF via SoapySDR** - NOT PROVEN, same software, pricier boards (both reach 6 GHz, from memory unchecked).

## Dead ends / honest negatives
- PortaPack Mayhem: only Analog TV RECEIVER (PAL AM) and FPV Detect; no analog video TX app found (https://github.com/portapack-mayhem/mayhem-firmware/wiki/Analog-TV-Receiver). Could still run HackRF side in host mode with route 1/2 (PortaPack in HackRF mode acts as a HackRF One).
- rpitx / rpitx2: max ~500 MHz / 1.5 GHz; cannot reach 5.8 GHz (https://github.com/tomwimmenhove/rpitx). Harmonics not a sane route.
- ESP8266 analog TV (cnlohr) transmits on low-band TV only, not 5.8 GHz (HN thread https://news.ycombinator.com/item?id=25330835).
- Wi-Fi chips as FM TX: NOTHING found for RTL8812AU, ath9k, ESP32-C5 transmit. ESP32-C5 only as RECEIVER: https://github.com/Twotoz/C5VRX (GPL-3, 2026-11-30, hackaday https://hackaday.com/2026/10/20/5-ghz-drone-video-with-an-esp32/). Hackaday/rtl-sdr.com say ESP32 family raw IQ TX exists for some chips but not shown at 5.8 GHz or FM video (https://www.rtl-sdr.com/various-projects-independently-find-hidden-sdr-capabilities-in-esp32-microcontrollers/). Queries run: "Wi-Fi chip transmit arbitrary IQ FM analog video 5.8 GHz ESP32-C5 OR RTL8812AU OR ath9k hack", "RTL8812AU OR Atheros OR ESP32-C5 transmit FM video...". Thin search; ESP32-C5 TX-FM remains an open (unlikely) idea.
- Other receive-only (useful for verifying a TX): martinbogo/hackrf-fpv-receiver (includes tools/synth_fpv.py FM-video IQ synthesiser, handy reference), zubon2003/5G8atv-rf-hackrf-decoder, RenderFPV/hackrf-fpv-still-decoder, lukeswitz/fpv-sdr, crossan007/FPVRTX.
- tovstyi/pluto-fpv: digital H.264/QPSK link, not analog (https://github.com/tovstyi/pluto-fpv).
- Forks of hacktv (not checked for FM-NTSC): F5OEO/hacktv (2019), captainjack fork, SarahRoseLives/HackTVLive (NTSC, AM, amateur, 2025, no licence).
- Not covered: Gitee/CSDN/Zhihu code search, GNU Radio flowgraphs (no hit surfaced), Japanese sources.

## Legal
5.8 GHz TX power/band limits vary by country; use dummy load/attenuator or very low power, short tests. HackRF power at 5.8 GHz is low and spurious.

## Marketplace keyword list
Radio: HackRF, HackRF One, PortaPack, Mayhem, H2/H4M, Pluto, PlutoSDR, ADALM, Pluto+, Antsdr, LibreSDR, E310/E200 (AD936x), LimeSDR, BladeRF, USRP, SoapySDR. (RTL-SDR / Airspy / SDRplay = receive only, ignore.)
VTX route: VTX 5.8G, 5.8GHz transmitter, FPV transmitter, 25mW/200mW/600mW, RTC6705, TS5823, TS832, TX5823, Boscam, Eachine TX, AIO camera, FPV camera (e.g. Caddx/Runcam), Tramp, SmartAudio, Raceband, ESP32 (plain ESP32/WROOM/DevKit with DAC pins GPIO25/26; S2/S3/C3/C6 have NO DAC), ESP32-C5 (receiver only).
FPV receivers/goggles for testing: RX5808, RX5805, 5.8G receiver, Eachine ROTG, Fatshark.

