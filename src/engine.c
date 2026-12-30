/*
 * engine.c - Warteschlange und Befehle um player.c (siehe engine.h).
 *
 * Die Warteschlange speichert nur Pfade (in einem Block, ~0,5 MB fuer
 * ~6200 Tracks), damit das Modul im Shell-Prozess wenig Speicher braucht.
 * Titel kennt nur die App; sie ordnet sie ueber den Index zu.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <sys/stat.h>
#include <ps5.h>

#include "engine.h"
#ifndef KZ_BGM_MODULE
#include "party.h"
#endif
#include "player.h"
#include "music_api.h"
#include "log.h"
#include "radio.h"

char g_kz_dir[96]           = KZ_DIR_DEFAULT;
char g_kz_queue_file[128]   = KZ_DIR_DEFAULT "/queue.txt";
char g_kz_cmd_file[128]     = KZ_DIR_DEFAULT "/cmd.txt";
char g_kz_status_file[128]  = KZ_DIR_DEFAULT "/status.txt";
char g_kz_handle_file[128]  = KZ_DIR_DEFAULT "/bgm_handle.txt";
char g_kz_bgm_log[128]      = "/data/testlogs/bgm.log";

#ifndef KZ_SHARED_USER_DIR
#define KZ_SHARED_USER_DIR "/user/data/kazumusic"
#endif

const char *const kz_shared_dirs[] = {
    KZ_SHARED_USER_DIR, KZ_DIR_DEFAULT, "/system_data/kazumusic", NULL
};

void kz_set_dir(const char *dir)
{
    snprintf(g_kz_dir, sizeof(g_kz_dir), "%s", dir);
    snprintf(g_kz_queue_file, sizeof(g_kz_queue_file), "%s/queue.txt", dir);
    snprintf(g_kz_cmd_file, sizeof(g_kz_cmd_file), "%s/cmd.txt", dir);
    snprintf(g_kz_status_file, sizeof(g_kz_status_file), "%s/status.txt", dir);
    snprintf(g_kz_handle_file, sizeof(g_kz_handle_file), "%s/bgm_handle.txt", dir);
    snprintf(g_kz_bgm_log, sizeof(g_kz_bgm_log), "%s", "/data/testlogs/bgm.log");
}

void kz_make_public(const char *path, int is_dir)
{
    chmod(path, is_dir ? 0777 : 0666);
}

static char  *s_blob = NULL;     /* alle Pfade, NUL-getrennt */
static int   *s_off = NULL;      /* Offset je Eintrag */
static int    s_count = 0;
static unsigned s_qhash = 0;
static int    s_index = -1;
static int    s_shuffle = 0;
static int    s_repeat = 0;

static int    s_radio, s_clip_active, s_auto_dj;
static uint64_t s_radio_retry;
static int    s_radio_down;            /* Fehlversuche seit dem letzten Ton */
static int    s_hold, s_wait, s_dj_pos;
#ifdef KZ_BGM_MODULE
static uint64_t s_wait_at, s_dj_end;
#endif
static unsigned s_rand = 12345;

unsigned engine_hash(const void *data, unsigned len, unsigned h)
{
    const unsigned char *p = data;
    if (!h) h = 2166136261u;
    for (unsigned i = 0; i < len; i++) { h ^= p[i]; h *= 16777619u; }
    return h;
}

static unsigned next_rand(void)
{
    s_rand = s_rand * 1103515245u + 12345u;
    return (s_rand >> 8) & 0xFFFFFF;
}

static const char *path_at(int i)
{
    return (i >= 0 && i < s_count) ? s_blob + s_off[i] : NULL;
}

#ifndef KZ_BGM_MODULE
/* App-only album selection. Commit only after the entire queue is valid. */
int engine_album_queue(const ApiTrack *tracks, int n, unsigned *hash)
{
    if (!tracks || !hash || n < 1 || n > API_MAX_TRACKS) return 0;
    int *off = malloc((size_t)n * sizeof(*off));
    char *buf = malloc((size_t)n * sizeof(tracks->path));
    if (!buf || !off) {
        free(buf);
        free(off);
        kz_log("[999] album allocation failed");
        return 0;
    }
    unsigned h = 0;
    int used = 0;
    for (int i = 0; i < n; i++) {
        const char *path = tracks[i].path;
        if (!memchr(path, 0, sizeof(tracks->path)) || !music_track_path(path)) {
            free(buf);
            free(off);
            kz_log("[999] invalid album track");
            return 0;
        }
        unsigned len = (unsigned)strlen(path);
        off[i] = used;
        memcpy(buf+used, path, len+1);
        used += len+1;
        h = engine_hash("\n", 1, engine_hash(path, len, h));
    }
    free(s_blob);
    free(s_off);
    s_blob = buf;
    s_off = off;
    s_count = n;
    s_index = -1;
    *hash = s_qhash = h;
    return 1;
}
#endif

