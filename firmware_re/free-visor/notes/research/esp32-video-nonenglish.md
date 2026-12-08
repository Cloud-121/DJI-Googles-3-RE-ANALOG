# ESP32 radiating video by itself: non-English / forum sweep (2026-12-07)
Answer: NO published project found where an ESP32 radiates an ANALOG (FM/AM) video picture by itself. YES for DIGITAL video (DVB-S/S2) from a bare ESP32-C3 at 2.3-2.45 GHz and from a bare ESP32-C5 at 5715 MHz. NOTHING at 5645-5945 MHz analog FM. (Absence = NOT PROVEN, only "not found" with the queries below.)
Existing leads.md already knew C5VRX (receiver) and hackaday 2026/10/20; not repeated except as context.

## Finds (chip | freq | modulation | shows | link | how read)
1. ESP32-C3 | 2300-2450 MHz (firmware limit; example 2370) | DVB-S/S2 digital QPSK/8PSK/16APSK/32APSK, up to 1 MS/s | live camera, film, test card; PC makes the stream, C3 writes I/Q into its Wi-Fi DAC, no external RF | https://github.com/SP8ESA/ESP32-DATV | README read in full (fetch)
   Hackaday write-up (says "no external hardware needed"): https://hackaday.com/2026/10/14/using-an-esp32-c3s-rf-hardware-for-dvb-s2-video-transmission/ - read in full. Also Chinese reposts (feaOS, einkcn) and Japanese FabScene - snippet only.
2. ESP32-C5 | 5715.000 MHz (6 cm amateur band, inside the 5645-5945 range) | DVB-S2 digital QPSK (RX at 250 kS/s tested); TX path = "CW/beacon" built from fedaykinofdune's C5 TX register path + QPSK tables | test card/camera/video loop with callsign, stored in C5 flash, received on phone, MER ~17 dB | https://forum.batc.org.uk/viewtopic.php?p=40813 (v0.19-beta, 2026-11-11, "experimental", author asks for output-power measurement) | post read in full
   Project overview: https://www.ok1cdj.com/posts/esp32-atv-overview/ (read, partly). Needs amateur licence; C3 and C5 boards (Waveshare ESP32-C5-Zero ~EUR10).
   Related: https://forum.amsat-dl.org/index.php?thread/5015-esp32-c3-as-a-datv-transmitter/ (snippet), https://forum.batc.org.uk/viewtopic.php?t=9567 (snippet).
3. ESP32-C5 (also C6, classic ESP32, ESP8266) | 2.4 GHz and (C5 only) 5 GHz | ANALOG FM (stereo audio, RDS), AM, SSB | AUDIO only, no video | https://github.com/kaboom748/ESP-AnalogRadio | README read (first ~90 lines). 5 GHz TX frequencies not stated in what I read; examples use 2442 MHz. This is the nearest thing to "analog FM from an ESP32 at 5 GHz": proves FM modulation by software works; video would need ~6 MHz-wide baseband, NOT shown. NOT PROVEN for video.
4. ESP32-C5 TX firmware base: https://github.com/fedaykinofdune/esp32-C5-sdr-tx | I/Q playback via transmit DAC, "experimental"; README read (partial). No video demo there; "don't perform radiative tests" warning in README.
5. ESP-SDR (ESPARGOS) https://github.com/ESPARGOS/esp-sdr | README says "receive-only"; PLL locks near 2.4 GHz and 5 GHz (C5), tuning 100-6000 MHz accepted. Read partly. TX variants are the forks above and https://github.com/whstudio123/esp32-iq-tx (ESP32-S3/S31, QPSK/16QAM OFDM test waveforms, no video; read partly).
6. esp32-sdr-trx (S3, 13 cm FM/SSB VOICE transmitter) https://www.rtl-sdr.com/esp32-sdr-trx-use-an-esp32-s3-as-a-receiver-for-sdr-and-as-an-fm-ssb-voice-transmitter-on-13cm/ | 2.4 GHz FM voice | snippet only.

