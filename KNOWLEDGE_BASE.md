# DJI Goggles 3 (e3t_zv902) — Standalone Analog FPV: Complete Research Record

Date: 2026-12-05 (end of day) · updated 2026-12-06 (external cross-validation merged — §17)
Device: DJI Goggles 3 (`e3t_zv902`), firmware `01.00.1600` (build 38460), kernel 5.4.123-rt59,
Sparrow2/O4 radio (S2), `mp_state=product`.
Goal: fully standalone analog FPV — the goggles receive and display analog FPV video themselves,
with NO external hardware/module.
Access: root ADB (`uid=0`, `u:r:su:s0`), tinkerglass v0.1.1 installed.

Confidence key: **[O]** observed on-device, **[D]** derived/verified computationally, **[I]** inferred.

---

## 0. Executive summary

Every software-reachable surface of the S2 radio on a production unit has been enumerated,
reverse-engineered where possible, and empirically tested. The complete result:

- **Solved & proven:** SDRH unsigned RAM-write primitive (data regions), IM*H image format,
  S2 memory map, E3T AMT task dispatch (wire format + tables + gate), DUML command maps,
  recovery procedure, SELinux permissive procedure.
- **Closed by experiment:** code-region SDRH writes (bootloader blocks), mp_state flip
  (OTP-fused), E3T AMT task dispatch on production units (crypto-gated), crash-dump triggering
  via any software fault (32 attempts across 4 classes — all defensively handled).
- **Hard wall:** S2 code is RSA-3072 signed + TBIE-AES-CTR encrypted with an unpublished,
  hardware-fused key. No published key decrypts it; it is not software-recoverable.
- **Visor proves the goal is reachable without TBIE** — it ships unsigned SDRH data patches
  (a data-only config lever), not re-signed firmware. That lever is the one remaining
  software path and cannot be found blind; it requires Visor's actual patch files.

**Bottom line:** a production Goggles 3's S2 is defensible against every software attack we
could mount from the E3T side. The realistic paths to standalone analog are:
(1) buy Visor, extract its SDRH patches, and re-derive the lever — all tooling is ready;
(2) extract TBIE from a cheap O4 sibling device via hardware, then decrypt offline;
(3) UVC dongle fallback (works today, ~$15, external hardware);
(4) **internal WiFi combo chip** (§18) — plaintext unsigned firmware, NPI control channel and
raw modem memory access already in hand; missing only a capture trigger and sample transport.
This is the active path.

---

## 1. Hardware platform

### E3T main SoC [O]
- Board `DJI E3T ZV902 V5 platform`; 4× ARM Cortex-A55; ~449 MB RAM + 149 MB swap.
- Kernel 5.4.123-rt59 SMP PREEMPT_RT, Android (userdebug, test-keys).
- Display planes (VOP0, 1920×1080): Plane4 `VIDEO0` (NV12 live video), Plane6 `GFX1` (ARGB),
  Plane5 `GFX0` (UI), Plane7 writeback.
- Video decode: Verisilicon VC8000D (`/dev/vdec0`, `/dev/ion0`).
- Local DSPs: `/dev/dsp_core0/1` with IM*H-format firmware `ss_dsp{0,1}.fw`.
- USB: `dwc3 f9100000.usb` external USB-C (DRD/OTG, has `uvcvideo` 1.1.1 built in);
  `dwc3 f9000000.usb` internal USB 3.0 host → Sparrow2.
- Wi-Fi/BT/GNSS: Unisoc combo (`/dev/wcn`); GFSK RC link via nRF52810 + `dji_gfsk_agent`.
- Key daemons: `dji_sdrs_agent`, `dji_amt`, `dji_sys`, `dji_wlm`, `dji_media_server`,
  `dji_glasses`, tinkerglass daemons (`tgd`, `tg-usbd`, hubs).

### Sparrow2 (S2) radio module [O]
- USB 3.0 SuperSpeed internal: `VID=2ca3 PID=1020`, 11 vendor-specific bulk interfaces
  (ff/43/01), 2 endpoints each (1024-byte packets).
- UART `/dev/ttyS1` @921600 → `dji_sdrs_agent` → `/blackbox/flightXXXX/sdrs/SDRUART-*.log`.
- GPIOs: reset (gpio0), sys_power (g3p0i0), fem_power (g3p0i3), driven by dji_sdrs_agent.
- Boot: S2 enumerates as bootrom (`btrom_pid 0040`) → `brload` loads `bootarea.img` →
  LittleKernel fastboot (`btloader_pid d00d`, `arch ARM`, `platform SPARROW2`,
  `target SPARROW2_ZV902`, `lcs: production`, `jtag disabled`).

### S2 USB interface map [O]
All 11 interfaces are bulk; **no UVC/iso interface exists** on S2.
| iface | EPs | role | claim state |
|---|---|---|---|
| 0,1,2,3,5 | 01/81 etc. | HS/SS-Data channels | unclaimed |
| 4 | 05/85 | data (usbfs) | claimed |
| 6 | 07/87 | `/bulk/s2_sdrdump` — crash-dump channel, status=0 (disabled) | unclaimed |
| 7 | 08/88 | `/bulk/s2_da` — DA telemetry (~140 KB/s, S2Whole logs, IqCali markers) | claimed |
| 8,9 | 09/89, 0a/8a | data (usbfs) | claimed |
| 10 | 0b/8b | MA channel | unclaimed |

---

## 2. S2 firmware layout & memory map [O/D]

`dji_sdrs_agent` flashes 12 partitions per `/system/etc/s2_fastboot.json`:

| # | partition | source | kind |
|---|---|---|---|
| 1 | modem-pub_key | `/vendor/modem_firmware/sparrow2/bootarea.img` | RSA pubkey + bootloader |
| 2 | modem-sparrow-scp | `scp.img` | signed+encrypted |
| 3 | modem-sparrow-info | `/cali/sdr/nvram/share_info.bin` | SDRH (unsigned) |
| 4 | modem-sparrow-amt | `/cali/sdr/nvram/amt.bin` | SDRH (unsigned) |
| 5 | modem-sparrow-pwr | `pwr.bin` | SDRH |
| 6 | modem-sparrow-cpnvram | `/cali/sdr/nvram/cp_nvram.bin` | SDRH |
| 7 | modem-sparrow-rfnvram | `/cali/sdr/nvram/rf_nvram.bin` | SDRH |
| 8 | modem-sparrow-ipc | `ipc.bin` | SDRH |
| 9-12 | dsp / l1c / cp / ap | `*.img` | signed+encrypted |

Memory map (chunk load addresses):
bootloader `0x61100000` (entry 0x61100de1), SCP `0x62000000`, CP `0x70000000` + CP2 `0x73078000`,
L1C `0x71000000` + L1C2 `0x73190000`, DSP `0x73200000`, AP `0x00000400` (entry `0x400`),
shared data `0x73000000` (pwr `0x73000000`, rf_nvram `0x73002800`, amt `0x73005000`,
ipc `0x61000000`, cp_nvram `0x61000800`).

Profiles: `universal, wa020, wa030, wa140, wa233, wa520 (default), wa521, wa530, wm1695,
za530_lite, za530_pro` under `/vendor/modem_firmware/sparrow2/` + `/cali/sdr/nvram/nvram_<profile>/`.
Device currently on `wm1695` (`pigeon_current_type`).

`/cali` = ext4 rw (mmcblk0p5) — root-writable. `/vendor` = ext4 ro (dm-verity, remount fails).
S2 versions: ap `v64.01.11.14`, cp `v79.01.02.46`, `mp_state=product`.

---

## 3. IM*H (IMaH v2) signed/encrypted image format — SOLVED [D]

