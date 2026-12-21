/* Steady tones and FM tones through drumstack's oscillator code (lxr.c), and the same
 * through the LXR's own code (osc_ref.c). Writes raw float32 files to argv[1]. */
#include "lxr.c"
#include <stdio.h>

void ref_tone(int wave, float hz, float sr, float pwm, int n, float *out);
void ref_fm(int cw, float chz, int mw, float mhz, float g, float sr, int n, float *out);

static void save(const char *dir, const char *name, const char *tag, const float *x, int n) {
    char path[512];
    snprintf(path, sizeof path, "%s/%s_%s.f32", dir, name, tag);
    FILE *f = fopen(path, "wb");
    fwrite(x, sizeof(float), (size_t)n, f);
    fclose(f);
}

static void port_tone(int wave, float hz, float pwm, int n, float *out) {
    osc_t o = {0};
    o.wave = (uint8_t)wave; o.freq = hz; o.pitch_mod = 1.0f;
    osc_freq(&o);
    for (int i = 0; i < n; i += BLOCK) osc_block(&o, out + i, BLOCK, 1.0f, pwm);
}

static void port_fm(int cw, float chz, int mw, float mhz, float g, int n, float *out) {
    osc_t c = {0}, m = {0};
    float mod[BLOCK];
    c.wave = (uint8_t)cw; c.freq = chz; c.pitch_mod = 1.0f; c.fm = 1.0f;
    m.wave = (uint8_t)mw; m.freq = mhz; m.pitch_mod = 1.0f;
    osc_freq(&c); osc_freq(&m);
    for (int i = 0; i < n; i += BLOCK) {
        osc_block(&m, mod, BLOCK, g, 0.0f);
        osc_fm_block(&c, mod, out + i, BLOCK, 1.0f, 0.0f);
    }
}

int main(int argc, char **argv) {
    static float buf[1 << 16];
    const int N = 1 << 16;
    const char *dir = argv[1], *tag = argv[2];
    int with_ref = argc > 3;
    static const char *WN[] = {"sin", "tri", "saw", "rec", "noi", "pwm"};
    static const float HZ[] = {55, 110, 220, 440, 880, 1760, 3520, 7040};
    char name[64];
    for (int w = 0; w <= 5; w++) {
        if (w == NOISE) continue;
        for (unsigned k = 0; k < sizeof HZ / sizeof HZ[0]; k++) {
            snprintf(name, sizeof name, "tone_%s_%d", WN[w], (int)HZ[k]);
            port_tone(w, HZ[k], 0.25f, N, buf);
            save(dir, name, tag, buf, N);
            if (with_ref) {
                ref_tone(w, HZ[k], 44140.0f, 0.25f, N, buf); save(dir, name, "ref44", buf, N);
                ref_tone(w, HZ[k], 32000.0f, 0.25f, N, buf); save(dir, name, "ref32", buf, N);
            }
        }
    }
    static const struct { int cw; float chz; int mw; float mhz; float g; const char *name; } FM[] = {
        {SINE, 220, SAW, 220, 0.8f, "fm_sin220_by_saw220"},
        {SAW, 220, SINE, 440, 0.5f, "fm_saw220_by_sin440"},
        {REC, 330, SINE, 330, 0.7f, "fm_rec330_by_sin330"},
        {TRI, 110, SINE, 220, 1.0f, "fm_tri110_by_sin220"},
        {REC, 880, REC, 440, 1.0f, "fm_rec880_by_rec440"},
        {SAW, 55, SINE, 110, 0.3f, "fm_saw55_by_sin110"},
    };
    for (unsigned k = 0; k < sizeof FM / sizeof FM[0]; k++) {
        port_fm(FM[k].cw, FM[k].chz, FM[k].mw, FM[k].mhz, FM[k].g, N, buf);
        save(dir, FM[k].name, tag, buf, N);
        if (with_ref) {
            ref_fm(FM[k].cw, FM[k].chz, FM[k].mw, FM[k].mhz, FM[k].g, 44140.0f, N, buf); save(dir, FM[k].name, "ref44", buf, N);
            ref_fm(FM[k].cw, FM[k].chz, FM[k].mw, FM[k].mhz, FM[k].g, 32000.0f, N, buf); save(dir, FM[k].name, "ref32", buf, N);
        }
    }
    return 0;
}
