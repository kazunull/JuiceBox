#ifndef JUICEBOX_API_H
#define JUICEBOX_API_H

#define TRACKER_BASE_URL "https://juicewrld.io/api/v1"
#define TRACKER_ART_URL "https://juicewrld.io/art/"
#define API_DATA_DIR "/user/data/kazumusic"
#define API_RELEASED_ROOT "Compilation/1. Released Discography/"
#define API_MAX_TRACKS 8000

typedef struct {
    char path[600];
    char title[256];
    char era[64];
    long size_bytes;
    char vault_id[120];
} ApiTrack;

void api_cover_use_fallback(const char *data_dir);
void api_cover_cache_path(const char *key, char *out, unsigned out_size);
int  api_cover_cache_clear(void);        /* loescht heruntergeladene Cover, liefert die Zahl der Bilder */

#endif
