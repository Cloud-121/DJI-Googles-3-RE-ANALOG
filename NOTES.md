# DJI Goggles 3 (`e3t_zv902`) Hardware, Software & Analog FPV Research Notes

Date: 2026-12-05  
Device inspected: DJI Goggles 3 (`e3t_zv902`, build `10.00.67.17` / firmware `01.00.1600`, `e3t_zv902-userdebug 9 PD1A.180720.031 38460 test-keys`)

---

## 1. Existing Repositories in `/home/cloud/Documents/djianalog`

### `tinkerglass/`
Browser- and CLI-managed non-destructive mod platform for the DJI Goggles 3 (validated on fw `01.00.1600`).
- **Runtime (`device/runtime/`):**
  - `tgd`: supervisor/launcher/installer running in `u:r:dji_services:s0`. Never modifies `/system`. Installs versioned trees under `/vendor/tinkerglass/v<ver>-<id>` with atomic `current` symlink swap, health checks (35 s), and automatic fallback to stock `dji_glasses`.
  - `loader.so`: preloaded via `LD_PRELOAD` into `dji_glasses` only.
  - `tg-usbd`: manages custom USB FunctionFS mode (`bcdDevice 0x0540`, `sys.usb.config=tinkerglass`) exposing:
    - Interface 0: `ffs.tgc0` (control 0, protobuf over bulk)
    - Interface 1: `ffs.tgc1` (control 1, protobuf over bulk)
    - Interface 2: DJI Mass Storage (SD card)
    - Interfaces 3–7: DJI bulk channels (4 = DUML `/bulk/pc`)
    - Interface 8: ADB
    - Interface 9: `ffs.tgv` (video bulk stream)
  - Optional boot-start via `/cache/upgrade_test/` (`upgrade_test load_cmd` -> `ctl.loadrc /vendor/tinkerglass/boot.rc` -> `dji.tinkerglass.boot=1`).
