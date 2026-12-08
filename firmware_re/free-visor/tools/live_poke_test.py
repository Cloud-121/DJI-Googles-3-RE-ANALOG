#!/usr/bin/env python3
"""Poke test (notes/radio-gate.md): does a same-channel retune end the radio's dead third early?
Daemon stopped + fresh bring-up, bw 4, tune 095e, ESP bars gain 17. Phases of ant 0x0c iq captures (0x1e000 B):
base = captures only; A = capture + 'tune 095e'; B = capture + 'tune 0960' + 'tune 095e'. Compare dead share,
P(dead|prev dead) and dead-run lengths in ms. Std daemon restored after; ESP ends stopped gain 0. Receive-only."""
import os, subprocess, time, sys
import numpy as np
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from run11_espctl import Esp
D, L = '/data/local/tmp/odji/pk', 'captures/poke_raw'
def sh(c): return subprocess.run(['adb', 'shell', c], capture_output=True, text=True).stdout
C = '/data/local/tmp/s2_usb3_ctl'
PH = {'base': '', 'A': '%s tune 095e >/dev/null 2>&1;' % C, 'B': '%s tune 0960 >/dev/null 2>&1; %s tune 095e >/dev/null 2>&1;' % (C, C)}
N = {'base': 60, 'A': 60, 'B': 40}
e = Esp()
try:
    for c in ('bars stop', 'bars h2', 'bars offset 0', 'bars audio 1 -25', 'bars amp 100', 'bars gain 0', 'bars gain 17', 'bars start'): e.cmd(c, 4)
    sh('pkill -x s2_sdr_daemon; sleep 1; rm -rf %s; mkdir -p %s' % (D, D))
    subprocess.run(['python3', 'sdr/s2_ap_bringup.py'], cwd=__import__('os').environ['OPENDJI'], capture_output=True, timeout=200)
    print(sh('%s ping | cut -c1-20; %s bw 4; %s tune 095e' % (C, C, C)).strip()[-200:])
    for ph in os.environ.get('PHASES', 'base A B').split():
        print(ph, sh('cd %s; i=0; while [ $i -lt %d ]; do %s iq %s/%s.$i.bin 0x1e000 0x00103100 c ffff >/dev/null 2>&1 || echo fail$i; '
                     'echo %s $i $(date +%%s.%%N) >> %s/t.txt; %s i=$((i+1)); done' % (D, N[ph], C, D, ph, ph, D, PH[ph])).strip()[-200:])
    os.makedirs(L, exist_ok=True); subprocess.run(['adb', 'pull', D, L], capture_output=True)
finally:
    for c in ('bars stop', 'bars gain 0'): e.cmd(c, 4)
    e.close(); print('ESP stopped gain 0')
    subprocess.run('bash tools/swap_daemon.sh > swap_std.log 2>&1; tail -1 swap_std.log', shell=True)
rows = {}
for ln in open(L + '/pk/t.txt'):
    ph, i, t = ln.split(); f = '%s/pk/%s.%s.bin' % (L, ph, i)
    if not os.path.exists(f): continue
    w = np.fromfile(f, '<i2').astype(float).reshape(-1, 4)
    rows.setdefault(ph, []).append((float(t), np.sqrt((w[:, 0]**2 + w[:, 1]**2).mean())))
out = []
for ph, r in rows.items():
    t = np.array([x[0] for x in r]); v = np.array([x[1] for x in r]); dead = v < 30
    pdd = (dead[1:] & dead[:-1]).sum() / max(1, dead[:-1].sum())
    runs, s = [], None  # dead runs in ms (first dead capture -> first alive capture)
    for k in range(len(v)):
        if dead[k] and s is None: s = t[k]
        if not dead[k] and s is not None: runs.append(int((t[k] - s) * 1000)); s = None
    out.append('%-4s n=%d step=%.0f ms dead=%d%% weak=%d%% strong=%d%% P(dead|dead)=%.2f dead_runs_ms=%s' % (
        ph, len(v), np.median(np.diff(t)) * 1000, 100 * dead.mean(), 100 * ((v >= 30) & (v < 600)).mean(), 100 * (v >= 600).mean(), pdd, runs))
    out += ['   %7.3f %7.1f' % (a - t[0], b) for a, b in r]
open(os.environ.get('OUT', 'notes/poke_test.txt'), 'w').write('\n'.join(out) + '\n')
print('\n'.join(l for l in out if not l.startswith('   ')))
