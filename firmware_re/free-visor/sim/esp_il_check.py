#!/usr/bin/env python3
# usage: esp_il_check.py TAG   (run in sim/; needs out/TAG_aud.* and out/TAG_noaud.* from esp_il_sim, see esp_il_run.sh)
# Measures from the demodulated baseband (ideal FM discriminator on the 15.36 MS/s decoder input) and the 80 MS/s IQ.
import sys, re, numpy as np
tag = sys.argv[1] if len(sys.argv) > 1 else 'out/esp_il'
FS, FSR, DEV, L = 80e6, 15.36e6, 6e6, 63.5556e-6
RATIO, H = FS / FSR, 300
rep = []
def P(*a):
    s = ' '.join(str(x) for x in a); print(s); rep.append(s)
def load(fn):
    a = np.fromfile(fn, dtype=np.int16).astype(float); return a[0::2] + 1j * a[1::2]
def ire_of(z):
    f = np.angle(z[1:] * np.conj(z[:-1])) * FSR / (2 * np.pi)   # Hz at target freq
    return f
def seams(fn):
    s = [l.split() for l in open(fn) if not l.startswith('#')]
    return [(int(a), int(b), int(c)) for a, b, c in s]
# ---------- 1. pulses, from the audio-off run (clean edges) ----------
z = load(tag + '_noaud.bb.bin'); f = ire_of(z)
sm_ = seams(tag + '_noaud.seams')
lbs = [x for x in sm_ if x[1] == 7 and x[2] == 1]            # blank lines of field 1: blank level = median there
m0_, m1_ = int((lbs[1][0] - H) / RATIO) + 40, int((lbs[-1][0] + 5000 - H) / RATIO)
base = np.median(f[m0_:m1_]); ire = (f - base) / DEV * 140.0
P('blank-level offset at target: %.1f kHz; white-bar top (99.5th pct): %.1f IRE' % (base / 1e3, np.percentile(ire, 99.5)))
thr = -20.0
below = ire < thr
d = np.diff(below.astype(int)); st = np.where(d == 1)[0]; en = np.where(d == -1)[0]
if en[0] < st[0]: en = en[1:]
n = min(len(st), len(en)); st, en = st[:n], en[:n]
keep = (en - st) / FSR > 0.8e-6; st, en = st[keep], en[keep]   # 75% bars: chroma dips below -20 IRE for ~0.15 us
def cross(i):  # sub-sample crossing of thr between i and i+1
    return i + (thr - ire[i]) / (ire[i + 1] - ire[i])
t0 = np.array([cross(i) for i in st]) / FSR; t1 = np.array([cross(i) for i in en]) / FSR
w = (t1 - t0) * 1e6
tipl = np.array([np.median(ire[a + 2:b - 1]) for a, b in zip(st, en) if b - a > 6])
P('sync-tip level (median inside pulses): %.1f IRE (target -40)' % np.median(tipl))
cls = np.where(w < 4.0, 'E', np.where(w < 12, 'H', 'B'))
# bars-line hsync grid: leading edges of the bars-region pulses (the -20 IRE width there is wrong: burst peaks touch -20 IRE)
hs = t0[(cls == 'H') | (cls == 'E')]
# --- pulses of the vertical interval window (blank lines only: no burst, no chroma) ---
sm0 = seams(tag + '_noaud.seams'); fl = int(open(tag + '_noaud.seams').readline().split('field_len=')[1])
t80 = lambda i: (i * RATIO + H + 0.5) / FS          # baseband sample index -> seconds on the 80 MS/s time base
tt0 = np.array([t80(cross(i)) for i in st]); tt1 = np.array([t80(cross(i)) for i in en])
ww = (tt1 - tt0) * 1e6
res = {'E': [], 'H': [], 'B': []}; vi_t = []; seqs = []; offs = []
nfld = max(f_ for _, _, f_ in sm0) + 1
for k in range(1, nfld - 1):
    fs_ = [s_ for s_, b_, f_ in sm0 if f_ == k and b_ == 7][0] / FS      # start of the LB+H part (first blank line)
    fe_ = fs_ + (fl - [s_ for s_, b_, f_ in sm0 if f_ == k and b_ == 7][0] + [s_ for s_, b_, f_ in sm0 if f_ == k][0]) / FS
    sel = np.where((tt0 >= fs_ - 1e-6) & (tt0 < fe_ - 5e-6))[0]
    cl = ''.join('E' if ww[i] < 3.5 else ('H' if ww[i] < 12 else 'B') for i in sel); seqs.append(cl)
    for i in sel: res['E' if ww[i] < 3.5 else ('H' if ww[i] < 12 else 'B')].append(ww[i])
    mm = re.search(r"E+B+E+", cl); vi_t.append(tt0[sel[mm.start()]])
    seqs[-1] = cl
