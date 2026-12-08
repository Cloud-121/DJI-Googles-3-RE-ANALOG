#!/usr/bin/env python3
"""Test: is the 'dead third' the radio listening on antennas 0/1? Daemon stopped (radio stays tuned
5584), ESP bars on gain 17, alternate short s2_usb3_ctl iq captures ant 0x03 (RXDFE0+1) and 0x0c (RXDFE2+3),
40 each, timestamped; rms per chain per capture. Then fix14 std restarted. ESP ends stopped gain 0. Receive-only."""
import subprocess, time, sys, os, numpy as np
sys.path.insert(0, 'tools')
from run11_espctl import Esp
D = '/data/local/tmp/odji/ac'; L = 'captures/ant01_raw'
def sh(c): return subprocess.run(['adb', 'shell', c], capture_output=True, text=True).stdout
e = Esp()
try:
    for c in ('bars stop', 'bars h2', 'bars offset 0', 'bars audio 1 -25', 'bars amp 100', 'bars gain 0', 'bars gain 17', 'bars start'): e.cmd(c, 4)
    time.sleep(4)
    sh('pkill -x s2_sdr_daemon; sleep 1; rm -rf %s; mkdir -p %s' % (D, D))
    # bare s2_usb3_ctl gets bulk IN -75/-71 after the daemon (its presend queue); a fresh bring-up with no daemon fixes it (2026-12-08)
    subprocess.run(['python3', 'sdr/s2_ap_bringup.py'], cwd=__import__('os').environ['OPENDJI'], capture_output=True, timeout=200)
    print(sh('C=/data/local/tmp/s2_usb3_ctl; $C ping | cut -c1-20; $C bw 4; $C tune 095e'))
    print(sh('cd %s; i=0; while [ $i -lt 40 ]; do for a in 3 c; do /data/local/tmp/s2_usb3_ctl iq %s/$i.$a.bin 0x1e000 0x00103100 $a ffff >/dev/null 2>&1 || echo fail$i$a; '
             'echo $i $a $(date +%%s.%%N) >> %s/t.txt; done; i=$((i+1)); done; ls | wc -l' % (D, D, D)).strip()[-300:])
    os.makedirs(L, exist_ok=True); subprocess.run(['adb', 'pull', D, L], capture_output=True)
finally:
    for c in ('bars stop', 'bars gain 0'): e.cmd(c, 4)
    print('ESP stopped gain 0')
    subprocess.run('bash tools/swap_daemon.sh > swap_std.log 2>&1; tail -1 swap_std.log', shell=True)
    sh("echo 'set-gate 0' >> /data/local/tmp/odji/analog.cmd")
rows = []
for ln in open(L + '/ac/t.txt'):
    i, a, t = ln.split(); f = '%s/ac/%s.%s.bin' % (L, i, a)
    if not os.path.exists(f): continue
    w = np.fromfile(f, '<i2').astype(float).reshape(-1, 4)  # word0 [I,Q], word1 [I,Q]
    r0 = np.sqrt((w[:, 0]**2 + w[:, 1]**2).mean()); r1 = np.sqrt((w[:, 2]**2 + w[:, 3]**2).mean())
    rows.append((float(t), a, r0, r1))
t0 = rows[0][0]
with open('notes/ant01_check.txt', 'w') as o:
    for t, a, r0, r1 in rows: o.write('%7.3f ant%s  w0 %8.1f  w1 %8.1f\n' % (t - t0, a, r0, r1))
print(open('notes/ant01_check.txt').read())
