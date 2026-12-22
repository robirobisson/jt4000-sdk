/* drumstack: a six-voice drum machine with the LXR-02's drum voices. The 16 touch keys
 * are the 16 steps of a bar; six buttons are the six voices: DRUM 1 (OSC), DRUM 2 (LFO),
 * DRUM 3 (FILTER), SNARE (AMP), CYMBAL (ARP), HAT (SETTINGS).
 *
 * Two pages. The main page shows all six voices; the edit page shows one voice's settings.
 *
 *                            main page                     edit page
 *   tap a voice button       select it (its steps on the   open the category printed on
 *                            keys); tap it again: edit it  the button: OSC, FILTER, AMP,
 *                                                          ARP (click), SETTINGS (level,
 *                                                          velocity target, FX, reverb
 *                                                          send), LFO
 *   tap SELECT               play / stop                   back to the main page
 *   turn SELECT              tempo (without MIDI clock)    page, within the category
 *   knobs                    analog filter: cutoff, reso   the page's two settings, 0..127
 *   tap a key                add a step, or remove it, on  the same, for the edited voice
 *                            release; held for 0.3 s it
 *                            changes nothing
 *   hold a key + knob        (the analog filter)           automate: the page's setting takes
 *                                                          the knob's value on that step only
 *   hold a key + turn SELECT the step's level, 1..5 (5: accent; hat: 1..4 closed, 5 open);
 *                            below 1 the step is off, and up from there it is on again (both)
 *   hold a key + tap SELECT  remove the step's automation (both)
 *   hold SELECT + voice      mute / unmute the button's voice (both pages)
 *   hold SELECT + turn       swing (both)
 *   hold SELECT + knobs      the reverb all voices share: DECAY, DAMP (both)
 *   hold SELECT + key        go to that pattern at the end of the bar (both)
 *   hold SELECT + the current pattern's key, tap another key
 *                            copy the pattern there (both). The display asks first: press
 *                            SELECT to copy (letting go changes to the copy), or one of
 *                            the six buttons to leave it
 *   hold voice + key         load sound preset 1..16 into the button's voice; stopped, it
 *                            plays once. Held, the display shows the presets on the keys
 *                            (both)
 *   hold voice + hold SELECT clear the button's voice's steps and their automation after a
 *                            second; the display counts down (both)
 *
 * MIDI, from USB and the JT-4000M's socket, any channel (midi_poll):
 *   clock                    sets the tempo and the steps; start, stop, continue and song
 *                            position are obeyed. While the socket has clock, clock and these
 *                            four from USB are ignored
 *   notes 36 to 41 (C1..F1)  play the six voices, 42 (F#1) the open hat, at their velocity
 *   Everything that arrives at the socket goes out over USB.
 * MIDI out, over USB: the same notes, on channel 10, for every hit but those that came in as
 *   notes; clock, and start and stop for SELECT, while no clock comes in.
 *
 * Lights. Main page: a voice's button flashes when it plays; the selected voice's is lit
 * and goes dark when it plays. Edit page: the open category's button is lit.
 * A knob does nothing after a change of page, category or voice until it has moved: the
 * analog filter keeps its setting while an edit page is open.
 * An LFO can also move the analog filter (VOICE SUM, DEST CUT or RESO): render() sends
 * the knobs' values, moved by the LFOs, to jt_filter() once per block.
 *
 * The voices are in lxr.c (GPL-3.0-only, ported from the LXR-02 firmware), so this
 * example as a whole is GPL-3.0-only: see NOTICE.md. */
#include <stddef.h>
#include "jt4000.h"
#include "jt_dsp.h"
#include "lxr.h"

/* Flash is nearly full. This file is menus and drawing, so it is compiled for size; the
 * voices (lxr.c) keep the Makefile's speed setting. */
#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC optimize("Os")
/* gcc then calls memset to clear arrays, and there is no C library. volatile keeps it from
 * turning this loop into a call to itself. */
void *memset(void *to, int c, size_t n);
void *memset(void *to, int c, size_t n) {
    for (volatile uint8_t *p = to; n; n--) *p++ = (uint8_t)c;
    return to;
}
#endif

#define TRACKS LXR_VOICES
#define STEPS 16
#define PATTERNS 16
#define SR ((float)JT_SAMPLE_RATE)
#define GAIN 0.55f                          /* master level: see README, Level */

#define LEVELS 5                            /* step levels: velocities in play() */
static uint8_t pat[PATTERNS][TRACKS][STEPS];    /* 0 = no step, levels 1..5 (5: accent / open hat) */

/* ---- factory patterns: o soft (level 2), x normal (4), X accent (5; hat: open) ---- */
static const char *const FACTORY[][TRACKS] = {
    {"x...x...x...x...", ".......o......x.", "..............o.", "....x.......x...", "x...............", "..x...x...x...X."},
    {"x...x...x...x...", "..o...o...o..o..", "................", "....x..o....x...", "................", "oxoXoxoXoxoXoxoX"},
    {"x..x..x...x..x..", "......o.......o.", "...o.......o....", "....x.......x.o.", "................", "x.x.x.x.x.x.x.xX"},
    {"x.x.......x.....", "................", "................", "....x..o.o..x..o", "x...............", "x.x.x.x.x.x.x.x."},
    /* one voice after the other, to hear each: drums 1-3, snare, cymbal, closed and open hat */
    {"x...............", "..x.............", "....x...........", "......x.........", "........x.......", "............x.X."},
};

/* ---- step automation: settings that differ from the voice's on one step ----
 * A list per step, in one pool: 6 voices x 16 steps x 16 patterns with room for every
 * setting would take 80 KB. The main loop changes the lists with interrupts off. An
 * automated step keeps its list while it is switched off. */
#define AUTOS 1024
static struct { uint16_t next; uint8_t p, val; } autos[AUTOS + 1];     /* 0: the end of a list */
static uint16_t auto_of[PATTERNS][TRACKS][STEPS], auto_free;

static bool auto_set(uint16_t *list, int p, int val) {      /* false: the pool is empty */
    int i = *list;
    while (i && autos[i].p != p) i = autos[i].next;
    if (!i) {
        if (!(i = auto_free)) return false;
        auto_free = autos[i].next;
        autos[i].next = *list;
        autos[i].p = (uint8_t)p;
        *list = (uint16_t)i;
    }
    autos[i].val = (uint8_t)val;
    return true;
}

