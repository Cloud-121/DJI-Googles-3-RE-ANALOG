#!/usr/bin/env python3
"""Gain-step test (fix14 w32, L1C DTCM RAM only, restored in finally): the link-ctx bytes 0x712861ac+0x10..0x1b
read 00 00 08 00 | 05 00 06 00 | 07 .. (static, ESP on or off, gain_probe1). Step those four u16 values together
and watch analog.status signal_db (sampled 5/s, shows the gate thirds) + canvas seq/s + locked/s.
ESP bars gain 17 on; ends stopped gain 0."""
import subprocess, time, sys, re, statistics as st
sys.path.insert(0, 'tools')
from run11_espctl import Esp
P = '/data/local/tmp/odji/'
W = (0x712861bc, 0x712861c0, 0x712861c4)
def sh(c): return subprocess.run(['adb', 'shell', c], capture_output=True, text=True).stdout
def cmd(c): sh("echo '%s' >> %sanalog.cmd" % (c, P)); time.sleep(1.5)
def rd():
    sh(': > %speek.txt' % P); cmd('r32 0x712861bc 3'); out = sh('cat %speek.txt' % P)
    return {int(a, 16): int(v, 16) for a, v in re.findall(r'r32 (0x[0-9a-f]+) (0x[0-9a-f]+)', out, re.I)}
def stat():
    s = sh('cat %sanalog.status; od -An -tu4 -j12 -N4 %ssdr-canvas.bin' % (P, P))
    d = dict(re.findall(r'(\w+)=(-?\d+)', s))
    return time.time(), int(d.get('demod_radio_locked', 0)), int(s.split()[-1]), int(d.get('signal_db', 0))
def measure(tag, secs=12):
    a = stat(); sig = []; t0 = time.time()
    while time.time() - t0 < secs: sig.append(stat()[3]); time.sleep(0.15)
    b = stat(); dt = b[0] - a[0]
    hist = sorted(set(sig))
    print('%-10s seq/s %.2f locked/s %.2f  signal_db min %d med %d max %d  levels %s' % (tag, (b[2]-a[2])/dt,
          (b[1]-a[1])/dt, min(sig), st.median(sig), max(sig), hist[:12]), flush=True)
def setall(orig, delta):
    for a in W:
        v = orig[a]; lo, hi = v & 0xffff, v >> 16
        f = lambda x: max(0, min(0x3f, x + delta)) if x else 0
        cmd('w32 0x%08x 0x%08x' % (a, (f(hi) << 16) | f(lo)))
    print('  now', {hex(k): hex(v) for k, v in rd().items()}, flush=True)
e = Esp(); orig = None
try:
    for c in ('bars stop', 'bars h2', 'bars offset 0', 'bars audio 1 -25', 'bars amp 100', 'bars gain 0', 'bars gain 17', 'bars start'): e.cmd(c, 4)
    time.sleep(6)
    s0 = sh('od -An -tu4 -j28 -N4 %ssdr-canvas.bin' % P).split(); ant = int(s0[0]) if s0 else 1
    cmd('set-antenna %d' % (ant or 1)); time.sleep(3)
    orig = rd(); print('orig', {hex(k): hex(v) for k, v in orig.items()}, flush=True)
    measure('baseline')
    setall(orig, -4); measure('minus4')
    setall(orig, +6); measure('plus6')
    setall(orig, 0); measure('restored')
finally:
    if orig:
        for a in W: cmd('w32 0x%08x 0x%08x' % (a, orig[a]))
        print('final', {hex(k): hex(v) for k, v in rd().items()})
    for c in ('bars stop', 'bars gain 0'): e.cmd(c, 4)
    sh('cp %speek.txt %speek_gainstep.txt' % (P, P)); print('ESP stopped gain 0')
