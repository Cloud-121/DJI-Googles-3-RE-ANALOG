# Goggles 3 Analog/RE

hiii, this is my inprogress work and is not done or may never be done.

But unlike others,,, i blieve all work should be open source.

![Live B6 5828.5 MHz NTSC FPV frame decoded from the internal Sparrow2 RXDFE](docs/vtx_b6_5828_ntsc.png)

*Live **B6 / 5828.5 MHz NTSC** analog FPV frame, decoded from the goggles' internal
Sparrow2 RXDFE I/Q. The camera OSD (`BATT < FULL`, voltage/current, `HOR`) is visible.
Captured at −38 dBm with the VTX on the bench; this is a raw decoded field, not a
composite or a screenshot.*

![On-device fixed-grid decode from the ODJI SDR daemon](docs/odji_ondevice_b6_5828.png)

*The same VTX decoded **on the goggles' E3T CPU** by the fixed-grid NTSC path in
`s2_sdr_daemon`: `ANALOG RX OK freq=5828 nf=0x0a52 sig=-38dBm hsync=240 vsync=1 cvbs=1`.
The HUD is the daemon's `OSDR` canvas; the scene and camera OSD are the live decode.
The black lower area is the 240-line NTSC field inside the 640×360 canvas.*

![Actual 1920×1080 UI surface captured from dji_glasses](docs/odji_ui_b6_5828.png)

*Actual 1920×1080 surface captured from the running `dji_glasses` process: the
stock teal goggles UI is underneath, and the ODJI canvas overlay is on top
(`ODJI SDR B6 5828M | -62dBm | NTSC BW | H240 V1`). The scene is the live analog
decode; the black lower area is the known 240-line/full-height issue. This is a
real surface dump, not a mock-up.*

![Stable on-goggles analog picture after the idle-search gate was stopped](docs/odji_stable_b6_5828.png)

*After the L1C idle-search gate was neutralized (2-word pre-boot patch +
runtime hold byte): `signal_db` holds at **−29 dBm for 9+ s straight** with no
off-windows. The canvas now shows a stable, continuous analog picture over the
stock UI (this capture is from a weaker −62 dBm instant; at −29 dBm the scene is
clear).*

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
- **The idle-search gate is stopped.** A 2-word pre-boot patch in `deferred_300d0`
  (`0x710300E8`/`0x710300EC`) plus a runtime hold byte at `0x71251165`/`0x71251185`
  neutralizes the L1C idle-search retune. `signal_db` now holds steady at −29 dBm
  with no ~525 ms off-windows; the analog picture is continuous.
- I/Q: `RXDFE` → SHARERAM `0x731d8000`; `CMD_IQ_CAPTURE` gives 16 ms of
  single-antenna un-duplicated 15.36 MSPS I/Q. USB 3.0 bulk measured at
  **~16–20 MB/s** on this unit.
- **On-device fixed-grid NTSC decode is live:** `s2_sdr_daemon` folds the 450 kHz
  sync LPF at 976 samples/line, finds the vertical sync and renders the field on a
  fixed grid. `--analog 5828 --frames N --std ntsc` reports
  `hsync=240 vsync=1 cvbs=1` and writes the canvas above.
- **UI overlay path is live:** `libodji_loader.so` + all five mods load inside
  `dji_glasses`; `display-hook` feeds the render-health counter, `sdr-view`
  found the two 1920×1080 UI surfaces and blits the canvas
  (`sdr-view.log`: `surfaces found: 2`, `blit seq=… surfaces=2`), and a real
  surface dump shows the canvas over the stock UI (`docs/odji_ui_b6_5828.png`).
  `menu-inject` only supports N3 `0900`, so on G3 `1600` open the analog menu
  with **BACK >1.2 s**; close it to resume the live canvas.
- **Analog selector mod (built, untested):** `mods/mods/analog-select/analog_select.so`
  injects an "Analog" row into the G3 switch-aircraft list (`DuStatusMenuUavSwitch`).
  Selecting it writes `analog` to `menu.cmd` instead of changing the product type.
  Host-side glue: `mods/host/menu_actions.py --g3 --bringup` runs the volatile
  bringup + daemon when it sees `analog`, and `analog-off` restores digital.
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

