/* PC-Renderharness: zeichnet die echten JuiceBox-Seiten (main.c + ui.c) in PPM-Dateien. */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include <time.h>
#include <windows.h>
#include <ps5.h>
#define KZ_VERSION "2.01"
#define main app_main
#define JB_TRACE_LEVEL 0   /* PC-Vorschau: keine Test8-Telemetrie */
#include "sha256.h"
#include "../src/main.c"
#undef main
#include "clip.h"
#include "../src/quiz.c"
static char reward_xp[48];
static void capture_rewards(const char *text, float right, float y, int px, uint32_t color)
{
    snprintf(reward_xp,sizeof reward_xp,"%s",text);
    ui_text_right(text,right,y,px,color);
}
#define ui_text_right capture_rewards
#include "../src/level.c"
#include "../src/grid.c"
#undef ui_text_right
#include "../src/universe.c"

#include "video.h"
static uint32_t preview_frame[VIDEO_W * VIDEO_H];
int video_open(void) { return 0; }
void video_present(const uint32_t *argb) { memcpy(preview_frame, argb, sizeof preview_frame); }
void video_close(void) {}
unsigned home_allocations;
static int mock_feed, feed_calls;
static uint64_t test_elapsed, preview_now;
uint64_t sceKernelGetProcessTime(void){return preview_now ? preview_now : test_elapsed + (uint64_t)clock()*1000;}
int sceSystemServiceGetStatus(void *s){memset(s,0,sizeof(AppSystemStatus));return 0;}
void kz_log(const char *fmt, ...){va_list ap;va_start(ap,fmt);vprintf(fmt,ap);va_end(ap);printf("\n");}
void kz_log_init(void){}
int storage_init(void){return 1;}
void app_quit(void){exit(1);}
const char*kz_log_path(void){return "/data/juicebox.log";}
char g_kz_dir[96]="kzdir";
void kz_make_public(const char*p,int d){}
long kz_file_size(const char *p){FILE*f=fopen(p,"rb");if(!f)return -1;fseek(f,0,SEEK_END);long n=ftell(f);fclose(f);return n;}
int kz_thread_start(pthread_t *o, void *(*fn)(void *), void *a, size_t s, int d){ if(o) memset(o,0,sizeof *o); fn(a); return 0;}
/* Engine */
static int export_calls, stress_offline;
void export_start(void){export_calls++;}
void export_shutdown(void){}
static const char *test_usb;
int export_usb(char *root, size_t size){if (!test_usb) return 0; snprintf(root, size, "%s", test_usb); return 1;}
static char noted[512];
static int note_fails;
ExportStatus export_status(void){return (ExportStatus){0};}
static int clip_status, clip_seconds;
static char clip_path[600];
void remote_clip(const char *path, unsigned seconds)
{
    assert(music_track_path(path));
    strcpy(clip_path, path);
    clip_seconds = seconds;
    clip_status = CLIP_PLAYING;
}
static EngineStatus S;
static int fm_engine;
static char dj_list[40][600];
static int dj_count, mock_mode = REMOTE_LOCAL, mock_queue;
int remote_radio_active(void) { return fm_engine; }
int remote_radio_path(int pos, char *out, int size)
{
    return pos < dj_count && snprintf(out, size, "%s", dj_list[pos]) > 0;
}
int remote_radio_play(const char *const *paths, int count, const char *title)
{
    (void)title;
    assert(count > 0 && count <= 40);
    for (int i = 0; i < count; i++) {
        assert(music_track_path(paths[i]));
        for (int j = 0; j < i; j++) assert(strcmp(paths[i], paths[j]));
        strcpy(dj_list[i], paths[i]);
    }
    dj_count = count;
    fm_engine = 1;
    S.state = PLAYER_PLAYING;
    S.radio = 0;
    S.pos = 0;
    return 1;
}
int remote_clip_state(void) { return clip_status; }
void remote_clip_stop(void) { clip_status = CLIP_IDLE; }
static int light_value, motor_value, beats, fail_reset, fail_stop;
int scePadSetLightBar(int handle, PadColor *c)
{
    assert(handle == 1 && c->g > c->b && c->b > c->r);
    light_value = c->g;
    return 0;
}
int scePadResetLightBar(int handle) {
    if (fail_reset) { fail_reset = 0; return -1; }
    light_value = 0; return 0;
}
int scePadSetVibration(int handle, const PadVibration *p)
{
    assert(handle == 1 && p->lgMotor <= 80 && !p->smMotor);
    if (!p->lgMotor && fail_stop) { fail_stop = 0; return -1; }
    motor_value = p->lgMotor;
    beats += !!motor_value;
    return 0;
}
static int scan_calls;
int remote_init(void){return REMOTE_LOCAL;} int remote_mode(void){return mock_mode;}
const char *remote_info(void){return "lokal";}
static char last_command[80];
void remote_send(const char*f,...){if (fm_engine && !strcmp(f,"stop")) { fm_engine = 0; S.state = PLAYER_STOPPED; S.radio = 0; } va_list ap;va_start(ap,f);vsnprintf(last_command,sizeof(last_command),f,ap);va_end(ap);}
void remote_tick(void){} const EngineStatus *remote_status(void){return &S;}
void remote_set_queue(const ApiTrack*t,int n){mock_queue=n;}
int engine_album_queue(const ApiTrack *tracks, int n, unsigned *hash)
{
    *hash = 0;
    for (int i = 0; i < n; i++) {
        assert(music_track_path(tracks[i].path));
        *hash = engine_hash(tracks[i].path, (unsigned)strlen(tracks[i].path), *hash);
        *hash = engine_hash("\n", 1, *hash);
    }
    return n > 0;
}
unsigned engine_hash(const void *p, unsigned n, unsigned h)
{
    const unsigned char *bytes = p;
    if (!h) h = 2166136261u;
    while (n--) h = (h ^ *bytes++) * 16777619u;
    return h;
}
int remote_export_report(const EngineStatus*s,char*p,size_t n){return -1;}
/* Text input */
static const char *test_keyboard;
int text_input_init(int u){return 0;} int kz_missing_imports(void){return 0;} int text_input_active(void){return test_keyboard != NULL;}
int text_input_open(const char*t){return test_keyboard != NULL;}
int text_input_poll(char*t,size_t n)
{
    if (!test_keyboard) return -1;
    snprintf(t, n, "%s", test_keyboard);
    test_keyboard = NULL;
    return 1;
}
void text_input_close(void){test_keyboard = NULL;}

