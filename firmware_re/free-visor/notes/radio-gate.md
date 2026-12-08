# The radio's on/off listen cycle ("gate"): findings and plan (2026-12-08)

Status of this note: measurements are from one Goggles 3 (firmware 01.00.1600, standard daemon, 5584 MHz, ESP32 test
transmitter). Everything marked "measured" was run live on the goggles; "argued" was worked out from existing logs only.

## Measured: the receiver listens in a 507 ms cycle (fix 13 `gate-scan`)
- `gate-scan N` sends back-to-back 1 ms probe captures (the same call the stock firmware uses for its own gate probe) and
  logs the signal level of each. Data: `gatecycle_bars_on.txt`, `gatecycle_bars_off.txt`, `gatecycle_live1.txt`.
- Cycle period 507 ms, very steady (506.9 ms, min/max within 503-511 ms). Per cycle three equal parts of about 169 ms:
  dead (level near the noise floor), weak, strong. The receiver is "listening well" for about one third of the time only,
  and the weak third still carries some signal, so useful video is available for roughly 338 ms of each 507 ms.
- The older "about 51 ms on / 60 ms off" figure in `research/radio-rx-gating.md` (taken from another firmware) does NOT
  fit this unit.
- The decoder already takes everything the radio hands over; the snow shown on a miss is a fake overlay
  (`apply_holdover_snow` in the daemon), not part of the signal.
- Why it matters: the radio delivers one 16 ms window per request and the request-to-header gap (about 40 ms) is the radio
  front end's own schedule. With `set-gate 0` (fix 12) the radio returns partial windows instead of waiting for the
  receiver to become active: more refreshes per second, but less video per second and worse lock (notes/fix12.md). So host
  tricks cannot beat this; the next lever is on the radio side, keeping the receiver active continuously.

## Measured: "the thirds are not the two antennas taking turns"
`SCAN_CH` probes read both antennas in the same 1 ms window. In every third both antennas move together (dead third:
both at the floor; weak third: antenna 2 about 17.6 dB below the strong third and antenna 3 at the floor). So the thirds are
not antenna switching.

## Argued, not yet measured: the thirds are receiver gain states
Earlier work with the goggles as a signal analyser (`goggles-as-analyser.md`) found three receiver gain states for one and
the same input, at about 6 / 230 / 1800 counts rms. The gate-scan thirds, converted to the same unit, are 6.9 / 253 / 1924
counts: the same three levels. So the "dead third" may just be the lowest gain step and not "radio off". Next safe test:
capture raw I/Q during a dead third and look for the carrier at a low level (gain) versus pure noise (radio elsewhere).

## Public lead (credit): Cloud-121/DJI-Googles-3-RE-ANALOG
https://github.com/Cloud-121/DJI-Googles-3-RE-ANALOG (no licence file; same firmware 01.00.1600). It reports stopping the
firmware's idle-search gate with a small code patch plus a runtime flag, giving continuous frames, and its reported gate
(about 525 ms off) is close to our 507 ms cycle, so the lead fits our unit. We use it as an idea only: nothing is copied
here, and its patch words are not reproduced in this repo. If you want to try it, read the original and ask its author.
Our own checks of it:
- Applying a one-call patch at start-up (a no-op over the retune call inside the idle-search function) was verified by
  read-back, and the radio booted and ran normally, but the gate-scan cycle stayed the same: 506.9 ms / off 169.9 ms
  patched against 507.1 / 169.7 and 507.5 / 168.2 on the same boots unpatched. So that one call alone does not remove our
  gate (measured).
- Returning at the entry of the idle-search function makes the radio die (the hooked AP enumerates, then the radio's USB
  device disappears after the stock agent starts). Normal bring-up restores it without a power cycle. So the function is
  live and needed (measured).
- A runtime flip of the scan-slot flag words with fix 14 `w32` (flag cleared, read-back verified) changed nothing visible:
  baseline 21.85 seq/s / 9.32 locked per s, flag cleared 22.39 / 10.01, restored 21.93 / 9.55 (noise level;
  `peek_slot_live1.txt`).
- The lead's own notes show no dead window for either of its test cases, so its test may not show that the patch removed
  a gate; and one of its flag bytes needs a write that a plain 32-bit write of 1 would miss. Treat it as unproven.
