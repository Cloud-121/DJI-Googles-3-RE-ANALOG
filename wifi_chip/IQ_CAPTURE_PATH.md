# WiFi-chip raw I/Q capture path — findings (2026-12-06, session 2)

Confidence: **[O]** observed live on device · **[D]** derived from plaintext driver source/DWARF (high) ·
**[I]** inferred from firmware-binary RE by LLM agents (unverified — must be proven on device).

This session located **both halves** of the raw-I/Q path the main TODO calls
"the one live door located but not opened": a hardware capture SRAM and a working readout.
The **readout half is now proven**; the **trigger half is still [I]** and partly contradicts
an earlier TODO correction — do not treat it as fact yet.

---

## 1. Control-plane architecture — TWO namespaces [D, cross-checked [O]]

`npitool`/`iwnpi` send over generic-netlink family `SPRDWL_NL` (id 1022), attr `AP2CP`.
There are two independent command numberings:

- **Outer** (`struct sprdwl_cmd_hdr`, 12 bytes, byte +1 = `cmd_id`): every NPI message ships as
  `WIFI_CMD_NPI_MSG = 33 (0x21)`. This is the host driver's `SPRDWL_CMD_LIST`.
- **Inner NPI / "WLNPI"** (`struct sprdwl_npi_cmd_hdr`, 4 bytes: `u8 type`, `u8 subtype`, `u16 len`):
  the `subtype` byte is a **separate** namespace indexed by the CP2 firmware's own NPI table.
  Proof: `GET_CHIPID = 136 (0x88) > WIFI_CMD_MAX(96)`, and it matches our `npitool 1 88` test. [D]

`npitool`/`iwnpi` arg = `type=1 (SPRDWL_HT2CP_CMD)`, `subtype=<WLNPI opcode>`, `len=LE16 payload bytes`.
- **Driver intercepts (never reach CP2):** subtype 0 (START, then auto-sends SET_WLAN_CAP after 100 ms),
  40 (SET_WLAN_CAP), 136 (GET_CHIPID → answered locally), and a country-code branch. All other
  subtypes are forwarded verbatim to CP2. [D]
- **End-to-end to CP2 proven** [O]: `npitool 1 2f` (not intercepted) → CP2 reply `02 2f 08 00 … status=0`.
- **RF-test entry handshake** [D]: NPI `START(0)` → wait 100 ms → `SET_WLAN_CAP(40)` with LE32 flag
  `0x0` = "rf mode" (`0x3` = normal). Raw frames: `01 00 00 00`, then `01 28 04 00 00 00 00 00`.

### npitool.c bug [D]
`npitool.c` writes `len = 4 + payload_len` (includes the header); the driver spec is
`len = payload_len` (header excluded). Harmless for our zero-payload probes, but it will corrupt
any command that carries arguments. **Fix before sending payload commands.** `iwnpi` does it right.

---

## 2. `iwnpi` — the live WLNPI driver already on the device [O]

`/system/bin/iwnpi` (aarch64, 208 KB, stripped) drives the exact `SPRDWL_NL` channel we use, and
the driver logs the opcode of every call: `dmesg | grep '\[iwnpi\]\[SEND\]'` →
`type is 1, subtype N`. So the whole WLNPI opcode map can be harvested empirically, no RE needed.

Syntax: `iwnpi wlan0 <cmd> [args]`. Read-only probes used this session (all `status 0`):

| iwnpi cmd | result | WLNPI subtype [O] |
|---|---|---|
| `get_mac` | `0c:9a:e6:60:28:86` | 3 |
| `get_channel` | primary 1 / center 1 | 7 |
| `get_rssi` | 0 (nothing on ch1) | 8 |
| `get_rx_ok` | rx_end=0 rx_err=0 fcs_fail=0 | 29 |
| `get_band` | err | 14 |
| `get_cbw` | 0 | 16 |
| `get_chain` | **2** | (79/123/147/41/10/12 batch — not individually pinned) |
| `get_rf_config` | **ANTINFO=2,2** | ” |
| `get_wlan_cap` | 7 | ” |