/* queue.txt laden. Laeuft gerade ein Track, wird er in der neuen Liste wiedergefunden. */
static void load_queue(void)
{
    FILE *f = fopen(KZ_QUEUE_FILE, "rb");
    if (!f) { kz_log("[engine] queue.txt fehlt"); return; }
    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (sz <= 0) { fclose(f); return; }

    char *buf = malloc((size_t)sz + 1);
    if (!buf) { fclose(f); return; }
    size_t rd = fread(buf, 1, (size_t)sz, f);
    fclose(f);
    buf[rd] = '\0';

    int n = 0;
    unsigned hash = 0;
    if (sscanf(buf, "KZQ1 %d %u", &n, &hash) != 2 || n <= 0) { free(buf); kz_log("[engine] queue.txt ungueltig"); return; }
    if (hash == s_qhash && n == s_count) { free(buf); return; } /* unveraendert */

    int *off = malloc(sizeof(int) * (size_t)n);
    if (!off) { free(buf); return; }

    /* Zeilen in-place in NUL-getrennte Eintraege umwandeln (Kopfzeile ueberspringen) */
    char *end = buf + rd;
    char *p = strchr(buf, '\n');
    int count = 0;
    if (p) p++;
    while (p && p < end && count < n) {
        char *e = memchr(p, '\n', (size_t)(end - p));
        if (e) *e = '\0';
        size_t l = strlen(p);
        if (l && p[l - 1] == '\r') p[--l] = '\0';
        if (l) off[count++] = (int)(p - buf);
        p = e ? e + 1 : NULL;
    }

    char cur[sizeof(((Player *)0)->current_path)];
    player_get_path(cur, sizeof(cur));

    free(s_blob);
    free(s_off);
    s_blob = buf;
    s_off = off;
    s_count = count;
    s_qhash = hash;

    s_index = -1;
    if (cur[0])
        for (int i = 0; i < s_count; i++)
            if (strcmp(path_at(i), cur) == 0) { s_index = i; break; }
    kz_log("[engine] Warteschlange: %d Tracks (aktuell %d)", s_count, s_index);
}

static void play_index(int i)
{
    const char *p = path_at(i);
    if (!p) return;
    s_radio = s_auto_dj = s_wait = 0;
    s_clip_active = 0;
    s_index = i;
    kz_log("[engine] play index=%d", i);
    player_set_meta("", i);
    player_play(p);
}

static int step_index(int dir)
{
    if (s_count <= 0) return -1;
    if (s_shuffle && s_count > 1) {
        int r;
        do { r = (int)(next_rand() % (unsigned)s_count); } while (r == s_index);
        return r;
    }
    int base = s_index >= 0 ? s_index : 0;
    return (base + dir + s_count) % s_count;
}

void engine_init(int user_id)
{
    s_clip_active = s_radio = s_auto_dj = 0;
    s_radio_retry = 0;
    s_rand = (unsigned)time(NULL);
    player_init(user_id);
}

void engine_shutdown(void)
{
    player_shutdown();
    free(s_blob);
    free(s_off);
    s_blob = NULL;
    s_off = NULL;
    s_count = 0;
}

/* Pfade sind laenger als eine Befehlszeile, darum gehen sie zeilenweise ueber Dateien. */
int engine_path_line(const char *name, int line, char *out, int size)
{
    char file[128], text[sizeof(((Player *)0)->current_path)+2];
    int ok = 0;
    snprintf(file, sizeof(file), "%s/%s", KZ_DIR, name);
    FILE *f = fopen(file, "rb");
    if (!f) return 0;
    for (int i = 0; i <= line; i++) ok = fgets(text, sizeof(text), f) != NULL;
    fclose(f);
    if (!ok) return 0;
    text[strcspn(text, "\r\n")] = '\0';
    return *text && snprintf(out, (size_t)size, "%s", text) < size;
}

/* App-only playback outside the queue. Never replace its index or options. */
static int clip_state;
int engine_clip_state(void) { return clip_state; }

void engine_clip_stop(void)
{
    if (clip_state != CLIP_IDLE) {
        player_stop();
        s_clip_active = 0;
    }
    clip_state = CLIP_IDLE;
}

