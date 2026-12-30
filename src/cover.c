#include <ctype.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <ps5.h>

#include "api.h"
#include "cover.h"
#include "download.h"
#include "json_scan.h"
#include "music_api.h"
#include "net.h"
#include "vault.h"

static pthread_mutex_t cache_locks[] = {
    PTHREAD_MUTEX_INITIALIZER, PTHREAD_MUTEX_INITIALIZER,
    PTHREAD_MUTEX_INITIALIZER, PTHREAD_MUTEX_INITIALIZER,
};
static pthread_mutex_t lookup_lock = PTHREAD_MUTEX_INITIALIZER;
static uint64_t next_lookup;

typedef struct {
    char *key;
    char *file;
    char source;
} CoverEntry;

static CoverEntry *cover_index;
static size_t cover_count;

typedef struct { uint64_t hash; uint32_t offset, size; } PackedCover;
static PackedCover *packed_covers;
static size_t packed_count;
static const char *packed_path;
static unsigned char *packed_bytes;

void cover_pack_init(const char *path)
{
    FILE *f = fopen(path, "rb");
    if (!f) return;
    char magic[4];
    uint32_t count;
    if (fread(magic, 1, sizeof(magic), f) != sizeof(magic) || memcmp(magic, "JBC1", 4) ||
        fread(&count, sizeof(count), 1, f) != 1 || !count || count > 16000) {
        fclose(f);
        return;
    }
    PackedCover *entries = malloc(count * sizeof(*entries));
    if (!entries || fread(entries, sizeof(*entries), count, f) != count ||
        fseek(f, 0, SEEK_END)) {
        free(entries);
        fclose(f);
        return;
    }
    long length = ftell(f);
    fclose(f);
    for (uint32_t i = 0; i < count; i++) {
        if (entries[i].offset < 8 + count * sizeof(*entries) ||
            !entries[i].size || entries[i].size > 128 * 1024 ||
            (uint64_t)entries[i].offset + entries[i].size > (uint64_t)length ||
            (i && entries[i - 1].hash >= entries[i].hash)) {
            free(entries);
            return;
        }
    }
    packed_covers = entries;
    packed_count = count;
    packed_path = path;
    /* Keep compressed thumbnails resident. Fall back to individual reads under memory pressure. */
    if (length <= 32 * 1024 * 1024 && (f = fopen(path, "rb"))) {
        packed_bytes = malloc((size_t)length);
        if (packed_bytes && fread(packed_bytes, 1, (size_t)length, f) != (size_t)length) {
            free(packed_bytes);
            packed_bytes = NULL;
        }
        fclose(f);
    }
}

static const PackedCover *packed_lookup(const char *url)
{
    uint64_t hash = 14695981039346656037ULL;
    for (const unsigned char *p = (const unsigned char *)url; *p; p++)
        hash = (hash ^ *p) * 1099511628211ULL;
    size_t lo = 0, hi = packed_count;
    while (lo < hi) {
        size_t mid = lo + (hi - lo) / 2;
        if (hash < packed_covers[mid].hash) hi = mid;
        else if (hash > packed_covers[mid].hash) lo = mid + 1;
        else return &packed_covers[mid];
    }
    return NULL;
}

int cover_has_bundled(const char *path)
{
    char url[2048];
    return cover_index_lookup(path, url, sizeof(url)) && packed_lookup(url);
}

CoverSource cover_read_bundled(const char *path, unsigned char **bytes, int *length)
{
    char url[2048];
    CoverSource source = cover_index_lookup(path, url, sizeof(url));
    const PackedCover *entry = source ? packed_lookup(url) : NULL;
    if (!entry) return COVER_NONE;
    if (packed_bytes) {
        *bytes = malloc(entry->size);
        if (!*bytes) return COVER_NONE;
        memcpy(*bytes, packed_bytes + entry->offset, entry->size);
        *length = (int)entry->size;
        return source;
    }
    FILE *f = fopen(packed_path, "rb");
    if (!f) return COVER_NONE;
    unsigned char *image = malloc(entry->size);
    int ok = image && !fseek(f, (long)entry->offset, SEEK_SET) &&
             fread(image, 1, entry->size, f) == entry->size;
    fclose(f);
    if (!ok) { free(image); return COVER_NONE; }
    *bytes = image;
    *length = (int)entry->size;
    return source;
}

