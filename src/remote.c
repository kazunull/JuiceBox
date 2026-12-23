/*
 * remote.c - App-Seite der Wiedergabe (siehe remote.h / engine.h).
 *
 * Die Installation legt die PRX-Datei und einen Eintrag in plugins.ini ab.
 * Eine frische status.txt bestaetigt, dass ein Loader das Plugin gestartet hat.
 *
 * Befehle gehen als "<seq> <befehl>"-Zeilen in cmd.txt; unbestaetigte bleiben
 * stehen, bis status.txt "seq" >= ihrer Nummer meldet.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include <stdint.h>
#include <errno.h>
#include <time.h>
#include <sys/stat.h>

#include <orbis/libkernel.h>
#include <orbis/UserService.h>

#include "remote.h"
#include "player.h"
#include "log.h"
#include "i18n.h"
#include "party.h"

#define OUTBOX_MAX     64
#define READ_EVERY_US  100000
#define SHELL_LOST_US  8000000ull   /* so lange ohne Lebenszeichen -> Modul gilt als weg */

typedef struct {
    unsigned seq;
    char     cmd[64];
} OutCmd;

static int          s_mode = REMOTE_NONE;
static EngineStatus s_st;
static OutCmd       s_out[OUTBOX_MAX];
static int          s_out_n = 0;
static unsigned     s_next_seq = 1;
static uint64_t     s_last_read = 0;
static uint64_t     s_last_alive_change = 0;
static long long    s_last_alive = 0;
static int          s_local_engine = 0;
static int          s_installed = 0;        /* Plugin in plugins.ini eingetragen */
static int          s_plugin_current = 0;
static int          s_queue_written = 0;
static int          s_customcore = 0;       /* CustomMusicCore-Companion nutzen */

void remote_enable_customcore(void) { s_customcore = 1; }

static int copy_file(const char *src, const char *dst, int executable);
static int remote_plugin_matches_package(void);
static int plugin_enabled_in(const char *header);

static uint64_t now_us(void) { return sceKernelGetProcessTime(); }

static int status_fresh(const EngineStatus *st)
{
    long long now = (long long)time(NULL);
    long long d = now - st->alive;
    if (d < 0) d = -d;
    return st->version == ENGINE_VERSION && st->alive > 0 && d <= 4;
}

static int status_ready(const EngineStatus *st)
{
    return status_fresh(st) && st->port >= 0 && !strcmp(st->phase, "bereit");
}

static int worker_starting(void)
{
    EngineStatus st;
    if (engine_read_status_file(&st) == 0 && status_fresh(&st)) return 1;
    for (int i = 0; kz_shared_dirs[i]; i++)
        if (strcmp(kz_shared_dirs[i], KZ_DIR) &&
            engine_read_status_at(kz_shared_dirs[i], &st) == 0 && status_fresh(&st))
            return 1;
    return 0;
}

/* Find a worker that picked another shared directory before the app started. */
static int find_ready_worker(EngineStatus *st)
{
    if (engine_read_status_file(st) == 0 && status_ready(st)) return 1;
    for (int i = 0; kz_shared_dirs[i]; i++) {
        const char *dir = kz_shared_dirs[i];
        if (!strcmp(dir, KZ_DIR) || engine_read_status_at(dir, st) != 0 || !status_ready(st))
            continue;
        if (s_queue_written) {
            char dst[128];
            snprintf(dst, sizeof(dst), "%s/queue.txt", dir);
            if (copy_file(KZ_QUEUE_FILE, dst, 0) < 0) {
                kz_log("[remote] Warteschlange konnte nicht nach %s kopiert werden", dir);
                continue;
            }
        }
        kz_set_dir(dir);
        kz_log("[remote] Hintergrund-Modul gefunden: %s", dir);
        return 1;
    }
    return 0;
}

/* ------------------------------------------------------------------ */
/* Befehlsausgang (cmd.txt)                                            */
/* ------------------------------------------------------------------ */

