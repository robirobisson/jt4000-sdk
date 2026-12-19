/* Board check: which synth the SDK thinks it is on, what its pin test read, and the MIDI
 * that arrives from the JT-4000M's socket and from USB. Written to try the SDK on a
 * JT-4000M for the first time; runs on a JT-4000 Micro too.
 *
 *   SELECT turn    page: BOARD (detection and MIDI) or INPUTS (knobs, keys, buttons)
 *   keys           play a saw note (lowest held key), to check the touch keyboard
 *   MIDI notes     socket or USB: play the same note, to check MIDI end to end
 *   button lights  the detection result, readable when the display stays dark:
 *                  OSC alone = JT-4000 Micro; LFO + FILTER + AMP = JT-4000M.
 *                  ARP flashes on each event from the socket, SETTINGS on each from USB.
 *   USB            every 500 ms a SysEx report: F0 7D 42 board pa15 pb0 din(2) usb(2)
 *                  last-din(6 nibbles) keys(4 nibbles) seconds F7, readable without the display
 *
 * A JT-4000M taken for a Micro drives its display's data/command line on the wrong pin:
 * the display then stays dark or shows noise, and the lights say OSC alone. Build with
 * DEFS=-DJT_BOARD_FORCE=JT_BOARD_M to override the test; the PA15/PB0 counts stay real. */
#include "jt4000.h"
#include "jt_dsp.h"

#define SR ((float)JT_SAMPLE_RATE)

static volatile float inc;                  /* oscillator step; 0 = silent */
static volatile uint32_t samples;

static void render(int16_t *out, int n) {
    static jt_osc_t osc = {.wave = JT_WAVE_SAW};
    static float level;
    float step = inc;
    float target = step > 0 ? 1.0f : 0.0f;
    if (step > 0) osc.inc = step;
    for (int i = 0; i < n; i++) {
        level += (target - level) * 0.004f;  /* about 8 ms in and out: no click */
        out[i] = (int16_t)(jt_softclip(jt_osc_next(&osc) * level * 0.6f) * 32767.0f);
    }
    samples += (uint32_t)n;
}

static const char HEX[] = "0123456789ABCDEF";

static void put_dec(char *o, int width, int v) {
    for (int i = width - 1; i >= 0; i--) {
        o[i] = (i == width - 1 || v) ? (char)('0' + v % 10) : ' ';
        v /= 10;
    }
}

static void put_hex(char *o, int digits, uint32_t v) {
    for (int i = digits - 1; i >= 0; i--, v >>= 4) o[i] = HEX[v & 15];
}

static void fill(char *line) {
    for (int i = 0; i < 16; i++) line[i] = ' ';
    line[16] = 0;
}

typedef struct {
    int count;                              /* every event, clock included */
    uint8_t last[3];                        /* the last event that is not real-time (clock etc.) */
    uint32_t flash_until;                   /* sample count until which its light stays on */
} source_t;

static void midi_line(char *line, const char *name, const source_t *s) {
    fill(line);
    for (int i = 0; name[i]; i++) line[i] = name[i];
    put_dec(line + 4, 3, s->count % 1000);
    if (!s->count) return;
    for (int b = 0; b < 3; b++) put_hex(line + 8 + 3 * b, 2, s->last[b]);
}