void cover_index_init(const char *path)
{
    FILE *f = fopen(path, "rb");
    if (!f) return;
    if (fseek(f, 0, SEEK_END)) { fclose(f); return; }
    long length = ftell(f);
    if (length <= 0 || length > 2 * 1024 * 1024 || fseek(f, 0, SEEK_SET)) {
        fclose(f);
        return;
    }
    char *data = malloc((size_t)length + 1);
    if (!data) { fclose(f); return; }
    size_t read = fread(data, 1, (size_t)length, f);
    fclose(f);
    if (read != (size_t)length) { free(data); return; }
    data[length] = 0;
    size_t count = 0;
    for (char *p = data; *p; p++) if (*p == '\n') count++;
    CoverEntry *entries = calloc(count, sizeof(*entries));
    if (!entries) { free(data); return; }
    for (char *line = data, *next; (next = strchr(line, '\n')); line = next + 1) {
        *next = 0;
        char *type = strchr(line, '\t');
        if (!type || !type[1] || type[2] != '\t' || !type[3]) continue;
        *type++ = 0;
        if (cover_count && strcmp(entries[cover_count - 1].key, line) >= 0) continue;
        if (strchr("CSF", *type)) entries[cover_count++] = (CoverEntry){line, type + 2, *type};
    }
    cover_index = entries;
}

static int image_file(const char *path)
{
    static const unsigned char png[] = { 0x89, 'P', 'N', 'G', 13, 10, 26, 10 };
    unsigned char header[8];
    FILE *f = fopen(path, "rb");
    if (!f) return 0;
    size_t read = fread(header, 1, sizeof(header), f);
    fclose(f);
    return (read >= 3 && header[0] == 0xFF && header[1] == 0xD8 && header[2] == 0xFF) ||
           (read == sizeof(png) && !memcmp(header, png, sizeof(png)));
}

static void title_key(const char *title, char *out, size_t size)
{
    size_t n = 0;
    for (const unsigned char *p = (const unsigned char *)title; *p && n + 1 < size; p++)
        if (isalnum(*p) || *p >= 128) out[n++] = (char)tolower(*p);
    out[n] = 0;
}

int cover_art_url(const char *url)
{
    const char media[] = "https://juicewrld.io/media/";
    if (!strncmp(url, media, sizeof(media)-1)) {
        const char *id = url + sizeof(media)-1;
        if (strspn(id, "0123456789abcdef-") != 36 || id[36] != '/') return 0;
        const char *name = id + 37;
        return *name && !strstr(name, "..") && strspn(name, "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-_.") == strlen(name);
    }
    if (strncmp(url, TRACKER_ART_URL, sizeof(TRACKER_ART_URL) - 1)) return 0;
    const char *file = url + sizeof(TRACKER_ART_URL) - 1;
    return *file && strcmp(file, ".") && strcmp(file, "..") &&
           strspn(file, "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-_.") == strlen(file);
}

static int lookup(const char *key, char *url, unsigned size)
{
    size_t lo = 0, hi = cover_count;
    while (lo < hi) {
        size_t mid = lo + (hi - lo) / 2;
        int cmp = strcmp(key, cover_index[mid].key);
        if (cmp < 0) hi = mid;
        else if (cmp > 0) lo = mid + 1;
        else {
            int n = snprintf(url, size, "%s%s", !strncmp(cover_index[mid].file,"media/",6) ? "https://juicewrld.io/" : TRACKER_ART_URL, cover_index[mid].file);
            if (n <= 0 || (unsigned)n >= size || !cover_art_url(url)) return COVER_NONE;
            return cover_index[mid].source == 'C' ? COVER_COMMUNITY :
                   cover_index[mid].source == 'S' ? COVER_ORIGINAL : COVER_FAMILY;
        }
    }
    return COVER_NONE;
}

int cover_index_lookup(const char *path, char *url, unsigned size)
{
    if (!path || !*path || !strncmp(path, "@art:", 5)) return COVER_NONE;
    char key[258] = "T:";
    char title[256];
    if (!strncmp(path, "@id:", 4)) {
        snprintf(key, sizeof(key), "I:%s", path + 4);
        return lookup(key, url, size);
    }
    if (!strncmp(path, "@radio:", 7)) {
        snprintf(title, sizeof(title), "%s", path + 7);
    } else if (path[strlen(path) - 1] == '/') {
        const char *end = path + strlen(path) - 1;
        const char *name = end;
        while (name > path && name[-1] != '/') name--;
        const char *number = name + strspn(name, "0123456789");
        if (number > name && number + 2 < end && number[0] == '.' && number[1] == ' ')
            name = number + 2;
        if (end - name >= (ptrdiff_t)sizeof(title)) return COVER_NONE;
        snprintf(title, sizeof(title), "%.*s", (int)(end - name), name);
        key[0] = 'P';
        title_key(title, key + 2, sizeof(key) - 2);
        return lookup(key, url, size) ? COVER_ALBUM : COVER_NONE;
    } else {
        const char *name = strrchr(path, '/');
        name = name ? name + 1 : path;
        unsigned tag;
        size_t length = download_stem(name, &tag);
        if (!length || length >= sizeof(title)) return COVER_NONE;
        snprintf(title, sizeof(title), "%.*s", (int)length, name);
    }
    title_key(title, key + 2, sizeof(key) - 2);
    if (!key[2]) return COVER_NONE;
    int exact = lookup(key, url, size);
    if (exact) return exact;

    char *version = strrchr(title, '[');
    char *paren = strrchr(title, '(');
    if (!version || (paren && paren > version)) version = paren;
    if (version && (version[1] == 'v' || version[1] == 'V') && isdigit((unsigned char)version[2])) {
        const char *end = version + 2 + strspn(version + 2, "0123456789.");
        if (*end == (*version == '[' ? ']' : ')') && !end[1]) *version = 0;
    }
    key[0] = 'F';
    title_key(title, key + 2, sizeof(key) - 2);
    return lookup(key, url, size);
}