int net_init(void) { return 0; }
void net_term(void) {}
void net_ps5_unsandbox(void) {}
static int lyric_requests;
static int search_requests;
static const char *search_reply;
void np_test_evict(const char *key,int disk);
static const char *lyric_reply;
static char lyric_url[2048];
static int explore_calls;
static char explore_last[640];
static int explore_mock(const char *url, char **out);
static int nav_online;
int net_get(const char *url, char **out, size_t *length, size_t max)
{
    if (!strcmp(url, UPDATE_URL) && getenv("JB_UPDATE")) {      /* 1 nicht ladbar, 2 liegt fertig da */
        char sha[65] = "";
        FILE *f = NULL;
        CreateDirectoryA(UPDATE_DIR, NULL);
        if (atoi(getenv("JB_UPDATE")) == 2) f = fopen(UPDATE_DIR "/JuiceBox-PS5-2.10.pkg", "wb"); else remove(UPDATE_DIR "/JuiceBox-PS5-2.10.pkg");
        if (f) { fputs("paket", f); fclose(f); sha256_file(UPDATE_DIR "/JuiceBox-PS5-2.10.pkg", sha); }
        snprintf(*out = malloc(700), 700, "[{\"draft\":false,\"prerelease\":false,\"assets\":[{\"name\":\"JuiceBox-PS5-2.10.pkg\",\"size\":70000,"
                 "\"digest\":\"sha256:%s\",\"browser_download_url\":\"" UPDATE_PKG_URL "v2.10-ps5/JuiceBox-PS5-2.10.pkg\"}]}]", sha);
        return 0;
    }
    if (explore_url(url) || strstr(url, "/v1/comments?") || strstr(url, "/v1/files?") || strstr(url, "/v1/leaderboard?") || strstr(url, "/v1/xp-event")) return explore_mock(url, out);
    if (strstr(url,TRACKER_BASE_URL "/songs") && !strstr(url,"/lyrics")) {
        static const char row[]="{\"id\":\"10-feet-drfl\",\"title\":\"10 Feet\",\"status\":\"%s\",\"era\":\"DRFL\",\"versionLabel\":\"%s\","
            "\"duration\":{\"text\":\"3:14\"},\"dates\":{\"recorded\":{\"text\":\"2018-11-02\"}},\"hasAudio\":true,\"hasLyrics\":true,"
            "\"artists\":\"Juice WRLD\",\"projectName\":\"Death Race for Love\",\"versions\":{\"count\":4},"
            "\"credits\":{\"producers\":[{\"name\":\"Nick Mira\"},{\"name\":\"Purps\"}],\"engineers\":[{\"name\":\"Max Lord\"}]}}";
        char *b=malloc(8192); int n=0;
        if (strstr(url,"/songs/")) { n=sprintf(b,"{\"data\":"); n+=sprintf(b+n,row,"released",""); n+=sprintf(b+n,"}"); }
        else {
            n=sprintf(b,"{\"meta\":{\"total\":2711,\"offset\":0,\"next\":\"x\"},\"data\":[");
            for (int i=0;i<8;i++) { if (i) b[n++]=','; n+=sprintf(b+n,row,i%3 ? "leaked" : "released",i%2 ? "v2" : ""); }
            n+=sprintf(b+n,"]}");
        }
        *out=b; *length=(size_t)n;
        return 0;
    }
    if (mock_feed && (strstr(url,"/daily?") || strstr(url,"/charts?"))) {
        ++feed_calls;
        const char *body=strstr(url,"/daily?") ?
            (mock_feed==2 ? "{\"data\":[]}" :
              "{\"data\":[{\"song\":{\"id\":\"calm-down-out\",\"title\":\"Calm Down\",\"era\":\"OUT\",\"status\":\"leaked\"}}]}") :
            "{\"data\":[{\"rank\":1,\"song\":{\"id\":\"k-like-a-russian-post\",\"title\":\"K Like A Russian\",\"era\":\"POST\"},\"plays\":412,\"previousRank\":3},"
            "{\"rank\":2,\"song\":{\"id\":\"calm-down-out\",\"title\":\"Calm Down\",\"era\":\"OUT\"},\"plays\":377},"
            "{\"rank\":3,\"song\":{\"id\":\"show-stopper-drfl\",\"title\":\"Show Stopper\",\"era\":\"DRFL\"},\"plays\":298}]}";
        *out=_strdup(body);
        *length=strlen(body);
        return 0;
    }
    if (nav_online && strstr(url, TRACKER_BASE_URL)) {      /* lange Liste mit langem Text fuer alle Archiv-Seiten */
        char *b = malloc(60000); int n = sprintf(b, "{\"meta\":{\"next\":\"%s\"},\"data\":[", url);
        for (int i = 0; i < 30; i++) {
            n += sprintf(b+n, "%s{\"id\":\"row-%d\",\"slug\":\"row-%d\",\"title\":\"Zeile %d\",\"body\":\"", i ? "," : "", i, i, i);
            for (int k = 0; k < 40; k++) n += sprintf(b+n, "Ein langer Satz Nummer %d. ", k);
            n += sprintf(b+n, "\"}");
        }
        n += sprintf(b+n, "]}");
        *out = b; if (length) *length = (size_t)n;
        return 0;
    }
    if (stress_offline || nav_online) { *out = NULL; if (length) *length = 0; return -1; }
    if (strstr(url,TRACKER_BASE_URL "/search?q=")) {
        assert(search_reply);
        ++search_requests;
        *out=_strdup(search_reply);
        *length=strlen(*out);
        return 0;
    }
    if (strstr(url, "/lyrics") || strstr(url, "https://lrclib.net/api/")) {
        assert(max == 512*1024);
        lyric_requests++;
        strcpy(lyric_url, url);
        if (!lyric_reply) return -1;
        *out = _strdup(lyric_reply);
        *length = strlen(*out);
        return 0;
    }
    *out = NULL;
    if (length) *length = 0;
    return -1;
}
int net_download_file(const char *url, const char *path)      /* JB_COVER: ein echtes Cover fuer das Nachladen */
{
    const char *from = getenv("JB_COVER");
    return from && *path && CopyFileA(from, path, FALSE) ? 0 : -1;
}
void net_url_encode(const char *in, char *out, size_t n)
{
    size_t written = 0;
    for (; *in && written + 4 < n; in++) {
        unsigned char c = (unsigned char)*in;
        if (isalnum(c) || strchr("-_.~/", c)) out[written++] = (char)c;
        else written += (size_t)snprintf(out + written, n - written, "%%%02X", c);
    }
    out[written] = 0;
}
void api_cover_use_fallback(const char *path) {}
void api_cover_cache_path(const char *url, char *out, unsigned size) { snprintf(out, size, "%s", getenv("JB_COVER") ? "build/preview/cover.img" : ""); }
int api_cover_cache_clear(void) { return 0; }

static void press(unsigned button)
{
    handle_input(button, button, 0);
}

static void check_lyrics(void)
{
    np_test_evict("@sample",1);
    np_test_evict("@missing",1);
    set_tab(TAB_PLAYER, 0);
    last_command[0] = 0;
    press(PAD_BUTTON_TRIANGLE);
    assert(show_lyrics && !*last_command);
    lyrics_poll(NULL, 1, 0);
    assert(!lyric_requests);
    ApiTrack t = {.title="Test & Demo [v2] (feat. X)", .vault_id="sample"};
    lyric_reply = "{\"data\":{\"synced\":true,\"lines\":[{\"text\":\"Test 01\",\"startMs\":100,\"endMs\":300}]}}";
    lyrics_poll(&t, 1, 0);
    assert(!strcmp(lyric_url, TRACKER_BASE_URL "/songs/sample/lyrics"));
    lyrics_poll(&t, 1, 0);
    unsigned rev = lyrics_revision();
    lyrics_poll(&t, 1, .15);
    assert(lyrics_revision() != rev);
    rev = lyrics_revision();
    lyrics_poll(&t, 1, .3);
    assert(lyrics_revision() != rev);
    strcpy(t.vault_id, "missing");
    lyric_reply = "{\"data\":{\"plain\":\"\"}}";
    test_elapsed += 1100000;
    lyrics_poll(&t, 1, 0);
    lyrics_poll(&t, 1, 0);
    assert(lyric_requests == 2);
    test_elapsed += 1100000;
    lyric_reply = "{\"plainLyrics\":\"01\\n02\\n03\\n04\\n05\\n06\\n07\\n08\\n09\\n10\"}";
    lyrics_poll(&t, 1, 0);
    lyrics_poll(&t, 1, 0);
    assert(lyrics_scrollable() && strstr(lyric_url, "artist_name=Juice%20WRLD&track_name=Test%20%26%20Demo"));
    rev = lyrics_revision();
    press(PAD_BUTTON_DOWN);
    assert(rev != lyrics_revision());
    press(PAD_BUTTON_TRIANGLE);
    lyrics_poll(&t, 0, 0);
    press(PAD_BUTTON_TRIANGLE);
    test_elapsed += 1100000;
    lyrics_poll(&t, 1, 0);
    assert(lyric_requests == 3 && !*last_command);
    t.vault_id[0] = 0;
    lyrics_poll(&t, 1, 0);
    strcpy(t.path, "/data/music/Test Artist - Test & Demo [v2].mp3");
    lyrics_poll(&t, 1, 0);
    assert(!lyrics_scrollable());
    test_elapsed += 1100000;
    lyric_reply = NULL;
    lyrics_poll(&t, 1, 0);
    lyrics_poll(&t, 1, 0);
    test_elapsed += 1100000;
    lyrics_poll(&t, 1, 0);
    assert(lyric_requests == 5);
    lyrics_poll(&t, 0, 0);
    lyric_reply = "{\"syncedLyrics\":\"[ar:Test]\\n[00:45.00][00:49.25]Pr\\u00fcfpunkt A\\n"
                  "[00:46.5]Test 02\\n[00:47.00]Test 03\\n[00:48.00]Test 04\\n"
                  "[00:50.00]Test 06\\n[00:51.00]Test 07\\n[00:52.00]Test 08\\n"
                  "[00:53.00]Test 09\\n[offset:+250]\"}";
    lyrics_poll(&t, 1, 48.99);
    lyrics_poll(&t, 1, 48.99);
    assert(lyric_requests == 6 && !strcmp(lyric_url,
        "https://lrclib.net/api/get?artist_name=Test%20Artist&track_name=Test%20%26%20Demo"));
    rev = lyrics_revision();
    lyrics_poll(&t, 1, 49);
    assert(lyrics_revision() != rev);
    g.playing = g.sel = music_match_title(g_tracks, g_track_count, "10 Feet", 1);
    assert(g.playing >= 0);
    S = (EngineStatus){.state=PLAYER_PLAYING,.pos=49,.dur=194,.count=g_track_count,.index=g.playing};
}

