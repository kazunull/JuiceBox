#include <stdio.h>
#include "music_api.h"
#include <pthread.h>
#include <ps5.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "json_scan.h"
#include "log.h"
#include "net.h"
#include "radio.h"

static pthread_mutex_t s_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_t s_thread;
static int s_started;
static int s_done;
static time_t s_poll_after, s_last_good;
static RadioInfo s_info;

static int js_count(const char *object, const char *end, const char *name)
{
    const char *p = object ? js_field(object, end, name) : NULL;
    return p && *p >= '0' && *p <= '9' ? (int)strtol(p, NULL, 10) : 0;
}

int radio_parse(const char *json, size_t length, RadioInfo *info)
{
    const char *end = json + length;
    const char *root = js_ws(json, end);
    const char *live = js_field(root, end, "is_live");
    memset(info, 0, sizeof(*info));
    if (!live) return -1;
    if (end - live >= 4 && !strncmp(live, "true", 4)) info->status = 1;
    else if (end - live >= 5 && !strncmp(live, "false", 5)) info->status = 2;
    else return -1;

    const char *current = js_field(root, end, "now_playing");
    const char *next = js_field(root, end, "up_next");
    if (current) {
        const char *ad = js_field(current, end, "is_ad");
        if (!ad) ad = js_field(root, end, "is_ad");
        char kind[40] = "";
        const char *type = js_field(current, end, "type");
        if (type) js_string(type, end, kind, sizeof(kind));
        info->ad = (ad && end-ad >= 4 && !strncmp(ad,"true",4)) ||
            !strcmp(kind,"ad") || !strcmp(kind,"advertisement") || !strcmp(kind,"commercial");
        const char *id = js_field(current, end, "id");
        if (id) js_string(id, end, info->id, sizeof(info->id));
        const char *title = js_field(current, end, "title");
        const char *album = js_field(current, end, "album");
        if (album) js_string(album, end, info->album, sizeof(info->album));
        const char *artist = js_field(current, end, "artist");
        const char *elapsed = js_field(current, end, "elapsed_ms");
        const char *duration = js_field(current, end, "duration_ms");
        if (title) js_string(title, end, info->title, sizeof(info->title));
        if (!strcmp(info->title, "Advertisement") || !strcmp(info->title, "Werbung") ||
            !strncmp(info->title, "[AD] ", 5)) info->ad = 1;
        if (artist) js_string(artist, end, info->artist, sizeof(info->artist));
        if (elapsed && duration && *elapsed >= '0' && *elapsed <= '9' &&
            *duration >= '0' && *duration <= '9') {
            long total = strtol(duration, NULL, 10);
            long position = strtol(elapsed, NULL, 10);
            if (total > 0 && position >= 0) {
                info->duration = total / 1000.0;
                info->elapsed = position / 1000.0;
                /* Der Server liefert, wie alt seine Zeitangabe schon ist. */
                const char *stale = js_field(root, end, "stale_seconds");
                if (stale && *stale >= '0' && *stale <= '9') {
                    double age = strtod(stale, NULL);
                    if (age > 0 && age < 30) info->elapsed += age;
                    if (position <= total && info->elapsed > info->duration) info->elapsed = info->duration;
                    /* position > total: Ansage nach dem Titel, die Zeit laeuft weiter (radio_sync). */
                }
            }
        }
    }
    char text[96] = "";
    const char *state = js_field(root, end, "state");
    if (state && js_string(state, end, text, sizeof(text))) info->talking = !strcmp(text, "dj_talking");
    const char *dj = js_field(root, end, "dj_line");           /* "On · every 3-4 songs · ~2 until DJ" */
    if (dj && js_string(dj, end, text, sizeof(text))) {
        const char *about = strchr(text, '~');
        char *rest;
        const long songs = about ? strtol(about+1, &rest, 10) : 0;
        if (songs > 0 && songs < 100 && !strncmp(rest, " until DJ", 9)) info->dj_in = (int)songs;
    }
    /* Auf der Seite des Senders stimmen Hoerer ueber Ueberspringen und Wuensche ab. */
    const char *vote = js_field(root, end, "vote");
    const char *active = vote ? js_field(vote, end, "active") : NULL;
    const char *kind = vote ? js_field(vote, end, "kind") : NULL;
    if (active && end - active >= 4 && !strncmp(active, "true", 4) && kind && js_string(kind, end, text, sizeof(text)))
        info->vote = !strcmp(text, "skip") ? VOTE_SKIP : !strcmp(text, "queue") ? VOTE_QUEUE : VOTE_NONE;
    if (info->vote) {
        info->vote_yes = js_count(vote, end, "yes");
        info->vote_no = js_count(vote, end, "no");
        info->vote_left = js_count(vote, end, "seconds_left");
        info->vote_needed = js_count(vote, end, "votes_needed");
        if (!info->vote_needed) info->vote_needed = 1;
        const char *wish = js_field(vote, end, "track");
        if (wish) js_text(wish, end, info->vote_track, sizeof(info->vote_track));
    }
    const char *total = js_field(root, end, "total_listeners");
    if (total && *total >= '1' && *total <= '9') info->listeners = (int)strtol(total, NULL, 10);
    const char *list = js_field(root, end, "queue_preview");
    if (list && *list == '[')
        for (const char *p = js_list_first(list, end); p && *p == '"' && info->queued < RADIO_PREVIEW; p = js_list_next(p, end))
            if (js_text(p, end, info->queue[info->queued], sizeof(info->queue[0]))) info->queued++;
    if (next) {
        const char *id = js_field(next, end, "id");
        if (id) js_string(id, end, info->next_id, sizeof(info->next_id));
        const char *next_title = js_field(next, end, "title");
        if (next_title) js_string(next_title, end, info->next_title, sizeof(info->next_title));
        const char *display = js_field(next, end, "display");
        if (display) js_string(display, end, info->next, sizeof(info->next));
    }
    return 0;
}