## Not video-radiating (checked, to skip)
- Receivers only: C5VRX (https://github.com/Twotoz/C5VRX, CSDN history article), ESPsoup (pit711/ESPsoup, receive-only, 5.362-5.945 GHz analog FPV demod, via https://karakavuz.com/en/the-hidden-esp32-sdr-revolution-complete-guide-to-espsoup-c5vrx-5-8-ghz-fpv-receiver-and-esp32-datv-dvb-s2-transmitter/ read partly), keysemails/fpv_intercept (RX), Habr/YouTube RX5808 DIY (RX).
- Wired composite only (GPIO/DAC to RCA, not radiated): ESP_8_BIT, aquaticus esp32_composite_video_lib, CSDN "ESP32CompositeVideo", Anemoia-ESP32, reddit r/esp32 "clean PAL signal" (hcinlj) - all cable; snippets.
- Wi-Fi digital video links (not FM/TV standard): OVLink (https://qiita.com/ovlink000/items/a248daca7480dff70670, Japanese, ESP32, licence-free digital), Ncerzzk/esp-vtx, wooky/esp32-analog-video-over-wifi (camera NTSC digitised over Wi-Fi), atomic14/esp32-tv.
- FM broadcast-band audio from one GPIO (88-108 MHz, audio only): Instructables "ESP32 FM Transmitter Using One GPIO Pin", CSDN "ESP32纯数字FM发射器". ESP8266 analog TV (cnlohr) already in leads.md.

## Queries run (no hit for analog video TX)
baidu: "ESP32 模拟图传 发射 5.8G"; "ESP32 电视信号 发射 DAC 视频 射频"; "ESP32 5.8G 单音 发射 C5"; "ESP32 发射 PAL 视频 无线电视".
bingcn: "ESP32 发射 模拟电视 FM 视频 无需发射模块 Wi-Fi射频 IQ 发射"; "ESP32-C5 5.8G 发射 视频 FM 调制 图传 自制"; "ESP32 DVB-S2 发射 ESP32-C3 视频 无线 中文".
ddg (Russian): "ESP32 передатчик аналогового видео 5.8 ГГц без видеопередатчика habr"; "ESP32 телевизионный передатчик Wi-Fi радио PAL эфир" (only internet-radio junk).
ddg (Japanese): "ESP32 映像 送信 5.8GHz アナログ FM 単体"; "ESP32 アナログテレビ 電波 送信 Wi-Fi 無線 NTSC qiita".
ddg (English forums): hackaday, hackaday.io, rcgroups/intofpv, reddit, youtube wordings of "ESP32(-C5) transmit analog FM video 5.8 GHz". Gitee/Zhihu/Bilibili: no direct search done (baidu/bingcn results listed none). Reddit and RCGroups were reached only via search-engine snippets (no thread found), not searched natively. No safety-filter blocks hit. Folders read first: (local scratch) (leads.md; dji-radio-tx.md, wifi-card-tx.md not re-read).

## Takeaways for the project
- 5.8 GHz TX from a bare C5 is real (5715 MHz DVB-S2, BATC post), but digital, not FM that an analog VTX receiver/goggles can show. Digital DVB-S2 needs a DVB receiver.
- FM-by-software exists on the same hardware (ESP-AnalogRadio incl. C5 5 GHz, audio). Putting an FM PAL/NTSC composite (about 6 MHz + deviation, ~15-20 MHz channel) through the C5 I/Q DAC is an unproven idea; C5 I/Q rate/bandwidth for that is unknown (DATV works at <=1 MS/s only; ESP32 TX DACs are low-rate). Treat as NOT PROVEN, likely sample-rate-limited.
- Borrowable code: SP8ESA/ESP32-DATV (C3 TX path), fedaykinofdune/esp32-C5-sdr-tx (C5 TX register path), ESP-AnalogRadio (FM modulator), ESPARGOS/esp-sdr (RF setup). Licences not checked.
- Legal: all authors say licence/attenuator needed; 5715 MHz is amateur band.
- Privacy leak: none seen.

