#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <ps5.h>

#include "charts.h"
#include "home.h"
#include "i18n.h"
#include "json_scan.h"
#include "log.h"
#include "music_api.h"
#include "net.h"
#include "theme.h"

enum { LIMIT = 25, ROWS = 7 };
typedef HomeEntry Entry;

typedef struct {
    Entry daily, rows[LIMIT];
    int count;
    uint64_t daily_until, rows_until;
} Page;

static Page page, pending;
static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_t worker;
static int busy, ready, selected, first;
static unsigned revision;

static void read_text(const char *obj, const char *end, const char *key, char *out, size_t size)
{
    const char *p = js_field(obj, end, key);
    if (!p || !js_string(p, end, out, size)) out[0] = 0;
}

static int number(const char *obj, const char *end, const char *key)
{
    const char *p = js_field(obj, end, key);
    int n = 0;
    while (p && p < end && *p >= '0' && *p <= '9') {
        int digit = *p++ - '0';
        if (n > (INT_MAX - digit) / 10) return 0;
        n = n * 10 + digit;
    }
    return n;
}

static int parse(const char *json, const char *end, Entry *out, int daily)
{
    const char *root = js_ws(json, end);
    const char *stop = js_skip_value(root, end);
    if (!stop || stop[-1] != '}' || js_ws(stop, end) != end) return 0;
    const char *data = js_field(root, stop, "data");
    if (!data || *data != '[') return 0;
    const char *p = js_ws(data + 1, stop);
    int count = 0;
    while (p < stop && *p == '{' && count < (daily ? 1 : LIMIT)) {
        const char *next = js_skip_value(p, stop);
        if (!next || next[-1] != '}') return 0;
        const char *song = js_field(p, next, "song");
        Entry e = {0};
        char status[32];
        read_text(song, next, "id", e.id, sizeof(e.id));
        read_text(song, next, "title", e.title, sizeof(e.title));
        read_text(song, next, "era", e.era, sizeof(e.era));
        read_text(song, next, "status", status, sizeof(status));
        e.released = !strcmp(status, "released");
        if (daily) {
            read_text(p, next, "day", e.day, sizeof(e.day));
        } else {
            e.rank = number(p, next, "rank");
            e.previous = number(p, next, "previousRank");
            const char *plays = js_field(p, next, "plays");
            e.has_plays = plays && plays < next && *plays >= '0' && *plays <= '9';
            e.plays = number(p, next, "plays");
            const char *audio = js_field(song, next, "hasAudio");
            e.has_audio = audio && next - audio >= 4 && !memcmp(audio, "true", 4);
        }
        if (*e.id && *e.title && (daily || e.rank)) out[count++] = e;
        if (daily) break;
        p = js_ws(next, stop);
        if (p == stop || *p != ',') break;
        p = js_ws(p + 1, stop);
    }
    return count;
}

#include "home_cache.inc"

static int fetch(int daily, Entry *out)
{
    const char *url = daily ? TRACKER_BASE_URL "/daily?limit=1" : TRACKER_BASE_URL "/charts?limit=25";
    char *json = NULL;
    size_t size = 0;
    int count = 0;
    if (!net_get(url, &json, &size, HOME_LIMIT) && json && size)
        count = parse(json, json + size, out, daily);
    if (count) home_cache_save(daily, json, size);
    free(json);
    return count;
}

/* Only the worker accesses pending between start and join. */
static void *load(void *arg)
{
    (void)arg;
    static uint64_t next_request;
    for (int daily = 1; daily >= 0; daily--) {
        uint64_t *until = daily ? &pending.daily_until : &pending.rows_until;
        uint64_t now = sceKernelGetProcessTime();
        if (now < *until) continue;
        Entry *out = daily ? &pending.daily : pending.rows;
        uint64_t ttl = HOME_TTL * 1000000ULL;
        int n = home_cache_read(daily, out, &ttl);
        if (!n) {
            if (now < next_request) sceKernelUsleep((unsigned)(next_request - now));
            next_request = sceKernelGetProcessTime() + 1000000;
            n = fetch(daily, out);
        }
        if (!daily) pending.count = n;
        if (daily && !n) pending.daily = (Entry){0};
        *until = n ? sceKernelGetProcessTime() + ttl : 0;
    }
    pthread_mutex_lock(&lock);
    ready = 1;
    pthread_mutex_unlock(&lock);
    return NULL;
}