static void write_outbox(void)
{
    static int last_error;
    char tmp[128];
    snprintf(tmp, sizeof(tmp), "%s.tmp", KZ_CMD_FILE);
    FILE *f = fopen(tmp, "wb");
    int error = f ? 0 : errno;
    if (f) {
        for (int i = 0; i < s_out_n; i++)
            if (fprintf(f, "%u %s\n", s_out[i].seq, s_out[i].cmd) < 0) { error = errno; break; }
        if (fclose(f) != 0) error = errno;
        if (!error) {
            kz_make_public(tmp, 0);
            if (rename(tmp, KZ_CMD_FILE) != 0) error = errno;
        }
        if (error) remove(tmp);
    }
    if (error != last_error)
        kz_log("[ipc] write %s errno=%d pending=%d", KZ_CMD_FILE, error, s_out_n);
    last_error = error;
}

/* Sofortige Vorschau fuer die Anzeige, bis das Modul den Befehl bestaetigt */
static void apply_preview(const char *cmd)
{
    char word[16] = "";
    double arg = 0;
    int have = sscanf(cmd, "%15s %lf", word, &arg);
    if (have < 1) return;
    if (!strcmp(word, "play") && have > 1) {
        s_st.dj = s_st.wait = 0; s_st.index = (int)arg; s_st.state = PLAYER_PLAYING; s_st.pos = 0; s_st.dur = 0; s_st.buffering = 1;
    } else if (!strcmp(word, "radio")) {
        s_st.dj = 0; s_st.radio = 1; s_st.index = -1; s_st.state = PLAYER_PLAYING;
        s_st.pos = 0; s_st.dur = 0; s_st.buffering = 1;
    } else if (!strcmp(word, "clip")) {
        s_st.clip = CLIP_PLAYING; s_st.dj = s_st.radio = 0; s_st.index = -1; s_st.state = PLAYER_PLAYING;
        s_st.pos = 0; s_st.dur = 0; s_st.buffering = 1;
    } else if (!strcmp(word, "dj")) {
        s_st.dj = 1; s_st.radio = 0; s_st.index = -1; s_st.state = PLAYER_PLAYING;
        s_st.pos = 0; s_st.dur = 0; s_st.buffering = 1;
    } else if (!strcmp(word, "hold") && have > 1) {
        s_st.hold = arg != 0;
    } else if (!strcmp(word, "clipstop")) {
        s_st.clip = CLIP_IDLE; s_st.state = PLAYER_STOPPED; s_st.pos = 0;
    } else if (!strcmp(word, "toggle")) {
        if (s_st.state == PLAYER_PLAYING) s_st.state = PLAYER_PAUSED;
        else if (s_st.state == PLAYER_PAUSED) s_st.state = PLAYER_PLAYING;
    } else if (!strcmp(word, "pause")) {
        if (s_st.state == PLAYER_PLAYING) s_st.state = PLAYER_PAUSED;
    } else if (!strcmp(word, "resume")) {
        if (s_st.state == PLAYER_PAUSED) s_st.state = PLAYER_PLAYING;
    } else if (!strcmp(word, "stop")) {
        s_st.dj = s_st.radio = 0; s_st.state = PLAYER_STOPPED; s_st.pos = 0;
    } else if (!strcmp(word, "seek") && have > 1) {
        s_st.pos = arg < 0 ? 0 : arg;
    } else if (!strcmp(word, "volume") && have > 1) {
        s_st.volume = (int)arg < 0 ? 0 : ((int)arg > 32768 ? 32768 : (int)arg);
    } else if (!strcmp(word, "shuffle") && have > 1) {
        s_st.shuffle = arg != 0;
    } else if (!strcmp(word, "repeat") && have > 1) {
        s_st.repeat = arg != 0;
    }
}

/* ------------------------------------------------------------------ */
/* Lokaler Rueckfall (Wiedergabe in der App)                           */
/* ------------------------------------------------------------------ */

static void start_local(void)
{
    if (!s_local_engine) {
        int user = -1;
        sceUserServiceGetInitialUser(&user);
        player_set_alt_user(ORBIS_USER_SERVICE_USER_ID_SYSTEM);
        engine_init(user);
        s_local_engine = 1;
    }
    s_mode = REMOTE_LOCAL;
    engine_command("queue");
    for (int i = 0; i < s_out_n; i++)
        if (strcmp(s_out[i].cmd, "queue") != 0) engine_command(s_out[i].cmd);
    s_out_n = 0;
    engine_get_status(&s_st);
    kz_log("[remote] Wiedergabe laeuft in der App (kein Hintergrund-Modul aktiv)");
}

