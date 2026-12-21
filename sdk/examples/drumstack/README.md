# drumstack

A six-voice drum machine with the drum voices of the LXR-02 firmware: three drums, a snare,
a cymbal and a hi-hat, each with the LXR's settings (0..127, as on the LXR), and a 16-step
sequencer on the touch keys. GPL-3.0-only: see [NOTICE.md](NOTICE.md).

## Controls

Two pages: the **main page** shows all six voices; the **edit page** shows one voice's
settings.

| Control | Main page | Edit page |
|---|---|---|
| tap **OSC**, **LFO**, **FILTER**, **AMP**, **ARP**, **SETTINGS** | select DRUM 1, DRUM 2, DRUM 3, SNARE, CYMBAL or HAT: its steps on the keys. Tap the selected voice again: edit it | open the category printed on the button (below) |
| **SELECT** tap | play / stop | back to the main page |
| turn **SELECT** | tempo | page, within the category |
| knobs | the analog filter over the whole mix: cutoff, resonance | the page's two settings, 0..127 |
| touch a key | add a step, or remove the one there | the same, for the voice being edited |
| hold a key, turn **SELECT** | the step's level: soft, normal, accent (hat: soft, closed, open) | the same |
| hold **SELECT**, press a voice button | mute / unmute the voice | the same: the button's voice |
| hold **SELECT**, turn | swing | the same |
| hold **SELECT**, touch a key | go to that pattern at the end of the bar | the same |
| hold a voice button, touch a key | play the voice; lower keys softer, hat: the top 4 keys open | the same: the button's voice |
| hold a voice button, hold **SELECT** 1 s | clear the voice's steps (the display counts down) | the same: the button's voice |

A voice button counts as a tap when it is let go without having been used with a key or
**SELECT**, so holding the selected voice to play it does not open its edit page. To edit
another voice, tap **SELECT** to go back to the main page, then tap the voice twice.

**Button lights**: a voice's button flashes when the voice plays. On the main page the
selected voice's button is lit and goes dark when the voice plays. On the edit page only the
open category's button is lit.

After a change of page or voice, a knob does nothing until it has moved about 90 of 4095:
values do not jump. While it waits, a tick through the value bar shows where the knob
points. The analog filter keeps its setting while an edit page is open.

### The edit page

