#include <ctype.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#ifdef _WIN32
#include <direct.h>
#endif

#include "api.h"
#include "cover.h"
#include "json_scan.h"
#include "log.h"
#include "net.h"
#include "vault.h"

#define CACHE_ROOT "/data/juicebox"
#define CACHE_DIR CACHE_ROOT "/cache"
#define VAULT_MAX API_MAX_TRACKS

/* Keep the catalogue out of the PS4 executable's static data mapping. */
static VaultSong *songs;
static int song_count;
static pthread_mutex_t cache_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_mutex_t refresh_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_t refresh_thread;
static int refresh_started, refresh_done;
static VaultSong *refresh_songs;
static int refresh_count;
static char *refresh_data;
static size_t refresh_length;

void vault_cache_init(void)
{
#ifdef _WIN32
    _mkdir(CACHE_ROOT);
    _mkdir(CACHE_DIR);
#else
    mkdir(CACHE_ROOT, 0777);
    mkdir(CACHE_DIR, 0777);
#endif
}

int vault_get(const char *url, char **out, size_t *length, size_t limit)
{
    if (strncmp(url, TRACKER_BASE_URL "/", sizeof(TRACKER_BASE_URL)) || !limit)
        return net_get(url, out, length, limit);
    uint64_t hash = 14695981039346656037ULL;
    for (const unsigned char *p = (const unsigned char *)url; *p; p++)
        hash = (hash ^ *p) * 1099511628211ULL;
    char path[128], tmp[136];
    snprintf(path, sizeof(path), CACHE_DIR "/%016llx.json", (unsigned long long)hash);
    snprintf(tmp, sizeof(tmp), "%s.tmp", path);
    long long now = (long long)time(NULL), stored = 0;
    *out = NULL;
    if (length) *length = 0;
    pthread_mutex_lock(&cache_lock);
    FILE *f = fopen(path, "rb");
    if (f) {
        int header = fscanf(f, "%lld", &stored) == 1 && fgetc(f) == '\n';
        long start = ftell(f), end = -1;
        if (header && start > 0 && !fseek(f, 0, SEEK_END)) end = ftell(f);
        if (end > start && (size_t)(end - start) <= limit &&
            stored > 0 && now >= stored && now - stored < 86400 && !fseek(f, start, SEEK_SET)) {
            size_t n = (size_t)(end - start);
            char *cached = malloc(n + 1);
            if (cached && fread(cached, 1, n, f) == n) {
                cached[n] = 0;
                *out = cached;
                if (length) *length = n;
            } else free(cached);
        }
        fclose(f);
    }
    pthread_mutex_unlock(&cache_lock);
    if (*out) return 0;

    size_t read = 0;
    int rc = net_get(url, out, &read, limit);
    if (rc < 0) return rc;
    if (length) *length = read;
    const char *root = js_ws(*out, *out + read);
    if (!js_field(root, *out + read, "data")) return 0;
    pthread_mutex_lock(&cache_lock);
    f = fopen(tmp, "wb");
    if (f) {
        int ok = fprintf(f, "%lld\n", now) > 0 && fwrite(*out, 1, read, f) == read;
        if (fclose(f) != 0) ok = 0;
        if (ok) rename(tmp, path);
        else remove(tmp);
    }
    pthread_mutex_unlock(&cache_lock);
    return 0;
}

static void copy_field(const char *obj, const char *end, const char *key, char *out, size_t size)
{
    const char *value = js_field(obj, end, key);
    if (value) js_string(value, end, out, size);
}

static int contains_word(const char *label, const char *word)
{
    size_t n = strlen(word);
    for (; *label; label++) {
        size_t i = 0;
        while (i < n && label[i] && tolower((unsigned char)label[i]) == word[i]) i++;
        if (i == n) return 1;
    }
    return 0;
}

static unsigned categories_for(const char *status, const char *label)
{
    unsigned result = 1u << VAULT_ALL;
    if (!strcmp(status, "released")) result |= 1u << VAULT_RELEASED;
    if (!strcmp(status, "leaked") || !strcmp(status, "unsurfaced")) result |= 1u << VAULT_UNRELEASED;
    if (!strcmp(status, "session")) result |= 1u << VAULT_SESSIONS;
    if (!strcmp(status, "misc")) result |= 1u << VAULT_MISC;
    if (contains_word(label, "stem")) result |= 1u << VAULT_STEMS;
    if (contains_word(label, "remaster")) result |= 1u << VAULT_REMASTERS;
    return result;
}

