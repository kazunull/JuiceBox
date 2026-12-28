/* Entdecken (siehe explore.h). Ein Thread laedt, gelesen und gezeichnet wird in der Hauptschleife. */
#include <ctype.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <ps5.h>

#include "explore.h"
#include "i18n.h"
#include "json_scan.h"
#include "log.h"
#include "music_api.h"
#include "net.h"
#include "stats.h"
#include "text_input.h"
#include "theme.h"

enum { NEWS, TIMELINE, STORY, COMMENTS, SONGS, ERAS, FILES, TOP_SONGS, TOP_ALBUMS, TOP_PEOPLE, BOARD, SNIPPETS, COVERS, BUYS, NUMBERS, MINE, ARCHIVE, SECTIONS };
enum { AT_SECTIONS, AT_LIST, AT_DETAIL };
enum { PAGE_ROWS = 24, VISIBLE = 8, ROW_CAP = 100, BODY_CAP = 2*1024*1024, KEEP = 600 };
enum { Y_TOP = 146, H = 470, SX = UI_PAD, SW = 214, LX = SX+SW+14, LW = 520, DX = LX+LW+14, DW = UI_W-UI_PAD-DX, ROW_H = 57 };

typedef struct {
    char title[200], sub[200], right[48], art[600], song[200], path[600];
    const char *json;                       /* zeigt in den Text der Antwort */
    int released;
} Row;

typedef struct {
    char *body, *text;                      /* text: entschluesselter Artikel */
    const char *end;
    Row *rows;
    int count, total, page, sel, top, error, want, last, option;
    uint64_t loaded;
    Lang lang;
    char query[128], era[48];
} Section;

static Section all[SECTIONS];
static int at, focus, editing, busy, loading, finished, result, entered;
static uint64_t settled;
static unsigned revision;
static pthread_t worker;
static char url[640], *answer;
static const char *second;                          /* zweite Adresse, darf fehlschlagen: ihre Antwort steht in extra */
static char *extra, cursors[40][48];                 /* Kommentare: Zeiger je Seite */

/* ---- Lesen ---------------------------------------------------------------- */

static void text_of(const char *obj, const char *end, const char *key, char *out, size_t size)
{
    const char *p = js_field(obj, end, key);
    *out = 0;
    if (p && *p == '"') js_string(p, end, out, size);
    for (char *c = out; *c; c++) if (*c == '\n' || *c == '\r' || *c == '\t') *c = ' ';
}

static long number_of(const char *obj, const char *end, const char *key)
{
    const char *p = js_field(obj, end, key);
    return p && (isdigit((unsigned char)*p) || *p == '-') ? strtol(p, NULL, 10) : 0;
}

static int flag_of(const char *obj, const char *end, const char *key)
{
    const char *p = js_field(obj, end, key);
    return p && *p == 't';
}

/* 16531 -> "16.531", je nach Sprache mit Punkt, Komma oder Leerzeichen. */
static const char *grouped(long n, char *out, size_t size)
{
    char digits[24];
    const char *gap = i18n_lang() == LANG_EN ? "," : i18n_lang() == LANG_DE || i18n_lang() == LANG_ES ? "." : "\u00A0";
    int length = snprintf(digits, sizeof(digits), "%ld", n < 0 ? 0 : n);
    size_t used = 0;
    for (int i = 0; i < length && used + 4 < size; i++) {
        if (i && (length-i)%3 == 0) used += (size_t)snprintf(out+used, size-used, "%s", gap);
        out[used++] = digits[i];
    }
    out[used] = 0;
    return out;
}

/* "2026-12-09T.." -> "09.12.2026", "2017-06" -> "06.2017", "2015" bleibt. */
static void nice_date(const char *iso, char *out, size_t size)
{
    int y = 0, m = 0, d = 0, got = sscanf(iso, "%4d-%2d-%2d", &y, &m, &d);
    const char gap = i18n_lang() == LANG_FR || i18n_lang() == LANG_ES ? '/' : '.';
    if (i18n_lang() == LANG_EN || got < 2) snprintf(out, size, "%.10s", iso);
    else if (got == 2) snprintf(out, size, "%02d%c%04d", m, gap, y);
    else snprintf(out, size, "%02d%c%02d%c%04d", d, gap, m, gap, y);
}

static const char *category_name(const char *key)
{
    return !strcmp(key, "released") ? KZ_TR("Veröffentlicht", "Released") : !strcmp(key, "unreleased") ? KZ_TR("Unveröffentlicht", "Unreleased") :
           !strcmp(key, "unsurfaced") ? KZ_TR("Nie aufgetaucht", "Unsurfaced") : !strcmp(key, "recording_session") ? KZ_TR("Studio-Session", "Studio session") : key;
}

static const char *outcome_name(const char *key)
{
    return !strcmp(key, "finished") ? KZ_TR("Erfolgreich", "Finished") : !strcmp(key, "ongoing") ? KZ_TR("Läuft", "Ongoing") :
           !strcmp(key, "not_finished") ? KZ_TR("Nicht geschafft", "Not finished") : KZ_TR("Unbekannt", "Unknown");
}

static const char *const categories[] = {"", "released", "unreleased", "unsurfaced", "recording_session"};
static const char *const ranges[] = {"7d", "30d", "all"};
static const char *const boards[] = {"xp", "week", "listening", "suggestions"};
static const char *const file_tags[] = {"", "og", "instrumental", "stems", "session", "cdq", "snippet"};
enum { BOARDS = 4, FILE_TAGS = 7 };

static const char *board_name(int i)
{
    const char *const names[BOARDS] = {KZ_TR("XP insgesamt", "XP in total"), KZ_TR("XP diese Woche", "XP this week"),
        KZ_TR("Gehörte Zeit", "Time listened"), KZ_TR("Angenommene Vorschläge", "Accepted suggestions")};
    return names[i];
}

static const char *tag_name(int i)
{
    const char *const names[FILE_TAGS] = {"", KZ_TR("OG-Dateien", "OG files"), KZ_TR("Instrumentals", "Instrumentals"), KZ_TR("Einzelspuren", "Stems"),
        KZ_TR("Studio-Sessions", "Studio sessions"), "CDQ", "Snippets"};
    return names[i];
}

/* 45 -> "45 Sek.", 750 -> "12 Min.", 5000 -> "1:23 Std." */
static const char *time_text(long s, char *out, size_t size)
{
    if (s < 60) snprintf(out, size, KZ_TR("%ld Sek.", "%ld sec"), s);
    else if (s < 3600) snprintf(out, size, KZ_TR("%ld Min.", "%ld min"), s/60);
    else snprintf(out, size, KZ_TR("%ld:%02ld Std.", "%ld:%02ld h"), s/3600, s/60%60);
    return out;
}

static void number_title(int i, char *out, size_t size)
{
    const char *const names[] = {KZ_TR("Alle Songs nach Art", "All songs by type"), KZ_TR("Songs je Ära", "Songs per era"),
        KZ_TR("Aufnahmen je Jahr", "Recorded per year"), KZ_TR("Leaks je Jahr", "Leaks per year"), KZ_TR("Arten von Titeln", "Kinds of tracks"),
        KZ_TR("Produzenten", "Producers"), KZ_TR("Toningenieure", "Engineers"), KZ_TR("Gastkünstler", "Guest artists"),
        KZ_TR("Tempo in BPM", "Tempo in BPM"), KZ_TR("Tonarten", "Keys")};
    snprintf(out, size, "%s", i >= 0 && i < 10 ? names[i] : "");
}

static void song_art(Row *r)
{
    if (!*r->song) return;
    snprintf(r->art, sizeof(r->art), "%s/%s.mp3", "Compilation/2. Unreleased Discography", r->song);
    for (char *p = r->art + sizeof("Compilation/2. Unreleased Discography"); *p; p++) if (*p == '/') *p = ' ';
}

static void add(char *out, size_t size, const char *text)
{
    size_t n = strlen(out);
    if (*text) snprintf(out+n, size-n, "%s%s", n ? "  ·  " : "", text);
}