static unsigned path_hash(const char *key)
{
    unsigned hash = 0;
    for (const unsigned char *p = (const unsigned char *)key; *p; p++) hash = hash * 31 + *p;
    return hash;
}

static int get_image(const char *url, char *path, unsigned size)
{
    api_cover_cache_path(url, path, size);
    pthread_mutex_t *lock = &cache_locks[path_hash(url) % (sizeof(cache_locks) / sizeof(cache_locks[0]))];
    pthread_mutex_lock(lock);
    char stamp[640];
    snprintf(stamp, sizeof(stamp), "%s.time", path);
    long long stored = 0, now = (long long)time(NULL);
    FILE *f = fopen(stamp, "rb");
    if (f) { if (fscanf(f, "%lld", &stored) != 1) stored = 0; fclose(f); }
    int ok = image_file(path);
    if ((!ok || !stored || now < stored || now - stored >= 86400) &&
        net_download_file(url, path) == 0) {
        ok = image_file(path);
        if (!ok) remove(path);
        else if ((f = fopen(stamp, "wb"))) {
            fprintf(f, "%lld\n", now);
            fclose(f);
        }
    }
    pthread_mutex_unlock(lock);
    return ok;
}

static int find_art_url(const char *title, int album, char *url, size_t size)
{
    char query[1536];
    char request[2048];
    net_url_encode(title, query, sizeof(query));
    if (album) snprintf(request, sizeof(request), "%s/projects", TRACKER_BASE_URL);
    else snprintf(request, sizeof(request), "%s/covers?official=false&limit=16&q=%s", TRACKER_BASE_URL, query);

    pthread_mutex_lock(&lookup_lock);
    uint64_t now = sceKernelGetProcessTime();
    if (next_lookup > now) sceKernelUsleep((unsigned)(next_lookup - now));
    next_lookup = sceKernelGetProcessTime() + 1000000ULL;
    pthread_mutex_unlock(&lookup_lock);

    char *json = NULL;
    size_t len = 0;
    int rc = vault_get(request, &json, &len, 512 * 1024);
    if (rc) return rc;
    char wanted[256];
    title_key(title, wanted, sizeof(wanted));
    const char *end = json + len;
    const char *p = js_field(js_ws(json, end), end, "data");
    int found = 0;
    if (p && *p++ == '[') {
        while ((p = js_ws(p, end)) < end && *p == '{') {
            const char *next = js_skip_value(p, end);
            if (!next) break;
            char name[256] = "", key[256];
            const char *name_field = js_field(p, next, album ? "name" : "title");
            if (name_field) js_string(name_field, next, name, sizeof(name));
            title_key(name, key, sizeof(key));
            if (*key && !strcmp(key, wanted)) {
                const char *image = js_field(p, next, album ? "cover" : "image");
                if (image && js_string(image, next, url, size) && cover_art_url(url)) {
                    found = 1;
                    break;
                }
            }
            p = js_ws(next, end);
            if (p >= end || *p++ != ',') break;
        }
    }
    free(json);
    return found;
}

static int true_flag(const char *obj, const char *end, const char *key)
{
    const char *flag = js_field(obj, end, key);
    return flag && end - flag >= 4 && !strncmp(flag, "true", 4);
}

