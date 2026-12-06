# Sparrow2 (O4 Radio) Firmware RE — Findings Ledger

Date: 2026-12-05
Target: DJI Goggles 3 (`e3t_zv902`) onboard O4 radio = **Sparrow2 / S2** SoC.
Goal: understand the radio firmware well enough to load custom (analog FPV) firmware / patches.
Artifacts: `/home/cloud/.gemini/antigravity-cli/brain/2a729c6a-8810-4599-8a8f-54269469fa4c/scratch/sparrow2/`
Device: connected via ADB (`987654321ABCDEF`, `Android NATIVE on E3T zv902`).

Confidence key: **[O]** observed (bytes/tool output), **[D]** derived (computed/verified), **[I]** inferred, **[?]** open.

---

## 1. IM*H (IMaH v2) signed/encrypted code images — FORMAT SOLVED [D]

Prior art: `o-gs/dji-firmware-tools` `dji_imah_fwsig.py` (cloned to `dji-firmware-tools/`).
Layout (little-endian), confirmed by `encr_cksum` verification on **all 5 images**:

```
0x000 ImgPkgHeader (192 B):
  magic 'IM*H', header_version=2, size, reserved[4],
  header_size, signature_size=384 (RSA-3072), payload_size, target_size,
  os/arch/compression/anti_version, auth_alg=3,
  auth_key='PRAK', enc_key='TBIE', scram_key[16] (AES-ECB-wrapped CTR key),
  name[32], type[4], version, date, encr_cksum, reserved2[16],
  userdata[16], entry[8], plain_cksum, chunk_num, payload_digest[32] (SHA256)
0x0C0 ImgChunkHeader[chunk_num] (32 B each): id[4], offset, size, attrib, address(u64), reserved[8]
0x... RSA-3072 signature (384 B) over SHA256(header+chunks), RSA-PSS/MGF1-SHA256/salt32
0x... payload (AES-128-CTR; key = AES-ECB(TBIE).decrypt(scram_key); 12B zero nonce + 32B BE ctr from 0;
      single continuous stream across chunks; 32-byte block padding)
checksums = sum of 32-bit LE words; encr_cksum = 2^32 - sum(hdr[cksum=0]+chunks+enc_payload);
            plain_cksum = sum(decrypted chunk data + pad32)
```

### Memory map (chunk LOAD_ADDR) [O]
| Image | name | date | chunk | size | load addr |
|---|---|---|---|---|---|
| scp.img | scp | 2023-03-28 | BLM0 | 0xb46c | `0x62000000` |
| ap.img | ap | 2024-10-12 | BLLK | 0x4b6f4 | `0x00000400` |
| cp.img | cp | 2024-10-12 | BLLK | 0x687e8 | `0x70000000` |
| cp.img | | | CP2 | 0x694 | `0x73078000` |
| l1c.img | l1c | 2024-10-12 | BLLK | 0x4e130 | `0x71000000` |
| l1c.img | | | L1C2 | 0x43b98 | `0x73190000` |
| dsp.img | dsp | 2024-10-12 | BLLK | 0x57a80 | `0x73200000` |
| bootarea.img (embedded @0x400) | bootloader | 2026-10-19 | BLLK | 0x15430 | `0x61100000` |
| | | | BLFA | 0x80 | `0x00057000` |

### Crypto status [D]
- `encr_cksum` verified True on all → header parsing correct.
- **No published TBIE/UFIE key decrypts** these (12 keys tried via `plain_cksum` oracle).
  zv902/Sparrow2 uses a newer, unpublished platform TBIE key. Payload entropy ~7.95 (encrypted).
- `imah_probe.py` reproduces all of the above.

