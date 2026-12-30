/*
 * ui.c - Software-Renderer fuer JuiceBox (Ausgabe: video.c).
 *
 * Ablauf pro Frame:
 *   - Zeichnen in einen normalen (cachebaren) Backbuffer 1920x1080 im RAM
 *   - video.c kopiert ihn gekachelt in den Bildspeicher und wartet auf den Flip
 *
 * Logisches Layout 1280x720, gerendert wird mit Faktor 1.5.
 * Pixel im Speicher: 0xAARRGGBB.
 * Text wird pro (String, Groesse) als Alpha-Maske gecacht, Formen/Icons pro
 * (Form, Pixelgroesse), Cover werden einmal auf Zielgroesse skaliert.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <stdbool.h>
#include <math.h>
#include <emmintrin.h>
#include <pthread.h>

#include <ps5.h>

#define STB_IMAGE_IMPLEMENTATION
#define STB_IMAGE_STATIC
#define STBI_NO_THREAD_LOCALS   /* PS5-App ohne TLS-Hilfsfunktionen */
#define STBI_NO_FAILURE_STRINGS /* sonst schreiben drei Cover-Threads in dieselbe Variable */
#define STBI_ONLY_JPEG
#define STBI_ONLY_PNG
#define STBI_MAX_DIMENSIONS 4096   /* fremde Bilder: keine Riesenmasse annehmen */
#include <stb/stb_image.h>

#define STB_TRUETYPE_IMPLEMENTATION
#define STBTT_STATIC
#include <stb/stb_truetype.h>

#include "ui.h"
#include "video.h"
#include "ambient_config.h"
#include "chat.h"
#include "now_playing.h"
#include "level.h"
#include "theme.h"
#include "log.h"
#include "i18n.h"

#define SCREEN_W      VIDEO_W
#define SCREEN_H      VIDEO_H
#define RENDER_SCALE  1.5f                  /* 1920 / 1280 */
#ifdef KZ_PREVIEW
#define ASSET_ROOT    "assets/"
#else
#define ASSET_ROOT    JB_APP_DIR "/assets/"
#endif
#define FONT_PATH     ASSET_ROOT "fonts/figtree-400.ttf"
#define LOGO_PATH     ASSET_ROOT "images/logo.png"
#define WELCOME_PATH  ASSET_ROOT "images/welcome-portrait.png"

#define FB_SIZE           ((size_t)SCREEN_W * SCREEN_H * 4)

#define TEXT_CACHE_SIZE   384
#define SHAPE_CACHE_SIZE  128
#define SHAPE_CIRCLE      100
#define SHAPE_GLOW        101

/* ------------------------------------------------------------------ */
/* Zustand                                                             */
/* ------------------------------------------------------------------ */

static uint32_t          *s_back = NULL;
static uint32_t          *s_bg = NULL;      /* Hintergrundbild in Bildschirmaufloesung */
static UiTexture          s_logo;            /* rundes Emblem fuer die Sidebar */
static UiTexture          s_welcome;
static unsigned           s_frame = 0;

static stbtt_fontinfo s_font;
static stbtt_fontinfo s_display;
static stbtt_fontinfo s_medium;
static unsigned char *s_font_data = NULL;
static unsigned char *s_display_data = NULL;
static unsigned char *s_medium_data = NULL;
/* Montserrat fuer Zeichen, die Figtree nicht hat (Russisch): normal, mittel, halbfett. */
static stbtt_fontinfo s_more[3];
static unsigned char *s_more_data[3];
static int s_wordmark_mode;
static int            s_font_ok = 0;

typedef struct {
    uint8_t *a;      /* Alpha-Maske */
    int      w, h;
} Mask;

typedef struct {
    uint64_t key;
    Mask     m;
    unsigned last_used;
} TextEntry;
static TextEntry s_text[TEXT_CACHE_SIZE];
#define TEXT_BITMAP_CAPACITY 65536
static uint8_t s_text_bitmaps[TEXT_CACHE_SIZE][TEXT_BITMAP_CAPACITY];

typedef struct {
    int  kind;
    int  size;
    Mask m;
} ShapeEntry;
static ShapeEntry s_shapes[SHAPE_CACHE_SIZE];
static int        s_shape_n = 0;

static inline int to_px(float v) { return (int)lrintf(v * RENDER_SCALE); }

/* ------------------------------------------------------------------ */
/* VideoOut                                                            */
/* ------------------------------------------------------------------ */

static void scale_bilinear(const uint32_t *src, int sw, int sh, uint32_t *dst, int dw, int dh);
static void feather_round(UiTexture *t);

/* Mittel aus vier Farbpunkten: verkleinerte Cover ohne ausgefranste Kanten. */
static inline uint32_t mix4(uint32_t a, uint32_t b, uint32_t c, uint32_t d)
{
    a = (a & b) + (((a ^ b) & 0xFEFEFEFEu) >> 1);
    c = (c & d) + (((c ^ d) & 0xFEFEFEFEu) >> 1);
    return (a & c) + (((a ^ c) & 0xFEFEFEFEu) >> 1);
}

/* Feste Bayer-Phase im Bildraum, damit auch ruhende Flaechen nicht flimmern. */
static const uint8_t bayer[4][4] = {
    {0, 8, 2, 10}, {12, 4, 14, 6}, {3, 11, 1, 9}, {15, 7, 13, 5}
};

static uint32_t s_ambient_rgb = THEME_ACCENT >> 8;   /* nur noch fuer Akzente, die Palette ist fest */
static float smooth01(float t) { t = t < 0 ? 0 : t > 1 ? 1 : t; return t*t*(3 - 2*t); }
#include "ambient.inc"
#include "motion.inc"

void ui_set_ambient(uint32_t rgb, int stars)
{
    s_ambient_rgb = rgb & 0xFFFFFFu;
    s_ambient_stars = stars;
}

uint32_t ui_ambient(void) { return s_ambient_rgb; }

/* Kraeftigste Farbe eines Bildes, auf gleiche Helligkeit gebracht. 0 = farblos. */
uint32_t ui_dominant(const uint32_t *argb_px, int count)
{
    uint64_t r = 0, g = 0, b = 0, n = 0;
    for (int i = 0; argb_px && i < count; i += 1 + count/4000) {
        uint32_t p = argb_px[i];
        int pr = (p >> 16) & 255, pg = (p >> 8) & 255, pb = p & 255;
        int mx = pr > pg ? (pr > pb ? pr : pb) : (pg > pb ? pg : pb);
        int mn = pr < pg ? (pr < pb ? pr : pb) : (pg < pb ? pg : pb);
        uint64_t w = (p >> 24) > 200 && mx > 60 ? (uint64_t)(mx - mn)*(mx - mn) : 0;
        r += pr*w; g += pg*w; b += pb*w; n += w;
    }
    if (!n) return 0;
    int c[3] = {(int)(r/n), (int)(g/n), (int)(b/n)};
    int mx = c[0] > c[1] ? (c[0] > c[2] ? c[0] : c[2]) : (c[1] > c[2] ? c[1] : c[2]);
    int mn = c[0] < c[1] ? (c[0] < c[2] ? c[0] : c[2]) : (c[1] < c[2] ? c[1] : c[2]);
    if (mx - mn < 16) return 0;
    for (int k = 0; k < 3; k++) c[k] = (c[k] - mn*3/4) * 230 / (mx - mn*3/4);
    return (uint32_t)(c[0] << 16 | c[1] << 8 | c[2]);
}

static int read_font(const char *path, stbtt_fontinfo *font, unsigned char **data)
{
    FILE *f = fopen(path, "rb");
    if (!f) { kz_log("[ui] Font fehlt: %s", path); return -1; }
    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (sz <= 0) { fclose(f); return -2; }
    *data = malloc((size_t)sz);
    if (!*data || fread(*data, 1, (size_t)sz, f) != (size_t)sz) {
        fclose(f);
        free(*data);
        *data = NULL;
        return -2;
    }
    fclose(f);
    if (!stbtt_InitFont(font, *data, stbtt_GetFontOffsetForIndex(*data, 0))) {
        free(*data);
        *data = NULL;
        return -3;
    }
    return 0;
}

static int load_font(void)
{
    s_font_ok = read_font(FONT_PATH, &s_font, &s_font_data) == 0;
    if (!s_font_ok) s_font_ok = read_font(ASSET_ROOT "fonts/font.ttf", &s_font, &s_font_data) == 0;
    read_font(ASSET_ROOT "fonts/figtree-500.ttf", &s_medium, &s_medium_data);
    read_font(ASSET_ROOT "fonts/figtree-600.ttf", &s_display, &s_display_data);
    static const char *const more[3] = {ASSET_ROOT "fonts/montserrat-400.ttf", ASSET_ROOT "fonts/montserrat-500.ttf", ASSET_ROOT "fonts/montserrat-600.ttf"};
    for (int i = 0; i < 3; i++) read_font(more[i], &s_more[i], &s_more_data[i]);
    return s_font_ok ? 0 : -1;
}

int ui_init(void)
{
    if (video_open() < 0) return -1;
    s_back = malloc(FB_SIZE);
    if (!s_back) { kz_log("[ui] Backbuffer malloc fehlgeschlagen"); video_close(); return -2; }
    if (load_font() < 0) kz_log("[ui] Font nicht geladen, Text wird nicht angezeigt");
    if (ui_texture_from_file(LOGO_PATH, &s_logo) < 0) kz_log("[ui] Logo fehlt: %s", LOGO_PATH);
    ui_texture_from_file(WELCOME_PATH, &s_welcome);
    load_background();
#ifndef KZ_PREVIEW
    under_start();
#endif
    kz_log("[ui] Init OK");
    return 0;
}

static void mask_free(Mask *m)
{
    free(m->a);
    m->a = NULL;
    m->w = m->h = 0;
}

void ui_shutdown(void)
{
    memset(s_text, 0, sizeof(s_text));
    for (int i = 0; i < s_shape_n; i++) mask_free(&s_shapes[i].m);
    s_shape_n = 0;
    under_stop();
    free(s_back);
    s_back = NULL;
    free(s_bg);
    free(s_next);
    free(s_grid);
    s_bg = s_next = NULL;
    s_grid = NULL;
    ui_texture_free(&s_logo);
    ui_texture_free(&s_welcome);
    video_close();
    free(s_font_data);
    for (int i = 0; i < 3; i++) { free(s_more_data[i]); s_more_data[i] = NULL; }
    free(s_display_data);
    free(s_medium_data);
    s_medium_data = NULL;
    s_font_data = NULL;
    s_display_data = NULL;
    s_font_ok = 0;
}

static inline uint32_t argb(uint32_t rgba) { return 0xFF000000u | (rgba >> 8); }

void ui_begin_frame(uint32_t clear_rgba)
{
    s_frame++;
    if (s_bg) {
        under_frame();
        return;
    }
    uint32_t c = argb(clear_rgba);
    for (size_t i = 0; i < (size_t)SCREEN_W * SCREEN_H; i++) s_back[i] = c;
}

void ui_end_frame(void)
{
    video_present(s_back);
}

/* ------------------------------------------------------------------ */
/* Pixel-Primitive                                                     */
/* ------------------------------------------------------------------ */

static inline uint32_t blend(uint32_t d, uint32_t rgb, unsigned a)
{
    if (a >= 255) return 0xFF000000u | rgb;
    if (a == 0) return d;
    unsigned ia = 255 - a;
    uint32_t rb = (((rgb & 0xFF00FF) * a + (d & 0xFF00FF) * ia) >> 8) & 0xFF00FF;
    uint32_t g  = (((rgb & 0x00FF00) * a + (d & 0x00FF00) * ia) >> 8) & 0x00FF00;
    return 0xFF000000u | rb | g;
}

/* Dasselbe wie blend() fuer vier Bildpunkte nebeneinander, a je Punkt 0..255. */
static inline __m128i blend4(__m128i d, __m128i rgb, __m128i a)
{
    const __m128i zero = _mm_setzero_si128(), full = _mm_set1_epi16(255), top = _mm_set1_epi32((int)0xFF000000u);
    const __m128i pair = _mm_or_si128(a, _mm_slli_epi32(a, 16));
    const __m128i al = _mm_unpacklo_epi32(pair, pair), ah = _mm_unpackhi_epi32(pair, pair);
    const __m128i lo = _mm_add_epi16(_mm_mullo_epi16(_mm_unpacklo_epi8(rgb, zero), al), _mm_mullo_epi16(_mm_unpacklo_epi8(d, zero), _mm_sub_epi16(full, al)));
    const __m128i hi = _mm_add_epi16(_mm_mullo_epi16(_mm_unpackhi_epi8(rgb, zero), ah), _mm_mullo_epi16(_mm_unpackhi_epi8(d, zero), _mm_sub_epi16(full, ah)));
    const __m128i solid = _mm_cmpgt_epi32(a, _mm_set1_epi32(254)), none = _mm_cmpeq_epi32(a, zero);
    __m128i out = _mm_packus_epi16(_mm_srli_epi16(lo, 8), _mm_srli_epi16(hi, 8));
    out = _mm_or_si128(_mm_or_si128(_mm_and_si128(solid, rgb), _mm_andnot_si128(solid, out)), top);
    return _mm_or_si128(_mm_and_si128(none, d), _mm_andnot_si128(none, out));
}

/* Opaque background in one pass, without copying the normal wallpaper. */

/* Leichter Shader: oben etwas heller, unten etwas dunkler. */
#define SHADE_TOP     9
#define SHADE_BOTTOM  (-7)
#define SHADE_MIN_PX  30   /* kleinere Flaechen (Linien, Balken) bleiben glatt */

static inline uint32_t shade_rgb(uint32_t rgba, int delta)
{
    int r = (int)(rgba >> 24) + delta, g = (int)((rgba >> 16) & 0xFF) + delta, b = (int)((rgba >> 8) & 0xFF) + delta;
    r = r < 0 ? 0 : r > 255 ? 255 : r;
    g = g < 0 ? 0 : g > 255 ? 255 : g;
    b = b < 0 ? 0 : b > 255 ? 255 : b;
    return (uint32_t)(r << 16 | g << 8 | b);
}

/* Verlauf in Sechzehnteln. Nur zwei Farben pro Zeile berechnen. */
static inline int shade_level(int row, int h)
{
    return (SHADE_TOP - SHADE_BOTTOM) * 16 * (h-1-row) / (h-1);
}

