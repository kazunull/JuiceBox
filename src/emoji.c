/* Level-Abzeichen und Chat-Emojis. Bilder erzeugt: python tools/emblems.py */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define STB_TRUETYPE_IMPLEMENTATION
#define STBTT_STATIC
#include <stb/stb_truetype.h>
#include <math.h>
#include <orbis/Pad.h>
#include <orbis/libkernel.h>
#include "ui.h"
#include "theme.h"
#include "level.h"
#include "i18n.h"
#include "log.h"
#include "emblem_layout.h"

#define ACCENT 0x4BE09BFFu   /* Vorgabe fuer das aktuelle Level */
#define LABEL_INK 0x0B0B0FFFu
#define BADGE_SIZE 116.f     /* logisch = 174 Geraetepixel, so wie exportiert */

#ifdef KZ_PREVIEW
#define ART "assets/images/"
#define BADGE_FONT "assets/fonts/figtree-600.ttf"
#define REDUCED_FILE "build/preview/reduced_motion.txt"
#else
#define ART "/app0/assets/images/"
#define BADGE_FONT "/app0/assets/fonts/figtree-600.ttf"
#define REDUCED_FILE "/data/juicebox/reduced_motion.txt"
#endif

/* Nach Level sortiert: die Auswahl im Chat endet beim ersten gesperrten. */
static const struct { const char *code; int level; } emojis[] = {
    {":world:",1}, {":juice:",3}, {":think:",5}, {":angel:",7}, {":heartbreak:",10}, {":headphones:",16},
    {":hoodie:",18}, {":mask:",18}, {":peace:",20}, {":crown:",20}, {":cups:",20}, {":smile:",22},
    {":mic:",25}, {":mood:",25}, {":ascended:",30}, {":cassette:",35}, {":lowkey:",40}, {":max:",50}
};
static const int badge_levels[] = {1,5,10,15,20,25,30,35,40,50};
enum { EMOJI_COUNT = sizeof(emojis)/sizeof(emojis[0]), BADGES = sizeof(badge_levels)/sizeof(badge_levels[0]) };
enum { BIG, SMALL, BADGE, BADGE_SMALL, BADGE_BURST, BADGE_MID, KINDS };

/* Je Groesse einmal laden. Fehlt ein Bild, bleibt die Stelle leer. */
static Emblem art_cache[KINDS][EMOJI_COUNT];
static char tried[KINDS][EMOJI_COUNT];
static int selected = -1, reduced = -1;

static const Emblem *art(int kind, int i)
{
    static const int sizes[KINDS] = {120, 45, 174, 54, 256, 111};
    Emblem *e = &art_cache[kind][i];
    if (!tried[kind][i]) {
        char file[96];
        tried[kind][i] = 1;
        snprintf(file, sizeof(file), ART "%s_%02d.png", kind == BADGE_BURST ? "emb256_lvl" : kind >= BADGE ? "emb_lvl" : "emb_emoji", i+1);
        if (!ui_emblem_load(file, sizes[kind], e)) kz_log("[emblem] load failed %s", file);
    }
    return e;
}

int emblem_reduced_motion(void)
{
    if (reduced < 0) {
        FILE *f = fopen(REDUCED_FILE, "rb");
        reduced = f && fgetc(f) == '1';
        if (f) fclose(f);
    }
    return reduced;
}

static float now_seconds(void) { return (float)(sceKernelGetProcessTime() % 3600000000ULL) / 1000000.f; }
static float anim_time(void) { return emblem_reduced_motion() ? -1.f : now_seconds(); }

/* Weicher Ring im Grundton hinter dem Emblem: 1,8-s-Puls 0..12 %. */
static void rim_pulse(const Emblem *e, float cx, float cy, float r)
{
    float s = sinf(now_seconds()*6.2831853f/1.8f);
    int alpha = emblem_reduced_motion() ? 12 : (int)(31*(s > 0 ? s : 0));
    if (alpha) ui_glow(cx, cy, r, (e->hue << 8) | (uint32_t)alpha);
}

/* Mittig zeichnen; nur das fokussierte Emblem schwebt 2 px. */
static void draw_art(const Emblem *e, float cx, float cy, float size, int focused, float t)
{
    float bob = focused && t >= 0 ? sinf(t*3.4f)*2.f : 0;
    ui_emblem(e, cx - size/2, cy - size/2 + bob, t);
}

