#include <ctype.h>
#include <limits.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <pthread.h>
#include <orbis/libkernel.h>
#include "lyrics.h"
#include "i18n.h"
#include "json_scan.h"
#include "log.h"
#include "net.h"
#include "theme.h"
#include "ui.h"
#include "now_playing.h"

enum { LIMIT = NP_LIMIT, ROWS = 9, MAX_BODY = 512 * 1024 };
enum State { IDLE, LOADING, EMPTY, ERROR_FETCH, INSTRUMENTAL, PLAIN, SYNCED };
typedef NpLine Line;
typedef struct {
    Line lines[LIMIT];
    NpWord words[NP_WORDS];
    int word_count;
    int count, vault;
    enum State state;
} Page;

static Page page, pending;
static ApiTrack current;
static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_t worker;
static int busy, ready, stale, visible, first, active = -1;
static unsigned revision;
static uint64_t next_request;
static char request[2048];

static int space(char c) { return isspace((unsigned char)c); }

static void append(Page *p, const char *text, int start, int end)
{
    while (space(*text)) text++;
    if (!*text || p->count >= LIMIT) return;
    Line *line = &p->lines[p->count++];
    line->word = line->words = 0;
    size_t n = 0;
    while (n < sizeof(line->text) && text[n]) n++;
    if (n >= sizeof(line->text)) {
        n = sizeof(line->text) - 1;
        while (n && (text[n] & 0xc0) == 0x80) n--;
    }
    while (n && space(text[n-1])) n--;
    memcpy(line->text, text, n);
    line->text[n] = 0;
    for (size_t i = 0; i < n; i++)
        if (space(line->text[i])) line->text[i] = ' ';
    line->start = start;
    line->end = end > start ? end : 0;
}

static int number(const char **cursor, const char *end)
{
    const char *s = *cursor;
    int n = 0;
    while (s < end && *s >= '0' && *s <= '9') {
        int d = *s++ - '0';
        if (n > (INT_MAX - d) / 10) return -1;
        n = n * 10 + d;
    }
    if (s == *cursor) return -1;
    *cursor = s;
    return n;
}

static int timestamp(const char **cursor, const char *end)
{
    const char *s = *cursor + 1;
    int m = number(&s, end);
    if (m < 0 || m >= INT_MAX / 60000 || s == end || *s++ != ':') return -1;
    int sec = number(&s, end), ms = 0;
    if (sec < 0 || sec >= 60) return -1;
    if (s < end && (*s == '.' || *s == ':')) {
        s++;
        if (s == end || !isdigit((unsigned char)*s)) return -1;
        int scale = 100;
        while (s < end && isdigit((unsigned char)*s)) {
            ms += (*s++ - '0') * scale;
            scale /= 10;
        }
    }
    if (s == end || *s++ != ']') return -1;
    *cursor = s;
    return m * 60000 + sec * 1000 + ms;
}

static void split(Page *p, char *text, int lrc)
{
    int offset = 0, times[LIMIT];
    if (!strncmp(text, "\xef\xbb\xbf", 3)) text += 3;
    for (char *s = text; *s && p->count < LIMIT;) {
        char *row = s;
        s += strcspn(s, "\r\n");
        if (*s) *s++ = 0;
        if (!lrc) { append(p, row, 0, 0); continue; }
        const char *end = row + strlen(row), *q = row;
        while (space(*q)) q++;
        if (!strncmp(q, "[offset:", 8)) {
            q += 8;
            while (space(*q)) q++;
            int sign = *q == '-' ? -1 : 1;
            if (*q == '+' || *q == '-') q++;
            int n = number(&q, end);
            if (n >= 0 && *q == ']') offset = sign * n;
            continue;
        }
        int count = 0;
        while (*q == '[') {
            int t = timestamp(&q, end);
            if (t < 0) break;
            if (count < LIMIT) times[count++] = t;
            while (space(*q)) q++;
        }
        for (int i = 0; i < count && p->count < LIMIT; i++)
            append(p, q, times[i], 0);
    }
    /* A positive LRC offset makes the text appear earlier. */
    for (int i = 0; i < p->count; i++) {
        int64_t t = (int64_t)p->lines[i].start - offset;
        p->lines[i].start = t < 0 ? 0 : t > INT_MAX ? INT_MAX : (int)t;
    }
}

static int flag(const char *obj, const char *end, const char *key)
{
    const char *s = js_field(obj, end, key);
    return s && end - s >= 4 && !memcmp(s, "true", 4);
}

static int millis(const char *obj, const char *end, const char *key)
{
    const char *s = js_field(obj, end, key);
    return s ? number(&s, end) : -1;
}

static int compare(const void *a, const void *b)
{
    const Line *x = a, *y = b;
    if (x->start != y->start) return x->start - y->start;
    return (y->text[0]=='[') - (x->text[0]=='[');
}

