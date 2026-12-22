/* Drone: an additive drone you sculpt with your fingers. It always sounds.
 *
 * The sound is up to four notes, each built from 16 sine partials. The 16 touch keys are
 * those 16 partials, or 16 of something else, depending on the open page. Six buttons open
 * six pages; the two knobs shape the open page; the display draws what you are changing.
 *
 *   page (button)      keys                       CUTOFF knob    RESONANCE knob   SELECT turn
 *   PARTIALS (OSC)     partial on / off;          tilt:          odd / even       transpose
 *                      hold + SELECT: its level   dark..bright   balance
 *                      in 16 steps
 *   MOTION (LFO)       which partials breathe     rate           depth            transpose
 *   FILTER             16 steps that pulse the    cutoff         resonance        pulse speed
 *                      analog filter
 *   FILTER held again                             pulse attack   pulse decay      pulse amount
 *                                                 0..500 ms      50 ms..4 s       0..100 %
 *   "Held again": pressed and held while the FILTER page is open. The press that opens the page
 *   only opens it, however long it is held.
 *   FILTER held again + SELECT press: steps free / synced. Pulse speed (SELECT turn on FILTER) is
 *   then: free, the step time; synced, the tempo in BPM with a step a 16th note; synced
 *   under MIDI clock, the step length in 16ths (1/16..16/16).
 *   WARP (AMP)         which partials beat        stretch:       fold             transpose
 *                                                 bell..harmonic
 *   CHORD (ARP)        the notes (up to four)     spread         drift            transpose
 *   SPACE (SETTINGS)   16 scenes: tap to morph    reverb         echo             morph time
 *                      to one, hold to store
 *
 *   SELECT press       silence / sound (with FILTER held again: free / synced steps)
 *
 *   MIDI (USB and the JT-4000M's socket, any channel): a note sets the root, program change
 *   0..15 morphs to a scene, clock drives synced steps (start: step 1 on the next tick; while
 *   the socket has clock, clock and start from USB are ignored), and CCs set values: see
 *   CC_KNOB and midi_cc() below, and the table in README.md. Every CC value that changes on
 *   drone goes back out over USB, on the channel last received; CC 89 (0..15) asks for the
 *   level of partial 1..16, sent at once on its CC 14..29 on CC 89's channel, and frames that
 *   partial's bar on PARTIALS and MOTION.
 */
#include "jt4000.h"
#include "jt_dsp.h"

#define PARTIALS_N 16
#define VOICES 4
#define ROOT 35                             /* the lowest key is B1; the second, C2, is the usual root */
#define TAPE 4096                           /* 0.26 s of echo at 16 kHz */
#define SINE 512
#ifndef START_PAGE
#define START_PAGE 0                        /* build with DEFS=-DSTART_PAGE=2 to open on another page */
#endif

enum { PARTIALS, MOTION, FILTER, WARP, CHORD, SPACE, PAGES };

/* Partial levels: 0..128, so a SELECT click (LEVEL_CLICK) is one of 16 equal steps and a CC
 * reaches 128 different levels. */
#define LEVEL_FULL 128
#define LEVEL_CLICK 8

/* Knob settings are 0..KNOB_FULL, 16 steps for each of the 0..255 the scenes below are written
 * in: at 255, a turn of CUTOFF was heard as steps. */
#define KNOB_STEP 16
#define KNOB_FULL (255 * KNOB_STEP)

/* A scene: everything about the sound. Levels 0..LEVEL_FULL (0 = off), knobs 0..KNOB_FULL. */
typedef struct {
    uint8_t level[PARTIALS_N];
    uint16_t breathe, beat, chord, steps;
    uint16_t knob[PAGES][2];
    int8_t transpose;
    uint8_t pulse[3];                       /* the filter pulse: attack, decay, amount */
} scene_t;

/* The filter pulse as it was before it had settings: no attack, gone to 5 % in 190 ms,
 * opening 70 % of the way from the cutoff to fully open. See pulse_attack_ms() and the
 * two below it for what the bytes mean. */
#define PULSE {0, 78, 179}

#define K(a, b) {(a) * KNOB_STEP, (b) * KNOB_STEP}
static scene_t scenes[16] = {
    /* warm fifth */
    {{128, 96, 80, 64, 48, 48, 32, 32, 16, 16, 16, 0, 0, 0, 0, 0}, 0x3FC0, 0x0000, 0x4080, 0x0000,
     {K(110, 128), K(70, 130), K(170, 40), K(128, 0), K(60, 50), K(120, 70)}, 0, PULSE},
    /* hollow: odd partials only */
    {{128, 0, 96, 0, 80, 0, 64, 0, 48, 0, 32, 0, 32, 0, 16, 0}, 0x2AA8, 0x0000, 0x4004, 0x0000,
     {K(140, 128), K(50, 160), K(150, 60), K(128, 0), K(90, 40), K(150, 90)}, 0, PULSE},
    /* bell: stretched partials that beat */
    {{128, 80, 0, 96, 0, 64, 48, 0, 80, 0, 0, 48, 0, 32, 0, 32}, 0x1248, 0x5B25, 0x4000, 0x0000,
     {K(170, 128), K(40, 120), K(210, 30), K(215, 0), K(40, 30), K(200, 120)}, 12, PULSE},
    /* organ: octaves */
    {{128, 128, 0, 128, 0, 0, 0, 128, 0, 0, 0, 0, 0, 0, 0, 128}, 0x0101, 0x0000, 0x4480, 0x0000,
     {K(200, 128), K(90, 60), K(190, 20), K(128, 0), K(110, 20), K(90, 0)}, 0, PULSE},
    /* glass: only the high partials, all moving */
    {{0, 0, 0, 32, 0, 64, 0, 96, 112, 128, 96, 80, 64, 48, 32, 32}, 0x1FFF, 0x0550, 0x4081, 0x0000,
     {K(200, 128), K(120, 220), K(230, 30), K(128, 0), K(140, 90), K(210, 150)}, 0, PULSE},
    /* growl: everything, folded, pulsing through a tight filter */
    {{128, 128, 128, 128, 128, 128, 128, 128, 128, 128, 128, 128, 128, 128, 128, 128}, 0x0000, 0x0000, 0x4000, 0x8888,
     {K(150, 128), K(60, 80), K(70, 170), K(128, 150), K(180, 60), K(60, 110)}, -12, PULSE},
    /* swarm: a cluster, every partial beating and breathing */
    {{80, 80, 80, 80, 80, 80, 80, 80, 64, 64, 64, 48, 48, 32, 32, 16}, 0xFFFF, 0xFFFF, 0x6000, 0x0000,
     {K(120, 128), K(190, 200), K(140, 70), K(128, 20), K(255, 255), K(170, 100)}, 0, PULSE},
    /* whistle: one note and a filter that sings by itself */
    {{128, 32, 16, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0}, 0x0000, 0x0000, 0x4000, 0xA0A0,
     {K(128, 128), K(40, 40), K(110, 250), K(128, 0), K(20, 120), K(130, 160)}, 0, PULSE},
    /* minor: three notes, slow */
    {{128, 80, 64, 32, 48, 16, 32, 0, 16, 0, 0, 0, 0, 0, 0, 0}, 0x7E00, 0x0000, 0x4880, 0x0000,
     {K(120, 128), K(30, 170), K(160, 50), K(128, 0), K(80, 110), K(190, 60)}, 0, PULSE},
    /* buzz: bright, even partials */
    {{64, 128, 0, 128, 0, 112, 0, 96, 0, 80, 0, 64, 0, 48, 0, 32}, 0x0554, 0x1110, 0x4000, 0x8080,
     {K(220, 200), K(150, 100), K(120, 120), K(128, 60), K(120, 40), K(80, 140)}, -5, PULSE},
    /* choir: mid partials like vowel formants */
    {{96, 48, 32, 112, 128, 64, 16, 16, 32, 80, 64, 16, 0, 0, 0, 0}, 0x1E7C, 0x0000, 0x4880, 0x0000,
     {K(128, 128), K(80, 190), K(180, 30), K(128, 0), K(160, 130), K(200, 40)}, 7, PULSE},
    /* metal: squeezed partials */
    {{128, 112, 96, 96, 80, 80, 64, 64, 48, 48, 32, 32, 32, 16, 16, 16}, 0x0F0F, 0xAAAA, 0x4000, 0x0000,
     {K(180, 128), K(100, 110), K(160, 90), K(40, 30), K(70, 60), K(150, 130)}, 0, PULSE},
    /* sub: weight and little else */
    {{128, 64, 0, 16, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0}, 0x4000, 0x0000, 0x4004, 0x0000,
     {K(60, 128), K(20, 90), K(90, 100), K(128, 40), K(30, 20), K(40, 0)}, -12, PULSE},
    /* pulse: a rhythm on the filter */
    {{128, 96, 96, 64, 64, 48, 48, 32, 32, 32, 16, 16, 16, 16, 0, 0}, 0x0000, 0x0000, 0x4080, 0x9292,
     {K(160, 128), K(60, 60), K(60, 200), K(128, 90), K(100, 40), K(60, 180)}, 0, PULSE},
    /* shimmer: fifths stacked high */
    {{32, 48, 128, 32, 48, 128, 16, 32, 112, 16, 16, 96, 16, 0, 0, 64}, 0xFFFF, 0x2492, 0x4081, 0x0000,
     {K(190, 128), K(170, 180), K(220, 40), K(128, 0), K(200, 100), K(230, 170)}, 0, PULSE},
    /* one sine */
    {{128, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0}, 0x0000, 0x0000, 0x4000, 0x0000,
     {K(128, 128), K(60, 0), K(255, 0), K(128, 0), K(0, 0), K(0, 0)}, 12, PULSE},
};

