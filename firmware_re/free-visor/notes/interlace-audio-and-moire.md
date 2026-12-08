# Interlace and audio on air, and the diagonal colour moire (2026-12-07, evening)

## What was changed on the transmitter
Interlaced 262.5-line fields (525-line frames), a 6/6/6 serrated vertical interval, and a 6.5 MHz audio subcarrier at
-25 dBc (sideband relative to the RF carrier, the level quoted for real VTX chips; `real-vtx-params.md`). Design and sim
evidence: `../transmitter/interlace-audio-design.md`.

## On air (receiver = patched OpenDJI daemon, "fix 3" decoder)
- Interlace on, audio off: the best colour picture so far, near full-screen correct bars (`../captures/interlace_fix3_audio_off.png`).
- Audio level bisect: -45, -35, -30 dBc clean; **-25 dBc = heavy diagonal colour moire** (`../captures/audio_level_bisect_moire.png`,
  panels top to bottom: -45, -35, -30, -25 dBc; the first two are partly black from capture-gap rows, and the BW/CLR label in the
  status bar lags the picture).
- One earlier run with audio at -25 dBc gave "WEAK SIG" and no picture; it did not reproduce and is probably a start-up fluke.
- The offline simulator does not show the moire (luma ripple only 2.5 to 4.8 grey levels, stationary, never diagonal).

## Who makes the moire: UNPROVEN (corrected later the same evening)
An earlier version of this note said "the goggles chain makes it". That verdict rested on I/Q dumps that, it turned out, held NO
video (a bare carrier; see `replay-real-iq.md`), so it is withdrawn. What is known:
- Two suspects: (a) the goggles' own receive chain (aliasing of the 6.5 MHz line; 6.5 - 3.58 = 2.92 MHz beats into the chroma band),
  which a real VTX would trigger too; (b) the transmitter's 2nd-harmonic trick (the ESP32-S3 output stage is not linear, so spurs
  on the fundamental come out about 6 dB stronger relative to the carrier on the harmonic and could mix with the 6.5 MHz sidebands).
- Simulation of (b) (`sim/harm_sim.c`, `sim/harm_run.sh`): DAC quantisation, squaring, I/Q imbalance, LO leak, a cubic term: same
  decoded picture as ideal doubling; only far-past-realistic stress changes anything, and even then it is not diagonal. The sim keeps
  the audio exactly line-locked, so it cannot make a diagonal (that needs a frequency slip).
- Re-measurement with real video in the dumps (`run11-moire-with-video.md`, 24 dumps): the 6.5 MHz audio line DOES scale with the
  ESP audio setting (off 3-8 dB, -45 dBc 10-14, -25 dBc 30-31, -15 dBc 39-43 dB over the floor), but the 2.92 MHz beat in the
  FM-demodulated video does NOT (within +-1 dB for audio off/-45/-25/-15). So at the FM-demod level the beat is not made by the
  audio. NOT tested: whether the decoder turns the visible 6.5 MHz line into stripes (aliasing), the remaining candidate. The
  synthetic-video replay also shows diagonal hatching with no audio at all, so stripes can come from receiver noise/spurs too.
- Verdict: cause of the moire is UNPROVEN. No decoder notch was written. A real analog VTX with audio would settle it at once.
- Practical consequence: until a decoder notch exists, run the test transmitter with audio off (`bars audio 0`) for the cleanest
  picture; a real VTX with audio may or may not show this moire.
- Transmitter-side finding from the same measurement: the audio sideband reads -30.5 dBc on the goggles = -25 dBc minus about 5 dB
  of the radio's channel-filter edge, as designed. No transmitter LO leak or image above about -35 dBc.
