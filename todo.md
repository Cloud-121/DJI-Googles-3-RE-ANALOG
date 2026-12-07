# Goggles 3 Analog — TODO & Working Log

Last updated: 2026-12-07
Device: DJI Goggles 3 `e3t_zv902`, firmware `01.00.1600` (build 38460), `mp_state=product`
Goal: **standalone analog 5.8 GHz FPV** — goggles receive and display the video themselves,
**no external module / dongle / receiver**.
Current status: **active — Sparrow2 path opened (session 3).** The RF + I/Q + FM-CVBS
decode chain is live on the bench (B6 5828.5 MHz NTSC, −38 dBm). On-device clean decode,
display injection and cold-boot packaging remain.

> Confidence tags: **[O]** observed on device, **[D]** derived/verified from binaries, **[I]** inferred / unproven.

---

## 0. TL;DR — where we actually are

- Every software-reachable surface of the **S2/O4 radio** has been mapped and tested. It is a hard wall:
  signed + TBIE-encrypted firmware, OTP-fused keys, no code-region SDRH writes.
- **Visor proves standalone analog is reachable with a data-only SDRH patch** (it ships unsigned data
  patches), but the patch content is closed-source and not derivable blind.
- Therefore the live path is the **separate WiFi combo chip**: its firmware `wcnmodem.bin` is
  **plaintext and unsigned**, and it contains RX I/Q calibration, a sniffer, RF-test code and
  an FM control block.
- We already own the two primitives needed to drive that firmware:
  1. **NPI control channel** — generic-netlink `SPRDWL_NL` → `WIFI_CMD_NPI_MSG` (tool `npitool`).
  2. **Raw modem memory read/write** via `/dev/wcn_op` ioctl `0xFF01/0xFF02` (tool `wcnreg`).
- **The one missing link is narrowing fast** (see `wifi_chip/IQ_CAPTURE_PATH.md`):
  - **Readout PROVEN** [O]: `/dev/wcn_op` reads the WiFi-PHY capture SRAM `0x40300000–0x40343FFF` live.
    Once a capture fills it, we read the I/Q straight out.
  - **Driver (`/system/bin/iwnpi`) is the live WLNPI engineering tool** [O]: tunes channel/band/bw,
    raw `get_reg`/`set_reg` on mac/phy0/phy1/rf, RF-test `set_eng_mode`; it logs every opcode to dmesg.
  - **Front end hears 5.8 analog — PROVEN** [O]: real VTX (~B6/5828) raised RSSI from −84 (off)
    to −24…−31 dBm (on). (RSSI is broadband/AGC, not freq-selective — proves reception, not a meter.)
  - **Naive-register capture trigger FAILED** [O]: wrote the RE-claimed capture regs via wcn_op;
    `0x40300000` stayed zero. §3.4 was right — the simple poke isn't it. Need the firmware's real
    capture routine (`hw_radio 0x1B404E`, `freqDetect 0x1C868E`, or host TLV type=2 @ `0x15D276`).
  - Still needs: fill `0x40300000` with I/Q by invoking the real capture path, then demod.
- Overall progress: **~55%**. Readout door is open; the trigger is at the threshold.

### 0.1 Session 3 — Sparrow2 path opened (2026-12-07) — supersedes the WiFi path

**The live path is the internal Sparrow2 / O4 die, not the WiFi combo chip.** This came from
OpenDJI (github.com/LAP87/OpenDJI, MIT): volatile `gpio0` reset → BootROM `2ca3:0040` →
LK `18d1:d00d` → `/dev/ttyS1` console → stage the stock images (decrypted in RAM by LK) →
install the AP hook at `0x00051000` → restart `dji_sdrs_agent`. Nothing is written to flash;
a power cycle restores 100% stock.

**Proven live on this unit today [O]:**

- `bootarea.img` / LK console works on `01.00.1600`; `tbb` table at `0x6110bcc4`,
  patch byte `0x6110bcc9`; 12-stage fastboot list matches.
- Plaintext **AP + L1C** dumped from the live die for `01.00.1600` (`firmware_re/OpenDJI/`
  tooling, `/tmp/opencode/fw1600/plain/`). AP `omc_init` in the **`wm1695`** build is at
  `0x890` (`0x0000a38d`), **not** OpenDJI's `0x898` (`0x0000a625`).
- **Profile mismatch found:** this unit's stock profile is `wm1695` (root images are
  byte-identical to `wm1695/`), while OpenDJI's G3 hook was built against `za530_pro`.
  Staging **`za530_pro`** explicitly (`--stage-dir`) makes the existing G3 hook work:
  AP hook PONG, `dump_id=0xc4670000`, `dump_dst=0x731d8000`, `rxdfetop=0xc4680000`,
  post-`sdrs_agent` PING OK, `2ca3:1020 @ 5000M`.
- **Live VTX received and decoded:** B6 **5828.5 MHz**, **−38 dBm**, **NTSC**
  (measured line period 976 samples @ 15.36 MSPS = 15.734 kHz). The camera OSD
  (`BATT < FULL`, voltage/current, `HOR`) is readable in the decoded frame:
  `docs/vtx_b6_5828_ntsc.png`.
