/* drumstack: a six-voice drum machine with the LXR-02's drum voices. The 16 touch keys
 * are the 16 steps of a bar; six buttons are the six voices.
 *
 *   voices (buttons)   DRUM 1 (OSC), DRUM 2 (LFO), DRUM 3 (FILTER), SNARE (AMP),
 *                      CYMBAL (ARP), HAT (SETTINGS)
 *   voice button       tap: show that voice's steps on the keys
 *   touch a key        add a step, or remove the one that is there
 *   hold a step and    turn SELECT: its level (soft, normal, accent; hat: soft, closed, open)
 *   knobs              the analog filter over everything: cutoff, resonance
 *   hold a voice and   turn SELECT: the page of settings (12 pages of two)
 *                      turn a knob: the page's two settings, LXR values 0..127
 *                      touch a key: play the voice (lower keys softer; hat: top 4 keys open)
 *                      hold SELECT for a second: clear the voice's steps (the display counts down)
 *   SELECT             tap: play / stop.   Turn: tempo.
 *   hold SELECT and    touch a key: go to that pattern at the end of the bar
 *                      press a voice button: mute / unmute it
 *                      turn: swing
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

static uint8_t pat[PATTERNS][TRACKS][STEPS];    /* 0 = no step, 1 soft, 2 normal, 3 accent / open hat */

/* ---- factory patterns: o soft, x normal, X accent (hat: open) ---- */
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
                pat[p][t][s] = c == 'o' ? 1 : c == 'x' ? 2 : c == 'X' ? 3 : 0;
            }
}

/* ---- sound: render runs in the audio interrupt ---- */
static volatile uint32_t audio_blocks;
static volatile uint8_t fired;              /* bit per voice: it just played (for the lights) */
static volatile uint8_t mute;
static volatile bool playing = true;
static volatile int pattern, queued = -1;
static volatile float step_samples = 3809.0f, swing;
static volatile uint8_t audition[TRACKS];   /* from the main loop: 0, or a level 1..3 to play */
static struct { float left; int step; } seq = {.step = -1};

static void play(int voice, int level) {
    static const uint8_t VELOCITY[4] = {0, 57, 100, 127};
    if (voice == LXR_HAT) lxr_trigger(voice, level == 1 ? VELOCITY[1] : VELOCITY[2], level == 3);
    else lxr_trigger(voice, VELOCITY[level & 3], 0);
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
    for (int i = 0; i < n; i++) out[i] = (int16_t)(jt_softclip(mix[i] * GAIN) * 31000.0f);
}

/* ---- editing ---- */
static int page_of[TRACKS];