static void auto_clear(uint16_t *list) {
    while (*list) {
        int i = *list;
        *list = autos[i].next;
        autos[i].next = auto_free;
        auto_free = (uint16_t)i;
    }
}

static int auto_count(int i) {
    int n = 0;
    for (; i; i = autos[i].next) n++;
    return n;
}

/* The steps, their levels and automation. Runs with interrupts on: render() reads neither
 * the pattern written (it is not the one playing, nor queued) nor the free list. False, and
 * nothing changed, if the pool has no room for the automation. */
static bool copy_pattern(int from, int to) {
    int room = auto_count(auto_free);
    for (int t = 0; t < TRACKS; t++)
        for (int s = 0; s < STEPS; s++) room += auto_count(auto_of[to][t][s]) - auto_count(auto_of[from][t][s]);
    if (room < 0) return false;
    for (int t = 0; t < TRACKS; t++)
        for (int s = 0; s < STEPS; s++) {
            uint16_t *list = &auto_of[to][t][s];
            pat[to][t][s] = pat[from][t][s];
            auto_clear(list);
            for (int k = auto_of[from][t][s]; k; k = autos[k].next) auto_set(list, autos[k].p, autos[k].val);
        }
    return true;
}

/* The voice's settings as this list changes them; returns which of a and b it changes */
static int auto_values(int voice, int list, uint8_t *val, int a, int b) {
    int which = 0;
    for (int p = 0; p < LXR_PARAMS; p++) val[p] = lxr_values(voice)[p];
    for (int i = list; i; i = autos[i].next) {
        val[autos[i].p] = autos[i].val;
        which |= (autos[i].p == a) | (autos[i].p == b) << 1;
    }
    return which;
}

static void factory(void) {
    for (int i = AUTOS; i > 0; i--) { autos[i].next = auto_free; auto_free = (uint16_t)i; }
    for (unsigned p = 0; p < sizeof FACTORY / sizeof FACTORY[0]; p++)
        for (int t = 0; t < TRACKS; t++)
            for (int s = 0; s < STEPS; s++) {
                char c = FACTORY[p][t][s];
                pat[p][t][s] = c == 'o' ? 2 : c == 'x' ? 4 : c == 'X' ? 5 : 0;
            }
}

/* ---- sound: render runs in the audio interrupt ---- */
static volatile uint32_t audio_blocks;
static volatile uint8_t fired;              /* bit per voice: it just played (for the lights) */
static volatile uint8_t mute;
static volatile bool playing = true;
static volatile int pattern, queued = -1;
static volatile float step_samples = 3809.0f, swing;
static volatile uint8_t audition[TRACKS];   /* from the main loop: 0, or a level 1..5 to play */
static volatile bool select_tapped;         /* from the main loop: play / stop */
static struct { float left; int step; } seq = {.step = -1};    /* left: samples to drumstack's next tick */

/* The steps follow a clock of 24 ticks a quarter note, 6 a step: the one that comes in over
 * MIDI, or else drumstack's own, which goes out. All of it runs in render(), every 2 ms: a
 * turn of the main loop takes up to 40 ms on the synth, and a tick at 120 BPM lasts 21. Times
 * are audio blocks. A clock is gone when no tick came for CLOCK_GONE; drumstack's own then
 * goes on at its last tempo. */
#define CLOCK_GONE 250                      /* 500 ms */
static struct {
    uint16_t at[24];                        /* when the last 24 ticks came */
    uint32_t last, socket_last;
    int n;                                  /* ticks since this clock appeared; 0: none yet */
    float beat;                             /* blocks per quarter note, over the last 24 ticks */
    float late;                             /* samples until a swung step plays, 0: none waits */
    uint8_t phase, stopped_at;              /* ticks into the step: now, and at the last stop */
    bool socket, socket_heard;              /* the clock in use is the socket's */
    bool placed;                            /* start or continue has set the phase of the next tick */
} clk;
static bool clock_live(void) { return clk.n && audio_blocks - clk.last < CLOCK_GONE; }

/* The reverb (jt_dsp.h) all voices share, each at its SEND. DECAY and DAMP, 0..127, are the
 * same for all patterns. DECAY stops at 0.9 of the reverb's own range: 0.5 to 3.7 s to fade
 * by 60 dB (measured, DAMP 0); beyond, the tail soon outlasts the bar many times over. */
static uint8_t room[2] = {40, 50};
static jt_reverb_t reverb;
static void room_set(void) {
    reverb.decay = (float)room[0] * (0.9f / 127.0f);
    reverb.damp = (float)room[1] * (1.0f / 127.0f);
}
/* In: low enough that six loud voices at SEND 127 do not clip its 16-bit lines. Out: at SEND
 * 127 a snare's tail is about 6 dB below the snare. */
#define ROOM_IN 0.7f
#define ROOM_OUT 2.1f

/* At half the sample rate, with the samples between filled in: the tail comes out one pair
 * of samples (62 us) late. */
static void room_render(float *mix, const float *send, int n) {
    static float wet;
    for (int i = 0; i + 1 < n; i += 2) {
        float was = wet;
        wet = ROOM_OUT * jt_reverb_next(&reverb, 0.5f * ROOM_IN * (send[i] + send[i + 1]));
        mix[i] += 0.5f * (was + wet);
        mix[i + 1] += wet;
    }
}

/* list: the step's automation (0: none). The voice's next hit ends it. */
static void hit(int voice, int velocity, int open, int list) {
    uint8_t val[LXR_PARAMS];
    auto_values(voice, list, val, -1, -1);
    lxr_use(voice, val);
    lxr_trigger(voice, velocity, open);
    fired |= (uint8_t)(1u << voice);
}

#define FIRST_NOTE 36                       /* the LXR's notes: one per voice, the open hat after them */
#define NOTE_BLOCKS 25                      /* 50 ms from note on to note off */
static struct { uint8_t note, left; } sent[TRACKS];     /* the notes that wait for their note off */

/* Dropped, not queued, while no computer is connected */
static void usb_out(uint8_t status, uint8_t d1, uint8_t d2) {
    uint8_t ev[4] = {status >> 4, status, d1, d2};
    jt_midi_send_event(ev);
}

