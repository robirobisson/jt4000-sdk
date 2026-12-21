/* The LXR's own oscillator code (Oscillator.c, wavetable.c, compiled unchanged) as the
 * reference, plus lxr_table_wave(): the same table reads per phase, for drumstack's lxr.c
 * built with -DLXR_TABLE_OSC. */
#include "Soundengine/DSPAudio/Oscillator.h"
#include "Soundengine/DSPAudio/wavetable.h"
#include <stdlib.h>

uint32_t GetRngValue(void) { return (uint32_t)rand() * 2654435761u; }
float midiParser_calcDetune(uint8_t v) { (void)v; return 1.0f; }
uint8_t menu_numSamples;

#define FS 44140.0f
/* hz at sample rate sr: the LXR computes the phase step for 44.14 kHz */
static void setup(OscInfo *o, int wave, float hz, float sr) {
    memset(o, 0, sizeof *o);
    o->waveform = (uint8_t)wave;
    o->freq = hz * FS / sr;
    o->pitchMod = 1.0f;
    o->modNodeValue = 1.0f;
    osc_setFreq(o);
    if (wave > 0 && wave <= 3) {        /* the table follows the real pitch, as on a straight port */
        uint8_t idx = 0;
        float f = hz;
        uint32_t q = (uint32_t)(f / 440.f);
        uint8_t l2 = (uint8_t)(31 - (q ? __builtin_clz(q) : 32));
        int note = 12 * l2 + 70;
        idx = (uint8_t)(note / 12);
        o->tableOffset = idx > 10 ? 10 : idx;
    }
}

/* a steady tone: calcNextOscSampleBlock, in blocks of 64 */
void ref_tone(int wave, float hz, float sr, float pwm, int n, float *out) {
    OscInfo o;
    int16_t buf[64];
    setup(&o, wave, hz, sr);
    for (int i = 0; i < n; i += 64) {
        calcNextOscSampleBlock(&o, buf, 64, 1.0f, pwm);
        for (int j = 0; j < 64 && i + j < n; j++) out[i + j] = buf[j] / 32768.0f;
    }
}

/* FM as the hat and cymbal do it: modulator block with gain g, carrier with fmMod 1 */
void ref_fm(int cw, float chz, int mw, float mhz, float g, float sr, int n, float *out) {
    OscInfo c, m;
    int16_t mod[64], buf[64];
    setup(&c, cw, chz, sr);
    setup(&m, mw, mhz, sr);
    c.fmMod = 1.0f;
    for (int i = 0; i < n; i += 64) {
        calcNextOscSampleBlock(&m, mod, 64, g, 0.0f);
        calcNextOscSampleFmBlock(&c, mod, buf, 64, 1.0f, 0.0f);
        for (int j = 0; j < 64 && i + j < n; j++) out[i + j] = buf[j] / 32768.0f;
    }
}

/* lxr.c's hook: one value of the LXR's tables at a 32-bit phase, interpolated as
 * calcSineBlock and calcWavetableOscBlock do. */
float lxr_table_wave(int wave, uint32_t ph, float hz) {
    if (wave == 0) {
        uint32_t itg = ph >> 20, frac = ph & 0xFFFFF;
        int16_t a = sine_table[itg], b = sine_table[itg + 1];
        return (int16_t)(a + (int16_t)(((int64_t)(b - a) * frac) >> 20)) / 32768.0f;
    }
    const int16_t (*t)[1024] = wave == 1 ? triTable : wave == 2 ? sawTable : recTable;
    uint32_t q = (uint32_t)(hz / 440.f);
    uint8_t l2 = (uint8_t)(31 - (q ? __builtin_clz(q) : 32));
    uint8_t idx = (uint8_t)((12 * l2 + 70) / 12);
    if (idx > 10) idx = 10;
    uint32_t itg = ph >> 22, frac = ph & 0x3FFFFF;
    int16_t a = t[idx][itg], b = t[idx][(itg + 1) & 0x3FF];
    return (int16_t)(a + (int16_t)(((int64_t)(b - a) * frac) >> 22)) / 32768.0f;
}
