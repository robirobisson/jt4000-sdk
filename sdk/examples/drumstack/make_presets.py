"""Write presets.h: 16 sound presets per voice, from LXR-02 kit files (.SND).

Run from sdk/:
    uv run python examples/drumstack/make_presets.py --lxr <lxr-desktop-app> --sd <SD content>

<SD content> is the LXR-02 "Factory SD content" from the LXR-02's page on ericasynths.lv,
unpacked (the folder that holds PROJ00 .. PROJ05). The kits belong to Erica Synths, so the
SD content and presets.h stay out of git (.gitignore).

A .SND file is an 8-byte name and then one byte per LXR setting, setting p at byte 8 + p
(preset_readDrumsetData in Core/Src/Preset/presetManager.c reads it into
mainParameters[], indexed by the enum in Core/Inc/Parameters.h). The LFO and velocity
targets are indices into modTargets[] (Core/Src/menu/Cc2Text.c).

Preset n of every voice is that voice's sound in KITS[n]. Settings drumstack does not play
yet (decimation, the velocity target, the send to the LXR's FX bus) are stored too. An LFO
or velocity target on another voice is dropped: a preset is loaded into one voice alone.
"""

import argparse
import math
import pathlib
import re

# The 16 kits, in key order. Chosen for using no sample oscillator and losing little
# without the LXR's FX and decimation (README, "Presets").
KITS = [
    "Initkit",
    "Drumtrix",
    "Simmoner",
    "Junglist",
    "Schiebt",
    "Lectro",
    "Stomp",
    "Kraftwok",
    "Metroid",
    "Tetrix",
    "MillsBel",
    "Loadin",
    "Boom !",
    "Broke",
    "Steelbar",
    "8-bit",
]

FX_BUS = 6  # PAR_AUDIO_OUT value "FX" (outputNames in Core/Inc/menu/MenuText.h)
TRANSIENTS = 12  # NUM_TRANSIENTS, Core/Inc/Soundengine/DSPAudio/transientTables.h
LXR_FS = 44140.0  # REAL_FS, the LXR's sample rate


def decim(v):
    """The LXR's decimation (127 off; MidiParser: valueShaperF2F(v / 127, -0.7) of 44.14
    kHz) as drumstack's DECIM (0 off; 1..127: 16 kHz down to 62.5 Hz in equal ratios), at
    the nearest rate. The LXR's 0, which holds the voice silent, becomes 127."""
    k = 2 * -0.7 / (1.0001 + 0.7)
    x = v / 127
    hz = (1 + k) * x / (1 + k * abs(x)) * LXR_FS
    if hz <= 0:
        return 127
    if hz >= (16000 * 32000) ** 0.5:  # nearer full rate than 16 kHz
        return 0
    return max(1, min(127, round(1 + 126 * math.log2(16000 / hz) / 8)))


def enum_index(lxr):
    src = (lxr / "Core/Inc/Parameters.h").read_text()
    body = src[src.index("PAR_NONE") :]
    body = body[: body.index("NUM_PARAMS")]
    body = re.sub(r"/\*.*?\*/", "", body, flags=re.DOTALL)
    body = re.sub(r"//[^\n]*", "", body)
    idx, n = {}, 0
    for tok in body.split(","):
        tok = tok.strip()
        if not tok:
            continue
        if "=" in tok:
            name, val = [t.strip() for t in tok.split("=")]
            n = idx[val] if val in idx else int(val, 0)
        else:
            name = tok
        idx[name] = n
        n += 1
    return idx


def mod_targets(lxr):
    src = (lxr / "Core/Src/menu/Cc2Text.c").read_text()
    s = src[src.index("const ModTarg modTargets[]") :]
    s = re.sub(r"//[^\n]*", "", s[: s.index("};")])
    return re.findall(r"\{\s*\w+\s*,\s*(PAR_\w+)\s*\}", s)


