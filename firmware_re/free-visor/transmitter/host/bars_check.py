"""Host check: build the firmware buffer (compiled bars_gen.c), FM-demodulate, render PNG, check seam.
Run: python3 -I bars_check.py OUT.png [bars_host args after '--']"""
import subprocess, sys, os, struct, zlib, math
import numpy as np
here = os.path.dirname(os.path.abspath(__file__))
import tempfile, os
exe = os.path.join(tempfile.gettempdir(), "bars_host")
os.makedirs(os.path.dirname(exe), exist_ok=True)
subprocess.check_call(["gcc", "-O1", "-o", exe, os.path.join(here, "bars_host.c"),
                       os.path.join(here, "..", "app", "src", "bars_gen.c"), "-lm"])
png = sys.argv[1]
extra = sys.argv[3:] if len(sys.argv) > 3 and sys.argv[2] == "--" else []
raw = exe + ".iq"
out = subprocess.check_output([exe, raw] + extra).decode()
info = {k: float(v) for k, v in (l.split("=") for l in out.split())}
print(out)
a = np.fromfile(raw, dtype="<i2").reshape(-1, 2).astype(float)
z = a[:, 0] + 1j * a[:, 1]
N = len(z); fs = info["fs"]
# seam: phase step across the wrap vs the typical neighbouring step
d = np.angle(z[(np.arange(N) + 1) % N] * np.conj(z))      # step k -> k+1, last wraps to first
inst = d * fs / (2 * np.pi)                                # Hz, baseband
seam_step = inst[-1]; nbr = inst[-2]; nbr2 = inst[0]
# exact accumulated phase over the loop, from the unwrapped demodulated steps (rad, mod 2pi)
tot = np.sum(d[:-1]) + d[-1]
cyc = tot / (2 * np.pi)
print("seam: freq of step last->first = %.1f Hz, previous step %.1f Hz, next step %.1f Hz" % (seam_step, nbr, nbr2))
print("seam: total FM phase over loop = %.6f cycles (fractional part %.2e of a cycle)" % (cyc, cyc - round(cyc)))
# quantisation limits the demod; compare to ideal reconstruction from the planned offset
n = info["harm"]
dev = info["dev_bb"]
x = (inst - info["offset_hz"]) / dev
# smooth the 1-LSB phase noise with a short moving average (about 0.1 us)
k = 5
xs = np.convolve(np.r_[x[-k:], x, x[:k]], np.ones(k) / k, mode="same")[k:-k]
ire = xs * 140.0 + 30.0
line = N / 2.0
tl = ((np.arange(N) % line) / fs) * 1e6
# check subcarrier cycles per loop
print("subcarrier used %.3f Hz, cycles per loop %.4f" % (info["fsc"], info["fsc"] * N / fs))
# average the two lines (they differ only by subcarrier phase), low-pass the chroma away
L = int(round(line))
v = ire
if "-c" in extra or True:
    box = int(round(fs / info["fsc"]))  # one subcarrier period
    vv = np.convolve(np.r_[v[-box:], v, v[:box]], np.ones(box) / box, mode="same")[box:-box]
else:
    vv = v
Lf = N / 2.0
W, H = 640, 480
cols = np.interp(np.linspace(0, N / 2.0, W, endpoint=False), np.arange(N), vv)
img = np.clip((cols + 40.0) / 140.0, 0, 1) * 255.0
img = np.tile(img.astype(np.uint8), (H, 1))
# report luma steps in the active area
a0, a1 = 10.9, 62.0
bw = (a1 - a0) / 7
steps = []
for kbar in range(7):
    tc = a0 + (kbar + 0.5) * bw
    idx = int(tc * 1e-6 * fs)
    steps.append(np.mean(vv[idx - 100: idx + 100]))
print("bar luma (IRE, demodulated, chroma averaged out):", ", ".join("%.1f" % s for s in steps))
exp = []
for rgb in [(1,1,1),(1,1,0),(0,1,1),(0,1,0),(1,0,1),(1,0,0),(0,0,1)]:
    y = .299*rgb[0]*.75 + .587*rgb[1]*.75 + .114*rgb[2]*.75
    exp.append(7.5 + 92.5*y)
print("expected luma (IRE):                              ", ", ".join("%.1f" % s for s in exp))
print("sync tip level %.1f IRE (expect -40), blank %.1f (expect 0)" % (np.mean(vv[int(1e-6*fs):int(4e-6*fs)]), np.mean(vv[int(8.5e-6*fs):int(10e-6*fs)])))
def chunk(t, d): c = struct.pack(">I", len(d)) + t + d; return c + struct.pack(">I", zlib.crc32(t + d) & 0xffffffff)
rows = b"".join(b"\x00" + img[r].tobytes() for r in range(H))
data = b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", W, H, 8, 0, 0, 0, 0)) + chunk(b"IDAT", zlib.compress(rows)) + chunk(b"IEND", b"")
os.makedirs(os.path.dirname(png), exist_ok=True)
open(png, "wb").write(data)
print("wrote", png)
