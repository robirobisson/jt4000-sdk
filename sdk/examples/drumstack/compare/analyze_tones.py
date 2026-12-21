"""Spectra of steady and FM tones from the LXR's own oscillator code at 44.14 kHz (ref44)
and 32 kHz (ref32), drumstack's firmware (fw32: the LXR's tables, jt_osc's sine) and the
rejected jt_osc version (jt32: jt_osc for every wave)."""

import glob
import os
import sys

import numpy as np

D = sys.argv[1]
RATES = {"ref44": 44140.0, "ref32": 32000.0, "fw32": 32000.0, "jt32": 32000.0}
N = 32768


def a_weight(f):
    f2 = f * f
    ra = (12194.0**2 * f2 * f2) / (
        (f2 + 20.6**2) * np.sqrt((f2 + 107.7**2) * (f2 + 737.9**2)) * (f2 + 12194.0**2)
    )
    return ra / (
        (12194.0**2 * 1000.0**4)
        / (
            (1000.0**2 + 20.6**2)
            * np.sqrt((1000.0**2 + 107.7**2) * (1000.0**2 + 737.9**2))
            * (1000.0**2 + 12194.0**2)
        )
    )


def spectrum(x, sr):
    x = x[8192 : 8192 + N].astype(float)
    n = np.arange(N)
    w = (
        0.35875
        - 0.48829 * np.cos(2 * np.pi * n / N)
        + 0.14128 * np.cos(4 * np.pi * n / N)
        - 0.01168 * np.cos(6 * np.pi * n / N)
    )
    p = np.abs(np.fft.rfft(x * w)) ** 2
    f = np.fft.rfftfreq(N, 1 / sr)
    return f, p


def split(f, p, f0, top=16000.0):
    """power on harmonics of f0 and off them, 20 Hz..top"""
    band = (f >= 20) & (f <= top)
    df = f[1] - f[0]
    k = np.round(f / f0)
    on = (np.abs(f - k * f0) <= 5 * df) & (k >= 1)
    harm = p[band & on]
    off = p[band & ~on]
    return harm.sum(), off.sum(), band, on


def harmonic_levels(f, p, f0, top=16000.0):
    df = f[1] - f[0]
    out = []
    k = 1
    while k * f0 <= top:
        m = np.abs(f - k * f0) <= 5 * df
        out.append(p[m].sum())
        k += 1
    return np.array(out)


def db(x):
    return 10 * np.log10(np.maximum(x, 1e-30))


def f0_of(name):
    if name.startswith("tone_"):
        return float(name.split("_")[2])
    parts = name.split("_")
    a = int("".join(c for c in parts[1] if c.isdigit()))
    b = int("".join(c for c in parts[3] if c.isdigit()))
    return float(np.gcd(a, b))


names = sorted(
    {os.path.basename(p).rsplit("_", 1)[0] for p in glob.glob(D + "/*_ref44.f32")}
)
print(
    f"{'case':24s} | alias re signal, A-wtd, 20 Hz-16 kHz |  harmonics up to 16 kHz: fw32 - ref44"
)
print(
    f"{'':24s} |  ref44   ref32   fw32   jt32        |  level  worst(>-40dB)   at   highest ref44 harmonic"
)
for n in names:
    f0 = f0_of(n)
    row = {}
    lv = {}
    for tag, sr in RATES.items():
        x = np.fromfile(f"{D}/{n}_{tag}.f32", dtype=np.float32)
        f, p = spectrum(x, sr)
        aw = a_weight(np.maximum(f, 1.0)) ** 2
        h, o, band, on = split(f, p * aw, f0)
        row[tag] = db(o / (h + o))
        lv[tag] = harmonic_levels(f, p, f0)
    r, j = lv["ref44"], lv["fw32"]
    m = min(len(r), len(j))
    r, j = r[:m], j[:m]
    level = db(j.sum()) - db(r.sum())
    rel_r = db(r / r.max())
    strong = rel_r > -40
    diff = db(j) - db(r)
    worst = diff[strong][np.argmax(np.abs(diff[strong]))] if strong.any() else 0
    at = (
        (np.nonzero(strong)[0][np.argmax(np.abs(diff[strong]))] + 1) * f0
        if strong.any()
        else 0
    )
    hi = (np.nonzero(rel_r > -60)[0].max() + 1) * f0
    print(
        f"{n:24s} | {row['ref44']:6.1f}  {row['ref32']:6.1f}  {row['fw32']:6.1f}  {row['jt32']:6.1f}      | {level:+5.1f}  {worst:+6.1f} dB  {at:6.0f} Hz  {hi:6.0f} Hz"
    )

print()
print(
    "brightness: A-weighted power of harmonics above the LXR's highest (-60 dB) harmonic, re the whole tone"
)
print(
    "unweighted alias re signal; strongest single alias component re the strongest harmonic"
)
for n in names:
    if not n.startswith("tone_"):
        continue
    f0 = f0_of(n)
    res = {}
    for tag, sr in RATES.items():
        x = np.fromfile(f"{D}/{n}_{tag}.f32", dtype=np.float32)
        f, p = spectrum(x, sr)
        h, o, band, on = split(f, p, f0)
        peak_alias = db(p[band & ~on].max()) - db(p[band & on].max())
        res[tag] = (db(o / (h + o)), peak_alias, f, p)
    r = harmonic_levels(res["ref44"][2], res["ref44"][3], f0)
    top = (np.nonzero(db(r / r.max()) > -60)[0].max() + 1) * f0
    bright = {}
    for tag in ("fw32", "jt32"):
        f, p = res[tag][2], res[tag][3]
        aw = a_weight(np.maximum(f, 1.0)) ** 2
        k = (f > top + f0 / 2) & (f <= 16000)
        bright[tag] = db((p * aw)[k].sum() / (p * aw)[(f >= 20) & (f <= 16000)].sum())
    print(
        f"{n:16s} alias ref44 {res['ref44'][0]:6.1f} fw32 {res['fw32'][0]:6.1f} jt32 {res['jt32'][0]:6.1f}"
        f" | peak alias ref44 {res['ref44'][1]:6.1f} fw32 {res['fw32'][1]:6.1f} jt32 {res['jt32'][1]:6.1f}"
        f" | above {top:5.0f} Hz: fw32 {bright['fw32']:6.1f} jt32 {bright['jt32']:6.1f} dB"
    )
