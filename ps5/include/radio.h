#ifndef JUICEBOX_RADIO_H
#define JUICEBOX_RADIO_H

#include <stddef.h>
#include <stdint.h>

#define RADIO_STREAM_URL "https://juicewrldapi.com/juicewrld/radio/stream.mp3"
#define RADIO_LIVE_URL "https://juicewrldapi.com/juicewrld/radio/live/"

enum { RADIO_PREVIEW = 5 };                    /* Titel, die der Sender vorab nennt */
typedef struct {
    char title[256];
    char artist[128];
    char id[120], next_id[120];
    char next[256], next_title[256], album[128];
    char queue[RADIO_PREVIEW][192];      /* "Kuenstler - Titel", wie der Sender sie nennt */
    int queued, listeners;               /* listeners: 0 auch, wenn der Sender nichts sagt */
    double elapsed, duration;
    uint64_t sampled_at;
    int ad;
    int skip_yes, skip_needed;   /* laufende Abstimmung der Hoerer "Titel ueberspringen", sonst 0 */
    int status; /* 0: awaiting response, 1: live, 2: off air, -1: unavailable */
} RadioInfo;

int radio_parse(const char *json, size_t length, RadioInfo *info);
void radio_tick(int active, RadioInfo *out);
void radio_shutdown(void);


enum { RADIO_LIVE, RADIO_ALL, RADIO_UNRELEASED, RADIO_SESSIONS, RADIO_CHARTS,
       RADIO_STATIONS, RADIO_QUEUE = 3, RADIO_HISTORY = 15, RADIO_NO_REPEAT = 20 };
typedef struct {
    uint64_t key;
    int64_t played;
    char title[256], subtitle[192], cover[600];
} RadioHistory;
uint64_t radio_track_key(const char *identity);
void radio_history_load(void);
int radio_history_count(void);
const RadioHistory *radio_history_at(int index);
void radio_history_push(const RadioHistory *entry);
int radio_cover_key(const char *key);              /* Coverschluessel, die der Verlauf nach dem Neustart behaelt */
int radio_excluded(uint64_t key);
int radio_block(uint64_t key);

#endif