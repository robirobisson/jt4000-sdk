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
| turn **SELECT** | tempo (while there is no MIDI clock) | page, within the category |
| knobs | the analog filter over the whole mix: cutoff, resonance | the page's two settings, 0..127 |
| tap a key | add a step, or remove the one there, when the key is let go; held for 0.3 s it changes nothing | the same, for the voice being edited |
| hold a key, turn a knob | (the analog filter) | automate: the page's setting takes the knob's value on that step only (below) |
| hold a key, tap **SELECT** | remove the step's automation | the same |
| hold a key, turn **SELECT** | the step's level, 1 to 5 (hat: 1 to 4 closed, 5 open). Below 1 the step is off; turned up from off it is on at level 1 | the same |
| hold **SELECT**, press a voice button | mute / unmute the voice | the same: the button's voice |
| hold **SELECT**, turn | swing | the same |
| hold **SELECT**, turn a knob | the reverb all voices share: DECAY (cutoff knob), DAMP (resonance knob) | the same |
| hold **SELECT**, touch a key | go to that pattern at the end of the bar | the same |
| hold **SELECT** and the current pattern's key, tap another key | copy the pattern there, after a question (below) | the same |
| hold a voice button, touch a key | load sound preset 1 to 16 into the button's voice (below); while the sequencer is stopped, the voice plays once | the same: the button's voice |
| hold a voice button, hold **SELECT** 1 s | clear the voice's steps and their automation (the display counts down) | the same: the button's voice |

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
| **SETTINGS** | LEVEL: VOL, VELO · VMOD: AMNT, DEST · FX: DECIM, DIST · RVRB: SEND | the same | the same |

On the AMP pages the knobs keep their jobs: the cutoff knob sets the attack (AMP) or the
amount (PITCH) on the first page and the slope on the second; the resonance knob sets the
decay.

PITCH on the TUNE page: the main oscillator's note. PITCH on the FM page: the modulating
oscillator's own note, 0..127, set apart from the main oscillator's. AMNT: FM amount, or
pitch envelope amount. MODE: FM or MIX of the two oscillators. M1, M2: the cymbal's and
hat's two modulating oscillators. REPT: repeats (snare roll, cymbal). OPEN: the open hat's
decay. CLICK TYPE, TUNE, LEVEL: the transient sample, its pitch, its level. VELO: whether
the step level sets the voice's level.

### MIDI

drumstack listens on USB and, on a JT-4000M, on the MIDI socket, on every channel. On a JT-4000
Micro the same firmware uses USB only.

| Message | Effect |
|---|---|
| clock | sets the tempo and plays the steps, 6 ticks each |
| start | from step 1, on the next tick. Without a clock: after 100 ms, at drumstack's own tempo |
| stop, continue | stop; go on where it stopped |
| song position | continue starts at that step of the pattern |
| notes 36 to 41 | DRUM 1, DRUM 2, DRUM 3, SNARE, CYMBAL, HAT closed, at the note's velocity |
| note 42 | HAT open |

- Note 36 is C1 where middle C (60) is called C3; other makers call it C2. These are the notes
  the LXR lists for its voices. A note also plays a muted voice, and without step automation.
- While the socket has clock, clock, start, stop, continue and song position from USB are ignored;
  notes from USB still play. 500 ms after the socket's last tick, USB's clock counts.
- The display shows `DIN` (socket) or `USB` instead of `BPM` while a clock is there, and shows
  itself for a moment when one comes or goes. Swing works under clock too. If the clock
  disappears while playing, drumstack goes on at its last tempo after 500 ms.
- **SELECT** plays and stops under clock too: play starts step 1 on the clock's next 16th.
- Everything that arrives at the socket goes out over USB, clock and SysEx included. Messages
  from USB are not sent back.
- Two programs that both send clock to drumstack's USB port add up: it cannot tell them apart.