Verified by `encr_cksum` on all 5 images; reproduced by `firmware_re/imah_probe.py`.

```
0x000 ImgPkgHeader: magic 'IM*H', header_version=2, size, reserved, header_size,
      signature_size=384 (RSA-3072), payload_size, target_size, os, arch(=3, 32-bit ARM),
      auth_key='PRAK', enc_key='TBIE', scram_key[16], name[32], type[4], version, date,
      encr_cksum, reserved2, userdata, entry[8], plain_cksum, chunk_num, payload_digest(SHA256)
0xC0+ ImgChunkHeader[chunk_num] (32B): id[4], offset, size, attrib, address(u64)
      RSA-3072 signature over SHA256(header+chunks), PSS/MGF1-SHA256/salt32
      payload: AES-128-CTR, key = AES-ECB(TBIE).decrypt(scram_key), 12B zero nonce,
      continuous stream across chunks, 32-byte block padding
checksums: encr_cksum = 2^32 - sum32(hdr(cksum=0)+chunks+enc_payload);
           plain_cksum = sum32(decrypted data+pad32)  ← key-validation oracle
```

bootarea.img: `[RSA-3072 PRAK public key, 780B @0x000][pad to 0x400][IM*H bootloader]`.
PRAK public key extracted → `firmware_re/extracted/prak_rsa3072_pub.bin`.
arch=3 → S2 images are 32-bit ARM (Thumb-2 capable); AP entry `0x400` (ARM mode).

---

## 4. TBIE — the hard wall [D]

- TBIE = 16-byte AES key fused in S2 OTP/ROM; unwraps each image's `scram_key`.
- All 12 published TBIE keys (2018–2021 era) fail the `plain_cksum` oracle for zv902 images.
- Not in any firmware file, datasheet, or public source; not software-derivable.
- Fail-open note: without flashing `modem-pub_key`, LK skips signature checks — but plaintext
  containers are still rejected (TBIE decryption still required). No AP-side path exists.
- **Visor does NOT have the TBIE key** — it ships unsigned SDRH data patches, proving a
  data-only lever to latent SDR capability exists inside the signed S2 code.

### 4b. Cross-validation — ggurov, retail 29020, 2026-12-06 [O-x]

Independent experiments on the same hardware (`ggurov/dji-goggles3-display-unit`, details in
§17; **[O-x]** = observed externally on his unit/build):

- **S2's own console confirms the key is modem-side:** UART log prints
  `no key slot for id=0x45494254` (= `TBIE`, LE) yet still `Verify success` — signature check
  and symmetric decryption are separate steps; the key-slot table lives in the modem.
- **The E3T TEE is NOT a decryption oracle (formally closed):** `/system/bin/dji_fw_verify`
  verifies+decrypts IM*H via a Trusted App (TEEC cmd 5 after init/update). Goggle modules
  (`ZV90` class, plaintext payload, `-n 2805 -c 2805`) decrypt to real zips (232 MB output,
  99.6 % non-zero) — but **every modem/boot-chain class writes an all-zero output**
  (measured byte-exact: `wa520/cp.img` → 441,720 B out, 0 non-zero, source `BLLK` chunk is
  99.6 % non-zero; same for `ap`/`dsp`/`scp`/boot-chain `scp`). "verify pass" for these
  classes = signature check only. The TA's key table lives inside `tos.img` (`TKRN`, enc
  `TBIE`) — unreadable from userspace. TA accepts **single-chunk containers only**
  (multi-chunk → `TEE_ERROR_NOT_SUPPORTED 0xFFFF000A`); `-d/-D` (symmetric key name/version)
  always fails at `verify_init` (`0xFFFF0006` BAD_PARAMETERS) — not a key-existence oracle.
  G2 `pigeon` and G2-main-module (`E3T`+`UFIE`) containers fail exactly as on a G2 → no
  cross-product oracle either.
- **Fail-open gate is session-scoped, load addresses controllable:** LK checks partition
  signatures only after `modem-pub_key` has been flashed **in the same session**. With the
  agent stopped and the pubkey never flashed: signature-zeroed `cp.img` → flash **OKAY**;
  version-edited + keyless `encr_cksum` repair → **OKAY**; **retargeted chunk load address →
  honored** (LK faulted at the chosen address — the chunk loads to the header-supplied
  address). Plaintext containers (`enc_key` empty) still → **FAILED** (TBIE decrypt always
  enforced). After a same-session pubkey flash, every tampered variant FAILS.
  ⇒ **TBIE extraction + fail-open = full custom S2 firmware with NO PRAK needed.**
- **No anti-rollback:** a 2023-11-06 engineering `wa520/cp.img` is flash-accepted identically
  to the 2024-10-16 retail one (`version=0`, `anti_version=0` everywhere; LK compares no
  versions). A consistent older set is bootable via the `/vendor` personality-copy mechanism —
  a possible weaker-gating lever (older AP/CP may handle `sdr_shell`/factory modes
  differently). Mixed sets untested (modem reboot from LK panics the AP).
- **`modem-pub_key` partition anatomy:** not authenticated at flash time (any bytes accepted),
  but the LK does use it — a fully-zeroed blob makes even the genuine image FAIL, while
  zeroing the container signature or the `BLFA` anchor changes nothing ⇒ key material lives
  inside the **encrypted `BLLK` payload** of the 128 KB bootarea.img. The fail-open trigger is
  session state (pubkey flashed or not), not the partition's on-flash presence — which is why
  our `erase:modem-pub_key` probe could not reach it.
- **ROM verifies the uploaded bootloader before jump (brload path):** stock → LK appears;
  signature byte @0x500 zeroed, `IM*H` magic @0x400 zeroed, or payload byte @0x580 zeroed →
  `brload` still exits 0 but no LK. A custom bootloader is not loadable — and that was the
  last route to the modem's key slots. Closed.

---

## 5. SDRH unsigned RAM-patch format — SOLVED [D]

`sdrh_craft.py` reproduces all 10 samples byte-exactly (parse+build round-trip).

```
0x00 'SDRH', u32 0xfe, u32 0, u32 total_size
0x10 'SDRH', u32 type, u32 load_addr, u32 data_len
0x20 preamble: magic 0x0103cc55, a, b, c=align16(20+20n)
0x30 w30 = magic^a^b^c               (E3T-side XOR integrity, sa_nvram.c)
0x34 entries[n] × 20B: f0, addr, off, len, f4
0x20+c data: payload + 2B CRC16 (reflected poly 0x8408, seed 0x3692) → crc16(region)==0
footer 16B 'SDRH'+zeros
```

- E3T validates ONLY preamble XOR + data CRC16 (sa_get_nvram_command_len, check_nvram_file,
  sa_sync_nvram). f0/f4 are data-independent structural descriptors, not E3T-validated.
- Types: share_info=0x06 (SBHJ sub-struct), cp_nvram=0x1d, ipc=0x1e, pwr=0x22, rf_nvram=0x20,
  amt=0x21.
- share_info variant: payload 30B starting 'SBHJ' + CRC16 at end (crc16 over 0x20..0x3d).
- **Proven write primitive:** forged rf_nvram/amt/cp_nvram SDRH files flash `OKAY` and S2
  applies them (boots with our data). Data regions only — see §8.

---

## 6. E3T-side binaries (Ghidra 12.2 RE)

- **dji_sdrs_agent** (sha aceefd78…): `sa_nvram.c` (SDRH integrity — solved);
  `sa_event_amt_nvram_rw` (DUML read/write of nvram files, file-based, no arbitrary memory);
  `sdrs_dump_*` channel (S2→E3T file dump, S2-initiated only); GPIO/power control; profile
  switching. No memory-read, no shell-unlock vector.