/* ---- the live sound: what the scene is gliding to, and where it is now ---- */
static scene_t goal;                        /* masks and notes are used from here directly */
static float level[PARTIALS_N];             /* 0..1, gliding to goal.level */
static float knob[PAGES][2];                /* 0..1, gliding to goal.knob */
static float morph = 0.05f;                 /* how far to glide every PACE_MS */

/* morph and the pitch drift are fractions per this time. They were once applied per turn of the
 * main loop, 24 ms on the synth with the first scene (54 ms with four notes of 16 partials);
 * now they run at the 24 ms speed however long a turn is. */
#define PACE_MS 24.0f

/* ---- shared with the audio interrupt (single words: safe to write from the main loop) ---- */
static volatile uint32_t audio_blocks;      /* 2 ms each */
static uint32_t inc[VOICES][PARTIALS_N];    /* phase step of every partial; 0 = silent */
static float amp_goal[PARTIALS_N];
static float voice_goal[VOICES];            /* 1 while the note sounds */
static volatile float gain_goal, fold, echo_mix, echo_fb, reverb_mix;
static volatile int8_t scope[128];
static volatile float cut_goal, res_goal, pulse_open;       /* the filter: knobs, and how far the pulse opens it */
static volatile float pulse_rise = 1.0f, pulse_fall;        /* the pulse's change per block: added, multiplied */
static volatile float pulse;                /* the filter's pulse envelope, 0..1 */
static volatile bool pulse_rising;          /* in its attack; set by next_step() */
static volatile float pot_mean[2];          /* the knobs' readings, averaged over about 16 ms */

static float sine[SINE + 1];
static int16_t tape_buf[TAPE];
static jt_tape_t tape;
static jt_reverb_t reverb = {.decay = 0.86f, .damp = 0.35f};

static float fx(float in) {
    static float tone;
    float d = jt_tape_read(&tape, (float)(TAPE - 40));
    tone += (d - tone) * 0.5f;
    jt_tape_write(&tape, in + tone * echo_fb);
    float wet = d * echo_mix;
    return wet + jt_reverb_next(&reverb, in + wet) * reverb_mix;
}

/* The filter's two control voltages, every block (2 ms): the main loop would move them every 6
 * to 34 ms, which is heard as steps. The knobs glide with a time constant of 25 ms. */
static void move_filter(void) {
    static float cut = -1.0f, res, open;
    for (int i = 0; i < 2; i++)
        pot_mean[i] += ((float)jt_pot(i == 0 ? JT_ADC_CUTOFF : JT_ADC_RESONANCE) - pot_mean[i]) * 0.12f;
    if (cut < 0.0f) { cut = cut_goal; res = res_goal; open = pulse_open; }
    cut += (cut_goal - cut) * 0.08f;
    res += (res_goal - res) * 0.08f;
    open += (pulse_open - open) * 0.08f;
    if (pulse_rising) {                     /* a straight rise from where it is now */
        pulse += pulse_rise;
        if (pulse >= 1.0f) { pulse = 1.0f; pulse_rising = false; }
    } else pulse *= pulse_fall;
    jt_filter_fine(cut + pulse * (1.0f - cut) * open, res);
}