- **Core Modules (`device/core/`):**
  - `core.menu`: injects mod entries into DJI's *More* menu (resolves `MxBindableAbstractMenu_Postreload`) and spawns mod binaries via `posix_spawn` + `setsid` in `dji_services` without `LD_PRELOAD`.
  - `core.display`: detours `push_frame` for health/screencap, implements `gui_hide` lease (`flock` on `$TG_RUN_ROOT/display/gui_hide` with `alpha` and `keys` filtering), tracks `ui_busy`, and suppresses home background opacity when overlaying UI.
  - `core.hub`: standalone daemon (`tinkerglass_hub`) owning shared hardware; currently provides `TG_HUB_TOPIC_IMU` (100 Hz head attitude quaternion from MCU over DJI's internal bus via `libduml_frwk.so` on `test:7`/`test:3`).
  - `core.link`: protobuf control server (`tinkerglass_link`) on `ffs.tgc0` / `ffs.tgc1`.
  - `core.settings`: on-goggles settings UI built with `device/lib/ui/tg_ui.h`.
- **Included Mods (`mods/`):**
  - `pcdisplay`: receives H.264/HEVC over USB bulk (`ffs.tgv`), decodes on Verisilicon **VC8000D** (`/dev/vdec0` + `/dev/ion0`, `mods/pcdisplay/bridge/hwdec.c`), and scans out zero-copy NV12 frames onto `VIDEO0` (plane 4) via `libduml_hal.so` (`mods/pcdisplay/bridge/dispout.c`), with optional BGRA panes on `GFX1` and stereo/3D timing support.
  - `background`: replaces home background image (`background_disconnect.jpg`) live.
  - `sounds`: customizes piezo navigation clicks via `BuzzerManager::playBack`.
- **Relevant GitHub PRs & Issues (`tinkerglass-org/tinkerglass`):**
  - **Issue #46** (`feature request: support analog video on dji googles`): open feature request inspired by Visor; no comments or implementation yet.
  - **PR #28** (`realview_wide`): example of cleanly restarting/interposing a separate DJI hardware daemon (`dji_camera3`) and restoring stock behavior on stop/reboot.
  - **PR #49** (`Screen Cast`): liveview H.264 (~50 fps) and raw NV12 drone video capture over USB under enforcing SELinux.
  - **PR #52** (`screencast: stream over Wi-Fi`): AP (`hostapd`/`dnsmasq`) and STA (`wpa_supplicant`) Wi-Fi streaming; documents `dji_services` SELinux constraints on the Wi-Fi chip.
  - **PR #45 / #53 / #54**: custom Betaflight/INAV and goggles OSD fonts.

### `g3ar/`
AR race-gate renderer for DJI Goggles 3 + Avata 2.
- `g3arhook.so`: `LD_PRELOAD` wrapper on `recvfrom` inside `dji_glasses`, forwarding DUML/internal bus frames (24-byte LE header starting with `21 12 ad de`) to abstract socket `@g3ar`:
  - `03/43` (FC `000e0000`, 10 Hz): lon/lat/height/vel/pitch/roll/yaw
  - `04/05` (gimbal `00040000`, 10 Hz): unit quaternion `w,x,y,z`
  - `06/05` (RC `030e0000`): button state
- `g3ar`: stops `dji_arhome` and acquires display plane 6 (`GFX1`, ARGB with per-pixel alpha, ~100 fps) via `libduml_hal.so` and `libduml_fb.so` (`g3ar/src/g3hal.h`).
- `g3cap`: captures composed screen from plane 7 (writeback) via `/proc/display/testcmd`.

---

## 2. Goggles 3 Main SoC (`E3T` / `e3t_zv902`) Platform Details

Observed directly via ADB on the connected unit:
- **Board / Model:** `DJI E3T ZV902 V5 platform`
- **Kernel:** `Linux localhost 5.4.123-rt59-g4d0cc6697013-ab38460 #4 SMP PREEMPT_RT Mon Oct 19 15:16:42 CST 2026 aarch64`
- **CPU:** 4× ARM Cortex-A55 (`implementer 0x41`, `part 0xd05`, `architecture 8`), features: `fp asimd evtstrm aes pmull sha1 sha2 crc32 atomics fphp asimdhp cpuid asimdrdm lrcpc dcpop asimddp`
- **Memory:** ~449 MB RAM total (~48–63 MB free/available under normal operation) + 149 MB swap.
- **Display Planes (VOP 0, 1920×1080):**
  - Plane 4 (`VIDEO0`): live video, NV12, Z-order 0 (`dji_media_server` / `pcdisplay`)
  - Plane 6 (`GFX1`): ARGB with per-pixel alpha, Z-order 1 (`dji_arhome` / `g3ar`)
  - Plane 5 (`GFX0`): DJI UI / OSD, ARGB, Z-order 2 (`dji_glasses`)
  - Plane 7: writeback of composed screen, linear BGRX 1920×1080 (read-only; recorded by DVR)
- **Video Codec / Imaging Hardware:**
  - Verisilicon `VC8000D` hardware decoder (`/dev/hantrodec`, `/dev/vc8000ej_pm`, `/dev/ion`, `/dev/codec-h264e`, `/dev/codec-h265e`, `/dev/codec-cdma`, `/dev/codec-r2t`, `/dev/hx280`).
  - `/dev/dji_display`, `/dev/dji_c2d`, `/dev/dji_gdc_v2`, `/dev/dji_mctf_v2`, `/dev/dji_video_in`, `/dev/dji_vtx` (`video-tx f3501000.video_tx: vtx_probe v0.0.2`), `/dev/iris` (Pixelworks Iris6 on I2C `/dev/i2c-8 0x26`, firmware in `/vendor/firmware/iris/`).
- **Local E3T DSP Cores (2 cores):**
  - Devices: `/dev/dsp_core0`, `/dev/dsp_core1`, `/dev/eagle_dsp0_pm`, `/dev/eagle_dsp1_pm`, `/dev/eagle_vir_dsp_pm`, IRQs `irq/252-dsp_cor` .. `irq/267-dsp_cor`.
  - Kernel modules: `/system/lib/modules/ask_dsp_driver.ko`, `/system/lib/modules/ask_dsp_pm.ko`.
  - ICC channels in `dji.json`: `/dev/icc_dev:ap0-dsp0-0.0`, `dsp0-ap0-0.0`, `ap0-dsp0-2.0`, `dsp0-ap0-2.0`, `ap0-dsp1-2.0`, `dsp1-ap0-2.0` (plus `ap0-mcu0-0.0`, `ap0-ap3-*`).
  - Services/tools: `/system/bin/ss_dsp_manager`, `/system/bin/dspf_clt`, `/system/bin/dsp_frwk_test`, `/system/bin/dsp_dma_test`, `/system/lib64/libdsp_frwk.so`.
  - Firmware in `/vendor/firmware/dspf/`: `ss_dsp0.fw` (4.38 MB), `ss_dsp1.fw` (4.38 MB), `ss_dsp0_no_EC.fw`, `ss_dsp1_no_EC.fw`, `dsp_bandwidth_fw/ss_dsp{0,1}.fw` — `IM*H` header with `PRAK` / `TBIE` auth/encryption.
- **USB Controllers & Drivers (from `dmesg`):**
  - `dwc3 f9100000.usb`: external USB-C port (`initialize usb mode 3` = DRD/OTG).
  - `dwc3 f9000000.usb`: internal USB 3.0 xHCI host controller (`initialize usb mode 1` = Host; `usb1` HS 480 Mbps + `usb2` SS 5000 Mbps) connected to Sparrow2.
  - Built-in USB host class drivers already in kernel: **`uvcvideo` (USB Video Class driver 1.1.1)**, `usbfs`, `cdc_acm`, `cdc_ether`, `rndis_host`, `usb-storage`, `option`/`usbserial`, `aoa`.
- **Other Radios / Comms on E3T:**
  - **Wi-Fi / BT / GNSS (`wcn`):** Spreadtrum/Unisoc SDIO combo chip (`/dev/wcn`, `/dev/wcn_op`, `/dev/slog_wcn0`, `/dev/ttyBT0`, `/vendor/connectivity/firmware/{wcnmodem,gnssmodem}.bin`, `/vendor/firmware/wifi_board_*.ini`, `dji_engpc`, `bt_light_bluez_app`).
  - **GFSK (RC link):** `/dev/master_nrf52810_rx`, `/dev/slave_nrf52810_rx`, `/system/bin/dji_gfsk_agent`, `/system/etc/gfsk_agent_cfg.json`.
- **Key Running Userspace Daemons:**
  - `dji_sdrs_agent` (Sparrow2 boot/USB/log manager)
  - `dji_sys`, `dji_wlm` (wireless link manager, `/dev/wlm_shm_*`), `dji_gfsk_agent`
  - `dji_media_server`, `dji_media_player`, `dji_audio`, `dji_camera3`, `dji_arhome`, `dji_glasses`
  - `dji_blackbox`, `dji_config_store`, `dji_amt`, `dji_sec`, `dji_upgrade`, `dji_charger`, `dji_network`, `dji_sw_uav`, `ss_dsp_manager`, `interconnect_service`, `irisdbgd`, `dji_engpc`
  - `usb_bulk_raw` (instances for bulk channels 1, 4, 5, 6)
  - `tinkerglass`: `tg-usbd`, `tgd`, `tinkerglass_hub`, `tinkerglass_link`
- **SELinux & `tinkerglass` Status:**
  - Stock boots in `Enforcing`; ADB `su` (`u:r:su:s0`) cannot access `/dev`, `/tmp/dji_mb_ctrl_*.flock`, `dmesg`, or `dji_services` sockets under Enforcing.
  - `tinkerglass` (`v0.1.1-e4c2548a`) is installed on `/vendor/tinkerglass` with `usb.active=true`.
  - Firmware `01.00.1600` (`10.00.67.17`) verified `selinux_state` address is `0x17b6648` (observed value `0x01000100` enforcing -> `0x01000000` permissive at offset `+1`; resets on reboot).

---

## 3. Onboard O4 Radio Subsystem (`Sparrow2` / `S2`)

### Interconnect to E3T
- **USB 3.0 SuperSpeed:** `/sys/bus/usb/devices/2-1`, `VID=2ca3`, `PID=1020`, `speed=5000` Mbps (5 Gbps), `product=C5`, `bNumInterfaces=11`.
  - All 11 interfaces are vendor-specific (`ff/43/01`, 2 endpoints each):
    - `2-1:1.0` (`num=00`): `HS/SS-Data Channel` (unclaimed)
    - `2-1:1.1` (`num=01`): `HS/SS-Data Channel` (unclaimed)
    - `2-1:1.2` (`num=02`): `HS/SS-Data Channel` (unclaimed)
    - `2-1:1.3` (`num=03`): `MA Channel` (unclaimed)
    - `2-1:1.4` (`num=04`): `HS/SS-Data Channel` (claimed by `usbfs`)
    - `2-1:1.5` (`num=05`): `HS/SS-Data Channel` (unclaimed)
    - `2-1:1.6` (`num=06`): `HS/SS-Data Channel` (unclaimed; configured in `dji.json` as `/bulk/s2_sdrdump`, EP `0x87`/`0x07`, `status: 0`)
    - `2-1:1.7` (`num=07`): `HS/SS-Data Channel` (claimed by `usbfs`; configured in `dji.json` as `/bulk/s2_da`, EP `0x88`/`0x08`, `status: 1`, logs to `S2Whole-*.log`)
    - `2-1:1.8` (`num=08`): `HS/SS-Data Channel` (claimed by `usbfs`)
    - `2-1:1.9` (`num=09`): `HS/SS-Data Channel` (claimed by `usbfs`)
    - `2-1:1.10` (`num=0a`): `HS/SS-Data Channel` (unclaimed)
  - Logical bulk devices in `/system/etc/dji.json` (`hal.device_list`): `/bulk/s2`, `/bulk/e3t_sys-s2_hs`, `/bulk/s2_sdrdump`, `/bulk/s2_da`, `/bulk/s2_remotefile`.
- **UART:** `/dev/ttyS1` @ 921600 baud (8N1) -> `dji_sdrs_agent` (`uart_log_in`) -> `/blackbox/flightXXXX/sdrs/SDRUART-XXXX-YY.log`.
- **GPIOs (from `dji.json` `sdrs_agent_service.configuration`):**
  - `reset_pin`: group 0, port 0, index 0 (`gpio0`)
  - `sys_power_pin`: group 3, port 0, index 0 (active high)
  - `fem_power_pin`: group 3, port 0, index 3 (active high)

### Boot Process & Firmware Layout
- On boot, Sparrow2 enumerates on internal USB as bootrom (`btrom_pid: "0040"`) -> `dji_sdrs_agent` loads `bootarea.img` via `brload` -> Sparrow2 enters LittleKernel fastboot (`btloader_pid: "d00d"`, `arch: ARM`, `platform: SPARROW2`, `target: SPARROW2_ZV902`, `lcs: production`, `jtag disabled`).
- `dji_sdrs_agent` flashes images per `/system/etc/s2_fastboot.json` (and switches profiles from `/vendor/modem_firmware/sparrow2/<profile>/` for multi-drone compatibility: `universal`, `wa020`, `wa030`, `wa140`, `wa233`, `wa520` [default], `wa521`, `wa530`, `wm1695`, `za530_lite`, `za530_pro`):
  1. `modem-pub_key`: `/vendor/modem_firmware/sparrow2/bootarea.img` (128 KB)
  2. `modem-sparrow-scp`: `scp.img` (46 KB) — signed/encrypted (`PRAK` / `TBIE`), verified by bootloader
  3. `modem-sparrow-info`: `/cali/sdr/nvram/share_info.bin` (80 B) — `SDRH` header
  4. `modem-sparrow-amt`: `/cali/sdr/nvram/amt.bin` (419 KB, low entropy 0.02) — `SDRH` header (`cmd-addr 0x73005000`, `cmd-len 0x68800`, CRC-checked)
  5. `modem-sparrow-pwr`: `pwr.bin` (121 KB) — `SDRH` header (`cmd-addr 0x73000000`, `len 0x1e000`, 15 chunks of `0x2000`, CRC-checked)
  6. `modem-sparrow-cpnvram`: `/cali/sdr/nvram/cp_nvram.bin` (1.1 KB) — `SDRH` header (`cmd-addr 0x61000800`, `len 0x400`, CRC-checked)
  7. `modem-sparrow-rfnvram`: `/cali/sdr/nvram/rf_nvram.bin` (10.3 KB) — `SDRH` header (`cmd-addr 0x73002800`, `len 0x2800`, CRC-checked)
  8. `modem-sparrow-ipc`: `ipc.bin` (864 B) — `SDRH` header (`cmd-addr 0x61000000`, `len 0x300`, CRC-checked)
  9. `modem-sparrow-dsp`: `dsp.img` (352 KB) — signed/encrypted (`PRAK` / `TBIE`), verified by bootloader
  10. `modem-sparrow-l1c`: `l1c.img` (584 KB) — signed/encrypted (`PRAK` / `TBIE`), verified by bootloader
  11. `modem-sparrow-cp`: `cp.img` (421 KB) — signed/encrypted (`PRAK` / `TBIE`), verified by bootloader
  12. `modem-sparrow-ap`: `ap.img` (303 KB) — signed/encrypted (`PRAK` / `TBIE`), verified by bootloader
- Once booted, Sparrow2 logs: `proj: s2`, `role: GND`, `ver: 4`, initializes `usb0bulk0..usb0bulk9` + `f_video`, and opens channels `usb0bulk9` and `usb0bulk7`.

### Live Diagnostic Logs & DUML Interface
- **Blackbox SDR logs** (`/blackbox/flightXXXX/sdrs/`):
  - `SDRUART-XXXX-01.log`: Sparrow2 boot + AP/local_cmd/hdvt/GFSK/temperature logs (e.g. `cp_role=2 cp state=7 [SEARCH], sdr state=6, hw ver=0x8ccd0000`).
  - `S2Whole-XXXX-01.log`: continuous binary DA telemetry stream (~140 KB/s, 59 MB in ~7 min) from USB interface 7 (`/bulk/s2_da`), framed with `0xf664` markers; includes boot messages (`ThreadPlatformTest Start8_2...`, `IqCaliStartTime`, `IqCaliEndTime`, `[IPC_MA]`, `[RLC]`).
- **DUML / `dji_mb_ctrl` commands targeting Sparrow2 (`-g 14 -t 0`, `vt_gnd:0`):**
  - `modem_info.sh ver` (`-s 0 -c 1`): returns `ap version: v64.01.11.14`, `cp version: v79.01.02.46`, `mp_state=product`.
  - `modem_info.sh cps` (`-s 9 -c 0x55 0002`): returns `Mode: GND CPS: SEARCH`.
  - `modem_info.sh temperature` (`-s 9 -c 0x55 004302`), `leakage` (`004303`), `reboot` (`0001`), `reverse` (`0000`), `sysreboot` (`-g 14 -t 4 -s 0 -c 0x0B`).
  - `test_sparrow2_hw_ver.sh` (`-s 9 -c 0x2c 544D190500000000`): reads S2 board ID.
  - `test_sparrow2_link.sh` (`-s 9 -c 0x55 00640005...`): tests S2 USB0/UART1/UART0/UART4 links.
  - `sdr_shell` (`/system/bin/sdr_shell`, sends `-s 9 -c 0x55 00640018<hex>`): timed out with `duss_event_send_sync_v2() error: -1002` in `mp_state=product` (no response).
- **Searched binaries (`dji_sys`, `dji_glasses`, `dji_media_server`, `dji_wlm`, `dji_sdrs_agent`, `dji_amt`, `libwlm.so`):**
  - No stock/documented raw I/Q streaming, spectrum capture, or analog RF demodulation API was found on the E3T Linux side.

---

## 4. Local Scratch Copies Pulled for Offline Inspection

Stored in `/home/cloud/.gemini/antigravity-cli/brain/2a729c6a-8810-4599-8a8f-54269469fa4c/scratch/sparrow2/`:
- `dji.json` (`/system/etc/dji.json`)
- `dji_sdrs_agent`, `dji_amt`, `amt_test_cmd`
- `/vendor/modem_firmware/sparrow2/`: `amt.bin`, `ap.img`, `bootarea.img`, `cp.img`, `cp_nvram.bin`, `dsp.img`, `ipc.bin`, `l1c.img`, `pwr.bin`, `rf_nvram.bin`, `scp.img`, `share_info.bin`

---

## 5. Feasibility Summary for an Analog FPV Mod

| Approach | Status / Feasibility | Notes |
|---|---|---|
| **Onboard O4 Radio (`Sparrow2`)** | Blocked on stock/documented interfaces | Hardware is capable (Visor proved native 5.8 GHz analog at ~18 ms is possible via SDR/DSP + ARM NEON), but Sparrow2's firmware (`ap`/`cp`/`l1c`/`dsp`/`scp`) is signed/encrypted (`PRAK`/`TBIE`) and `sdr_shell` is disabled in `mp_state=product`, with no stock I/Q capture interface exposed to Linux. |
| **Direct USB-C UVC Analog VRX Mod (`tinkerglass`)** | **Very feasible (clean & self-contained)** | Kernel already has `uvcvideo` (UVC 1.1.1) and `dwc3` USB DRD/OTG mode 3 compiled in. A `tinkerglass` mod using `core.menu`, `core.display` (`gui_hide`), V4L2 capture, and `pcdisplay`'s `VIDEO0` zero-copy scan-out (`dispout.c`) could display a tiny USB-C UVC analog receiver directly on the goggles without a phone or PC. Needs a quick hardware test of USB-C OTG host switching + VBUS power. |
| **External VRX via `pcdisplay` USB video link** | **Works today** | Phone/SBC captures analog VRX via UVC and streams H.264/HEVC over `tinkerglass`'s existing `ffs.tgv` USB bulk channel to `pcdisplay_bridge` (VC8000D decode -> `VIDEO0`). |
| **Standalone C + ARM NEON SDR Analog Demodulator** | **Feasible with standard open SDR** | Wideband FM discriminator + NTSC/PAL sync & luma/chroma decoder in C/NEON can be developed and tested on any open I/Q source (PlutoSDR, HackRF, LimeSDR, etc.). |