static void read_row(int section, const char *p, const char *end, Row *r, int index)
{
    char a[200], b[64], c[64];
    const char *song = js_field(p, end, "song");
    if (!song || *song != '{') song = NULL;
    switch (section) {
    case NEWS:
        text_of(p, end, "title", r->title, sizeof(r->title));
        text_of(p, end, "published_at", a, sizeof(a));
        nice_date(a, b, sizeof(b));
        text_of(p, end, "author", a, sizeof(a));
        add(r->sub, sizeof(r->sub), b); add(r->sub, sizeof(r->sub), a);
        break;
    case TIMELINE:
        text_of(p, end, "text", r->title, sizeof(r->title));
        text_of(p, end, "date", a, sizeof(a));
        nice_date(a, r->sub, sizeof(r->sub));
        break;
    case SONGS:
        text_of(p, end, "name", r->title, sizeof(r->title));
        text_of(js_field(p, end, "era"), end, "name", a, sizeof(a));
        text_of(p, end, "category", b, sizeof(b));
        add(r->sub, sizeof(r->sub), a); add(r->sub, sizeof(r->sub), category_name(b));
        r->released = !strcmp(b, "released");
        text_of(p, end, "length", r->right, sizeof(r->right));
        text_of(p, end, "path", r->path, sizeof(r->path));
        snprintf(r->song, sizeof(r->song), "%s", r->title);
        break;
    case ERAS:
        text_of(p, end, "description", r->title, sizeof(r->title));
        text_of(p, end, "name", a, sizeof(a));
        if (!*r->title) snprintf(r->title, sizeof(r->title), "%s", a);
        text_of(p, end, "time_frame", r->sub, sizeof(r->sub));
        snprintf(r->right, sizeof(r->right), "%s", a);
        break;
    case TOP_SONGS: case TOP_ALBUMS: case TOP_PEOPLE:
        text_of(p, end, section == TOP_ALBUMS ? "title" : "name", r->title, sizeof(r->title));
        snprintf(r->sub, sizeof(r->sub), KZ_TR("%s Hörer", "%s listeners"), grouped(number_of(p, end, "listeners"), a, sizeof(a)));
        text_of(p, end, section == TOP_SONGS ? "era_name" : "type", a, sizeof(a));
        add(r->sub, sizeof(r->sub), a);
        grouped(number_of(p, end, "plays"), r->right, sizeof(r->right));
        if (section == TOP_SONGS) {
            text_of(p, end, "category", b, sizeof(b));
            r->released = !strcmp(b, "released");
            snprintf(r->song, sizeof(r->song), "%s", r->title);
        }
        if (section == TOP_ALBUMS) snprintf(r->art, sizeof(r->art), "%.198s/", r->title);
        break;
    case SNIPPETS:
        text_of(p, end, "path", r->path, sizeof(r->path));
        text_of(p, end, "title", r->title, sizeof(r->title));
        if (song) text_of(song, end, "name", r->song, sizeof(r->song));
        if (*r->song) snprintf(r->title, sizeof(r->title), "%s", r->song);
        text_of(p, end, "era_folder", a, sizeof(a));
        { const char *name = a + strspn(a, "0123456789. "); add(r->sub, sizeof(r->sub), *name ? name : a); }
        snprintf(b, sizeof(b), KZ_TR("%s Aufrufe", "%s views"), grouped(number_of(p, end, "view_count"), c, sizeof(c)));
        add(r->sub, sizeof(r->sub), b);
        { long s = number_of(p, end, "duration_s"); snprintf(r->right, sizeof(r->right), "%ld:%02ld", s/60, s%60); }
        if (song) { text_of(song, end, "category", b, sizeof(b)); r->released = !strcmp(b, "released"); }
        break;
    case COVERS:
        text_of(p, end, "title", r->title, sizeof(r->title));
        text_of(p, end, "artist", a, sizeof(a));
        add(r->sub, sizeof(r->sub), a);
        if (song) {
            text_of(song, end, "name", r->song, sizeof(r->song));
            text_of(song, end, "category", b, sizeof(b));
            r->released = !strcmp(b, "released");
        }
        snprintf(r->right, sizeof(r->right), "%ld × %ld", number_of(p, end, "width"), number_of(p, end, "height"));
        text_of(p, end, "path", r->path, sizeof(r->path));
        snprintf(r->art, sizeof(r->art), "@art:%.590s", r->path);
        *r->path = 0;
        break;
    case COMMENTS: {
        text_of(p, end, "text", r->title, sizeof(r->title));
        const char *who = js_field(p, end, "author");
        text_of(who, end, "name", a, sizeof(a));
        add(r->sub, sizeof(r->sub), a);
        if (song) {
            text_of(song, end, "title", r->song, sizeof(r->song));
            text_of(song, end, "status", b, sizeof(b));
            r->released = !strcmp(b, "released");
            add(r->sub, sizeof(r->sub), r->song);
        }
        text_of(p, end, "createdAt", a, sizeof(a));
        nice_date(a, r->right, sizeof(r->right));
        break;
    }
    case FILES:
        text_of(p, end, "name", r->title, sizeof(r->title));
        text_of(p, end, "tagLabel", a, sizeof(a));
        add(r->sub, sizeof(r->sub), a);
        text_of(p, end, "era", a, sizeof(a));
        add(r->sub, sizeof(r->sub), a);
        text_of(p, end, "sizeText", a, sizeof(a));
        add(r->sub, sizeof(r->sub), a);
        text_of(p, end, "type", r->right, sizeof(r->right));
        text_of(p, end, "songTitle", r->song, sizeof(r->song));
        text_of(p, end, "status", b, sizeof(b));
        r->released = !strcmp(b, "released");
        break;
    case BOARD: {
        const int kind = all[BOARD].option;
        const long value = number_of(p, end, "value");
        text_of(p, end, "name", r->title, sizeof(r->title));
        text_of(p, end, "handle", a, sizeof(a));
        snprintf(r->sub, sizeof(r->sub), KZ_TR("Level %ld", "Level %ld"), number_of(p, end, "level"));
        if (*a) { char at_name[210]; snprintf(at_name, sizeof(at_name), "@%s", a); add(r->sub, sizeof(r->sub), at_name); }
        if (kind == 2) time_text(value*60, r->right, sizeof(r->right));
        else snprintf(r->right, sizeof(r->right), "%s%s", grouped(value, c, sizeof(c)), kind < 2 ? " XP" : "");
        break;
    }
    case BUYS:
        text_of(p, end, "title", r->title, sizeof(r->title));
        text_of(p, end, "started_on", a, sizeof(a));
        nice_date(a, b, sizeof(b));
        add(r->sub, sizeof(r->sub), b);
        text_of(p, end, "outcome", b, sizeof(b));
        add(r->sub, sizeof(r->sub), outcome_name(b));
        snprintf(r->right, sizeof(r->right), "%s $", grouped(number_of(p, end, "raised_usd"), a, sizeof(a)));
        song = js_list_first(js_field(p, end, "songs"), end);
        if (song && *song == '{') {
            text_of(song, end, "name", r->song, sizeof(r->song));
            text_of(song, end, "category", b, sizeof(b));
            r->released = !strcmp(b, "released");
        }
        break;
    }
    if (section != COVERS) song_art(r);
    (void)index;
}

/* Ein Kapitel des Artikels beginnt mit "## ". Kapitel 0 ist der Text davor. */
static const char *chapter(const char *text, int index)
{
    while (index && (text = strstr(text, "\n#"))) { text++; index--; }
    return text;
}

static int next_anniversary(const Section *s)
{
    time_t now = time(NULL);
    struct tm *t = localtime(&now);
    int today = t ? (t->tm_mon+1)*31 + t->tm_mday : 0, best = 400, pick = 0;
    for (int i = 0; i < s->count; i++) {
        int y, m, d;
        char date[24];
        text_of(s->rows[i].json, s->end, "date", date, sizeof(date));
        if (sscanf(date, "%4d-%2d-%2d", &y, &m, &d) != 3) continue;
        int wait = (m*31 + d - today + 12*31+31) % (12*31+31);
        if (wait < best) { best = wait; pick = i; }
    }
    return pick;
}

/* Baut die Zeilen aus der Antwort, auch neu nach einem Sprachwechsel. 0: Antwort unbrauchbar. */
static int fill(int section)
{
    static const char *const lists[SECTIONS] = {[NEWS] = "results", [TIMELINE] = "results", [STORY] = "chapters", [COMMENTS] = "data", [SONGS] = "results",
        [ERAS] = "results", [FILES] = "data", [TOP_SONGS] = "songs", [TOP_ALBUMS] = "albums", [TOP_PEOPLE] = "producers", [BOARD] = "data",
        [SNIPPETS] = "results", [COVERS] = "results", [BUYS] = "results"};
    Section *s = &all[section];
    const char *root = js_ws(s->body, s->end);
    if (root >= s->end || *root != '{' || !js_skip_value(root, s->end)) return 0;
    if (!s->rows && !(s->rows = calloc(ROW_CAP, sizeof(Row)))) return 0;
    memset(s->rows, 0, ROW_CAP*sizeof(Row));
    s->count = 0;
    s->lang = i18n_lang();
    if (section == NUMBERS) {
        if (!js_field(root, s->end, "categories")) return 0;
        for (int i = 0; i < 10; i++) { number_title(i, s->rows[i].title, sizeof(s->rows[i].title)); s->rows[i].json = root; }
        s->total = s->count = 10;
        return 1;
    }
    const char *item = js_list_first(js_field(root, s->end, lists[section]), s->end);
    if (!item) return 0;
    if (section == STORY) {
        const char *p = js_field(root, s->end, "body");
        if (!s->text) {
            if (!p || *p != '"' || !(s->text = malloc((size_t)(s->end-p)))) return 0;
            js_string(p, s->end, s->text, (size_t)(s->end-p));
        }
        snprintf(s->rows[0].title, sizeof(s->rows[0].title), "%s", KZ_TR("Überblick", "Overview"));
        s->rows[0].json = root;
        s->count = 1;
    }
    for (; item && *item != ']' && s->count < ROW_CAP; item = js_list_next(item, s->end)) {
        Row *r = &s->rows[s->count];
        r->json = item;
        if (section == STORY) text_of(item, s->end, "title", r->title, sizeof(r->title));
        else read_row(section, item, s->end, r, s->count);
        ui_printable(r->title);
        ui_printable(r->sub);
        if (!r->title[strspn(r->title, " ")] && section == COMMENTS) snprintf(r->title, sizeof(r->title), "%s", KZ_TR("(nur Emojis)", "(emojis only)"));
        if (!r->title[strspn(r->title, " ")] && section == BOARD) text_of(item, s->end, "handle", r->title, sizeof(r->title));
        if (*r->title) s->count++;
        else memset(r, 0, sizeof(*r));
    }
    long total = number_of(root, s->end, "count");
    const char *meta = js_field(root, s->end, "meta");
    if (section == FILES) total = number_of(meta, s->end, "total");
    s->total = total > s->count ? (int)total : s->count;
    if (section == COMMENTS) {                                      /* keine Gesamtzahl, nur ein Zeiger auf die naechste Seite */
        char next[sizeof(cursors[0])];
        text_of(meta, s->end, "nextBefore", next, sizeof(next));
        const int more = *next && !next[strspn(next, "0123456789.")] && s->page+1 < (int)(sizeof(cursors)/sizeof(*cursors));
        if (more) snprintf(cursors[s->page+1], sizeof(cursors[0]), "%s", next);
        s->total = (s->page+1)*PAGE_ROWS+more;
    }
    return 1;
}