static void render(int16_t *out, int n) {
    static float buf[JT_AUDIO_BLOCK], amp[PARTIALS_N], voice_gain[VOICES], gain;
    static float wet_now, wet_prev, half;
    static uint32_t phase[VOICES][PARTIALS_N];
    static int alt, scope_w;
    float amp_step[PARTIALS_N], per = 1.0f / (float)n;

    audio_blocks++;
    move_filter();
    for (int i = 0; i < n; i++) buf[i] = 0.0f;
    for (int p = 0; p < PARTIALS_N; p++) amp_step[p] = (amp_goal[p] - amp[p]) * 0.25f * per;

    for (int v = 0; v < VOICES; v++) {
        float g0 = voice_gain[v], g1 = g0 + (voice_goal[v] - g0) * 0.02f, dg = (g1 - g0) * per;
        voice_gain[v] = g1;
        if (g0 < 1e-4f && g1 < 1e-4f) continue;
        for (int p = 0; p < PARTIALS_N; p++) {
            uint32_t step = inc[v][p], ph = phase[v][p];
            float a = amp[p], da = amp_step[p], g = g0;
            if (!step || (a < 1e-5f && da <= 0.0f)) continue;
            for (int i = 0; i < n; i++) {
                uint32_t at = ph >> 23;
                float s = sine[at] + (sine[at + 1] - sine[at]) * ((float)((ph >> 7) & 0xFFFF) * (1.0f / 65536.0f));
                buf[i] += s * a * g;
                a += da;
                g += dg;
                ph += step;
            }
            phase[v][p] = ph;
        }
    }
    for (int p = 0; p < PARTIALS_N; p++) amp[p] += amp_step[p] * (float)n;

    float gain_step = (gain_goal - gain) * 0.05f * per, f = fold;
    for (int i = 0; i < n; i++) {
        float x = buf[i] * gain;
        gain += gain_step;
        if (f > 0.01f) {                            /* fold: the wave bends back on itself */
            float ph = x * (1.0f + 6.0f * f) * 0.25f + 8.0f;
            float folded = jt_sin(ph - (float)(int)ph);
            float mix = f * 3.0f > 1.0f ? 1.0f : f * 3.0f;
            x += (folded - x) * mix;
        }
        float y;
        if (alt ^= 1) {                             /* echo and reverb on every second sample */
            half = x;
            y = jt_softclip(x + 0.5f * (wet_prev + wet_now));
        } else {
            wet_prev = wet_now;
            wet_now = fx(0.5f * (half + x));
            y = jt_softclip(x + wet_prev);
        }
        out[i] = (int16_t)(y * 30000.0f);
        if ((i & 3) == 0) scope[scope_w++ & 127] = (int8_t)(y * 120.0f);
    }
}

/* ---- control: every turn of the main loop, the scene into numbers for the interrupt ---- */
static const float LOG2[PARTIALS_N] = {0.0f, 1.0f, 1.585f, 2.0f, 2.3219f, 2.585f, 2.8074f, 3.0f,
                                       3.1699f, 3.3219f, 3.4594f, 3.585f, 3.7004f, 3.8074f, 3.9069f, 4.0f};
static int8_t voice_key[VOICES] = {-1, -1, -1, -1};
static float breath_phase[PARTIALS_N], drift[VOICES], drift_goal[VOICES];

/* attack 0..500 ms, finer at the short end */
static float pulse_attack_ms(uint8_t a) { float x = (float)a * (1.0f / 255.0f); return 500.0f * x * x; }
/* decay: the time to fall to 5 %, 50 ms..4 s on an even scale of ratios */
static float pulse_decay_ms(uint8_t d) { return 50.0f * jt_exp2((float)d * (6.3219f / 255.0f)); }
/* amount: how far towards fully open the pulse takes the cutoff, 0..1 */
static float pulse_amount(uint8_t m) { return (float)m * (1.0f / 255.0f); }
static int step_now;
static float step_ms = 220.0f;             /* free: the time of a step */

/* Synced steps are 16th notes: at drone's own tempo, or, while MIDI clock arrives, every
 * `clock_16ths` 16th notes of the clock (6 ticks each at 24 a quarter note). The clock is
 * read in the main loop, so a step lands up to one turn of it after its tick. */
static bool synced;
static int bpm = 120, clock_16ths = 1;
static uint32_t clock_seen;                 /* time of the last tick, ms */
static bool clock_heard;                    /* a tick has arrived since power-on */
static uint32_t clock_ticks;                /* ticks since the last start */
#define CLOCK_GONE 500                      /* ms without a tick: the clock has stopped */
/* Clock on the JT-4000M's socket wins: while it ticks, clock and start from USB are ignored */
static uint32_t socket_clock_seen;
static bool socket_clock_heard;

static bool clock_on(uint32_t t) { return synced && clock_heard && t - clock_seen < CLOCK_GONE; }
static bool muted;

static void load(const scene_t *s) { goal = *s; }

static void next_step(void) {
    step_now = (step_now + 1) & 15;
    if (goal.steps >> (15 - step_now) & 1) pulse_rising = true;
}

static uint32_t now_ms;                     /* the main loop's time, for control() */

static void control(uint32_t dt) {
    /* glide: morph of the way in PACE_MS, whatever dt is (exact for 0, PACE_MS and morph = 1) */
    float pace = (float)dt * (1.0f / PACE_MS), glide = morph * pace / (1.0f - morph + morph * pace);
    for (int p = 0; p < PARTIALS_N; p++) level[p] += ((float)goal.level[p] * (1.0f / LEVEL_FULL) - level[p]) * glide;
    for (int g = 0; g < PAGES; g++)
        for (int i = 0; i < 2; i++) knob[g][i] += ((float)goal.knob[g][i] * (1.0f / KNOB_FULL) - knob[g][i]) * glide;

    /* notes: keep the voices that still have their key, give free ones to new keys */
    for (int v = 0; v < VOICES; v++)
        if (voice_key[v] >= 0 && !(goal.chord & JT_KEYBOARD_BIT(voice_key[v]))) { voice_goal[v] = 0.0f; voice_key[v] = -1; }
    int notes = 0;
    for (int k = 0; k < JT_KEYBOARD_KEYS; k++) {
        if (!(goal.chord & JT_KEYBOARD_BIT(k))) continue;
        int have = -1, spare = -1;
        for (int v = 0; v < VOICES; v++) {
            if (voice_key[v] == k) have = v;
            if (voice_key[v] < 0 && spare < 0) spare = v;
        }
        if (have < 0 && spare >= 0) { voice_key[spare] = (int8_t)k; have = spare; }
        if (have >= 0) { voice_goal[have] = 1.0f; notes++; }
    }

    /* partial levels: tilt, odd/even balance, breathing */
    float tilt = 2.0f * (1.0f - knob[PARTIALS][0]);         /* each octave up loses 0..12 dB */
    float balance = knob[PARTIALS][1], rate = 0.02f + 1.2f * knob[MOTION][0] * knob[MOTION][0];
    float depth = knob[MOTION][1], power = 0.0f;
    for (int p = 0; p < PARTIALS_N; p++) {
        float a = level[p] * jt_exp2(-LOG2[p] * tilt);
        bool even = p & 1;                                   /* partial 2, 4, ... */
        float side = even ? balance : 1.0f - balance;
        a *= side >= 0.5f ? 1.0f : 2.0f * side;
        power += a * a;
        if (goal.breathe >> (15 - p) & 1) {
            breath_phase[p] += rate * (0.6f + 0.11f * (float)((p * 7) % 9)) * (float)dt * 0.001f;
            if (breath_phase[p] >= 1.0f) breath_phase[p] -= 1.0f;
            a *= 1.0f - depth * (0.5f + 0.5f * jt_sin(breath_phase[p]));
        }
        amp_goal[p] = a;
    }
    gain_goal = muted || power < 1e-6f || !notes ? 0.0f : 0.28f / jt_sqrt(power * (float)notes);

    /* pitches: stretch moves the partials apart or together; beat and spread detune them */
    float stretch = 1.0f + (knob[WARP][0] - 0.5f) * 0.7f;
    float spread = knob[CHORD][0] * 0.006f, wander = knob[CHORD][1];
    for (int v = 0; v < VOICES; v++) {
        if (voice_key[v] < 0) continue;
        if (jt_rand() > 1.0f - 0.04f * pace) drift_goal[v] = jt_rand();
        drift[v] += (drift_goal[v] - drift[v]) * 0.01f * pace;
        float hz = jt_note_hz((float)(ROOT + voice_key[v] + goal.transpose) + 0.35f * wander * drift[v]);
        for (int p = 0; p < PARTIALS_N; p++) {
            float f = hz * jt_exp2(LOG2[p] * stretch);
            float sign = p & 1 ? -1.0f : 1.0f;
            f *= 1.0f + sign * spread * (float)(v + 1) * 0.5f;
            if (goal.beat >> (15 - p) & 1) f *= 1.0f + 0.004f * sign;
            inc[v][p] = f < 14000.0f ? (uint32_t)(f * (4294967296.0f / (float)JT_SAMPLE_RATE)) : 0;
        }
    }

    /* the filter's steps start a pulse when lit; under MIDI clock the ticks advance them
     * (next_step() from the main loop) */
    static float step_left;
    if (!clock_on(now_ms)) {
        float len = synced ? 15000.0f / (float)bpm : step_ms;
        step_left -= (float)dt;
        if (step_left <= 0.0f) {
            step_left += len;
            if (step_left < 0.0f) step_left = len;
            next_step();
        }
    }
    float a = pulse_attack_ms(goal.pulse[0]);       /* move_filter() does the rest, a block of 2 ms at a time */
    pulse_rise = a < 2.0f ? 1.0f : 2.0f / a;
    pulse_fall = jt_exp2(-4.328f * 2.0f / pulse_decay_ms(goal.pulse[1]));  /* e^-3 = 5 % after it; 4.328 = 3 / ln 2 */
    pulse_open = pulse_amount(goal.pulse[2]);
    cut_goal = knob[FILTER][0];
    res_goal = knob[FILTER][1];

    fold = knob[WARP][1];
    reverb_mix = knob[SPACE][0] * 1.3f;
    echo_mix = knob[SPACE][1] * 0.8f;
    echo_fb = 0.25f + 0.55f * knob[SPACE][1];
}

