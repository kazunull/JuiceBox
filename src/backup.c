/* Sicherung (siehe backup.h). Aufbau: Kennung, dann je Teil Laenge, Pruefsumme und Inhalt. */
#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <ps5.h>
#ifdef KZ_PREVIEW                                    /* Windows ersetzt mit rename keine vorhandene Datei */
#include <windows.h>
#include <io.h>
#undef rename
#define fsync _commit
#define rename(a, b) (MoveFileExA(a, b, MOVEFILE_REPLACE_EXISTING) ? 0 : -1)
#else
#include <unistd.h>
#endif

#include "backup.h"
#include "export.h"
#include "log.h"

enum { PARTS = 3, PART_MAX = 8*1024*1024 };
static const char magic[8] = "JBOXBAK";

static uint32_t checksum(const unsigned char *p, size_t n)
{
    uint32_t h = 2166136261u;
    while (n--) { h ^= *p++; h *= 16777619u; }
    return h;
}

/* Sicher nicht da: der Ordner ist erreichbar, die Datei nicht. errno ist auf der Konsole nicht verlaesslich. */
static int absent(const char *file)
{
    struct stat there;
    char dir[256];
    const char *slash = strrchr(file, '/');
    snprintf(dir, sizeof(dir), "%.*s", slash ? (int)(slash-file) : 1, slash ? file : ".");
    return stat(file, &there) && !stat(dir, &there);
}

/* 0: gibt es nicht (n = 0), -1: nicht lesbar */
static int load(const char *file, unsigned char **data, uint32_t *n)
{
    *data = NULL;
    *n = 0;
    FILE *f = fopen(file, "rb");
    if (!f) return absent(file) ? 0 : -1;
    long size = fseek(f, 0, SEEK_END) ? -1 : ftell(f);
    int ok = size >= 0 && size <= PART_MAX && !fseek(f, 0, SEEK_SET) && (*data = malloc((size_t)size+1)) &&
             fread(*data, 1, (size_t)size, f) == (size_t)size;
    fclose(f);
    if (!ok) { free(*data); *data = NULL; return -1; }
    *n = (uint32_t)size;
    return 1;
}

static int store(const char *file, const unsigned char *data, size_t n)
{
    char tmp[256];
    snprintf(tmp, sizeof(tmp), "%s.tmp", file);
    FILE *f = fopen(tmp, "wb");
    int ok = f && fwrite(data, 1, n, f) == n && !fflush(f) && !fsync(fileno(f));
    if (f && fclose(f)) ok = 0;
    if (ok && !rename(tmp, file)) return 1;
    remove(tmp);
    kz_log("[backup] schreiben fehlgeschlagen: %s errno=%d", file, errno);
    return 0;
}

/* 0: USB-Stick (nur wenn einer steckt), 1: Konsole */
static int place(int i, int create, char *out, size_t size)
{
    char root[64], dir[96];
    if (i) snprintf(dir, sizeof(dir), "%s", BACKUP_DIR);
    else if (export_usb(root, sizeof(root))) snprintf(dir, sizeof(dir), "%s/JuiceBox", root);
    else return 0;
    if (create) mkdir(dir, 0777);
    snprintf(out, size, "%s/" BACKUP_NAME, dir);
    return 1;
}