static void shade_span(int left, int right, int y, int row, int h, uint32_t rgba)
{
    if ((unsigned)y >= SCREEN_H) return;
    int x = left < 0 ? 0 : left;
    if (right > SCREEN_W) right = SCREEN_W;
    if (x >= right) return;
    rgba = theme_tint(rgba);
    int level = shade_level(row, h);
    int delta = SHADE_BOTTOM + level/16 + (row == 0 ? 16 : row == h-1 ? -5 : 0);
    uint32_t lo = shade_rgb(rgba, delta), hi = shade_rgb(rgba, delta+1);
    uint32_t c[4], *dst = s_back + (size_t)y * SCREEN_W;
    unsigned a = rgba & 255;
    for (int i = 0; i < 4; i++)
        c[i] = bayer[y&3][(x+i)&3] < (level&15) ? hi : lo;
    const __m128i four = _mm_loadu_si128((const __m128i *)c), alpha = _mm_set1_epi32((int)a);
    for (; x+3 < right; x += 4) {
        __m128i *at = (__m128i *)(dst + x);
        _mm_storeu_si128(at, blend4(_mm_loadu_si128(at), four, alpha));
    }
    for (int i = 0; x < right; x++, i++) dst[x] = blend(dst[x], c[i], a);
}

static void fill_raw(int x0, int y0, int x1, int y1, uint32_t rgba)
{
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > SCREEN_W) x1 = SCREEN_W;
    if (y1 > SCREEN_H) y1 = SCREEN_H;
    if (x0 >= x1 || y0 >= y1) return;
    unsigned a = rgba & 0xFF;
    uint32_t rgb = rgba >> 8;
    for (int y = y0; y < y1; y++) {
        uint32_t *row = s_back + (size_t)y * SCREEN_W;
        if (a == 255) {
            uint32_t c = 0xFF000000u | rgb;
            for (int x = x0; x < x1; x++) row[x] = c;
        } else {
            for (int x = x0; x < x1; x++) row[x] = blend(row[x], rgb, a);
        }
    }
}

static void fill_px(int x0, int y0, int x1, int y1, uint32_t rgba) { fill_raw(x0, y0, x1, y1, theme_tint(rgba)); }

static void blit_mask(const Mask *m, int dx, int dy, uint32_t rgba)
{
    if (!m || !m->a) return;
    rgba = theme_tint(rgba);
    unsigned ca = rgba & 0xFF;
    uint32_t rgb = rgba >> 8;
    int sx0 = 0, sy0 = 0, w = m->w, h = m->h;
    if (dx < 0) { sx0 = -dx; w += dx; dx = 0; }
    if (dy < 0) { sy0 = -dy; h += dy; dy = 0; }
    if (dx + w > SCREEN_W) w = SCREEN_W - dx;
    if (dy + h > SCREEN_H) h = SCREEN_H - dy;
    if (w <= 0 || h <= 0) return;

    for (int y = 0; y < h; y++) {
        const uint8_t *src = m->a + (size_t)(sy0 + y) * m->w + sx0;
        uint32_t *dst = s_back + (size_t)(dy + y) * SCREEN_W + dx;
        int x = 0;
        for (; x+3 < w; x += 4) {
            int four;
            memcpy(&four, src + x, 4);
            if (!four) continue;
            __m128i a = _mm_cvtsi32_si128(four), *at = (__m128i *)(dst + x);
            a = _mm_unpacklo_epi16(_mm_unpacklo_epi8(a, _mm_setzero_si128()), _mm_setzero_si128());
            if (ca != 255) {                                /* genau a * ca / 255 */
                a = _mm_mullo_epi16(a, _mm_set1_epi32((int)ca));
                a = _mm_srli_epi32(_mm_add_epi32(_mm_add_epi32(a, _mm_set1_epi32(1)), _mm_srli_epi32(a, 8)), 8);
            }
            _mm_storeu_si128(at, blend4(_mm_loadu_si128(at), _mm_set1_epi32((int)rgb), a));
        }
        for (; x < w; x++) {
            unsigned a = src[x];
            if (!a) continue;
            if (ca != 255) a = a * ca / 255;
            dst[x] = blend(dst[x], rgb, a);
        }
    }
}

void ui_rect(float x, float y, float w, float h, uint32_t rgba)
{
    if (w <= 0 || h <= 0) return;
    int x0 = to_px(x), y0 = to_px(y);
    int x1 = to_px(x + w), y1 = to_px(y + h);
    if (x1 == x0) x1 = x0 + 1;
    if (y1 == y0) y1 = y0 + 1;
    if (y1 - y0 < SHADE_MIN_PX * 2 || x1 - x0 < SHADE_MIN_PX * 4 || (rgba & 0xFF) < 0x40) {
        fill_px(x0, y0, x1, y1, rgba);
        return;
    }
    for (int row = y0; row < y1; row++)
        shade_span(x0, x1, row, row - y0, y1 - y0, rgba);
}

/* Nur der sichtbare Streifen unter der Karte, mit auslaufenden Enden. */
static void shadow_px(int x0, int x1, int bottom, int rad)
{
    for (int i = 0; i < 12; i++) {
        int inset = rad/2 + i;
        unsigned a = (12-i)*(12-i)*48/144;
        fill_px(x0+inset, bottom+i, x1-inset, bottom+i+1, THEME_SHADOW | a);
    }
}

/* Abgerundetes Rechteck in Pixeln, Ecken antialiased. */
static void fill_round_px(int x0, int y0, int x1, int y1, int rad, uint32_t rgba)
{
    int w = x1 - x0, h = y1 - y0;
    if (w <= 0 || h <= 0) return;
    if (rad * 2 > w) rad = w / 2;
    if (rad * 2 > h) rad = h / 2;
    int shaded = h >= SHADE_MIN_PX && w >= SHADE_MIN_PX && (rgba & 0xFF) >= 0x40;
    if (rad <= 0 && !shaded) { fill_px(x0, y0, x1, y1, rgba); return; }
    if (rad < 0) rad = 0;
    if (w >= 144 && h >= 90 && (rgba & 255) >= 160)
        shadow_px(x0, x1, y1, rad);

    /* Mittelteil ohne Ecken, zeilenweise */
    for (int y = 0; y < h; y++) {
        int corner = y < rad || y >= h - rad;
        int inset = corner ? rad : 0;
        if (shaded) shade_span(x0+inset, x1-inset, y0+y, y, h, rgba);
        else fill_px(x0+inset, y0+y, x1-inset, y0+y+1, rgba);
    }

    rgba = theme_tint(rgba);
    unsigned ca = rgba & 0xFF;
    for (int cy = 0; cy < rad; cy++) {
        for (int cx = 0; cx < rad; cx++) {
            float dx = rad - (cx + 0.5f), dy = rad - (cy + 0.5f);
            float d = sqrtf(dx * dx + dy * dy);
            float cov = rad + 0.5f - d;
            if (cov <= 0) continue;
            if (cov > 1) cov = 1;
            unsigned a = (unsigned)(cov * ca);
            int px[4] = { x0 + cx, x1 - 1 - cx, x0 + cx, x1 - 1 - cx };
            int py[4] = { y0 + cy, y0 + cy, y1 - 1 - cy, y1 - 1 - cy };
            for (int k = 0; k < 4; k++) {
                if (px[k] < 0 || px[k] >= SCREEN_W || py[k] < 0 || py[k] >= SCREEN_H) continue;
                uint32_t rgb = rgba >> 8;
                if (shaded) {
                    int level = shade_level(py[k] - y0, h);
                    int delta = SHADE_BOTTOM + level/16 + (bayer[py[k]&3][px[k]&3] < (level&15));
                    float rim = d - (rad - 1.5f);
                    if (rim > 0) delta += (int)((k < 2 ? 16 : -5) * fminf(rim, 1) * dy/rad);
                    rgb = shade_rgb(rgba, delta);
                }
                uint32_t *d32 = &s_back[(size_t)py[k] * SCREEN_W + px[k]];
                *d32 = blend(*d32, rgb, a);
            }
        }
    }
}

void ui_round_rect(float x, float y, float w, float h, float r, uint32_t rgba)
{
    if (w <= 0 || h <= 0) return;
    fill_round_px(to_px(x), to_px(y), to_px(x + w), to_px(y + h), to_px(r), rgba);
    if (rgba == THEME_CARD_SEL && w >= 60 && h >= 28 && h <= 64)
        fill_round_px(to_px(x + 3), to_px(y + h * 0.2f), to_px(x + 6), to_px(y + h * 0.8f), to_px(1.5f), THEME_ACCENT);
}

/* Rahmen: Ring zwischen aeusserem und innerem abgerundetem Rechteck */
static void round_outline(float x, float y, float w, float h, float r, float t, uint32_t rgba);

void ui_round_outline(float x, float y, float w, float h, float r, float t, uint32_t rgba)
{
    if (rgba == THEME_FOCUS) { /* aeusserer Schein um den Fokus */
        round_outline(x - 2, y - 2, w + 4, h + 4, r + 2, 2, (rgba & 0xFFFFFF00u) | 0x38u);
        round_outline(x - 4, y - 4, w + 8, h + 8, r + 4, 2, (rgba & 0xFFFFFF00u) | 0x16u);
    }
    round_outline(x, y, w, h, r, t, rgba);
}

static void round_outline(float x, float y, float w, float h, float r, float t, uint32_t rgba)
{
    int x0 = to_px(x), y0 = to_px(y), x1 = to_px(x + w), y1 = to_px(y + h);
    int rad = to_px(r), th = to_px(t);
    if (th < 1) th = 1;
    if (x1 - x0 <= 2 * th || y1 - y0 <= 2 * th) return;
    if (rad * 2 > x1 - x0) rad = (x1 - x0) / 2;
    if (rad * 2 > y1 - y0) rad = (y1 - y0) / 2;
    rgba = theme_tint(rgba);
    unsigned ca = rgba & 0xFF;
    uint32_t rgb = rgba >> 8;
    float ri = (float)(rad - th);

    /* gerade Kanten */
    fill_px(x0 + rad, y0, x1 - rad, y0 + th, rgba);
    fill_px(x0 + rad, y1 - th, x1 - rad, y1, rgba);
    fill_px(x0, y0 + rad, x0 + th, y1 - rad, rgba);
    fill_px(x1 - th, y0 + rad, x1, y1 - rad, rgba);

    for (int cy = 0; cy < rad; cy++) {
        for (int cx = 0; cx < rad; cx++) {
            float dx = rad - (cx + 0.5f), dy = rad - (cy + 0.5f);
            float d = sqrtf(dx * dx + dy * dy);
            float outer = rad + 0.5f - d;
            float inner = d - (ri - 0.5f);
            float cov = outer < inner ? outer : inner;
            if (cov <= 0) continue;
            if (cov > 1) cov = 1;
            unsigned a = (unsigned)(cov * ca);
            int px[4] = { x0 + cx, x1 - 1 - cx, x0 + cx, x1 - 1 - cx };
            int py[4] = { y0 + cy, y0 + cy, y1 - 1 - cy, y1 - 1 - cy };
            for (int k = 0; k < 4; k++) {
                if (px[k] < 0 || px[k] >= SCREEN_W || py[k] < 0 || py[k] >= SCREEN_H) continue;
                uint32_t *d32 = &s_back[(size_t)py[k] * SCREEN_W + px[k]];
                *d32 = blend(*d32, rgb, a);
            }
        }
    }
}

void ui_design_swatch(int design, float x, float y, float w, float h)
{
    const int was = theme_get();
    theme_set(design);
    ui_round_rect(x, y, w, h, 7, 0x5A4933FFu);
    ui_round_rect(x+5, y+5, w-10, h-16, 4, 0x1B1612FFu);
    ui_round_rect(x+5, y+h-7, (w-10)*.6f, 3, 1.5f, theme_bar(0));
    ui_round_rect(x+5+(w-10)*.6f, y+h-7, (w-10)*.4f, 3, 1.5f, theme_bar(1));
    theme_set(was);
}

void ui_panel(float x, float y, float w, float h)
{
    ui_round_rect(x, y, w, h, UI_RADIUS, THEME_PANEL);
    ui_round_outline(x, y, w, h, UI_RADIUS, 0.67f, 0xFFFFFF04u);
}

void ui_rect_outline(float x, float y, float w, float h, float t, uint32_t rgba)
{
    ui_rect(x, y, w, t, rgba);
    ui_rect(x, y + h - t, w, t, rgba);
    ui_rect(x, y + t, t, h - 2 * t, rgba);
    ui_rect(x + w - t, y + t, t, h - 2 * t, rgba);
}

/* ------------------------------------------------------------------ */
/* Texturen (Cover)                                                    */
/* ------------------------------------------------------------------ */

/* Bilinear auf dw x dh skalieren (einmalig, Ergebnis wird im UiTexture gecacht). */
static void scale_bilinear(const uint32_t *src, int sw, int sh, uint32_t *dst, int dw, int dh)
{
    for (int y = 0; y < dh; y++) {
        float fy = ((y + 0.5f) * sh / dh) - 0.5f;
        if (fy < 0) fy = 0;
        int y0 = (int)fy, y1 = y0 + 1 < sh ? y0 + 1 : y0;
        unsigned wy = (unsigned)((fy - y0) * 256);
        for (int x = 0; x < dw; x++) {
            float fx = ((x + 0.5f) * sw / dw) - 0.5f;
            if (fx < 0) fx = 0;
            int x0 = (int)fx, x1 = x0 + 1 < sw ? x0 + 1 : x0;
            unsigned wx = (unsigned)((fx - x0) * 256);
            uint32_t p00 = src[y0 * sw + x0], p01 = src[y0 * sw + x1];
            uint32_t p10 = src[y1 * sw + x0], p11 = src[y1 * sw + x1];
            uint32_t out = 0;
            for (int sh_ = 0; sh_ < 32; sh_ += 8) {
                unsigned c00 = (p00 >> sh_) & 0xFF, c01 = (p01 >> sh_) & 0xFF;
                unsigned c10 = (p10 >> sh_) & 0xFF, c11 = (p11 >> sh_) & 0xFF;
                unsigned top = c00 * (256 - wx) + c01 * wx;
                unsigned bot = c10 * (256 - wx) + c11 * wx;
                unsigned c = (top * (256 - wy) + bot * wy) >> 16;
                out |= (c & 0xFF) << sh_;
            }
            dst[y * dw + x] = out;
        }
    }
}