static void adopt_shell(const EngineStatus *st)
{
    if (s_local_engine) {
        engine_clip_stop();
        engine_shutdown();
        s_local_engine = 0;
    }
    s_mode = REMOTE_SHELL;
    s_st = *st;
    s_next_seq = st->seq_done + 1;
    s_last_alive = st->alive;
    s_last_alive_change = now_us();
    for (int i = 0; i < s_out_n; i++) {
        s_out[i].seq = s_next_seq++;
        apply_preview(s_out[i].cmd);
    }
    if (s_out_n) write_outbox();
}

/* ------------------------------------------------------------------ */
/* Start: laufendes Modul erkennen, sonst lokal                        */
/* ------------------------------------------------------------------ */

int remote_init(void)
{
    EngineStatus st;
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

    /* SICHERHEITSMODUS: Das Laden des Plugins in einen System-Prozess (SceShellCore)
     * hat die PS4 zum Haengen gebracht. Die App laedt daher nichts in einen
     * Fremdprozess und entfernt eine bestehende Plugin-Registrierung.
     * AUSNAHME: Der CustomMusicCore-Companion (eboot2.bin) ist KEIN Plugin im
     * System-Prozess, sondern ein eigener Prozess vom Audio-Server -> fuer ihn ist
     * die Worker-Uebernahme wieder erlaubt. */
    (void)st; (void)&worker_starting;
    if (remote_plugin_installed() || plugin_enabled_in("[SceShellCore]") ||
        plugin_enabled_in("[" BGM_INI_SECTION "]")) {
        remote_uninstall_plugin();
        kz_log("[remote] Plugin-Registrierung entfernt (Sicherheitsmodus)");
    }
    s_installed = 0;
    s_plugin_current = 0;
    start_local();
    if (s_customcore) {
        EngineStatus wst;
        if (find_ready_worker(&wst)) {
            kz_log("[remote] CustomCore-Companion gefunden, uebernehme");
            adopt_shell(&wst);
        }
    }
    return s_mode;
}

int remote_mode(void) { return s_mode; }

const char *remote_info(void)
{
    static char buf[160];
    switch (s_mode) {
    case REMOTE_PENDING: snprintf(buf, sizeof(buf), "%s", T(S_SB_STARTING)); break;
    case REMOTE_SHELL: snprintf(buf, sizeof(buf), "%s", T(S_R_SHELL)); break;
    case REMOTE_LOCAL:
        snprintf(buf, sizeof(buf), "%s", s_installed ? T(S_R_LOCAL_WAITING) : T(S_R_LOCAL_OFF));
        break;
    default: snprintf(buf, sizeof(buf), "%s", T(S_R_NOT_STARTED)); break;
    }
    return buf;
}

const EngineStatus *remote_status(void) { return &s_st; }

void remote_send(const char *fmt, ...)
{
    char cmd[64];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(cmd, sizeof(cmd), fmt, ap);
    va_end(ap);

    if (s_mode == REMOTE_LOCAL) {
        engine_command(cmd);
        engine_get_status(&s_st);
        return;
    }
    if (s_mode != REMOTE_SHELL && s_mode != REMOTE_PENDING) return;

    /* Lautstaerke/Spulen: nur der letzte Wert zaehlt */
    if (!strncmp(cmd, "volume ", 7) || !strncmp(cmd, "seek ", 5)) {
        size_t vl = strchr(cmd, ' ') - cmd;
        int j = 0;
        for (int i = 0; i < s_out_n; i++)
            if (strncmp(s_out[i].cmd, cmd, vl + 1) != 0) s_out[j++] = s_out[i];
        s_out_n = j;
    }
    if (s_out_n == OUTBOX_MAX) {
        memmove(s_out, s_out + 1, sizeof(OutCmd) * (OUTBOX_MAX - 1));
        s_out_n--;
    }
    s_out[s_out_n].seq = s_next_seq++;
    snprintf(s_out[s_out_n].cmd, sizeof(s_out[s_out_n].cmd), "%s", cmd);
    s_out_n++;
    if (s_mode == REMOTE_SHELL) write_outbox();
    apply_preview(cmd);
}

