/* Local audio library. Existing downloads and manually imported files use the same folder. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <fcntl.h>
#include <stddef.h>
#include <stdint.h>
#include <sys/stat.h>
#include <orbis/libkernel.h>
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
} SavedFiles;

/* sceKernelGetdirentries returns variable-length FreeBSD directory records. */
typedef struct {
    uint32_t file_number;
    uint16_t record_length;
    uint8_t type, name_length;
} DirectoryHeader;
_Static_assert(sizeof(DirectoryHeader) == 8, "Unexpected Orbis directory record header");
enum { ENTRY_UNKNOWN = 0, ENTRY_DIR = 4, ENTRY_FILE = 8, DIRECTORY_BUFFER = 4096 };
enum { SCAN_NOT_OPEN = -1, SCAN_FAILED = -2 };

static int scan_saved(const char *dir, SavedFiles *list);

static int scan_entry(const char *dir, const DirectoryHeader *entry, const char *name, SavedFiles *list)
{
    if (!entry->file_number || !name[0] || !strcmp(name, ".") || !strcmp(name, "..") ||
        strpbrk(name, "/\r\n")) return 0;

    char path[sizeof(((ApiTrack *)0)->path)];
    int length = snprintf(path, sizeof(path), "%s/%s", dir, name);
    if (length < 0 || (size_t)length >= sizeof(path)) return 0;
    if (entry->type == ENTRY_DIR) return scan_saved(path, list);

    if (entry->type == ENTRY_UNKNOWN) {
        int rc = scan_saved(path, list);
        if (rc != SCAN_NOT_OPEN) return rc;
    } else if (entry->type != ENTRY_FILE) return 0;

    const char *ext = strrchr(name, '.');
    if (!ext || (strcasecmp(ext, ".mp3") && strcasecmp(ext, ".wav"))) return 0;
    if (entry->type == ENTRY_UNKNOWN) {
        int fd = sceKernelOpen(path, O_RDONLY | O_NOFOLLOW | O_NONBLOCK, 0);
        if (fd < 0) return 0;
        off_t end = sceKernelLseek(fd, 0, SEEK_END);
        sceKernelClose(fd);
        if (end < 0) return 0;
    }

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
    memcpy(t->path, path, (size_t)length + 1);
    unsigned tag;
    snprintf(t->title, sizeof(t->title), "%.*s", (int)download_stem(name, &tag), name);
    const char *parent = strrchr(dir, '/');
    if (strcmp(dir, s_dir)) snprintf(t->era, sizeof(t->era), "%s", parent ? parent + 1 : dir);
    return 0;
}

static int scan_saved(const char *dir, SavedFiles *list)
{
    int fd = sceKernelOpen(dir, O_RDONLY | O_DIRECTORY | O_NOFOLLOW, 0);
    if (fd < 0) return SCAN_NOT_OPEN;
    int64_t base = 0;
    char *buffer = malloc(DIRECTORY_BUFFER);
    int rc = buffer ? 0 : SCAN_FAILED;
    while (!rc && list->count < API_MAX_TRACKS) {
        int bytes = sceKernelGetdirentries(fd, buffer, DIRECTORY_BUFFER, (int32_t *)&base);
        if (!bytes) break;
        if (bytes < 0 || bytes > DIRECTORY_BUFFER) {
            kz_log("[local] getdirentries failed rc=0x%08x dir=%s", (unsigned)bytes, dir);
            rc = SCAN_FAILED;
            break;
        }
        for (size_t offset = 0; offset < (size_t)bytes && !rc && list->count < API_MAX_TRACKS;) {
            DirectoryHeader entry;
            size_t remaining = (size_t)bytes - offset;
            if (remaining < sizeof(entry)) { rc = SCAN_FAILED; break; }
            memcpy(&entry, buffer + offset, sizeof(entry));
            const char *name = buffer + offset + sizeof(entry);
            if ((size_t)entry.record_length < sizeof(entry) + entry.name_length + 1 ||
                entry.record_length > remaining || name[entry.name_length] != '\0') {
                rc = SCAN_FAILED;
                break;
            }
            offset += entry.record_length;
            rc = scan_entry(dir, &entry, name, list);
            if (rc == SCAN_NOT_OPEN) rc = 0;
        }
    }
    free(buffer);
    sceKernelClose(fd);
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
    int rc = scan_saved(s_dir, &list);
    if (rc < 0) {
        kz_log("[local] scan failed rc=%d", rc);
        free(list.files);
        return -1;
    }
    if (list.count > 1) qsort(list.files, list.count, sizeof(*list.files), saved_order);
    kz_log("[local] scan complete count=%d", list.count);
    *tracks = list.files;
    return list.count;
}

