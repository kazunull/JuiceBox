#ifndef JUICEBOX_STATS_H
#define JUICEBOX_STATS_H
#include <stdint.h>
#include "api.h"

/* Eigene Hoerstatistik. Liegt nur auf der Konsole und wird nirgends hingeschickt. */
enum { STATS_SONGS = 1024, STATS_DAYS = 7 };
typedef struct {
    char path[256], title[120], era[40];
    uint32_t seconds, plays;
} StatSong;

int  stats_load(const char *file);                  /* 0: Datei war kaputt und liegt jetzt als .alt daneben */
int  stats_check(const char *file, uint32_t *seconds);     /* 1: lesbar; seconds: gehoerte Zeit darin */
void stats_tick(const ApiTrack *track, int playing, int radio, double pos, uint64_t now);      /* jede Runde der Hauptschleife */
void stats_flush(void);                             /* sofort schreiben und darauf warten */
const char *stats_file(void);
int  stats_count(void);
const StatSong *stats_song(int rank);               /* 0 = am laengsten gehoert */
int  stats_eras(StatSong *out, int cap);            /* title = Aera, plays und seconds zusammengezaehlt */
uint32_t stats_seconds(void), stats_radio_seconds(void), stats_plays(void);
uint32_t stats_day(int ago);                        /* Sekunden, 0 = heute */
#endif
