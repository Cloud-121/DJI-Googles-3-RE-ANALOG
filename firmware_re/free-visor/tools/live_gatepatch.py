#!/usr/bin/env python3
"""Boot fix14 with s2_ap_bringup[_hold].py (arg: hold|stock), bars on, gate-scan 4000 -> captures/gatepatch/. ESP ends stopped.
The _hold / _entry variants are OpenDJI sdr/s2_ap_bringup.py copies patched with decoder/gate-tests/*.patch
(TESTED, DID NOT HELP; entry kills the radio until a normal bring-up). Set OPENDJI.
Undo of the hold boot: power cycle, or tools/swap_daemon.sh --onradio fix14."""
import subprocess, time, sys
sys.path.insert(0, __import__('os').path.dirname(__import__('os').path.abspath(__file__)))
from run11_espctl import Esp
mode = sys.argv[1]; script = {'hold': 's2_ap_bringup_hold.py', 'stock': 's2_ap_bringup.py', 'entry': 's2_ap_bringup_entry.py'}[mode]
OUT = __import__('os').environ.get('OUT', 'captures/gatepatch') + '/'
def sh(c): return subprocess.run(['adb','shell',c],capture_output=True,text=True).stdout
def cmd(c): sh("echo '%s' >> /data/local/tmp/odji/analog.cmd" % c); time.sleep(1)
sh('pkill -x s2_sdr_daemon; cp /data/local/tmp/s2_sdr_daemon.fix14 /data/local/tmp/s2_sdr_daemon')
r = subprocess.run(['python3','sdr/'+script,'--onradio'], cwd=__import__('os').environ['OPENDJI'], capture_output=True, text=True, timeout=180)
open(OUT+mode+'_bringup.log','w').write(r.stdout + r.stderr)
print('\n'.join(l for l in r.stdout.splitlines() if any(k in l for k in ('GATE','Band 4','PING','ERROR','mismatch'))), 'rc', r.returncode, flush=True)
if r.returncode: sys.exit(1)
sh('nohup /data/local/tmp/s2_sdr_daemon --daemon >/data/local/tmp/odji/sdr-daemon.log 2>&1 </dev/null &'); time.sleep(3)
for c in ('set-mode analog band D ch 7 freq 5584','set-demod radio','set-presend 1','set-sleep 0','set-window 30','set-workers 2','set-gate 0'): cmd(c)
e = Esp()
try:
    for c in ('bars stop','bars h2','bars offset 0','bars audio 1 -25','bars amp 100','bars gain 0','bars gain 17','bars start'): e.cmd(c, 4)
    time.sleep(8)
    sh('rm -f /data/local/tmp/odji/gatecycle.txt'); cmd('gate-scan 4000'); time.sleep(15)
    subprocess.run(['adb','pull','/data/local/tmp/odji/gatecycle.txt', OUT+mode+'_gatecycle.txt'])
    print(sh('head -n 4 /data/local/tmp/odji/gatecycle.txt'))
    print(sh('tail -n 4 /data/local/tmp/odji/sdr-daemon.log; cat /data/local/tmp/odji/analog.status | grep -E "signal|frames|locked|uptime"'))
finally:
    for c in ('bars stop','bars gain 0'): e.cmd(c, 4)