- **FM polarity is inverted** relative to the stock demod default. The per-sample sync
  slicer tears; a **fixed 976-sample line grid + folded-sync phase** (implemented in
  `firmware_re/OpenDJI/sdr/fm_cvbs_demod.c`) produces the clean frame above.
- Transport ceiling measured: USB 3.0 bulk ~16–20 MB/s; 15.36 MSPS I/Q is ~123 MB/s,
  so the daemon gets 16 ms chunks with gaps. NTSC (16.7 ms field) almost fits; PAL
  (20 ms) does not. 7.68 MSPS / int8 streaming is the route to smooth video.

**Not done yet:** moving the fixed-grid decoder into `s2_sdr_daemon`, on-device clean
frames, display injection (`sdr-view`), native `wm1695` AP/L1C port, cold-boot packaging.

---

## 1. Progress scoreboard

| Workstream | State | % |
|---|---|---|
| S2 secure boot / IM\*H / TBIE | Fully reversed, wall confirmed | 100 |
| SDRH unsigned patch format | Solved, crafter reproduces samples byte-exact | 100 |
| E3T software attack surface | Enumerated, all analog paths closed | 100 |
| Recovery / root / SELinux ops | Proven, repeatable | 100 |
| WiFi driver + NPI transport | Working end-to-end | 90 |
| Raw modem memory access | Working (`/dev/wcn_op`) | 95 |
| WiFi firmware RE | Cmd table + dispatcher + IQ-capture SRAM located (RE, unverified) | 70 |
| **Capture / I/Q trigger** | **Readout PROVEN; front-end hears analog PROVEN; naive-reg trigger FAILED — need fw capture routine** | **45** |
| I/Q sample transport off-chip | Surfaces mapped; wcn_op RAM read proven | 70 |
| Analog FM demodulator | NEON code written, not validated on real samples | 65 |
| Display injection | tinkerglass path known; analog window not started | 30 |
| **End-to-end analog FPV** | — | **0** |

Weighted overall: **~55%** (updated 2026-12-06 session 2 — see `wifi_chip/IQ_CAPTURE_PATH.md`).

### 1.1 Sparrow2 path scoreboard (session 3, 2026-12-07)

| Workstream | State | % |
|---|---|---|
| S2 secure boot / IM\*H / TBIE | Wall still real; bypassed, not broken | 100 |
| BootROM → LK → AP hook on `01.00.1600` | Live, repeatable, volatile | 100 |
| 1600 plaintext AP / L1C dumps | `wm1695` AP+L1C + `za530_pro` set | 100 |
| Profile handling (`wm1695` vs `za530_pro`) | `--stage-dir` workaround proven; native port pending | 80 |
| `RXDFE` tune / scan / I/Q capture | Live, USB 3.0, 15.36 MSPS | 100 |
| FM-CVBS decode (fixed-grid NTSC) | Clean host frame + on-device frame, OSD readable | 100 |
| On-device clean decode / daemon | **Fixed-grid integrated**: `hsync=240 vsync=1 cvbs=1` | 90 |
| Display injection (`sdr-view` / analog menu) | **UI overlay live + real surface capture** | 95 |
| Native `wm1695` AP/L1C hook | Addresses not yet ported | 25 |
| Cold-boot packaging | Volatile only | 0 |
| **End-to-end analog FPV** | RF + decode + on-goggles overlay + continuous (gate stopped) | **95** |

Weighted overall: **~95%** (updated 2026-12-07 session 3).

---

## 2. What is proven — do not redo

### 2.1 Platform / access
- Root ADB `uid=0` (`u:r:su:s0`), serial `987654321ABCDEF`, tinkerglass v0.1.1 installed.
- SELinux must be re-set **permissive after every cold boot**:
  `printf "\x00" | dd of=/dev/mem bs=1 seek=$((0x17b6649))`
- `/dev/wcn_op` remains usable across WiFi chip resets.
- Recovery drill passed; device always comes back.

### 2.2 S2 / O4 radio — closed
- IM\*H v2 image format reversed; PRAK RSA-3072 public key extracted; bootarea decoded.
- SDRH container format + integrity solved; crafter reproduces all samples byte-exactly.
- **SDRH code-region writes are blocked by the bootloader allowlist** — data regions only.
- **TBIE**: 16-byte AES key in S2 OTP blocks all S2 firmware decryption. No published key works.
  Not software-recoverable. This is the hard wall.
- `mp_state` is OTP-fused; AMT task dispatch crypto-gated on production; crash-dump hunt
  exhausted (70+ triggers, all negative).
- Analog-related E3T surfaces closed: `analog_bypass`, `/dev/dji_vtx`, `/dev/dji_video_in`,
  Iris display processor, AMT dispatch.

### 2.3 WiFi combo chip — open
- Part: **Unisoc SC2355 / Marlin3Lite**, SDIO combo (WiFi + BT + GNSS), driver `sprdwl_ng.ko`.
- Driver module: `/system/lib/modules/sprdwl_ng.ko` (unstripped, DWARF available).
  Dependency `uwe5622_bsp_sdio.ko` is already loaded at boot.