static int write_paths(const char *name, const char *const *paths, int count)
{
    char file[128], tmp[136];
    snprintf(file, sizeof(file), "%s/%s", KZ_DIR, name);
    snprintf(tmp, sizeof(tmp), "%s.tmp", file);
    FILE *f = fopen(tmp, "wb");
    int ok = f != NULL;
    for (int i = 0; ok && i < count; i++) ok = fprintf(f, "%s\n", paths[i]) > 0;
    if (f && fclose(f)) ok = 0;
    if (ok) kz_make_public(tmp, 0);
    if (ok && !rename(tmp, file)) return 1;
    kz_log("[ipc] cannot write %s errno=%d", file, errno);
    remove(tmp);
    return 0;
}

int remote_radio_play(const char *const *paths, int count, const char *title)
{
    if (count < 1) return 0;
    if (s_mode != REMOTE_SHELL) return engine_radio_track(paths[0], title);
    if (!write_paths("dj.txt", paths, count)) return 0;
    remote_send("dj");
    return 1;
}

int remote_radio_active(void) { return s_mode == REMOTE_SHELL ? s_st.dj : engine_radio_active(); }
int remote_radio_path(int pos, char *out, int size)
{
    return s_mode == REMOTE_SHELL && engine_path_line("dj.txt", pos, out, size);
}

static int s_clip_on;

void remote_clip(const char *path, unsigned seconds)
{
    s_clip_on = 1;
    if (s_mode != REMOTE_SHELL) { engine_clip(path, seconds); return; }
    if (!write_paths("clip.txt", &path, 1)) { s_st.clip = CLIP_FAILED; return; }
    remote_send("clip %u", seconds);
}

/* IDLE trotz laufender Anfrage: Wiedergabe hat gewechselt oder ein alter Companion kennt "clip" nicht. */
int remote_clip_state(void)
{
    if (!s_clip_on) return CLIP_IDLE;
    int state = s_mode == REMOTE_SHELL ? s_st.clip : engine_clip_state();
    return state == CLIP_IDLE ? CLIP_FAILED : state;
}

void remote_clip_stop(void)
{
    if (!s_clip_on) return;
    s_clip_on = 0;
    if (s_mode == REMOTE_SHELL) remote_send("clipstop");
    else engine_clip_stop();
}

static void restore_playback(const EngineStatus *saved)
{
    remote_send("volume %d", saved->volume);
    remote_send("shuffle %d", saved->shuffle);
    remote_send("repeat %d", saved->repeat);
    if (saved->state == PLAYER_STOPPED || saved->index < 0) return;
    remote_send("play %d", saved->index);
    if (saved->pos > 0) remote_send("seek %.2f", saved->pos);
    if (saved->state == PLAYER_PAUSED) remote_send("pause");
}

/* Load only KazuMusic's registered, byte-matched module in this app process.
 * Use the same path as the title-specific GoldHEN entry. */
static int start_app_plugin(void)
{
    if (!remote_plugin_matches_package()) return -1;
    int start_result = 0;
    int handle = (int)sceKernelLoadStartModule(BGM_PRX_INSTALLED, 0, NULL, 0, NULL, &start_result);
    kz_log("[plugin] app load handle=0x%08X module_start=0x%08X", (unsigned)handle, (unsigned)start_result);
    if (handle < 0 || start_result < 0) return -1;
    void *symbol = NULL;
    int rc = sceKernelDlsym(handle, "plugin_load", &symbol);
    kz_log("[plugin] app resolve plugin_load rc=0x%08X", (unsigned)rc);
    if (rc < 0 || !symbol) return -1;
    int (*start)(int, char **) = (int (*)(int, char **))symbol;
    rc = start(0, NULL);
    kz_log("[plugin] app plugin_load rc=0x%08X", (unsigned)rc);
    return rc;
}

