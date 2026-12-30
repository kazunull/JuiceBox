#include <stdio.h>
#include <stdlib.h>
#include <ctype.h>

#include "download.h"
#include "json_scan.h"
#include "log.h"
#include "music_api.h"
#include "net.h"

void music_file_url(const char *path, char *url, size_t size, int cover)
{
    char query[sizeof(((ApiTrack *)0)->path) * 3];
    net_url_encode(path, query, sizeof(query));
    snprintf(url, size, "%s%s%s", cover == MUSIC_EMBEDDED_ART ? MUSIC_COVER_URL :
             !cover && music_snippet_path(path) ? MUSIC_SNIPPET_URL : MUSIC_AUDIO_URL,
             query, cover ? MUSIC_COVER_SMALL : "");
}

static int track_order(const void *a, const void *b)
{
    return strcmp(((const ApiTrack *)a)->path, ((const ApiTrack *)b)->path);
}

static int parse_catalog(const char *json, size_t length, ApiTrack **tracks)
{
    ApiTrack *list = calloc(API_MAX_TRACKS, sizeof(*list));
    if (!list) return -30;
    const char *end = json + length;
    const char *p = js_field(js_ws(json, end), end, "items");
    int n = 0;
    if (p && *p++ == '[') {
        while (n < API_MAX_TRACKS && (p = js_ws(p, end)) < end && *p == '{') {
            const char *next = js_skip_value(p, end);
            if (!next) break;
            ApiTrack *t = &list[n];
            const char *path = js_field(p, next, "path");
            if (path && js_string(path, next, t->path, sizeof(t->path)) && music_track_path(t->path)) {
                const char *name = strrchr(t->path, '/') + 1;
                const char *dot = strrchr(name, '.');
                const char *slash = name - 1;
                const char *folder = slash;
                while (folder > t->path && folder[-1] != '/') folder--;
                const char *number = folder;
                while (isdigit((unsigned char)*number)) number++;
                if (number > folder && number + 2 < slash && number[0] == '.' && number[1] == ' ')
                    folder = number + 2;
                const char *size = js_field(p, next, "size");
                snprintf(t->title, sizeof(t->title), "%.*s", (int)(dot - name), name);
                snprintf(t->era, sizeof(t->era), "%.*s", (int)(slash - folder), folder);
                const char *id = js_field(p, next, "id");
                const char *title = js_field(p, next, "title");
                if (id && title && js_string(id, next, t->vault_id, sizeof(t->vault_id)))
                    js_string(title, next, t->title, sizeof(t->title));
                t->size_bytes = size ? strtol(size, NULL, 10) : 0;
                if (t->size_bytes > 0) n++;
            }
            p = js_ws(next, end);
            if (p >= end || *p++ != ',') break;
        }
    }
    if (!n) { free(list); return -33; }
    qsort(list, (size_t)n, sizeof(*list), track_order);
    int unique = 1;
    for (int i = 1; i < n; i++)
        if (strcmp(list[i].path, list[unique - 1].path)) list[unique++] = list[i];
    kz_log("[music] catalog parsed: %d supported files, %d unique, %u bytes",
           n, unique, (unsigned)length);
    *tracks = list;
    return unique;
}

int music_load(ApiTrack **tracks)
{
    *tracks = NULL;
    char *json = NULL;
    size_t length = 0;
    int rc = net_get(MUSIC_LIST_URL, &json, &length, 32 * 1024 * 1024);
    if (rc < 0) {
        kz_log("[music] catalog request rc=%d", rc);
        return rc;
    }
    rc = parse_catalog(json, length, tracks);
    free(json);
    return rc;
}

int music_load_bundled(const char *path, ApiTrack **tracks)
{
    *tracks = NULL;
    FILE *f = fopen(path, "rb");
    if (!f) return -1;
    if (fseek(f, 0, SEEK_END)) { fclose(f); return -1; }
    long length = ftell(f);
    if (length <= 0 || length > 32 * 1024 * 1024 || fseek(f, 0, SEEK_SET)) {
        fclose(f);
        return -1;
    }
    char *json = malloc((size_t)length + 1);
    if (!json) { fclose(f); return -30; }
    size_t read = fread(json, 1, (size_t)length, f);
    fclose(f);
    json[read] = 0;
    int result = read == (size_t)length ? parse_catalog(json, read, tracks) : -1;
    free(json);
    return result;
}