- **dji_amt** (sha 274b1f88…): AMT factory orchestrator. Details in §7.
- **fastboot** (AOSP): supports `get_staged` / `oem`; OEM verbs are S2-side (encrypted).
- **brload**: thin libusb bootrom loader (loads bootarea.img, no read commands).
- **amt_test_cmd**: efuse/RPMB/flyctrl-filter test invoker (libamt_util), no SDR verbs.
- **sdr_shell** (script): DUML `-s 9 -c 0x55 00640018<text>`; production-gated (timeout).
- **modem_info.sh**: DUML map — `-s 9 -c 0x55 {0000 reverse, 0001 reboot, 0002 cps,
  004302 temp, 004303 leakage, 00640018 shell}`; `sysreboot` = `-g 14 -t 4 -s 0 -c 0x0B`.
- **dji_fw_verify** [O-x, §4b]: IM*H verify+decrypt front-end for the E3T Trusted App. Goggle
  modules: `-n 2805 -c 2805` → real zip. Modem images: `-n cp|ap|dsp|scp`, **no `-c`** —
  `-c` naming a chunk that actually exists *breaks* the verify, absent names are ignored.
  All modem/boot-chain outputs are all-zero → not a TBIE oracle.
- **DUML cmdset 0x07 → `dji_network` "engpc mode"** [O-x]: one-byte payload `01`/`00` =
  start/stop. Start path: `setenforce 0`, three `sys.usb.config` transitions ending in
  `acm,adb` (adbd comes up uid 0 — `07/64 01` is the toolya retail-root frame), BT tty stack
  restart, forks `dji_engpc`. Mutates SELinux/USB/BT until reboot. We have root — map value
  only.
- **DUSS host→process map** (retail 29020, live-resolvable via `/proc/net/unix` + fd scan)
  [O-x]: `0x1b00` dji_network · `0x1b01` dji_sw_uav · `0x1c00` dji_glasses · `0x1c01`
  dji_sys (router) · `0x1c04` dji_sec · `0x1c07` dji_media_server · `0x1d02` dji_blackbox ·
  `0x1f00` dji_sys · `0x0e04` dji_sdrs_agent · `0x0e07` dji_wlm · `0x1704` dji_config_store.
  The USB gadget's iface 4 is the DUML command pipe (same pipe as tinkerglass `/bulk/pc`);
  in a **charger-mode boot** it is dead (bulk writes time out) unless started by hand:
  `setprop dji.sys_service 1; setprop dji.network_service 1; start dji_sys; start dji_network`.

---

## 7. E3T AMT task dispatch — fully mapped, CLOSED on production [D/O]

**Wire format:** `dji_mb_ctrl -S test -R diag -g 28 -t <idx> -s <cmdset> -c <cmdid> <hexdata>`;
DUSS `msg_id = (cmdset<<16)|cmdid`; handler = 24-byte `{req_cb, ack_cb, user_data}` entries
in per-cmdset tables; lookup = `static_cmd_tbl[cmdset][cmdid]` with per-cmdset `cmd_desc_num`.

**AMT service:** host `0x1c02` (glass index 2), served by `dji_amt` (root).

**Production mode** (`amt_auth_flag == 0xfd`): only `sys_amt_auth_event_start` registers —
table @`0x131a28`, count 0xe3 (227). Serving cmdids (empirically confirmed):
50 onetime_verify, 54 security, 68 factory_mode, 80/81 serial, 224-226 secure-debug auth.
Everything else (including all task cmdids) → `e0` "not registered".

**Full table** (only started when `amt_auth_flag == 0xff`): table @`0x130240`, count 249 —
ver_get@1, file ops@35-37, onetime@50, security@54, factory@68, serial@80/81, audio@144,
secure-debug@224-226, **task_start@244, task_stop@245, get_result@246, rst@247, get_log@248**.
Runtime-verified by reading live dji_amt memory: the table at `bias+0x30240` is fully
populated (task_start pointer intact at entry 244) — it is simply never registered on a
production unit.

**The gate (`main` decompiled):** full client requires `pro_state() ∈ {0xf0,0xf1}`
(E3T itself engineering/factory — its own cmdline `mp_state=engineering`) OR DJI secure-debug
one-time auth (verified via `sec_cmd_verify_onetime_msg`, X.509/pkcs12 chain — cmdids 50/225/226
are the auth entry points; `dji_sec_amt_set_auth_flag` flips the flag at runtime and the full
client then spawns). **Neither is reachable on a production unit.**

**AMT task execution** (when the gate is open): 512B script name + len + cmdid + timeout +
params message; whitelist check via `strncmp(script_whitelist, name, len)`; executed by
`amt_alloc_and_run_task_thread` via **`popen("<script> <params>")` as root**, output logged
to `/data/dji/log/amt_test`, results via `set_test_result.sh`.

**62-entry whitelist** extracted (`script_whitelist` @0x133098, `script_list_len`=0x3e):
`dji_sn_ops.sh, npi_tools.sh, *_rpmb_inject.sh, *_state_pro.sh, prepare_factory_test.sh,
start/stop_cam.sh, set_buzzer.sh, seeya_*`, `test_{pmic_power_good, proximity_sensor, ddr_dfs,
emmc, pmic_i2c, cpld_*, iris6_i2c, sd_card, mfi_i2c, charger_good, wifi, gps_link,
sdrlog_e3t_uart5_link, reset_s2_link, sparrow2_link, sparrow2_hw_ver, rgb_leds, buzzer, rtc_good,
bat_info, usb_link_e3t_s2, keys, enter_key, led_status, usb_otg, fc_status, temp_change,
fan_capture, camera_link, mp_stage}`, `cali_{alps_low,alps_true_low,alps_high,diopter*}`,
`gfsk_info.sh, detect_key_press.sh, toggle_vst.sh, check_clear_result.sh, check_ddr_*`.