void remote_tick(void)
{
    (void)&start_app_plugin;
    if (s_mode == REMOTE_LOCAL) {
        /* CustomCore-Companion uebernehmen, sobald er bereit ist (startet 1-2 s
           nach dem "start"-Event des Audio-Servers). */
        if (s_customcore) {
            EngineStatus wst;
            if (find_ready_worker(&wst)) {
                kz_log("[remote] CustomCore-Companion bereit, uebernehme Wiedergabe");
                EngineStatus last = s_st;
                adopt_shell(&wst);
                restore_playback(&last);
                return;
            }
        }
        engine_tick();
        engine_get_status(&s_st);
        return;
    }
    if (s_mode != REMOTE_SHELL) return;

    uint64_t now = now_us();
    if (now - s_last_read < READ_EVERY_US) return;
    s_last_read = now;

    EngineStatus st;
    if (engine_read_status_file(&st) == 0 && status_ready(&st)) {
        if (st.alive != s_last_alive) { s_last_alive = st.alive; s_last_alive_change = now; }

        int j = 0;
        for (int i = 0; i < s_out_n; i++)
            if (s_out[i].seq > st.seq_done) s_out[j++] = s_out[i];
        int changed = j != s_out_n;
        s_out_n = j;
        if (s_out_n || changed) write_outbox();

        if (s_out_n == 0) s_st = st;   /* alles bestaetigt */
        else s_st.alive = st.alive;    /* sonst Vorschau behalten */

        if (!s_out_n) {
            /* WRLD Party stimmt am Songende ab; der Companion wartet so lange. */
            if (s_st.hold != party_online()) remote_send("hold %d", party_online());
            if (s_st.wait) {
                const char *path = NULL;
                int next = s_st.wait - 1, choice = party_next(next, &path);
                remote_send("play %d", choice >= 0 && choice < s_st.count ? choice : next);
            }
        }
    }

    /* Bei ausbleibendem Lebenszeichen zur lokalen Engine wechseln. */
    if (now - s_last_alive_change > SHELL_LOST_US) {
        kz_log("[remote] Hintergrund-Modul antwortet nicht mehr, Wiedergabe in der App");
        EngineStatus last = s_st;
        s_out_n = 0;
        start_local();
        restore_playback(&last);
    }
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
    s_queue_written = 1;
    kz_log("[remote] Warteschlange geschrieben (%d Tracks)", count);
    remote_send("queue");
}

/* ------------------------------------------------------------------ */
/* Plugin-Installation (nur Dateien - kann nichts einfrieren)          */
/* ------------------------------------------------------------------ */

static const char *plugin_entry_suffix(const char *line)
{
    const char *key = line + strspn(line, " \t");
    size_t len = sizeof(BGM_PRX_INSTALLED) - 1;
    if (strncmp(key, BGM_PRX_INSTALLED, len) || !strchr(" \t\r\n;#=", key[len]))
        return NULL;
    return key + len + strspn(key + len, " \t");
}

static int matches_section(const char *line, const char *header)
{
    size_t n = strlen(header);
    line += strspn(line, " \t");
    return !strncmp(line, header, n) && strchr(" \t\r\n;#", line[n]) != NULL;
}

static int plugin_enabled_in(const char *header)
{
    FILE *f = fopen(GH_PLUGINS_INI, "rb");
    if (!f) return 0;
    char line[256];
    int found = 0, in_section = 0;
    while (fgets(line, sizeof(line), f)) {
        if (line[strspn(line, " \t")] == '[') in_section = matches_section(line, header);
        const char *suffix = in_section ? plugin_entry_suffix(line) : NULL;
        if (!suffix) continue;
        if (*suffix == '=') {
            suffix += 1 + strspn(suffix + 1, " \t");
            if (strncmp(suffix, "true", 4) || !strchr(" \t\r\n;#", suffix[4]))
                continue;
        }
        found = 1;
        break;
    }
    fclose(f);
    return found;
}

int remote_plugin_installed(void)
{
    return kz_file_size(BGM_PRX_INSTALLED) > 0 && plugin_enabled_in("[" BGM_INI_SECTION "]");
}

static int remote_plugin_matches_package(void)
{
    FILE *installed = fopen(BGM_PRX_INSTALLED, "rb");
    if (!installed) return 0;
    FILE *bundled = fopen(BGM_PRX_SRC, "rb");
    int match = bundled != NULL;
    if (bundled) {
        unsigned char a[4096], b[4096];
        size_t n, m;
        do {
            n = fread(a, 1, sizeof(a), installed);
            m = fread(b, 1, sizeof(b), bundled);
            match = n == m && memcmp(a, b, n) == 0;
        } while (match && n == sizeof(a));
        match = match && !ferror(installed) && !ferror(bundled);
        fclose(bundled);
    }
    fclose(installed);
    return match;
}