/* Small cover palette plus vignette. Only the transition blends full-size layers. */
void ui_radio_backdrop(const UiTexture *cover, float x, float y, float w, float h, float fade)
{
    enum { W = 1536, H = 440, N = 48 };
    static uint32_t layers[2][H][W], sample[N][N];
    static const uint32_t *source;
    static uint32_t fingerprint;
    static int front, ready, pxw, pxh, design;
    int dw = to_px(w), dh = to_px(h), dx = to_px(x), dy = to_px(y);
    if (dw > W || dh > H || dw <= 0 || dh <= 0 || dx < 0 || dy < 0 ||
        dx+dw > SCREEN_W || dy+dh > SCREEN_H) return;
    const uint32_t *pixels = cover ? cover->px : NULL;
    uint32_t signature = pixels ? pixels[(cover->h/2)*cover->w+cover->w/2] : 0;
    if (design != theme_get()) { design = theme_get(); ready = 0; }
    if (!ready || source != pixels || signature != fingerprint || dw != pxw || dh != pxh) {
        front ^= 1;
        for (int j = 0; j < N; j++) for (int i = 0; i < N; i++) {
            unsigned r = 0, g = 0, b = 0;
            if (pixels) for (int v = 0; v < 4; v++) for (int u = 0; u < 4; u++) {
                int sy = ((j*4+v)*cover->h)/(N*4);
                int sx = ((i*4+u)*cover->w)/(N*4);
                uint32_t pixel = pixels[sy*cover->w+sx];
                r += (pixel >> 16)&255; g += (pixel >> 8)&255; b += pixel&255;
            }
            sample[j][i] = 0xff000000|(r/16<<16)|(g/16<<8)|(b/16);
        }
        scale_bilinear(&sample[0][0], N, N, &layers[front][0][0], dw, dh);
        uint32_t *layer = &layers[front][0][0];
        for (int j = 0; j < dh; j++) for (int i = 0; i < dw; i++) {
            float u = 2.f*i/dw-1, v = 2.f*j/dh-1;
            unsigned alpha = (unsigned)(42-8*(u*u+v*v));
            layer[j*dw+i] = blend(0xff000000|theme_surface(0x1f1813), layer[j*dw+i]&0xffffff, alpha);
        }
        if (!ready || dw != pxw || dh != pxh)
            memcpy(layers[front^1], layers[front], dw*dh*sizeof(uint32_t));
        ready = 1;
        pxw = dw; pxh = dh;
        source = pixels;
        fingerprint = signature;
    }
    unsigned alpha = (unsigned)(255*fade);
    const uint32_t *next = &layers[front][0][0], *previous = &layers[front^1][0][0];
    for (int j = 0; j < dh; j++) {
        uint32_t *dst = s_back+(dy+j)*SCREEN_W+dx;
        const float up = 15 - fminf(j+.5f, dh-j-.5f);              /* runde Ecken wie die Karte */
        const int in = up > 0 ? (int)(15 - sqrtf(225-up*up) + .5f) : 0;
        if (alpha >= 255) memcpy(dst+in, next+j*dw+in, (size_t)(dw-2*in)*sizeof(*next));
        else for (int i = in; i < dw-in; i++)
            dst[i] = blend(previous[j*dw+i], next[j*dw+i]&0xffffff, alpha);
    }
}

/* Scale the complete labeled badge, including the lettering from emoji.c.
 * The native 74 px drawing fits inside the card. Restore its footprint first. */
void ui_extras_badge(int level, float x, float y)
{
    enum { N = 111, D = 72 };
    static uint32_t saved[N][N], badge[N][N], small[D][D];
    int dx = to_px(x), dy = to_px(y);
    if (dx < 0 || dy < 0 || dx+N > SCREEN_W || dy+N > SCREEN_H) return;
    uint32_t *p = s_back + dy*SCREEN_W+dx;
    for (int j = 0; j < N; j++) memcpy(saved[j], p+j*SCREEN_W, sizeof(saved[j]));
    /* Sample the destination gradient at badge scale, so its transparent
     * margins do not shrink a darker 74 px patch into the 48 px slot. */
    for (int j = 0; j < N; j++)
        for (int i = 0; i < N; i++) p[j*SCREEN_W+i] = saved[j*D/N][i*D/N];
    badge_labeled(level, x, y);
    for (int j = 0; j < N; j++) {
        memcpy(badge[j], p+j*SCREEN_W, sizeof(badge[j]));
        memcpy(p+j*SCREEN_W, saved[j], sizeof(saved[j]));
    }
    scale_bilinear(&badge[0][0], N, N, &small[0][0], D, D);
    for (int j = 0; j < D; j++) memcpy(p+j*SCREEN_W, small[j], sizeof(small[j]));
}

/* The tile owns its last bilinear scale, including when it changes slots. */
void ui_album_cover(UiTexture *t, float x, float y, float size, float opacity)
{
    int side = to_px(size);
    if (!t || !t->px || side <= 0 || side > SCREEN_H) return;
    if (side != t->sw) {
        if (side > t->sh) {
            uint32_t *p = realloc(t->scaled, (size_t)side*side*sizeof(*p));
            if (!p) { ui_texture(t, x, y, size, size, opacity); return; }
            t->scaled = p;
            t->sh = side; /* allocated capacity */
        }
        scale_bilinear(t->px, t->w, t->h, t->scaled, side, side);
        t->sw = side;
    }
    int dx = to_px(x), dy = to_px(y);
    int left = dx < 0 ? -dx : 0, right = dx+side > SCREEN_W ? SCREEN_W-dx : side;
    unsigned op = (unsigned)(opacity*255+.5f);
    for (int row = 0; row < side; row++) {
        if (dy+row < 0 || dy+row >= SCREEN_H) continue;
        const uint32_t *src = t->scaled + row*side;
        uint32_t *dst = s_back + (dy+row)*SCREEN_W;
        for (int i = left; i < right; i++)
            dst[dx+i] = blend(dst[dx+i], src[i] & 0xFFFFFF, (src[i] >> 24)*op/255);
    }
}

void ui_texture(const UiTexture *t, float x, float y, float w, float h, float opacity)
{
    if (!t || !t->px) return;
    int dw = to_px(w), dh = to_px(h);
    if (dw <= 0 || dh <= 0) return;
    int dx = to_px(x), dy = to_px(y);
    int left = dx < 0 ? 0 : dx, right = dx + dw < SCREEN_W ? dx + dw : SCREEN_W;
    int top = dy < 0 ? 0 : dy, bottom = dy + dh < SCREEN_H ? dy + dh : SCREEN_H;
    if (right <= left || bottom <= top) return;
    int samples[SCREEN_W];
    for (int i = left; i < right; i++) samples[i] = (i - dx) * t->w / dw;
    unsigned op = (unsigned)(opacity * 255.0f + 0.5f);
    for (int py = top; py < bottom; py++) {
        const uint32_t *src = t->px + (size_t)((py - dy) * t->h / dh) * t->w;
        uint32_t *dst = s_back + (size_t)py * SCREEN_W;
        for (int px = left; px < right; px++) {
            uint32_t sample = src[samples[px]];
            unsigned alpha = (sample >> 24) * op / 255;
            dst[px] = alpha == 255 ? sample : blend(dst[px], sample & 0xFFFFFF, alpha);
        }
    }
}

/* Flaechenmittel mit vormultiplizierter Deckkraft, damit keine Raender entstehen. */
int ui_texture_shrink(const UiTexture *m, int w, int h, UiTexture *out)
{
    memset(out, 0, sizeof(*out));
    uint32_t *px = m->px && w > 0 && h > 0 ? malloc((size_t)w*h*4) : NULL;
    if (!px) return -1;
    for (int y = 0; y < h; y++) {
        int y0 = y*m->h/h, y1 = (y+1)*m->h/h;
        if (y1 <= y0) y1 = y0 + 1;
        for (int x = 0; x < w; x++) {
            int x0 = x*m->w/w, x1 = (x+1)*m->w/w;
            if (x1 <= x0) x1 = x0 + 1;
            uint64_t a = 0, r = 0, g = 0, b = 0, n = (uint64_t)(x1-x0)*(y1-y0);
            for (int sy = y0; sy < y1; sy++)
                for (int sx = x0; sx < x1; sx++) {
                    uint32_t p = m->px[(size_t)sy*m->w + sx];
                    unsigned pa = p >> 24;
                    a += pa; r += ((p>>16)&255)*pa; g += ((p>>8)&255)*pa; b += (p&255)*pa;
                }
            px[y*w + x] = a ? (uint32_t)((a/n) << 24 | (r/a) << 16 | (g/a) << 8 | (b/a)) : 0;
        }
    }
    out->px = px;
    out->w = w;
    out->h = h;
    return 0;
}

int ui_emblem_load(const char *file, int size, Emblem *out)
{
    UiTexture m, small;
    if (ui_texture_from_file(file, &m) < 0) return 0;
    int ok = ui_texture_shrink(&m, size, size, &small) == 0;
    ui_texture_free(&m);
    if (!ok) return 0;
    if (!emblem_build(out, small.px, size, size)) { free(small.px); out->base = NULL; return 0; }
    return 1;
}

void ui_emblem(const Emblem *e, float x, float y, float seconds)
{
    if (e && e->base) emblem_compose(e, s_back, SCREEN_W, SCREEN_H, to_px(x), to_px(y), seconds);
}

void ui_emblem_dim(const Emblem *e, float x, float y, float opacity)
{
    if (!e || !e->base) return;
    UiTexture t = {.px = e->base, .w = e->w, .h = e->h};
    ui_texture(&t, x, y, e->w/RENDER_SCALE, e->h/RENDER_SCALE, opacity);
}

/* Bilinear mit vormultiplizierter Deckkraft, Rand geklemmt. Nur fuer den Aufstiegs-Stoss. */
void ui_emblem_scaled(const Emblem *e, float x, float y, float size)
{
    if (!e || !e->base) return;
    int d = to_px(size), ox = to_px(x), oy = to_px(y);
    if (d <= 0) return;
    for (int j = 0; j < d; j++) {
        int py = oy + j;
        if (py < 0 || py >= SCREEN_H) continue;
        float fy = (j + .5f)*e->h/d - .5f;
        if (fy < 0) fy = 0;
        int y0 = (int)fy, y1 = y0 + 1 < e->h ? y0 + 1 : y0;
        float wy = fy - y0;
        for (int i = 0; i < d; i++) {
            int px = ox + i;
            if (px < 0 || px >= SCREEN_W) continue;
            float fx = (i + .5f)*e->w/d - .5f;
            if (fx < 0) fx = 0;
            int x0 = (int)fx, x1 = x0 + 1 < e->w ? x0 + 1 : x0;
            float wx = fx - x0;
            uint32_t p[4] = {e->base[y0*e->w + x0], e->base[y0*e->w + x1], e->base[y1*e->w + x0], e->base[y1*e->w + x1]};
            float w[4] = {(1-wx)*(1-wy), wx*(1-wy), (1-wx)*wy, wx*wy};
            float a = 0, r = 0, g = 0, bl = 0;
            for (int k = 0; k < 4; k++) {
                float pa = (p[k] >> 24)*w[k];
                a += pa; r += ((p[k]>>16)&255)*pa; g += ((p[k]>>8)&255)*pa; bl += (p[k]&255)*pa;
            }
            if (a < 1) continue;
            uint32_t rgb = (uint32_t)(r/a) << 16 | (uint32_t)(g/a) << 8 | (uint32_t)(bl/a);
            uint32_t *out = s_back + (size_t)py*SCREEN_W + px;
            *out = blend(*out, rgb, (unsigned)(a > 255 ? 255 : a));
        }
    }
}

int ui_texture_from_rgba(const unsigned char *rgba, int w, int h, UiTexture *out)
{
    if (!rgba || w <= 0 || h <= 0 || !out) return -1;
    memset(out, 0, sizeof(*out));
    out->px = malloc((size_t)w * h * 4);
    if (!out->px) return -1;
    for (int i = 0; i < w * h; i++) {
        const unsigned char *p = rgba + (size_t)i * 4;
        out->px[i] = ((uint32_t)p[3] << 24) | ((uint32_t)p[0] << 16) | ((uint32_t)p[1] << 8) | p[2];
    }
    out->w = w;
    out->h = h;
    return 0;
}

int ui_texture_from_file(const char *file, UiTexture *out)
{
    int w, h, n;
    unsigned char *px = stbi_load(file, &w, &h, &n, 4);
    if (!px) return -1;
    int r = ui_texture_from_rgba(px, w, h, out);
    stbi_image_free(px);
    return r;
}

enum { COVER_SIDE = 512 };              /* groesste Kante eines Covers im Speicher */

static int shrink_cover_file(const char *file, UiTexture *out)
{
    int w, h;
    if (ui_texture_from_file(file, out) < 0) return -1;
    while (out->w >= 2 * COVER_SIDE && out->h >= 2 * COVER_SIDE) {     /* halbieren: glatter als ein grosser Sprung */
        const int half = out->w / 2, rows = out->h / 2;
        for (int y = 0; y < rows; y++) {
            const uint32_t *a = out->px + (size_t)2 * y * out->w, *b = a + out->w;
            for (int x = 0; x < half; x++) out->px[(size_t)y * half + x] = mix4(a[2 * x], a[2 * x + 1], b[2 * x], b[2 * x + 1]);
        }
        out->w = half;
        out->h = rows;
    }
    if (out->w <= COVER_SIDE && out->h <= COVER_SIDE) {
        uint32_t *fit = realloc(out->px, (size_t)out->w * out->h * sizeof(*fit));     /* Rest des grossen Bildes freigeben */
        if (fit) out->px = fit;
        return 0;
    }
    int largest = out->w > out->h ? out->w : out->h;
    w = (out->w * COVER_SIDE + largest - 1) / largest;
    h = (out->h * COVER_SIDE + largest - 1) / largest;
    uint32_t *smaller = malloc((size_t)w * h * sizeof(*smaller));
    if (!smaller) { ui_texture_free(out); return -1; }
    scale_bilinear(out->px, out->w, out->h, smaller, w, h);
    ui_texture_free(out);
    out->px = smaller;
    out->w = w;
    out->h = h;
    return 0;
}

int ui_texture_from_cover_file(const char *file, UiTexture *out)
{
    /* Ein 4096er-Cover braucht beim Lesen kurz 128 MB. Drei davon zugleich sprengen die 448 MB der App. */
    static pthread_mutex_t large = PTHREAD_MUTEX_INITIALIZER;
    int w, h, channels;
    if (!stbi_info(file, &w, &h, &channels) || w > 4096 || h > 4096)
        return -1;
    int alone = (size_t)w * h > 1024 * 1024;
    if (alone) pthread_mutex_lock(&large);
    int rc = shrink_cover_file(file, out);
    if (alone) pthread_mutex_unlock(&large);
    return rc;
}

int ui_texture_from_cover_bytes(const unsigned char *bytes, int length, UiTexture *out)
{
    int w, h, n;
    if (!stbi_info_from_memory(bytes, length, &w, &h, &n) || w > 320 || h > 320) return -1;
    unsigned char *pixels = stbi_load_from_memory(bytes, length, &w, &h, &n, 4);
    if (!pixels) return -1;
    int result = ui_texture_from_rgba(pixels, w, h, out);
    stbi_image_free(pixels);
    return result;
}

