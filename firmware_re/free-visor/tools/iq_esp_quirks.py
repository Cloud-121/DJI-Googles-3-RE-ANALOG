#!/usr/bin/env python3
"""Measure the ESP32-S3 test transmitter from a raw I/Q dump of the Goggles 3 radio.

Input : file made by `s2_usb3_ctl iq` (Sparrow2 RXDFE dump, OpenDJI sdr/).
        Layout (same as OpenDJI sdr/iq_inspect.py): 8 bytes per sample pair,
        word0 = ANT2 (int16 I, int16 Q), word1 = ANT3 (zero when only ANT2 is on).
        --fmt cs16 reads a plain single-antenna interleaved int16 I,Q file.
Output: text report (+ --json, + --png) with
  1 spectrum around the carrier and the spur list (dBc)
  2 mirror (image) level at -fc, and the ESP's own expected image / LO-leak lines
  3 DC / LO leak at 0 Hz
  4 noise floor (dBFS/Hz, dBc/Hz), filter shape, SNDR / effective bits
  5 audio subcarrier sidebands at fc +-6.5 MHz
  6 FM demodulated signal + its PSD: levels at 3.58, 2.92 (=6.5-3.58) and 6.5 MHz

Adapted from OpenDJI sdr/iq_inspect.py (dump layout, ring unroll) and the FM
discriminator of our sim (angle of x[n+1]*conj(x[n]), as in fm_cvbs_demod).
Run: python3 -I iq_esp_quirks.py DUMP --fs 15.36 --mode carrier
Self-test (synthetic file, no hardware): python3 -I iq_esp_quirks.py --selftest
"""
from __future__ import annotations

import argparse
import json
import pathlib
import sys

import numpy as np
from scipy import signal

FULL_SCALE = 32768.0