int backup_write(const char *const files[3], char *where, size_t size)
{
    unsigned char *part[PARTS] = {0}, *all = NULL;
    uint32_t n[PARTS] = {0};
    size_t total = sizeof(magic), used;
    int ok = 1, saved = 0;
    for (int i = 0; i < PARTS; i++) {
        if (load(files[i], &part[i], &n[i]) < 0) ok = 0;
        total += 8+n[i];
    }
    if (ok && !n[0] && !n[1] && !n[2]) saved = -1;                  /* noch nichts da */
    if (ok && !saved && (all = malloc(total))) {
        memcpy(all, magic, used = sizeof(magic));
        for (int i = 0; i < PARTS; i++) {
            const uint32_t head[2] = {n[i], checksum(part[i], n[i])};
            memcpy(all+used, head, 8);
            if (n[i]) memcpy(all+used+8, part[i], n[i]);
            used += 8+n[i];
        }
        char file[128];
        for (int i = 1; i >= 0; i--)                                /* zuletzt der Stick: sein Ort wird gemeldet */
            if (place(i, 1, file, sizeof(file)) && store(file, all, total)) { saved = 1; snprintf(where, size, "%s", file); }
    }
    for (int i = 0; i < PARTS; i++) free(part[i]);
    free(all);
    return saved > 0 ? BACKUP_OK : saved < 0 ? BACKUP_NONE : BACKUP_FAILED;
}

static int unpack(const char *const files[3], const unsigned char *all, uint32_t total)
{
    const unsigned char *part[PARTS];
    uint32_t n[PARTS], used = sizeof(magic);
    if (total < sizeof(magic) || memcmp(all, magic, sizeof(magic))) return BACKUP_BROKEN;
    for (int i = 0; i < PARTS; i++) {
        uint32_t head[2];
        if (total-used < 8) return BACKUP_BROKEN;
        memcpy(head, all+used, 8);
        used += 8;
        if (head[0] > total-used || checksum(all+used, head[0]) != head[1]) return BACKUP_BROKEN;
        part[i] = all+used;
        n[i] = head[0];
        used += head[0];
    }
    if (used != total) return BACKUP_BROKEN;
    for (int i = 0; i < PARTS; i++) {
        char fresh[256];
        snprintf(fresh, sizeof(fresh), "%s.neu", files[i]);
        remove(fresh);
        if (!absent(fresh)) return BACKUP_FAILED;                    /* sonst kaeme ein alter Rest zurueck */
        if (n[i] && !store(fresh, part[i], n[i])) return BACKUP_FAILED;
    }
    return BACKUP_OK;
}

int backup_read(const char *const files[3], const char *file)
{
    unsigned char *all;
    uint32_t n;
    int rc = *file ? load(file, &all, &n) : 0;
    if (!rc) return BACKUP_NONE;
    if (rc > 0) { rc = unpack(files, all, n); free(all); } else rc = BACKUP_BROKEN;
    if (rc != BACKUP_OK) kz_log("[backup] %s unbrauchbar (%d)", file, rc);
    return rc;
}

int backup_find(char *where, size_t size, time_t *when)
{
    for (int i = 0; i < 2; i++) {
        struct stat there;
        if (!place(i, 0, where, size) || stat(where, &there)) continue;
#ifdef KZ_PREVIEW
        *when = there.st_mtime;
#else
        memcpy(when, (const char *)&there + 40, sizeof(*when));     /* so legt der Kernel sie ab, die Toolchain erwartet sie bei 48 */
#endif
        return 1;
    }
    return 0;
}

static int names(const char *file, char *fresh, char *before, size_t size)
{
    snprintf(fresh, size, "%s.neu", file);
    snprintf(before, size, "%s.vorher", file);
    return !absent(fresh);
}

int backup_swap(const char *file)
{
    char fresh[256], before[256];
    if (!names(file, fresh, before, sizeof(fresh))) return 0;
    unsigned char *old;
    uint32_t n;
    const int had = load(file, &old, &n);
    int ok = had >= 0 && (!had || store(before, old, n));
    free(old);
    if (ok && !had) remove(before);
    if (ok && !rename(fresh, file)) return 1;
    remove(fresh);
    kz_log("[backup] tauschen fehlgeschlagen: %s errno=%d", file, errno);
    return -1;
}

int backup_unswap(const char *file)
{
    char fresh[256], before[256];
    names(file, fresh, before, sizeof(fresh));
    if (absent(before)) return !remove(file);                  /* vorher gab es keine Datei */
    return !rename(before, file);
}
