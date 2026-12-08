#!/usr/bin/env python3
"""Does a burst of fix14 r32 lines push the daemon into the slow state (period ~600 ms, signal_db stuck -31)?
ESP bars on: measure; re-swap fix14 std+gate0+antenna; measure; flood 60 r32; measure x2. ESP ends stopped gain 0."""
import subprocess, time, sys, re
sys.path.insert(0, 'tools')
from run11_espctl import Esp
P = '/data/local/tmp/odji/'
def sh(c): return subprocess.run(['adb', 'shell', c], capture_output=True, text=True).stdout
def cmd(c): sh("echo '%s' >> %sanalog.cmd" % (c, P)); time.sleep(1.5)
def stat():
    s = sh('cat %sanalog.status %stiming.txt; od -An -tu4 -j12 -N4 %ssdr-canvas.bin' % (P, P, P))
    d = dict(re.findall(r'(\w+)=(-?\d+)', s))
    return time.time(), int(d.get('demod_radio_frames', 0)), int(s.split()[-1]), int(d.get('signal_db', 0)), int(d.get('period', 0))
def measure(tag, secs=12):
    a = stat(); time.sleep(secs); b = stat(); dt = b[0] - a[0]
    print('%-12s seq/s %.2f demod/s %.2f sig %d period_ms %d' % (tag, (b[2]-a[2])/dt, (b[1]-a[1])/dt, b[3], b[4]//1000), flush=True)
e = Esp()
try:
    for c in ('bars stop', 'bars h2', 'bars offset 0', 'bars audio 1 -25', 'bars amp 100', 'bars gain 0', 'bars gain 17', 'bars start'): e.cmd(c, 4)
    time.sleep(4); measure('as-found')
    subprocess.run('bash tools/swap_daemon.sh --onradio fix14 > swap14c.log 2>&1', shell=True)
    for c in ('set-demod radio', 'set-presend 1', 'set-sleep 0', 'set-window 30', 'set-workers 2', 'set-gate 0'): cmd(c)
    time.sleep(5); ant = int(sh('od -An -tu4 -j28 -N4 %ssdr-canvas.bin' % P).split()[0]) or 1
    cmd('set-antenna %d' % ant); time.sleep(3)
    measure('fresh'); measure('fresh2')
    sh("i=0; while [ $i -lt 60 ]; do echo 'r32 0x71248f7c 1' >> %sanalog.cmd; sleep 0.05; i=$((i+1)); done" % P)
    measure('after-flood'); measure('after-flood2')
finally:
    for c in ('bars stop', 'bars gain 0'): e.cmd(c, 4)
    print('ESP stopped gain 0')
