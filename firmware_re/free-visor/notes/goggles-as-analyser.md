# The goggles' radio as a spectrum analyser (method and results, 2026-12-07)

No spectrum analyser was at hand, so the Sparrow2 receiver itself was used to look at the transmitter: take raw I/Q snapshots
with OpenDJI's tools and analyse them on the PC with `tools/iq_esp_quirks.py`. Receive only; nothing new is written to the radio
(the same tune / bandwidth / capture commands the daemon uses every frame).

## Method
1. Stop the SDR daemon (the control tool and the daemon cannot both hold the USB interface):
   `adb shell 'pkill s2_sdr_daemon'`. The Sparrow2 hook stays booted. Do not use OpenDJI's `--stop` script (it restores the stock radio).
2. On the goggles, with the tools OpenDJI installs in `/data/local/tmp`:
```
adb shell '/data/local/tmp/s2_usb3_ctl ping'          # expect PONG
adb shell '/data/local/tmp/s2_usb3_ctl bw 4'          # 15.36 MS/s complex, "10 MHz" channel
adb shell '/data/local/tmp/s2_usb3_ctl tune 095e'     # 5584 MHz; code = 2284 + (MHz - 5470)
adb shell '/data/local/tmp/s2_usb3_ctl iq /data/local/tmp/odji/a.bin 1e0000 00103100 04 ffff'   # 16 ms snapshot, antenna 2 only
adb pull /data/local/tmp/odji/a.bin .
```
   Antenna mask `04` matters: `0c` at this bandwidth duplicates every sample. Take several snapshots per setting.
3. `python3 -I tools/iq_esp_quirks.py a.bin --mode carrier|bars --esp-offset 0 [--json] [--png out.png]`. Report: carrier offset,
   spur list in dBc, mirror, DC/LO leak, noise floor and filter shape, audio sidebands at carrier +-6.5 MHz, and the FM-demodulated
   signal with levels at 3.58, 2.92 and 6.5 MHz. `--selftest` runs on a synthetic file without hardware (passes).
4. Restart the daemon and redo the bring-up afterwards (`reproduce.md`).

## Properties learned (read before trusting numbers)
- Window: 15.36 MS/s, so +-7.68 MHz, channel filter about +-5 MHz (-4 dB at +-5 MHz, -20 dB beyond): a 6.5 MHz audio upper sideband
  is removed by the filter (more than 30 dB), the lower one (at -4.85 MHz) is seen about 5 dB down.
- Snapshot length 245,760 samples = 16 ms, contiguous.
- The receiver gain state jumps between snapshots (no AGC loop): the same signal reads -77, -43 or -26 dBFS. In the strongest
  state the ADC is near full scale and makes harmonics. Only dBc inside one gain state is comparable.
- The carrier appears 0.35 MHz away from where the transmitter computes it (goggles LO versus transmitter), constant.
- With the transmitter stopped a tone remains at the same frequency about 46 dB below the on level: either the transmitter PLL keeps
  running after `bars stop` or it is a goggles spur; not separated.

## Results (3 snapshots per row, transmitter on its 2nd harmonic, gain 17)
Moves with transmitter settings (so it is the transmitter): the 6.5 MHz audio sideband (about -30 dBc at amp 100, -21 dBc at amp 500)
and its demodulated line; of course the carrier level.
Does not move with transmitter settings, but follows the goggles tuning or gain state (so it is the goggles): the line at twice
the carrier's baseband offset, the series at multiples of 1.65 MHz, the mirror, the DC spike, the filter shape, and the 2.92 MHz
demodulated beat, which was flat at 50-70 kHz rms for audio off/-45/-25/-15 dBc IN THE ORIGINAL RUN. CORRECTION: those dumps held no video (carrier only); see run11-moire-with-video.md for the re-measurement.
No transmitter LO leak or I/Q image seen (offsets of 1, 1.5, -1 MHz were used to move them into the window; limit about -35 dBc).
Verdict: the transmitter-vs-goggles split for spurs stands; the moire cause is UNPROVEN (`interlace-audio-and-moire.md`).

## Honest limits
Single 16 ms snapshots; gain-state jumps of up to 50 dB between snapshots; one goggles unit. The raw capture reports are not included; rerun the method to regenerate.
