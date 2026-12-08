#!/usr/bin/env python3
"""fix13 live step 1b (no swap): gate-scan 4000 with bars ON, then with bars OFF. ESP ends stopped, gain 0."""
import subprocess, time, sys
sys.path.insert(0, __import__('os').path.dirname(__import__('os').path.abspath(__file__)))
from run11_espctl import Esp
def sh(c): return subprocess.run(['adb','shell',c],capture_output=True,text=True).stdout
def cmd(c): sh("echo '%s' >> /data/local/tmp/odji/analog.cmd" % c); time.sleep(1)
def scan(tag):
    sh('rm -f /data/local/tmp/odji/gatecycle.txt'); cmd('gate-scan 4000'); time.sleep(14)
    subprocess.run('adb pull /data/local/tmp/odji/gatecycle.txt notes/gatecycle_%s.txt' % tag, shell=True, capture_output=True)
    print(tag, ''.join(l for l in open('notes/gatecycle_%s.txt' % tag) if l.startswith('# cycle') or l.startswith('# period')))
e = Esp()
try:
    for c in ('bars stop','bars h2','bars offset 0','bars audio 1 -25','bars amp 100','bars gain 0','bars gain 17','bars start'): e.cmd(c, 4)
    time.sleep(5); scan('bars_on')
    for c in ('bars stop','bars gain 0'): e.cmd(c, 4)
    time.sleep(3); scan('bars_off')
finally:
    for c in ('bars stop','bars gain 0'): e.cmd(c, 4)