Front end is **2×2 (2 RX chains, 2 antennas)** [O].

### Confirmed WLNPI opcodes + 5 GHz tune [O] (session 2, live + cross-checked vs opencode RE)
`start=0` (payload 6B MAC), `set_tx_mode=9`, `set_rate=11`, `set_band=13`, `get_band=14`,
`set_cbw=15`, `get_cbw=16`, `set_channel=6` (payload `[primary:u8, center:u8]`), `get_channel=7`,
`get_rssi=8`, `get_rx_ok=29`, `get_reg=34`/`set_reg=35` (`[region:u8, addr:u32le, val/cnt:u32le]`,
region mac=0/phy0=1/phy1=2/rf=3), `set_wlan_cap=40`, `set_eng_mode=52` (`3 1`→`03 01 01` scan-on,
`1 1`→cca-on), `set_chain=78`, `start_pkt_log=70`, `set_sbw=80`, `rx_start=32`, `rx_stop=33`.
Full map w/ payloads + evidence: `/tmp/opencode/iwnpi_cmdmap.md` (opencode gpt-6-luna RE, reviewed).

**Tuning PROVEN [O]:** `iwnpi wlan0 start` → `set_band 1` → `set_cbw 0` → `set_channel 149 149`
all `status 0`; `get_channel` → `149/149` (**5745 MHz**, WiFi ch149 / FPV Band-A ≈ "A7").
Chip holds a 5 GHz channel in RF mode; driver/modem stayed healthy. So the WiFi front end tunes the
5 GHz band that overlaps the low end of 5.8 GHz analog FPV. (Arbitrary non-raster FPV freqs, e.g.
5733/5917, would need direct synth programming via `set_reg rf …` — not yet tried.)
WiFi-channel-aligned analog freqs available to tune now: 5745(149) 5765(153) 5785(157) 5805(161) 5825(165).

Full command set present in the binary (from `strings`): `set_channel get_channel set_band set_cbw
set_sbw set_chain set_eng_mode set_tx_mode set_rate set_preamble set_guard_interval set_payload
set_pkt_length get_rx_ok get_rx_status get_reg set_reg get_rf_config get_lna_status get_wlan_cap
get_per_chain_rssi set_cal_txpower set_tssi set_tpc_mode set_dpd_enable get_dpd_coeffi
set_cca_th set_threshold start_pkt_log set_eng_mode …`
Direct register access: `get_reg <mac|phy0|phy1|rf> <offset> [count]`, `set_reg <space> <offset> <value>`.
→ authoritative subtype+payload map + the eng-mode/rx sequence is being produced by an opencode
(gpt-6-luna) RE job into `/tmp/opencode/iwnpi_cmdmap.md`.

---

## 3. Raw-I/Q capture SRAM — readout PROVEN, trigger UNVERIFIED

### Readout [O]
`/dev/wcn_op` (ioctl `0xFF01` read, `0xFF02` write; tool `wcnreg`) reads the WiFi PHY SRAM aperture
`0x40300000–0x40343FFF` live. Verified: `wcnreg read 40300000 16` → all-zero (empty, no capture
running); `0x40340000` → `ff ff ff ff`; modem RAM `0x100000` still reads; driver stayed up.
**So once a capture fills that SRAM, we can read the samples straight out via `/dev/wcn_op`.**
(Caveat from transport RE: pass `length = 4` per ioctl — a claimed stack overflow for `length > 4`
is **[I]**, not yet verified.)

### Trigger [I] — from firmware RE, NOT yet proven, and contradicts TODO §3.4
Firmware RE (agy, unverified) reports a HW capture engine that fills `0x40300000`:
- `[0x402408E0] |= 0x40` (HW IQ start), `[0x400880DC] |= 0x10000000` (route to SRAM `0x40300000`).
- A WLAN-PHY data-capture engine ("start/end capture config", `wlan_debug.c` ~0x15DBAC):
  `[0x400FE060]=0x30000`, `[0x400FE064]=0x38000`, `[0x400A000C]=0x11000000`, `[0x400FE000]=3` (start),
  reportedly enabled from the host via a **TLV type=2** command path.
