#include <ctype.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ps5.h>
#include <pthread.h>

#include "i18n.h"
#include "download.h"
#include "json_scan.h"
#include "log.h"
#include "music_api.h"
#include "net.h"
#include "text_input.h"
#include "theme.h"
#include "tracker.h"
#include "ui.h"
#include "vault.h"

#define TRACKER_QUERY_SIZE 384
#define RESPONSE_LIMIT (512 * 1024)

typedef struct { const char *start, *end; } Value;

typedef struct {
    char id[120], title[256], status[32], era[96], version[160];
    char recorded[96], released[96], duration[24];
    int audio, lyrics;
} Song;

typedef struct {
    Song songs[TRACKER_PAGE_SIZE];
    char query[TRACKER_QUERY_SIZE];
    int count, total, offset, next;
} Page;

typedef struct {
    Song song;
    char artist[160], project[160], producers[256], engineers[256];
    int versions;
} Detail;

typedef struct {
    int details, offset;
    char query[TRACKER_QUERY_SIZE];
    char id[120];
} Request;

static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_t worker;
static int busy, ready, result, failed, attempted, editing, selected, expanded;
static unsigned revision;
static Request request;
static Page page, pending_page;
static Detail detail, pending_detail;

#define loc(de, en) KZ_TR(de, en)

static Value field(Value obj, const char *key)
{
    const char *p = obj.start;
    if (!p || p >= obj.end || *p++ != '{') return (Value){0};
    while ((p = js_ws(p, obj.end)) < obj.end && *p == '"') {
        char name[64];
        p = js_string(p, obj.end, name, sizeof(name));
        if (!p) break;
        p = js_ws(p, obj.end);
        if (p >= obj.end || *p != ':') break;
        p = js_ws(p + 1, obj.end);
        const char *next = js_skip_value(p, obj.end);
        if (!next) break;
        if (!strcmp(name, key)) return (Value){p, next};
        p = js_ws(next, obj.end);
        if (p >= obj.end || *p++ != ',') break;
    }
    return (Value){0};
}

static void string_field(Value obj, const char *key, char *out, size_t size)
{
    Value value = field(obj, key);
    out[0] = 0;
    if (value.start && *value.start == '"') js_string(value.start, value.end, out, size);
}

static int number_field(Value obj, const char *key)
{
    Value value = field(obj, key);
    if (!value.start || !isdigit((unsigned char)*value.start)) return 0;
    long n = strtol(value.start, NULL, 10);
    return n >= 0 && n <= INT_MAX ? (int)n : 0;
}

static int true_field(Value obj, const char *key)
{
    Value value = field(obj, key);
    return value.start && value.end - value.start >= 4 && !strncmp(value.start, "true", 4);
}

static int array_next(Value array, const char **cursor, Value *item)
{
    const char *p = *cursor;
    if (!array.start || *array.start != '[') return 0;
    p = js_ws(p ? p : array.start + 1, array.end);
    if (p < array.end && *p == ',') p = js_ws(p + 1, array.end);
    if (p >= array.end || *p == ']') return 0;
    const char *end = js_skip_value(p, array.end);
    if (!end || end <= p) return 0;
    *item = (Value){p, end};
    *cursor = end;
    return 1;
}

static int parse_song(Value obj, Song *song)
{
    string_field(obj, "id", song->id, sizeof(song->id));
    string_field(obj, "title", song->title, sizeof(song->title));
    if (!song->id[0] || !song->title[0]) return 0;
    string_field(obj, "status", song->status, sizeof(song->status));
    string_field(obj, "era", song->era, sizeof(song->era));
    string_field(obj, "versionLabel", song->version, sizeof(song->version));
    string_field(field(obj, "duration"), "text", song->duration, sizeof(song->duration));
    Value dates = field(obj, "dates");
    string_field(field(dates, "recorded"), "text", song->recorded, sizeof(song->recorded));
    string_field(field(dates, "released"), "text", song->released, sizeof(song->released));
    song->audio = true_field(obj, "hasAudio");
    song->lyrics = true_field(obj, "hasLyrics");
    return 1;
}

static int parse_page(Value root, Page *out)
{
    Value items = field(root, "data");
    if (!items.start || *items.start != '[') return 0;
    Value meta = field(root, "meta");
    Value next = field(meta, "next");
    out->total = number_field(meta, "total");
    out->offset = number_field(meta, "offset");
    out->next = next.start && *next.start == '"';
    const char *p = NULL;
    Value item;
    while (out->count < TRACKER_PAGE_SIZE && array_next(items, &p, &item)) {
        Song song = {0};
        if (parse_song(item, &song)) out->songs[out->count++] = song;
    }
    return 1;
}