void charts_enter(void)
{
    uint64_t now = sceKernelGetProcessTime();
    if (busy || (now < page.daily_until && now < page.rows_until)) return;
    pending = page;
    busy = kz_thread_start(&worker, load, NULL, KZ_THREAD_STACK, 0) == 0;
    revision++;
}

void charts_poll(void)
{
    if (!busy) return;
    pthread_mutex_lock(&lock);
    int done = ready;
    ready = 0;
    pthread_mutex_unlock(&lock);
    if (!done) return;
    pthread_join(worker, NULL);
    busy = 0;
    page = pending;
    if (selected > page.count) selected = page.count ? page.count : 1;
    if (first + ROWS > page.count) first = page.count > ROWS ? page.count - ROWS : 0;
    revision++;
}

void charts_shutdown(void)
{
    if (busy) pthread_join(worker, NULL);
    ready = busy = 0;
}

unsigned charts_revision(void) { return revision; }

int charts_loading(void) { return busy; }

const HomeEntry *charts_home(int slot)
{
    if (slot == -1) return *page.daily.id ? &page.daily : NULL;
    return slot >= 0 && slot < HOME_TOP && slot < page.count ? &page.rows[slot] : NULL;
}

static const Entry *current(void)
{
    if (!selected) return page.daily.id[0] ? &page.daily : NULL;
    return page.count ? &page.rows[selected - 1] : NULL;
}

const char *charts_hints(void)
{
    return T(current() ? S_H_CHARTS : S_H_CHARTS_RETRY);
}

int charts_input(unsigned pressed, unsigned repeat)
{
    if (pressed & PAD_BUTTON_CIRCLE) return CHARTS_BACK;
    int next = selected + !!(repeat & PAD_BUTTON_DOWN) - !!(repeat & PAD_BUTTON_UP);
    if (next != selected && next >= 0 && next <= (page.count ? page.count : 1)) {
        selected = next;
        if (selected <= first) first = selected ? selected - 1 : 0;
        if (selected > first + ROWS) first = selected - ROWS;
        revision++;
    }
    if (pressed & PAD_BUTTON_CROSS) {
        if (current()) return CHARTS_PLAY;
        charts_enter();
    }
    return CHARTS_STAY;
}

int charts_audio_index(const ApiTrack *tracks, int count)
{
    const Entry *e = current();
    return e ? music_match_title(tracks, count, e->title, e->released) : -1;
}

int charts_radio_indices(const ApiTrack *tracks, int count, int *out, int capacity)
{
    int used = 0;
    for (int i = 0; i < page.count && used < capacity; i++) {
        const Entry *entry = &page.rows[i];
        int index = music_match_title(tracks, count, entry->title, entry->released);
        if (index >= 0) out[used++] = index;
    }
    return used;
}

int charts_cover_paths(char paths[][128], const char **out)
{
    int n = 0;
    if (*page.daily.id) {
        snprintf(paths[n], 128, "@id:%s", page.daily.id);
        out[n] = paths[n];
        n++;
    }
    for (int i = first; i < page.count && i < first + ROWS; i++, n++) {
        snprintf(paths[n], 128, "@id:%s", page.rows[i].id);
        out[n] = paths[n];
    }
    return n;
}

