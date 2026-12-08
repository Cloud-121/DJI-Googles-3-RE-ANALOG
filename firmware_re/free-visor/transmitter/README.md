# Test transmitter firmware: FM analog colour bars from an ESP32-S3 (bench test transmitter)

Sends analog FM video (NTSC colour bars) from an ESP32-S3 using esp-sdr-zephyr "loop transmit". At the default setting the
radio's local oscillator is at 2792 MHz and its 2nd harmonic is the 5584 MHz signal. Bench use only: tiny power, receiver a few
inches away. Gain starts at the lowest step and nothing transmits at boot. Licence: GPL-3.0-or-later (see `LICENSE`; the
code uses the GPL-3.0 esp-sdr-zephyr API and follows its `samples/tx_tone` radio calls).

Tested boards: ESP32-S3 N16R8 dev board (`esp32s3_devkitc/esp32s3/procpu`) and a WeAct S3 Mini variant
(overlay/conf in `app/boards-extra/`, 2 MB quad PSRAM, console on the native USB port).
The weact files were committed but the exact build flags used for them are not recorded; try
`-DEXTRA_CONF_FILE=...weact-s3-mini.conf -DEXTRA_DTC_OVERLAY_FILE=...weact-s3-mini.overlay` (unverified).

## Build (Zephyr workspace from esp-sdr-zephyr)
Follow https://github.com/cyber-murmel/esp-sdr-zephyr (we used commit `268a2e7`) to set up its west workspace, Zephyr SDK and
Python venv, then from the workspace:
```
west build -p always -b esp32s3_devkitc/esp32s3/procpu -d build-bars /path/to/this/repo/transmitter/app
west flash -d build-bars --esp-device /dev/ttyUSB0
```
Board in download mode (hold BOOT, tap RESET) if auto-reset fails. Check the port first; never flash the goggles.
Without west: `python3 -m esptool --chip esp32s3 -p /dev/ttyUSB0 write_flash 0x0 build-bars/zephyr/zephyr.bin`.

## Use
Shell on the board's serial port, 115200 8N1, prompt `uart:~$` (`tools/barsctl "cmd"` sends commands from a PC; needs pyserial).
```
bars gain 17        # power step, 0 = weakest
bars start          # colour bars on air;  bars stop
bars carrier        # plain carrier (for finding the signal in the spectrum image)
bars h2 [MHz]       # 2nd harmonic target, default 5584;  bars h3 [MHz] (5800);  bars h1 [MHz] (2440, 2400..2483)
bars target|harmonic|dev|gain|polarity|offset|amp|fields|interlace|audio [dBc]
bars set <knob> <value>   # NTSC timing/levels; changing settings while on air restarts the loop
```
Keep `bars offset 0`: a 16 MHz digital offset gave nothing on the goggles, offset 0 gave a strong signal at once. Careful: the `bars h1/h2/h3` presets load offset 16, so send `bars offset 0` after them (check `bars status`).

Signal structure (`bars fields 1`, the default, "block sequencer"): the firmware plays short seamless FM blocks in a fixed order,
swapping the two 64 KB sample banks while the radio plays. Per field: 120 x two-line colour-bar blocks, then the vertical interval
with 6 equalising half-line pulses (2.3 us), 6 broad serrations (27.1 us), 6 equalising pulses, then blank lines.
With `bars interlace 1` (default) a field is 262.5 lines and a frame 525 lines (the half line makes the second field fall between
the lines of the first, as a real camera does); `bars interlace 0` gives progressive 262-line fields (the earlier version).
`bars audio 1 [dBc]` (default on, -25) adds an unmodulated 6.5 MHz FM audio subcarrier, sideband level relative to the RF carrier;
`bars audio 0` switches it off. Other defaults: colour burst 40 IRE p-p (standard), deviation 6 MHz p-p, offset 0, amp 100.
`bars fields 0` = old 2-line loop (rolls on the receiver), `bars fields 2` = vertical-interval bank only.
Design and sim evidence: `interlace-audio-design.md` (this version), `vsync-design.md` (the earlier 262-line version).

What is proven:
- ON AIR, 2026-12-07 evening: progressive 262-line fields with standard vertical interval and 40 IRE burst: clean, stable
  NTSC picture, full colour once the receiver runs the decoder fix in `../decoder/`.
- ON AIR, later the same evening: interlaced 262.5-line fields with 6/6/6 vertical interval: the best colour picture so far
  (near full-screen correct bars). 6.5 MHz audio at -45, -35 and -30 dBc: clean. At -25 dBc (typical real-VTX level) a diagonal
  colour moire appears; the cause is not yet proven
  (`../notes/interlace-audio-and-moire.md`). One earlier run with audio at -25 gave no picture at all; not reproduced.
- Sim only: the exact pulse widths, seam phase continuity and 6.5 MHz level (`sim/esp_il_run.sh`), the DAC/harmonic impairments (`sim/harm_run.sh`).
- Not done: audio carries no sound (plain tone); a knob for the audio frequency; PAL timing; no real VTX tried.
- Known bug: the shell hangs when `bars h2` is sent a second time after `bars stop` in the same session (a watchdog reset of the
  board, e.g. `esptool --chip esp32s3 --after watchdog-reset chip-id`, recovers it). Workaround: send `bars h2` once, then use
  start/stop/carrier/amp/gain/offset/audio only.

## Host check, no hardware
`python3 -I host/bars_check.py out.png [-- harm target dev offset amp mode]` (needs gcc, numpy): builds the same sample buffer,
FM-demodulates it, checks the loop seam, levels and sync, writes a PNG (it covers the old 2-line loop and vertical-interval banks).
`host/bars_frame.c` assembles one whole 525-line frame from the same blocks the firmware plays and writes the 80 MS/s I/Q:
`gcc -O2 -o bars_frame host/bars_frame.c app/src/bars_gen.c -lm` (the measuring chain is `../sim/esp_il_run.sh`).
