# drumstack: licence

`lxr.c`, `lxr.h`, `wavetables.h` and `transients.h` are a port of the drum voices of the LXR-02 firmware,
Copyright (C) 2012-2026 Erica Synths, from <https://github.com/erica-synths/lxr-desktop-app>
at commit `a6350a2` (14 December 2026). They are free software under the **GNU General
Public License version 3** (GPL-3.0-only) with the additional terms of that repository's
`NOTICE.md` (GPL-3.0 section 7). The licence text is in [LICENSE](LICENSE).

Because `main.c` is linked with them, a firmware built from this folder is a covered work:
whoever distributes the `.bin` must offer the source of this folder and of the SDK under
GPL-3.0. The rest of the SDK stays MIT; GPL-3.0 allows combining with MIT code.

## Changes from the LXR firmware

The list of changes is in the comment at the top of `lxr.c`. In short: the voices run at
32 kHz in float, the sine oscillator is the SDK's `jt_osc` instead of the LXR's sine
table, only the saw, square and triangle tables the LXR reads (4 to 10 of 11) are kept,
the transient samples are resampled from 44.14 kHz to
32 kHz by `make_transients.py`, and the sample oscillator and pan are not played. The
velocity target is ported from `modulationNode.c`, limited to the voice's own settings.
Per-voice decimation is ported from `mixer.c`. The LFOs are ported from `lfo.c` and `modulationNode.c`.

The sound presets (`presets.h`) are not part of this folder: `make_presets.py` makes them
from the LXR-02 factory kits, which Erica Synths publishes as a download without a licence.
They are not covered by the GPL notice above.

## Terms this firmware follows

- **Marking (section 7(c)).** The start-up screen shows `DRUMSTACK`, `LXR-02 VOICES` and
  `MODIFIED  GPL-3` for 1.2 s. It must keep showing that the firmware is modified.
- **Names (section 7(e)).** "LXR", "LXR-02" and "Erica Synths" are used only to say where
  the voices come from. drumstack is not made, approved or supported by Erica Synths, and
  must not be presented as if it were.
