/* Quiz-Ausschnitte bei aktiver Hintergrundwiedergabe: echte App-Seite (remote.c) gegen echten
 * Companion (engine.c + bgm_main.c) ueber die Dateien in build/preview/ipc. Nur der Player ist nachgebaut. */
#include <assert.h>
#include <direct.h>
#include <errno.h>
#include <io.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <windows.h>
#define KZ_BGM_MODULE
#define KZ_VERSION "test"
#define chmod(path, mode) ((void)0)
#define mkdir(path, mode) _mkdir(path)
#define rename(a, b) (MoveFileExA(a, b, MOVEFILE_REPLACE_EXISTING) ? 0 : -1)
int sceKernelLoadStartModule(const char *a, size_t b, const void *c, uint32_t d, void *e, int *f);
int sceKernelDlsym(int a, const char *b, void **c);
#include "../src/engine.c"
#include "../src/bgm/bgm_main.c"
#include "../src/remote.c"

static uint64_t test_now = 1000000;
static PlayerState p_state;
static char p_path[2048], p_track[2048];
static unsigned p_limit;
static int p_finished, p_failed, p_volume = 20000, plays;
uint64_t sceKernelGetProcessTime(void) { return test_now; }
int sceKernelLoadStartModule(const char *a, size_t b, const void *c, uint32_t d, void *e, int *f) { return -1; }
int sceKernelDlsym(int a, const char *b, void **c) { return -1; }
void kz_log(const char *f, ...) {}
void kz_log_close(void) {}
void kz_log_init_file(const char *p) {}
long kz_file_size(const char *p) { return -1; }
int kz_thread_start(pthread_t *o, void *(*fn)(void *), void *a, size_t s, int d) { return -1; }
int net_init(void) { return 0; }
void net_term(void) {}
const char *T(StrId id) { return ""; }
const char *i18n_phase(const char *p) { return p; }
const char *kz_log_path(void) { return ""; }
void player_init(int u) {} void player_shutdown(void) {} void player_set_alt_user(int u) {}
void player_radio_mute(int m) {} void player_set_meta(const char *t, int i) {} void player_check_route(int b) {}
void player_play_clip(const char *p, unsigned s)
{
    snprintf(s ? p_path : p_track, sizeof(p_path), "%s", p);
    p_limit = s; p_state = PLAYER_PLAYING; p_finished = p_failed = 0; plays++;
}
void player_play(const char *p) { player_play_clip(p, 0); }
void player_pause(void) { p_state = PLAYER_PAUSED; } void player_resume(void) { p_state = PLAYER_PLAYING; }
void player_stop(void) { p_state = PLAYER_STOPPED; p_finished = p_failed = 0; }
void player_seek(double s) {} void player_set_volume(int v) { p_volume = v; }
PlayerState player_get_state(void) { return p_state; }
void player_get_progress(double *a, double *b) { *a = *b = 0; }
int player_get_volume(void) { return p_volume; } int player_get_port(void) { return 0; }
int player_take_finished(void) { int v = p_finished; p_finished = 0; return v; }
int player_take_failed(void) { int v = p_failed; p_failed = 0; return v; }
void player_get_path(char *o, int n) { snprintf(o, n, "%s", p_track); }
void player_get_status(char *o, int n) { *o = 0; }
int player_lag_ms(void) { return 0; } int player_is_buffering(void) { return 0; }

static int party_on, party_pick = -1, party_calls;
int party_online(void) { return party_on; }
int party_next(int fallback, const char **path) { party_calls++; return party_pick; }

static void companion(void) { process_commands(); engine_tick(); write_status(1); }
static void app(void) { test_now += READ_EVERY_US; s_last_alive_change = test_now; remote_tick(); }
static void both(void) { companion(); app(); }
static void end_clip(int ok) { p_state = PLAYER_STOPPED; p_finished = ok; p_failed = !ok; }

