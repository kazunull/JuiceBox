/* Farbdesigns: Die Seiten benutzen weiter die braune Grundpalette aus theme.h,
 * hier wird sie beim Zeichnen in das gewaehlte Design umgerechnet. */
#include "theme.h"
#include "i18n.h"

/* hue: gemessene Flaechenfarbe der Vorlage, gain/base: Saettigung, start/end: Levelbalken und Plattenlabel */
static const struct {
    uint32_t hue, focus, start, end;
    int gain, base;
} themes[THEME_COUNT] = {
    {0,        THEME_FOCUS, 0xB98440, 0xE6B566, 0, 0},
    {0x1D4D51, THEME_FOCUS, 0x369196, 0xE6B566, 217, 17},
    {0x572423, 0xF0787AFFu, 0xBF3952, 0xFAAB69, 230, 20},
    {0x203656, THEME_FOCUS, 0x3F78C9, 0x6BC6E3, 217, 28},
    {0x30254A, THEME_FOCUS, 0x794ABE, 0xE5A889, 90, 19},
    {0x522A28, THEME_FOCUS, 0xBC385D, 0xFEB379, 217, 17},
};
static int current;

static int luma(int r, int g, int b) { return (77*r + 150*g + 29*b) >> 8; }
static int limit(int v) { return v < 0 ? 0 : v > 255 ? 255 : v; }

int theme_get(void) { return current; }
void theme_set(int n) { current = n >= 0 && n < THEME_COUNT ? n : 0; }
const char *theme_name(int n)
{
    const char *const names[THEME_COUNT] = {KZ_TR("Bernstein", "Amber"), KZ_TR("Smaragd", "Emerald"), KZ_TR("Rubin", "Ruby"),
        KZ_TR("Saphir", "Sapphire"), KZ_TR("Amethyst", "Amethyst"), KZ_TR("Granat", "Garnet")};
    return names[n];
}
uint32_t theme_bar(int end) { return (end ? themes[current].end : themes[current].start) << 8 | 255; }

/* Helligkeit bleibt, Farbton und Buntheit kommen vom Design. */
static uint32_t shift(int r, int g, int b, int chroma, int light)
{
    const uint32_t hue = themes[current].hue;
    const int hr = hue >> 16, hg = (hue >> 8) & 255, hb = hue & 255, hy = luma(hr, hg, hb), y = luma(r, g, b)*light/256;
    int hi = hr > hg ? hr : hg, lo = hr < hg ? hr : hg;
    if (hb > hi) hi = hb;
    if (hb < lo) lo = hb;
    if (y < 20) chroma = chroma*y/20;                       /* Schwarz bleibt schwarz */
    return (uint32_t)(limit(y + (hr-hy)*chroma/(hi-lo)) << 16 | limit(y + (hg-hy)*chroma/(hi-lo)) << 8 |
                      limit(y + (hb-hy)*chroma/(hi-lo)));
}

uint32_t theme_surface(uint32_t rgb)
{
    if (!current) return rgb;
    const int r = (rgb >> 16) & 255, g = (rgb >> 8) & 255, b = rgb & 255;
    return shift(r, g, b, (r-b)*themes[current].gain/256 + themes[current].base, 222);     /* die Vorlagen sind etwas dunkler */
}

/* Nur warme Flaechen, Linien und Texte wechseln. Gold, Kupfer, Weiss und Spielfarben bleiben. */
uint32_t theme_tint(uint32_t rgba)
{
    if (!current) return rgba;
    const int r = rgba >> 24, g = (rgba >> 16) & 255, b = (rgba >> 8) & 255, chroma = r-b;
    if ((rgba & 0xFFFFFF00u) == (THEME_FOCUS & 0xFFFFFF00u)) return (themes[current].focus & 0xFFFFFF00u) | (rgba & 255);
    if (r < g || g < b || !chroma) return rgba;
    if (r < 0x90) return chroma*100 > r*52 ? rgba : theme_surface(rgba >> 8) << 8 | (rgba & 255);
    if (chroma*100 > r*36) return rgba;
    return shift(r, g, b, chroma*100 < r*22 ? chroma*3/10 : chroma*13/10, 256) << 8 | (rgba & 255);
}
