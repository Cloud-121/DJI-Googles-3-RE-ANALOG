#!/usr/bin/env python3
"""Decoder rate of the running daemon with ESP bars on vs off (seq/s from sdr-canvas.bin). ESP ends stopped gain 0."""
import subprocess, struct, time, sys
sys.path.insert(0, __import__('os').path.dirname(__import__('os').path.abspath(__file__)))
from run11_espctl import Esp
def seq():
    b = subprocess.run(['adb','exec-out','head -c 32 /data/local/tmp/odji/sdr-canvas.bin'],capture_output=True).stdout
    return struct.unpack_from('<I',b,12)[0], b[28]
def rate(n=10):
    s0,_=seq(); t0=time.time(); time.sleep(n); s1,a=seq(); return (s1-s0)/(time.time()-t0), a
print('ESP off: %.1f seq/s' % rate()[0])
e=Esp()
try:
    for c in ('bars stop','bars h2','bars offset 0','bars audio 1 -25','bars amp 100','bars gain 0','bars gain 17','bars start'): e.cmd(c,4)
    time.sleep(3); r,a=rate(); print('ESP on, as is: %.1f seq/s ant %d' % (r,a))
    subprocess.run(['adb','shell','echo set-gate 0 >> /data/local/tmp/odji/analog.cmd; echo set-antenna %d >> /data/local/tmp/odji/analog.cmd' % a])
    time.sleep(3); print('ESP on, gate0+antenna: %.1f seq/s' % rate()[0])
finally:
    for c in ('bars stop','bars gain 0'): e.cmd(c,4)
    e.close(); print('ESP stopped gain 0')
