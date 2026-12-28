#ifndef JUICEBOX_MUSIC_API_H
#define JUICEBOX_MUSIC_API_H

#include <string.h>
#include <ctype.h>

#include "api.h"

#define MUSIC_LIST_URL "https://juicewrldapi.com/juicewrld/files/list-all/"
#define MUSIC_AUDIO_URL "https://juicewrldapi.com/juicewrld/files/download/?path="
#define MUSIC_SNIPPET_URL "https://juicewrldapi.com/juicewrld/files/download-compressed/?path="    /* Ton als MP3 */
#define MUSIC_COVER_URL "https://juicewrldapi.com/juicewrld/files/cover-art/?path="
#define MUSIC_COVER_SMALL "&small=true"
#define MUSIC_UNRELEASED_ROOT "Compilation/2. Unreleased Discography/"

static inline int music_track_path(const char *path)
{
    const char *name = strrchr(path, '/');
    const char *ext = strrchr(path, '.');
    int mp3 = ext && strlen(ext) == 4 && tolower((unsigned char)ext[1]) == 'm' &&
              tolower((unsigned char)ext[2]) == 'p' && ext[3] == '3';
    int wav = ext && strlen(ext) == 4 && tolower((unsigned char)ext[1]) == 'w' &&
              tolower((unsigned char)ext[2]) == 'a' && tolower((unsigned char)ext[3]) == 'v';
    return (!strncmp(path, API_RELEASED_ROOT, sizeof(API_RELEASED_ROOT) - 1) ||
            !strncmp(path, MUSIC_UNRELEASED_ROOT, sizeof(MUSIC_UNRELEASED_ROOT) - 1) ||
            !strncmp(path, "Compilation/3. Misc. Discography/", sizeof("Compilation/3. Misc. Discography/") - 1) ||
            !strncmp(path, "Original Files/", sizeof("Original Files/") - 1) ||
            !strncmp(path, "Session Edits/", sizeof("Session Edits/") - 1) ||
            !strncmp(path, "Remixes & Edits/", sizeof("Remixes & Edits/") - 1) ||
            !strncmp(path, "Instrumentals/", sizeof("Instrumentals/") - 1)) &&
           name && name[1] && ext && ext > name + 1 &&
           (mp3 || wav) &&
           !strpbrk(path, "\r\n\\") && !strstr(path, "/../") && !strstr(path, "/./");
}

/* Snippets sind Videos, geladen wird nur ihr Ton. Sie stehen nicht im Katalog. */
static inline int music_snippet_path(const char *path)
{
    return !strncmp(path, "Snippets/", sizeof("Snippets/") - 1) && strlen(path) > 13 &&
           !strpbrk(path, "\r\n\\") && !strstr(path, "/../") && !strstr(path, "/./");
}

int music_load(ApiTrack **tracks);
int music_load_bundled(const char *path, ApiTrack **tracks);
int music_match_radio(const ApiTrack *tracks, int count, const char *title, const char *album);
int music_match_title(const ApiTrack *tracks, int count, const char *title, int released);
enum { MUSIC_AUDIO, MUSIC_EMBEDDED_ART, MUSIC_ARCHIVE_ART };
void music_file_url(const char *path, char *url, size_t size, int cover);

#endif