void ui_texture_free(UiTexture *t)
{
    if (!t) return;
    free(t->px);
    free(t->scaled);
    memset(t, 0, sizeof(*t));
}

/* ------------------------------------------------------------------ */
/* Prozedurale Formen                                                  */
/* ------------------------------------------------------------------ */

static int in_tri(float px, float py, float ax, float ay, float bx, float by, float cx, float cy)
{
    float d1 = (px - bx) * (ay - by) - (ax - bx) * (py - by);
    float d2 = (px - cx) * (by - cy) - (bx - cx) * (py - cy);
    float d3 = (px - ax) * (cy - ay) - (cx - ax) * (py - ay);
    int neg = (d1 < 0) || (d2 < 0) || (d3 < 0);
    int pos = (d1 > 0) || (d2 > 0) || (d3 > 0);
    return !(neg && pos);
}

static int in_box(float px, float py, float x0, float y0, float x1, float y1)
{
    return px >= x0 && px <= x1 && py >= y0 && py <= y1;
}

static int near_seg(float px, float py, float ax, float ay, float bx, float by, float r)
{
    float vx = bx - ax, vy = by - ay;
    float t = ((px - ax) * vx + (py - ay) * vy) / (vx * vx + vy * vy);
    if (t < 0) t = 0;
    if (t > 1) t = 1;
    float dx = ax + vx * t - px, dy = ay + vy * t - py;
    return dx * dx + dy * dy <= r * r;
}

static int shape_hit(int kind, float x, float y)
{
    switch (kind) {
    case SHAPE_GLOW:
        return 0; /* wird in shape_mask gesondert berechnet */
    case SHAPE_CIRCLE:
        return (x - 0.5f) * (x - 0.5f) + (y - 0.5f) * (y - 0.5f) <= 0.25f;
    case UI_ICON_HOME:
        return near_seg(x, y, .12f, .43f, .50f, .13f, .045f) ||
               near_seg(x, y, .50f, .13f, .88f, .43f, .045f) ||
               near_seg(x, y, .22f, .40f, .22f, .85f, .045f) ||
               near_seg(x, y, .78f, .40f, .78f, .85f, .045f) ||
               near_seg(x, y, .22f, .85f, .78f, .85f, .045f) ||
               near_seg(x, y, .42f, .85f, .42f, .60f, .04f) || near_seg(x, y, .58f, .85f, .58f, .60f, .04f) ||
               near_seg(x, y, .42f, .60f, .58f, .60f, .04f);
    case UI_ICON_ALBUM: {
        float distance = (x - .5f) * (x - .5f) + (y - .5f) * (y - .5f);
        return (distance >= .145f && distance <= .203f) || (distance <= .034f && distance >= .008f);
    }
    case UI_ICON_FOLDER:
        return near_seg(x, y, .11f, .24f, .42f, .24f, .04f) ||
               near_seg(x, y, .42f, .24f, .54f, .35f, .04f) ||
               near_seg(x, y, .54f, .35f, .89f, .35f, .04f) ||
               near_seg(x, y, .89f, .35f, .89f, .78f, .04f) ||
               near_seg(x, y, .89f, .78f, .11f, .78f, .04f) ||
               near_seg(x, y, .11f, .24f, .11f, .78f, .04f);
    case UI_ICON_LIST:
        return in_box(x, y, .16f, .19f, .83f, .27f) ||
               in_box(x, y, .16f, .46f, .83f, .54f) ||
               in_box(x, y, .16f, .73f, .70f, .81f);
    case UI_ICON_SEARCH: {
        float distance = (x - .40f) * (x - .40f) + (y - .40f) * (y - .40f);
        return (distance >= .061f && distance <= .112f) ||
               near_seg(x, y, .64f, .64f, .88f, .88f, .042f);
    }
    case UI_ICON_QUIZ: case UI_ICON_LEVEL:
    case UI_ICON_SLEEVES: case UI_ICON_PARTY: case UI_ICON_CHAT: {
        /* Paths on a 24-unit grid. Zero separates strokes. */
        static const unsigned char paths[][48] = {
            {3,14,3,10,5,6,9,3,15,3,19,6,21,10,21,14,0, 3,13,7,13,7,20,4,20,3,18,3,13,0, 21,13,17,13,17,20,20,20,21,18,21,13},
            {12,2,15,9,22,10,17,15,18,22,12,18,6,22,7,15,2,10,9,9,12,2},
            {3,8,17,8,17,22,3,22,3,8,0, 7,4,21,4,21,18,0, 3,18,8,13,12,17,14,15,17,18},
            {3,3,21,3,20,9,17,13,12,15,7,13,4,9,3,3,0, 12,15,12,22,0, 7,22,17,22,0, 3,6,1,6,2,10,6,12,0, 21,6,23,6,22,10,18,12},
            {5,3,19,3,22,6,22,15,19,18,11,18,5,22,5,18,2,15,2,6,5,3,0, 7,9,17,9,0, 7,13,13,13}
        };
        const unsigned char *p = paths[kind-UI_ICON_QUIZ];
        float radius = .76f;
        for (int i = 0; i+4 < 48 && p[i]; ) {
            if (near_seg(x*24, y*24, p[i], p[i+1], p[i+2], p[i+3], radius)) return 1;
            i += 2;
            if (!p[i+2]) i += 3;
        }
        return 0;
    }
    case UI_ICON_BOOKS:
        return near_seg(x, y, .16f, .16f, .16f, .84f, .042f) || near_seg(x, y, .38f, .16f, .38f, .84f, .042f) ||
               near_seg(x, y, .60f, .18f, .84f, .82f, .042f);
    case UI_ICON_HEART: {
        float a = (x-.5f)*2.75f, b = (.56f-y)*2.75f+.12f, p = a*a+b*b-1, q = p+.36f, k = a*a*b*b*b;
        return p*p*p <= k && q*q*q > k*.77f;
    }
    case UI_ICON_TRACKER: {
        float a = hypotf(x-.24f, y-.76f), b = hypotf(x-.76f, y-.24f);
        return (a <= .15f && a >= .075f) || (b <= .15f && b >= .075f) ||
               near_seg(x, y, .36f, .56f, .48f, .52f, .04f) || near_seg(x, y, .52f, .48f, .64f, .44f, .04f);
    }
    case UI_ICON_TREND:
        return near_seg(x, y, .08f, .74f, .36f, .46f, .042f) || near_seg(x, y, .36f, .46f, .56f, .62f, .042f) ||
               near_seg(x, y, .56f, .62f, .90f, .26f, .042f) || near_seg(x, y, .66f, .26f, .90f, .26f, .042f) ||
               near_seg(x, y, .90f, .26f, .90f, .50f, .042f);
    case UI_ICON_WAVES: {
        float d = hypotf(x-.5f, y-.5f), side = fabsf(x-.5f);
        return d <= .10f || (side > fabsf(y-.5f)*.95f && ((d >= .23f && d <= .31f) || (d >= .40f && d <= .48f)));
    }
    case UI_ICON_SLIDERS: {
        static const float at[3][2] = {{.22f,.66f},{.50f,.34f},{.78f,.60f}};
        for (int i = 0; i < 3; i++) {
            float d = hypotf(x-at[i][1], y-at[i][0]);
            if ((d <= .115f && d >= .05f) || (d > .115f && near_seg(x, y, .08f, at[i][0], .92f, at[i][0], .038f))) return 1;
        }
        return 0;
    }
    case UI_ICON_CROWN:
        return in_tri(x, y, .10f, .24f, .22f, .72f, .52f, .72f) || in_tri(x, y, .50f, .12f, .24f, .72f, .76f, .72f) ||
               in_tri(x, y, .90f, .24f, .48f, .72f, .78f, .72f) || in_box(x, y, .22f, .78f, .78f, .88f);
    case UI_ICON_CARDS: {
        float a = (x-.38f)*.98f+(y-.5f)*.17f, b = (y-.5f)*.98f-(x-.38f)*.17f;          /* vordere Karte leicht gekippt */
        if (fabsf(a) <= .24f && fabsf(b) <= .36f) return 1;
        return fabsf(a) > .29f && (near_seg(x, y, .60f, .16f, .80f, .22f, .045f) || near_seg(x, y, .80f, .22f, .68f, .76f, .045f) ||
                                   near_seg(x, y, .84f, .32f, .94f, .38f, .04f) || near_seg(x, y, .94f, .38f, .82f, .76f, .04f));
    }
    case UI_ICON_GRID: {
        float a = fabsf(x-.5f)-.23f, b = fabsf(y-.5f)-.23f;
        a = fmaxf(0, fabsf(a)-.12f); b = fmaxf(0, fabsf(b)-.12f);
        return a*a+b*b <= .0036f;
    }
    case UI_ICON_STAR: {
        float a = atan2f(x-.5f, .54f-y), d = hypotf(x-.5f, .54f-y), step = 1.2566371f;
        a = fabsf(a - step*floorf(a/step+.5f));
        return d*(cosf(a)+sinf(a)*1.376f*.72f) <= .47f*(.86f+.14f*cosf(a*5)) && d <= .47f;
    }
    case UI_ICON_SCREEN:
        return near_seg(x, y, .10f, .20f, .90f, .20f, .04f) || near_seg(x, y, .10f, .68f, .90f, .68f, .04f) ||
               near_seg(x, y, .10f, .20f, .10f, .68f, .04f) || near_seg(x, y, .90f, .20f, .90f, .68f, .04f) ||
               near_seg(x, y, .32f, .86f, .68f, .86f, .04f);
    case UI_ICON_DISK:
        return near_seg(x, y, .12f, .30f, .88f, .30f, .04f) || near_seg(x, y, .12f, .72f, .88f, .72f, .04f) ||
               near_seg(x, y, .12f, .30f, .12f, .72f, .04f) || near_seg(x, y, .88f, .30f, .88f, .72f, .04f) ||
               near_seg(x, y, .26f, .51f, .50f, .51f, .04f) || hypotf(x-.72f, y-.51f) <= .06f;
    case UI_ICON_INFO: {
        float d = hypotf(x-.5f, y-.5f);
        return (d >= .36f && d <= .44f) || hypotf(x-.5f, y-.32f) <= .055f || near_seg(x, y, .5f, .47f, .5f, .70f, .045f);
    }
    case UI_ICON_EXTRAS:
        return fabsf(x-.5f)*fabsf(y-.5f) < .024f &&
               fabsf(x-.5f)+fabsf(y-.5f) < .47f;
    case UI_ICON_RADIO:
        return near_seg(x, y, .12f, .40f, .12f, .60f, .04f) ||
               near_seg(x, y, .29f, .23f, .29f, .77f, .04f) ||
               near_seg(x, y, .50f, .12f, .50f, .88f, .04f) ||
               near_seg(x, y, .71f, .23f, .71f, .77f, .04f) ||
               near_seg(x, y, .88f, .40f, .88f, .60f, .04f);
    case UI_ICON_LEFT:
        return near_seg(x, y, .62f, .18f, .34f, .50f, .07f) || near_seg(x, y, .34f, .50f, .62f, .82f, .07f);
    case UI_ICON_RIGHT:
        return near_seg(x, y, .38f, .18f, .66f, .50f, .07f) || near_seg(x, y, .66f, .50f, .38f, .82f, .07f);
    case UI_ICON_KEY_X:
        return near_seg(x, y, .28f, .28f, .72f, .72f, .05f) || near_seg(x, y, .72f, .28f, .28f, .72f, .05f);
    case UI_ICON_KEY_O: {
        float d = (x - .5f) * (x - .5f) + (y - .5f) * (y - .5f);
        return d <= .29f * .29f && d >= .19f * .19f;
    }
    case UI_ICON_KEY_TRIANGLE:
        return near_seg(x, y, .50f, .23f, .76f, .67f, .05f) || near_seg(x, y, .76f, .67f, .24f, .67f, .05f) ||
               near_seg(x, y, .24f, .67f, .50f, .23f, .05f);
    case UI_ICON_KEY_SQUARE:
        return in_box(x, y, .25f, .25f, .75f, .75f) && !in_box(x, y, .35f, .35f, .65f, .65f);
    case UI_ICON_PLAY:
        return in_tri(x, y, 0.28f, 0.15f, 0.28f, 0.85f, 0.85f, 0.5f);
    case UI_ICON_PAUSE:
        return in_box(x, y, 0.24f, 0.17f, 0.42f, 0.83f) || in_box(x, y, 0.58f, 0.17f, 0.76f, 0.83f);
    case UI_ICON_NEXT:
        return in_tri(x, y, 0.18f, 0.2f, 0.18f, 0.8f, 0.66f, 0.5f) || in_box(x, y, 0.68f, 0.2f, 0.8f, 0.8f);
    case UI_ICON_PREV:
        return in_tri(1.0f - x, y, 0.18f, 0.2f, 0.18f, 0.8f, 0.66f, 0.5f) || in_box(1.0f - x, y, 0.68f, 0.2f, 0.8f, 0.8f);
    case UI_ICON_SHUFFLE:                       /* zwei gekreuzte Wege mit Pfeilspitzen */
        for (int k = 0; k < 2; k++, y = 1 - y)
            if (near_seg(x, y, 0.07f, 0.27f, 0.24f, 0.27f, 0.045f) || near_seg(x, y, 0.24f, 0.27f, 0.62f, 0.73f, 0.045f) ||
                near_seg(x, y, 0.62f, 0.73f, 0.92f, 0.73f, 0.045f) || near_seg(x, y, 0.78f, 0.59f, 0.92f, 0.73f, 0.045f) ||
                near_seg(x, y, 0.78f, 0.87f, 0.92f, 0.73f, 0.045f)) return 1;
        return 0;
    case UI_ICON_REPEAT:                        /* zwei Pfeile im Kreis: der zweite ist der erste, halb gedreht */
        for (int k = 0; k < 2; k++, x = 1 - x, y = 1 - y)
            if (near_seg(x, y, 0.08f, 0.52f, 0.12f, 0.38f, 0.045f) || near_seg(x, y, 0.12f, 0.38f, 0.27f, 0.30f, 0.045f) ||
                near_seg(x, y, 0.27f, 0.30f, 0.84f, 0.30f, 0.045f) || near_seg(x, y, 0.70f, 0.16f, 0.84f, 0.30f, 0.045f) ||
                near_seg(x, y, 0.70f, 0.44f, 0.84f, 0.30f, 0.045f)) return 1;
        return 0;
    case UI_ICON_NOTE:
        return ((x - 0.36f) * (x - 0.36f) + (y - 0.72f) * (y - 0.72f) <= 0.022f) ||
               in_box(x, y, 0.45f, 0.18f, 0.53f, 0.72f) ||
               in_box(x, y, 0.45f, 0.18f, 0.76f, 0.29f);
    }
    return 0;
}