static void note_off(int voice) {
    if (sent[voice].left) usb_out(0x89, sent[voice].note, 64);
    sent[voice].left = 0;
}

static void play(int voice, int level, int list) {
    /* Levels 2, 4 and 5 are the velocities of the earlier soft, normal and accent; 1 and 3
     * sit between, about 3, 3, 2 and 2 dB apart. The open hat plays at level 4's velocity. */
    static const uint8_t VELOCITY[LEVELS + 1] = {0, 40, 57, 80, 100, 127};
    if (level > LEVELS) level = LEVELS;
    bool open = voice == LXR_HAT && level == LEVELS;
    int velocity = VELOCITY[open ? LEVELS - 1 : level];
    hit(voice, velocity, open, list);
    note_off(voice);
    sent[voice].note = (uint8_t)(FIRST_NOTE + (open ? TRACKS : voice));
    sent[voice].left = NOTE_BLOCKS;
    usb_out(0x99, sent[voice].note, (uint8_t)velocity);
}

static void next_step(void) {
    seq.step = (seq.step + 1) & (STEPS - 1);
    if (seq.step == 0 && queued >= 0) { pattern = queued; queued = -1; }
    for (int t = 0; t < TRACKS; t++) {
        uint8_t v = pat[pattern][t][seq.step];
        if (v && !(mute >> t & 1)) play(t, v, auto_of[pattern][t][seq.step]);
    }
}

/* A tick of either clock. at: when, in samples from now, 0 or below */
static void tick(float at) {
    if (clk.phase == 0 && playing) {        /* a step; an odd one waits for its swing */
        float late = seq.step < 0 || (seq.step & 1) ? 0.0f : at + swing * step_samples;
        if (late > 0.0f) clk.late = late;
        else next_step();
    }
    clk.phase = (uint8_t)((clk.phase + 1) % 6);
    clk.placed = false;
}

static void clock_tick(bool socket) {
    if (!clock_live() || clk.socket != socket) {
        clk.n = 0;
        clk.socket = socket;
        if (!clk.placed) clk.phase = 0;
    }
    int have = clk.n < 24 ? clk.n : 24;     /* ticks to measure over: a quarter note, sooner fewer */
    if (have >= 3) {
        clk.beat = (float)(uint16_t)(audio_blocks - clk.at[(clk.n - have) % 24]) * 24.0f / (float)have;
        step_samples = clk.beat * (JT_AUDIO_BLOCK / 4.0f);
    }
    clk.at[clk.n % 24] = (uint16_t)audio_blocks;
    clk.last = audio_blocks;
    if (++clk.n == 48) clk.n = 24;          /* the same place in at[], and still enough to measure */
    seq.left = 0.0f;                        /* should this clock go, drumstack's own is due */
    tick(0.0f);
}

/* Start, continue: the next tick plays the step. If none comes in 100 ms, there is no clock:
 * go at drumstack's own tempo. */
static void transport(uint8_t status, int position) {
    if (status == 0xFC) {
        if (playing) clk.stopped_at = clk.phase;
        playing = false;
        clk.late = 0.0f;
        return;
    }
    if (status == 0xFA) position = 0;
    if (status != 0xFB) { seq.step = position > 0 ? (position - 1) & (STEPS - 1) : -1; clk.stopped_at = 0; }
    if (status == 0xF2) return;             /* song position, in steps: continue follows */
    if (playing && status == 0xFB) return;
    clk.phase = clk.stopped_at;
    clk.placed = true;
    clk.late = 0.0f;
    seq.left = SR * 0.1f;
    playing = true;
}

/* SELECT. Under a clock that comes in, play waits for its next 16th and nothing is sent */
static void play_stop(void) {
    bool own = !clock_live();
    if (playing) transport(0xFC, 0);
    else if (own) { transport(0xFA, 0); seq.left = 0.0f; }
    else { seq.step = -1; playing = true; }
    if (own) usb_out(playing ? 0xFA : 0xFC, 0, 0);
}

static void midi_poll(void) {
    uint8_t ev[4];
    while (jt_midi_get(ev)) {
        int kind = ev[0] & 0x0F;
        bool socket = ev[0] & JT_MIDI_SOCKET;
        if (socket) jt_midi_send_event(ev);
        if (kind == 9 && ev[3]) {
            int v = ev[2] - FIRST_NOTE;
            if (v >= 0 && v <= TRACKS) hit(v < TRACKS ? v : LXR_HAT, ev[3], v == TRACKS, 0);
        }
        bool is_tick = kind == 0xF && ev[1] == 0xF8;
        if (is_tick && socket) { clk.socket_last = audio_blocks; clk.socket_heard = true; }
        if (!socket && clk.socket_heard && audio_blocks - clk.socket_last < CLOCK_GONE) continue;
        if (is_tick) clock_tick(socket);
        else if (kind == 0xF && ev[1] >= 0xFA && ev[1] <= 0xFC) transport(ev[1], 0);
        else if (kind == 3 && ev[1] == 0xF2) transport(0xF2, ev[2] | ev[3] << 7);
    }
}

/* The LXR's envelopes step once per 64-sample block, so steps start at the block that
 * contains them: up to 2 ms early, the same on every bar. */
static void render(int16_t *out, int n) {
    float mix[JT_AUDIO_BLOCK], send[JT_AUDIO_BLOCK];
    audio_blocks++;
    if (clk.late > 0.0f && (clk.late -= (float)n) <= 0.0f) { clk.late = 0.0f; next_step(); }
    for (int t = 0; t < TRACKS; t++)
        if (sent[t].left == 1) note_off(t);
        else if (sent[t].left) sent[t].left--;
    if (select_tapped) { select_tapped = false; play_stop(); }
    midi_poll();
    if (!clock_live()) {
        seq.left -= (float)n;
        while (seq.left <= 0.0f) {
            float at = seq.left;
            seq.left += step_samples * (1.0f / 6.0f);
            usb_out(0xF8, 0, 0);            /* before the notes of its step */
            tick(at);
        }
    }
    for (int t = 0; t < TRACKS; t++)
        if (audition[t]) { play(t, audition[t], 0); audition[t] = 0; }
    for (int i = 0; i < n; i++) mix[i] = send[i] = 0.0f;
    lxr_render(mix, send, n);
    room_render(mix, send, n);
    uint16_t cut, reso;
    lxr_master_out(&cut, &reso);            /* the knobs' filter, moved by the LFOs */
    jt_filter(cut, reso);
    for (int i = 0; i < n; i++) out[i] = (int16_t)(jt_softclip(mix[i] * GAIN) * 31000.0f);
}

