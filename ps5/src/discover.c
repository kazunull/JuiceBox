#include <ctype.h>
#include <limits.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ps5.h>

#include "api.h"
#include "discover.h"
#include "i18n.h"
#include "json_scan.h"
#include "log.h"
#include "net.h"
#include "text_input.h"
#include "theme.h"
#include "ui.h"
#include "vault.h"

#define ROUTE_SIZE 2048
#define INPUT_SIZE 512
#define ROWS 500
#define PAGE_VISIBLE 8
#define BODY_LIMIT (2u * 1024u * 1024u)

enum { MUSIC, ARCHIVE, ACTIVITY, SONG, CATEGORY_COUNT };
enum {
    SONGS, RANDOM, ERAS, ERA, PROJECTS, PROJECT, PEOPLE, PERSON, SEARCH, STATS,
    SNIPPETS, SNIPPET, LEAKERS, LEAKER, BUYS, BUY, BUY_LIVE, BUY_STATS,
    UPDATES, DAILY, CHARTS, LIVE,
    DETAIL, LYRICS, SONG_STATS, SONG_COMMENTS, FILES, LINKS, FEATURE_COUNT
};

typedef struct {
    const char *de, *en, *route, *defaults;
    int category, related;
} Feature;

/* A destination of -1 means the selected entry expands in place. */
static const Feature features[FEATURE_COUNT] = {
    [SONGS]         = {"Titelliste",       "Songs",          "/songs",                 "limit=12", MUSIC, DETAIL},
    [RANDOM]        = {"Zufälliger Titel", "Random song",    "/songs/random",          "", MUSIC, DETAIL},
    [ERAS]          = {"Epochen",         "Eras",           "/eras",                  "", MUSIC, ERA},
    [ERA]           = {"Epoche im Detail","Era detail",     "/eras/{id}",             "", MUSIC, -1},
    [PROJECTS]      = {"Veröffentlichungen","Releases",     "/projects",              "", MUSIC, PROJECT},
    [PROJECT]       = {"Release im Detail","Release detail","/projects/{id}",        "", MUSIC, -1},
    [PEOPLE]        = {"Produzenten & Crew","People",       "/people",                "limit=12", MUSIC, PERSON},
    [PERSON]        = {"Person im Detail","Person detail",  "/people/{id}",           "", MUSIC, -1},
    [SEARCH]        = {"Katalogsuche",    "Catalog search",  "/search",                "limit=12", MUSIC, -1},
    [STATS]         = {"Katalogzahlen",   "Catalog totals",  "/stats",                 "", MUSIC, -1},
    [SNIPPETS]      = {"Snippets",        "Snippets",        "/snippets",              "limit=12", ARCHIVE, SNIPPET},
    [SNIPPET]       = {"Snippet im Detail","Snippet detail","/snippets/{id}",         "", ARCHIVE, -1},
    [LEAKERS]       = {"Leak-Archiv",     "Leaker archive",  "/leakers",               "limit=12", ARCHIVE, LEAKER},
    [LEAKER]        = {"Leak-Historie",   "Leaker detail",   "/leakers/{id}",          "", ARCHIVE, -1},
    [BUYS]          = {"Groupbuy-Archiv", "Group buy history","/groupbuys",            "limit=12", ARCHIVE, BUY},
    [BUY]           = {"Groupbuy im Detail","Group buy detail","/groupbuys/{id}",     "", ARCHIVE, -1},
    [BUY_LIVE]      = {"Laufender Groupbuy","Current group buy","/groupbuys/live",    "", ARCHIVE, BUY},
    [BUY_STATS]     = {"Groupbuy-Zahlen", "Group buy stats",  "/groupbuys/stats",       "", ARCHIVE, -1},
    [UPDATES]       = {"Neue Einträge",   "Updates",         "/updates",               "limit=12", ACTIVITY, DETAIL},
    [DAILY]         = {"Tägliche Songs",  "Daily songs",     "/daily",                 "limit=12", ACTIVITY, DETAIL},
    [CHARTS]        = {"Charts",         "Charts",          "/charts",                "limit=12", ACTIVITY, DETAIL},
    [LIVE]          = {"Gerade gehört",  "Listening now",   "/live",                  "", ACTIVITY, DETAIL},
    [DETAIL]        = {"Songdetails",    "Song details",     "/songs/{id}",            "", SONG, -1},
    [LYRICS]        = {"Songtext",       "Lyrics",           "/songs/{id}/lyrics",     "", SONG, -1},
    [SONG_STATS]    = {"Songstatistik",   "Song stats",      "/songs/{id}/stats",      "", SONG, -1},
    [SONG_COMMENTS] = {"Songkommentare", "Song comments",    "/songs/{id}/comments",   "limit=12", SONG, -1},
    [FILES]         = {"Songdateien",    "Song files",       "/songs/{id}/files",      "", SONG, -1},
    [LINKS]         = {"YouTube & SoundCloud","Song links",  "/songs/{id}/links",      "", SONG, -1},
};

