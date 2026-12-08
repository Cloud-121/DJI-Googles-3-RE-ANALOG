# Test transmitter: analog colour bars at 5584 MHz from an ESP32-S3

No 5.8 GHz analog transmitter was at hand, so we made one: the ESP32-S3's 2.4 GHz radio is run as a software-defined
transmitter ("loop transmit" from cyber-murmel/esp-sdr-zephyr: a buffer of I/Q samples at 80 MS/s sent over and over), with
the local oscillator at 2792 MHz. The radio's 2nd harmonic lands at 5584 MHz. The I/Q buffer holds an FM-modulated NTSC colour-bar
signal (deviation scaled for the harmonic). Source: `transmitter/`, README there for build and commands. Later the same evening it also got interlaced 262.5-line fields, a 6/6/6 vertical interval and a 6.5 MHz audio subcarrier (`interlace-audio-and-moire.md`).

Measured:
- Loop of 2 lines, no vsync: picture received but rolling; PAL BW detected.
- Digital offset of 16 MHz (LO 2776): nothing received. Offset 0 (LO 2792): carrier -38..-55 dBm at ~3 inches, gain step 17.
- Harmonic strength is not published for this chip; `notes/research/s3-harmonic-levels.md` estimated "marginal"; at a few
  inches it was strong in practice.
- Other chips/leads (ESP32-C5 radiates natively at 5.8 GHz, WiFi-card, hacktv + SDR): `notes/research/`.

Regulatory: this radiates on 5.8 GHz. Use the lowest gain that works, a few inches range, short tests, and follow local rules.
