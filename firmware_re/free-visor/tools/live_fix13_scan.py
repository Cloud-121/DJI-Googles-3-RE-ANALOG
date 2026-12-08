#!/usr/bin/env python3
"""fix13 live step 1: swap in fix13 (standard settings + gate 0), bars on air, gate-scan 1500, pull gatecycle.txt. ESP ends stopped, gain 0."""
import subprocess, time, sys
sys.path.insert(0, __import__('os').path.dirname(__import__('os').path.abspath(__file__)))
from run11_espctl import Esp
def sh(c): return subprocess.run(['adb','shell',c],capture_output=True,text=True).stdout
def cmd(c): sh("echo '%s' >> /data/local/tmp/odji/analog.cmd" % c); time.sleep(1)
subprocess.run(['bash','tools/swap_daemon.sh','--onradio','fix13'],check=True)
for c in ('set-demod radio','set-presend 1','set-sleep 0','set-window 30','set-workers 2','set-gate 0'): cmd(c)
print('SHA', sh('sha256sum /data/local/tmp/s2_sdr_daemon').split()[0][:8])
e = Esp()
try:
    for c in ('bars stop','bars h2','bars offset 0','bars audio 1 -25','bars amp 100','bars gain 0','bars gain 17','bars start'): e.cmd(c, 4)
    time.sleep(8)
    sh('rm -f /data/local/tmp/odji/gatecycle.txt'); cmd('gate-scan 1500'); time.sleep(10)
    print(sh('head -c 3000 /data/local/tmp/odji/gatecycle.txt'))
    sh('cat /data/local/tmp/odji/gatecycle.txt > /dev/null')
    subprocess.run('adb pull /data/local/tmp/odji/gatecycle.txt notes/gatecycle_live1.txt', shell=True)
    print(sh('tail -n 3 /data/local/tmp/odji/sdr-daemon.log'))
finally:
    for c in ('bars stop','bars gain 0'): e.cmd(c, 4)
