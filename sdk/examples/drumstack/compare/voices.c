/* Single drum hits through drumstack's voices (lxr.c), for one build variant. */
#include "lxr.c"
#include <stdio.h>
#include <string.h>

typedef struct { const char *name; int voice, open; int set[12][2]; } hit_t;
static const hit_t HITS[] = {
    {"kit_drum1", 0, 0, {{-1}}},
    {"kit_drum2", 1, 0, {{-1}}},
    {"kit_drum3", 2, 0, {{-1}}},
    {"kit_snare", 3, 0, {{-1}}},
    {"kit_cymbal", 4, 0, {{-1}}},
    {"kit_hat_closed", 5, 0, {{-1}}},
    {"kit_hat_open", 5, 1, {{-1}}},
    {"saw_kick", 0, 0, {{P_WAVE, SAW}, {P_DECAY, 40}, {-1}}},
    {"rec_kick", 0, 0, {{P_WAVE, REC}, {P_DECAY, 40}, {-1}}},
    {"tri_kick", 0, 0, {{P_WAVE, TRI}, {P_DECAY, 40}, {-1}}},
    {"pwm_kick", 0, 0, {{P_WAVE, PWM}, {P_PWM, 64}, {P_DECAY, 40}, {-1}}},
    {"saw_tom_high", 1, 0, {{P_WAVE, SAW}, {P_COARSE, 72}, {P_DECAY, 40}, {P_PAMT, 30}, {-1}}},
    {"fm_sine_by_saw", 0, 0, {{P_WAVE, SINE}, {P_WAVE2, SAW}, {P_FMAMT, 90}, {P_FMFREQ, 55}, {P_DECAY, 40}, {-1}}},
    {"fm_saw_by_sine", 0, 0, {{P_WAVE, SAW}, {P_WAVE2, SINE}, {P_FMAMT, 70}, {P_FMFREQ, 43}, {P_DECAY, 40}, {-1}}},
    {"hat_808_squares", 5, 1, {{P_WAVE, REC}, {P_WAVE2, REC}, {P_WAVE3, REC}, {-1}}},
    {"cymbal_saws", 4, 0, {{P_WAVE, SAW}, {P_WAVE2, SAW}, {P_WAVE3, REC}, {P_MODF1, 60}, {P_MODF2, 75}, {P_MODG1, 100}, {P_MODG2, 100}, {P_DECAY, 80}, {-1}}},
    {"snare_saw_tone", 3, 0, {{P_WAVE, SAW}, {P_MIX, 30}, {-1}}},
};

int main(int argc, char **argv) {
    if (argc < 3) return 1;
    const char *dir = argv[1], *tag = argv[2];
    int n = (int)(1.2f * LXR_SR) / BLOCK * BLOCK;
    static float buf[1 << 18];                  /* 1.2 s at up to 192 kHz */
    for (unsigned h = 0; h < sizeof HITS / sizeof HITS[0]; h++) {
        memset(vc, 0, sizeof vc);
        lxr_init();
        for (int k = 0; HITS[h].set[k][0] >= 0; k++) lxr_set(HITS[h].voice, HITS[h].set[k][0], HITS[h].set[k][1]);
        for (int d = 0; d < LXR_VOICES; d++) { vc[d].shape_smooth = vc[d].shape; vc[d].vol_smooth = vc[d].vol; }
        for (int b = 0; b < 4; b++) { float tmp[BLOCK] = {0}; lxr_render(tmp, tmp, BLOCK); }   /* settle */
        lxr_trigger(HITS[h].voice, 127, HITS[h].open);
        memset(buf, 0, sizeof buf);
        for (int i = 0; i < n; i += BLOCK) { float send[BLOCK] = {0}; lxr_render(buf + i, send, BLOCK); }
        char path[512];
        snprintf(path, sizeof path, "%s/%s_%s.f32", dir, HITS[h].name, tag);
        FILE *f = fopen(path, "wb");
        fwrite(buf, sizeof(float), (size_t)n, f);
        fclose(f);
    }
    return 0;
}