/* Eigene Statistik: keine Anfrage, die Zeilen kommen aus stats.c. */
static void fill_mine(void)
{
    Section *s = &all[MINE];
    static StatSong eras[ROW_CAP];
    if (!s->rows && !(s->rows = calloc(ROW_CAP, sizeof(Row)))) { s->error = -101; return; }
    memset(s->rows, 0, ROW_CAP*sizeof(Row));
    const int n = s->option ? stats_eras(eras, ROW_CAP) : stats_count();
    s->count = 0;
    for (int i = 0; i < n && s->count < ROW_CAP; i++) {
        const StatSong *song = s->option ? &eras[i] : stats_song(i);
        Row *r = &s->rows[s->count++];
        char plays[96];
        snprintf(r->title, sizeof(r->title), "%s", *song->title ? song->title : song->path);
        snprintf(plays, sizeof(plays), KZ_TR("%u-mal gehört", "Played %u times"), song->plays);
        add(r->sub, sizeof(r->sub), song->era);
        add(r->sub, sizeof(r->sub), plays);
        time_text((long)song->seconds, r->right, sizeof(r->right));
        r->released = (int)song->seconds;                           /* fuer den Anteil rechts */
        if (s->option) continue;
        snprintf(r->path, sizeof(r->path), "%s", song->path);
        snprintf(r->art, sizeof(r->art), "%s", song->path);
        snprintf(r->song, sizeof(r->song), "%s", r->title);
    }
    s->total = s->count;
    s->lang = i18n_lang();
    s->want = s->error = 0;
    s->loaded = sceKernelGetProcessTime();
    if (s->sel >= s->count) s->sel = s->top = 0;
    revision++;
}

/* ---- Laden ---------------------------------------------------------------- */

int explore_url(const char *address)
{
    static const char *const routes[] = {"news/", "lore/", "songs/", "eras/", "plays/top-", "snippets/", "covers/?", "groupbuys/", "stats/catalogue/"};
    if (strncmp(address, EXPLORE_URL, sizeof(EXPLORE_URL)-1) || strpbrk(address, " \r\n\t#\\\"") || strstr(address, "..")) return 0;
    for (size_t i = 0; i < sizeof(routes)/sizeof(*routes); i++)
        if (!strncmp(address+sizeof(EXPLORE_URL)-1, routes[i], strlen(routes[i]))) return 1;
    return 0;
}

static void *load(void *unused)
{
    (void)unused;
    result = net_get(url, &answer, NULL, BODY_CAP);
    if (second && result >= 0 && net_get(second, &extra, NULL, 4096) < 0) { free(extra); extra = NULL; }
    __atomic_store_n(&finished, 1, __ATOMIC_RELEASE);
    return NULL;
}

static void start(int section)
{
    Section *s = &all[section];
    char q[384] = "", e[160] = "";
    net_url_encode(s->query, q, sizeof(q));
    net_url_encode(s->era, e, sizeof(e));
    const int page = s->page+1;
    s->want = 0;
    second = section == BOARD ? TRACKER_BASE_URL "/xp-event" : NULL;
    switch (section) {
    case COMMENTS:   snprintf(url, sizeof(url), TRACKER_BASE_URL "/comments?limit=%d%s%s", PAGE_ROWS, s->page ? "&before=" : "", s->page ? cursors[s->page] : ""); break;
    case FILES:      snprintf(url, sizeof(url), TRACKER_BASE_URL "/files?limit=%d&offset=%d&q=%s%s%s", PAGE_ROWS, s->page*PAGE_ROWS, q, s->option ? "&tag=" : "", file_tags[s->option]); break;
    case BOARD:      snprintf(url, sizeof(url), TRACKER_BASE_URL "/leaderboard?limit=50&board=%s", boards[s->option]); break;
    case NEWS:       snprintf(url, sizeof(url), EXPLORE_URL "news/?page=%d&page_size=%d", page, PAGE_ROWS); break;
    case TIMELINE:   snprintf(url, sizeof(url), EXPLORE_URL "lore/events/"); break;
    case STORY:      snprintf(url, sizeof(url), EXPLORE_URL "lore/"); break;
    case SONGS:      snprintf(url, sizeof(url), EXPLORE_URL "songs/?page=%d&page_size=%d&search=%s&era=%s&category=%s", page, PAGE_ROWS, q, e, categories[s->option]); break;
    case ERAS:       snprintf(url, sizeof(url), EXPLORE_URL "eras/?page_size=60"); break;
    case TOP_SONGS:  snprintf(url, sizeof(url), EXPLORE_URL "plays/top-songs/?limit=50&range=%s", ranges[s->option]); break;
    case TOP_ALBUMS: snprintf(url, sizeof(url), EXPLORE_URL "plays/top-albums/?limit=50&range=%s", ranges[s->option]); break;
    case TOP_PEOPLE: snprintf(url, sizeof(url), EXPLORE_URL "plays/top-producers/?limit=50&range=%s", ranges[s->option]); break;
    case SNIPPETS:   snprintf(url, sizeof(url), EXPLORE_URL "snippets/?page=%d&page_size=%d&q=%s", page, PAGE_ROWS, q); break;
    case COVERS:     snprintf(url, sizeof(url), EXPLORE_URL "covers/?page=%d&page_size=%d&q=%s", page, PAGE_ROWS, q); break;
    case BUYS:       snprintf(url, sizeof(url), EXPLORE_URL "groupbuys/?page=%d&page_size=%d&q=%s", page, PAGE_ROWS, q); break;
    case NUMBERS:    snprintf(url, sizeof(url), EXPLORE_URL "stats/catalogue/"); break;
    default: return;
    }
    finished = 0;
    loading = section;
    busy = kz_thread_start(&worker, load, NULL, KZ_THREAD_STACK, 0) == 0;
    if (!busy) s->error = -102;
    revision++;
}

static int scroll;                                           /* Text rechts, in Pixeln */

static void take(void)
{
    Section *s = &all[loading];
    pthread_join(worker, NULL);
    busy = 0;
    char *body = answer, *more = extra;
    answer = extra = NULL;
    s->error = result < 0 ? result : body ? 0 : -101;
    if (!s->error && s->want) free(body);                   /* inzwischen wurde etwas anderes verlangt */
    else if (!s->error) {
        free(s->body); free(s->text);
        s->text = more;                                     /* Rangliste: Antwort zum XP-Event */
        more = NULL;
        s->body = body;
        s->end = body + strlen(body);
        s->sel = s->top = 0;
        if (loading == at) scroll = 0;
        if (fill(loading)) {
            s->loaded = sceKernelGetProcessTime();
            if (s->last) s->sel = s->count ? s->count-1 : 0;
            else if (loading == TIMELINE) s->sel = next_anniversary(s);
        } else { s->error = -101; s->count = 0; s->loaded = 0; }
        s->last = 0;
    } else {
        free(body);
        s->count = 0;
        s->loaded = 0;
    }
    free(more);
    if (s->error) kz_log("[explore] section=%d error=%d", loading, s->error);
    revision++;
}

static void ask(int section)
{
    all[section].want = 1;
    all[section].error = 0;
    revision++;
}

void explore_enter(void)
{
    entered = 1;
    focus = AT_SECTIONS;
    settled = sceKernelGetProcessTime();
    revision++;
}

void explore_poll(void)
{
    if (editing) {
        char text[sizeof(all[0].query)];
        int rc = text_input_poll(text, sizeof(text));
        if (rc) editing = 0;
        if (rc > 0) {
            Section *s = &all[at];
            snprintf(s->query, sizeof(s->query), "%s", text);
            s->page = 0;
            *s->era = 0;
            focus = AT_LIST;
            ask(at);
        }
    }
    if (busy && __atomic_load_n(&finished, __ATOMIC_ACQUIRE)) take();
    if (!entered || busy) return;
    Section *s = &all[at];
    const uint64_t now = sceKernelGetProcessTime();
    if (at == ARCHIVE) return;
    if (at == MINE) {
        if (s->want || !s->loaded || (focus == AT_SECTIONS && now-s->loaded > 5000000)) fill_mine();
        return;
    }
    if (!s->want && !s->error && (!s->loaded || (focus == AT_SECTIONS && now-s->loaded > KEEP*1000000ULL)) && now-settled > 250000) s->want = 1;
    if (s->want) start(at);
}