static void check_profiles(int show_profile)
{
    char folder[MAX_PATH], file[MAX_PATH];
    assert(GetTempPathA(MAX_PATH, folder) && GetTempFileNameA(folder, "jbx", 0, file));
    assert(DeleteFileA(file) && profile_load(file));

    press(PAD_BUTTON_CIRCLE);
    press(PAD_BUTTON_UP);
    assert(g.focus == F_PROFILE_ICON);
    g.head = 2;
    press(PAD_BUTTON_CROSS);
    assert(g.focus == F_PROFILE);
    press(PAD_BUTTON_CROSS);
    assert(profile_menu.editing == EDIT_PROFILE);
    press(PAD_BUTTON_CROSS);
    press(PAD_BUTTON_RIGHT);
    press(PAD_BUTTON_L1);
    press(PAD_BUTTON_CROSS);
    press(PAD_BUTTON_LEFT);
    press(PAD_BUTTON_LEFT);
    assert(profile_menu.key == PROFILE_KEY_DONE);
    press(PAD_BUTTON_CROSS);
    assert(profile_active() == 1 && !strcmp(profile_name(1), "Ab"));
    assert(!profile_create("ADMIN") && !profile_create("r-0.0_t") && !profile_create("aB"));
    assert(!profile_rename("Moderator") && profile_rename("Test") && profile_rename("Ab"));
    S = (EngineStatus){.index=0, .count=g_track_count, .state=PLAYER_PLAYING};
    sync_playing();
    mini_save(0); assert(mini_liked());
    mini_save(0); assert(!mini_liked());
    S = (EngineStatus){0};
    sync_playing();
    press(PAD_BUTTON_CIRCLE);
    press(PAD_BUTTON_DOWN);
    press(PAD_BUTTON_CROSS);
    press(PAD_BUTTON_R2);
    press(PAD_BUTTON_R3);
    assert(g.focus == F_PROFILE && !strncmp(profile_menu.track.path, "@id:", 4));
    press(PAD_BUTTON_CROSS);
    press(PAD_BUTTON_TRIANGLE);
    press(PAD_BUTTON_TRIANGLE);
    assert(profile_track_count() == 1 && profile_song_at(0) == 0);
    press(PAD_BUTTON_CIRCLE);
    press(PAD_BUTTON_DOWN);
    press(PAD_BUTTON_CROSS);
    press(PAD_BUTTON_CROSS);
    assert(profile_menu.editing == EDIT_PLAYLIST);
    press(PAD_BUTTON_CROSS);
    press(PAD_BUTTON_OPTIONS);
    assert(profile_menu.page == PROFILE_SONGS && profile_menu.list == 1);
    press(PAD_BUTTON_TRIANGLE);
    assert(profile_track_count() == 2);

    ApiTrack playable = {.path = "assets/images/logo.png", .title = "Lokaler Testtitel"};
    profile_menu.track = playable;
    press(PAD_BUTTON_TRIANGLE);
    press(PAD_BUTTON_DOWN);
    press(PAD_BUTTON_CROSS);
    assert(profile_queue_count == 2 && !strcmp(profile_queue[1].path, playable.path));
    S.count = 2; S.qhash = profile_queue_hash; S.index = 1; S.state = PLAYER_PLAYING;
    sync_playing();
    assert(now_playing_track() == &profile_queue[1]);
    S = (EngineStatus){0};
    profile_queue_count = 0;
    press(PAD_BUTTON_SQUARE);
    assert(profile_track_count() == 2);

    assert(profile_create("Zweites Profil"));
    assert(profile_load(file) && profile_count() == 2 && profile_active() == 2);
    assert(profile_list_at(0) == -1 && profile_song_at(0) == -1);
    assert(!profile_remove_track(0) && profile_switch(1));
    assert(profile_load(file) && profile_active() == 1 && profile_track_count() == 2);
    S = (EngineStatus){.index=0, .count=g_track_count, .state=PLAYER_PLAYING};
    sync_playing();
    g.focus=F_MINI;
    mini_save(1);
    press(PAD_BUTTON_DOWN);
    press(PAD_BUTTON_CROSS);
    assert(profile_track_count()==3 && g.focus==F_MINI);
    S=(EngineStatus){0};
    sync_playing();
    puts("[preview] Profiles: navigation, creation, favorites, playlist, queue, persistence and isolation OK");
    set_tab(TAB_HOME, 0);
    if (show_profile) {
        profile_open(1);
        profile_menu.page = PROFILE_HOME;
    }
    assert(DeleteFileA(file));
}

static void check_audio_navigation(void)
{
    int catalog_error = 0;
    for (int boot = 1; boot >= 0; --boot) {

        catalog_start();
        assert(catalog_poll(&catalog_error) && !catalog_error);
        attach_saved();
        assert(g_track_count > 1500 && !scan_calls);
    }
    int archive = g_track_count;
    refresh_saved();
    assert(scan_calls == 1 && g_track_count == archive + 1);
    assert(!strcmp(g_titles[archive], "Local test"));
    catalog_start();
    assert(catalog_poll(&catalog_error));
    attach_saved();
    assert(scan_calls == 1 && g_track_count == archive + 1);
    refresh_saved();
    assert(g_track_count == archive);
    puts("[preview] startup and refresh without directory access, local merge and removal OK");
    /* Aeltere Downloads: genau die vorhandene Datei wird gemerkt, und sie verdeckt den Katalogtitel nicht. */
    find_downloads_start();
    assert(old_files.started && old_files.count > 1500);
    find_downloads_poll();
    assert(!old_files.running && !old_files.paths && !*noted);
    char files[2][512] = {"assets/images/logo.png", "assets/images/gibt-es-nicht.mp3"};
    old_files.paths = files; old_files.count = 2;
    find_downloads(NULL);
    assert(!strcmp(noted, files[0]));
    *noted = 0; old_files.paths = NULL; old_files.count = 0;
    ApiTrack two[2] = {g_tracks[music_match_title(g_tracks, g_archive_count, "I SWEAR", 1)]};
    snprintf(two[1].title, sizeof(two[1].title), "I SWEAR");
    snprintf(two[1].path, sizeof(two[1].path), KZ_MUSIC_DIR "/I SWEAR [1a2b3c4d].mp3");
    assert(music_match_title(two, 2, "I SWEAR", 1) == 0);
    assert(g_track_count >= 1500 && g_track_count <= g.home_all_total);
    int known = music_match_title(g_tracks, g_track_count, "I SWEAR", 1);
    assert(known >= 0);
    assert(music_match_title(g_tracks, g_track_count, "K Like A Russian", 0) >= 0);
    assert(music_match_title(g_tracks, g_track_count, "K Like A Russian", 1) >= 0);
    assert(music_match_title(g_tracks, g_track_count, "Wrong Side Of The Bed (feat. Juice WRLD)", 0) >= 0);
    const VaultSong song = {.id = "test", .title = "I SWEAR", .categories = 1u << VAULT_RELEASED};
    open_home_song(&song, 0);
    char expected[80];
    snprintf(expected, sizeof(expected), "play %d", known);
    assert(!strcmp(last_command, expected));
    const VaultSong missing = {.id = "missing", .title = "Test title without an audio file"};
    open_home_song(&missing, 0);
    assert(g.tab == TAB_HOME && !strcmp(g.toast, T(S_HOME_NO_AUDIO)));

    set_tab(TAB_LIBRARY, 0);
    g.sel = 0;
    press(PAD_BUTTON_DOWN);
    press(PAD_BUTTON_RIGHT);
    assert(g.sel == 9);
    press(PAD_BUTTON_LEFT);
    assert(g.sel == 1);
    press(PAD_BUTTON_CROSS);
    assert(!strcmp(last_command, "play 1"));
    set_tab(TAB_ALBUMS, 0);
    assert(g.focus == F_LIST && g_browse_n > 0 && g_browse[0].is_dir);
    press(PAD_BUTTON_CROSS);
    assert(g_browse_n > 0 && !g_browse[0].is_dir);
    snprintf(expected, sizeof(expected), "play %d", g_browse[0].track);
    press(PAD_BUTTON_CROSS);
    assert(!strcmp(last_command, expected));
    press(PAD_BUTTON_CIRCLE);
    assert(!strcmp(g.browse_prefix, API_RELEASED_ROOT) && g.browse_sel == 0);

    open_search_editor();
    assert(g.focus == F_PROFILE && profile_menu.editing == EDIT_SEARCH);
    for (int i = 0; i < 19; i++) press(PAD_BUTTON_RIGHT);
    press(PAD_BUTTON_CROSS);
    press(PAD_BUTTON_OPTIONS);
    assert(g.focus == F_LIST && g.filter_n > 0 && !strcmp(g.search_text, "T"));
    snprintf(expected, sizeof(expected), "play %d", g.filter[0]);
    press(PAD_BUTTON_CROSS);
    assert(!strcmp(last_command, expected));
    set_tab(TAB_HOME, 0);
    puts("[preview] Audio catalogue, Home playback, album open/play/back and playable search results OK");
}

static void choose_answer(int answer)
{
    if ((answer ^ game.pick) & 1) press(PAD_BUTTON_RIGHT);
    if ((answer ^ game.pick) & 2) press(PAD_BUTTON_DOWN);
    press(PAD_BUTTON_CROSS);
}

static void check_badge_labels(void)
{
    const int levels[] = {0, 1, 21, 49, 50, INT_MAX};
    const char *expected[] = {"LVL 1", "LVL 1", "LVL 21", "LVL 49", "LVL 50+ MAX", "LVL 50+ MAX"};
    char text[BADGE_TEXT_CAP];
    for (int i = 0; i < 6; ++i) {
        badge_text(levels[i], text);
        assert(!strcmp(text, expected[i]));
    }
    for (int level = 1; level <= 50; ++level) {
        assert(badge_label_fits(level, 111));
        for (int size = 167; size <= 180; ++size)
            assert(badge_label_fits(level, size));
    }
}

