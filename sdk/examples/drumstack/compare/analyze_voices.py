"""Drum hits from four builds of lxr.c:

  tab44   the LXR's own table code, sine table too, at 44.14 kHz: the LXR
  fw32    the firmware: the LXR's tables, jt_osc's sine, 32 kHz
  jt32    the rejected version: jt_osc for every wave, 32 kHz
  fw128, jt128   the same two at 128 kHz with 256-sample blocks (envelopes step at the
          same times), low-passed at 15.5 kHz and taken every 4th sample: the hit with no
          aliasing

Table 1, third-octave levels of the whole hit (A-weighted, bands within 30 dB of the
loudest): loudness and the band that differs most, against tab44.
Table 2, the steady part (50-600 ms) above 4 kHz, unweighted, re the whole alias-free hit:
the true harmonics and the aliasing (32 kHz render minus the alias-free one). Not
A-weighted, because the weighting takes 30 dB off a 50 Hz kick and makes a small
difference at 1 kHz look as loud as the kick.

    analyze_voices.py <dir with the .f32 files> <dir for the WAVs>
"""

import glob
import os
import sys
import wave

import numpy as np

D, WAVDIR = sys.argv[1], sys.argv[2]
SR = {"tab44": 44140.0, "fw32": 32000.0, "jt32": 32000.0}


def a_weight(f):
    f2 = f * f
    r = (
        12194**2
        * f2
        * f2
        / (
            (f2 + 20.6**2)
            * np.sqrt((f2 + 107.7**2) * (f2 + 737.9**2))
            * (f2 + 12194**2)
        )
    )
    return (r * 1.2589) ** 2


def bands(x, sr):
    """third-octave levels in dB, A-weighted, 25 Hz..16 kHz: energy, so that the same sound
    at two sample rates gives the same levels"""
    p = np.abs(np.fft.rfft(x)) ** 2 / (len(x) * sr)
    f = np.fft.rfftfreq(len(x), 1 / sr)
    p = p * a_weight(np.maximum(f, 1.0))
    c = 1000.0 * 2.0 ** (np.arange(-16, 13) / 3)
    lv = np.array(
        [p[(f >= k * 2 ** -(1 / 6)) & (f < k * 2 ** (1 / 6))].sum() for k in c]
    )
    return c, 10 * np.log10(lv + 1e-30)


def down4(x):
    """128 kHz to 32 kHz with a brick-wall low-pass at 15.5 kHz"""
    X = np.fft.rfft(x)
    X[np.fft.rfftfreq(len(x), 1 / 128000) > 15500] = 0
    return np.fft.irfft(X, len(x))[::4]


def power(x, lo=0.0, hi=16000.0):
    p = np.abs(np.fft.rfft(x)) ** 2
    f = np.fft.rfftfreq(len(x), 1 / 32000)
    return p[(f >= lo) & (f < hi)].sum()


def db(a):
    return 10 * np.log10(a + 1e-30)


def load(n, t):
    return np.fromfile(f"{D}/{n}_{t}.f32", dtype=np.float32).astype(float)


def write_wav(path, x, sr):
    y = np.clip(x, -1, 1)  # not normalized: the three versions keep their levels
    with wave.open(path, "wb") as w:
        w.setnchannels(1)
        w.setsampwidth(2)
        w.setframerate(int(sr))
        w.writeframes((y * 32767).astype("<i2").tobytes())


os.makedirs(WAVDIR, exist_ok=True)
names = sorted(
    {os.path.basename(p).rsplit("_", 1)[0] for p in glob.glob(D + "/*_fw32.f32")}
)
print(
    f"{'':18s} | bands re tab44, A-weighted        |  50-600 ms, 4-16 kHz, re the hit"
)
print(
    f"{'hit':18s} | fw32: loudness  worst band       | harmonics: fw32  jt32 | alias: fw32  jt32  | jt32 loudness"
)
for n in names:
    x = {t: load(n, t) for t in SR}
    c, ref = bands(x["tab44"], 44140.0)
    m = ref > ref.max() - 30
    _, fw = bands(x["fw32"], 32000.0)
    _, jt = bands(x["jt32"], 32000.0)
    lin = 10 ** (ref[m] / 10)
    loud_fw = db((10 ** (fw[m] / 10)).sum()) - db(lin.sum())
    loud_jt = db((10 ** (jt[m] / 10)).sum()) - db(lin.sum())
    d = (fw - ref)[m]
    i = np.argmax(np.abs(d))
    hi = {}
    for v in ("fw", "jt"):
        a, b = x[v + "32"], down4(load(n, v + "128"))
        k = min(len(a), len(b))
        a, b = a[:k], b[:k]
        whole = power(b)
        s = slice(50 * 32, 600 * 32)
        hi[v] = (db(power(b[s], 4000) / whole), db(power(a[s] - b[s], 4000) / whole))
    print(
        f"{n:18s} | {loud_fw:+5.1f} dB  {d[i]:+6.1f} dB at {c[m][i]:5.0f} Hz"
        f" | {hi['fw'][0]:9.1f} {hi['jt'][0]:5.1f} | {hi['fw'][1]:9.1f} {hi['jt'][1]:5.1f}"
        f"  | {loud_jt:+6.1f} dB"
    )
    write_wav(f"{WAVDIR}/{n}_1_lxr_44k.wav", x["tab44"], 44140.0)
    write_wav(f"{WAVDIR}/{n}_2_firmware_32k.wav", x["fw32"], 32000.0)
    write_wav(f"{WAVDIR}/{n}_3_jt_osc_32k.wav", x["jt32"], 32000.0)
