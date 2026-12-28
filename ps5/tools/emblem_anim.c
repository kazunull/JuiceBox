/* Rendert die Emblem-Animation mit demselben Code wie die App (include/emblem_fx.h).
 * Eingabe: rohe 1024x1024-Pixel (0xAARRGGBB); Ausgabe: 24 PPM-Bilder ueber 2,4 s. Misst auch die Rechenzeit. */
#include <stdio.h>
#include <time.h>
#include "emblem_fx.h"

static uint32_t frame[1920*1080];

static Emblem load(const char *file, int size)
{
    Emblem e = {0};
    uint32_t *full = malloc(1024*1024*4), *px = malloc((size_t)size*size*4);
    FILE *f = fopen(file, "rb");
    if (!f || fread(full, 4, 1024*1024, f) != 1024*1024) { fprintf(stderr, "kann %s nicht lesen\n", file); exit(1); }
    fclose(f);
    for (int y = 0; y < size; y++) for (int x = 0; x < size; x++) {
        uint64_t a = 0, r = 0, g = 0, b = 0, n = 0;
        for (int sy = y*1024/size; sy < (y+1)*1024/size; sy++)
            for (int sx = x*1024/size; sx < (x+1)*1024/size; sx++, n++) {
                uint32_t p = full[sy*1024 + sx];
                unsigned pa = p >> 24;
                a += pa; r += ((p>>16)&255)*pa; g += ((p>>8)&255)*pa; b += (p&255)*pa;
            }
        px[y*size + x] = a ? (uint32_t)((a/n) << 24 | (r/a) << 16 | (g/a) << 8 | (b/a)) : 0;
    }
    free(full);
    if (!emblem_build(&e, px, size, size)) exit(1);
    return e;
}

int main(int argc, char **argv)
{
    Emblem big = load(argv[1], 512);
    for (int n = 0; n < 24; n++) {
        float t = n*0.1f;   /* 24 Bilder = ein voller 2,4-s-Durchlauf */
        float s = sinf(t*6.2831853f/1.8f);
        for (int y = 0; y < 512; y++) for (int x = 0; x < 512; x++) {
            /* Hintergrund #050505 plus derselbe quadratisch abfallende Ring wie ui_glow */
            int d2 = (x-256)*(x-256) + (y-256)*(y-256), r2 = 256*256;
            unsigned f = d2 < r2 ? (unsigned)(((int64_t)(r2-d2)*256)/r2) : 0, a = (unsigned)(31*(s > 0 ? s : 0))*f/256*f/256;
            frame[y*512+x] = 0xFF000000u | emblem_mix(0x050505, big.hue, a + (a >> 7));
        }
        emblem_compose(&big, frame, 512, 512, 0, 0, t);
        char name[64];
        snprintf(name, sizeof(name), "dist/emblems_anim/frame_%02d.ppm", n);
        FILE *o = fopen(name, "wb");
        fprintf(o, "P6\n512 512\n255\n");
        for (int i = 0; i < 512*512; i++) { unsigned char c[3] = {frame[i]>>16, frame[i]>>8, frame[i]}; fwrite(c, 1, 3, o); }
        fclose(o);
    }
    /* Zeit je Bild: 10 Abzeichen 174 px + 18 Emojis 120 px, wie die Level-Seite */
    Emblem small = load(argv[1], 174), emo = load(argv[1], 120);
    clock_t start = clock();
    for (int n = 0; n < 600; n++) {
        for (int i = 0; i < 10; i++) emblem_compose(&small, frame, 1920, 1080, (i%5)*200, (i/5)*200, n/60.f);
        for (int i = 0; i < 18; i++) emblem_compose(&emo, frame, 1920, 1080, (i%9)*140, 420 + (i/9)*200, n/60.f);
    }
    double page = (clock()-start)*1000.0/CLOCKS_PER_SEC/600;
    start = clock();
    for (int n = 0; n < 6000; n++) emblem_compose(&small, frame, 1920, 1080, 100, 100, n/60.f);
    double one = (clock()-start)*1000.0/CLOCKS_PER_SEC/6000;
    printf("ein Abzeichen (174 px): %.3f ms je Bild; ganze Level-Seite (28 Embleme): %.3f ms je Bild (PC)\n", one, page);
    return 0;
}