int main(void) {
    source_t din = {0}, usb = {0};
    int note = -1, midi_note = -1, page = 0, pa15, pb0;
    uint16_t last_bits = 0, held = 0;
    int quiet = 0;
    char line[17];
    uint8_t ev[4];

    jt_init();
    jt_usb_init();                  /* lets `make flash` restart the synth by itself */
    jt_filter(700, 0);              /* fixed and open: this firmware leaves the knobs to the INPUTS page */
    jt_audio_init(render);
    jt_board_readings(&pa15, &pb0);
    const int m = jt_board() == JT_BOARD_M;

    /* The first readings can show every input held: settle before acting on them. */
    for (int i = 0; i < 5; i++) { (void)jt_keyboard(); (void)jt_encoder(); jt_delay_ms(10); }
    int32_t enc_at = jt_encoder();
    uint32_t report_at = 0;

    for (;;) {
        jt_delay_ms(10);
        uint32_t now = samples;

        /* SELECT: one click is 8 counts; keep the remainder. */
        int32_t enc = jt_encoder();
        while (enc - enc_at >= 8) { enc_at += 8; page ^= 1; }
        while (enc - enc_at <= -8) { enc_at -= 8; page ^= 1; }

        /* Touch keys: held = two equal readings, released = three empty ones. */
        uint16_t bits = jt_keyboard();
        if (bits && bits == last_bits) { held = bits; quiet = 0; }
        else if (!bits && ++quiet >= 3) held = 0;
        last_bits = bits;
        int k = jt_keyboard_lowest(held);

        while (jt_midi_get(ev)) {
            source_t *s = (ev[0] & 0xF0) == JT_MIDI_SOCKET ? &din : &usb;
            int kind = ev[0] & 0x0F;
            s->count++;
            s->flash_until = now + JT_SAMPLE_RATE / 10;
            if (kind != 0xF) { s->last[0] = ev[1]; s->last[1] = ev[2]; s->last[2] = ev[3]; }
            if (kind == 9 && ev[3]) midi_note = ev[2];
            else if ((kind == 8 || kind == 9) && ev[2] == midi_note) midi_note = -1;
        }

        note = midi_note >= 0 ? midi_note : k >= 0 ? 59 + k : -1;   /* key 0 is B3 */
        inc = note >= 0 ? jt_note_hz((float)note) / SR : 0.0f;

        uint8_t leds = m ? (JT_LED_LFO | JT_LED_FILTER | JT_LED_AMP) : JT_LED_OSC;
        if ((int32_t)(din.flash_until - now) > 0) leds |= JT_LED_ARP;
        if ((int32_t)(usb.flash_until - now) > 0) leds |= JT_LED_SETTINGS;
        jt_leds(leds);

        jt_oled_clear();
        if (page == 0) {
            fill(line);
            const char *name = m ? "JT-4000M" : "JT-4000 Micro";
            for (int i = 0; name[i]; i++) line[i] = name[i];
#ifdef JT_BOARD_FORCE
            line[15] = 'F';                 /* forced, not detected */
#endif
            jt_oled_text(0, 0, line);
            fill(line);
            line[0] = 'P'; line[1] = 'A'; line[2] = '1'; line[3] = '5';
            put_dec(line + 5, 2, pa15);
            line[9] = 'P'; line[10] = 'B'; line[11] = '0';
            put_dec(line + 13, 2, pb0);
            jt_oled_text(0, 8, line);
            midi_line(line, "DIN", &din);
            jt_oled_text(0, 16, line);
            midi_line(line, "USB", &usb);
            jt_oled_text(0, 24, line);
        } else {
            uint8_t raw[6];
            uint8_t keys = jt_keys_raw(raw);
            fill(line);
            line[0] = 'C'; line[1] = 'U'; line[2] = 'T';
            put_dec(line + 3, 4, jt_pot(JT_ADC_CUTOFF));
            line[8] = 'R'; line[9] = 'E'; line[10] = 'S';
            put_dec(line + 11, 4, jt_pot(JT_ADC_RESONANCE));
            jt_oled_text(0, 0, line);
            fill(line);
            line[0] = 'K'; line[1] = 'E'; line[2] = 'Y'; line[3] = 'S';
            put_hex(line + 5, 4, bits);
            line[10] = 'K'; line[11] = 'B';
            put_dec(line + 12, 4, jt_pot(JT_ADC_KEYBOARD));
            jt_oled_text(0, 8, line);
            fill(line);
            line[0] = 'B'; line[1] = 'T'; line[2] = 'N';
            put_hex(line + 4, 2, keys);
            if (jt_button_osc()) { line[7] = 'O'; line[8] = 'S'; line[9] = 'C'; }
            if (jt_button_settings()) { line[11] = 'S'; line[12] = 'E'; line[13] = 'T'; }
            jt_oled_text(0, 16, line);
            fill(line);
            line[0] = 'S'; line[1] = 'E'; line[2] = 'L';
            put_hex(line + 4, 8, (uint32_t)enc);
            jt_oled_text(0, 24, line);
        }
        jt_oled_flush();

        if ((int32_t)(now - report_at) >= JT_SAMPLE_RATE / 2) {
            report_at = now;
            uint8_t r[22] = {0xF0, 0x7D, 0x42, (uint8_t)m, (uint8_t)pa15, (uint8_t)pb0,
                             (uint8_t)(din.count & 0x7F), (uint8_t)((din.count >> 7) & 0x7F),
                             (uint8_t)(usb.count & 0x7F), (uint8_t)((usb.count >> 7) & 0x7F)};
            for (int b = 0; b < 3; b++) {
                r[10 + 2 * b] = din.last[b] >> 4;
                r[11 + 2 * b] = din.last[b] & 15;
            }
            for (int b = 0; b < 4; b++) r[16 + b] = (uint8_t)((bits >> (12 - 4 * b)) & 15);
            r[20] = 0x7F & (uint8_t)(now >> 15);    /* a heartbeat: changes about once a second */
            r[21] = 0xF7;
            jt_midi_send_sysex(r, 22);
        }
    }
}