unsigned explore_revision(void) { return revision; }

/* ---- Text rechts ----------------------------------------------------------- */

enum { L_TEXT, L_HEAD, L_BAR, L_GAP };
typedef struct { int kind, text, value; float ratio; } Line;
static Line lines[1200];
static char ink[64*1024];
static int line_count, ink_used, shown_section = -1, shown_row;
static unsigned shown_revision;
static const int line_height[] = {21, 30, 25, 9};
static const int line_size[] = {15, 18, 14, 0};

static int store(const char *text, size_t n)
{
    if (ink_used + (int)n + 1 > (int)sizeof(ink)) return -1;
    int start = ink_used;
    memcpy(ink+start, text, n);
    ink[start+(int)n] = 0;
    ink_used += (int)n+1;
    return start;
}

static void line(int kind, const char *text, size_t n, const char *value, float ratio)
{
    int t = store(text, n), v = value ? store(value, strlen(value)) : -1;
    if (t >= 0 && line_count < (int)(sizeof(lines)/sizeof(*lines))) lines[line_count++] = (Line){kind, t, v, ratio};
}

static void gap(void) { if (line_count && lines[line_count-1].kind != L_GAP) line(L_GAP, "", 0, NULL, 0); }

/* Bricht an Leerzeichen um. Ein Zeilenumbruch im Text bleibt einer. */
static void say(int kind, const char *text)
{
    char row[400];
    size_t used = 0;
    const float width = DW-44;
    while (*text) {
        while (*text == ' ') text++;
        size_t n = strcspn(text, " \n");
        if (n > sizeof(row)-2) n = sizeof(row)-2;
        if (n) {
            size_t before = used;
            if (used && used+n+2 < sizeof(row)) row[used++] = ' ';
            if (used+n+1 < sizeof(row)) { memcpy(row+used, text, n); used += n; }
            row[used] = 0;
            if (before && ui_text_width(row, line_size[kind]) > width) {
                line(kind, row, before, NULL, 0);
                memcpy(row, text, n);
                row[used = n] = 0;
            }
            text += n;
        }
        if (*text == '\n' || !*text) {
            if (used) line(kind, row, used, NULL, 0);
            used = 0;
            if (*text == '\n') { text++; if (*text == '\n') gap(); }
        }
    }
}

static void fact(const char *name, const char *text)
{
    if (!*text) return;
    char row[1200];
    snprintf(row, sizeof(row), "%s:  %s", name, text);
    say(L_TEXT, row);
}

static void field(const char *obj, const char *end, const char *key, const char *name)
{
    char text[900];
    text_of(obj, end, key, text, sizeof(text));
    fact(name, text);
}

/* Entfernt Markdown, Links und Quellennummern wie [12]. Ueberschriften werden eigene Zeilen. */
static void markdown(const char *text, const char *stop)
{
    char row[4096];
    while (*text && (!stop || text < stop)) {
        size_t n = 0;
        int head = 0, skip = 0;
        while (*text == '#') { head = 1; text++; }
        while (*text && *text != '\n' && (!stop || text < stop)) {
            const char c = *text;
            if (c == '*' || c == '`' || c == '\r') { text++; continue; }
            if (c == '!' && text[1] == '[') { text++; continue; }
            if (c == '[') {
                size_t digits = strspn(text+1, "0123456789");
                if (digits && text[1+digits] == ']') {
                    text += digits+2;
                    if (n && row[n-1] == ' ' && (*text == '.' || *text == ',' || *text == ' ' || *text == '[' || !*text)) n--;
                    continue;
                }
                text++; skip = 1;
                continue;
            }
            if (c == ']' && skip) {
                skip = 0;
                text++;
                if (*text == '(') { text += strcspn(text, ")\n"); if (*text == ')') text++; }
                continue;
            }
            if (!n && c == '-' && text[1] == ' ') { memcpy(row, "\u2022", 3); n = 3; text++; continue; }
            if (n+1 < sizeof(row)) row[n++] = c;
            text++;
        }
        row[n] = 0;
        if (*text == '\n') text++;
        if (n) { if (head) gap(); say(head ? L_HEAD : L_TEXT, row + strspn(row, " ")); }
        else gap();
    }
}

static void raw_markdown(const char *obj, const char *end, const char *key)
{
    const char *p = js_field(obj, end, key), *stop = p && *p == '"' ? js_skip_value(p, end) : NULL;
    if (!stop) return;
    char *text = malloc((size_t)(stop-p)+1);
    if (!text) return;
    js_string(p, end, text, (size_t)(stop-p)+1);
    markdown(text, NULL);
    free(text);
}

static void bars(const char *list, const char *end, const char *name, const char *count)
{
    long most = 1;
    char label[96], value[32];
    for (const char *p = js_list_first(list, end); p && *p != ']'; p = js_list_next(p, end)) {
        long n = number_of(p, end, count);
        if (n > most) most = n;
    }
    for (const char *p = js_list_first(list, end); p && *p != ']'; p = js_list_next(p, end)) {
        long n = number_of(p, end, count);
        text_of(p, end, name, label, sizeof(label));
        if (!*label) snprintf(label, sizeof(label), "%ld", number_of(p, end, name));
        if (!strcmp(name, "from")) snprintf(label, sizeof(label), "%ld\u2013%ld", number_of(p, end, "from"), number_of(p, end, "to"));
        line(L_BAR, label, strlen(label), grouped(n, value, sizeof(value)), (float)n/most);
    }
}

static void numbers_detail(const char *p, const char *end, int i)
{
    char a[32], b[96];
    const char *people = js_field(p, end, "people");
    switch (i) {
    case 0: {
        const char *kinds = js_field(p, end, "categories");
        long most = 1;
        snprintf(b, sizeof(b), KZ_TR("%s Songs im Verzeichnis", "%s songs in the database"), grouped(number_of(p, end, "total_songs"), a, sizeof(a)));
        say(L_HEAD, b);
        for (int k = 1; k < 5; k++) { long n = number_of(kinds, end, categories[k]); if (n > most) most = n; }
        for (int k = 1; k < 5; k++) {
            long n = number_of(kinds, end, categories[k]);
            const char *name = category_name(categories[k]);
            line(L_BAR, name, strlen(name), grouped(n, a, sizeof(a)), (float)n/most);
        }
        gap();
        const char *versions = js_field(p, end, "versions"), *buys = js_field(p, end, "group_buys");
        snprintf(b, sizeof(b), "%s", grouped(number_of(versions, end, "groups"), a, sizeof(a)));
        fact(KZ_TR("Songs mit eigenen Fassungen", "Songs with their own versions"), b);
        snprintf(b, sizeof(b), "%s", grouped(number_of(people, end, "total"), a, sizeof(a)));
        fact(KZ_TR("Beteiligte Personen", "People involved"), b);
        snprintf(b, sizeof(b), "%s", grouped(number_of(buys, end, "total"), a, sizeof(a)));
        fact("Group Buys", b);
        break;
    }
    case 1: bars(js_field(p, end, "eras"), end, "name", "total"); break;
    case 2: bars(js_field(p, end, "recorded_per_year"), end, "year", "count"); break;
    case 3: bars(js_field(p, end, "leaks_per_year"), end, "year", "count"); break;
    case 4: bars(js_field(p, end, "leak_types"), end, "type", "count"); break;
    case 5: bars(js_field(people, end, "top_producers"), end, "name", "songs"); break;
    case 6: bars(js_field(people, end, "top_engineers"), end, "name", "songs"); break;
    case 7: bars(js_field(people, end, "top_artists"), end, "name", "songs"); break;
    case 8: bars(js_field(js_field(p, end, "tempo"), end, "histogram"), end, "from", "count"); break;
    case 9: bars(js_field(js_field(p, end, "keys"), end, "counts"), end, "key", "count"); break;
    }
}

static void rank_detail(const char *p, const char *end)
{
    char a[32], b[96];
    long rank = number_of(p, end, "rank"), before = number_of(p, end, "previous_rank");
    snprintf(b, sizeof(b), KZ_TR("Platz %ld", "Rank %ld"), rank);
    say(L_HEAD, b);
    if (before > 0 && before != rank) {
        snprintf(b, sizeof(b), before > rank ? KZ_TR("%ld Plätze nach oben", "Up %ld places") : KZ_TR("%ld Plätze nach unten", "Down %ld places"), labs(before-rank));
        say(L_TEXT, b);
    }
    gap();
    fact(KZ_TR("Wiedergaben", "Plays"), grouped(number_of(p, end, "plays"), a, sizeof(a)));
    fact(KZ_TR("Hörer", "Listeners"), grouped(number_of(p, end, "listeners"), a, sizeof(a)));
    if (number_of(p, end, "minutes")) fact(KZ_TR("Gehörte Minuten", "Minutes played"), grouped(number_of(p, end, "minutes"), a, sizeof(a)));
    if (number_of(p, end, "likes")) fact(KZ_TR("Gemerkt", "Likes"), grouped(number_of(p, end, "likes"), a, sizeof(a)));
}