static void trend(const Entry *e, float x, float y)
{
    int delta = e->previous - e->rank;
    if (!e->previous || !delta) {
        ui_text("–", x, y, 16, THEME_TEXT_FAINT, 24);
        return;
    }
    uint32_t color = delta > 0 ? 0x9CC07AFFu : THEME_ROSE;
    /* The bundled font does not guarantee triangle glyphs. */
    for (int i = 0; i < 7; i++)
        ui_rect(x + 6 - i, y + 5 + (delta > 0 ? i : 6 - i), 1 + 2*i, 1, color);
    char value[16];
    snprintf(value, sizeof(value), "%d", abs(delta));
    ui_text(value, x + 19, y, 15, color, 48);
}

void charts_draw(int focused, const UiTexture *covers)
{
    const float x = UI_PAD, r = UI_W - UI_PAD, w = r - x;
    const Entry *d = &page.daily;
    const char *message = T(busy ? S_CHARTS_LOADING : S_CHARTS_ERROR);
    ui_text(T(S_TAB_CHARTS), x, 104, 28, THEME_TEXT, 600);
    ui_text_right("juicewrld.io", r, 115, 16, THEME_ACCENT);
    ui_round_rect(x, 144, w, 90, 12, selected ? THEME_PANEL : THEME_CARD_SEL);
    if (!selected && focused) ui_round_outline(x, 144, w, 90, 12, 2, THEME_FOCUS);
    float left = x + (*d->id ? 109 : 20);
    ui_text(T(S_CHARTS_DAILY), left, 153, 16, THEME_ACCENT, 520);
    if (*d->id) {
        ui_draw_track_cover(covers++, d->title, d->era, x + 12, 151, 76);
        ui_text(d->title, left, 173, 24, THEME_TEXT, 685);
        ui_text(d->era, left, 206, 16, THEME_TEXT_DIM, 685);
        ui_text(d->day, r - 184, 180, 17, THEME_TEXT_DIM, 160);
    } else ui_text(message, left, 184, 19, THEME_TEXT_DIM, 780);

    ui_panel(x, 244, w, 374);
    ui_text("#", x + 24, 251, 15, THEME_TEXT_DIM, 28);
    ui_text(T(S_CHARTS_TITLE), x + 106, 251, 15, THEME_TEXT_DIM, 350);
    ui_text(T(S_CHARTS_ERA), 795, 251, 15, THEME_TEXT_DIM, 170);
    ui_text_right(T(S_CHARTS_PLAYS), 1135, 251, 15, THEME_TEXT_DIM);
    ui_text(KZ_TR("Trend", "Trend"), 1160, 251, 15, THEME_TEXT_DIM, 60);
    if (!page.count) {
        if (selected && focused) ui_round_outline(x + 8, 276, w - 16, 48, 9, 2, THEME_FOCUS);
        ui_text(message, x + 22, 289, 18, THEME_TEXT_DIM, 800);
    }
    for (int i = 0; i < ROWS && first + i < page.count; i++) {
        const Entry *e = &page.rows[first + i];
        float y = 275 + 48*i;
        if (selected == first + i + 1) {
            ui_round_rect(x + 7, y, w - 18, 46, 9, THEME_CARD_SEL);
            if (focused) ui_round_outline(x + 7, y, w - 18, 46, 9, 2, THEME_FOCUS);
        }
        char value[16];
        snprintf(value, sizeof(value), "%d", e->rank);
        ui_text_right(value, x + 43, y + 13, 17, THEME_ACCENT);
        ui_draw_track_cover(&covers[i], e->title, e->era, x + 57, y + 5, 36);
        ui_text(e->title, x + 106, y + 12, 18, THEME_TEXT, 425);
        ui_text(*e->era ? e->era : "–", 795, y + 14, 15, THEME_TEXT_DIM, 200);
        snprintf(value, sizeof(value), "%d", e->plays);
        ui_text_right(e->has_plays ? value : "–", 1135, y + 13, 16, THEME_TEXT);
        trend(e, 1160, y + 14);
    }
    if (page.count > ROWS)
        ui_round_rect(r - 7, 275 + 336.f * first / page.count, 3, 336.f * ROWS / page.count, 1, THEME_ACCENT);
}
