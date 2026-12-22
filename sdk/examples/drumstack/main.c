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
 *                                                          FX, velocity target), LFO
 *   tap SELECT               play / stop                   back to the main page
 *   turn SELECT              tempo                         page, within the category
 *   knobs                    analog filter: cutoff, reso   the page's two settings, 0..127
 *   touch a key              add a step, or remove it      the same, for the edited voice
 *   hold a key + turn SELECT the step's level, 1..5 (5: accent; hat: 1..4 closed, 5 open)
 *   hold SELECT + voice      mute / unmute the button's voice (both pages)
 *   hold SELECT + turn       swing (both)
 *   hold SELECT + key        go to that pattern at the end of the bar (both)
 *   hold voice + key         load sound preset 1..16 into the button's voice; stopped, it
 *                            plays once. Held, the display shows the presets on the keys
 *                            (both)
 *   hold voice + hold SELECT clear the button's voice's steps after a second; the display
 *                            counts down (both)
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
#include "jt4000.h"
#include "jt_dsp.h"
#include "lxr.h"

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

static void factory(void) {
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
static struct { float left; int step; } seq = {.step = -1};

static void play(int voice, int level) {
    /* Levels 2, 4 and 5 are the velocities of the earlier soft, normal and accent; 1 and 3
     * sit between, about 3, 3, 2 and 2 dB apart. The open hat plays at level 4's velocity. */
    static const uint8_t VELOCITY[LEVELS + 1] = {0, 40, 57, 80, 100, 127};
    if (level > LEVELS) level = LEVELS;
    if (voice == LXR_HAT) lxr_trigger(voice, VELOCITY[level == LEVELS ? LEVELS - 1 : level], level == LEVELS);
    else lxr_trigger(voice, VELOCITY[level], 0);
    fired |= (uint8_t)(1u << voice);
}

static void next_step(void) {
    seq.step = (seq.step + 1) & (STEPS - 1);
    if (seq.step == 0 && queued >= 0) { pattern = queued; queued = -1; }
    seq.left += step_samples * (seq.step & 1 ? 1.0f - swing : 1.0f + swing);
    for (int t = 0; t < TRACKS; t++) {
        uint8_t v = pat[pattern][t][seq.step];
        if (v && !(mute >> t & 1)) play(t, v);
    }
}

/* The LXR's envelopes step once per 64-sample block, so steps start at the block that
 * contains them: up to 2 ms early, the same on every bar. */
static void render(int16_t *out, int n) {
    float mix[JT_AUDIO_BLOCK];
    audio_blocks++;
    if (playing) {
        seq.left -= (float)n;
        while (seq.left <= 0.0f) next_step();
    }
    for (int t = 0; t < TRACKS; t++)
        if (audition[t]) { play(t, audition[t]); audition[t] = 0; }
    for (int i = 0; i < n; i++) mix[i] = 0.0f;
    lxr_render(mix, n);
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
    for (int s = 0; s < STEPS; s++) pat[pattern][track][s] = 0;
}

/* The knobs: after a change of job (filter, or an edit page) each waits until it has moved
 * about 90 of 4095 from where it stood, so values do not jump. */
static struct { int anchor, raw; bool owns; } knob[2] = {{0, 0, true}, {0, 0, true}};

static int knob_value(int i, int max) {
    float v = knob[i].raw >= 4000 ? 1.0f : (float)knob[i].raw * (1.0f / 4000.0f);
    return (int)(v * (float)max + 0.5f);
}

/* ---- display ---- */
static void block(int x, int y, int w, int h) {
    for (int j = y; j < y + h; j++)
        for (int i = x; i < x + w; i++) jt_oled_pixel(i, j, true);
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

/* The bottom of both pages: a box per step of one voice, filled up to its level, a line
 * over the key being touched, and the step playing marked above. */
static void draw_steps(int track, uint16_t touching, int play_y, int play_h) {
    if (playing && seq.step >= 0) block(seq.step * 8 + 1, play_y, 6, play_h);
    for (int s = 0; s < STEPS; s++) {
        uint8_t v = pat[pattern][track][s];
        int x = s * 8;
        frame(x, 21, 7, 11);
        if (v) block(x + 1, 32 - 2 * v, 5, 2 * v - 1);     /* 1, 3, 5, 7, 9 pixels */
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

/* Edit page, laid out as the controls lie around the display: SELECT, which turns the
 * category's pages (a dot each), on the left; the cutoff knob (setting a) in the middle; the resonance knob
 * (setting b) on the right. Under each setting a bar up to its value; while a knob waits
 * to be moved, a tick through the bar shows where it points. */
static void draw_edit(int track, uint16_t touching) {
    int page = edit_index(track), pages = lxr_page_count(track, cat);
    const lxr_page_t *pg = edit_page(track);
    jt_oled_text(0, 0, SHORT[track]);
    jt_oled_text(0, 8, pg->name);
    for (int i = 0; i < pages; i++) block(i * 3, i == page ? 16 : 17, 2, i == page ? 3 : 1);
    for (int y = 0; y < 16; y += 2) {
        jt_oled_pixel(41, y, true);
        jt_oled_pixel(85, y, true);
    }
    for (int i = 0; i < 2; i++) {
        int prm = i ? pg->b : pg->a, x = 44 + 44 * i;
        if (prm < 0) continue;
        int v = lxr_get(track, prm), mx = lxr_param_max(track, prm);
        char buf[8];
        const char *shown = lxr_value_text(track, prm, buf);
        jt_oled_text(x, 0, LXR_PARAM_NAME[prm]);
        jt_oled_text(x + 40 - 8 * length(shown), 8, shown);
        block(x, 17, 40, 1);
        block(x, 16, 1 + v * 39 / (mx ? mx : 1), 2);
        if (!knob[i].owns) {
            int k = x + knob_value(i, mx) * 39 / (mx ? mx : 1);
            for (int y = 16; y <= 18; y++) jt_oled_pixel(k, y, !jt_oled_get(k, y));
        }
    }
    draw_steps(track, touching, 19, 1);   /* the playhead under the marks, which reach y 18 */
}

static void draw_info(int bpm) {
    char line[17], *p = copy(line, "PATTERN ");
    p = number(p, (queued >= 0 ? queued : pattern) + 1);
    *p = 0;
    jt_oled_text(0, 0, line);
    p = number(line, bpm);
    p = copy(p, " BPM SWING ");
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

/* bit n = voice button n, bit 6 = SELECT pressed; debounced as in examples/speak */
static uint8_t buttons(void) {
    static uint8_t state, count[7];
    uint8_t k = jt_keys_raw(0), raw = 0;
    if (jt_button_osc()) raw |= 1;
    if (k & JT_KEY_LFO) raw |= 2;
    if (k & JT_KEY_FILTER) raw |= 4;
    if (k & JT_KEY_AMP) raw |= 8;
    if (k & JT_KEY_ARP) raw |= 16;
    if (jt_button_settings()) raw |= 32;
    if (k & JT_KEY_SELECT) raw |= 64;
    for (int i = 0; i < 7; i++) {
        bool on = raw >> i & 1, was = state >> i & 1;
        if (on == was) count[i] = 0;
        else if (++count[i] >= (on ? 2 : 5)) { state ^= (uint8_t)(1u << i); count[i] = 0; }
    }
    return state;
}

static void boot_screen(void) {
    jt_oled_clear();
    jt_oled_text_big(0, 0, "DRUMSTACK", 1);
    jt_oled_text(0, 12, "LXR-02 VOICES");
    jt_oled_text(0, 23, "MODIFIED  GPL-3");
    jt_oled_flush();
}

/* SELECT: up; held first, as shift (a tap if nothing follows); pressed while a voice was
 * held (clear); or used up until it is let go */
enum { SEL_UP, SEL_SHIFT, SEL_ON_VOICE, SEL_USED };

int main(void) {
    int sel = LXR_DRUM1, edit = -1, bpm = 126, quiet = 0, last_job = -1;
    float filter[2] = {1.0f, 0.0f};
    uint16_t last_bits = 0, stable = 0, touched = 0, made = 0, edited = 0;
    uint8_t held = 0, leds = 0xFF, fresh = 4;
    uint8_t voice_used = 0;                 /* voice buttons held in a combination: no tap on release */
    uint8_t was_sel = 0;                    /* voice buttons that were the selected voice when pressed */
    uint32_t led_until[TRACKS] = {0}, info_until = 0, select_since = 0;
    int select_mode = SEL_UP, on_voice = -1;
    bool shift_acted = false;
    int cleared = -1;
    uint32_t cleared_until = 0;
    int held_voice = -1, preset_shown = -1;     /* for the preset display */
    uint32_t held_since = 0, preset_until = 0;
    int32_t enc_last;

    jt_init();
    boot_screen();
    factory();
    lxr_init();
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
        jt_delay_ms(8);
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
                select_mode = SEL_USED;
            }
        }
        if (released & 64) {                                /* a tap: leave edit, or play / stop */
            if (select_mode == SEL_SHIFT && !shift_acted && t - select_since < 500) {
                if (edit >= 0) { sel = edit; edit = -1; }
                else {
                    playing = !playing;
                    if (playing) { seq.step = -1; seq.left = 0.0f; }
                }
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
        if (shift && t - select_since > 250) info_until = t + 200;   /* tempo, swing, pattern */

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

        /* SELECT turn: one click is 8 counts */
        int track = edit >= 0 ? edit : sel;
        int steps = (jt_encoder() - enc_last) / 8;
        if (steps) {
            enc_last += steps * 8;
            if (stable && !shift && voice < 0) {             /* held steps: their level */
                for (int s = 0; s < STEPS; s++) {
                    uint8_t v = pat[pattern][track][s];
                    if (!(stable >> (15 - s) & 1) || !v) continue;
                    int lv = v + steps;
                    v = (uint8_t)(lv < 1 ? 1 : lv > LEVELS ? LEVELS : lv);
                    pat[pattern][track][s] = v;
                    fresh = v;
                }
                edited |= stable;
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
                bpm += steps;
                bpm = bpm < 60 ? 60 : bpm > 200 ? 200 : bpm;
                step_samples = SR * 15.0f / (float)bpm;
                lxr_tempo((float)bpm);
                info_until = t + 900;
            }
        }

        /* keys: with SELECT held, a pattern; with a voice held, load a preset into it;
         * otherwise the steps */
        if (shift) {
            int k = jt_keyboard_lowest(down);
            if (k >= 0) { queued = k; shift_acted = true; info_until = t + 900; }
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
            for (int s = 0; s < STEPS; s++) {
                uint16_t b = JT_KEYBOARD_BIT(s);
                if ((down & b) && !pat[pattern][track][s]) { pat[pattern][track][s] = fresh; made |= b; }
                if ((up & b) && !(made & b) && !(edited & b) && pat[pattern][track][s]) pat[pattern][track][s] = 0;
            }
        }
        made &= stable;
        edited &= stable;

        /* knobs: the analog filter, or the edit page's two settings */
        int job = edit >= 0 ? edit * 64 + cat * 8 + edit_index(edit) : -1;
        for (int i = 0; i < 2; i++) {
            knob[i].raw = jt_pot(i ? JT_ADC_RESONANCE : JT_ADC_CUTOFF);
            if (job != last_job) { knob[i].anchor = knob[i].raw; knob[i].owns = false; }
            int d = knob[i].raw - knob[i].anchor;
            if (!knob[i].owns && (d > 90 || d < -90)) knob[i].owns = true;
            if (!knob[i].owns) continue;
            if (edit >= 0) {
                const lxr_page_t *pg = edit_page(edit);
                int prm = i ? pg->b : pg->a;
                if (prm >= 0) {
                    int val = knob_value(i, lxr_param_max(edit, prm));
                    if (val != lxr_get(edit, prm)) {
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
        last_job = job;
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
        if (want != leds) { leds = want; jt_leds(leds); }

        jt_oled_clear();
        if (select_mode == SEL_ON_VOICE)
            draw_clear(on_voice, CLEAR_MS - (int)(t - select_since), false);
        else if (t < cleared_until) draw_clear(cleared, 0, true);
        else if (t < preset_until) draw_preset(preset_shown);
        else if (voice >= 0 && !escape && !(now & 64) && t - held_since > 300) draw_preset(voice);
        else if (t < info_until) draw_info(bpm);
        else if (edit >= 0) draw_edit(edit, stable);
        else draw(sel, stable);
        jt_oled_flush();
    }
}