def lxr_map():
    """LXR parameter name -> (voice 0..5, drumstack setting)."""
    m = {}

    def put(p, names):
        for d, n in enumerate(names):
            if n:
                m[n] = (d, p)

    def six(f):
        return [f(i) for i in range(1, 7)]

    put(
        "P_WAVE",
        [
            "PAR_OSC_WAVE_DRUM1",
            "PAR_OSC_WAVE_DRUM2",
            "PAR_OSC_WAVE_DRUM3",
            "PAR_OSC_WAVE_SNARE",
            "PAR_WAVE1_CYM",
            "PAR_WAVE1_HH",
        ],
    )
    put("P_COARSE", six(lambda i: f"PAR_COARSE{i}"))
    put("P_FINE", six(lambda i: f"PAR_FINE{i}"))
    put(
        "P_WAVE2",
        [
            "PAR_MOD_WAVE_DRUM1",
            "PAR_MOD_WAVE_DRUM2",
            "PAR_MOD_WAVE_DRUM3",
            None,
            "PAR_WAVE2_CYM",
            "PAR_WAVE2_HH",
        ],
    )
    put("P_WAVE3", [None] * 4 + ["PAR_WAVE3_CYM", "PAR_WAVE3_HH"])
    put("P_NOISEF", [None] * 3 + ["PAR_NOISE_FREQ1"])
    put("P_MIX", [None] * 3 + ["PAR_MIX1"])
    put("P_MODF1", [None] * 4 + ["PAR_MOD_OSC_F1_CYM", "PAR_MOD_OSC_F1"])
    put("P_MODF2", [None] * 4 + ["PAR_MOD_OSC_F2_CYM", "PAR_MOD_OSC_F2"])
    put("P_MODG1", [None] * 4 + ["PAR_MOD_OSC_GAIN1_CYM", "PAR_MOD_OSC_GAIN1"])
    put("P_MODG2", [None] * 4 + ["PAR_MOD_OSC_GAIN2_CYM", "PAR_MOD_OSC_GAIN2"])
    put("P_FFREQ", six(lambda i: f"PAR_FILTER_FREQ_{i}"))
    put("P_RESO", six(lambda i: f"PAR_RESO_{i}"))
    put("P_FTYPE", six(lambda i: f"PAR_FILTER_TYPE_{i}"))
    put("P_FDRIVE", six(lambda i: f"PAR_FILTER_DRIVE_{i}"))
    put("P_ATTACK", six(lambda i: f"PAR_VELOA{i}"))
    put("P_DECAY", [f"PAR_VELOD{i}" for i in range(1, 6)] + ["PAR_VELOD6_CLOSED"])
    put("P_DECAY_OPEN", [None] * 5 + ["PAR_VELOD6_OPEN"])
    put("P_VSLOPE", six(lambda i: f"PAR_VOL_SLOPE{i}"))
    put("P_REPEAT", [None] * 3 + ["PAR_REPEAT4", "PAR_REPEAT5"])
    put("P_PDECAY", [f"PAR_MOD_EG{i}" for i in range(1, 5)])
    put("P_PAMT", [f"PAR_MODAMNT{i}" for i in range(1, 5)])
    put("P_PSLOPE", [f"PAR_PITCH_SLOPE{i}" for i in range(1, 5)])
    put("P_FMAMT", ["PAR_FMAMNT1", "PAR_FMAMNT2", "PAR_FMAMNT3"])
    put("P_FMFREQ", ["PAR_FM_FREQ1", "PAR_FM_FREQ2", "PAR_FM_FREQ3"])
    put("P_MIXMOD", ["PAR_MIX_MOD_1", "PAR_MIX_MOD_2", "PAR_MIX_MOD_3"])
    put("P_VOL", six(lambda i: f"PAR_VOL{i}"))
    put(
        "P_DIST",
        [
            "PAR_DRIVE1",
            "PAR_DRIVE2",
            "PAR_DRIVE3",
            "PAR_SNARE_DISTORTION",
            "PAR_CYMBAL_DISTORTION",
            "PAR_HAT_DISTORTION",
        ],
    )
    put("P_VELO", six(lambda i: f"PAR_VOLUME_MOD_ON_OFF{i}"))
    put("P_PWM", six(lambda i: f"PAR_PWM_{i}"))
    put("P_TWAVE", six(lambda i: f"PAR_TRANS{i}_WAVE"))
    put("P_TVOL", six(lambda i: f"PAR_TRANS{i}_VOL"))
    put("P_TFREQ", six(lambda i: f"PAR_TRANS{i}_FREQ"))
    put("P_LWAVE", six(lambda i: f"PAR_WAVE_LFO{i}"))
    put("P_LAMNT", six(lambda i: f"PAR_AMOUNT_LFO{i}"))
    put("P_LRATE", six(lambda i: f"PAR_FREQ_LFO{i}"))
    put("P_LSYNC", six(lambda i: f"PAR_SYNC_LFO{i}"))
    put("P_LRTRIG", six(lambda i: f"PAR_RETRIGGER_LFO{i}"))
    put("P_LPHASE", six(lambda i: f"PAR_OFFSET_LFO{i}"))
    put("P_DECIM", six(lambda i: f"PAR_VOICE_DECIMATION{i}"))
    put("P_VAMT", six(lambda i: f"PAR_VELO_MOD_AMT_{i}"))
    return m