**Factory mode** (cmdid 68, body `80 0A <cmd>\0`): `start_factory` / `start_factory_oneshot` /
`stop_factory` / `clear_log` / 2-byte body = state query. Works and is reversible — but does
NOT lift the AMT gate (it is the E3T's own fused state, a separate fuse).
Response fingerprint: unknown cmdid → `e0`; malformed → `e4`; query state → `[00] <state>`.

**aging_test.sh / amt_data_trans.sh:** builds the 526B AMT task blob
(name 512B + u32 len + u32 task_id + u32 timeout + u16 plen + params) — but no on-device
script ever sends it; it is dispatched by the factory PC after secure-debug auth.

---

## 8. SDRH code-region writes — CLOSED [O]

Crafted amt.bin-shaped SDRH files with ARM infinite-loop payload (`0xEAFFFFFE`) targeting:
AP entry `0x00000400`, CP `0x70000000`, DSP `0x73200000` (the 0x73-bank where data writes
succeed). Flash OKAY in all cases; **S2 booted normally every time** — the bootloader
rejects/ignores SDRH entries targeting code regions regardless of bank.
**SDRH is a data-region-only primitive.** Code injection via SDRH is not possible.

---

## 9. mp_state — OTP-fused [O]

- share_info.bin (SBHJ payload) has no `0x80`/`0xc0` byte; mp_state is not stored in NVRAM.
- Forged share_info with byte 0x2c flipped 0x01→0x00, CRC recomputed: flashed OKAY, S2 booted,
  mp_state still `product`, sdr_shell still gated.
- **mp_state is fused in S2 OTP, not software-writable.** Path closed.

---

## 10. S2 DUML surface (production mode) — mapped [O]

Responding: `0002` (cps), `00640005` (link test; format `00 64 00 05 <idx<<5|tgt> <cmdset>
<cmdid>` — responds `00`).
Silent/gated: `004302` temp, `004303` leakage, `00640018` sdr_shell, cmdid `0x2c` hw-ver,
all unknown `0064xxxx`/`00xx`/`ffff` subcommands.

---

## 11. Crash-dump hunt — exhaustively NEGATIVE [O]

iface 6 = `s2_sdrdump` crash-dump channel (dump_v1 framing: "`~!@#$^&Dump Data: `",
`"Name: %s"`, `"^@@^Dump end\n"`, outputs AP/CP/L1C/DSP crash bins, 512KB buffer — a CP dump
= decrypted firmware, the white-box prize). A continuous libusb capture harness
(`/data/local/tmp/sdrdump_capture`) was live for every test below.

| trigger class | attempts | variants | result |
|---|---|---|---|
| cp_nvram value poisons | 7 | type byte, 4 flags, freq entry, table byte → 0xFF/0xFFFF | S2 boots normally; parser clamps/falls back |
| cp_nvram scalar sweep (Path 6) | 42 | 19 scalar offsets × per-profile values (wa520/za530_pro/0x00) | S2 boots normally; mp_state=product, cps=SEARCH every time |
| malformed DUML 0x55/0x2c | 15+ | truncated, bad-target, wild-index, +256B/+1K/+4K oversize, 5 unknown subcommands | silent timeouts; strict length validation |
| amt.bin structural poisons | 8 | header count/dwords, freq-table entries, 0x288/0x608 structures, pattern blocks, flag ladder | S2 boots normally |
| SDRH entry-length corruption | 2 | entry len 0x68800 → 0x7f0000 / 0xffffff | S2 boots normally — bootloader validates/clamps len vs data_len |

**Conclusion:** bootloader apply, CP init calibration parsing, runtime DUML handlers, and the
AMT consumer are all defensively coded. **No software crash trigger exists from the E3T side.**
The decrypted-RAM dump requires hardware fault injection, JTAG, or Visor's patches.

### Code-overwrite retest with derived f4 — gap closed
- AP (0x400, f4=0x00014a3f) and CP (0x70000000, f4=0x70014a3f) code-overwrite SDRH with fully
  derived f4 (bank byte = addr>>24, page=1, lo16=0x4a3f): S2 boots normally both times.
  The code-region block is address-based, independent of f0/f4 descriptors. CLOSED.

### S2Whole DA stream — fully decoded [O]
- Framing: `f6 64 <u16 total-len> <record>`; ~121k records per 8MB; two dominant periodic types
  (56B "63 50 20" and 80B "41 60 38" link-status pairs) at ~140 KB/s.
- Complete ASCII message vocabulary (boot section of a session's -01 log): `ThreadPlatformTest
  Start8_2...`, `IqCaliStartTime: ssfn_cycle=0, ssfn=0, offset=227`, `IqCaliEndTime: ...`
  (timing only — NO I/Q sample payloads), `[RLC] RLC Tx/Rx Init...`, `[IPC_MA] ma channle switch`.
- **No assert/PC/crash-context records anywhere** — no free symbol map from the DA stream.
- Boot messages appear only at FULL goggles boot (S2-only sysreboot drops the USB DA channel
  during the early-boot window and the messages are missed).

### E3T brown-out primitive — S2 power pin found & validated [O]
### Brown-out glitch sweep — FULLY NEGATIVE [O]
- Bootrom-phase (D=0.05..3.0s, W=0.02..0.3s): 15 cycles — 2 slow-recoveries (D=1.0s), no gate
  flip, no dump, no persistent wedge. Agent watchdog recovers S2 in ~5s.
- LK-phase (W=0.01..0.5s, 6 widths): S2 boots to runtime (2-1, PID 1020) normally every time.
  No crash, no dump, no gate flip. LK's boot path is robust to brown-outs.
- Agent-off test: S2 wedges off-bus for 60s after D=1.0 glitch, then clean power-cycle +
  reset pulse (gpio0) recovers to bootrom 0040 → brload → LK. Recovery drill proven again.
- continue+glitch (W=0.005s): S2 wedges off-bus; clean power-cycle + reset pulse recovers.
- Focused LK-phase sweep (d=0.001-0.05s, w=0.001-0.05s, 36 combos): ALL S2 wedged (no USB
  enumeration) — the shorter pulses are MORE effective at wedging (the 10-500ms cuts in the
  LK-phase sweep were actually long enough for S2 to re-boot). No gate flip, no dump on any.
- Conclusion: brown-out glitching cannot disturb S2's OTP-read or production gate. The OTP
  read happens in microseconds after power-on; even 1ms pulses are too slow and too imprecise.
  Hardware-level glitching (FPGA-controlled voltage, ns precision) would be required.
- **S2 sys_power = gpio-96** (dji.json group 3/port 0/index 0 → gpiochip3 base 96; sysfs
  `/sys/class/gpio/gpio96`, direction=out, value=1=powered). Validated: value=0 drops the S2
  USB device (`2-1` vanishes); value=1 restores; S2 reboots clean (mp_state=product).
- S2 reset pin = gpio-0 (used by provisioning scripts: `echo 0/1 > /sys/class/gpio/gpio0/value`).
- Glitch cycle script: `/data/local/tmp/glitch.sh <delay-s> <width-s>` — clean-off 500ms →
  power on → wait delay → cut width → restore.
- `/dev/mem` on E3T is CONFIG_STRICT_DEVMEM (RAM-only reads work — verified via selinux_state —
  but MMIO like 0xf8039000 returns EFAULT). GPIO MMIO direct access blocked; sysfs is the path.
- `mempoke` tool (64-bit-safe /dev/mem r/w/rmw) at `/data/local/tmp/mempoke`.
- Notable other signals in the gpio map: gpio-4 **"analog_bypass"** (out, lo) and gpio-13
  **"analog_bypass_status"** (in, lo) — worth investigating; gpio-97 "avdd-3v3-en" (regulator-held);
  gpio-12 "reset_gpio"; gpio-26 "iris_reset".


---

## 11b. /dev/dji_vtx + /dev/dji_video_in — no analog path [O]

- Both are misc char devices (major 10), virtual/platform devices with no sysfs attributes,
  no debugfs entries, no ioctl documentation. `dji_video_in` has a platform driver
  (`dji_video_in`), but no exposed config interface.
- `/sys/kernel/debug/vtx/` directory exists but is empty.
- `/sys/kernel/debug/iris/` has `source_switch` (currently 0) and `iris_func_status` — but the
  Iris6 is a digital display-enhancement processor (HDR/color), not an analog video input.
  `source_switch` selects between digital display sources, not analog.
- Conclusion: no analog input path exists through these drivers. The video pipeline is
  digital-only (VC8000D decode → VIDEO0 plane). No raw I/Q or analog tap here.

## 12. Operational procedures (verified)

**SELinux permissive** (must re-apply after every cold boot — resets to enforcing):
```
printf "\x00" | dd of=/dev/mem bs=1 seek=$((0x17b6649))
```
(`selinux_state` @0x17b6648: 0x01000100 enforcing → 0x01000000 permissive at offset +1.)
Without this, all DUML tooling fails with `/tmp/dji_mb_ctrl_*.flock` permission errors and
S2 queries return empty.

**S2 recovery (proven):** `modem_info.sh sysreboot` (`-g 14 -t 4 -s 0 -c 0x0B`); ~2 s per
cycle; S2 has no persistent state — code reflashes from `/vendor`, NVRAM from `/cali`
(restorable from E3T root whether or not S2 is alive). OTP is the only irreversible surface
(requires `burn_otp` path — never touched).

**Recovery drill passed:** benign cp_nvram poke (0x0006 0x00→0x01, a value DJI ships for
za530_pro) → sysreboot → clean boot → restore → sysreboot → clean boot.

**Backups on device:** `/cali/sdr/nvram.pre_codepatch_backup/`, `*.pre_drill`,
`*.pre_dsp_test`, plus host copies in `firmware_re/backups/pre_codepatch/`.

**Cross-validated safety notes [O-x, §17]:**
- **Never reboot the modem from fastboot/LK** after modem flashes — it panics the AP
  (`boot reason : (SW AP Panic)`); recover with `start dji_sdrs_agent` or a full reboot.
- **On-device `dd … conv=notrunc` silently does nothing on this platform** — patch images on
  the host and verify SHA-256 on the device before loading.
- `brload` exit code is meaningless (rc 0 even when the ROM rejects the image); the signal
  is whether LK (`18d1:d00d`) enumerates.
- AOSP `fastboot` logs to dmesg (`(fastboot)` tag), not stdout — prefer fb2.
- Do not run `amt_test_cmd` (per ggurov; consistent with our §7 gate findings), and never
  run `burn_otp_sparrow2_0.sh` / `flash cmpu_otp` (one-time OTP write — matches our
  "OTP never touched" rule).

---

## 13. Tooling produced

- `firmware_re/sdrh_craft.py` — SDRH parser+crafter, 10/10 byte-exact round-trips.
- `firmware_re/sdrh_dump.py`, `firmware_re/imah_probe.py` — SDRH field dump; IM*H parser +
  TBIE/UFIE key oracle.
- `analysis/cp_nvram_poke.py` — 45 one-byte poke variants (all CRC-valid) for cp_nvram scalars.
- `analysis/dump_v1_parse.py` — iface-6 dump_v1 capture parser (self-tested), maps crash bins
  to load addresses (CP_crash.bin @0x70000000 etc.).
- `analysis/amt_analyze.py` — AMT blob non-zero region map + cp_nvram cross-profile differ.
- `/tmp/opencode/sdrdump_capture.c` — continuous libusb iface-6 capture harness
  (cross-compiled aarch64, deployed `/data/local/tmp/sdrdump_capture`).
- `firmware_re/extracted/prak_rsa3072_pub.bin`, `bootarea_imah.img`.
- `firmware_re/device_scripts/`, `firmware_re/device_bins/`, `firmware_re/sdrh_samples/`.

---

## 14. Chip lineage — CEVA DSP family (both complexes)

**S2 (Sparrow2) baseband DSP [I, high confidence]:** The DJI OcuSync family is CEVA-based end
to end. P1 "Pigeon" (OcuSync 2, Sparrow's direct ancestor) is documented by the fpv-wtf
community as carrying 2× CEVA-XC4500 + 1× CEVA-X1643 + TrustZone CryptoCell; the family also
includes E1 (Eagle) and S1 (Sparrow). Mapping onto Sparrow2: CEVA-XC-class vector DSP =
`dsp.img` @0x73200000 (the OcuSync baseband engine), CEVA-X-class scalar DSP = control,
CryptoCell = the ARM security block performing PRAK verify + TBIE decrypt. Lineage traces back
to OcuSync-1's Leadcore LC1860 (which used CEVA LTE DSPs). **Honest gap:** no public teardown
of the O4/Sparrow2 generation — vendor and architecture class are high-confidence, the exact
O4-era core model is not publicly documented (would need decap/teardown or decrypted strings).
**Consequences:** (a) CEVA identification does NOT bypass TBIE; (b) even after decryption,
CEVA-XC is a proprietary VLIW ISA with NDA-only manuals and no public disassembler (no IDA/
Ghidra support — unlike Qualcomm Hexagon); analyzing the DSP would require writing a Ghidra
SLEIGH module from scratch (multi-week research, cf. nanoMIPS/ARCompact precedents);
(c) the analog/SDR mode lever is almost certainly a config field read by the ARM AP/CP control
path (standard 32-bit ARM, fully documented ISA, trivially disassemblable once decrypted) —
NOT in the DSP. The DSP is the sample-cruncher, not the mode-switch checker.

**Cross-product container evidence [O-x, §17]:** the G2 `pigeon` modem container is 6 MB
`TKRN` / `auth_alg 0x2` (RSA-2048) with **8 chunks: `RTOS`, `M0IM`, `X164`, `X450`, `X451`,
`SHRI`, `PHYS`, `RFNV`** (RTOS @0x10020000; DSPs @0x12804000/0x12a04000/0x12c04000). The
`X164`/`X450`/`X451` chunk names corroborate the fpv-wtf CEVA X1643/XC4500 identification at
container level, and confirm pigeon (G2/O2-era) ≠ sparrow2 (O4-era, single `BLLK` DDR blob).
The G3's own chain is Unisoc-style (BROM `ff/ff/00` downloader; LK `kernel:lk`), and the OTA
bootarea also carries an **`M7firmware` coprocessor image** (`M7FW` → 0xf2600000, ARM
Cortex-M7 class) — a block not previously in our map. None of this changes the conclusions
above: CEVA ID ≠ TBIE bypass; the mode lever is in the ARM control path, not the DSP.

**E3T local video DSPs [O]:** separate silicon from S2 ("eagle" = DJI's bird codename for the
goggles' DSP block, not Sparrow). Empirically identified:
- Vendor **CEVA confirmed by symbol**: `SS_CEVA_DMA` in both `libdsp_frwk.so` and
  `ss_dsp_manager`; plus a leftover `ceva version:[%08x], build:%s` format string.
- Runtime-captured version line (dmesg, `ss_dsp_manager`): **`DSPF version:[00020301],
  build:Feb 5 2024, time:10:45:41`** (firmware v2.03.01). No CEVA core-model number is printed.
- Firmware `ss_dsp{0,1}.fw` (4.38 MB each) = **IM*H v2 + PRAK/TBIE** (name "dspimage",
  type "DIMG") — TBIE-encrypted like the S2 images; no static strings available.
- Kernel driver `ask_dsp_driver.ko` + DT nodes `eagle_dsp@f0000000` (`compatible:
  "dji,eagle-dsp"`) are generic; no model string in the device tree.
- Manager: `ss_dsp_manager` (service `dji_dsp`, init-prop `dji.dsp_service`), allocates
  dsp_core0/1 via ICC (`ap0-dsp0/1` channels), holds `/dev/dsp_core0` when the video pipeline
  is active.
- **Conclusion:** exact CEVA core model for the E3T video DSPs is also not exposed in any
  readable metadata; the vendor identification (CEVA) is firm. This block is NOT on the
  analog critical path (it decodes DJI video, not RF).

Pulled artifacts: `e3t_dsp/` (ask_dsp_driver.ko, ss_dsp0.fw, ss_dsp_manager, libdsp_frwk.so).



---

## LK fastboot access — direct, agent-free [O]

With the sdrs agent stopped, a clean power cycle (gpio96) brings S2 to bootrom 0040 on USB bus 1
(dji.json "bus": 1, btrom_pid 0040). The bootrom waits ~5s for `brload`. Running
`/system/bin/brload /vendor/modem_firmware/sparrow2/bootarea.img` (no args — auto-detects)
exits 0 and S2 enters LK fastboot at PID d00d (VID 18d1 — standard Google fastboot identity,
product "eagle-fpga", version 0.5, serialno 0x123456).
A custom libusb fastboot client (fb2) was built (cross-compiled aarch64) and works:
getvar, download, flash, continue, erase (with responses).
LK partition table: exactly the 13 GPT partitions — `modem-pub_key` + 12 `modem-sparrow-*`.
`cmpu_*` (production-state) names are NOT LK partitions — they are handled by the agent's
fastboot wrapper via -f s2_fastboot.json or a custom protocol.
`flash:<valid-image>` → OKAY; `flash:<plaintext zeros>` → "FAILunknown reason" (LK verifies
image format/signature at flash time). Stock cp.img re-flash succeeded; S2 boots from it.
`erase:modem-pub_key` → "FAILpartition table doesn't exist" — the pubkey partition is not
eraseable via standard fastboot. The documented fail-open (skip sig when pub_key absent)
was confirmed externally by **session control** (skip the pubkey flash entirely) — see the
refined conclusion below and §4b.
`oem <anything>` → "FAILunknown command" — no OEM verb dispatch at all.
`continue` → boots S2 from flash (but LK drops after ~60s idle).
Conclusion: the LK is a minimal, secure fastboot. No OEM memory access, no plaintext flash,
no production-state change, no pubkey erase. **Refined 2026-12-06 by ggurov's session-control
experiments [O-x]:** TBIE *decryption* is always enforced (plaintext containers FAIL even
with verification skipped), but *signature* verification is **fail-open and session-scoped** —
active only after `modem-pub_key` has been flashed in the same session. Our fb2 OKAYs (agent
stopped, no pubkey flash in session) prove format acceptance, not signature verification —
"TBIE verification enforced at flash time" above was too strong on the signature half. With
no pubkey flashed: signature-zeroed images flash OKAY, version-edited + keyless-checksum-
repaired images flash OKAY, and retargeted chunk load addresses are honored (LK faulted at
the chosen address). See §4b and §17.

### Factory `cmpu_*` paths mapped to scripts [O-x]

`/system/bin` ships the production scripts (their payload dir `/tmp/encrypt/` is absent on
retail units):

- `get_upload_sparrow2_0.sh`: reset → `brload` → `flash cmpu_ver pro_prak_rsa3k.pub.mon` →
  `flash cmpu_kdr` (same key) → `fastboot get_staged upload.bin` (factory upload path).
- `pro_sparrow2_0.sh`: reset → `brload` → `flash cmpu_pro bootarea.img` → reboot.
- `burn_otp_sparrow2_0.sh`: `flash cmpu_otp otp.sec` → reboot — **ONE-TIME; NEVER RUN.**
- `modem_ddr_load.sh`: G2/pigeon leftover (points at nonexistent `/vendor/modem_firmware/
  pigeon/`, uses G2 partition names) — the `pigeon` entry in `dji.json` (host 14) is an
  air-unit-side routing host, not the goggles' own modem.

So `cmpu_*` are real factory fastboot targets reached by a custom sequence — consistent with
our "not stock LK partitions" finding. Treat `cmpu_pro`/`cmpu_kdr`/`cmpu_ver` as trust-state
writes; `cmpu_otp` is irreversible.

### Boot-state detail [O-x]

- S2 bootrom (`2ca3:0040`): Unisoc-BROM-style downloader — class `ff/ff/00`, bulk
  `0x01`/`0x81`, 64-byte MPS, full speed, `bcdDevice 0xffff`, no strings. LK (`18d1:d00d`):
  `kernel:lk`, `version:0.5`, `product:eagle-fpga`, `serialno:0x123456` (Unisoc LK defaults).
- Two different `bootarea.img` files: the 128 KB `/vendor` one = modem LK (IM*H `TBLD`,
  `auth_alg 0x40003`, `TBIE`; chunks `BLLK` 0x15430 → 0x61100000, `BLFA` 0x80 → 0x57000);
  the OTA one (1,173,344 B) = AP boot-area package: bootloader + `boardinfo` (`BINF`) +
  `M7firmware` (`M7FW` → 0xf2600000, matches LK log `M7firmware image addr is 0xf2600000`).
- AOSP `fastboot` writes its protocol text to dmesg (tag `(fastboot)`), not stdout.
- **Never reboot the modem from fastboot** — it panics the AP (`boot reason : (SW AP Panic)`
  / `(glb rst by ap sw)`); recover with `start dji_sdrs_agent`, not a modem reboot.
- Cross-product flashes are worse than useless: a 6 MB G2 `pigeon` `cp.img` flashed to
  `modem-sparrow-cp` wedged the LK and took the AP down; auto-recovery re-flashed stock.
  G2 pigeon ≠ G3 sparrow2 despite the shared `wa520` profile name (G3's `wa520/cp.img` is a
  442 KB `TBLD` single-`BLLK` DDR blob @0x70000000; G2's is a 6 MB `TKRN` 8-chunk image).
- Personality switching is a **file copy on `/vendor`**: the agent remounts `/vendor` rw and
  copies `<profile>/{cp,ap,dsp,l1c,scp}.img` over the top-level files (hash-verified), so
  `/vendor` diverges from the OTA image after any personality change. Our su remount fails
  (dm-verity) — the agent's mechanism is untested by us.
- On dual-slot units, an engineering-slot boot resets the personality to that slot's
  `multi_type_default` (wa520, previous files saved as `*_bak.bin`) and retail never
  auto-restores (`pair_auto_switch=0`) — plan a restore. Our single-slot retail unit
  (wm1695) is unaffected unless we deliberately switch.

## E3T video DSPs — CEVA (vendor confirmed, model not exposed) [O/I]

Vendor CEVA confirmed by symbol `SS_CEVA_DMA` in both libdsp_frwk.so and ss_dsp_manager,
plus a "ceva version:[%08x]" format string.
Runtime-captured: "DSPF version:[00020301], build:Feb 5 2024, time:10:45:41" (firmware v2.03.01).
ss_dsp{0,1}.fw = IM*H v2 + PRAK/TBIE (encrypted — no static strings).
Device tree: "dji,eagle-dsp" generic; ask_dsp_driver.ko generic; no model string anywhere.
Not on the analog critical path (these decode DJI video, not RF).

## S2 baseband DSP — CEVA-XC/X family [I, high confidence]

DJI OcuSync family is CEVA-based end-to-end; P1 "Pigeon" (Sparrow's ancestor) documented by
fpv-wtf as 2× CEVA-XC4500 + 1× CEVA-X1643 + CryptoCell. S2 baseband = CEVA-XC-class vector
DSP (dsp.img @0x73200000) + CEVA-X-class scalar; CryptoCell = PRAK/TBIE verify+decrypt.
Honest gap: no public teardown of the O4/Sparrow2 generation — vendor/architecture class firm,
exact core model undocumented (needs decap/teardown or decrypted strings).
Consequences: (a) CEVA ID does not bypass TBIE; (b) even after decryption, CEVA-XC is a
proprietary VLIW ISA with no public disassembler (multi-week Ghidra SLEIGH effort); (c) the
analog mode lever is almost certainly in the ARM AP/CP control path, not the DSP.

## analog_bypass signal [O]

gpio-4 labeled "analog_bypass" (out, lo) and gpio-13 "analog_bypass_status" (in, lo) — an
"analog bypass" signal exists in the E3T display/audio path. Worth investigating for relevance
to the analog-display pipeline (could be the display hardware's analog input bypass).

### analog_bypass probe (2026-12-06) — vestigial / unpopulated
- gpio-4 and gpio-13 are both `out lo` / `in lo`; gpio-4 is **driver-held** (sysfs export fails
  with empty error). No DT node, no kernel module string, no `/proc/display`, no Iris dmesg
  lines in the current buffer. The "analog_bypass" label is set by a built-in kernel driver
  at runtime.
- Per the collaborator's assessment: likely vestigial or bonded to an unpopulated part. Noted
  and dropped — not a viable analog-input path on this unit.

---

## 15. Strategic assessment

**Closed by experiment (production unit):**
- Code-region writes (bootloader allowlist) — §8
- mp_state flip (OTP-fused) — §9
- E3T AMT task dispatch (E3T fused state / DJI crypto auth) — §7
- SDRH entry-length fault (bootloader clamps) — §11
- Calibration/DUML fault triggers (32 attempts, all defensive) — §11
- E3T memory-read of S2 RAM (no vector exists in any E3T binary) — §6
- Chip-documentation route (CEVA identified; no toolchain, no TBIE bypass, mode lever not in
  the DSP) — §14
- E3T TEE as an on-device TBIE decryption oracle — closed externally (ggurov):
  `dji_fw_verify` writes all-zero output for every modem/boot-chain class ("verify pass" is
  signature-only there); TA key table inside `tos.img` — §4b, §17

**Open paths, ranked:**
1. **Visor reverse engineering** (recommended): buy Visor (~$60-80), install (ships unsigned
   SDRH patches into `/cali/sdr/nvram/`), diff against stock → the load addresses in its
   patches point directly at the NVRAM/AMT field that switches on the latent analog/SDR mode.
   All extraction and forging tooling is ready and proven. Zero external hardware in the
   final solution.
2. **TBIE via hardware** from a cheap O4 sibling (Neo / bare O4 air unit, ~$150) — same platform
   key; extract via JTAG/glitching on the cheap device, then decrypt the goggles' S2 firmware
   offline with `dji_imah_fwsig.py`. **Sharpened 2026-12-06 (§4b/§17):** once TBIE is known,
   PRAK is NOT needed — with the agent stopped, skip the pubkey flash in the session and LK
   accepts arbitrary TBIE-encrypted images at header-chosen load addresses (fail-open,
   session-scoped). No anti-rollback either — older signed images are flash-acceptable as
   test vehicles. Donor-side groundwork is ready-made: `air_unit_probe/` +
   `AIR_UNIT_USB_PROBES.md` (O3 DUML host map, `0x1d00` blackbox file service + LOGH,
   command-sweep crash behavior) and `assistant_update/` + `AIR_UNIT_FIRMWARE_UPDATE.md`
   (Assistant's air-unit USB update protocol: V1 frames, CRCs, MD5-checked transfer).
3. **Hardware fault injection** on S2 for a runtime RAM dump — equipment-intensive.
4. **UVC dongle fallback** (~$15 USB-C UVC analog receiver → tinkerglass pcdisplay pipeline) —
   works today, violates the no-external-hardware constraint.

**Theory of how Visor works** (consistent with every result above): the latent wideband
I/Q-capture or analog-demod mode hangs off a config field in the NVRAM/AMT parameter space
that the signed S2 firmware already knows how to read. The 62-script whitelist, the aging-test
AMT dispatch, and the factory IqCali markers all point at a factory RF-test mode that is
data-gated, not code-gated. Finding the exact field blind is what we could not do in
32 fault attempts — but Visor's patch files hand us the answer directly.

---

## 16. File map

- This document: `/home/cloud/Documents/djianalog/KNOWLEDGE_BASE.md`
- Detailed ledger: `firmware_re/FINDINGS.md` · original notes: `NOTES.md`
- Scripts: `firmware_re/`, `analysis/` · samples/backups: `firmware_re/sdrh_samples/`,
  `firmware_re/backups/pre_codepatch/`
- Share bundle: `/tmp/opencode/djianalog_share.zip` (kept current through this session)
- Historical: `firmware_re/rea_evidence.json` (82 REA evidence records), `sdr_analog/`
  (NEON analog demodulator for E3T A55, ready given an I/Q source)
- External cross-validation repo (local clone): `/tmp/opencode/dji-goggles3-display-unit`
  (`github.com/ggurov/dji-goggles3-display-unit`) — see §17

---

## 17. External cross-validation — `ggurov/dji-goggles3-display-unit` (2026-12-06)

Repo: `github.com/ggurov/dji-goggles3-display-unit` — independent RE on the **same
hardware** (E3T/ZV902 "display unit") by an author whose goal is multi-drone compatibility,
not analog. Local clone: `/tmp/opencode/dji-goggles3-display-unit` (docs + host tools only,
no firmware binaries). His measurements come from retail **v01.00.1300 / 29020** plus the
2023 engineering slot; we are on **01.00.1600 / 38460** — modem-level results carry over
(same image family), AP-side details (`dji.json` leaves, TA build, personality lists) may
differ. Tag: **[O-x]** = observed externally on his unit/build.

### 17.1 Independently replicated — strengthens our [O] results
- TBIE is modem-side (§4b): S2 console `no key slot for id=0x45494254` + `Verify success`.
- LK minimal secure fastboot: no readback (`get_staged` fails, `oem dump`/`device-info` →
  unknown), no OEM verbs; the modem is write-only from the AP.
- iface-6 `sdrdump`: enabling the seven `status` leaves in `dji.json` works (usbfs-bound,
  socket listens) but zero bytes arrive at idle; no AP-side request command known — matches
  our §11 "S2-initiated only".
- Fail-open flash gate + plaintext rejection; `f6 64` S2Whole framing; personality switch as
  a `/vendor` file copy (hash-verified).

### 17.2 New facts absorbed into this KB
- E3T TEE not a TBIE oracle (§4b, §6): all-zero outputs for modem/boot-chain classes; TA key
  table inside `tos.img`; single-chunk-only TA acceptance; `ZV90` modules decrypt to real
  zips; `dji_fw_verify` flag semantics.
- `cmpu_*` factory scripts mapped (LK section); `cmpu_otp` = the one-time OTP write.
- No anti-rollback; fail-open session-scoped with controllable chunk load addresses; pubkey
  key material inside the encrypted `BLLK` payload (§4b).
- M7 coprocessor image; Unisoc-style BROM/LK; G2 pigeon container anatomy (§14).
- ROM verifies the uploaded bootloader (custom-bootloader route closed) (§4b).
- DUML cmdset 0x07 engpc mode / `07/64` toolya frame; DUSS host→process map;
  charger-mode dead-pipe gotcha (§6).
- Operational traps (§12): modem fastboot-reboot panics the AP; `dd conv=notrunc` no-op;
  `brload` rc meaningless; AOSP fastboot logs to dmesg.
- E3T's own LK: two boot modes only (normal/charger, chosen from charger registers,
  `boot_mode` passed to the M7, prints its own `mp_state:241`); userspace switch
  `/sys/devices/platform/soc/soc:bootmode/bootmode`; charger mode starts only
  config_store/blackbox/system services. **No boot-time USB gadget window on the G3** — the
  `2CA3:0040` boot gadget is G2-only, so no factory-mode selection via the USB-C port.

### 17.3 Corrections to our earlier readings
- "LK verifies image format/signature at flash time" — too strong on the signature half:
  signature checks are fail-open and session-scoped (LK section, §4b). Our fb2 OKAYs prove
  format acceptance only.
- "The documented fail-open cannot be tested directly" — it can, by session control (skip
  the pubkey flash); ggurov did.
- "`/vendor` remount fails" — true for our `su`, but `dji_sdrs_agent` does remount `/vendor`
  rw for personality copies; the mechanism exists in its context, untested by us.

### 17.4 Checked — not useful to us
`RETAIL_ROOT.md` (we already have root) · the A/B-slot flash kit (we are past its end
state: newer retail with root surviving) · `log_export/` LOGH decrypt (root reads `/blackbox`
directly) · `DONOR_HYGIENE.md` (field blackout mitigation — `dji_media_server` ION-DMA
crash, delayed non-FPV service shutdown; remember only if we fly this unit) ·
`LIVEVIEW_CAPTURE.md` (tinkerglass PR #49/#52 already surpass it) ·
`NETWORK_ATTACK_SURFACE.md` (8902 DA socket already known; the unauthenticated I2C daemon
and one-packet `7400` DDS crash are DoS-only).
**Nothing on Visor, SDRH forging, or the analog/SDR mode — ranked path 1 is unchanged.**

### 17.5 Reusable for ranked path 2 (TBIE donor device)
- `air_unit_probe/` + `AIR_UNIT_USB_PROBES.md`: O3 air unit DUML host map, `0x1d00`
  blackbox file service (LOGH-wrapped), tombstones/core-dumps left by command sweeps,
  control requests that kill the port, why FTP credentials stay inside the unit.
- `assistant_update/` + `AIR_UNIT_FIRMWARE_UPDATE.md`: Assistant's O4 air-unit USB update
  protocol — V1 frame layout + CRCs, command sequence, MD5-checked file transfer, host-side
  decoders. Needed to reflash/modify a donor during TBIE extraction attempts.
- `goggles_tool/` (`pip install -e goggles_tool`): DUSS/DUML USB bulk CLI claiming the
  gadget's iface 4 (same pipe as tinkerglass `/bulk/pc`).

---

## 18. WiFi combo chip — the live path (2026-12-06) [O/D]

### 18.1 Why the WiFi chip

The S2/O4 radio is closed (§4, §8, §9). The Goggles 3 also carries a **Unisoc SC2355
(“Marlin3Lite”)** WiFi/BT/GNSS combo on SDIO. Unlike the S2:

- its modem firmware `wcnmodem.bin` is **plaintext and unsigned** [O];
- it contains **RX I/Q capture, RF-test/calibration, sniffer and an FM block** [D];
- we already control it from the AP side through two independent channels (NPI + raw memory) [O].

This is now the primary path. Full working log and next experiments: `todo.md`.

### 18.2 Hardware, driver, firmware image [O]

- Driver: `/system/lib/modules/sprdwl_ng.ko` (unstripped, DWARF). Loads on demand:
  `insmod /system/lib/modules/sprdwl_ng.ko` → `wlan0`, MAC `0c:9a:e6:60:28:86`.
  `uwe5622_bsp_sdio.ko` is already loaded at boot and is the SDIO transport.
- Firmware: `/vendor/connectivity/firmware/wcnmodem.bin`, 947,120 bytes, linked base
  **0x100000**, runs to **0x1E73B0**. A live dump of that RAM range differs from the file in
  only 18,857 / 236,780 words (~8%, runtime state), confirming the file is the running build.
- A second image sits at **0x200000–0x2E0000** (917,504 B): WiFi **MAC ROM**, vector table
  SP=`0x001E6000`, reset=`0x00201635`; strings `rom/hal_11ac/MAC/machw_common_rom.c`,
  `cmd_rx_rom.c`, `cmd_signal_rom.c`, `cmd_tx_rom.c`. Reads above 0x2E0000 return zero.
- Dumps kept at `/tmp/opencode/img100000.bin` and `img200000.bin`.

### 18.3 Firmware surfaces found [D]

- `npi_tx_handler` name at file `0x80A14` (VA `0x180A14`); `smi_npi.c` at `0x48760`;
  `smi_npi_api.c` at `0x673F4`. Chip ID `0UniSoC,Marlin3Lite_AB_0x2355B001` is built by the
  **driver**, not the firmware.
- Sniffer code exists despite no driver monitor mode: `host_cmd_sniffer_cfg`,
  `sniffer_set_filter`, `execute_sniffer_req`, `WIFI_CMD_SNIFFER_CONFIG` (file `0x81F30`),
  `wlnpi_cmd_set_roam_test`.
- RF test/calibration: `bt_calibration_rx_iq.c` (RX I/Q calibration path).
- `marlin_fm_ctrl.c` (FM control; likely broadcast FM, purpose unconfirmed).
- `WIFI_CMD_*` debug name table at file `0x7EF60`: `{u32 id, char *name}`, ids 1..96.
- 5 GHz channel table extends to channels 184–216 (5920–6080 MHz), overlapping the upper
  analog FPV band.

**Correction:** `start capture config` / `end capture config` (file `0x5DBAC`/`0x5DBE0`) belong
to a function at `0x15DAF4` that **dumps PHY registers** (`0x400F1000`, `0x400F4500`,
`0x400F20AC`, `0x400F4000`) — it is not an I/Q capture routine.

### 18.4 NPI control channel [O/D]

- Generic netlink family `SPRDWL_NL` (runtime id 1022); driver command
  `WIFI_CMD_NPI_MSG = 33` (`WIFI_CMD_MAX = 96`; from `sprdwl_ng.ko` DWARF / `sc2355/cmdevt.h`).
- Host→CP frame: `{u8 type=1; u8 subtype; u16 len}` + data; reply:
  `{u8 type=2; u8 subtype; u16 len; int status}` + data; 3 s timeout.
- `GET_CHIPID` (0x88) is answered **inside the driver** (`npi.c`); `SET_WLAN_CAP` (0x28) carries
  a 4-byte flag. Verified: 0x88 → chip ID, 0x2F → MAC `e6602886`.
- Tool: `/tmp/opencode/npitool.c` — `npitool <type> <subtype> [payload bytes…]`, plus `scan`.

### 18.5 Raw modem memory [O]

`/dev/wcn_op` ioctl, 24-byte struct `{u32 addr; u32 pad; u64 buf; int len; u32 pad}`;
`0xFF01`=read, `0xFF02`=write; addresses 0x0 and 0x100000 alias (linked base 0x100000).
Tool: `/tmp/opencode/wcnreg.c` (`read`/`write`/`dump`, dump counts words).
This survives WiFi chip resets and is the prototype transport of last resort.

### 18.6 Subtype 0x75 crash [O]

An empty NPI frame with subtype `0x75` deterministically faults the firmware:

```
WCN Assert in nvic_fault.c line 256
[Mfault!(PC-2189be LR-20d741 CFSR-82 MMAR-e4)]
```

Exact instruction: `0x2189BE: str.w r1,[r0,#0xE4]`, where `r0` is a null entry from a MAC-ROM
property table → fault address 0xE4. The watchdog resets the chip, `sprdwl_ng` auto-unloads,
`wlan0` disappears, GNSS firmware re-downloads. Reload with
`insmod /system/lib/modules/sprdwl_ng.ko`. The handler wants a typed payload; do not retry blind.

### 18.7 Corrected table model [D]

The 166-pointer array at file/VA `0x4387C` / `0x14387C` is **not** a subtype dispatch table.
It is an init literal pool copied by code at `0x14348C` into the WLAN **ops struct at
0x123FCC**. In live RAM, ops+`0x69C` holds `0x146CAD`, part of a callback cluster
(`0x146D1D`, `0x146EBD`, `0x146EEB`, `0x147665`, `0x146171`). Earlier claims that
`0x146CAD` = subtype-0x75 handler, and that index 40/117/136 map to handlers, are withdrawn.
The real NPI subtype dispatcher is still **unlocated**; `tbb [pc,r3]` at `0x148726` is a
candidate but unconfirmed.

### 18.8 Open items

1. Real NPI subtype dispatcher (likely in `smi_npi.c` region or MAC ROM).
2. Capture/RF-test subtype; subtypes `0x76–0xFF` are untested (scan aborted at `0x75`).
3. I/Q delivery path: NPI reply vs SDIO data stream vs modem RAM ring buffer.
4. Continuous tuning/bandwidth over 5645–5945 MHz (vs 5 MHz Wi-Fi raster).
5. Whether the WiFi 5 GHz front-end is physically connected to an antenna (assumed yes).
