# drone: an additive drone of up to four notes

It sounds all the time: up to four notes, each made of 16 sine partials. The 16 touch keys
are those 16 partials, or 16 of something else, depending on the open page. Six buttons open
six pages, the two knobs shape the open page, and the display draws what you are changing.

```sh
make APP=drone flash
```

| Page (button) | Keys | CUTOFF knob | RESONANCE knob | SELECT turn |
|---|---|---|---|---|
| PARTIALS (OSC) | Partial on / off. Hold keys and turn SELECT: their level, in 16 steps | Tilt: dark to bright | Odd / even balance | Transpose |
| MOTION (LFO) | Which partials breathe | Rate | Depth | Transpose |
| FILTER | 16 steps that pulse the analog filter | Cutoff | Resonance | Pulse speed (see below) |
| FILTER held again | | Pulse attack, 0 to 500 ms | Pulse decay, 50 ms to 4 s | Pulse amount, 0 to 100 % |
| WARP (AMP) | Which partials beat | Stretch: squeezed, harmonic, bell | Fold | Transpose |
| CHORD (ARP) | The notes, up to four | Spread | Drift | Transpose |
| SPACE (SETTINGS) | 16 scenes: tap to morph to one, hold a second to store | Reverb | Echo | Morph time |

"FILTER held again" means pressed and held while the FILTER page is open. The press that opens
the page from another one only opens it, however long it is held.

SELECT press silences it and brings it back. With FILTER held again, SELECT press switches the
steps between **free** and **synced** instead:

| Mode | Pulse speed (SELECT turn on FILTER) | Start-up value |
|---|---|---|
| Free | Time of a step, 40 ms to 2 s | 220 ms |
| Synced | Drone's tempo, 30 to 300 BPM, 1 BPM a click; a step is a 16th note | 120 BPM |
| Synced, MIDI clock arriving | Length of a step, 1/16 to 16/16, one 16th a click | 1/16 |

Drone starts free. In synced mode a MIDI clock takes over as soon as its ticks arrive, and
drone's own tempo returns 0.5 s after the last tick. A start message makes the next tick
step 1. Clock ticks are read in the main loop, so a step lands up to one turn of it after its
tick (turn times: "Reading the controls"). Free mode ignores the clock.
The mode, tempo and step lengths belong to the firmware, not to a scene. After a turn, a
mode change, or the clock coming or going, the FILTER page shows the timing for 1.5 s:
`FREE  220 ms`, `SYNC 120 BPM` or `CLOCK  1/16`. While FILTER is held again, the same line sits
under the pulse settings.

Every page that has 16 of something numbers them 1 to 16 on one row near the bottom edge, in
the order of the keys (1 = the lowest key). A mark below a number is that page's indicator:

- **PARTIALS, MOTION**: 16 bars, the partials' levels; partial 1 is the fundamental. A mark
  below a number means that partial breathes (MOTION), and a frame around a bar means its key
  is touched. The right quarter draws one cycle of the wave the partials make.
- **FILTER**: the 16 steps, filled when they pulse the filter; a mark below the step playing.
  While FILTER is held again, the display shows the pulse instead: attack and decay in ms, the
  amount in %, the step timing, and the pulse's shape at full height whatever the amount
  (10 ms a pixel, compressed when it is longer than the display).
- **WARP**: a mark below the number of each partial that beats. Above the numbers, a line per
  partial at its stretched pitch.
- **SPACE**: the 16 scenes, the current one filled.

A knob setting has 4080 steps, from readings averaged over about 16 ms, and the cutoff,
resonance and filter pulse move every 2 ms. With 255 steps and a move every turn of the main
loop, turning the cutoff knob was heard as steps. A CC has 128 steps, which the filter glides
between.

A knob does nothing after a page change until you move it, so opening a page does not
change the sound. Opening and leaving the pulse settings restarts the same rule for both knobs, so
holding FILTER changes neither the cutoff nor the pulse until a knob moves. A scene holds the
partials, notes, steps, all twelve knob settings and the pulse's attack, decay and amount.
Stored scenes are forgotten at power-off.

On a lit step the pulse rises in a straight line over the attack time, then falls to 5 % of
its height over the decay time. At its height it opens the cutoff by the amount of the way
from the CUTOFF knob's setting to fully open. The factory scenes start with attack 0, decay
191 ms and amount 70 %, the pulse drone had before it had these settings.