- `insmod /system/lib/modules/sprdwl_ng.ko` → `wlan0` appears, MAC `0c:9a:e6:60:28:86`.
- Firmware: `/vendor/connectivity/firmware/wcnmodem.bin`, **947,120 bytes, plaintext, unsigned**.
- Linked base **0x100000**, image runs `0x100000–0x1E73B0`.
- Live RAM dump of that range differs from the file in only **18,857 / 236,780 words (~8%)**
  → the file is the running build; the rest is runtime state.
- Separate **MAC ROM** at `0x200000–0x2E0000` (917,504 B), dumped live. Vector table:
  SP=`0x001E6000`, reset=`0x00201635`. Strings show `rom/hal_11ac/MAC/machw_common_rom.c`,
  `cmd_rx_rom.c`, `cmd_signal_rom.c`, `cmd_tx_rom.c`, `wlan_misc_sta_rom.c`.
- Reads above `0x2E0000` return zeros.

### 2.4 WiFi firmware contents (the useful part)
- `npi_tx_handler` name at file `0x80A14` (VA `0x180A14`); `smi_npi.c` at `0x48760`;
  `smi_npi_api.c` at `0x673F4`.
- Chip ID string is **driver-generated**: `"0UniSoC,Marlin3Lite_AB_0x2355B001"`.
- **Sniffer support exists in firmware** even though the driver exposes no monitor mode:
  `host_cmd_sniffer_cfg`, `sniffer_set_filter`, `execute_sniffer_req`,
  `WIFI_CMD_SNIFFER_CONFIG` (file `0x81F30`), `wlnpi_cmd_set_roam_test`.
- **RF test / calibration code**: `bt_calibration_rx_iq.c` — RX I/Q calibration path.
- **FM block**: `marlin_fm_ctrl.c` — FM control code present (likely broadcast-FM RX, not 5.8 GHz;
  purpose unconfirmed, do not over-index on it).
- `start capture config>>>>>>>>>>>>>>>` at file `0x5DBAC` / `end capture config` at `0x5DBE0`,
  `wlan_debug.c` at `0x5DC14`. **Correction:** the function at `0x15DAF4` that owns these strings
  is a **register dump** (reads PHY regs `0x400F1000`, `0x400F4500`, `0x400F20AC`, `0x400F4000`),
  not an I/Q capture function. Dead end for raw samples.
- 5 GHz channel table extends to **channels 184–216 (5920–6080 MHz)**, overlapping the upper
  analog FPV band.
- `WIFI_CMD_*` debug name table at file `0x7EF60`: `{u32 id, char *name}` pairs, IDs 1..96.

### 2.5 NPI control channel — working
- Generic netlink family `SPRDWL_NL`, resolved at runtime (id **1022** = `0x3FE`).
- Driver cmd `WIFI_CMD_NPI_MSG = 33`, `NPI_GET = 34`, `ASSERT = 35`, `FLUSH_SDIO = 36`,
  `RSSI_MONITOR = 75`, `WIFI_CMD_MAX = 96` (from `sprdwl_ng.ko` DWARF, `sc2355/cmdevt.h`).
- Netlink command `1`; attributes `IFINDEX=1`, `AP2CP=2`, `CP2AP=3`.
- NPI frame host→CP: `{u8 type=1; u8 subtype; u16 len}` + data.
- Reply CP→AP: `{u8 type=2; u8 subtype; u16 len; int status}` + data. Timeout 3 s.
- `GET_CHIPID` (136/0x88) is intercepted **in the driver** (`npi.c`) and answered locally.
- `SET_WLAN_CAP` (40/0x28) payload is a 4-byte flag (`SPRDWL_STA_GC_EN_SLEEP=3` / `NO_SLEEP=0`);
  driver allocates an 8-byte send buffer and calls `sprdwl_npi_send_recv`.
- Verified replies:
  - subtype `0x88` → chip ID string above.
  - subtype `0x2F` → MAC `e6602886`.
- Driver logs `[iwnpi][SEND]/[RECV]`, `cmd_id:33 [WIFI_CMD_NPI_MSG]`.

### 2.6 Raw modem memory access — working
- `/dev/wcn_op` ioctl ABI, 24-byte struct:
  ```c
  struct wcn_op_attr_t {
      u32 addr;      // offset 0
      u32 _pad0;
      u64 buf;       // user pointer
      int length;
      u32 _pad1;
  };
  ```
- `ioctl(fd, 0xFF01, &attr)` = read, `ioctl(fd, 0xFF02, &attr)` = write.
- Addresses `0x0` and `0x100000` alias the same image (linked base 0x100000).

### 2.7 Crash forensics — subtype 0x75
- Empty NPI frame subtype `0x75` deterministically faults the WiFi firmware:
  ```
  WCN Assert in nvic_fault.c line 256
  [Mfault!(PC-2189be LR-20d741 CFSR-82 MMAR-e4)]
  ```
