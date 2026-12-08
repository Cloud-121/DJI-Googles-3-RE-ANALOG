# On-radio FM demod (CMD_FM_DEMOD = 16) - STATUS: PROVEN LIVE for fix 9 (10.37 seq/s vs raw 6.00, 88% radio frames locked, colour locked). The text below is the pre-run design/review; the live plan section is historical.

Patch: `../decoder/onradio-hook.patch` (apply to OpenDJI port1600-level tree, i.e. upstream + PR #4/#5/#6/#11).
Built hook blob = sdr/s2_ap_hook_g3.bin built from the patched tree (`../decoder/onradio-hook.patch`) with the sdr/build.sh recipe, copied to `sdr/s2_ap_hook_g3.onradio.bin` (5319 B, sha256 1474af3c78992ad6cc75171d50a88d7d4026d6ac7c5df51335b05ae1e7737cb9; rebuilt byte-identical from the patch). Branch on OpenDJI base: local only.
Our hook is NOT upstream's: ours is the PR #11 "v2" hook (port1600 commit 99b2c74), different from SlayMedia's file, so their diff does not apply; I rewrote the command on ours. G3 profile = -DTARGET_G3_1400 (addresses 0x71202780 / 0x71203634); unchanged.

## Review of SlayMedia 6e7d941 / 7f7c9fd (s2_ap_hook.c at 7f7c9fd; never run on hardware)
1. Slot choice :651-662 - takes word0 for ant 0x04 and word1 for 0x08. Our daemon (fix6) found the populated slot can be either and picks it by rms. Wrong slot = noise.
2. Level mismatch :694-700 + fm_cvbs_demod.c bb8: M7 writes 100*sin(dphi) (127 = 1.27 rad); daemon bb8 divides by 127/0.8 (127 = 0.8 rad), i.e. picture level x0.63 off the float path whose thresholds (0.145*span, 0.35 clamps) are in radians. sin() not angle (8% bend at 0.7 rad). Output also depends on |p||c| in the stream variant (unnormalised cross, :845) so level follows signal strength.
3. decim=2 (:651, default 2): output 7.68 MS/s but daemon fm_cvbs_init is 15.36 MHz; plain 2-sample average = no anti-alias filter. Only decim=1 matches fix6.
4. No DC removal (fix6 subtracts per-window mean) :675.
5. Ring wrap ignored :666-670: data sent in memory order, but a wrapped capture is time-ordered tail-then-head (fix6 calc_wrap_off). No seam handling.
6. Stale prev sample g_fm_prev_i/q :163,675,717: first sample of a new window is differenced against the previous window = one garbage sample, no discontinuity.
7. 5.4 ms start-up blanking (g_skip_pairs 82944) not done on the M7 although skipping saves a third of reads and bytes.
8. CMD_FM_DEMOD_STREAM :731-872 cannot work as claimed ("real time, 7.68 MB/s"): needs 15.36 M uncached reads/s, but OpenDJI's own finding (rxdfe-and-iq-streaming.md:82) measured M7 AXI reads at ~4-6 M/s (IQ_STREAM_I8 8.23 MB/s). The ring overruns and the code silently jumps ahead (:798) = gapped video. Plus fm_shift picked once from 256 samples. NOT ported.
9. No RF rms returned: daemon cannot tell RF mute (rms<50) from weak signal, and cannot do the rms>=80 gate.
10. No IQ_FLAG_WAIT_ACTIVE pass-through (a3 reserved, :651 passes 0xffff) - fix6 uses the 60 ms mute-window gate when locked.
11. Overflow: sum_cross int32 can overflow at full scale :691; `es>3` gate gives silent 0 output on weak signal.
12. Compute loop has no yield; fine only because usb_send_all yields per chunk (we send 32 KB chunks).
Old capture commands: unchanged in the original and in my port (new case 16 only; default case still 0xdead0001). Writes outside our RAM: none in either (only g_stream_buf; the capture uses the same DMA registers as CMD_IQ_CAPTURE). Watchdog: no sleeps in the compute loop; chunked sends give the scheduler air; M7 time per window ARGUED 25-40 ms.

## What the port does (sdr/s2_fm_disc.h + run_fm_demod_cmd in s2_ap_hook.c)
Request a0=cap_bytes(0=0x1e0000) a1=ant_mask(4/8) a2=skip_pairs(82944) a3=sf_arg (0xffff or 0x8000ffff).
Reply: odji_rsp{magic,16,st as IQ_CAPTURE, len=16+nA+nB}; payload = info(u32 rms2_x10, rms3_x10, slot, nA) + seg A + seg B (B only if wrapped). Daemon: fm_cvbs_discontinuity() between A and B.
Math: Q15 polynomial atan2 (fast_atan2f's), 64 counts/rad, DC removed, slot auto-picked by rms, rms<80 => info only. Host test (local data) max error 0.0081 rad (half a count) over +-1.98 rad, FM tone test 0.0085 rad. Not run on the M7.

## DONE / NOT DONE (updated for fix9)
Done: review, hook port + build (g3 and generic), host test of the discriminator.
fix9 DONE (offline): sim/s2_sdr_daemon_fix9.c = fix8 (threaded demod) + opt-in radio path; demod sim/fm_cvbs_demod_fix9.{c,h} = fix5 + fm_cvbs_process_bb8 (float df = int8/64 * sign(invert_fm); nothing else touched). Build: (local data) (fix8 recipe, same flags; fix8 rebuilt byte-identical sha ec327690..., fix9 sha a0be6f67..., fix9t 0bc4aee5...).
 - analog.cmd: `set-demod radio` switches on, `set-demod arm` back to raw (also clears the fallback flag). Default = raw, code path unchanged (radio branches gated by g_radio_demod==0; CMD_IQ_CAPTURE call, process_iq_frame args and spectrum re-run are the same expressions as fix8).
 - Radio path only when ever_had_cvbs && in holdover window (first lock always via raw I/Q). It sends CMD_FM_DEMOD(0x1e0000, amask, g_skip_pairs, sf_arg); worker parses info {rms2_x10, rms3_x10, slot, nA}, calls fm_cvbs_discontinuity() before seg A and between A and B, lock = hsync gain >= 20, rms_x10 = info[slot], no spectrum re-run in radio mode (canvas shows stale spectrum while radio is on - expected).
 - Fallback (never silent): s2_cmd error/timeout/wrong cmd echo, or malformed reply (len<16, slot>1, nA>len-16) -> g_radio_demod=0, stderr line "fix9: CMD_FM_DEMOD ... falling back" (sdr-daemon.log) and analog.status gets `demod=raw-FALLBACK` + `demod_fallback_reason=cmd-error-or-timeout|bad-reply`. analog.status always has `demod=raw|radio`, `demod_radio_frames=N`, `demod_radio_locked=N` (locked/frames = how well the int8 path locks). After a cmd error the existing code reopens the USB handle.
 - Host test (sim/onradio_hosttest.c, scratch/onradio/ht): real dumps in (local data) run through the float path vs the hook's integer discriminator (s2_fm_disc.h) + process_bb8: hsync gain identical in all 12 dumps tried; baseband correlation 0.98-0.9998, rms error 0.0045 rad on strong dumps (0.02-0.04 on weak ones, 0.1-0.27 on noise-only dumps where steps clip at +-1.98 rad). NOT achieved: a LOCKED host comparison. Those old dumps give hsync gain 0-10 even on the float path with the current demod (they decoded only with older fix3/fix4 variants), and sim ideal.bin is a constant carrier. So level/lock equivalence on a real picture is unproven: the live test must show demod_radio_locked close to demod_radio_frames.
 - Old hook + fix9 radio: command 16 unknown to old hook -> fallback path (reply timeout 3 s). Use `--onradio` bringup first.
 - Bringup: OpenDJI branch onradio-demod commit f49cbcf: `python3 sdr/s2_ap_bringup.py --onradio` (or env ODJI_HOOK=onradio) pushes sdr/s2_ap_hook_g3.onradio.bin (sha 1474af3c...). No flag = sdr/s2_ap_hook_g3.bin, which I restored to the OLD blob (sha 2288519d..., 4255 B; the tree had the new blob there because build.sh overwrote it; backup of that file: sdr/s2_ap_hook_g3.bin.bak-2026-12-07; revert: cp it back). Re-running sdr/build.sh overwrites s2_ap_hook_g3.bin with the new-source blob again - copy it to .onradio.bin and restore the old one. tools/swap_daemon.sh: `swap_daemon.sh --onradio fix9` (flag first); without the flag identical to before (backup tools/swap_daemon.sh.bak-2026-12-07).
 - Daemon file must be on the goggles first: adb push bin/s2_sdr_daemon.fix9 (or fix9t, timing in odji/timing.txt) /data/local/tmp/ ; swap_daemon.sh copies /data/local/tmp/s2_sdr_daemon.fixN.

## Expected picture rate (ARGUED)
Now 270 ms/window (USB 181, demod 52, render 20, gap 17). Radio mode: capture 16 + M7 demod 25-40 (163k uncached reads at 125-165 ns) + USB of ~163 KB (~8 ms) = ~55-65 ms instead of 181, rest unchanged minus the atan2 share of the daemon demod (-10 ms): ~150-160 ms = 6-6.5 windows/s (vs 3.8-4.0), range 5-8/s. If the M7 read is slower than 250 ns it falls to ~4.5/s.

## Live test plan (goggles, person present; undo = power-cycle the goggles, the hook is RAM-only)
0. Baseline: swap_daemon.sh fix8 (old blob), bars on air; note seq rate (rate20.sh) and picture.
1. Regression of raw default in fix9: adb push bin/s2_sdr_daemon.fix9 to /data/local/tmp/, `swap_daemon.sh fix9` (NO --onradio), same rate20.sh: expect fix8 numbers (cap ~105-181 ms/window) and analog.status demod=raw.
2. Safe first step, one shot, no daemon: stop the daemon, `swap_daemon.sh --onradio fix9` is NOT needed yet; run bringup with --onradio only, then host python over the usb path (as s2_iq_probe.py): CMD_PING, then CMD_IQ_CAPTURE(0x103100,0x1e0000,0x04,0xffff) save raw; immediately CMD_FM_DEMOD(0x1e0000,0x04,82944,0xffff) save. Expect reply magic 0x494a444f, cmd 16, len = 16+~163k..., info slot 0/1, rms_x10 same as the raw dump's slot rms (+-10%). Compare float atan2 of raw dump (same DC removal, same skip) vs int8/64: corr > 0.99, rms err < 0.03 rad on bars (different instants: compare line-sync positions/histogram). Time it: M7 time = reply latency minus 16 ms; expect 25-60 ms; if > 100 ms stop (M7 read speed problem).
3. Only if 2 is sane: `swap_daemon.sh --onradio fix9`, wait for lock on raw, then `adb shell 'echo "set-demod radio" >> /data/local/tmp/odji/analog.cmd'`. Watch odji/analog.status: demod=radio, demod_radio_locked/demod_radio_frames (want > 90%), link=1, seq rate for 10 s vs raw (fix6 bars: 40 seq in 10 s). Picture level/colours vs raw. Back to raw: `set-demod arm`. If it shows demod=raw-FALLBACK read demod_fallback_reason and sdr-daemon.log.
3b. Use fix9t for cap/wait/job/period (timing.txt) to see whether the radio cap time (M7 demod + 163 KB read) is below the raw 1.97 MB read.
4. Any hang/no enumeration: power-cycle goggles, then use toolya adb again (see root-on-1600.md).

Biggest risk: M7 read speed (uncached AXI) makes the demod slower than the USB it saves; second: unproven M7 behaviour for 30-40 ms without yielding to the stock AP tasks.

