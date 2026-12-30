/*
 * main.c - JuiceBox: Hauptschleife, Input, Tabs, Katalog- und Cover-Thread.
 *
 * Threads:
 *   Hauptthread  : EGL/GLES2-Rendering (60 FPS ueber VSync), Pad-Input, alle GL-Aufrufe
 *   Audio-Thread : player.c
 *   Katalog      : laedt list-all (oder Cache) in einen eigenen Puffer, Hauptthread uebernimmt ihn
 *   Cover        : laedt JPEGs nach /user/data/kazumusic/covers/, Hauptthread macht daraus Texturen
 *
 * Bedienung: Steuerkreuz bewegt den Fokus (siehe "Fokus-Navigation" weiter unten),
 * X fuehrt aus, O geht zurueck. Direkttasten: Dreieck Next, Quadrat Prev,
 * L1/R1 Tab, L2/R2 Lautstaerke, OPTIONS Shuffle, Touchpad Warteschlange.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <ctype.h>
#include <time.h>
#include <signal.h>
#include <pthread.h>
#include <sys/stat.h>

#include <ps5.h>

#include "theme.h"
#include "net.h"
#include "api.h"
#include "player.h"   /* nur fuer PlayerState */
#include "remote.h"
#include "dlna.h"
#include "core.h"
#include "cred_patch.h"
#include "download.h"
#include "export.h"
#include "browse.h"
#include "ui.h"
#include "log.h"
#include "i18n.h"
#include "discover.h"
#include "explore.h"
#include "cover.h"
#include "text_input.h"
#include "tracker.h"
#include "charts.h"
#include "home.h"
#include <math.h>
#include <limits.h>
#include "lyrics.h"
#include "now_playing.h"
#include "level.h"
#include "extras.h"
#include "chat.h"
#include "jb_trace.inc"
#include "party.h"
#include "quiz.h"
#include "cards.h"
#include "cup.h"
#include "grid.h"
#include "music_api.h"
#include "vault.h"
#include "radio.h"
#include "cloud.h"
#include "update.h"
#include "profile.h"
#include "backup.h"
#include "stats.h"

enum { TAB_HOME, TAB_LIBRARY, TAB_ALBUMS, TAB_FAVORITES, TAB_TRACKER, TAB_CHARTS, TAB_RADIO, TAB_SEARCH, TAB_DOWNLOADS, TAB_PLAYER, TAB_EXTRAS, TAB_SETTINGS, TAB_DISCOVER, TAB_EXPLORE, TAB_COUNT };
static const StrId k_tab_ids[TAB_COUNT] = { S_TAB_HOME, S_TAB_LIBRARY, S_TAB_ALBUMS, S_TAB_FAVORITES, S_TAB_TRACKER, S_TAB_CHARTS, S_TAB_RADIO, S_TAB_SEARCH, S_TAB_DOWNLOADS, S_TAB_PLAYER, S_TAB_EXTRAS, S_TAB_SETTINGS, S_TAB_DISCOVER, S_TAB_DISCOVER };
/* Leiste von links nach rechts. Suche, Player und Song-Archiv (TAB_DISCOVER) erreicht man anders. */
static const struct { int tab, icon; } k_nav[] = {
    {TAB_HOME, UI_ICON_HOME}, {TAB_LIBRARY, UI_ICON_BOOKS}, {TAB_ALBUMS, UI_ICON_ALBUM}, {TAB_FAVORITES, UI_ICON_HEART},
    {TAB_TRACKER, UI_ICON_TRACKER}, {TAB_CHARTS, UI_ICON_TREND}, {TAB_EXPLORE, UI_ICON_STAR}, {TAB_RADIO, UI_ICON_WAVES}, {TAB_EXTRAS, -1},
    {TAB_DOWNLOADS, UI_ICON_FOLDER}, {TAB_SETTINGS, UI_ICON_SLIDERS}};
enum { NAV_COUNT = sizeof(k_nav)/sizeof(*k_nav) };
#define COVER_SLOTS CARDS_COVERS
_Static_assert(COVER_SLOTS >= VAULT_VISIBLE, "Tracker cover capacity");
#define PLAYER_LIST_H 478
static int show_lyrics;
#define LIBRARY_LIST_H 440
#define TRACK_LIST_H 478
#define SEARCH_LIST_H 416
#define SAVED_LIST_H 311

#define VOLUME_STEP      256
#define REPEAT_DELAY     18   /* Frames bis zur Tastenwiederholung */
#define REPEAT_RATE      4    /* Frames zwischen Wiederholungen */

/* ------------------------------------------------------------------ */
/* Katalog                                                             */
/* ------------------------------------------------------------------ */

static ApiTrack    *g_tracks = NULL;
static int          g_track_count = 0, g_archive_count = 0;
static const char **g_titles = NULL;
static const char **g_eras = NULL;

static pthread_mutex_t g_cat_lock;
static int       g_cat_busy = 0;      /* Lader laeuft */
static int       g_cat_ready = 0;     /* Ergebnis wartet auf Uebernahme */

static ApiTrack *g_cat_result = NULL;
static int       g_cat_result_n = 0;


#ifdef KZ_PREVIEW
#define MUSIC_INDEX "assets/images/music-index.json"
#else
#define MUSIC_INDEX JB_APP_DIR "/assets/images/music-index.json"
#endif

static void *catalog_thread(void *arg)
{
    (void)arg;
    ApiTrack *buf = NULL;
    int n = music_load_bundled(MUSIC_INDEX, &buf);
    kz_log("[catalog] Vault audio map rc=%d", n);
    /* The audio map loads without directory access. */
    kz_log("[catalog] prepared=%d local=deferred", n);

    pthread_mutex_lock(&g_cat_lock);
    g_cat_result = buf;
    g_cat_result_n = n;
    g_cat_ready = 1;
    g_cat_busy = 0;
    pthread_mutex_unlock(&g_cat_lock);
    return NULL;
}

static void catalog_start(void)
{
    pthread_mutex_lock(&g_cat_lock);
    if (g_cat_busy || g_cat_ready) { pthread_mutex_unlock(&g_cat_lock); return; }
    g_cat_busy = 1;
    pthread_mutex_unlock(&g_cat_lock);

    if (kz_thread_start(NULL, catalog_thread, NULL, KZ_THREAD_STACK, 1) != 0) {
        pthread_mutex_lock(&g_cat_lock);
        g_cat_busy = 0;
        g_cat_result_n = -1;
        g_cat_ready = 1;
        pthread_mutex_unlock(&g_cat_lock);
    }
}

/* Gibt 1 zurueck, wenn ein neuer Katalog uebernommen wurde. */
static int catalog_poll(int *error_out)
{
    pthread_mutex_lock(&g_cat_lock);
    if (!g_cat_ready) { pthread_mutex_unlock(&g_cat_lock); return 0; }
    ApiTrack *res = g_cat_result;
    int n = g_cat_result_n;
    g_cat_ready = 0;
    g_cat_result = NULL;
    pthread_mutex_unlock(&g_cat_lock);


    if (n < 0) {
        free(res);
        *error_out = n;
        return 0;
    }

    const char **titles = n ? malloc(sizeof(char *) * API_MAX_TRACKS) : NULL;
    const char **eras = n ? malloc(sizeof(char *) * API_MAX_TRACKS) : NULL;
    if (n && (!titles || !eras)) { free(titles); free(eras); free(res); *error_out = -1; return 0; }
    for (int i = 0; i < n; i++) {
        titles[i] = res[i].title;
        eras[i] = res[i].era;
    }

    free(g_tracks); free(g_titles); free(g_eras);
    g_tracks = res;
    g_titles = titles;
    g_eras = eras;
    g_archive_count = g_track_count = n;
    *error_out = 0;
    return 1;
}

/* ------------------------------------------------------------------ */
/* Cover-Thread (nur Dateien, kein GL)                                  */
/* ------------------------------------------------------------------ */

static pthread_mutex_t g_cv_lock;
static pthread_cond_t  g_cv_cond;
#define COVER_WORKERS 3
static char g_cv_req[sizeof(((ApiTrack *)0)->path)];
static int  g_cv_req_pending = 0;
static unsigned g_cv_generation;
static char g_cv_done_for[sizeof(((ApiTrack *)0)->path)];
static UiTexture g_cv_texture;
static int  g_cv_done = 0;
static int  g_cv_quit = 0;
static char g_tile_paths[COVER_SLOTS][sizeof(((ApiTrack *)0)->path)];
static int g_tile_pending[COVER_SLOTS];
static unsigned g_tile_generation;
static int g_tile_next, g_tile_count, g_tile_large = -1;      /* large: Platz mit grosser Flaeche (Startseite) */
static struct { int ready; UiTexture texture; } g_tile_results[COVER_SLOTS];

static int bundled_texture(const char *path, UiTexture *texture)
{
    unsigned char *bytes = NULL;
    int length = 0;
    CoverSource source = cover_read_bundled(path, &bytes, &length);
    if (!source) return 0;
    int ok = ui_texture_from_cover_bytes(bytes, length, texture) == 0;
    free(bytes);
    if (ok) texture->cover_source = source;
    return ok;
}

static int load_cover_once(const char *path, char *file, unsigned size, UiTexture *texture)
{
    if (bundled_texture(path, texture)) return 1;
    CoverSource source = cover_find(path, file, size);
    if (source != COVER_NONE && ui_texture_from_cover_file(file, texture) == 0) {
        texture->cover_source = source;
        return 1;
    }
    return 0;
}

/* Titel in einem Album ohne eigenes Cover bekommen das Album-Cover. */
static void load_cover(const char *path, char *file, unsigned size, UiTexture *texture)
{
    if (load_cover_once(path, file, size, texture)) return;
    const char *relative = download_relative_path(path);
    const char *slash = strrchr(relative, '/');
    if (strncmp(relative, API_RELEASED_ROOT, sizeof(API_RELEASED_ROOT) - 1) || !slash ||
        slash - relative <= (long)sizeof(API_RELEASED_ROOT) - 1) return;
    char album[sizeof(((ApiTrack *)0)->path)];
    snprintf(album, sizeof(album), "%.*s", (int)(slash - relative + 1), relative);
    if (load_cover_once(album, file, size, texture) && texture->cover_source != COVER_ALBUM)
        texture->cover_source = COVER_ALBUM;
}

/* Grosse Flaechen: das Original statt der mitgelieferten 184-Pixel-Miniatur. */
static int load_cover_sharp(const char *path, char *file, unsigned size, UiTexture *texture)
{
    CoverSource source = cover_find(path, file, size);
    if (source == COVER_NONE || ui_texture_from_cover_file(file, texture)) return 0;
    texture->cover_source = source;
    return 1;
}

/* Uebernimmt ein neues Bild, aber nie eine Miniatur ueber dem schon geladenen Original. */
static void cover_take(UiTexture *slot, UiTexture *fresh)
{
    if (slot->px && (!fresh->px || fresh->w < slot->w)) ui_texture_free(fresh);
    else { ui_texture_free(slot); *slot = *fresh; }
    *fresh = (UiTexture){0};
}

static void *cover_thread(void *arg)
{
    (void)arg;
    char path[sizeof(((ApiTrack *)0)->path)], file[600];
    for (;;) {
        pthread_mutex_lock(&g_cv_lock);
        while (!g_cv_req_pending && g_tile_next >= g_tile_count && !g_cv_quit)
            pthread_cond_wait(&g_cv_cond, &g_cv_lock);
        if (g_cv_quit) { pthread_mutex_unlock(&g_cv_lock); break; }
        int tile = -1, large = 1;
        unsigned generation = g_tile_generation;
        if (g_cv_req_pending) {
            snprintf(path, sizeof(path), "%s", g_cv_req);
            g_cv_req_pending = 0;
            generation = g_cv_generation;
        } else {
            while (g_tile_next < g_tile_count && !g_tile_pending[g_tile_next]) g_tile_next++;
            if (g_tile_next >= g_tile_count) {
                pthread_mutex_unlock(&g_cv_lock);
                continue;
            }
            tile = g_tile_next++;
            large = tile == g_tile_large;
            snprintf(path, sizeof(path), "%s", g_tile_paths[tile]);
        }
        pthread_mutex_unlock(&g_cv_lock);

        const int thumb = large && cover_has_bundled(path);
        for (int pass = 0; pass <= thumb; pass++) {          /* erst die Miniatur, dann das Original */
            UiTexture texture = {0};
            if (!pass) load_cover(path, file, sizeof(file), &texture);
            else if (!load_cover_sharp(path, file, sizeof(file), &texture)) break;

            pthread_mutex_lock(&g_cv_lock);
            int wanted = generation == (tile >= 0 ? g_tile_generation : g_cv_generation);
            if (tile >= 0 && wanted) {
                cover_take(&g_tile_results[tile].texture, &texture);
                g_tile_results[tile].ready = 1;
            } else if (wanted) {
                snprintf(g_cv_done_for, sizeof(g_cv_done_for), "%s", path);
                cover_take(&g_cv_texture, &texture);
                g_cv_done = 1;
            }
            pthread_mutex_unlock(&g_cv_lock);
            ui_texture_free(&texture);
            if (!wanted) break;
        }
    }
    return NULL;
}

static void cover_request(const char *path)
{
    pthread_mutex_lock(&g_cv_lock);
    snprintf(g_cv_req, sizeof(g_cv_req), "%s", path);
    g_cv_generation++;
    g_cv_req_pending = 1;
    g_cv_done = 0;
    ui_texture_free(&g_cv_texture);
    pthread_cond_signal(&g_cv_cond);
    pthread_mutex_unlock(&g_cv_lock);
}

/* ------------------------------------------------------------------ */
/* App-Zustand                                                         */
/* ------------------------------------------------------------------ */

enum { F_NAV, F_LIST, F_CONTROLS, F_PROGRESS, F_VOLUME, F_LETTERS, F_SETTINGS, F_DOWNLOADS, F_HOME, F_MINI, F_DISCOVER, F_TRACKER, F_EXPLORE, F_CHARTS, F_EXTRAS, F_RADIO, F_FAVORITES,
       F_PROFILE_ICON, F_PROFILE };
enum { PROFILE_HOME, PROFILE_LISTS, PROFILE_SONGS };
enum { EDIT_PROFILE = 1, EDIT_PLAYLIST, EDIT_SEARCH, EDIT_RENAME };
static struct {
    int page, row, editing, return_focus, adding;
    int key, upper;
    char name[PROFILE_NAME_SIZE];
    unsigned list, revision;
    ApiTrack track;
} profile_menu;
static ApiTrack profile_queue[PROFILE_TRACK_MAX];
static int profile_queue_count;
static unsigned profile_queue_hash;
static unsigned profile_queue_list, profile_queue_owner;

typedef struct {
    int tab;
    int focus;             /* F_* */
    int home_sel, home_quick, home_category, home_count, home_page;
    int home_total, home_all_total, home_rail_count;
    int mini_sel, return_focus;
    int nav;               /* zuletzt gewaehlter Bereich in der Leiste */
    int head;              /* Kopfzeile: 0 Suche, 1 Player, 2 Profil */
    const VaultSong *home_tracks[VAULT_VISIBLE];
    UiTexture visible_covers[COVER_SLOTS];
    int cover_checked[COVER_SLOTS];
    unsigned cover_revision, playing_cover_id;
    int ctrl_sel;          /* 0..4 in der Steuerleiste */
    int sel;               /* Auswahl in der Gesamtliste (Player/Library) */
    int scroll_player;
    int scroll_library;
    int shuffle;
    int repeat;
    int playing;           /* Index des aktuellen Tracks, -1 = keiner */
    char playing_path[sizeof(((ApiTrack *)0)->path)];
    UiTexture cover;
    char cover_for[sizeof(((ApiTrack *)0)->path)];

    /* Search: Buchstabenfilter */
    int letter;            /* 0 = '#', 1..26 = A..Z */
    int *filter;
    int filter_n;
    int filter_sel;
    char search_text[PROFILE_NAME_SIZE];
    int scroll_search;
    const char **filter_titles;
    const char **filter_eras;

    /* Library: Album-/Ordner-Browser */
    char browse_prefix[512];
    char browse_bookmarks[2][512];
    int browse_albums;
    int  browse_sel;
    int  browse_scroll;

    int settings_sel;
    int saved_sel, saved_scroll, saved_count, saved_error;
    int local_queue;
    ApiTrack *saved;
    const char **saved_titles, **saved_albums;
    int cat_error;
    char toast[128];
    int toast_frames;
} App;

static App g;
static RadioInfo g_radio;
static uint32_t cover_hue;

static const char *const radio_stations[] = {"Alle", "Unreleased", "Sessions", "Charts"};
enum { RF_POWER, RF_AUTO, RF_LIVE, RF_STATION, RF_ACTION = RF_STATION+RADIO_STATIONS-1,
       RF_SKIP, RF_LIKE, RF_LYRICS, RF_SAVE, RF_MORE, RF_CHAT, RF_HISTORY, RF_QUEUE, RF_RECENT = RF_QUEUE+RADIO_PREVIEW };
enum { FM_HISTORY_COVERS = 5 };
enum { FM_MENU_BLOCK = 1, FM_MENU_REPORT };
enum { FR_REASONS = 5, FR_MUTE = FR_REASONS, FR_CANCEL, FR_ROWS };      /* Zeilen im Meldefenster */
static struct {
    int station, focus, menu, expanded, started, waiting;
    int pool[API_MAX_TRACKS], pool_count, queue[RADIO_QUEUE], count, followed;
    unsigned revision, rng;
    uint64_t changed, inserted, expanded_at;
    ApiTrack track;
    RadioHistory live;
    int report_row;
    char report_title[sizeof(g_radio.title)], report_artist[sizeof(g_radio.artist)];
    char reported[sizeof(g_radio.title)], muted[sizeof(g_radio.title)];      /* schon gemeldet; nur hier stumm */
} fm;

static int fm_on(void);
static double radio_elapsed(void);
static double radio_lyric_pos(void);
static int fm_paths(const char **paths);
static void fm_advance(void);
static int fm_live_unwanted(void);
static int fm_live_muted(void);
static const ApiTrack *mini_song(void);
static void fm_nudge(int step);
static double fm_lyrics_pos(void);
static char next_radio_art[RADIO_PREVIEW][280];
static char g_radio_art[sizeof(g_radio.title) + sizeof("@radio:")];
static void radio_art(char *out, size_t size);
static int fav_index[PROFILE_TRACK_MAX], fav_n, fav_sel, fav_scroll;
#define BROWSE_MAX 2048
static BrowseEntry  g_browse[BROWSE_MAX];
static int          g_browse_n = 0;
static const char  *g_browse_titles[BROWSE_MAX];
static const char  *g_browse_subs[BROWSE_MAX];
static char         g_browse_titlebuf[BROWSE_MAX][216];
static char         g_browse_subbuf[BROWSE_MAX][20];

static HomeView home;
static unsigned home_data;
static ApiTrack home_last;
static int home_feature_last;
static void home_remember(const ApiTrack *track);
static void home_update(void);
_Static_assert(HS_COUNT <= COVER_SLOTS, "Home cover capacity");
static const char *options_resume_title(void);
static void options_resume_play(void);