typedef struct { const char *p, *end; } Value;
typedef struct {
    Value value;
    char name[192], sub[130], id[128];
} Row;

static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_t worker;
static int category, feature, position, row_at, list_top, view_top, reading, result_focus;
static int busy, ready, result, error, editing, done, fetched_feature;
static unsigned revision;
static char *body, *worker_body;
static char query[INPUT_SIZE], song_id[128], row_id[128], request_url[ROUTE_SIZE];
static char pending_song[128];
static char next_url[ROUTE_SIZE], prev_url[ROUTE_SIZE];
static int lyric_timing;
static Row rows[ROWS];
static Value data;
static int row_count;

typedef struct {
    char *body;
    char query[INPUT_SIZE], song_id[128], row_id[128];
    int category, feature, position, row, scroll;
} DiscoverPage;

static DiscoverPage history[5];
static int history_count;

static void pick(int next);

static void clear_history(void)
{
    while (history_count > 0) free(history[--history_count].body);
}

#define loc(de, en) KZ_TR(de, en)
static const char *name(int i) { return loc(features[i].de, features[i].en); }

static int next_value(Value container, const char **at, char *key, size_t key_size, Value *out)
{
    const char *p = *at;
    if (!container.p || (*container.p != '[' && *container.p != '{')) return 0;
    p = js_ws(p ? p : container.p + 1, container.end);
    if (p < container.end && *p == ',') p = js_ws(p + 1, container.end);
    if (p >= container.end || *p == ']' || *p == '}') return 0;
    if (key) key[0] = 0;
    if (*container.p == '{') {
        p = js_string(p, container.end, key, key_size);
        if (!p) return 0;
        p = js_ws(p, container.end);
        if (p >= container.end || *p++ != ':') return 0;
        p = js_ws(p, container.end);
    }
    const char *end = js_skip_value(p, container.end);
    if (!end || end <= p) return 0;
    *out = (Value){p, end};
    *at = end;
    return 1;
}

static Value field(Value obj, const char *wanted)
{
    const char *at = NULL;
    char key[64];
    Value value;
    while (next_value(obj, &at, key, sizeof(key), &value))
        if (!strcmp(key, wanted)) return value;
    return (Value){0};
}

static void value_text(Value v, char *out, size_t size)
{
    out[0] = 0;
    if (!v.p || *v.p == '{' || *v.p == '[' || !strncmp(v.p, "null", 4)) return;
    if (*v.p == '"') js_string(v.p, v.end, out, size);
    else snprintf(out, size, "%.*s", (int)(v.end - v.p), v.p);
}

static void get_first(Value item, const char *const *keys, char *out, size_t size)
{
    for (int i = 0; keys[i]; i++) {
        value_text(field(item, keys[i]), out, size);
        if (*out) return;
    }
    out[0] = 0;
}

const char *discover_profile_song(char *title, size_t size)
{
    if (feature != DETAIL || !done || error || !song_id[0]) return NULL;
    static const char *const keys[] = {"title", "name", "songTitle", NULL};
    get_first(data, keys, title, size);
    if (!title[0]) get_first(field(data, "song"), keys, title, size);
    return title[0] ? song_id : NULL;
}