The two start-up patch tests are published as patches in `../decoder/gate-tests/` (labelled "tested, did not help"; the
entry one kills the radio until the next normal bring-up). Runner: `../tools/live_gatepatch.py`. Gate-scan logs:
`gatepatch/baseline1_gatecycle.txt`, `gatepatch/baseline2_gatecycle.txt`, `gatepatch/hold_gatecycle.txt` (patched).

## Plan, safest first (written before the later tests below)
1. Runtime changes of scan-slot words through the hook (fix 14 `r32`/`w32`, data memory only). Done once: no effect.
2. Dump the plaintext radio firmware code from the goggles you own and read the gate logic (not published: it is DJI
   code). The write-up of what it turns out to do belongs here.
3. If a patch is found that keeps the receiver active, apply it at bring-up and re-run `gate-scan 4000`; the cycle should
   disappear from the log (compare with 507 / 169 ms).
4. Try the raw I/Q test for the dead third (gain-state hypothesis above).

## Ruled out
- The upstream OpenDJI raw I/Q stream is not gapless (the radio ring fills at 122.88 MB/s while USB moves about 25.5 MB/s,
  so it skips silently) and does not touch the gate (`research/upstream-raw-stream.md`).
- A second shared-RAM buffer for double buffering: no free space was found (`research/radio-side-speed.md`).

## Later the same night (about 01:20 to 02:50), all on the one test unit

### Gain bytes in radio memory are static and do nothing (measured)
- The words at `0x712861bc..0x712861c4` (link-context gain bytes; offsets taken from the SlayMedia OpenDJI fork
  `b85cd33`, marked unverified there) read `0x00080007 0x00060005 0x00080007` and never changed in 240 samples over about
  18 s, transmitter off and on (`../tools/live_gain_probe.py`).
- Stepping all values by -4 and then +6 with fix 14 `w32` (restored, read back) left the three signal levels
  (about -87 / -56 / -35 dB) and the decode rates unchanged (`gain_step.txt`, `../tools/live_gain_step.py`). Not tested:
  whether they take effect only at a retune.

### All four receive chains go dead together (measured)
- Daemon stopped, fresh bring-up, 40 alternating raw captures on antenna mask `0x03` and `0x0c` with the test transmitter
  on: both pairs show the same three states at the same moments (strong about 1850 rms, weak 140-250, dead about 5).
  So the dead third is not the radio listening on the other antennas, and it runs with our daemon stopped, so it belongs
  to the stock radio firmware (`ant01_check.txt`, `../tools/live_ant01_check.py`).
- After the daemon has run, the bare `s2_usb3_ctl` fails with bulk IN errors until a new bring-up.
- That level of about 5 rms looks like a blanked receiver (own transmit slot or gain at zero) rather than a hop to an
  empty channel. Reasoning only, not checked.

### A retune does not end the dead third (measured)
Same set-up, mask `0x0c` (`poke_test.txt`, `../tools/live_poke_test.py`):

| after every capture | dead share | P(dead after dead) | dead run lengths |
|---|---|---|---|
| nothing (baseline) | 33% | 0.75 | 157-175 ms |
| same-channel tune | 31% | 0.74 | 134-191 ms |
| tune away and back (about 300 ms per pair) | 32% | - | - |

The cycle runs free of what the host asks for.

### Fixing the antenna speeds up the picture (measured once)
With fix 14, `set-gate 0` and the antenna fixed to the one diversity had picked (`set-antenna N`, which stops the
per-pass diversity probe) the daemon produced 20.2 canvas updates per second with colour bars on air, against 11.6 for
the previous fix 11 standard. This is the new standard in `../tools/swap_daemon.sh`. The comparison changes three things
at once (build, gate setting, antenna), and canvas updates are not the same as locked frames.

### Known glitch: "slow state" (seen several times, cause open)
- The picture drops to about 2 updates per second, `signal_db` sticks near -31 and `demod_radio_frames` in
  `analog.status` stops counting.
- Seen with the transmitter on, about 6 minutes after a fresh start, so it is not only an idle effect. A burst of 60
  `r32` reads on a fresh daemon did not trigger it (`../tools/live_r32_flood_check.py`).
- Running `../tools/swap_daemon.sh` again clears it. That is a restart (BANDAID), not a fix.

### Public look-around (about 02:30)
Nothing public was found that stops the dead third on this hardware. The Cloud-121 project's own newer notes step back
from its gate fix (reported as not reproducible on their build). Another public fork's "gain lock" rewrites the same
gain bytes that had no effect here. Search result only, not a proof that nothing exists.
