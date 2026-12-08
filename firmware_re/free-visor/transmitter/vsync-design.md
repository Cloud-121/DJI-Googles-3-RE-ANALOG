# Standard vertical interval (bars_gen VI mode)

Source: notes/sim-findings.md (recommendation, sim mode 4).
Changes: bars_gen.c (video_x BARS_MODE_VI; dev_pp_mhz 6.0 provisional; burst_ire stays 40, already standard),
bars_gen.h (BARS_MODE_VI = 3), main.c (FIELD_BARS_LOOPS 128, FIELD_VS_LOOPS 3, bank 1 filled with VI).
BARS_MODE_VSYNC is kept in the generator but no longer used by `bars fields`.
Note: real-vtx-params.md does not exist yet; the comment only points at it.

Sim (sim.c modes table edited so bank 4 = VI; the sim's own files untouched):
gcc -O2 -I. -o sim sim.c .../OpenDJI/sdr/fm_cvbs_demod.c -lm ; ./sim pat=0:128,4:3
- new, default (burst 40, dev 6): NTSC, hsync_locked=1, H=1554 V=6 H/V=259.0, clr_frac 0.97
- new, burst 80: same lock, amp2 4x higher (0.062 vs 0.016)
- new + 1.5 us restart gap: still locked, H/V 258.0
- old 2-bank (129+2): locked, H/V 257.2
(H/V ~259 not 262 because the first/last partial field is counted; 6 fields only.)
Build: west build -d ../build-weact OK. Not flashed.
Revert: git revert the commit.

Reused/Adapted/New: Reused sim.c + generator VI code from sim-findings (adapted: modes table, mode name); New none.
