/*
 * bgm_main.c - Wiedergabe-Worker fuer einen dauerhaft laufenden Hostprozess.
 *
 * Der Loader wartet nur auf den Start des Steuer-Threads:
 *   - cmd.txt alle 30 ms lesen, neue Befehle (seq > erledigt) an die Engine geben
 *   - engine_tick() (Trackende -> naechster Track)
 *   - status.txt alle 200 ms schreiben
 *
 * Gelinkt gegen libSceLibcInternal + libkernel wie GoldHEN-Plugins, nicht gegen
 * die statische libc der App (im fremden Prozess gibt es keine libc-Initialisierung).
 */
#include <stdio.h>
#include <stdlib.h>
#include <stdatomic.h>
#include <string.h>
#include <time.h>
#include <pthread.h>
#include <sys/stat.h>

#include <orbis/libkernel.h>
#include <orbis/UserService.h>

#include "engine.h"
#include "net.h"
#include "log.h"
#include "player.h"

#ifdef KZ_CUSTOM_CORE
/* CustomMusicCore-Companion (eboot2.bin): statt sceAudioOut wird der BGM-Port von
 * SceMusicCoreServer benutzt — dadurch ueberlebt die Wiedergabe den App-Wechsel. */
#include <orbis/Sysmodule.h>

#define BGM_GRAIN 256   /* Frames pro BgmOutput-Block (muss zu player.c OUT_FRAMES passen) */

struct core_event { uint32_t type, pad; const uint32_t *client; };
struct core_start_param {
    uint64_t size; uint32_t priority, reserved; uint64_t stack_size;
    void (*event)(const struct core_event *, void *); void *arg;
};
struct core_buttons {
    uint64_t size; uint32_t mode, reserved;
    void (*play)(void), (*pause)(void), (*previous)(void), (*next)(void);
    void (*volume)(int32_t), (*repeat)(uint32_t), (*shuffle)(uint32_t), (*seek)(uint64_t);
};
struct core_clients {
    void (*registered)(uint32_t), (*unregistered)(uint32_t);
    void (*request)(uint32_t, const char *, const char *);
};
_Static_assert(sizeof(struct core_event) == 0x10, "event");
_Static_assert(sizeof(struct core_start_param) == 0x28, "start");
_Static_assert(sizeof(struct core_buttons) == 0x50, "buttons");
_Static_assert(sizeof(struct core_clients) == 0x18, "clients");

int core_register_buttons(const struct core_buttons *) __asm__("__PS4_NID_4VoG2aG23vk");
int sceCustomMusicCoreRegisterAppExFunctionTable(const struct core_clients *);
int sceCustomMusicCoreStartOperation2(const struct core_start_param *);
int sceCustomMusicCoreStopOperation(void);
int sceCustomMusicCoreBgmOpen(uint32_t grain, uint32_t restricted);
int sceCustomMusicCoreBgmStart(void);
int sceCustomMusicCoreBgmOutput(const void *);
int sceCustomMusicCoreBgmStop(void);
int sceCustomMusicCoreBgmClose(void);

/* Transport-Handler (Quick-Menü play/pause/next/prev) — nicht NULL, sonst droht Ablehnung. */
static atomic_int s_quit;
static void cc_play(void)     { engine_command("resume"); }
static void cc_pause(void)    { engine_command("pause"); }
static void cc_previous(void) { engine_command("prev"); }
static void cc_next(void)     { engine_command("next"); }
static void cc_volume(int32_t v)   { (void)v; }
static void cc_repeat(uint32_t v)  { (void)v; }
static void cc_shuffle(uint32_t v) { (void)v; }
static void cc_seek(uint64_t v)    { (void)v; }

/* Client-Callbacks: muessen NICHT-NULL sein, sonst lehnt RegisterAppExFunctionTable ab
   (genau das war der Fehler "RegisterAppEx fehlgeschlagen" im Companion-Log). */
static void cc_registered(uint32_t c)   { kz_log("[ccore] registered client=%u", (unsigned)c); }
static void cc_unregistered(uint32_t c) { kz_log("[ccore] unregistered client=%u", (unsigned)c); }
static void cc_request(uint32_t c, const char *n, const char *p)
{
    kz_log("[ccore] request client=%u name=%.96s payload=%d", (unsigned)c, n ? n : "?", p != NULL);
}

