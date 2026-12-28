#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "extras.h"
#include "browse.h"
#include "download.h"
#include "theme.h"
#include "i18n.h"

static BrowseEntry albums[256];
static int total, target, started, stick_dir;
static float camera, origin;
static double transition;
static int destination, first_album, loaded_slots;
static UiTexture *tiles;
static uint64_t next_move;

/* Read only the catalogue, never reset the carousel or its cover window. */
int universe_album_count(const ApiTrack *tracks, int n, int *index)
{
    static uintptr_t cached;
    static int length, count;
    if (!tracks || n <= 0) { *index = 0; return 0; }
    if (cached != (uintptr_t)tracks || length != n) {
        BrowseEntry *list = malloc(sizeof(albums));
        if (!list) { *index = 0; return 0; }
        count = browse_list(tracks, n, API_RELEASED_ROOT, list, 256);
        while (count && !list[count-1].is_dir) --count;
        free(list);
        cached = (uintptr_t)tracks;
        length = n;
    }
    *index = !count ? 0 : total == count && target < count ? target+1 : 1;
    return count;
}

void universe_enter(const ApiTrack *tracks, int n)
{
    total = browse_list(tracks, n, API_RELEASED_ROOT, albums, 256);
    while (total && !albums[total-1].is_dir) --total;
    /* Catalogue folder numbers can skip releases. Display only the title. */
    for (int i = 0; i < total; i++) {
        char *name = albums[i].name;
        size_t digits = strspn(name, "0123456789");
        if (digits && !strncmp(name+digits, ". ", 2) && name[digits+2])
            memmove(name, name+digits+2, strlen(name+digits+2)+1);
    }
    started = stick_dir = target = 0;
    camera = origin = 0;
    destination = first_album = loaded_slots = 0;
    transition = -1;
    next_move = 0;
}

void universe_move(int dx, int dy)
{
    if (!total) return;
    int index = target + (dx ? dx : dy*3);
    if (index < 0) index = 0;
    if (index >= total) index = total-1;
    if (index != target) started = 0;
    target = index;
}

void universe_stick(int x, int y, uint64_t now)
{
    int dir = abs(x) > abs(y) ? (x > 55) - (x < -55) : 3*((y > 55) - (y < -55));
    if (dir && (dir != stick_dir || now >= next_move)) {
        universe_move(dir%3, dir/3);
        next_move = now + 280000;
    }
    stick_dir = dir;
}

int universe_size(void) { return total ? albums[target].count : 0; }
void universe_result(int ok) { started = ok ? 1 : -1; }

int universe_queue(const ApiTrack *tracks, int n, ApiTrack *out, int capacity)
{
    if (!total || albums[target].count > capacity) return 0;
    int count = 0;
    const char *path = albums[target].path;
    size_t len = strlen(path);
    for (int i = 0; i < n && count < capacity; i++)
        if (!strncmp(download_relative_path(tracks[i].path), path, len))
            out[count++] = tracks[i];
    return count;
}

/* Keep a window wider than the row so normal moves reuse in-flight requests. */
int universe_paths(const char **paths, int capacity, UiTexture *covers)
{
    tiles = covers;
    loaded_slots = total < capacity ? total : capacity;
    int center = (int)(camera+.5f);
    if (center < first_album+3 || center >= first_album+loaded_slots-3) {
        first_album = center-loaded_slots/2;
        if (first_album > total-loaded_slots) first_album = total-loaded_slots;
        if (first_album < 0) first_album = 0;
    }
    for (int i = 0; i < loaded_slots; i++) paths[i] = albums[first_album+i].path;
    return loaded_slots;
}

static void advance_camera(double time)
{
    if (destination != target) {
        origin = camera;
        destination = target;
        transition = time;
    }
    float t = fmin(1.0, fmax(0.0, (time-transition)/.30));
    camera = destination + (origin-destination)*(1-t)*(1-t)*(1-t);
}

/* Farbe des mittleren Covers fuer den Hintergrund. */
uint32_t universe_hue(void)
{
    static const uint32_t *seen;
    static uint32_t hue;
    int i = target - first_album;
    const UiTexture *t = tiles && i >= 0 && i < loaded_slots ? &tiles[i] : NULL;
    if (!t || !t->px) return hue;
    if (t->px != seen) { seen = t->px; hue = ui_dominant(t->px, t->w*t->h); }
    return hue;
}

void universe_draw(double time)
{
    advance_camera(time);
    ui_text(T(S_SPACE), 34, 26, 28, THEME_BRAND, 480);
    if (!total) ui_text_centered(T(S_SPACE_EMPTY), 640, 320, 26, THEME_TEXT);
    for (int i = 0; i < loaded_slots; i++) {
        float d = first_album+i-camera, a = fabsf(d);
        if (a >= 3) continue;
        float inner = fminf(1, a), outer = fmaxf(0, a-1);
        float size = 368-138*inner-70*fminf(1, outer);
        float x = 640+copysignf(325*inner+218*outer,d)-size/2;
        float y = 306-size/2;
        float opacity = (1-.36f*inner-.26f*fminf(1,outer))*fminf(1,3-a);
        for (int band = 0; band < 14; band++)               /* weicher Schatten unter dem Cover */
            ui_rect(x+4+band*.6f, y+size+band, size-8-band*1.2f, 1,
                    THEME_SHADOW | (unsigned)((14-band)*(14-band)*.4f*opacity));
        if (tiles[i].px) ui_album_cover(&tiles[i], x, y, size, opacity);
        else ui_rect(x, y, size, size, (THEME_TRACK_BG & ~255u) | (unsigned)(175*opacity));
    }
    if (total) {
        char label[32];
        snprintf(label, sizeof(label), "%d / %d", target+1, total);
        float w = fminf(1100, ui_text_width(albums[target].name, 34));
        ui_text(albums[target].name, 640-w/2, 531, 34, THEME_TEXT, 1100);
        ui_text_centered(label, 640, 587, 19, THEME_TEXT_DIM);
        if (started) ui_text_centered(T(started > 0 ? S_SPACE_PLAY : S_PROFILE_UNAVAILABLE), 640, 634, 18, THEME_ACCENT);
    }
    ui_draw_footer(T(S_SPACE_KEYS), "");
}