/* ---- pictures ---- */
static void block(int x, int y, int w, int h) {
    for (int j = y; j < y + h; j++)
        for (int i = x; i < x + w; i++) jt_oled_pixel(i, j, true);
}
static void frame(int x, int y, int w, int h) {
    for (int i = x; i < x + w; i++) { jt_oled_pixel(i, y, true); jt_oled_pixel(i, y + h - 1, true); }
    for (int j = y; j < y + h; j++) { jt_oled_pixel(x, j, true); jt_oled_pixel(x + w - 1, j, true); }
}

/* Digits 0..9, 3 x 5 pixels: five rows of three bits, top row first, left pixel = 4. */
static const uint16_t DIGIT[10] = {
    075557, 026227, 071747, 071717, 055711, 074717, 074757, 071111, 075757, 075717,
};
static void digit(int x, int y, int d) {
    for (int r = 0; r < 5; r++)
        for (int c = 0; c < 3; c++)
            if (DIGIT[d] >> (3 * (4 - r) + (2 - c)) & 1) jt_oled_pixel(x + c, y + r, true);
}

/* 1..16 centred under something w pixels wide at x, top at y. Numbers 10..16 draw their
 * "1" one pixel wide (5 pixels in all), so they fit under a 4-pixel bar. */
#define NUM_Y 24
#define MARK_Y 30                           /* indicators sit below the numbers, on the bottom edge */
static void number(int x, int w, int y, int n) {
    int off = w - (n < 10 ? 3 : 5);
    x += off >= 0 ? off / 2 : -((1 - off) / 2);
    if (n >= 10) { block(x, y, 1, 5); x += 2; n -= 10; }
    digit(x, y, n);
}

/* 16 slots 8 pixels apart across the display, for steps, scenes and beating partials */
#define SLOT_X(s) (1 + 8 * (s))

/* 16 bars, 6 pixels apart, numbered 1..16 like the partials and their keys. `dots` marks
 * some of them below their numbers, `held` frames the touched keys. The bars leave x 97..127
 * to wave(). */
#define BAR_X(p) (1 + 6 * (p))
static void bars(const float *v, uint16_t dots, uint16_t held) {
    for (int p = 0; p < PARTIALS_N; p++) {
        int h = (int)(v[p] * 20.0f + 0.5f), x = BAR_X(p);
        if (h > 20) h = 20;
        if (h > 0) block(x, 22 - h, 4, h);
        else jt_oled_pixel(x + 1, 21, true);
        if (dots >> (15 - p) & 1) block(x, MARK_Y, 4, 2);
        if (held >> (15 - p) & 1) {             /* open at the bottom, so its number stays readable */
            block(x - 1, 0, 6, 1);
            block(x - 1, 0, 1, 22);
            block(x + 4, 0, 1, 22);
        }
        number(x, 4, NUM_Y, p + 1);
    }
}

/* one cycle of the wave these levels make, on the right 30 pixels */
#define WAVE_X 97
#define WAVE_W 30
static void wave(const float *a) {
    float total = 0.0f;
    int last = 16;
    for (int p = 0; p < PARTIALS_N; p++) total += a[p];
    if (total < 0.01f) total = 0.01f;
    for (int x = 0; x < WAVE_W; x++) {
        float y = 0.0f;
        for (int p = 0; p < PARTIALS_N; p++)
            if (a[p] > 0.004f) y += a[p] * sine[((p + 1) * x * SINE / WAVE_W) & (SINE - 1)];
        int py = 16 - (int)(y / total * 26.0f);
        if (py < 0) py = 0;
        if (py > 31) py = 31;
        if (x) jt_oled_line(WAVE_X + x - 1, last, WAVE_X + x, py, true);
        last = py;
    }
}

static void draw_filter(void) {
    int cx = 6 + (int)((knob[FILTER][0] + pulse * (1.0f - knob[FILTER][0]) * pulse_amount(goal.pulse[2])) * 112.0f);
    int peak = (int)(knob[FILTER][1] * 7.0f), last = 7;
    for (int x = 0; x < JT_OLED_W; x++) {
        int y = 7;
        if (x > cx) y = 7 + (x - cx) * 2;
        else if (cx - x < 8) y = 7 - peak * (8 - (cx - x)) / 8;
        if (y > 12) y = 12;
        if (x) jt_oled_line(x - 1, last, x, y, true);
        last = y;
    }
    for (int s = 0; s < 16; s++) {
        if (goal.steps >> (15 - s) & 1) block(SLOT_X(s), 16, 6, 6);
        else frame(SLOT_X(s), 16, 6, 6);
        if (s == step_now) block(SLOT_X(s) + 1, MARK_Y, 4, 2);
        number(SLOT_X(s), 6, NUM_Y, s + 1);
    }
}