static void ccore_event(const struct core_event *ev, void *arg)
{
    (void)arg;
    if (!ev) return;
    if (ev->type == 0)   /* 0 = Ende: Wiedergabe stoppen; != 0 = App-Wechsel -> weiterspielen */
        atomic_store_explicit(&s_quit, 1, memory_order_relaxed);
}
#endif

#define BGM_USER_ID     0xFF   /* System-Benutzer, wie in der App */
#define POLL_US         30000
#define STATUS_EVERY    7      /* * 30 ms = ~200 ms */

const char *g_pluginName = "KazuMusic";

static pthread_t s_ctl;
static int       s_ctl_started = 0;
static atomic_int s_ctl_running;
static atomic_int s_quit;
static unsigned  s_seq_done = 0;

static void process_commands(void)
{
    char line[160];
    FILE *f = fopen(KZ_CMD_FILE, "rb");
    if (!f) return;
    while (fgets(line, sizeof(line), f)) {
        char *end = NULL;
        unsigned seq = (unsigned)strtoul(line, &end, 10);
        if (!end || end == line || seq <= s_seq_done) continue;
        while (*end == ' ') end++;
        size_t l = strlen(end);
        while (l && (end[l - 1] == '\n' || end[l - 1] == '\r')) end[--l] = '\0';

        s_seq_done = seq;
        kz_log("[bgm] #%u %s", seq, end);
        if (!strcmp(end, "quit")) {
            engine_command("stop");
            s_quit = 1;
            break;
        }
        engine_command(end);
    }
    fclose(f);
}

static void write_status(int alive)
{
    EngineStatus st;
    engine_get_status(&st);
    st.seq_done = s_seq_done;
    if (!alive) { st.version = 0; st.alive = 0; }
    engine_write_status_file(&st);
}

/* Lebenszeichen waehrend der Initialisierung (Engine noch nicht nutzbar) */
static int write_phase(const char *phase, const char *msg, int port)
{
    EngineStatus st;
    memset(&st, 0, sizeof(st));
    st.version = ENGINE_VERSION;
    st.alive = (long long)time(NULL);
    st.index = -1;
    st.volume = 32768;
    st.port = port;
    st.seq_done = s_seq_done;
    snprintf(st.phase, sizeof(st.phase), "%s", phase);
    snprintf(st.msg, sizeof(st.msg), "%s", msg ? msg : "");
    int rc = engine_write_status_file(&st);
    kz_log("[bgm] Phase: %s %s", phase, msg ? msg : "");
    return rc;
}

#ifdef KZ_CUSTOM_CORE
static int customcore_start(void)
{
    int lm = sceSysmoduleLoadModule(0xe6);   /* libSceCustomMusicCore */
    kz_log("[ccore] loadmodule 0xE6 rc=0x%08X", (unsigned)lm);

    static const struct core_buttons buttons = {
        sizeof(struct core_buttons), 0, 0,
        cc_play, cc_pause, cc_previous, cc_next,
        cc_volume, cc_repeat, cc_shuffle, cc_seek};
    static const struct core_clients clients = {cc_registered, cc_unregistered, cc_request};
    static const struct core_start_param start = {
        sizeof(struct core_start_param), 0x2c7, 0, 0x10000, ccore_event, NULL};

    if (core_register_buttons(&buttons) < 0) { kz_log("[ccore] register_buttons fehlgeschlagen"); return -1; }
    if (sceCustomMusicCoreRegisterAppExFunctionTable(&clients) < 0) { kz_log("[ccore] RegisterAppEx fehlgeschlagen"); return -1; }
    if (sceCustomMusicCoreStartOperation2(&start) < 0) { kz_log("[ccore] StartOperation2 fehlgeschlagen"); return -1; }
    if (sceCustomMusicCoreBgmOpen(BGM_GRAIN, 1) < 0) { kz_log("[ccore] BgmOpen fehlgeschlagen"); return -1; }
    if (sceCustomMusicCoreBgmStart() < 0) { kz_log("[ccore] BgmStart fehlgeschlagen"); return -1; }
    kz_log("[ccore] CustomCore-BGM aktiv (grain=%d)", BGM_GRAIN);
    return 0;
}

static void customcore_stop(void)
{
    sceCustomMusicCoreBgmStop();
    sceCustomMusicCoreBgmOutput(NULL);
    sceCustomMusicCoreBgmClose();
    sceCustomMusicCoreStopOperation();
    kz_log("[ccore] CustomCore-BGM beendet");
}
#endif