for c, nm, tgt in (('E', 'equalising', 2.3), ('H', 'hsync (blank lines)', 4.7), ('B', 'broad', 27.1)):
    x = np.array(res[c]); P('pulse %-20s count=%4d width mean=%.3f us (target %.1f)  min=%.3f max=%.3f  std=%.3f' % (nm, len(x), x.mean(), tgt, x.min(), x.max(), x.std()))
P('pulse sequence per field blank part (from first blank line to end of field): ' + seqs[0])
g = re.match(r'(H*)(E+)(B+)(E+)(H*)', seqs[0]); P('  structure per field: H x%d, E x%d, B x%d, E x%d, H x%d  (target 2/6/6/6/12; identical in all %d fields: %s)' % (len(g.group(1)), len(g.group(2)), len(g.group(3)), len(g.group(4)), len(g.group(5)), len(seqs), all(x == seqs[0] for x in seqs)))
vi_t = np.array(vi_t)
dl = np.diff(vi_t) / L
P('lines per field (first EQ of VI to first EQ of next VI): ' + ' '.join('%.3f' % x for x in dl) + '   (target 262.500 = 525/2)')
# pulse spacing inside the VI of field 1
k = 1; fs_ = [s_ for s_, b_, f_ in sm0 if f_ == k and b_ == 7][0] / FS
sel = np.where((tt0 >= fs_ - 1e-6) & (tt0 < fs_ + 20 * L))[0]
P('pulse start spacing, whole blank part of field 1 (lines): ' + ' '.join('%.3f' % x for x in np.diff(tt0[sel]) / L))
# line grid of the bars lines per field, and VI phase against the field-0 grid
phs = []
for k in range(nfld - 1):
    fa_ = [s_ for s_, b_, f_ in sm0 if f_ == k][0] / FS; sel = hs[(hs > fa_ + 3 * L) & (hs < fa_ + 230 * L)]
    sel = np.array([t80(0) + x * 0 for x in sel]) if False else sel
    phs.append(sel)
grid = []
for k, sel in enumerate(phs):
    sel80 = (sel * FSR * RATIO + H) / FS   # baseband seconds -> 80 MS/s time base
    grid.append(np.angle(np.mean(np.exp(2j * np.pi * sel80 / L))) / (2 * np.pi) % 1.0)
P('bars-line hsync grid phase per field (lines, mod 1): ' + ' '.join('%.3f' % x for x in grid))
P('field-to-field shift of the bars line grid (lines, fraction): ' + ' '.join('%.3f' % ((grid[k + 1] - grid[k]) % 1.0) for k in range(len(grid) - 1)) + '  (0.500 = interlaced)')
P('first-EQ phase of each VI against its own field grid (lines): ' + ' '.join('%.3f' % (((vi_t[k - 1]) / L - grid[k]) % 1.0) for k in range(1, len(grid))) + '  (field 2 vs field 1 grid differ by 0.5 = half-line offset)')
P('first-EQ phase of each VI against the field-1 grid (lines): ' + ' '.join('%.3f' % (((vi_t[k - 1]) / L - grid[1]) % 1.0) for k in range(1, len(grid))))
# ---------- 3. seam phase continuity on the 80 MS/s pre-harmonic IQ ----------
for nm in ('noaud', 'aud'):
    z8 = load('%s_%s.iq80.bin' % (tag, nm)); sm = seams('%s_%s.seams' % (tag, nm))
    ph = np.unwrap(np.angle(z8)); jumps = []; fj = []
    W = 24
    for (s, b, fld) in sm[1:]:
        if s < W + 2 or s + W + 2 > len(ph): continue
        x1 = np.arange(-W, 0); x2 = np.arange(0, W)
        p1 = np.polyfit(x1, ph[s - W:s], 2); p2 = np.polyfit(x2, ph[s:s + W], 2)
        pa = np.polyval(p1, -0.0); pb = np.polyval(p2, 0.0)       # both extrapolated to the first sample of the new block
        # extrapolate old block one sample step further: the model value at index s
        jumps.append(((pb - pa + np.pi) % (2 * np.pi) - np.pi) * 180 / np.pi)
        fj.append(((np.polyval(np.polyder(p2), 0) - np.polyval(np.polyder(p1), 0)) * FS / (2 * np.pi)) / 1e3)
    jumps = np.array(jumps); fj = np.array(fj)
    P('seam phase continuity (%s, %d seams, pre-harmonic phase, quantisation noise of +-100 counts is ~0.3 deg): max |jump|=%.2f deg, rms=%.2f deg' % (nm, len(jumps), np.abs(jumps).max(), np.sqrt((jumps ** 2).mean())))
    # control: same estimator, no seam, same video content (BARS block, one line = 5084.5 samples after its start)
    ctl = []
    for (s0, b0, _) in sm[1:]:
        if b0 != 0 or s0 + 5084 + W + 2 > len(ph): continue
        q = s0 + 5084; p1 = np.polyfit(np.arange(-W, 0), ph[q - W:q], 2); p2 = np.polyfit(np.arange(0, W), ph[q:q + W], 2)
        ctl.append(np.polyval(p2, 0.0) - np.polyval(p1, 0.0))
    ctl = np.array(ctl) * 180 / np.pi; P('  control (BARS mid-block, no seam, same estimator): rms |jump| %.2f deg, max %.2f deg' % (np.sqrt((ctl ** 2).mean()), np.abs(ctl).max()))
    for md in (0, 4, 5, 6, 7):
        jj = np.array([j for j, (s_, b_, _) in zip(jumps, sm[1:]) if b_ == md])
        if len(jj): P('  seams INTO block mode %d: n=%d  mean %.2f deg  max |jump| %.2f deg' % (md, len(jj), jj.mean(), np.abs(jj).max()))
    if nm == 'noaud':
        worst = np.argsort(-np.abs(jumps))[:3]
        P('  worst seams (index, block mode, jump deg): ' + '; '.join('%d,%d,%.2f' % (sm[1:][i][0], sm[1:][i][1], jumps[i]) for i in worst))