/* n right-aligned in `width` characters */
static char *put_num(char *o, int n, int width) {
    char d[6];
    int k = 0;
    do { d[k++] = (char)('0' + n % 10); n /= 10; } while (n && k < 6);
    for (int i = k; i < width; i++) *o++ = ' ';
    while (k) *o++ = d[--k];
    return o;
}

/* The step timing as a line of text at row y: free, drone's tempo, or the clock's */
static void timing_text(uint32_t t, int y) {
    char text[17], *o = text;
    const char *w;
    if (clock_on(t)) {
        for (w = "CLOCK "; *w; ) *o++ = *w++;
        o = put_num(o, clock_16ths, 2); *o++ = '/'; *o++ = '1'; *o++ = '6';
    } else if (synced) {
        for (w = "SYNC "; *w; ) *o++ = *w++;
        o = put_num(o, bpm, 3);
        for (w = " BPM"; *w; ) *o++ = *w++;
    } else {
        for (w = "FREE "; *w; ) *o++ = *w++;
        o = put_num(o, (int)(step_ms + 0.5f), 4);
        for (w = " ms"; *w; ) *o++ = *w++;
    }
    *o = 0;
    jt_oled_text(0, y, text);
}

/* While FILTER is held again: the pulse's three settings, the step timing, and the pulse's shape
 * at full height (the amount is in the text): 10 ms a pixel, or less detail when attack and
 * decay together are longer than the display */
static void draw_pulse(uint32_t t) {
    float a = pulse_attack_ms(goal.pulse[0]), d = pulse_decay_ms(goal.pulse[1]);
    float m = pulse_amount(goal.pulse[2]);
    char text[17], *o = text;
    *o++ = 'A'; o = put_num(o, (int)(a + 0.5f), 3);
    *o++ = ' '; *o++ = 'D'; o = put_num(o, (int)(d + 0.5f), 4);
    *o++ = ' '; o = put_num(o, (int)(m * 100.0f + 0.5f), 3); *o++ = '%';
    *o = 0;
    jt_oled_text(0, 0, text);
    timing_text(t, 9);
    float per_px = (a + d) * (1.0f / 120.0f);
    if (per_px < 10.0f) per_px = 10.0f;
    int last = 31;
    for (int x = 0; x < JT_OLED_W; x++) {
        float ms = (float)x * per_px, v;
        if (ms < a) v = ms / a;
        else v = jt_exp2(-4.328f * (ms - a) / d);
        int y = 31 - (int)(v * 12.0f + 0.5f);
        if (x) jt_oled_line(x - 1, last, x, y, true);
        last = y;
    }
}

static void draw_warp(uint32_t t) {
    float stretch = 1.0f + (knob[WARP][0] - 0.5f) * 0.7f;
    for (int p = 0; p < PARTIALS_N; p++) {
        int x = 2 + (int)(LOG2[p] * stretch * 23.0f);
        int h = 2 + (int)(level[p] * 19.0f);
        bool beats = goal.beat >> (15 - p) & 1;
        if (beats) block(SLOT_X(p) + 1, MARK_Y, 4, 2);      /* which partials beat, by number */
        number(SLOT_X(p), 6, NUM_Y, p + 1);
        if (x > 127) continue;
        if (beats && ((t >> 7) + (uint32_t)p) & 1) x++;     /* beating partials shiver */
        for (int y = 22 - h; y < 22; y++) jt_oled_pixel(x, y, true);
    }
    int f = (int)(knob[WARP][1] * 30.0f);                    /* fold: a wave bending back */
    for (int i = 0; i < f; i++) jt_oled_pixel(127 - i, i % 4 < 2 ? 0 : 1, true);
}

static void draw_chord(void) {
    static const uint8_t SHARPS[12] = {0, 1, 0, 1, 0, 0, 1, 0, 1, 0, 1, 0};     /* from C: C# D# F# G# A# */
    for (int k = 0; k < JT_KEYBOARD_KEYS; k++) {
        bool sharp = SHARPS[(k + 11) % 12];                  /* key 0 is a B */
        int x = k * 8, top = sharp ? 6 : 12;
        frame(x, top, 7, 32 - top);
        if (sharp) block(x, top, 7, 4);
        if (goal.chord & JT_KEYBOARD_BIT(k)) block(x + 2, 22, 3, 6);
    }
    int tr = goal.transpose, ax = tr < 0 ? -tr : tr;         /* transpose: a row of ticks from the centre */
    for (int i = 0; i < ax; i++) jt_oled_pixel(64 + (tr < 0 ? -1 - 2 * i : 2 * i), 1, true);
    block(63, 0, 1, 3);
}

static void draw_space(int current, uint32_t flash) {
    int last = 6;
    for (int x = 0; x < JT_OLED_W; x++) {
        int y = 6 - scope[x] / 20;
        if (y < 0) y = 0;
        if (y > 12) y = 12;
        if (x) jt_oled_line(x - 1, last, x, y, true);
        last = y;
    }
    for (int s = 0; s < 16; s++) {
        if (s == current) block(SLOT_X(s), 16, 6, 6);
        else frame(SLOT_X(s), 16, 6, 6);
        number(SLOT_X(s), 6, NUM_Y, s + 1);
    }
    if (flash) frame(0, 14, 128, 10);
}

/* MIDI CC, any channel, from USB or the JT-4000M's socket. Where a stock CC means the same
 * kind of thing it keeps its number (docs/FIRMWARE-MAP.md: 74 cutoff, 71 resonance, 70 and 72
 * LFO1 amount and speed, 85 and 86 VCF attack and decay, 47 VCF envelope amount); the rest
 * use numbers the MIDI standard leaves undefined (14..31, 102..119). */
static const uint8_t CC_KNOB[PAGES][2] = {
    {102, 103},                             /* PARTIALS: tilt, odd / even */
    {72, 70},                               /* MOTION: rate, depth */
    {74, 71},                               /* FILTER: cutoff, resonance */
    {104, 105},                             /* WARP: stretch, fold */
    {106, 107},                             /* CHORD: spread, drift */
    {108, 109},                             /* SPACE: reverb, echo */
};
#define CC_LEVEL 14                         /* 14..29: the level of partial 1..16 */
#define CC_ATTACK 85
#define CC_DECAY 86
#define CC_AMOUNT 47
#define CC_STEP 110                         /* pulse speed: free 2 s..40 ms a step, synced 30..300 BPM,
                                               under MIDI clock 1..16 16ths a step */
#define CC_SYNC 113                         /* 0..63 free, 64..127 synced */
#define CC_MORPH 111                        /* morph time: 0 = fastest .. 127 = slowest */
#define CC_TRANSPOSE 112                    /* 64 = none, 40..88 = -24..+24 semitones */
#define CC_SELECT 89                        /* 0..15 (above: 15): a controller chose partial 1..16;
                                               drone answers with that partial's level CC */

/* bit 2 * page + knob: a CC set what that knob sets; bits 12 and 13: the pulse's attack
 * and decay. The main loop hands such a knob back to the takeover rule, so a knob that
 * already owned its value does not write its own position over the CC's at once. */
static uint16_t cc_hit;

/* CC values from drone's settings, the reverse of midi_cc(). The two curves below are shared
 * with midi_cc(), so a value that came in maps back to itself. */
