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
 * What changed from the LXR (lxr-desktop-app, Core/Src/Soundengine/DSPAudio):
 * - Float samples (-1..1) instead of 16-bit buffers; saturating adds clamp to -1..1.
 * - 32 kHz instead of 44.14 kHz. Envelopes still step once per 64-sample block, as on the
 *   LXR (2 ms here, 1.45 ms there), with each step scaled by 44140/32000 so times stay the
 *   same in seconds. Filter cutoffs keep their frequency in Hz up to 14.4 kHz (0.45 of 32 kHz).
 *   Above 7.0 kHz the filter's resonance is capped so that it stays stable (svf_freq).
 * - The sine comes from jt_osc (sdk/src/dsp.c) instead of the LXR's 8 KB sine table; it
 *   measured the same. Saw, square and triangle read the LXR's own tables, but only the 7
 *   of 11 per wave that the LXR reads (wavetables.h, 43 KB). jt_osc's saw and square were
 *   tried and rejected: they buzzed (aliasing 21 dB above the tables' at 4 to 16 kHz),
 *   were brighter, and lost 5 to 9 dB at the cymbal's pitches (README). -DLXR_JT_OSC
 *   builds that version again. Phase stays a 32-bit count, as on the LXR.
 * - The 12 transient samples are resampled from 44.14 kHz to 32 kHz (transients.h).
 * - LFOs (lfo.c, modulationNode.c): one per voice, stepping once per 64-sample block as on
 *   the LXR (500 times a second here, 690 there). A modulated setting goes through the same
 *   code as a knob, but only when its 0..127 value changes. A setting with fewer steps
 *   (waves, filter types) is modulated around its value as a fraction of its own range;
 *   the LXR divides it by 127 instead, which leaves it near its lowest value. Pan and the
 *   FX bus are not targets: they are not ported. The velocity amount is a target, as on
 *   the LXR; the velocity target's setting is not.
 * - Velocity target (velocityModulators, modulationNode.c): at each hit, before the hit,
 *   as Drum_trigger does it, with the LFO's arithmetic. Only the voice's own settings.
 * - Decimation (mixer.c, mixer_decimateBlock) runs per voice after the voice, as on the
 *   LXR, on a different scale: 0 off, 1..127 from 16 kHz down to 62.5 Hz in equal ratios
 *   (apply, P_DECIM). The LXR's global decimation is not ported.
 * - Not ported: pan, the FX bus.
 * - double became float (the Cortex-M4 FPU is single precision). */
#include "lxr.h"
#include "jt4000.h"
#include "jt_dsp.h"
#include "transients.h"
#if defined(LXR_TABLE_OSC) || defined(LXR_JT_OSC)
#define WT_FIRST 4
#else
#define LXR_TABLES                      /* the firmware: the LXR's tables for all but the sine */
#include "wavetables.h"
#endif

#ifndef LXR_SR
#define LXR_SR ((float)JT_SAMPLE_RATE)  /* the measuring harness builds a 44.14 kHz copy */
#endif
#ifndef BLOCK
#define BLOCK 64                        /* envelopes step once per block, as on the LXR */
#endif
#define LXR_FS 44140.0f                 /* the LXR's real sample rate (config.h REAL_FS) */
#define FK (LXR_FS / LXR_SR)            /* frequencies given as a fraction of the sample rate */
#define TK (FK * (float)BLOCK / 64.0f)  /* per-block envelope steps, so times stay the same in seconds */
#define PHASE_ONE 4294967296.0f         /* one cycle of a 32-bit phase */

enum { SINE, TRI, SAW, REC, NOISE, PWM, WAVES };

#ifdef LXR_TABLE_OSC
/* The measuring harness replaces every wave with the LXR's own code, its sine table too. */
float lxr_table_wave(int wave, uint32_t phase, float hz);
#endif

/* ---------------------------------------------------------------- oscillator */
typedef struct {
    uint32_t phase, inc;
    float freq;                         /* Hz at pitch_mod 1 */
    float pitch_mod;
    float hz;                           /* this block's frequency */
    uint8_t table;                      /* this block's table, 0..WT_COUNT-1 (tables 4..10) */
    float fm;                           /* FM depth (osc->fmMod on the LXR) */
    float out;                          /* noise: the held value */
    uint8_t wave, coarse, fine;
} osc_t;

static void osc_note(osc_t *o) {        /* osc_setBaseNote with the sequencer's note 60 */
    float detune = 1.0f + ((float)o->fine / 127.0f - 0.5f) * 0.0594630944f;
    o->freq = jt_note_hz((float)o->coarse) * detune;
}

static void osc_freq(osc_t *o) {        /* osc_setFreq: once per block */
    float hz = o->freq * o->pitch_mod;
    float inc = hz / LXR_SR * PHASE_ONE;
    o->hz = hz;
    o->inc = inc >= 4294967040.0f ? 0xFFFFFF00u : inc <= 0.0f ? 0u : (uint32_t)inc;
    /* osc_setFreq's table: (12 log2(hz / 440) + 70) / 12 in uint8_t, so below 440 Hz the
     * log is 255 and the index wraps round to table 4 */
    uint32_t q = (uint32_t)(hz / 440.0f);
    uint8_t l2 = (uint8_t)(31 - (q ? __builtin_clz(q) : 32));
    uint8_t idx = (uint8_t)((12 * l2 + 70) / 12);
    o->table = (uint8_t)((idx > 10 ? 10 : idx) - WT_FIRST);
}

#ifdef LXR_TABLES
/* The LXR's table read (calcNextOscSampleBlock): linear between two of 1024 points, in
 * 16-bit integers with its casts, which wrap at the saw's jump as they do on the LXR. */
static float table_mix(int16_t a, int16_t b, uint32_t ph) {
    uint32_t frac = ph & 0x3FFFFF;
    return (float)(int16_t)(a + (int16_t)(((int64_t)(b - a) * frac) >> 22)) * (1.0f / 32768.0f);
}
static float table_read(const int16_t *t, uint32_t ph) {
    uint32_t i = ph >> 22;
    return table_mix(t[i], t[(i + 1) & 0x3FF], ph);
}
/* The saw's table is stored up to its middle; the rest is that backwards, sign turned. */
static float saw_read(const int16_t *t, uint32_t ph) {
    uint32_t i = ph >> 22;
    if (i < 512) return table_mix(t[i], t[i + 1], ph);
    return table_mix((int16_t)-t[1024 - i], (int16_t)-t[1023 - i], ph);
}
#endif

/* One waveform value at a phase, with the LXR's shapes: its sine starts at -1 (a cosine
 * table read from index 0), its saw falls. jt_osc's sine is sin(2 pi p), its saw rises;
 * triangle and square match. */
static float shape(const osc_t *o, int wave, uint32_t ph) {
#ifdef LXR_TABLE_OSC
    return lxr_table_wave(wave, ph, o->hz);
#else
#ifdef LXR_TABLES
    if (wave == SAW) return saw_read(WT_SAW[o->table], ph);
    if (wave != SINE) return table_read((wave == TRI ? WT_TRI : WT_REC)[o->table], ph);
#endif
    jt_osc_t j;
    j.inc = (float)o->inc * (1.0f / PHASE_ONE);
    switch (wave) {
    case SINE:
        j.phase = (float)(ph + 0xC0000000u) * (1.0f / PHASE_ONE);
        j.wave = JT_WAVE_SINE;
        return jt_osc_next(&j);
    case TRI:
        j.wave = JT_WAVE_TRIANGLE;
        break;
    case SAW:
        j.wave = JT_WAVE_SAW;
        j.phase = (float)ph * (1.0f / PHASE_ONE);
        return -jt_osc_next(&j);
    default:
        j.wave = JT_WAVE_SQUARE;
    }
    j.phase = (float)ph * (1.0f / PHASE_ONE);
    return jt_osc_next(&j);
#endif
}

static float clamp1(float x) { return x > 1.0f ? 1.0f : x < -1.0f ? -1.0f : x; }

/* PWM: two saws a pulse width apart, subtracted with saturation (calcPwmBlock). The LXR
 * adds the offset in float (phase + pwm * (UINT32_MAX/2)) and converts back to uint32_t,
 * which saturates instead of wrapping: for the last pwm/2 of each cycle the second saw
 * stays at its end value. That is part of the LXR's PWM sound, so it is kept. */
static float pwm_at(const osc_t *o, uint32_t ph, float pwm) {
    float s = (float)ph + pwm * 2147483647.0f;
    uint32_t ph2 = s >= 4294967040.0f ? 0xFFFFFFFFu : (uint32_t)s;
    return clamp1(shape(o, SAW, ph) - shape(o, SAW, ph2));
}

/* calcNextOscSampleBlock: no FM */
static void osc_block(osc_t *o, float *buf, int n, float gain, float pwm) {
    for (int i = 0; i < n; i++) {
        uint32_t ph = o->phase;
        float y;
        if (o->wave == NOISE) {         /* white noise held for one cycle of the phase */
            o->phase = ph + o->inc;
            if (ph > o->phase) o->out = jt_rand();
            buf[i] = o->out * gain;
            continue;
        }
        y = o->wave == PWM ? pwm_at(o, ph, pwm) : shape(o, o->wave, ph);
        o->phase = ph + o->inc;
        buf[i] = y * gain;
    }
}

/* calcNextOscSampleFmBlock: the modulator moves the phase. The LXR converts the offset to
 * uint32_t, which turns negative values into 0 on the Cortex-M7 (vcvt.u32.f32 saturates),
 * so only the positive half of the modulator bends the phase; this keeps that. The sine
 * reads a 4096-point table and gets 1 cycle per unit, the 1024-point tables 4. */
static void osc_fm_block(osc_t *o, const float *mod, float *buf, int n, float gain, float pwm) {
    if (o->wave == NOISE) { osc_block(o, buf, n, gain, pwm); return; }
    float depth = o->fm * (o->wave == SINE ? 1.0f : 4.0f);
    for (int i = 0; i < n; i++) {
        float off = mod[i] * depth;
        uint32_t ph = o->phase;
        if (off > 0.0f) {
            off -= (float)(int32_t)off;
            ph += (uint32_t)(off * 4294967040.0f);
        }
        float y = o->wave == PWM ? pwm_at(o, ph, pwm) : shape(o, o->wave, ph);
        o->phase += o->inc;
        buf[i] = y * gain;
    }
}

/* trigger: the start phase that gives the LXR's click-free (or clicky, in offset mode) start */
static void osc_start(osc_t *o, float offset) {
    if (o->wave == SINE) o->phase = 1024u + (uint32_t)((float)((0x3FFu << 20) - 1024u) * offset);
    else if (o->wave > SINE && o->wave <= REC) o->phase = (uint32_t)((float)(0xFFu << 22) * offset);
    else o->phase = 0;
}

/* ---------------------------------------------------------------- envelopes */
/* (1+k)x/(1+k|x|): the LXR's curve for envelope slopes, times and the distortion */
static float bend(float x, float k) { return (1.0f + k) * x / (1.0f + k * (x < 0 ? -x : x)); }

typedef struct { float decay, slope, value; } decay_eg_t;           /* Decay.c */
static float decay_time(int v) {
    float r = (1.0f - bend((float)v / 127.0f, 2.0f * 0.99f / (1.0f - 0.99f))) * 2.0f;
    return r > 1.0f ? 1.0f : r;
}
static void decay_slope(decay_eg_t *e, int v) {
    float a = ((float)v / 127.0f - 0.5f) * 2.0f;
    if (a > 0.9995f) a = 0.9995f;
    e->slope = 2.0f * a / (1.0f - a);
}
static float decay_calc(decay_eg_t *e) {
    float v = e->value;
    v = v > 0.0f ? v - e->decay * TK : 0.0f;
    e->value = v;
    return e->slope <= -1.0f ? 0.0f : bend(v, e->slope);
}

enum { EG_STOPPED, EG_A, EG_D, EG_REPEAT };
typedef struct {
    float attack, decay, slope, inv_slope, value;
    uint8_t state, repeat, repeat_cnt;
} slope_eg_t;                                                        /* SlopeEg2.c */
static float slope_time(int v, float k) {
    float r = (1.0f - bend((float)v / 127.0f, k)) * 2.0f;
    return r > 1.0f ? 1.0f : r;
}
#define K_ATTACK (2.0f * 0.99f / (1.0f - 0.99f))
#define K_DECAY (2.0f * 0.999f / (1.0f - 0.999f))
static void slope_set(slope_eg_t *e, int v) {
    float a = ((float)v / 127.0f - 0.5f) * 1.999f;
    e->slope = 2.0f * a / (1.0f - a);
    e->inv_slope = -2.0f * a / (1.0f + a);
}
static void slope_trigger(slope_eg_t *e) {
    if (!e->repeat) e->state = EG_A;
    else { e->state = EG_REPEAT; e->value = 1.0f; }
    e->repeat_cnt = e->repeat;
}
static float slope_calc(slope_eg_t *e) {
    float v = e->value;
    switch (e->state) {
    case EG_REPEAT:                     /* the attack time is a second decay, looped */
        if (v > 0.0f) v -= e->attack * TK;
        else if (--e->repeat_cnt > 0) v = 1.0f;
        else { e->state = EG_D; v = 1.0f; }
        e->value = v;
        return bend(v, e->slope);
    case EG_A:
        v += e->attack * TK;
        if (v >= 1.0f) { v = 1.0f; e->state = EG_D; }
        e->value = v;
        return bend(v, e->inv_slope);
    case EG_D:
        if (v > 0.0f) { v -= e->decay * TK; e->value = v; return bend(v, e->slope); }
        e->value = 0.0f;
        return 0.0f;
    default:
        return 0.0f;
    }
}

static float snap_calc(float *value, float time) {                  /* snapEg.c */
    float r = 0.0f;
    if (*value > 0.0f) { r = *value * *value * 24.0f; *value -= 0.2f * time * TK; }
    return r;
}

/* ---------------------------------------------------------------- transient */
typedef struct { float pos, pitch, volume; uint8_t wave; } trans_t;  /* transientGenerator.c */
static void trans_block(trans_t *t, float *buf, int n) {
    float step = t->pitch * (TR_RATE / LXR_SR);
    for (int i = 0; i < n; i++) {
        int k = (int)t->pos;
        if (t->wave <= 1 || k >= TR_LEN) { buf[i] = 0.0f; continue; }  /* 0 snap, 1 offset: no sample */
        buf[i] = t->volume * (float)TRANSIENT[t->wave - 2][k] * (1.0f / 128.0f);
        t->pos += step;
    }
}

/* ---------------------------------------------------------------- filter */
enum { F_LP = 1, F_HP, F_BP, F_UBP, F_NOTCH, F_PEAK, F_LP2, F_OFF };
typedef struct { float f, g, q, qmin, s1, s2, a, b, drive; uint8_t open; } svf_t;   /* ResonantFilter.c */

static float fast_tan(float x) { float x2 = x * x; return (-15.0f * x + x * x2) / (3.0f * (-5.0f + 2.0f * x2)); }
static float tanh_xdx(float x) { float a = x * x; return ((a + 105.0f) * a + 945.0f) / ((15.0f * a + 420.0f) * a + 945.0f); }
static float soft2(float in) { return in * tanh_xdx(0.5f * in); }
static float fast_tanh(float v) { return v < -1.95f ? -1.0f : v > 1.95f ? 1.0f : 4.15f * v / (4.29f + v * v); }

static void svf_freq(svf_t *s, int v) {
    float x = (float)v / 127.0f;
    float f = bend(x, 2.0f * -0.9f / (1.0001f + 0.9f)) * 0.45f;    /* FILTER_SHAPER -0.9 */
    s->open = f >= 0.4499f;             /* the LXR's "fully open": no resonance */
    f *= FK;                            /* same Hz as on the LXR... */
    if (f > 0.4499f) f = 0.4499f;       /* ...up to 0.45 of this sample rate */
    s->f = f;
    s->g = fast_tan(3.14159265f * f);
    /* The least damping that stays stable at this f, measured with full-scale noise and
     * squares, every type and drive: none needed up to f 0.22, then q 0.10 at 0.23 up to
     * 0.64 at 0.45; the line below keeps 0.03 to 0.08 above that. The LXR, at 44.14 kHz,
     * reaches f 0.22 only above 9.7 kHz; here the same Hz gives f 1.38 times higher, and
     * without this Simmoner's cymbal and Steelbar's snare ran away to NaN. */
    s->qmin = f < 0.22f ? 0.0f : f < 0.30f ? 0.10f + 3.5f * (f - 0.22f) : 0.38f + 2.26f * (f - 0.30f);
}
static void svf_reso(svf_t *s, int v) {
    s->q = 1.0f - (float)v / 127.0f;
    if (s->q < 0.1f) s->q = 0.02f;
}

static void svf_block(svf_t *s, int type, float *buf, int n) {
    if (type == F_OFF || type < F_LP) return;
    const float f = s->g, R = s->open ? 1.0f : s->q > s->qmin ? s->q : s->qmin, ff = f * f;
    if (type == F_LP2) {                /* the naive 2-pole low-pass */
        float f2 = s->f * 2.21f;
        float q = (1.0f - s->q) * 1.4f + (1.0f - s->q) / (1.0f - f2);
        for (int i = 0; i < n; i++) {
            float x = soft2(buf[i] * s->drive);
            s->a = clamp1(s->a + f2 * ((x - s->a) + q * (s->a - s->b)));
            s->b = clamp1(s->b + f2 * (s->a - s->b));
            buf[i] = s->b;
        }
        return;
    }
    if (s->s1 != s->s1) s->s1 = 0.0f;   /* removeMaliciousSample: NaN guard */
    if (s->s2 != s->s2) s->s2 = 0.0f;
    const float g0 = 1.0f / (1.0f + f * 2.0f * R), f1 = ff * g0;
    for (int i = 0; i < n; i++) {
        float x = soft2(buf[i] * s->drive);
        float s1 = s->s1, s2 = s->s2;
        float y1 = (f1 * x + s2 + f * g0 * s1) / (f1 + 1.0f);
        float xx = x - y1;
        float y0 = (soft2(s1) + f * xx) * g0;
        s->s1 = soft2(s1) + 2.0f * f * (xx - 2.0f * R * y0);
        s->s2 = s2 + 2.0f * f * y0;
        float ugb = 2.0f * R * y0, y;
        switch (type) {
        case F_LP: y = fast_tanh(y1); break;
        case F_HP: y = x - ugb - y1; break;
        case F_BP: y = y0; break;
        case F_UBP: y = ugb; break;
        case F_NOTCH: y = x - ugb; break;
        default: y = y1 - (x - ugb - y1); break;   /* peak */
        }
        buf[i] = clamp1(y);
    }
}

/* ---------------------------------------------------------------- voices */
typedef struct {
    osc_t osc, mod, mod2;
    decay_eg_t pitch_eg;
    slope_eg_t vol_eg;
    trans_t trans;
    svf_t filter;
    float snap, pitch_amt, fm_amt, g1, g2, mix, pwm, vol, vol_smooth, velo;
    float shape, shape_smooth, eg_now, eg_last, decay_closed, decay_open;
    float decim_inc, decim_cnt, decim_hold;     /* mixer_decimateBlock */
    float send, send_now;                       /* to the reverb: 0..1, and where it glides from */
    float vamt;                                 /* velocityModulators[]: amount 0..1 */
    int8_t vdest;                               /* ...and the setting it moves (-1: none) */
    uint8_t ftype, mix_mode, velo_on;
} voice_t;

static voice_t vc[LXR_VOICES];
static uint8_t kit[LXR_VOICES][LXR_PARAMS];     /* the voice's own settings */
static uint8_t cur[LXR_VOICES][LXR_PARAMS];     /* those in use: kit, or a step's (lxr_use) */

/* ---------------------------------------------------------------- LFOs */
/* lfo.c and modulationNode.c: one LFO per voice. Its value moves one setting of any voice
 * up and down around the value set for it, by up to the whole range. */
typedef struct {
    uint32_t phase, inc, offset;
    float freq, amount, rnd;
    uint8_t wave, sync, retrigger, voice;   /* retrigger: a voice + 1, 0: none */
    int8_t dest;                            /* the setting moved, -1: none */
    int16_t last;                           /* the value last applied, -1: apply again */
} lfo_t;

enum { LFO_SINE, LFO_TRI, LFO_SAW_UP, LFO_SAW_DOWN, LFO_REC, LFO_NOISE, LFO_EXP_UP, LFO_EXP_DOWN, LFO_WAVES };
#define LFO_SR (LXR_SR / (float)BLOCK)  /* the LXR: REAL_FS / OUTPUT_DMA_SIZE */
#define LFO_MAX_F 200.0f

static lfo_t lfo[LXR_VOICES];
static volatile uint16_t master[2] = {1000, 0}, master_out[2] = {1000, 0};   /* cutoff, resonance */
static float tempo = 126.0f;
static uint32_t rng = 2463534242u;

static float random01(void) {           /* xorshift32; the LXR reads the chip's RNG */
    rng ^= rng << 13;
    rng ^= rng >> 17;
    rng ^= rng << 5;
    return (float)rng / PHASE_ONE;
}

static void lfo_inc(lfo_t *l) {         /* lfo_calcPhaseInc */
    /* sync: 4/1 2/1 1/1 1/2 1/3 1/4 1/6 1/8 1/12 1/16 1/32 of a bar */
    static const float SCALE[12] = {0, 0.25f, 0.5f, 1, 2, 3, 4, 6, 8, 12, 16, 32};
    float hz = l->sync ? tempo / 60.0f / 4.0f * SCALE[l->sync] : l->freq;
    l->inc = (uint32_t)(hz / LFO_SR * PHASE_ONE);
}

static float lfo_value(lfo_t *l) {      /* lfo_calc: 0..1 */
    uint32_t old = l->phase;
    l->phase += l->inc;
    float x = (float)l->phase / PHASE_ONE;
    switch (l->wave) {
    case LFO_SINE: return (jt_sin(x) + 1.0f) * 0.5f;
    case LFO_TRI: { float t = x * 2.0f - 1.0f; return 1.0f - (t < 0 ? -t : t); }
    case LFO_SAW_UP: return x;
    case LFO_SAW_DOWN: return 1.0f - x;
    case LFO_REC: return l->phase > 0x7FFFFFFFu ? 1.0f : 0.0f;
    case LFO_NOISE: if (old > l->phase) l->rnd = random01(); return l->rnd;
    case LFO_EXP_UP: return x * x * x;
    case LFO_EXP_DOWN: { float y = 1.0f - x; return y * y * y; }
    default: return 0.0f;
    }
}

static void apply(int voice, int p, int val);

/* modNode_updateValue: the value in use as 0..1, plus offset, back in the setting's own
 * steps. A setting with fewer than 128 steps is moved as a fraction of its own range. */
static int mod_value(int t, int p, float offset) {
    int mx = lxr_param_max(t, p);
    float x = (float)cur[t][p] / (float)mx + offset;
    x = x < 0.0f ? 0.0f : x > 1.0f ? 1.0f : x;
    int q = mx == 127 ? (int)(x * 127.0f) : (int)(x * (float)(mx + 1));
    return q > mx ? mx : q;
}

/* modNode_updateValue: once per block, for each LFO with a target. The analog filter is
 * moved in its own 0..1000 steps, around the knobs' values; the LXR has no such target. */
static void lfo_block(void) {
    uint16_t out[2] = {master[0], master[1]};
    for (int d = 0; d < LXR_VOICES; d++) {
        lfo_t *l = &lfo[d];
        float val = lfo_value(l);
        if (l->dest < 0) continue;
        if (l->dest >= P_MCUT) {
            int m = l->dest - P_MCUT;
            float x = (float)master[m] + l->amount * (val * 2.0f - 1.0f) * 1000.0f;
            out[m] = (uint16_t)(x < 0.0f ? 0.0f : x > 1000.0f ? 1000.0f : x);
            continue;
        }
        int t = l->voice, p = l->dest;
        int q = mod_value(t, p, l->amount * (val * 2.0f - 1.0f));
        if (q != l->last) { l->last = (int16_t)q; apply(t, p, q); }
    }
    master_out[0] = out[0];
    master_out[1] = out[1];
}

void lxr_master(uint16_t cutoff, uint16_t resonance) {
    master[0] = cutoff;
    master[1] = resonance;
}

void lxr_master_out(uint16_t *cutoff, uint16_t *resonance) {
    *cutoff = master_out[0];
    *resonance = master_out[1];
}

static void dist_block(voice_t *v, float *buf, int n, int smooth) {   /* distortion.c */
    for (int i = 0; i < n; i++) {
        float k = v->shape;
        if (smooth) { v->shape_smooth += 0.01f * (v->shape - v->shape_smooth); k = v->shape_smooth; }
        buf[i] = bend(buf[i], k);
    }
}

/* Drum 1-3: DrumVoice.c */
static void drum_block(voice_t *v, float *out, int n) {
    float buf[BLOCK], mod[BLOCK];
    float eg = decay_calc(&v->pitch_eg);
    v->osc.pitch_mod = 1.0f + eg * v->pitch_amt;
    if (v->trans.wave == 0) v->osc.pitch_mod += snap_calc(&v->snap, v->trans.pitch) * v->trans.volume;
    v->osc.fm = v->fm_amt * eg;
    if (v->vol_eg.attack >= 1.0f && (v->vol_eg.state == EG_A || v->vol_eg.state == EG_REPEAT)) {
        v->eg_now = slope_calc(&v->vol_eg);     /* instant attack: no ramp from the old level */
        v->eg_last = v->eg_now;
    } else {
        v->eg_last = v->eg_now;
        v->eg_now = slope_calc(&v->vol_eg);
    }
    osc_freq(&v->osc);
    osc_freq(&v->mod);

    osc_block(&v->mod, mod, n, v->fm_amt, v->pwm);
    if (v->mix_mode) {
        osc_block(&v->osc, buf, n, 1.0f - v->fm_amt, v->pwm);
        for (int i = 0; i < n; i++) buf[i] = clamp1(buf[i] + mod[i]);
    } else {
        osc_fm_block(&v->osc, mod, buf, n, 1.0f, v->pwm);
    }
    trans_block(&v->trans, mod, n);
    for (int i = 0; i < n; i++) buf[i] = clamp1(buf[i] + mod[i]);
    svf_block(&v->filter, v->ftype, buf, n);
    float velo = v->velo_on ? v->velo : 1.0f;
    for (int i = 0; i < n; i++)
        buf[i] *= (v->eg_last + (float)i / (float)(n - 1) * (v->eg_now - v->eg_last)) * velo;
    dist_block(v, buf, n, 1);
    for (int i = 0; i < n; i++) {
        v->vol_smooth += 0.01f * (v->vol - v->vol_smooth);
        out[i] += buf[i] * v->vol_smooth;
    }
}

/* Snare.c: noise through the filter, a tone, a transient */
static void snare_block(voice_t *v, float *out, int n) {
    float buf[BLOCK], tone[BLOCK], tr[BLOCK];
    float eg = decay_calc(&v->pitch_eg);
    v->osc.pitch_mod = 1.0f + eg * v->pitch_amt;
    float amp = slope_calc(&v->vol_eg);
    if (v->trans.wave == 0) v->osc.pitch_mod += snap_calc(&v->snap, v->trans.pitch) * v->trans.volume;
    osc_freq(&v->osc);
    osc_freq(&v->mod);                  /* the noise */

    v->mod.wave = NOISE;
    osc_block(&v->mod, buf, n, 0.9f, 0.0f);
    svf_block(&v->filter, v->ftype, buf, n);
    osc_block(&v->osc, tone, n, 1.0f - v->mix, v->pwm);
    trans_block(&v->trans, tr, n);
    float g = v->vol * amp * (v->velo_on ? v->velo : 1.0f);
    for (int i = 0; i < n; i++) buf[i] = clamp1(g * (buf[i] * v->mix + tone[i] + tr[i]));
    dist_block(v, buf, n, 0);
    for (int i = 0; i < n; i++) out[i] += buf[i];
}

/* CymbalVoice.c and HiHat.c: one carrier, two FM modulators */
static void metal_block(voice_t *v, float *out, int n, float gain) {
    float buf[BLOCK], m1[BLOCK], m2[BLOCK];
    float amp = slope_calc(&v->vol_eg);
    if (v->trans.wave == 0) v->osc.pitch_mod = 1.0f + snap_calc(&v->snap, v->trans.pitch) * v->trans.volume;
    osc_freq(&v->osc);
    osc_freq(&v->mod);
    osc_freq(&v->mod2);

    osc_block(&v->mod, m1, n, v->g1, v->pwm);
    osc_block(&v->mod2, m2, n, v->g2, v->pwm);
    for (int i = 0; i < n; i++) m1[i] = clamp1(m1[i] + m2[i]);
    osc_fm_block(&v->osc, m1, buf, n, gain, v->pwm);
    svf_block(&v->filter, v->ftype, buf, n);
    trans_block(&v->trans, m1, n);
    float g = v->vol * amp * (v->velo_on ? v->velo : 1.0f);
    for (int i = 0; i < n; i++) buf[i] = clamp1(buf[i] + m1[i]) * g;
    dist_block(v, buf, n, 0);
    for (int i = 0; i < n; i++) out[i] += buf[i];
}

/* mixer_decimateBlock: a sample and hold after the voice, before the mix. A step of 1 or
 * more takes every sample. DECIM 1 leaves DECIM_TOP Hz. */
#define DECIM_TOP 16000.0f
static void decimate(voice_t *v, float *buf, int n) {
    if (v->decim_inc >= 1.0f) {
        v->decim_cnt = 0.0f;
        v->decim_hold = buf[n - 1];
        return;
    }
    for (int i = 0; i < n; i++) {
        v->decim_cnt += v->decim_inc;
        if (v->decim_cnt >= 1.0f) {
            v->decim_cnt -= 1.0f;
            v->decim_hold = buf[i];
        }
        buf[i] = v->decim_hold;
    }
}

void lxr_render(float *out, float *send, int n) {
    float buf[BLOCK];
    for (int i = 0; i < n; i += BLOCK) {
        int m = n - i < BLOCK ? n - i : BLOCK;
        lfo_block();
        for (int d = 0; d < LXR_VOICES; d++) {
            for (int k = 0; k < m; k++) buf[k] = 0.0f;
            if (d <= LXR_DRUM3) drum_block(&vc[d], buf, m);
            else if (d == LXR_SNARE) snare_block(&vc[d], buf, m);
            else metal_block(&vc[d], buf, m, d == LXR_HAT ? 0.5f : 1.0f);
            decimate(&vc[d], buf, m);
            /* a new SEND is reached over the block, so that an LFO or the knob does not click */
            float s = vc[d].send_now, ds = (vc[d].send - s) / (float)m;
            for (int k = 0; k < m; k++) { out[i + k] += buf[k]; send[i + k] += buf[k] * s; s += ds; }
            vc[d].send_now = vc[d].send;
        }
    }
}

/* A setting took a new value: an LFO on it starts from that one */
static void lfo_again(int voice, int p) {
    for (int d = 0; d < LXR_VOICES; d++)
        if (lfo[d].dest == p && lfo[d].voice == voice) lfo[d].last = -1;
}

bool lxr_can_automate(int p) { return p != P_LVOICE && p != P_LDEST && p != P_VDEST; }

void lxr_use(int voice, const uint8_t *val) {
    voice_t *v = &vc[voice];
    for (int p = 0; p < LXR_PARAMS; p++) {
        if (val[p] == cur[voice][p] || !lxr_can_automate(p)) continue;
        cur[voice][p] = val[p];
        apply(voice, p, val[p]);
        lfo_again(voice, p);
        if (p == P_VOL) v->vol_smooth = v->vol;     /* the hit starts at its own level */
        if (p == P_DIST) v->shape_smooth = v->shape;
        if (p == P_SEND) v->send_now = v->send;
    }
}

void lxr_trigger(int voice, int velocity, int open) {
    voice_t *v = &vc[voice];
    /* Drum_trigger: modNode_updateValue(&velocityModulators[voice], vel / 127) before the
     * hit, bipolar around the stored value: velocity 64 leaves it, 127 adds the amount.
     * It stays until the next hit, a knob turn of that setting, or an LFO on it (which
     * the LXR also writes every block). */
    if (v->vdest >= 0) {
        apply(voice, v->vdest, mod_value(voice, v->vdest, v->vamt * ((float)velocity / 63.5f - 1.0f)));
        lfo_again(voice, v->vdest);
    }
    float offset = v->trans.wave == 1 ? 1.0f - v->trans.volume : 1.0f;
    osc_start(&v->osc, offset);
    if (voice <= LXR_DRUM3) {
        if (v->mod.wave == SINE) v->mod.phase = 0x3FF00000u;
        else if (v->mod.wave > SINE && v->mod.wave <= REC) v->mod.phase = 0xFFu << 22;
        else v->mod.phase = 0;
        v->filter.s1 = v->filter.s2 = v->filter.a = v->filter.b = 0.0f;   /* SVF_reset */
    } else if (voice >= LXR_CYMBAL) {
        v->mod.phase = v->mod2.phase = 0;
    }
    if (voice == LXR_HAT) v->vol_eg.decay = open ? v->decay_open : v->decay_closed;
    if (voice <= LXR_SNARE) v->pitch_eg.value = 1.0f;
    slope_trigger(&v->vol_eg);
    v->velo = (float)velocity / 127.0f;
    v->trans.pos = 0.0f;
    v->snap = 1.0f;
    for (int d = 0; d < LXR_VOICES; d++)                /* lfo_retrigger */
        if (lfo[d].retrigger == voice + 1) lfo[d].phase = lfo[d].offset;
}

/* ---------------------------------------------------------------- settings */
/* At most 5 letters: the edit page has three columns of 40 pixels */
const char *const LXR_PARAM_NAME[LXR_PARAMS] = {
    [P_COARSE] = "PITCH", [P_FINE] = "FINE", [P_WAVE] = "WAVE", [P_WAVE2] = "WAVE2",
    [P_WAVE3] = "WAVE3", [P_FMAMT] = "AMNT", [P_FMFREQ] = "PITCH", [P_MIXMOD] = "MODE",
    [P_MODF1] = "M1TUN", [P_MODF2] = "M2TUN", [P_MODG1] = "M1AMT", [P_MODG2] = "M2AMT",
    [P_NOISEF] = "NOISE", [P_MIX] = "MIX", [P_PWM] = "PWM",
    [P_PDECAY] = "DECAY", [P_PAMT] = "AMNT", [P_PSLOPE] = "SLOPE",
    [P_ATTACK] = "ATTCK", [P_DECAY] = "DECAY", [P_DECAY_OPEN] = "OPEN", [P_VSLOPE] = "SLOPE",
    [P_REPEAT] = "REPT", [P_FFREQ] = "CUT", [P_RESO] = "RESO", [P_FTYPE] = "TYPE",
    [P_FDRIVE] = "DRIVE", [P_DIST] = "DIST", [P_VOL] = "VOL",
    [P_TWAVE] = "TYPE", [P_TVOL] = "LEVEL", [P_TFREQ] = "TUNE", [P_VELO] = "VELO",
    [P_LWAVE] = "WAVE", [P_LAMNT] = "AMNT", [P_LRATE] = "RATE", [P_LSYNC] = "SYNC",
    [P_LVOICE] = "VOICE", [P_LDEST] = "DEST", [P_LRTRIG] = "RTRIG", [P_LPHASE] = "PHASE",
    [P_MCUT] = "CUT", [P_MRESO] = "RESO", [P_DECIM] = "DECIM", [P_VAMT] = "AMNT",
    [P_VDEST] = "DEST", [P_SEND] = "SEND",
};

/* The same settings as an LFO's target: names that tell apart the ones that share a label
 * on their own pages (the amp's and the pitch envelope's DECAY, the filter's and the
 * click's TYPE). */
static const char *const DEST_NAME[LXR_PARAMS] = {
    [P_COARSE] = "PITCH", [P_FINE] = "FINE", [P_WAVE] = "WAVE", [P_WAVE2] = "WAVE2",
    [P_WAVE3] = "WAVE3", [P_FMAMT] = "FMAMT", [P_FMFREQ] = "FMPIT", [P_MIXMOD] = "MODE",
    [P_MODF1] = "M1TUN", [P_MODF2] = "M2TUN", [P_MODG1] = "M1AMT", [P_MODG2] = "M2AMT",
    [P_NOISEF] = "NOISE", [P_MIX] = "MIX", [P_PWM] = "PWM",
    [P_PDECAY] = "PDEC", [P_PAMT] = "PAMT", [P_PSLOPE] = "PSLOP",
    [P_ATTACK] = "ATTCK", [P_DECAY] = "DECAY", [P_DECAY_OPEN] = "OPEN", [P_VSLOPE] = "SLOPE",
    [P_REPEAT] = "REPT", [P_FFREQ] = "CUT", [P_RESO] = "RESO", [P_FTYPE] = "FTYPE",
    [P_FDRIVE] = "DRIVE", [P_DIST] = "DIST", [P_VOL] = "VOL",
    [P_TWAVE] = "CLICK", [P_TVOL] = "CLVL", [P_TFREQ] = "CTUNE", [P_VELO] = "VELO",
    [P_LWAVE] = "LWAVE", [P_LAMNT] = "LAMNT", [P_LRATE] = "LRATE", [P_LSYNC] = "LSYNC",
    [P_LRTRIG] = "LRTRG", [P_LPHASE] = "LPHAS", [P_MCUT] = "CUT", [P_MRESO] = "RESO",
    [P_DECIM] = "DECIM", [P_VAMT] = "VAMT", [P_VDEST] = "VDEST", [P_SEND] = "SEND",
};

static int dest_list(int voice, int8_t *out);
static int velo_list(int voice, int8_t *out);

uint8_t lxr_param_max(int voice, int p) {
    switch (p) {
    case P_WAVE: case P_WAVE2: case P_WAVE3: return WAVES - 1;
    case P_FTYPE: return F_OFF - 1;     /* shown 0..7: LP HP BP UBP NCH PEK LP2 OFF */
    case P_TWAVE: return TR_COUNT + 1;
    case P_MIXMOD: case P_VELO: return 1;
    case P_VDEST: { int8_t list[48]; return (uint8_t)(velo_list(voice, list) - 1); }
    case P_LWAVE: return LFO_WAVES - 1;
    case P_LSYNC: return 11;
    case P_LVOICE: return LXR_SUM;
    case P_LRTRIG: return LXR_VOICES;
    case P_LDEST: { int8_t list[48]; return (uint8_t)(dest_list(lfo[voice].voice, list) - 1); }
    default: return 127;
    }
}

static char *put_int(char *p, int v) {
    char tmp[12];
    int n = 0;
    do { tmp[n++] = (char)('0' + v % 10); v /= 10; } while (v);
    while (n) *p++ = tmp[--n];
    return p;
}

/* An LFO rate in Hz in at most 5 characters: 200, 25.6, 3.36, 0.44, 0.044, .0075 */
static const char *hz_text(float hz, char *buf) {
    int dec = hz >= 99.95f ? 0 : hz >= 9.995f ? 1 : hz >= 0.0995f ? 2 : hz >= 0.00995f ? 3 : 4;
    int scale = dec == 0 ? 1 : dec == 1 ? 10 : dec == 2 ? 100 : dec == 3 ? 1000 : 10000;
    int n = (int)(hz * (float)scale + 0.5f);
    char *p = buf;
    if (dec < 4) p = put_int(p, n / scale);
    if (dec) {
        *p++ = '.';
        for (int s = scale / 10; s; s /= 10) *p++ = (char)('0' + n / s % 10);
    }
    *p = 0;
    return buf;
}

static float lfo_hz(int val) {                              /* lfo_setFreq */
    float f = 0.0078125f + (float)val / 127.0f * (1.0f - 0.0078125f);
    return f * f * f * LFO_MAX_F;
}

/* Not the LXR's curve (127 off, most of the range above 10 kHz, where it is hardly heard):
 * 0 off, then 16 kHz down to 62.5 Hz in equal ratios, 8 octaves in 126 steps of 4.5 %
 * each. make_presets.py converts the kits' values, keeping their Hz. */
static float decim_hz(int val) {
    return val ? DECIM_TOP * jt_exp2(-8.0f * (float)(val - 1) / 126.0f) : LXR_SR;
}

const char *lxr_value_text(int voice, const uint8_t *val, int p, char *buf) {
    static const char *const WAVE[WAVES] = {"SIN", "TRI", "SAW", "REC", "NOI", "PWM"};
    static const char *const FILT[8] = {"LP", "HP", "BP", "UBP", "NCH", "PEK", "LP2", "OFF"};
    static const char *const TRANS[TR_COUNT + 2] = {"SNP", "OFS", "CLK", "CK2", "TIK", "KIK", "RIM",
                                                    "DRP", "HAT", "CLP", "KK2", "SNR", "TOM", "SP2"};
    static const char *const LWAVE[LFO_WAVES] = {"SIN", "TRI", "SAWUP", "SAWDN", "RECT", "RAND",
                                                 "EXPUP", "EXPDN"};
    static const char *const SYNC[12] = {"OFF", "4/1", "2/1", "1/1", "1/2", "1/3", "1/4", "1/6",
                                         "1/8", "1/12", "1/16", "1/32"};
    static const char *const VOICE[LXR_SUM + 1] = {"DRUM1", "DRUM2", "DRUM3", "SNARE", "CYMBL", "HIHAT", "SUM"};
    int v = val[p];
    switch (p) {
    case P_WAVE: case P_WAVE2: case P_WAVE3: return WAVE[v];
    case P_FTYPE: return FILT[v];
    case P_TWAVE: return TRANS[v];
    case P_MIXMOD: return v ? "MIX" : "FM";
    case P_VELO: return v ? "ON" : "OFF";
    case P_LWAVE: return LWAVE[v];
    case P_LSYNC: return SYNC[v];
    case P_LVOICE: return VOICE[v];
    case P_LRTRIG: return v ? VOICE[v - 1] : "OFF";
    case P_LDEST: return lfo[voice].dest < 0 ? "OFF" : DEST_NAME[lfo[voice].dest];
    case P_VDEST: return vc[voice].vdest < 0 ? "OFF" : DEST_NAME[vc[voice].vdest];
    case P_LRATE: return val[P_LSYNC] ? "SYNC" : hz_text(lfo_hz(v), buf);
    case P_DECIM: {                         /* the sample rate it leaves, or OFF */
        float hz = decim_hz(v);
        if (!v) return "OFF";
        if (hz < 9950.0f) {
            char *p = hz < 999.5f ? put_int(buf, (int)(hz + 0.5f)) : buf;
            if (hz >= 999.5f) {
                int t = (int)(hz / 100.0f + 0.5f);
                p = put_int(buf, t / 10);
                *p++ = '.';
                *p++ = (char)('0' + t % 10);
                *p++ = 'K';
            }
            *p = 0;
            return buf;
        }
        char *p = put_int(buf, (int)(hz / 1000.0f + 0.5f));
        *p++ = 'K';
        *p = 0;
        return buf;
    }
    default: *put_int(buf, v) = 0; return buf;
    }
}

/* Pages in categories named after the JT-4000's buttons, in the buttons' order. Each
 * category holds the same kinds of page for every voice, so the edit page opens a new
 * voice on the same kind of page. */
#define TUNE_OSC {LXR_CAT_OSC, "TUNE", P_COARSE, P_FINE}, {LXR_CAT_OSC, "OSC", P_WAVE, P_PWM}
#define FM_3 {LXR_CAT_OSC, "FM", P_WAVE2, P_WAVE3}, {LXR_CAT_OSC, "FM", P_MODF1, P_MODF2}, \
    {LXR_CAT_OSC, "FM", P_MODG1, P_MODG2}
#define LFO_PAGES {LXR_CAT_LFO, "LFO", P_LWAVE, P_LAMNT}, {LXR_CAT_LFO, "RATE", P_LRATE, P_LSYNC}, \
    {LXR_CAT_LFO, "DEST", P_LVOICE, P_LDEST}, {LXR_CAT_LFO, "RTRIG", P_LRTRIG, P_LPHASE}
#define FILTER LFO_PAGES, {LXR_CAT_FILTER, "FILT", P_FFREQ, P_RESO}, {LXR_CAT_FILTER, "FILT", P_FTYPE, P_FDRIVE}
#define REST {LXR_CAT_ARP, "CLICK", P_TWAVE, P_TFREQ}, {LXR_CAT_ARP, "CLICK", P_TVOL, -1}, \
    {LXR_CAT_SETTINGS, "LEVEL", P_VOL, P_VELO}, {LXR_CAT_SETTINGS, "VMOD", P_VAMT, P_VDEST}, \
    {LXR_CAT_SETTINGS, "FX", P_DECIM, P_DIST}, {LXR_CAT_SETTINGS, "RVRB", P_SEND, -1}, {0, 0, -1, -1}
/* AMP: two pages of the amp envelope, then (drums, snare) two of the pitch envelope. On
 * every page the knobs keep their jobs: cutoff the attack or amount, resonance the decay;
 * the second page's cutoff the slope. */
#define PITCH_ENV {LXR_CAT_AMP, "PITCH", P_PAMT, P_PDECAY}, {LXR_CAT_AMP, "PITCH", P_PSLOPE, -1}
static const lxr_page_t PAGES_DRUM[] = {
    TUNE_OSC, {LXR_CAT_OSC, "FM", P_FMAMT, P_FMFREQ}, {LXR_CAT_OSC, "FM", P_MIXMOD, P_WAVE2}, FILTER,
    {LXR_CAT_AMP, "AMP", P_ATTACK, P_DECAY}, {LXR_CAT_AMP, "AMP", P_VSLOPE, -1}, PITCH_ENV, REST};
static const lxr_page_t PAGES_SNARE[] = {
    TUNE_OSC, {LXR_CAT_OSC, "NOISE", P_NOISEF, P_MIX}, FILTER,
    {LXR_CAT_AMP, "AMP", P_ATTACK, P_DECAY}, {LXR_CAT_AMP, "AMP", P_VSLOPE, P_REPEAT}, PITCH_ENV, REST};
static const lxr_page_t PAGES_CYMBAL[] = {
    TUNE_OSC, FM_3, FILTER,
    {LXR_CAT_AMP, "AMP", P_ATTACK, P_DECAY}, {LXR_CAT_AMP, "AMP", P_VSLOPE, P_REPEAT}, REST};
static const lxr_page_t PAGES_HAT[] = {
    TUNE_OSC, FM_3, FILTER,
    {LXR_CAT_AMP, "AMP", P_ATTACK, P_DECAY}, {LXR_CAT_AMP, "AMP", P_VSLOPE, P_DECAY_OPEN}, REST};
static const lxr_page_t *const PAGES[LXR_VOICES] = {PAGES_DRUM, PAGES_DRUM, PAGES_DRUM, PAGES_SNARE, PAGES_CYMBAL, PAGES_HAT};

int lxr_page_count(int voice, int cat) {
    int n = 0;
    for (const lxr_page_t *p = PAGES[voice]; p->name; p++) n += p->cat == cat;
    return n;
}

/* The settings an LFO can move on a voice, in the order of the buttons and pages, after
 * OFF (-1). Not the LFO's own voice and target, as on the LXR (Cc2Text.c, modTargets).
 * LXR_SUM has the analog filter's cutoff and resonance only. */
static int dest_list(int voice, int8_t *out) {
    int n = 0;
    out[n++] = -1;
    if (voice == LXR_SUM) {
        out[n++] = P_MCUT;
        out[n++] = P_MRESO;
        return n;
    }
    for (int c = 0; c < LXR_CATS; c++)
        for (const lxr_page_t *pg = PAGES[voice]; pg->name; pg++)
            if (pg->cat == c)
                for (int i = 0; i < 2; i++) {
                    int q = i ? pg->b : pg->a;
                    if (q >= 0 && q != P_LVOICE && q != P_LDEST && q != P_VDEST) out[n++] = (int8_t)q;
                }
    return n;
}

/* The settings a voice's velocity can move: its own, as the LFO's list for that voice
 * without the velocity amount. The LXR's list also has other voices' settings; a preset
 * is loaded into one voice, so drumstack keeps the target on its own voice. */
static int velo_list(int voice, int8_t *out) {
    int n = dest_list(voice, out), k = 0;
    for (int i = 0; i < n; i++)
        if (out[i] != P_VAMT) out[k++] = out[i];
    return k;
}

/* Point a voice's velocity at another setting: the one it leaves goes back to its value */
static void velo_target(int voice, int dest) {
    voice_t *v = &vc[voice];
    int8_t list[48];
    int n = velo_list(voice, list), k = 0;
    for (int i = 1; i < n; i++)
        if (list[i] == dest) k = i;
    if (v->vdest >= 0) {
        int old = v->vdest;
        v->vdest = -1;
        apply(voice, old, cur[voice][old]);
        lfo_again(voice, old);
    }
    v->vdest = (int8_t)(k ? dest : -1);
    kit[voice][P_VDEST] = (uint8_t)k;
}

/* Point a voice's LFO at another setting: the one it leaves goes back to its own value */
static void lfo_target(int voice, int target, int dest) {
    lfo_t *l = &lfo[voice];
    if (l->dest >= 0 && l->dest < P_MCUT) apply(l->voice, l->dest, cur[l->voice][l->dest]);
    /* between a voice and SUM, a filter target stays a filter target */
    if (target == LXR_SUM && dest == P_FFREQ) dest = P_MCUT;
    else if (target == LXR_SUM && dest == P_RESO) dest = P_MRESO;
    else if (target != LXR_SUM && dest == P_MCUT) dest = P_FFREQ;
    else if (target != LXR_SUM && dest == P_MRESO) dest = P_RESO;
    l->voice = (uint8_t)target;
    l->dest = (int8_t)dest;
    l->last = -1;
    int8_t list[48];
    int n = dest_list(target, list), k = 0;
    for (int i = 1; i < n; i++)
        if (list[i] == dest) k = i;
    if (!k) l->dest = -1;                   /* the new voice does not have that setting */
    kit[voice][P_LVOICE] = (uint8_t)target;
    kit[voice][P_LDEST] = (uint8_t)k;
}

#if __has_include("presets.h")
#define LXR_NO_DEST 0xFF
#include "presets.h"
#else
#define LXR_PRESETS 0
#endif

int lxr_preset_count(void) { return LXR_PRESETS; }

const char *lxr_preset_name(int n) {
#if LXR_PRESETS
    if (n >= 0 && n < LXR_PRESETS) return PRESET_NAME[n];
#endif
    (void)n;
    return "";
}

/* Every stored setting through lxr_set, as a knob would; the LFO's target last, once its
 * other settings are in place. A preset's targets are all on its own voice. */
void lxr_preset(int voice, int n) {
#if LXR_PRESETS
    if (voice < 0 || voice >= LXR_VOICES || n < 0 || n >= LXR_PRESETS) return;
    const uint8_t *f = PRESET_FIELD[voice], *v = PRESET[voice][n];
    int dest = -1, vdest = -1;
    for (int i = 0; i < PRESET_FIELDS && f[i] != 0xFF; i++) {
        if (f[i] == P_LDEST) dest = v[i] == LXR_NO_DEST ? -1 : v[i];
        else if (f[i] == P_VDEST) vdest = v[i] == LXR_NO_DEST ? -1 : v[i];
        else if (f[i] != P_LVOICE) lxr_set(voice, f[i], v[i]);
    }
    lfo_target(voice, voice, dest);
    velo_target(voice, vdest);
    vc[voice].shape_smooth = vc[voice].shape;   /* no glide from the old sound's envelope */
#else
    (void)voice;
    (void)n;
#endif
}

const lxr_page_t *lxr_page(int voice, int cat, int k) {
    for (const lxr_page_t *p = PAGES[voice]; p->name; p++)
        if (p->cat == cat && k-- == 0) return p;
    return 0;
}

uint8_t lxr_get(int voice, int p) { return kit[voice][p]; }
const uint8_t *lxr_values(int voice) { return kit[voice]; }

/* midiParser_ccHandler, for the settings each voice has. Runs in the main loop; each
 * field is one word, so the audio interrupt sees either the old or the new value. */
void lxr_set(int voice, int p, int val) {
    int mx = lxr_param_max(voice, p);
    if (val < 0) val = 0;
    if (val > mx) val = mx;
    if (p == P_LVOICE) { lfo_target(voice, val, lfo[voice].dest); return; }
    if (p == P_LDEST) {
        int8_t list[48];
        dest_list(lfo[voice].voice, list);
        lfo_target(voice, lfo[voice].voice, list[val]);
        return;
    }
    if (p == P_VDEST) {
        int8_t list[48];
        velo_list(voice, list);
        velo_target(voice, list[val]);
        return;
    }
    kit[voice][p] = cur[voice][p] = (uint8_t)val;
    apply(voice, p, val);
    lfo_again(voice, p);                        /* a modulated setting: modulate the new value */
}

void lxr_tempo(float bpm) {
    tempo = bpm;
    for (int d = 0; d < LXR_VOICES; d++) lfo_inc(&lfo[d]);
}

void lxr_seed(uint32_t seed) { rng = seed ? seed : 2463534242u; }

/* midiParser_ccHandler: a setting's value into the voice, from a knob or an LFO */
static void apply(int voice, int p, int val) {
    voice_t *v = &vc[voice];
    lfo_t *l = &lfo[voice];
    float f = (float)val / 127.0f;
    switch (p) {
    case P_COARSE: v->osc.coarse = (uint8_t)val; osc_note(&v->osc); break;
    case P_FINE: v->osc.fine = (uint8_t)val; osc_note(&v->osc); break;
    case P_WAVE: v->osc.wave = (uint8_t)val; break;
    case P_WAVE2: v->mod.wave = (uint8_t)val; break;
    case P_WAVE3: v->mod2.wave = (uint8_t)val; break;
    case P_FMAMT: v->fm_amt = f; break;
    case P_FMFREQ: case P_MODF1: v->mod.coarse = (uint8_t)val; osc_note(&v->mod); break;
    case P_MODF2: v->mod2.coarse = (uint8_t)val; osc_note(&v->mod2); break;
    case P_MIXMOD: v->mix_mode = (uint8_t)val; break;
    case P_MODG1: v->g1 = f; break;
    case P_MODG2: v->g2 = f; break;
    case P_NOISEF: v->mod.freq = f * 22000.0f; break;
    case P_MIX: v->mix = f; break;
    case P_PWM: v->pwm = f; break;
    case P_PDECAY: v->pitch_eg.decay = decay_time(val); break;
    case P_PAMT: v->pitch_amt = f * f * 32.0f; break;       /* calcPitchModAmount */
    case P_PSLOPE: decay_slope(&v->pitch_eg, val); break;
    case P_ATTACK: v->vol_eg.attack = slope_time(val, K_ATTACK); break;
    case P_DECAY:
        v->decay_closed = slope_time(val, K_DECAY);
        v->vol_eg.decay = v->decay_closed;
        break;
    case P_DECAY_OPEN: v->decay_open = slope_time(val, K_DECAY); break;
    case P_VSLOPE: slope_set(&v->vol_eg, val); break;
    case P_REPEAT: v->vol_eg.repeat = (uint8_t)val; break;
    case P_FFREQ: svf_freq(&v->filter, val); break;
    case P_RESO: svf_reso(&v->filter, val); break;
    case P_FTYPE: v->ftype = (uint8_t)(val + 1); break;
    case P_FDRIVE: v->filter.drive = 0.4f + f * f * 6.0f; break;  /* SVF_setDrive */
    case P_DIST: v->shape = 2.0f * (f - 0.0078125f) / (1.0f - (f - 0.0078125f)); break;
    case P_VAMT: v->vamt = f; break;
    case P_DECIM: v->decim_inc = decim_hz(val) / LXR_SR; break;
    case P_VOL: v->vol = f; break;
    case P_SEND: v->send = f; break;
    case P_TWAVE: v->trans.wave = (uint8_t)val; break;
    case P_TVOL: v->trans.volume = f; break;
    case P_TFREQ: v->trans.pitch = 1.0f + ((float)val / 33.9f - 0.75f); break;
    case P_VELO: v->velo_on = (uint8_t)val; break;
    case P_LWAVE: l->wave = (uint8_t)val; break;
    case P_LAMNT: l->amount = f; break;
    case P_LRATE: l->freq = lfo_hz(val); lfo_inc(l); break;
    case P_LSYNC: l->sync = (uint8_t)val; lfo_inc(l); break;
    case P_LRTRIG: l->retrigger = (uint8_t)val; break;
    case P_LPHASE: l->offset = (uint32_t)val * 33818640u; break;   /* 127: 0xFFFFFFF0 */
    default: break;
    }
}

/* The LXR's init kit (Core/Src/Preset/initKit.c, decoded with Parameters.h), with
 * VELOCITY on so that the steps' levels are heard. */
static const struct { uint8_t voice, p, v; } INIT_KIT[] = {
    {0, P_COARSE, 31}, {0, P_FINE, 63}, {0, P_DECAY, 21}, {0, P_VSLOPE, 46}, {0, P_PDECAY, 26},
    {0, P_PAMT, 44}, {0, P_PSLOPE, 22},
    {1, P_COARSE, 41}, {1, P_FINE, 63}, {1, P_DECAY, 13}, {1, P_VSLOPE, 11}, {1, P_PDECAY, 93},
    {1, P_PAMT, 14}, {1, P_PSLOPE, 10},
    {2, P_COARSE, 58}, {2, P_FINE, 63}, {2, P_DECAY, 3}, {2, P_VSLOPE, 4}, {2, P_PDECAY, 7},
    {2, P_PAMT, 127}, {2, P_PSLOPE, 14},
    {3, P_WAVE, TRI}, {3, P_COARSE, 45}, {3, P_FINE, 64}, {3, P_NOISEF, 127}, {3, P_MIX, 61},
    {3, P_DECAY, 10}, {3, P_VSLOPE, 10}, {3, P_PDECAY, 14}, {3, P_PAMT, 81}, {3, P_PSLOPE, 15},
    {4, P_WAVE, NOISE}, {4, P_COARSE, 127}, {4, P_FINE, 63}, {4, P_FFREQ, 68}, {4, P_FTYPE, 1},
    {4, P_DECAY, 107}, {4, P_VSLOPE, 0},
    {5, P_COARSE, 50}, {5, P_FINE, 63}, {5, P_MODF1, 56}, {5, P_MODF2, 127}, {5, P_MODG1, 127},
    {5, P_MODG2, 127}, {5, P_FFREQ, 104}, {5, P_FTYPE, 1}, {5, P_DECAY, 5}, {5, P_DECAY_OPEN, 17},
    {5, P_VSLOPE, 6},
};

void lxr_init(void) {
    for (int d = 0; d < LXR_VOICES; d++) {          /* lfo_init: no target */
        lfo[d].dest = -1;
        lfo[d].last = -1;
        lfo[d].voice = (uint8_t)d;
        kit[d][P_LVOICE] = (uint8_t)d;              /* the LXR's init kit says drum 1 for all */
        vc[d].vdest = -1;                           /* modNode_init: no velocity target */
    }
    for (int d = 0; d < LXR_VOICES; d++) {
        voice_t *v = &vc[d];
        v->osc.pitch_mod = v->mod.pitch_mod = v->mod2.pitch_mod = 1.0f;
        v->osc.fm = d >= LXR_CYMBAL ? 1.0f : 0.0f;
        v->mod.fine = v->mod2.fine = 64;
        v->mod.coarse = v->mod2.coarse = 70;
        v->filter.q = 0.9f;
        v->trans.pitch = 1.0f;
        v->vol_smooth = 0.8f;
        /* everything the init kit leaves at its defaults */
        static const struct { uint8_t p, v; } BASE[] = {
            {P_WAVE, SINE}, {P_WAVE2, SINE}, {P_WAVE3, SINE}, {P_FFREQ, 127}, {P_RESO, 0},
            {P_FTYPE, 0}, {P_FDRIVE, 0}, {P_DIST, 63}, {P_VOL, 127}, {P_ATTACK, 0}, {P_VSLOPE, 64},
            {P_PSLOPE, 64}, {P_FMFREQ, 0}, {P_MODF1, 0}, {P_MODF2, 0}, {P_TWAVE, 0}, {P_TVOL, 0},
            {P_TFREQ, 0}, {P_VELO, 1}, {P_FINE, 63}, {P_DECAY_OPEN, 40}, {P_NOISEF, 127},
            {P_LWAVE, LFO_SINE}, {P_LAMNT, 0}, {P_LRATE, 0}, {P_LSYNC, 0}, {P_LRTRIG, 0},
            {P_LPHASE, 0}, {P_DECIM, 0}, {P_VAMT, 0}};
        for (unsigned i = 0; i < sizeof BASE / sizeof BASE[0]; i++) lxr_set(d, BASE[i].p, BASE[i].v);
        v->shape_smooth = v->shape;
    }
    for (unsigned i = 0; i < sizeof INIT_KIT / sizeof INIT_KIT[0]; i++)
        lxr_set(INIT_KIT[i].voice, INIT_KIT[i].p, INIT_KIT[i].v);
    for (int d = 0; d < LXR_VOICES; d++) vc[d].shape_smooth = vc[d].shape;
}
