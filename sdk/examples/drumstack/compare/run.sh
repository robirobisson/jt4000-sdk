#!/bin/sh
# Measure drumstack's voices against the LXR-02's own oscillator code and tables
# (44.14 kHz), compiled from the LXR firmware's source, and against the jt_osc version.
#
#   cd sdk && examples/drumstack/compare/run.sh <path to lxr-desktop-app>
#
# Prints two tables and writes WAVs of every drum hit to build/drumstack-compare/wav.
# Needs cc and Python with numpy (PYTHON, default "uv run --with numpy python").
set -e
[ -d "$1/Core/Src/Soundengine" ] || { echo "usage: $0 <lxr-desktop-app>"; exit 1; }
LXR="$1/Core"
HERE=examples/drumstack/compare
OUT=build/drumstack-compare
PY=${PYTHON:-uv run --with numpy python}
mkdir -p "$OUT/obj" "$OUT/tones" "$OUT/voices"
LXRCC="cc -c -O2 -w -D__attribute__(x)= -I$HERE/shim -I$LXR/Inc"
$LXRCC "$LXR/Src/Soundengine/DSPAudio/Oscillator.c" -o "$OUT/obj/Oscillator.o"
$LXRCC "$LXR/Src/Soundengine/DSPAudio/wavetable.c" -o "$OUT/obj/wavetable.o"
$LXRCC "$HERE/osc_ref.c" -o "$OUT/obj/osc_ref.o"

# builds of lxr.c: fw (the firmware: the LXR's tables, jt_osc's sine), jt (jt_osc for
# every wave, the version that was tried and rejected), tab (the LXR's own code for every
# wave). 44 and 32 are the sample rate in kHz; 128 is 128 kHz with 256-sample blocks, so
# that envelopes step at the same times, for an alias-free reference.
build() {   # name, program, flags
    cc -O2 -Wall -Wextra -Wno-unused-function -DJT_HOST $3 -Iinclude -Iexamples/drumstack \
        "$HERE/$2.c" src/dsp.c "$OUT/obj/osc_ref.o" "$OUT/obj/Oscillator.o" "$OUT/obj/wavetable.o" -o "$OUT/obj/$2_$1"
}
build fw32 tones ""
build jt32 tones "-DLXR_JT_OSC"
build fw32 voices ""
build jt32 voices "-DLXR_JT_OSC"
build tab44 voices "-DLXR_SR=44140.0f -DLXR_TABLE_OSC"
build fw128 voices "-DLXR_SR=128000.0f -DBLOCK=256"
build jt128 voices "-DLXR_SR=128000.0f -DBLOCK=256 -DLXR_JT_OSC"
"$OUT/obj/tones_fw32" "$OUT/tones" fw32 ref
"$OUT/obj/tones_jt32" "$OUT/tones" jt32
for v in fw32 jt32 tab44 fw128 jt128; do "$OUT/obj/voices_$v" "$OUT/voices" $v; done
$PY "$HERE/analyze_tones.py" "$OUT/tones"
$PY "$HERE/analyze_voices.py" "$OUT/voices" "$OUT/wav"
