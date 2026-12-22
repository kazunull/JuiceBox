#ifndef JUICEBOX_LOCAL_AUDIO_H
#define JUICEBOX_LOCAL_AUDIO_H
#include <stdlib.h>
#include <string.h>
#include "api.h"

#ifndef KZ_MUSIC_DIR
#define KZ_MUSIC_DIR "/data/music"
#endif

void download_init(void);
const char *download_target_dir(void);
/* Scans local MP3 and WAV files. The caller owns the returned array. */
int download_list_saved(ApiTrack **tracks);
const char *download_relative_path(const char *path);

/* Laenge des Dateinamens ohne Endung und ohne die Kennung " [1a2b3c4d]", die Downloads
 * aus der App tragen (Pruefwert des Katalogpfads). tag = 0: keine Kennung. */
static inline size_t download_stem(const char *name, unsigned *tag)
{
    const char *dot = strrchr(name, '.');
    size_t n = dot ? (size_t)(dot - name) : strlen(name);
    *tag = 0;
    if (n > 11 && name[n-11] == ' ' && name[n-10] == '[' && name[n-1] == ']' &&
        strspn(name + n - 9, "0123456789abcdef") == 8) {
        *tag = (unsigned)strtoul(name + n - 9, NULL, 16);
        n -= 11;
    }
    return n;
}

#endif
