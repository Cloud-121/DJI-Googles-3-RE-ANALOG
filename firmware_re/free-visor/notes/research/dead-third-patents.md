# Dead third (507 ms cycle, ~169 ms off): patent search, 2026-12-08

## Verdict
NOT FOUND. No patent found that describes a ground-unit receive schedule of ~507 ms with ~169 ms off, or any idle-search cycle of that length, or what switches it off.
Only DJI patent with a ground-unit time structure is US8908573B1 (and family US9596026B2): a 5 ms frame, so 100x too short, with a 1-subframe uplink slot + 1-subframe channel-measure slot + 16/17 downlink. It does NOT match 1/3 off and no 507 ms period. It does say: an unlinked side may "establish the connection via a channel scan", and that the whole frame can be given to uplink when the link is poor. That is the same kind of idea as an idle-search gate, but gives no timing for it.
Practical meaning: the gate is firmware behaviour not published in patents; the Cloud-121 patch lead (notes/radio-gate.md) remains the only control lead. Search tool was a general web search that only returns summaries, not Google Patents full-text queries by assignee, so "not found" is limited (see queries).

## Findings
1. US8908573B1 "Data communication systems and methods", SZ DJI, filed 2014-01-30, priority 2013-09-26. READ via fetch (first ~200k of 390k chars; claims/description parts, text has no paragraph numbers, cited by figure text).
   - Frame: 19 subframes of 0.25 ms (T1 uplink, T2 channel measurement, T3-T19 downlink), guards TG1 150 us, TG2 150 us, TG3 200 us; "5 ms" frame; downlink 16 x 0.25 = 4 ms. (Source text has typos, e.g. uplink "250 ms".) Fig 6 swaps T1/T2.
   - Channel scan: if uplink frequency known to one side only, "the other party may establish the connection via a channel scan"; N channels scanned over M frames (M<=N) using the measurement subframe.
   - Poor channel: whole frame can be uplink-only; after sync loss the second terminal can go uplink-only until uplink data arrives.
   - Duty cycle of receiver: not stated. Control when linked/off switch: nothing like it.
2. US10779275B2 (Amimon/Teradek, filed 2017): READ via fetch (claims + description). Wi-Fi FPV, drone stops video for starving period T2 so control can win the channel. Drone side only, no ms values. Not our case.
3. US 2020/0302806 "Monitoring method and system" (SZ DJI): SNIPPET only (page returned 403). About detecting UAVs; frequency hopping at slot/subframe level; detector scans channels. Not a receive schedule.
4. Snippet only, not DJI, not matching: US7580444B2 (periodic interference measurement), US6643278B1, WO2023225388A1 (UAV channel dwell 15 ms, 10 ms duty cycles), US5940746A (radiotelephone intermittent scan mode, stops on key/service found: concept "stop scanning when linked"), US11233537 (DJI antenna multiplexing, time-domain hopping), US8315570, US20190236962A1.
5. DJI manuals (not patents) mention "No detected signal / detected not linked" states only; no timing.

## Queries run (WebSearch, English unless noted)
1. SZ DJI patent image transmission time division frame structure receiving end search channel when no link
2. DJI patent frequency hopping image transmission ground end receiver scan other channels periodically interference measurement slot
3. SZ DJI ... UAV remote controller frequency hopping search synchronization timeslot receive window period image transmission ground terminal
4. (Chinese) 深圳市大疆创新科技 专利 图传 跳频 接收端 搜索 同步 时隙 周期 空闲 信道检测
5. patent video downlink receiver periodically leaves working channel to scan spectrum ... UAV FPV goggles
6. SZ DJI patent image transmission ground end searching state link time slot ... no signal
7. webread --search baidu "大疆 专利 图传 接收端 搜索 信道 无链路 时分 帧 周期" (only DJI marketing pages)
Angles used: English patents, CN web search, Baidu. Not used: Espacenet / PatentScope / CNIPA direct queries, JP, assignee-filtered Google Patents (WebSearch cannot filter assignee).

## Leads not followed
- US9596026B2 (family of 8908573), US8924044B1 (DJI remote control methods), CN113342050B and CN110945870A (DJI, content unseen), rest of US8908573 text after char 200000.
- Direct Google Patents assignee search (inassignee:"SZ DJI Technology") with terms "search window", "frequency hopping synchronization", "link establishment", "OcuSync" - needs a browser (webread) run.
- Two rounds were given to the DJI-time-slot line and to the generic scan line; both dropped.