void engine_clip(const char *path, unsigned seconds)
{
    engine_clip_stop();
    if (!music_track_path(path) || (seconds != 1 && seconds != 3)) {
        clip_state = CLIP_FAILED;
        return;
    }
    s_radio = s_auto_dj = s_wait = 0;
    s_clip_active = 1;
    clip_state = CLIP_PLAYING;
    player_play_clip(path, seconds);
}

#ifdef KZ_BGM_MODULE
static void clip_from_file(unsigned seconds)
{
    char path[sizeof(((Player *)0)->current_path)];
    if (!engine_path_line("clip.txt", 0, path, sizeof(path))) path[0] = '\0';
    engine_clip(path, seconds);
}

/* Auto-DJ ohne die App (Spiel laeuft): die Liste steht in dj.txt. */
static int dj_play(int pos)
{
    char path[sizeof(((Player *)0)->current_path)];
    s_dj_end = 0;
    if (!engine_path_line("dj.txt", pos, path, sizeof(path)) || !engine_radio_track(path, "")) {
        kz_log("[radio] auto-dj list ends at %d", pos);
        s_auto_dj = 0;
        return 0;
    }
    s_dj_pos = pos;
    return 1;
}
#endif

int engine_radio_track(const char *path, const char *title)
{
    if (!music_track_path(path)) return 0;
    if (s_wait) player_keep_tail();
    s_clip_active = s_radio = s_wait = 0;
    s_auto_dj = 1;
    player_set_meta(title, -1);
    player_play(path);
    return 1;
}

int engine_radio_active(void) { return s_auto_dj; }

void engine_command(const char *cmd)
{
    char word[16] = "";
    double arg = 0;
    int have = sscanf(cmd, "%15s %lf", word, &arg);
    if (have < 1) return;

    if (!strcmp(word, "admute")) {
        if (s_radio && have == 2) player_radio_mute(arg > 0);
        return;
    }
#ifdef KZ_BGM_MODULE
    if (!strcmp(word, "clip") && have == 2) { clip_from_file((unsigned)arg); return; }
    if (!strcmp(word, "clipstop")) { engine_clip_stop(); return; }
    if (!strcmp(word, "dj")) { dj_play(0); return; }
    if (!strcmp(word, "hold") && have == 2) { s_hold = arg != 0; return; }
    /* Schnellmenue bei laufendem Auto-DJ */
    if (s_auto_dj && !strcmp(word, "next")) { if (!dj_play(s_dj_pos + 1)) player_stop(); return; }
    if (s_auto_dj && !strcmp(word, "prev")) { player_seek(0.0); return; }
#endif
    if (!strcmp(word, "radio")) {
        s_clip_active = s_auto_dj = s_wait = 0;
        s_radio = 1;
        s_radio_retry = 0;
        s_radio_down = 0;
        s_index = -1;
        player_set_meta("999 FM", -1);
        player_play(RADIO_STREAM_URL);
        kz_log("[radio] tune in");
    } else if (!strcmp(word, "stop") || (s_radio && !strcmp(word, "toggle"))) {
        s_clip_active = s_radio = s_auto_dj = s_wait = 0;
        player_stop();
    } else if (s_radio && (!strcmp(word, "next") || !strcmp(word, "prev") ||
                           !strcmp(word, "seek") || !strcmp(word, "pause") ||
                           !strcmp(word, "resume"))) {
        return;
    } else if (!strcmp(word, "play")) {

        play_index(have > 1 ? (int)arg : (s_index >= 0 ? s_index : 0));
    } else if (!strcmp(word, "toggle")) {
        PlayerState st = player_get_state();
        if (st == PLAYER_PLAYING) player_pause();
        else if (st == PLAYER_PAUSED) player_resume();
        else play_index(s_index >= 0 ? s_index : 0);
    } else if (!strcmp(word, "pause")) {
        player_pause();
    } else if (!strcmp(word, "resume")) {
        player_resume();
    } else if (!strcmp(word, "next")) {

        play_index(step_index(+1));
    } else if (!strcmp(word, "prev")) {
        double pos = 0, dur = 0;
        player_get_progress(&pos, &dur);
        if (s_index >= 0 && pos > 3.0 && player_get_state() != PLAYER_STOPPED) player_seek(0.0);
        else play_index(step_index(-1));
    } else if (!strcmp(word, "seek") && have > 1) {
        player_seek(arg);
    } else if (!strcmp(word, "volume") && have > 1) {
        player_set_volume((int)arg);
    } else if (!strcmp(word, "fade") && have > 1) {
#ifndef KZ_BGM_MODULE                            /* der Ring des Companions fasst nur 0,4 s */
        player_set_fade((int)arg);
#endif
    } else if (!strcmp(word, "shuffle") && have > 1) {
        s_shuffle = arg != 0;
    } else if (!strcmp(word, "repeat") && have > 1) {
        s_repeat = arg != 0;
    } else if (!strcmp(word, "focus") && have > 1) {
        /* Der Ton laeuft im Hintergrund unveraendert weiter. */
    } else if (!strcmp(word, "queue")) {
        load_queue();
    } else {
        kz_log("[engine] unbekannter Befehl: %s", cmd);
    }
}

