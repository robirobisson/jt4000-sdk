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
 * - The sine comes from jt_osc (sdk/src/dsp.c) instead of the LXR's 8 KB sine table; it
 *   measured the same. Saw, square and triangle read the LXR's own tables, but only the 7
 *   of 11 per wave that the LXR reads (wavetables.h, 43 KB). jt_osc's saw and square were
 *   tried and rejected: they buzzed (aliasing 21 dB above the tables' at 4 to 16 kHz),
 *   were brighter, and lost 5 to 9 dB at the cymbal's pitches (README). -DLXR_JT_OSC
 *   builds that version again. Phase stays a 32-bit count, as on the LXR.
 * - The 12 transient samples are resampled from 44.14 kHz to 32 kHz (transients.h).
 * - Not ported: LFOs, velocity modulation targets, sample-rate decimation, pan, the FX bus.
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
static float table_read(const int16_t *t, uint32_t ph) {
    uint32_t itg = ph >> 22, frac = ph & 0x3FFFFF;
    int16_t a = t[itg], b = t[(itg + 1) & 0x3FF];
    return (float)(int16_t)(a + (int16_t)(((int64_t)(b - a) * frac) >> 22)) * (1.0f / 32768.0f);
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
    if (wave != SINE)
        return table_read((wave == TRI ? WT_TRI : wave == SAW ? WT_SAW : WT_REC)[o->table], ph);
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
typedef struct { float f, g, q, s1, s2, a, b, drive; uint8_t open; } svf_t;   /* ResonantFilter.c */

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
}
static void svf_reso(svf_t *s, int v) {
    s->q = 1.0f - (float)v / 127.0f;
    if (s->q < 0.1f) s->q = 0.02f;
}

static void svf_block(svf_t *s, int type, float *buf, int n) {
    if (type == F_OFF || type < F_LP) return;
    const float f = s->g, R = s->open ? 1.0f : s->q, ff = f * f;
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
    uint8_t ftype, mix_mode, velo_on;
} voice_t;

static voice_t vc[LXR_VOICES];
static uint8_t kit[LXR_VOICES][LXR_PARAMS];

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

void lxr_render(float *out, int n) {
    for (int i = 0; i < n; i += BLOCK) {
        int m = n - i < BLOCK ? n - i : BLOCK;
        for (int d = LXR_DRUM1; d <= LXR_DRUM3; d++) drum_block(&vc[d], out + i, m);
        snare_block(&vc[LXR_SNARE], out + i, m);
        metal_block(&vc[LXR_CYMBAL], out + i, m, 1.0f);
        metal_block(&vc[LXR_HAT], out + i, m, 0.5f);
    }
}

void lxr_trigger(int voice, int velocity, int open) {
    voice_t *v = &vc[voice];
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
};

uint8_t lxr_param_max(int p) {
    switch (p) {
    case P_WAVE: case P_WAVE2: case P_WAVE3: return WAVES - 1;
    case P_FTYPE: return F_OFF - 1;     /* shown 0..7: LP HP BP UBP NCH PEK LP2 OFF */
    case P_TWAVE: return TR_COUNT + 1;
    case P_MIXMOD: case P_VELO: return 1;
    default: return 127;
    }
}

const char *lxr_value_name(int p, int v) {
    static const char *const WAVE[WAVES] = {"SIN", "TRI", "SAW", "REC", "NOI", "PWM"};
    static const char *const FILT[8] = {"LP", "HP", "BP", "UBP", "NCH", "PEK", "LP2", "OFF"};
    static const char *const TRANS[TR_COUNT + 2] = {"SNP", "OFS", "CLK", "CK2", "TIK", "KIK", "RIM",
                                                    "DRP", "HAT", "CLP", "KK2", "SNR", "TOM", "SP2"};
    if (v < 0 || v > lxr_param_max(p)) return 0;
    switch (p) {
    case P_WAVE: case P_WAVE2: case P_WAVE3: return WAVE[v];
    case P_FTYPE: return FILT[v];
    case P_TWAVE: return TRANS[v];
    case P_MIXMOD: return v ? "MIX" : "FM";
    case P_VELO: return v ? "ON" : "OFF";
    default: return 0;
    }
}

/* Pages in categories named after the JT-4000's buttons, in the buttons' order. Each
 * category holds the same kinds of page for every voice, so the edit page opens a new
 * voice on the same kind of page. */
#define TUNE_OSC {LXR_CAT_OSC, "TUNE", P_COARSE, P_FINE}, {LXR_CAT_OSC, "OSC", P_WAVE, P_PWM}
#define FM_3 {LXR_CAT_OSC, "FM", P_WAVE2, P_WAVE3}, {LXR_CAT_OSC, "FM", P_MODF1, P_MODF2}, \
    {LXR_CAT_OSC, "FM", P_MODG1, P_MODG2}
#define FILTER {LXR_CAT_FILTER, "FILT", P_FFREQ, P_RESO}, {LXR_CAT_FILTER, "FILT", P_FTYPE, P_FDRIVE}
#define REST {LXR_CAT_ARP, "CLICK", P_TWAVE, P_TFREQ}, {LXR_CAT_ARP, "CLICK", P_TVOL, -1}, \
    {LXR_CAT_SETTINGS, "LEVEL", P_VOL, P_VELO}, {LXR_CAT_SETTINGS, "FX", P_DIST, -1}, {0, 0, -1, -1}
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

const lxr_page_t *lxr_page(int voice, int cat, int k) {
    for (const lxr_page_t *p = PAGES[voice]; p->name; p++)
        if (p->cat == cat && k-- == 0) return p;
    return 0;
}

uint8_t lxr_get(int voice, int p) { return kit[voice][p]; }

/* midiParser_ccHandler, for the settings each voice has. Runs in the main loop; each
 * field is one word, so the audio interrupt sees either the old or the new value. */
void lxr_set(int voice, int p, int val) {
    voice_t *v = &vc[voice];
    int mx = lxr_param_max(p);
    if (val < 0) val = 0;
    if (val > mx) val = mx;
    kit[voice][p] = (uint8_t)val;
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
    case P_VOL: v->vol = f; break;
    case P_TWAVE: v->trans.wave = (uint8_t)val; break;
    case P_TVOL: v->trans.volume = f; break;
    case P_TFREQ: v->trans.pitch = 1.0f + ((float)val / 33.9f - 0.75f); break;
    case P_VELO: v->velo_on = (uint8_t)val; break;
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
            {P_TFREQ, 0}, {P_VELO, 1}, {P_FINE, 63}, {P_DECAY_OPEN, 40}, {P_NOISEF, 127}};
        for (unsigned i = 0; i < sizeof BASE / sizeof BASE[0]; i++) lxr_set(d, BASE[i].p, BASE[i].v);
        v->shape_smooth = v->shape;
    }
    for (unsigned i = 0; i < sizeof INIT_KIT / sizeof INIT_KIT[0]; i++)
        lxr_set(INIT_KIT[i].voice, INIT_KIT[i].p, INIT_KIT[i].v);
    for (int d = 0; d < LXR_VOICES; d++) vc[d].shape_smooth = vc[d].shape;
}