static void read_date(const char *dates, const char *end, const char *key, char *out)
{
    const char *part = js_field(dates, end, key);
    if (part) copy_field(part, end, "date", out, 11);
}

static int date_order(const void *a, const void *b)
{
    const VaultSong *first = a, *second = b;
    int newer = strcmp(second->updated[0] ? second->updated : second->date,
                       first->updated[0] ? first->updated : first->date);
    return newer ? newer : strcmp(first->id, second->id);
}

static int parse_songs(const char *p, const char *end, VaultSong *list, int count);

static void *load_updates(void *unused)
{
    (void)unused;
    VaultSong *incoming = malloc(VAULT_MAX * sizeof(*incoming));
    int total = 0;
    char page_url[256] = TRACKER_BASE_URL "/songs?limit=200";
    if (incoming) {
        while (*page_url && total < VAULT_MAX) {
            char *page = NULL;
            size_t bytes = 0;
            int rc = vault_get(page_url, &page, &bytes, 1024 * 1024);
            if (rc < 0 || !page) { total = 0; free(page); break; }
            const char *end = page + bytes;
            const char *root = js_ws(page, end);
            const char *data = js_field(root, end, "data");
            const char *meta = js_field(root, end, "meta");
            const char *next = meta ? js_field(meta, end, "next") : NULL;
            int count = data ? parse_songs(data, end, incoming, total) : -1;
            char following[sizeof(page_url)] = "";
            int more = next && *next == '"';
            int valid = !more || (js_string(next, end, following, sizeof(following)) &&
                !strncmp(following, TRACKER_BASE_URL "/songs?", sizeof(TRACKER_BASE_URL "/songs?") - 1) &&
                strcmp(following, page_url));
            free(page);
            if (count < total || !valid || (more && count == total)) { total = 0; break; }
            total = count;
            snprintf(page_url, sizeof(page_url), "%s", following);
        }
    }
    kz_log("[vault] live songs=%d, %s", total, total ? "ready" : "keeping bundled catalogue");
    char *data = NULL;
    size_t length = 0;
    vault_get(TRACKER_BASE_URL "/updates?kind=song.added,song.surfaced,song.released,audio.added,music.added,file.added&limit=80",
              &data, &length, 1024 * 1024);
    pthread_mutex_lock(&refresh_lock);
    refresh_songs = incoming;
    refresh_count = total;
    refresh_data = data;
    refresh_length = length;
    refresh_done = 1;
    pthread_mutex_unlock(&refresh_lock);
    return NULL;
}

void vault_refresh_start(void)
{
    if (!refresh_started)
        refresh_started = kz_thread_start(&refresh_thread, load_updates, NULL, KZ_THREAD_STACK, 0) == 0;
}

int vault_refresh_poll(void)
{
    if (!refresh_started) return 0;
    pthread_mutex_lock(&refresh_lock);
    int done = refresh_done;
    char *data = refresh_data;
    size_t size = refresh_length;
    VaultSong *incoming = refresh_songs;
    int total = refresh_count;
    pthread_mutex_unlock(&refresh_lock);
    if (!done) return 0;
    pthread_join(refresh_thread, NULL);
    refresh_started = refresh_done = 0;
    refresh_data = NULL;
    refresh_songs = NULL;
    int updated = total > 0;
    if (updated) {
        free(songs);
        songs = incoming;
        incoming = NULL;
        song_count = total;
    }
    free(incoming);
    if (!data) {
        if (updated) qsort(songs, (size_t)song_count, sizeof(songs[0]), date_order);
        return updated;
    }
    const char *end = data + size;
    const char *p = js_field(js_ws(data, end), end, "data");
    if (p && *p++ == '[') {
        while ((p = js_ws(p, end)) < end && *p == '{') {
            const char *next = js_skip_value(p, end);
            if (!next) break;
            char id[120] = "", date[11] = "";
            const char *obj = js_field(p, next, "song");
            if (obj) copy_field(obj, next, "id", id, sizeof(id));
            copy_field(p, next, "at", date, sizeof(date));
            for (int i = 0; *id && *date && i < song_count; i++) {
                if (!strcmp(songs[i].id, id) && strcmp(songs[i].updated, date) < 0) {
                    snprintf(songs[i].updated, sizeof(songs[i].updated), "%s", date);
                    updated++;
                    break;
                }
            }
            p = js_ws(next, end);
            if (p >= end || *p++ != ',') break;
        }
    }
    free(data);
    if (updated) qsort(songs, (size_t)song_count, sizeof(songs[0]), date_order);
    return updated;
}