static void rebuild_home(void)
{
    const VaultSong *today[VAULT_VISIBLE];
    int historic;
    int count = vault_make_page(VAULT_ALL, 0, today, &historic, &g.home_all_total);
    g.home_rail_count = vault_cover_page(g.home_category, g.home_page,
                                        g.home_tracks, HOME_RAIL, &g.home_total);
    if (!g.home_rail_count && g.home_page > 0) {
        g.home_page = 0;
        g.home_rail_count = vault_cover_page(g.home_category, 0, g.home_tracks, HOME_RAIL, &g.home_total);
    }
    if (g.home_sel >= g.home_rail_count) g.home_sel = g.home_rail_count - 1;
    g.home_count = g.home_rail_count;
    home.recent = count < HOME_NEW ? count : HOME_NEW;
    for (int i = 0; i < HOME_NEW; ++i) home.songs[HS_NEW+i] = i < home.recent ? today[i] : NULL;
    for (int i = 0; i < HOME_RAIL; ++i) home.songs[i] = i < g.home_count ? g.home_tracks[i] : NULL;
    ++home_data;
}

static const VaultSong *home_selection(void)
{
    int f = g.home_quick;
    if (f == H_PLAY || f == H_COVER) return home.songs[HS_HERO];
    if (f >= H_RECENT && f < H_CHART) return home.songs[HS_NEW+f-H_RECENT];
    if (f >= H_CHART && f < H_ALL) return home.songs[HS_CHART+f-H_CHART];
    if ((f == H_LIST || f == H_PREVIEW) && g.home_sel >= 0 && g.home_sel < g.home_count)
        return g.home_tracks[g.home_sel];
    return NULL;
}

static unsigned path_tag(const char *path)
{
    unsigned hash = 2166136261u;
    for (const unsigned char *p = (const unsigned char *)path; *p; p++) hash = (hash ^ *p) * 16777619u;
    return hash;
}

/* Downloads ohne eigenen Treffer im Cover-Index: ueber die Kennung im Dateinamen den
 * Katalogtitel suchen, dessen ID oder Albumordner das Cover liefert. */
static const char *cover_path(const char *path, char by_id[128])
{
    char url[768];
    unsigned tag;
    if (*path != '/') return path;
    download_stem(strrchr(path, '/') + 1, &tag);
    if (!tag || cover_index_lookup(path, url, sizeof(url))) return path;
    for (int i = 0; i < g_archive_count; i++) {
        if (path_tag(g_tracks[i].path) != tag) continue;
        if (!g_tracks[i].vault_id[0]) return g_tracks[i].path;
        snprintf(by_id, 128, "@id:%s", g_tracks[i].vault_id);
        return by_id;
    }
    return path;
}

static int visible_paths(const char **paths, char tracker_paths[][128])
{
    int start, end, rows, count;
    if (extras_active() == EXTRA_SPACE)
        return universe_paths(paths, COVER_SLOTS, g.visible_covers);
    if (cards_active()) return cards_paths(paths, tracker_paths);
    if (*cup_favorite()) {
        snprintf(tracker_paths[0], 128, "@id:%s", cup_favorite());
        paths[0] = tracker_paths[0];
        return 1;
    }
    if (g.tab == TAB_HOME) {
        home_update();
        for (int i = 0; i < HS_COUNT; ++i) paths[i] = home.songs[i] ? home.songs[i]->cover_key : "";
        if (home_feature_last && !*paths[HS_HERO]) paths[HS_HERO] = home_last.path;
        return HS_COUNT;
    }
    switch (g.tab) {
    case TAB_CHARTS:
        return charts_cover_paths(tracker_paths, paths);
    case TAB_TRACKER:
        return tracker_cover_paths(tracker_paths, paths);
    case TAB_EXPLORE:
        return explore_cover_paths(paths);
    case TAB_RADIO:
        return fm_paths(paths);
    case TAB_PLAYER:
        count = g_track_count;
        rows = ui_tracklist_window(PLAYER_LIST_H, count, g.sel, &g.scroll_player);
        start = g.scroll_player;
        break;
    case TAB_LIBRARY:
        count = g_track_count;
        rows = ui_tracklist_window(TRACK_LIST_H, count, g.sel, &g.scroll_library);
        start = g.scroll_library;
        break;
    case TAB_ALBUMS:
        count = g_browse_n;
        rows = ui_tracklist_window(LIBRARY_LIST_H, count, g.browse_sel, &g.browse_scroll);
        start = g.browse_scroll;
        break;
    case TAB_SEARCH:
        count = g.filter_n;
        rows = ui_tracklist_window(SEARCH_LIST_H, count, g.filter_sel, &g.scroll_search);
        start = g.scroll_search;
        break;
    case TAB_FAVORITES:
        count = fav_n;
        rows = ui_tracklist_window(TRACK_LIST_H, count, fav_sel, &fav_scroll);
        start = fav_scroll;
        break;
    case TAB_DOWNLOADS:
        count = g.saved_count;
        rows = ui_tracklist_window(SAVED_LIST_H, count, g.saved_sel, &g.saved_scroll);
        start = g.saved_scroll;
        break;
    default:
        return 0;
    }

    end = start + (rows < COVER_SLOTS ? rows : COVER_SLOTS);
    if (end > count) end = count;
    for (int i = start; i < end; i++) {
        const char *path = "";
        int track = -1;
        switch (g.tab) {
        case TAB_PLAYER:
        case TAB_LIBRARY: track = i; break;
        case TAB_ALBUMS:
            if (!g_browse[i].is_dir) track = g_browse[i].track;
            else if (g.tab == TAB_ALBUMS) path = g_browse[i].path;
            break;
        case TAB_SEARCH: track = g.filter[i]; break;
        case TAB_DOWNLOADS: path = g.saved[i].path; break;
        case TAB_FAVORITES: path = profile_track((unsigned)fav_index[i])->path; break;
        }
        if (track >= 0 && track < g_track_count) {
            path = g_tracks[track].path;
            if (g_tracks[track].vault_id[0]) {
                snprintf(tracker_paths[i-start], 128, "@id:%s", g_tracks[track].vault_id);
                path = tracker_paths[i-start];
            }
        }
        paths[i - start] = cover_path(path, tracker_paths[i - start]);
    }
    return end > start ? end - start : 0;
}

static void sync_visible_covers(void)
{
    const char *paths[COVER_SLOTS];
    char tracker_paths[COVER_SLOTS][128];
    int count = visible_paths(paths, tracker_paths);
    UiTexture previous[COVER_SLOTS] = {0};
    static int last_tab = -1, held;           /* held: Bild 0 gehoert noch zum vorigen Titel */
    pthread_mutex_lock(&g_cv_lock);
    for (int i = 0; i < g_tile_count; i++) {
        if (!g_tile_results[i].ready) continue;
        g.cover_checked[i] = 1;
        if (!i && held) { ui_texture_free(&g.visible_covers[0]); held = 0; }
        cover_take(&g.visible_covers[i], &g_tile_results[i].texture);
        g_tile_results[i].ready = 0;
        if (g.visible_covers[i].px) g.cover_revision++;
    }
    int changed = count != g_tile_count;
    for (int i = 0; i < count && !changed; i++)
        changed = strcmp(paths[i], g_tile_paths[i]) != 0;
    if (changed) {
        int checked[COVER_SLOTS];
        memcpy(previous, g.visible_covers, sizeof(previous));
        memcpy(checked, g.cover_checked, sizeof(checked));
        memset(g.visible_covers, 0, sizeof(g.visible_covers));
        memset(g.cover_checked, 0, sizeof(g.cover_checked));
        memset(g_tile_pending, 0, sizeof(g_tile_pending));
        for (int i = 0; i < count; i++) {
            if (!*paths[i]) continue;
            for (int j = 0; j < g_tile_count; j++) {
                if (!checked[j] || strcmp(paths[i], g_tile_paths[j])) continue;
                g.visible_covers[i] = previous[j];
                previous[j] = (UiTexture){0};
                checked[j] = 0;
                g.cover_checked[i] = 1;
                break;
            }
            g_tile_pending[i] = !g.cover_checked[i] || (g.tab == TAB_HOME && i == HS_HERO);
        }
        /* Radio aus: das blasse Bild bleibt beim Titelwechsel stehen, bis das neue geladen ist. */
        held = g.tab == TAB_RADIO && last_tab == TAB_RADIO && !fm_on() && *paths[0] && !g.cover_checked[0];
        if (held) { g.visible_covers[0] = previous[0]; previous[0] = (UiTexture){0}; }
        for (int i = 0; i < count; i++)
            snprintf(g_tile_paths[i], sizeof(g_tile_paths[i]), "%s", paths[i]);
        g_tile_generation++;
        g_tile_next = 0;
        g_tile_count = count;
        g_tile_large = g.tab == TAB_HOME ? HS_HERO : -1;
    }
    last_tab = g.tab;
    if (changed) pthread_cond_broadcast(&g_cv_cond);
    pthread_mutex_unlock(&g_cv_lock);

    if (changed) {
        for (int i = 0; i < COVER_SLOTS; i++) ui_texture_free(&previous[i]);
        g.cover_revision++;
    }
}

static void rebuild_browse(void)
{
    g_browse_n = browse_list(g_tracks, g_track_count, g.browse_prefix, g_browse, BROWSE_MAX);
    for (int i = 0; i < g_browse_n; i++) {
        if (g_browse[i].is_dir) {
            snprintf(g_browse_titlebuf[i], sizeof(g_browse_titlebuf[i]), "%s", g_browse[i].name);
            snprintf(g_browse_subbuf[i], sizeof(g_browse_subbuf[i]), T(S_BR_ALBUM_N), g_browse[i].count);
            g_browse_subs[i] = g_browse_subbuf[i];
        } else {
            snprintf(g_browse_titlebuf[i], sizeof(g_browse_titlebuf[i]), "%s", g_browse[i].name);
            g_browse_subs[i] = g_tracks[g_browse[i].track].era;
        }
        g_browse_titles[i] = g_browse_titlebuf[i];
    }
    if (g.browse_sel >= g_browse_n) g.browse_sel = g_browse_n ? g_browse_n - 1 : 0;
    if (g.browse_sel < 0) g.browse_sel = 0;
}

static void toast(const char *msg)
{
    snprintf(g.toast, sizeof(g.toast), "%s", msg);
    g.toast_frames = 180;
}

static int contains_casefold(const char *text, const char *query)
{
    const size_t n = strlen(query);
    for (; *text; text++) if (!strncasecmp(text, query, n)) return 1;
    return 0;
}

static void rebuild_filter(void)
{
    free(g.filter); free(g.filter_titles); free(g.filter_eras);
    g.filter = NULL; g.filter_titles = NULL; g.filter_eras = NULL;
    g.filter_n = 0;
    g.filter_sel = 0;
    g.scroll_search = 0;
    if (g_track_count <= 0) return;

    g.filter = malloc(sizeof(int) * (size_t)g_track_count);
    g.filter_titles = malloc(sizeof(char *) * (size_t)g_track_count);
    g.filter_eras = malloc(sizeof(char *) * (size_t)g_track_count);
    if (!g.filter || !g.filter_titles || !g.filter_eras) return;

    for (int i = 0; i < g_track_count; i++) {
        unsigned char c = (unsigned char)g_tracks[i].title[0];
        int match = g.search_text[0] ? contains_casefold(g_tracks[i].title, g.search_text) ||
                                     contains_casefold(g_tracks[i].era, g.search_text) :
                    g.letter == 0 ? !isalpha(c) : toupper(c) == 'A' + g.letter - 1;
        if (match) {
            g.filter[g.filter_n] = i;
            g.filter_titles[g.filter_n] = g_tracks[i].title;
            g.filter_eras[g.filter_n] = g_tracks[i].era;
            g.filter_n++;
        }
    }
}

/* Wiedergabe laeuft in der Engine (Hintergrund-Modul oder lokal), die App sendet nur Befehle. */
#define ST (remote_status())

/* music_load and music_load_bundled reserve API_MAX_TRACKS slots.
 * Only the UI thread owns the local snapshot and the published catalog. */
static void attach_saved(void)
{
    if (!g_tracks || !g_titles || !g_eras) return;
    int count = g.saved_count;
    if (count > API_MAX_TRACKS - g_archive_count) count = API_MAX_TRACKS - g_archive_count;
    for (int i = 0; i < count; ++i) {
        int j = g_archive_count + i;
        g_tracks[j] = g.saved[i];
        g_titles[j] = g_tracks[j].title;
        g_eras[j] = g_tracks[j].era;
    }
    g_track_count = g_archive_count + count;
    if (g.sel >= g_track_count) g.sel = 0;
}

static void download_path(const ApiTrack *t, int snippet, char *out, size_t size)
{
    char name[161];
    snprintf(name, sizeof(name), "%s", t->title);
    for (unsigned char *p=(unsigned char *)name; *p; p++)
        if (*p < 32 || strchr("/\\:*?\"<>|", *p)) *p = '_';
    snprintf(out, size, "%s/%s [%08x]%s", download_target_dir(),
             name[0] && name[0]!='.' ? name : "Song", path_tag(t->path), snippet ? ".mp3" : strrchr(t->path,'.'));
}

static void refresh_saved(void)
{
    ApiTrack *files = NULL;
    int n = download_list_saved(&files);
    g.saved_error = n < 0;
    if (n < 0) return;
    const char **titles = n ? malloc((size_t)n * sizeof(*titles)) : NULL;
    const char **albums = n ? malloc((size_t)n * sizeof(*albums)) : NULL;
    if (n && (!titles || !albums)) { free(titles); free(albums); free(files); g.saved_error = 1; return; }
    const char *selected = g.saved_sel < g.saved_count ? g.saved[g.saved_sel].path : NULL;
    for (int i = 0; i < n; i++) {
        titles[i] = files[i].title;
        albums[i] = files[i].era;
        if (selected && !strcmp(selected, files[i].path)) g.saved_sel = i;
    }
    free(g.saved); free(g.saved_titles); free(g.saved_albums);
    g.saved = files; g.saved_count = n; g.saved_titles = titles; g.saved_albums = albums;
    if (g.saved_sel >= n) g.saved_sel = n ? n - 1 : 0;
    if (g.local_queue && n) remote_set_queue(files, n);
    if (g_tracks && (n || g_track_count != g_archive_count)) {
        attach_saved();
        rebuild_filter();
        rebuild_browse();
        if (!g.local_queue && !profile_queue_count) remote_set_queue(g_tracks, g_track_count);
    }
}

static void play_saved(int index)
{
    if (index < 0 || index >= g.saved_count) return;
    if (g.local_queue && ST->index == index && ST->state != PLAYER_STOPPED) {
        remote_send("toggle");
        return;
    }
    remote_set_queue(g.saved, g.saved_count);
    profile_queue_count = 0;
    g.local_queue = 1;
    remote_send("play %d", index);
}

static void play_index(int i)
{
    if (i < 0 || i >= g_track_count) { kz_log("[play] invalid index %d of %d", i, g_track_count); return; }
    if (g.local_queue || profile_queue_count) remote_set_queue(g_tracks, g_track_count);
    profile_queue_count = 0;
    g.local_queue = 0;
    kz_log("[play] select=%d source=%s", i, music_track_path(g_tracks[i].path) ? "audio API" : "local");
    remote_send("play %d", i);
}

static void play_next(void) { if (fm.started) fm_advance(); else remote_send("next"); }
static void play_prev(void) { if (fm.started) remote_send("seek 0"); else remote_send("prev"); }

static void set_volume(int v)
{
    if (v < 0) v = 0;
    if (v > 32768) v = 32768;
    remote_send("volume %d", v);
}

/* X: anderen Track starten oder Play/Pause umschalten */
static void toggle_or_play(int index)
{
    if (index < 0 || index >= g_track_count) return;
    PlayerState st = (PlayerState)ST->state;
    if (index != g.playing || st == PLAYER_STOPPED) {
        play_index(index);
        return;
    }
    remote_send("toggle");
}

/* Index aus dem Engine-Status uebernehmen (nur gueltig, wenn deren Warteschlange
 * unser Katalog ist) und bei Trackwechsel das Cover anfordern. */
static const ApiTrack *now_playing_track(void)
{
    if (fm.started && remote_radio_active() && ST->state != PLAYER_STOPPED) return &fm.track;
    if (ST->radio || ST->state == PLAYER_STOPPED || ST->index < 0) return NULL;
    if (profile_queue_count)
        return ST->count == profile_queue_count && ST->qhash == profile_queue_hash &&
               ST->index < profile_queue_count ? &profile_queue[ST->index] : NULL;
    if (g.local_queue)
        return ST->index < g.saved_count ? &g.saved[ST->index] : NULL;
    return ST->count == g_track_count && ST->index < g_track_count ? &g_tracks[ST->index] : NULL;       /* gilt auch im Hintergrund */
}

static void sync_playing(void)
{
    int idx = (!ST->radio && !g.local_queue && !profile_queue_count && ST->count == g_track_count) ? ST->index : -1;
    if (idx < 0 || idx >= g_track_count) idx = -1;
    g.playing = idx;
    const ApiTrack *track = now_playing_track();
    char art[128];
    home_remember(track);
    const char *path = track ? track->path : "";
    if (track && track->vault_id[0]) {
        snprintf(art, sizeof(art), "@id:%s", track->vault_id);
        path = art;
    }
    path = cover_path(path, art);
    g_radio_art[0] = 0;
    if (g_radio.status == 1 && g_radio.title[0]) radio_art(g_radio_art, sizeof(g_radio_art));
    if (ST->radio) path = g_radio_art;
    if (strcmp(path, g.playing_path)) {
        kz_log("[play] state=%d queue-index=%d radio=%d cover=%s",
               ST->state, ST->index, ST->radio, *path ? "requested" : "none");
        ui_texture_free(&g.cover);
        g.cover_for[0] = '\0';
        snprintf(g.playing_path, sizeof(g.playing_path), "%s", path);
        if (*path) cover_request(path);
    }
}

/* ------------------------------------------------------------------ */
/* Input                                                               */
/* ------------------------------------------------------------------ */

typedef struct {
    int handle, user;
    uint64_t retry;
    uint32_t prev;
    int hold[32];
} Pad;

static void pad_open(Pad *p)
{
    int user = -1;
    scePadInit();                       /* mehrfach erlaubt; holt einen Fehler beim Start nach */
    if (!sceUserServiceGetForegroundUser(&user) && user > 0) p->user = user;   /* Benutzer gewechselt */
    p->handle = scePadOpen(p->user, 0, 0, NULL);
    if (p->handle < 0) p->handle = scePadGetHandle(p->user, 0, 0);
}

/* pressed: neue Flanke; repeat: Flanke oder Auto-Repeat */
static void pad_update(Pad *p, uint32_t *pressed, uint32_t *repeat, uint32_t *held)
{
    PadData d;
    memset(&d, 0, sizeof(d));
    static int failed;
    int rc = p->handle < 0 ? -1 : scePadReadState(p->handle, &d);
    if (rc < 0) {
        if (!failed) kz_log("[pad] read failed rc=0x%08X", (unsigned)rc);
        failed = 1;
        /* Handle verloren (Controller aus, Benutzerwechsel): alle 2 s neu holen. */
        uint64_t now = sceKernelGetProcessTime();
        if (now >= p->retry) {
            p->retry = now + 2000000;
            if (p->handle >= 0) scePadClose(p->handle);
            pad_open(p);
        }
        *pressed = *repeat = *held = 0;
        p->prev = 0;
        return;
    }
    failed = 0;
    if (extras_active() == EXTRA_SPACE && d.connected)
        universe_stick(d.leftStick.x-128, d.leftStick.y-128, sceKernelGetProcessTime());
    uint32_t b = d.buttons;
    int delay = REPEAT_DELAY, rate = REPEAT_RATE;
    if (chat_panel_active()) {                      /* Tippen: linker Stick wie Steuerkreuz, schnellere Wiederholung */
        delay = 11;
        rate = 3;
        if (d.connected) {
            int x = d.leftStick.x - 128, y = d.leftStick.y - 128;
            /* Loslassen erst deutlich unter der Ausloeseschwelle, sonst prellt der Rand. */
#define STICK(v, bit) if ((v) > (p->prev & (bit) ? 45 : 75)) b |= (bit)
            STICK(-x, PAD_BUTTON_LEFT); STICK(x, PAD_BUTTON_RIGHT);
            STICK(-y, PAD_BUTTON_UP);   STICK(y, PAD_BUTTON_DOWN);
#undef STICK
        }
    }
    *held = b;
    *pressed = b & ~p->prev;
    *repeat = *pressed;
    for (int i = 0; i < 32; i++) {
        uint32_t m = 1u << i;
        if (b & m) {
            p->hold[i]++;
            if (p->hold[i] > delay && ((p->hold[i] - delay) % rate) == 0)
                *repeat |= m;
        } else {
            p->hold[i] = 0;
        }
    }
    p->prev = b;
}

