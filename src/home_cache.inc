/* Only the existing charts worker touches these files. Reparse cached JSON
 * with the same limits as network data. Never extend TTL on a cache hit. */
#ifdef KZ_PREVIEW
#define HOME_DIR "build/preview/home-"
#else
#define HOME_DIR "/data/juicebox/home-"
#endif
enum { HOME_TTL = 1800, HOME_LIMIT = 512 * 1024 };
static const char *home_file(int daily)
{
    return daily ? HOME_DIR "daily.json" : HOME_DIR "charts.json";
}

static int home_cache_read(int daily, Entry *out, uint64_t *ttl)
{
    FILE *f = fopen(home_file(daily), "rb");
    if (!f) return 0;
    int count = 0;
    char header[64];
    long long stamp;
    unsigned size;
    time_t now = time(NULL);
    if (fgets(header, sizeof header, f) &&
        sscanf(header, "JB1 %18lld %8u", &stamp, &size) == 2 &&
        stamp > 0 && stamp <= now && now-stamp < HOME_TTL && size && size <= HOME_LIMIT) {
        char *data = malloc(size);
        if (data && fread(data, 1, size, f) == size && fgetc(f) == EOF && !ferror(f)) {
            count = parse(data, data+size, out, daily);
            if (count) *ttl = (HOME_TTL - (now-stamp)) * 1000000ULL;
        }
        free(data);
    }
    fclose(f);
    return count;
}

static void home_cache_save(int daily, const char *data, size_t size)
{
    const char *path = home_file(daily);
    const char *tmp = daily ? HOME_DIR "daily.tmp" : HOME_DIR "charts.tmp";
    time_t now = time(NULL);
    if (now <= 0 || !size || size > HOME_LIMIT) return;
    FILE *f = fopen(tmp, "wb");
    if (!f) return;
    int ok = fprintf(f, "JB1 %lld %u\n", (long long)now, (unsigned)size) > 0 &&
             fwrite(data, 1, size, f) == size;
    if (fclose(f)) ok = 0;
#ifdef KZ_PREVIEW
    if (ok) remove(path); /* Windows CRT rename cannot replace a file */
#endif
    if (!ok || rename(tmp, path)) remove(tmp);
}