![drumstack's edit page: SNARE, AMP category, first PITCH page](../../../docs/assets/shots/drumstack-edit.png)

The display is laid out as the controls lie around it: **SELECT**, which turns the pages,
on the left; the cutoff knob in the middle; the resonance knob on the right.

| Row | Left | Middle | Right |
|---|---|---|---|
| 1 | voice | cutoff knob: setting name | resonance knob: setting name |
| 2 | page name | value | value |
| 3 | a dot per page of the category, the open one taller | a bar up to the value | a bar up to the value |
| 4 | the voice's 16 steps, as on the main page | | |

On the edit page the buttons choose a category, named by the button's own label. Each
category holds the same kinds of page for every voice. The category and the page within it
are kept when you leave, so the next voice opens on the same kind of page.

| Button | DRUM 1-3 | SNARE | CYMBAL, HAT |
|---|---|---|---|
| **OSC** | TUNE: PITCH, FINE · OSC: WAVE, PWM · FM: AMNT, PITCH · FM: MODE, WAVE2 | TUNE · OSC · NOISE: NOISE, MIX | TUNE · OSC · FM: WAVE2, WAVE3 · FM: M1TUN, M2TUN · FM: M1AMT, M2AMT |
| **LFO** | LFO: WAVE, AMNT · RATE: RATE, SYNC · DEST: VOICE, DEST · RTRIG: RTRIG, PHASE | the same | the same |
| **FILTER** | FILT: CUT, RESO · FILT: TYPE, DRIVE | the same | the same |
| **AMP** | AMP: ATTCK, DECAY · AMP: SLOPE · PITCH: AMNT, DECAY · PITCH: SLOPE | AMP · AMP: SLOPE, REPT · PITCH · PITCH | AMP · AMP: SLOPE, REPT (hat: SLOPE, OPEN) |
| **ARP** | CLICK: TYPE, TUNE · CLICK: LEVEL | the same | the same |
| **SETTINGS** | LEVEL: VOL, VELO · FX: DIST | the same | the same |

On the AMP pages the knobs keep their jobs: the cutoff knob sets the attack (AMP) or the
amount (PITCH) on the first page and the slope on the second; the resonance knob sets the
decay.

PITCH on the TUNE page: the main oscillator's note. PITCH on the FM page: the modulating
oscillator's own note, 0..127, set apart from the main oscillator's. AMNT: FM amount, or
pitch envelope amount. MODE: FM or MIX of the two oscillators. M1, M2: the cymbal's and
hat's two modulating oscillators. REPT: repeats (snare roll, cymbal). OPEN: the open hat's
decay. CLICK TYPE, TUNE, LEVEL: the transient sample, its pitch, its level. VELO: whether
the step level sets the voice's level.

### LFOs

Each voice has one LFO, as on the LXR. It moves one setting of any voice up and down
around the value set for it.

| Setting | Values |
|---|---|
| WAVE | SIN, TRI, SAWUP, SAWDN, RECT (square), RAND (a random step per cycle), EXPUP, EXPDN |
| AMNT | 0..127: how far the setting moves, up to its whole range each way |
| RATE | 0.0001 to 200 Hz, shown in Hz. The LXR's curve: 16 ≈ 0.47 Hz, 32 ≈ 3.4 Hz, 64 ≈ 26 Hz. Shows SYNC while SYNC is on |
| SYNC | OFF, or 4/1, 2/1, 1/1, 1/2, 1/3, 1/4, 1/6, 1/8, 1/12, 1/16, 1/32 of a bar at the tempo; RATE then does nothing |
| VOICE | the voice whose setting it moves, or SUM: the mix's analog filter; starts as the LFO's own voice |
| DEST | OFF, or a setting of that voice, in the order of the buttons and pages. With VOICE SUM: OFF, CUT, RESO |
| RTRIG | OFF, or the voice whose hits restart the LFO |
| PHASE | 0..127: where a restart sets the LFO in its cycle |

DEST names tell apart settings that share a label on their own pages: PDEC, PAMT, PSLOP
(pitch envelope), FMAMT, FMPIT (FM), FTYPE (filter type), CLICK, CTUNE, CLVL (the click),
and LWAVE, LAMNT, LRATE, LSYNC, LRTRG, LPHAS (the target voice's own LFO). Changing VOICE
keeps DEST on the same setting when the new voice has it, and sets it to OFF when not; the
DEST knob then waits to be moved again. Setting DEST to OFF, or to another setting, puts the
setting it leaves back to its own value.

With VOICE **SUM**, DEST CUT and RESO move the analog filter that the knobs set on the main
page, around the knobs' values, so the knobs still set the centre while an LFO moves it.
Turning VOICE between a voice and SUM keeps a filter target a filter target: the voice's
CUT becomes the mix's CUT, and back. The analog filter is set once per audio block (2 ms),
in its own 0..1000 steps; the LXR has no such target.

The LFOs step once per 2 ms audio block, 500 times a second (the LXR: 690). A setting with
fewer steps than 0..127 (WAVE, TYPE, MODE) is moved around its value as a fraction of its
own range; the LXR divides it by 127 instead, so there it stays near its first value. The
random wave differs per power-on.

Patterns 1 to 5 are factory patterns; pattern 5 plays each voice once, one after another.
Patterns and settings are lost at power-off.

## The voices

| Voice | Made of |
|---|---|
| DRUM 1-3 | an oscillator (sine, triangle, saw, square, noise) with a pitch envelope, FM from a second sine, a filter (LP, HP, BP, notch, peak, two-pole LP) and a transient sample |
| SNARE | a tone oscillator, filtered noise and a transient sample |
| CYMBAL, HAT | three oscillators, two of them frequency-modulating the third, through a filter; the hat has a closed and an open decay |

All voices have attack, decay and slope, distortion, volume and velocity. The start values are
the LXR's init kit, decoded from its `initKit.c`; they were not tuned by ear on the JT-4000.

## Differences from the LXR

The LXR runs at 44.14 kHz; drumstack runs at 32 kHz. The LXR reads its saw, square and
triangle from band-limited tables, 11 per wave (one per octave, 1024 samples each), and
its sine from an 8 KB table. drumstack uses:

- **sine**: the SDK's `jt_osc`. It measured the same as the LXR's table: aliasing below
  −87 dB up to 880 Hz, −62 dB at 3.5 to 7 kHz (the LXR: −85 to −92 dB).
- **saw, square, triangle**: the LXR's own tables, but only tables 4 to 10 (43 KB,
  `wavetables.h`). Below 440 Hz the LXR's table index wraps round to table 4, so it never
  reads tables 0 to 3.

The firmware is 89 KB of the 96 KiB flash.

### jt_osc for saw, square and triangle: tried and rejected

A first version used `jt_osc` for all four waves, which left out all 76 KB of oscillator
tables. In the WAVs, the user heard a high buzz on top of the saw, square, PWM and FM
kicks, more highs, and a much quieter `cymbal_saws` (2026-12-21). The measurements, on the
steady part of a 49 Hz saw kick, 4 to 16 kHz, re the whole hit:

| | LXR tables | `jt_osc` |
|---|---|---|
| harmonics | −47 dB | −29 dB |
| aliasing | −59 dB | −38 dB |

- **More highs**: the LXR's table 4 has 70 harmonics, so a 49 Hz saw stops at 3.4 kHz;
  `jt_osc`'s PolyBLEP saw keeps every harmonic up to 16 kHz.
- **Buzz**: PolyBLEP leaves aliasing 21 dB above the tables'. The aliases fall between the
  harmonics, so they sound as a buzz rather than as brightness.
- **Quieter cymbal**: the LXR's tables are normalized to full scale, so a table with one
  or two harmonics has a fundamental of 0.77 to 1.0 instead of a saw's 0.637 (+1.6 to
  +3.9 dB). PolyBLEP loses level at high pitch instead: −1.4 dB at 7 kHz, −4.6 dB at
  12.5 kHz. At the cymbal's pitches the two add up to 5 to 9 dB; `cymbal_saws` measured
  −4.7 dB against the LXR with `jt_osc`, +1.6 dB with the tables.
