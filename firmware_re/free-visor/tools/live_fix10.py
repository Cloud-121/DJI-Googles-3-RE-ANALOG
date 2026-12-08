#!/usr/bin/env python3
"""fix10 live: swap --onradio fix10, radio demod, bars on; 4 steps x 25 s (presend0/sleep5, sleep0, presend1, window15).
Prints RESULT/TIMING/STATUS per step. ESP ends stopped at gain 0. Undo: tools/swap_daemon.sh (no args = fix9 standard)."""
import subprocess, time
from run11_espctl import Esp
D = '/data/local/tmp/odji/'
def sh(c): return subprocess.run(['adb', 'shell', c], capture_output=True, text=True, timeout=20).stdout.strip()
def seq():
    o = sh('od -An -tu4 -j12 -N4 %ssdr-canvas.bin' % D).split(); return int(o[0]) if o else 0
def cmd(c): sh('echo "%s" >> %sanalog.cmd' % (c, D)); time.sleep(1.5)
subprocess.run(['adb', 'push', '../bin/s2_sdr_daemon.fix10', '/data/local/tmp/s2_sdr_daemon.fix10'], capture_output=True)
for t in (1, 2):
    r = subprocess.run(['./swap_daemon.sh', '--onradio', 'fix10'], capture_output=True, text=True)
    if '5988a34d' in r.stdout: break
    print('swap try', t, 'failed:', (r.stdout + r.stderr)[-300:])
else: raise SystemExit('swap failed twice')
cmd('set-demod radio')
e = Esp()
try:
    for c in ('bars stop', 'bars h2', 'bars offset 0', 'bars audio 1 -25', 'bars amp 100', 'bars gain 0'): e.cmd(c, 4)
    e.cmd('bars gain 17', 3); e.cmd('bars start', 4); time.sleep(3)
    for name, cs in (('base', ['set-presend 0', 'set-sleep 5']), ('sleep0', ['set-sleep 0']),
                     ('presend', ['set-presend 1']), ('win15', ['set-window 15'])):
        for c in cs: cmd(c)
        time.sleep(3); a, t0 = seq(), time.time(); time.sleep(22)
        print('RESULT %s %.2f seq/s' % (name, (seq() - a) / (time.time() - t0)))
        print('TIMING', sh('cat %stiming.txt' % D))
        st = sh('cat %sanalog.status' % D).split()
        print('STATUS', ' '.join(x for x in st if x.split('=')[0] in ('link', 'color_locked', 'demod', 'demod_radio_frames', 'demod_radio_locked')))
finally:
    e.cmd('bars stop', 4); e.cmd('bars gain 0', 4)
    cmd('set-window 30')
    print('LOG', sh('tail -5 %ssdr-daemon.log' % D))