static void credits(Value list, char *out, size_t size)
{
    const char *p = NULL;
    Value item;
    size_t written = 0;
    while (array_next(list, &p, &item)) {
        char name[96];
        string_field(item, "name", name, sizeof(name));
        if (!name[0]) continue;
        size_t len = strlen(name);
        if (written + (written ? 2 : 0) + len >= size) break;
        if (written) { memcpy(out + written, ", ", 2); written += 2; }
        memcpy(out + written, name, len + 1);
        written += len;
    }
}

static int parse_detail(Value root, Detail *out)
{
    Value obj = field(root, "data");
    if (!parse_song(obj, &out->song)) return 0;
    string_field(obj, "artists", out->artist, sizeof(out->artist));
    string_field(obj, "projectName", out->project, sizeof(out->project));
    Value people = field(obj, "credits");
    credits(field(people, "producers"), out->producers, sizeof(out->producers));
    credits(field(people, "engineers"), out->engineers, sizeof(out->engineers));
    out->versions = number_field(field(obj, "versions"), "count");
    return 1;
}

static int load_request(const Request *req)
{
    char url[1536];
    if (req->details) {
        if (!req->id[0] || strspn(req->id, "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-") != strlen(req->id))
            return -100;
        snprintf(url, sizeof(url), "%s/songs/%s", TRACKER_BASE_URL, req->id);
    } else {
        char encoded[TRACKER_QUERY_SIZE * 3];
        net_url_encode(req->query, encoded, sizeof(encoded));
        snprintf(url, sizeof(url), "%s/songs?limit=%d&offset=%d%s%s", TRACKER_BASE_URL,
                 TRACKER_PAGE_SIZE, req->offset, *encoded ? "&q=" : "", encoded);
    }
    char *json = NULL;
    size_t size = 0;
    int rc = vault_get(url, &json, &size, RESPONSE_LIMIT);
    if (rc) return rc;
    const char *end = json + size;
    Value root = {js_ws(json, end), end};
    int ok;
    if (req->details) {
        pending_detail = (Detail){0};
        ok = parse_detail(root, &pending_detail) && !strcmp(req->id, pending_detail.song.id);
    } else {
        pending_page = (Page){0};
        ok = parse_page(root, &pending_page);
        snprintf(pending_page.query, sizeof(pending_page.query), "%s", req->query);
    }
    free(json);
    return ok ? 0 : -101;
}

static void *load(void *arg)
{
    int rc = load_request(arg);
    pthread_mutex_lock(&lock);
    result = rc;
    ready = 1;
    pthread_mutex_unlock(&lock);
    return NULL;
}

static void start(const char *query, int offset, const char *id)
{
    if (busy) return;
    request = (Request){.details = id != NULL, .offset = offset};
    if (id) snprintf(request.id, sizeof(request.id), "%s", id);
    else snprintf(request.query, sizeof(request.query), "%s", query);
    attempted = 1;
    failed = 0;
    busy = kz_thread_start(&worker, load, &request, KZ_THREAD_STACK, 0) == 0;
    if (!busy) failed = -102;
    revision++;
}

void tracker_enter(void)
{
    if (!attempted) start("", 0, NULL);
}

void tracker_poll(void)
{
    if (editing) {
        char search[TRACKER_QUERY_SIZE];
        int rc = text_input_poll(search, sizeof(search));
        if (rc) editing = 0;
        if (rc > 0) start(search, 0, NULL);
    }
    if (!busy) return;
    pthread_mutex_lock(&lock);
    int finished = ready;
    int rc = result;
    ready = 0;
    pthread_mutex_unlock(&lock);
    if (!finished) return;
    pthread_join(worker, NULL);
    busy = 0;
    failed = rc;
    if (!rc) {
        if (request.details) {
            detail = pending_detail;
            expanded = 1;
        } else {
            page = pending_page;
            selected = expanded = 0;
        }
    }
    revision++;
}

void tracker_shutdown(void)
{
    if (busy) pthread_join(worker, NULL);
}

unsigned tracker_revision(void) { return revision; }
int tracker_loading(void) { return busy; }
const char *tracker_song_id(void) { return page.count ? page.songs[selected].id : NULL; }

