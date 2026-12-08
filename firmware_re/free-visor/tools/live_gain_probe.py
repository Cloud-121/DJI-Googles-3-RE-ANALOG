#!/usr/bin/env python3
"""Read-only: sample the L1C link-ctx gain bytes (0x712861ac+0x11..0x18, +0x2f..0x30, offsets from the
SlayMedia OpenDJI fork b85cd33) every ~50 ms for N s, with and without the ESP bars on air.
Needs fix14 on the goggles. Writes nothing to the goggles radio. ESP ends stopped, gain 0."""
import subprocess, time, sys, re
sys.path.insert(0, 'tools')
from run11_espctl import Esp
P = '/data/local/tmp/odji/'
OUT = sys.argv[1] if len(sys.argv) > 1 else 'notes/gain_probe1.txt'
def sh(c): return subprocess.run(['adb', 'shell', c], capture_output=True, text=True).stdout
def burst(tag, secs=6):
    sh(': > %speek.txt' % P)
    sh("i=0; while [ $i -lt %d ]; do echo 'r32 0x712861ac 20' >> %sanalog.cmd; sleep 0.05; i=$((i+1)); done" % (secs * 20, P))
    time.sleep(2)
    out = sh('cat %speek.txt' % P)
    with open(OUT, 'a') as f: f.write('### %s\n%s\n' % (tag, out))
    print(tag, len(out.splitlines()), 'lines', flush=True)
open(OUT, 'w').close()
e = Esp()
try:
    for c in ('bars stop', 'bars gain 0'): e.cmd(c, 4)
    time.sleep(2); burst('esp-off')
    for c in ('bars h2', 'bars offset 0', 'bars audio 1 -25', 'bars amp 100', 'bars gain 17', 'bars start'): e.cmd(c, 4)
    time.sleep(5); burst('esp-on-gain17')
finally:
    for c in ('bars stop', 'bars gain 0'): e.cmd(c, 4)
    print('ESP stopped gain 0')