static void check_quiz(int result)
{
    const char *bad[] = {"", "-2", "7x", "42\n9", "2147483648", "000000000001"};
    for (int i = 0; i < 6; i++) {
        FILE *f = fopen(XP_FILE, "wb");
        assert(f && fputs(bad[i], f) >= 0 && !fclose(f));
        assert(load_xp() == 0);
    }
    for (int i = 2; i <= 50; i++) {
        xp = 40*i*(i-1)-1;
        assert(level_current() == i-1);
        xp++;
        assert(level_current() == i);
    }
    xp = INT_MAX-10;
    assert(level_award(1000) && load_xp() == INT_MAX && level_current() == 50);
    remove(XP_FILE);
    xp = -1;
    for (unsigned limit = 48000; limit <= 144000; limit += 96000) {
        unsigned sent = 0;
        while (sent < limit) {
            int16_t block[512];
            memset(block, 1, sizeof(block));
            unsigned valid = clip_trim(block, 256, sent, limit);
            assert(valid && valid <= 256);
            for (unsigned i = 0; i < 512; i++) assert(!!block[i] == (i < valid*2));
            sent += valid;
        }
        assert(sent == limit);
    }
    ApiTrack sample[5] = {0};
    for (int i = 0; i < 5; i++) {
        snprintf(sample[i].path, 600, "Original Files/%d.mp3", i);
        snprintf(sample[i].title, 256, "Song %d", i);
    }
    strcpy(sample[4].title, " SONG0 ");
    quiz_enter(sample, 5);
    assert(game.phase == EMPTY && !clip_status);
    quiz_leave();
    remove(SCORE_FILE);
    set_tab(TAB_EXTRAS, 0);
    extras_select(EXTRA_QUIZ);
    EngineStatus before = S;
    last_command[0] = 0;
    press(PAD_BUTTON_CROSS);
    assert(quiz_active() && frame_signature() != frame_signature());
    for (int r = 0; r < 12; r++) {
        Question *q = game.questions+r;
        assert(game.phase == ASK && game.round == r && clip_seconds == 1);
        assert(!strcmp(clip_path, q->path));
        for (int i = 0; i < r; i++) assert(strcmp(q->path,game.questions[i].path));
        for (int i = 0; i < 4; i++)
            for (int j = 0; j < i; j++) assert(strcmp(q->answer[i],q->answer[j]));
        press(PAD_BUTTON_CROSS);
        assert(game.phase == ASK && clip_status == CLIP_PLAYING);
        if (!r) {
            clip_status = CLIP_FAILED;
            press(PAD_BUTTON_CROSS);
            assert(clip_status == CLIP_PLAYING && clip_seconds == 1);
        }
        clip_status = CLIP_DONE;
        if (r == 2) {
            press(PAD_BUTTON_SQUARE);
            assert(clip_seconds == 3 && !strcmp(clip_path,q->path));
            clip_status = CLIP_DONE;
        }
        if (r == 3) {                                   /* zweimal defekt: ohne Strafe weiter */
            clip_status = CLIP_FAILED;
            press(PAD_BUTTON_CROSS);
            assert(game.round == r && clip_status == CLIP_PLAYING);
            clip_status = CLIP_FAILED;
            press(PAD_BUTTON_CROSS);
            assert(game.round == r+1 && game.lives == 2);
            continue;
        }
        choose_answer(q->correct ^ (r == 1 || r > 9));  /* falsch: 1, 10, 11 */
        assert(game.lives == 3-(r >= 1)-(r > 9)-(r > 10));
        assert(game.phase == REVEAL && clip_status == CLIP_IDLE);
        press(PAD_BUTTON_CROSS);
    }
    assert(game.phase == RESULT && load_xp() == 150 && level_current() == 2 && game.previous_level == 1);
    if (result) { remove(XP_FILE); remove(SCORE_FILE); return; }
    assert(game.phase == RESULT && game.score == 150 && game.right == 8 && !game.lives && game.best == 8);
    ambient_for_screen();
    ui_begin_frame(THEME_BG);
    quiz_draw();
    ui_end_frame();
    press(PAD_BUTTON_CIRCLE);
    assert(!quiz_active() && !*last_command && !memcmp(&before,&S,sizeof(S)));
    press(PAD_BUTTON_CROSS);
    assert(game.best == 8);
    clip_status = CLIP_DONE;
    choose_answer(game.questions[0].correct);
    assert(game.score == 20);
    press(PAD_BUTTON_CIRCLE);                         /* Abbruch: keine XP */
    assert(!quiz_active() && !clip_status && load_xp() == 150);
    press(PAD_BUTTON_CROSS);
    clip_status = CLIP_DONE;
    choose_answer(game.questions[0].correct);
    leave_modes();                                          /* Spiel gestartet: ebenfalls keine XP */
    assert(!quiz_active() && load_xp() == 150);
    press(PAD_BUTTON_CROSS);
    for (int i = 0; i < 4; i++) {
        clip_status = CLIP_DONE;
        choose_answer(game.questions[i].correct ^ (i > 0));
        press(i < 3 ? PAD_BUTTON_CROSS : PAD_BUTTON_CIRCLE);   /* O nach dem letzten Leben zaehlt */
    }
    assert(game.phase == RESULT && load_xp() == 170 && game.best == 8);
    press(PAD_BUTTON_CIRCLE);
    assert(!quiz_active() && load_xp() == 170);
    assert(level_award(1330) && load_xp() == 1500 && level_current() == 6);
    remove(XP_FILE);
    remove(SCORE_FILE);
    press(PAD_BUTTON_CROSS);
    for (int i = 0; i < 3; i++) {
        clip_status = CLIP_DONE;
        choose_answer(game.questions[i].correct);
        press(PAD_BUTTON_CROSS);
    }
    press(PAD_BUTTON_RIGHT);
    puts("[preview] Quiz: PCM limits, catalogue, input, retry, 3 lives, skip, XP only when finished and best score OK");
}

#include "preview_party.h"
#include "preview_chat.h"
#include "preview_cup.h"
#include "preview_cards.h"
#include "preview/stress.h"

static void check_stage3(int mode)
{
    set_tab(TAB_EXTRAS, 0);
    extras_select(EXTRA_QUIZ);
    press(PAD_BUTTON_RIGHT);
    assert(extras_selection() == EXTRA_GRID);
    press(PAD_BUTTON_RIGHT);
    assert(extras_selection() == EXTRA_CUP);
    press(PAD_BUTTON_RIGHT);
    assert(extras_selection() == EXTRA_LEVEL);
    press(PAD_BUTTON_DOWN);
    assert(extras_selection() == EXTRA_PACKS);
    press(PAD_BUTTON_RIGHT);
    assert(extras_selection() == EXTRA_PACKS);
    press(PAD_BUTTON_DOWN);
    assert(extras_selection() == EXTRA_CHAT);
    press(PAD_BUTTON_DOWN);
    assert(extras_selection() == EXTRA_CHAT && g.focus == F_MINI);   /* unten geht es in den Mini-Player */
    press(PAD_BUTTON_CIRCLE);
    press(PAD_BUTTON_LEFT);
    assert(extras_selection() == EXTRA_PARTY);
    press(PAD_BUTTON_LEFT);
    assert(extras_selection() == EXTRA_SPACE);
    press(PAD_BUTTON_LEFT);
    assert(extras_selection() == EXTRA_SPACE);
    press(PAD_BUTTON_UP);
    assert(extras_selection() == EXTRA_CARDS);
    press(PAD_BUTTON_RIGHT);
    assert(extras_selection() == EXTRA_PACKS);
    press(PAD_BUTTON_LEFT);
    assert(extras_selection() == EXTRA_CARDS);
    press(PAD_BUTTON_UP);
    assert(extras_selection() == EXTRA_GRID);
    press(PAD_BUTTON_UP);
    assert(extras_selection() == EXTRA_GRID && g.focus == F_NAV);    /* oben in die Leiste */
    press(PAD_BUTTON_DOWN);
    press(PAD_BUTTON_DOWN);
    assert(extras_selection() == EXTRA_CARDS);
    for (int i = EXTRA_LEVEL; i <= EXTRA_SPACE; i++) {
        extras_select(i);
        handle_input(PAD_BUTTON_CROSS, 0, 0);
        assert(extras_active() == i && frame_signature() != frame_signature());
        handle_input(PAD_BUTTON_CIRCLE, 0, 0);
        assert(!extras_active() && g.focus == F_EXTRAS);
    }
    Pad pad = {.handle=1};
    uint32_t press, repeat, held;
    S.state = PLAYER_PLAYING;
    preview_pad_error = -1;
    pad_update(&pad, &press, &repeat, &held);
    assert(!press && !repeat && !held);
    preview_pad_error = 0;
    universe_enter(NULL, 0);
    assert(!universe_queue(NULL, 0, profile_queue, PROFILE_TRACK_MAX));
    extras_select(EXTRA_SPACE);
    handle_input(PAD_BUTTON_CROSS, 0, 0);
    assert(total > 2);
    preview_pad.connected = 1;
    preview_pad.leftStick.x = 228;
    preview_pad.leftStick.y = 128;
    pad_update(&pad, &press, &repeat, &held);
    pad_update(&pad, &press, &repeat, &held);
    assert(target == 1);
    advance_camera(1.0);
    advance_camera(1.1);
    float mid = camera;
    assert(mid > .5f && mid < 1.f);
    handle_input(0, PAD_BUTTON_RIGHT, 0);
    assert(target == 2);
    advance_camera(1.11);
    assert(fabsf(camera-mid) < .0001f);
    advance_camera(1.21);
    assert(camera > 1 && camera < 2);
    universe_move(-1, 0);
    advance_camera(1.22);
    advance_camera(1.53);
    assert(camera == 1);
    universe_move(1, 0);
    handle_input(PAD_BUTTON_CROSS, 0, 0);
    assert(!strcmp(last_command, "play 0") && profile_queue_count == albums[2].count);
    if (mock_mode == REMOTE_SHELL) assert(mock_queue == profile_queue_count);
    for (int i = 0; i < profile_queue_count; i++)
        assert(!strncmp(profile_queue[i].path, albums[2].path, strlen(albums[2].path)));
    handle_input(PAD_BUTTON_CIRCLE, 0, 0);
    extras_select(mode);
    handle_input(PAD_BUTTON_CROSS, 0, 0);
    if (mode == EXTRA_SPACE) {
        for (int i = 0; i < total; i++)
            if (strstr(albums[i].name, "Death Race") || strstr(albums[i].name, "DEATH RACE")) { target = i; break; }
        if (!target) universe_move(0, 1);
    }
    puts("[preview] Navigation, level overview, stick and album queue OK");
}

/* Jeder Katalogtitel muss als Download (Kennung im Dateinamen) dasselbe Cover finden wie im Katalog. */
static void check_saved_covers(void)
{
    int found = 0, linked = 0;
    char url[768], id[128], file[400];
    for (int i = 0; i < g_archive_count; i++) {
        const char *name = strrchr(g_tracks[i].path, '/') + 1;
        snprintf(file, sizeof(file), KZ_MUSIC_DIR "/%.*s [%08x].mp3", (int)(strrchr(name, '.') - name), name, path_tag(g_tracks[i].path));
        const char *path = cover_path(file, id);
        if (cover_index_lookup(path, url, sizeof(url))) found++;
        else { assert(path != file); linked++; }     /* Katalogpfad: Albumcover */
    }
    assert(found + linked == g_archive_count && found > g_archive_count * 9 / 10);
    assert(!strcmp(cover_path(KZ_MUSIC_DIR "/Eigene Datei.mp3", id), KZ_MUSIC_DIR "/Eigene Datei.mp3"));
    printf("[preview] Saved covers: %d by title, %d by catalogue path OK\n", found, linked);
}