int tracker_input(unsigned pressed, unsigned repeat)
{
    if (pressed & PAD_BUTTON_CIRCLE) {
        if (!expanded) return TRACKER_BACK;
        expanded = 0;
        revision++;
        return TRACKER_STAY;
    }
    if (busy) return TRACKER_STAY;
    if ((pressed & PAD_BUTTON_R3) && page.count) return TRACKER_SONG_MENU;
    if (pressed & PAD_BUTTON_TRIANGLE) {
        editing = text_input_open(page.query);
        if (!editing) { failed = -103; revision++; }
        return TRACKER_STAY;
    }
    if ((pressed & PAD_BUTTON_L2) && page.offset > 0) {
        start(page.query, page.offset > TRACKER_PAGE_SIZE ? page.offset - TRACKER_PAGE_SIZE : 0, NULL);
        return TRACKER_STAY;
    }
    if ((pressed & PAD_BUTTON_R2) && page.next && page.offset <= INT_MAX - TRACKER_PAGE_SIZE) {
        start(page.query, page.offset + TRACKER_PAGE_SIZE, NULL);
        return TRACKER_STAY;
    }
    int next = selected + !!(repeat & PAD_BUTTON_DOWN) - !!(repeat & PAD_BUTTON_UP);
    if (next != selected && next >= 0 && next < page.count) {
        selected = next;
        expanded = 0;
        failed = 0;
        revision++;
    }
    if (pressed & PAD_BUTTON_CROSS) {
        if (page.count) start(NULL, 0, page.songs[selected].id);
        else start(page.query, 0, NULL);
    }
    return (pressed & PAD_BUTTON_SQUARE) && page.count ? TRACKER_PLAY : TRACKER_STAY;
}

static void title_key(const char *title, char *out, size_t cap)
{
    size_t n = 0;
    for (const unsigned char *p = (const unsigned char *)title; *p && n + 1 < cap; p++)
        if (isalnum(*p) || *p >= 128) out[n++] = (char)tolower(*p);
    out[n] = 0;
}

static int matches_release(const Song *song, const ApiTrack *track)
{
    const char *separator = strstr(song->version, " · ");
    if (!separator) return 1;
    char release[sizeof(song->version)];
    snprintf(release, sizeof(release), "%.*s", (int)(separator - song->version), song->version);
    char expected[sizeof(release)], album[sizeof(track->era)];
    title_key(release, expected, sizeof(expected));
    if (!strcmp(expected, "single")) return strstr(track->path, "Singles & Features/") != NULL;
    title_key(track->era, album, sizeof(album));
    return expected[0] && !strcmp(expected, album);
}

int tracker_audio_index(const ApiTrack *tracks, int count)
{
    if (!page.count) return -1;
    const Song *song = &page.songs[selected];
    for (int i = 0; i < count; ++i)
        if (!strcmp(song->id, tracks[i].vault_id)) return i;
    if (!song->audio) return -1;
    int released = !strcmp(song->status, "released");
    const char *prefix = released ? API_RELEASED_ROOT :
                         !strcmp(song->status, "leaked") ? "Compilation/2. Unreleased Discography/" : NULL;
    if (!prefix) return -1;
    size_t prefix_size = strlen(prefix);
    char title[256];
    title_key(song->title, title, sizeof(title));
    if (!*title) return -1;
    int match = -1;
    for (int i = 0; i < count; i++) {
        const char *relative = download_relative_path(tracks[i].path);
        if (!strncmp(relative, "Compilation/", sizeof("Compilation/") - 1) &&
            strncmp(relative, prefix, prefix_size)) continue;
        char candidate[256];
        title_key(tracks[i].title, candidate, sizeof(candidate));
        if (strcmp(title, candidate)) continue;
        if (released && !matches_release(song, &tracks[i])) continue;
        if (match >= 0) return -1;
        match = i;
    }
    return match >= 0 ? match : music_match_title(tracks, count, song->title, released);
}

static const char *status_label(const char *status)
{
    if (!strcmp(status, "released")) return loc("Veröffentlicht", "Released");
    if (!strcmp(status, "leaked")) return loc("Unreleased", "Unreleased");
    if (!strcmp(status, "unsurfaced")) return loc("Noch unveröffentlicht", "Unsurfaced");
    if (!strcmp(status, "session")) return "Session";
    return loc("Sonstiges", "Miscellaneous");
}

static void detail_line(const char *label, const char *value, float x, float *y, float width)
{
    if (!*value) return;
    ui_text(label, x, *y, 14, THEME_TEXT_DIM, width);
    ui_text(value, x, *y + 17, 16, THEME_TEXT, width);
    *y += 39;
}

int tracker_cover_paths(char paths[][128], const char **out)
{
    for (int i = 0; i < page.count; i++) {
        snprintf(paths[i], 128, "@id:%s", page.songs[i].id);
        out[i] = paths[i];
    }
    return page.count;
}

