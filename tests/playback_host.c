/* Windows integration test. Real app/module IPC and playlist engine,
 * simulated PS4 clock, network startup and audio device. */
#include <assert.h>
#include <windows.h>
#include <stdio.h>
#include <time.h>
#include <direct.h>
#include <io.h>
#include <sys/stat.h>
#include <orbis/AudioOut.h>
#include "net.h"
#include "music_api.h"
#include "radio.h"

#define mkdir(path, mode) _mkdir(path)
#define chmod(path, mode) ((void)0)
#define rename(src, dst) (MoveFileExA(src, dst, MOVEFILE_REPLACE_EXISTING) ? 0 : -1)
#define KZ_SHARED_USER_DIR "worker-data"
#define GH_CONFIG_DIR "goldhen"
#define BGM_PRX_SRC "bundled.prx"
#define KZ_VERSION "host-test"
#define KZ_TITLE_ID "KZMU00001"
#define KZ_LOG_DIR "Kazumusikv1.0"
#define KZ_LOG_FALLBACK "fallback.log"
#include "../src/remote.c"
#include "../src/engine.c"
/* No party screen or network listener in the standalone playback harness. */
int party_next(int fallback, const char **path) { (void)fallback; (void)path; return -1; }
#include "../src/bgm/bgm_main.c"
#include "../src/log.c"
static uint64_t clock_offset;
static int device_opens;
static int test_xmb;
static volatile LONG replacement_blocks;
static int bgm_slot_held, module_calls, reject_module;
uint32_t sceKernelLoadStartModule(const char *path, size_t n, const void *args, uint32_t flags, void *opt, void *result) {
    assert(!strcmp(path, BGM_PRX_INSTALLED));
    module_calls++;
    return reject_module ? (uint32_t)-2 : 23;
}
static int mock_plugin_start(int argc, char **argv) {
    return write_phase("bereit", "", 7);
}
int sceKernelDlsym(int handle, const char *name, void **out) {
    assert(handle == 23 && !strcmp(name, "plugin_load"));
    *out = (void *)mock_plugin_start;
    return 0;
}
static volatile LONG samples_one, samples_two;
static volatile LONG nonzero_blocks;
static int jitter;
static volatile LONG stalled, recovered;
static ULONGLONG last_block, worst_gap;
static int fail_network, fail_audio, fail_output, fail_bgm, last_type;

uint64_t sceKernelGetProcessTime(void) { return GetTickCount64() * 1000 + clock_offset; }
void sceKernelUsleep(unsigned us) { Sleep(us / 1000); }
void sceUserServiceGetInitialUser(int *id) { *id = 1; }
int net_init(void) {
    if (fail_network) return -4;
    if (fail_audio) return 0;
    for (int i = 0; i < 250 && _access("client-ready", 0); i++) Sleep(20);
    return 0;
}
int sceAudioOutInit(void) { return 0; }
int sceAudioOutOpen(int user, int type, int idx, int frames, int rate, int fmt) {
    assert(frames == 256 && rate == 48000);
    device_opens++;
    last_type = type;
    if (test_xmb && type == 1) {
        if (bgm_slot_held) return (int)0x80260005;
        bgm_slot_held = 1;
    }
    return fail_audio || (fail_bgm && type == 1) ? -1 : (test_xmb && device_opens > 1 ? 8 : 7);
}
int sceAudioOutClose(int port) { bgm_slot_held = 0; return 0; }
int sceAudioOutGetPortState(int port, void *state) {
    ((OrbisAudioOutPostState *)state)->output = port == 8 ? 0x83 : 0;
    return 0;
}
int sceAudioOutOutput(int port, const int16_t *pcm) {
    assert(port == 7 || (test_xmb && port == 8));
    if (pcm && port == 8) InterlockedIncrement(&replacement_blocks);
    if (fail_output) {
        if (fail_output == 2) fail_output = 0;
        return -71;
    }
    if (pcm) {
        if (jitter) {
            ULONGLONG now = GetTickCount64();
            if (last_block && now-last_block>worst_gap) worst_gap=now-last_block;
            last_block=now;
        }
        for (int i = 0; i < 512; i++) {
            if (pcm[i]) { InterlockedIncrement(&nonzero_blocks); break; }
        }
        if (pcm[0] == 1000) InterlockedIncrement(&samples_one);
        if (pcm[0] == 2000) InterlockedIncrement(&samples_two);
        Sleep(5);
    }
    return 0;
}
typedef struct {
    void *(*fn)(void *);
    void *arg;
} ThreadStart;