- Known consumers read 16-bit I/Q from `0x40300000` (BT/FM/cal/freqDetect paths).

⚠️ TODO §3.4 earlier concluded "start/end capture config is a PHY register dump, **not** I/Q capture."
This RE claim is the opposite. **Resolve by experiment** (trigger, then diff `0x40300000`), not by trust.

---

## 3a. Live VTX test + capture-trigger attempt (session 2) [O]

- **Front end HEARS 5.8 GHz analog — PROVEN.** With an analog VTX (user's, ~Band-B6 ≈ 5828 MHz)
  powered nearby: RSSI across ch132–165 rose from the **−84 dBm noise floor (VTX off)** to
  **−24…−31 dBm (VTX on)** — a ~55 dB jump. Answers open Q#4/#6: the WiFi 5 GHz RX physically
  receives the analog carrier. Caveat: `get_rssi` here is **broadband/AGC, not frequency-selective**
  (a far control channel ch36/5180 also read −25 with the VTX on), so it proves reception but is not
  a usable per-channel spectrum meter. Tuning caps at ch165 (5825) via `set_channel`; higher/ non-raster
  freqs need direct synth programming (`set_reg rf …`).
- **Naive register-poke capture trigger — FAILED (negative result).** Wrote the RE-claimed capture
  config via `wcn_op`: `[0x400FE060]=0x30000 [0x400FE064]=0x38000 [0x400A000C]=0x11000000
  [0x402408E0]=0x40 [0x400FE000]=3`. Writes stuck, chip stayed healthy, **but `0x40300000` and every
  other bank stayed zero** — no I/Q captured. `0x400FE000` read back still `3` (no self-clear/cycle).
  → The simple register set is **not** the trigger (consistent with TODO §3.4). The firmware's real
  capture routine (`hw_radio.c 0x1B404E(mode)`, `freqDetect 0x1C868E→0x1C8B7C`, or the host
  **TLV type=2** path at `0x15D276`/`0x145E46`) does LO-tune + cal-path + mode setup first; that full
  sequence, or the command that invokes it, is the real trigger. All test registers were restored.

## 3b. Capture engine DECODED from firmware disassembly [D] (session 2 — read directly, high confidence)

`0x1B404E(mode)` performs one complete synchronous capture and returns:
`0x1B3E28(mode)` (config) → `0x1B3EE4(mode)` (sentinel + GO) → `0x1B3F0C(mode)` (poll done + stop).

Real registers (from the literal pool at `0x1B3FC0–0x1B4034`):
- **Control reg `0x402408E0`**: GO = `|= 0x40` (set in `0x1B3EE4`); mode bits OR'd in (`0x00030200`/`0x00080200`);
  cleared `&= ~0xff00`, `&= ~0xf0000`, `&= ~0x40` during setup/teardown.
- **`0x40088000` base**: `+0xDC` = `0x400880DC |= 0x10000000` (route to SRAM); `+0x200` = `0x40088200`,
  **completion = poll `& 1`** (`0x1B3F0C` spins on bit0).
- **`0x40248000` base**: `[0x40248038] |= 0x8000`; per-mode capture **start** → `[0x40248030]/[0x40248034]`,
  **end** → `[0x40248048]/[0x4024804C]`.
- **`0x40240000` base**: `[0x40240040] |= 0xF` (and per-mode `&= ~0xF`).
- **`0x4083C000` base**: `[0x4083C150] |= 0x300`.
- **Sentinel `0xABCD0123`** → `0x40302000` (most modes) or `0x40300320` (modes 0, 11); `0x1B3F0C` checks it
  to confirm HW wrote samples. Sample buffer base **`0x40300000`**.

**`0x1B404E` callers**: `freqDetect 0x1C868E` → `0x1B404E(0xA)` then reads **16-bit I/Q from `0x40300000`**
(this is the WiFi-band path we want); plus `bt_calibration_rx_iq` (0x1DC5B8/0x1DCAFA/0x1DCB4E/0x1DCE98/…).

**Why the naive poke failed**: it set GO on `0x402408E0` (right reg, luck) but skipped the ENTIRE config
phase (the `0x40248038`/`0x40240040`/`0x4083C150`/start-end-addr writes + mode bits) and also wrote a
*different, unrelated* engine (`0x400FE000`, `0x400A000C`). Corrected path: either replicate
`0x1B404E(mode)`'s exact writes via `wcn_op`, or find a host command that calls `0x1B404E`.

### Replication attempt result [O] (session 2) — mechanically correct but INSUFFICIENT
Decoded mode `0xA` fully (tbb table @0x1B3E80: mode 0xA→0x1B3E9C) and replicated the exact
`0x1B404E(0xA)` writes via `wcn_op`: common prologue (`[0x40248038]|=0x8000`, `[0x402408E0]&=~0x40`,
`[0x4083C150]|=0x300`, `[0x40240040]|=0xF`, `[0x402408E0]&=~0xFF00/~0xF0000`, `[0x400880DC]|=0x10000000`),
mode-0xA addrs (`[0x40248030]=[0x40248034]=0x80000000`, `[0x40248048]=[0x4024804C]=0x8000`),
`[0x402408E0]|=0x80200`, sentinel `0x40302000=0xABCD0123`, GO `[0x402408E0]|=0x40`.
Config landed correctly (`0x402408E0=0x80200`), **but capture never completed**: `0x40088200&1`
stayed 0 (300 polls), sentinel NOT overwritten, buffer stayed zero. Device restored, healthy.
→ The capture HW needs its **DFE/ADC/LO path enabled by the caller first**. `freqDetect 0x1C868E` runs
~8 RF-HAL register writes (via fnptr `[r4+0x44c]`, logical idx 0xB8/0x1B0/0x1B4/0xBC/0x04…) + a 0x1C85CC
setup helper BEFORE calling `0x1B404E(0xA)`. Bare register replication skips all that.

**Next (two options):**
- **(B, preferred) Invoke via firmware command**: trace `freqDetect 0x1C868E` callers (xrefs
  0x1BA878 / 0x1C8776 / 0x1C8838) and the bt-cal capture callers up to any NPI/WIFI_CMD/iwnpi-reachable
  handler. If one exists, send it → firmware does full setup → read `0x40300000`. No VTX needed to prove
  the mechanism (noise fills buffer); then repeat with VTX on for real I/Q.
- **(A, fallback) Replicate full setup**: resolve the RF-HAL fnptr `[r4+0x44c]` → physical register map,
  then replay `0x1C85CC`+`0x1C868E`'s setup writes before the `0x1B404E` sequence. More work, error-prone.

## 3c. Capture trigger — WORKING TO ONE-SHOT FILL, not yet confirmed-live [O] (session 2)

Full enable chain decoded & verified from firmware, and it DOES make the HW write the buffer:
1. iwnpi `start`/`set_band 1`/`set_cbw 0`/`set_channel 165 165`/`rx_start`.
2. **Clock/power init (`0x1B3DE4`)**: `[0x40130004]|=0x220`, `[0x4083C088]&=~2`, `[0x4083C0A8]&=~4`,
   `[0x4083C0B8]&=~4`, `[0x4083C04C]|=0x10`, then wait `([0x4083C00C]>>14)&3==3` (clock lock; locks instantly).
3. **DFE enable (`0x1BA6EE`)**: `[0x4083C360]|=0x1c000000`, `[0x4083C35C]&=~0x1c000000`,
   `[0x4083C150]|=0x300`, `[0x4083C040]|=0x3fff`.
4. **RF-HAL (writes `(idx<<16)|val` to `0x40150000`; verified fn `0x1B17A4`, MMIO `*(0x1b1ba4)=0x40150000`)**:
   `[0x4024F030]|=1`, then idx `0xB8=0x8000`, `0x1B0=0x7D1A`, `0x1B4=0x1A9C`, `0xBC=0xC200`, `0x04=0`, `0x04=0x4000`.
   Also `[0x40240040]=0xF0F`.
5. **`0x1B404E(0xA)`**: config (`0x40248038|=0x8000`, addr regs `0x40248030/34=0x80000000`,`48/4c=0x8000`,
   `0x400880DC|=0x10000000`, `0x402408E0|=0x80200`) + arm (sentinel `0x40302000=0xABCD0123`, `0x402408E0|=0x40`).

**Result (honest):** the FIRST run of this sequence fills `0x40300000` (64 KB) with high-entropy data
(was zeros before clock-init step 2 → the clock init was the key that made the engine write at all).
**BUT:**
- Re-runs do **not** re-write the buffer: writing `0xDEADBEEF` into it then re-running leaves `0xDEADBEEF`
  intact → the capture is **not re-triggering**; every later read is **stale** first-fill data.
- The fill is **RF-independent across re-reads** (ch165==ch36==repeat) — because re-reads are stale, this does
  NOT prove it's a fixed pattern, but it also does NOT prove it's live antenna data.
- Completion bit `0x40088200 bit0` never sets (times out).
→ **NOT yet confirmed live I/Q.** Open: (a) proper re-arm/one-shot reset semantics so each run captures fresh;
(b) confirm the source is the live RX ADC, not a BIST/test pattern (`0xB8=0x8000` may be a test-source enable —
needs checking: `0xB8=0` vs `0x8000` both read stale, inconclusive).

**Cleanest confirmation test:** from a freshly-reset chip (driver reload), run the sequence ONCE with the VTX
ON (tuned near ch165/5825≈B6), read `0x40300000`; reset; run ONCE with VTX OFF; compare. If the single-shot
fills differ with/without signal, it's live. Needs the VTX + a clean reset between shots.

## 3d. WCN chip wedge + recovery [O] (session 2 — important runbook note)

Clearing capture-path clock/enable bits in the wrong order (a "teardown" that cleared a clock the
SDIO/`wcn_op` path depends on) **hard-wedged the WCN SDIO link**: `wcn_op` → "Device or resource busy",
then `-110` timeouts (`dt write fail`, `sdio dump_aon_reg`). `rmmod sprdwl_ng` alone did NOT fix it.

**Recovery that worked (no reboot needed; SELinux stays permissive):**
```sh
adb shell 'rmmod uwe5622_bsp_sdio; sleep 2; insmod /system/lib/modules/uwe5622_bsp_sdio.ko; sleep 3'  # resets chip
adb shell 'insmod /system/lib/modules/sprdwl_ng.ko; ip link set wlan0 up'                              # re-download fw + boot CP2
# verify: dmesg shows cp2_bootup + loopcheck_ack; wcnreg read 100000 returns real data; iwnpi get_mac works
```
This full reset also gives a **clean CP2 each time** — use it between capture A/B shots.
⚠️ Do not clear `0x4083C*`/`0x402408E0` clock/enable bits while `wcn_op` is still needed, and avoid partial
teardowns. If `wcn_op` starts returning busy/timeout, run the recovery above.

## 3e. VERDICT — register-replication CANNOT work; must invoke firmware capture [O] (session 2)

A/B test (clean chip reset each time, VTX ON at B6≈5828): ch165 ×2 and ch36 all produced an
**empty buffer** (`nz4k=5` boot artifacts; `0x40300004=0x5502` untouched). The earlier `0xa8b0e673`
"fill" was a **non-reproducible artifact of accumulated state, NOT a capture.** VTX/channel irrelevant
because no acquisition happens.

Instrumented clean run (ch165, VTX on): clock LOCKED (`0x4083C00C`[15:14]=3), but completion
`0x40088200`.bit0=0, sentinel intact, and crucially **`0x402408E0` read back `0x1900` after I wrote
`0x80240`** → **my register writes are clobbered.** `0x402408E0` (and the other capture-control MMIO)
are **actively driven in real time by the running firmware RX thread**, so host `wcn_op` pokes race the
firmware and lose. This is why nothing captures reproducibly.

**Conclusion:** host-side raw-register capture is a dead end. The I/Q capture MUST be triggered by making
the **firmware execute its own `freqDetect`/capture routine** (it sets the registers atomically in-context,
pauses RX, times it right). Route = the `0xFD06` / ADL special-command path:
`0xFD06 → 0x1BA9F8 → 0x1BA6EE → freqDetect 0x1C868E → 0x1B404E(0xA)` then read `0x40300000` via `wcn_op`.
Remaining work = finish the host-command RE (how a host message delivers sub-ID `0xFD06`; NPI/WIFI_CMD/ADL
framing) — qwen4-max had started this before the OpenCode Go 5h limit; resume on Go reset, a free model,
or by hand. The readout half (`wcn_op` reads `0x40300000`) is still proven and ready.

### Command-dispatch chain located (session 2b) [D]
The host command dispatch is multi-layer and runs partly in the **MAC ROM** (why it resisted tracing):
- **`0x1448FE`** (image) = real WIFI_CMD dispatcher: reads `cmd_id = msg[+1]`, bounds-checks `< 0x5C`,
  logs via name lookup `0x1448DA` over the `{id,name}` table at `0x17EF60` (VA, confirmed `*(0x144bf0)`).
  Then **tail-calls `b.w 0x2073A4` (MAC ROM)** with r0=ctx, r1=cmd_id, r3=msg.
- **`0x2073A4`** (MAC ROM / img200000): loads `r0=*(0x2077ac)`, `r4=[r0+0x610]` — an **override handler
  pointer**; if set, `bx r4` (handles the command). Else inline paths (special-cases `cmd_id==0xd`, a
  `tst r0,#0xfd` test, builds a msg struct, calls `[r8+0x5ac]`/`[r8+0x7c4]`). The per-command handler
  table indexing (and the link to the `0x1A9000` table / `0x1BA9F8` / `0xFD06`) is in this MAC-ROM region.
- CORRECTIONS: agy's earlier `[0x182BC0 + cmd_id*4]` dispatch table is WRONG (those dwords are data, not
  pointers). nemotron's `npitool 1 6c 06 fd` guess tested FALSE on device (0x6c is a valid but unrelated
  NPI cmd; no capture, no crash). iwnpi does NOT expose the capture (its only special cmds are
  `get_drv_info`, `conn_status`). So `0xFD06` is an internal firmware command, not an iwnpi verb.
