#!/usr/bin/env python3
"""fix14 live: swap in fix14 (std + gate 0), bars on, fixed antenna (no diversity probes = no slot rewrites),
peek scan slots + Cloud-121 flag words, A/B: baseline / slot1 flag cleared / slot1 bw=4 / restored.
Metric per 20 s: canvas seq/s, demod_radio_frames/s, locked/s. ESP ends stopped, gain 0. Slots restored at end."""
import subprocess, time, struct, sys, re
sys.path.insert(0, 'tools')
from run11_espctl import Esp
P = '/data/local/tmp/odji/'
def sh(c): return subprocess.run(['adb','shell',c],capture_output=True,text=True).stdout
def cmd(c): sh("echo '%s' >> %sanalog.cmd" % (c, P)); time.sleep(1.5)
def stat():
    s = sh('cat %sanalog.status; od -An -tu4 -j12 -N4 %ssdr-canvas.bin; od -An -tu4 -j28 -N4 %ssdr-canvas.bin' % (P, P, P))
    d = dict(re.findall(r'(\w+)=(-?\d+)', s)); nums = s.split()[-2:]
    return time.time(), int(d.get('demod_radio_frames', 0)), int(d.get('demod_radio_locked', 0)), int(nums[0]), int(nums[1])
def measure(tag, secs=20):
    a = stat(); time.sleep(secs); b = stat(); dt = b[0] - a[0]
    print('%-14s seq/s %.2f  frames/s %.2f  locked/s %.2f  ant %d' % (tag, (b[3]-a[3])/dt, (b[1]-a[1])/dt, (b[2]-a[2])/dt, b[4]), flush=True)
def peek(tag):
    sh(': > %speek.txt' % P)
    for c in ('r32 0x71286ab0 8', 'r32 0x71251164 1', 'r32 0x71251184 1'): cmd(c)
    out = sh('cat %speek.txt' % P); print('--', tag); print(out.strip(), flush=True)
    return {int(a, 16): int(v, 16) for a, v in re.findall(r'r32 (0x[0-9a-fA-F]+) (0x[0-9a-fA-F]+)', out)}
subprocess.run(['bash','tools/swap_daemon.sh','--onradio','fix14'], check=True)
for c in ('set-demod radio','set-presend 1','set-sleep 0','set-window 30','set-workers 2','set-gate 0'): cmd(c)
e = Esp()
orig = None
try:
    for c in ('bars stop','bars h2','bars offset 0','bars audio 1 -25','bars amp 100','bars gain 0','bars gain 17','bars start'): e.cmd(c, 4)
    time.sleep(6)
    ant = stat()[4] or 1
    cmd('set-antenna %d' % ant); time.sleep(3)
    orig = peek('stock-now')
    measure('baseline')
    s1 = orig.get(0x71286ab8)
    if s1 is not None:
        cmd('w32 0x71286ab8 0x%08x' % (s1 & 0xffff0000)); measure('flag-cleared'); peek('after-flag')
        cmd('w32 0x71286ab8 0x%08x' % s1)
    bw1 = orig.get(0x71286abc)
    if bw1 is not None and bw1 != 4:
        cmd('w32 0x71286abc 0x4'); measure('bw1=4'); peek('after-bw')
        cmd('w32 0x71286abc 0x%x' % bw1)
    measure('restored', 15)
finally:
    if orig:
        for a in (0x71286ab8, 0x71286abc):
            if a in orig: cmd('w32 0x%08x 0x%08x' % (a, orig[a]))
    for c in ('bars stop','bars gain 0'): e.cmd(c, 4)
    subprocess.run('adb pull %speek.txt notes/peek_slot_live1.txt' % P, shell=True)
    print('ESP stopped gain 0')