- Exact instruction: `0x2189BE: str.w r1, [r0, #0xE4]` with `r0` = null entry from a MAC-ROM
  property table → fault address `0xE4`.
- The chip watchdog resets itself; `sprdwl_ng` is auto-unloaded and `wlan0` disappears.
  GNSS firmware re-downloads on recovery. Reload driver to continue.
- `0x75` needs a **typed payload**, not an empty frame. Do not retry blind.

---

## 3. Corrections — kill these dead ends

1. **`0x4387C` is NOT an NPI subtype table.** It is a 166-entry init literal pool of Thumb
   pointers that startup code copies into the WLAN **ops struct at `0x123FCC`**. The
   `0x146CAD` entry found during the crash analysis is the callback at ops+`0x69C`
   (`0x146D1D`, `0x146EBD`, `0x146EEB`, `0x147665`, `0x146171` sit around it).
   The 166 entries are valid Thumb code pointers (entry 1 = `0x123FCC`, even/anomalous).
2. **`0x146CAD` is a callback, not a subtype handler.** The subtype `0x75` → handler route is
   still unproven.
3. **`0x143490` loading `0x14387C`** is the ops-struct initializer, not a dispatcher.
4. **`start/end capture config` is a PHY register dump**, not I/Q capture.
5. **`0x14B5C0: cmp r5,#0x75`** is literal-pool garbage; the function ends at `0x14B65E`.
6. **`0x14897A` as "subtype 0x75 MAC property write"** is a *hypothesis* only. No direct xref
   to any `0x1489xx` function exists in the file, live RAM, or MAC ROM — they are likely reached
   through ops tables. Do not treat as confirmed.
7. **`Marlin3Lite` string** has no direct pointer refs; the chip-ID string is built by the driver.
8. **Monitor mode via nl80211 is unavailable**; managed-mode channel set fails `-95`.
9. `0x4387C` entry 40 (`0x16A2F3`) / 117 / 136 correlations from earlier are **withdrawn** —
   they were based on the wrong table model.

---

## 4. Open questions

1. **Where is the real NPI subtype dispatcher?** Not found yet. Candidates: an ops-table call
   in `smi_npi.c` region (`0x148xxx`), or MAC-ROM code. A `tbb [pc, r3]` at `0x148726` exists
   inside a switch, but is not confirmed as the NPI subtype switch.
2. **Which NPI subtypes start RF test / I/Q capture / sniffer?** Unknown. Subtypes `0x76–0xFF`
   are untested (scan died at `0x75`).
3. **How are I/Q samples delivered?** Three candidates: NPI reply payload (unlikely for volume),
   SDIO data frames to the driver (needs a host-side reader), or a raw buffer in modem RAM
   readable via `/dev/wcn_op` (most promising for prototyping).
4. **Is the WiFi 5 GHz front-end actually connected to an antenna** in Goggles 3? Assumed yes
   (WiFi is a product feature) but not physically verified.
5. **What does Visor's data-only SDRH patch change?** Could bypass the whole WiFi path if the
   patch files ever surface. Keep as parallel path, do not spend time blind.
6. **Can the WiFi chip tune 5645–5945 MHz continuously** (analog channels), or only the standard
   5 MHz raster? Table suggests raster channels; need per-channel test.

---

## 5. TODO — priority order

### P0 — Find the capture trigger (critical path)
- [ ] Re-run NPI scan **one subtype at a time**, `0x76–0xFF`, with driver reload between any
      crash, logging full replies. Never scan a range in one process again.
- [ ] First test plausible RF-test/sniffer subtypes with **typed payloads**. Priorities:
      sniffer config (search driver `npi.c` + firmware strings), RSSI monitor (`0x4B`),
      RF test/calibration commands.
- [ ] Correlate `WIFI_CMD_*` IDs (name table at `0x7EF60`) with NPI subtypes. The table gives
      IDs 1..96; determine whether NPI subtype == command ID or a separate namespace.
- [ ] Locate the real dispatcher: find code that reads NPI header `[+1]` and switches. Search
      for `ldrb r?, [r?, #1]` near `smi_npi.c` / `npi_tx_handler` refs, and for `tbb`/`tbh`
      switch tables in `0x148xxx` and MAC ROM.
- [ ] Once a handler is found, dump its string/register refs to identify its function.
- [ ] Try `0x75` again only with a well-formed payload: likely `payload[0]=type/index`,
      `payload[1..4]=value` (hypothesis). Test indices 0..15 one at a time; stop on first fault.

### P1 — Prove raw sample delivery
- [ ] Instrument modem RAM: snapshot `0x100000–0x1E73B0` before/after a capture attempt; diff
      for ring buffers (large monotonic regions, `0xAA/0x55` patterns, I/Q interleave).
- [ ] Watch SDIO: check `dmesg`, driver debugfs/proc entries, `sprdwl_ng` RX counters during
      capture. If samples come as packets, find the driver RX path and tap it.