- The MAC-ROM dispatcher's override handler = ops-struct field `[0x123FCC+0x610]`; read LIVE from the
  device = `0x00147CA1` → **real dispatcher `0x147CA0`** (`*(0x2077ac)=0x123FCC` is the WLAN ops struct).
- **KEY ARCHITECTURAL FINDING:** `0x147CA0` does NOT dispatch directly — it builds a message
  (`[r4+0]=type 2, [r4+4]=cmd_id, [r4+8]=r6, [r4+12]=msg, [r4+16]=ctx`) and **enqueues it via
  `bl 0x232760`** to a worker task. The firmware is **async message-passing**: host cmd → posted to a
  queue → a WORKER TASK dequeues and dispatches via the `0x1A9000` handler table → `0x1BA9F8(id)` →
  (id==0xFD06) → `freqDetect`. This indirection is why the "dispatcher" was never found by direct tracing.
- **Resume here:** trace the worker/event task that consumes messages posted by `0x232760` (find its
  dequeue + the `0x1A9000`-table dispatch, and how the queued `cmd_id` becomes the 16-bit id `0xFD06`).
  That reveals the exact host `cmd_id`+payload. Tools: strong Go models (qwen/glm) when un-rate-limited,
  pointed at `0x232760` (enqueue) and the `0x1A9000` table consumer. The whole rest of the path (readout,
  tuning, analog-reception, capture engine) is proven — only this host→0xFD06 mapping remains.

