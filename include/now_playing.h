#ifndef JUICEBOX_NOW_PLAYING_H
#define JUICEBOX_NOW_PLAYING_H
#include <stddef.h>
#include "api.h"
#include "ui.h"

enum { NP_LIMIT=600, NP_WORDS=8192, NP_MINI=9, NP_COVER=10, NP_HEART, NP_CLOSE, NP_SEEK };
typedef struct {
    int start;
    unsigned short from, to; /* UTF-8 byte range within the original line */
} NpWord;
typedef struct {
    int start, end;
    unsigned short word, words;
    char text[384];
} NpLine;
typedef struct {
    const NpLine *lines;
    const NpWord *words;
    unsigned serial;
    int count, synced, loading;
} NpLyrics;

void lyrics_prefetch(const ApiTrack *track, const ApiTrack *next);
NpLyrics lyrics_overlay(const ApiTrack *track);
int lyrics_at(const NpLine *lines, int n, double position, int *anchor);

typedef struct {
    uint64_t opened, closing, manual_until, now;
    int focus, still, scroll, paused, liked, active, anchor, jumped, radio, toast;
    double position;
    unsigned cover_id;
    const UiTexture *cover;
    const char *title;
    char subtitle[320];
    NpLyrics lyrics;
} NowPlaying;

void np_begin(const NowPlaying *view);
void np_draw(const NowPlaying *view);
size_t np_texture_bytes(void);
#endif