## MIDI

Drone listens on every channel, over USB and on the JT-4000M's MIDI socket. A note sets the
root (note on only), program change 0 to 15 morphs to scene 1 to 16, clock and start drive
synced steps (while the socket has clock, clock and start from USB are ignored; USB clock
takes over 0.5 s after the socket's last tick), and these CCs set the values the knobs, keys
and SELECT set:

| CC | Sets | Range |
|---|---|---|
| 14 to 29 | Level of partial 1 to 16 | 0 = off to 127 = full, 128 levels |
| 102, 103 | PARTIALS: tilt, odd / even | full knob range |
| 72, 70 | MOTION: rate, depth | full knob range |
| 74, 71 | FILTER: cutoff, resonance | full knob range |
| 85, 86, 47 | Filter pulse: attack, decay, amount | 0 to 500 ms, 50 ms to 4 s, 0 to 100 % |
| 110 | Pulse speed, as the SELECT turn in the current mode | free: 0 = 2 s, 127 = 40 ms a step; synced: 30 to 300 BPM; under clock: 1/16 to 16/16 |
| 113 | Steps free or synced | 0 to 63 free, 64 to 127 synced |
| 104, 105 | WARP: stretch, fold | full knob range |
| 106, 107 | CHORD: spread, drift | full knob range |
| 108, 109 | SPACE: reverb, echo | full knob range |
| 111 | Morph time | 0 = fastest, 127 = slowest |
| 112 | Transpose | 64 = none, 40 to 88 = -24 to +24 semitones |
| 89 | Asks for a partial's level; changes nothing in the sound | 0 to 15 = partial 1 to 16 (above 15: 16); drone answers on CC 14 to 29 |

CC 74, 71, 72, 70, 85, 86 and 47 are the numbers the stock firmware uses for cutoff,
resonance, LFO 1 speed and amount, and VCF attack, decay and envelope amount, so a controller
set up for the stock firmware moves the nearest drone parameters. The others are numbers the
MIDI standard leaves undefined. A CC changes the value at once, without a glide. A knob
takes the value back once it moves by about 90 of 4095, as after a page change. Which
partials breathe or beat, the steps and the notes are not reachable by CC.

Drone sends every CC in the table whose value changes on the synth (a knob, a key, SELECT,
a scene, a note, program change) back out over USB, on the channel of the last message it
received (channel 1 until one arrives), so a controller can show the current values. The
JT-4000M's socket only receives: a controller on the socket gets no feedback. A CC that
comes in is not sent back. CC 89 is for a controller with one level knob: drone answers it
at once with the chosen partial's level, on CC 89's own channel, also when that level has
not changed, and frames that partial's bar on PARTIALS and MOTION until the next CC 89.
Full level (128) goes out as 127. Drone sends nothing at power-on; the first values go out
when they change.

## Reading the controls

The main loop reads and draws by the clock, whatever the audio load:

| What | Every | Why |
|---|---|---|
| Buttons | 28 ms, one reading decides | The button chip needs 20 ms between readings; a double click has gaps of 56 to 72 ms |
| Touch keys | 16 ms; held = two equal readings, released = three empty ones | A brush over a neighbouring key is ignored |
| Display | 16 ms after the last picture was done, sent only if it changed | Leaves turns without a picture in between |
| Knobs, SELECT turn, MIDI, filter pulse | Each turn | |

Measured on a JT-4000M (2026-12-22), with the loop before it had these intervals for
comparison:

| Sound | Audio load | Turn, average | Turn, longest | Button readings | Turn before |
|---|---|---|---|---|---|
| First scene | 38 % | 6 to 8 ms | 15 ms | 28 to 38 ms apart | 24 ms |
| Four notes of 16 partials, 16 lit steps | 77 % | 11 to 22 ms | 34 ms | 32 to 50 ms apart | 54 ms |

The simulator's figure for the second sound is 44 %.

## How the sound is made

Each partial of each note is its own sine oscillator (64 at most), so partials can be
moved off the harmonic series (stretch), detuned against each other (beat, spread) and
faded on their own slow clocks (motion), none of which a single wavetable can do. The
loudness is kept level as partials come and go. After the oscillators: a wavefolder, echo
and reverb at 16 kHz, then the synth's analog filter, which the FILTER page pulses.