const char *emoji_code(int i, int level)
{
    return i >= 0 && i < EMOJI_COUNT && emojis[i].level <= level ? emojis[i].code : NULL;
}

void emoji_sized(int i, float x, float y, float size)
{
    if (i >= 0 && i < EMOJI_COUNT) ui_emblem_scaled(art(SMALL, i), x, y, size);
}

void emoji_crown(float x, float y, float size)
{
    for (int i = 0; i < EMOJI_COUNT; i++)
        if (!strcmp(emojis[i].code, ":crown:")) emoji_sized(i, x, y, size);
}

void emoji_small(int i, int x, int y) { emoji_small_focus(i, x, y, 0); }

void emoji_small_focus(int i, int x, int y, int focused)
{
    if (i < 0 || i >= EMOJI_COUNT) return;
    draw_art(art(SMALL, i), x, y, 30, focused, anim_time());
}

static int badge_index(int level)
{
    int i = BADGES-1;
    while (i > 0 && badge_levels[i] > level) i--;
    return i;
}

/* Profil und Listen: ruhig, weil diese Seiten nicht laufend neu gezeichnet werden. */
void badge_small(int level, float x, float y)
{
    ui_emblem(art(BADGE_SMALL, badge_index(level)), x, y, -1.f);
}

void badge_sized(int level, float x, float y, float size)
{
    ui_emblem_scaled(art(BADGE_SMALL, badge_index(level)), x, y, size);
}

/* Figtree liegt nur bis 600 vor; 700 entsteht durch um einen Geraetepixel versetztes Doppeldrucken. */
static void bold_centered(const char *text, float cx, float y, int px, uint32_t color)
{
    ui_text_centered(text, cx, y, px, color);
    ui_text_centered(text, cx + .67f, y, px, color);
}

void badge_text(int level, char out[BADGE_TEXT_CAP])
{
    if (level >= 50) strcpy(out, "LVL 50+ MAX");
    else snprintf(out, BADGE_TEXT_CAP, "LVL %d", level < 1 ? 1 : level);
}

/* ui_text schaltet unter 20 auf leichtere Schnitte. Deshalb Figtree 600
 * einmal gross rastern und die kleinen Baender mit Flaechenmittel zeichnen. */
enum { LINE_W = 320, LINE_H = 40, MASK_W = 52, MASK_H = 14 };
static unsigned char atlas[256*256];
static stbtt_bakedchar glyphs['X'-' '+1];

static int label_font(void)
{
    static int loaded;
    if (!loaded) {
        static unsigned char data[65536];
        FILE *f = fopen(BADGE_FONT, "rb");
        loaded = -1;
        if (f) {
            size_t n = fread(data, 1, sizeof(data), f);
            if (n && feof(f) && !ferror(f))
                loaded = stbtt_BakeFontBitmap(data, 0, 40, atlas, 256, 256, ' ', sizeof(glyphs)/sizeof(*glyphs), glyphs);
            fclose(f);
        }
        if (loaded <= 0) kz_log("[emblem] Figtree 600 fehlt");
    }
    return loaded > 0;
}

typedef struct {
    int level, bw, bh;
    uint32_t ink[MASK_W*MASK_H], white[MASK_W*MASK_H];
    int w, h;
} LabelMask;

