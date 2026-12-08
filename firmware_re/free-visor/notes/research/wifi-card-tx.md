# Wi-Fi card as arbitrary-waveform TX (PARTIAL, 2026-12-07)
Status: INCOMPLETE. The research session was stopped by an API safeguard flag after 3 searches. Most verdicts are UNKNOWN.

## Proven locally
- Card: MT7921K (RZ608) 14c3:0608 at 29:00.0.
- `iw phy` lists 5745-5825 MHz (ch 149-165) at 30 dBm, and 5845/5865/5885 MHz (ch 169-177) at 27 dBm "no IR" (no initiating radiation).
- 5955-5995 MHz (6 GHz band) are disabled under the US regdom.
- So 5725-5850 is tunable as a normal Wi-Fi channel. Whether it holds a continuous carrier: UNKNOWN (not tested).
- Running kernel 6.17.0-14 config has `# CONFIG_NL80211_TESTMODE is not set`. The stock Ubuntu kernel therefore has no mt76 testmode.

## Leads found (SNIPPET only, titles from search results, NOT read)
- mt76 mt7921 testmode patch (WIP, 2021): https://lists.infradead.org/pipermail/linux-mediatek/2021-June/025424.html and https://github.com/LorenzoBianconi/wireless-drivers-next/commit/1ce0e176eea1b5227391b221baf8d78e3b057ffd
- mt76 testmode header: https://github.com/openwrt/mt76/blob/master/testmode.h
- https://github.com/Nullenterspace/mt76-testmode (unknown content)
- https://github.com/morrownr/mt76 (out-of-tree mt76 incl. MT7921)
- Testmode only sends Wi-Fi OFDM/CCK frames with chosen rate and power, as far as the patch title suggests (UNVERIFIED). That is not an FM waveform.

## Verdicts
- MT7921K: UNKNOWN. Not proven to work, and no arbitrary-IQ path found. Would need a firmware-level DAC/IQ playback mode (the MCU firmware is closed and signed, status unchecked).
- WCN3990: UNKNOWN, not searched.

## Not done
ATE/QA tools, tone/CW modes, IQ/ICAP playback, Nexmon/openwifi-style projects, papers, WCN3990, whether the carrier can be held. The earlier leads file (leads.md) favors HackRF or an ESP32 plus RTC6705 VTX.