## 2. bootarea.img structure — SOLVED [D]
```
0x000..0x30C  DJI RSA-3072 PRAK PUBLIC KEY (780 B): len=96, n0inv=0x24a26da5,
              n[96] LE, rr[96] LE, exponent=65537.  modulus(BE) head c8ab4617f3857380...
0x30C..0x400  padding / extra (273ebf17... then zeros)
0x400..       IM*H 'bootloader' (TBIE-encrypted), declared size 87872, padded to 128 KB flash block
```
- Extracted key: `extracted/prak_rsa3072_pub.bin`. Embedded image: `extracted/bootarea_imah.img`.
- This is the **public** key that verifies signed image headers (per `modem_ddr_load.sh` comment:
  "we use bootarea instead of a separate pubkey.bin"). Private PRAK / TBIE key NOT present. [I]

## 3. SDRH unsigned RAM-patch files — OUTER FORMAT SOLVED, integrity fields OPEN [D/?]
Prior art: NDSS 2023 "Drone Security and the Mysterious Case of DJI's DroneID" (Schiller et al., RUB).
**SDRH files are unsigned + unencrypted; the Sparrow bootloader patches RTOS RAM at the specified
addresses AFTER signature verification** → signature-bypass / arbitrary code exec primitive (proven on S1).
S2 uses the same SDRH family. Public artifact repo `RUB-SysSec/DroneSecurity` ships only the DroneID
receiver (no SDRH exploit tooling).

```
0x00 outer 'SDRH', u32=0xfe, u32=0, u32=total_file_size
0x10 inner 'SDRH', u32=type, u32=load_addr, u32=data_len
0x20 preamble: u32 magic=0x0103cc55, u32 a, u32 b, u32 c(=bytes from 0x30 to data_start)
0x30 u32 w30 (constant per type: 0xfefc339f single / 0xfefc32ef pwr-multi)
0x34 entries[20 B]: f0, addr, off, len, f4   (data_start = filesize - inner.data_len)
```
| file | type | load addr | data_len | data_start | entries |
|---|---|---|---|---|---|
| amt.bin | 0x21 | 0x73005000 | 0x68800 | 0x60 | 1 |
| pwr.bin | 0x22 | 0x73000000 | 0x1e000 | 0x170 | 15 × 0x2000 |
| cp_nvram.bin | 0x1d | 0x61000800 | 0x400 | 0x60 | 1 |
| rf_nvram.bin | 0x20 | 0x73002800 | 0x2800 | 0x60 | 1 |
| ipc.bin | 0x1e | 0x61000000 | 0x300 | 0x60 | 1 |
| share_info.bin | 0x06 | 0x0 | 0x20 | 0x30 | (SBHJ sub-struct) |

- `f0` = `0x00014a3f` for ALL single-entry files; `0x0N014a42` for pwr (N=chunk idx). **Data-independent.** [O]
- `f4` byte2 = `ceil(len/0x10000)` (page count, verified all); byte3 ~ addr bank; lo16 = `K - off`
  (pwr chunks decrease by 0x2000). **Data-independent structural descriptor**, not a standard CRC. [D]
- wa520/za530_pro cp_nvram variants have different data (CRC 0x2cce/0x3c75) but IDENTICAL f0/f4
  → f0/f4 depend only on structure, never on payload. [O]

### SDRH integrity — SOLVED [D] (from dji_sdrs_agent sa_nvram.c decompilation)
- `sa_get_nvram_command_len`: reads 20B @0x20 = [magic,a,b,c,w30]; validates **`w30 == magic^a^b^c`**;
  returns `c` = command_len. (amt: 0x0103cc55^7^0xfffffffd^0x30 = 0xfefc339f ✓)
- `check_nvram_file`: **`duss_util_crc16_verify(buf+(c+0x20), filesize-0x30-c, 0x3692)`** →
  CRC16 **reflected poly 0x8408, seed 0x3692** over data region; valid files give **crc16(region)==0**.
- `sa_sync_nvram`: **`duss_util_crc16_append(buf, len, 0x3692)`** then writes data region @0x20+c.
  Stored CRC = LE(crc16_refl(payload,0x3692)) appended to payload (last 2B of data region).