/* ---- editing ---- */
/* The edit page's category (a button) and the page open in each category. Both are kept
 * across voices, so another voice opens on the same kind of page. */
static int cat = LXR_CAT_OSC, cat_page[LXR_CATS];

static int edit_index(int track) {
    int n = lxr_page_count(track, cat), k = cat_page[cat];
    return k < n ? k : n - 1;
}
static const lxr_page_t *edit_page(int track) { return lxr_page(track, cat, edit_index(track)); }

static void clear_track(int track) {
    jt_irq_off();
    for (int s = 0; s < STEPS; s++) { pat[pattern][track][s] = 0; auto_clear(&auto_of[pattern][track][s]); }
    jt_irq_on();
}

/* The knobs: after a change of job (filter, or an edit page) each waits until it has moved
 * about 90 of 4095 from where it stood, so values do not jump. */
static struct { int anchor, raw, written; bool owns; } knob[2] = {{0, 0, -1, true}, {0, 0, -1, true}};

/* The same while SELECT is held, for DECAY and DAMP: apart from the above, so that a tap of
 * SELECT leaves the knobs with the job they have. */
static struct { int anchor; bool owns; } room_knob[2];

static int knob_value(int i, int max) {
    float v = knob[i].raw >= 4000 ? 1.0f : (float)knob[i].raw * (1.0f / 4000.0f);
    return (int)(v * (float)max + 0.5f);
}

/* ---- display ---- */
static void block(int x, int y, int w, int h) {
    for (int j = y; j < y + h; j++)
        for (int i = x; i < x + w; i++) jt_oled_pixel(i, j, true);
}
/* The mark of automation: a 3 x 3 x, dark on a filled step, lit on an empty one */
static void auto_mark(int x, int y) {
    for (int j = 0; j < 3; j++)
        for (int i = j & 1; i < 3; i += 2) jt_oled_pixel(x + i, y + j, !jt_oled_get(x + i, y + j));
}
static void frame(int x, int y, int w, int h) {
    for (int i = x; i < x + w; i++) { jt_oled_pixel(i, y, true); jt_oled_pixel(i, y + h - 1, true); }
    for (int j = y; j < y + h; j++) { jt_oled_pixel(x, j, true); jt_oled_pixel(x + w - 1, j, true); }
}
static char *number(char *p, int v) {
    if (v >= 100) *p++ = (char)('0' + v / 100);
    if (v >= 10) *p++ = (char)('0' + v / 10 % 10);
    *p++ = (char)('0' + v % 10);
    return p;
}
static char *copy(char *p, const char *s) {
    while (*s) *p++ = *s++;
    return p;
}
static int length(const char *s) {
    int n = 0;
    while (s[n]) n++;
    return n;
}

static const char *const NAMES[TRACKS] = {"DRUM 1", "DRUM 2", "DRUM 3", "SNARE", "CYMBAL", "HAT"};
static const char *const SHORT[TRACKS] = {"DRUM1", "DRUM2", "DRUM3", "SNARE", "CYMBL", "HIHAT"};
static int8_t preset_of[TRACKS] = {-1, -1, -1, -1, -1, -1};   /* the last loaded; -1: start sound */

/* The bottom of both pages: a box per step of one voice, filled up to its level, an x in
 * it if the step is automated, a line over the key being touched, and the step playing
 * marked above. */
static void draw_steps(int track, uint16_t touching, int play_y, int play_h) {
    if (playing && seq.step >= 0) block(seq.step * 8 + 1, play_y, 6, play_h);
    for (int s = 0; s < STEPS; s++) {
        uint8_t v = pat[pattern][track][s];
        int x = s * 8;
        frame(x, 21, 7, 11);
        if (v) block(x + 1, 32 - 2 * v, 5, 2 * v - 1);     /* 1, 3, 5, 7, 9 pixels */
        if (auto_of[pattern][track][s]) auto_mark(x + 2, 28);
        if (touching >> (15 - s) & 1) block(x, 20, 7, 1);
    }
}

/* Main page. Top: all six voices, a row each. Bottom: the selected voice. */
static void draw(int sel, uint16_t touching) {
    for (int t = 0; t < TRACKS; t++)
        for (int s = 0; s < STEPS; s++) {
            uint8_t v = pat[pattern][t][s];
            if (v) block(s * 8 + 1, t * 3, 6, mute >> t & 1 ? 1 : 2);
            else if (t == sel) jt_oled_pixel(s * 8 + 4, t * 3, true);
        }
    draw_steps(sel, touching, 18, 2);
}

/* A setting under the knob it is on (i 0: cutoff, middle; 1: resonance, right): its name, its
 * value (inverted if asked, with a pixel around the text) and a bar up to it. While the knob
 * waits to be moved, a tick through the bar shows where it points. */
static void draw_setting(int i, const char *name, const char *shown, int v, int mx, bool inverted, bool owns) {
    int x = 44 + 44 * i;
    jt_oled_text(x, 0, name);
    jt_oled_text(x + 40 - 8 * length(shown), 8, shown);
    if (inverted)
        for (int y = 7; y < 16; y++)
            for (int k = x + 39 - 8 * length(shown); k < x + 40; k++) jt_oled_pixel(k, y, !jt_oled_get(k, y));
    block(x, 17, 40, 1);
    block(x, 16, 1 + v * 39 / (mx ? mx : 1), 2);
    if (!owns) {
        int k = x + knob_value(i, mx) * 39 / (mx ? mx : 1);
        for (int y = 16; y <= 18; y++) jt_oled_pixel(k, y, !jt_oled_get(k, y));
    }
}

static void draw_columns(void) {
    for (int y = 0; y < 16; y += 2) {
        jt_oled_pixel(41, y, true);
        jt_oled_pixel(85, y, true);
    }
}

