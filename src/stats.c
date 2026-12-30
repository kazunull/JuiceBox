/* Hoerstatistik (siehe stats.h). Zaehlt in der Hauptschleife, schreibt aus einer Kopie nebenher. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <ps5.h>
#ifdef KZ_PREVIEW
#include <windows.h>
#include <io.h>
#define fsync _commit
#else
#include <unistd.h>
#endif

#include "log.h"
#include "stats.h"

enum { PLAY_AFTER = 30, SAVE_EVERY = 60000000, STEP_MAX = 1000000 };      /* Sekunden, Mikrosekunden */
static const char magic[8] = "JBSTAT1";

typedef struct {
    char magic[8];
    uint32_t count, seconds, radio, plays;
    int32_t today;                                  /* Tag seit 1970, zu dem days[0] gehoert */
    uint32_t days[STATS_DAYS];
} Head;

static Head head;
static StatSong songs[STATS_SONGS];
static char file_path[200], current[sizeof(((ApiTrack *)0)->path)];
static int at = -1, dirty;                          /* at: laufender Titel */
static uint32_t heard;                              /* Sekunden im laufenden Titel */
static uint64_t last, part, saved;
static double at_pos;
static Head out_head;                               /* Kopie, die der Schreib-Thread auf die Platte bringt */
static StatSong out_songs[STATS_SONGS];
static volatile int saving, failed;

/* Tag nach der Uhr der Konsole, damit "heute" um Mitternacht wechselt. */
static int32_t day_now(void)
{
    time_t now = time(NULL);
    struct tm *t = localtime(&now);
    if (!t) return (int32_t)(now/86400);
    int y = t->tm_year+1900-(t->tm_mon < 2), m = (t->tm_mon+10)%12;
    return 365*y + y/4 - y/100 + y/400 + (153*m+2)/5 + t->tm_mday - 1 - 719468;
}

static void roll_days(void)
{
    const int32_t now = day_now(), step = now-head.today;
    if (!step) return;
    if (step > 0) {
        for (int i = STATS_DAYS-1; i >= 0; i--) head.days[i] = i >= step ? head.days[i-step] : 0;
    }                                               /* Uhr zurueckgestellt: Werte behalten */
    head.today = now;
}

static int read_file(const char *file, Head *h, StatSong *out)
{
    FILE *f = fopen(file, "rb");
    if (!f) return -1;
    int ok = fread(h, sizeof(*h), 1, f) == 1 && !memcmp(h->magic, magic, sizeof(magic)) && h->count <= STATS_SONGS &&
             fread(out, sizeof(*out), h->count, f) == h->count && fgetc(f) == EOF && !ferror(f);
    fclose(f);
    for (uint32_t i = 0; ok && i < h->count; i++)
        ok = *out[i].path && memchr(out[i].path, 0, sizeof(out[i].path)) && !strpbrk(out[i].path, "\r\n") &&
             memchr(out[i].title, 0, sizeof(out[i].title)) && memchr(out[i].era, 0, sizeof(out[i].era));
    return ok;
}

static int swap(const char *from, const char *to)
{
#ifdef KZ_PREVIEW
    return MoveFileExA(from, to, MOVEFILE_REPLACE_EXISTING) != 0;
#else
    return rename(from, to) == 0;
#endif
}

int stats_check(const char *file, uint32_t *seconds)
{
    Head h;
    StatSong *list = malloc(sizeof(songs));
    int ok = list && read_file(file, &h, list) == 1;
    if (ok) *seconds = h.seconds;
    free(list);
    return ok;
}

static int write_copy(void)
{
    char tmp[sizeof(file_path)+8];
    snprintf(tmp, sizeof(tmp), "%s.tmp", file_path);
    FILE *f = fopen(tmp, "wb");
    int ok = f && fwrite(&out_head, sizeof(out_head), 1, f) == 1 && fwrite(out_songs, sizeof(*out_songs), out_head.count, f) == out_head.count &&
             !fflush(f) && !fsync(fileno(f));
    if (f && fclose(f)) ok = 0;
    if (ok && swap(tmp, file_path)) return 1;
    remove(tmp);
    kz_log("[stats] nicht gespeichert");
    return 0;
}

static void *writer(void *unused)
{
    (void)unused;
    if (!write_copy()) __atomic_store_n(&failed, 1, __ATOMIC_RELEASE);
    __atomic_store_n(&saving, 0, __ATOMIC_RELEASE);
    return NULL;
}

static void wait_saved(void)
{
    while (__atomic_load_n(&saving, __ATOMIC_ACQUIRE)) {
#ifdef KZ_PREVIEW
        Sleep(1);
#else
        sceKernelUsleep(1000);
#endif
    }
    if (__atomic_exchange_n(&failed, 0, __ATOMIC_ACQ_REL)) dirty = 1;
}

static void copy_out(void)
{
    out_head = head;
    memcpy(out_songs, songs, head.count*sizeof(*songs));
    dirty = 0;
}

