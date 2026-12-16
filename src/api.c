#include <stdio.h>
#include <sys/stat.h>
#include "api.h"

static char cover_dir[144] = "/data/juicebox/cache";

void api_cover_use_fallback(const char *data_dir)
{
    mkdir("/data/juicebox", 0777);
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