static const Mask *shape_mask(int kind, int size)
{
    if (size < 1) size = 1;
    if (size > 512) size = 512;
    for (int i = 0; i < s_shape_n; i++)
        if (s_shapes[i].kind == kind && s_shapes[i].size == size) return &s_shapes[i].m;

    if (s_shape_n == SHAPE_CACHE_SIZE) {
        mask_free(&s_shapes[0].m);
        memmove(s_shapes, s_shapes + 1, sizeof(ShapeEntry) * (SHAPE_CACHE_SIZE - 1));
        s_shape_n--;
    }
    ShapeEntry *e = &s_shapes[s_shape_n];
    e->kind = kind;
    e->size = size;
    e->m.w = e->m.h = size;
    e->m.a = malloc((size_t)size * size);
    if (!e->m.a) return NULL;

    if (kind == SHAPE_GLOW) {
        /* weicher radialer Verlauf: (1 - d)^2 */
        for (int y = 0; y < size; y++)
            for (int x = 0; x < size; x++) {
                float dx = (x + 0.5f) / size - 0.5f, dy = (y + 0.5f) / size - 0.5f;
                float d = sqrtf(dx * dx + dy * dy) * 2.0f;
                float v = d >= 1.0f ? 0.0f : (1.0f - d) * (1.0f - d);
                e->m.a[y * size + x] = (uint8_t)(v * 255.0f);
            }
        s_shape_n++;
        return &e->m;
    }

    const int SS = 4;
    for (int y = 0; y < size; y++)
        for (int x = 0; x < size; x++) {
            int hits = 0;
            for (int sy = 0; sy < SS; sy++)
                for (int sx = 0; sx < SS; sx++)
                    hits += shape_hit(kind, (x + (sx + 0.5f) / SS) / size, (y + (sy + 0.5f) / SS) / size);
            e->m.a[y * size + x] = (uint8_t)(255 * hits / (SS * SS));
        }
    s_shape_n++;
    return &e->m;
}

void ui_circle(float cx, float cy, float r, uint32_t rgba)
{
    int d = to_px(2 * r);
    blit_mask(shape_mask(SHAPE_CIRCLE, d), to_px(cx) - d / 2, to_px(cy) - d / 2, rgba);
}

void ui_glow(float cx, float cy, float r, uint32_t rgba)
{
    /* Gedimmtes Zentrum, kubischer Auslauf mit geordneter Alpha-Rundung. */
    int px = to_px(cx), py = to_px(cy), rad = to_px(r);
    unsigned ca = rgba & 0xFF;
    uint32_t rgb = rgba >> 8;
    if (rad <= 1 || !ca) return;
    int64_t r2 = (int64_t)rad * rad;
    float inv = 1.0f / (float)r2;
    int y0 = py - rad < 0 ? 0 : py - rad, y1 = py + rad > SCREEN_H ? SCREEN_H : py + rad;
    int x0 = px - rad < 0 ? 0 : px - rad, x1 = px + rad > SCREEN_W ? SCREEN_W : px + rad;
    const __m128 scale = _mm_set1_ps(inv), power = _mm_set1_ps(0.78f * ca);
    const __m128i ink = _mm_set1_epi32((int)rgb);
    for (int y = y0; y < y1; y++) {
        uint32_t *row = s_back + (size_t)y * SCREEN_W;
        const int64_t left = r2 - (int64_t)(y - py) * (y - py);
        const int half = left > 0 ? (int)sqrtf((float)left) + 1 : 0;        /* aussen ist nichts zu tun */
        int x = px - half > x0 ? px - half : x0;
        const int end = px + half + 1 < x1 ? px + half + 1 : x1;
        const uint8_t *b = bayer[y&3];
        const __m128 dither = _mm_setr_ps((b[x&3]+0.5f)/16, (b[(x+1)&3]+0.5f)/16, (b[(x+2)&3]+0.5f)/16, (b[(x+3)&3]+0.5f)/16);
        for (; x+3 < end; x += 4) {
            const int64_t n = x - px;
            const __m128i rest = _mm_setr_epi32((int)(left - n*n), (int)(left - (n+1)*(n+1)), (int)(left - (n+2)*(n+2)), (int)(left - (n+3)*(n+3)));
            const __m128 f = _mm_mul_ps(_mm_cvtepi32_ps(rest), scale);
            const __m128i a = _mm_and_si128(_mm_cmpgt_epi32(rest, _mm_setzero_si128()),
                _mm_cvttps_epi32(_mm_add_ps(_mm_mul_ps(_mm_mul_ps(_mm_mul_ps(power, f), f), f), dither)));
            __m128i *at = (__m128i *)(row + x);
            _mm_storeu_si128(at, blend4(_mm_loadu_si128(at), ink, a));
        }
        for (; x < end; x++) {
            const int64_t rest = left - (int64_t)(x - px) * (x - px);
            if (rest <= 0) continue;
            float f = rest * inv;
            unsigned a = (unsigned)(0.78f * ca * f*f*f + (b[x&3]+0.5f)/16);
            row[x] = blend(row[x], rgb, a);
        }
    }
}

void ui_sheen(float x, float y, float w, float h, float r, float phase)
{
    int x0 = to_px(x), y0 = to_px(y), dw = to_px(w), dh = to_px(h), rad = to_px(r), band = dw/4;
    if (x0 < 0 || y0 < 0 || x0+dw > SCREEN_W || y0+dh > SCREEN_H || band < 1) return;
    phase -= floorf(phase);
    int middle = (int)((dw+dh*.4f+2*band)*phase)-band;
    for (int row = 0; row < dh; row++) {
        int edge = row < rad ? rad-row : row >= dh-rad ? row-(dh-rad)+1 : 0;
        int inset = edge ? rad-(int)sqrtf((float)(rad*rad-edge*edge)) : 0, at = middle-(int)(row*.4f);
        uint32_t *line = s_back+(size_t)(y0+row)*SCREEN_W+x0;
        for (int i = at-band > inset ? at-band : inset; i < at+band && i < dw-inset; i++) {
            int away = i > at ? i-at : at-i;
            line[i] = blend(line[i], 0xFFFFFF, (unsigned)(46*(band-away)/band));
        }
    }
}

void ui_icon(UiIcon icon, float x, float y, float size, uint32_t rgba)
{
    blit_mask(shape_mask((int)icon, to_px(size)), to_px(x), to_px(y), rgba);
}

/* ------------------------------------------------------------------ */
/* Text                                                                */
/* ------------------------------------------------------------------ */

static uint32_t utf8_next(const char **ps)
{
    const unsigned char *s = (const unsigned char *)*ps;
    uint32_t c = *s;
    int n = 0;
    if (c < 0x80)                { n = 1; }
    else if ((c & 0xE0) == 0xC0) { c &= 0x1F; n = 2; }
    else if ((c & 0xF0) == 0xE0) { c &= 0x0F; n = 3; }
    else if ((c & 0xF8) == 0xF0) { c &= 0x07; n = 4; }
    else                         { *ps += 1; return '?'; }
    for (int i = 1; i < n; i++) {
        if ((s[i] & 0xC0) != 0x80) { *ps += i; return '?'; }
        c = (c << 6) | (s[i] & 0x3F);
    }
    *ps += n;
    return c;
}

/* Breite in Render-Pixeln */
static const stbtt_fontinfo *font_at(int px)
{
    if ((px >= 20 || s_wordmark_mode) && s_display_data) return &s_display;
    return px >= 14 && s_medium_data ? &s_medium : &s_font;
}

/* Schrift fuer ein Zeichen. Montserrat laeuft breiter und wird darum etwas kleiner gesetzt. */
static const stbtt_fontinfo *glyph_font(const stbtt_fontinfo *font, uint32_t cp, float *scale)
{
    const int i = font == &s_display ? 2 : font == &s_medium;
    if (cp < 0x250 || !s_more_data[i] || stbtt_FindGlyphIndex(font, (int)cp) || !stbtt_FindGlyphIndex(&s_more[i], (int)cp)) return font;
    *scale *= .92f*stbtt_ScaleForMappingEmToPixels(&s_more[i], 1)/stbtt_ScaleForMappingEmToPixels(font, 1);
    return &s_more[i];
}

void ui_printable(char *text)
{
    if (!s_font_ok) return;
    char *out = text;
    for (const char *p = text; *p; ) {
        const char *from = p;
        const uint32_t cp = utf8_next(&p);
        if (cp >= 0x1D400 && cp < 0x1D6A4) { const int n = (int)(cp-0x1D400)%52; *out++ = (char)(n < 26 ? 'A'+n : 'a'+n-26); continue; }
        if (cp >= 0x1D7CE && cp < 0x1D800) { *out++ = (char)('0'+(cp-0x1D7CE)%10); continue; }
        if (cp >= 0x80 && !stbtt_FindGlyphIndex(&s_font, (int)cp) && !(s_more_data[0] && stbtt_FindGlyphIndex(&s_more[0], (int)cp))) continue;
        if (cp == '?' && *from != '?') continue;                /* halbes Zeichen am Ende */
        while (from < p) *out++ = *from++;
    }
    *out = 0;
}

static float measure_px(const char *s, float scale, const stbtt_fontinfo *font)
{
    float w = 0;
    uint32_t prev = 0;
    while (*s) {
        uint32_t cp = utf8_next(&s);
        int adv, lsb;
        float size = scale;
        const stbtt_fontinfo *use = glyph_font(font, cp, &size);
        stbtt_GetCodepointHMetrics(use, (int)cp, &adv, &lsb);
        if (prev) w += size * stbtt_GetCodepointKernAdvance(use, (int)prev, (int)cp);
        w += size * adv;
        prev = cp;
    }
    return w;
}

float ui_text_width(const char *s, int px)
{
    if (!s_font_ok || !s || !*s) return 0.0f;
    const stbtt_fontinfo *font = font_at(px);
    float scale = stbtt_ScaleForPixelHeight(font, px * RENDER_SCALE);
    return measure_px(s, scale, font) / RENDER_SCALE;
}

static uint64_t text_key(const char *s, int px, float max_w)
{
    uint64_t h = 1469598103934665603ULL;
    for (const unsigned char *p = (const unsigned char *)s; *p; p++) { h ^= *p; h *= 1099511628211ULL; }
    h ^= (uint64_t)px * 0x9E3779B97F4A7C15ULL;
    h ^= (uint64_t)(int)(max_w * 4.0f) * 0xC2B2AE3D27D4EB4FULL;
    if (s_wordmark_mode) h ^= 0xD6E8FEB86659FD93ULL;
    return h ? h : 1;
}

static const Mask *text_lookup(uint64_t key)
{
    for (int i = 0; i < TEXT_CACHE_SIZE; i++)
        if (s_text[i].key == key) {
            s_text[i].last_used = s_frame;
            return &s_text[i].m;
        }
    return NULL;
}

/* Rastert s (bereits gekuerzt) und legt es unter key ab. */
static const Mask *text_mask(const char *s, int px, uint64_t key)
{
    int victim = -1;
    for (int i = 0; i < TEXT_CACHE_SIZE; i++) {
        if (s_text[i].key == key) {
            s_text[i].last_used = s_frame;
            return &s_text[i].m;
        }
        /* Leere Slots bevorzugen, sonst LRU */
        if (victim < 0) { victim = i; continue; }
        if (s_text[victim].key == 0) continue;
        if (s_text[i].key == 0 || s_text[i].last_used < s_text[victim].last_used)
            victim = i;
    }

    TextEntry *e = &s_text[victim];
    e->key = 0;

    const stbtt_fontinfo *font = font_at(px);
    float scale = stbtt_ScaleForPixelHeight(font, px * RENDER_SCALE);
    int ascent, descent, gap;
    stbtt_GetFontVMetrics(font, &ascent, &descent, &gap);
    int baseline = (int)ceilf(ascent * scale);
    int h = baseline + (int)ceilf(-descent * scale) + 1;
    int w = (int)ceilf(measure_px(s, scale, font)) + 12 + (s_wordmark_mode ? h/4 : 0);
    if (w > 4096) w = 4096;

    if (h <= 0 || h > TEXT_BITMAP_CAPACITY) return NULL;
    if (w > TEXT_BITMAP_CAPACITY / h) w = TEXT_BITMAP_CAPACITY / h;
    uint8_t *cov = s_text_bitmaps[victim];
    memset(cov, 0, (size_t)w * h);

    float xpos = 1.0f;
    uint32_t prev = 0;
    const char *p = s;
    while (*p) {
        uint32_t cp = utf8_next(&p);
        int adv, lsb, x0, y0, x1, y1;
        float size = scale;
        const stbtt_fontinfo *use = glyph_font(font, cp, &size);
        if (prev) xpos += size * stbtt_GetCodepointKernAdvance(use, (int)prev, (int)cp);
        stbtt_GetCodepointHMetrics(use, (int)cp, &adv, &lsb);
        float shift = xpos - floorf(xpos);
        stbtt_GetCodepointBitmapBoxSubpixel(use, (int)cp, size, size, shift, 0, &x0, &y0, &x1, &y1);
        int gx = (int)xpos + x0, gy = baseline + y0;
        if (gx < 0) gx = 0; /* "j" ragt links ueber den Textanfang hinaus */
        int gw = x1 - x0, gh = y1 - y0;
        if (gw > 0 && gh > 0 && gx >= 0 && gy >= 0 && gx + gw <= w && gy + gh <= h) {
            /* UI-thread scratch, also fits the large show digits. */
            static uint8_t g[TEXT_BITMAP_CAPACITY];
            if ((size_t)gw * gh <= sizeof(g)) {
                stbtt_MakeCodepointBitmapSubpixel(use, g, gw, gh, gw, size, size, shift, 0, (int)cp);
                for (int yy = 0; yy < gh; yy++)
                    for (int xx = 0; xx < gw; xx++) {
                        uint8_t *d = &cov[(size_t)(gy + yy) * w + gx + xx];
                        uint8_t v = g[yy * gw + xx];
                        if (v > *d) *d = v;
                    }
            }
        }
        xpos += size * adv;
        prev = cp;
    }

    /* Schriftzug: die halbfette Schrift um 12 Grad geneigt. */
    if (s_wordmark_mode)
        for (int yy = 0; yy < h; yy++) {
            uint8_t *row = cov + (size_t)yy * w;
            float slant = (h - 1 - yy) * .21f;
            int whole = (int)slant, part = (int)((slant - whole) * 256);
            for (int xx = w - 1; xx >= 0; xx--) {
                int a = xx >= whole ? row[xx - whole] : 0, b = xx > whole ? row[xx - whole - 1] : 0;
                row[xx] = (uint8_t)((a * (256 - part) + b * part) >> 8);
            }
        }

    e->m.a = cov;
    e->m.w = w;
    e->m.h = h;
    e->key = key;
    e->last_used = s_frame;
    return &e->m;
}