void vault_refresh_shutdown(void)
{
    if (refresh_started) pthread_join(refresh_thread, NULL);
    free(refresh_data);
    free(refresh_songs);
    free(songs);
    refresh_data = NULL;
    refresh_songs = songs = NULL;
    refresh_length = 0;
    refresh_started = refresh_done = refresh_count = song_count = 0;
}

int vault_init(const char *path)
{
    FILE *f = fopen(path, "rb");
    if (!f) return -1;
    if (fseek(f, 0, SEEK_END)) { fclose(f); return -1; }
    long size = ftell(f);
    if (size <= 0 || size > 3 * 1024 * 1024 || fseek(f, 0, SEEK_SET)) { fclose(f); return -1; }
    char *json = malloc((size_t)size + 1);
    if (!json) { fclose(f); return -1; }
    size_t read = fread(json, 1, (size_t)size, f);
    fclose(f);
    json[read] = 0;
    VaultSong *bundled = read == (size_t)size ? malloc(VAULT_MAX * sizeof(*bundled)) : NULL;
    int count = bundled ? parse_songs(js_ws(json, json + read), json + read, bundled, 0) : -1;
    free(json);
    if (count < 0) { free(bundled); return -1; }
    qsort(bundled, (size_t)count, sizeof(*bundled), date_order);
    free(songs);
    songs = bundled;
    song_count = count;
    kz_log("[vault] bundled songs=%d", song_count);
    return song_count;
}

static int parse_songs(const char *p, const char *end, VaultSong *list, int count)
{
    if (p < end && *p++ == '[') {
        while ((p = js_ws(p, end)) < end && *p == '{' && count < VAULT_MAX) {
            const char *next = js_skip_value(p, end);
            if (!next) return -1;
            VaultSong *song = &list[count];
            char status[32] = "", label[128] = "", surfaced[11] = "";
            memset(song, 0, sizeof(*song));
            copy_field(p, next, "id", song->id, sizeof(song->id));
            copy_field(p, next, "title", song->title, sizeof(song->title));
            copy_field(p, next, "era", song->era, sizeof(song->era));
            const char *duration = js_field(p, next, "duration");
            if (duration) copy_field(duration, next, "text", song->duration, sizeof(song->duration));
            copy_field(p, next, "status", status, sizeof(status));
            copy_field(p, next, "versionLabel", label, sizeof(label));
            song->categories = categories_for(status, label);
            const char *remaster = js_field(p, next, "remaster");
            if ((remaster && next - remaster >= 4 && !strncmp(remaster, "true", 4)) ||
                contains_word(song->title, " remaster"))
                song->categories |= 1u << VAULT_REMASTERS;
            if (contains_word(song->title, "(stem)") || contains_word(song->title, "[stem]"))
                song->categories |= 1u << VAULT_STEMS;
            const char *dates = js_field(p, next, "dates");
            if (dates) {
                read_date(dates, next, "surfaced", surfaced);
                read_date(dates, next, "released", song->released);
                read_date(dates, next, "recorded", song->recorded);
                read_date(dates, next, "previewed", song->previewed);
            }
            snprintf(song->date, sizeof(song->date), "%s",
                     strcmp(surfaced, song->released) > 0 ? surfaced : song->released);
            if (song->id[0] && song->title[0]) {
                snprintf(song->cover_key, sizeof(song->cover_key), "@id:%s", song->id);
                count++;
            }
            p = js_ws(next, end);
            if (p >= end || *p++ != ',') break;
        }
    } else return -1;
    return count;
}

