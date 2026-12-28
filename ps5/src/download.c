/* Local audio library. Existing downloads and manually imported files use the same folder. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <fcntl.h>
#include <dirent.h>
#include <unistd.h>
#include <stdint.h>
#include <pthread.h>
#include <sys/stat.h>
#include <ps5.h>
#include "download.h"
#include "log.h"

static const char s_dir[] = KZ_MUSIC_DIR;

void download_init(void) { mkdir(s_dir, 0777); }
const char *download_target_dir(void) { return s_dir; }
const char *download_relative_path(const char *path)
{
    const char prefix[] = KZ_MUSIC_DIR "/";
    return !strncmp(path, prefix, sizeof(prefix) - 1) ? path + sizeof(prefix) - 1 : path;
}

typedef struct {
    ApiTrack *files;
    int count, capacity;
    int seen, refused;                              /* fuers Log: Eintraege im Ordner, davon nicht pruefbar */
} SavedFiles;

enum { SCAN_NOT_OPEN = -1, SCAN_FAILED = -2, SCAN_DEPTH = 8 };

static int scan_saved(const char *dir, SavedFiles *list, int depth);
static pthread_mutex_t list_lock = PTHREAD_MUTEX_INITIALIZER;   /* Oberflaeche, Suche nach alten Downloads, USB-Export */

static int add_file(const char *path, SavedFiles *list)
{
    const char *slash = strrchr(path, '/'), *name = slash + 1, *ext = strrchr(name, '.');
    if (!ext || (strcasecmp(ext, ".mp3") && strcasecmp(ext, ".wav"))) return 0;
    if (list->count >= API_MAX_TRACKS) return 0;
    if (list->capacity == list->count) {
        int cap = list->capacity ? list->capacity * 2 : 32;
        if (cap > API_MAX_TRACKS) cap = API_MAX_TRACKS;
        ApiTrack *more = realloc(list->files, (size_t)cap * sizeof(*more));
        if (!more) return SCAN_FAILED;
        list->files = more;
        list->capacity = cap;
    }
    ApiTrack *t = &list->files[list->count++];
    memset(t, 0, sizeof(*t));
    snprintf(t->path, sizeof(t->path), "%s", path);
    unsigned tag;
    snprintf(t->title, sizeof(t->title), "%.*s", (int)download_stem(name, &tag), name);
    if (slash - path != (int)sizeof(s_dir) - 1) {   /* Unterordner = Album */
        const char *start = slash;
        while (start > path && start[-1] != '/') start--;
        snprintf(t->era, sizeof(t->era), "%.*s", (int)(slash - start), start);
    }
    return 0;
}

static int scan_entry(const char *dir, const struct dirent *entry, SavedFiles *list, int depth)
{
    const char *name = entry->d_name;
    if (!name[0] || !strcmp(name, ".") || !strcmp(name, "..") || strpbrk(name, "/\r\n")) return 0;

    char path[sizeof(((ApiTrack *)0)->path)];
    int length = snprintf(path, sizeof(path), "%s/%s", dir, name);
    if (length < 0 || (size_t)length >= sizeof(path)) return 0;
    list->seen++;
    int type = entry->d_type;                       /* steht im Eintrag, stat nur wenn nicht */
    if (type == DT_UNKNOWN) {
        struct stat st;
        if (stat(path, &st)) { list->refused++; return 0; }
        type = S_ISDIR(st.st_mode) ? DT_DIR : S_ISREG(st.st_mode) ? DT_REG : DT_LNK;
    }
    if (type == DT_DIR) return depth ? scan_saved(path, list, depth - 1) : 0;
    return type == DT_REG ? add_file(path, list) : 0;
}