static void event_detail(const char *text)
{
    if (!text) return;
    const char *end = text+strlen(text), *event = js_field(js_ws(text, end), end, "data");
    char name[96], until[48], row[240];
    if (!event || *event != '{' || !flag_of(event, end, "live")) return;
    text_of(event, end, "name", name, sizeof(name));
    text_of(event, end, "endsAt", until, sizeof(until));
    char date[24];
    nice_date(until, date, sizeof(date));
    snprintf(row, sizeof(row), KZ_TR("Gerade auf juicewrld.io: %s", "Now on juicewrld.io: %s"), name);
    gap();
    say(L_HEAD, row);
    fact(KZ_TR("Läuft bis", "Runs until"), *until ? date : "");
}

static void mine_detail(const Row *r)
{
    char a[96], b[160];
    const long total = (long)stats_seconds();
    if (r) {
        fact(KZ_TR("Gehört", "Listened"), r->right);
        snprintf(b, sizeof(b), "%.1f %%", total ? 100.0*r->released/total : 0);
        fact(KZ_TR("Anteil an allem", "Share of everything"), b);
        gap();
    }
    snprintf(b, sizeof(b), KZ_TR("Insgesamt %s", "%s in total"), time_text(total, a, sizeof(a)));
    say(L_HEAD, b);
    fact(KZ_TR("Verschiedene Songs", "Different songs"), grouped(stats_count(), a, sizeof(a)));
    fact(KZ_TR("Gespielte Songs", "Songs played"), grouped((long)stats_plays(), a, sizeof(a)));
    fact(KZ_TR("Davon Live-Radio", "Of that live radio"), time_text((long)stats_radio_seconds(), a, sizeof(a)));
    gap();
    say(L_HEAD, KZ_TR("Die letzten 7 Tage", "The last 7 days"));
    uint32_t most = 1;
    for (int i = 0; i < STATS_DAYS; i++) if (stats_day(i) > most) most = stats_day(i);
    const char *const days[7] = {KZ_TR("Sonntag", "Sunday"), KZ_TR("Montag", "Monday"), KZ_TR("Dienstag", "Tuesday"), KZ_TR("Mittwoch", "Wednesday"),
        KZ_TR("Donnerstag", "Thursday"), KZ_TR("Freitag", "Friday"), KZ_TR("Samstag", "Saturday")};
    time_t now = time(NULL);
    struct tm *t = localtime(&now);
    for (int i = 0; i < STATS_DAYS; i++) {
        const char *name = !i ? KZ_TR("Heute", "Today") : t ? days[(t->tm_wday+14-i)%7] : "";
        line(L_BAR, name, strlen(name), time_text((long)stats_day(i), a, sizeof(a)), (float)stats_day(i)/most);
    }
}

static void compose(void)
{
    Section *s = &all[at];
    line_count = ink_used = 0;
    if (at == ARCHIVE) {
        say(L_TEXT, KZ_TR("Der ältere Bereich mit den Daten von juicewrld.io: Veröffentlichungen, Personen, Leak-Archiv, laufende Group Buys, neue Einträge, tägliche Songs und mehr.",
                          "The older area with data from juicewrld.io: releases, people, leaker archive, current group buys, new entries, daily songs and more."));
        gap();
        say(L_TEXT, KZ_TR("Mit X öffnen, mit O kommst du hierher zurück.", "Open with X, O brings you back here."));
        return;
    }
    if (!s->count) return;
    const Row *r = &s->rows[s->sel];
    if (at == MINE) { mine_detail(r); while (line_count && lines[line_count-1].kind == L_GAP) line_count--; return; }
    const char *p = r->json, *end = s->end;
    char a[900], b[128], c[32];
    switch (at) {
    case NEWS:
        text_of(p, end, "summary", a, sizeof(a));
        if (*a) { say(L_TEXT, a); gap(); }
        raw_markdown(p, end, "body");
        break;
    case TIMELINE: {
        int y = 0, m = 0, d = 0;
        time_t now = time(NULL);
        struct tm *t = localtime(&now);
        text_of(p, end, "date", b, sizeof(b));
        int got = sscanf(b, "%4d-%2d-%2d", &y, &m, &d);
        if (t && y) {
            const int years = t->tm_year+1900-y, today = got == 3 && m == t->tm_mon+1 && d == t->tm_mday;
            if (years > 0) {
                snprintf(a, sizeof(a), today ? KZ_TR("Heute vor %d Jahren", "%d years ago today") : KZ_TR("Vor %d Jahren", "%d years ago"), years);
                say(L_HEAD, a);
            }
        }
        text_of(p, end, "text", a, sizeof(a));
        say(L_TEXT, a);
        break;
    }
    case STORY: {
        const char *from = s->text ? chapter(s->text, s->sel) : NULL, *to = from && *from ? strstr(from+1, "\n#") : NULL;
        if (from && s->sel) from += strcspn(from, "\n");
        if (from) markdown(from, to ? to+1 : NULL);
        gap();
        say(L_TEXT, KZ_TR("Text auf Englisch, Quellen auf juicewrldapi.com", "Sources at juicewrldapi.com"));
        break;
    }
    case SONGS: {
        field(p, end, "credited_artists", KZ_TR("Künstler", "Artist"));
        field(p, end, "producers", KZ_TR("Produktion", "Producers"));
        field(p, end, "engineers", KZ_TR("Toningenieur", "Engineers"));
        text_of(p, end, "bpm", b, sizeof(b));
        text_of(p, end, "key", c, sizeof(c));
        gap();
        if (*b) add(b, sizeof(b), "BPM");
        fact(KZ_TR("Tempo", "Tempo"), b);
        fact(KZ_TR("Tonart", "Key"), c);
        gap();
        field(p, end, "record_dates", KZ_TR("Aufnahme", "Recorded"));
        field(p, end, "recording_locations", KZ_TR("Studio", "Studio"));
        field(p, end, "preview_date", KZ_TR("Vorschau", "Previewed"));
        field(p, end, "release_date", KZ_TR("Veröffentlicht", "Released"));
        field(p, end, "dates", KZ_TR("Verlauf", "History"));
        gap();
        field(p, end, "additional_information", KZ_TR("Hinweis", "Note"));
        field(p, end, "instrumentals", "Instrumental");
        field(p, end, "bitrate", KZ_TR("Dateien", "Files"));
        field(js_field(p, end, "groupbuy_info"), end, "price", "Group Buy");
        break;
    }
    case ERAS: {
        fact(KZ_TR("Kurzname", "Short name"), r->right);
        fact(KZ_TR("Zeitraum", "Period"), r->sub);
        fact(KZ_TR("Wiedergaben", "Plays"), grouped(number_of(p, end, "play_count"), c, sizeof(c)));
        const Section *n = &all[NUMBERS];
        for (const char *e = n->count ? js_list_first(js_field(n->rows[0].json, n->end, "eras"), n->end) : NULL; e && *e != ']'; e = js_list_next(e, n->end)) {
            text_of(e, n->end, "name", b, sizeof(b));
            if (strcmp(b, r->right)) continue;
            gap();
            long most = number_of(e, n->end, "total");
            for (int k = 1; k < 5; k++) {
                long v = number_of(e, n->end, categories[k]);
                const char *name = category_name(categories[k]);
                line(L_BAR, name, strlen(name), grouped(v, c, sizeof(c)), most ? (float)v/most : 0);
            }
        }
        break;
    }
    case COMMENTS: {
        const char *song = js_field(p, end, "song"), *at_ms = js_field(p, end, "atMs");
        text_of(p, end, "text", a, sizeof(a));
        ui_printable(a);
        say(L_TEXT, a[strspn(a, " ")] ? a : r->title);
        gap();
        text_of(js_field(p, end, "author"), end, "name", b, sizeof(b));
        ui_printable(b);
        fact(KZ_TR("Geschrieben von", "Written by"), b);
        fact(KZ_TR("Am", "On"), r->right);
        if (at_ms && isdigit((unsigned char)*at_ms)) {
            const long sec = number_of(p, end, "atMs")/1000;
            snprintf(b, sizeof(b), "%ld:%02ld", sec/60, sec%60);
            fact(KZ_TR("Stelle im Song", "Position in the song"), b);
        }
        if (number_of(p, end, "likes") > 0) fact(KZ_TR("Gefällt", "Likes"), grouped(number_of(p, end, "likes"), c, sizeof(c)));
        gap();
        fact("Song", r->song);
        field(song, end, "era", KZ_TR("Ära", "Era"));
        break;
    }
    case FILES:
        field(p, end, "filename", KZ_TR("Datei", "File"));
        field(p, end, "tagLabel", KZ_TR("Art", "Type"));
        field(p, end, "sizeText", KZ_TR("Größe", "Size"));
        field(p, end, "holds", KZ_TR("Inhalt", "Contents"));
        field(p, end, "where", KZ_TR("Gehört zu", "Belongs to"));
        gap();
        fact("Song", r->song);
        field(p, end, "era", KZ_TR("Ära", "Era"));
        gap();
        say(L_TEXT, KZ_TR("X spielt den passenden Song, wenn es ihn im Katalog gibt. Die Datei selbst gibt juicewrld.io nicht an die App heraus.",
                          "X plays the matching song if the catalog has it. juicewrld.io does not hand out the file itself to the app."));
        break;
    case BOARD:
        snprintf(b, sizeof(b), KZ_TR("Platz %ld", "Rank %ld"), number_of(p, end, "place"));
        say(L_HEAD, b);
        fact(board_name(s->option), r->right);
        snprintf(b, sizeof(b), "%ld", number_of(p, end, "level"));
        fact("Level", b);
        fact("XP", grouped(number_of(p, end, "xp"), c, sizeof(c)));
        if (number_of(p, end, "plays")) fact(KZ_TR("Wiedergaben", "Plays"), grouped(number_of(p, end, "plays"), c, sizeof(c)));
        event_detail(s->text);
        gap();
        say(L_TEXT, KZ_TR("Rangliste der Webseite juicewrld.io. Sie hat nichts mit deinem Level in JuiceBox zu tun.",
                          "Leaderboard of the website juicewrld.io. It has nothing to do with your level in JuiceBox."));
        break;
    case TOP_SONGS:
        rank_detail(p, end);
        gap();
        field(p, end, "length", KZ_TR("Laufzeit", "Duration"));
        field(p, end, "producers", KZ_TR("Produktion", "Producers"));
        text_of(p, end, "category", b, sizeof(b));
        fact(KZ_TR("Art", "Type"), category_name(b));
        break;
    case TOP_ALBUMS:
        rank_detail(p, end);
        gap();
        field(p, end, "artist_name", KZ_TR("Künstler", "Artist"));
        text_of(p, end, "release_date", b, sizeof(b));
        nice_date(b, a, sizeof(a));
        fact(KZ_TR("Veröffentlicht", "Released"), *b ? a : "");
        snprintf(b, sizeof(b), "%ld", number_of(p, end, "tracks"));
        fact(KZ_TR("Titel", "Tracks"), b);
        break;
    case TOP_PEOPLE:
        rank_detail(p, end);
        snprintf(b, sizeof(b), "%ld", number_of(p, end, "songs"));
        fact("Songs", b);
        break;
    case SNIPPETS:
        fact(KZ_TR("Laufzeit", "Duration"), r->right);
        field(p, end, "folder_title", KZ_TR("Ordner", "Folder"));
        field(p, end, "title", KZ_TR("Datei", "File"));
        text_of(p, end, "created_at", b, sizeof(b));
        nice_date(b, a, sizeof(a));
        fact(KZ_TR("Hinzugefügt", "Added"), *b ? a : "");
        gap();
        say(L_TEXT, KZ_TR("X spielt das Snippet, Viereck den ganzen Song, wenn es ihn im Katalog gibt.", "X plays the snippet, Square the full song if the catalog has it."));
        break;
    case COVERS:
        field(p, end, "artist", KZ_TR("Gestaltet von", "Made by"));
        fact("Song", r->song);
        field(p, end, "variant", KZ_TR("Variante", "Variant"));
        fact(KZ_TR("Original", "Original"), r->right);
        text_of(p, end, "modified", b, sizeof(b));
        nice_date(b, a, sizeof(a));
        fact(KZ_TR("Stand", "Updated"), *b ? a : "");
        break;
    case BUYS: {
        long goal = number_of(p, end, "goal_usd"), raised = number_of(p, end, "raised_usd");
        snprintf(b, sizeof(b), "%s $", grouped(raised, c, sizeof(c)));
        const char *label = KZ_TR("Gesammelt", "Raised");
        line(L_BAR, label, strlen(label), b, goal > 0 ? (raised > goal ? 1 : (float)raised/goal) : 0);
        if (goal) { snprintf(b, sizeof(b), "%s $", grouped(goal, c, sizeof(c))); fact(KZ_TR("Ziel", "Goal"), b); }
        text_of(p, end, "started_on", b, sizeof(b)); nice_date(b, a, sizeof(a)); fact(KZ_TR("Beginn", "Started"), *b ? a : "");
        text_of(p, end, "ended_on", b, sizeof(b)); nice_date(b, a, sizeof(a)); fact(KZ_TR("Ende", "Ended"), *b ? a : "");
        text_of(p, end, "outcome", b, sizeof(b)); fact(KZ_TR("Ergebnis", "Outcome"), outcome_name(b));
        field(p, end, "host", KZ_TR("Organisiert von", "Hosted by"));
        if (flag_of(p, end, "is_fake")) say(L_TEXT, KZ_TR("Als Fälschung markiert", "Marked as fake"));
        gap();
        for (const char *q = js_list_first(js_field(p, end, "songs"), end); q && *q != ']'; q = js_list_next(q, end)) field(q, end, "name", "Song");
        gap();
        field(p, end, "notes", KZ_TR("Hinweis", "Note"));
        break;
    }
    case NUMBERS: numbers_detail(p, end, s->sel); break;
    }
    while (line_count && lines[line_count-1].kind == L_GAP) line_count--;
}