static int on_day(const char *date, const char *day)
{
    return strlen(date) == 10 && !strcmp(date + 5, day);
}

static char day_of_year[6];

const char *vault_historic_date(const VaultSong *song)
{
    if (on_day(song->recorded, day_of_year)) return song->recorded;
    if (on_day(song->released, day_of_year)) return song->released;
    if (on_day(song->previewed, day_of_year)) return song->previewed;
    return on_day(song->date, day_of_year) ? song->date : "";
}

/* The tracker stays complete. Only the Home lists use this exact ID filter. */
static const char *audio_ids[API_MAX_TRACKS];
static int audio_count = -1;
static int compare_ids(const void *a, const void *b)
{
    return strcmp(*(const char *const *)a, *(const char *const *)b);
}
void vault_audio_map(const ApiTrack *tracks, int n)
{
    audio_count = 0;
    for (int i = 0; i < n && audio_count < API_MAX_TRACKS; i++)
        if (tracks[i].vault_id[0]) audio_ids[audio_count++] = tracks[i].vault_id;
    qsort(audio_ids, audio_count, sizeof(*audio_ids), compare_ids);
}
static int mapped(const VaultSong *s)
{
    const char *id = s->id;
    return audio_count < 0 || bsearch(&id, audio_ids, audio_count, sizeof(id), compare_ids) != NULL;
}

int vault_cover_page(int category, int offset, const VaultSong **out, int capacity, int *total)
{
    if (category < 0 || category >= VAULT_CATEGORIES || offset < 0 || capacity < 1) return 0;
    unsigned mask = 1u << category;
    int count = 0, pictured = 0;
    *total = 0;
    for (int i = 0; i < song_count; i++) {
        const VaultSong *s = &songs[i];
        if (!(s->categories & mask) || !mapped(s)) continue;
        (*total)++;
        if (count < capacity && pictured++ >= offset)
            out[count++] = s;
    }
    return count;
}

const VaultSong *vault_song_by_id(const char *id)
{
    for (int i = 0; i < song_count; i++)
        if (!strcmp(songs[i].id, id)) return &songs[i];
    return NULL;
}

int vault_make_page(int category, int rail_page, const VaultSong **out, int *historic, int *total)
{
    if (category < 0 || category >= VAULT_CATEGORIES) category = VAULT_ALL;
    unsigned mask = 1u << category;
    int count = 0;
    *total = 0;
    time_t now = time(NULL);
    struct tm *today = localtime(&now);
    day_of_year[0] = 0;
    if (today) strftime(day_of_year, sizeof(day_of_year), "%m-%d", today);
    int historic_count = 0;
    for (int i = 0; i < song_count; i++) {
        const VaultSong *s = &songs[i];
        if (!(s->categories & mask) || !mapped(s)) continue;
        if (count < VAULT_RECENT) out[count++] = s;
        (*total)++;
        if (*vault_historic_date(s)) historic_count++;
    }
    *historic = historic_count >= VAULT_RAIL;
    int skip = rail_page * VAULT_RAIL;
    int eligible = *historic ? historic_count : *total - count;
    if (skip >= eligible) return count;
    if (!*historic) skip += count;
    for (int i = 0; i < song_count && count < VAULT_RAIL_END; i++) {
        const VaultSong *s = &songs[i];
        if (!(s->categories & mask) || !mapped(s)) continue;
        if (*historic && !*vault_historic_date(s)) continue;
        if (skip > 0) { skip--; continue; }
        out[count++] = s;
    }
    if (category == VAULT_ALL && count == VAULT_RAIL_END) {
        for (int i = 0; i < song_count && count < VAULT_VISIBLE; i++) {
            const VaultSong *s = &songs[i];
            if (!mapped(s) || !(s->categories & (1u << VAULT_UNRELEASED)) || !s->date[0] ||
                !cover_has_bundled(s->cover_key)) continue;
            int duplicate = 0;
            for (int j = 0; j < count; j++) if (out[j] == s) duplicate = 1;
            if (!duplicate) out[count++] = s;
        }
    }
    return count;
}