1. **Canvas full-height + contrast** — the current `OSDR` canvas shows the
   240-line NTSC field in the upper part of the 640×360 canvas, and a weak VTX
   (−55…−65 dBm) washes out the scene. Scale the field to full height and add a
   contrast/AGC clamp for marginal signals. **The idle-search gate is now stopped**
   (2-word pre-boot patch + runtime hold byte), so the picture is continuous
   instead of freezing 30% of the time.
2. **Transport / frame rate** — 15.36 MSPS I/Q is ~123 MB/s, USB delivers
   ~16–20 MB/s, so the daemon gets 16 ms snatches and a PAL field (20 ms) cannot
   fit. NTSC (16.7 ms) fits almost exactly; 7.68 MSPS / int8 streaming is the
   path to smooth video.
3. **G3 `1600` menu-inject** — `menu-inject` only knows N3 `0900`; the
   BACK long-press works today, a native ODJI sidebar row on G3 is a UI RE task.
4. **Native `wm1695` hook** — the port analysis is done
   ([`findings/sdr/g3-wm1695-1600-port.md`](firmware_re/OpenDJI/findings/sdr/g3-wm1695-1600-port.md)):
   all AP symbols and the Band-4 tables are located, but the RXDFE dump-control
   field offsets differ, so the hook still needs a small field-offset rewrite
   before it can stop staging `za530_pro`.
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

### UI overlay (optional)

```sh
# build the loader + five mods with the NDK r27c Docker image
cd mods && make docker

# deploy + inject into dji_glasses (root shell; uses /data/local/tmp/odji)
python3 mods/host/field_daemon.py --once \
  --root /data/local/tmp/odji --state /data/local/tmp/odji

# sdr-view needs the canvas: keep s2_sdr_daemon in --daemon mode and
# write "set-mode analog band B ch 6 freq 5828" to analog.cmd.
```

> **Ordering note:** restarting `dji_glasses` after the volatile bringup can
> reset the Sparrow2 hook (`s2_usb3_ctl ping` → `bulk IN rc=-71`). If that
> happens, re-run `s2_ap_bringup.py`; the UI mods stay loaded.
> `menu-inject` only supports N3 `0900`; on G3 `1600` hold **BACK >1.2 s** to
> open the analog menu (short BACK presses are fine).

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
- **[tinkerglass](https://github.com/tinkerglass-org/tinkerglass)** — reference
  for the `duss_hal_display_aquire_plane` / `push_frame` display-plane path and
  for the on-device UI approach. No tinkerglass code is copied here; its
  `dispout`/`ui` code is AGPL and was used as a map, not a source.
- The `firmware_re/FINDINGS.md` work in this repo — the IM\*H/SDRH/secure-boot
  reverse engineering that established the wall and the recovery procedure.

Local changes on top of the OpenDJI clone (kept in `firmware_re/OpenDJI/`):

- `sdr/s2_ap_bringup.py` — `--stage-dir` / `--cpnvram` so a profile other than
  the root copy can be staged (needed for `wm1695` ↔ `za530_pro`).
- `sdr/s2_sdr_daemon.c` — `--std ntsc|pal`, `--grid/--no-grid`,
  `--invert/--no-invert`; fixed-grid analog path and this VTX's inverted-FM
  default.
- `sdr/fm_cvbs_demod.c` — `fm_cvbs_decode_fixed_grid()` (folded 976/983-sample
  line grid, vertical-sync field start, luma render).
- `sdr/build.sh` — `-fuse-ld=lld` for the freestanding aarch64 host tools on
  this Arch box.

DJI, Goggles 3, O4 and Sparrow2 are trademarks of DJI. This project is
unaffiliated, receive-only, and intended for personally owned hardware,
interoperability and repair.

PS. yes, this is heavily worked by ai, do I like it? no.... but with the goal of trying to get this done quickly it's being used. Once a proof of concept is done, the code will be cleaned up and human written/reviewed.
