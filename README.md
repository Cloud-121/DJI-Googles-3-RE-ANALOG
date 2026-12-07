# Goggles 3 Analog/RE

hiii, this is my inprogress work and is not done or may never be done.

But unlike others,,, i blieve all work should be open source.

![Live B6 5828.5 MHz NTSC FPV frame decoded from the internal Sparrow2 RXDFE](docs/vtx_b6_5828_ntsc.png)

*Live **B6 / 5828.5 MHz NTSC** analog FPV frame, decoded from the goggles' internal
Sparrow2 RXDFE I/Q. The camera OSD (`BATT < FULL`, voltage/current, `HOR`) is visible.
Captured at −38 dBm with the VTX on the bench; this is a raw decoded field, not a
composite or a screenshot.*

## Where it is now

- Device: DJI Goggles 3 `e3t_zv902`, firmware `01.00.1600` (build `38460`),
  `mp_state=product`, active Sparrow2 profile **`wm1695`**.
- Internal Sparrow2 die enumerates as `2ca3:1020` on USB 3.0 (`5000 Mbps`);
  `s2_ap_hook` opens the unused `usb0bulk10` interface alongside stock
  `dji_sdrs_agent` (interfaces 4/7/8/9).
- Volatile bringup: `gpio0` reset → BootROM `2ca3:0040` → LK `18d1:d00d` →
  `/dev/ttyS1` console → stage images → AP hook at `0x00051000` → restore stock
  agent. A power cycle restores 100% stock; nothing is written to flash.
- Live VTX: **B6 5828.5 MHz, −38 dBm, NTSC** (measured line period 976 samples
  @ 15.36 MSPS = 15.734 kHz). The FM polarity is inverted relative to the
  demodulator's default; the fixed-grid decoder handles it.
- I/Q: `RXDFE` → SHARERAM `0x731d8000`; `CMD_IQ_CAPTURE` gives 16 ms of
  single-antenna un-duplicated 15.36 MSPS I/Q. USB 3.0 bulk measured at
  **~16–20 MB/s** on this unit.
- **Profile caveat:** OpenDJI's G3 hook/profile was built against **`za530_pro`**.
  This unit's stock profile is **`wm1695`**, whose AP/L1C builds have different
  symbol offsets (`omc_init` is at `0x890`, not `0x898`). The current working
  bringup stages the `za530_pro` image set explicitly (all volatile) while the
  native `wm1695` port is still to be done.

## What already works

- root + SELinux permissive (the `/dev/mem` poke after every cold boot)
- S2/O4 secure boot fully mapped: IM\*H v2, PRAK RSA-3072, TBIE-encrypted
  payloads, OTP-fused keys — the signed-image wall is real
- the **volatile LK/AP-hook path** bypasses that wall without breaking it:
  BootROM → LK → decrypted-in-RAM images → AP hook → stock agent
- Sparrow2 LK console on `/dev/ttyS1`; plaintext AP/L1C dumps for `01.00.1600`
- `RXDFE` 5.8 GHz receive, Band 4 expanded to **5470.5–5969.5 MHz**
- live channel scan, tune, I/Q capture, and FM-CVBS analog decode
- 5.8 GHz front end hears the VTX; B6 locks and decodes with the camera OSD intact
- internal WiFi chip (Unisoc SC2355 / Marlin3Lite) path is still documented as a
  fallback: plaintext unsigned firmware, NPI control channel, raw modem memory
  read/write, and the (untriggered) capture SRAM — see `wifi_chip/`

## What's left

1. **Move the fixed-grid NTSC decoder into `s2_sdr_daemon`** — the current
   per-sample sync slicer tears on this live signal; the batch decoder in
   `fm_cvbs_demod.c` uses a folded 976-sample line grid and already produces the
   frame above. This is the next code change.
2. **Transport / frame rate** — 15.36 MSPS I/Q is ~123 MB/s, USB delivers
   ~16–20 MB/s, so the daemon gets 16 ms snatches and a PAL field (20 ms) cannot
   fit. NTSC (16.7 ms) fits almost exactly; 7.68 MSPS / int8 streaming is the
   path to smooth video.
3. **Display injection** — build/deploy the OpenDJI `sdr-view` + `analog-menu`
   mods so `sdr-canvas.bin` appears in `dji_glasses` on the goggles display.
4. **Native `wm1695` hook** — port the AP/L1C offsets (we have the plaintext
   dumps) so the bringup no longer has to stage `za530_pro`.
5. **Cold-boot packaging** — keep the volatile proof-of-concept repeatable.

## Reproduce

```sh
# 1. build the volatile hook + host tools
cd firmware_re/OpenDJI/sdr && ./build.sh

# 2. push the freestanding usbfs loader once
adb push die-usb/die_probe /data/local/tmp/die_probe
adb shell chmod 755 /data/local/tmp/die_probe

# 3. this unit: stage the za530_pro image set (matches the G3 hook)
python3 s2_ap_bringup.py \
  --stage-dir /vendor/modem_firmware/sparrow2/za530_pro \
  --cpnvram /vendor/modem_firmware/sparrow2/za530_pro/cp_nvram.bin

# 4. tune B6 / 5828.5 MHz and decode a few fields
adb shell '/data/local/tmp/s2_usb3_ctl tune 0x0a52'
adb shell 'cd /data/local/tmp/odji && /data/local/tmp/s2_sdr_daemon --analog 5828 --frames 48 --std ntsc'
```

Full working log and experiments: `todo.md`.
Everything learned so far: `KNOWLEDGE_BASE.md` (the older WiFi-path section is §18).
I/Q capture-path notes: `wifi_chip/IQ_CAPTURE_PATH.md`.

## Credits

This breakthrough is built on other people's open work. Credit where it is due:

- **[OpenDJI](https://github.com/LAP87/OpenDJI)** (MIT) — the Sparrow2 BootROM/LK
  bringup, volatile AP hook, `RXDFE` 2×2 I/Q streaming, Band 4 expansion,
  FM-CVBS demodulator, `s2_sdr_daemon`, and the ODJI UI mod framework. The
  `firmware_re/OpenDJI/` tree is a clone of that project with small local
  changes for this unit (`--stage-dir`, `--std`, fixed-grid decoder).
- **OpenDJI contributors** — in particular **MacieGx** for the
  `01.00.1600` / build `38460` recon and host-tool fixes, and **FelipeCris** for
  the ZV902 `0900–1600` firmware matrix, `MULTI_BIN` profile documentation and
  the read-only preflight helper. Their PR branches are fetched as `pr3`, `pr4`,
  `pr5` in the local clone.
- **[o-gs/dji-firmware-tools](https://github.com/o-gs/dji-firmware-tools)** —
  IM\*H parsing and the published key list used by `imah_probe.py`.
- **[RUB-SysSec/DroneSecurity](https://github.com/RUB-SysSec/DroneSecurity)** —
  prior art on DJI SDRH/DUML and the Sparrow generation.
- The `firmware_re/FINDINGS.md` work in this repo — the IM\*H/SDRH/secure-boot
  reverse engineering that established the wall and the recovery procedure.

DJI, Goggles 3, O4 and Sparrow2 are trademarks of DJI. This project is
unaffiliated, receive-only, and intended for personally owned hardware,
interoperability and repair.

PS. yes, this is heavily worked by ai, do I like it? no.... but with the goal of trying to get this done quickly it's being used. Once a proof of concept is done, the code will be cleaned up and human written/reviewed.