### 0xFD06 host-command trace — state for resumption [D/I]
- Capture call chain (confirmed): `0xFD06 → dispatcher 0x1BA9F8 → 0x1BAA2E → 0x1BA6EE` (DFE enable +
  reads sub-op at msg+2) `→ freqDetect 0x1C868E → 0x1B404E(0xA)` fills `0x40300000`.
- `0x1BA9F8` is entry in a **~114-entry function-pointer array at `0x1A9380–0x1A9544`** (mix of image
  `0x1Bxxxx` and MAC-ROM `0x26xxxx` thumb ptrs). `0x1BA9F8` ptr sits at `0x1A94F0`.
- The array base is **not loaded as a literal** anywhere → the dispatcher computes it (struct base + fixed
  offset) and indexes `handler = tbl[idx]; blx`. **Not yet found:** the code that indexes this array, what
  selects `idx`, and where the 16-bit sub-ID (0xFCxx/0xFDxx) is read from the incoming host message —
  i.e. whether this is reached from the WLNPI/NPI subtype dispatcher, a WIFI_CMD handler, or the ADL
  special-command path (`wlnpi_handle_special_cmd`). This is the one remaining unknown to send the trigger.
- Best tool: resume qwen4-max/glm (OpenCode-Go, rate-limited, resets ~2h) on this exact question, or trace
  by hand from the array / from `wlnpi_handle_special_cmd` + the NPI subtype handler.

