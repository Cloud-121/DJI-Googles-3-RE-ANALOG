# TESTED, DID NOT HELP: two start-up patches against the radio's listen cycle

Do not use these for a better picture. They are published so nobody has to repeat them. Background: `../../notes/radio-gate.md`.
Each patch only adds a block to OpenDJI `sdr/s2_ap_bringup.py` (MIT, copyright LAP87, licence text in `../README.md`)
that edits radio firmware code in RAM at bring-up, after checking that the expected stock words are there and reading
them back. Firmware 01.00.1600 only. Nothing is flashed.

| patch | change | result on one Goggles 3 |
|---|---|---|
| `gatepatch-nop-retune-call.patch` | no-op over the one retune call at `0x7103012e` | no effect: cycle 506.9 ms / off 169.9 ms (unpatched 507.1 / 169.7) |
| `gatepatch-return-at-entry.patch` | function `0x710300D0` returns at entry | **radio dies** (its USB device disappears after the stock agent starts); a normal bring-up recovered it |

Apply to a copy, so the normal script stays untouched (apply `../onradio-hook.patch` first, as for the standard build):

```
cd OpenDJI
cp sdr/s2_ap_bringup.py sdr/s2_ap_bringup_hold.py
patch sdr/s2_ap_bringup_hold.py < /path/to/free-visor/decoder/gate-tests/gatepatch-nop-retune-call.patch
```

(`..._entry.py` for the second one.) Undo: run the normal `s2_ap_bringup.py`, or power cycle.
