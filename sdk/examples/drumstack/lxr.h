/* drumstack: six drum voices ported from the LXR-02 firmware (Erica Synths), modified.
 *
 * Copyright (C) 2012-2026 Erica Synths (the original voices)
 * Copyright (C) 2026 the drumstack authors (this port)
 * SPDX-License-Identifier: GPL-3.0-only
 *
 * This file is free software under the GNU General Public License version 3, with the
 * additional terms of the LXR firmware's NOTICE.md (see NOTICE.md in this folder). It is
 * not official Erica Synths firmware.
 *
 * Settings are the LXR's own 0..127 values, set from the main loop with lxr_set().
 * lxr_render() runs in the audio interrupt and adds one block of all six voices. */
#ifndef LXR_H
#define LXR_H

#include <stdbool.h>
#include <stdint.h>

enum { LXR_DRUM1, LXR_DRUM2, LXR_DRUM3, LXR_SNARE, LXR_CYMBAL, LXR_HAT, LXR_VOICES };
#define LXR_SUM LXR_VOICES              /* an LFO's VOICE: the mix, whose analog filter it moves */

/* One list of settings for all voices; each voice uses some of them (lxr_pages). */
enum {
    P_COARSE, P_FINE,               /* main oscillator: note number and +/- half a semitone */
    P_WAVE, P_WAVE2, P_WAVE3,       /* main oscillator, mod oscillator(s): Sin Tri Saw Rec Noi PWM */
    P_FMAMT, P_FMFREQ, P_MIXMOD,    /* drum 1-3: FM amount, mod oscillator note, mix instead of FM */
    P_MODF1, P_MODF2,               /* cymbal and hat: mod oscillator notes */
    P_MODG1, P_MODG2,               /* ...and their amounts */
    P_NOISEF, P_MIX,                /* snare: noise rate, noise to tone */
    P_PWM,
    P_PDECAY, P_PAMT, P_PSLOPE,     /* pitch envelope */
    P_ATTACK, P_DECAY, P_DECAY_OPEN, P_VSLOPE, P_REPEAT,
    P_FFREQ, P_RESO, P_FTYPE, P_FDRIVE,
    P_DIST, P_VOL,
    P_TWAVE, P_TVOL, P_TFREQ,       /* transient: Snp Ofs Clk Ck2 Tik Kik Rim Drp Hat Clp Kk2 Snr Tom Sp2 */
    P_VELO,                         /* 1: the step's level sets the voice's level */
    P_LWAVE, P_LAMNT, P_LRATE, P_LSYNC,  /* the voice's LFO: wave, amount, rate, sync to tempo */
    P_LVOICE, P_LDEST,              /* ...the voice (or LXR_SUM) and the setting it moves (0: none) */
    P_LRTRIG, P_LPHASE,             /* ...the voice whose hits restart it (0: none), where */
    P_MCUT, P_MRESO,                /* LFO targets of LXR_SUM only: the analog filter after the mix */
    /* DECIM: per-voice decimation, a sample and hold after the voice (0: off; 1..127:
     * 16 kHz down to 62.5 Hz).
     * VAMT, VDEST: the velocity target: at each hit, velocity moves one setting of the voice
     * around its stored value by up to VAMT (VDEST: its place in the list, 0: none).
     * SEND: how much of the voice goes to the reverb, after its volume. Drumstack's own (the
     * LXR sends a voice to its FX bus or not); no preset sets it. */
    P_DECIM, P_VAMT, P_VDEST, P_SEND,
    LXR_PARAMS
};

extern const char *const LXR_PARAM_NAME[LXR_PARAMS];
uint8_t lxr_param_max(int voice, int p);
/* A setting's value as shown: a name (waves, filters, LFO targets), a rate in Hz, or the
 * number. val: all the voice's values (lxr_values). buf holds at least 6 characters. */
const char *lxr_value_text(int voice, const uint8_t *val, int p, char *buf);
void lxr_tempo(float bpm);                  /* for LFOs synced to the tempo */
void lxr_seed(uint32_t seed);               /* the random LFO wave */
/* The analog filter (jt_filter's 0..1000): the knobs' values from the main loop, and the
 * values with the LFOs that move it, for render() to send once per block. */
void lxr_master(uint16_t cutoff, uint16_t resonance);
void lxr_master_out(uint16_t *cutoff, uint16_t *resonance);

/* Pages of two settings per voice: a, on the cutoff knob, and b, on the resonance knob
 * (-1: none), sorted into categories named after the buttons, in the buttons' order. */
enum { LXR_CAT_OSC, LXR_CAT_LFO, LXR_CAT_FILTER, LXR_CAT_AMP, LXR_CAT_ARP, LXR_CAT_SETTINGS, LXR_CATS };
typedef struct { uint8_t cat; const char *name; int8_t a, b; } lxr_page_t;
int lxr_page_count(int voice, int cat);
const lxr_page_t *lxr_page(int voice, int cat, int k);   /* the k-th page of a category, or 0 */

void lxr_init(void);
void lxr_set(int voice, int p, int v);      /* main loop, with interrupts off; v is 0..lxr_param_max() */
uint8_t lxr_get(int voice, int p);
const uint8_t *lxr_values(int voice);       /* all of them, by P_ number */
/* Step automation: play the voice with these LXR_PARAMS values instead of its own, until
 * the next call. lxr_set and lxr_get keep to the voice's own. The two targets and the
 * LFO's voice cannot differ from the voice's (lxr_can_automate). */
bool lxr_can_automate(int p);
void lxr_use(int voice, const uint8_t *val);    /* audio interrupt, before lxr_trigger */
void lxr_trigger(int voice, int velocity, int open);    /* velocity 1..127; open: the hat's open decay */
/* Sound presets: preset n of a voice is that voice's sound in one of 16 LXR-02 kits
 * (make_presets.py writes presets.h; without it there are none). */
int lxr_preset_count(void);
const char *lxr_preset_name(int n);
void lxr_preset(int voice, int n);          /* main loop, with interrupts off */
/* audio interrupt: adds n samples, -1..1 per voice, to out, and each voice's SEND of them
 * to send */
void lxr_render(float *out, float *send, int n);

#endif