- E3T side validates ONLY preamble XOR + data CRC16. It never builds/validates f0/f4 or the preamble
  magic (no 0x0103cc55 in dji_sdrs_agent) → entries are factory/S2-built; E3T only edits data+CRC.
- **`sdrh_craft.py` reproduces all 10 sample files BYTE-EXACTLY** (parse+build round-trip). Format proven.
- Layout: data_start=0x20+c; c=align16(20+20*nentries); footer 16B 'SDRH'+zeros; total=data_start+data_len+16.
- a=nentries+6, b=~(nentries+1) (fit n=1→a7/b~2, n=15→a21/b~16). [I]

### SDRH = arbitrary RAM-write primitive [I]
- amt.bin payload entropy 0.02 → DATA tables, not code. Entries write `len` bytes to `addr` in S2 RAM.
- Existing targets are DATA regions (0x73000000 pwr / 0x73002800 rf_nvram / 0x73005000 amt /
  0x61000000 ipc / 0x61000800 cp_nvram). Patching CODE regions (0x70/0x71/0x73200000/0x62) needs
  forged entries (f0/f4) + knowledge of the decrypted code (still encrypted).

## 4. Delivery / flashing path — CONFIRMED [O]
`device_scripts/s2_fastboot.json` (pulled from `/system/etc/`): flash order & sources:
```
modem-pub_key   <- /vendor/modem_firmware/sparrow2/bootarea.img
modem-sparrow-scp <- scp.img
modem-sparrow-info <- /cali/sdr/nvram/share_info.bin     (SDRH, unsigned)
modem-sparrow-amt  <- /cali/sdr/nvram/amt.bin            (SDRH, unsigned)
modem-sparrow-pwr  <- /vendor/modem_firmware/sparrow2/pwr.bin   (SDRH)
modem-sparrow-cpnvram <- /cali/sdr/nvram/cp_nvram.bin    (SDRH)
modem-sparrow-rfnvram <- /cali/sdr/nvram/rf_nvram.bin    (SDRH)
modem-sparrow-ipc <- ipc.bin (SDRH)
modem-sparrow-dsp/l1c/cp/ap <- signed .img
```
- **`/cali` = ext4 `rw`** (mmcblk0p5); `/cali/sdr/nvram/` holds amt/cp_nvram/rf_nvram/share_info (+_bak,
  + per-profile dirs nvram_wa520/wm1695/za530_lite/za530_pro). Root-only perms, but writable with root. [O]
- **`/vendor` = ext4 `ro`** (mmcblk0p15) → pwr/ipc/scp/code images not directly writable. [O]
- `dji_sdrs_agent` (arm64 ELF, sha256 aceefd78...) drives boot flashing; strings show `brload`,
  `fastboot flash %s %s -B %d -P %d -T %d`, NVRAM integrity/copy logic. No 'SDRH' string → it flashes
  SDRH as opaque blobs; parser is on the Sparrow2 bootloader side. [D]

### Provisioning / unlock scripts (pulled, plaintext) [O]
- `get_upload_sparrow2_0.sh`: stop agent (`setprop dji.sdrs_agent_service 0`), GPIO0 reset slave,
  `brload /tmp/encrypt/bootarea.img`, `fastboot flash cmpu_ver|cmpu_kdr /tmp/encrypt/pro_prak_rsa3k.pub.mon`,
  `fastboot get_staged /tmp/encrypt/upload.bin`.