static int make_label(LabelMask *m, int level, int bw, int bh)
{
    static unsigned char line[LINE_H][LINE_W];
    char text[BADGE_TEXT_CAP];
    if (!label_font() || bw < 5 || bh < 4 || bw > MASK_W || bh > MASK_H) return 0;
    badge_text(level, text);
    memset(line, 0, sizeof(line));
    int left = LINE_W, top = LINE_H, right = 0, bottom = 0;
    float pen = 0;
    for (const char *p = text; *p; ++p) {
        const stbtt_bakedchar *g = &glyphs[*p-' '];
        int x = (int)lrintf(pen + g->xoff), y = 32 + (int)g->yoff;
        int w = g->x1-g->x0, h = g->y1-g->y0;
        pen += g->xadvance;
        if (!w || !h) continue;
        if (x < 0 || y < 0 || x+w > LINE_W || y+h > LINE_H) return 0;
        if (x < left) left = x;
        if (y < top) top = y;
        if (x+w > right) right = x+w;
        if (y+h > bottom) bottom = y+h;
        for (int j = 0; j < h; ++j)
            memcpy(&line[y+j][x], atlas + (g->y0+j)*256 + g->x0, w);
    }
    int sw = right-left, sh = bottom-top;
    if (sw <= 0 || sh <= 0) return 0;
    /* Je 1 px Kontur, 1 px Fettdruck und mindestens 1 px Polster. */
    float scale = fminf((bw-4.f)/sw, (bh-2.f)/sh);
    int w = (int)lrintf(sw*scale), h = (int)lrintf(sh*scale);
    if (w < 1 || h < 1 || w > sw || h > sh) return 0;
    for (int j = 0; j < h; ++j) {
        int y0 = top+j*sh/h, y1 = top+(j+1)*sh/h;
        for (int i = 0; i < w; ++i) {
            int x0 = left+i*sw/w, x1 = left+(i+1)*sw/w;
            unsigned sum = 0;
            for (int y = y0; y < y1; ++y)
                for (int x = x0; x < x1; ++x) sum += line[y][x];
            unsigned a = sum/((x1-x0)*(y1-y0));
            m->ink[j*w+i] = (a<<24) | (LABEL_INK>>8);
            m->white[j*w+i] = (a<<24) | 0xFFFFFFu;
        }
    }
    m->w = w; m->h = h;
    m->level = level; m->bw = bw; m->bh = bh;
    return 1;
}

static LabelMask *label_mask(int i, int level, int size)
{
    static LabelMask cache[BADGES][2];
    LabelMask *m = &cache[i][size == 111];
    int bw = EMBLEM_LABEL[i][2]*size/1024, bh = EMBLEM_LABEL[i][3]*size/1024;
    if ((m->level != level || m->bw != bw || m->bh != bh) && !make_label(m, level, bw, bh)) return NULL;
    return m;
}

#ifdef KZ_PREVIEW
int badge_label_fits(int level, int device_size)
{
    LabelMask *m = label_mask(badge_index(level), level, device_size);
    return m && m->w+4 <= m->bw && m->h+2 <= m->bh;
}
#endif

static void badge_label(int i, float x, float y, float size, int level, int locked)
{
    int d = (int)lrintf(size*1.5f);
    LabelMask *m = label_mask(i, level, d);
    if (!m) return;
    const short *r = EMBLEM_LABEL[i];
    float cx = lrintf(x*1.5f) + (r[0]+r[2]*.5f)*d/1024.f;
    float cy = lrintf(y*1.5f) + (r[1]+r[3]*.5f)*d/1024.f;
    float tx = lrintf(cx-(m->w+1)*.5f), ty = lrintf(cy-m->h*.5f);
    float w = m->w/1.5f, h = m->h/1.5f, opacity = locked ? .42f : 1.f;
    UiTexture t = {.px = m->ink, .w = m->w, .h = m->h};
    for (int pass = 0; pass <= 1; ++pass) {
        ui_texture(&t, (tx+pass)/1.5f, (ty+1)/1.5f, w, h, opacity*.65f);
        for (int dy = -1; dy <= 1; ++dy)
            for (int dx = -1; dx <= 1; ++dx)
                if (dx || dy) ui_texture(&t, (tx+pass+dx)/1.5f, (ty+dy)/1.5f, w, h, opacity);
    }
    t.px = m->white;
    ui_texture(&t, tx/1.5f, ty/1.5f, w, h, opacity);
    ui_texture(&t, (tx+1)/1.5f, ty/1.5f, w, h, opacity);
}

/* Profil und Level-Kachel: mittlere Groesse mit Schrift, ruhig. */
void badge_labeled(int level, float x, float y)
{
    int i = badge_index(level);
    ui_emblem(art(BADGE_MID, i), x, y, -1.f);
    badge_label(i, x, y, 74, level, 0);
}