static CoverSource cover_for_id(const char *id, char *result, unsigned size)
{
    if (!*id || strspn(id, "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-_") != strlen(id))
        return COVER_NONE;
    char request[256], *body = NULL;
    size_t read = 0;
    snprintf(request, sizeof(request), "%s/covers?song=%s&limit=20", TRACKER_BASE_URL, id);
    if (vault_get(request, &body, &read, 512 * 1024) != 0) return COVER_NONE;
    const char *end = body + read;
    const char *p = js_field(js_ws(body, end), end, "data");
    int best = 0;
    CoverSource source = COVER_NONE;
    if (p && *p++ == '[') {
        while ((p = js_ws(p, end)) < end && *p == '{') {
            const char *next = js_skip_value(p, end);
            if (!next) break;
            const char *image = js_field(p, next, "image");
            const char *owner = js_field(p, next, "songId");
            const char *width = js_field(p, next, "width");
            const char *height = js_field(p, next, "height");
            char url[384], song[128];
            int official = true_flag(p, next, "official");
            int rank = true_flag(p, next, "primary") ? 4 : official ? 3 :
                       true_flag(p, next, "main") ? 2 : 1;
            if (rank > best && (!width || strtol(width, NULL, 10) <= 2048) &&
                (!height || strtol(height, NULL, 10) <= 2048) &&
                owner && js_string(owner, next, song, sizeof(song)) && !strcmp(song, id) &&
                image && js_string(image, next, url, sizeof(url)) && cover_art_url(url)) {
                best = rank;
                source = official ? COVER_ORIGINAL : COVER_COMMUNITY;
                snprintf(result, size, "%s", url);
            }
            p = js_ws(next, end);
            if (best == 4 || p >= end || *p++ != ',') break;
        }
    }
    free(body);
    return source;
}

CoverSource cover_find(const char *path, char *image_path, unsigned size)
{
    if (!path || !*path) return COVER_NONE;
    if (!strncmp(path, "@art:Cover Arts/", 16)) {           /* Cover-Galerie: kleine Fassung aus dem Archiv */
        char art[2048];
        music_file_url(path + 5, art, sizeof(art), MUSIC_ARCHIVE_ART);
        return get_image(art, image_path, size) ? COVER_COMMUNITY : COVER_NONE;
    }
    size_t length = strlen(path);
    int album = path[length - 1] == '/';
    if (!album) {
        char art[2048];
        CoverSource source = cover_index_lookup(path, art, sizeof(art));
        if (!source && !strncmp(path, "@id:", 4)) source = cover_for_id(path + 4, art, sizeof(art));
        return source && get_image(art, image_path, size) ? source : COVER_NONE;
    }
    if (album) length--;
    const char *file = path + length;
    while (file > path && file[-1] != '/') file--;
    size_t title_len = length - (size_t)(file - path);
    if (album) {
        const char *name = file;
        while (isdigit((unsigned char)*name)) name++;
        if (name < path + length && name[0] == '.' && name[1] == ' ') {
            title_len -= (size_t)(name + 2 - file);
            file = name + 2;
        }
    } else {
        const char *dot = strrchr(file, '.');
        if (dot) title_len = (size_t)(dot - file);
    }
    if (!title_len || title_len >= 256) return COVER_NONE;
    char title[256], key[272];
    snprintf(title, sizeof(title), "%.*s", (int)title_len, file);
    snprintf(key, sizeof(key), "%s:%s", album ? "album" : "song", title);
    api_cover_cache_path(key, image_path, size);

    unsigned hash = path_hash(key);
    pthread_mutex_t *lock = &cache_locks[hash % (sizeof(cache_locks) / sizeof(cache_locks[0]))];
    pthread_mutex_lock(lock);
    CoverSource source = album ? COVER_ALBUM : COVER_COMMUNITY;
    if (image_file(image_path)) {
        pthread_mutex_unlock(lock);
        return source;
    }
    char marker[256], name[256], url[384] = "";
    snprintf(name, sizeof(name), "%s.url", image_path);
    snprintf(marker, sizeof(marker), "%s.miss", image_path);
    FILE *f = fopen(name, "rb");
    if (f) {
        if (fgets(url, sizeof(url), f)) url[strcspn(url, "\r\n")] = 0;
        fclose(f);
    }
    if (!cover_art_url(url)) {
        f = fopen(marker, "rb");
        long long previous = 0;
        if (f) { fscanf(f, "%lld", &previous); fclose(f); }
        long long now = (long long)time(NULL);
        if (previous > 0 && previous <= now && now - previous < 21600) {
            pthread_mutex_unlock(lock);
            return COVER_NONE;
        }
        int found = find_art_url(title, album, url, sizeof(url));
        if (found > 0 && (f = fopen(name, "wb"))) {
            fprintf(f, "%s\n", url);
            fclose(f);
        } else if (found == 0 && (f = fopen(marker, "wb"))) {
            fprintf(f, "%lld\n", now);
            fclose(f);
        }
        if (found <= 0) url[0] = 0;
    }
    pthread_mutex_unlock(lock);
    return cover_art_url(url) && get_image(url, image_path, size) ? source : COVER_NONE;
}