/* SELECT held and a knob turned: the reverb's settings, laid out as on the edit page */
static void draw_room(int track, uint16_t touching) {
    jt_oled_text(0, 0, "RVRB");
    draw_columns();
    for (int i = 0; i < 2; i++) {
        char buf[4];
        *number(buf, room[i]) = 0;
        draw_setting(i, i ? "DAMP" : "DECAY", buf, room[i], 127, false, room_knob[i].owns);
    }
    draw_steps(track, touching, 19, 1);
}

/* Edit page, laid out as the controls lie around the display: SELECT, which turns the
 * category's pages (a dot each), on the left; the cutoff knob (setting a) in the middle; the resonance knob
 * (setting b) on the right. While a step is held (step >= 0)
 * its number stands in for the voice and the values are the step's, the automated ones
 * inverted; a setting that cannot be automated shows a dash. */
static void draw_edit(int track, uint16_t touching, int step, bool full) {
    int page = edit_index(track), pages = lxr_page_count(track, cat);
    const lxr_page_t *pg = edit_page(track);
    uint8_t val[LXR_PARAMS];
    int automated = auto_values(track, step >= 0 ? auto_of[pattern][track][step] : 0, val, pg->a, pg->b);
    char name[8];
    if (step >= 0) *number(copy(name, "ST "), step + 1) = 0;
    jt_oled_text(0, 0, step >= 0 ? name : SHORT[track]);
    jt_oled_text(0, 8, full ? "FULL" : pg->name);
    for (int i = 0; i < pages; i++) block(i * 3, i == page ? 16 : 17, 2, i == page ? 3 : 1);
    draw_columns();
    for (int i = 0; i < 2; i++) {
        int prm = i ? pg->b : pg->a, x = 44 + 44 * i;
        if (prm < 0) continue;
        if (step >= 0 && !lxr_can_automate(prm)) {
            jt_oled_text(x, 0, LXR_PARAM_NAME[prm]);
            jt_oled_text(x + 32, 8, "-");
            continue;
        }
        char buf[8];
        draw_setting(i, LXR_PARAM_NAME[prm], lxr_value_text(track, val, prm, buf), val[prm],
                     lxr_param_max(track, prm), automated >> i & 1, knob[i].owns);
    }
    draw_steps(track, touching, 19, 1);   /* the playhead under the marks, which reach y 18 */
}

static void draw_info(int bpm) {
    char line[17], *p = copy(line, "PATTERN ");
    p = number(p, (queued >= 0 ? queued : pattern) + 1);
    *p = 0;
    jt_oled_text(0, 0, line);
    p = number(line, bpm);
    p = copy(p, !clock_live() ? " BPM SWING " : clk.socket ? " DIN SWING " : " USB SWING ");
    p = number(p, (int)(swing * 200.0f + 0.5f));
    *p = 0;
    jt_oled_text(0, 12, line);
    static const char LETTER[TRACKS] = {'1', '2', '3', 'S', 'C', 'H'};
    for (int t = 0; t < TRACKS; t++) {
        char one[2] = {LETTER[t], 0};
        if (mute >> t & 1) jt_oled_pixel(t * 20 + 3, 28, true);
        else jt_oled_text(t * 20, 24, one);
    }
}

/* The keyboard as it is printed on the synth: ten white keys side by side, six black keys
 * on the joins (as in examples/simon). The key of preset n is filled. */
static void draw_piano(int y, int lit) {
    static const uint8_t WHITE[10] = {0, 1, 3, 5, 6, 8, 10, 12, 13, 15};
    static const uint8_t BLACK[6][2] = {{2, 2}, {4, 3}, {7, 5}, {9, 6}, {11, 7}, {14, 9}};
    for (int i = 0; i < 10; i++) {
        frame(4 + 12 * i, y, 13, 13);
        if (WHITE[i] == lit) block(6 + 12 * i, y + 7, 9, 4);
    }
    for (int i = 0; i < 6; i++) {
        int x = 4 + 12 * BLACK[i][1] - 4;
        for (int py = y; py < y + 8; py++)
            for (int px = x; px < x + 9; px++) jt_oled_pixel(px, py, false);
        frame(x, y, 9, 8);
        if (BLACK[i][0] == lit) block(x + 2, y + 2, 5, 4);
    }
}

/* Holding a voice button: its preset on the keys, "SNARE SOUND 3" and the kit's name */
static void draw_preset(int track) {
    char line[17], *p = copy(line, SHORT[track]);
    if (lxr_preset_count() == 0) {
        p = copy(p, " NO PRESETS");
        *p = 0;
        jt_oled_text(0, 0, line);
        jt_oled_text(0, 12, "SEE THE README");
        return;
    }
    p = copy(p, " SOUND ");
    if (preset_of[track] >= 0) p = number(p, preset_of[track] + 1);
    *p = 0;
    jt_oled_text(0, 0, line);
    jt_oled_text(0, 8, preset_of[track] >= 0 ? lxr_preset_name(preset_of[track]) : "START");
    draw_piano(18, preset_of[track]);
}

/* Holding a voice and SELECT for CLEAR_MS clears the voice's steps */
#define CLEAR_MS 1000

/* Clearing a voice: "CLEAR SNARE?" and a bar that empties while SELECT stays down. */
static void draw_clear(int track, int left_ms, bool done) {
    char line[17], *p = copy(line, done ? NAMES[track] : "CLEAR ");
    p = copy(p, done ? " CLEARED" : NAMES[track]);
    if (!done) *p++ = '?';
    *p = 0;
    jt_oled_text((JT_OLED_W - 8 * (int)(p - line)) / 2, done ? 12 : 2, line);
    if (done) return;
    jt_oled_text(20, 13, "KEEP HOLDING");
    frame(0, 24, JT_OLED_W, 8);
    block(2, 26, (JT_OLED_W - 4) * left_ms / CLEAR_MS, 4);
}

/* Copying a pattern: "COPY 1 TO ?" while its key is held, then the question and its result */
enum { COPY_ASK, COPY_DONE, COPY_NO_ROOM };
static void draw_copy(int from, int to, int state) {
    char line[17], *p = number(copy(line, "COPY "), from + 1);
    p = copy(p, " TO ");
    if (to >= 0) p = number(p, to + 1);
    *p++ = '?';
    *p = 0;
    jt_oled_text(0, 0, line);
    if (to < 0) return;
    jt_oled_text(0, 14, state == COPY_ASK ? "SELECT: YES" : state == COPY_DONE ? "COPIED" : "AUTOMATION FULL");
    if (state == COPY_ASK) jt_oled_text(0, 24, "BUTTONS: NO");
}