#include "now_playing_parse.inc"

static enum State parse(Page *p, const char *json, const char *end, char *buf)
{
    const char *obj = js_ws(json, end);
    const char *stop = js_skip_value(obj, end);
    if (!stop || *obj != '{' || stop[-1] != '}' || js_ws(stop, end) != end)
        return ERROR_FETCH;
    if (p->vault) {
        obj = js_field(obj, stop, "data");
        if (!obj) return EMPTY;
        enum State state = vault_lines(p,obj,stop,buf);
        if (state != SYNCED) return state;
    } else {
        if (flag(obj, stop, "instrumental")) return INSTRUMENTAL;
        const char *s = js_field(obj, stop, "syncedLyrics");
        if (s && js_string(s, stop, buf, stop - s)) split(p, buf, 1);
    }
    if (p->count) {
        qsort(p->lines, p->count, sizeof(Line), compare);
        return SYNCED;
    }
    const char *s = js_field(obj, stop, p->vault ? "plain" : "plainLyrics");
    if (s && js_string(s, stop, buf, stop - s)) split(p, buf, 0);
    return p->count ? PLAIN : EMPTY;
}

static void clean(char *s)
{
    int depth = 0;
    char *out = s;
    for (char *q = s; *q; q++) {
        if (*q == '(' || *q == '[') depth++;
        else if (*q == ')' || *q == ']') { if (depth) depth--; }
        else if (!depth && (!space(*q) || (out > s && !space(out[-1])))) *out++ = *q;
    }
    if (out > s && space(out[-1])) out--;
    *out = 0;
}

static int make_request(int vault)
{
    char artist[600] = "Juice WRLD", name[600], a[1804], b[1804];
    if (vault) {
        net_url_encode(current.vault_id, a, sizeof(a));
        snprintf(request, sizeof(request), TRACKER_BASE_URL "/songs/%s/lyrics", a);
        return 1;
    }
    const char *file = strrchr(current.path, '/');
    file = file ? file + 1 : current.path;
    int use_file = !*current.title || (!strstr(current.title, " - ") && strstr(file, " - "));
    strcpy(name, use_file ? file : current.title);
    char *ext = strrchr(name, '.');
    if (use_file && ext && strlen(ext) == 4) *ext = 0;
    char *sep = strstr(name, " - ");
    if (sep && sep != name && name + strspn(name, "0123456789") == sep) {
        memmove(name, sep + 3, strlen(sep + 3) + 1);
        sep = strstr(name, " - ");
    }
    if (sep && sep != name) {
        *sep = 0;
        strcpy(artist, name);
        memmove(name, sep + 3, strlen(sep + 3) + 1);
    }
    clean(name);
    clean(artist);
    if (!*artist || !*name) return 0;
    net_url_encode(artist, a, sizeof(a));
    net_url_encode(name, b, sizeof(b));
    int n = snprintf(request, sizeof(request),
        "https://lrclib.net/api/get?artist_name=%s&track_name=%s", a, b);
    return n > 0 && (size_t)n < sizeof(request);
}

#include "now_playing_cache.inc"

#ifdef KZ_PREVIEW
void np_test_evict(const char *key,int disk)
{
    char path[96];
    for (int i=0;i<NP_SLOTS;i++) if (!strcmp(slots[i].key,key)) slots[i].until=0;
    if (disk) { lyric_path(key,path); remove(path); }
}
#endif

/* The worker owns request and pending until joined. Only the UI owns page. */
static void *load(void *arg)
{
    (void)arg;
    uint64_t deadline = 0;
    fetch_lyrics(&deadline);
    pthread_mutex_lock(&lock);
    next_request = deadline;
    ready = 1;
    pthread_mutex_unlock(&lock);
    return NULL;
}

void lyrics_prefetch(const ApiTrack *track, const ApiTrack *next)
{
    if (busy || !track || sceKernelGetProcessTime()<next_request) return;
    lyric_key(track,job_key);
    if (!*job_key || lookup(job_key)) lyric_key(next,job_key);
    if (!*job_key || lookup(job_key)) return;
    if (*job_key=='@') {
        char quoted[364];
        net_url_encode(job_key+1,quoted,sizeof quoted);
        snprintf(request,sizeof request,TRACKER_BASE_URL "/songs/%s/lyrics",quoted);
    }
    prefetch_job=1;
    pending.count=pending.word_count=0;
    pending.vault=1;
    if (!kz_thread_start(&worker,load,NULL,KZ_THREAD_STACK,0)) busy=1;
    else { pending.state=ERROR_FETCH; publish(); }
}