static int fail_thread_start;
static DWORD WINAPI run_thread(void *arg) {
    ThreadStart start = *(ThreadStart *)arg;
    free(arg);
    start.fn(start.arg);
    return 0;
}
int pthread_create(pthread_t *t, const pthread_attr_t *stack, void *(*fn)(void *), void *arg) {
    if (fail_thread_start) return -1;
    ThreadStart *start = malloc(sizeof(*start));
    if (!start) return -1;
    *start = (ThreadStart){fn, arg};
    *t = CreateThread(NULL, *stack, run_thread, start, 0, NULL);
    if (!*t) free(start);
    return *t ? 0 : -1;
}
int pthread_join(pthread_t t, void **result) { WaitForSingleObject(t, INFINITE); CloseHandle(t); return 0; }
void net_term(void) {}
static FILE *radio_sample;
static volatile LONG radio_aborted;
static LONG radio_opens;
static volatile LONG drop_once, resumed, permanent_failure;

int net_open(NetStream *s, const char *url, int64_t offset) {
    int live = !strcmp(url, RADIO_STREAM_URL);
    assert(live || !strncmp(url, MUSIC_AUDIO_URL, sizeof(MUSIC_AUDIO_URL) - 1));
    if (live) assert(offset == 0);
    if (!live && offset > 0) InterlockedIncrement(&resumed);
    radio_sample = fopen(live ? "radio-sample.mp3" : "online.mp3", "rb");
    if (!radio_sample) return -1;
    InterlockedExchange(&radio_aborted, 0);
    if (live) InterlockedIncrement(&radio_opens);
    assert(!fseek(radio_sample, 0, SEEK_END));
    s->total_length = ftell(radio_sample);
    assert(offset < s->total_length && !fseek(radio_sample, (long)offset, SEEK_SET));
    s->range_start = offset;
    s->req = 1;
    return 0;
}

int net_get(const char *url, char **out, size_t *length, size_t maximum) {
    assert(!strcmp(url, MUSIC_LIST_URL));
    FILE *f = fopen("catalog.json", "rb");
    if (!f) return -1;
    assert(!fseek(f, 0, SEEK_END));
    long bytes = ftell(f);
    assert(bytes > 0 && (size_t)bytes < maximum && !fseek(f, 0, SEEK_SET));
    *out = malloc((size_t)bytes + 1);
    assert(*out && fread(*out, 1, (size_t)bytes, f) == (size_t)bytes);
    (*out)[bytes] = 0;
    *length = (size_t)bytes;
    fclose(f);
    return 0;
}

int net_read(NetStream *s, void *buf, uint32_t size) {
    assert(s->req == 1 && radio_sample);
    if (permanent_failure) return -1;
    if (jitter && radio_opens != 2) {
        static unsigned delivered;
        if (delivered >= 82000 && !InterlockedExchange(&stalled,1)) {
            Sleep(5100);
            return (int)0x80431068;
        }
        if (radio_opens >= 3) InterlockedExchange(&recovered,1);
        if (feof(radio_sample)) rewind(radio_sample);
        int n=(int)fread(buf,1,size,radio_sample);
        delivered+=n;
        return n;
    }
    if (ftell(radio_sample) > 0 && InterlockedExchange(&drop_once,0)) return 0;
    if (InterlockedCompareExchange(&radio_aborted, 0, 0) ||
        InterlockedCompareExchange(&radio_opens, 0, 0) == 2) return -1;
    return (int)fread(buf, 1, size, radio_sample);
}

void net_abort(int req) {
    assert(req == 1);
    InterlockedExchange(&radio_aborted, 1);
}

void net_close(NetStream *stream) {
    fclose(radio_sample);
    radio_sample = NULL;
    stream->req = 0;
}
const char *T(StrId id) { return ""; }
const char *i18n_phase(const char *phase) { return phase; }

static void put_file(const char *path, const char *content) {
    FILE *f = fopen(path, "wb");
    assert(f && fputs(content, f) >= 0 && fclose(f) == 0);
}