static void save_soon(uint64_t now)
{
    if (__atomic_load_n(&saving, __ATOMIC_ACQUIRE)) return;
    if (__atomic_exchange_n(&failed, 0, __ATOMIC_ACQ_REL)) dirty = 1;
    saved = now;
    if (!dirty) return;
    copy_out();
    saving = 1;
    if (kz_thread_start(NULL, writer, NULL, KZ_THREAD_STACK, 1)) { saving = 0; dirty = 1; }
}

int stats_load(const char *file)
{
    wait_saved();
    snprintf(file_path, sizeof(file_path), "%s", file);
    at = -1;
    *current = 0;
    dirty = 0;
    heard = 0;
    last = part = 0;
    int rc = read_file(file_path, &head, songs);
    if (rc != 1) {
        memset(&head, 0, sizeof(head));
        memcpy(head.magic, magic, sizeof(magic));
        head.today = day_now();
        if (!rc) {
            char aside[sizeof(file_path)+8];
            snprintf(aside, sizeof(aside), "%s.alt", file_path);
            kz_log("[stats] Datei nicht lesbar, beiseite gelegt: %d", swap(file_path, aside));
            return 0;
        }
    }
    return 1;
}

const char *stats_file(void) { return file_path; }

void stats_flush(void)
{
    wait_saved();
    if (!dirty || !*file_path) return;
    copy_out();
    if (!write_copy()) dirty = 1;
}

/* Laengste Hoerzeit zuerst. Ein Titel rueckt immer nur wenig vor, darum genuegt Tauschen. */
static void rise(void)
{
    while (at > 0 && songs[at].seconds > songs[at-1].seconds) {
        StatSong other = songs[at-1];
        songs[at-1] = songs[at];
        songs[at--] = other;
    }
}

static void find(const ApiTrack *track)
{
    if (!*track->path || strlen(track->path) >= sizeof(songs[0].path) || strpbrk(track->path, "\r\n")) return;
    for (uint32_t i = 0; i < head.count && at < 0; i++) if (!strcmp(songs[i].path, track->path)) at = (int)i;
    if (at < 0) {                                   /* voll: der am kuerzesten gehoerte macht Platz */
        at = head.count < STATS_SONGS ? (int)head.count++ : STATS_SONGS-1;
        memset(&songs[at], 0, sizeof(songs[at]));
        snprintf(songs[at].path, sizeof(songs[at].path), "%s", track->path);
    }
    snprintf(songs[at].title, sizeof(songs[at].title), "%s", track->title);
    snprintf(songs[at].era, sizeof(songs[at].era), "%s", track->era);
}

void stats_tick(const ApiTrack *track, int playing, int radio, double pos, uint64_t now)
{
    static int was_playing;
    uint64_t step = last && now > last ? now-last : 0;
    last = now;
    if (step > STEP_MAX) step = 0;                  /* Ruhemodus oder Haenger zaehlt nicht als gehoert */
    if (!playing) {
        if (was_playing || now-saved > SAVE_EVERY) save_soon(now);       /* bei Pause gleich, sonst jede Minute */
        was_playing = 0;
        return;
    }
    was_playing = 1;
    if (strcmp(current, track ? track->path : "")) {
        snprintf(current, sizeof(current), "%s", track ? track->path : "");
        heard = 0;
        at = -1;
        part = 0;                                   /* angebrochene Sekunde gehoert keinem der beiden */
    } else if (heard >= PLAY_AFTER && pos < 5 && pos+5 < at_pos) heard = 0;       /* Wiederholung: zaehlt neu */
    at_pos = pos;
    part += step;
    if (part < 1000000) return;
    part -= 1000000;
    if (at < 0 && track) find(track);
    roll_days();
    head.seconds++;
    head.days[0]++;
    if (radio) head.radio++;
    if (at >= 0) {
        songs[at].seconds++;
        if (++heard == PLAY_AFTER) { songs[at].plays++; head.plays++; }
        rise();
    }
    dirty = 1;
    if (now-saved > SAVE_EVERY) save_soon(now);
}

int stats_count(void) { return (int)head.count; }
const StatSong *stats_song(int rank) { return rank >= 0 && rank < (int)head.count ? &songs[rank] : NULL; }
uint32_t stats_seconds(void) { return head.seconds; }
uint32_t stats_radio_seconds(void) { return head.radio; }
uint32_t stats_plays(void) { return head.plays; }

uint32_t stats_day(int ago)
{
    roll_days();
    return ago >= 0 && ago < STATS_DAYS ? head.days[ago] : 0;
}

int stats_eras(StatSong *out, int cap)
{
    int n = 0;
    for (uint32_t i = 0; i < head.count; i++) {
        int k = 0;
        if (!*songs[i].era) continue;
        while (k < n && strcmp(out[k].title, songs[i].era)) k++;
        if (k == cap) continue;
        if (k == n) { out[n] = (StatSong){0}; snprintf(out[n++].title, sizeof(out[0].title), "%s", songs[i].era); }
        out[k].seconds += songs[i].seconds;
        out[k].plays += songs[i].plays;
    }
    for (int i = 1; i < n; i++)
        for (int k = i; k > 0 && out[k].seconds > out[k-1].seconds; k--) { StatSong t = out[k]; out[k] = out[k-1]; out[k-1] = t; }
    return n;
}