void engine_tick(void)
{
    /* Ein anderer Befehl (z. B. aus dem Schnellmenue) hat den Ausschnitt verdraengt. */
    if (!s_clip_active && clip_state == CLIP_PLAYING) clip_state = CLIP_FAILED;
    if (s_clip_active) {
        if (player_get_state() == PLAYER_STOPPED) {
            int done = player_take_finished();
            if (clip_state == CLIP_PLAYING)
                clip_state = done ? CLIP_DONE : CLIP_FAILED;
            player_take_failed();
            s_clip_active = 0;
        }
        return;
    }
    if (s_radio) {
        int finished = player_take_finished();
        int failed = player_take_failed();
        uint64_t now = sceKernelGetProcessTime();
        if (finished || failed) {
            s_radio_retry = now + (750000u << (s_radio_down < 4 ? s_radio_down : 4));      /* 0,75 bis 12 s */
            s_radio_down++;
            kz_log("[radio] stream ended, reconnect scheduled");
        } else if (s_radio_down) {                 /* erst hoerbarer Ton zaehlt als wieder da */
            double pos = 0, dur = 0;
            player_get_progress(&pos, &dur);
            if (pos > 0 && player_get_state() == PLAYER_PLAYING) s_radio_down = 0;
        }
        if (s_radio_retry && now >= s_radio_retry) {
            s_radio_retry = 0;
            player_play(RADIO_STREAM_URL);
        }
        return;
    }
    if (s_auto_dj) {                       /* den naechsten Titel waehlt die App */
#ifdef KZ_BGM_MODULE
        player_take_finished();                 /* s_wait gehoert hier der Party-Abstimmung */
#else
        if (player_take_finished()) s_wait = 1;
#endif
        player_take_failed();
#ifdef KZ_BGM_MODULE
        /* Ist die App offen, startet sie den naechsten Titel; sonst nach kurzer Pause selbst. */
        if (player_get_state() != PLAYER_STOPPED) s_dj_end = 0;
        else if (!s_dj_end) s_dj_end = sceKernelGetProcessTime();
        else if (sceKernelGetProcessTime() - s_dj_end > 1500000) dj_play(s_dj_pos + 1);
#endif
        return;
    }
#ifdef KZ_BGM_MODULE
    /* Die App ist waehrend der Party verschwunden: normal weiterspielen. */
    if (s_wait && sceKernelGetProcessTime() - s_wait_at > 2000000) {
        s_hold = 0;
        play_index(s_wait - 1);
    }
#endif
    if (player_take_finished()) {

        int next = s_repeat && s_index >= 0 ? s_index : step_index(+1);
#ifndef KZ_BGM_MODULE
        const char *path = NULL;
        int choice = party_next(next, &path);
        if (choice >= 0 && choice < s_count && path && !strcmp(path_at(choice), path))
            next = choice;
#else
        if (s_hold && next >= 0) {
            s_wait = 1 + next;
            s_wait_at = sceKernelGetProcessTime();
            return;
        }
#endif
        player_keep_tail();
        play_index(next);
    }
    if (player_take_failed())
        kz_log("[engine] playback interrupted, keeping index=%d", s_index);
}

void engine_get_status(EngineStatus *st)
{
    memset(st, 0, sizeof(*st));
    st->version = ENGINE_VERSION;
    st->alive = (long long)time(NULL);
    st->state = (int)player_get_state();
    st->index = s_clip_active || s_auto_dj ? -1 : s_index;
    st->count = s_count;
    st->qhash = s_qhash;
    player_get_progress(&st->pos, &st->dur);
    st->volume = player_get_volume();
    st->shuffle = s_shuffle;
    st->repeat = s_repeat;
    st->radio = s_radio;
    st->clip = clip_state;
    st->dj = s_auto_dj ? 1 + s_dj_pos : 0;
    st->hold = s_hold;
    st->wait = s_wait;
    st->buffering = player_is_buffering();
    st->lag_ms = player_lag_ms();
    player_get_status(st->msg, sizeof(st->msg));
    /* Sender weg: ein ruhiger Zustand statt des Wechsels zwischen aus und verbinden je Versuch. */
    if (s_radio && s_radio_down && strcmp(st->msg, "@noaudio")) {
        st->state = PLAYER_PLAYING;
        st->buffering = 1;
        snprintf(st->msg, sizeof(st->msg), "@failed");
    }
    st->port = player_get_port();
    snprintf(st->phase, sizeof(st->phase), "bereit");
}