int lyrics_at(const NpLine *lines,int n,double position,int *anchor)
{
    double ms=position*1000;
    int lo=0, hi=n;
    while (lo<hi) {
        int mid=(lo+hi)/2;
        if (lines[mid].start<=ms) lo=mid+1;
        else hi=mid;
    }
    int i=*anchor=lo-1;
    return i>=0 && lines[i].end && ms>=lines[i].end ? -1 : i;
}

void lyrics_poll(const ApiTrack *track, int show, double position)
{
    static const ApiTrack none;
    if (!track) track = &none;
    if (strcmp(current.path, track->path) || strcmp(current.title, track->title) ||
        strcmp(current.vault_id, track->vault_id)) {
        current = *track;
        stale = busy;
        page.state = IDLE;
        active = -1;
        first = 0;
        revision++;
    }
    if (busy) {
        pthread_mutex_lock(&lock);
        int done = ready;
        ready = 0;
        pthread_mutex_unlock(&lock);
        if (done) {
            pthread_join(worker, NULL);
            busy = 0;
            if (pending.vault) publish();
            if (!prefetch_job && !stale) {
                if (pending.vault && (pending.state == EMPTY || pending.state == ERROR_FETCH))
                    page.vault = 0;
                else page = pending;
                revision++;
            }
        }
    }
    if (show && !visible && page.state == ERROR_FETCH) page.state = IDLE;
    visible = show;
    if (!show) return;
    if (page.state == IDLE && (*current.title || *current.path || *current.vault_id)) {
        page.state = LOADING;
        page.vault = !!*current.vault_id;
        revision++;
    }
    if (!busy && page.state==LOADING && page.vault) {
        lyric_key(&current,job_key);
        LyricSlot *slot=lookup(job_key);
        if (slot && slot->data.state!=ERROR_FETCH) {
            if (slot->data.state==EMPTY) page.vault=0;
            else page=slot->data;
            revision++;
        }
    }
    if (!busy && page.state == LOADING && sceKernelGetProcessTime() >= next_request) {
        pending.count = pending.word_count = 0;
        prefetch_job=0;
        pending.vault = page.vault;
        stale = 0;
        if (page.vault && job_key[0]!='@') page.vault=pending.vault=0;
        if (!make_request(page.vault)) page.state = EMPTY;
        else if (kz_thread_start(&worker, load, NULL, KZ_THREAD_STACK, 0)) page.state = ERROR_FETCH;
        else busy = 1;
        revision++;
    }
    if (page.state != SYNCED) return;
    int i, row=lyrics_at(page.lines,page.count,position,&i);
    int top = i > ROWS/2 ? i - ROWS/2 : 0;
    if (row != active || top != first) revision++;
    active = row;
    first = top;
}

void lyrics_shutdown(void)
{
    if (busy) pthread_join(worker, NULL);
    busy = ready = 0;
}

unsigned lyrics_revision(void) { return revision; }
int lyrics_scrollable(void) { return page.state == PLAIN && page.count > ROWS; }

void lyrics_scroll(int delta)
{
    if (!lyrics_scrollable()) return;
    int next = first + delta;
    if (next >= 0 && next <= page.count - ROWS && next != first) {
        first = next;
        revision++;
    }
}

static StrId status_message(void)
{
    return page.state == IDLE ? S_LYRICS_HINT : page.state == LOADING ? S_CHARTS_LOADING :
           page.state == INSTRUMENTAL ? S_LYRICS_INSTRUMENTAL :
           page.state == ERROR_FETCH ? S_LYRICS_ERROR : S_LYRICS_NONE;
}

void lyrics_draw(float x, float y, float w, float h, int focused)
{
    ui_panel(x, y, w, h);
    if (focused) ui_round_outline(x, y, w, h, UI_RADIUS, 2, THEME_FOCUS);
    if (page.state == SYNCED || page.state == PLAIN) {
        for (int j = 0; j < ROWS && first+j < page.count; j++) {
            int hit = first+j == active;
            ui_text(page.lines[first+j].text, x+20, y+21+j*46, hit ? 26 : 19,
                    hit ? THEME_ACCENT : page.state == SYNCED ? THEME_TEXT_DIM : THEME_TEXT, w-40);
        }
        if (lyrics_scrollable())
            ui_round_rect(x+w-9, y+16+414.f*first/page.count, 3, 414.f*ROWS/page.count, 1, THEME_ACCENT);
    } else {
        ui_text(T(status_message()), x+20, y+h/2-12, 18, THEME_TEXT_DIM, w-40);
    }
    if (page.state == SYNCED || page.state == PLAIN || page.state == INSTRUMENTAL)
        ui_text(page.vault ? "Lyrics: juicewrld.io" : "Lyrics: lrclib.net", x+20, y+h-34, 15, THEME_TEXT_FAINT, w-40);
}
