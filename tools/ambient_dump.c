/* Nur der Hintergrund, mit demselben Code wie die App: schreibt dist/ambient_only.ppm und misst die Kosten. */
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "ambient_config.h"
#define SCREEN_W 1920
#define SCREEN_H 1080
#define FB_SIZE ((size_t)SCREEN_W*SCREEN_H*4)
static uint64_t fake_time;
static uint64_t sceKernelGetProcessTime(void) { return fake_time; }
static const uint8_t bayer[4][4] = {{0,8,2,10},{12,4,14,6},{3,11,1,9},{15,7,13,5}};
static uint32_t *s_bg;
static float smooth01(float t) { t = t < 0 ? 0 : t > 1 ? 1 : t; return t*t*(3 - 2*t); }
#include "../src/ambient.inc"

int main(void)
{
    if (load_background()) return 1;
    FILE *f = fopen("dist/ambient_only.ppm", "wb");
    fprintf(f, "P6\n1920 1080\n255\n");
    for (int i = 0; i < SCREEN_W*SCREEN_H; i++) { unsigned char c[3] = {s_bg[i]>>16, s_bg[i]>>8, s_bg[i]}; fwrite(c, 1, 3, f); }
    fclose(f);
    double worst = 0, sum = 0; int calls = 3000, swaps = 0;
    for (int n = 0; n < calls; n++) {
        fake_time += 16667;
        clock_t a = clock();
        swaps += ui_ambient_step(0);
        double ms = (clock() - a)*1000.0/CLOCKS_PER_SEC;
        sum += ms; if (ms > worst) worst = ms;
    }
    int before = swaps;
    for (int n = 0; n < 600; n++) { fake_time += 16667; before += 0; if (ui_ambient_step(1)) before++; }
    printf("Schritt im Mittel %.3f ms, groesster %.0f ms, %d neue Bilder in %d Durchlaeufen; reducedMotion: %d weitere\n",
           sum/calls, worst, swaps, calls, before - swaps);
    return 0;
}