static void *poll_station(void *arg)
{
    (void)arg;
    RadioInfo info = {0};
    char *json = NULL;
    size_t length = 0;
    uint64_t start = sceKernelGetProcessTime();
    int rc = net_get(RADIO_LIVE_URL, &json, &length, 64 * 1024);
    if (rc < 0 || radio_parse(json, length, &info) < 0) {
        info.status = -1;
        kz_log("[radio] metadata unavailable (rc=%d)", rc);
    }
    info.sampled_at = start + (sceKernelGetProcessTime()-start)/2;
    free(json);
    pthread_mutex_lock(&s_lock);
    /* Retain the last good title across brief HTTP outages. */
    time_t now = time(NULL);
    if (info.status == 1 && !info.title[0] && !info.ad) info.status = -1;
    if (info.status == 1) s_last_good = now;
    if (info.status != -1 || s_info.status != 1 || now - s_last_good >= 45)
        s_info = info;
    else {
        s_info.ad = 0;
        /* Keep the original timestamp while the decoder clock advances. */
    }
    s_done = 1;
    pthread_mutex_unlock(&s_lock);
    return NULL;
}

/* active: 1 = alle 2 s fragen, 2 = nur alle 15 s, fuer die Zuhoererzahl auf der Startseite. */
void radio_tick(int active, RadioInfo *out)
{
    pthread_mutex_lock(&s_lock);
    *out = s_info;
    int done = s_done;
    s_done = 0;
    pthread_mutex_unlock(&s_lock);

    if (done) {
        pthread_join(s_thread, NULL);
        s_started = 0;
    }

    time_t now = time(NULL);
    if (active == 1 && s_poll_after > now + 2) s_poll_after = now;
    if (active && !s_started && now >= s_poll_after) {
        s_started = kz_thread_start(&s_thread, poll_station, NULL, KZ_THREAD_STACK, 0) == 0;
        s_poll_after = now + (active == 2 ? 15 : 2);
        if (!s_started) kz_log("[radio] metadata thread could not start");
    }
}

void radio_shutdown(void)
{
    if (s_started) pthread_join(s_thread, NULL);
}

/* Private data file. A failed write leaves the previous file available. */
#define RADIO_STATE_FILE JB_DATA_DIR "/radio-v1.dat"
typedef struct {
    uint32_t version, count, blocked_count;
    RadioHistory history[RADIO_HISTORY];
    uint64_t rotation[RADIO_NO_REPEAT], blocked[API_MAX_TRACKS];
} RadioSaved;
static RadioSaved radio_saved = {.version = 2};