/* ------------------------------------------------------------------ */
/* Fokus-Navigation                                                    */
/* ------------------------------------------------------------------ */
/*
 * Das Steuerkreuz bewegt einen Fokus zwischen den Bereichen:
 *
 *   Kopfzeile:  Suche / Player / Profil
 *   Leiste:     zehn Bereiche nebeneinander (L1 / R1 wechselt ueberall)
 *   Inhalt:     die Seite des Bereichs
 *   Mini-Player und sein Spulbalken
 *
 * Hoch am oberen Ende einer Seite fuehrt in die Leiste, Runter am unteren Ende in den Mini-Player.
 *
 * X fuehrt das fokussierte Element aus, O springt eine Ebene zurueck
 * (Inhalt -> Steuerung/Sidebar). Direkttasten bleiben ueberall aktiv:
 * Dreieck/Quadrat Next/Prev, L1/R1 Tab, L2/R2 Lautstaerke, OPTIONS Shuffle,
 * Touchpad Warteschlange.
 */

static int default_focus(int tab)
{
    switch (tab) {
    case TAB_HOME: return F_HOME;
    case TAB_DISCOVER: return F_DISCOVER;
    case TAB_EXPLORE: return F_EXPLORE;
    case TAB_FAVORITES: return F_FAVORITES;
    case TAB_SEARCH: return F_LETTERS;
    case TAB_TRACKER: return F_TRACKER;
    case TAB_CHARTS: return F_CHARTS;
    case TAB_EXTRAS: return F_EXTRAS;
    case TAB_RADIO: return F_RADIO;
    case TAB_DOWNLOADS: return F_DOWNLOADS;
    case TAB_SETTINGS: return F_SETTINGS;
    default:           return F_LIST;
    }
}

static const char *album_root(void)
{
    for (int i = 0; i < g_track_count; i++)
        if (!strncmp(download_relative_path(g_tracks[i].path), API_RELEASED_ROOT,
                     sizeof(API_RELEASED_ROOT) - 1)) return API_RELEASED_ROOT;
    return "";
}

static void activate_tab(void)
{
    g.focus = default_focus(g.tab);
    if (g.tab == TAB_RADIO) fm.focus = fm_on() ? RF_POWER : RF_ACTION;
}

static void set_tab(int tab, int keep_nav_focus)
{
    int previous = g.tab;
    g.tab = tab;
    for (int i = 0; i < NAV_COUNT; i++) if (k_nav[i].tab == tab) g.nav = i;
    if (previous != g.tab) fm.menu = 0;            /* ein offenes Radio-Menue bleibt nicht im Verborgenen */
    if (previous != g.tab && g.tab == TAB_HOME) home.visit++;
    if (previous != g.tab) kz_log("[nav] %d -> %d sidebar=%d", previous, g.tab, keep_nav_focus);
    if (g.tab == TAB_LIBRARY || g.tab == TAB_ALBUMS) {
        int albums = g.tab == TAB_ALBUMS;
        if (albums != g.browse_albums) {
            snprintf(g.browse_bookmarks[g.browse_albums], sizeof(g.browse_prefix), "%s", g.browse_prefix);
            g.browse_albums = albums;
            const char *path = g.browse_bookmarks[albums];
            snprintf(g.browse_prefix, sizeof(g.browse_prefix), "%s", albums && !*path ? album_root() : path);
            g.browse_sel = g.browse_scroll = 0;
            rebuild_browse();
        }
        if (albums && !g.browse_prefix[0] && *album_root()) {
            snprintf(g.browse_prefix, sizeof(g.browse_prefix), "%s", album_root());
            g.browse_sel = g.browse_scroll = 0;
            rebuild_browse();
        }
    }
    if (g.tab == TAB_TRACKER) tracker_enter();
    if (g.tab == TAB_CHARTS) charts_enter();
    if (g.tab == TAB_DISCOVER) discover_enter(NULL);
    if (g.tab == TAB_EXPLORE && previous != g.tab) explore_enter();
    if (g.tab == TAB_DOWNLOADS) refresh_saved();
    if (!keep_nav_focus) activate_tab();
}

static void nav_step(int step, int keep_nav_focus)
{
    set_tab(k_nav[(g.nav+step+NAV_COUNT)%NAV_COUNT].tab, keep_nav_focus);
}

static void control_activate(int i)
{
    if (g.tab == TAB_DOWNLOADS && (i == 0 || i == 2) && (!g.local_queue)) {
        if (g.saved_count) {
            g.saved_sel = (g.saved_sel + (i == 0 ? -1 : 1) + g.saved_count) % g.saved_count;
            play_saved(g.saved_sel);
        }
        return;
    }
    switch (i) {
    case 0: play_prev(); break;
    case 1:
        if (g.tab == TAB_DOWNLOADS) play_saved(g.local_queue && ST->index >= 0 ? ST->index : g.saved_sel);
        else if (ST->state != PLAYER_STOPPED) remote_send("toggle");
        else play_index(g.sel);
        break;
    case 2: play_next(); break;
    case 3: remote_send("shuffle %d", !ST->shuffle); toast(T(ST->shuffle ? S_T_SHUFFLE_ON : S_T_SHUFFLE_OFF)); break;
    case 4: remote_send("repeat %d", !ST->repeat);   toast(T(ST->repeat ? S_T_REPEAT_ON : S_T_REPEAT_OFF)); break;
    }
}

static void seek_relative(double delta)
{
    if (ST->state == PLAYER_STOPPED || (g.tab == TAB_DOWNLOADS && !g.local_queue)) return;
    double pos = ST->pos + delta;
    if (pos < 0) pos = 0;
    if (ST->dur > 1.0 && pos > ST->dur - 1.0) pos = ST->dur - 1.0;
    remote_send("seek %.1f", pos);
}

static UiTexture avatar;
static unsigned avatar_user, avatar_profile;
static void avatar_path(char *out, size_t size)
{
    snprintf(out, size, JB_DATA_DIR "/avatar-%08x-%u.png", avatar_user, profile_active());
}

static int avatar_read(const char *path, UiTexture *result, unsigned char **bytes, int *length)
{
    long n = kz_file_size(path);
    if (n < 24 || n > 1024 * 1024) return 0;
    FILE *f = fopen(path, "rb");
    if (!f) return 0;
    unsigned char *data = malloc(n);
    int ok = data && fread(data,1,n,f) == (size_t)n && !memcmp(data,"\x89PNG\r\n\x1a\n",8)
        && !memcmp(data+16,data+20,4) && !ui_texture_from_cover_bytes(data,(int)n,result);
    fclose(f);
    if (!ok) { free(data); return 0; }
    *bytes = data;
    *length = (int)n;
    return 1;
}

static void avatar_import(void)
{
    if (!profile_active()) return;
    UiTexture image = {0};
    unsigned char *data;
    int n;
    if (!avatar_read("/data/juicebox/avatar.png", &image, &data, &n)) {
        toast("Quadratisches PNG bis 320 x 320 und 1 MB in /data/juicebox/avatar.png");
        return;
    }
    char target[160], temp[168];
    avatar_path(target,sizeof(target));
    snprintf(temp,sizeof(temp),"%s.tmp",target);
    FILE *f = fopen(temp,"wb");
    int ok = f && fwrite(data,1,n,f) == (size_t)n;
    if (f && fclose(f)) ok = 0;
    free(data);
    if (!ok || rename(temp,target)) {
        remove(temp);
        ui_texture_free(&image);
        toast(T(S_PROFILE_SAVE_ERROR));
        return;
    }
    ui_texture_free(&avatar);
    avatar = image;
    avatar_profile = profile_active();
    profile_menu.revision++;
    toast(KZ_TR("Profilbild gespeichert", "Profile picture saved"));
}

static void draw_avatar(void)
{
    if (avatar_profile != profile_active()) {
        ui_texture_free(&avatar);
        avatar_profile = profile_active();
        char path[160];
        avatar_path(path,sizeof(path));
        int n;
        unsigned char *data;
        if (avatar_profile && avatar_read(path, &avatar, &data, &n)) free(data);
    }
    if (avatar.px) ui_texture(&avatar, UI_W-40,19,24,24,1);
}

static int profile_list_at(int row)
{
    for (unsigned id = 1; id <= profile_list_count(); id++)
        if (profile_list(id)->owner == profile_active() && row-- == 0) return (int)id;
    return -1;
}

static int profile_song_at(int row)
{
    for (unsigned i = 0; i < profile_track_count(); i++) {
        const ProfileTrack *song = profile_track(i);
        if (song->owner == profile_active() && song->list == profile_menu.list && row-- == 0) return (int)i;
    }
    return -1;
}

static int profile_rows(void)
{
    if (profile_menu.page == PROFILE_HOME)
        return (int)profile_count() + (profile_active() ? 5 : 1);
    int rows = profile_menu.page == PROFILE_LISTS;
    if (profile_menu.page == PROFILE_LISTS) {
        for (unsigned id = 1; id <= profile_list_count(); id++)
            rows += profile_list(id)->owner == profile_active();
    } else {
        for (unsigned i = 0; i < profile_track_count(); i++) {
            const ProfileTrack *song = profile_track(i);
            rows += song->owner == profile_active() && song->list == profile_menu.list;
        }
    }
    return rows;
}

static void profile_open(int with_selection)
{
    const ApiTrack *track = NULL;
    const VaultSong *vault_song = NULL;
    if (with_selection && g.focus == F_DOWNLOADS && g.saved_sel < g.saved_count)
        track = &g.saved[g.saved_sel];
    if (with_selection && g.focus == F_LIST) {
        if ((g.tab == TAB_PLAYER || g.tab == TAB_LIBRARY) && g.sel < g_track_count) track = &g_tracks[g.sel];
        if (g.tab == TAB_SEARCH && g.filter_sel < g.filter_n) track = &g_tracks[g.filter[g.filter_sel]];
        if (g.tab == TAB_ALBUMS &&
            g.browse_sel < g_browse_n && !g_browse[g.browse_sel].is_dir)
            track = &g_tracks[g_browse[g.browse_sel].track];
    }
    if (with_selection && g.focus == F_HOME) {
        home_update(); /* A vault refresh may have replaced yesterday's array. */
        vault_song = home_selection();
        if (!vault_song && home_feature_last && (g.home_quick == H_PLAY || g.home_quick == H_COVER))
            track = &home_last;
    }
    profile_menu.track = (ApiTrack){0};
    const char *detail_id = with_selection && g.focus == F_DISCOVER ?
                            discover_profile_song(profile_menu.track.title, sizeof(profile_menu.track.title)) : NULL;
    if (track) profile_menu.track = *track;
    else if (vault_song) {
        snprintf(profile_menu.track.path, sizeof(profile_menu.track.path), "@id:%s", vault_song->id);
        snprintf(profile_menu.track.title, sizeof(profile_menu.track.title), "%s", vault_song->title);
    } else if (detail_id) {
        snprintf(profile_menu.track.path, sizeof(profile_menu.track.path), "@id:%s", detail_id);
    } else if ((track = now_playing_track())) profile_menu.track = *track;
    profile_menu.adding = 0;
    profile_menu.return_focus = g.focus;
    profile_menu.page = PROFILE_HOME;
    profile_menu.row = 0;
    g.focus = F_PROFILE;
}

static void profile_open_collection(void)
{
    const ApiTrack *track = now_playing_track();
    profile_menu.track = track ? *track : (ApiTrack){0};
    profile_menu.adding = 0;
    profile_menu.return_focus = g.focus;
    profile_menu.page = PROFILE_SONGS;
    profile_menu.row = 0;
    g.focus = F_PROFILE;
}

static int vault_audio(const VaultSong *song)
{
    if (!song) return -1;
    for (int i = 0; i < g_archive_count; ++i)
        if (!strcmp(song->id, g_tracks[i].vault_id)) return i;
    int match = music_match_title(g_tracks, g_track_count, song->title,
                                  !!(song->categories & (1u << VAULT_RELEASED)));
    return match;
}

static void profile_play(unsigned index)
{
    const ProfileTrack *selected = profile_track(index);
    if (!selected) return;
    if (selected->owner != profile_active() || selected->list != profile_menu.list) return;
    if (!strncmp(selected->path,"@id:",4) ? vault_audio(vault_song_by_id(selected->path+4)) < 0 :
        (!music_track_path(selected->path) && !music_snippet_path(selected->path) && kz_file_size(selected->path) <= 0)) {
        toast(T(S_PROFILE_UNAVAILABLE));
        return;
    }
    int count = 0, start = -1;
    unsigned hash = 0;
    for (unsigned i = 0; i < profile_track_count(); i++) {
        const ProfileTrack *song = profile_track(i);
        if (song->owner != profile_active() || song->list != profile_menu.list) continue;
        ApiTrack *track = &profile_queue[count];
        if (!strncmp(song->path,"@id:",4)) {
            int match = vault_audio(vault_song_by_id(song->path+4));
            if (match < 0) continue;
            *track = g_tracks[match];
        } else {
            if (!music_track_path(song->path) && !music_snippet_path(song->path) && kz_file_size(song->path) <= 0) continue;
            *track = (ApiTrack){0};
            snprintf(track->path, sizeof(track->path), "%s", song->path);
            snprintf(track->title, sizeof(track->title), "%s", song->title);
        }
        if (i == index) start = count;
        count++;
        hash = engine_hash(track->path, (unsigned)strlen(track->path), hash);
        hash = engine_hash("\n", 1, hash);
    }
    if (start < 0) {
        toast(T(S_PROFILE_UNAVAILABLE));
        return;
    }
    g.local_queue = 0;
    profile_queue_count = count;
    profile_queue_hash = hash;
    profile_queue_list = profile_menu.list;
    profile_queue_owner = profile_active();
    remote_set_queue(profile_queue, count);
    remote_send("play %d", start);
}

/* Entdecken: der Song aus dem Katalog, sonst der beste Treffer nach dem Titel. */
static void explore_play(void)
{
    const char *path = "", *title;
    int released = 0, match = -1;
    title = explore_song(&path, &released);
    for (int i = 0; *path && match < 0 && i < g_track_count; i++) if (!strcmp(path, g_tracks[i].path)) match = i;
    if (match < 0) match = music_match_title(g_tracks, g_track_count, title, released);
    if (match < 0) match = music_match_radio(g_tracks, g_archive_count, title, "");
    if (match >= 0) toggle_or_play(match);
    else toast(T(S_TRACKER_NO_AUDIO));
}

static void explore_play_snippet(void)
{
    ApiTrack *list = malloc(sizeof(*list)*32);
    int start = -1, count = list ? explore_snippets(list, 32, &start) : 0;
    const ApiTrack *now = now_playing_track();
    if (start >= 0 && now && !strcmp(now->path, list[start].path)) remote_send("toggle");
    else if (start >= 0) {
        unsigned hash = 0;
        for (int i = 0; i < count; i++) {
            hash = engine_hash(list[i].path, (unsigned)strlen(list[i].path), hash);
            hash = engine_hash("\n", 1, hash);
        }
        memcpy(profile_queue, list, (size_t)count*sizeof(*list));
        g.local_queue = 0;
        profile_queue_count = count;
        profile_queue_hash = hash;
        profile_queue_owner = (unsigned)-1;
        remote_set_queue(profile_queue, count);
        remote_send("play %d", start);
    } else toast(KZ_TR("Dieses Snippet lässt sich nicht abspielen", "This snippet cannot be played"));
    free(list);
}

static void favorites_input(uint32_t pressed, int move, int cross, int circle);
static void draw_favorites_tab(void);

static void profile_edit(int mode)
{
    profile_menu.editing = mode;
    profile_menu.name[0] = 0;
    profile_menu.key = 0;
    profile_menu.upper = 1;
    profile_menu.revision++;
    kz_log("[profile] name editor opened mode=%d", mode);
}

static int editing_search(void)
{
    return profile_menu.editing == EDIT_SEARCH;
}

static void open_search_editor(void)
{
    set_tab(TAB_SEARCH, 0);
    profile_menu.adding = 0;
    profile_menu.return_focus = g.focus;
    g.focus = F_PROFILE;
    profile_edit(EDIT_SEARCH);
    snprintf(profile_menu.name, sizeof(profile_menu.name), "%s", g.search_text);
}

static void finish_playlist_add(void)
{
    if (!profile_menu.adding) return;
    int result = profile_toggle_track(profile_menu.list, &profile_menu.track, 0);
    toast(T(result == 1 ? S_PROFILE_ADDED : result == 3 ? S_PROFILE_EXISTS : S_PROFILE_SAVE_ERROR));
    profile_menu.adding = 0;
    profile_menu.revision++;
    g.focus = profile_menu.return_focus;
}

static void profile_save_name(void)
{
    int mode = profile_menu.editing;
    if (mode == EDIT_SEARCH) {
        snprintf(g.search_text, sizeof(g.search_text), "%s", profile_menu.name);
        rebuild_filter();
        profile_menu.editing = 0;
        g.focus = g.filter_n ? F_LIST : F_LETTERS;
        return;
    }
    int saved = 0;
    if (mode == EDIT_RENAME) saved = profile_rename(profile_menu.name);
    else if (mode == EDIT_PROFILE) {
        if ((saved = profile_create(profile_menu.name))) profile_menu.row = 0;
    } else {
        int id = profile_create_list(profile_menu.name);
        saved = id > 0;
        if (id > 0) {
            profile_menu.list = (unsigned)id;
            profile_menu.page = PROFILE_SONGS;
            profile_menu.row = 0;
            finish_playlist_add();
        }
    }
    if (saved) profile_menu.editing = 0;
    else toast(mode == EDIT_PLAYLIST ? T(S_PROFILE_SAVE_ERROR) : KZ_TR("Name reserviert, ungültig, vergeben oder Speichern fehlgeschlagen", "Name reserved, invalid, taken, or saving failed"));
    kz_log("[profile] save editor mode=%d result=%d profiles=%u playlists=%u",
           mode, saved, profile_count(), profile_list_count());
    profile_menu.revision++;
}