## 4. Off-chip bulk transport [D] (if samples stream rather than sit in SRAM)
NPI replies are capped **~1016 B** → cannot carry bulk I/Q. Bulk surfaces, ranked:
1. `/dev/slog_wcn0` (SDIO RX ch15 `WCN_RING_RX`, 64 KB ring) — if BSP built with `CONFIG_WCND`.
2. Disk logs via `echo logpath=/tmp; echo at+armlog=1 > /proc/mdbg/at_cmd` (if `!CONFIG_WCND`).
3. `AF_PACKET`/`SOCK_RAW` on `wlan0` (frames CP2 emits as `SPRDWL_TYPE_DATA_SPECIAL`, type=3).
4. `/storage/sdcard0/Download/sprdwl_pkt_log.txt` (`SPRDWL_TYPE_PKT_LOG`, type=5).
5. `/dev/wcn_op` random-access RAM read (the proven path above) — best for SRAM-resident samples.
Shell trigger for a quick RAM dump to dmesg: `echo "readregblock 0x40300000 0x1000" > /sys/kernel/debug/sdiohal_debug/at_cmd`.

---

## 5. Next experiment (the make-or-break test)
1. Harvest exact WLNPI subtypes+payloads for `set_eng_mode`/`set_channel`/`set_band`/`set_cbw`/`set_reg`
   (opencode RE + live dmesg).
2. Enter RF/eng mode; tune a 5 GHz channel that overlaps analog FPV (e.g. ch165 = 5825 MHz).
3. **Needs a 5.8 GHz analog VTX powered on that channel nearby.** Then `get_rssi` / `get_per_chain_rssi`
   must rise — this proves the WiFi front end can hear 5.8 GHz analog (open questions #4/#6).
4. Trigger a PHY capture (register poke via `iwnpi set_reg` or `wcn_op` write, or the TLV path),
   snapshot `0x40300000` before/after via `wcnreg`, diff for I/Q fill.
5. If filled: feed to `sdr_analog/` FM demod. If not: fall back to the §4 streaming surfaces.

## Tooling notes
- agy (Gemini): great at reading plaintext driver source/DWARF; **refuses or content-filters
  firmware-binary RE** regardless of framing. Use it for source, not binaries.
- opencode: `opencode run "<msg>" --model <provider/model> --auto --format json`. Working models here:
  `opencode-go/gpt-6-luna` (sub), `opencode/big-pickle` (free). `deepseek-v4-pro` is region-blocked
  (needs "Global" region enabled in the opencode web console privacy settings).