static float step_ms_cc(int v) { return 2000.0f * jt_exp2((float)v * (-5.6439f / 127.0f)); }  /* log2 50 */
static float morph_cc(int v) { return 0.5f * jt_exp2((float)v * (-7.9658f / 127.0f)); }       /* log2 250 */
static int bpm_cc(int v) { return 30 + v * 270 / 127; }
static int clock_cc(int v) { return 1 + v * 15 / 127; }

static int to7(int v255) { return (v255 * 127 + 127) / 255; }   /* exact inverse of v * 255 / 127 */

/* the CC value whose f(v) is nearest x, for an f that falls as v rises; nearest as a ratio */
static int nearest_falling(float (*f)(int), float x) {
    int lo = 0, hi = 127;                                   /* first v with f(v) <= x */
    while (lo < hi) {
        int mid = (lo + hi) / 2;
        if (f(mid) <= x) hi = mid;
        else lo = mid + 1;
    }
    return lo > 0 && f(lo - 1) * f(lo) < x * x ? lo - 1 : lo;
}
/* the CC value whose g(v) is nearest n, for an integer g that rises with v */
static int nearest_rising(int (*g)(int), int n) {
    int v = 0;
    while (v < 127 && g(v) < n) v++;
    return v > 0 && n - g(v - 1) < g(v) - n ? v - 1 : v;
}

/* what drone would send for this CC now; -1 for a CC it does not use */
static int cc_value(int cc) {
    for (int g = 0; g < PAGES; g++)
        for (int i = 0; i < 2; i++)
            if (cc == CC_KNOB[g][i]) return to7(goal.knob[g][i] / KNOB_STEP);
    if (cc >= CC_LEVEL && cc < CC_LEVEL + PARTIALS_N) {
        int l = goal.level[cc - CC_LEVEL];
        return l > 127 ? 127 : l;                           /* full (128) goes out as 127 */
    }
    if (cc == CC_ATTACK) return to7(goal.pulse[0]);
    if (cc == CC_DECAY) return to7(goal.pulse[1]);
    if (cc == CC_AMOUNT) return to7(goal.pulse[2]);
    if (cc == CC_STEP)
        return clock_on(now_ms) ? nearest_rising(clock_cc, clock_16ths)
             : synced           ? nearest_rising(bpm_cc, bpm)
                                : nearest_falling(step_ms_cc, step_ms);
    if (cc == CC_SYNC) return synced ? 127 : 0;
    if (cc == CC_MORPH) return nearest_falling(morph_cc, morph);
    if (cc == CC_TRANSPOSE) return 64 + goal.transpose;
    return -1;
}

/* Feedback over USB (the JT-4000M's socket only receives): the main loop sends every CC whose
 * cc_value() differs from fb_said, so a knob, a key, SELECT, a scene or a note on drone shows
 * on a controller. A CC that comes in sets fb_said to what drone made of it, so drone does
 * not echo it. CC_SELECT is answered at once, on its own channel, also when the level has
 * not changed; it changes nothing in the sound. */
static uint8_t fb_said[128];                /* 0xFF: not known, send */
static uint8_t fb_channel;                  /* 0..15, the channel of the last message received */
static int8_t midi_partial = -1;            /* the partial CC_SELECT chose last, framed on the bars */
#define FB_PER_LOOP 16                      /* one USB packet; the rest go in the next turn */

static void midi_cc(int cc, int v, int channel) {
    int v255 = v * 255 / 127;
    for (int g = 0; g < PAGES; g++)
        for (int i = 0; i < 2; i++)
            if (cc == CC_KNOB[g][i]) {
                goal.knob[g][i] = (uint16_t)(v255 * KNOB_STEP);
                knob[g][i] = (float)v255 * (1.0f / 255.0f);
                cc_hit |= (uint16_t)(1u << (2 * g + i));
            }
    if (cc >= CC_LEVEL && cc < CC_LEVEL + PARTIALS_N) {
        int p = cc - CC_LEVEL;
        goal.level[p] = (uint8_t)(v == 127 ? LEVEL_FULL : v);   /* the value itself; 127 = full */
        level[p] = (float)goal.level[p] * (1.0f / LEVEL_FULL);
    }
    if (cc == CC_ATTACK) { goal.pulse[0] = (uint8_t)v255; cc_hit |= 1u << 12; }
    if (cc == CC_DECAY) { goal.pulse[1] = (uint8_t)v255; cc_hit |= 1u << 13; }
    if (cc == CC_AMOUNT) goal.pulse[2] = (uint8_t)v255;
    if (cc == CC_STEP) {                    /* what a SELECT turn on FILTER sets in the current mode */
        if (clock_on(now_ms)) clock_16ths = clock_cc(v);
        else if (synced) bpm = bpm_cc(v);
        else step_ms = step_ms_cc(v);
    }
    if (cc == CC_SYNC) synced = v >= 64;
    if (cc == CC_MORPH) morph = morph_cc(v);
    if (cc == CC_TRANSPOSE) {
        int t = v - 64;
        goal.transpose = (int8_t)(t < -24 ? -24 : t > 24 ? 24 : t);
    }
    int now = cc_value(cc);
    if (now >= 0) fb_said[cc] = (uint8_t)now;
    if (cc == CC_SELECT) {
        int p = v < PARTIALS_N ? v : PARTIALS_N - 1;
        int level_cc = CC_LEVEL + p, l = cc_value(level_cc);
        jt_midi_send((uint8_t)(0xB0 | channel), (uint8_t)level_cc, (uint8_t)l);
        fb_said[level_cc] = (uint8_t)l;
        midi_partial = (int8_t)p;
    }
}

/* The SDK's I2C and display are busy waits, and the audio interrupt takes its share first. So
 * the main loop reads and draws by the clock, not once a turn: buttons every SCAN_MS, touch
 * keys every TOUCH_MS, a picture FRAME_GAP_MS after the last one was done, sent only if it
 * changed. The turns between stay short, for the filter pulse, MIDI clock, the knobs and
 * SELECT. The gap counts from the end because a picture takes up to 30 ms at an audio load of
 * 77 % (four notes of 16 partials): a fixed 30 ms period left no turn without one. */
#define SCAN_MS 28
#define TOUCH_MS 16
#define FRAME_GAP_MS 16

/* The bus of the buttons and their lights, five times faster than the SDK's 300: about 90 kHz.
 * Stock runs it at 400 kHz (docs/HARDWARE.md). The touch keys' bus stays at 300. */
static void fast_bus(bool on) {
#ifndef JT_HOST
    extern uint32_t jt_i2c_spin;
    jt_i2c_spin = on ? 60 : 300;
#else
    (void)on;
#endif
}

static uint8_t leds = 0xFF, leds_want;      /* the button lights: sent, and to send */

/* bit n = the button of page n, bit 6 = SELECT pressed. One reading decides, both ways, because
 * readings are at least SCAN_MS apart, longer than a contact bounces. Not shorter: a reading
 * restarts the button chip's scan, and under 20 ms a held button reads as let go
 * (docs/HARDWARE.md). Not longer: the gap in the user's double clicks is 56 to 72 ms. The
 * lights are on the same chip, so they are sent right after a reading and the wait starts
 * after them. */