static int has_art(int section) { return section == SONGS || section == COMMENTS || section == FILES || (section == MINE && !all[MINE].option) || section == TOP_SONGS || section == TOP_ALBUMS || section == SNIPPETS || section == COVERS || section == BUYS; }
static int art_size(void) { return at == COVERS ? 176 : 96; }

static int text_height(void)
{
    int h = 0;
    for (int i = 0; i < line_count; i++) h += line_height[lines[i].kind];
    return h;
}

/* Baut rechts neu auf, wenn sich Auswahl, Daten oder Sprache geaendert haben. */
static void refresh(void)
{
    static Lang lang;
    Section *s = &all[at];
    if (at == MINE && s->loaded && s->lang != i18n_lang()) fill_mine();
    if (s->body && s->count && s->lang != i18n_lang()) { int sel = s->sel; fill(at); s->sel = sel < s->count ? sel : 0; }
    if (shown_section == at && shown_row == s->sel && shown_revision == revision && lang == i18n_lang()) return;
    if (shown_section != at || shown_row != s->sel) scroll = 0;
    shown_section = at; shown_row = s->sel; shown_revision = revision; lang = i18n_lang();
    compose();
}

/* ---- Bedienung ------------------------------------------------------------- */

static int searchable(void) { return at == SONGS || at == FILES || at == SNIPPETS || at == COVERS || at == BUYS; }
static int pages(const Section *s) { return (s->total+PAGE_ROWS-1)/PAGE_ROWS; }
static int paged(void) { return searchable() || at == NEWS || at == COMMENTS; }
static int charted(void) { return at == TOP_SONGS || at == TOP_ALBUMS || at == TOP_PEOPLE; }
static int ranked(void) { return charted() || at == BOARD || at == MINE; }
static int options(void) { return charted() ? 3 : at == SONGS ? 5 : at == FILES ? FILE_TAGS : at == BOARD ? BOARDS : at == MINE ? 2 : 0; }

static int detail_room(void) { return H-40-(has_art(at) ? art_size()+16 : 64); }

/* Eine Seite ist unterwegs: X soll dann keine Zeile der alten Seite treffen. */
static int waiting(void) { return all[at].want || (busy && loading == at); }

static void turn(int step, int last)
{
    Section *s = &all[at];
    if (!paged() || s->page+step < 0 || s->page+step >= pages(s)) return;
    s->page += step;
    s->last = last;
    ask(at);
}

/* Der Filter gilt nur auf dem Weg ueber die Aeren, "Alle Songs" zeigt wieder alles. */
static void leave_era(void)
{
    Section *s = &all[SONGS];
    *s->era = 0;
    s->page = s->count = s->option = s->error = 0;
    s->loaded = 0;
    if (busy && loading == SONGS) s->want = 1;                  /* diese Antwort verwerfen */
}

int explore_input(unsigned pressed, unsigned repeat)
{
    Section *s = &all[at];
    const int move = !!(repeat & PAD_BUTTON_DOWN) - !!(repeat & PAD_BUTTON_UP);
    if (editing) return EXPLORE_STAY;
    if (pressed & (PAD_BUTTON_CIRCLE|PAD_BUTTON_LEFT)) {
        if (focus == AT_LIST && at == SONGS && *s->era) {       /* kam aus den Aeren */
            leave_era();
            at = ERAS;
            revision++;
            return EXPLORE_STAY;
        }
        if (focus) { focus--; revision++; return EXPLORE_STAY; }
        return pressed & PAD_BUTTON_CIRCLE ? EXPLORE_BACK : EXPLORE_STAY;
    }
    if ((pressed & PAD_BUTTON_TRIANGLE) && searchable()) {
        editing = text_input_open(s->query);
        return EXPLORE_STAY;
    }
    if (focus == AT_SECTIONS) {
        if (move && at+move >= 0 && at+move < SECTIONS) {
            if (*all[SONGS].era) leave_era();
            at += move;
            settled = sceKernelGetProcessTime();
            revision++;
        } else if (pressed & (PAD_BUTTON_CROSS|PAD_BUTTON_RIGHT)) {
            if (at == ARCHIVE) return EXPLORE_ARCHIVE;
            focus = AT_LIST;
            if (!s->loaded && !waiting()) ask(at);
            revision++;
        }
        return EXPLORE_STAY;
    }
    if (pressed & (PAD_BUTTON_L2|PAD_BUTTON_R2)) { turn(pressed & PAD_BUTTON_R2 ? 1 : -1, 0); return EXPLORE_STAY; }
    if ((pressed & PAD_BUTTON_SQUARE) && options()) {
        s->option = (s->option+1) % options();
        s->page = s->sel = s->top = 0;
        ask(at);
        return EXPLORE_STAY;
    }
    if (!s->count) {
        if (move && waiting()) revision++;                      /* wie unten: erst die Antwort abwarten */
        if ((pressed & PAD_BUTTON_CROSS) && !waiting()) ask(at);
        return EXPLORE_STAY;
    }
    if (focus == AT_DETAIL) {
        refresh();
        int most = text_height()-detail_room(), next = scroll+move*42;
        if (next > most) next = most;
        if (next < 0) next = 0;
        if (next != scroll) { scroll = next; revision++; shown_revision = revision; }
    } else if (move) {
        if (s->sel+move >= 0 && s->sel+move < s->count) {
            s->sel += move;
            if (s->sel < s->top) s->top = s->sel;
            if (s->sel >= s->top+VISIBLE) s->top = s->sel-VISIBLE+1;
            revision++;
        } else if (waiting()) revision++;                       /* nicht aus Versehen die Seite verlassen */
        else if (paged() && (pressed & (PAD_BUTTON_UP|PAD_BUTTON_DOWN))) turn(move, move < 0);
    }
    if (waiting()) return EXPLORE_STAY;
    const Row *r = &s->rows[s->sel];
    if ((pressed & PAD_BUTTON_SQUARE) && *r->song) return EXPLORE_PLAY;
    if (pressed & PAD_BUTTON_CROSS) {
        if (at == SNIPPETS) return EXPLORE_SNIPPET;
        if (at == ERAS) {
            Section *songs = &all[SONGS];
            snprintf(songs->era, sizeof(songs->era), "%s", r->right);
            *songs->query = 0;
            songs->page = songs->option = 0;
            at = SONGS;
            ask(at);
            return EXPLORE_STAY;
        }
        if (*r->song) return EXPLORE_PLAY;
    }
    if (focus == AT_LIST && (pressed & (PAD_BUTTON_CROSS|PAD_BUTTON_RIGHT))) { focus = AT_DETAIL; revision++; }
    return EXPLORE_STAY;
}