static void clear_track(int track) {
    for (int s = 0; s < STEPS; s++) pat[pattern][track][s] = 0;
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
static void text_right(int y, const char *s) {
    int n = 0;
    while (s[n]) n++;
    jt_oled_text(JT_OLED_W - 8 * n, y, s);
}

static const char *const NAMES[TRACKS] = {"DRUM 1", "DRUM 2", "DRUM 3", "SNARE", "CYMBAL", "HAT"};

/* Top: all six voices, a row each. Bottom: the selected voice, a box per step. */
static void draw(int sel, uint16_t touching) {
    for (int t = 0; t < TRACKS; t++)
        for (int s = 0; s < STEPS; s++) {
            uint8_t v = pat[pattern][t][s];
            if (v) block(s * 8 + 1, t * 3, 6, mute >> t & 1 ? 1 : 2);
            else if (t == sel) jt_oled_pixel(s * 8 + 4, t * 3, true);
        }
    if (playing && seq.step >= 0) block(seq.step * 8 + 1, 18, 6, 2);
    for (int s = 0; s < STEPS; s++) {
        uint8_t v = pat[pattern][sel][s];
        int x = s * 8;
        frame(x, 21, 7, 11);
        if (v) block(x + 1, 31 - 3 * (v & 3), 5, 3 * (v & 3));
        if (touching >> (15 - s) & 1) block(x, 20, 7, 1);
    }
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

#define CLEAR_MS 1000

/* Clearing a voice: "CLEAR SNARE?" and a bar that empties while SELECT stays down. */
static void draw_clear(int track, int held_ms, bool done) {
    char line[17], *p = copy(line, done ? NAMES[track] : "CLEAR ");
    p = copy(p, done ? " CLEARED" : NAMES[track]);
    if (!done) *p++ = '?';
    *p = 0;
    jt_oled_text((JT_OLED_W - 8 * (int)(p - line)) / 2, done ? 12 : 2, line);
    if (done) return;
    jt_oled_text(20, 13, "KEEP HOLDING");
    frame(0, 24, JT_OLED_W, 8);
    block(2, 26, (JT_OLED_W - 4) * (CLEAR_MS - held_ms) / CLEAR_MS, 4);
}

/* While a voice button is held: the voice, the page, and the page's two settings,
 * the upper one on the cutoff knob, the lower one on the resonance knob. */
static void draw_page(int track) {
    char line[17], *p;
    int page = page_of[track];
    jt_oled_text(0, 0, NAMES[track]);
    p = number(line, page + 1);
    *p++ = '/';
    p = number(p, lxr_page_count(track));
    *p = 0;
    text_right(0, line);
    for (int i = 0; i < 2; i++) {
        int prm = LXR_PAGES[track][2 * page + i], y = 10 + 11 * i;
        if (prm < 0) continue;
        int v = lxr_get(track, prm), mx = lxr_param_max(prm);
        const char *name = lxr_value_name(prm, v);
        jt_oled_text(0, y, LXR_PARAM_NAME[prm]);
        if (name) text_right(y, name);
        else { p = number(line, v); *p = 0; text_right(y, line); }
        block(0, y + 8, 1 + v * (JT_OLED_W - 1) / mx, 1);
    }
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

int main(void) {
    int sel = LXR_DRUM1, bpm = 126, quiet = 0, last_mod = -1, last_page = -1;
    int anchor[2], owns[2] = {1, 1};        /* at power-on the knobs are the filter, as they stand */
    float filter[2] = {1.0f, 0.0f};
    uint16_t last_bits = 0, stable = 0, touched = 0, made = 0, edited = 0;
    uint8_t held = 0, leds = 0xFF, fresh = 2;
    uint32_t led_until[TRACKS] = {0}, info_until = 0, select_since = 0;
    int select_mode = 0;                    /* 0 up, 1 held as shift (a tap if nothing follows), 2 used up */
    bool shift_acted = false;
    uint8_t as_mute = 0;
    int clearing = -1, cleared = -1;        /* the voice being counted down, and the one just cleared */
    uint32_t clear_since = 0, cleared_until = 0;
    int32_t enc_last;

    jt_init();
    boot_screen();
    factory();
    lxr_init();
    jt_audio_init(render);
    jt_usb_init();

    for (int i = 0; i < 150; i++) { held = buttons(); jt_delay_ms(8); }   /* boot screen, 1.2 s */
    enc_last = jt_encoder();
    anchor[0] = jt_pot(JT_ADC_CUTOFF);
    anchor[1] = jt_pot(JT_ADC_RESONANCE);

    for (;;) {
        jt_delay_ms(8);
        uint32_t t = audio_blocks * 2;
        uint8_t now = buttons(), pressed = (uint8_t)(now & ~held), released = (uint8_t)(held & ~now);
        held = now;
        bool escape = (now & 1) && (now & 32);

        /* keyboard: two agreeing readings to change, a few empty ones to let go */
        uint16_t bits = jt_keyboard();
        if (bits && bits == last_bits) { stable = bits; quiet = 0; }
        else if (!bits && ++quiet >= 3) stable = 0;
        last_bits = bits;
        uint16_t down = (uint16_t)(stable & ~touched), up = (uint16_t)(touched & ~stable);
        touched = stable;

        /* A held voice button turns the knobs and SELECT into that voice's. Held SELECT is
         * a shift key; a voice button pressed during it is a mute, not a hold. */
        bool shift = select_mode == 1 && (now & 64);
        if (!escape)
            for (int i = 0; i < TRACKS; i++)
                if (pressed >> i & 1) {
                    if (shift) { mute ^= (uint8_t)(1u << i); as_mute |= (uint8_t)(1u << i); shift_acted = true; info_until = t + 900; }
                    else sel = i;
                }
        as_mute &= now;
        int mod = -1;
        for (int i = TRACKS - 1; i >= 0; i--)
            if ((now >> i & 1) && !(as_mute >> i & 1) && !escape) mod = i;

        if (pressed & 64) {
            select_mode = 2;                                /* used up, unless nothing else is held */
            if (mod >= 0) {                                 /* a voice held: start the countdown to clear it */
                clearing = mod;
                clear_since = t;
            } else if (!stable) {
                select_mode = 1;
                select_since = t;
                shift_acted = false;
            }
        }
        if (released & 64) {
            if (select_mode == 1 && !shift_acted && t - select_since < 500) {
                playing = !playing;
                if (playing) { seq.step = -1; seq.left = 0.0f; }
            }
            select_mode = 0;
        }
        shift = select_mode == 1 && (now & 64);
        if (shift && t - select_since > 250) info_until = t + 200;

        /* clearing a voice: SELECT has to stay down for a second, with the voice still held */
        if (clearing >= 0) {
            if (!(now & 64) || mod != clearing) clearing = -1;
            else if (t - clear_since >= CLEAR_MS) {
                clear_track(clearing);
                cleared = clearing;
                cleared_until = t + 800;
                clearing = -1;
            }
        }

        /* SELECT turn: one click is 8 counts */
        int steps = (jt_encoder() - enc_last) / 8;
        if (steps) {
            enc_last += steps * 8;
            if (stable && !shift && mod < 0) {              /* held steps: their level */
                for (int s = 0; s < STEPS; s++) {
                    uint8_t v = pat[pattern][sel][s];
                    if (!(stable >> (15 - s) & 1) || !v) continue;
                    int lv = v + steps;
                    v = (uint8_t)(lv < 1 ? 1 : lv > 3 ? 3 : lv);
                    pat[pattern][sel][s] = v;
                    fresh = v;
                }
                edited |= stable;
            } else if (mod >= 0) {                          /* a voice held: its page of settings */
                int n = lxr_page_count(mod), pg = page_of[mod] + steps;
                page_of[mod] = pg < 0 ? 0 : pg >= n ? n - 1 : pg;
            } else if (shift) {
                float w = swing + 0.025f * (float)steps;
                swing = w < 0.0f ? 0.0f : w > 0.4f ? 0.4f : w;
                shift_acted = true;
                info_until = t + 900;
            } else {
                bpm += steps;
                bpm = bpm < 60 ? 60 : bpm > 200 ? 200 : bpm;
                step_samples = SR * 15.0f / (float)bpm;
                info_until = t + 900;
            }
        }

        /* keys: with SELECT held, a pattern; with a voice held, play it; otherwise the steps */
        if (shift) {
            int k = jt_keyboard_lowest(down);
            if (k >= 0) { queued = k; shift_acted = true; info_until = t + 900; }
            edited |= stable;                               /* letting go must not remove a step */
        } else if (mod >= 0) {
            int k = jt_keyboard_lowest(down);
            if (k >= 0) audition[mod] = (uint8_t)(mod == LXR_HAT ? (k >= 12 ? 3 : k >= 6 ? 2 : 1) : 1 + k * 3 / 16);
            edited |= stable;
        } else {
            for (int s = 0; s < STEPS; s++) {
                uint16_t b = JT_KEYBOARD_BIT(s);
                if ((down & b) && !pat[pattern][sel][s]) { pat[pattern][sel][s] = fresh; made |= b; }
                if ((up & b) && !(made & b) && !(edited & b) && pat[pattern][sel][s]) pat[pattern][sel][s] = 0;
            }
        }
        made &= stable;
        edited &= stable;

        /* knobs: the analog filter, or the held voice's two settings; each waits until moved */
        int page = mod >= 0 ? page_of[mod] : -1;
        if (mod != last_mod || page != last_page) {
            last_mod = mod;
            last_page = page;
            anchor[0] = jt_pot(JT_ADC_CUTOFF);
            anchor[1] = jt_pot(JT_ADC_RESONANCE);
            owns[0] = owns[1] = 0;
        }
        for (int i = 0; i < 2; i++) {
            int raw = jt_pot(i == 0 ? JT_ADC_CUTOFF : JT_ADC_RESONANCE), d = raw - anchor[i];
            if (!owns[i] && (d > 90 || d < -90)) owns[i] = 1;
            if (!owns[i]) continue;
            float v = raw >= 4000 ? 1.0f : (float)raw * (1.0f / 4000.0f);
            if (mod >= 0) {
                int prm = LXR_PAGES[mod][2 * page + i];
                if (prm >= 0) {
                    int mx = lxr_param_max(prm), val = (int)(v * (float)mx + 0.5f);
                    if (val != lxr_get(mod, prm)) lxr_set(mod, prm, val);
                }
            } else {
                filter[i] = v;
            }
        }
        jt_filter((uint16_t)(filter[0] * 1000.0f), (uint16_t)(filter[1] * 1000.0f));

        /* lights: each voice's button flashes when it plays */
        uint8_t f = fired, want = 0;
        fired = 0;
        for (int i = 0; i < TRACKS; i++) {
            if (f >> i & 1) led_until[i] = t + 60;
            if (t < led_until[i]) want |= (uint8_t)(1u << i);
        }
        if (want != leds) { leds = want; jt_leds(leds); }

        jt_oled_clear();
        if (clearing >= 0) draw_clear(clearing, (int)(t - clear_since), false);
        else if (t < cleared_until) draw_clear(cleared, 0, true);
        else if (mod >= 0) draw_page(mod);
        else if (t < info_until) draw_info(bpm);
        else draw(sel, stable);
        jt_oled_flush();
    }
}