static uint8_t buttons(void) {
    static uint8_t state;
    static uint32_t since;
    if (audio_blocks * 2 - since < SCAN_MS) return state;
    fast_bus(true);
    uint8_t k = jt_keys_raw(0);
    if (leds != leds_want) { leds = leds_want; jt_leds(leds); }
    fast_bus(false);
    since = audio_blocks * 2;
    state = 0;
    if (jt_button_osc()) state |= 1;
    if (k & JT_KEY_LFO) state |= 2;
    if (k & JT_KEY_FILTER) state |= 4;
    if (k & JT_KEY_AMP) state |= 8;
    if (k & JT_KEY_ARP) state |= 16;
    if (jt_button_settings()) state |= 32;
    if (k & JT_KEY_SELECT) state |= 64;
    return state;
}

/* Send the picture only if it changed: comparing takes an eighth of the time of sending. */
static void show(void) {
    static uint32_t shown;
    uint32_t h = 1;
    for (int y = 0; y < JT_OLED_H; y++)
        for (int x = 0; x < JT_OLED_W; x++) h = h * 16777619u ^ jt_oled_get(x, y);
    if (h == shown) return;
    shown = h;
    buttons();                              /* if due: not a picture late. The next turn sees it */
    jt_oled_flush();
}

/* A knob's position, 0..4095. The averaged reading still moves by about 4 with the knob at rest
 * (measured on a JT-4000M; single readings by 12 to 16), so the position follows it at a
 * distance of up to POT_SLACK: it stands still at rest and moves in single steps in a turn. */
#define POT_SLACK 4
static int pot(int i) {
    static int at[2];
    int now = (int)(pot_mean[i] + 0.5f);
    if (now > at[i] + POT_SLACK) at[i] = now - POT_SLACK;
    if (now < at[i] - POT_SLACK) at[i] = now + POT_SLACK;
    return at[i];
}