static void title_key(const char *title, char *out, size_t size)
{
    size_t i = 0;
    for (const unsigned char *p = (const unsigned char *)title; *p && i + 1 < size; p++)
        if (isalnum(*p) || *p >= 128) out[i++] = (char)tolower(*p);
    out[i] = 0;
}

static int has_feature_tag(const char *text)
{
    char tag[8];
    size_t i = 0;
    for (; text[i] && i + 1 < sizeof(tag); i++) tag[i] = (char)tolower((unsigned char)text[i]);
    tag[i] = 0;
    return !strncmp(tag, "feat.", 5) || !strncmp(tag, "feat ", 5) || !strncmp(tag, "ft.", 3);
}

int music_match_title(const ApiTrack *tracks, int count, const char *title, int released)
{
    char key[256], featured_base[256] = "";
    title_key(title, key, sizeof(key));
    if (!key[0]) return -1;
    const char *tag = strpbrk(title, "([");
    const char *close = tag ? strchr(tag + 1, *tag == '(' ? ')' : ']') : NULL;
    if (close && !close[1] && has_feature_tag(tag + 1)) {
        char base[256];
        snprintf(base, sizeof(base), "%.*s", (int)(tag - title), title);
        title_key(base, featured_base, sizeof(featured_base));
    }

    int best = -1, best_rank = -1;
    for (int i = 0; i < count; i++) {
        const char *path = tracks[i].path;
        unsigned tag;
        /* Download aus der App: der Katalogtitel daneben ist derselbe Song und kennt seinen Stand. */
        if (path[0] == '/' && (download_stem(strrchr(path, '/') + 1, &tag), tag)) continue;
        if (!strncmp(path, KZ_MUSIC_DIR "/", sizeof(KZ_MUSIC_DIR))) path += sizeof(KZ_MUSIC_DIR);
        int official = !strncmp(path, API_RELEASED_ROOT, sizeof(API_RELEASED_ROOT) - 1);
        if (music_track_path(path) && official != released) continue;
        char candidate[256];
        title_key(tracks[i].title, candidate, sizeof(candidate));
        int exact = !strcmp(key, candidate);
        if (!exact && (!featured_base[0] || strcmp(featured_base, candidate))) continue;
        int rank = (exact ? 4 : 0) +
                   (tracks[i].path[0] == '/' ? 3 : !strncmp(path, "Compilation/", 12) ? 2 : 1);
        if (rank > best_rank) { best = i; best_rank = rank; }
        else if (rank == best_rank) best = -1;
    }
    return best;
}

/* Versions- und Zusatzklammern am Ende entfernen; liefert 0, wenn keine da war. */
static int cut_tag(char *t)
{
    size_t n = strlen(t);
    while (n && (t[n-1] == ' ' || t[n-1] == '*')) t[--n] = 0;
    if (!n || (t[n-1] != ')' && t[n-1] != ']')) return 0;
    char open = t[n-1] == ')' ? '(' : '[';
    char *p = strrchr(t, open);
    if (!p || p == t) return 0;
    *p = 0;
    n = strlen(t);
    while (n && t[n-1] == ' ') t[--n] = 0;
    return 1;
}

/* Fuer das Radio: erst der genaue Titel, dann ohne Zusatzklammern. Bei mehreren Treffern
 * gewinnt der mit Katalog-ID und passendem Album, statt wie bisher gar keiner. */
int music_match_radio(const ApiTrack *tracks, int count, const char *title, const char *album)
{
    char want[256], album_key[128], key[256], text[256];
    title_key(album ? album : "", album_key, sizeof(album_key));
    for (int pass = 0; pass < 3; pass++) {
        snprintf(text, sizeof(text), "%s", title);
        if (pass >= 1) { if (!cut_tag(text)) continue; }
        if (pass == 2) while (cut_tag(text)) {}
        title_key(text, want, sizeof(want));
        if (!want[0]) continue;
        int best = -1, best_rank = -1;
        for (int i = 0; i < count; i++) {
            snprintf(text, sizeof(text), "%s", tracks[i].title);
            if (pass) while (cut_tag(text)) {}
            title_key(text, key, sizeof(key));
            if (strcmp(key, want)) continue;
            char where[256];
            title_key(tracks[i].era, where, sizeof(where));
            int rank = (tracks[i].vault_id[0] ? 4 : 0) +
                       (where[0] && album_key[0] && strstr(album_key, where) ? 2 : 0) +
                       (strstr(tracks[i].path, "Compilation/") ? 1 : 0);
            if (rank > best_rank) { best = i; best_rank = rank; }
        }
        if (best >= 0) return best;
    }
    return -1;
}