/* Kuerzt s auf max_w (logisch) mit "..." am Ende. */
static void ellipsize(const char *s, int px, float max_w, char *out, size_t out_size)
{
    snprintf(out, out_size, "%s", s);
    if (max_w <= 0 || ui_text_width(out, px) <= max_w) return;

    float dots = ui_text_width("...", px);
    size_t len = strlen(out);
    while (len > 0) {
        len--;
        while (len > 0 && ((unsigned char)out[len] & 0xC0) == 0x80) len--;
        out[len] = '\0';
        if (ui_text_width(out, px) + dots <= max_w) break;
    }
    while (len > 0 && out[len - 1] == ' ') out[--len] = '\0';
    if (len + 4 < out_size) strcat(out, "...");
}

float ui_text(const char *s, float x, float y, int px, uint32_t rgba, float max_w)
{
    char buf[512];
    if (!s_font_ok || !s || !*s) return 0.0f;
    uint64_t key = text_key(s, px, max_w);
    const Mask *m = text_lookup(key);
    if (!m) {
        ellipsize(s, px, max_w, buf, sizeof(buf));
        m = text_mask(buf, px, key);
    }
    if (!m) return 0.0f;
    blit_mask(m, to_px(x), to_px(y), rgba);
    return m->w / RENDER_SCALE;
}

/* Text mit senkrechtem Farbverlauf (top -> bottom), weichem Schatten und leichtem Schein. */
float ui_text_gradient(const char *s, float x, float y, int px, uint32_t top, uint32_t bottom, float max_w)
{
    char buf[512];
    if (!s_font_ok || !s || !*s) return 0.0f;
    uint64_t key = text_key(s, px, max_w);
    const Mask *m = text_lookup(key);
    if (!m) {
        ellipsize(s, px, max_w, buf, sizeof(buf));
        m = text_mask(buf, px, key);
    }
    if (!m || !m->a) return 0.0f;
    int dx = to_px(x), dy = to_px(y);
    blit_mask(m, dx + 2, dy + 2, THEME_SHADOW);
    blit_mask(m, dx, dy - 1, (top & 0xFFFFFF00u) | 0x28u);   /* Schein oben */
    blit_mask(m, dx, dy + 1, (bottom & 0xFFFFFF00u) | 0x28u); /* Schein unten */

    int sx0 = 0, sy0 = 0, w = m->w, h = m->h;
    if (dx < 0) { sx0 = -dx; w += dx; dx = 0; }
    if (dy < 0) { sy0 = -dy; h += dy; dy = 0; }
    if (dx + w > SCREEN_W) w = SCREEN_W - dx;
    if (dy + h > SCREEN_H) h = SCREEN_H - dy;
    if (w <= 0 || h <= 0) return m->w / RENDER_SCALE;
    unsigned ta = top & 0xFF, ba = bottom & 0xFF;
    for (int yy = 0; yy < h; yy++) {
        unsigned t = m->h > 1 ? (unsigned)((sy0 + yy) * 255 / (m->h - 1)) : 0;
        unsigned it = 255 - t;
        uint32_t r = (((top >> 24) & 0xFF) * it + ((bottom >> 24) & 0xFF) * t) / 255;
        uint32_t gc = (((top >> 16) & 0xFF) * it + ((bottom >> 16) & 0xFF) * t) / 255;
        uint32_t b = (((top >> 8) & 0xFF) * it + ((bottom >> 8) & 0xFF) * t) / 255;
        unsigned ca = (ta * it + ba * t) / 255;
        uint32_t rgb = (r << 16) | (gc << 8) | b;
        const uint8_t *src = m->a + (size_t)(sy0 + yy) * m->w + sx0;
        uint32_t *dst = s_back + (size_t)(dy + yy) * SCREEN_W + dx;
        for (int xx = 0; xx < w; xx++) {
            unsigned a = src[xx];
            if (!a) continue;
            if (ca != 255) a = a * ca / 255;
            dst[xx] = blend(dst[xx], rgb, a);
        }
    }
    return m->w / RENDER_SCALE;
}

/* Rundes Logo: Alpha zum Rand hin weich auslaufen lassen (kein harter Kreis-/Bildrand). */
static void feather_round(UiTexture *t)
{
    if (!t->px || t->w <= 0 || t->h <= 0) return;
    float cx = (t->w - 1) / 2.0f, cy = (t->h - 1) / 2.0f;
    float rad = (t->w < t->h ? t->w : t->h) / 2.0f;
    float inner = rad * 0.84f, outer = rad * 0.985f;
    for (int y = 0; y < t->h; y++) {
        for (int x = 0; x < t->w; x++) {
            float d = sqrtf((x - cx) * (x - cx) + (y - cy) * (y - cy));
            float k = d <= inner ? 1.0f : d >= outer ? 0.0f : (outer - d) / (outer - inner);
            k = k * k * (3.0f - 2.0f * k); /* smoothstep */
            uint32_t *p = &t->px[(size_t)y * t->w + x];
            unsigned a = (unsigned)((*p >> 24) * k + 0.5f);
            *p = (*p & 0x00FFFFFFu) | (a << 24);
        }
    }
}

void ui_text_centered(const char *s, float cx, float y, int px, uint32_t rgba)
{
    ui_text(s, cx - ui_text_width(s, px) / 2.0f, y, px, rgba, 0);
}

void ui_text_right(const char *s, float right_x, float y, int px, uint32_t rgba)
{
    ui_text(s, right_x - ui_text_width(s, px), y, px, rgba, 0);
}

/* ------------------------------------------------------------------ */
/* Komponenten ("Concert Lights")                                      */
/* ------------------------------------------------------------------ */

void ui_format_time(double sec, char *out, int out_size)
{
    if (sec < 0 || sec != sec) sec = 0;
    int s = (int)sec;
    if (s >= 3600) snprintf(out, (size_t)out_size, "%d:%02d:%02d", s / 3600, (s / 60) % 60, s % 60);
    else           snprintf(out, (size_t)out_size, "%d:%02d", s / 60, s % 60);
}

/* ---- Tasten-Symbole fuer die Hinweisleiste ---- */

#define FOOTER_CHIP_BG 0x9C8F81FFu
#define FOOTER_INK     0x241C15FFu

static int key_is(const char *key, size_t n, const char *a, const char *b)
{
    return (strlen(a) == n && !strncmp(key, a, n)) || (b && strlen(b) == n && !strncmp(key, b, n));
}

/* Steuerkreuz mit hervorgehobenen Richtungen (Bits: 1 hoch, 2 runter, 4 links, 8 rechts). */
static void footer_dpad(float x, float y, float s, int arms)
{
    const float t = s / 3;
    ui_rect(x + t, y, t, s, 0x6E6358FFu);
    ui_rect(x, y + t, s, t, 0x6E6358FFu);
    if (arms & 1) ui_rect(x + t, y, t, t, FOOTER_INK);
    if (arms & 2) ui_rect(x + t, y + 2 * t, t, t, FOOTER_INK);
    if (arms & 4) ui_rect(x, y + t, t, t, FOOTER_INK);
    if (arms & 8) ui_rect(x + 2 * t, y + t, t, t, FOOTER_INK);
}

static int dir_arms(const char *key, size_t n)
{
    return key_is(key, n, "Hoch", "Up") ? 1 : key_is(key, n, "Runter", "Down") ? 2 :
           key_is(key, n, "Links", "Left") ? 4 : key_is(key, n, "Rechts", "Right") ? 8 :
           key_is(key, n, "Hoch/Runter", "Up/Down") ? 3 : key_is(key, n, "Links/Rechts", "Left/Right") ? 12 :
           key_is(key, n, "Steuerkreuz", "D-pad") ? 15 : 0;
}

/* Zeichnet eine Taste (Symbol oder beschriftete Kappe), gibt die Breite zurueck. */
static int footer_dry;                  /* nur messen, nichts zeichnen */

static float footer_key(const char *key, size_t n, float x, float y, float h, int arms)
{
    const float s = h - 4, cy = y + h / 2;
    if (!arms) arms = dir_arms(key, n);
    if (arms && footer_dry) return h;
    if (arms) {
        ui_round_rect(x, y, h, h, 4, FOOTER_CHIP_BG);
        footer_dpad(x + 2, y + 2, s, arms);
        return h;
    }
    if (key_is(key, n, "X", NULL) || key_is(key, n, "O", "Circle") ||
        key_is(key, n, "Dreieck", "Triangle") || key_is(key, n, "Viereck", "Square")) {
        if (footer_dry) return h;
        ui_circle(x + h / 2, cy, h / 2, FOOTER_CHIP_BG);
        ui_icon(key_is(key, n, "X", NULL) ? UI_ICON_KEY_X : key_is(key, n, "O", "Circle") ? UI_ICON_KEY_O :
                key_is(key, n, "Dreieck", "Triangle") ? UI_ICON_KEY_TRIANGLE : UI_ICON_KEY_SQUARE, x, y, h, FOOTER_INK);
        return h;
    }
    char label[32];
    snprintf(label, sizeof(label), "%.*s", (int)(n < sizeof(label) ? n : sizeof(label) - 1), key);
    int stick = n == 2 && (!strncmp(key, "L3", 2) || !strncmp(key, "R3", 2));
    float w = stick ? h + 1 : ui_text_width(label, 11) + 9;
    if (footer_dry) return w;
    ui_round_rect(x, y, w, h, stick ? h / 2 : 4, FOOTER_CHIP_BG);
    ui_text_centered(label, x + w / 2, y + (h - 13) / 2 + (stick ? 0.7f : 0), stick ? 10 : 11, FOOTER_INK);
    return w;
}

/* "TASTE  Text    TASTE / TASTE  Text ..." als Tastensymbole mit Beschriftung. */
static float footer_text(const char *s, float x, float y, float size, uint32_t color, float max)
{
    if (!footer_dry) ui_text(s, x, y, size, color, max);
    return fminf(ui_text_width(s, size), max > 0 ? max : 9999);
}

static float footer_row(const char *hints, float x, float y, float h, float right, int size, uint32_t color)
{
    const char *p = hints;
    while (*p && x < right - 40) {
        while (*p == ' ') p++;
        if (!*p) break;
        const char *end = strstr(p, "   ");
        if (!end) end = p + strlen(p);
        const char *gap = strstr(p, "  ");
        if (gap && gap < end) {
            const char *k = p;
            int arms = 0, all = 1;
            for (const char *q = p; q < gap && all;) {
                const char *sep = q;
                while (sep < gap && !(sep[0] == ' ' && sep[1] == '/' && sep[2] == ' ')) sep++;
                int a = dir_arms(q, (size_t)(sep - q));
                arms |= a; all = a != 0;
                q = sep < gap ? sep + 3 : gap;
            }
            if (all && arms) {
                x += footer_key(p, 0, x, y, h, arms) + 3;
                k = gap;
            }
            while (k < gap && x < right) {
                const char *sep = k;
                while (sep < gap && !(sep[0] == ' ' && (sep[1] == '/' || sep[1] == '+') && sep[2] == ' ')) sep++;
                x += footer_key(k, (size_t)(sep - k), x, y, h, 0) + 3;
                if (sep < gap) {
                    char op[2] = { sep[1], 0 };
                    x += footer_text(op, x, y + (h - 13) / 2, 11, THEME_TEXT_DIM, 0) + 3;
                    k = sep + 3;
                } else k = gap;
            }
            char label[96];
            const char *text = gap + 2;
            while (*text == ' ') text++;
            snprintf(label, sizeof(label), "%.*s", (int)(end - text), text);
            x += footer_text(label, x + 2, y + (h - size - 2) / 2, size, color, right - x - 2) + 21;
        } else {
            char label[96];
            snprintf(label, sizeof(label), "%.*s", (int)(end - p), p);
            x += footer_text(label, x, y + (h - size - 2) / 2, size, THEME_TEXT_DIM, right - x) + 21;
        }
        p = end;
    }
    return x;
}

void ui_key_hints(const char *hints, float x, float y, float right)
{
    footer_row(hints, x, y, 18, right, 13, THEME_TEXT_DIM);
}

/* Breite eines Hinweises "TASTE  Text" samt Abstand. */
static float footer_width(const char *item, int size)
{
    footer_dry = 1;
    float w = footer_row(item, 0, 0, 16, 9999, size, 0);
    footer_dry = 0;
    return w;
}

/* Alle Hinweise in einer Zeile. Was nicht passt, wird erst kleiner und faellt dann hinten weg. */
static int hint_right, hint_gap;
void ui_draw_footer(const char *hints, const char *extra)
{
    const float y = UI_H - UI_FOOTER_H, right = UI_W - 152;
    char items[12][160];
    int n = 0;
    const char *sources[] = {hints, extra};
    for (int row = 0; row < 2; row++)
        for (const char *p = sources[row]; p && *p && n < 12;) {
            while (*p == ' ') p++;
            if (!*p) break;
            const char *end = strstr(p, "   ");
            if (!end) end = p + strlen(p);
            snprintf(items[n++], sizeof items[0], "%.*s", (int)(end - p), p);
            p = end;
        }
    int size = 13;
    for (; size > 10; size--) {
        float w = UI_PAD;
        for (int i = 0; i < n; i++) w += footer_width(items[i], size);
        if (w <= right) break;
    }
    ui_rect(0, y, UI_W, UI_FOOTER_H, 0x28211BFFu);
    ui_rect(0, y, UI_W, 1, THEME_DIVIDER);
    hint_right = 0;
    hint_gap = SCREEN_W;
    float x = UI_PAD;
    for (int i = 0; i < n; i++) {
        float w = footer_width(items[i], size);
        if (x + w > right) break;
        int left = to_px(x);
        if (left - hint_right < hint_gap) hint_gap = left - hint_right;
        footer_row(items[i], x, y + 7, 16, x + w, size, 0xDFD1C0FFu);
        hint_right = to_px(x + w - 21);
        x += w;
    }
    s_wordmark_mode = 1;
    ui_text_right("Player by KazuNull", UI_W - 22, y + 7, 14, THEME_BRAND);
    s_wordmark_mode = 0;
}