- [ ] Check for debug char devices / proc nodes created by `sprdwl_ng` or `uwe5622_bsp_sdio`
      (e.g. `/proc/net/sprdwl*`, `/sys/kernel/debug/*`, `/dev/slog_wcn0`).
- [ ] Inspect `bt_calibration_rx_iq.c` functions: find the buffer they fill and who reads it.

### P2 — Channel / RF control
- [ ] Find the NPI command that sets channel + bandwidth (driver `WIFI_CMD_SET_CHANNEL = 7`;
      check whether NPI has a direct equivalent).
- [ ] Test tuning at analog channels (5658, 5732, 5800, 5860, 5917) via the firmware's own
      channel table; note `-95` failure mode on the driver path.
- [ ] Confirm RX gain/AGC control exists (RF test commands) so weak analog video is usable.

### P3 — Demod + display
- [ ] Validate `sdr_analog/` FM demodulator on synthetic I/Q (tone + PAL/NTSC composite).
- [ ] Feed real captured I/Q once P1 succeeds; output YUV/NV12 frames.
- [ ] Inject frames into the goggles display path via tinkerglass (`pcdisplay`) as a proof of
      concept, then find a native surface (VIDEO0) for the final version.
- [ ] Measure end-to-end latency; analog FPV needs < ~40 ms glass-to-glass.

### P4 — Productize / persistence
- [ ] Package the trigger + capture + demod as a single on-device service.
- [ ] Survive cold boot: SELinux poke, driver load, WiFi firmware download, service start.
- [ ] Handle WiFi chip resets/asserts gracefully (auto-reload driver, re-issue capture).
- [ ] Document the exact NPI sequence and memory addresses for reproducibility.

### P5 — Parallel / fallback
- [ ] Keep an eye out for Visor SDRH patch files; if obtained, diff against stock data regions.
- [ ] UVC dongle fallback works today (~$15, external) — only if the no-hardware goal is relaxed.

---

## 6. Experiment runbook (WiFi)

### Restore after a firmware crash
```sh
adb shell 'insmod /system/lib/modules/sprdwl_ng.ko'
adb shell 'ip link show wlan0'          # expect MAC 0c:9a:e6:60:28:86
```
`uwe5622_bsp_sdio` stays loaded; only `sprdwl_ng` unloads. `/dev/wcn_op` survives.

### NPI one-shot
```sh
adb push /tmp/opencode/npitool /data/local/tmp/
adb shell 'chmod 755 /data/local/tmp/npitool'
adb shell '/data/local/tmp/npitool 1 88'          # GET_CHIPID
adb shell '/data/local/tmp/npitool 1 2f'          # MAC
adb shell '/data/local/tmp/npitool 1 4b'          # RSSI monitor probe
adb shell '/data/local/tmp/npitool 1 76 aa bb cc' # typed payload
```
Payload args are raw bytes after the 4-byte NPI header.

### NPI cautious scan (single subtype, reload on crash)
```sh
for st in $(seq 0x76 0xff); do
  adb shell "/data/local/tmp/npitool 1 $(printf %02x $st)" || break
  adb shell 'ip link show wlan0 >/dev/null 2>&1' || adb shell 'insmod /system/lib/modules/sprdwl_ng.ko'
done
```

### Raw modem read / dump
```sh
adb push /tmp/opencode/wcnreg /data/local/tmp/
adb shell '/data/local/tmp/wcnreg read 100000 16'
adb shell '/data/local/tmp/wcnreg dump 100000 64'   # count = words
```

### Full live dump (host side)
Use `wcnreg` in chunks, or the existing `wcndump` helper; pull to
`/tmp/opencode/img100000.bin` (0x100000–0x1E73B0) and `img200000.bin` (0x200000–0x2E0000).
Then diff against `wifi_chip/wcnmodem.bin` to spot runtime buffers.

---

## 7. Tools & files

### Host tools (in `/tmp/opencode/`)
| File | Purpose |
|---|---|
| `npitool.c` / `npitool` | NPI send/receive/scanner over `SPRDWL_NL` |
| `wcnreg.c` / `wcnreg` | `/dev/wcn_op` raw read/write/dump |
| `wcndump.c` / `wcndump` | bulk modem dumper |
| `wcnfind.c` / `wcnfind` | pointer/string search helper |
| `wcnmodem.elf`, `wcnmodem.dis` | disassemblable wrapper (base 0x100000) + full Thumb-2 disasm |
| `img200000.elf`, `img200000.dis` | MAC ROM wrapper (base 0x200000) + disasm |
| `sprdwl.dwarf` | full DWARF dump of `sprdwl_ng.ko` |
| `npi_tbl.py` | table/pointer inspection helper |
| `uwe5622-mainline-main/` | mainline driver source (`npi.c`, `npi.h`, `cmdevt.h`) |