static const char profile_keys[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-_. ";
/* Hinter den Zeichen: Loeschen und Fertig als eigene Tasten (X genuegt, OPTIONS geht weiter). */
enum { PROFILE_KEY_COLS = 8, PROFILE_KEY_CHARS = sizeof(profile_keys) - 1,
       PROFILE_KEY_DELETE = PROFILE_KEY_CHARS, PROFILE_KEY_DONE, PROFILE_KEY_COUNT };

static void profile_keyboard_input(uint32_t pressed, uint32_t repeat)
{
    int key = profile_menu.key;
    int step = !!(repeat & PAD_BUTTON_RIGHT) - !!(repeat & PAD_BUTTON_LEFT);
    int rows = !!(repeat & PAD_BUTTON_DOWN) - !!(repeat & PAD_BUTTON_UP);
    step += PROFILE_KEY_COLS * rows;
    if (rows > 0 && key < PROFILE_KEY_CHARS && key + PROFILE_KEY_COLS >= PROFILE_KEY_CHARS)
        profile_menu.key = key % PROFILE_KEY_COLS < 3 ? PROFILE_KEY_DELETE : PROFILE_KEY_DONE;
    else if (rows < 0 && key >= PROFILE_KEY_CHARS)
        profile_menu.key = PROFILE_KEY_CHARS - PROFILE_KEY_COLS + (key == PROFILE_KEY_DONE ? 4 : 0);
    else
        profile_menu.key = (key + step + PROFILE_KEY_COUNT) % PROFILE_KEY_COUNT;
    if (pressed & PAD_BUTTON_CIRCLE) {
        if (editing_search()) g.focus = profile_menu.return_focus;
        profile_menu.editing = 0;
    }
    else if (pressed & PAD_BUTTON_OPTIONS) profile_save_name();
    else if (pressed & PAD_BUTTON_L1) profile_menu.upper = !profile_menu.upper;
    else if ((pressed & PAD_BUTTON_CROSS) && profile_menu.key == PROFILE_KEY_DONE) profile_save_name();
    else if (pressed & (PAD_BUTTON_CROSS | PAD_BUTTON_SQUARE)) {
        size_t length = strlen(profile_menu.name);
        int erase = (pressed & PAD_BUTTON_SQUARE) || profile_menu.key == PROFILE_KEY_DELETE;
        if (erase && length) profile_menu.name[length - 1] = 0;
        if (!erase && (pressed & PAD_BUTTON_CROSS) && length + 1 < sizeof(profile_menu.name)) {
            unsigned char c = (unsigned char)profile_keys[profile_menu.key];
            profile_menu.name[length] = profile_menu.upper ? (char)c : (char)tolower(c);
            profile_menu.name[length + 1] = 0;
        }
    }
    if (pressed || step) profile_menu.revision++;
}

static void profile_input(uint32_t pressed, uint32_t repeat)
{
    int *row = &profile_menu.row;
    int page = profile_menu.page;
    if ((repeat & PAD_BUTTON_UP) && *row > 0) (*row)--;
    if ((repeat & PAD_BUTTON_DOWN) && *row + 1 < profile_rows()) (*row)++;
    if (pressed & PAD_BUTTON_CIRCLE) {
        if (page == PROFILE_HOME || profile_menu.adding) { profile_menu.adding = 0; g.focus = profile_menu.return_focus; }
        else profile_menu.page = page == PROFILE_SONGS && profile_menu.list ? PROFILE_LISTS : PROFILE_HOME;
        *row = 0;
    } else if (pressed & PAD_BUTTON_CROSS) {
        if (page == PROFILE_HOME) {
            int base = profile_active() ? 4 : 0;
            if (base && *row == 2) { profile_edit(EDIT_RENAME); }
            else if (base && *row == 3) avatar_import();
            else if (*row == base) profile_edit(EDIT_PROFILE);
            else if (*row > base) {
                if (!profile_switch((unsigned)(*row - base))) toast(T(S_PROFILE_SAVE_ERROR));
                profile_menu.revision++;
                *row = 0;
            } else {
                profile_menu.page = *row == 0 ? PROFILE_SONGS : PROFILE_LISTS;
                profile_menu.list = 0;
                *row = 0;
            }
        } else if (page == PROFILE_LISTS) {
            if (*row == 0) profile_edit(EDIT_PLAYLIST);
            else {
                int id = profile_list_at(*row - 1);
                if (id > 0) {
                    profile_menu.list = (unsigned)id;
                    profile_menu.page = PROFILE_SONGS;
                    *row = 0;
                    finish_playlist_add();
                }
            }
        } else {
            int index = profile_song_at(*row);
            if (index >= 0) profile_play((unsigned)index);
        }
    } else if ((pressed & PAD_BUTTON_TRIANGLE) && page == PROFILE_SONGS) {
        int result = profile_toggle_track(profile_menu.list, &profile_menu.track, 0);
        toast(T(!profile_menu.track.path[0] ? S_PROFILE_NO_TRACK :
                result == 1 ? S_PROFILE_ADDED : result == 3 ? S_PROFILE_EXISTS : S_PROFILE_SAVE_ERROR));
        profile_menu.revision++;
    } else if ((pressed & PAD_BUTTON_SQUARE) && page == PROFILE_SONGS) {
        int index = profile_song_at(*row);
        if (index >= 0) {
            int removed = profile_remove_track((unsigned)index);
            toast(T(removed ? S_PROFILE_REMOVED : S_PROFILE_SAVE_ERROR));
            if (*row && *row >= profile_rows()) (*row)--;
            profile_menu.revision++;
        }
    }
}

static void open_home_song(const VaultSong *song, int details)
{
    int match = vault_audio(song);
    kz_log("[home] id=%s \"%s\" match=%d (%s) details=%d", song->id, song->title, match,
           match >= 0 ? g_tracks[match].path : "keine Audiodatei", details);
    if (!details) {
        if (match >= 0) toggle_or_play(match);
        else toast(T(S_HOME_NO_AUDIO));
        return;
    }
    g.tab = TAB_DISCOVER; g.focus = F_DISCOVER;
    discover_enter(song->id);
}

#include "home.inc"

static void open_queue(void)
{
    if (ST->radio || fm.started) { set_tab(TAB_RADIO, 0); return; }
    if (profile_queue_count && profile_active() == profile_queue_owner) {
        profile_menu.list = profile_queue_list;
        profile_open_collection();
        if (ST->index >= 0 && ST->index < profile_rows()) profile_menu.row = ST->index;
    } else if (g.local_queue) {
        set_tab(TAB_DOWNLOADS, 0);
        if (ST->index >= 0 && ST->index < g.saved_count) g.saved_sel = ST->index;
    } else {
        if (g.playing >= 0) g.sel = g.playing;
        set_tab(TAB_PLAYER, 0);
    }
}

static unsigned audio_revision;
static const ApiTrack *mini_song(void)
{
    const ApiTrack *track = now_playing_track();
    if (track || !ST->radio || !g_radio.title[0] || g_radio.ad) return track;
    static char matched[sizeof(g_radio.title)], album[sizeof(g_radio.album)], id[sizeof(g_radio.id)];
    static int index = -1;
    static unsigned revision;
    if (revision != audio_revision || strcmp(matched,g_radio.title) || strcmp(album,g_radio.album) || strcmp(id,g_radio.id)) {
        revision = audio_revision;
        snprintf(matched,sizeof(matched),"%s",g_radio.title);
        snprintf(album,sizeof(album),"%s",g_radio.album);
        snprintf(id,sizeof(id),"%s",g_radio.id);
        index = -1;                              /* die Sender-ID ist die Vault-ID: genauer als der Titel */
        for (int i = 0; *id && index < 0 && i < g_archive_count; i++) if (!strcmp(g_tracks[i].vault_id,id)) index = i;
        if (index < 0) index = music_match_radio(g_tracks,g_archive_count,matched,album);
    }
    return index >= 0 && index < g_archive_count ? &g_tracks[index] : NULL;
}

static struct {
    pthread_t tid;
    pthread_mutex_t lock;
    int running, done, result;
    char url[2048], path[512];
} transfer = {.lock = PTHREAD_MUTEX_INITIALIZER};

static void *save_audio(void *unused)
{
    (void)unused;
    struct stat st;
    int rc = stat(transfer.path, &st) == 0 ? 1 : net_download_file(transfer.url, transfer.path);
    pthread_mutex_lock(&transfer.lock);
    transfer.result = rc;
    transfer.done = 1;
    pthread_mutex_unlock(&transfer.lock);
    return NULL;
}

static void poll_download(void)
{
    if (!transfer.running) return;
    pthread_mutex_lock(&transfer.lock);
    int done = transfer.done;
    pthread_mutex_unlock(&transfer.lock);
    if (!done) return;
    pthread_join(transfer.tid, NULL);
    transfer.running = 0;
    kz_log("[download] result=%d", transfer.result);
    /* Nicht gemerkt (Speicher voll) waere nicht auffindbar: als Fehler melden, erneut laden holt es nach. */
    if (transfer.result >= 0 && !download_note(transfer.path)) transfer.result = -44;
    toast(transfer.result < 0 ? KZ_TR("Download fehlgeschlagen", "Download failed") :
          transfer.result ? KZ_TR("Bereits gespeichert", "Already saved") : KZ_TR("Gespeichert unter Lokale Dateien", "Saved to Local files"));
    if (transfer.result >= 0 && g.tab == TAB_DOWNLOADS) refresh_saved();
}

static void mini_download(void)
{
    if (transfer.running) { toast(KZ_TR("Ein Download läuft bereits", "A download is already running")); return; }
    const ApiTrack *t = mini_song();
    const int snippet = t && music_snippet_path(t->path);
    if (!t || (!snippet && !music_track_path(t->path))) {
        toast(t && t->path[0]=='/' ? KZ_TR("Bereits lokal gespeichert", "Already saved locally") : KZ_TR("Keine eindeutige Songdatei verfügbar", "No unique song file available"));
        return;
    }
    download_path(t, snippet, transfer.path, sizeof(transfer.path));
    music_file_url(t->path, transfer.url, sizeof(transfer.url), MUSIC_AUDIO);
    transfer.done = 0;
    transfer.running = kz_thread_start(&transfer.tid, save_audio, NULL, KZ_THREAD_STACK, 0) == 0;
    toast(transfer.running ? KZ_TR("Download gestartet", "Download started") : KZ_TR("Download konnte nicht starten", "Could not start the download"));
}

static int track_liked(const ApiTrack *t)
{
    if (!t || !profile_active()) return 0;
    for (unsigned i=0; i<profile_track_count(); i++) {
        const ProfileTrack *item = profile_track(i);
        if (!item->list && item->owner == profile_active() &&
            (!strcmp(item->path,t->path) || (t->vault_id[0] && !strncmp(item->path,"@id:",4) &&
            !strcmp(item->path+4,t->vault_id)))) return 1;
    }
    return 0;
}

static int mini_liked(void) { return track_liked(mini_song()); }

static void mini_save(int playlist)
{
    const ApiTrack *t = mini_song();
    if (!t) { toast(T(S_PROFILE_NO_TRACK)); return; }
    if (!profile_active()) { profile_open(0); profile_edit(EDIT_PROFILE); return; }
    ApiTrack saved = *t;
    if (t->vault_id[0]) snprintf(saved.path, sizeof(saved.path), "@id:%s", t->vault_id);
    if (playlist) {
        profile_open(0);
        profile_menu.adding = 1;
        profile_menu.track = saved;
        profile_menu.page = PROFILE_LISTS;
        return;
    }
    int result = 0;
    if (mini_liked()) {
        for (unsigned i=0; i<profile_track_count(); i++) {
            const ProfileTrack *item = profile_track(i);
            if (!item->list && item->owner == profile_active() &&
                (!strcmp(item->path,t->path) || (t->vault_id[0] && !strncmp(item->path,"@id:",4) &&
                !strcmp(item->path+4,t->vault_id)))) { result = 2*profile_remove_track(i); break; }
        }
    } else result = profile_toggle_track(0,&saved,1);
    profile_menu.revision++;
    toast(T(result == 1 ? S_PROFILE_ADDED : result == 2 ? S_PROFILE_REMOVED : S_PROFILE_SAVE_ERROR));
}

static void play_universe_album(void)
{
    /* Reuse the bounded custom queue. No profile owns a catalogue album. */
    int count = universe_size();
    if (!count || count > PROFILE_TRACK_MAX) { universe_result(0); return; }
    ApiTrack *tracks = malloc((size_t)count * sizeof(*tracks));
    unsigned hash;
    /* Prueft das ganze Album und liefert den Hash; bei laufendem Companion zaehlt dessen Liste unten. */
    if (!tracks || universe_queue(g_tracks, g_archive_count, tracks, count) != count ||
        !engine_album_queue(tracks, count, &hash)) {
        free(tracks);
        universe_result(0);
        return;
    }
    memcpy(profile_queue, tracks, (size_t)count * sizeof(*tracks));
    free(tracks);
    universe_result(1);
    g.local_queue = 0;
    profile_queue_count = count;
    profile_queue_hash = hash;
    profile_queue_owner = (unsigned)-1;
    if (remote_mode() == REMOTE_SHELL) remote_set_queue(profile_queue, count);
    remote_send("play 0");
}

#include "now_playing.inc"
/* Kennt der Cover-Index die Katalog-ID, ist sie treffsicherer als der Titel. */
static void radio_art(char *out, size_t size)
{
    const ApiTrack *found = ST->radio && !g_radio.ad ? mini_song() : NULL;
    char url[768];
    snprintf(out, size, "@id:%s", found ? found->vault_id : "");
    if (!found || !*found->vault_id || !cover_index_lookup(out, url, sizeof(url)))
        snprintf(out, size, "@radio:%s", g_radio.title);
}

/* Andere Aufnahme? Gleichnamige trennt die ID. Kommt sie erst spaeter nach, ist es dieselbe. */
static int other_song(const char *title, const char *id, const RadioInfo *next)
{
    return strcmp(title, next->title) || (*id && *next->id && strcmp(id, next->id));
}

#include "radio_state.inc"
static void draw_header(const char *title, const char *sub);
#include "options.inc"
#include "update_gate.inc"

static void page_input(uint32_t pressed, uint32_t repeat, uint32_t held)
{
    const int UP = (repeat & PAD_BUTTON_UP) != 0;
    const int DOWN = (repeat & PAD_BUTTON_DOWN) != 0;
    const int LEFT = (pressed & PAD_BUTTON_LEFT) != 0;
    const int RIGHT = (pressed & PAD_BUTTON_RIGHT) != 0;
    const int LEFT_R = (repeat & PAD_BUTTON_LEFT) != 0;
    const int RIGHT_R = (repeat & PAD_BUTTON_RIGHT) != 0;
    const int CROSS = (pressed & PAD_BUTTON_CROSS) != 0;
    const int CIRCLE = (pressed & PAD_BUTTON_CIRCLE) != 0;

    /* Chat im Radio: offene Tastatur bekommt alle Tasten. */
    if (g.tab == TAB_RADIO && !np.opened && !extras_active()) {
        if (chat_panel_active()) { chat_panel_input(pressed, repeat); return; }
        if (g.focus == F_RADIO && fm.focus == RF_CHAT && !fm.menu &&
            (pressed & (PAD_BUTTON_CROSS|PAD_BUTTON_SQUARE))) {
            chat_panel_open((pressed & PAD_BUTTON_SQUARE) != 0);
            return;
        }
    }
    if (np.opened) { np_input(RIGHT-LEFT,DOWN-UP,CROSS,CIRCLE,pressed); return; }
    if (extras_active()) {
        if (CIRCLE) extras_leave();
        else if (extras_active() == EXTRA_LEVEL) emblems_input(pressed, repeat);
        else if (extras_active() == EXTRA_PARTY && CROSS && ST->state != PLAYER_STOPPED && !ST->radio)
            remote_send("toggle");
        else if (extras_active() == EXTRA_SPACE) {
            universe_move(RIGHT_R-LEFT_R, DOWN-UP);
            if (CROSS) play_universe_album();
        }
        return;
    }
    if (cup_active()) {
        if (cup_input(pressed, repeat)) {      /* ohne Konto: Anmeldung im Live-Chat */
            cup_leave();
            set_tab(TAB_RADIO, 0);
            g.focus = F_RADIO;
            fm.focus = RF_CHAT;
        }
        return;
    }
    if (cards_active()) {
        int wish = cards_input(pressed, repeat);
        if (wish == CARDS_SIGN_UP) {
            cards_leave();
            set_tab(TAB_RADIO, 0);
            g.focus = F_RADIO;
            fm.focus = RF_CHAT;
        } else if (wish == CARDS_PLAY) {
            int index = vault_audio(vault_song_by_id(cards_song()));
            if (index < 0) toast(T(S_PROFILE_UNAVAILABLE)); else play_index(index);
        }
        return;
    }
    if (quiz_active()) { quiz_input(pressed, repeat); return; }
    if (grid_active()) { grid_input(pressed, repeat); return; }
    if (g.focus == F_EXTRAS && (UP || DOWN || CIRCLE || LEFT_R || RIGHT_R || CROSS)) {
        if (CIRCLE) g.focus = F_NAV;
        else if (UP || DOWN || LEFT_R || RIGHT_R) extras_move(RIGHT_R-LEFT_R, DOWN-UP);
        else if (extras_selection() == EXTRA_PARTY) {
            extras_enter(g_tracks, g_archive_count);
            int ok = !profile_queue_count && !g.local_queue &&
                     !ST->radio && ST->state != PLAYER_STOPPED && now_playing_track();
            party_enter(g_tracks, g_archive_count, ok ? g.playing : -1);
        }
        else if (extras_selection() == EXTRA_CHAT) {   /* der Chat wohnt im Radio */
            set_tab(TAB_RADIO, 0);
            g.focus = F_RADIO;
            fm.focus = RF_CHAT;
        }
        else if (extras_selection() == EXTRA_CUP) cup_enter();
        else if (extras_selection() == EXTRA_GRID) grid_enter();
        else if (extras_selection() == EXTRA_CARDS || extras_selection() == EXTRA_PACKS) cards_enter(extras_selection() == EXTRA_PACKS);
        else if (extras_selection() == EXTRA_QUIZ) quiz_enter(g_tracks, g_archive_count);
        else extras_enter(g_tracks, g_archive_count);
        return;
    }
    if (g.focus == F_PROFILE) {
        if (profile_menu.editing) profile_keyboard_input(pressed, repeat);
        else profile_input(pressed, repeat);
        return;
    }
    if (g.focus == F_PROFILE_ICON) {
        if (LEFT && g.head > 0) g.head--;
        else if (RIGHT && g.head < 2) g.head++;
        else if (CROSS) {
            if (!g.head) open_search_editor();
            else if (g.head == 1) set_tab(TAB_PLAYER, 0);
            else profile_open(0);
        }
        else if (DOWN || CIRCLE) g.focus = F_NAV;
        return;
    }
    if (pressed & PAD_BUTTON_TOUCH_PAD) { open_queue(); return; }
    if ((pressed & PAD_BUTTON_R3) && g.focus != F_TRACKER) {
        profile_open(1);
        return;
    }

    const uint32_t search_buttons = PAD_BUTTON_L2 | PAD_BUTTON_R2;
    if ((held & search_buttons) == search_buttons) {
        if (pressed & search_buttons) open_search_editor();
        return;
    }

    /* Direkttasten: L1/R1 wechseln ueberall den Bereich */
    if (pressed & (PAD_BUTTON_L1 | PAD_BUTTON_R1)) {
        nav_step((pressed & PAD_BUTTON_R1) ? 1 : -1, g.focus == F_NAV);
        return;
    }
    if (pressed & PAD_BUTTON_L3) {
        if (g.focus == F_MINI) g.focus = g.return_focus;
        else {
            g.return_focus = g.focus;
            g.mini_sel = 2;
            g.focus = F_MINI;
        }
        return;
    }
    if (g.focus == F_DISCOVER) {
        if (discover_input(pressed, repeat)) set_tab(k_nav[g.nav].tab, 0);
        return;
    }
    if (g.focus == F_EXPLORE) {
        switch (explore_input(pressed, repeat)) {
        case EXPLORE_BACK: g.focus = F_NAV; break;
        case EXPLORE_PLAY: explore_play(); break;
        case EXPLORE_SNIPPET: explore_play_snippet(); break;
        case EXPLORE_ARCHIVE: g.tab = TAB_DISCOVER; g.focus = F_DISCOVER; discover_enter(NULL); break;
        }
        return;
    }
    if (g.focus == F_CHARTS) {
        int action = charts_input(pressed, repeat);
        if (action == CHARTS_BACK) g.focus = F_NAV;
        if (action == CHARTS_PLAY) {
            int index = charts_audio_index(g_tracks, g_track_count);
            if (index >= 0) toggle_or_play(index);
            else toast(T(S_TRACKER_NO_AUDIO));
        }
        return;
    }
    if (g.focus == F_TRACKER) {
        int action = tracker_input(pressed, repeat);
        if (action == TRACKER_BACK) g.focus = F_NAV;
        if (action == TRACKER_SONG_MENU) {
            g.tab = TAB_DISCOVER; g.focus = F_DISCOVER;
            discover_enter(tracker_song_id());
        }
        if (action == TRACKER_PLAY) {
            int index = tracker_audio_index(g_tracks, g_track_count);
            if (index >= 0) toggle_or_play(index);
            else toast(T(S_TRACKER_NO_AUDIO));
        }
        return;
    }
    if (g.tab == TAB_PLAYER && (pressed & PAD_BUTTON_TRIANGLE)) {
        show_lyrics = !show_lyrics;
        g.focus = F_LIST;
        return;
    }
    /* Im Radio gleichen Viereck/Dreieck den Lyrics-Takt ab statt Shuffle/Weiter. */
    if (g.focus == F_RADIO && ST->radio && (pressed & (PAD_BUTTON_SQUARE|PAD_BUTTON_TRIANGLE))) {
        fm_nudge((pressed & PAD_BUTTON_SQUARE) ? 1 : -1);
        return;
    }
    if (g.focus == F_FAVORITES && (pressed & PAD_BUTTON_SQUARE)) {
        favorites_input(pressed, 0, 0, 0);
        return;
    }
    if (g.focus != F_HOME && g.focus != F_LETTERS && g.focus != F_DOWNLOADS && g.focus != F_FAVORITES && (pressed & PAD_BUTTON_TRIANGLE)) control_activate(2);
    if (pressed & PAD_BUTTON_SQUARE) {
        if (g.focus == F_HOME && home_card_switch()) {}
        else if (g.focus == F_HOME && g.cat_error < 0) catalog_start();
        else control_activate(0);
    }
    if (pressed & PAD_BUTTON_OPTIONS)  control_activate(3);

    /* L2/R2 blaettern in jeder Liste, die Lautstaerke aendern sie nur am Player und im Radio. */
    const int PAGE = 8 * (!!(pressed & PAD_BUTTON_R2) - !!(pressed & PAD_BUTTON_L2));
    if (PAGE && (g.focus == F_FAVORITES || g.focus == F_DOWNLOADS || (g.focus == F_LIST && g.tab != TAB_PLAYER))) {
        int *sel = g.focus == F_FAVORITES ? &fav_sel : g.focus == F_DOWNLOADS ? &g.saved_sel : g.tab == TAB_SEARCH ? &g.filter_sel :
                   g.tab == TAB_ALBUMS ? &g.browse_sel : &g.sel;
        int count = g.focus == F_FAVORITES ? fav_n : g.focus == F_DOWNLOADS ? g.saved_count : g.tab == TAB_SEARCH ? g.filter_n :
                    g.tab == TAB_ALBUMS ? g_browse_n : g_track_count;
        *sel += PAGE;
        if (*sel >= count) *sel = count-1;
        if (*sel < 0) *sel = 0;
        return;
    }
    if ((g.focus == F_RADIO || g.focus == F_MINI || g.focus == F_CONTROLS || g.focus == F_PROGRESS || g.focus == F_VOLUME ||
         (g.focus == F_LIST && g.tab == TAB_PLAYER)) && (held & (PAD_BUTTON_L2 | PAD_BUTTON_R2))) {
        int v = ST->volume;
        if (held & PAD_BUTTON_L2) v -= VOLUME_STEP;
        if (held & PAD_BUTTON_R2) v += VOLUME_STEP;
        set_volume(v);
    }

    switch (g.focus) {
    case F_FAVORITES:
        favorites_input(pressed, DOWN-UP, CROSS, CIRCLE);
        break;
    case F_RADIO:
        fm_input(RIGHT_R-LEFT_R, DOWN-UP, CROSS, CIRCLE);
        break;
    case F_HOME:
        home_update();
        home_input(pressed, RIGHT_R-LEFT_R, DOWN-UP);
        break;
    case F_MINI:
        {
            if (g.mini_sel == NP_SEEK) {
                if (LEFT_R || RIGHT_R) seek_relative((RIGHT_R-LEFT_R)*options_seek_step());
                if (UP) { g.mini_sel = 2; break; }
                if (CROSS) { control_activate(1); break; }
            } else {
                if (LEFT && g.mini_sel != NP_MINI) g.mini_sel=g.mini_sel ? g.mini_sel-1 : NP_MINI;
                if (RIGHT && g.mini_sel == NP_MINI) g.mini_sel=0;
                else if (RIGHT && g.mini_sel < 8) g.mini_sel++;
                if (DOWN) g.mini_sel = NP_SEEK;
            }
        }
        if (CROSS) {
            if (g.mini_sel == NP_MINI) { np_open(); return; }
            if (g.mini_sel == 8) open_queue();
            else if (g.mini_sel == 7) mini_download();
            else if (g.mini_sel >= 5) mini_save(g.mini_sel == 6);
            else {
                const int commands[] = {3, 0, 1, 2, 4};
                control_activate(commands[g.mini_sel]);
            }
        }
        if (CIRCLE || UP) g.focus = g.return_focus;
        break;
    case F_NAV:
        if (UP) g.focus = F_PROFILE_ICON;
        else if (LEFT_R || RIGHT_R) nav_step(RIGHT_R-LEFT_R, 1);
        else if (DOWN || CROSS) activate_tab();
        break;
    case F_PROFILE_ICON: case F_PROFILE:
        break;

    case F_LIST:
        if (g.tab == TAB_SEARCH) {
            if (UP && g.filter_sel == 0) { g.focus = F_LETTERS; break; }
            if (UP) g.filter_sel--;
            if (DOWN && g.filter_sel + 1 < g.filter_n) g.filter_sel++;
            if (CROSS && g.filter_n > 0) {
                g.sel = g.filter[g.filter_sel];
                toggle_or_play(g.sel);
            }
            if (CIRCLE) g.focus = F_NAV;
        } else if (g.tab == TAB_LIBRARY) {
            int step = DOWN - UP + 8 * (RIGHT_R - LEFT_R);
            g.sel += step;
            if (g.sel >= g_track_count) g.sel = g_track_count - 1;
            if (g.sel < 0) g.sel = 0;
            if (CROSS && g_track_count) toggle_or_play(g.sel);
            if (CIRCLE) g.focus = F_NAV;
        } else if (g.tab == TAB_ALBUMS) {
            if (UP && g.browse_sel > 0) g.browse_sel--;
            if (DOWN && g.browse_sel + 1 < g_browse_n) g.browse_sel++;
            if (CROSS && g_browse_n > 0) {
                BrowseEntry *e = &g_browse[g.browse_sel];
                if (e->is_dir) {
                    kz_log("[browse] open album/folder=%s tracks=%d", e->name, e->count);
                    snprintf(g.browse_prefix, sizeof(g.browse_prefix), "%s", e->path);
                    g.browse_sel = 0; g.browse_scroll = 0;
                    rebuild_browse();
                } else { g.sel = e->track; toggle_or_play(g.sel); }
            }
            if (LEFT || CIRCLE) {
                if (g.browse_prefix[0] && (g.tab != TAB_ALBUMS || strcmp(g.browse_prefix, album_root()))) {
                    char up[512];
                    char child[sizeof(g.browse_prefix)];
                    snprintf(child, sizeof(child), "%s", g.browse_prefix);
                    browse_parent(g.browse_prefix, up, sizeof(up));
                    snprintf(g.browse_prefix, sizeof(g.browse_prefix), "%s", up);
                    g.browse_sel = 0; g.browse_scroll = 0;
                    rebuild_browse();
                    for (int i = 0; i < g_browse_n; i++) {
                        if (!strcmp(g_browse[i].path, child)) { g.browse_sel = i; break; }
                    }
                } else g.focus = F_NAV;
            }
        } else if (show_lyrics && g.tab == TAB_PLAYER) {
            lyrics_scroll(DOWN - UP);
            if (LEFT) { g.focus = F_CONTROLS; g.ctrl_sel = 4; }
            if (CIRCLE) g.focus = F_NAV;
        } else { /* TAB_PLAYER: flache Gesamtliste */
            if (UP && g.sel > 0) g.sel--;
            if (DOWN && g.sel + 1 < g_track_count) g.sel++;
            if (CROSS) toggle_or_play(g.sel);
            if (LEFT) { g.focus = F_CONTROLS; g.ctrl_sel = 4; }
            if (CIRCLE) g.focus = F_NAV;
        }
        break;

    case F_CONTROLS:
        if (LEFT && g.ctrl_sel > 0) g.ctrl_sel--;
        if (RIGHT) { if (g.ctrl_sel < 4) g.ctrl_sel++; else g.focus = g.tab == TAB_DOWNLOADS ? F_DOWNLOADS : F_LIST; }
        if (UP)   g.focus = F_PROGRESS;
        if (DOWN) g.focus = F_VOLUME;
        if (CROSS) control_activate(g.ctrl_sel);
        if (CIRCLE) g.focus = F_NAV;
        break;

    case F_PROGRESS:
        if (LEFT)  seek_relative(-options_seek_step());
        if (RIGHT) seek_relative(+options_seek_step());
        if (DOWN || CIRCLE) g.focus = F_CONTROLS;
        if (CROSS) control_activate(1);
        break;

    case F_VOLUME:
        if (LEFT_R)  set_volume(ST->volume - 32768 / 20);
        if (RIGHT_R) set_volume(ST->volume + 32768 / 20);
        if (UP || CIRCLE) g.focus = F_CONTROLS;
        if (DOWN) { g.return_focus = F_VOLUME; g.mini_sel = 5; g.focus = F_MINI; }   /* Herz, Playlist, Download */
        break;

    case F_LETTERS:
        if (pressed & PAD_BUTTON_TRIANGLE) { open_search_editor(); break; }
        if (g.search_text[0] && (LEFT_R || RIGHT_R)) {
            g.search_text[0] = 0;
            rebuild_filter();
        }
        if (LEFT_R)  { if (g.letter > 0) { g.letter--; rebuild_filter(); } }
        if (RIGHT_R && g.letter < 26) { g.letter++; rebuild_filter(); }
        if ((DOWN || CROSS) && g.filter_n > 0) g.focus = F_LIST;
        if (CIRCLE) g.focus = F_NAV;
        break;

    case F_DOWNLOADS:
        if (UP && g.saved_sel > 0) g.saved_sel--;
        if (DOWN && g.saved_sel + 1 < g.saved_count) g.saved_sel++;
        if (CROSS) play_saved(g.saved_sel);
        if (pressed & PAD_BUTTON_TRIANGLE) export_start();
        if (LEFT) { g.focus = F_CONTROLS; g.ctrl_sel = 1; }
        if (CIRCLE) g.focus = F_NAV;
        break;
    case F_SETTINGS:
        options_input(pressed, RIGHT_R-LEFT_R, DOWN-UP);
        break;
    }
}

/* Alles, was Hoch und Runter auf einer Seite bewegen koennen. */
static uint64_t page_cursor(void)
{
    const int64_t v[] = {g.focus, g.tab, g.home_quick, g.home_sel, g.home_page, g.sel, g.browse_sel, g.filter_sel, g.saved_sel,
        g.settings_sel, g.ctrl_sel, fav_sel, fm.focus, fm.menu*16+fm.report_row, extras_selection(), charts_revision(), tracker_revision(),
        discover_revision(), explore_revision(), lyrics_revision(), chat_revision(), opt_state.armed};
    uint64_t h = 1469598103934665603ULL;
    for (size_t i = 0; i < sizeof(v)/sizeof(*v); i++) { h ^= (uint64_t)v[i]; h *= 1099511628211ULL; }
    return h;
}

static void handle_input(uint32_t pressed, uint32_t repeat, uint32_t held)
{
    const uint32_t edge = pressed & (PAD_BUTTON_UP|PAD_BUTTON_DOWN);
    int page = edge && !np.opened && !extras_active() && !cup_active() && !cards_active() && !quiz_active() && !grid_active() &&
               !chat_panel_active() && g.focus != F_NAV && g.focus != F_MINI && g.focus != F_PROFILE && g.focus != F_PROFILE_ICON;
    uint64_t before = page ? page_cursor() : 0;
    page_input(pressed, repeat, held);
    /* Nur ein neuer Druck verlaesst die Seite: wer Hoch gedrueckt haelt, bleibt am Listenanfang stehen. */
    if (!page || before != page_cursor()) return;
    if ((g.focus == F_TRACKER && tracker_loading()) || (g.focus == F_DISCOVER && discover_loading())) return;   /* Eingabe wartet auf die Antwort */
    if (edge & PAD_BUTTON_UP) g.focus = F_NAV;
    else { g.return_focus = g.focus; g.mini_sel = 2; g.focus = F_MINI; }
}

/* Die Lyrics-Uebersicht steuert die Leiste auch dann, wenn sie aus dem Radio geoeffnet wurde. */
static int mini_focus(void) { return np.opened || g.focus == F_MINI ? g.mini_sel : -1; }

static const char *focus_hints(void)
{
    switch (np.opened ? F_MINI : g.focus) {
    case F_PROFILE: return editing_search() ? T(S_H_SEARCH_KEYBOARD) :
                           profile_menu.editing ? T(S_H_PROFILE_KEYBOARD) : T(S_H_PROFILE);
    case F_PROFILE_ICON: return T(S_H_PROFILE_ICON);
    case F_TRACKER: return T(S_H_TRACKER);
    case F_CHARTS: return charts_hints();
    case F_EXPLORE: return explore_hints();
    case F_EXTRAS: return T(S_EXTRAS_OPEN);
    case F_DISCOVER: return T(S_H_DISCOVER);
    case F_HOME:
        if (g.home_quick == H_LEVEL || g.home_quick == H_RESUME || g.home_quick == H_COVER)
            return home.chat ? KZ_TR("X  Live-Chat öffnen    Viereck  Willkommen zeigen    O  Zurück", "X  Open live chat    Square  Show welcome    O  Back")
                            : KZ_TR("X  Auswählen    Viereck  Live-Chat zeigen    O  Zurück", "X  Select    Square  Show live chat    O  Back");
        return T(g.home_quick == H_PLAY || (g.home_quick >= H_RECENT && g.home_quick < H_ALL) ||
                 g.home_quick == H_LIST || g.home_quick == H_RESUME ? S_H_HOME : S_H_PROFILE);
    case F_MINI:
        if (g.mini_sel == NP_SEEK && !np.opened) return KZ_TR("Links / Rechts  Spulen    X  Play / Pause    Hoch  Tasten    O  Zurück", "Left / Right  Seek    X  Play / Pause    Up  Buttons    O  Back");
        if (g.mini_sel == NP_MINI) return KZ_TR("X  Now Playing öffnen    O  Zurück", "X  Open Now Playing    O  Back");
        if (g.mini_sel == 5 || (np.opened && np.focus == NP_HEART)) return mini_liked() ? KZ_TR("X  Aus Favoriten entfernen    O  Zurück", "X  Remove from favorites    O  Back") : KZ_TR("X  Zu Favoriten    O  Zurück", "X  Add to favorites    O  Back");
        if (g.mini_sel == 6) return KZ_TR("X  Zur Playlist hinzufügen    O  Zurück", "X  Add to playlist    O  Back");
        if (g.mini_sel == 7) return KZ_TR("X  Song herunterladen    O  Zurück", "X  Download song    O  Back");
        return T(S_H_MINI);
    case F_FAVORITES: return KZ_TR("Hoch / Runter  Titel    X  Abspielen    Viereck  Entfernen    O  Zurück",
                                   "Up / Down  Track    X  Play    Square  Remove    O  Back");
    case F_RADIO: {                    /* X tut je Knopf etwas anderes */
        const char *what = fm.menu == FM_MENU_REPORT ? KZ_TR("Auswählen", "Select") : fm.menu ? KZ_TR("Titel sperren", "Block this track") : fm.focus == RF_ACTION ? (fm.started && ST->state == PLAYER_PAUSED ? KZ_TR("Weiter", "Resume") : KZ_TR("Radio anhalten", "Stop radio")) :
            fm.focus == RF_SKIP ? (ST->radio ? KZ_TR("Lied melden", "Report song") : KZ_TR("Überspringen", "Skip")) :
            fm.focus == RF_LIKE ? (mini_liked() ? KZ_TR("Nicht mehr merken", "Remove from favorites") : KZ_TR("Merken", "Save")) : fm.focus == RF_LYRICS ? KZ_TR("Lyrics öffnen", "Open lyrics") :
            fm.focus == RF_SAVE ? KZ_TR("Song laden", "Download song") : fm.focus == RF_MORE ? KZ_TR("Mehr", "More") :
            fm.focus == RF_CHAT ? KZ_TR("Schreiben", "Write") : fm.focus == RF_HISTORY ? KZ_TR("Liste umschalten", "Toggle list") :
            fm.focus > RF_POWER && fm.focus < RF_ACTION ? KZ_TR("Auswählen", "Select") : NULL;
        static char hint[96];
        if (!what || (!fm_on() && fm.focus >= RF_ACTION && fm.focus != RF_HISTORY && fm.focus != RF_CHAT)) return T(S_H_RADIO);
        snprintf(hint, sizeof(hint), KZ_TR("X  %s     O  Zurück", "X  %s     O  Back"), what);
        return hint;
    }
    case F_NAV:  return T(S_H_SIDEBAR);
    case F_LIST:
        if (g.tab == TAB_PLAYER && show_lyrics)
            return T(lyrics_scrollable() ? S_H_LYRICS_SCROLL : S_H_LYRICS);
        if (g.tab == TAB_LIBRARY) return KZ_TR("Hoch / Runter  Titel    Links / Rechts  8 Titel    X  Abspielen / Pause    O  Zurück", "Up / Down  Track    Left / Right  8 tracks    X  Play / Pause    O  Back");
        return T(g.tab == TAB_PLAYER ? S_H_LIST_PLAYER :
                              g.tab == TAB_LIBRARY || g.tab == TAB_ALBUMS ? S_H_BROWSE : S_H_LIST_OTHER);
    case F_CONTROLS: return T(S_H_CONTROLS);
    case F_PROGRESS: return T(S_H_PROGRESS);
    case F_VOLUME:   return T(S_H_VOLUME);
    case F_LETTERS:  return T(S_H_LETTERS);
    case F_DOWNLOADS: return T(S_H_DOWNLOADS);
    case F_SETTINGS: return T(S_H_SETTINGS);
    }
    return "";
}

static const char *extra_hints(void)
{
    if (np.opened) return np.lyrics.count ? KZ_TR("Hoch / Runter  Lyrics    L3  Cover", "Up / Down  Lyrics    L3  Cover") : KZ_TR("L3  Cover", "L3  Cover");
    switch (g.focus) {
    case F_PROFILE: return profile_menu.editing ? "" : T(S_H_PROFILE_LIST);
    case F_PROFILE_ICON: return "";
    case F_EXTRAS: return "";
    case F_HOME: {
        const char *all = T(S_H_HOME_SECTIONS);
        const char *shortcuts = strstr(all, "L1 / R1");
        return g.home_quick == H_TABS || !shortcuts ? all : shortcuts;
    }
    case F_TRACKER: return T(S_H_TRACKER_PLAY);
    case F_NAV: return T(S_H_NAV_SEARCH);
    case F_LIST: case F_FAVORITES: case F_DOWNLOADS:
        if (g.focus == F_LIST && g.tab == TAB_PLAYER) return T(S_H_GLOBAL);
        return KZ_TR("L2 / R2  Seite    L1 / R1  Bereich    L2 + R2  Suche    L3  Mini-Player    R3  Profil", "L2 / R2  Page    L1 / R1  Section    L2 + R2  Search    L3  Mini player    R3  Profile");
    case F_RADIO: case F_MINI:
        return KZ_TR("L2 / R2  Lautstärke    L1 / R1  Bereich    L2 + R2  Suche    L3  Mini-Player    R3  Profil", "L2 / R2  Volume    L1 / R1  Section    L2 + R2  Search    L3  Mini player    R3  Profile");
    default: return T(S_H_GLOBAL);
    }
}

/* ------------------------------------------------------------------ */
/* Zeichnen                                                            */
/* ------------------------------------------------------------------ */

#define CONTENT_X ((float)UI_PAD)
#define CONTENT_R ((float)(UI_W - UI_PAD))
#define DECK_RIGHT (CONTENT_X + 508.0f)
#define DETAIL_X (DECK_RIGHT + 20.0f)
#define DETAIL_W (CONTENT_R - DETAIL_X)

static void draw_header(const char *title, const char *sub)
{
    ui_text(title, CONTENT_X, 104, 28, THEME_TEXT, 800);
    if (sub) ui_text_right(sub, CONTENT_R, 115, FONT_SMALL, THEME_TEXT_DIM);
}

static void draw_profile(void)
{
    const float x = 716, y = 98, w = 538;
    const int page = profile_menu.page;
    const int rows = profile_rows();
    const float h = profile_menu.editing || page == PROFILE_SONGS ? 522 : 120 + 40 * (rows > 8 ? 8 : rows);
    const char *title = T(S_PROFILE);
    if (page == PROFILE_LISTS) title = T(S_PROFILE_LISTS);
    if (page == PROFILE_SONGS)
        title = profile_menu.list ? profile_list(profile_menu.list)->name : T(S_PROFILE_FAVORITES);
    ui_rect(0, UI_TOP + 1, UI_W, UI_H - MINI_H - UI_FOOTER_H - UI_TOP - 1, 0x0F0B08B0u);
    ui_round_rect(x, y, w, h, 16, THEME_PANEL);
    ui_round_outline(x, y, w, h, 16, 1, THEME_DIVIDER);
    if (!profile_menu.editing && page != PROFILE_SONGS)
        badge_labeled(level_current(), x + w - 82, y + 2);
    if (profile_menu.editing) {
        ui_text(T(editing_search() ? S_HEADER_SEARCH :
                  (profile_menu.editing == EDIT_PROFILE || profile_menu.editing == EDIT_RENAME) ? S_PROFILE_NAME : S_PROFILE_NEW_LIST),
                x + 24, y + 19, 28, THEME_TEXT, w - 48);
        ui_round_rect(x + 24, y + 70, w - 48, 47, 8, THEME_PANEL_SOFT);
        ui_text(profile_menu.name[0] ? profile_menu.name :
                T(editing_search() ? S_HEADER_SEARCH : S_PROFILE_NAME),
                x + 38, y + 81, 19, THEME_TEXT, w - 76);
        for (int i = 0; i < PROFILE_KEY_COUNT; i++) {
            float bx = x + 24 + (i % PROFILE_KEY_COLS) * 62, by = y + 134 + (i / PROFILE_KEY_COLS) * 52;
            float bw = i >= PROFILE_KEY_CHARS ? 179 : 55;
            if (i == PROFILE_KEY_DONE) bx = x + 24 + 3 * 62 + 62;
            unsigned char c = i < PROFILE_KEY_CHARS ? (unsigned char)profile_keys[i] : 0;
            char label[] = { profile_menu.upper ? (char)c : (char)tolower(c), 0 };
            const char *text = i == PROFILE_KEY_DELETE ? T(S_KEY_DELETE) :
                               i == PROFILE_KEY_DONE ? T(editing_search() ? S_KEY_SEARCH : S_KEY_DONE) :
                               c == ' ' ? T(S_KEY_SPACE) : label;
            ui_round_rect(bx, by, bw, 44, 8, i == PROFILE_KEY_DONE ? THEME_CARD_SEL : THEME_PANEL_SOFT);
            if (i == profile_menu.key) ui_round_outline(bx, by, bw, 44, 8, 2, THEME_FOCUS);
            ui_text_centered(text, bx + bw / 2, by + (c && c != ' ' ? 10 : 13), c && c != ' ' ? 19 : 14,
                             i == PROFILE_KEY_DONE ? THEME_ACCENT : THEME_TEXT);
        }
        ui_text(T(editing_search() ? S_SEARCH_RUN_KEY : S_PROFILE_SAVE_KEY),
                x + 26, y + 470, 15, THEME_ACCENT, w - 52);
        return;
    }
    ui_text(title, x + 24, y + 19, 28, THEME_TEXT, w - 48);
    const char *name = profile_name(profile_active());
    if (avatar.px) ui_texture(&avatar, x+w-84,y+13,64,64,1);
    ui_text(*name ? name : T(S_PROFILE_LOCAL), x + 24, y + 60, 14, THEME_TEXT_DIM, w - 120);
    ui_rect(x + 24, y + 88, w - 48, 1, THEME_DIVIDER);
    int first = profile_menu.row >= 8 ? profile_menu.row - 7 : 0;
    if (!rows) ui_text(T(S_PROFILE_EMPTY), x + 26, y + 106, 16, THEME_TEXT_DIM, w - 52);
    for (int row = first; row < rows && row < first + 8; row++) {
        const char *label, *badge = "";
        if (page == PROFILE_HOME) {
            const int base = profile_active() ? 4 : 0;
            if (base && row == 2) label = KZ_TR("Profil umbenennen", "Rename profile");
            else if (base && row == 3) label = KZ_TR("Bild laden · /data/juicebox/avatar.png", "Load picture · /data/juicebox/avatar.png");
            else if (row < base) label = T(row == 0 ? S_PROFILE_FAVORITES : S_PROFILE_LISTS);
            else if (row == base) label = T(S_PROFILE_NEW);
            else {
                unsigned id = (unsigned)(row - base);
                label = profile_name(id);
                if (id == profile_active()) badge = T(S_PROFILE_ACTIVE);
            }
        } else if (page == PROFILE_LISTS) {
            label = row ? profile_list((unsigned)profile_list_at(row - 1))->name : T(S_PROFILE_NEW_LIST);
        } else {
            label = profile_track((unsigned)profile_song_at(row))->title;
        }
        float ry = y + 101 + (row - first) * 40;
        if (row == profile_menu.row) {
            ui_round_rect(x + 24, ry, w - 48, 35, 7, THEME_CARD_SEL);
            ui_round_outline(x + 24, ry, w - 48, 35, 7, 2, THEME_FOCUS);
        }
        ui_text(label, x + 38, ry + 7, 16, THEME_TEXT, w - (*badge ? 155 : 76));
        if (*badge) ui_text_right(badge, x + w - 38, ry + 9, 13, THEME_ACCENT);
    }
    if (page == PROFILE_SONGS) {
        ui_text(T(S_PROFILE_ADD), x + 26, y + 432, 13, THEME_TEXT_DIM, w - 52);
        ui_text(profile_menu.track.path[0] ? profile_menu.track.title : T(S_PROFILE_NO_TRACK),
                x + 26, y + 451, 14, THEME_ACCENT, w - 52);
        if (rows) ui_text(T(S_PROFILE_REMOVE), x + 26, y + 482, 13, THEME_TEXT_DIM, w - 52);
    }
}

static void record_art(float cx, float cy, float r)
{
    ui_circle(cx, cy, r, THEME_CARD_SEL);
    ui_circle(cx, cy, r - 2, THEME_BG);
    for (int i = 0; i < 7; i++) {
        float ring = r * (0.91f - 0.073f * i);
        ui_circle(cx, cy, ring, THEME_PANEL_SOFT);
        ui_circle(cx, cy, ring - 1.4f, THEME_BG);
    }
    ui_circle(cx, cy, r * 0.34f, THEME_ACCENT);
    ui_circle(cx, cy, r * 0.065f, THEME_BG);
}

/* Die Senderdaten kommen nur alle 5 s: dazwischen die Spielzeit fluessig weiterzaehlen. */
/* Timestamp station updates on the PCM clock. Do not advance while waiting on HTTP. */
static double radio_pos;
/* Lyrics laufen auf der Systemuhr: Position = Uhr + Versatz. Einzelne Serverangaben liegen bis
 * zu 1,8 s daneben (gemessen gegen den Ton), deshalb gilt der Median der letzten neun. */
static double lyric_offset[9], lyric_now;
static int lyric_n;

static double lyric_median(void)
{
    double v[9];
    int n = lyric_n < 9 ? lyric_n : 9;
    for (int i = 0; i < n; i++) {
        int j = i;
        for (; j && v[j-1] > lyric_offset[i]; j--) v[j] = v[j-1];
        v[j] = lyric_offset[i];
    }
    return n & 1 ? v[n/2] : (v[n/2-1] + v[n/2]) / 2;
}

static void lyric_sample(double target)
{
    double offset = target - lyric_now;
    if (lyric_n && fabs(offset - lyric_median()) > 3) lyric_n = 0;   /* gesprungen: neu einmessen */
    lyric_offset[lyric_n % 9] = offset;
    if (++lyric_n == 18) lyric_n = 9;
}

static void radio_sync(const RadioInfo *station, uint64_t now)
{
    static double anchor, pcm;
    static int listening, stalled;
    int live = ST->radio && ST->state == PLAYER_PLAYING;
    double age = station->sampled_at && now > station->sampled_at ?
                 (now - station->sampled_at) / 1000000.0 : 0;
    double target = station->elapsed + age - (live ? ST->lag_ms / 1000.0 : 0);
    const int other = other_song(g_radio.title, g_radio.id, station);
    int change = other || station->ad != g_radio.ad;
    /* Puffert die Wiedergabe (wie radio_pos unten): Lyrics anhalten, danach dort weiter. */
    if (live && ST->buffering && g_radio.status == 1) {
        for (int i = 0; i < 9; i++) lyric_offset[i] -= now / 1e6 - lyric_now;
        lyric_now = now / 1e6;
        stalled = 1;
        return;
    }
    lyric_now = now / 1e6;
    if (stalled) { listening = 0; stalled = 0; }
    /* Vor Ansagen meldet der Sender den naechsten Titel schon mit der weiterlaufenden Zeit des
     * alten. Bis die Zeit neu beginnt (hoechstens 30 s), bleibt der alte Titel stehen. */
    static uint64_t early;
    int ahead = live && listening && change && !station->ad && !g_radio.ad && station->status == 1 &&
                g_radio.status == 1 && radio_pos > 5 && fabs(target - (anchor + ST->pos - pcm)) < 3;
    if (!ahead) early = 0;
    else if (!early) early = now;
    if (ahead && now - early < 30000000) {
        radio_pos = anchor + ST->pos - pcm;
        if (radio_pos > g_radio.duration) radio_pos = g_radio.duration;
        return;
    }
    if (live && listening && change && station->status == 1 && station->duration > 0 &&
        target < 0 && g_radio.status == 1) {
        radio_pos = anchor + ST->pos - pcm;
    } else {
        double prediction = anchor + ST->pos - pcm;
        if (!live || !listening || change || ST->pos < pcm || station->sampled_at != g_radio.sampled_at) {
            double error = target - prediction;
            anchor = live && listening && !change && ST->pos >= pcm && error < 3 && error > -3 ?
                     prediction + error * (error > 0 ? 0.25 : 0.08) : target;
            pcm = ST->pos;
        }
        /* Erst hier: vorher laeuft hoerbar noch der alte Titel, sein Anker gilt weiter. */
        if (change || !station->sampled_at) lyric_n = 0;
        static uint64_t voted;                    /* letzte gesehene Abstimmung */
        if (!other && station->vote == VOTE_SKIP) voted = station->vote_yes*2 >= station->vote_needed ? station->sampled_at : 0;
        if (live && listening && other && *g_radio.title && station->status == 1 && g_radio.status == 1) {
            int early = !station->ad && !g_radio.ad && g_radio.duration > 0 && prediction < g_radio.duration - 15;
            int vote = voted && now - voted < 60000000;
            kz_log("[radio] Sender wechselt: \"%s\" bei %.0f von %.0f s -> \"%s\"%s%s", g_radio.title, prediction, g_radio.duration,
                   station->title, early ? ", vorzeitig" : "", vote ? ", nach Abstimmung" : "");
            if (early) toast(vote ? KZ_TR("Der Sender hat den Titel nach einer Abstimmung gewechselt", "The station changed the track after a listener vote")
                                  : KZ_TR("Der Sender hat den Titel vorzeitig gewechselt", "The station changed the track early"));
        }
        if (other) voted = 0;
        if (station->sampled_at && station->sampled_at != g_radio.sampled_at) lyric_sample(target);
        char known[sizeof(g_radio.id)];
        snprintf(known, sizeof(known), "%s", g_radio.id);
        g_radio = *station;
        if (!other && !*g_radio.id) snprintf(g_radio.id, sizeof(g_radio.id), "%s", known);     /* fehlt nur in dieser Antwort */
        radio_pos = anchor + ST->pos - pcm;
    }
    listening = live;
    if (radio_pos < 0) radio_pos = 0;
    if (radio_pos > g_radio.duration) radio_pos = g_radio.duration;
}

static double radio_elapsed(void)
{
    return radio_pos;
}

static double radio_lyric_pos(void)
{
    if (!lyric_n) return radio_pos;
    double pos = lyric_median() + lyric_now;
    return pos < 0 ? 0 : pos;
}

#include "radio_ui.inc"

static void draw_deck(const ApiTrack *track, int active, const UiTexture *cover)
{
    ui_round_rect(CONTENT_X, 144, 508, 478, 18, THEME_PANEL);
    if (track) ui_draw_track_cover(cover, track->title, track->era, CONTENT_X + 26, 168, 160);
    else ui_draw_track_cover(NULL, NULL, NULL, CONTENT_X + 26, 168, 160);
    if (cover && cover->cover_source == COVER_COMMUNITY)
        ui_text_centered(T(S_COMMUNITY_COVER), CONTENT_X + 106, 330, 13, THEME_TEXT_DIM);
    else if (cover && cover->cover_source == COVER_FAMILY)
        ui_text_centered(T(S_FAMILY_COVER), CONTENT_X + 106, 330, 13, THEME_TEXT_DIM);
    ui_text(T(active ? (ST->state == PLAYER_PAUSED ? S_ST_PAUSED :
              ST->state == PLAYER_PLAYING ? S_ST_PLAYING : S_ST_STOPPED) : S_SELECT_SONG),
            CONTENT_X + 213, 204, 15, THEME_ACCENT, 267);
    ui_text(track ? track->title : T(S_NOTHING), CONTENT_X + 26, 352, 32, THEME_TEXT, 453);
    if (track) ui_text(track->era, CONTENT_X + 27, 397, 18, THEME_TEXT_DIM, 450);
    ui_draw_progress(CONTENT_X + 28, 438, 448, active ? ST->pos : 0, active ? ST->dur : 0, g.focus == F_PROGRESS);
    ui_draw_controls(CONTENT_X + 53, 476, active && ST->state == PLAYER_PLAYING, ST->shuffle, ST->repeat,
                     g.focus == F_CONTROLS ? g.ctrl_sel : -1);
    ui_draw_volume(CONTENT_X + 28, 568, 245, ST->volume, g.focus == F_VOLUME);
    if (active && ST->msg[0]) {
        char status[128];
        i18n_status(ST->msg, status, sizeof(status));
        ui_text(status, CONTENT_X + 212, 241, 16, THEME_TEXT_DIM, 263);
    }
}

static void draw_player_tab(void)
{
    /* Gesamtzahl steht schon oben in der Leiste: hier die Position in der Liste. */
    char count[64];
    snprintf(count, sizeof(count), "%d / %d", g_track_count ? g.sel + 1 : 0, g_track_count);
    draw_header(T(S_TAB_PLAYER), show_lyrics ? KZ_TR("Lyrics", "Lyrics") : count);
    int current = g.playing >= 0 && g.playing < g_track_count;
    const ApiTrack *profile_track_now = profile_queue_count ? now_playing_track() : NULL;
    const ApiTrack *track = profile_track_now ? profile_track_now :
                            current ? &g_tracks[g.playing] : (g_track_count ? &g_tracks[g.sel] : NULL);
    if (g.local_queue && ST->index >= 0 && ST->index < g.saved_count) {
        track = &g.saved[ST->index];
    }
    int slot = g.sel - g.scroll_player;
    const UiTexture *cover = track && track == now_playing_track() && g.cover_for[0] && !strcmp(g.cover_for, g.playing_path) ? &g.cover : NULL;
    if (!cover && track && g_track_count && track == &g_tracks[g.sel] && slot >= 0 && slot < COVER_SLOTS)
        cover = &g.visible_covers[slot];
    draw_deck(track, profile_track_now || current || (track && g.local_queue && !ST->radio), cover);
    if (show_lyrics) {
        lyrics_draw(DETAIL_X, 144, DETAIL_W, PLAYER_LIST_H, g.focus == F_LIST);
        return;
    }
    ui_draw_tracklist(DETAIL_X, 144, DETAIL_W, PLAYER_LIST_H, g_titles, g_eras, g_track_count, g.sel,
                      g.playing, &g.scroll_player, g.focus == F_LIST, g.visible_covers);
}

static void draw_library_tab(void)
{
    int albums = g.tab == TAB_ALBUMS;
    char buf[48];
    snprintf(buf, sizeof(buf), "%d", g_browse_n);
    draw_header(T(albums ? S_TAB_ALBUMS : S_TAB_LIBRARY), buf);

    const char *crumb = g.browse_prefix[0] ? g.browse_prefix : T(S_TAB_LIBRARY);
    if (albums) {
        const char *root = album_root();
        const char *relative = !strncmp(g.browse_prefix, root, strlen(root)) ?
                               g.browse_prefix + strlen(root) : g.browse_prefix;
        crumb = *relative ? relative : T(S_BR_ROOT);
    }
    ui_text(crumb, CONTENT_X, 143, FONT_SMALL, THEME_TEXT_DIM, CONTENT_R - CONTENT_X);

    int playing_entry = -1;
    for (int i = 0; i < g_browse_n; i++)
        if (!g_browse[i].is_dir && g_browse[i].track == g.playing) { playing_entry = i; break; }

    float width = albums ? 650 : CONTENT_R - CONTENT_X;
    ui_draw_tracklist(CONTENT_X, 182, width, LIBRARY_LIST_H,
                      g_browse_titles, g_browse_subs, g_browse_n, g.browse_sel, playing_entry,
                      &g.browse_scroll, g.focus == F_LIST, g.visible_covers);
    if (albums && g_browse_n) {
        const float x = CONTENT_X + width + 16;
        const float w = CONTENT_R - x;
        int slot = g.browse_sel - g.browse_scroll;
        const UiTexture *cover = slot >= 0 && slot < COVER_SLOTS ? &g.visible_covers[slot] : NULL;
        const BrowseEntry *entry = &g_browse[g.browse_sel];
        ui_panel(x, 182, w, LIBRARY_LIST_H);
        ui_draw_track_cover(cover, entry->name, g_browse_subs[g.browse_sel], x + (w - 252) / 2, 208, 252);
        ui_text(entry->name, x + 24, 488, 25, THEME_TEXT, w - 48);
        ui_text(g_browse_subs[g.browse_sel], x + 24, 525, 16, THEME_TEXT_DIM, w - 48);
    }
}

static void draw_search_tab(void)
{
    char buf[64];
    snprintf(buf, sizeof(buf), T(S_N_HITS), g.filter_n);
    draw_header(g.search_text[0] ? g.search_text : T(S_TAB_SEARCH), buf);

    /* Buchstabenleiste # A..Z */
    const float x = CONTENT_X, w = CONTENT_R - CONTENT_X;
    ui_panel(x, 145, w, 44);
    float cw = (w - 16) / 27.0f;
    for (int i = 0; i < 27; i++) {
        char l[2] = { i == 0 ? '#' : (char)('A' + i - 1), 0 };
        float cx = x + 8 + i * cw;
        int on = (i == g.letter);
        if (on) {
            ui_round_rect(cx + 2, 151, cw - 4, 32, 8, g.focus == F_LETTERS ? THEME_CARD_SEL : THEME_CARD_SEL_DIM);
            if (g.focus == F_LETTERS) {
                ui_round_outline(cx + 2, 151, cw - 4, 32, 8, 2, THEME_FOCUS);
            }
        }
        ui_text_centered(l, cx + cw / 2, 157, FONT_SMALL, on ? THEME_TEXT : THEME_TEXT_DIM);
    }

    int playing_in_filter = -1;
    for (int i = 0; i < g.filter_n; i++)
        if (g.filter[i] == g.playing) { playing_in_filter = i; break; }

    ui_draw_tracklist(x, 206, w, SEARCH_LIST_H,
                      g.filter_titles, g.filter_eras, g.filter_n, g.filter_sel, playing_in_filter,
                      &g.scroll_search, g.focus == F_LIST, g.visible_covers);
}

static void draw_downloads_tab(void)
{
    char info[280];
    snprintf(info, sizeof(info), T(S_N_TRACKS), g.saved_count);
    draw_header(T(S_TAB_DOWNLOADS), info);
    int active = g.local_queue && ST->index >= 0 && ST->index < g.saved_count;
    const ApiTrack *track = active ? &g.saved[ST->index] : (g.saved_count ? &g.saved[g.saved_sel] : NULL);
    draw_deck(track, active, active ? &g.cover : NULL);
    ui_panel(DETAIL_X, 144, DETAIL_W, 105);
    ui_text(download_target_dir(), DETAIL_X + 23, 164, 20, THEME_TEXT, DETAIL_W - 48);
    char note[200];
    ExportStatus ex = export_status();
    switch (ex.state) {
    case EXPORT_RUNNING:  snprintf(note, sizeof(note), T(S_EX_RUNNING), ex.copied + ex.skipped + ex.failed, ex.total); break;
    case EXPORT_DONE:     snprintf(note, sizeof(note), T(S_EX_DONE), ex.copied, ex.skipped, ex.failed); break;
    case EXPORT_NO_USB:   snprintf(note, sizeof(note), "%s", T(S_EX_NO_USB)); break;
    case EXPORT_NO_FILES: snprintf(note, sizeof(note), "%s", T(S_EX_NO_FILES)); break;
    case EXPORT_ABORTED:  snprintf(note, sizeof(note), T(S_EX_ABORTED), ex.copied); break;
    default:              snprintf(note, sizeof(note), "%s", T(S_EX_HINT)); break;
    }
    ui_text(note, DETAIL_X + 23, 202, 16, ex.state == EXPORT_IDLE ? THEME_TEXT_DIM : THEME_ACCENT, DETAIL_W - 48);
    ui_text(T(S_LOCAL_LIST), DETAIL_X + 3, 269, 22, THEME_TEXT, DETAIL_W - 18);
    if (g.saved_count) {
        ui_draw_tracklist(DETAIL_X, 311, DETAIL_W, SAVED_LIST_H, g.saved_titles, g.saved_albums, g.saved_count, g.saved_sel,
                          active ? ST->index : -1, &g.saved_scroll, g.focus == F_DOWNLOADS, g.visible_covers);
    } else {
        ui_panel(DETAIL_X, 311, DETAIL_W, 311);
        ui_text(T(g.saved_error ? S_LOCAL_ERROR : S_LOCAL_EMPTY), DETAIL_X + 27, 422, 24, THEME_TEXT, DETAIL_W - 54);
        ui_text(g.saved_error ? download_target_dir() : T(S_LOCAL_HELP), DETAIL_X + 28, 464, 17, THEME_TEXT_DIM, DETAIL_W - 54);
    }
}

#include "favorites.inc"

static void draw_loading(void)
{
    char buf[96];
    static int dots = 0;
    dots = (dots + 1) % 3; /* wird ca. alle 0,3 s neu gezeichnet */
    snprintf(buf, sizeof(buf), "%s%.*s", T(S_LOADING_CAT), dots + 1, "...");
    float cx = (CONTENT_R + CONTENT_X) / 2;
    ui_glow(cx, 260, 90, (THEME_GLOW & 0xFFFFFF00u) | 0x50);
    ui_icon(UI_ICON_NOTE, cx - 40, 220, 80, THEME_ACCENT);
    ui_text_centered(buf, cx, 320, FONT_LARGE, THEME_TEXT);
    ui_text_centered(T(S_FIRST_START), cx, 364, FONT_SMALL, THEME_TEXT_DIM);
    if (g.cat_error < 0) {
        snprintf(buf, sizeof(buf), T(S_LOAD_ERROR), g.cat_error);
        ui_text_centered(buf, cx, 400, FONT_SMALL, THEME_TEXT);
    }
}

static uint64_t menu_opened;

ExtrasMenu extras_menu_state(void)
{
    ExtrasMenu menu = {0};
    uint64_t now = sceKernelGetProcessTime();
    if (!menu_opened) menu_opened = now;
    menu.elapsed_us = now - menu_opened;
    if (ST->state != PLAYER_STOPPED && g.cover.px && *g.playing_path &&
        !strcmp(g.cover_for, g.playing_path)) {
        menu.cover = &g.cover;
        menu.hue = cover_hue;
    }
#ifdef KZ_PREVIEW
    /* preview_host draws this track directly in the mini-player, bypassing sync_playing. */
    static UiTexture sample;
    static uint32_t sample_hue;
    if (!menu.cover && ST->state == PLAYER_STOPPED) {
        if (!sample.px && bundled_texture("@id:10-feet-drfl", &sample))
            sample_hue = ui_dominant(sample.px, sample.w*sample.h);
        menu.cover = &sample;
        menu.hue = sample_hue;
    }
#endif
    menu.albums = universe_album_count(g_tracks, g_archive_count, &menu.album);
    return menu;
}

/* Farbschleier je Seite: Cover, Abzeichen oder Akzent. Im Quiz nie das Cover (es wuerde verraten). */
static void ambient_for_screen(void)
{
    static const uint32_t *seen;
    static unsigned seen_id;
    const uint32_t accent = THEME_ACCENT >> 8;
    if (g.tab != TAB_EXTRAS || quiz_active() || cup_active() || cards_active() || grid_active() || extras_active()) menu_opened = 0;
    if (g.cover.px != seen || seen_id != g.playing_cover_id) {
        seen = g.cover.px;
        seen_id = g.playing_cover_id;
        cover_hue = ui_dominant(g.cover.px, g.cover.w*g.cover.h);
    }
    uint32_t hue = 0;
    int space = extras_active() == EXTRA_SPACE;
    if (space) hue = universe_hue();
    else if (extras_active() == EXTRA_LEVEL) hue = emblem_current_hue();
    else if (!quiz_active() && !extras_active() && g.tab != TAB_EXTRAS) hue = cover_hue;
    ui_set_ambient(hue ? hue : accent, space);
    ui_motion_home(g.tab == TAB_HOME);
}

/* Kopfzeile und Leiste */
static void draw_shell(void)
{
    UiNavItem nav[NAV_COUNT];
    char packs[24] = "";
    CardsSummary cards = cards_summary();
    home_update();                      /* Level und XP */
    if (cards.known && cards.packs) snprintf(packs, sizeof(packs), cards.packs == 1 ? KZ_TR("%d Pack", "%d pack") : KZ_TR("%d Packs", "%d packs"), cards.packs);
    for (int i = 0; i < NAV_COUNT; i++)
        nav[i] = (UiNavItem){T(k_tab_ids[k_nav[i].tab]), k_nav[i].icon, k_nav[i].tab == TAB_EXTRAS ? packs : NULL};
    int focus = g.focus == F_NAV ? g.nav : g.focus == F_PROFILE_ICON ? UI_HEAD_SEARCH+g.head : -1;
    ui_draw_shell(nav, NAV_COUNT, k_nav[g.nav].tab == g.tab ? g.nav : -1, focus, g.home_all_total,
                  home.level_text, home.xp, profile_active() != 0);
    draw_avatar();
}

/* Inhalt des gewaehlten Bereichs, unter Kopfzeile und Leiste */
static int needs_catalog(void)
{
    return g.tab == TAB_PLAYER || g.tab == TAB_LIBRARY || g.tab == TAB_ALBUMS || g.tab == TAB_SEARCH;
}

static void draw_tab(void)
{
    if (g_track_count == 0 && needs_catalog() && !(g.tab == TAB_PLAYER && show_lyrics)) { draw_loading(); return; }
    switch (g.tab) {
    case TAB_HOME:      draw_home_tab();     break;
    case TAB_PLAYER:    draw_player_tab();    break;
    case TAB_LIBRARY: {
        char count[64];
        snprintf(count, sizeof(count), "%d / %d", g.sel + 1, g_track_count);
        draw_header(T(S_TAB_LIBRARY), count);
        ui_draw_tracklist(CONTENT_X, 144, CONTENT_R-CONTENT_X, TRACK_LIST_H,
            g_titles, g_eras, g_track_count, g.sel, g.playing, &g.scroll_library,
            g.focus == F_LIST, g.visible_covers);
        break;
    }
    case TAB_ALBUMS:    draw_library_tab(); break;
    case TAB_SEARCH:   draw_search_tab(); break;
    case TAB_DOWNLOADS: draw_downloads_tab(); break;
    case TAB_FAVORITES: draw_favorites_tab(); break;
    case TAB_DISCOVER:  discover_draw(g.focus == F_DISCOVER); break;
    case TAB_EXPLORE:   explore_draw(g.focus == F_EXPLORE, g.visible_covers); break;
    case TAB_EXTRAS:    extras_draw(g.focus == F_EXTRAS); break;
    case TAB_CHARTS:    charts_draw(g.focus == F_CHARTS, g.visible_covers); break;
    case TAB_TRACKER:   tracker_draw(g.focus == F_TRACKER, tracker_audio_index(g_tracks, g_track_count) >= 0, g.visible_covers); break;
    case TAB_RADIO:     draw_radio_tab(); break;
    case TAB_SETTINGS:  draw_settings_tab();  break;
    }
}

static uint64_t frame_signature(void)
{
    double pos = ST->pos, dur = ST->dur;
    const char *status = ST->msg;
    static unsigned anim = 0;
    anim++;

    int64_t v[] = {
        g.tab, g.focus, g.home_sel, g.home_quick, g.home_category, g.home_page, g.home_count,
        profile_menu.page, profile_menu.row, profile_menu.list, profile_menu.revision, ST->qhash, ST->index,
        g.cover_revision, g.mini_sel, g.ctrl_sel, g.sel, g.scroll_player, g.scroll_library, g.scroll_search,
        discover_revision(), explore_revision(), g_radio.status, (int)g_radio.elapsed, fm.revision, fm_lyrics.serial, fm_line, g.head, g.nav, opt_state.armed, opt_job.busy, opt_job.ms[0], opt_job.ms[1], update_state(), cards_summary().packs,
        g.tab == TAB_RADIO && !emblem_reduced_motion() ? (int64_t)anim : 0,
        theme_get(), ui_motion() ? (int64_t)(sceKernelGetProcessTime()/33000) : 0,       /* bewegter Hintergrund: 30 Bilder */
        tracker_revision(), charts_revision(),
        fav_n, fav_sel, show_lyrics, lyrics_revision(), extras_selection(), chat_revision(),
        (np.opened || (g.tab == TAB_HOME && g.focus != F_PROFILE) || quiz_active() || cup_active() || cards_active() || grid_active() || extras_active() ||
         (g.tab == TAB_EXTRAS && !emblem_reduced_motion())) ? (int64_t)anim+1 : 0,
        g.playing, ST->shuffle, ST->repeat, g.letter, g.filter_sel, g.filter_n, g.settings_sel,
        g.cat_error, g.toast_frames > 0, (int64_t)(uintptr_t)g.cover.px, g_track_count,
        g.browse_sel, g_browse_n, g.saved_sel, g.saved_count, g.local_queue, 0,
        export_status().state, export_status().copied + export_status().skipped + export_status().failed,
        ST->state, (int64_t)(pos * 2.0), (int64_t)dur, ST->volume,
        ST->buffering, ST->radio, (int64_t)radio_elapsed(), remote_mode(), i18n_lang(), (int64_t)ST->alive / (g.tab == TAB_SETTINGS ? 1 : 1000000),
        remote_mode() == REMOTE_PENDING ? (int64_t)(anim / 15) : 0, g_track_count == 0 ? (int64_t)(anim / 20) : 0,
    };
    uint64_t h = 1469598103934665603ULL;
    for (size_t i = 0; i < sizeof(v) / sizeof(v[0]); i++) { h ^= (uint64_t)v[i]; h *= 1099511628211ULL; }
    for (const unsigned char *p = (const unsigned char *)status; *p; p++) { h ^= *p; h *= 1099511628211ULL; }
    for (const unsigned char *p = (const unsigned char *)g.toast; *p; p++) { h ^= *p; h *= 1099511628211ULL; }
    return h;
}

/* Diagnose-Log: jede Fokus-/Bereichsaenderung und jede Meldung der Wiedergabe. */
static void log_ui_changes(uint32_t pressed)
{
    static int tab = -1, focus = -1, state = -1, index = -2;
    static char msg[sizeof(((EngineStatus *)0)->msg)];
    if (g.tab != tab || g.focus != focus) {
        kz_log("[nav] tab %s -> %s, focus %d -> %d (keys 0x%08x) home=%d/%d browse=%d/%d \"%s\"",
               tab >= 0 ? T(k_tab_ids[tab]) : "-", T(k_tab_ids[g.tab]), focus, g.focus, pressed,
               g.home_sel, g.home_quick, g.browse_sel, g_browse_n, g.browse_prefix);
        tab = g.tab; focus = g.focus;
    }
    if (ST->state != state || ST->index != index || strcmp(ST->msg, msg)) {
        const ApiTrack *track = now_playing_track();
        kz_log("[player] state=%d index=%d/%d radio=%d msg=\"%s\" track=%s",
               ST->state, ST->index, ST->count, ST->radio, ST->msg, track ? track->path : "-");
        state = ST->state; index = ST->index;
        snprintf(msg, sizeof(msg), "%s", ST->msg);
    }
}

/* ------------------------------------------------------------------ */
/* main                                                                */
/* ------------------------------------------------------------------ */

/* Nur die beiden Fokus-Flags am Anfang werden gelesen; der Rest ist Reserve fuer die Firmware. */
typedef struct {
    int32_t event_count;
    uint8_t overlay, background;
    uint8_t reserved[1018];
} AppSystemStatus;

/* Voller Chat im Radio, auf der Startseite nur die neueste Nachricht, sonst ruht er. */
static void chat_follow(void)
{
    static int was;
    const int modes = np.opened || extras_active() || quiz_active() || cup_active() || cards_active() || grid_active();
    int open = g.tab == TAB_RADIO && !extras_active() ? CHAT_RADIO : g.tab == TAB_HOME && !modes ? opt.card ? CHAT_CARD : CHAT_PEEK : 0;
    if (was && (!open || (was == CHAT_RADIO) != (open == CHAT_RADIO))) { chat_leave(); was = 0; }
    if (open && !was) chat_enter();
    was = open;
    chat_tick(open);
}

static void leave_modes(void)
{
    cup_leave();
    cards_leave();
    grid_leave();
    quiz_leave();
    extras_leave();
    /* Reap cancelled requests even while foreground polling is suspended. */
    chat_tick(0);
    cup_poll();
    cards_poll(0);
}

static int app_in_background(void)
{
    static int prev_bg = -1, prev_overlay = -1, prev_rc = -1;
    static time_t last;
    time_t now = time(NULL);
    if (now == last) return prev_bg == 1;
    AppSystemStatus status = {0};
    int rc = sceSystemServiceGetStatus(&status);
    /* Der Start ist immer im Vordergrund: dem Flag erst trauen, wenn es das einmal gemeldet hat. */
    static int trusted;
    if (!rc && !status.background) trusted = 1;
    int bg = !rc && trusted && status.background;
    int overlay = !rc && status.overlay;
    if (!rc && prev_bg >= 0 && bg != prev_bg) remote_send("focus %d", bg);
    if (rc != prev_rc || bg != prev_bg || overlay != prev_overlay || (last && now - last > 2))
        kz_log("[focus] rc=0x%08X background=%d overlay=%d poll_gap=%llds mode=%d track=%d pos=%.2f",
               (unsigned)rc, bg, overlay, last ? (long long)(now - last) : 0,
               remote_mode(), ST->index, ST->pos);
    static time_t trace_last;
    if (rc != prev_rc || bg != prev_bg || overlay != prev_overlay || now<trace_last ||
        now-trace_last >= 5 || (last && now-last>2)) {
        JB_EVT("focus","rc=%d bg=%d overlay=%d gap=%lld state=%d radio=%d position=%d",
               rc,bg,overlay,last?(long long)(now-last):0,(int)ST->state,!!ST->radio,
               ST->pos>=0 && ST->pos<2147483000.0 ? (int)ST->pos : -1);
        trace_last=now;
    }
    prev_rc = rc; prev_bg = bg; prev_overlay = overlay; last = now;
    return bg;
}

static int sample_order(const void *a, const void *b)
{
    unsigned first = *(const unsigned *)a, second = *(const unsigned *)b;
    return (first > second) - (first < second);
}

static void measure_draw(int tab, uint64_t start)
{
    enum { SAMPLES = 120 };
    static unsigned times[TAB_COUNT][SAMPLES];
    static unsigned count[TAB_COUNT];
    uint64_t elapsed = sceKernelGetProcessTime() - start;
    times[tab][count[tab]++] = (unsigned)elapsed;
    if (count[tab] != SAMPLES) return;
    qsort(times[tab], SAMPLES, sizeof(times[tab][0]), sample_order);
    kz_log("[ui] %s CPU render p95 %.2f ms (%d frames)",
           T(k_tab_ids[tab]), times[tab][SAMPLES * 95 / 100 - 1] / 1000.0, SAMPLES);
    count[tab] = 0;
}

int main(void)
{
    int user_id = -1;
    Pad pad;
    pthread_t cover_tid[COVER_WORKERS];

#ifdef SIGPIPE
    signal(SIGPIPE, SIG_IGN);   /* stdout ist ein Socket des Homebrew-Launchers und kann zugehen */
#endif
    setvbuf(stdout, NULL, _IONBF, 0);
    kz_log_init();
    jb_trace_start();
    kz_log("[main] JuiceBox %s Start, log=%s", KZ_VERSION, kz_log_path());
    int storage = storage_init();
    /* Hintergrundwiedergabe wie seit 1.03: nur wenn der Schalter in den Optionen an ist. */
    if (core_bg_enabled() && patch_creds()) { core_register_customcore(); remote_enable_customcore(); }
    i18n_init();
    pthread_mutex_init(&g_cat_lock, NULL);
    pthread_mutex_init(&g_cv_lock, NULL);
    pthread_cond_init(&g_cv_cond, NULL);
    memset(&g, 0, sizeof(g));
    memset(&pad, 0, sizeof(pad));
    g.playing = -1;
    g.letter = 1; /* 'A' */
    g.focus = F_HOME;
    g.home_sel = 0;
    g.home_quick = H_QUICK;
    g.ctrl_sel = 1;
    srand((unsigned)time(NULL));

    /* Benutzer + Controller */
    sceUserServiceInitialize(NULL);
    int user_rc = sceUserServiceGetInitialUser(&user_id);         /* wie bis 1.04: danach heissen die Profildateien */
    if (user_rc < 0 || user_id < 0) {
        kz_log("[main] no active user rc=%d", user_rc);
        app_quit();
    }
    avatar_user = (unsigned)user_id;
    text_input_init(user_id);

    int ui_ret = ui_init();
    if (ui_ret < 0) {
        kz_log("[main] UI-Init fehlgeschlagen (%d), beende", ui_ret);
        app_quit();
    }

    int pad_rc = scePadInit();
    if (pad_rc < 0) kz_log("[pad] init rc=0x%08X", (unsigned)pad_rc);
    pad.user = user_id;
    pad_open(&pad);
    kz_log("[main] Pad %d, User %d", pad.handle, user_id);

    int net_ret = net_init();
    kz_log("[main] net_init %d", net_ret);
    update_start();
    int access;
    /* Ohne Server-Antwort nicht ewig blockieren: nach kurzer Wartezeit ohne
     * bestaetigtes Verbot starten, sonst legt ein Netzwerkausfall die App lahm. */
    uint64_t access_deadline = sceKernelGetProcessTime() + 8000000;
    while ((access=chat_app_access())==0 && sceKernelGetProcessTime()<access_deadline) {
        ui_begin_frame(THEME_BG);
        ui_text_centered("JuiceBox - Kontostatus wird geprueft ...",640,340,20,THEME_TEXT);
        ui_end_frame();
        sceKernelUsleep(100000);
    }
    if (access<0) {
        ui_begin_frame(THEME_BG);
        ui_text_centered("banned perma by mod",640,340,24,THEME_TEXT);
        ui_end_frame();
        sceKernelUsleep(3000000);
        app_quit();
    }
    download_init();
    kz_log("[main] local music=%s", download_target_dir());
    remote_init();
    dlna_set_enabled(dlna_enabled());
    char profile_file[144];
    snprintf(profile_file, sizeof(profile_file), "%s/juicebox-profiles-%08x.dat", KZ_DIR, (unsigned)user_id);
    if (kz_file_size(profile_file) < 0 && !strncmp(kz_log_path(), KZ_LOG_DIR "/", sizeof(KZ_LOG_DIR)))
        snprintf(profile_file, sizeof(profile_file), KZ_LOG_DIR "/profiles-%08x.dat", (unsigned)user_id);
    if (!profile_load(profile_file)) {
        char recovery_file[sizeof(profile_file) + 10];
        snprintf(recovery_file, sizeof(recovery_file), "%s.recovery", profile_file);
        kz_log("[profile] Daten konnten nicht gelesen werden: %s; alternative Datei: %s",
               profile_file, recovery_file);
        if (!profile_load(recovery_file)) kz_log("[profile] Alternative Datei ebenfalls nicht lesbar");
    }
    stats_load(JB_DATA_DIR "/stats.dat");
    api_cover_use_fallback(KZ_DIR);
    radio_history_load();
    cover_index_init(JB_APP_DIR "/assets/images/cover-index.tsv");
    cover_pack_init(JB_APP_DIR "/assets/images/cover-thumbs.bin");
    kz_log("[main] Wiedergabe: %s", remote_info());
    int cover_threads = 0;
    while (cover_threads < COVER_WORKERS &&
           kz_thread_start(&cover_tid[cover_threads], cover_thread, NULL, KZ_THREAD_STACK, 0) == 0)
        cover_threads++;
    kz_log("[main] Cover-Threads: %d", cover_threads);
    vault_audio_map(NULL, 0);
    vault_cache_init();
    int bundled_songs = vault_init(JB_APP_DIR "/assets/images/vault-home.json");
    if (bundled_songs < 0) kz_log("[main] gebuendelter Tracker konnte nicht geladen werden");
    rebuild_home();
    options_load();
    if (opt.start) set_tab(k_nav[opt.start].tab, 0);
    if (!storage) toast(KZ_TR("Kein Speicher: Downloads und Einstellungen gehen verloren", "No storage: downloads and settings will be lost"));
    kz_log("[main] Init fertig, starte Hauptschleife");

    int startup_catalog = 1;
    uint64_t last_sig = 0;
    int redraw_countdown = 0;
    int last_mode = -1;
    for (;;) {
        access=chat_app_access();
        if (access<0) {
            remote_send("stop");
            ui_begin_frame(THEME_BG);
            ui_text_centered("banned perma by mod",640,340,24,THEME_TEXT);
            ui_end_frame();
            sceKernelUsleep(3000000);
            app_quit();
        }
        static int muted_ad;
        static uint64_t mute_refresh;
        if (app_in_background()) {
            leave_modes();
            remote_tick();
            options_sleep(sceKernelGetProcessTime());
            fm_tick(0);                             /* Auto-DJ: naechster Titel */
            /* Titel des Radios werden hier nicht abgefragt: nur die Zeit zaehlt */
            stats_tick(ST->radio ? NULL : now_playing_track(), ST->state == PLAYER_PLAYING && !ST->buffering && !(muted_ad && sceKernelGetProcessTime() < mute_refresh+4000000), ST->radio, ST->pos, sceKernelGetProcessTime());
            redraw_countdown = 0;
            sceKernelUsleep(50000);
            continue;
        }
        uint32_t pressed, repeat, held;
        pad_update(&pad, &pressed, &repeat, &held);
        if (pressed) kz_log("[input] tab=%s focus=%d pressed=0x%08x", T(k_tab_ids[g.tab]), g.focus, pressed);

        int dimmed = options_dimmed(held);
        if (dimmed) pressed = repeat = held = 0;
        const int gate = text_input_active() ? 0 : update_gate(), gate_percent = gate ? update_percent() : 0;
        if (gate) { update_gate_input(gate, pressed); pressed = repeat = held = 0; }

        /* Katalog uebernehmen */
        int err = 0;
        int had_tracks = g_track_count > 0;
        if (catalog_poll(&err)) {
            audio_revision++;
            if (extras_active() == EXTRA_PARTY) extras_leave();
            if (extras_active() == EXTRA_SPACE) universe_enter(g_tracks, g_archive_count);
            attach_saved();
            vault_audio_map(g_tracks, g_archive_count);
            kz_log("[catalog] published=%d", g_track_count);
            if (!g.local_queue && !profile_queue_count) remote_set_queue(g_tracks, g_track_count);
            g.playing = -2; /* erzwingt Neuabgleich in sync_playing() */
            rebuild_filter();
            rebuild_home();
            if (g.browse_albums && !g.browse_prefix[0] && *album_root())
                snprintf(g.browse_prefix, sizeof(g.browse_prefix), "%s", album_root());
            if (!had_tracks && g.home_rail_count && g.tab == TAB_HOME) g.home_sel = 0;
            if (!had_tracks) g.browse_sel = g.browse_scroll = 0;
            rebuild_browse();
            g.cat_error = 0;
            kz_log("[catalog] queue and views ready");
            if (had_tracks) toast(T(S_T_CAT_UPDATED));
        } else if (err < 0) {
            g.cat_error = err;
            if (g_track_count > 0) toast(T(S_T_CAT_FAILED));
        }

        int ime_was_open = text_input_active();
        chat_follow();
        cup_poll();
        cards_poll((g.tab == TAB_EXTRAS || g.tab == TAB_HOME) && !np.opened && !quiz_active());
        if (chat_registered()) toast(KZ_TR("Chat ist aktiv", "Chat is active"));
        if (dlna_enabled()) {
            /* Dieselbe Adresse, die die App selbst schon abspielt: wir liefern nur
             * die Metadaten, keinen eigenen Ton (siehe include/dlna.h). */
            static char dlna_url[2048];
            const char *dtitle = "", *dartist = "", *durl = "";
            if (ST->radio) {
                /* A late metadata update must not expose the previous file as the station. */
                if (ST->state != PLAYER_STOPPED) {
                    int named = *g_radio.title && !g_radio.ad;
                    dtitle = named ? g_radio.title : "JuiceBox Radio";
                    dartist = named && *g_radio.artist ? g_radio.artist : "JuiceBox";
                    durl = RADIO_STREAM_URL;
                }
            } else {
                const ApiTrack *now = now_playing_track();
                if (now && ST->state != PLAYER_STOPPED && music_track_path(now->path)) {
                    dtitle = now->title;
                    dartist = "Juice WRLD";
                    music_file_url(now->path, dlna_url, sizeof(dlna_url), MUSIC_AUDIO);
                    durl = dlna_url;
                }
            }
            dlna_now_playing(dtitle, dartist, durl);
        }
        cloud_tick();
        update_tick();
        static int update_told;
        if (!update_told && update_state() == UPDATE_FOUND) {
            char line[96];
            snprintf(line, sizeof(line), KZ_TR("JuiceBox %s ist da. Es wird beim nächsten Start geladen.", "JuiceBox %s is out. It downloads at the next start."), update_version());
            toast(line);
            update_told = 1;
        }
        int bug, sent = cloud_report_done(&bug);
        if (sent > 0) toast(bug ? KZ_TR("Fehler gemeldet, danke dir", "Problem reported, thank you")
                                : KZ_TR("Danke, wir prüfen das Lied", "Thanks, we will check the song"));
        else if (sent) toast(bug ? KZ_TR("Nicht gesendet. Dein Text steht im Diagnosebericht.", "Not sent. Your text is in the diagnostic report.")
                                 : KZ_TR("Meldung fehlgeschlagen", "Report failed"));
        if (sent < 0 && !bug) *fm.reported = 0;
        int vault_updated = vault_refresh_poll();
        if (vault_updated) rebuild_home();
        discover_poll();
        explore_poll();
        tracker_poll();
        charts_poll();
        if (g.tab == TAB_HOME && sceKernelGetProcessTime() >= home_check) {
            charts_enter();
            home_check = sceKernelGetProcessTime() + 60000000ULL;
        }
        const uint32_t search_buttons = PAD_BUTTON_L2 | PAD_BUTTON_R2;
        if (ime_was_open) {
            /* The system keyboard owns this frame's controller events. */
        } else if (g_track_count == 0 && needs_catalog() && !chat_panel_active() &&
            !(g.tab == TAB_PLAYER && (show_lyrics || (pressed & PAD_BUTTON_TRIANGLE))) &&
            g.focus != F_NAV && g.focus != F_MINI &&
            g.focus != F_PROFILE && g.focus != F_PROFILE_ICON &&
            !(pressed & (PAD_BUTTON_L3 | PAD_BUTTON_R3)) && (held & search_buttons) != search_buttons) {
            if (pressed & PAD_BUTTON_L1) nav_step(-1, 0);
            else if (pressed & PAD_BUTTON_R1) nav_step(1, 0);
            else if (pressed & (PAD_BUTTON_CIRCLE|PAD_BUTTON_UP)) g.focus = F_NAV;
            else if (pressed & PAD_BUTTON_DOWN) { g.return_focus = g.focus; g.mini_sel = 2; g.focus = F_MINI; }
            else if ((pressed & PAD_BUTTON_CROSS) && g.cat_error < 0) {
                g.cat_error = 0;
                catalog_start();
            }
        } else {
            handle_input(pressed, repeat, held);
        }
        log_ui_changes(pressed);

        /* Status der Engine holen (Trackende/Weiterschalten macht die Engine selbst) */
        remote_tick();
        RadioInfo station;
        radio_tick(g.tab == TAB_RADIO || ST->radio ? 1 : g.tab == TAB_HOME && home.chat && chat_card_joined() ? 2 : 0, &station);
        home.listeners = station.listeners;
        radio_sync(&station, sceKernelGetProcessTime());
        fm_tick(vault_updated);
        poll_download();
        int ad = ST->radio && ((opt.admute && g_radio.ad) || fm_live_unwanted() || fm_live_muted());
        if (ad != muted_ad || (ad && sceKernelGetProcessTime() >= mute_refresh)) {
            remote_send("admute %d", ad);
            muted_ad = ad;
            mute_refresh = sceKernelGetProcessTime() + 3000000;
        }
        sync_playing();
        options_tick();
        stats_tick(mini_song(), ST->state == PLAYER_PLAYING && !ST->buffering && ST->clip != CLIP_PLAYING && !(ST->radio && ad), ST->radio, ST->pos, sceKernelGetProcessTime());
        np_finish_close();
        lyrics_poll(ST->radio ? NULL : now_playing_track(),
                    (g.tab == TAB_PLAYER && show_lyrics), ST->pos);
        if (ST->radio || fm.started) {
            const ApiTrack *current = fm_lyrics_track(0), *next = fm_lyrics_track(1);
            lyrics_prefetch(current ? current : next, next);
        } else lyrics_prefetch(mini_song(),np_next());
        fm_lyrics_tick();
        if (remote_mode() != last_mode) {
            if (last_mode != -1 || remote_mode() != REMOTE_PENDING) {
                if (remote_mode() == REMOTE_SHELL) toast(T(S_R_SHELL));
                else if (remote_mode() == REMOTE_LOCAL) toast(remote_info());
            }
            last_mode = remote_mode();
        }

        /* Cover fertig? -> Textur im Hauptthread erzeugen */
        sync_visible_covers();
        pthread_mutex_lock(&g_cv_lock);
        int cv_state = g_cv_done;
        UiTexture cv = {0};
        char cv_for[sizeof(g.playing_path)];
        if (cv_state) {
            snprintf(cv_for, sizeof(cv_for), "%s", g_cv_done_for);
            cv = g_cv_texture;
            g_cv_texture = (UiTexture){0};
            g_cv_done = 0;
        }
        pthread_mutex_unlock(&g_cv_lock);
        if (cv_state && cv.px && strcmp(cv_for, g.playing_path) == 0 &&
            (strcmp(cv_for, g.cover_for) != 0 || cv.w > g.cover.w)) {
            ui_texture_free(&g.cover);
            g.cover = cv;
            g.playing_cover_id++;
            cv = (UiTexture){0};
            snprintf(g.cover_for, sizeof(g.cover_for), "%s", cv_for);
        }
        ui_texture_free(&cv);

        /* Nur neu zeichnen, wenn sich etwas Sichtbares geaendert hat: spart den
         * Grossteil der CPU-Zeit (die der Audio-/Netz-Thread gut gebrauchen kann). */
        if (g.toast_frames > 0) g.toast_frames--; /* pro Schleifendurchlauf (~16 ms) */
        if (ui_ambient_step(emblem_reduced_motion())) redraw_countdown = 0;
        uint64_t sig = frame_signature() ^ (uint64_t)dimmed ^ (uint64_t)gate << 8 ^ (uint64_t)gate_percent << 16;
        if (sig == last_sig && redraw_countdown > 0) {
            redraw_countdown--;
            sceKernelUsleep(16000);
            continue;
        }
        last_sig = sig;
        redraw_countdown = 60; /* spaetestens jede Sekunde trotzdem zeichnen */

        /* Rendern */
        uint64_t draw_start = sceKernelGetProcessTime();
        if (gate) { ui_begin_frame(THEME_BG); update_gate_draw(gate, gate_percent); goto present; }
        if (np.opened) {
            const UiTexture *art=*g.playing_path && !strcmp(g.cover_for,g.playing_path) ? &g.cover : NULL;
            const ApiTrack *t=now_playing_track();
            np_update(fm_on() ? fm_lyrics_track(0) : mini_song(),art,ST->radio ? (*g_radio.title ? g_radio.title : "999 FM") :
                      t ? t->title : T(S_NOTHING),ST->radio ? fm_lyrics_pos() : ST->pos);
            np_begin(&np);
            goto player_bar;
        }
        ambient_for_screen();
        ui_begin_frame(THEME_BG);
        if (cup_active()) { cup_draw(avatar.px ? &avatar : NULL, &g.visible_covers[0]); goto present; }
        if (cards_active()) { cards_draw(g.visible_covers); goto toasts; }
        if (quiz_active()) { quiz_draw(); goto present; }
        if (grid_active()) {
            const ApiTrack *track = now_playing_track();
            grid_draw(ST->state == PLAYER_STOPPED ? NULL : ST->radio ? *g_radio.title ? g_radio.title : "999 FM" : track ? track->title : NULL);
            goto toasts;
        }
        if (extras_active()) {
            const ApiTrack *track = now_playing_track();
            int stopped = ST->state == PLAYER_STOPPED;
            const char *title = stopped ? NULL : ST->radio ? g_radio.title : track ? track->title : NULL;
            double pos = ST->radio ? radio_elapsed() : ST->pos;
            double dur = ST->radio ? g_radio.duration : ST->dur;
            extras_draw_live(title, pos, dur, sceKernelGetProcessTime());
            goto present;
        }
        draw_shell();
        draw_tab();
        if (g.focus == F_PROFILE) draw_profile();
player_bar:
        ui_draw_footer(focus_hints(), extra_hints());
        {
            const ApiTrack *t = now_playing_track();
            const char *art_path = g.playing_path;
            const UiTexture *art = *art_path && !strcmp(g.cover_for, art_path) ? &g.cover : NULL;
            const char *lyric = fm_mini_lyric();
            char artist[272];
            if (ST->radio)
                snprintf(artist, sizeof(artist), "%s%s%s", g_radio.artist,
                         *g_radio.album && *g_radio.artist ? " · " : "", g_radio.album);
            else if (fm.started && t)
                snprintf(artist, sizeof(artist), "Juice WRLD%s%s", *t->era ? " · " : "", t->era);
            else snprintf(artist, sizeof(artist), "%s", t ? t->era : "");
            ui_draw_miniplayer(art,
                               ST->radio ? (g_radio.title[0] ? g_radio.title : "999 FM") : t ? t->title : T(S_NOTHING),
                               lyric ? "" : artist, ST->state == PLAYER_PLAYING,
                               ST->radio ? radio_elapsed() : ST->pos,
                               ST->radio ? g_radio.duration : ST->dur,
                               ST->radio, ST->shuffle, ST->repeat, mini_focus(), mini_liked());
            if (lyric) ui_draw_miniplayer_lyric(lyric);
        }

        if (g.tab == TAB_RADIO && !np.opened && !extras_active()) {
            chat_overlay_draw();
            if (fm.menu == FM_MENU_REPORT) fm_report_draw();
        }
        if (np.opened) np_draw(&np);
toasts:
        draw_toast();

present:
        if (dimmed) ui_rect(0, 0, UI_W, UI_H, 0x000000DCu);
        measure_draw(g.tab, draw_start);
        ui_end_frame();
        if (startup_catalog) {
            startup_catalog = 0;
            kz_log("[startup] Tracker- und Audiokatalog-Threads starten nach dem ersten Frame");
            catalog_start();
            vault_refresh_start();
        }
    }
}