/* Weicher Schein um ein abgerundetes Rechteck, nur ausserhalb der Flaeche. */
static void soft_glow(float x, float y, float w, float h, float r, float reach, uint32_t rgba)
{
    const int x0 = to_px(x), y0 = to_px(y), x1 = to_px(x + w), y1 = to_px(y + h), m = to_px(reach);
    const float rad = r * RENDER_SCALE, hx = (x1 - x0) / 2.f - rad, hy = (y1 - y0) / 2.f - rad;
    const float mx = (x0 + x1) / 2.f, my = (y0 + y1) / 2.f, inv = 1.f / m;
    rgba = theme_tint(rgba);
    const unsigned ca = rgba & 255;
    for (int py = y0 - m < 0 ? 0 : y0 - m; py < y1 + m && py < SCREEN_H; py++) {
        const float dy = fmaxf(0, fabsf(py + .5f - my) - hy);
        const int inner = py >= y0 + (int)rad && py < y1 - (int)rad;
        uint32_t *row = s_back + (size_t)py * SCREEN_W;
        for (int px = x0 - m < 0 ? 0 : x0 - m; px < x1 + m && px < SCREEN_W; px++) {
            if (inner && px == x0) px = x1;                 /* Flaeche ueberspringen */
            const float dx = fmaxf(0, fabsf(px + .5f - mx) - hx);
            const float d = (dy > 0 ? sqrtf(dx * dx + dy * dy) : dx) - rad;
            if (d <= 0 || d >= m) continue;
            const float k = 1 - d * inv;
            row[px] = blend(row[px], rgba >> 8, (unsigned)(ca * k * k + (bayer[py&3][px&3] + .5f) / 16));
        }
    }
}

/* Balken mit Verlauf von Kupfergold nach Bernstein */
static void mini_seek_fill(float x, float y, float width, float height, float ratio, uint32_t from, uint32_t to)
{
    int start = to_px(x), end = to_px(x + width * ratio), top = to_px(y), bottom = to_px(y + height);
    int span = end - start;
    if (span <= 0) return;
    for (int px = start; px < end; px++) {
        unsigned mix = (unsigned)((px - start) * 255 / span), rgb = 0;
        for (int k = 8; k <= 24; k += 8) {
            unsigned a = (from >> k) & 255, b = (to >> k) & 255;
            rgb |= ((a * (255 - mix) + b * mix) / 255) << k;
        }
        int edge = px == start || px == end - 1;
        fill_raw(px, top + edge, px + 1, bottom - edge, rgb | 255);
    }
}

#include "home_render.inc"

void ui_draw_cover(const UiTexture *cover, float x, float y, float size)
{
    const float r = cover && cover->px ? size >= 60 ? 8 : 5 : UI_RADIUS;
    ui_glow(x + size / 2, y + size / 2, size * 0.78f, (THEME_GLOW & 0xFFFFFF00u) | 0x22);
    if (cover && cover->px) ui_cover(cover, x, y, size, r);
    else {
        ui_round_rect(x, y, size, size, UI_RADIUS, THEME_PANEL);
        ui_glow(x + size / 2, y + size / 2, size * 0.35f, (THEME_GLOW & 0xFFFFFF00u) | 0x30);
        ui_icon(UI_ICON_NOTE, x + size * 0.32f, y + size * 0.32f, size * 0.36f, 0xFFFFFF60u);
    }
    ui_round_outline(x, y, size, size, r, 1, 0xFFE4BC30u);
}

void ui_draw_track_cover(const UiTexture *cover, const char *title, const char *subtitle,
                         float x, float y, float size)
{
    (void)title;
    (void)subtitle;
    if (cover && cover->px) {
        ui_draw_cover(cover, x, y, size);
    } else {
        ui_round_rect(x, y, size, size, 4, THEME_PANEL);
        ui_round_outline(x, y, size, size, 4, 1, THEME_DIVIDER);
    }
}

void ui_draw_progress(float x, float y, float w, double pos, double dur, int focused)
{
    char a[16], b[16];
    float frac = (dur > 0.0) ? (float)(pos / dur) : 0.0f;
    if (frac < 0) frac = 0;
    if (frac > 1) frac = 1;

    ui_round_rect(x, y, w, 4, 2, THEME_TRACK_BG);
    if (frac > 0) ui_round_rect(x, y, w * frac, 4, 2, THEME_ACCENT);
    float kx = x + w * frac;
    if (dur > 0.0 || focused) {
        if (focused) ui_glow(kx, y + 2, 26, (THEME_GLOW & 0xFFFFFF00u) | 0x70);
        ui_circle(kx, y + 2, focused ? 9 : 6, THEME_ACCENT);
    }

    ui_format_time(pos, a, sizeof(a));
    if (dur > 0.0) ui_format_time(dur, b, sizeof(b));
    else           snprintf(b, sizeof(b), "--:--");
    ui_text(a, x, y + 14, FONT_SMALL - 2, THEME_TEXT_DIM, 0);
    ui_text_right(b, x + w, y + 14, FONT_SMALL - 2, THEME_TEXT_DIM);
    if (focused)
        ui_text_centered(T(S_UI_SEEK), x + w / 2, y + 14, FONT_SMALL - 3, THEME_TEXT);
}

void ui_draw_controls(float x, float y, int playing, int shuffle, int repeat, int selected)
{
    /* Prev | Play/Pause | Next || Shuffle | Repeat */
    const float small = 40, big = 76, gap = 30;
    float cx = x;
    float mid = y + big / 2;

    struct { UiIcon icon; float size; int active; } btn[5] = {
        { UI_ICON_PREV, small, 1 },
        { playing ? UI_ICON_PAUSE : UI_ICON_PLAY, big, 1 },
        { UI_ICON_NEXT, small, 1 },
        { UI_ICON_SHUFFLE, small - 4, shuffle },
        { UI_ICON_REPEAT, small - 4, repeat },
    };

    for (int i = 0; i < 5; i++) {
        float s = btn[i].size;
        float bx = cx, by = mid - s / 2;
        if (i == 1) {
            ui_glow(bx + s / 2, mid, s * 1.05f, (THEME_GLOW & 0xFFFFFF00u) | (selected == 1 ? 0x90 : 0x48));
            ui_circle(bx + s / 2, mid, s / 2, THEME_ACCENT);
            float is = s * 0.42f;
            ui_icon(btn[i].icon, bx + (s - is) / 2 + (playing ? 0 : 2), mid - is / 2, is, THEME_INK);
            if (selected == 1) {
                ui_round_outline(bx - 6, by - 6, s + 12, s + 12, s / 2 + 6, 2, THEME_FOCUS);
            }
        } else {
            uint32_t col = btn[i].active ? THEME_ACCENT : THEME_TEXT_FAINT;
            if (i == selected) {
                ui_glow(bx + s / 2, mid, s * 1.1f, (THEME_GLOW & 0xFFFFFF00u) | 0x50);
                ui_round_rect(bx - 10, by - 10, s + 20, s + 20, (s + 20) / 2, THEME_CARD_SEL);
                ui_round_outline(bx - 10, by - 10, s + 20, s + 20, (s + 20) / 2, 2, THEME_FOCUS);
            }
            ui_icon(btn[i].icon, bx, by, s, col);
            if (i >= 3 && btn[i].active) ui_circle(bx + s / 2, by + s + 9, 2.5f, THEME_ACCENT);
        }
        cx += s + gap;
        if (i == 2) cx += gap; /* Abstand zur Shuffle/Repeat-Gruppe */
    }
}

#define TRACKLIST_PAD 8
#define TRACKLIST_ROW 52

int ui_tracklist_window(float height, int count, int selected, int *scroll_io)
{
    int visible = (int)((height - 2 * TRACKLIST_PAD) / TRACKLIST_ROW);
    int scroll = scroll_io ? *scroll_io : 0;
    if (selected < scroll + 2) scroll = selected - 2;
    if (selected > scroll + visible - 3) scroll = selected - visible + 3;
    if (scroll > count - visible) scroll = count - visible;
    if (scroll < 0) scroll = 0;
    if (scroll_io) *scroll_io = scroll;
    return visible;
}

void ui_draw_tracklist(float x, float y, float w, float h,
                       const char *const *titles, const char *const *subtitles, int count,
                       int selected, int playing_index, int *scroll_io, int focused,
                       const UiTexture *covers)
{
    const float pad = TRACKLIST_PAD, row_h = TRACKLIST_ROW;
    const float ix = x + pad, iw = w - 2 * pad - 10;
    int visible = ui_tracklist_window(h, count, selected, scroll_io);
    int scroll = scroll_io ? *scroll_io : 0;

    ui_panel(x, y, w, h);
    if (count <= 0) {
        ui_text_centered(T(S_UI_NO_TRACKS), x + w / 2, y + h / 2 - 10, FONT_NORMAL, THEME_TEXT_DIM);
        return;
    }

    for (int r = 0; r < visible && scroll + r < count; r++) {
        int i = scroll + r;
        float ry = y + pad + r * row_h;
        int is_sel = (i == selected), is_play = (i == playing_index);

        if (is_sel) {
            ui_round_rect(ix, ry + 2, iw, row_h - 4, 10, focused ? THEME_CARD_SEL : THEME_CARD_SEL_DIM);
            if (focused) {
                ui_round_outline(ix, ry + 2, iw, row_h - 4, 10, 1.5f, THEME_FOCUS);
                ui_glow(ix + 6, ry + row_h / 2, 22, (THEME_GLOW & 0xFFFFFF00u) | 0x60);
            }
        }

        float tx = ix + 16;
        if (covers) {
            ui_draw_track_cover(&covers[r], titles[i], subtitles ? subtitles[i] : NULL,
                                ix + 10, ry + 7, 38);
            tx = ix + 62;
        } else if (is_play) {
            ui_glow(tx + 8, ry + row_h / 2, 18, (THEME_GLOW & 0xFFFFFF00u) | 0x70);
            ui_icon(UI_ICON_NOTE, tx - 4, ry + 14, 24, THEME_ACCENT);
            tx += 28;
        }
        float text_w = iw - (tx - ix) - 12;
        if (covers && covers[r].cover_source == COVER_COMMUNITY) {
            const char *source = T(S_COMMUNITY_COVER);
            text_w -= ui_text_width(source, 12) + 12;
            ui_text_right(source, ix + iw - 12, ry + 30, 12, THEME_TEXT_DIM);
        }
        ui_text(titles[i], tx, ry + 7, FONT_NORMAL - 2, is_play ? THEME_ACCENT : THEME_TEXT, text_w);
        if (subtitles && subtitles[i] && subtitles[i][0])
            ui_text(subtitles[i], tx, ry + 30, FONT_SMALL - 3, THEME_TEXT_DIM, text_w);
        if (!is_sel && !(i + 1 == selected) && r + 1 < visible)
            ui_rect(ix + 14, ry + row_h - 1, iw - 28, 1, THEME_DIVIDER);
    }

    /* Scrollbalken */
    if (count > visible) {
        float th = h - 2 * pad - 8;
        float bar_h = th * visible / (float)count;
        if (bar_h < 28) bar_h = 28;
        float bar_y = y + pad + 4 + (th - bar_h) * scroll / (float)(count - visible);
        ui_round_rect(x + w - 10, y + pad + 4, 3, th, 1.5f, THEME_DIVIDER);
        ui_round_rect(x + w - 10, bar_y, 3, bar_h, 1.5f, focused ? THEME_ACCENT : 0xB98440A0u);
    }
}

void ui_draw_volume(float x, float y, float w, int volume, int focused)
{
    char buf[32];
    float frac = volume / 32768.0f;
    snprintf(buf, sizeof(buf), T(S_UI_VOLUME), (int)(frac * 100.0f + 0.5f));
    ui_text(buf, x, y, FONT_SMALL - 2, focused ? THEME_TEXT : THEME_TEXT_DIM, 0);
    ui_round_rect(x, y + 26, w, 4, 2, THEME_TRACK_BG);
    if (frac > 0) ui_round_rect(x, y + 26, w * frac, 4, 2, focused ? THEME_ACCENT : 0xFFFFFFB0u);
    if (focused) {
        ui_glow(x + w * frac, y + 28, 22, (THEME_GLOW & 0xFFFFFF00u) | 0x70);
        ui_circle(x + w * frac, y + 28, 8, THEME_ACCENT);
        ui_text("<  >", x + w + 14, y + 18, FONT_SMALL - 3, THEME_TEXT_DIM, 0);
    }
}

/* ------------------------------------------------------------------ */
/* Top-Navigation + Mini-Player (neues Layout)                         */
/* ------------------------------------------------------------------ */

void ui_heart(float cx, float cy, float size, uint32_t ink)
{
    int r = to_px(size);
    for (int dy = -r; dy <= r; dy++)
        for (int dx = -r; dx <= r; dx++) {
            float x = dx*1.25f/r, y = .15f - dy*1.25f/r, q = x*x + y*y - 1;
            if (q*q*q > x*x*y*y*y) continue;
            fill_px(to_px(cx)+dx, to_px(cy)+dy, to_px(cx)+dx+1, to_px(cy)+dy+1, ink);
        }
}

static void head_focus(float x, float y, float w, float h, float r, int on)
{
    if (!on) return;
    soft_glow(x, y, w, h, r, 9, (THEME_GLOW & 0xFFFFFF00u) | 0x70);
    ui_round_outline(x, y, w, h, r, 2, THEME_FOCUS);
}

static void mini_glow(float cx, float cy, float radius, float top, float bottom, uint32_t rgba)
{
    const int x = to_px(cx), y = to_px(cy), r = to_px(radius);
    const float falloff = 1.0f / (r * r);
    const int y0 = to_px(top), y1 = to_px(bottom);
    for (int dy = -r; dy <= r; dy++) {
        if (y + dy < y0 || y + dy >= y1) continue;
        uint32_t *row = s_back + (size_t)(y + dy) * SCREEN_W + x;
        for (int dx = -r > -x ? -r : -x; dx <= r && x + dx < SCREEN_W; dx++) {
            float strength = 1.0f - (dx * dx + dy * dy) * falloff;
            if (strength <= 0) continue;
            row[dx] = blend(row[dx], rgba >> 8, (unsigned)((rgba & 255) * strength * strength));
        }
    }
}