### Repo files
- `wifi_chip/wcnmodem.bin` — plaintext WiFi modem firmware (device copy, 947,120 B).
- `wifi_chip/sprdwl_ng.ko` — vendor driver (DWARF source of truth).
- `wifi_chip/uwe5622_bsp_sdio.ko` — SDIO BSP driver.
- `wifi_chip/gnssmodem.bin`, `dji_engpc`, `libengpc_adapt.so` — related combo-chip artifacts.
- `sdr_analog/` — NEON FM/NTSC demodulator for the E3T A55.
- `KNOWLEDGE_BASE.md` — full project record; §18 covers the WiFi path.
- `firmware_re/` — SDRH tooling, samples, REA evidence, original findings.

### Live dumps
- `/tmp/opencode/img100000.bin` — live `0x100000–0x1E73B0`.
- `/tmp/opencode/img200000.bin` — live MAC ROM `0x200000–0x2E0000`.

---

## 8. Session log

### 2026-12-05 — S2 wall reached
- Completed IM\*H / SDRH / TBIE analysis; code-region writes, mp_state, AMT dispatch, crash dumps
  all closed by experiment. Recovery drill passed.

### 2026-12-06 — WiFi path opened
- Confirmed `wcnmodem.bin` plaintext/unsigned; dumped live modem + MAC ROM.
- Solved `/dev/wcn_op` ioctl ABI; raw read/write proven.
- Built `npitool`; NPI protocol verified end-to-end (chip ID, MAC).
- Scanned NPI subtypes `0x00–0x75`; `0x75` crashed firmware at `0x2189BE` (null property table).
- Recovered driver; `wlan0` restored.
- Debunked `0x4387C` as a subtype table (ops-struct init pool); corrected several handler
  attributions. Real dispatcher still unknown.
- **Paused for documentation** (this file + README + KNOWLEDGE_BASE §18).

### 2026-12-06 — session 2: iwnpi + I/Q capture path (big step)
- Resolved the control plane: **two namespaces** — outer `WIFI_CMD_NPI_MSG=33` wraps an inner
  **WLNPI** subtype (separate space; `GET_CHIPID=136` proves it). `npitool`/`iwnpi` arg = that subtype. [D/O]
- Debunked the `0x148726 tbb` as the dispatcher: it is only a **6-case** switch on struct+4. [D]
- Found the firmware's real cmd dispatcher: name table @ file `0x7EF60` (VA `0x17EF60`), lookup
  `0x1448DA`, dispatch `[0x182BC0 + id*4]` (RE, unverified). [I]
- **`/system/bin/iwnpi` is the live WLNPI driver** — tunes channel/band/bw, `get_reg`/`set_reg`,
  `set_eng_mode`; logs each opcode to dmesg. Harvested subtypes: get_mac=3, get_channel=7,
  get_rssi=8, get_rx_ok=29, get_band=14, get_cbw=16. Front end = **2×2**. [O]
- **I/Q readout PROVEN**: `/dev/wcn_op` reads capture SRAM `0x40300000–0x40343FFF` (empty now). [O]
- Mapped off-chip transport (slog_wcn0 / armlog / AF_PACKET / pkt_log); NPI reply cap ~1 KB. [D]
- Noted `npitool.c` len-field bug (include-vs-exclude header); `iwnpi` is correct. [D]
- Tooling: agy=good for source RE, refuses firmware-binary RE; opencode works with
  `opencode-go/gpt-6-luna` / `opencode/big-pickle` (deepseek region-blocked).
- Full detail: **`wifi_chip/IQ_CAPTURE_PATH.md`**.

### 2026-12-06 session 2 — DONE this session
- WLNPI opcodes pinned (iwnpi + dmesg + opencode RE cross-checked). 5 GHz tune proven.
- **Front end hears 5.8 analog PROVEN** (VTX B6: −84→−30 dBm).
- **Capture engine fully decoded**: `0x1B404E(mode)` = `0x1B3E28` config → `0x1B3EE4` sentinel+GO
  (`0x402408E0|=0x40`) → `0x1B3F0C` poll `0x40088200&1`+stop. Buffer `0x40300000`. See IQ_CAPTURE_PATH §3b.
- Register-replication of `0x1B404E(0xA)` executed correctly but capture did NOT complete → HW needs the
  caller's RF-HAL DFE/ADC/LO setup (freqDetect `0x1C868E` does ~8 RF-HAL writes first). Device restored.

### 2026-12-07 — session 3: Sparrow2 path opened (big step) — this is the live path now
- Read the OpenDJI repo (LAP87/OpenDJI, MIT) and its **open PRs for `01.00.1600`**:
  PR #5 (MacieGx) live 1600 recon, PR #4 host-tool fixes, PR #3 (FelipeCris) 1600
  profile/firmware matrix + preflight. Fetched as local branches `pr3`/`pr4`/`pr5`.
- Built the full OpenDJI `sdr/` stack on this host (`-fuse-ld=lld` needed for the
  aarch64 freestanding tools). `die_probe` pushed to `/data/local/tmp`.
- **LK console works on 1600.** Dumped `lk_bllk`/`lk_blfa` plaintext; `tbb` table at
  `0x6110bcc4`, patch byte `0x6110bcc9`, 12-stage fastboot order unchanged.
- **Dumped 1600 AP + L1C plaintext** by staging the stock images through LK and
  reading RAM over `/dev/ttyS1` (`/tmp/opencode/fw1600/plain/`).
