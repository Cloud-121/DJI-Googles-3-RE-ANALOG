#!/usr/bin/env python3
# usage: esp_il_plot.py out/esp_il   -> out/esp_il_vi.png (demodulated vertical interval, fields 1 and 2) + out/esp_il_spec.png
import sys, numpy as np, matplotlib; matplotlib.use('Agg'); import matplotlib.pyplot as plt
tag = sys.argv[1]; FS, FSR, DEV, L, H = 80e6, 15.36e6, 6e6, 63.5556e-6, 300; R = FS / FSR
def load(fn):
    a = np.fromfile(fn, dtype=np.int16).astype(float); return a[0::2] + 1j * a[1::2]
def dem(fn):
    z = load(fn); return np.angle(z[1:] * np.conj(z[:-1])) * FSR / (2 * np.pi)
sm = [tuple(map(int, l.split())) for l in open(tag + '_noaud.seams') if l[0] != '#']
f = dem(tag + '_noaud.bb.bin')
lb = [s for s, b, fl in sm if b == 7 and fl == 1][1]; base = np.median(f[int((lb - H) / R) + 40:int((lb - H) / R) + 300])
fig, ax = plt.subplots(2, 1, figsize=(13, 6), sharex=False)
for k, fld in enumerate((1, 2)):
    s = [s for s, b, fl in sm if b == 7 and fl == fld][0]; m = int((s - H) / R)
    n = int(24.5 * L * FSR); t = np.arange(n) / FSR / L
    ax[k].plot(t, (f[m - int(1.2 * L * FSR):m - int(1.2 * L * FSR) + n] - base) / DEV * 140 if False else (f[m - int(1 * L * FSR):m - int(1 * L * FSR) + n] - base) / DEV * 140, lw=.5)
    ax[k].set_ylabel('IRE (demod)'); ax[k].set_title('field %d: end of bars | LB | H | 6E | 6B | 6E | 12 LB (time in lines from 1 line before the first blank line)' % fld, fontsize=9); ax[k].grid(alpha=.3)
ax[1].set_xlabel('lines'); plt.tight_layout(); plt.savefig(tag + '_vi.png', dpi=110); plt.close()
# spectrum of the demodulated bars lines with and without audio
fig, ax = plt.subplots(figsize=(9, 4))
for nm, c in (('aud', 'r'), ('noaud', 'b')):
    ff = dem('%s_%s.bb.bin' % (tag, nm)); fl = 1334670 / R; sp = 0
    for k in range(1, 8):
        a = int(k * fl + 10 * L * FSR); seg = ff[a:a + int(100 * L * FSR)]; w = np.hanning(len(seg))
        sp = sp + np.abs(np.fft.rfft((seg - seg.mean()) * w)) / (w.sum() / 2)
    fr = np.fft.rfftfreq(len(seg), 1 / FSR); ax.semilogy(fr / 1e6, sp / 7, c, lw=.6, label='audio ' + ('on' if nm == 'aud' else 'off'))
ax.set_xlabel('MHz'); ax.set_ylabel('Hz deviation (avg of 7 fields)'); ax.axvline(6.5, color='g', ls=':'); ax.legend(); ax.set_xlim(0, 7.7); ax.grid(alpha=.3)
plt.tight_layout(); plt.savefig(tag + '_spec.png', dpi=110)