def main():
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--lxr", required=True, type=pathlib.Path, help="lxr-desktop-app")
    ap.add_argument(
        "--sd", required=True, type=pathlib.Path, help="unpacked factory SD"
    )
    ap.add_argument(
        "--out",
        type=pathlib.Path,
        default=pathlib.Path(__file__).with_name("presets.h"),
    )
    a = ap.parse_args()

    idx, targets, m = enum_index(a.lxr), mod_targets(a.lxr), lxr_map()
    end = idx["PAR_ROLL"]  # END_OF_SOUND_PARAMETERS
    files = {}
    for f in sorted(a.sd.glob("PROJ0*/*.SND")):
        b = f.read_bytes()
        files.setdefault(b[:8].split(b"\0")[0].decode("latin-1").strip(), b)
    missing = [k for k in KITS if k not in files]
    if missing:
        raise SystemExit(f"kits not found in {a.sd}: {missing}")

    fields = [[p for (d, p) in m.values() if d == v] for v in range(6)]
    for f in fields:
        f += ["P_LVOICE", "P_LDEST", "P_VDEST", "P_FXSEND"]
    width = max(len(f) for f in fields)
    table = [[[0] * width for _ in KITS] for _ in range(6)]
    dropped = []
    for k, name in enumerate(KITS):
        b = files[name]
        para = list(b[8 : 8 + end]) + [0] * max(0, end - (len(b) - 8))
        for par, (d, p) in m.items():
            v = para[idx[par]]
            if p == "P_TWAVE" and v >= TRANSIENTS + 2:
                v = 0  # transient_setWaveform: beyond the list, snap
            if p == "P_DECIM":
                v = decim(v)
            table[d][k][fields[d].index(p)] = v

        def target(i, what, d, name=name):
            par = targets[i] if i < len(targets) else "PAR_NONE"
            if par == "PAR_NONE":
                return None
            tv, tp = m.get(par, (None, None))
            if tv != d:  # another voice's setting, or one drumstack lacks
                dropped.append(f"{name} {what} {d}: {par}")
                return None
            return tp

        for d in range(6):
            row = table[d][k]
            lt = target(para[idx[f"PAR_TARGET_LFO{d + 1}"]], "LFO", d)
            row[fields[d].index("P_LVOICE")] = d
            row[fields[d].index("P_LDEST")] = lt or "LXR_NO_DEST"
            vt = target(para[idx[f"PAR_VEL_DEST_{d + 1}"]], "velocity", d)
            row[fields[d].index("P_VDEST")] = f"{vt} + 1" if vt else 0
            row[fields[d].index("P_FXSEND")] = int(
                para[idx[f"PAR_AUDIO_OUT{d + 1}"]] == FX_BUS
            )

    out = [
        "/* Generated by make_presets.py from the LXR-02 factory SD content (Erica Synths).",
        " * Not in git: see the README. Included by lxr.c. */",
        f"#define LXR_PRESETS {len(KITS)}",
        f"#define PRESET_FIELDS {width}",
        "static const char PRESET_NAME[LXR_PRESETS][9] = {",
        "    " + ", ".join(f'"{n}"' for n in KITS) + "};",
        "/* the settings stored per voice, in the order of the values below; 0xFF: unused */",
        "static const uint8_t PRESET_FIELD[LXR_VOICES][PRESET_FIELDS] = {",
    ]
    for f in fields:
        out.append("    {" + ", ".join(f + ["0xFF"] * (width - len(f))) + "},")
    out += [
        "};",
        "static const uint8_t PRESET[LXR_VOICES][LXR_PRESETS][PRESET_FIELDS] = {",
    ]
    for d in range(6):
        out.append("    {")
        for k, name in enumerate(KITS):
            out.append(
                "        {"
                + ", ".join(str(v) for v in table[d][k])
                + "},   /* "
                + name
                + " */"
            )
        out.append("    },")
    out.append("};")
    a.out.write_text("\n".join(out) + "\n")
    print(f"wrote {a.out}: {len(KITS)} presets x 6 voices x {width} settings")
    for x in dropped:
        print("dropped target:", x)


if __name__ == "__main__":
    main()
