# drone: an additive drone of up to four notes

It sounds all the time: up to four notes, each made of 16 sine partials. The 16 touch keys
are those 16 partials, or 16 of something else, depending on the open page. Six buttons open
six pages, the two knobs shape the open page, and the display draws what you are changing.

```sh
make APP=drone flash
```

| Page (button) | Keys | CUTOFF knob | RESONANCE knob | SELECT turn |
|---|---|---|---|---|
| PARTIALS (OSC) | Partial on / off. Hold keys and turn SELECT: their level | Tilt: dark to bright | Odd / even balance | Transpose |
| MOTION (LFO) | Which partials breathe | Rate | Depth | Transpose |
| FILTER | 16 steps that pulse the analog filter | Cutoff | Resonance | Pulse speed |
| FILTER held | | Pulse attack, 0 to 500 ms | Pulse decay, 50 ms to 4 s | Pulse amount, 0 to 100 % |
| WARP (AMP) | Which partials beat | Stretch: squeezed, harmonic, bell | Fold | Transpose |
| CHORD (ARP) | The notes, up to four | Spread | Drift | Transpose |
| SPACE (SETTINGS) | 16 scenes: tap to morph to one, hold a second to store | Reverb | Echo | Morph time |

SELECT press silences it and brings it back. A USB MIDI note sets the root.

Every page that has 16 of something numbers them 1 to 16 on one row near the bottom edge, in
the order of the keys (1 = the lowest key). A mark below a number is that page's indicator:

- **PARTIALS, MOTION**: 16 bars, the partials' levels; partial 1 is the fundamental. A mark
  below a number means that partial breathes (MOTION), and a frame around a bar means its key
  is touched. The right quarter draws one cycle of the wave the partials make.
- **FILTER**: the 16 steps, filled when they pulse the filter; a mark below the step playing.
  While FILTER is held, the display shows the pulse instead: attack and decay in ms, the
  amount in %, and the pulse's shape at full height whatever the amount (10 ms a pixel,
  compressed when it is longer than the display).
- **WARP**: a mark below the number of each partial that beats. Above the numbers, a line per
  partial at its stretched pitch.
- **SPACE**: the 16 scenes, the current one filled.

A knob does nothing after a page change until you move it, so opening a page does not
change the sound. Pressing or releasing FILTER restarts the same rule for both knobs, so
holding FILTER changes neither the cutoff nor the pulse until a knob moves. A scene holds the
partials, notes, steps, all twelve knob settings and the pulse's attack, decay and amount.
Stored scenes are forgotten at power-off.

On a lit step the pulse rises in a straight line over the attack time, then falls to 5 % of
its height over the decay time. At its height it opens the cutoff by the amount of the way
from the CUTOFF knob's setting to fully open. The factory scenes start with attack 0, decay
191 ms and amount 70 %, the pulse drone had before it had these settings.

## How the sound is made

Each partial of each note is its own sine oscillator (64 at most), so partials can be
moved off the harmonic series (stretch), detuned against each other (beat, spread) and
faded on their own slow clocks (motion), none of which a single wavetable can do. The
loudness is kept level as partials come and go. After the oscillators: a wavefolder, echo
and reverb at 16 kHz, then the synth's analog filter, which the FILTER page pulses.