/* Zeile = Pfad unter s_dir. Geloeschte Dateien und halbe Zeilen fallen beim Pruefen heraus. */
static int read_list(SavedFiles *list)
{
    FILE *f = fopen(KZ_DOWNLOAD_LIST, "rb");
    char line[sizeof(((ApiTrack *)0)->path)], path[sizeof(line)];
    int rc = 0;
    if (!f) return 0;
    while (!rc && fgets(line, sizeof(line), f)) {
        struct stat st;
        line[strcspn(line, "\r\n")] = 0;
        if (!*line || snprintf(path, sizeof(path), "%s/%s", s_dir, line) >= (int)sizeof(path)) continue;
        if (!strstr(path, "/../") && !stat(path, &st) && S_ISREG(st.st_mode)) rc = add_file(path, list);
    }
    fclose(f);
    return rc;
}

int download_note(const char *path)
{
    const char *name = download_relative_path(path);
    if (name == path || strpbrk(name, "\r\n")) return 0;
    char line[sizeof(((ApiTrack *)0)->path)];
    int known = 0;
    pthread_mutex_lock(&list_lock);
    FILE *f = fopen(KZ_DOWNLOAD_LIST, "rb");
    while (f && !known && fgets(line, sizeof(line), f)) {
        line[strcspn(line, "\r\n")] = 0;
        known = !strcmp(line, name);
    }
    if (f) fclose(f);
    int ok = known;
    if (!known && (f = fopen(KZ_DOWNLOAD_LIST, "ab"))) {
        ok = fprintf(f, "\n%s\n", name) > 0;       /* vorn neu beginnen: davor kann eine halbe Zeile stehen */
        if (fclose(f)) ok = 0;
    }
    pthread_mutex_unlock(&list_lock);
    if (!ok) kz_log("[local] Download nicht gemerkt");
    return ok;
}

static int scan_saved(const char *dir, SavedFiles *list, int depth)
{
    /* opendir verweigert die PS5 einer App (EPERM), open und getdents nicht. 64 KB ist die Blockgroesse. */
    enum { BLOCK = 64 * 1024 };
    int fd = open(dir, O_RDONLY | O_DIRECTORY);
    if (fd < 0) return SCAN_NOT_OPEN;
    char *block = malloc(BLOCK);
    int rc = block ? 0 : SCAN_FAILED, got;
    while (!rc && (got = getdents(fd, block, BLOCK)) != 0) {
        if (got < 0) { rc = SCAN_FAILED; break; }
        for (int at = 0; !rc && at < got && list->count < API_MAX_TRACKS;) {
            struct dirent *entry = (struct dirent *)(block + at);
            if (!entry->d_reclen) break;
            at += entry->d_reclen;
            if (!entry->d_fileno) continue;
            rc = scan_entry(dir, entry, list, depth);
            if (rc == SCAN_NOT_OPEN) rc = 0;
        }
        if (list->count >= API_MAX_TRACKS) break;
    }
    free(block);
    close(fd);
    return rc;
}

static int saved_order(const void *a, const void *b)
{
    return strcmp(((const ApiTrack *)a)->path, ((const ApiTrack *)b)->path);
}

int download_list_saved(ApiTrack **tracks)
{
    SavedFiles list = {0};
    *tracks = NULL;
    kz_log("[local] scanning %s", s_dir);
    pthread_mutex_lock(&list_lock);
    int listed = read_list(&list), noted = list.count;
    pthread_mutex_unlock(&list_lock);
    int rc = scan_saved(s_dir, &list, SCAN_DEPTH);
    if (listed < 0 || (rc < 0 && !list.count)) {
        kz_log("[local] scan failed rc=%d", rc);
        free(list.files);
        return -1;
    }
    if (list.count > 1) {
        qsort(list.files, list.count, sizeof(*list.files), saved_order);
        int n = 1;                                  /* gemerkt und im Ordner gesehen: nur einmal */
        for (int i = 1; i < list.count; i++)
            if (strcmp(list.files[i].path, list.files[n-1].path)) list.files[n++] = list.files[i];
        list.count = n;
    }
    kz_log("[local] scan complete count=%d gemerkt=%d ordner=%d nicht pruefbar=%d rc=%d", list.count, noted, list.seen, list.refused, rc);
    *tracks = list.files;
    return list.count;
}