static void collect_rows(void)
{
    row_count = 0;
    row_at = list_top = view_top = reading = lyric_timing = 0;
    next_url[0] = prev_url[0] = 0;
    data = (Value){0};                                /* zeigte in die alte Antwort */
    if (!body) return;
    const char *end = body + strlen(body);
    Value root = {js_ws(body, end), end};
    data = field(root, "data");
    Value meta = field(root, "meta");
    value_text(field(meta, "next"), next_url, sizeof(next_url));
    value_text(field(meta, "prev"), prev_url, sizeof(prev_url));
    /* Some feeds put the actual list one level below data. */
    Value list = data;
    if (data.p && *data.p == '{') {
        static const char *const keys[] = {"items","results","songs","entries","covers","rows","comments","updates",NULL};
        for (int i = 0; keys[i]; i++) {
            Value candidate = field(data, keys[i]);
            if (candidate.p && *candidate.p == '[' && features[feature].related >= 0) { list = candidate; break; }
        }
    }
    if (!list.p || *list.p != '[') return;
    const char *at = NULL;
    Value item;
    while (row_count < ROWS && next_value(list, &at, NULL, 0, &item)) {
        Row *row = &rows[row_count++];
        *row = (Row){.value = item};
        static const char *const titles[] = {"title","name","displayName","label","songTitle","text","summary","handle","username","date",NULL};
        static const char *const subs[] = {"versionLabel","statusLabel","credit","description","artist","status","era","kind","createdAt",NULL};
        static const char *const ids[] = {"songId","slug","code","id",NULL};
        get_first(item, titles, row->name, sizeof(row->name));
        get_first(item, subs, row->sub, sizeof(row->sub));
        Value linked = field(item, "song");
        if (features[feature].related == DETAIL && linked.p)
            get_first(linked, ids, row->id, sizeof(row->id));
        else get_first(item, ids, row->id, sizeof(row->id));
        if (!row->name[0]) {
            get_first(linked, titles, row->name, sizeof(row->name));
            if (!row->name[0]) value_text(item, row->name, sizeof(row->name));
        }
        if (!row->name[0]) snprintf(row->name, sizeof(row->name), "%s %d", loc("Eintrag", "Entry"), row_count);
    }
}

static int trusted_url(const char *url)
{
    const size_t n = sizeof(TRACKER_BASE_URL) - 1;
    return !strncmp(url, TRACKER_BASE_URL, n) && url[n] == '/' && !strpbrk(url, "\r\n#");
}

static void *load(void *arg)
{
    char *text = NULL;
    int rc = vault_get(arg, &text, NULL, BODY_LIMIT);
    pthread_mutex_lock(&lock);
    result = rc;
    worker_body = text;
    ready = 1;
    pthread_mutex_unlock(&lock);
    return NULL;
}

static void start_url(const char *url)
{
    if (busy || !trusted_url(url) || strlen(url) >= sizeof(request_url)) return;
    snprintf(request_url, sizeof(request_url), "%s", url);
    fetched_feature = feature;
    error = 0;
    busy = kz_thread_start(&worker, load, request_url, KZ_THREAD_STACK, 0) == 0;
    if (!busy) error = -100;
    revision++;
}

static int id_valid(const char *id)
{
    return *id && strspn(id, "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-") == strlen(id);
}

/* An optional field editor accepts a filter's name/value, never a URL. */
static int append_filters(char *out, size_t cap, const char *filters, int has_params)
{
    size_t written = strlen(out);
    while (*filters) {
        size_t span = strcspn(filters, "&");
        const char *eq = memchr(filters, '=', span);
        if (!eq || eq == filters || (size_t)(eq - filters) > 40) return 0;
        for (const char *p = filters; p < eq; p++)
            if (!isalnum((unsigned char)*p) && *p != '_') return 0;
        char value[INPUT_SIZE], safe[INPUT_SIZE * 3];
        size_t n = span - (size_t)(eq - filters) - 1;
        if (n >= sizeof(value)) return 0;
        memcpy(value, eq + 1, n);
        value[n] = 0;
        net_url_encode(value, safe, sizeof(safe));
        int len = snprintf(out + written, cap - written, "%c%.*s=%s",
                           has_params ? '&' : '?', (int)(eq - filters), filters, safe);
        if (len < 0 || (size_t)len >= cap - written) return 0;
        written += (size_t)len;
        has_params = 1;
        filters += span;
        if (*filters) filters++;
    }
    return 1;
}

