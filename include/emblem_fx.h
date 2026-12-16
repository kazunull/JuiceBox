/* Nachbearbeitung der Embleme im Software-Renderer (es gibt keine GPU-Shader).
 * Reine Pixelrechnung, ohne Allokation pro Bild. Von ui.c und tools/emblem_anim.c benutzt. */
#pragma once
#include <math.h>
#include <stdint.h>
#include <stdlib.h>

#define EMBLEM_SPARKS 8
typedef struct {
    int w, h;
    uint32_t *base, *warm, *cool;     /* 0xAARRGGBB; warm/cool = Farbton +-18 Grad */
    uint32_t hue;                     /* Grundton 0xRRGGBB */
    short sx[EMBLEM_SPARKS], sy[EMBLEM_SPARKS];
    int sparks;
} Emblem;

/* Metallmaske: Helligkeit 0,35..0,9 mit weichen Raendern (0..256), sonst Sprenkel. */
static inline unsigned emblem_metal(uint32_t p)
{
    float lum = (.299f*((p>>16)&255) + .587f*((p>>8)&255) + .114f*(p&255))/255.f;
    float a = (lum - .30f)*10.f, b = (.95f - lum)*10.f, m = a < b ? a : b;
    return m <= 0 ? 0 : m >= 1 ? 256 : (unsigned)(m*256);
}

static inline uint32_t emblem_mix(uint32_t a, uint32_t b, unsigned t);

/* Farbtondrehung um die Grauachse */
static inline uint32_t emblem_rotate(uint32_t p, const float m[3])
{
    int r = (p >> 16) & 255, g = (p >> 8) & 255, b = p & 255;
    unsigned weight = emblem_metal(p);
    if (!weight) return p;
    int nr = (int)(m[0]*r + m[1]*g + m[2]*b), ng = (int)(m[2]*r + m[0]*g + m[1]*b), nb = (int)(m[1]*r + m[2]*g + m[0]*b);
    nr = nr < 0 ? 0 : nr > 255 ? 255 : nr;
    ng = ng < 0 ? 0 : ng > 255 ? 255 : ng;
    nb = nb < 0 ? 0 : nb > 255 ? 255 : nb;
    return (p & 0xFF000000u) | emblem_mix(p & 0xFFFFFF, ((uint32_t)nr << 16) | ((uint32_t)ng << 8) | (uint32_t)nb, weight);
}

/* Uebernimmt base (mit malloc angelegt). */
static inline int emblem_build(Emblem *e, uint32_t *base, int w, int h)
{
    e->w = w; e->h = h; e->base = base; e->sparks = 0;
    e->warm = malloc((size_t)w*h*4);
    e->cool = malloc((size_t)w*h*4);
    if (!e->warm || !e->cool) { free(e->warm); free(e->cool); e->warm = e->cool = NULL; return 0; }
    float plus[3], minus[3];
    for (int k = 0; k < 2; k++) {
        float a = (k ? -18.f : 18.f) * 3.14159265f / 180.f, c = cosf(a), s = sinf(a)*.57735f, d = (1-c)/3;
        float *m = k ? minus : plus;
        m[0] = c + d; m[1] = d - s; m[2] = d + s;
    }
    uint64_t r = 0, g = 0, b = 0, n = 0;
    for (int i = 0; i < w*h; i++) {
        uint32_t p = base[i];
        e->warm[i] = emblem_rotate(p, plus);
        e->cool[i] = emblem_rotate(p, minus);
        int pr = (p>>16)&255, pg = (p>>8)&255, pb = p&255;
        int mx = pr > pg ? (pr > pb ? pr : pb) : (pg > pb ? pg : pb);
        int mn = pr < pg ? (pr < pb ? pr : pb) : (pg < pb ? pg : pb);
        if ((p >> 24) > 240 && mx - mn > 110) { r += pr; g += pg; b += pb; n++; }
    }
    e->hue = n ? (uint32_t)((r/n) << 16 | (g/n) << 8 | (b/n)) : 0x7C3AEDu;
    /* Funkelpunkte: fest ausgewuerfelt, nur auf hellen deckenden Stellen */
    uint32_t seed = 999u + (uint32_t)w;
    for (int tries = 0; tries < 4000 && e->sparks < EMBLEM_SPARKS; tries++) {
        seed = seed*1664525u + 1013904223u;
        int x = (seed >> 8) % w;
        seed = seed*1664525u + 1013904223u;
        int y = (seed >> 8) % h;
        uint32_t p = base[y*w + x];
        if ((p >> 24) > 240 && ((p>>16)&255) + ((p>>8)&255) + (p&255) > 420) {
            e->sx[e->sparks] = (short)x; e->sy[e->sparks++] = (short)y;
        }
    }
    return 1;
}

