#include <stdio.h>
#include <limits.h>
#include "i18n.h"
#include "level.h"
#include "ui.h"
#include "theme.h"
#include "log.h"

#ifdef KZ_PREVIEW
#include <windows.h>
#define XP_FILE "build/preview/level.txt"
#else
#define XP_FILE JB_DATA_DIR "/level.txt"
#endif

static int xp = -1;

int level_read(const char *file)
{
    FILE *f = fopen(file, "rb");
    if (!f) return 0;
    char buf[12];
    size_t n = fread(buf, 1, sizeof(buf), f);
    int ok = feof(f) && !ferror(f);
    fclose(f);
    if (n && buf[n-1] == '\n') n--;
    if (!ok || !n || n > 10) return 0;
    int value = 0;
    for (size_t i = 0; i < n; i++) {
        int d = buf[i] - '0';
        if (d < 0 || d > 9 || value > (INT_MAX-d)/10) return 0;
        value = value*10+d;
    }
    return value;
}

static int load_xp(void) { return level_read(XP_FILE); }

static int threshold(int level) { return 40*level*(level-1); }

int level_current(void)
{
    if (xp < 0) xp = load_xp();
    int level = 1;
    while (level < 50 && xp >= threshold(level+1)) level++;
    return level;
}

const char *level_file(void) { return XP_FILE; }
int level_xp(void) { return xp < 0 ? xp = load_xp() : xp; }
void level_reload(void) { xp = -1; }

int level_award(int points)
{
    if (xp < 0) xp = load_xp();
    if (points <= 0) return 1;
    int next = points > INT_MAX-xp ? INT_MAX : xp+points;
    FILE *f = fopen(XP_FILE ".tmp", "wb");
    int ok = f && fprintf(f, "%d\n", next) > 0;
    if (f && fclose(f)) ok = 0;
#ifdef KZ_PREVIEW
    /* Windows CRT rename cannot replace an existing destination. */
    if (ok) ok = MoveFileExA(XP_FILE ".tmp", XP_FILE, MOVEFILE_REPLACE_EXISTING);
#else
    if (ok) ok = rename(XP_FILE ".tmp", XP_FILE) == 0;
#endif
    if (!ok) {
        remove(XP_FILE ".tmp");
        kz_log("[quiz] XP write failed");
        return 0;
    }
    xp = next;
    return 1;
}

float level_progress(void)
{
    int l = level_current(), start = threshold(l);
    return l == 50 ? 1.f : (float)(xp-start)/(threshold(l+1)-start);
}

float level_fill(void)
{
    int l = level_current();
    return l == 50 ? 1.f : (float)xp/threshold(l+1);
}

void level_bar(float x, float y, float width, int details)
{
    int l = level_current(), end = threshold(l+1);
    float progress = level_fill();
    char label[48];
    snprintf(label, sizeof(label), KZ_TR("Level %d", "Level %d"), l);
    ui_text(label, x, y, 21, THEME_BRAND, width);
    if (details) {
        if (l == 50) snprintf(label, sizeof(label), "%d XP   MAX", xp);
        else snprintf(label, sizeof(label), "%d / %d XP", xp, end);
        ui_text_right(label, x+width, y, 21, THEME_TEXT_DIM);
    }
    ui_round_rect(x, y+34, width, 8, 4, THEME_TRACK_BG);
    float fill = width*progress;
    if (fill >= 1) ui_round_rect(x, y+34, fill, 8, fill < 8 ? fill/2 : 4, THEME_ACCENT);
}