# ---------------------------------------------------------------- loading
def load_iq(path, fmt="dump", ant=2, wrap_offset=None):
    raw = pathlib.Path(path).read_bytes()
    info = {}
    if fmt == "cs16":
        n = (len(raw) // 4) * 4
        i16 = np.frombuffer(raw[:n], dtype="<i2")
        x = i16[0::2].astype(np.float64) + 1j * i16[1::2].astype(np.float64)
    else:
        n = (len(raw) // 8) * 8
        raw = raw[:n]
        if wrap_offset is not None and 0 < wrap_offset < n:
            w = (wrap_offset // 8) * 8
            raw = raw[w:] + raw[:w]
        i16 = np.frombuffer(raw, dtype="<i2")
        o = 0 if ant == 2 else 2
        x = i16[o::4].astype(np.float64) + 1j * i16[o + 1::4].astype(np.float64)
    info["samples_raw"] = int(len(x))
    # two-antenna ZOH duplicates (bw=4, ant=0x0c): consecutive equal samples
    if len(x) > 1000:
        dup = float(np.mean(x[1:] == x[:-1]))
        info["dup_fraction"] = round(dup, 3)
        if dup > 0.4:
            info["warning_zoh"] = ("about half of the samples repeat: file was taken with both antennas "
                                   "(zero-order hold at 30.72 MHz). Re-capture with ant=04, or use --dedupe.")
    return x, info


def longest_active_run(x, blk=1024):
    """The receiver is gated off part of the time by the stock radio: all-zero blocks. Keep the longest good run."""
    nb = len(x) // blk
    if nb < 2:
        return x, {"zero_blocks": 0}
    mag = np.abs(x[:nb * blk]).reshape(nb, blk).max(axis=1)
    good = mag > 0
    best, cur, bs, s = 0, 0, 0, 0
    for k, g in enumerate(good):
        if g:
            if cur == 0:
                s = k
            cur += 1
            if cur > best:
                best, bs = cur, s
        else:
            cur = 0
    info = {"zero_blocks": int((~good).sum()), "blocks": nb}
    if best == 0:
        return x[:0], info
    return x[bs * blk:(bs + best) * blk], info


# ---------------------------------------------------------------- helpers
def psd(x, fs, nfft):
    """Two-sided, fftshifted Welch PSD of complex x. Returns (f_MHz, P in counts^2/Hz)."""
    f, p = signal.welch(x, fs=fs * 1e6, window="hann", nperseg=nfft, noverlap=nfft // 2,
                        return_onesided=False, detrend=False, scaling="density")
    f = np.fft.fftshift(f) / 1e6
    p = np.fft.fftshift(p)
    return f, p


def db(p):
    return 10 * np.log10(np.maximum(p, 1e-30))


def band_power(f, p, f0, half_bw):
    """Integrated power (counts^2) in [f0-half_bw, f0+half_bw] MHz, from a density PSD."""
    m = (f >= f0 - half_bw) & (f <= f0 + half_bw)
    if not m.any():
        return float("nan")
    df = (f[1] - f[0]) * 1e6
    return float(p[m].sum() * df)


def local_floor(p, k, half=200, skip=8):
    """Median of the PSD around bin k, skipping the bins right next to it."""
    lo, hi = max(0, k - half), min(len(p), k + half + 1)
    idx = np.r_[np.arange(lo, max(lo, k - skip)), np.arange(min(hi, k + skip + 1), hi)]
    return float(np.median(p[idx])) if len(idx) else float(np.median(p))


# ---------------------------------------------------------------- analysis
def analyse(x, fs, mode="carrier", nfft=8192, esp_offset=None, audio_mhz=6.5, fsc=3.579545,
            spur_thr=8.0, edge_guard=0.5):
    r = {"fs_msps": fs, "samples": int(len(x)), "duration_ms": round(len(x) / fs / 1e3, 3), "mode": mode}
    nyq = fs / 2
    f, p = psd(x - 0.0, fs, nfft)
    df_khz = (f[1] - f[0]) * 1e3
    r["rbw_khz"] = round(df_khz * 1.5, 2)  # hann ENBW 1.5 bins
    dcm = complex(np.mean(x))

    # ---- carrier
    guard = 6  # bins around DC excluded when hunting the carrier
    mid = len(f) // 2
    ps = p.copy()
    ps[mid - guard:mid + guard + 1] = 0.0
    inband = np.abs(f) <= nyq - edge_guard
    ps[~inband] = 0.0
    if mode == "carrier":
        kc = int(np.argmax(ps))
        fc = float(f[kc])
        # refine with parabolic interpolation on dB
        if 0 < kc < len(f) - 1:
            a, b, c = db(p[kc - 1]), db(p[kc]), db(p[kc + 1])
            den = a - 2 * b + c
            if den != 0:
                fc += 0.5 * (a - c) / den * (f[1] - f[0])
    else:  # bars/video: power centroid of the strongest +-3.5 MHz
        sm = np.convolve(ps, np.ones(max(3, int(2.0 / (f[1] - f[0])))), "same")
        kc = int(np.argmax(sm))
        w = (np.abs(f - f[kc]) <= 3.5) & inband
        fc = float(np.sum(f[w] * ps[w]) / max(np.sum(ps[w]), 1e-30))
        kc = int(np.argmin(np.abs(f - fc)))
    r["carrier_offset_mhz"] = round(fc, 4)
    r["carrier_abs_hint"] = "tune MHz + carrier_offset_mhz (goggles LO error is not included)"
    pc_total = band_power(f, p, fc, 0.05 if mode == "carrier" else 3.5)
    pc_db = db(pc_total)
    r["carrier_dbfs"] = round(float(pc_db - 20 * np.log10(FULL_SCALE) - 0.0), 2)
    r["carrier_rms_counts"] = round(float(np.sqrt(np.mean(np.abs(x - dcm) ** 2))), 1)
    r["peak_counts"] = round(float(max(np.max(np.abs(x.real)), np.max(np.abs(x.imag)))), 0)
    r["clip_fraction"] = round(float(np.mean((np.abs(x.real) >= 32767) | (np.abs(x.imag) >= 32767))), 5)
    # integer values actually used: bit depth guess
    ui = np.unique(np.r_[x.real[:200000], x.imag[:200000]].astype(np.int64))
    r["distinct_values"] = int(len(ui))
    gcd = int(np.gcd.reduce(np.abs(ui[ui != 0]))) if (ui != 0).any() else 1
    r["value_step_gcd"] = gcd
    r["bits_used_est"] = round(float(np.log2(max(np.ptp(ui), 1) / gcd + 1)), 1)

    def dbc(pw):
        return round(float(db(pw) - pc_db), 2)

    # ---- DC / LO leak at 0 Hz (carrier-mode only reference; always report vs carrier power)
    dc_pow = float(abs(dcm) ** 2)
    r["dc"] = {"i": round(dcm.real, 3), "q": round(dcm.imag, 3), "dbc": dbc(dc_pow),
               "dbfs": round(float(db(dc_pow) - 20 * np.log10(FULL_SCALE)), 2)}
    kdc = mid
    r["dc"]["spike_over_floor_db"] = round(float(db(p[mid - 1:mid + 2].max()) - db(local_floor(p, kdc, 300, 12))), 1)

    # ---- mirror (goggles' own I/Q imbalance appears at -fc)
    if mode == "carrier" and abs(fc) > 0.05:
        km = int(np.argmin(np.abs(f + fc)))
        pk = float(p[max(0, km - 3):km + 4].max())
        fl = local_floor(p, km, 200, 8)
        r["mirror"] = {"freq_mhz": round(float(f[km]), 4), "dbc": dbc(pk * df_khz * 1e3 * 1.5),
                       "over_floor_db": round(float(db(pk) - db(fl)), 1),
                       "note": "goggles ADC/mixer I/Q imbalance (image rejection) when ESP image is not here"}
    else:
        r["mirror"] = {"note": "carrier too close to 0 Hz (or bars mode): not separable. Tune the goggles 2 MHz away "
                               "from the carrier (e.g. 5582 or 5586) so the mirror, DC and carrier are apart."}

    # ---- ESP's own expected lines (2nd harmonic: spacing x2 of the fundamental)
    if esp_offset is not None:
        exp = {}
        for name, mult in (("lo_leak_h2", 2.0), ("image_h2", 4.0)):
            fe = fc - mult * esp_offset
            if abs(fe) < nyq - 0.2:
                ke = int(np.argmin(np.abs(f - fe)))
                pk = float(p[max(0, ke - 3):ke + 4].max())
                exp[name] = {"freq_mhz": round(float(f[ke]), 4), "dbc": dbc(pk * df_khz * 1e3 * 1.5),
                             "over_floor_db": round(float(db(pk) - db(local_floor(p, ke, 200, 8))), 1)}
            else:
                exp[name] = {"freq_mhz": round(fe, 3), "note": "outside the +-%.2f MHz window: retune the goggles to "
                             "carrier%+.3f MHz (tune %s)" % (nyq, -mult * esp_offset, "5584%+d" % round(-mult * esp_offset))}
        r["esp_expected"] = exp

    # ---- noise floor
    clean = np.abs(f) <= nyq - 0.3
    excl = np.zeros(len(f), bool)
    for c in (fc, -fc, 0.0, fc + audio_mhz, fc - audio_mhz):
        excl |= np.abs(f - c) < 0.15
    if mode != "carrier":
        excl |= np.abs(f - fc) < 4.5  # bars are wideband: floor only from outside
    nf = clean & ~excl
    if nf.sum() < 50:
        nf = clean & ~(np.abs(f - fc) < 0.15)
    noise_db = float(db(np.median(p[nf])) + 1.5)  # median of chi2(2) is 1.5 dB below mean
    r["noise"] = {"dbfs_per_hz": round(noise_db - 20 * np.log10(FULL_SCALE), 2),
                  "dbc_per_hz": round(noise_db - pc_db, 2) if mode == "carrier" else None,
                  "shape_db_rel_centre": {}}
    ref = float(db(np.median(p[(np.abs(f) < 1.0) & nf]) if ((np.abs(f) < 1.0) & nf).any() else p[nf].mean()))
    for fo in (1, 2, 3, 4, 5, 5.5, 6, 6.5, 7, 7.4):
        if fo < nyq:
            for sgn in (-1, 1):
                m = (np.abs(f - sgn * fo) < 0.1) & ~excl
                if m.any():
                    r["noise"]["shape_db_rel_centre"]["%+.1f" % (sgn * fo)] = round(float(db(np.median(p[m])) - ref), 1)
    # SNDR within +-5 MHz and effective bits (carrier mode)
    if mode == "carrier":
        tot = band_power(f, p, 0.0, 5.0) - dc_pow * 0
        other = max(tot - pc_total, 1e-30)
        sndr = float(db(pc_total) - db(other))
        r["noise"]["sndr_db_pm5mhz"] = round(sndr, 1)
        r["noise"]["enob_bits"] = round((sndr - 1.76) / 6.02, 2)
        # int16 rounding limit: counts^2 per Hz of a uniform quantiser with step=gcd
        q = (gcd ** 2) / 12.0 / (fs * 1e6) * 2
        r["noise"]["adc_lsb_floor_dbfs_per_hz"] = round(float(db(q) - 20 * np.log10(FULL_SCALE)), 1)

    # ---- spurs (carrier mode: CW lines; bars mode: narrow lines above the wideband floor)
    spurs = []
    pd = db(p)
    k0 = 8
    floor = np.array([local_floor(p, k, 120, 6) if (k % 8 == 0) else np.nan for k in range(len(p))])
    # peaks
    pk_idx, _ = signal.find_peaks(pd, distance=4)
    for k in pk_idx:
        fk = f[k]
        if abs(fk) > nyq - edge_guard:
            continue
        if abs(fk - fc) < 0.02 and mode == "carrier":
            continue
        fl = local_floor(p, k, 120, 6)
        over = float(pd[k] - db(fl))
        if over >= spur_thr and abs(fk) > 0.0:
            area = float(p[max(0, k - 2):k + 3].sum() * df_khz * 1e3)
            spurs.append({"freq_mhz": round(float(fk), 4), "rel_carrier_mhz": round(float(fk - fc), 4),
                          "dbc": dbc(area), "over_floor_db": round(over, 1)})
    spurs.sort(key=lambda s: s["dbc"], reverse=True)
    r["spurs"] = spurs[:40]
    r["spur_count"] = len(spurs)

    # ---- audio sidebands
    aud = {}
    for sgn in (-1, 1):
        fa = fc + sgn * audio_mhz
        if abs(fa) < nyq - 0.1:
            ka = int(np.argmin(np.abs(f - fa)))
            m = np.abs(f - fa) <= 0.04
            pw = float(p[m].sum() * df_khz * 1e3)
            fl = local_floor(p, ka, 200, 20)
            aud["%+.1f" % sgn] = {"freq_mhz": round(float(f[ka]), 4), "dbc": dbc(pw),
                                  "over_floor_db": round(float(db(p[m].max()) - db(fl)), 1),
                                  "in_filter_10mhz": bool(abs(fa) <= 5.0)}
        else:
            aud["%+.1f" % sgn] = {"freq_mhz": round(fa, 3), "note": "outside window: folds to %.3f MHz"
                                  % (((fa + nyq) % fs) - nyq)}
    r["audio_sidebands"] = aud

    # ---- FM demod
    d = np.angle(x[1:] * np.conj(x[:-1])) * fs / (2 * np.pi)  # MHz instantaneous offset
    d = d - np.mean(d)
    r["demod"] = {"rms_mhz": round(float(np.std(d)), 4), "pp_mhz": round(float(np.percentile(d, 99.9) - np.percentile(d, 0.1)), 3)}
    nfd = min(nfft, max(256, len(d) // 8))
    fd, pdm = signal.welch(d, fs=fs * 1e6, window="hann", nperseg=nfd, noverlap=nfd // 2, scaling="density")
    fd = fd / 1e6
    bw = (fd[1] - fd[0]) * 1.5

    def tone(fq, hw=0.06):
        m = (fd >= fq - hw) & (fd <= fq + hw)
        pw = float(pdm[m].sum() * (fd[1] - fd[0]) * 1e6)  # MHz^2
        fl = np.median(pdm[(np.abs(fd - fq) > hw) & (np.abs(fd - fq) < 0.5)])
        return {"freq_mhz": fq, "rms_dev_khz": round(float(np.sqrt(pw) * 1e3), 2),
                "over_floor_db": round(float(db(pdm[m].max()) - db(fl)), 1)}

    dd = {}
    for name, fq in (("fsc_3.58", fsc), ("beat_2.92", audio_mhz - fsc), ("audio_6.5", audio_mhz), ("fsc2_7.16", 2 * fsc)):
        if fq < nyq:
            dd[name] = tone(fq)
    ref_t = dd.get("fsc_3.58", {}).get("rms_dev_khz", 0.0)
    if ref_t > 0 and "beat_2.92" in dd:
        dd["beat_vs_fsc_db"] = round(20 * np.log10(max(dd["beat_2.92"]["rms_dev_khz"], 1e-6) / ref_t), 1)
    # video-band demod noise floor for comparison
    mfl = (fd > 0.5) & (fd < 2.5)
    dd["demod_floor_khz_per_rthz"] = round(float(np.sqrt(np.median(pdm[mfl])) * 1e3), 4)
    r["demod"].update(dd)
    r["_psd"] = (f, p, fd, pdm, fc)
    return r


# ---------------------------------------------------------------- report
def print_report(r, name):
    print("=== %s: %d samples @ %.3f MSPS = %.2f ms, mode %s, RBW %.1f kHz ===" %
          (name, r["samples"], r["fs_msps"], r["duration_ms"], r["mode"], r["rbw_khz"]))
    print("carrier   : %+.4f MHz from tune centre, %.1f dBFS, rms %.0f counts, peak %.0f, clip %.4f, "
          "~%.1f bits used, %d distinct values (step %d)" %
          (r["carrier_offset_mhz"], r["carrier_dbfs"], r["carrier_rms_counts"], r["peak_counts"],
           r["clip_fraction"], r["bits_used_est"], r["distinct_values"], r["value_step_gcd"]))
    d = r["dc"]
    print("DC/LO leak: I %+.2f Q %+.2f counts = %.1f dBc (%.1f dBFS), spike %.1f dB over local floor" %
          (d["i"], d["q"], d["dbc"], d["dbfs"], d["spike_over_floor_db"]))
    m = r["mirror"]
    if "dbc" in m:
        print("mirror    : at %+.4f MHz = %.1f dBc (%.1f dB over floor)  [goggles I/Q imbalance]" %
              (m["freq_mhz"], m["dbc"], m["over_floor_db"]))
    else:
        print("mirror    : " + m["note"])
    for k, v in r.get("esp_expected", {}).items():
        if "dbc" in v:
            print("ESP %-10s at %+.4f MHz = %.1f dBc (%.1f dB over floor)" % (k, v["freq_mhz"], v["dbc"], v["over_floor_db"]))
        else:
            print("ESP %-10s expected at %+.3f MHz: %s" % (k, v["freq_mhz"], v["note"]))
    n = r["noise"]
    print("noise     : %.1f dBFS/Hz%s; shape (dB rel. centre) %s" %
          (n["dbfs_per_hz"], (", %.1f dBc/Hz" % n["dbc_per_hz"]) if n.get("dbc_per_hz") is not None else "",
           n["shape_db_rel_centre"]))
    if "sndr_db_pm5mhz" in n:
        print("            SNDR(+-5 MHz) %.1f dB -> %.2f effective bits; int16 rounding floor %.1f dBFS/Hz" %
              (n["sndr_db_pm5mhz"], n["enob_bits"], n["adc_lsb_floor_dbfs_per_hz"]))
    print("audio sidebands (fc +-6.5 MHz):")
    for k, v in r["audio_sidebands"].items():
        print("   %s %s" % (k, v))
    print("spurs (%d found, strongest first; rel = from carrier):" % r["spur_count"])
    for s in r["spurs"][:20]:
        print("   %+9.4f MHz (rel %+8.4f)  %7.1f dBc  (+%.1f dB over floor)" %
              (s["freq_mhz"], s["rel_carrier_mhz"], s["dbc"], s["over_floor_db"]))
    dm = r["demod"]
    print("FM demod  : rms %.3f MHz, 99.8%% p-p %.2f MHz" % (dm["rms_mhz"], dm["pp_mhz"]))
    for k in ("fsc_3.58", "beat_2.92", "audio_6.5", "fsc2_7.16"):
        if k in dm:
            print("   %-10s %.3f MHz: %.2f kHz rms deviation, %.1f dB over demod floor" %
                  (k, dm[k]["freq_mhz"], dm[k]["rms_dev_khz"], dm[k]["over_floor_db"]))
    if "beat_vs_fsc_db" in dm:
        print("   2.92 MHz beat is %.1f dB relative to the 3.58 MHz line" % dm["beat_vs_fsc_db"])
    print("   demod noise floor %.4f kHz/sqrt(Hz) (0.5-2.5 MHz)" % dm["demod_floor_khz_per_rthz"])


def make_png(r, path, name):
    import matplotlib
    matplotlib.use("Agg")
    import matplotlib.pyplot as plt
    f, p, fd, pdm, fc = r["_psd"]
    fig, ax = plt.subplots(2, 1, figsize=(12, 8))
    ax[0].plot(f, db(p) - 20 * np.log10(FULL_SCALE), lw=0.6)
    ax[0].axvline(fc, color="g", ls=":", lw=0.6)
    ax[0].axvline(-fc, color="r", ls=":", lw=0.6)
    ax[0].axvline(0, color="k", ls=":", lw=0.6)
    for s in r["spurs"][:15]:
        ax[0].annotate("%.1f" % s["dbc"], (s["freq_mhz"], 0), fontsize=6, rotation=90, color="m")
    ax[0].set_xlabel("MHz from goggles tune centre (green carrier, red mirror, black DC)")
    ax[0].set_ylabel("dBFS/Hz")
    ax[0].set_title(name)
    ax[0].grid(alpha=0.3)
    ax[1].semilogy(fd, np.sqrt(pdm) * 1e3, lw=0.6)
    for fq in (3.579545, 6.5 - 3.579545, 6.5):
        ax[1].axvline(fq, color="r", ls=":", lw=0.6)
    ax[1].set_xlabel("MHz (demod baseband; lines at 2.92, 3.58, 6.5)")
    ax[1].set_ylabel("kHz/sqrt(Hz) deviation")
    ax[1].grid(alpha=0.3)
    fig.tight_layout()
    fig.savefig(path, dpi=110)
    plt.close(fig)


# ---------------------------------------------------------------- synthetic data for the self-test
def synth(kind="carrier", fs=15.36, ms=16.0, fc=2.0, seed=1, quant_amp=6000.0):
    """Returns (dump_bytes, truth). Dump layout = Sparrow2 two-word layout, ANT2 only (word1 zero)."""
    rng = np.random.default_rng(seed)
    n = int(fs * 1e3 * ms)
    t = np.arange(n) / (fs * 1e6)
    truth = {"fc": fc}
    if kind == "carrier":
        x = np.exp(2j * np.pi * fc * 1e6 * t)
        # mirror at -fc (-50 dBc), ESP-like spurs, audio sidebands fc +-6.5 at -25 dBc? use -30
        x += 10 ** (-50 / 20) * np.exp(-2j * np.pi * fc * 1e6 * t + 1j)
        for fo, lv in ((-1.3, -52.0), (0.8, -60.0), (3.1, -55.0)):
            x += 10 ** (lv / 20) * np.exp(2j * np.pi * (fc + fo) * 1e6 * t + 0.3j)
            truth["spur_%g" % fo] = lv
        x += 10 ** (-30 / 20) * np.exp(2j * np.pi * (fc - 6.5) * 1e6 * t + 0.5j)  # lower audio sideband only (upper is outside)
        truth["aud_lo"] = -30.0
        truth["mirror"] = -50.0
        dc = 10 ** (-45 / 20) * (1 + 0.5j)
        x += dc * np.sqrt(1.25) / 1.25 * 1.0
        truth["dc"] = float(20 * np.log10(abs(dc * np.sqrt(1.25) / 1.25)))
        truth["dc_dbc"] = truth["dc"]
    else:
        # FM: instantaneous frequency = fc + dev*m(t); m has tones at 3.58 (A=.3), 2.92 (A=.02), 6.5 (A=.1)
        dev = 1.5e6
        a = {3.579545: 0.30, 2.92: 0.02, 6.5: 0.10}
        m = sum(am * np.sin(2 * np.pi * fm * 1e6 * t) for fm, am in a.items())
        ph = 2 * np.pi * np.cumsum(fc * 1e6 + dev * m) / (fs * 1e6)
        x = np.exp(1j * ph)
        truth["tones_khz"] = {str(k): v * dev / 1e3 / np.sqrt(2) for k, v in a.items()}
    x = x * quant_amp
    x = x + (rng.normal(0, 3.0, n) + 1j * rng.normal(0, 3.0, n))
    iq = np.zeros((n, 4), "<i2")
    iq[:, 0] = np.clip(np.round(x.real), -32768, 32767)
    iq[:, 1] = np.clip(np.round(x.imag), -32768, 32767)
    return iq.tobytes(), truth


def selftest():
    import tempfile
    ok = True

    def chk(label, cond, extra=""):
        nonlocal ok
        print("  [%s] %s %s" % ("ok" if cond else "FAIL", label, extra))
        ok &= bool(cond)

    d = pathlib.Path(tempfile.mkdtemp(prefix="iqq_", dir=None))
    data, tr = synth("carrier")
    pth = d / "synth_carrier.bin"
    pth.write_bytes(data)
    x, info = load_iq(pth, "dump", 2)
    r = analyse(x, 15.36, "carrier", esp_offset=None)
    print("self-test carrier (truth: fc=+2.000, mirror -50, spurs -52/-60/-55 dBc, aud_lo -30, DC %.1f dBc)" % tr["dc_dbc"])
    chk("carrier freq", abs(r["carrier_offset_mhz"] - 2.0) < 0.005, str(r["carrier_offset_mhz"]))
    chk("mirror -50 dBc", abs(r["mirror"].get("dbc", 99) + 50) < 1.5, str(r["mirror"].get("dbc")))
    chk("DC level", abs(r["dc"]["dbc"] - tr["dc_dbc"]) < 1.5, str(r["dc"]["dbc"]))
    sp = {round(s["rel_carrier_mhz"], 1): s["dbc"] for s in r["spurs"]}
    for fo, lv in ((-1.3, -52.0), (0.8, -60.0), (3.1, -55.0)):
        chk("spur %+.1f MHz" % fo, fo in sp and abs(sp[fo] - lv) < 1.5, str(sp.get(fo)))
    chk("audio lower sideband -30", abs(r["audio_sidebands"]["-1.0"].get("dbc", 99) + 30) < 1.5,
        str(r["audio_sidebands"]["-1.0"]))
    chk("upper sideband flagged as outside the window", "note" in r["audio_sidebands"]["+1.0"])
    print_report(r, "synthetic carrier")

    data, tr = synth("fm", fc=0.0)
    pth = d / "synth_fm.bin"
    pth.write_bytes(data)
    x, info = load_iq(pth, "dump", 2)
    r = analyse(x, 15.36, "bars")
    print("self-test FM (truth rms deviation kHz: %s)" % {k: round(v, 1) for k, v in tr["tones_khz"].items()})
    dm = r["demod"]
    chk("3.58 line", abs(dm["fsc_3.58"]["rms_dev_khz"] - tr["tones_khz"]["3.579545"]) < 0.06 * tr["tones_khz"]["3.579545"],
        str(dm["fsc_3.58"]["rms_dev_khz"]))
    chk("2.92 beat", abs(dm["beat_2.92"]["rms_dev_khz"] - tr["tones_khz"]["2.92"]) < 0.1 * tr["tones_khz"]["2.92"] + 0.5,
        str(dm["beat_2.92"]["rms_dev_khz"]))
    chk("6.5 line", abs(dm["audio_6.5"]["rms_dev_khz"] - tr["tones_khz"]["6.5"]) < 0.1 * tr["tones_khz"]["6.5"],
        str(dm["audio_6.5"]["rms_dev_khz"]))
    print_report(r, "synthetic FM")
    # ZOH detection
    zi = np.frombuffer(data, "<i2").reshape(-1, 4).copy()
    zi[1::2, :2] = zi[0::2, :2][: len(zi[1::2])]
    (d / "zoh.bin").write_bytes(zi.tobytes())
    _, info = load_iq(d / "zoh.bin", "dump", 2)
    chk("ZOH duplicate warning", "warning_zoh" in info)
    print("self-test %s (files in %s)" % ("PASSED" if ok else "FAILED", d))
    return 0 if ok else 1


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("file", nargs="?")
    ap.add_argument("--fs", type=float, default=15.36, help="sample rate MSPS (15.36 = bw code 4, tap 1)")
    ap.add_argument("--ant", type=int, default=2, choices=(2, 3))
    ap.add_argument("--fmt", default="dump", choices=("dump", "cs16"))
    ap.add_argument("--mode", default="carrier", choices=("carrier", "bars"),
                    help="carrier: plain tone (CW spurs); bars: wideband FM video/audio")
    ap.add_argument("--nfft", type=int, default=8192)
    ap.add_argument("--esp-offset", type=float, default=None,
                    help="ESP 'bars offset' in MHz (fundamental domain; default preset 16): predicts LO leak at "
                         "carrier-2*off and image at carrier-4*off on the 2nd harmonic")
    ap.add_argument("--audio-mhz", type=float, default=6.5)
    ap.add_argument("--spur-thr", type=float, default=8.0, help="dB over local floor to count as a spur")
    ap.add_argument("--wrap-offset", type=int, default=None, help="ring wrap byte offset (rsp.status) if the dump wrapped")
    ap.add_argument("--dedupe", action="store_true", help="take every 2nd sample (two-antenna ZOH file)")
    ap.add_argument("--keep-gaps", action="store_true", help="do not cut to the longest non-zero run")
    ap.add_argument("--json", action="store_true")
    ap.add_argument("--png", default=None)
    ap.add_argument("--selftest", action="store_true")
    a = ap.parse_args()
    if a.selftest:
        return selftest()
    if not a.file:
        ap.error("need a file or --selftest")
    x, info = load_iq(a.file, a.fmt, a.ant, a.wrap_offset)
    if a.dedupe:
        x = x[::2]
    if not a.keep_gaps:
        x, gi = longest_active_run(x)
        info.update(gi)
    for k, v in info.items():
        if k.startswith("warning"):
            print("WARNING:", v)
    if len(x) < 4 * a.nfft:
        print("too short after trimming (%d samples)" % len(x))
        return 2
    r = analyse(x, a.fs, a.mode, a.nfft, a.esp_offset, a.audio_mhz, spur_thr=a.spur_thr)
    r["load"] = info
    print_report(r, a.file)
    if a.png:
        make_png(r, a.png, a.file)
    if a.json:
        r.pop("_psd")
        print(json.dumps(r, indent=1))
    return 0


if __name__ == "__main__":
    sys.exit(main())