- **Found the profile trap:** stock profile is `wm1695` (root `ap.img`/`l1c.img`
  byte-identical to `wm1695/`), but OpenDJI's G3 hook is built for `za530_pro`.
  `wm1695` AP `omc_init` is at `0x890` / **`0x00027a21`**, not `0x898` / `0x0000a625`
  (corrected from an earlier misread — `0xa38d` is the preceding `bsp_version_init`
  entry). Full AP/L1C symbol + Band-4 port:
  [`firmware_re/OpenDJI/findings/sdr/g3-wm1695-1600-port.md`](firmware_re/OpenDJI/findings/sdr/g3-wm1695-1600-port.md).
- **Working workaround:** added `--stage-dir` / `--cpnvram` to `s2_ap_bringup.py`;
  staged the `za530_pro` image set on the `wm1695` unit. Hook PONG, post-agent PING OK,
  `2ca3:1020 @ 5000M`, `dump_dst=0x731d8000`, `rxdfetop=0xc4680000`.
- **VTX live:** B6 **5828.5 MHz**, **−38 dBm**, **NTSC** (976 samples/line = 15.734 kHz).
  The FM polarity is inverted vs. the stock demod; a fixed 976-sample line grid with
  folded-sync phase produces a clean field with the camera OSD
  (`docs/vtx_b6_5828_ntsc.png`).
- **Transport reality:** USB 3.0 bulk ~16–20 MB/s; 15.36 MSPS 8-byte I/Q is ~123 MB/s,
  so the daemon captures 16 ms and drops gaps. NTSC (16.7 ms) almost fits; PAL (20 ms)
  does not. 7.68 MSPS / int8 streaming is the route to smooth video.
- Added `--std ntsc|pal`, `--grid/--no-grid`, `--invert/--no-invert` to
  `s2_sdr_daemon`. `fm_cvbs_decode_fixed_grid()` in `fm_cvbs_demod.c` folds the
  450 kHz sync LPF at the line period, finds the vertical-sync pulse, and renders
  the field on a fixed grid.
- **Fixed-grid decode is live on-device:** `s2_sdr_daemon --analog 5828 --frames 24
  --std ntsc` reports `hsync=240 vsync=1 cvbs=1`; the canvas shows the scene and
  camera OSD (`docs/odji_ondevice_b6_5828.png`). The 240-line NTSC field is currently
  blitted into the upper part of the 640×360 canvas (full-height scale is a TODO).
- **UI overlay path is live (session 3, later):** built all five mods with the
  Docker NDK r27c image (`opendji-mods-builder`), applied the PR #4
  `field_daemon.py` first-injection fix, and injected `libodji_loader.so` into
  `dji_glasses`. Loader log: 5 mods loaded; `display-hook` pushes frames;
  `sdr-view.log`: `surfaces found: 2`, `blit seq=… surfaces=2` (the two 1920×1080
  UI dmabufs). `analog-menu` themes copied to `/data/local/tmp/odji/themes/`.
  `menu-inject` reports “unsupported build (need 0900/29024)” on G3 `1600`, so the
  analog menu is opened with **BACK >1.2 s** (or by touching `analog-on`); the
  canvas pauses while the menu is open by design.
- **Analog selector mod + host glue (session 3, this turn):**
  - Created `mods/mods/analog-select/analog_select.c` + `mod.json` + `build.sh`
    (builds `mod_analog_select.so` with Docker NDK r27c). The mod injects an
    "Analog" row into the G3 switch-aircraft list (`DuStatusMenuUavSwitch`) using
    three pointer patches (GOT `0x6cc0a40`, vtable `0x6c94ec0 + 0x58/+0x60`).
    Selecting it writes `analog` to `menu.cmd` instead of changing the product
    type. Unverified on device (needs live test).
  - Extended `mods/host/menu_actions.py` with `--g3 --bringup`: when `analog` is
    seen in `menu.cmd`, it runs the volatile G3 bringup (if the hook is down) +
    starts `s2_sdr_daemon` + tunes B6 5828 + arms `analog-on`. `analog-off`
    writes `set-mode digital` + removes `analog-on`. Added `--no-bringup` and
    extended the self-test to cover the G3 path.
  - This closes the loop: selector row → `menu.cmd` "analog" → host watcher →
    hook + daemon + tune + analog menu opens → canvas renders.
- **Idle-search gate STOPPED and on-device verified (session 3, 2026-12-07):** the
  L1C idle-search loop (`l1c_period` → `deferred_300d0` @ `0x710300D0`) was the
  periodic RX gate. `s2_ap_bringup.py` now applies the **state-6-only** gate at
  `0x71030124`/`0x71030128` (gates the `call_4dfe` remote retune on `ctx+5`
  `0x71251165`/`0x71251185`, default 0 ⇒ inert). The daemon toggles it via
  `hold 1`/`hold 0` (u32 RMW at `0x71251164`/`0x71251184`). **Verified with VTX on
  B6 5828 NTSC:** both armed and released run 10–12 s with `hsync=100`, continuous
  frame advance, signal −29…−65 dBm, **no −110/no-sync off-window, 0 stalls**. The
  old ~525 ms gate is not reproducible on the Band-4-expanded build; the residual
  −38⇄−65 oscillation is unchanged by the hold (state-5 `FUN_71036fd8` reprogram /
  AGC noise, not a retune away). See `l1c-idle-search.md` §9. The stronger
  before-state-5 patch (`0x710300E8`) is deliberately **not** default (it skips the
  RXDFE descriptor rebuild and can stop DMA).