static void *control_thread(void *arg)
{
    (void)arg;
    int n = 0;
    char msg[96];
    /* Alte Kommandos vor dem ersten Lebenszeichen verwerfen. */
    remove(KZ_CMD_FILE);
    s_seq_done = 0;
    write_phase("start", "Steuer-Thread laeuft", -1);

    int nr = net_init();
    snprintf(msg, sizeof(msg), "net_init=%d", nr);
    write_phase("netz", msg, -1);
    if (nr < 0) goto done;

    int alt = -1;
    sceUserServiceGetInitialUser(&alt);
    player_set_alt_user(alt);
#ifdef KZ_CUSTOM_CORE
    if (customcore_start() < 0) {
        kz_log("[bgm] CustomCore-Start fehlgeschlagen, beende");
        write_phase("audio", "CustomCore-Start fehlgeschlagen", -1);
        goto done;
    }
#endif
    engine_init(BGM_USER_ID);
    int port = player_get_port();
    snprintf(msg, sizeof(msg), "Audio-Port %d (Benutzer 0x%X/0x%X)", port, BGM_USER_ID, alt);
    kz_log("[bgm] %s", msg);
    if (port < 0) {
        engine_shutdown();
        write_phase("audio", msg, port);
        goto done;
    }
    engine_command("queue"); /* evtl. vorhandene Warteschlange vom letzten Mal */
    write_status(1);

    while (!s_quit) {
        process_commands();
        if (s_quit) break;
        engine_tick();
        if (++n >= STATUS_EVERY) {
            n = 0;
            write_status(1);
        }
        sceKernelUsleep(POLL_US);
    }
    write_status(0);
#ifdef KZ_CUSTOM_CORE
    customcore_stop();
#endif
    engine_shutdown();
done:
    net_term();
    kz_log("[bgm] Steuer-Thread beendet");
    s_ctl_running = 0;
    return NULL;
}

int module_start(size_t args, const void *argp)
{
    (void)args; (void)argp;
    return 0;
}

static int start_worker(int argc, char **argv)
{
    (void)argc; (void)argv;
    if (s_ctl_started) {
        if (s_ctl_running) return 0;
        pthread_join(s_ctl, NULL);
        s_ctl_started = 0;
    }

    s_quit = 0;
    s_seq_done = 0;
    int shared = 0;
    for (int require_marker = 1; require_marker >= 0 && !shared; require_marker--) {
        for (int i = 0; kz_shared_dirs[i]; i++) {
            const char *dir = kz_shared_dirs[i];
            if (require_marker) {
                char path[128];
                snprintf(path, sizeof(path), "%s/%s", dir, KZ_MARKER_NAME);
                FILE *marker = fopen(path, "rb");
                if (!marker) continue;
                fclose(marker);
            } else mkdir(dir, 0777);

            kz_set_dir(dir);
            if (write_phase("start", "plugin_load", -1) == 0) {
                shared = 1;
                break;
            }
        }
    }
    if (!shared) return -1;

    mkdir("/data/testlogs", 0777);
    kz_log_init_file(g_kz_bgm_log);
    kz_make_public(g_kz_bgm_log, 0);
    kz_log("[bgm] plugin_load, Protokoll v%d, Ordner %s", ENGINE_VERSION, KZ_DIR);
    s_ctl_running = 1;
    int rc = kz_thread_start(&s_ctl, control_thread, NULL, 512 * 1024, 0);
    if (rc != 0) {
        s_ctl_running = 0;
        write_phase("thread", "Steuer-Thread konnte nicht starten", -1);
        return -1;
    }
    s_ctl_started = 1;
    return 0;
}

static atomic_flag s_lifecycle_lock = ATOMIC_FLAG_INIT;
static void lock_lifecycle(void)
{
    while (atomic_flag_test_and_set(&s_lifecycle_lock)) sceKernelUsleep(1000);
}

int plugin_load(int argc, char **argv)
{
    lock_lifecycle();
    int rc = start_worker(argc, argv);
    atomic_flag_clear(&s_lifecycle_lock);
    return rc;
}

int plugin_unload(int argc, char **argv)
{
    (void)argc; (void)argv;
    lock_lifecycle();
    s_quit = 1;
    if (s_ctl_started) {
        pthread_join(s_ctl, NULL);
        s_ctl_started = 0;
    }
    kz_log_close();
    atomic_flag_clear(&s_lifecycle_lock);
    return 0;
}

int module_stop(size_t args, const void *argp)
{
    (void)args; (void)argp;
    return plugin_unload(0, NULL);
}