#include "preview/home.h"
#include "preview/np_regression.h"
#include "preview/now_playing.h"
#include "preview/radio_sync_sample.h"
#include "preview/grid.h"
#include "preview/pages.h"

const uint32_t *juicebox_preview_home(int *width, int *height, int show_profile)
{
    if (!width || !height || ui_init() < 0) return NULL;
    i18n_init();
    if (getenv("JB_PREVIEW_EN")) i18n_set(LANG_EN);
    if (getenv("JB_LANG")) i18n_set((Lang)atoi(getenv("JB_LANG")));
    if (getenv("JB_DESIGN")) opt.design = atoi(getenv("JB_DESIGN"));
    if (getenv("JB_MOTION")) opt.motion = atoi(getenv("JB_MOTION"));
    options_look();
    ui_ambient_step(0);
    cover_index_init("assets/images/cover-index.tsv");
    cover_pack_init("assets/images/cover-thumbs.bin");
    if (vault_init("assets/images/vault-home.json") <= 0) return NULL;
    g.playing = -1;
    g.home_sel = 0;
    g.home_quick = H_PLAY;
    g.focus = F_HOME;
    rebuild_home();
    home_walk();
    puts("[preview] Home shortcuts and category navigation OK");
    handle_input(PAD_BUTTON_L3, PAD_BUTTON_L3, 0);
    assert(g.focus == F_MINI && g.mini_sel == 2);
    for (int i = 0; i < 3; i++)
        handle_input(PAD_BUTTON_RIGHT, PAD_BUTTON_RIGHT, 0);
    assert(g.mini_sel == 5);
    press(PAD_BUTTON_TOUCH_PAD);
    assert(g.tab == TAB_PLAYER && g.focus == F_LIST);
    set_tab(TAB_HOME, 0);
    puts("[preview] Mini-player queue navigation OK");
    check_audio_navigation();
    g.focus=F_MINI; g.mini_sel=5;
    press(PAD_BUTTON_RIGHT);
    press(PAD_BUTTON_RIGHT);
    assert(g.mini_sel == 7);
    S=(EngineStatus){.radio=1,.state=PLAYER_PLAYING,.index=-1};
    g_radio=(RadioInfo){.title="I SWEAR",.status=1};
    press(PAD_BUTTON_CROSS);
    assert(transfer.running && transfer.done && strstr(transfer.url,MUSIC_AUDIO_URL)==transfer.url);
    assert(strstr(transfer.path, KZ_MUSIC_DIR "/I SWEAR [") == transfer.path);
    poll_download();
    assert(!transfer.running && transfer.result<0 && !*noted);
    for (int rc = 0; rc <= 1; rc++) {                   /* gespeichert oder schon da: beides wird gemerkt */
        *noted = 0; transfer.running = transfer.done = 1; transfer.result = rc;
        poll_download();
        assert(!transfer.running && !strcmp(noted, transfer.path) && transfer.result == rc);
    }
    note_fails = 1; transfer.running = transfer.done = 1; transfer.result = 0;
    poll_download();
    assert(transfer.result < 0);
    note_fails = 0;
    g_radio.ad=1;
    press(PAD_BUTTON_CROSS);
    assert(!transfer.running);
    S=(EngineStatus){.index=0,.state=PLAYER_PLAYING,.count=g_track_count};
    sync_playing();
    press(PAD_BUTTON_CROSS);
    assert(transfer.running && transfer.done && strstr(transfer.url,MUSIC_AUDIO_URL)==transfer.url);
    poll_download();
    g_radio=(RadioInfo){0};
    S=(EngineStatus){0};
    sync_playing();
    puts("[preview] Download routing, FM, ad exclusion and failed request recovery OK");
    set_tab(TAB_HOME, 0);
    vault_audio_map(g_tracks, g_archive_count);
    rebuild_home();
    assert(g.home_total == g_archive_count);
    for (int i=0;i<g.home_count;i++) assert(vault_audio(g.home_tracks[i]) >= 0);
    check_saved_covers();
    if (getenv("JB_SHELL")) mock_mode = REMOTE_SHELL;       /* Hintergrundwiedergabe an */
    int page = show_profile >= PAGE_GRID ? show_profile : 0;
    if (page) show_profile = 0;
    int cards_mode = show_profile >= 27 ? show_profile : 0;
    if (cards_mode) show_profile = 5;
    int cup_mode = show_profile >= 25 ? show_profile : 0;
    if (cup_mode) show_profile = 6;
    int settings = show_profile == 24;
    if (settings) show_profile = 0;
    int chat_screen = show_profile >= 22 ? show_profile : 0;
    if (chat_screen) show_profile = 2;
    int home_mode = show_profile == 0 && !settings && !page;
    int stress = show_profile == 13;
    if (stress) show_profile = 0;
    int result = show_profile == 11;
    int live = show_profile == 12 ? EXTRA_CHAT : show_profile >= 8 && show_profile <= 10 ? show_profile-6 : 0;
    int quiz = show_profile == 6 || result;
    int extras = show_profile == 4;
    int lyrics = show_profile == 3;
    int favorites = show_profile == 21;
    if (favorites) show_profile = 0;
    int radio_mode = show_profile >= 14 ? show_profile : 0;
    int radio = show_profile == 2 || radio_mode;
    show_profile = show_profile == 1;
    RadioInfo sample;
    const char ad_test[] = "{\"is_live\":true,\"now_playing\":{\"is_ad\":true}}";
    assert(!radio_parse(ad_test,strlen(ad_test),&sample) && sample.ad);
    const char song_test[] = "{\"is_live\":true,\"now_playing\":{\"title\":\"Addicted\"}}";
    assert(!radio_parse(song_test,strlen(song_test),&sample) && !sample.ad);
    const char queue_test[] = "{\"is_live\":true,\"queue_preview\":[\"A \\u2014 B\",\"C\",\"D\",\"E\",\"F\",\"G\"],\"total_listeners\":12}";
    assert(!radio_parse(queue_test,strlen(queue_test),&sample) && sample.queued==RADIO_PREVIEW && sample.listeners==12 && !strcmp(sample.queue[4],"F"));
    g_radio = sample;
    char queue_artist[128];
    assert(!strcmp(fm_live_title(0,queue_artist,sizeof queue_artist),"B") && !strcmp(queue_artist,"A") && !strcmp(fm_live_title(1,queue_artist,sizeof queue_artist),"C") && !*queue_artist);
    g_radio = (RadioInfo){0};
    const char *vote_test="{\"is_live\":true,\"now_playing\":{\"title\":\"A\"},\"vote\":{\"active\":true,\"kind\":\"skip\",\"yes\":2,\"votes_needed\":4}}";
    assert(!radio_parse(vote_test,strlen(vote_test),&sample) && sample.vote==VOTE_SKIP && sample.vote_yes==2 && sample.vote_needed==4 && !sample.talking && !sample.dj_in);
    const char wish_test[] = "{\"is_live\":true,\"state\":\"dj_talking\",\"dj_line\":\"On \\u00b7 every 3-4 songs \\u00b7 ~2 until DJ\",\"now_playing\":{\"title\":\"A\"},"
        "\"vote\":{\"active\":true,\"kind\":\"queue\",\"track\":\"Ransom (Remix)\",\"yes\":3,\"no\":1,\"votes_needed\":4,\"seconds_left\":25}}";
    assert(!radio_parse(wish_test,strlen(wish_test),&sample) && sample.vote==VOTE_QUEUE && sample.vote_yes==3 && sample.vote_no==1 && sample.vote_left==25);
    assert(sample.talking && sample.dj_in==2 && !strcmp(sample.vote_track,"Ransom (Remix)"));
    const char stale_test[] = "{\"is_live\":true,\"now_playing\":{\"title\":\"A\",\"elapsed_ms\":10000,\"duration_ms\":200000},\"stale_seconds\":3.5}";
    assert(!radio_parse(stale_test,strlen(stale_test),&sample) && sample.elapsed > 13.4 && sample.elapsed < 13.6);
    ApiTrack two[2] = {{.path="x/a.mp3",.title="Empty (v2)"},{.path="x/b.mp3",.title="Empty",.vault_id="7"}};
    assert(music_match_radio(two,2,"Empty (v1)","") == 1 && music_match_radio(two,2,"Empty (v2)","") == 0);
    assert(music_match_radio(two,2,"Other","") == -1);
    cloud_blocklist_set("{\"blocked\":[\"fakesong\",\"other\"]}");
    assert(cloud_blocked("Fake Song") && !cloud_blocked("Real Song") && !cloud_blocked("Ransom (Remix)"));
    cloud_blocklist_set("{\"blocked\":[]}");
    assert(!cloud_blocked("Fake Song"));
    {
        uint8_t nonce[12] = {1,2,3}, text[100] = "geheim", keep[100];
        memcpy(keep, text, sizeof text);
        cloud_seal(nonce, text, sizeof text);
        assert(memcmp(keep, text, sizeof text));
        cloud_seal(nonce, text, sizeof text);
        assert(!memcmp(keep, text, sizeof text));
    }
    UiTexture test_image = {0};
    unsigned char *png; int bytes;
    assert(avatar_read("assets/images/logo.png",&test_image,&png,&bytes));
    free(png); ui_texture_free(&test_image);
    assert(!avatar_read("assets/images/music-index.json",&test_image,&png,&bytes));
    check_profiles(show_profile);
    if (stress) { check_switches(); check_radio_idle(); check_navigation(0); check_navigation(1); }
    if (live == EXTRA_LEVEL) check_badge_labels();
    if (extras || live == EXTRA_LEVEL) xp = 17000;
    if (extras && getenv("JB_CUP_EN")) i18n_set(LANG_EN);
    if (extras) { set_tab(TAB_EXTRAS, 0); extras_select(getenv("JB_EXTRA") ? atoi(getenv("JB_EXTRA")) : EXTRA_QUIZ); }
    if (live == EXTRA_CHAT) check_chat();
    else if (live == EXTRA_PARTY) check_party();
    else if (live) check_stage3(live);
    if (lyrics) check_lyrics();
    if (cards_mode) check_cards(cards_mode);
    if (cup_mode) check_cup(cup_mode);
    else if (quiz) check_quiz(result);
    if (home_mode) {
        home_fixture();
        const char *paths[COVER_SLOTS];
        char tmp[COVER_SLOTS][128];
        int n=visible_paths(paths,tmp);
        for (int i=0;i<n;++i) if (*paths[i]) bundled_texture(paths[i],&g.visible_covers[i]);
    } else if (live == EXTRA_SPACE) {
        const char *paths[COVER_SLOTS];
        int n = universe_paths(paths, COVER_SLOTS, g.visible_covers);
        for (int i = 0; i < n; i++)
            bundled_texture(paths[i], &g.visible_covers[i]);
        assert(target < n && g.visible_covers[target].px);
    } else for (int i = 0; i < g.home_count; i++)
        bundled_texture(g.home_tracks[i]->cover_key, &g.visible_covers[i]);

    UiTexture current = {0};
    if (!bundled_texture("@id:10-feet-drfl", &current)) return NULL;
    if (lyrics) {
        g.cover = current;
        strcpy(g.cover_for, "@id:10-feet-drfl");
        strcpy(g.playing_path, g.cover_for);
    }
    if (radio && (!radio_mode || radio_mode >= 19)) {
        set_tab(TAB_RADIO, 0);
        S=(EngineStatus){.radio=1,.state=PLAYER_PLAYING,.lag_ms=1500,.pos=6};
        RadioInfo station={.title="Previous",.status=1,.duration=66,.elapsed=65,.sampled_at=1000000};
        radio_sync(&station,1500000);
        assert(radio_elapsed()==64);
        station = (RadioInfo){.title="10 Feet",.status=1,.duration=194,.elapsed=.25,.sampled_at=2000000};
        S.pos=7;
        radio_sync(&station,2000000);
        assert(!strcmp(g_radio.title,"Previous") && fabs(radio_lyric_pos()-64.5)<.001);
        S.pos=8.5;
        radio_sync(&station,3500000);
        assert(!strcmp(g_radio.title,"10 Feet") && radio_elapsed()==.25);
        S.buffering=1;
        radio_sync(&station,4500000);
        assert(radio_elapsed()==.25 && fabs(radio_lyric_pos()-.25)<.001);
        S.buffering=0;
        radio_sync(&station,4600000);
        assert(fabs(radio_lyric_pos()-.35)<.001);
        radio_pos=49.4;
        double worst=0, jump=0, last=0;
        S=(EngineStatus){.radio=1,.state=PLAYER_PLAYING};
        station=(RadioInfo){.title="Gorgeous",.status=1,.duration=163.232};
        for (int i=0;i<(int)(sizeof sync_sample/sizeof *sync_sample);i++) {
            const double *row=sync_sample[i];
            uint64_t at=(uint64_t)((row[0]+100)*1e6);
            S.pos=row[0];
            S.lag_ms=(int)(row[2]*1000);
            station.elapsed=row[1];
            station.sampled_at=at;
            radio_sync(&station,at);
            double error=fm_lyrics_pos()-(row[0]+SYNC_HEARD);
            if (fabs(error)>worst) worst=fabs(error);
            if (i && fabs(error-last)>jump) jump=fabs(error-last);
            last=error;
        }
        printf("[preview] Radio lyrics against recorded audio: worst %.2f s, largest jump %.2f s\n",worst,jump);
        assert(worst<.25 && jump<.15);
        /* Ansage: neuer Titel mit weiterlaufender alter Zeit wartet, bis die Zeit neu beginnt. */
        double line=radio_lyric_pos();
        strcpy(station.title,"Next");
        S.pos+=2; station.elapsed+=2; station.sampled_at+=2000000;
        radio_sync(&station,station.sampled_at);
        assert(!strcmp(g_radio.title,"Gorgeous") && fabs(radio_lyric_pos()-line-2)<.001);
        S.pos+=8; station.elapsed=S.lag_ms/1000.; station.sampled_at+=8000000;
        radio_sync(&station,station.sampled_at);
        assert(!strcmp(g_radio.title,"Next") && fabs(radio_lyric_pos())<.001);
        /* Hoerer springen im Sender weiter: der Wechsel wird erklaert, ein normales Ende nicht. */
        g.toast_frames=0;
        S.pos+=5; station.elapsed+=5; station.sampled_at+=5000000; station.vote=VOTE_SKIP; station.vote_yes=2; station.vote_needed=3;
        radio_sync(&station,station.sampled_at);
        assert(g_radio.vote_needed==3 && !g.toast_frames);
        station.vote=VOTE_NONE; strcpy(station.title,"Skipped");
        S.pos+=5; station.elapsed=S.lag_ms/1000.; station.sampled_at+=5000000;
        radio_sync(&station,station.sampled_at);
        assert(!strcmp(g_radio.title,"Skipped") && g.toast_frames && strstr(g.toast,KZ_TR("Der Sender hat den Titel nach einer Abstimmung gewechselt", "The station changed the track after a listener vote")));
        g.toast_frames=0;
        S.pos+=160; station.elapsed+=160; station.sampled_at+=160000000;
        radio_sync(&station,station.sampled_at);
        strcpy(station.title,"Regular"); S.pos+=2; station.elapsed=S.lag_ms/1000.; station.sampled_at+=2000000;
        radio_sync(&station,station.sampled_at);
        assert(!strcmp(g_radio.title,"Regular") && !g.toast_frames);
        /* Gleicher Titel, andere Aufnahme: ihre Stimmen gehoeren nicht zum Lied davor und umgekehrt. */
        char before[sizeof station.id]; snprintf(before,sizeof before,"%s",station.id);
        strcpy(station.id,"first");
        S.pos+=5; station.elapsed+=5; station.sampled_at+=5000000; station.vote=VOTE_SKIP; station.vote_yes=2; station.vote_needed=3;
        radio_sync(&station,station.sampled_at);
        station.vote=VOTE_NONE; strcpy(station.id,"other");
        S.pos+=5; station.elapsed=S.lag_ms/1000.; station.sampled_at+=5000000;
        radio_sync(&station,station.sampled_at);
        assert(g.toast_frames && strstr(g.toast,KZ_TR("Der Sender hat den Titel nach einer Abstimmung gewechselt", "The station changed the track after a listener vote")));
        g.toast_frames=0; strcpy(station.title,"Third");
        S.pos+=5; station.elapsed=S.lag_ms/1000.; station.sampled_at+=5000000;
        radio_sync(&station,station.sampled_at);
        assert(g.toast_frames && !strstr(g.toast,KZ_TR("Der Sender hat den Titel nach einer Abstimmung gewechselt", "The station changed the track after a listener vote")));
        g.toast_frames=0; *station.id=0; strcpy(station.title,"Late");      /* ID kommt nach: kein Wechsel */
        S.pos+=5; station.elapsed=S.lag_ms/1000.; station.sampled_at+=5000000;
        radio_sync(&station,station.sampled_at); g.toast_frames=0;
        strcpy(station.id,"late-a");
        S.pos+=5; station.elapsed+=5; station.sampled_at+=5000000;
        radio_sync(&station,station.sampled_at);
        assert(!g.toast_frames && !strcmp(g_radio.id,"late-a"));
        *station.id=0;                              /* A, keine ID, dann B: der Wechsel bleibt erkennbar */
        S.pos+=5; station.elapsed+=5; station.sampled_at+=5000000;
        radio_sync(&station,station.sampled_at);
        assert(!g.toast_frames && !strcmp(g_radio.id,"late-a"));
        strcpy(station.id,"late-b");
        S.pos+=5; station.elapsed=S.lag_ms/1000.; station.sampled_at+=5000000;
        radio_sync(&station,station.sampled_at);
        assert(g.toast_frames && !strcmp(g_radio.id,"late-b"));
        g.toast_frames=0;
        {   /* Merken trifft die gesendete Aufnahme, auch bei gleichem Titel */
            RadioInfo was=g_radio; int a=-1,b=-1,mode=ST->radio;
            for (int i=0;i<g_archive_count && b<0;i++) for (int j=i+1;j<g_archive_count && *g_tracks[i].vault_id;j++)
                if (!strcmp(g_tracks[i].title,g_tracks[j].title) && *g_tracks[j].vault_id && strcmp(g_tracks[i].vault_id,g_tracks[j].vault_id)) { a=i; b=j; break; }
            printf("[radio] same title, two recordings: %d %d\n",a,b);
            S.radio=1;
            assert(b>=0 && !now_playing_track());
            {
                g_radio.ad=0; snprintf(g_radio.title,sizeof g_radio.title,"%s",g_tracks[a].title);
                snprintf(g_radio.id,sizeof g_radio.id,"%s",g_tracks[a].vault_id); assert(mini_song()==&g_tracks[a]);
                snprintf(g_radio.id,sizeof g_radio.id,"%s",g_tracks[b].vault_id); assert(mini_song()==&g_tracks[b]);
                char art[sizeof g_radio_art]; radio_art(art,sizeof art);       /* bleibt nach einem Neustart im Verlauf */
                assert(radio_cover_key(art) && radio_cover_key("@radio:X") && !radio_cover_key("http://x") && !radio_cover_key(""));
                printf("[radio] save follows the station ID OK, cover %s\n",art);
            }
            S.radio=mode; g_radio=was;
        }
        assert(other_song("Late","late-a",&(RadioInfo){.title="Late",.id="late-b"}));
        assert(!other_song("Late","",&station) && other_song("Other","",&station));
        g.toast_frames=0; strcpy(station.id,before); strcpy(station.title,"Regular");
        S.pos+=5; station.elapsed=S.lag_ms/1000.; station.sampled_at+=5000000;
        radio_sync(&station,station.sampled_at);
        g.toast_frames=0;
        radio_pos=49.4;
        lyric_offset[0]=49.4-lyric_now; lyric_n=1;
        g_radio = (RadioInfo){.title="10 Feet", .id="preview-live", .artist="Juice WRLD", .album="Death Race for Love",
            .next="Juice WRLD - I SWEAR", .next_title="I SWEAR", .queued=5, .listeners=5,
            .queue={"Juice WRLD \u2014 I SWEAR","Juice WRLD \u2014 Memo","Juice WRLD, Lil Yachty \u2014 Catch Up (with Lil Yachty)","Juice WRLD \u2014 Dark Side","Yung Bans \u2014 Round (feat. Juice WRLD) [v1]"}, .status=1, .duration=194, .elapsed=49, .dj_in=2};
        int swear=music_match_radio(g_tracks,g_archive_count,"I SWEAR","");
        if (swear>=0) {                               /* Favorit als Naechstes: genau ein Hinweis */
            const int own=track_liked(&g_tracks[swear]);
            if (!own) profile_toggle_track(0,&g_tracks[swear],1);
            assert(track_liked(&g_tracks[swear]));
            g.toast_frames=0; fm_tick(0); assert(g.toast_frames && strstr(g.toast,"I SWEAR"));
            g.toast_frames=0; fm_tick(0); assert(!g.toast_frames);
            if (!own) profile_toggle_track(0,&g_tracks[swear],1);
            fm.live=(RadioHistory){0};
            puts("[preview] favorite up next OK");
        }
        strcpy(g_radio.title,"Ransom (Remix)"); assert(!fm_live_unwanted());
        cloud_blocklist_set("{\"blocked\":[\"ransomremix\"]}"); assert(fm_live_unwanted());
        cloud_blocklist_set("{\"blocked\":[]}"); strcpy(g_radio.title,"10 Feet");
        if (getenv("JB_VOTE")) {                      /* 1 ueberspringen, 2 Wunsch */
            g_radio.vote=atoi(getenv("JB_VOTE")); g_radio.vote_yes=2; g_radio.vote_no=1; g_radio.vote_needed=4; g_radio.vote_left=25;
            g_radio.sampled_at=sceKernelGetProcessTime(); g_radio.talking=g_radio.vote==VOTE_QUEUE;
            strcpy(g_radio.vote_track,"Juice WRLD \u2014 All Girls Are The Same (Remix)");
        }
        for (int j=0; j<2; ++j) ui_texture_free(&g.visible_covers[j]);
        assert(bundled_texture("@radio:10 Feet", &g.visible_covers[0]));
        assert(bundled_texture("@radio:I SWEAR", &g.visible_covers[1]));
        np_load_test(fm_lyrics_track(0), NULL, np_sample);
        fm_lyrics_tick();
        assert(fm_mini_lyric());
        fm.focus = RF_LYRICS;
        if (getenv("JB_RADIO_DOWN")) { S.buffering = 1; snprintf(S.msg, sizeof(S.msg), "@failed"); fm.focus = RF_ACTION; }
        if (radio_mode == 19) {
            press(PAD_BUTTON_CROSS);
            assert(np.opened);
            np_update(fm_lyrics_track(0), &g.visible_covers[0], g_radio.title, radio_elapsed());
            assert(np.active >= 0);
            press(PAD_BUTTON_CIRCLE);
            assert(np.closing);
            preview_now = np.closing+200001;
            np_finish_close();
            assert(!np.opened && fm.focus == RF_LYRICS && g.focus == F_RADIO);
            press(PAD_BUTTON_CROSS);
            preview_now += 350000;
            np_update(fm_lyrics_track(0), &g.visible_covers[0], g_radio.title, radio_elapsed());
        }
        if (radio_mode == 20) {
            press(PAD_BUTTON_DOWN);
            assert(fm.focus == RF_CHAT);
        }
    }
    if (radio_mode >= 14 && radio_mode <= 18) {
        set_tab(TAB_RADIO, 0);
        assert(fm.focus == RF_ACTION && !fm_on());
        press(PAD_BUTTON_UP);
        while (fm.focus != RF_LIVE) { int was = fm.focus; press(was < RF_LIVE ? PAD_BUTTON_RIGHT : PAD_BUTTON_LEFT); assert(fm.focus != was); }
        press(PAD_BUTTON_CROSS);
        assert(fm.station == RADIO_LIVE && !fm_on());
        press(PAD_BUTTON_LEFT);
        press(PAD_BUTTON_CROSS);
        fm.focus = RF_STATION;
        assert( fm.station == RADIO_ALL && fm.count == RADIO_QUEUE);
        press(PAD_BUTTON_DOWN);
        assert(fm.focus == RF_ACTION);
        if (radio_mode != 16) {
            press(PAD_BUTTON_CROSS);
            assert(fm.started && fm.count == RADIO_QUEUE);
            for (int i = 0; i < 24; i++) {
                uint64_t key = fm_key(&fm.track);
                assert(!radio_excluded(key));
                int next = fm.queue[0];
                if (!i) S.state = PLAYER_STOPPED;
                if (!i) fm_tick(0);
                else fm_advance();
                assert(fm.started && !strcmp(g_tracks[next].path, fm.track.path));
                assert(radio_excluded(key));
            }
            /* Spiel lief: der Companion ist drei Titel weiter, danach startet die App neu */
            assert(dj_count == 40 && !strcmp(dj_list[1], g_tracks[fm.queue[0]].path));
            fm_engine = 4;
            fm_tick(0);
            assert(fm.started && !strcmp(fm.track.path, dj_list[3]) && fm.count == RADIO_QUEUE);
            for (int i = 0; i < fm.count; i++) assert(strcmp(g_tracks[fm.queue[i]].path, dj_list[3]));
            fm.started = fm.followed = fm.count = 0;
            fm.station = RADIO_LIVE;
            fm_engine = 6;
            fm_tick(0);
            assert(fm.started && fm.station == RADIO_ALL && !strcmp(fm.track.path, dj_list[5]));
            fm_advance();
            uint64_t blocked = fm_key(&fm.track);
            fm.focus = RF_MORE;
            press(PAD_BUTTON_CROSS);
            assert(fm.menu);
            press(PAD_BUTTON_CROSS);
            assert(!fm.menu && radio_excluded(blocked) && fm_key(&fm.track) != blocked);
            assert(radio_history_count() == RADIO_HISTORY);
            fm.focus = RF_MORE;
            press(PAD_BUTTON_DOWN);
            assert(fm.focus == RF_CHAT);
            /* Der Chat bleibt im Radio; X oeffnet keine eigene Seite. */
            handle_input(PAD_BUTTON_CROSS, 0, 0);
            assert(!extras_active() && g.tab == TAB_RADIO);
            if (chat_panel_active()) handle_input(PAD_BUTTON_CIRCLE, 0, 0);
            assert(fm.focus == RF_CHAT);
            handle_input(PAD_BUTTON_LEFT, PAD_BUTTON_LEFT, 0);
            assert(fm.focus >= RF_ACTION && fm.focus < RF_CHAT);
            while (fm.focus != RF_CHAT) handle_input(PAD_BUTTON_RIGHT, PAD_BUTTON_RIGHT, 0);
            puts("[preview] radio -> live chat -> radio OK");
            press(PAD_BUTTON_DOWN);
            assert(fm.focus == RF_HISTORY);
            press(PAD_BUTTON_DOWN);
            printf("[radio] focus: power -> mode -> station -> actions -> chat -> history -> mini\n");
            assert(g.focus == F_MINI);
            press(PAD_BUTTON_CIRCLE);
            press(PAD_BUTTON_CIRCLE);
            assert(g.focus == F_NAV);
            set_tab(TAB_RADIO, 0);
            if (radio_mode == 15) {
                fm.focus = RF_ACTION;
                press(PAD_BUTTON_CROSS);
                assert(!fm_on() && !strcmp(last_command, "stop") && !fm_mini_lyric());
            } else {
                int index = music_match_title(g_tracks, g_archive_count, "10 Feet", 1);
                assert(index >= 0);
                fm.track = g_tracks[index];
                snprintf(fm.track.vault_id, sizeof(fm.track.vault_id), "preview-radio");
                np_load_test(&fm.track, NULL, np_sample);
                assert(lyrics_overlay(&fm.track).synced);
                S.pos = 49.4;
                S.dur = 194;
                fm_lyrics_tick();
                assert(fm_mini_lyric());
                fm.focus = radio_mode == 17 ? RF_HISTORY : RF_ACTION;
                if (radio_mode == 17) {
                    press(PAD_BUTTON_CROSS);
                    assert(fm.expanded);
                    const char *longest[]={"Speed Me Up (feat. Cordae, Oliver Tree & Wiz Khalifa) [v2]",
                        "Where Did You Go (Official Audio) (Eye Contact, Mind Control) [Session Edit]"};
                    for (int i=0;i<2;i++) {          /* echte Titel, laenger als eine Spalte */
                        RadioHistory entry=*radio_history_at(0);
                        entry.key+=1+i;
                        snprintf(entry.title,sizeof entry.title,"%s",longest[i]);
                        radio_history_push(&entry);
                    }
                }
            }
        }
        const char *paths[COVER_SLOTS];
        int n = fm_paths(paths);
        for (int i = 0; i < n; i++) {
            ui_texture_free(&g.visible_covers[i]);
            if (*paths[i]) bundled_texture(paths[i], &g.visible_covers[i]);
        }
        if (fm.started && !g.visible_covers[0].px)
            assert(bundled_texture("@radio:10 Feet", &g.visible_covers[0]));
        fm.changed = 1;
    }
    if (settings) { set_tab(TAB_SETTINGS, 0); g.focus = F_SETTINGS; g.settings_sel = 0;
        for (int i = 1; i < SETTINGS_ITEMS; i++) press(PAD_BUTTON_DOWN);
        assert(g.settings_sel == SETTINGS_ITEMS-1);
        if (getenv("JB_SETTINGS_TOP")) g.settings_sel = 0; }
    if (favorites) {
        for (int i = 0, added = 0; added < 6 && i < g_archive_count; i += 7, added++) {
            ApiTrack t = g_tracks[i];
            if (t.vault_id[0]) snprintf(t.path, sizeof(t.path), "@id:%s", t.vault_id);
            profile_toggle_track(0, &t, 0);
        }
        fav_refresh();
        assert(fav_n >= 2);
        printf("[fav] n=%d\n", fav_n);
        g.tab = TAB_FAVORITES;
        g.focus = F_FAVORITES;
        const char *paths[COVER_SLOTS];
        char tmp[COVER_SLOTS][128];
        int n = visible_paths(paths, tmp);
        for (int i = 0; i < n; ++i) if (*paths[i]) bundled_texture(paths[i], &g.visible_covers[i]);
    }
    if (chat_screen) {
        { FILE *f = fopen(SERVER, "wb"); assert(f); fputs("https://chat.example", f); fclose(f); }
        set_tab(TAB_RADIO, 0);
        g.focus = F_RADIO;
        fm.focus = RF_CHAT;
        chat_enter();
        memset(chat.token, 'a', 64);
        chat.count = 3;
        if (chat_screen == 22) {                       /* voller Verlauf */
            static const char *const say[] = {"yo", "This one is on repeat all week", ":world: :world:",
                                              "Anyone else waiting for the next track on the live radio tonight?"};
            for (int i = 3; i < 20; i++) {
                chat.rows[i] = (ChatLine){i+1, 1700000000+i, 1 + i*3 % 50, "Wave", ""};
                snprintf(chat.rows[i].text, sizeof(chat.rows[i].text), "%s", say[i%4]);
            }
            chat.count = 20;
        }
        chat.rows[0] = (ChatLine){1, 1700000001, 7, "Nova", "Who is listening right now?", 1};
        chat.rows[1] = (ChatLine){2, 1700000002, 3, "Skyline", "Me :world: this one goes hard"};
        chat.rows[2] = (ChatLine){3, 1700000003, 10, "Echo_99", "999 forever!"};
        if (chat_screen == 23) {
            kb_open(SEND_TEXT);
            strcpy(chat.input, "Turn it up :world: Ich h");
            kb_suggest();
            xp = 98000;
            const char *keys = getenv("JB_KEYS");          /* name, sticker */
            if (keys && !strcmp(keys, "name")) kb_open(REGISTER_NAME);
            if (keys && !strcmp(keys, "sticker")) kb_page(PAGE_STICKER);
        }
    }
    const char *tabs[TAB_COUNT];
    for (int i = 0; i < TAB_COUNT; i++) tabs[i] = T(k_tab_ids[i]);
    if (page) {
        page_show(page, &current);
        *width = 1920; *height = 1080;
        return preview_frame;
    }
    if (home_mode) {
        home_capture(&current,tabs);
        np_regression(&current,tabs);
        if (!getenv("JB_HOME_LAYOUT_ONLY") || getenv("JB_NP_LAYOUT_ONLY")) np_capture(&current);
        FILE *f=fopen("build/preview/home_default.bgra","rb"); assert(f);
        assert(fread(preview_frame,4,1920*1080,f)==1920*1080);
        fclose(f);
        *width=1920; *height=1080;
        ui_texture_free(&current);
        return preview_frame;
    }
    if ((cup_mode || extras) && !cards_mode) cards_prefetch();
    if (cards_mode || (cup_mode && *cup_favorite())) cards_load_covers();
    enum { SAMPLES = 300 };
    int64_t timing[SAMPLES];
    double screen_ms[SAMPLES];
    unsigned alloc_before = 0;
    FILE *capture = radio_mode == 18 ? fopen("build/preview/radio_anim.rgb", "wb") : NULL;
    if (radio_mode == 18) assert(capture);
    int warmup = radio_mode == 14 || extras ? 5 : 1;
    for (int i = -warmup; i < SAMPLES; i++) {
        if (i == 0) alloc_before = home_allocations;
        if (radio_mode >= 14 && radio_mode <= 18) preview_now = 20000000+i*16667;
        if (capture && i == 0) {
            fm_advance();
            UiTexture swap = g.visible_covers[0];
            g.visible_covers[0] = g.visible_covers[1];
            g.visible_covers[1] = swap;
            fm.focus = RF_ACTION;
            fm_lyrics_tick();
        }
        LARGE_INTEGER start, end, rate;
        QueryPerformanceFrequency(&rate);
        QueryPerformanceCounter(&start);
        if (!np.opened) {
            ambient_for_screen();
            ui_begin_frame(THEME_BG);
        }
        if (live) extras_draw_live("10 Feet", 154, 194, 2000000+i*16667);
        else if (cards_mode) cards_draw(g.visible_covers);
        else if (cup_mode) cup_draw(&current, &g.visible_covers[0]);
        else if (quiz) quiz_draw();
        else {
        if (!np.opened) {
            draw_shell();
        }
        if (extras || radio) {
            LARGE_INTEGER screen_start, screen_end;
            QueryPerformanceCounter(&screen_start);
            if (extras) extras_draw(1);
            else if (np.opened) np_begin(&np);
            else { draw_radio_tab(); }
            QueryPerformanceCounter(&screen_end);
            if (i >= 0) screen_ms[i] = (screen_end.QuadPart-screen_start.QuadPart)*1000.0/rate.QuadPart;
        } else if (settings) draw_settings_tab(); else if (favorites) draw_favorites_tab(); else if (lyrics) draw_player_tab(); else draw_home_tab();
        if (show_profile == 1) draw_profile();
        const char *line = radio ? fm_mini_lyric() : NULL;
        int playing = !radio || ST->state == PLAYER_PLAYING;
        ui_draw_miniplayer(playing ? &current : NULL, playing ? "10 Feet" : T(S_NOTHING),
                           line || !playing ? "" : "Juice WRLD · Death Race for Love",
                           playing, playing ? 49.4 : 0, playing ? 194 : 0,
                           radio && ST->radio, 0, 0, mini_focus(), radio && mini_liked());
        if (line) ui_draw_miniplayer_lyric(line);
        if (np.opened) np_draw(&np);
        ui_draw_footer(focus_hints(), extra_hints());
        if (radio) chat_overlay_draw();   /* wie in main.c: ueber der Fussleiste */
        }
        QueryPerformanceCounter(&end);
        if (i >= 0) timing[i] = (end.QuadPart - start.QuadPart) * 1000000 / rate.QuadPart;
        ui_end_frame();
        if (capture && i >= 0 && i < 24) {
            const uint32_t *pixels = preview_frame;
            for (int y = 0; y < 270; y++) {
                unsigned char row[480*3];
                for (int x = 0; x < 480; x++) {
                    uint32_t pixel = pixels[(y*4)*1920+x*4];
                    row[3*x] = (unsigned char)(pixel>>16);
                    row[3*x+1] = (unsigned char)(pixel>>8);
                    row[3*x+2] = (unsigned char)pixel;
                }
                assert(fwrite(row, sizeof(row), 1, capture) == 1);
            }
        }
    }
    if (capture) assert(!fclose(capture));
    if (extras || radio) {
        double mean = 0;
        for (int i = 0; i < SAMPLES; i++) mean += screen_ms[i];
        printf("[preview] screen CPU mean %.3f ms, %u allocations in %d warm frames\n",
               mean/SAMPLES, home_allocations-alloc_before, SAMPLES);
    }
    for (int i = 1; i < SAMPLES; i++) {
        int64_t value = timing[i];
        int j = i;
        while (j > 0 && timing[j - 1] > value) { timing[j] = timing[j - 1]; j--; }
        timing[j] = value;
    }
    printf("[preview] CPU render p95 %.2f ms (%d frames, excludes present)\n",
           timing[SAMPLES * 95 / 100 - 1] / 1000.0, SAMPLES);
    *width = 1920;
    *height = 1080;
    extras_leave();
    cup_leave();
    cards_leave();
    quiz_leave();
    assert(!light_value && !motor_value);
    ui_texture_free(&current);
    return preview_frame;
}

int download_note(const char *p){snprintf(noted,sizeof(noted),"%s",p);return !note_fails;} void download_init(void){} const char *download_target_dir(void){return KZ_MUSIC_DIR;}
const char *download_relative_path(const char *path){const char prefix[]=KZ_MUSIC_DIR "/";return !strncmp(path,prefix,sizeof(prefix)-1)?path+sizeof(prefix)-1:path;}
int download_list_saved(ApiTrack **t){
    *t = NULL;
    if (++scan_calls != 1) return 0;
    *t = calloc(1, sizeof(ApiTrack));
    assert(*t);
    strcpy((*t)->path, KZ_MUSIC_DIR "/Local test.mp3");
    strcpy((*t)->title, "Local test");
    return 1;
}