/* The six voices leave the main loop a quarter of the CPU, and the SDK's I2C and display are
 * busy waits, so everything below takes four times its length. Measured on the synth: a turn
 * of the main loop took 47 ms, 85 ms when a button light changed, and a release (five empty
 * readings) 200 to 300 ms. The two presses of a quick double click then read as one long one
 * and opened the preset display. Hence the faster bus and show(). */

/* The bus of the buttons and their lights, five times faster than the SDK's 300: about 90 kHz
 * without the audio load. Stock runs it at 400 kHz (docs/HARDWARE.md). The touch keys' bus,
 * 100 kHz in stock, stays at 300. */
static void fast_bus(bool on) {
#ifndef JT_HOST
    extern uint32_t jt_i2c_spin;
    jt_i2c_spin = on ? 60 : 300;
#else
    (void)on;
#endif
}

static uint8_t leds = 0xFF, leds_want;      /* the button lights: sent, and to send */

/* bit n = voice button n, bit 6 = SELECT pressed. One reading decides, both ways, because
 * readings are at least SCAN_MS apart, longer than a contact bounces. The chip needs that
 * time: a reading restarts its scan. Measured with a button held: read every 20 ms or more,
 * no reading missed it; every 16 ms, 30 % did; every 8 ms, all did. Not longer either:
 * the user's double clicks have gaps of 56 to 72 ms. The lights are on the same chip, so
 * they are sent right after a reading and the wait starts after them. */
#define SCAN_MS 28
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

/* Send the picture only if it changed: that takes 15 ms, comparing 2 ms. */
static void show(void) {
    static uint32_t shown;
    uint32_t h = 1;
    for (int y = 0; y < JT_OLED_H; y++)
        for (int x = 0; x < JT_OLED_W; x++) h = h * 16777619u ^ jt_oled_get(x, y);
    if (h == shown) return;
    shown = h;
    buttons();                              /* if due: not 15 ms late. The next turn sees it */
    jt_oled_flush();
}

static void boot_screen(void) {
    jt_oled_clear();
    jt_oled_text_big(0, 0, "DRUMSTACK", 1);
    jt_oled_text(0, 12, "LXR-02 VOICES");
    jt_oled_text(0, 23, "MODIFIED  GPL-3");
    jt_oled_flush();
}

/* SELECT: up; held first, as shift (a tap if nothing follows); pressed while a voice was
 * held (clear) or while a step was (a tap removes its automation); or used up until it is
 * let go */
enum { SEL_UP, SEL_SHIFT, SEL_ON_VOICE, SEL_ON_STEP, SEL_USED };
#define HOLD_MS 300                         /* a step's key held this long is no tap */