static int copy_file(const char *src, const char *dst, int executable)
{
    FILE *in = fopen(src, "rb");
    if (!in) return -1;
    char tmp[200];
    snprintf(tmp, sizeof(tmp), "%s.new", dst);
    FILE *out = fopen(tmp, "wb");
    if (!out) { fclose(in); return -2; }
    char buf[16384];
    size_t n;
    int ok = 1;
    while ((n = fread(buf, 1, sizeof(buf), in)) > 0)
        if (fwrite(buf, 1, n, out) != n) { ok = 0; break; }
    if (ferror(in)) ok = 0;
    fclose(in);
    if (fclose(out) != 0) ok = 0;
    if (!ok) { remove(tmp); return -3; }
    if (executable) chmod(tmp, 0777);
    else kz_make_public(tmp, 0);
    if (rename(tmp, dst) != 0) { remove(tmp); return -4; }
    return 0;
}

/* plugins.ini neu schreiben: alle Zeilen uebernehmen, unsere entfernen,
 * bei add==1 unsere Zeile unter der Sektion [SceShellCore] einfuegen. */
static int rewrite_ini(int add)
{
    char *content = NULL;
    long sz = 0;
    FILE *f = fopen(GH_PLUGINS_INI, "rb");
    if (f) {
        if (fseek(f, 0, SEEK_END) != 0 || (sz = ftell(f)) < 0 || fseek(f, 0, SEEK_SET) != 0) {
            fclose(f); return -1;
        }
        content = malloc((size_t)sz + 1);
        if (content && fread(content, 1, (size_t)sz, f) == (size_t)sz) content[sz] = '\0';
        else { free(content); fclose(f); return -1; }
        fclose(f);
    } else if (errno != ENOENT) return -1;

    char tmp[200];
    snprintf(tmp, sizeof(tmp), "%s.new", GH_PLUGINS_INI);
    FILE *o = fopen(tmp, "wb");
    if (!o) { free(content); return -1; }

    int written = 0;
    if (content) {
        char *save = content;
        for (char *line = content; line && *save != '\0'; ) {
            char *nl = strchr(line, '\n');
            if (nl) *nl = '\0';
            save = nl ? nl + 1 : line + strlen(line);

            /* unsere alte Zeile immer auslassen */
            if (plugin_entry_suffix(line)) { line = nl ? nl + 1 : NULL; continue; }

            fprintf(o, "%s\n", line);
            if (add && !written && matches_section(line, "[" BGM_INI_SECTION "]")) {
                fprintf(o, "%s\n", BGM_PRX_INSTALLED);
                written = 1;
            }
            line = nl ? nl + 1 : NULL;
        }
    }
    if (add && !written) {
        fprintf(o, "\n[%s]\n%s\n", BGM_INI_SECTION, BGM_PRX_INSTALLED);
    }
    int failed = ferror(o);
    if (fclose(o) != 0) failed = 1;
    free(content);
    if (failed) { remove(tmp); return -2; }
    kz_make_public(tmp, 0);
    if (rename(tmp, GH_PLUGINS_INI) != 0) { remove(tmp); return -2; }
    kz_make_public(GH_PLUGINS_INI, 0);
    return 0;
}

int remote_install_plugin(void)
{
    /* Sicherheitsmodus: Hintergrund-Installation deaktiviert. Das Laden in einen
     * System-Prozess hat die PS4 zum Haengen gebracht. (void)-Casts halten die
     * sonst ungenutzten Helfer referenziert. */
    (void)&copy_file; (void)&rewrite_ini; (void)&remote_plugin_matches_package;
    kz_log("[remote] Hintergrund-Installation deaktiviert (Sicherheitsmodus)");
    return -99;
}

int remote_uninstall_plugin(void)
{
    int r = rewrite_ini(0);
    if (r < 0) return r;
    remove(BGM_PRX_INSTALLED);
    s_installed = 0;
    s_plugin_current = 0;
    /* laeuft gerade noch ein Modul, bitten wir es, sich zu beenden */
    if (s_mode == REMOTE_SHELL) remote_send("quit");
    kz_log("[remote] Plugin entfernt (ini %d)", r);
    return r;
}

int remote_plugin_state(void) { return s_installed; }
int remote_plugin_needs_update(void) { return s_installed && !s_plugin_current; }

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