const char *explore_song(const char **path, int *released)
{
    const Section *s = &all[at];
    if (!s->count) return "";
    const Row *r = &s->rows[s->sel];
    *path = at == SNIPPETS ? "" : r->path;
    *released = r->released;
    return r->song;
}

int explore_snippets(ApiTrack *out, int cap, int *start)
{
    const Section *s = &all[SNIPPETS];
    int n = 0;
    *start = -1;
    for (int i = 0; i < s->count && n < cap; i++) {
        if (!music_snippet_path(s->rows[i].path)) continue;
        if (i == s->sel) *start = n;
        out[n] = (ApiTrack){0};
        snprintf(out[n].path, sizeof(out[n].path), "%s", s->rows[i].path);
        snprintf(out[n].title, sizeof(out[n].title), "%s", s->rows[i].title);
        snprintf(out[n++].era, sizeof(out[0].era), "Snippet");
    }
    return n;
}

const char *explore_hints(void)
{
    const Section *s = &all[at];
    if (focus == AT_SECTIONS) return KZ_TR("Hoch / Runter  Bereich     X  Öffnen     O  Zurück", "Up / Down  Section     X  Open     O  Back");
    if (focus == AT_DETAIL) return KZ_TR("Hoch / Runter  Lesen     Links  Zur Liste     O  Zurück", "Up / Down  Read     Left  To the list     O  Back");
    if (!s->count) return KZ_TR("X  Neu laden     O  Zurück", "X  Reload     O  Back");
    if (at == BOARD) return KZ_TR("Viereck  Andere Liste     Rechts  Details     O  Zurück", "Square  Other board     Right  Details     O  Back");
    if (at == MINE) return s->option ? KZ_TR("Viereck  Songs zeigen     Rechts  Details     O  Zurück", "Square  Show songs     Right  Details     O  Back")
                                     : KZ_TR("X  Abspielen     Viereck  Ären zeigen     Rechts  Details     O  Zurück", "X  Play     Square  Show eras     Right  Details     O  Back");
    if (at == COMMENTS) return KZ_TR("X  Song abspielen     Rechts  Details     L2 / R2  Seite     O  Zurück", "X  Play song     Right  Details     L2 / R2  Page     O  Back");
    if (!*s->rows[s->sel].song && (at == COVERS || at == BUYS))
        return KZ_TR("X  Details     Dreieck  Suchen     L2 / R2  Seite     O  Zurück", "X  Details     Triangle  Search     L2 / R2  Page     O  Back");
    if (!*s->rows[s->sel].song && at == SNIPPETS)
        return KZ_TR("X  Snippet     Rechts  Details     Dreieck  Suchen     L2 / R2  Seite     O  Zurück", "X  Snippet     Right  Details     Triangle  Search     L2 / R2  Page     O  Back");
    switch (at) {
    case SONGS: case FILES: return KZ_TR("X  Abspielen     Rechts  Details     Dreieck  Suchen     Viereck  Filter     L2 / R2  Seite     O  Zurück",
                             "X  Play     Right  Details     Triangle  Search     Square  Filter     L2 / R2  Page     O  Back");
    case SNIPPETS: return KZ_TR("X  Snippet     Viereck  Ganzer Song     Rechts  Details     Dreieck  Suchen     L2 / R2  Seite     O  Zurück",
                                "X  Snippet     Square  Full song     Right  Details     Triangle  Search     L2 / R2  Page     O  Back");
    case COVERS: case BUYS: return KZ_TR("X  Song abspielen     Rechts  Details     Dreieck  Suchen     L2 / R2  Seite     O  Zurück",
                                         "X  Play song     Right  Details     Triangle  Search     L2 / R2  Page     O  Back");
    case ERAS: return KZ_TR("X  Songs dieser Ära     Rechts  Details     O  Zurück", "X  Songs of this era     Right  Details     O  Back");
    case TOP_SONGS: return KZ_TR("X  Abspielen     Viereck  Zeitraum     Rechts  Details     O  Zurück", "X  Play     Square  Period     Right  Details     O  Back");
    case TOP_ALBUMS: case TOP_PEOPLE: return KZ_TR("Viereck  Zeitraum     Rechts  Details     O  Zurück", "Square  Period     Right  Details     O  Back");
    default: return KZ_TR("X  Lesen     Hoch / Runter  Auswahl     O  Zurück", "X  Read     Up / Down  Select     O  Back");
    }
}

int explore_cover_paths(const char **out)
{
    const Section *s = &all[at];
    for (int i = 0; i <= VISIBLE; i++) out[i] = "";
    if (!has_art(at) || at == ARCHIVE) return VISIBLE+1;
    for (int i = 0; i < VISIBLE && s->top+i < s->count; i++) out[i] = s->rows[s->top+i].art;
    if (s->count) out[VISIBLE] = s->rows[s->sel].art;
    return VISIBLE+1;
}

/* ---- Zeichnen --------------------------------------------------------------- */

static void draw_detail(const Section *s, const UiTexture *covers, int focused)
{
    const float in = DX+22, iw = DW-44;
    const Row *r = s->count ? &s->rows[s->sel] : NULL;
    const char *title = at == ARCHIVE ? KZ_TR("Mehr von juicewrld.io", "More from juicewrld.io") : at == TIMELINE && r ? r->sub : r ? r->title : "";
    float y = Y_TOP+20;
    if (r && has_art(at)) {
        const int size = art_size();
        ui_draw_track_cover(&covers[VISIBLE], r->title, "", in, y, (float)size);
        ui_text(at == COMMENTS ? r->song : r->title, in+size+18, y+(size-52)/2.f, 20, THEME_TEXT, iw-size-18);
        ui_text(r->sub, in+size+18, y+(size-52)/2.f+31, 14, THEME_TEXT_DIM, iw-size-18);
        y += (float)size+16;
    } else {
        ui_text(title, in, y+4, 22, THEME_TEXT, iw);
        ui_rect(in, y+42, iw, 1, THEME_DIVIDER);
        y += 54;
    }
    const int total = text_height(), room = (int)(Y_TOP+H-14-y);
    int off = -scroll;
    for (int i = 0; i < line_count; i++) {
        const Line *l = &lines[i];
        const int h = line_height[l->kind];
        if (off >= 0 && off+h <= room) {
            const float ly = y+(float)off;
            if (l->kind == L_BAR) {
                const float bx = in+iw*.43f, bw = iw*.57f-62;
                ui_text(ink+l->text, in, ly+2, 14, THEME_TEXT_DIM, iw*.43f-10);
                ui_round_rect(bx, ly+7, bw, 8, 4, THEME_TRACK_BG);
                if (l->ratio > 0) ui_round_rect(bx, ly+7, bw*l->ratio < 8 ? 8 : bw*l->ratio, 8, 4, THEME_ACCENT);
                ui_text_right(l->value >= 0 ? ink+l->value : "", in+iw, ly+2, 14, THEME_TEXT);
            } else if (l->kind != L_GAP) ui_text(ink+l->text, in, ly, line_size[l->kind], l->kind == L_HEAD ? THEME_ACCENT : THEME_TEXT_DIM, iw);
        }
        off += h;
    }
    if (total > room) {                                         /* Leiste: hier geht es weiter */
        const float track = (float)room, knob = track*room/total;
        ui_round_rect(DX+DW-11, y, 4, track, 2, THEME_TRACK_BG);
        ui_round_rect(DX+DW-11, y+(track-knob)*scroll/(total-room), 4, knob, 2, focused ? THEME_ACCENT : THEME_TEXT_FAINT);
    }
}