void ui_draw_shell(const UiNavItem *nav, int count, int active, int focus, int track_count,
                   const char *level, const char *xp, int signed_in)
{
    ui_rect(0, 0, UI_W, UI_HEADER_H, 0xFFE4BC0Bu);
    ui_rect(0, UI_HEADER_H, UI_W, UI_TOP - UI_HEADER_H, 0xFFDDA814u);
    ui_rect(0, UI_HEADER_H, UI_W, 1, 0xFFE4BC1Cu);
    ui_rect(0, UI_TOP, UI_W, 1, 0xFFE4BC22u);

    if (s_logo.px) ui_texture(&s_logo, 0, -8, 76, 76, 1);
    s_wordmark_mode = 1;
    ui_text_gradient("JuiceBox", 78, 10, 23, 0xF3CE8BFFu, 0xD9A251FFu, 0);
    s_wordmark_mode = 0;
    ui_text("999 FOREVER", 79, 34, 13, THEME_TEXT_FAINT, 0);

    /* Suche */
    ui_round_rect(605, 17, 326, 29, 8, 0xFFE9CC14u);
    ui_round_outline(605, 17, 326, 29, 8, 1, 0xFFE4BC30u);
    ui_icon(UI_ICON_SEARCH, 614, 24, 15, THEME_TEXT_DIM);
    ui_text(T(S_SEARCH_PLACEHOLDER), 634, 23, 14, THEME_TEXT_DIM, 244);
    ui_round_rect(888, 23, 36, 16, 4, 0xFFE9CC26u);
    ui_text_centered("L2+R2", 906, 24.5f, 11, THEME_TEXT);
    head_focus(605, 17, 326, 29, 8, focus == UI_HEAD_SEARCH);
    ui_rect(942, 18, 1, 26, 0xFFE4BC26u);

    ui_round_rect(954, 17, 78, 29, 14.5f, 0xFFE9CC10u);
    ui_round_outline(954, 17, 78, 29, 14.5f, 1, 0xFFE4BC38u);
    ui_text_centered(T(S_HEADER_PLAYER), 993, 23, 14, THEME_TEXT);
    head_focus(954, 17, 78, 29, 14.5f, focus == UI_HEAD_PLAYER);
    if (track_count > 0) {
        char text[36];
        snprintf(text, sizeof(text), T(S_N_TRACKS), track_count);
        ui_circle(1052, 31, 4, THEME_ROSE);
        ui_text(text, 1062, 23, 14, THEME_TEXT, 72);
    }
    ui_rect(1138, 18, 1, 26, 0xFFE4BC26u);
    ui_text_right(level, 1224, 16.5f, 14, THEME_TEXT);
    ui_text_right(xp, 1224, 33, 11, THEME_TEXT_DIM);
    ui_circle(1252, 31, 19, THEME_ACCENT);
    ui_circle(1252, 31, 17.2f, 0x3A2F25FFu);
    ui_circle(1252, 27, 5, THEME_ACCENT);
    ui_round_rect(1243, 33, 18, 9, 4.5f, THEME_ACCENT);
    if (signed_in) ui_circle(1265, 44, 3.5f, 0x9CC07AFFu);
    head_focus(1230, 9, 44, 44, 22, focus == UI_HEAD_PROFILE);

    /* Leiste: gleiche Abstaende, insgesamt mittig */
    enum { ICON = 15 };
    float widths[16], total = 0;
    for (int i = 0; i < count; i++) {
        widths[i] = ui_text_width(nav[i].label, 14) + (nav[i].icon >= 0 ? ICON + 6 : 0) +
                    (nav[i].chip && *nav[i].chip ? ui_text_width(nav[i].chip, 11) + 18 : 0);
        total += widths[i];
    }
    float gap = fminf(25, (UI_W - 60 - total) / (count - 1)), x = (UI_W - 8 - total - gap * (count - 1)) / 2;
    for (int i = 0; i < count; i++) {
        const int on = i == active;
        const float bx = x - 8, bw = widths[i] + 16;
        uint32_t ink = on ? THEME_ACCENT : THEME_TEXT_DIM;
        if (on) {
            ui_round_rect(bx, 68.5f, bw, 25, 6, 0x6B5335C8u);
            ui_round_outline(bx, 68.5f, bw, 25, 6, 1, 0xFFDDA83Cu);
            mini_glow(bx + bw / 2, UI_TOP - 1, bw * .55f, UI_HEADER_H + 1, UI_TOP, (THEME_GLOW & 0xFFFFFF00u) | 0x50);
            ui_round_rect(bx, UI_TOP - 1.5f, bw, 2, 1, THEME_ACCENT);
        }
        head_focus(bx, 68.5f, bw, 25, 6, i == focus);
        if (i == focus) ink = THEME_FOCUS;
        float tx = x;
        if (nav[i].icon >= 0) {
            ui_icon((UiIcon)nav[i].icon, tx, 73.5f, ICON, ink);
            tx += ICON + 6;
        }
        tx += ui_text_width(nav[i].label, 14);
        ui_text(nav[i].label, tx - ui_text_width(nav[i].label, 14), 73, 14, ink, 0);
        if (nav[i].chip && *nav[i].chip) {
            float cw = ui_text_width(nav[i].chip, 11) + 12;
            ui_round_rect(tx + 5, 73.5f, cw, 15, 7.5f, 0xFFE9CC1Eu);
            ui_round_outline(tx + 5, 73.5f, cw, 15, 7.5f, 1, 0xFFE4BC38u);
            ui_text_centered(nav[i].chip, tx + 5 + cw / 2, 74.5f, 11, THEME_TEXT_DIM);
        }
        x += widths[i] + gap;
    }
}


void ui_cover(const UiTexture *cover, float x, float y, float size, float radius)
{
    if (!cover || !cover->px) return;
    const int d = to_px(size), r = to_px(radius), x0 = to_px(x), y0 = to_px(y);
    const int small = cover->w * 2 > d * 3;
    if (x0 < 0 || x0 + d > SCREEN_W) return;
    int near[SCREEN_W], far[SCREEN_W];          /* Teilen ist teuer: Spalten einmal je Bild bestimmen */
    for (int px = 0; px < d; px++) { near[px] = px * cover->w / d; far[px] = (2 * px + 1) * cover->w / (2 * d); }
    for (int py = y0 < 0 ? -y0 : 0; py < d && y0 + py < SCREEN_H; py++) {
        int dy = py < d / 2 ? py : d - 1 - py;
        int inset = 0;
        if (dy < r) {
            float offset = r - dy - 0.5f;
            inset = (int)(r - sqrtf(r * r - offset * offset) + 0.5f);
        }
        const uint32_t *src = cover->px + (size_t)(py * cover->h / d) * cover->w;
        const uint32_t *low = cover->px + (size_t)((2 * py + 1) * cover->h / (2 * d)) * cover->w;
        uint32_t *dst = s_back + (size_t)(y0 + py) * SCREEN_W + x0;
        for (int px = inset; px < d - inset; px++) {
            const int a = near[px], b = far[px];
            uint32_t sample = src[a];
            if (small) {                    /* verkleinert: vier Punkte mitteln, sonst flimmern Kanten */
                sample = mix4(sample, src[b], low[a], low[b]);
            }
            dst[px] = blend(dst[px], sample & 0xFFFFFFu, sample >> 24);
        }
    }
}

void ui_draw_miniplayer_lyric(const char *line)
{
    ui_text(line, 78, 664, 12, THEME_BRAND, 340);
}

void ui_draw_miniplayer(const UiTexture *cover, const char *title, const char *sub,
                        int playing, double pos, double dur, int is_radio,
                        int shuffle, int repeat, int selected, int liked)
{
    const float y0 = UI_H - UI_FOOTER_H - MINI_H, cy = y0 + 26, side = y0 + 35;
    float ratio = dur > 0 ? (float)(pos / dur) : 0;
    ratio = ratio < 0 ? 0 : ratio > 1 ? 1 : ratio;
    ui_rect(0, y0, UI_W, MINI_H, 0x26201BFFu);
    mini_glow(UI_W - 40, y0 + MINI_H, 260, y0, y0 + MINI_H, theme_surface(0xB07A3C) << 8 | 0x22u);
    ui_rect(0, y0, UI_W, 3, THEME_TRACK_BG);
    if (dur > 0) {
        float knob = UI_W*ratio < 6 ? 6 : UI_W*ratio > UI_W - 6 ? UI_W - 6 : UI_W*ratio;
        mini_seek_fill(0, y0, UI_W, 3, ratio, THEME_ACCENT_DEEP, THEME_ACCENT);
        mini_glow(knob, y0 + 1.5f, 14, y0 - 12, y0 + 16, (THEME_GLOW & 0xFFFFFF00u) | 0x70);
        ui_circle(knob, y0 + 1.5f, 5, THEME_ACCENT);
    }
    ui_cover(is_radio && (!cover || !cover->px) ? &s_logo : cover, 18, y0 + 12, 46, 9);
    ui_round_outline(18, y0 + 12, 46, 46, 6, 1, 0xFFE4BC40u);
    if (selected == NP_MINI) ui_round_outline(15, y0 + 9, 52, 52, 9, 2, THEME_FOCUS);
    ui_text(title, 78, y0 + 17, 17, THEME_TEXT, 340);
    if (sub[0]) ui_text(sub, 78, y0 + 40, 12, THEME_TEXT_DIM, 340);

    static const float spots[] = {563, 599, 640, 681, 717};
    const int icons[] = {UI_ICON_SHUFFLE, UI_ICON_PREV, playing ? UI_ICON_PAUSE : UI_ICON_PLAY,
                         UI_ICON_NEXT, UI_ICON_REPEAT};
    mini_glow(640, cy, 26, y0 + 4, y0 + 52, (THEME_GLOW & 0xFFFFFF00u) | 0x40);
    ui_circle(640, cy, 15.5f, THEME_ACCENT);
    for (int i = 0; i < 5; i++) {
        const float size = i == 2 ? 15 : i == 1 || i == 3 ? 17 : 18;
        uint32_t color = i == 2 ? THEME_INK : i == 1 || i == 3 ? THEME_TEXT : THEME_TEXT_FAINT;
        if ((i == 0 && shuffle) || (i == 4 && repeat)) color = THEME_ACCENT;
        if (selected == i) ui_round_outline(spots[i] - 19, cy - 19, 38, 38, 19, 2, THEME_FOCUS);
        ui_icon(icons[i], spots[i] - size/2 + (i == 2 && !playing ? 1 : 0), cy - size/2, size, color);
    }
    /* Spulleiste: mit Fokus dicker und mit grossem Knopf */
    const int seek = selected == NP_SEEK;
    const float bx = 470, bw = 341, by = y0 + 50.5f, bh = seek ? 6 : 4;
    char elapsed[16], length[16];
    ui_format_time(pos, elapsed, sizeof(elapsed));
    if (dur > 0) ui_format_time(dur, length, sizeof(length));
    else snprintf(length, sizeof(length), "%s", is_radio ? "LIVE" : "--:--");
    ui_text_right(elapsed, bx - 11, by - 7.5f, 12, seek ? THEME_TEXT : THEME_TEXT_DIM);
    ui_text(length, bx + bw + 11, by - 7.5f, 12, seek ? THEME_TEXT : THEME_TEXT_DIM, 58);
    ui_round_rect(bx, by - bh/2, bw, bh, bh/2, THEME_TRACK_BG);
    if (dur > 0) mini_seek_fill(bx, by - bh/2, bw, bh, ratio, THEME_ACCENT_DEEP, THEME_ACCENT);
    if (dur > 0 || seek) {
        if (seek) mini_glow(bx + bw*ratio, by, 20, y0 + 32, y0 + MINI_H, (THEME_GLOW & 0xFFFFFF00u) | 0xA0);
        ui_circle(bx + bw*ratio, by, seek ? 8 : 5, seek ? THEME_FOCUS : THEME_ACCENT);
    }

    for (int i=0; i<3; ++i) {
        float ix = 884 + i*44;
        int focus = selected == i+5;
        uint32_t ink = !i && liked ? THEME_ROSE : focus ? THEME_FOCUS : THEME_TEXT_DIM;
        if (focus) ui_round_outline(ix-19,side-18,38,36,18,2,THEME_FOCUS);
        if (!i) {
            int r = to_px(11);
            for (int dy=-r; dy<=r; dy++) for (int dx=-r; dx<=r; dx++) {
                int hits=0;
                for (int v=0; v<3; v++) for (int u=0; u<3; u++) {
                    float a=(dx+u/3.f)*1.32f/r, b=.16f-(dy+v/3.f)*1.32f/r;
                    float p=a*a+b*b-1, q=a*a+b*b-.60f;
                    float k=a*a*b*b*b;
                    hits += p*p*p<=k && (liked || q*q*q>k*.77f);
                }
                if (hits) {
                    uint32_t *dst=s_back+(to_px(side)+dy)*SCREEN_W+to_px(ix)+dx;
                    *dst=blend(*dst,ink>>8,hits*255/9);
                }
            }
        } else if (i==1) {
            for (int j=0;j<3;j++) ui_round_rect(ix-9,side-7+j*5,j?9:16,2,1,ink);
            ui_round_rect(ix+2,side+3,9,2,1,ink);
            ui_round_rect(ix+5.5f,side-.5f,2,9,1,ink);
        } else {
            ui_round_rect(ix-1,side-9,2,11,1,ink);
            for (int j=-5;j<=5;j++) ui_circle(ix+j,side+3-abs(j),1.1f,ink);
            ui_round_rect(ix-9,side+7,18,2,1,ink);
            for (int j=-1;j<=1;j+=2) ui_round_rect(ix+j*8-1,side+3,2,6,1,ink);
        }
    }
    static const uint8_t bars[] = {2, 4, 5, 3, 5};
    for (int i = 0; i < 5; i++)
        for (int j = 0; j < bars[i]; j++)
            ui_rect(1058 + i*5, side + 6 - j*3, 3.4f, 2, j == bars[i]-1 ? THEME_TEXT : THEME_ACCENT);
    ui_text(T(S_MINI_QUEUE), 1092, side - 7.5f, 12, THEME_TEXT_DIM, 96);
    ui_round_rect(1199, side - 10, 63, 20, 5, 0xFFE9CC18u);
    ui_round_outline(1199, side - 10, 63, 20, 5, 1, 0xFFE4BC30u);
    ui_text_centered(selected == 8 ? "X" : "Touchpad", 1230.5f, side - 7.5f, 12, THEME_TEXT);
    if (selected == 8) ui_round_outline(1048, side - 17, 224, 34, 12, 2, THEME_FOCUS);
}

#include "now_playing_ui.inc"

void ui_info_panel(const char *title, const char *const *lines, int count)
{
    float h = 110+count*36, y = 340-h/2;
    ui_rect(0, 0, UI_W, UI_H, 0x000000B8u);
    ui_round_rect(270, y, 740, h, 18, 0x2A231DFFu);
    ui_round_outline(270, y, 740, h, 18, 1, THEME_DIVIDER);
    ui_text(title, 306, y+28, 28, THEME_TEXT, 668);
    for (int i = 0; i < count; i++) ui_text(lines[i], 306, y+80+i*36, 18, THEME_TEXT_DIM, 668);
}