/* ------------------------------------------------------------------ */
/* Statusdatei                                                         */
/* ------------------------------------------------------------------ */

int engine_write_status_file(const EngineStatus *st)
{
    char tmp[128];
    snprintf(tmp, sizeof(tmp), "%s.tmp", KZ_STATUS_FILE);
    FILE *f = fopen(tmp, "wb");
    if (!f) return -1;
    fprintf(f, "v=%d\nseq=%u\nalive=%lld\nstate=%d\nindex=%d\ncount=%d\nqhash=%u\n"
               "pos=%.2f\ndur=%.2f\nvol=%d\nshuffle=%d\nrepeat=%d\nbuf=%d\nphase=%s\nport=%d\nmsg=%s\n",
            st->version, st->seq_done, st->alive, st->state, st->index, st->count, st->qhash,
            st->pos, st->dur, st->volume, st->shuffle, st->repeat, st->buffering, st->phase, st->port, st->msg);
    fprintf(f, "lag=%d\nradio=%d\nclip=%d\ndj=%d\nhold=%d\nwait=%d\n", st->lag_ms, st->radio, st->clip,
            st->dj, st->hold, st->wait);
    int failed = ferror(f);
    if (fclose(f) != 0 || failed) { remove(tmp); return -1; }
    kz_make_public(tmp, 0);
    return rename(tmp, KZ_STATUS_FILE) == 0 ? 0 : -1;
}

int engine_read_status_at(const char *dir, EngineStatus *st)
{
    char path[128];
    if (snprintf(path, sizeof(path), "%s/status.txt", dir) >= (int)sizeof(path)) return -1;
    char buf[1024];
    FILE *f = fopen(path, "rb");
    if (!f) return -1;
    size_t n = fread(buf, 1, sizeof(buf) - 1, f);
    fclose(f);
    buf[n] = '\0';

    memset(st, 0, sizeof(*st));
    st->index = -1;
    st->port = -1;
    int fields = 0;
    for (char *line = buf; line && *line; ) {
        char *nl = strchr(line, '\n');
        if (nl) *nl = '\0';
        char *eq = strchr(line, '=');
        if (eq) {
            *eq = '\0';
            const char *k = line, *v = eq + 1;
            fields++;
            if      (!strcmp(k, "v"))       st->version = atoi(v);
            else if (!strcmp(k, "seq"))     st->seq_done = (unsigned)strtoul(v, NULL, 10);
            else if (!strcmp(k, "alive"))   st->alive = strtoll(v, NULL, 10);
            else if (!strcmp(k, "state"))   st->state = atoi(v);
            else if (!strcmp(k, "index"))   st->index = atoi(v);
            else if (!strcmp(k, "count"))   st->count = atoi(v);
            else if (!strcmp(k, "qhash"))   st->qhash = (unsigned)strtoul(v, NULL, 10);
            else if (!strcmp(k, "pos"))     st->pos = strtod(v, NULL);
            else if (!strcmp(k, "dur"))     st->dur = strtod(v, NULL);
            else if (!strcmp(k, "vol"))     st->volume = atoi(v);
            else if (!strcmp(k, "shuffle")) st->shuffle = atoi(v);
            else if (!strcmp(k, "repeat"))  st->repeat = atoi(v);
            else if (!strcmp(k, "radio"))   st->radio = atoi(v);
            else if (!strcmp(k, "clip"))    st->clip = atoi(v);
            else if (!strcmp(k, "dj"))      st->dj = atoi(v);
            else if (!strcmp(k, "hold"))    st->hold = atoi(v);
            else if (!strcmp(k, "wait"))    st->wait = atoi(v);
            else if (!strcmp(k, "lag"))     st->lag_ms = atoi(v);
            else if (!strcmp(k, "buf"))     st->buffering = atoi(v);
            else if (!strcmp(k, "msg"))     snprintf(st->msg, sizeof(st->msg), "%s", v);
            else if (!strcmp(k, "phase"))   snprintf(st->phase, sizeof(st->phase), "%s", v);
            else if (!strcmp(k, "port"))    st->port = atoi(v);
        }
        line = nl ? nl + 1 : NULL;
    }
    return fields >= 5 ? 0 : -1;
}

int engine_read_status_file(EngineStatus *st)
{
    return engine_read_status_at(KZ_DIR, st);
}