int main(void)
{
    char longest[600];
    memset(longest, 'x', sizeof(longest));
    memcpy(longest, "Original Files/", 15);
    strcpy(longest+595, ".mp3");
    _mkdir("build/preview/ipc");
    kz_set_dir("build/preview/ipc");
    remove(KZ_CMD_FILE); remove(KZ_STATUS_FILE); remove(KZ_QUEUE_FILE);
    write_status(1);
    EngineStatus st;
    assert(!engine_read_status_file(&st) && status_ready(&st));
    s_st.index = -1;
    adopt_shell(&st);
    assert(remote_mode() == REMOTE_SHELL && remote_clip_state() == CLIP_IDLE);

    ApiTrack *t = calloc(3, sizeof(*t));
    for (int i = 0; i < 3; i++) snprintf(t[i].path, sizeof(t[i].path), "Original Files/%d.mp3", i);
    remote_set_queue(t, 3);
    remote_send("play 1");
    both();
    assert(remote_status()->index == 1 && remote_status()->count == 3);

    /* 1 Sekunde, langer Pfad, regulaeres Ende, dann 3 Sekunden */
    remote_clip(longest, 1);
    assert(remote_clip_state() == CLIP_PLAYING);
    app();                                         /* Companion noch nicht dran: Vorschau bleibt */
    assert(remote_clip_state() == CLIP_PLAYING);
    both();
    assert(remote_clip_state() == CLIP_PLAYING && p_limit == 1 && !strcmp(p_path, longest));
    end_clip(1);
    both();
    assert(remote_clip_state() == CLIP_DONE);
    remote_clip("Original Files/2.mp3", 3);
    app();                                         /* altes DONE darf nicht durchscheinen */
    assert(remote_clip_state() == CLIP_PLAYING);
    both();
    assert(p_limit == 3 && !strcmp(p_path, "Original Files/2.mp3"));
    end_clip(0);
    both();
    assert(remote_clip_state() == CLIP_FAILED);

    /* Abbruch haelt an; schnelles Wechseln endet beim letzten Ausschnitt */
    remote_clip("Original Files/0.mp3", 1);
    both();
    remote_clip_stop();
    both();
    assert(p_state == PLAYER_STOPPED && remote_clip_state() == CLIP_IDLE && !remote_status()->clip);
    remote_clip("Original Files/0.mp3", 1);
    remote_clip_stop();
    remote_clip("Original Files/1.mp3", 1);
    both();
    assert(!strcmp(p_path, "Original Files/1.mp3") && remote_clip_state() == CLIP_PLAYING);
    /* Schnellmenue druckt "weiter": kein ewiges Haengen */
    engine_command("next");
    both();
    assert(remote_clip_state() == CLIP_FAILED);
    /* Danach laeuft normale Musik mit unveraenderter Warteschlange */
    remote_clip_stop();
    remote_send("play 1");
    both();
    assert(p_state == PLAYER_PLAYING && !p_limit && !strcmp(p_track, "Original Files/1.mp3") && remote_status()->index == 1);

    /* Fremde Pfade spielt der Companion nicht */
    int before = plays;
    remote_clip("http://fremd.example/x.mp3", 1);
    both();
    assert(plays == before && remote_clip_state() == CLIP_FAILED);

    /* Auto-DJ: Liste, Vorschau, App schaltet weiter */
    const char *dj[] = {"Original Files/a.mp3", longest, "Original Files/c.mp3"};
    assert(remote_radio_play(dj, 3, "A") && remote_radio_active() == 1);
    both();
    assert(!strcmp(p_track, dj[0]) && remote_radio_active() == 1 && remote_status()->index == -1);
    remote_send("toggle"); both();
    assert(p_state == PLAYER_PAUSED && remote_radio_active() == 1);
    test_now += 9000000; companion();
    assert(p_state == PLAYER_PAUSED);
    remote_send("toggle"); both();
    end_clip(1); both();
    assert(remote_status()->state == PLAYER_STOPPED && remote_radio_active() == 1);
    assert(remote_radio_play(dj, 3, "A"));
    both();
    assert(p_state == PLAYER_PLAYING && !strcmp(p_track, dj[0]));
    /* App weg (Spiel laeuft): Companion spielt die Liste weiter, danach ist Schluss */
    for (int i = 1; i < 3; i++) {
        end_clip(1); companion();
        test_now += 1000000; companion();
        assert(p_state == PLAYER_STOPPED);
        test_now += 600000; companion();
        assert(p_state == PLAYER_PLAYING && !strcmp(p_track, dj[i]));
    }
    app();
    char line[600];
    assert(remote_radio_active() == 3 && remote_radio_path(2, line, sizeof(line)) && !strcmp(line, dj[2]));
    assert(remote_radio_path(1, line, sizeof(line)) && !strcmp(line, longest) && !remote_radio_path(3, line, sizeof(line)));
    end_clip(1); companion(); test_now += 1600000; companion(); app();
    assert(!remote_radio_active() && p_state == PLAYER_STOPPED);
    /* Schnellmenue: weiter, zurueck; Stopp und normale Musik beenden den Auto-DJ */
    remote_radio_play(dj, 3, "A"); both();
    engine_command("next"); both();
    assert(remote_radio_active() == 2 && !strcmp(p_track, longest));
    engine_command("prev"); both();
    assert(remote_radio_active() == 2);
    remote_send("stop"); both();
    assert(!remote_radio_active());
    test_now += 9000000; both();
    assert(p_state == PLAYER_STOPPED);
    remote_radio_play(dj, 3, "A"); both();
    remote_send("play 1"); both();
    assert(!remote_radio_active() && remote_status()->index == 1);

    /* WRLD Party: ohne Party direkt weiter, mit Party entscheidet die App */
    end_clip(1); both();
    assert(!party_calls && remote_status()->index == 2);
    party_on = 1; both(); both();
    assert(s_hold && remote_status()->hold);
    party_pick = 1; end_clip(1); companion();
    assert(p_state == PLAYER_STOPPED && s_wait == 1);
    app(); both();
    assert(party_calls == 1 && remote_status()->index == 1 && p_state == PLAYER_PLAYING && !s_wait);
    party_pick = -1; end_clip(1); both(); both();            /* niemand hat gewaehlt */
    assert(party_calls == 2 && remote_status()->index == 2);
    end_clip(1); companion(); test_now += 2100000; companion();   /* App verschwunden */
    assert(p_state == PLAYER_PLAYING && !s_hold && s_index == 0);
    party_on = 0; app(); both();
    assert(!s_hold && party_calls == 2);
    party_on = 1; both(); both(); assert(s_hold);
    party_on = 0; both(); both(); assert(!s_hold);

    /* Alter Companion ohne "clip" im Status: Fehler statt Haenger */
    remote_clip("Original Files/1.mp3", 1);
    process_commands();
    engine_get_status(&st);
    st.seq_done = s_seq_done; st.clip = CLIP_IDLE;
    engine_write_status_file(&st);
    app();
    assert(remote_clip_state() == CLIP_FAILED);

    /* Companion stirbt mitten im Ausschnitt: Rueckfall in die App, naechster Versuch klappt lokal */
    remote_clip("Original Files/1.mp3", 1);
    both();
    test_now += SHELL_LOST_US + 1;
    s_last_alive = st.alive = 0;
    remove(KZ_STATUS_FILE);
    remote_tick();
    assert(remote_mode() == REMOTE_LOCAL);
    remote_clip("Original Files/2.mp3", 1);
    assert(remote_clip_state() == CLIP_PLAYING && !strcmp(p_path, "Original Files/2.mp3"));
    end_clip(1);
    remote_tick();
    assert(remote_clip_state() == CLIP_DONE);
    remote_clip_stop();
    assert(remote_clip_state() == CLIP_IDLE);
    puts("[preview] Companion: clips, auto-DJ with and without app, party vote, quick menu, old companion and fallback OK");
    return 0;
}