- Current UI frame is washed out at −55…−65 dBm (weak VTX orientation); at −38 dBm
  the scene/OSD are clear. The lower third of the canvas is the known 240-line
  field / full-height TODO.
- **Real on-screen proof captured:** a 1920×1080 surface dump from `dji_glasses`
  (`docs/odji_ui_b6_5828.png`) shows the stock teal UI underneath and the ODJI
  canvas overlay on top (`ODJI SDR B6 5828M | -62dBm | NTSC BW | H240 V1`). This
  closes the previously unproven “canvas visible on the goggles” step. The overlay
  is written into the two UI dmabufs by `sdr-view`; a dedicated display plane
  (tinkerglass-style `duss_hal_display_*`) is the cleaner long-term fix.

### Next session — start here (Sparrow2 path)
1. **L1C idle search — DONE/verified (was critical path):** state-6 gate shipped in
   `s2_ap_bringup.py` (`0x71030124`), runtime `hold 1/0` in the daemon. On-device
   test: armed and released both stable (no off-window). No further action needed
   for smooth video; keep `hold 1` armed. The stronger before-state-5 variant
   (`0x710300E8`) remains an optional experiment (risk: stops RXDFE DMA).
2. **Live-test the analog selector mod:** deploy `mod_analog_select.so` + enable
   flag, restart UI, verify the "Analog" row appears in the switch-aircraft popup,
   select it, confirm `menu.cmd` gets "analog" and the host watcher runs the
   bringup + daemon + tune. Watch for GC/crash issues with the locked row.
3. **Full-height canvas + contrast:** scale the 240-line NTSC field to 640×360
   (or draw the HUD in the free area) and add a contrast/AGC clamp for marginal
   signals. This is the main visual-quality task.
4. **G3 `1600` menu-inject (optional):** the BACK long-press works; a native ODJI
   sidebar row on G3 needs the 1600 UI offsets.
5. **Native `wm1695` port:** derive the AP symbols (from the plaintext dump) and the
   L1C Band-4/dump/RF addresses for `wm1695`; stop staging `za530_pro` on this unit.
6. **Transport / frame rate:** evaluate 7.68 MSPS int8 streaming / `CMD_IQ_STREAM_I8`
   and `CMD_STREAM_RAW` pacing for a smoother picture.
7. **Cold-boot packaging:** keep the volatile proof repeatable; do not write flash.

### 2026-12-07 — session 3.1: gate-B on-device verification + live display
- Re-ran bringup (za530_pro staging) to restore a clean volatile hook after USB
  teardown; confirmed state-6 gate patch at `0x71030124` applies and hook pings.
- Added a `hold 1`/`hold 0` runtime toggle to `s2_sdr_daemon` (u32 RMW at
  `0x71251164`/`0x71251184`) for A/B testing without changing mode.
- Added USB `CLEAR_HALT` (and `s2_usb3_ctl reset`) recovery for a bulk endpoint left
  stalled by a killed client; re-running bringup remains the hard recovery.
- **Result:** with VTX on B6 5828 NTSC, `hold 1` and `hold 0` both run with
  `hsync=100`, continuous frames, signal −29…−65 dBm, no −110/no-sync off-window,
  0 stalls over 10–12 s. The ~525 ms gate is not reproducible on the Band-4 build;
  state-6 gate is default-inert safety, not the active discriminator. Stronger
  before-state-5 patch (`0x710300E8`) intentionally left off (stops RXDFE DMA).
- **Display confirmed live:** daemon decoding 5828 NTSC, `sdr-view` blitting the
  640×360 canvas into both 1920×1080 UI dmabufs (`blit … surfaces=2`, log advancing),
  canvas header `mode=1 freq=5828 hsync=100`. Camera OSD/scene readable.

### Older next session (WiFi fallback, kept for history)
1. **Capture trigger via firmware command (preferred):** trace `freqDetect 0x1C868E` callers
   (0x1BA878/0x1C8776/0x1C8838) + bt-cal capture callers up to an NPI/WIFI_CMD/iwnpi-reachable handler.
   Send it → firmware sets up + captures → read `0x40300000` (noise first; VTX not needed to prove it).
2. Fallback: resolve RF-HAL fnptr `[r4+0x44c]`→physical regs, replay `0x1C85CC`+`0x1C868E` setup before
   the `0x1B404E` sequence.
3. Once `0x40300000` fills: **power VTX on ~5825 (B6)**, capture real I/Q, feed `sdr_analog/` demod.
