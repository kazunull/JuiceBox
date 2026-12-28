/*
 * remote.c - Wiedergabe in der App (PS5-Fassung: kein Hintergrund-Modul).
 * Die Schnittstelle aus remote.h bleibt, damit die Seiten unveraendert sind.
 */
#include <stdio.h>
#include <string.h>
#include <stdarg.h>
#include <errno.h>
#include <time.h>
#include <sys/stat.h>

#include <ps5.h>

#include "remote.h"
#include "player.h"
#include "log.h"
#include "i18n.h"

static EngineStatus s_st;
static int          s_mode = REMOTE_NONE;
static int          s_clip_on;

int remote_init(void)
{
    const char *dirs[] = { KZ_DIR, API_DATA_DIR, NULL };
    for (int i = 0; dirs[i]; i++) {
        const char *dir = dirs[i];
        char marker[160];
        mkdir(dir, 0777);
        snprintf(marker, sizeof(marker), "%s/%s", dir, KZ_MARKER_NAME);
        FILE *mf = fopen(marker, "wb");
        if (mf) {
            int ok = fputs("KazuMusic\n", mf) >= 0;
            if (fclose(mf) == 0 && ok) {
                if (strcmp(dir, KZ_DIR)) kz_set_dir(dir);
                kz_make_public(marker, 0);
                kz_make_public(dir, 1);
                break;
            }
        }
        kz_log("[ipc] cannot write %s errno=%d", marker, errno);
    }
    memset(&s_st, 0, sizeof(s_st));
    s_st.index = -1;
    s_st.volume = 32768;

    int user = -1;
    sceUserServiceGetForegroundUser(&user);
    player_set_alt_user(USER_SYSTEM);
    engine_init(user);
    s_mode = REMOTE_LOCAL;
    engine_command("queue");
    engine_get_status(&s_st);
    return s_mode;
}

int remote_mode(void) { return s_mode; }

const char *remote_info(void)
{
    return s_mode == REMOTE_LOCAL ? T(S_R_LOCAL_OFF) : T(S_R_NOT_STARTED);
}

const EngineStatus *remote_status(void) { return &s_st; }

void remote_send(const char *fmt, ...)
{
    char cmd[64];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(cmd, sizeof(cmd), fmt, ap);
    va_end(ap);
    if (s_mode != REMOTE_LOCAL) return;
    engine_command(cmd);
    engine_get_status(&s_st);
}

void remote_tick(void)
{
    if (s_mode != REMOTE_LOCAL) return;
    engine_tick();
    engine_get_status(&s_st);
}

int remote_radio_play(const char *const *paths, int count, const char *title)
{
    return count < 1 ? 0 : engine_radio_track(paths[0], title);
}

int remote_radio_active(void) { return engine_radio_active(); }

/* Die DJ-Liste gab es nur fuer den Companion. */
int remote_radio_path(int pos, char *out, int size) { (void)pos; (void)out; (void)size; return 0; }

void remote_clip(const char *path, unsigned seconds)
{
    s_clip_on = 1;
    engine_clip(path, seconds);
}

int remote_clip_state(void)
{
    if (!s_clip_on) return CLIP_IDLE;
    int state = engine_clip_state();
    return state == CLIP_IDLE ? CLIP_FAILED : state;
}

void remote_clip_stop(void)
{
    if (!s_clip_on) return;
    s_clip_on = 0;
    engine_clip_stop();
}

void remote_set_queue(const ApiTrack *tracks, int count)
{
    unsigned h = 0;
    for (int i = 0; i < count; i++) {
        h = engine_hash(tracks[i].path, (unsigned)strlen(tracks[i].path), h);
        h = engine_hash("\n", 1, h);
    }
    if (count > 0 && s_st.count == count && s_st.qhash == h) return;

    char tmp[128];
    snprintf(tmp, sizeof(tmp), "%s.tmp", KZ_QUEUE_FILE);
    FILE *f = fopen(tmp, "wb");
    if (!f) { kz_log("[ipc] cannot open %s errno=%d", tmp, errno); return; }
    fprintf(f, "KZQ1 %d %u\n", count, h);
    for (int i = 0; i < count; i++)
        fprintf(f, "%s\n", tracks[i].path);
    int failed = ferror(f);
    if (fclose(f) != 0 || failed) { kz_log("[ipc] queue write failed errno=%d", errno); remove(tmp); return; }
    kz_make_public(tmp, 0);
    if (rename(tmp, KZ_QUEUE_FILE) != 0) { kz_log("[ipc] queue rename failed errno=%d", errno); remove(tmp); return; }
    kz_log("[remote] Warteschlange geschrieben (%d Tracks)", count);
    remote_send("queue");
}

static void report_tail(FILE *report, const char *path, long limit)
{
    fprintf(report, "\n--- %s ---\n", path);
    FILE *src = fopen(path, "rb");
    if (!src) { fprintf(report, "open errno=%d\n", errno); return; }
    if (fseek(src, 0, SEEK_END) == 0) {
        long end = ftell(src);
        long start = end > limit ? end - limit : 0;
        if (end >= 0 && fseek(src, start, SEEK_SET) == 0) {
            long left = end - start;
            char buf[2048];
            while (left > 0) {
                size_t n = fread(buf, 1, left < (long)sizeof(buf) ? (size_t)left : sizeof(buf), src);
                if (!n || fwrite(buf, 1, n, report) != n) break;
                left -= (long)n;
            }
            if (left) fprintf(report, "\nincomplete read: %ld bytes missing\n", left);
        } else fprintf(report, "seek errno=%d\n", errno);
    } else fprintf(report, "seek errno=%d\n", errno);
    fclose(src);
}

int remote_export_report(const EngineStatus *st, char *path, size_t size)
{
    const char *dirs[] = { "/mnt/usb0", "/mnt/usb1", "/data", KZ_DIR, NULL };
    for (int i = 0; dirs[i]; i++) {
        char tmp[192], src[208];
        snprintf(path, size, "%s/JuiceBox-Diagnose.txt", dirs[i]);
        snprintf(tmp, sizeof(tmp), "%s.tmp", path);
        FILE *f = fopen(tmp, "wb");
        if (!f) continue;
        fprintf(f, "JuiceBox %s PS5  time=%lld\nindex=%d state=%d pos=%.2f port=%d msg=%s\n",
                KZ_VERSION, (long long)time(NULL),
                st->index, st->state, st->pos, st->port, st->msg);
        snprintf(src, sizeof(src), "%s.old", kz_log_path());
        report_tail(f, src, 16384);
        report_tail(f, kz_log_path(), 65536);
        int failed = ferror(f);
        if (fclose(f) == 0 && !failed && rename(tmp, path) == 0) return 0;
        kz_log("[report] writing %s failed errno=%d", path, errno);
        remove(tmp);
    }
    return -1;
}
