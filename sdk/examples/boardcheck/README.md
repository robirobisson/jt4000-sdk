# boardcheck: which synth the SDK finds, and the MIDI it receives

Shows the result of the SDK's board test (`jt_board()`), the pin readings it was made from
(`jt_board_readings()`), and every MIDI event from the JT-4000M's MIDI socket and from USB.
Written to run the SDK on a JT-4000M for the first time; it also runs on a JT-4000 Micro.

```sh
just flash boardcheck
```

Checked in the simulator on both boards (`--board m` and the default). Run on a JT-4000M
(2026-12-17): the display showed `JT-4000M` and `PA15 62  PB0  0`, notes from the MIDI socket
played, ARP stayed lit while a clock ran into the socket, and the keys and knobs worked. Not
run on a JT-4000 Micro.

## Controls

| Control | Does |
|---|---|
| **SELECT** turn | Switches between the BOARD page and the INPUTS page |
| Touch keys | Play a saw note (lowest held key; the lowest key is B3) |
| MIDI notes, socket or USB | Play the same saw note |

The filter is fixed at 700 of 1000 with no resonance; the knobs only show their readings.

## The BOARD page

```
JT-4000M
PA15 64  PB0  0
DIN   3 90 3C 64
USB   0
```

| Line | Shows |
|---|---|
| 1 | The synth the SDK decided it is on: `JT-4000M` or `JT-4000 Micro`. An `F` at the end means the result was forced with `JT_BOARD_FORCE` |
| 2 | Of 64 readings with pull-downs on, how many had PA15 high and how many had PB0 high. Expected: 64 and 0 on a JT-4000M, 0 and 64 on a JT-4000 Micro (inference, see "How the SDK tells the two apart" in `docs/HARDWARE.md`) |
| 3 | `DIN`: events received from the MIDI socket (count, modulo 1000) and the bytes of the last one that is not clock |
| 4 | `USB`: the same for USB MIDI |

## The INPUTS page

| Line | Shows |
|---|---|
| `CUT` `RES` | The cutoff and resonance knobs, 0..4095 |
| `KEYS` `KB` | The touch keys as hex bits (`8000` = lowest key) and the key-down line (always 4095 on a JT-4000M) |
| `BTN` | Byte 0 of the button scan (`JT_KEY_*` bits), and `OSC` / `SET` while those buttons are held |
| `SEL` | The SELECT knob's running count, hex |

## The button lights

They show the result when the display does not work. A JT-4000M taken for a Micro drives its
display's data/command line on the wrong pin, so the display stays dark or shows noise.

| Lights | Meaning |
|---|---|
| OSC alone | The SDK decided JT-4000 Micro |
| LFO, FILTER and AMP | The SDK decided JT-4000M |
| ARP flashes | An event arrived from the MIDI socket |
| SETTINGS flashes | An event arrived over USB |

To try the JT-4000M settings without the test, build with the result forced. The PA15 and
PB0 counts on the display are still measured:

```sh
cd sdk && make APP=boardcheck DEFS=-DJT_BOARD_FORCE=JT_BOARD_M flash
```

Do not run that build on a JT-4000 Micro: it drives PB0 against the keyboard chip's
key-down output.

## The USB report

Every 500 ms the firmware sends a SysEx message over USB, so a computer can read the result
without the display:

```
F0 7D 42 board pa15 pb0 din-lo din-hi usb-lo usb-hi d1h d1l d2h d2l d3h d3l k3 k2 k1 k0 sec F7
```

`board` is 1 for a JT-4000M. `din` and `usb` are event counts split into 7-bit halves. `d1h`
to `d3l` are the last socket event's three bytes as nibbles, `k3` to `k0` the touch-key bits
as nibbles, and `sec` counts up about once a second.