- **Triangle**: the same harmonics in both; `jt_osc`'s naive triangle aliases 6 to 15 dB
  more, at −77 to −87 dB. The tables are used for it as well, to stay identical.

`-DLXR_JT_OSC` builds that version again.

### Measuring

`compare/run.sh` builds the LXR's own `Oscillator.c` and `wavetable.c` from the LXR source
next to builds of `lxr.c`, and measures them:

```bash
examples/drumstack/compare/run.sh ../../lxr-desktop-app
```

It writes each test hit three times to `build/drumstack-compare/wav/`, at their own
levels: `_1_lxr_44k` (the LXR's code), `_2_firmware_32k` (drumstack), `_3_jt_osc_32k` (the
rejected version). For the aliasing it renders each hit again at 128 kHz and low-passes it,
which gives the same hit without aliasing.

Results for the firmware (simulated, 2026-12-21), against the LXR:

- **Saw, square, PWM and FM kicks**: the same loudness (±0.0 dB); within 1.2 dB per third
  octave up to 12.7 kHz.
- **Kit voices** (init kit): loudness within ±1 dB. The rest comes from the sample rate:
  snare −10 dB at 16 kHz, drum 3 −12 dB at 10 kHz, cymbal −12 dB at 1 kHz, open hat
  +8 dB at 2.5 kHz.
- **FM metals**: `cymbal_saws` +1.6 dB and +7.6 dB at 2.5 kHz, the 808-style square hat
  +4.7 dB at 3.2 kHz: FM and PWM alias strongly on the LXR as well, and more at 32 kHz.

These are measurements of the code on a computer. Whether the differences are audible
through the synth's analog filter and output is not tested.

## Level

The mix is multiplied by 0.55 and soft-clipped. Factory patterns 1 to 4 peak at 0.81 to
0.86 of full scale, pattern 5 (single voices) at 0.55, measured on the DAC output in the
simulator. The window (`tools/panel.py`) plays about 1.4 times louder, because its filter
model soft-clips again. With every setting at its maximum the output clips.

## CPU load

The six voices are computed in every block, sounding or not. The simulator's estimate of
the worst audio block: 55 to 56 % of the 2 ms, with the init kit and with every setting at
its maximum (the other examples are at 23 to 30 %). The `jt_osc` version needed up to 72 %.

## Files

| File | |
|---|---|
| `main.c` | sequencer, controls, display |
| `lxr.c`, `lxr.h` | the six voices |
| `wavetables.h` | the LXR's saw, square and triangle tables 4 to 10, made by `make_wavetables.py` from its `wavetable.c` |
| `transients.h` | 12 transient samples, made by `make_transients.py` from the LXR's `transientTables.c` |
| `compare/` | the measurement against the LXR's code |