/* Ring mit 8 px Abstand, 12 % Schein und die Marke AKTUELL ueber dem Schild. */
static void current_marker(float x, float y, float size)
{
    float left = x + size*.11f - 4, top = y + size*.09f - 6, w = size*.78f + 8, h = size*.84f + 12;
    ui_glow(x + size/2, y + size/2, size*.72f, (ACCENT & 0xFFFFFF00u) | 31);
    ui_round_outline(left, top, w, h, 18, 2, ACCENT);
    const char *word = i18n_lang() == LANG_DE ? "AKTUELL" : "CURRENT";
    float pw = ui_text_width(word, 11) + 16;
    ui_round_rect(x + size/2 - pw/2, top - 10, pw, 17, 8, ACCENT);
    bold_centered(word, x + size/2, top - 8, 11, LABEL_INK);
}

void badge_large(int level, float cx, float cy)
{
    const Emblem *e = art(BADGE, badge_index(level));
    rim_pulse(e, cx, cy, 78);
    draw_art(e, cx, cy, BADGE_SIZE, 0, anim_time());
    badge_label(badge_index(level), cx - BADGE_SIZE/2, cy - BADGE_SIZE/2, BADGE_SIZE, level, 0);
}

/* Ergebnisbildschirm. since = Zeitpunkt des Aufstiegs (0 = keiner): einmaliger 600-ms-Stoss. */
void level_badge(int level, float cx, float cy, uint64_t since)
{
    int i = badge_index(level);
    const Emblem *e = art(BADGE, i);
    float age = since ? (sceKernelGetProcessTime() - since)/600000.f : 1.f;
    if (age < 1 && !emblem_reduced_motion()) {
        float scale = age < .6f ? .96f + .07f*sinf(age/.6f*1.5707963f) : 1.03f - .03f*(age-.6f)/.4f;
        float size = BADGE_SIZE*scale;
        ui_glow(cx, cy, 80 + 70*age, 0xFFFFFF00u | (uint32_t)(150*(1-age)));
        ui_emblem_scaled(art(BADGE_BURST, i), cx - size/2, cy - size/2, size);
        badge_label(i, cx - size/2, cy - size/2, size, level, 0);
        return;
    }
    rim_pulse(e, cx, cy, 78);
    current_marker(cx - BADGE_SIZE/2, cy - BADGE_SIZE/2, BADGE_SIZE);
    draw_art(e, cx, cy, BADGE_SIZE, 0, anim_time());
    badge_label(i, cx - BADGE_SIZE/2, cy - BADGE_SIZE/2, BADGE_SIZE, level, 0);
}

static void save_reduced(void)
{
    FILE *f = fopen(REDUCED_FILE, "wb");
    int ok = f && fputc(reduced ? '1' : '0', f) != EOF;
    if (f && fclose(f)) ok = 0;
    if (!ok) kz_log("[emblem] reducedMotion not saved");
}

void emblems_input(uint32_t pressed, uint32_t repeat)
{
    if (selected < 0) selected = badge_index(level_current());
    if (pressed & ORBIS_PAD_BUTTON_TRIANGLE) { reduced = !emblem_reduced_motion(); save_reduced(); }
    int col = selected < BADGES ? selected : (selected - BADGES) % 9;
    int row = selected < BADGES ? 0 : 1 + (selected - BADGES)/9;
    col += !!(repeat & ORBIS_PAD_BUTTON_RIGHT) - !!(repeat & ORBIS_PAD_BUTTON_LEFT);
    row += !!(repeat & ORBIS_PAD_BUTTON_DOWN) - !!(repeat & ORBIS_PAD_BUTTON_UP);
    row = row < 0 ? 0 : row > 2 ? 2 : row;
    int width = row ? 9 : BADGES;
    col = col < 0 ? 0 : col >= width ? width-1 : col;
    selected = row ? BADGES + (row-1)*9 + col : col;
}

uint32_t emblem_current_hue(void)
{
    /* Koerperfarbe je Abzeichen (wie von tools/emblems.py gemessen); die goldenen Fluegel zaehlen nicht. */
    static const uint32_t body[BADGES] = {0x25E695, 0xC238E6, 0x1E9BE6, 0xE6601E, 0x9A2BE6,
                                          0x1EA0E6, 0xE6401E, 0xE6B91E, 0x9C2BE6, 0xE6C41E};
    return body[badge_index(level_current())];
}

