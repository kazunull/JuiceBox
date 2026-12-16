#include <math.h>
#include "extras.h"
#include "theme.h"

enum { BINS = 480 };
static struct { float bass, level; int seen; } history[BINS];
static uint32_t seed;
static double last_pos;

void dna_reset(void)
{
    for (int i = 0; i < BINS; i++) history[i].seen = 0;
    last_pos = -1;
}

static int dna_sample(const char *title, double pos, double dur, float bass, float level, int playing)
{
    uint32_t key = 2166136261u;
    for (const unsigned char *p = (const unsigned char *)title; *p; ++p)
        key = (key ^ *p)*16777619u;
    if (key != seed || pos + 1 < last_pos) dna_reset();
    seed = key;
    if (!isfinite(pos) || pos < 0) pos = 0;
    last_pos = pos;
    double fraction = dur > 0 ? pos/dur : pos/(pos+120);
    int bin = (int)fmin(BINS-1, fraction*BINS);
    if (playing) {
        if (!history[bin].seen || level > history[bin].level) history[bin].level = level;
        if (!history[bin].seen || bass > history[bin].bass) history[bin].bass = bass;
        history[bin].seen = 1;
    }
    return bin;
}

void dna_draw(const char *title, double pos, double dur, float bass, float level, int playing)
{
    int bin = dna_sample(title, pos, dur, bass, level, playing);
    uint32_t key = seed;
    uint32_t ink = (key & 1 ? THEME_BRAND : THEME_ACCENT) & ~255u;
    int lobes = 4 + (key>>4)%6;
    float phase = (key%360)*.017453293f;
    ui_glow(640, 320, 276, THEME_GLOW | 45);
    for (int i = 0; i < BINS; i++) {
        float a = i*6.2831853f/BINS, x = sinf(a), y = -cosf(a);
        float wave = sinf(lobes*a+phase);
        float base = 136 + 24*wave + 10*cosf(3*a-phase);
        for (int j = 0; j < 5; j++) {
            float r = base + 14*sinf(2*a+j*.54f) - j*8;
            ui_circle(640+x*r, 320+y*r, 1.25f, ink | (160-j*24));
        }
        if (!(i%4)) ui_circle(640+x*267, 320+y*267, i%20 ? 1 : 2,
                              i <= bin ? THEME_ACCENT : THEME_TEXT_FAINT);
        if (!history[i].seen) continue;
        float outer = base + 19 + 64*history[i].level;
        float inner = base - 34 - 36*history[i].bass;
        for (float r = inner; r < outer; r += 4)
            ui_circle(640+x*r, 320+y*r, 1.4f, ink | (r < base ? 95 : 155));
        ui_circle(640+x*outer, 320+y*outer, 1.9f, THEME_BRAND);
        ui_circle(640+x*inner, 320+y*inner, 1.5f, THEME_ACCENT);
    }
    ui_text_centered("999", 640, 300, 32, THEME_BRAND);
}