static inline uint32_t emblem_mix(uint32_t a, uint32_t b, unsigned t)   /* t 0..256 */
{
    uint32_t rb = (((a & 0xFF00FF)*(256-t) + (b & 0xFF00FF)*t) >> 8) & 0xFF00FF;
    uint32_t g  = (((a & 0x00FF00)*(256-t) + (b & 0x00FF00)*t) >> 8) & 0x00FF00;
    return rb | g;
}

/* Zeichnet e an (ox,oy) in dst. seconds < 0: ruhig (reducedMotion). */
static inline void emblem_compose(const Emblem *e, uint32_t *dst, int dw, int dh, int ox, int oy, float seconds)
{
    if (!e->base) return;
    int moving = seconds >= 0 && e->warm;
    /* 120-Grad-Diagonale, 2,4 s je Durchlauf */
    float band = e->w*.26f, lo = -.5f*e->w, hi = .866f*e->h;
    float pos = moving ? lo - band + (hi - lo + 2*band) * fmodf(seconds, 2.4f)/2.4f : 0;
    for (int y = 0; y < e->h; y++) {
        int py = oy + y;
        if (py < 0 || py >= dh) continue;
        const uint32_t *src = e->base + (size_t)y*e->w;
        uint32_t *out = dst + (size_t)py*dw;
        /* je Zeile liegt das Band in einem festen x-Bereich: p = -x/2 + 0,866 y */
        int from = moving ? (int)((.866f*y - pos - band)*2) : e->w, to = moving ? (int)((.866f*y - pos + band)*2) + 1 : e->w;
        for (int x = 0; x < e->w; x++) {
            int px = ox + x;
            uint32_t s = src[x];
            unsigned a = s >> 24;
            if (!a || px < 0 || px >= dw) continue;
            uint32_t c = s & 0xFFFFFF;
            if (x >= from && x < to) {
                float q = (-.5f*x + .866f*y - pos)/band;
                if (q > -1 && q < 1) {
                    float f = 4*q*(1 - fabsf(q));                 /* glatter Sinus-Ersatz */
                    const uint32_t *v = f > 0 ? e->warm : e->cool;
                    c = emblem_mix(c, v[(size_t)y*e->w + x], (unsigned)(fabsf(f)*256));
                    c = emblem_mix(c, 0xFFFFFF, ((unsigned)((1 - q*q)*(1 - q*q)*70) * emblem_metal(c)) >> 8);
                }
            }
            out[px] = 0xFF000000u | (a >= 250 ? c : emblem_mix(out[px], c, a + (a >> 7)));
        }
    }
    if (!moving) return;
    int arm = e->w > 100 ? (e->w > 300 ? 9 : 4) : 2;
    for (int i = 0; i < e->sparks; i++) {
        float t = fmodf(seconds + i*.37f, 3.f);
        if (t > .6f) continue;
        float k = sinf(t/.6f*3.14159265f);
        for (int dy = -arm; dy <= arm; dy++)
            for (int dx = -arm; dx <= arm; dx++) {
                /* zwei duenne, zu den Enden auslaufende Strahlen plus weicher Kern */
                float u = fabsf((float)dx)/arm, v = fabsf((float)dy)/arm, r = sqrtf(u*u + v*v);
                float star = (1-u)*(1-u)*(1 - v*arm*.55f > 0 ? 1 - v*arm*.55f : 0)
                           + (1-v)*(1-v)*(1 - u*arm*.55f > 0 ? 1 - u*arm*.55f : 0)
                           + (r < .45f ? (1 - r/.45f)*.6f : 0);
                int px = ox + e->sx[i] + dx, py = oy + e->sy[i] + dy;
                if (star <= 0 || px < 0 || px >= dw || py < 0 || py >= dh) continue;
                uint32_t *o = &dst[(size_t)py*dw + px];
                *o = 0xFF000000u | emblem_mix(*o, 0xFFFFFF, (unsigned)((star > 1 ? 1 : star)*k*256));
            }
    }
}