int main(void) {
    int sel = LXR_DRUM1, edit = -1, bpm = 126, quiet = 0, last_job = -1;
    float filter[2] = {1.0f, 0.0f};
    uint16_t last_bits = 0, stable = 0, touched = 0, edited = 0, long_held = 0;
    uint32_t down_since = 0, full_until = 0, room_until = 0;
    int clock_was = 0;                      /* 0: no MIDI clock, 1: the socket's, 2: USB's */
    float tempo = 0.0f;                     /* the clock's, smoothed */
    bool room_open = false;                 /* the knobs were on DECAY and DAMP last time round */
    uint8_t held = 0, fresh = 4, level_set = 0;
    uint8_t voice_used = 0;                 /* voice buttons held in a combination: no tap on release */
    uint8_t was_sel = 0;                    /* voice buttons that were the selected voice when pressed */
    uint32_t led_until[TRACKS] = {0}, info_until = 0, select_since = 0;
    int select_mode = SEL_UP, on_voice = -1;
    bool shift_acted = false;
    int copy_to = -1;                       /* the copy question is open for this pattern */
    int copy_state = COPY_ASK;
    int cleared = -1;
    uint32_t cleared_until = 0;
    int held_voice = -1, preset_shown = -1;     /* for the preset display */
    uint32_t held_since = 0, preset_until = 0;
    int32_t enc_last;

    jt_init();
    boot_screen();
    factory();
    lxr_init();
    room_set();
    jt_audio_init(render);
    jt_usb_init();

    for (int i = 0; i < 150; i++) { held = buttons(); jt_delay_ms(8); }   /* boot screen, 1.2 s */
    enc_last = jt_encoder();
    for (int i = 0; i < 2; i++) knob[i].anchor = knob[i].raw = jt_pot(i ? JT_ADC_RESONANCE : JT_ADC_CUTOFF);
    lxr_tempo((float)bpm);
    /* the random LFO wave: differs per power-on with the knobs' raw readings and how long
     * start-up took */
    lxr_seed((uint32_t)knob[0].raw * 2654435761u ^ (uint32_t)knob[1].raw << 16 ^ audio_blocks);

    for (;;) {
        jt_delay_ms(4);
        uint32_t t = audio_blocks * 2;
        uint8_t now = buttons(), pressed = (uint8_t)(now & ~held), released = (uint8_t)(held & ~now);
        held = now;
        bool escape = (now & 1) && (now & 32);  /* OSC + SETTINGS: the update-mode combination */
        int voice = -1;                         /* the lowest voice button held */
        for (int i = TRACKS - 1; i >= 0; i--)
            if (now >> i & 1) voice = i;

        /* keyboard: two agreeing readings to change, a few empty ones to let go */
        uint16_t bits = jt_keyboard();
        if (bits && bits == last_bits) { stable = bits; quiet = 0; }
        else if (!bits && ++quiet >= 3) stable = 0;
        last_bits = bits;
        uint16_t down = (uint16_t)(stable & ~touched), up = (uint16_t)(touched & ~stable);
        touched = stable;
        if (down) down_since = t;
        if (t - down_since >= HOLD_MS) long_held |= stable;
        /* the steps a held key edits: once one is held for long, a brushed neighbour is not */
        uint16_t on_steps = long_held & stable ? long_held & stable : stable;

        /* the copy question takes all buttons and keys until it is answered. SELECT is still
         * held from the gesture when it opens, so only a new press is a yes. */
        bool asking = copy_to >= 0;
        if (asking) {
            info_until = 0;                     /* a no goes straight back to the page */
            if (pressed & 64) {
                copy_state = copy_pattern(pattern, copy_to) ? COPY_DONE : COPY_NO_ROOM;
            } else if ((released & 64) && copy_state != COPY_ASK) {
                /* the same steps, so there is no need to wait for the end of the bar */
                if (copy_state == COPY_DONE) { pattern = copy_to; info_until = t + 900; }
                copy_to = -1;
            } else if ((pressed & 63) && copy_state == COPY_ASK) {
                copy_to = -1;
            }
            select_mode = now & 64 ? SEL_USED : SEL_UP;
            voice_used |= now & 63;
            edited |= stable;
            on_steps = down = up = 0;
            pressed = released = 0;
        }

        /* SELECT pressed: after a voice button, it acts on that voice; first, it is a shift */
        if (pressed & 64) {
            if (voice >= 0 && !escape) {
                select_mode = SEL_ON_VOICE;
                on_voice = voice;
                select_since = t;
                voice_used |= (uint8_t)(1u << voice);
            } else if (!stable) {
                select_mode = SEL_SHIFT;
                select_since = t;
                shift_acted = false;
            } else {
                select_mode = SEL_ON_STEP;
                edited |= stable;
            }
        }
        if (released & 64) {                                /* a tap: leave edit, or play / stop */
            if (select_mode == SEL_SHIFT && !shift_acted && t - select_since < 500) {
                if (edit >= 0) { sel = edit; edit = -1; }
                else select_tapped = true;
            }
            if (select_mode == SEL_ON_STEP) {               /* a tap on held steps */
                jt_irq_off();
                for (int s = 0; s < STEPS; s++)
                    if (on_steps & JT_KEYBOARD_BIT(s)) auto_clear(&auto_of[pattern][edit >= 0 ? edit : sel][s]);
                jt_irq_on();
                last_job = -2;                              /* the knobs wait to be moved again */
            }
            select_mode = SEL_UP;
        }
        /* voice + SELECT held: clear the voice's steps after CLEAR_MS; letting go of the
         * voice first cancels */
        if (select_mode == SEL_ON_VOICE) {
            if (!(now >> on_voice & 1)) select_mode = SEL_USED;
            else if (t - select_since >= CLEAR_MS) {
                clear_track(on_voice);
                cleared = on_voice;
                cleared_until = t + 800;
                select_mode = SEL_USED;
            }
        }
        if (voice != held_voice) { held_voice = voice; held_since = t; }
        bool shift = select_mode == SEL_SHIFT && (now & 64);
        if (shift && t - select_since > 250 && info_until < t + 200) info_until = t + 200;   /* tempo, swing, pattern */

        /* voice buttons. Held SELECT: mute. Main page: a press selects the voice; a tap on
         * the voice already selected opens its edit page. Edit page: a tap opens the
         * category printed on the button. Taps count on release, so
         * holding a button to play or clear its voice changes nothing else. */
        if (!escape)
            for (int i = 0; i < TRACKS; i++) {
                uint8_t b = (uint8_t)(1u << i);
                if (pressed & b) {
                    if (shift) {
                        mute ^= b;
                        shift_acted = true;
                        info_until = t + 900;
                        voice_used |= b;
                    } else if (edit < 0) {
                        was_sel = (uint8_t)(sel == i ? was_sel | b : was_sel & ~b);
                        sel = i;
                    }
                }
                if ((released & b) && !(voice_used & b)) {
                    if (edit >= 0) { if (lxr_page_count(edit, i) > 0) cat = i; }
                    else if (was_sel & b) edit = i;
                }
            }
        voice_used &= now;

        /* MIDI clock: show when one takes over or goes, and follow its tempo in whole BPM, for
         * the display and the synced LFOs. clk.beat is in whole blocks, 1.3 BPM apart at 200: the
         * mean over some turns, and a new BPM only from 0.7 of one, keep the number still */
        int clock_now = !clock_live() ? 0 : clk.socket ? 1 : 2;
        bool clocked = clock_now;
        if (clock_now != clock_was) { clock_was = clock_now; info_until = t + 900; tempo = 0.0f; }
        if (clocked && clk.n >= 6) {
            float b = 60.0f * SR / JT_AUDIO_BLOCK / clk.beat;
            float d = b - tempo;
            tempo = d > 4.0f || d < -4.0f ? b : tempo + 0.06f * d;
            d = tempo - (float)bpm;
            if (d > 0.7f || d < -0.7f) { bpm = (int)(tempo + 0.5f); lxr_tempo((float)bpm); }
        }

        /* SELECT turn: one click is 8 counts */
        int track = edit >= 0 ? edit : sel;
        int steps = (jt_encoder() - enc_last) / 8;
        if (steps) {
            enc_last += steps * 8;
            if (asking) {
                /* turning it does nothing */
            } else if (stable && !shift && voice < 0) {             /* held steps: their level, 0: off */
                for (int s = 0; s < STEPS; s++) {
                    if (!(on_steps & JT_KEYBOARD_BIT(s))) continue;
                    int lv = pat[pattern][track][s];
                    lv = lv ? lv + steps : steps > 0;        /* on again: at level 1, however fast */
                    pat[pattern][track][s] = level_set = (uint8_t)(lv < 0 ? 0 : lv > LEVELS ? LEVELS : lv);
                }
                edited |= stable;
                if (select_mode == SEL_ON_STEP) select_mode = SEL_USED;
            } else if (shift) {
                float w = swing + 0.025f * (float)steps;
                swing = w < 0.0f ? 0.0f : w > 0.4f ? 0.4f : w;
                shift_acted = true;
                info_until = t + 900;
            } else if (select_mode == SEL_ON_VOICE || select_mode == SEL_USED) {
                /* SELECT pressed on a voice: turning it does nothing */
            } else if (edit >= 0) {
                int n = lxr_page_count(edit, cat), pg = edit_index(edit) + steps;
                cat_page[cat] = pg < 0 ? 0 : pg >= n ? n - 1 : pg;
            } else if (voice < 0) {
                if (!clocked) {
                    bpm += steps;
                    bpm = bpm < 60 ? 60 : bpm > 200 ? 200 : bpm;
                    step_samples = SR * 15.0f / (float)bpm;
                    lxr_tempo((float)bpm);
                }
                info_until = t + 900;
            }
        }

        /* keys: with SELECT held, a pattern; with a voice held, load a preset into it;
         * otherwise the steps */
        if (shift) {
            int k = jt_keyboard_lowest(down);
            if (k >= 0) {
                shift_acted = true;
                info_until = t + 900;
                queued = k;
                if (stable & ~down & JT_KEYBOARD_BIT(pattern)) {    /* its key was down first */
                    queued = -1;
                    copy_to = k;
                    copy_state = COPY_ASK;
                }
            }
            edited |= stable;                               /* letting go must not remove a step */
        } else if (voice >= 0 && !escape) {
            int k = jt_keyboard_lowest(down);
            if (k >= 0) {
                if (k < lxr_preset_count()) {
                    jt_irq_off();                   /* render() reads the settings */
                    lxr_preset(voice, k);
                    jt_irq_on();
                    preset_of[voice] = (int8_t)k;
                    if (!playing) audition[voice] = 4;          /* stopped: hear it once */
                }
                preset_shown = voice;
                preset_until = t + 900;
                voice_used |= (uint8_t)(1u << voice);
            }
            edited |= stable;
        } else {
            for (int s = 0; s < STEPS; s++)                 /* a tap, on release */
                if (up & ~edited & ~long_held & JT_KEYBOARD_BIT(s))
                    pat[pattern][track][s] = pat[pattern][track][s] ? 0 : fresh;
        }
        /* new steps take the level a step was left at; one turned off does not count */
        if (!stable && level_set) { fresh = level_set; level_set = 0; }

        /* knobs: the analog filter, or the edit page's two settings: the voice's, or with
         * keys held those steps' */
        if (shift || voice >= 0) on_steps = 0;
        int job = edit >= 0 ? edit * 64 + cat * 8 + edit_index(edit) + (on_steps ? 1024 : 0) : -1;
        for (int i = 0; i < 2; i++) {
            knob[i].raw = jt_pot(i ? JT_ADC_RESONANCE : JT_ADC_CUTOFF);
            if (shift) {                                    /* the reverb; the knobs' job waits */
                if (!room_open) { room_knob[i].anchor = knob[i].raw; room_knob[i].owns = false; }
                int d = knob[i].raw - room_knob[i].anchor, val = knob_value(i, 127);
                if (!room_knob[i].owns && d <= 90 && d >= -90) continue;
                if (room_knob[i].owns && val == room[i]) continue;
                room_knob[i].owns = shift_acted = true;
                room[i] = (uint8_t)val;
                room_set();
                room_until = t + 900;
                continue;
            }
            if (room_open && room_knob[i].owns) { knob[i].anchor = knob[i].raw; knob[i].owns = false; }
            if (job != last_job) { knob[i].anchor = knob[i].raw; knob[i].owns = false; knob[i].written = -1; }
            int d = knob[i].raw - knob[i].anchor;
            if (!knob[i].owns && (d > 90 || d < -90)) knob[i].owns = true;
            if (!knob[i].owns) continue;
            if (edit >= 0) {
                const lxr_page_t *pg = edit_page(edit);
                int prm = i ? pg->b : pg->a;
                if (prm >= 0) {
                    int val = knob_value(i, lxr_param_max(edit, prm));
                    if (on_steps) {
                        edited |= stable;                   /* no tap, whatever the setting */
                        if (val == knob[i].written || !lxr_can_automate(prm)) continue;
                        knob[i].written = val;
                        jt_irq_off();
                        for (int s = 0; s < STEPS; s++)
                            if ((on_steps & JT_KEYBOARD_BIT(s)) && !auto_set(&auto_of[pattern][edit][s], prm, val))
                                full_until = t + 900;
                        jt_irq_on();
                    } else if (val != lxr_get(edit, prm)) {
                        int other = i ? pg->a : pg->b, was = other >= 0 ? lxr_get(edit, other) : 0;
                        jt_irq_off();                   /* the LFOs set values in render() */
                        lxr_set(edit, prm, val);
                        jt_irq_on();
                        /* VOICE moves DEST to the same setting on the new voice: the DEST knob
                         * then waits to be moved again, or it would pick another one */
                        if (other >= 0 && lxr_get(edit, other) != was) {
                            knob[!i].anchor = knob[!i].raw;
                            knob[!i].owns = false;
                        }
                    }
                }
            } else {
                filter[i] = knob[i].raw >= 4000 ? 1.0f : (float)knob[i].raw * (1.0f / 4000.0f);
            }
        }
        room_open = shift;
        if (!shift) last_job = job;
        int shown_step = on_steps & (long_held | edited) ? jt_keyboard_lowest(on_steps) : -1;
        edited &= stable;
        long_held &= stable;
        lxr_master((uint16_t)(filter[0] * 1000.0f), (uint16_t)(filter[1] * 1000.0f));   /* render() sends it */

        /* lights. Main page: a voice's button flashes when it plays; the selected voice's is
         * lit and goes dark when it plays. Edit page: the open category's button is lit. */
        uint8_t f = fired, want = 0;
        fired = 0;
        for (int i = 0; i < TRACKS; i++) {
            if (f >> i & 1) led_until[i] = t + 60;
            bool flash = t < led_until[i];
            bool on = edit >= 0 ? i == cat : i == sel ? !flash : flash;
            if (on) want |= (uint8_t)(1u << i);
        }
        leds_want = want;                       /* buttons() sends it */

        jt_oled_clear();
        if (copy_to >= 0) draw_copy(pattern, copy_to, copy_state);
        else if (shift && (long_held & JT_KEYBOARD_BIT(pattern))) draw_copy(pattern, -1, COPY_ASK);
        else if (select_mode == SEL_ON_VOICE)
            draw_clear(on_voice, CLEAR_MS - (int)(t - select_since), false);
        else if (t < cleared_until) draw_clear(cleared, 0, true);
        else if (t < preset_until) draw_preset(preset_shown);
        else if (voice >= 0 && !escape && !(now & 64) && t - held_since > 300) draw_preset(voice);
        else if (t < room_until && room_until >= info_until) draw_room(track, stable);  /* the later of the two */
        else if (t < info_until) draw_info(bpm);
        else if (edit >= 0) draw_edit(edit, stable, shown_step, t < full_until);
        else draw(sel, stable);
        show();
    }
}
