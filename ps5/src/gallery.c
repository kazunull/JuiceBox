#include <ctype.h>
#include <limits.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "api.h"
#include "cover.h"
#include "gallery.h"
#include "json_scan.h"
#include "log.h"
#include "net.h"

#define GALLERY_CURATED_LIMIT 60
#define GALLERY_PAGE_BYTES (384u * 1024u)

typedef struct {
    GalleryCover items[GALLERY_PAGE_SIZE];
    int count, offset, total;
} Page;

typedef struct {
    int home;
    GalleryFilter filter;
    int offset;
} Query;

static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_t worker;
static Page home, page, pending;
static Query request, requested;
static GalleryFilter visible_filter;
static unsigned revision;
static int busy, ready, result, want_home, want_page, home_loaded, page_loaded, home_error, page_error;

static void read_string(const char *obj, const char *end, const char *field, char *out, size_t size)
{
    const char *value = js_field(obj, end, field);
    if (value && *value == '"') js_string(value, end, out, size);
}

static int integer_field(const char *obj, const char *end, const char *field)
{
    const char *value = js_field(obj, end, field);
    if (!value || !isdigit((unsigned char)*value)) return 0;
    long n = strtol(value, NULL, 10);
    return n >= 0 && n <= INT_MAX ? (int)n : 0;
}

static int parse_page(const char *json, size_t size, int curated, Page *out)
{
    const char *end = json + size;
    const char *root = js_ws(json, end);
    const char *p = js_field(root, end, "data");
    if (!p || *p++ != '[') return 0;
    const char *meta = js_field(root, end, "meta");
    out->count = 0;
    out->offset = integer_field(meta, end, "offset");
    out->total = integer_field(meta, end, "total");
    int limit = curated ? GALLERY_HOME_SIZE : GALLERY_PAGE_SIZE;
    while ((p = js_ws(p, end)) < end && *p == '{' && out->count < limit) {
        const char *after = js_skip_value(p, end);
        if (!after) return 0;
        GalleryCover item = {0};
        read_string(p, after, "title", item.title, sizeof(item.title));
        read_string(p, after, "credit", item.credit, sizeof(item.credit));
        read_string(p, after, "image", item.url, sizeof(item.url));
        read_string(p, after, "songId", item.song_id, sizeof(item.song_id));
        const char *official = js_field(p, after, "official");
        item.official = official && after - official >= 4 && !strncmp(official, "true", 4);
        if (!*item.credit) read_string(p, after, "artist", item.credit, sizeof(item.credit));
        int keep = *item.title && cover_art_url(item.url);
        for (int i = 0; curated && keep && i < out->count; i++)
            if (!strcmp(out->items[i].title, item.title) ||
                (*item.song_id && !strcmp(out->items[i].song_id, item.song_id))) keep = 0;
        if (keep) out->items[out->count++] = item;
        p = js_ws(after, end);
        if (p >= end || *p++ != ',') break;
    }
    return 1;
}

static void *load(void *arg)
{
    const Query *q = arg;
    int curated = q->home;
    const char *filter = curated || q->filter == GALLERY_COMMUNITY ? "&official=false" :
                         q->filter == GALLERY_OFFICIAL ? "&official=true" : "";
    char url[192];
    snprintf(url, sizeof(url), "%s/covers?limit=%d&offset=%d%s", TRACKER_BASE_URL,
             curated ? GALLERY_CURATED_LIMIT : GALLERY_PAGE_SIZE, q->offset, filter);
    char *json = NULL;
    size_t bytes = 0;
    Page result_page = {0};
    int rc = net_get(url, &json, &bytes, GALLERY_PAGE_BYTES);
    if (rc == 0 && !parse_page(json, bytes, curated, &result_page)) rc = -101;
    free(json);

    pthread_mutex_lock(&lock);
    pending = result_page;
    result = rc;
    ready = 1;
    pthread_mutex_unlock(&lock);
    return NULL;
}

static void run_next(void)
{
    if (busy || (!want_page && !want_home)) return;
    if (want_page) {
        request = requested;
        want_page = 0;
    } else {
        request = (Query){ .home = 1 };
        want_home = 0;
    }
    busy = kz_thread_start(&worker, load, &request, KZ_THREAD_STACK, 0) == 0;
    if (!busy) {
        if (request.home) home_error = -102;
        else page_error = -102;
    }
    revision++;
}

void gallery_start(void)
{
    if (home_loaded || (busy && request.home)) return;
    want_home = 1;
    run_next();
}

void gallery_enter(void)
{
    if (!page_loaded && !(busy && !request.home) && !want_page) {
        want_page = 1;
        run_next();
    }
}

void gallery_poll(void)
{
    if (!busy) { run_next(); return; }
    pthread_mutex_lock(&lock);
    int finished = ready;
    int rc = result;
    if (finished) ready = 0;
    pthread_mutex_unlock(&lock);
    if (!finished) return;
    pthread_join(worker, NULL);
    busy = 0;
    if (request.home) {
        home_error = rc;
        if (!rc) { home = pending; home_loaded = 1; }
    } else if (request.filter == requested.filter && request.offset == requested.offset) {
        page_error = rc;
        if (!rc) { page = pending; visible_filter = request.filter; page_loaded = 1; }
    }
    revision++;
    run_next();
}

void gallery_shutdown(void)
{
    if (busy) pthread_join(worker, NULL);
}

void gallery_rescan(void)
{
    if (busy) return;
    if (page_error) { want_page = 1; run_next(); }
}

void gallery_page(int direction)
{
    if (busy || !page_loaded) return;
    int offset = page.offset + direction * GALLERY_PAGE_SIZE;
    if (offset >= 0 && offset < page.total) {
        requested = (Query){ .filter = visible_filter, .offset = offset };
        want_page = 1;
        run_next();
    }
}

void gallery_set_filter(int direction)
{
    int filter = (requested.filter + direction + 3) % 3;
    requested = (Query){ .filter = (GalleryFilter)filter };
    want_page = 1;
    run_next();
}

const GalleryCover *gallery_home_entries(int *count) { *count = home.count; return home.items; }
const GalleryCover *gallery_entries(int *count) { *count = page.count; return page.items; }
int gallery_page_offset(void) { return page.offset; }
int gallery_total(void) { return page.total; }
GalleryFilter gallery_filter(void) { return page_loaded ? visible_filter : requested.filter; }
unsigned gallery_revision(void) { return revision; }
int gallery_status(int is_home)
{
    if ((busy && request.home == is_home) || (is_home ? want_home : want_page)) return 1;
    return is_home ? home_error : page_error;
}