- `pro_sparrow2_0.sh`: `brload bootarea`, **`fastboot flash cmpu_pro bootarea.img` ("change production")**,
  `fastboot reboot`, restart agent. → production-state gate (cf. paper's fuse-bit shell gate).
- `burn_otp_sparrow2_0.sh`: `fastboot flash cmpu_otp /tmp/encrypt/otp.sec`, reboot.
- `modem_ddr_load.sh`: Pigeon(P1) variant; confirms bootarea carries the verify pubkey.
- Binaries on device: `/system/bin/brload` (68584 B), `/system/bin/fastboot` (674160 B),
  `dji_amt`, `amt_test_cmd`, `sdr_shell`, `modem_info.sh`, `test_sparrow2_*.sh`.
- `/tmp/encrypt/` does not exist at rest (created during provisioning, likely by `dji_amt`). [O]

## 5. Feasibility assessment for custom analog firmware [I]
- **Cannot** sign/encrypt a full replacement firmware (no PRAK private / TBIE key; images RSA-3072 + AES-CTR).
- **CAN** likely use the **unsigned SDRH RAM-patch primitive**: craft SDRH → write `/cali/sdr/nvram/amt.bin`
  (rw, root) → reboot → `dji_sdrs_agent` flashes it → bootloader patches S2 RAM → hook running firmware
  (e.g. redirect DSP to dump raw I/Q over USB, or re-enable UART shell). Matches paper's S1 method.
- To choose patch targets we need S2 code in RAM (can't decrypt statically) → runtime RAM dump via
  DA channel / UART shell, OR RE of `dji_amt`/`fastboot`/bootloader for the unlock + memory layout.
- Alternative (no S2 RE): external UVC VRX or `pcdisplay` USB video link (NOTES rows 2–3);
  `sdr_analog/` NEON demod runs on E3T A55 cores given an I/Q source.

## 6. E3T binary RE (Ghidra 12.2 live) + device access [O/D]
- **Ghidra provider now available** in REA (12.2 @ /home/cloud/.local/share/ghidra_12.2_PUBLIC).
- **ADB is ROOT** (`uid=0`, `u:r:su:s0`) → full read/write to /cali/sdr/nvram, device control.
- `dji_amt` (sha 274b1f88…): generic provisioning orchestrator; calls get_upload_{e1e,pigeon,sparrow,
  eagle2,sparrow2,v1,e3t}_*.sh; reads /tmp/encrypt/{upload.bin,otp.sec}; imports crc32_init/update/final,
  file_crc (for DUML/AMT packets). **Does NOT build SDRH** (no magic/string).
- `fastboot` (sha 78d02538…): **standard AOSP fastboot** (fb_queue_flash/do_flashall/Transport) + DJI
  USB opts (-B bus/-P port/-T timeout/-f fastboot.json). `cmpu_*`/`modem-sparrow-*` are partition names
  forwarded to the S2 bootloader; the cmpu logic is S2-side (encrypted).
- `dji_sdrs_agent` (sha aceefd78…): sa_nvram.c (check_nvram_file/integrity, sa_load/sync/abort_nvram,
  sa_get_nvram_command_len, sa_event_amt_nvram_rw) → SDRH integrity SOLVED (see §3).
  - **`sa_event_amt_nvram_rw`**: DUML event to READ/WRITE nvram file data remotely
    (name=[type,idx] @+0x15/16, offset @+0x1c, len @+0x20, data @+0x24; R/W flag @+0x14).
    Loads via sa_load_nvram, memcpy into buffer, sa_sync_nvram (write+CRC) / sa_abort_nvram.
  - **`sdrs_dump_*` channel**: receives FILES from S2 over UART/USB → writes to /blackbox logs
    (sdrs_dump_channel_handle_file_data, sdrs_dump_store_open_next_file). This is the S2→E3T dump path
    (potential RAM-dump vector if S2 can be commanded to dump memory).
  - sa_reset/hold/release_modem_reset, sa_power_on/off_modem (GPIO control), sa_read_product_sn,
    sa_multi_type_switch_nvram / sa_copy_nvram_to_cali_default (profile switching).
- `sdr_shell` (script): S2 text shell via DUML 0x55/00640018; gated by mp_state (c0=product).
- `modem_info.sh`: S2 DUML map — 0x55:{0000 reverse,0001 reboot,0002 cps,004302 temp,004303 leakage,
  00640018 shell}; 0x2f/01 pair; -g14 -t4 -s0 -c0x0B sysreboot. mp_state 00=eng/80=factory/c0=product.
  CP states: 06=AMT, 07=SEARCH, etc.

## 7. Status / strategic assessment
**Solved:** IM*H format + memory map; PRAK RSA-3072 pubkey extracted; bootarea layout; **SDRH container
format + integrity (crafter reproduces all samples byte-exact)**; E3T flashing/provisioning/nvram-RW path;
root device access; S2 DUML command map.
**Hard wall:** S2 code images (bootloader/ap/cp/l1c/dsp/scp) are RSA-3072-signed + TBIE-AES-CTR-encrypted
with an UNPUBLISHED key (no published TBIE/UFIE works). All S2-side logic (SDRH entry validation, cmpu_*
provisioning, sig verify, decrypt, production gate, shell) lives in that encrypted code.
**Consequence for "custom analog firmware":**
- Cannot sign/encrypt a full replacement S2 firmware.
- CAN craft SDRH data patches (proven) → write to existing DATA-region targets via /cali (root) or the
  DUML nvram-RW event. Patching CODE regions needs forged f0/f4 entries + the decrypted code to know
  what/where to patch → blocked on TBIE key or a runtime S2 RAM dump.
- Runtime RAM-dump vectors to investigate: sdrs_dump channel (command S2 to dump), sdr_shell (needs
  production unlock), fastboot `get_staged`/oem cmds (S2 bootloader, encrypted), AMT/factory mode (cp 06).
- **Pragmatic analog-FPV path that needs NO S2 crypto** (NOTES rows 2–3): external UVC VRX → tinkerglass
  pcdisplay (VC8000D decode → VIDEO0), or phone/SBC H.264 over ffs.tgv. sdr_analog/ NEON demod runs on
  E3T A55 given an I/Q source.

### Next-step options (updated 2026-12-05)
A. **Path 3 (AMT blob RE) — ACTIVE:** Reverse the 419KB plaintext AMT config blob. Diff across
   profiles (wa520, za530_pro, wm1695, device) to map field semantics. The behavioral parameter
   space is the lever Visor manipulates.
B. **Path 5 (shared memory taps):** Map what S2 pushes to E3T via the DA telemetry stream
   (interface 7, S2Whole). IqCali markers confirm I/Q data crosses the boundary. Identify
   spectrum/AGC/soft-symbol buffers.
C. **Path 6 (runtime fuzzing):** Poke AMT/NVRAM fields via sa_event_amt_nvram_rw while
   observing S2 telemetry (temp, leakage, RSSI, cps, sdr state). No external SDR needed
   for initial mapping.
D. **Path 7 (TBIE from sibling):** Extract TBIE key from a cheap O4 device (Neo/air unit)
   via JTAG/glitch. Research luxury, not required.
E. **Visor reverse engineering:** Buy Visor ($60-80), extract SDRH patches from /cali,
   diff vs stock → map to lever. All tooling ready.
F. ~~Path 1 (mp_state flip)~~ — DEAD (OTP-fused; share_info has no 0x80/0xc0).
G. ~~Path 2 (code-region SDRH write)~~ — DEAD (bootloader blocks all code targets: AP, CP, DSP).
H. **UVC dongle fallback:** Works today (~$15 + tinkerglass pcdisplay). External hardware.

### Tooling produced
- `imah_probe.py` — IM*H parser + checksum verify + TBIE/UFIE key probe (plain_cksum oracle).
- `sdrh_dump.py` — SDRH field dump + checksum hunt.
- **`sdrh_craft.py` — SDRH parser + crafter (10/10 byte-exact round-trip).**
- `extracted/prak_rsa3072_pub.bin`, `extracted/bootarea_imah.img`.
- `device_scripts/` — provisioning scripts + s2_fastboot.json + modem_info.sh.
- `device_bins/` — brload, fastboot, sdr_shell.
- `sdrh_samples/` — nvram backups + per-profile cp_nvram (wa520, za530_pro).
- `dji-firmware-tools/`, `DroneSecurity/` — prior-art repos.
