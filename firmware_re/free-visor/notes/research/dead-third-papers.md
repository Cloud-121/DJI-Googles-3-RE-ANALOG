# Dead third (507 ms cycle / ~169 ms gap): public papers and talks on DJI link timing. 2026-12-08
Angle: academic papers and conference talks only. Labels: [FULL] read in full text, [PART] fetched, only parts read, [SNIP] search snippet.

## VERDICT
NOT FOUND. No public measurement shows a ~0.5 s cycle with a ~1/3 receive gap on a ground unit, and none says what a ground unit does while searching vs linked.
The only ~0.5 s figure in the literature is the drone's DroneID broadcast, 640 ms (NDSS 2023) or "~600 ms" (community repos). It is a transmit interval on the drone, not 507 ms, and not a gap on the receiver. Treat it as a different thing; the near-match to 507 is probably chance (not proven either way).
Papers studied the drone's TX with an external SDR. None looked at what the goggles/RC receiver does. Only "unlinked" statement found: MDPI 10/1/36 says "during normal flight this link is continuously active" (nothing on searching).
So the evidence for the dead third stays our own measurements plus the Cloud-121 patch (radio-gate.md), which point at an idle-search gate and/or a low-gain step inside the goggles firmware.

## Findings
1. NDSS 2023, Schiller et al. (RUB), "Drone Security and the Mysterious Case of DJI's DroneID" [FULL text, pdftotext; sections on OcuSync and DroneID]. Cite: ndss-symposium.org/wp-content/uploads/2023/02/ndss2023_f217_paper.pdf
   - DroneID packets "repeatedly broadcast every 640 ms"; frame 9 OFDM symbols, 1024-pt FFT, 15.36 MHz incl. guard (10 MHz used); Mavic 2 and older drop symbol 1, 576 us frame. USRP B205-mini capture.
   - OcuSync described only from DJI/FCC: downlink 20 MHz OFDM; control uplink "frequency hopping with narrower" channels. No TDD slot timing, no frame period of video link, no ground-unit searching behaviour. 37% of expected DroneID packets decoded (their receiver, not a link property).
2. MDPI Drones 10/1/36 (open-set UAV signal identification) [PART, first 100k of 126k chars]. OcuSync 2.0 about 10 MHz wide, OFDM symbol ~30 us (autocorrelation), 10 s recordings at 30 Msps, "adopts TDD" to separate uplink control and downlink video, no slot numbers. "During normal flight, this link is continuously active."
3. RTU "Identifying and Analyzing DJI Drone Signals" (ETR 2025, DOI 10.17770/etr2025vol5.8486), DJI Air 3, HackRF 50 MHz [FULL text, pdftotext]. A 10 ms spectrogram window shows bursts separated by quiet periods; bursts 9.38-10.91 MHz wide; "regular intervals", no period given. No linked/unlinked comparison.
4. ICTC 2025 "Real-Time OcuSync Demodulator: SDR-based" (uplink demod, splits IQ into candidate regions by duration/bandwidth) [SNIP only; the cloudfront abstract URL returned 403]. Not read; may hold uplink burst durations. Lead.
5. arXiv 2504.02844 (ZC sequences and time-frequency images; Mini 3 Pro Remote ID) [SNIP]: frame 15 OFDM symbols, 2048 subcarriers, ~1 ms. Drone side only.
6. GitHub huangjiansheng321-cloud/dji-drone-ocusync-research (O3/O4/O4+ PHY, not a paper) [PART]: only PHY numbers (30.72 MS/s; 15 kHz/2048 FFT for O3 and O4+; 30 kHz/1024 FFT for O4), recordings ~20 ms. No frame period.
7. GitHub proto17/dji_droneid [grep of README]: "DroneID bursts every ~600 ms", 9 symbols, 10 MHz. Same as NDSS, drone TX.
8. counteruavhub.com blog (O3/O4 deep dive) [PART]: all timing asserted without source (hop 1-2 ms; O3 ~500 us dwell; O4 ~100 us; frame 10-50 ms). Not evidence. Srikanthv46/signal-intelligence README [SNIP]: "O4 30 kHz, 2.5 ms TDD frame" - single community claim, unverified; nothing near 507 ms.
9. 40C3 talk "From Silicon to Spectrum: Reverse Engineering DJI's Drone Security Stack" (Dongok Kim) [PART, schedule page only]: recovers OcuSync 4 uplink, downlink, broadcast PHY from modem firmware, checked on RF captures. Page has no numbers; no slides/video link. Best lead for real frame/slot timing.
10. Anquanke blog (CN) [SNIP]: DJI power-on broadcast hops from 2403.5 MHz, 2 MHz step, 32 points, 1 MHz wide, no pattern seen. Drone side.

## Does it change when linked?
No public data on the ground unit either way. Indirect: DroneID at 640 ms runs regardless of link (NDSS), so the drone side has a fixed ~0.6 s broadcast clock; whether goggles' search cycle relates to it is untested. Cheap test for us (idea, not run): with a drone off, is our 507 ms period fixed vs the 640 ms DroneID clock when a drone is powered nearby; if the gate period does not move with a nearby drone, it is internal.

## Queries run (WebSearch; all 2026-12-08)
1. DroneSecurity DJI DroneID OcuSync reverse engineering NDSS 2023 frame structure timing
2. OcuSync downlink uplink time division frame duration measurement SDR paper
3. DJI O3 O4 OcuSync 3 4 goggles receiver signal analysis spectrogram frame structure OFDM time slots measurement
4. DJI Goggles remote controller not connected searching for aircraft RF spectrum periodic burst pattern measured SDR
5. 大疆 OcuSync 图传 帧结构 时隙 上下行 TDD 周期 毫秒 测量 跳频 搜索
6. arXiv DJI OcuSync video downlink physical layer reverse engineering frame period milliseconds TDD gap goggles
Angles: English web, one Chinese query (no Baidu/Bing-CN/J-STAGE/patent search done). Two rounds on "ground unit searching" gave nothing; dropped. No safety filter blocks hit.
Fetched: NDSS PDF, RTU PDF (full); MDPI, GitHub x2, counteruavhub, CCC page (partial).

## Leads not followed
- ICTC 2025 OcuSync demodulator paper (403 on abstract link; try the full paper or author page).
- 40C3 talk video/slides (OcuSync 4 downlink/uplink PHY from modem firmware) - ask whether a recording exists; may give the real TDD frame.
- CCC Camp 2023 talk (ref [8] on the 40C3 page), Penthertz and Neodyme slides (named in web-closed-radio-sdr-tricks.md; not re-read here).
- Theses (RUB master theses on DroneSecurity, Mavic/OcuSync): not searched.
- Baidu/CNKI, J-STAGE, patents (DJI TDD / frequency-scan patents would be the likeliest place for a "scan for aircraft" duty cycle).
- Srikanthv46/signal-intelligence "2.5 ms TDD frame" README, check source.