static int build_url(int index, const char *parameters, const char *id, char *url, size_t cap)
{
    const Feature *f = &features[index];
    const char *part = strstr(f->route, "{id}");
    int n;
    if (part) {
        if (!id_valid(id)) return 0;
        n = snprintf(url, cap, "%s%.*s%s%s", TRACKER_BASE_URL, (int)(part - f->route), f->route, id, part + 4);
    } else {
        const char *defaults = *parameters ? "" : f->defaults;
        n = snprintf(url, cap, "%s%s%s%s", TRACKER_BASE_URL, f->route, *defaults ? "?" : "", defaults);
    }
    return n >= 0 && (size_t)n < cap && append_filters(url, cap, parameters, 0);
}

static void submit(void)
{
    const Feature *f = &features[feature];
    const char *id = category == SONG && song_id[0] ? song_id : row_id;
    char url[ROUTE_SIZE];
    const char *parameters = query;
    if (feature == SEARCH && !query[0]) { editing = text_input_open(""); return; }
    if (*query && !strchr(query, '=') &&
        (feature == SEARCH || feature == SONGS || feature == PEOPLE ||
         feature == LEAKERS || feature == BUYS)) {
        /* Plain text searches use a single percent-encoded value. */
        char encoded[INPUT_SIZE * 3];
        net_url_encode(query, encoded, sizeof(encoded));
        snprintf(url, sizeof(url), "%s%s?q=%s&limit=12", TRACKER_BASE_URL, f->route, encoded);
        start_url(url);
        return;
    }
    if (strstr(f->route, "{id}") && !*id) {
        editing = text_input_open("");
        return;
    }
    if (build_url(feature, parameters, id, url, sizeof(url))) start_url(url);
    else { error = -101; revision++; }
}

void discover_enter(const char *id)
{
    if (id && id_valid(id)) {
        if (busy) {
            snprintf(pending_song, sizeof(pending_song), "%s", id);
            return;
        }
        clear_history();
        pick(DETAIL);
        snprintf(song_id, sizeof(song_id), "%s", id);
        category = SONG;
        position = 0;
        result_focus = 1;
        submit();
    }
    revision++;
}

static int discard, text_more;

int discover_loading(void) { return busy; }

void discover_poll(void)
{
    if (editing) {
        char edit[INPUT_SIZE];
        int rc = text_input_poll(edit, sizeof(edit));
        if (rc) editing = 0;
        if (rc > 0) {
            if (strstr(features[feature].route, "{id}") && !(category == SONG && song_id[0])) {
                if (!id_valid(edit) || strlen(edit) >= sizeof(row_id)) { error = -101; revision++; return; }
                snprintf(row_id, sizeof(row_id), "%s", edit);
            } else snprintf(query, sizeof(query), "%s", edit);
            submit();
        }
    }
    if (!busy) return;
    pthread_mutex_lock(&lock);
    int completed = ready;
    int rc = result;
    char *new_body = worker_body;
    if (completed) { ready = 0; worker_body = NULL; }
    pthread_mutex_unlock(&lock);
    if (!completed) return;
    pthread_join(worker, NULL);
    busy = 0;
    if (discard) { free(new_body); discard = 0; }     /* inzwischen mit O zurueckgegangen */
    else {
        error = rc;
        done = 1;
        free(body);
        body = new_body;
        if (feature == fetched_feature) collect_rows();
    }
    revision++;
    if (pending_song[0]) {
        char id[sizeof(pending_song)];
        snprintf(id, sizeof(id), "%s", pending_song);
        pending_song[0] = 0;
        discover_enter(id);
    }
}

void discover_shutdown(void)
{
    if (busy) pthread_join(worker, NULL);
    free(body);
    free(worker_body);
    clear_history();
}

unsigned discover_revision(void) { return revision; }

static int feature_at(int category, int position)
{
    for (int i = 0; i < FEATURE_COUNT; i++)
        if (features[i].category == category &&
            (category == SONG || !strstr(features[i].route, "{id}")) && position-- == 0) return i;
    return -1;
}

static void pick(int next)
{
    if (next < 0 || next >= FEATURE_COUNT) return;
    free(body);
    body = NULL;
    data = (Value){0};
    feature = next;
    query[0] = row_id[0] = next_url[0] = prev_url[0] = 0;
    row_count = row_at = list_top = reading = view_top = lyric_timing = error = done = 0;
    revision++;
}