void explore_draw(int focused, const UiTexture *covers)
{
    const char *const names[SECTIONS] = {KZ_TR("Neuigkeiten", "News"), KZ_TR("Zeitleiste", "Timeline"), KZ_TR("Seine Geschichte", "His story"),
        KZ_TR("Kommentare", "Comments"), KZ_TR("Alle Songs", "All songs"), KZ_TR("Ären", "Eras"), KZ_TR("Dateien", "Files"), KZ_TR("Top-Songs", "Top songs"), KZ_TR("Top-Alben", "Top albums"),
        KZ_TR("Top-Produzenten", "Top producers"), KZ_TR("Rangliste", "Leaderboard"), KZ_TR("Snippets", "Snippets"), KZ_TR("Cover-Galerie", "Cover gallery"), "Group Buys", KZ_TR("Zahlen", "Numbers"), KZ_TR("Deine Statistik", "Your stats"), KZ_TR("Mehr", "More")};
    static const UiIcon icons[SECTIONS] = {UI_ICON_INFO, UI_ICON_LIST, UI_ICON_BOOKS, UI_ICON_CHAT, UI_ICON_NOTE, UI_ICON_ALBUM, UI_ICON_DISK, UI_ICON_TREND, UI_ICON_STAR,
        UI_ICON_CROWN, UI_ICON_LEVEL, UI_ICON_WAVES, UI_ICON_SLEEVES, UI_ICON_PARTY, UI_ICON_SLIDERS, UI_ICON_HEART, UI_ICON_FOLDER};
    refresh();
    Section *s = &all[at];
    char text[200], a[32], b[32];
    ui_text(KZ_TR("Entdecken", "Discover"), UI_PAD, 104, 28, THEME_TEXT, 300);

    /* Kopf: Filter oder Suche ueber der Liste, Seite ueber den Details */
    *text = 0;
    if (*s->era && at == SONGS) add(text, sizeof(text), s->era);
    if (*s->query) add(text, sizeof(text), s->query);
    if (at == SONGS && s->option) add(text, sizeof(text), category_name(categories[s->option]));
    if (at == FILES && s->option) add(text, sizeof(text), tag_name(s->option));
    if (at == BOARD) add(text, sizeof(text), board_name(s->option));
    if (at == COMMENTS) add(text, sizeof(text), KZ_TR("Neueste zuerst", "Newest first"));
    if (at == MINE) add(text, sizeof(text), s->option ? KZ_TR("Meistgehörte Ären", "Most played eras") : KZ_TR("Meistgehörte Songs", "Most played songs"));
    if (charted()) add(text, sizeof(text), s->option == 0 ? KZ_TR("Letzte 7 Tage", "Last 7 days") : s->option == 1 ? KZ_TR("Letzte 30 Tage", "Last 30 days") : KZ_TR("Gesamte Zeit", "All time"));
    if (at == NEWS) add(text, sizeof(text), KZ_TR("Meldungen der Seite", "Posts from the site"));
    if (!*text && searchable()) snprintf(text, sizeof(text), "%s", KZ_TR("Dreieck: suchen", "Triangle: search"));
    ui_text(text, LX+4, 116, 15, THEME_ACCENT, LW-10);
    if (s->count && paged()) {
        int first = s->page*PAGE_ROWS+s->sel+1;
        if (at == COMMENTS) snprintf(text, sizeof(text), KZ_TR("Seite %d", "Page %d"), s->page+1);
        else snprintf(text, sizeof(text), KZ_TR("%s von %s", "%s of %s"), grouped(first, a, sizeof(a)), grouped(s->total, b, sizeof(b)));
        ui_text_right(text, LX+LW-4, 116, 15, THEME_TEXT_DIM);
    }
    ui_text_right(at == MINE ? KZ_TR("Nur auf dieser PS5", "Only on this PS5") : at == COMMENTS || at == FILES || at == BOARD || at == ARCHIVE ? "juicewrld.io" : "juicewrldapi.com", UI_W-UI_PAD, 116, 14, THEME_TEXT_FAINT);

    ui_panel(SX, Y_TOP, SW, H);
    for (int i = 0; i < SECTIONS; i++) {
        const float y = Y_TOP+7+i*27;
        const int on = i == at;
        if (i == SONGS || i == TOP_SONGS || i == SNIPPETS || i == NUMBERS) ui_rect(SX+20, y-1, SW-40, 1, THEME_DIVIDER);
        if (on) ui_round_rect(SX+8, y, SW-16, 25, 7, focus == AT_SECTIONS ? THEME_CARD_SEL : THEME_CARD_SEL_DIM);
        if (on && focused && focus == AT_SECTIONS) ui_round_outline(SX+8, y, SW-16, 25, 7, 2, THEME_FOCUS);
        ui_icon(icons[i], SX+20, y+5, 15, on ? THEME_ACCENT : THEME_TEXT_DIM);
        ui_text(names[i], SX+46, y+4, 15, on ? THEME_TEXT : THEME_TEXT_DIM, SW-64);
    }

    ui_panel(LX, Y_TOP, LW, H);
    ui_panel(DX, Y_TOP, DW, H);
    if (focused && focus == AT_DETAIL) ui_round_outline(DX, Y_TOP, DW, H, UI_RADIUS, 2, THEME_FOCUS);
    if (at == ARCHIVE) {
        ui_icon(UI_ICON_FOLDER, LX+LW/2-30, Y_TOP+150, 60, THEME_ACCENT);
        ui_text_centered(KZ_TR("X drücken zum Öffnen", "Press X to open"), LX+LW/2, Y_TOP+232, 19, THEME_TEXT);
        draw_detail(s, covers, 0);
        return;
    }
    if (!s->count) {
        const char *message = s->error == -429 ? KZ_TR("Zu viele Anfragen. Bitte kurz warten.", "Too many requests. Please wait a moment.") :
            s->error == -503 ? KZ_TR("Die Seite macht gerade Pause.", "The site is taking a break.") :
            s->error ? at == COMMENTS || at == FILES || at == BOARD ? KZ_TR("Keine Verbindung zu juicewrld.io", "No connection to juicewrld.io") : KZ_TR("Keine Verbindung zu juicewrldapi.com", "No connection to juicewrldapi.com") :
            at == MINE ? KZ_TR("Hör ein paar Songs, dann steht hier deine Statistik", "Play a few songs and your stats show up here") :
            s->loaded ? KZ_TR("Keine Treffer", "No matches") : KZ_TR("Wird geladen …", "Loading …");
        ui_text_centered(message, LX+LW/2, Y_TOP+196, 19, THEME_TEXT);
        if (s->error) ui_text_centered(KZ_TR("Mit X versuchst du es noch einmal", "Press X to try again"), LX+LW/2, Y_TOP+226, 15, THEME_TEXT_DIM);
        return;
    }
    const int art = has_art(at);
    if (s->sel < s->top) s->top = s->sel;
    if (s->sel >= s->top+VISIBLE) s->top = s->sel-VISIBLE+1;
    for (int i = 0; i < VISIBLE && s->top+i < s->count; i++) {
        const Row *r = &s->rows[s->top+i];
        const float y = Y_TOP+7+i*ROW_H;
        const int on = s->top+i == s->sel;
        if (on) ui_round_rect(LX+8, y, LW-16, ROW_H-3, 9, focus == AT_LIST ? THEME_CARD_SEL : THEME_CARD_SEL_DIM);
        if (on && focused && focus == AT_LIST) ui_round_outline(LX+8, y, LW-16, ROW_H-3, 9, 2, THEME_FOCUS);
        float x = LX+22;
        if (ranked()) { snprintf(a, sizeof(a), "%d", s->top+i+1); ui_text_centered(a, x+10, y+17, 16, on ? THEME_ACCENT : THEME_TEXT_FAINT); x += 34; }
        if (art) { ui_draw_track_cover(&covers[i], r->title, "", x-4, y+6, 42); x += 50; }
        const float rw = *r->right && at != ERAS ? ui_text_width(r->right, 14)+18 : 0, tw = LX+LW-24-x-rw;
        ui_text(r->title, x, y+(*r->sub ? 8 : 17), 17, THEME_TEXT, tw);
        if (*r->sub) ui_text(r->sub, x, y+31, 13, THEME_TEXT_DIM, tw);
        if (rw > 0) ui_text_right(r->right, LX+LW-22, y+19, 14, ranked() ? THEME_ACCENT : THEME_TEXT_DIM);
    }
    if (s->count > VISIBLE) {
        const float track = H-20, knob = track*VISIBLE/s->count;
        ui_round_rect(LX+LW-7, Y_TOP+10+(track-knob)*s->top/(s->count-VISIBLE), 3, knob, 1.5f, THEME_TEXT_FAINT);
    }
    if (busy && loading == at) ui_text_right(KZ_TR("Wird geladen …", "Loading …"), DX+DW-20, Y_TOP+H-28, 13, THEME_ACCENT);
    draw_detail(s, covers, focused && focus == AT_DETAIL);
}

#ifdef KZ_PREVIEW
int busy_exploring(void) { return busy || (at != ARCHIVE && (all[at].want || (!all[at].loaded && !all[at].error))); }
int explore_failed(void) { return all[at].error; }
#endif