void tracker_draw(int focused, int playable, const UiTexture *covers)
{
    const float x = UI_PAD, right = UI_W - UI_PAD;
    const float detail_x = 800, detail_w = right - detail_x;
    ui_text(T(S_TAB_TRACKER), x, 104, 28, THEME_TEXT, 620);
    ui_text_right("juicewrld.io", right, 115, 16, THEME_ACCENT);
    ui_round_rect(x, 144, detail_x - x - 16, 41, 9, THEME_PANEL_SOFT);
    ui_text(page.query[0] ? page.query : loc("Songs und Versionen suchen", "Search songs and versions"),
            x + 17, 154, 18, THEME_TEXT, detail_x - x - 70);
    if (page.count) {
        char positions[64];
        snprintf(positions, sizeof(positions), "%d–%d / %d", page.offset + 1, page.offset + page.count, page.total);
        ui_text_right(positions, right, 157, 15, THEME_TEXT_DIM);
    }
    ui_panel(x, 195, detail_x - x - 16, 423);
    ui_panel(detail_x, 195, detail_w, 423);
    for (int i = 0; i < page.count; i++) {
        const Song *song = &page.songs[i];
        float y = 201 + i * 51;
        if (i == selected) {
            ui_round_rect(x + 7, y, detail_x - x - 30, 48, 9, THEME_CARD_SEL);
            if (focused) ui_round_outline(x + 7, y, detail_x - x - 30, 48, 9, 2, THEME_FOCUS);
        }
        ui_draw_track_cover(&covers[i], song->title, song->era, x + 14, y + 6, 36);
        ui_text(song->title, x + 61, y + 5, 17, THEME_TEXT, 390);
        char line[280];                         /* Ära, Version und Status stehen direkt beim Titel */
        snprintf(line, sizeof(line), "%s%s%s  ·  ", song->era, *song->era && *song->version ? "  ·  " : "", song->version);
        float at = x + 61;
        if (*song->era || *song->version) at += ui_text(line, at, y + 26, 14, THEME_TEXT_DIM, 480);
        ui_text(status_label(song->status), at, y + 26, 14, THEME_ACCENT, detail_x - 34 - at);
    }
    if (!page.count && !busy && !failed)
        ui_text(loc("Keine Treffer", "No matches"), x + 22, 231, 21, THEME_TEXT_DIM, 550);
    if (failed || busy) {
        char message[96];
        if (busy) snprintf(message, sizeof(message), "%s", loc("Tracker-Daten werden geladen …", "Loading tracker data …"));
        else if (failed == -429)
            snprintf(message, sizeof(message), "%s", loc("Zu viele Anfragen. Kurz warten.", "Too many requests. Try again shortly."));
        else snprintf(message, sizeof(message), "%s (%d)", loc("Tracker nicht erreichbar", "Tracker request failed"), failed);
        ui_text(message, detail_x + 19, 215, 17, THEME_TEXT_DIM, detail_w - 38);
        if (!page.count) return;
    }
    if (!page.count) return;
    const Song *song = expanded ? &detail.song : &page.songs[selected];
    float y = failed || busy ? 243 : 213;
    ui_draw_track_cover(&covers[selected], song->title, song->era, detail_x + 20, y, 73);
    ui_text(song->title, detail_x + 106, y + 3, 21, THEME_TEXT, detail_w - 125);
    if (covers[selected].cover_source == COVER_FAMILY)
        ui_text(T(S_FAMILY_COVER), detail_x + 106, y + 40, 13, THEME_TEXT_DIM, detail_w - 125);
    y += 86;
    float col = detail_x + 20, width = detail_w - 40;
    detail_line(loc("Version", "Version"), song->version, col, &y, width);
    detail_line(loc("Ära", "Era"), song->era, col, &y, width);
    detail_line(loc("Aufnahme", "Recorded"), song->recorded, col, &y, width);
    if (expanded) {
        detail_line(loc("Produktion", "Producers"), detail.producers, col, &y, width);
        detail_line(loc("Toningenieur", "Engineers"), detail.engineers, col, &y, width);
        if (detail.versions > 0) {
            char count[24];
            snprintf(count, sizeof(count), "%d", detail.versions);
            detail_line(loc("Versionen im Tracker", "Versions in tracker"), count, col, &y, width);
        }
    } else {
        detail_line(loc("Veröffentlicht", "Released"), song->released, col, &y, width);
        detail_line(loc("Laufzeit", "Duration"), song->duration, col, &y, width);
    }
    if (playable) ui_key_hints(loc("Viereck  In JuiceBox abspielen", "Square  Play in JuiceBox"), col, 583, col + width);
    else ui_text(loc("Keine eindeutige Audiodatei im Katalog", "No unique audio match in library"), col, 583, 15, THEME_TEXT_DIM, width);
}