drumstack sends over USB (the JT-4000M's socket is an input only):

| Message | When |
|---|---|
| notes 36 to 42, channel 10 | every step that plays, and every hit played on the synth; velocities 40, 57, 80, 100 and 127 for the levels 1 to 5, the open hat (note 42) 100. Note off after 50 ms, or at the voice's next hit |
| clock | while no clock comes in, also when stopped |
| start, stop | **SELECT**, while no clock comes in |

- Notes that come in are not sent back, and muted voices send nothing.
- Start goes out right before the tick and the notes of step 1. Swing delays notes, not the clock.
- A start or stop that comes in is not sent back, but one from the socket is passed on.
- drumstack plays from power-on, before the computer sees it. A program that waits for a start
  needs **SELECT** twice: stop, play.
- A program must either send clock to drumstack or follow its clock, not both: drumstack stops
  its clock as soon as one comes in.

Measured on a JT-4000M (2026-12-22): the clock arrives at the computer at 126.02 BPM for 126,
each tick within 1.5 ms of an even grid.

The clock is read in the audio interrupt, every 2 ms. Measured on a JT-4000M (2026-12-22): with
clock from a computer over USB at 90, 126.4 and 174 BPM, a step was reported back 0.3 to 4.6 ms
after its tick was sent, the median below 2 ms; with a device at the socket, 0 to 1.6 ms after
the tick came out of USB.

### Copying a pattern

Hold **SELECT**, then the key of the current pattern (the display shows COPY 1 TO ?), and tap
the key of the slot to copy to. The display asks, for example COPY 1 TO 6?, and waits:

- Press **SELECT** again: the pattern is copied. When **SELECT** is let go, the copy becomes the
  current pattern. It has the same steps, so it takes over at once, in the middle of the bar.
- Press one of the six voice buttons: nothing is copied. The button does nothing else.

The copy has all six voices' steps, their levels and their automation, and replaces what was
in the slot. Keys and turning **SELECT** do nothing while the question is open; the sequencer
plays on. If the automation does not fit in what is left of the 1024 values, the display
shows AUTOMATION FULL and nothing is copied.

### Step automation

![drumstack's edit page with step 5 of the snare held: PITCH automated to 48](../../../docs/assets/shots/drumstack-automation.png)

A step can play its voice with other settings than the voice's own. On the edit page, hold
the step's key and turn a knob: the value goes to that step, and the voice keeps its own.
While a key is held (0.3 s, or as soon as a knob writes), the display shows ST and the
step's number in place of the voice and the step's values, the automated ones inverted. An automated step has an x in its box, on both pages.

- The step's values start with its hit and last until the voice's **next hit**, not the next
  of the 16 steps: a long decay on one step rings on over the empty steps after it.
- One step can hold any number of settings. Hold it again on another page to add more; a
  button tapped while the key is held changes the category.
- Several keys held together take the same value. Once a key has been held for 0.3 s, a
  neighbour brushed for less than that takes none.
- LFOs and the velocity target move the step's value, as they move the voice's.
- An automated step that is switched off keeps its automation and its x, and plays neither.
- The LFO's VOICE and DEST and the velocity target's DEST cannot be automated: they show a
  dash while a key is held.
- Automation belongs to the pattern. Loading a sound preset leaves it in place.
- All patterns together hold 1024 automated values. When none is left, the display shows
  FULL in place of the page name and the value is not stored.

The LXR automates two settings per step; drumstack's lists are its own.

### Reverb

![SELECT held: the reverb's DECAY and DAMP](../../../docs/assets/shots/drumstack-reverb.png)

One reverb for all voices, the SDK's `jt_reverb_t`. Each voice has its own **SEND** (SETTINGS,
RVRB page), 0..127: how much of it goes to the reverb, after its volume, distortion and
decimation. All sends are 0 at start-up; loading a sound preset leaves SEND as it is. SEND can
be automated per step, and it is a target of the LFOs and of the velocity target.

Hold **SELECT** and turn a knob, on either page, to set the reverb itself. The display shows
both settings while they change. A knob does nothing until it has moved about 90 of 4095, and
the job it had before waits until it is moved again. **SELECT** tapped without a knob leaves
the knobs as they were.

| Setting | Knob | At start-up | Values |
|---|---|---|---|
| DECAY | cutoff | 40 | 0..127: the tail falls by 60 dB in 0.5 s (0), 0.7 s (40), 1.2 s (80), 3.7 s (127), at DAMP 0 |
| DAMP | resonance | 50 | 0..127: how fast the tail loses its highs; at 127 it is also up to a third shorter |

DECAY and DAMP belong to no pattern and cannot be automated. At SEND 127 a snare's tail is
about 6 dB below the snare. The tail goes through the analog filter with the rest of the mix,
so a closed filter darkens it as well. The reverb runs at 16 kHz and holds nothing above 8 kHz.

### Decimation

**DECIM** (SETTINGS, FX page) lowers the sample rate of one voice: a sample and hold after
the voice, before the mix, as the LXR's mixer does it. The display shows the rate the voice
is left with. 0 is OFF; 1 to 127 run from 16 kHz down to 62.5 Hz, one octave every 16 steps:
11 ≈ 10 kHz, 21 ≈ 6.6 kHz, 48 ≈ 2 kHz, 64 = 1 kHz, 96 ≈ 245 Hz. Each step lowers the rate by
4.5 %, so the effect grows evenly as the knob turns clockwise.

The LXR's curve runs the other way (127 off) and spends most of its range above 10 kHz,
where the effect is hardly heard; above 115 its rate is beyond 32 kHz. Its 0 holds the last
sample and silences the voice; drumstack has no such value. `make_presets.py` converts the
kits' values to the nearest rate on drumstack's scale: in the 16 kits only Loadin's snare
decimates audibly (DECIM 12, about 9.9 kHz); the others were above 22 kHz and become OFF.
DECIM is also an LFO target. The LXR's decimation of the whole mix is not ported.

### Velocity target

Each voice has one: **VMOD** (SETTINGS) holds **AMNT** (cutoff knob) and **DEST**
(resonance knob), the setting the step's level moves. DEST lists the voice's own settings,
as the LFO's DEST does, without the velocity amount. At each hit, before the voice starts,
the setting is set to

    stored + AMNT × (2 × velocity / 127 − 1)       (both as 0..1 of the setting's range)

and stays there until the next hit, a turn of that setting's knob, or an LFO on the same
setting, which writes over it at the next 2 ms block (the LXR's LFO also writes every
block). This is the LXR's `modNode_updateValue`. Velocity 64 leaves the setting where it
is; the amount cannot be negative, so a harder hit always raises it. With drumstack's step
levels (velocities 40, 57, 80, 100, 127) the setting moves by −0.37, −0.10, +0.26, +0.57 and
+1.0 × AMNT. The open hat is velocity 100.

The LXR's list also has other voices' settings. Drumstack keeps the target on the voice's
own settings, as a preset is loaded into one voice. The velocity amount is an LFO target.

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

### Sound presets

![The preset display: SNARE SOUND 3, Simmoner, key 3 filled](../../../docs/assets/shots/drumstack-presets.png)

Each voice has 16 sound presets, one on each key. Hold a voice button: after 0.3 s the
display shows the voice's preset, its kit's name and its key on a drawn keyboard. Touch a
key while holding the button: the voice takes that preset, and the display shows it for
0.9 s. The voice keeps its steps; the other voices keep their sounds. START means the
voice still has the sound it started with.

Preset n of every voice is that voice's sound in one LXR-02 factory kit:

| Key | Kit | Why |
|---|---|---|
| 1 | Initkit | the LXR's start kit: drumstack's start sound, with VELO as the kit has it |
| 2 | Drumtrix | no FX; sine drums with rim and tom clicks |
| 3 | Simmoner | no FX; sine toms with long decays, five click types |
| 4 | Junglist | nothing lost; short kick, long toms |
| 5 | Schiebt | no FX; sine kick, long low drum 3 |
| 6 | Lectro | no FX, little distortion; high tom, long open hat |
| 7 | Stomp | no FX; square-wave toms |
| 8 | Kraftwok | light FX only; PWM drum, long noise cymbal |
| 9 | Metroid | no FX; square kick, PWM toms |
| 10 | Tetrix | no FX; square and PWM, five LFOs |
| 11 | MillsBel | light FX; sine cymbal, long tom |
| 12 | Loadin | sine, square and saw toms at one pitch |
| 13 | Boom ! | high square tom, three noise oscillators in the cymbal |
| 14 | Broke | very long low toms and cymbal |
| 15 | Steelbar | five LFOs, metallic settings |
| 16 | 8-bit | saw, square and PWM |

The kits were chosen from their settings, not by ear: none uses the LXR's sample
oscillator, and each loses little without the LXR's master FX. 11 of the
16 use the master FX on the LXR, so they sound drier here.

A preset holds every setting drumstack has for its voice except SEND. Of the 96 sounds, only the
MillsBel and Steelbar cymbals set a velocity target (attack), both with amount 0. A kit's
LFO or velocity target on another voice, or on a
setting drumstack lacks (pan), is dropped, since a preset is loaded into one voice alone:
17 LFO targets in these 16 kits (`make_presets.py` lists them). A click wave beyond the
LXR's 14 becomes SNP, as the LXR does (`transient_setWaveform`).

**Making the presets.** The kits are Erica Synths', and their download has no licence, so
neither they nor `presets.h` are in git. Without `presets.h` the firmware builds with no
presets and holding a voice shows NO PRESETS. To make it:

1. Download **Factory SD content** (`LXR_factory_SD_image_06.07.zip`) from the LXR-02's
   product page on ericasynths.lv, and unpack the folders `PROJ00` to `PROJ05` into
   `examples/drumstack/lxr_sd/`.
2. From `sdk/`: `uv run python examples/drumstack/make_presets.py --lxr <lxr-desktop-app> --sd examples/drumstack/lxr_sd`
3. Build. The presets take 3.5 KB of flash.

A firmware built with `presets.h` contains the kits' settings: whether it may be passed on
depends on Erica Synths' terms for the kits, not on the GPL.

Patterns 1 to 5 are factory patterns; pattern 5 plays each voice once, one after another.
Patterns and settings are lost at power-off.

## The voices

| Voice | Made of |
|---|---|
| DRUM 1-3 | an oscillator (sine, triangle, saw, square, noise) with a pitch envelope, FM from a second sine, a filter (LP, HP, BP, notch, peak, two-pole LP) and a transient sample |
| SNARE | a tone oscillator, filtered noise and a transient sample |
| CYMBAL, HAT | three oscillators, two of them frequency-modulating the third, through a filter; the hat has a closed and an open decay |

All voices have attack, decay and slope, distortion, volume and velocity. The start values are
the LXR's init kit, decoded from its `initKit.c`; they were not tuned by ear on the JT-4000,
and neither were the presets.

## The LXR's master FX

The LXR has one master effect slot (`FxBus.c`); each voice is sent to it by setting its
output to FX. The slot holds one of: **drive** (tube, fold or clip), **ring modulator**,
**compressor** or **delay** (normal or ping-pong), with a dry/wet mix and up to four
settings. A plate reverb is in the source but switched off (`USE_REVERB 0` in `FxBus.h`).
drumstack has none of them, and the presets keep neither the kit's effect settings nor
which voices it sends there. Drumstack's reverb is its own (see Reverb).

## Differences from the LXR

The LXR runs at 44.14 kHz; drumstack runs at 32 kHz. The LXR reads its saw, square and
triangle from band-limited tables, 11 per wave (one per octave, 1024 samples each), and
its sine from an 8 KB table. drumstack uses:

- **sine**: the SDK's `jt_osc`. It measured the same as the LXR's table: aliasing below
  −87 dB up to 880 Hz, −62 dB at 3.5 to 7 kHz (the LXR: −85 to −92 dB).
- **saw, square, triangle**: the LXR's own tables, but only tables 4 to 10 (36 KB,
  `wavetables.h`; the second half of each saw table is its first half backwards with the sign turned,
  so it is not stored). Below 440 Hz the LXR's table index wraps round to table 4, so it never
  reads tables 0 to 3.

The voice filters keep each cutoff's frequency in Hz, up to 14.4 kHz. The LXR's filter
runs away at high resonance once its cutoff passes 0.22 of the sample rate, which at
44.14 kHz is 9.7 kHz but at 32 kHz is 7.0 kHz. Above 7.0 kHz drumstack caps the resonance:
from 127 down to about 36 at 14.4 kHz. Without the cap, Simmoner's cymbal and Steelbar's
snare produced NaN samples (measured in the host build; 188,496 filter settings now stay
stable with full-scale noise and squares).

Cymbals and hats have most of their energy above 10 kHz (Lectro's hat 80 %). The kits'
balance is the LXR's own: at 44.14 kHz they measure within 1 dB of drumstack's 32 kHz
levels. On the synth they also lose highs on the way out: holding each sample for 1/32000 s
costs 3 dB at 10 kHz and 6 dB at 14 kHz, and the analog filter (cutoff knob) comes after
that. With the cutoff knob below fully open, the hats lose most of their level.

The firmware is 90.8 KiB of the 96 KiB flash with the presets: about 5.2 KiB are free. `main.c` is
compiled for size, which saves 2 KB; the voices in `lxr.c` are compiled for speed.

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

## Step levels

A step has one of five levels, drawn as a box filled 1, 3, 5, 7 or 9 pixels high. They are
velocities 40, 57, 80, 100 and 127, about 3, 3, 2 and 2 dB apart; 2, 4 and 5 are the
velocities of the earlier soft, normal and accent, so the factory patterns sound as before
(`o` is level 2, `x` 4, `X` 5). A new step takes the level the last
adjusted step was left at, 4 at start-up; a step turned off does not count. On
the hat, 1 to 4 are closed and 5 is the open hat at velocity 100. With VELO on, the voice's
level follows the velocity before its distortion, as on the LXR, so DIST narrows the
steps: drum 1 at the start sound (DIST 63) peaks at −7.1, −4.6, −2.5, −1.2 and 0 dB, at
DIST 0 in proportion to the velocity (measured in the window, `tools/panel.py`).

## Level

The mix is multiplied by 0.55 and soft-clipped. Factory patterns 1 to 4 peak at 0.81 to
0.87 of full scale, pattern 5 (single voices) at 0.58, measured on the DAC output in the
simulator. The window (`tools/panel.py`) plays about 1.4 times louder, because its filter
model soft-clips again. With every setting at its maximum the output clips.

## CPU load

The six voices are computed in every block, sounding or not. The simulator's estimate of
the worst audio block: 66 % of the 2 ms with the factory patterns, 72 % when all six voices
change nearly every setting on the same step (the other examples are at 23 to 30 %). The
reverb takes 7 % at any SEND, 0 included.

Measured on the synth (2026-12-22, factory pattern 1), the audio interrupt takes 74 %; its worst
block with MIDI clock running takes 77.5 %. The main loop runs in the rest, so the busy waits of the I2C and display drivers take four times their
length. A turn of the loop takes 17 ms, up to 40 ms when the picture and a button light change;
it was 47 to 86 ms before the buttons' bus was run faster and unchanged pictures were skipped,
and the two presses of a quick double click then read as one.

The buttons are read every 28 to 42 ms (measured). Less than 20 ms apart, the button chip
reports a held button as let go (`docs/HARDWARE.md`); the gap in a double click is 56 to 72 ms.

## Files

| File | |
|---|---|
| `main.c` | sequencer, controls, display |
| `lxr.c`, `lxr.h` | the six voices |
| `wavetables.h` | the LXR's saw, square and triangle tables 4 to 10, made by `make_wavetables.py` from its `wavetable.c` |
| `transients.h` | 12 transient samples, made by `make_transients.py` from the LXR's `transientTables.c` |
| `compare/` | the measurement against the LXR's code |
| `make_presets.py` | writes `presets.h` from LXR-02 kit files (not in git: see Sound presets) |