uint64_t radio_track_key(const char *identity)
{
    uint64_t key = 14695981039346656037ULL;
    for (; *identity; identity++) key = (key^(unsigned char)*identity)*1099511628211ULL;
    return key ? key : 1;
}

int radio_cover_key(const char *key)
{
    return !strncmp(key, "@radio:", 7) || !strncmp(key, "@id:", 4) || music_track_path(key);
}

void radio_history_load(void)
{
#ifndef KZ_PREVIEW
    FILE *file = fopen(RADIO_STATE_FILE, "rb");
    if (!file) return;
    uint32_t header[3];
    int ok = fread(header, sizeof(header), 1, file) == 1;
    unsigned capacity = ok && header[0] == 1 ? 5 : RADIO_HISTORY;
    if (ok && (header[0] == 1 || header[0] == 2) &&
        header[1] <= capacity && header[2] <= API_MAX_TRACKS &&
        fseek(file, (long)offsetof(RadioSaved, history), SEEK_SET) == 0 &&
        fread(radio_saved.history, sizeof(RadioHistory), capacity, file) == capacity &&
        fread(radio_saved.rotation, sizeof(radio_saved.rotation), 1, file) == 1 &&
        fread(radio_saved.blocked, sizeof(radio_saved.blocked), 1, file) == 1) {
        radio_saved.count = header[1];
        radio_saved.blocked_count = header[2];
    } else {
        memset(&radio_saved, 0, sizeof(radio_saved));
    }
    radio_saved.version = 2;
    fclose(file);
    for (unsigned i = 0; i < radio_saved.count; i++) {
        RadioHistory *entry = &radio_saved.history[i];
        entry->title[sizeof(entry->title)-1] = 0;
        entry->subtitle[sizeof(entry->subtitle)-1] = 0;
        entry->cover[sizeof(entry->cover)-1] = 0;
        /* Cover keys in history are interpreted by the normal cover loader. */
        if (!radio_cover_key(entry->cover)) entry->cover[0] = 0;
    }
#endif
}

static int radio_history_save(void)
{
#ifdef KZ_PREVIEW
    return 1;
#else
    const char *tmp = RADIO_STATE_FILE ".tmp";
    FILE *file = fopen(tmp, "wb");
    if (!file) return 0;
    int ok = fwrite(&radio_saved, sizeof(radio_saved), 1, file) == 1;
    if (fclose(file)) ok = 0;
    if (ok && rename(tmp, RADIO_STATE_FILE) == 0) return 1;
    remove(tmp);
    return 0;
#endif
}

int radio_history_count(void) { return (int)radio_saved.count; }

const RadioHistory *radio_history_at(int index)
{
    return index >= 0 && index < radio_history_count() ? &radio_saved.history[index] : NULL;
}

void radio_history_push(const RadioHistory *entry)
{
    memmove(radio_saved.history+1, radio_saved.history,
            (RADIO_HISTORY-1)*sizeof(*entry));
    radio_saved.history[0] = *entry;
    if (radio_saved.count < RADIO_HISTORY) radio_saved.count++;
    memmove(radio_saved.rotation+1, radio_saved.rotation, (RADIO_NO_REPEAT-1)*sizeof(uint64_t));
    radio_saved.rotation[0] = entry->key;
    if (!radio_history_save()) kz_log("[radio] history write failed");
}

int radio_excluded(uint64_t key)
{
    for (int i = 0; i < RADIO_NO_REPEAT; i++)
        if (radio_saved.rotation[i] == key) return 1;
    for (unsigned i = 0; i < radio_saved.blocked_count; i++)
        if (radio_saved.blocked[i] == key) return 1;
    return 0;
}

int radio_block(uint64_t key)
{
    for (unsigned i = 0; i < radio_saved.blocked_count; i++)
        if (radio_saved.blocked[i] == key) return 1;
    if (radio_saved.blocked_count == API_MAX_TRACKS) return 0;
    radio_saved.blocked[radio_saved.blocked_count++] = key;
    if (radio_history_save()) return 1;
    radio_saved.blocked_count--;
    return 0;
}