static void wait_for_index(int index) {
    ULONGLONG end = GetTickCount64() + 6000;
    do {
        remote_tick();
        if (remote_mode() == REMOTE_SHELL && s_out_n == 0 &&
            remote_status()->state == PLAYER_PLAYING && remote_status()->index == index) return;
        Sleep(25);
    } while (GetTickCount64() < end);
    assert(!"timed out waiting for acknowledged playback");
}

int main(int argc, char **argv) {
    assert(argc == 2);
    kz_set_dir(".");
    if (!strcmp(argv[1], "app-log")) {
        kz_log_init();
        assert(!strcmp(kz_log_path(), KZ_LOG_FILE));
        kz_log("startup");
        kz_log_close();
        assert(kz_file_size(KZ_LOG_FILE) > 0);
        assert(rename(KZ_LOG_DIR, "saved-log") == 0);
        put_file(KZ_LOG_DIR, "blocked");
        kz_log_init();
        assert(!strcmp(kz_log_path(), KZ_LOG_FALLBACK));
        kz_log_close();
        assert(kz_file_size(KZ_LOG_FALLBACK) > 0);
    } else if (!strcmp(argv[1], "online")) {
        ApiTrack *tracks = NULL;
        int count = music_load(&tracks);
        assert(count >= 1000 && count <= API_MAX_TRACKS);
        int found = -1;
        for (int i = 0; i < count; i++) {
            assert(music_track_path(tracks[i].path));
            if (i) assert(strcmp(tracks[i - 1].path, tracks[i].path) < 0);
            if (!strcmp(tracks[i].path, API_RELEASED_ROOT
                        "10. Future & Juice WRLD Present... WRLD ON DRUGS/Fine China (with Future).mp3"))
                found = i;
        }
        assert(found >= 0);
        char url[2048];
        music_file_url(tracks[found].path, url, sizeof(url), 0);
        assert(strstr(url, "Future%20%26%20Juice"));
        assert(remote_init() == REMOTE_LOCAL);
        remote_set_queue(tracks, count);
        free(tracks);
        InterlockedExchange(&drop_once,1);
        remote_send("play %d", found);
        ULONGLONG until = GetTickCount64() + 5000;
        while (!nonzero_blocks && GetTickCount64() < until) Sleep(10);
        remote_tick();
        assert(nonzero_blocks > 0 && remote_status()->index == found && !remote_status()->radio);
        assert(remote_status()->dur > 1.0 && resumed > 0);
        InterlockedExchange(&permanent_failure,1);
        remote_send("play %d",found);
        until = GetTickCount64()+3000;
        do { Sleep(20); remote_tick(); } while (remote_status()->state != PLAYER_STOPPED && GetTickCount64()<until);
        assert(remote_status()->state == PLAYER_STOPPED && remote_status()->index == found);
        puts("PASS: early EOF resumed by range and persistent failure kept selected track");
        remote_send("stop");
        engine_shutdown();
    } else if (!strcmp(argv[1], "jitter")) {
        HMODULE timer=LoadLibraryA("winmm.dll");
        assert(timer);
        typedef UINT (WINAPI *TimerFn)(UINT);
        TimerFn begin=(TimerFn)GetProcAddress(timer,"timeBeginPeriod");
        TimerFn finish=(TimerFn)GetProcAddress(timer,"timeEndPeriod");
        assert(begin && finish && begin(1)==0);
        jitter=1;
        assert(remote_init()==REMOTE_LOCAL);
        remote_send("radio");
        ULONGLONG end=GetTickCount64()+9000;
        while ((!recovered || !nonzero_blocks) && GetTickCount64()<end) {
            remote_tick();
            Sleep(20);
        }
        Sleep(350);
        remote_tick();
        assert(stalled && recovered && radio_opens>=3 && remote_status()->radio);
        fprintf(stderr,"position=%f buffering=%d gap=%llu blocks=%ld\n",remote_status()->pos,remote_status()->buffering,worst_gap,nonzero_blocks);
        assert(remote_status()->pos>4.5 && !remote_status()->buffering);
        remote_send("stop");
        engine_shutdown();
        printf("PASS: 5100ms interruption and failed reconnect, max PCM gap=%llu ms\n",worst_gap);
        assert(worst_gap<150);
        finish(1);
        FreeLibrary(timer);
    } else if (!strcmp(argv[1], "radio")) {
        assert(remote_init() == REMOTE_LOCAL);
        ApiTrack queue[] = {{.path = "saved/two.wav"}};
        remote_set_queue(queue, 1);
        remote_send("radio");
        ULONGLONG until = GetTickCount64() + 5000;
        while (!nonzero_blocks && GetTickCount64() < until) Sleep(10);
        assert(nonzero_blocks > 0);
        remote_tick();
        assert(remote_status()->radio && remote_status()->index == -1 && remote_status()->dur == 0);
        remote_send("next");
        remote_send("admute 1");
        Sleep(60);
        LONG before = nonzero_blocks;
        Sleep(100);
        assert(nonzero_blocks == before);
        remote_send("admute 0");
        Sleep(150);
        assert(nonzero_blocks > before);
        remote_send("seek 24");
        assert(remote_status()->radio && remote_status()->pos < 10);
        remote_send("toggle");
        assert(!remote_status()->radio && remote_status()->state == PLAYER_STOPPED);
        remote_send("radio");
        until = GetTickCount64() + 10000;
        while (InterlockedCompareExchange(&radio_opens, 0, 0) < 3 && GetTickCount64() < until) {
            remote_tick();
            Sleep(10);
        }
        assert(InterlockedCompareExchange(&radio_opens, 0, 0) >= 3 && remote_status()->radio);
        remote_send("play 0");
        until = GetTickCount64() + 5000;
        while (!samples_two && GetTickCount64() < until) Sleep(10);
        assert(samples_two > 0 && !remote_status()->radio && remote_status()->index == 0);
        remote_send("stop");
        engine_shutdown();
    } else if (!strcmp(argv[1], "media")) {
        assert(remote_init() == REMOTE_LOCAL);
        if (_access("saved/sample.mp3", 0) == 0) {
            ApiTrack mp3[] = {{.path = "saved/sample.mp3"}};
            remote_set_queue(mp3, 1);
            remote_send("play 0");
            ULONGLONG until = GetTickCount64() + 3000;
            while (!nonzero_blocks && GetTickCount64() < until) Sleep(10);
            assert(nonzero_blocks > 0);
            remote_send("stop");
        }
        ApiTrack queue[] = {{.path = "saved/two.wav"}};
        remote_set_queue(queue, 1);
        remote_send("play 0");
        ULONGLONG until = GetTickCount64() + 3000;
        while (!samples_two && GetTickCount64() < until) Sleep(10);
        assert(samples_two);
        remote_send("pause");
        assert(s_st.state == PLAYER_PAUSED);
        remote_send("seek 3");
        remote_send("resume");
        until = GetTickCount64() + 3000;
        do { remote_tick(); Sleep(10); } while (s_st.pos <= 3.02 && GetTickCount64() < until);
        assert(s_st.pos > 3.02 && s_st.state == PLAYER_PLAYING);
        remote_send("stop");
        engine_shutdown();
    } else if (!strcmp(argv[1], "worker")) {
        assert(module_start(0, NULL) == 0 && !s_ctl_started);
        assert(plugin_load(0, NULL) == 0);
        pthread_t worker = s_ctl;
        assert(plugin_load(0, NULL) == 0 && s_ctl == worker);
        assert(WaitForSingleObject(worker, 40000) == WAIT_OBJECT_0);
        assert(plugin_unload(0, NULL) == 0);
        assert(samples_one > 0 && samples_two > 0);
    } else if (!strcmp(argv[1], "update")) {
        assert(_mkdir(GH_CONFIG_DIR) == 0 && _mkdir(GH_PLUGINS_DIR) == 0);
        put_file(BGM_PRX_INSTALLED, "old");
        put_file(BGM_PRX_SRC, "new");
        const char *other = "[SceShellCoreBackup]\nother.prx\n";
        put_file(GH_PLUGINS_INI, "[SceShellCoreBackup]\nother.prx\n[SceShellCore]\n"
            BGM_PRX_INSTALLED "=false\n; leave this comment about " BGM_PRX_NAME "\n");
        assert(!remote_plugin_installed());
        put_file(GH_PLUGINS_INI, "[SceShellCoreBackup]\nother.prx\n[SceShellCore]\n"
            BGM_PRX_INSTALLED "\n; leave this comment about " BGM_PRX_NAME "\n");
        assert(remote_init() == REMOTE_PENDING && !remote_plugin_needs_update());
        assert(plugin_enabled_in("[KZMU00001]") && !plugin_enabled_in("[SceShellCore]"));
        assert(remote_install_plugin() == 0 && !remote_plugin_needs_update());
        assert(remote_plugin_installed() && remote_plugin_matches_package());
        assert(remote_uninstall_plugin() == 0 && !remote_plugin_installed());
        char config[512] = {0};
        FILE *ini = fopen(GH_PLUGINS_INI, "rb");
        assert(ini && fread(config, 1, sizeof(config) - 1, ini) > 0);
        fclose(ini);
        assert(strstr(config, other) && strstr(config, "; leave this comment about " BGM_PRX_NAME));
    } else if (!strcmp(argv[1], "output-failure") || !strcmp(argv[1], "port-fallback") ||
               !strcmp(argv[1], "output-recover")) {
        int permanent = !strcmp(argv[1], "output-failure");
        fail_output = permanent ? 1 : (!strcmp(argv[1], "output-recover") ? 2 : 0);
        fail_bgm = !strcmp(argv[1], "port-fallback");
        kz_log_init_file("app.log");
        assert(remote_init() == REMOTE_LOCAL);
        assert(last_type == (fail_bgm ? 0 : 1));
        ApiTrack queue[] = {{.path = "saved/two.wav"}};
        remote_set_queue(queue, 1);
        remote_send("play 0");
        ULONGLONG until = GetTickCount64() + 3000;
        do {
            Sleep(10); remote_tick();
            if (permanent ? s_st.state == PLAYER_STOPPED : samples_two > 0) break;
        } while (GetTickCount64() < until);
        if (permanent) assert(s_st.pos == 0 && !strcmp(s_st.msg, "@noaudio") && s_st.state == PLAYER_STOPPED);
        else assert(samples_two && s_st.state == PLAYER_PLAYING);
        if (!fail_bgm) assert(device_opens == 2);
        engine_shutdown();
        kz_log_close();
    } else if (!strcmp(argv[1], "app-module") || !strcmp(argv[1], "module-rejected")) {
        reject_module = !strcmp(argv[1], "module-rejected");
        assert(remote_install_plugin() == 0 && remote_init() == REMOTE_PENDING);
        clock_offset += SHELL_LOST_US + 1;
        remote_tick();
        clock_offset += READ_EVERY_US + 1;
        remote_tick();
        assert(module_calls == 1 && s_mode == (reject_module ? REMOTE_LOCAL : REMOTE_SHELL));
        if (!reject_module) remove(KZ_STATUS_FILE);
        else engine_shutdown();
        assert(remote_uninstall_plugin() == 0);
    } else if (!strcmp(argv[1], "xmb-route")) {
        test_xmb = 1;
        assert(remote_init() == REMOTE_LOCAL);
        ApiTrack queue[] = {{.path = "saved/two.wav"}};
        remote_set_queue(queue, 1);
        remote_send("play 0");
        remote_send("focus 1");
        ULONGLONG until = GetTickCount64() + 3000;
        while (!replacement_blocks && GetTickCount64() < until) Sleep(10);
        assert(replacement_blocks && player_get_port() == 8 && device_opens == 2 && last_type == 1);
        engine_shutdown();
    } else if (!strcmp(argv[1], "late-handoff")) {
        assert(remote_init() == REMOTE_LOCAL);
        ApiTrack queue[] = {{.path = "saved/two.wav"}};
        remote_set_queue(queue, 1);
        remote_send("play 0");
        remote_send("seek 3");
        remote_send("volume 17000");
        remote_send("repeat 1");
        remote_send("pause");
        EngineStatus worker = {.version = ENGINE_VERSION, .port = 7, .index = -1,
                               .seq_done = 41, .alive = time(NULL)};
        strcpy(worker.phase, "bereit");
        assert(engine_write_status_file(&worker) == 0);
        clock_offset += 2000000;
        remote_tick();
        assert(s_mode == REMOTE_SHELL && s_out_n == 7);
        assert(s_out[0].seq == 42 && !strcmp(s_out[0].cmd, "queue"));
        assert(!strcmp(s_out[1].cmd, "volume 17000") && !strcmp(s_out[3].cmd, "repeat 1"));
        assert(!strcmp(s_out[4].cmd, "play 0") && !strncmp(s_out[5].cmd, "seek 3.", 7));
        assert(!strcmp(s_out[6].cmd, "pause") && !s_local_engine);
        remove(KZ_STATUS_FILE);
        clock_offset += SHELL_LOST_US + 1;
        remote_tick();
        assert(s_mode == REMOTE_LOCAL && s_st.state == PLAYER_PAUSED && s_st.index == 0);
        assert(s_st.pos >= 3 && s_st.volume == 17000 && s_st.repeat);
        engine_shutdown();
    } else if (!strcmp(argv[1], "report")) {
        kz_log_init_file("app.log");
        kz_log("[test] next session");
        char path[160], data[8192] = {0};
        assert(remote_export_report(path, sizeof(path)) == 0);
        FILE *f = fopen(path, "rb");
        assert(f && fread(data, 1, sizeof(data)-1, f));
        fclose(f);
        assert(strstr(data, "output failed") && strstr(data, "FFFFFFB9") && strstr(data, "next session"));
        assert(strstr(data, "status.txt") && strstr(data, "open errno="));
        kz_log_close();
    } else if (!strcmp(argv[1], "thread-failure")) {
        fail_thread_start = 1;
        assert(plugin_load(0, NULL) < 0);
        EngineStatus st;
        assert(engine_read_status_file(&st) == 0 && !strcmp(st.phase, "thread") && !status_ready(&st));
        assert(plugin_unload(0, NULL) == 0);
    } else if (!strcmp(argv[1], "network-failure") || !strcmp(argv[1], "audio-failure")) {
        fail_network = !strcmp(argv[1], "network-failure");
        fail_audio = !fail_network;
        assert(plugin_load(0, NULL) == 0);
        assert(WaitForSingleObject(s_ctl, 3000) == WAIT_OBJECT_0);
        EngineStatus st;
        assert(engine_read_status_file(&st) == 0 && !strcmp(st.phase, fail_network ? "netz" : "audio"));
        assert(!status_ready(&st) && st.port < 0 && plugin_unload(0, NULL) == 0);
    } else if (!strcmp(argv[1], "start")) {
        assert(remote_init() == REMOTE_PENDING);
        ApiTrack queue[] = {{.path = "saved/one.wav"}, {.path = "saved/two.wav"}};
        remote_set_queue(queue, 2);
        remote_send("play 0");
        fclose(fopen("client-ready", "wb"));
        wait_for_index(0);
        assert(!device_opens);
        assert(!strcmp(KZ_DIR, KZ_SHARED_USER_DIR));
    } else if (!strcmp(argv[1], "late-live")) {
        assert(remote_init() == REMOTE_LOCAL);
        ApiTrack queue[] = {{.path = "saved/one.wav"}, {.path = "saved/two.wav"}};
        remote_set_queue(queue, 2);
        remote_send("play 1");
        remote_send("seek 7");
        ULONGLONG until = GetTickCount64() + 5000;
        while (samples_two < 3 && GetTickCount64() < until) Sleep(5);
        assert(samples_two >= 3);
        remote_send("pause");
        put_file("late-ready", "1");
        until = GetTickCount64() + 10000;
        do {
            remote_tick(); Sleep(20);
            if (s_mode == REMOTE_SHELL && s_out_n == 0 && s_st.state == PLAYER_PAUSED) break;
        } while (GetTickCount64() < until);
        assert(s_mode == REMOTE_SHELL && !s_local_engine && s_st.state == PLAYER_PAUSED && s_st.index == 1);
        assert(s_st.pos >= 7 && s_st.pos < 8);
        remote_send("resume");
        wait_for_index(1);
    } else if (!strcmp(argv[1], "reopen") || !strcmp(argv[1], "reopen-first")) {
        assert(remote_init() == REMOTE_SHELL);
        assert(!strcmp(KZ_DIR, KZ_SHARED_USER_DIR));
        assert(remote_status()->index == (!strcmp(argv[1], "reopen") ? 1 : 0) &&
               remote_status()->state == PLAYER_PLAYING);
        remote_send("quit");
    } else if (!strcmp(argv[1], "fallback")) {
        write_phase("netz", "", 0); /* old module advertises a placeholder port */
        assert(remote_init() == REMOTE_PENDING);
        ApiTrack queue[] = {{.path = "saved/fallback.wav"}};
        remote_set_queue(queue, 1);
        remote_send("play 0");
        clock_offset += SHELL_LOST_US + 1;
        remote_tick();
        assert(remote_mode() == REMOTE_LOCAL && device_opens == 1);
        assert(remote_status()->index == 0 && remote_status()->state == PLAYER_PLAYING); engine_shutdown();
    } else return 1;
    return 0;
}

