#!/usr/bin/env python3
"""Bars on air 300 s with the current daemon (no swap), report daemon seq/s; ESP ends stopped at gain 0."""
import subprocess, time
from run11_espctl import Esp
def seq():
    o = subprocess.run(['adb','shell','od -An -tu4 -j12 -N4 /data/local/tmp/odji/sdr-canvas.bin'],capture_output=True,text=True).stdout.split()
    return int(o[0]) if o else 0
e = Esp()
try:
    for c in ('bars stop','bars h2','bars offset 0','bars audio 1 -25','bars amp 100','bars gain 0','bars gain 17','bars start'):
        e.cmd(c, 4)
    time.sleep(3); s0, t0 = seq(), time.time(); time.sleep(297)
    print('RESULT daemon %.2f seq/s' % ((seq()-s0)/(time.time()-t0)))
finally:
    for c in ('bars stop','bars gain 0'):
        e.cmd(c, 4)