int remote_export_report(char *path, size_t size)
{
    const char *dirs[] = { "/mnt/usb0", "/mnt/usb1", API_DATA_DIR, KZ_DIR, "/data", NULL };
    for (int i = 0; dirs[i]; i++) {
        char tmp[192], src[208];
        snprintf(path, size, "%s/JuiceBox-Diagnose.txt", dirs[i]);
        snprintf(tmp, sizeof(tmp), "%s.tmp", path);
        FILE *f = fopen(tmp, "wb");
        if (!f) continue;
        fprintf(f, "JuiceBox %s  time=%lld\nplayer=%s registered=%d matches_package=%d\n"
                   "ipc=%s index=%d state=%d pos=%.2f port=%d msg=%s\n",
                KZ_VERSION, (long long)time(NULL), remote_info(), s_installed, s_plugin_current,
                KZ_DIR, s_st.index, s_st.state, s_st.pos, s_st.port, s_st.msg);
        snprintf(src, sizeof(src), "%s.old", kz_log_path());
        report_tail(f, src, 16384);
        report_tail(f, kz_log_path(), 65536);
        for (int j = 0; kz_shared_dirs[j]; j++) {
            snprintf(src, sizeof(src), "%s/status.txt", kz_shared_dirs[j]);
            report_tail(f, src, 2048);
            snprintf(src, sizeof(src), "%s/bgm.log", kz_shared_dirs[j]);
            report_tail(f, src, 8192);
        }
        int failed = ferror(f);
        if (fclose(f) == 0 && !failed && rename(tmp, path) == 0) return 0;
        kz_log("[report] writing %s failed errno=%d", path, errno);
        remove(tmp);
    }
    return -1;
}

int remote_diag(char lines[][100], int max)
{
    int n = 0;
    if (n < max) snprintf(lines[n++], 100, T(S_D_MODE), remote_info());
    if (n < max) snprintf(lines[n++], 100, "%s", remote_plugin_needs_update() ? T(S_D_UPDATE_BG) :
                         s_installed ? T(S_D_INSTALLED) : T(S_D_NOT_INSTALLED));
    if (n < max) {
        EngineStatus st;
        int have = engine_read_status_file(&st) == 0;
        for (int i = 0; kz_shared_dirs[i]; i++) {
            EngineStatus other;
            if (strcmp(kz_shared_dirs[i], KZ_DIR) && engine_read_status_at(kz_shared_dirs[i], &other) == 0 &&
                (!have || other.alive > st.alive)) {
                st = other;
                have = 1;
            }
        }
        if (have) {
            long long age = (long long)time(NULL) - st.alive;
            snprintf(lines[n++], 100, T(S_D_MODULE), st.version, i18n_phase(st.phase), st.port, age);
            if (n < max && st.msg[0] && strcmp(st.phase, "bereit"))
                snprintf(lines[n++], 100, "%s", st.msg);
        } else {
            snprintf(lines[n++], 100, "%s", T(S_D_NO_STATUS));
        }
    }
    FILE *f = fopen(g_kz_bgm_log, "rb");
    if (f && n < max) {
        static char tail[2048];
        fseek(f, 0, SEEK_END);
        long sz = ftell(f);
        long start = sz > (long)sizeof(tail) - 1 ? sz - (long)sizeof(tail) + 1 : 0;
        fseek(f, start, SEEK_SET);
        size_t rd = fread(tail, 1, sizeof(tail) - 1, f);
        tail[rd] = '\0';
        char *ls[8];
        int lc = 0;
        for (char *p = tail; p && *p && lc < 64; ) {
            char *nl = strchr(p, '\n');
            if (nl) *nl = '\0';
            if (*p) { if (lc < 8) ls[lc++] = p; else { memmove(ls, ls + 1, sizeof(ls[0]) * 7); ls[7] = p; } }
            p = nl ? nl + 1 : NULL;
        }
        int show = max - n;
        if (show > lc) show = lc;
        for (int i = lc - show; i < lc; i++) snprintf(lines[n++], 100, "bgm.log: %s", ls[i]);
    } else if (n < max) {
        snprintf(lines[n++], 100, "%s", T(S_D_NO_LOG));
    }
    if (f) fclose(f);
    return n;
}