void emoji_overview(void)
{
    int level = level_current();
    float t = anim_time();
    int turn = (int)(now_seconds()/2.4f) % (BADGES + EMOJI_COUNT);  /* gesperrte bleiben still */
    char label[32];
    if (selected < 0) selected = badge_index(level);
    ui_text(T(S_LEVEL), 64, 36, 36, THEME_TEXT, 560);
    level_bar(700, 36, 516, 1);
    ui_text(i18n_lang() == LANG_DE ? "ABZEICHEN" : "BADGES", 64, 94, 17, THEME_BRAND, 300);
    for (int i = 0; i < BADGES; i++) {
        float cx = 122 + 115*i, cy = 198, x = cx - BADGE_SIZE/2, y = cy - BADGE_SIZE/2;
        int open = level >= badge_levels[i], on = selected == i, mine = i == badge_index(level);
        const Emblem *e = art(BADGE, i);
        if (on) ui_round_rect(cx-56, 118, 112, 144, UI_RADIUS, THEME_CARD);
        if (mine) current_marker(x, y, BADGE_SIZE);
        if (open) {
            /* Rechenbudget: nur Fokus, aktuelles Abzeichen und reihum eines bewegen sich. */
            int live = on || mine || i == turn;
            float bob = on && live && t >= 0 ? sinf(t*3.4f)*2.f : 0;
            if (live) rim_pulse(e, cx, cy, 62);
            draw_art(e, cx, cy, BADGE_SIZE, on, live ? t : -1.f);
            badge_label(i, x, y + bob, BADGE_SIZE, mine ? level : badge_levels[i], 0);
        } else {
            ui_emblem_dim(e, x, y, .28f);
            badge_label(i, x, y, BADGE_SIZE, badge_levels[i], 1);
        }
        if (on) ui_round_outline(cx-56, 118, 112, 144, UI_RADIUS, 2, THEME_FOCUS);
    }
    ui_text("EMOJIS", 64, 270, 17, THEME_BRAND, 300);
    for (int i = 0; i < EMOJI_COUNT; i++) {
        float cx = 128 + 128*(i%9), y = 296 + 188*(i/9);
        int open = level >= emojis[i].level, on = selected == BADGES + i;
        const Emblem *e = art(BIG, i);
        ui_round_rect(cx-60, y, 120, 172, UI_RADIUS, open ? THEME_CARD_SEL_DIM : THEME_CARD);
        if (on) ui_round_outline(cx-60, y, 120, 172, UI_RADIUS, 2, THEME_FOCUS);
        if (open) draw_art(e, cx, y+54, 80, on, on || BADGES + i == turn ? t : -1.f);
        else ui_emblem_dim(e, cx-40, y+14, .22f);
        ui_text_centered(emojis[i].code, cx, y+112, 16, open ? THEME_TEXT : THEME_TEXT_DIM);
        snprintf(label, sizeof(label), "Level %d", emojis[i].level);
        ui_text_centered(label, cx, y+142, 15, open ? THEME_BRAND : THEME_TEXT_FAINT);
    }
    ui_draw_footer(i18n_lang() == LANG_DE
        ? (emblem_reduced_motion() ? "Steuerkreuz  Auswählen     Dreieck  Bewegung einschalten     O  Zurück"
                                   : "Steuerkreuz  Auswählen     Dreieck  Bewegung reduzieren     O  Zurück")
        : (emblem_reduced_motion() ? "D-pad  Select     Triangle  Enable motion     O  Back"
                                   : "D-pad  Select     Triangle  Reduce motion     O  Back"), "");
}

void emoji_unlocks(int previous)
{
    int level = level_current(), first = 0, end;
    while (first < EMOJI_COUNT && emojis[first].level <= previous) first++;
    end = first;
    while (end < EMOJI_COUNT && emojis[end].level <= level) end++;
    if (end - first > 9) first = end - 9;
    for (int i = first; i < end; i++) {
        float x = 640 + 62*(2*i-first-end+1);
        draw_art(art(BIG, i), x, 448, 80, 0, anim_time());
        ui_text_centered(emojis[i].code, x, 498, 16, THEME_TEXT);
    }
}