# ---------- 4. 6.5 MHz level ----------
# (a) IQ spectrum of the blank-line (LB) region, squared like the radio's 2nd harmonic
z8 = load(tag + '_aud.iq80.bin'); sm = seams(tag + '_aud.seams')
lb = [s for s, b, fl in sm if b == 7 and fl == 2]
a0 = lb[0]; a1 = lb[-1] + 5084
seg = z8[a0:a1] ** 2; seg = seg / np.abs(seg).mean()
win = np.hanning(len(seg)); X = np.abs(np.fft.fft(seg * win)) ** 2; fr = np.fft.fftfreq(len(seg), 1 / FS)
def band(c, bw=60e3): return X[np.abs(fr - c) < bw].sum()
car = band(fr[np.argmax(X)] , 30e3); cf = fr[np.argmax(X)]
pk = []
for sgn in (+1, -1):
    sel = np.abs(fr - (cf + sgn * 6.5e6)) < 150e3; pk.append(X[sel].sum())
# hsync pulses smear the carrier: integrate carrier +-250 kHz
carw = X[np.abs(fr - cf) < 250e3].sum()
P('6.5 MHz via squared IQ over %d blank lines (12xLB): sideband/carrier +6.5: %.1f dBc, -6.5: %.1f dBc  (target -25; offset carrier at %.1f kHz)' % (len(lb), 10 * np.log10(pk[0] / carw), 10 * np.log10(pk[1] / carw), cf / 1e3))
# (b) demod spectrum on the bars region: tone in the audio run vs the no-audio run
def bars_spec(fn):
    z = load(fn); f = ire_of(z); sp = 0; cnt = 0
    nsm = FSR / (FS / 1334670) / 1  # samples per field at 15.36
    fl = 1334670 / RATIO
    for k in range(1, 8):
        a = int((k * fl) + 10 * L * FSR); seg = f[a:a + int(100 * L * FSR)]; seg = seg[:len(seg) // 2 * 2]
        Wn = np.hanning(len(seg)); s = np.abs(np.fft.rfft((seg - seg.mean()) * Wn)) / (Wn.sum() / 2); sp = sp + s; cnt += 1
    return sp / cnt, np.fft.rfftfreq(len(seg), 1 / FSR)
sa, fa = bars_spec(tag + '_aud.bb.bin'); sn, fn_ = bars_spec(tag + '_noaud.bb.bin')
sel = (fa > 6.2e6) & (fa < 6.8e6)
# peak amplitude in Hz of deviation: (excess over the no-audio run, power sense)
x = np.pi * 6.5e6 / FSR; sinc = np.sin(x) / x            # one-sample discriminator loss at 6.5 MHz
ps = lambda sp_: np.sqrt((sp_[sel] ** 2).sum() / 1.5)   # Hann ENBW 1.5 bins
pa = np.sqrt(max(ps(sa) ** 2 - ps(sn) ** 2, 0)) / sinc
P('6.5 MHz tone in the demodulated baseband (bars lines, discriminator sinc loss %.2f corrected): peak deviation %.0f kHz at target (design 731 kHz = 12%% of 6 MHz p-p); implied sideband %.1f dBc (beta/2 formula)' % (sinc, pa / 1e3, 20 * np.log10(pa / 6.5e6 / 2)))
open(tag + '_report.txt', 'w').write('\n'.join(rep) + '\n')
