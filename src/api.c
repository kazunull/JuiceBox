#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#ifndef _WIN32
#include <dirent.h>
#include <fcntl.h>
#include <unistd.h>
#endif
#include "api.h"
#include "log.h"

static char cover_dir[144] = JB_DATA_DIR "/cache";

void api_cover_use_fallback(const char *data_dir)
{
    mkdir(JB_DATA_DIR, 0777);
    mkdir(cover_dir, 0777);
    char probe[192];
    snprintf(probe, sizeof(probe), "%s/.write-probe", cover_dir);
    FILE *f = fopen(probe, "wb");
    if (f) {
        fclose(f);
        remove(probe);
        return;
    }
    snprintf(cover_dir, sizeof(cover_dir), "%s/io-covers", data_dir);
    mkdir(cover_dir, 0777);
}

void api_cover_cache_path(const char *key, char *out, unsigned out_size)
{
    unsigned long long hash = 1469598103934665603ULL;
    for (const unsigned char *p = (const unsigned char *)key; *p; p++) {
        hash ^= *p;
        hash *= 1099511628211ULL;
    }
    snprintf(out, out_size, "%s/%016llx.jpg", cover_dir, hash);
}

/* Nur Cover (16 Hexzeichen) samt Zeitstempel, nie andere Dateien im Ordner. */
static int cover_file(const char *name)
{
    return strspn(name, "0123456789abcdef") == 16 && (!strcmp(name+16, ".jpg") || !strcmp(name+16, ".jpg.time"));
}

int api_cover_cache_clear(void)
{
    enum { BLOCK = 64*1024 };
    int images = 0;
    char *block = malloc(BLOCK);
    /* Loeschen kann die Reihenfolge im Ordner verschieben: wiederholen, bis nichts mehr da ist. */
    for (int found = 1, turn = 0; block && found && turn < 8; turn++) {
        int fd = open(cover_dir, O_RDONLY|O_DIRECTORY), got;
        found = 0;
        if (fd < 0) break;
        while ((got = getdents(fd, (struct dirent *)block, BLOCK)) > 0)
            for (int at = 0; at < got;) {
                struct dirent *entry = (struct dirent *)(block+at);
                if (!entry->d_reclen) break;
                at += entry->d_reclen;
                uint32_t number;                                        /* d_fileno: der Name ist in der Toolchain ein Makro auf ein fehlendes Feld */
                memcpy(&number, entry, sizeof(number));
                if (!number || !cover_file(entry->d_name)) continue;
                char path[256];
                snprintf(path, sizeof(path), "%s/%s", cover_dir, entry->d_name);
                if (unlink(path)) continue;
                found = 1;
                images += !entry->d_name[20];
            }
        close(fd);
    }
    free(block);
    kz_log("[cover] Speicher geleert: %d Bilder", images);
    return images;
}