void discover_open(int entry)
{
    if (busy) return;
    int next = entry == DISCOVER_CHARTS ? CHARTS : entry == DISCOVER_PROJECTS ? PROJECTS : SEARCH;
    clear_history();
    pick(next);
    category = features[next].category;
    position = 0;
    while (feature_at(category, position) >= 0 && feature_at(category, position) != next) position++;
    result_focus = 1;
    submit();
}

static void follow(void)
{
    int child = features[feature].related;
    char id[sizeof(row_id)] = "";
    if (child < 0 || history_count == (int)(sizeof(history) / sizeof(history[0]))) return;
    if (row_count) snprintf(id, sizeof(id), "%s", rows[row_at].id);
    else {
        static const char *const names[] = {"id","slug","code",NULL};
        get_first(data, names, id, sizeof(id));
        if (!id[0]) get_first(field(data, "groupBuy"), names, id, sizeof(id));
    }
    if (!id_valid(id)) return;
    DiscoverPage *previous = &history[history_count++];
    previous->body = body;
    previous->category = category;
    previous->feature = feature;
    previous->position = position;
    previous->row = row_at;
    previous->scroll = list_top;
    snprintf(previous->query, sizeof(previous->query), "%s", query);
    snprintf(previous->song_id, sizeof(previous->song_id), "%s", song_id);
    snprintf(previous->row_id, sizeof(previous->row_id), "%s", row_id);
    body = NULL;
    pick(child);
    category = features[child].category;
    position = 0;
    snprintf(row_id, sizeof(row_id), "%s", id);
    if (category == SONG) snprintf(song_id, sizeof(song_id), "%s", id);
    submit();
}

static void back_page(void)
{
    DiscoverPage *previous = &history[--history_count];
    pick(previous->feature);
    category = previous->category;
    position = previous->position;
    result_focus = 1;
    snprintf(query, sizeof(query), "%s", previous->query);
    snprintf(song_id, sizeof(song_id), "%s", previous->song_id);
    snprintf(row_id, sizeof(row_id), "%s", previous->row_id);
    body = previous->body;
    done = body != NULL;
    collect_rows();
    row_at = previous->row < row_count ? previous->row : 0;
    list_top = previous->scroll <= row_at ? previous->scroll : 0;
}

int discover_input(unsigned pressed, unsigned repeat)
{
    if (pressed & PAD_BUTTON_CIRCLE) {
        if (busy && history_count) { discard = 1; back_page(); return 0; }
        if (busy && !result_focus) return 1;
        if (reading) { reading = view_top = 0; revision++; return 0; }
        if (history_count) { back_page(); return 0; }
        if (result_focus) { result_focus = 0; revision++; return 0; }
        return 1;
    }
    if (busy) return 0;
    if (pressed & PAD_BUTTON_TRIANGLE) {
        const char *initial = strstr(features[feature].route, "{id}") && !(category == SONG && song_id[0])
                            ? row_id : query;
        editing = text_input_open(initial);
        return 0;
    }
    int delta = !!(repeat & PAD_BUTTON_DOWN) - !!(repeat & PAD_BUTTON_UP);
    if (result_focus) {
        if ((pressed & PAD_BUTTON_R2) && trusted_url(next_url)) { start_url(next_url); return 0; }
        if ((pressed & PAD_BUTTON_L2) && trusted_url(prev_url)) { start_url(prev_url); return 0; }
        if (pressed & PAD_BUTTON_LEFT) {
            if (history_count && strstr(features[feature].route, "{id}")) back_page();
            else { result_focus = 0; revision++; }
            return 0;
        }
        if (pressed & PAD_BUTTON_SQUARE) {
            if (feature == LYRICS && done && !error) {
                lyric_timing = !lyric_timing;
                view_top = 0;
                revision++;
            } else follow();
            return 0;
        }
        if (pressed & PAD_BUTTON_CROSS) {
            if (!done || error) submit();
            else if (!reading && row_count) { reading = 1; view_top = 0; revision++; }
        }
        if (reading || !row_count) {
            if (delta && view_top + delta >= 0 && (delta < 0 || text_more)) { view_top += delta; revision++; }
        } else if (delta && row_at + delta >= 0 && row_at + delta < row_count) {
            row_at += delta;
            if (row_at < list_top) list_top = row_at;
            if (row_at >= list_top + PAGE_VISIBLE) list_top = row_at - PAGE_VISIBLE + 1;
            revision++;
        }
        return 0;
    }
    if (pressed & PAD_BUTTON_LEFT) return 1;
    if (pressed & (PAD_BUTTON_L2 | PAD_BUTTON_R2)) {
        int step = pressed & PAD_BUTTON_L2 ? -1 : 1;
        do {
            category = (category + CATEGORY_COUNT + step) % CATEGORY_COUNT;
        } while (category == SONG && !song_id[0]);
        position = 0;
        clear_history();
        pick(feature_at(category, 0));
    } else if (delta && position + delta >= 0) {
        int next = feature_at(category, position + delta);
        if (next >= 0) { clear_history(); position += delta; pick(next); }
    } else if (pressed & (PAD_BUTTON_CROSS | PAD_BUTTON_RIGHT)) {
        result_focus = 1;
        revision++;
        if (!done || error) submit();
    }
    return 0;
}

