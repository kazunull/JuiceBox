#include <assert.h>
#include <direct.h>
#include <stdarg.h>
#include <sys/stat.h>

#define mkdir(path, mode) _mkdir(path)
#define strcasecmp _stricmp
#define O_DIRECTORY 0400000
#define O_NOFOLLOW 0400
#define O_NONBLOCK 04
#include "../src/download.c"

enum { FIXTURE_TRACKS, FIXTURE_EMPTY, FIXTURE_BAD_LENGTH, FIXTURE_BAD_NAME };
static int fixture, reads[4], closes[4];

void kz_log(const char *format, ...) { (void)format; }

int32_t sceKernelOpen(const char *path, int32_t flags, unsigned mode)
{
    (void)mode;
    if (!strcmp(path, KZ_MUSIC_DIR) && flags & O_DIRECTORY) return 1;
    if (!strcmp(path, KZ_MUSIC_DIR "/Album") && flags & O_DIRECTORY) return 2;
    if (!strcmp(path, KZ_MUSIC_DIR "/Solo.mp3") && !(flags & O_DIRECTORY)) return 3;
    return -1;
}

int32_t sceKernelClose(int32_t fd)
{
    assert(fd >= 1 && fd <= 3);
    closes[fd]++;
    return 0;
}

off_t sceKernelLseek(int32_t fd, off_t offset, int whence)
{
    assert(fd == 3 && !offset && whence == SEEK_END);
    return 100;
}

static int add_record(char *out, const char *name, unsigned type)
{
    size_t len = strlen(name);
    size_t size = (8 + len + 1 + 3) & ~(size_t)3;
    memset(out, 0, size);
    out[0] = 1;
    out[4] = (char)size;
    out[6] = (char)type;
    out[7] = (char)len;
    memcpy(out + 8, name, len);
    return (int)size;
}

int32_t sceKernelGetdirentries(int32_t fd, char *out, int size, int32_t *base)
{
    assert(base);
    assert(size == DIRECTORY_BUFFER && (fd == 1 || fd == 2));
    if (reads[fd]++ || fixture == FIXTURE_EMPTY) return 0;
    if (fd == 2) return add_record(out, "Track.WAV", ENTRY_FILE);
    int bytes = add_record(out, ".", ENTRY_DIR);
    bytes += add_record(out + bytes, "Solo.mp3", ENTRY_UNKNOWN);
    bytes += add_record(out + bytes, "Album", ENTRY_UNKNOWN);
    bytes += add_record(out + bytes, "notes.txt", ENTRY_FILE);
    if (fixture == FIXTURE_BAD_LENGTH) out[4] = 0;
    if (fixture == FIXTURE_BAD_NAME) out[9] = 'x';
    return bytes;
}

int main(void)
{
    ApiTrack *tracks = NULL;
    assert(download_list_saved(&tracks) == 2);
    assert(!strcmp(tracks[0].path, KZ_MUSIC_DIR "/Album/Track.WAV"));
    assert(!strcmp(tracks[0].era, "Album"));
    assert(!strcmp(tracks[1].title, "Solo"));
    assert(closes[1] == 1 && closes[2] == 1 && closes[3] == 1);
    free(tracks);
    for (fixture = FIXTURE_EMPTY; fixture <= FIXTURE_BAD_NAME; fixture++) {
        memset(reads, 0, sizeof(reads));
        memset(closes, 0, sizeof(closes));
        int result = download_list_saved(&tracks);
        assert(result == (fixture == FIXTURE_EMPTY ? 0 : -1));
        assert(!tracks && closes[1] == 1);
    }
    return 0;
}