int main(void) {
    int page = START_PAGE, current = 0, quiet = 0;
    int anchor[2], owns[2] = {0, 0};
    uint16_t last_bits = 0, stable = 0, touched = 0, turned = 0;
    uint8_t held = 0, ev[4], remembered[PARTIALS_N];
    uint32_t t_last, key_since = 0, stored_at = 0, touch_read = 0, drawn = 0;
    bool pulse_edit_was = false, filter_again = false;   /* FILTER went down on its own page */
    uint32_t info_at = 0;                   /* when the step timing last changed, to show it */
    int32_t enc_last;

    jt_init();
    for (int i = 0; i <= SINE; i++) sine[i] = jt_sin((float)i * (1.0f / (float)SINE));
    for (int p = 0; p < PARTIALS_N; p++) remembered[p] = LEVEL_FULL;
    jt_tape_init(&tape, tape_buf, TAPE);
    load(&scenes[0]);
    morph = 1.0f;                           /* jump to the first scene, then glide from there */
    control((uint32_t)PACE_MS);
    morph = 0.05f;
    jt_audio_init(render);
    jt_usb_init();

    leds_want = (uint8_t)(1u << page);
    for (int i = 0; i < 25; i++) { held = buttons(); jt_delay_ms(8); }   /* 200 ms, 6 readings */
    enc_last = jt_encoder();
    anchor[0] = pot(0);
    anchor[1] = pot(1);
    t_last = audio_blocks * 2;
    for (int cc = 0; cc < 128; cc++) {      /* the start is not sent: only what changes later */
        int v = cc_value(cc);
        fb_said[cc] = (uint8_t)(v < 0 ? 0xFF : v);
    }

    for (;;) {
        jt_delay_ms(4);
        uint32_t t = audio_blocks * 2, dt = t - t_last;
        t_last = t;

        /* buttons: a page each; SELECT silences */
        uint8_t now = buttons(), pressed = (uint8_t)(now & ~held);
        held = now;
        if (pressed & 4) filter_again = page == FILTER;     /* before the press opens the page */
        if (!((now & 1) && (now & 32)))
            for (int i = 0; i < PAGES; i++)
                if ((pressed & (1u << i)) && i != page) {
                    page = i;
                    leds_want = (uint8_t)(1u << i);     /* buttons() sends it */
                    anchor[0] = pot(0);
                    anchor[1] = pot(1);
                    owns[0] = owns[1] = 0;
                }
        bool pulse_edit = (now & 4) && filter_again && page == FILTER;
        if ((pressed & 64) && pulse_edit) { synced = !synced; info_at = t; }
        else if (pressed & 64) muted = !muted;

        /* holding FILTER on its page turns the knobs and SELECT to the filter pulse; the knobs start
         * over from where they stand, so neither the pulse nor the cutoff jumps */
        if (pulse_edit != pulse_edit_was) {
            pulse_edit_was = pulse_edit;
            anchor[0] = pot(0);
            anchor[1] = pot(1);
            owns[0] = owns[1] = 0;
        }

        /* keyboard: two agreeing readings to change, three empty ones to let go */
        if (t - touch_read >= TOUCH_MS) {
            touch_read = t;
            uint16_t bits = jt_keyboard();
            if (bits) { quiet = 0; if (bits == last_bits) stable = bits; }
            else if (++quiet >= 3) stable = 0;
            last_bits = bits;
        }
        uint16_t down = (uint16_t)(stable & ~touched), up = (uint16_t)(touched & ~stable);
        touched = stable;
        if (down) { key_since = t; stored_at = 0; }
        if (down && !(touched & ~down)) turned = 0;

        /* SELECT turn: the held partials' level, or the page's own setting */
        int steps = (jt_encoder() - enc_last) / 8;
        if (steps) {
            enc_last += steps * 8;
            if (pulse_edit) {                                /* the pulse's amount, 3 % a click */
                int v = goal.pulse[2] + 8 * steps;
                goal.pulse[2] = (uint8_t)(v < 0 ? 0 : v > 255 ? 255 : v);
            } else if (page == PARTIALS && stable) {
                turned |= stable;
                for (int p = 0; p < PARTIALS_N; p++) {
                    if (!(stable >> (15 - p) & 1)) continue;
                    /* to the next multiple of LEVEL_CLICK in the turn's direction, so a level a
                     * CC left between two steps lands on the grid first: 13 -> 16 up, 8 down */
                    int v = goal.level[p];
                    v = steps > 0 ? (v / LEVEL_CLICK + steps) * LEVEL_CLICK
                                  : ((v + LEVEL_CLICK - 1) / LEVEL_CLICK + steps) * LEVEL_CLICK;
                    goal.level[p] = (uint8_t)(v < 0 ? 0 : v > LEVEL_FULL ? LEVEL_FULL : v);
                    level[p] = (float)goal.level[p] * (1.0f / LEVEL_FULL);
                }
            } else if (page == FILTER) {
                if (clock_on(t)) {                          /* the step's length, in 16ths */
                    clock_16ths += steps;
                    if (clock_16ths < 1) clock_16ths = 1;
                    if (clock_16ths > 16) clock_16ths = 16;
                } else if (synced) {                        /* drone's tempo, 1 BPM a click */
                    bpm += steps;
                    if (bpm < 30) bpm = 30;
                    if (bpm > 300) bpm = 300;
                } else {
                    step_ms *= jt_exp2(-0.12f * (float)steps);
                    if (step_ms < 40.0f) step_ms = 40.0f;
                    if (step_ms > 2000.0f) step_ms = 2000.0f;
                }
                info_at = t;
            } else if (page == SPACE) {
                morph *= jt_exp2(-0.4f * (float)steps);     /* right: slower */
                if (morph < 0.002f) morph = 0.002f;
                if (morph > 0.5f) morph = 0.5f;
            } else {
                int v = goal.transpose + steps;
                goal.transpose = (int8_t)(v < -24 ? -24 : v > 24 ? 24 : v);
            }
        }

        /* keys: what a tap means depends on the page */
        for (int k = 0; k < JT_KEYBOARD_KEYS; k++) {
            uint16_t b = JT_KEYBOARD_BIT(k);
            if (page == SPACE) {
                if ((stable & b) && key_since && t - key_since > 900 && !stored_at) {    /* hold: store */
                    scenes[k] = goal;
                    for (int p = 0; p < PARTIALS_N; p++) scenes[k].level[p] = goal.level[p];
                    current = k;
                    stored_at = t;
                    turned |= b;
                }
                if ((up & b) && !(turned & b)) {                                         /* tap: morph to it */
                    load(&scenes[k]);
                    current = k;
                    anchor[0] = pot(0);
                    anchor[1] = pot(1);
                    owns[0] = owns[1] = 0;
                }
                continue;
            }
            if (!(up & b) || (turned & b)) continue;
            switch (page) {
            case PARTIALS:
                if (goal.level[k]) { remembered[k] = goal.level[k]; goal.level[k] = 0; }
                else goal.level[k] = remembered[k];
                level[k] = (float)goal.level[k] * (1.0f / LEVEL_FULL);
                break;
            case MOTION: goal.breathe ^= b; break;
            case FILTER: goal.steps ^= b; break;
            case WARP:   goal.beat ^= b; break;
            default: {                                       /* CHORD: at most four notes */
                int count = 0;
                for (int i = 0; i < 16; i++) count += goal.chord >> i & 1;
                if ((goal.chord & b) || count < VOICES) goal.chord ^= b;
            }
            }
        }
        if (!stable) turned = 0;
        if (stored_at && t - stored_at > 500 && !stable) stored_at = 0;

        /* knobs: each takes over the open page's control once it has been moved */
        for (int i = 0; i < 2; i++) {
            int raw = pot(i), d = raw - anchor[i];
            if (!owns[i] && (d > 90 || d < -90)) owns[i] = 1;
            if (!owns[i]) continue;
            int v = raw >= 4000 ? KNOB_FULL : raw <= 10 ? 0 : (raw - 10) * KNOB_FULL / 3990;
            if (pulse_edit) {                                /* left attack, right decay */
                goal.pulse[i] = (uint8_t)(v / KNOB_STEP);
                continue;
            }
            if (v != goal.knob[page][i]) {
                goal.knob[page][i] = (uint16_t)v;
                knob[page][i] = (float)v * (1.0f / KNOB_FULL);
            }
        }

        while (jt_midi_get(ev)) {
            int kind = ev[0] & 0x0F;
            if (kind >= 8 && kind <= 0xE) fb_channel = ev[1] & 0x0F;   /* answer on the sender's channel */
            if (kind == 0xF && (ev[1] == 0xF8 || ev[1] == 0xFA)) {
                if ((ev[0] & 0xF0) == JT_MIDI_SOCKET) { socket_clock_seen = t; socket_clock_heard = true; }
                else if (socket_clock_heard && t - socket_clock_seen < CLOCK_GONE) continue;
            }
            if (kind == 9 && ev[3]) {
                int v = ev[2] - (ROOT + 1);
                goal.transpose = (int8_t)(v < -24 ? -24 : v > 24 ? 24 : v);
            } else if (kind == 0xB) {
                midi_cc(ev[2], ev[3], ev[1] & 0x0F);
            } else if (kind == 0xF && ev[1] == 0xF8) {      /* clock tick */
                bool was = clock_on(t);
                clock_seen = t;
                clock_heard = true;
                if (synced && !was) info_at = t;            /* show that the clock took over */
                if (clock_on(t) && clock_ticks % (uint32_t)(6 * clock_16ths) == 0) next_step();
                clock_ticks++;
            } else if (kind == 0xF && ev[1] == 0xFA) {      /* start: the next tick is step 1 */
                clock_ticks = 0;
                step_now = 15;
            } else if (kind == 0xC && ev[2] < 16) {          /* program change 0..15: morph to a scene */
                load(&scenes[ev[2]]);
                current = ev[2];
                cc_hit = 0x3FFF;                            /* as a tap on a scene key */
            }
        }
        for (int i = 0; i < 2; i++)
            if (cc_hit >> (pulse_edit_was && page == FILTER ? 12 + i : 2 * page + i) & 1) {
                anchor[i] = pot(i);
                owns[i] = 0;
            }
        cc_hit = 0;

        if (synced && clock_heard && !clock_on(t) && t - clock_seen < CLOCK_GONE + 20)
            info_at = t;                                    /* show that drone's own tempo is back */
        now_ms = t;
        control(dt);

        for (int cc = 0, n = 0; cc < 128 && n < FB_PER_LOOP; cc++) {
            int v = cc_value(cc);
            if (v < 0 || v == fb_said[cc]) continue;
            jt_midi_send((uint8_t)(0xB0 | fb_channel), (uint8_t)cc, (uint8_t)v);
            fb_said[cc] = (uint8_t)v;
            n++;
        }

        if (t - drawn < FRAME_GAP_MS) continue;
        jt_oled_clear();
        uint16_t chosen = midi_partial >= 0 ? JT_KEYBOARD_BIT(midi_partial) : 0;   /* by CC_SELECT */
        switch (page) {
        case PARTIALS: bars(level, 0, stable | chosen); wave(amp_goal); break;
        case MOTION:   bars(amp_goal, goal.breathe, stable | chosen); wave(amp_goal); break;
        case FILTER:
            if (pulse_edit) draw_pulse(t);
            else {
                draw_filter();
                if (info_at && t - info_at < 1500) {       /* 1.5 s in place of the curve */
                    for (int y = 0; y < 13; y++)
                        for (int x = 0; x < JT_OLED_W; x++) jt_oled_pixel(x, y, false);
                    timing_text(t, 2);
                }
            }
            break;
        case WARP:     draw_warp(t); break;
        case CHORD:    draw_chord(); break;
        default:       draw_space(current, stored_at);
        }
        if (muted) { block(120, 0, 2, 6); block(124, 0, 2, 6); }
        show();
        drawn = audio_blocks * 2;
    }
}