typedef struct { int line; float x, y, width; } Print;

static void print_line(Print *print, const char *text, int depth, uint32_t color)
{
    if (print->line >= view_top && print->line < view_top + 14)
        ui_text(text, print->x + depth * 14, print->y + (print->line - view_top) * 25, 16, color,
                print->width - depth * 14);
    print->line++;
}

static void print_value(Print *print, Value value, const char *label, int depth)
{
    if (!value.p || depth > 7 || print->line >= view_top + 14) return;
    char heading[144];
    snprintf(heading, sizeof(heading), "%s", label);
    if (*label && islower((unsigned char)heading[0])) heading[0] = (char)toupper((unsigned char)heading[0]);
    for (size_t i = 1; heading[i] && i + 1 < sizeof(heading); i++) {
        if (heading[i] == '_' || heading[i] == '-') heading[i] = ' ';
        else if (isupper((unsigned char)heading[i]) && islower((unsigned char)heading[i - 1])) {
            size_t len = strlen(heading);
            if (len + 1 >= sizeof(heading)) break;
            memmove(heading + i + 1, heading + i, len - i + 1);
            heading[i++] = ' ';
        }
    }
    if (*value.p == '{' || *value.p == '[') {
        if (*label) print_line(print, heading, depth, THEME_ACCENT);
        Value item;
        const char *at = NULL;
        char key[96];
        while (print->line < view_top + 14 && next_value(value, &at, key, sizeof(key), &item))
            print_value(print, item, key, *label ? depth + 1 : depth);
        return;
    }
    char text[8192];
    value_text(value, text, sizeof(text));
    if (!*text) return;
    if (*label) print_line(print, heading, depth, THEME_TEXT_DIM);
    const char *p = text;
    while (*p && print->line < view_top + 14) {
        size_t n = strcspn(p, "\r\n");
        if (n > 72) {
            n = 72;
            while (((unsigned char)p[n] & 0xC0) == 0x80) n--;
            size_t split = n;
            while (split > 45 && p[split] != ' ') split--;
            if (split > 45) n = split;
        }
        char line[80];
        snprintf(line, sizeof(line), "%.*s", (int)n, p);
        print_line(print, line, depth, THEME_TEXT);
        p += n;
        while (*p == ' ' || *p == '\n' || *p == '\r') p++;
    }
}

void discover_draw(int focused)
{
    const float x = UI_PAD, rx = x + 298, right = UI_W - UI_PAD;
    const char *categories[] = { loc("Musik","Music"), loc("Archiv","Archive"), loc("Aktuell","Activity"),
                                 "Song" };
    ui_text(loc("Song-Archiv", "Song archive"), x, 104, 28, THEME_TEXT, 620);
    ui_text_right("juicewrld.io", right, 115, 16, THEME_ACCENT);
    for (int i = 0; i < CATEGORY_COUNT; i++) {
        if (i == SONG && !song_id[0]) continue;
        float cx = x + i * 139;
        if (i == category) ui_round_rect(cx, 145, 128, 38, 10, THEME_CARD_SEL);
        ui_text_centered(categories[i], cx + 64, 154, 18, i == category ? THEME_ACCENT : THEME_TEXT_DIM);
    }
    ui_panel(x, 193, 282, 426);
    int count = 0;
    while (feature_at(category, count) >= 0) count++;
    int first = position >= 9 ? position - 8 : 0;
    for (int i = first; i < count && i < first + 9; i++) {
        int item = feature_at(category, i);
        float y = 201 + (i - first) * 45;
        if (item == feature) {
            ui_round_rect(x + 8, y, 266, 40, 8, THEME_CARD_SEL);
            if (focused && !result_focus) ui_round_outline(x + 8, y, 266, 40, 8, 2, THEME_FOCUS);
        }
        ui_text(name(item), x + 20, y + 9, 18, THEME_TEXT, 242);
    }
    ui_panel(rx, 193, right - rx, 426);
    if (focused && result_focus) ui_round_outline(rx, 193, right - rx, 426, 12, 2, THEME_FOCUS);
    ui_text(name(feature), rx + 19, 201, 22, THEME_TEXT, right - rx - 40);
    if ((busy && !discard) || error || !done) {
        char text[116];
        if (busy && !discard) snprintf(text, sizeof(text), "%s", loc("Daten werden geladen …", "Loading …"));
        else if (error) snprintf(text, sizeof(text), "%s (%d)", loc("Abruf fehlgeschlagen", "Could not load"), error);
        if ((!busy || discard) && !error) {
            /* Noch nichts geladen: klarer Hinweis statt leerer Flaeche. */
            const float cx = (rx + right) / 2;
            char hint[160], route[160];
            snprintf(hint, sizeof(hint), loc("X drücken, um „%s“ zu laden", "Press X to load “%s”"), name(feature));
            snprintf(route, sizeof(route), "juicewrld.io/api/v1%s", features[feature].route);
            ui_glow(cx, 360, 70, (THEME_GLOW & 0xFFFFFF00u) | 0x40u);
            ui_icon(UI_ICON_NOTE, cx - 28, 330, 56, THEME_ACCENT);
            ui_text_centered(hint, cx, 412, 20, THEME_TEXT);
            ui_text_centered(route, cx, 444, 14, THEME_TEXT_DIM);
            if (feature == SEARCH)
                ui_text_centered(loc("Dreieck  Suchtext eingeben", "Triangle  Enter a search"), cx, 474, 16, THEME_ACCENT);
            return;
        }
        ui_text(text, rx + 20, 253, 19, THEME_TEXT_DIM, right - rx - 40);
        return;
    }
    if (row_count && !reading) {
        for (int i = list_top; i < row_count && i < list_top + PAGE_VISIBLE; i++) {
            float y = 245 + (i - list_top) * 43;
            if (i == row_at) ui_round_rect(rx + 9, y, right - rx - 18, 38, 7, THEME_CARD_SEL);
            ui_text(rows[i].name, rx + 19, y + 4, 17, THEME_TEXT, right - rx - 38);
            if (rows[i].sub[0]) ui_text(rows[i].sub, rx + 19, y + 21, 12, THEME_TEXT_DIM, right - rx - 38);
        }
        if (features[feature].related >= 0)
            ui_text(loc("Viereck  Zugehörige Details öffnen", "Square  Open related detail"), rx + 19, 594, 14, THEME_ACCENT, right - rx - 38);
    } else {
        Value shown = reading ? rows[row_at].value : data;
        if (feature == LYRICS && !reading) {
            Value plain = field(data, lyric_timing ? "lines" : "plain");
            if (plain.p) shown = plain;
            ui_text(lyric_timing ? loc("Viereck  Songtext", "Square  Lyrics") :
                    loc("Viereck  Zeitmarken", "Square  Timing"),
                    rx + 19, 229, 13, THEME_ACCENT, right - rx - 38);
        }
        Print print = {.x=rx + 19, .y=247, .width=right - rx - 40};
        print_value(&print, shown, "", 0);
        text_more = print.line >= view_top + 14;
        if (!print.line) ui_text(loc("Keine Einträge", "No entries"), rx + 20, 253, 18, THEME_TEXT_DIM, 500);
        if (view_top > 0 && print.line <= view_top) view_top = print.line ? print.line - 1 : 0;
    }
}
