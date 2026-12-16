/* Home model, owned by main.c. Rebuild strings when the underlying data changes. */
static VaultSong home_entries[1+HOME_TOP];
static unsigned home_feed, home_model, home_last_id;
static uint64_t home_check;

static void home_remember(const ApiTrack *track)
{
    if (!track || !*track->title || !strcmp(track->path, home_last.path)) return;
    home_last = *track;
    ++home_last_id;
}

static const VaultSong *home_entry(const HomeEntry *e, int index)
{
    if (!e) return NULL;
    const VaultSong *s = vault_song_by_id(e->id);
    if (s) return s;
    VaultSong *item = &home_entries[index];
    *item = (VaultSong){0};
    snprintf(item->id, sizeof item->id, "%s", e->id);
    snprintf(item->title, sizeof item->title, "%s", e->title);
    snprintf(item->era, sizeof item->era, "%s", e->era);
    snprintf(item->cover_key, sizeof item->cover_key, "@id:%s", e->id);
    if (e->released) item->categories = 1u << VAULT_RELEASED;
    return item;
}

static void home_date(time_t now)
{
    static const char *const days[][7] = {
        {"SONNTAG","MONTAG","DIENSTAG","MITTWOCH","DONNERSTAG","FREITAG","SAMSTAG"},
        {"SUNDAY","MONDAY","TUESDAY","WEDNESDAY","THURSDAY","FRIDAY","SATURDAY"}};
    static const char *const months[][12] = {
        {"JANUAR","FEBRUAR","MÄRZ","APRIL","MAI","JUNI","JULI","AUGUST","SEPTEMBER","OKTOBER","NOVEMBER","DEZEMBER"},
        {"JANUARY","FEBRUARY","MARCH","APRIL","MAY","JUNE","JULY","AUGUST","SEPTEMBER","OCTOBER","NOVEMBER","DECEMBER"}};
    struct tm *d = localtime(&now);
    if (!d) return;
    int en = home.english;
    snprintf(home.date, sizeof home.date, en ? "%s, %d %s" : "%s, %d. %s",
             days[en][d->tm_wday], d->tm_mday, months[en][d->tm_mon]);
}

static void home_update(void)
{
    static unsigned remembered, visit;
    static int paused = -1;
    static time_t minute;
    static int row = -2, page = -1, total = -1;
    const ApiTrack *track = now_playing_track();
    int resume = track && ST->state == PLAYER_PAUSED && ST->pos > 0 && (ST->dur <= 0 || ST->pos < ST->dur);
    int level = level_current(), en = i18n_lang() != LANG_DE;
    float progress = level_progress();
    time_t now = time(NULL);
    if (row != g.home_sel || page != g.home_page || total != g.home_total) {
        row = g.home_sel; page = g.home_page; total = g.home_total;
        snprintf(home.position, sizeof home.position, "%d / %d", page+(row < 0 ? 0 : row)+1, total);
    }
    if (home_feed == charts_revision() && home_model == home_data && remembered == home_last_id &&
        paused == resume && visit == home.visit && level == home.level && progress == home.progress &&
        en == home.english && minute == now/60) return;
    minute = now/60;
    home_feed = charts_revision();
    home_model = home_data;
    remembered = home_last_id;
    visit = home.visit;
    home.english = en;
    home_date(now);
    home.paused = paused = resume;
    if (resume) snprintf(home.resume, sizeof home.resume, en ? "Resume · %s" : "Weiterhören · %s", track->title);
    home.progress = progress;
    home.level = level;
    badge_text(level, home.level_text);
    if (level < 50) {
        /* Same inverse as the existing 999 menu. Exact for all integer XP steps. */
        int end = 40*level*(level+1), left = (int)lroundf(80*level*(1-progress));
        snprintf(home.xp, sizeof home.xp, "%d / %d XP", end-left, end);
        snprintf(home.next, sizeof home.next, en ? "%d XP to level %d" : "Noch %d XP bis Level %d", left, level+1);
    } else {
        /* At the cap level_progress is saturated. The rewards store retains
         * the cumulative total. Only read it on model changes. */
        strcpy(home.xp, "MAX");
#ifdef KZ_PREVIEW
        FILE *file = fopen("build/preview/level.txt", "rb");
#else
        FILE *file = fopen("/data/juicebox/level.txt", "rb");
#endif
        if (file) {
            long long value;
            if (fscanf(file, "%10lld", &value) == 1 && value >= 98000 && value <= INT_MAX)
                snprintf(home.xp, sizeof home.xp, "%lld XP   MAX", value);
            fclose(file);
        }
        *home.next = 0;
    }
    home.charts = 0;
    home.loading = charts_loading();
    for (int i = 0; i < HOME_TOP; i++) {
        const HomeEntry *e = charts_home(i);
        home.songs[HS_CHART+i] = home_entry(e, 1+i);
        if (!e) continue;
        home.charts++;
        snprintf(home.ranks[i], sizeof home.ranks[i], "%d", e->rank);
        *home.plays[i] = 0;
        if (e->has_plays) snprintf(home.plays[i], sizeof home.plays[i], "%d Playbacks", e->plays);
    }
    const HomeEntry *daily = charts_home(-1);
    const VaultSong *s = home_entry(daily, 0);
    home_feature_last = !s && *home_last.title;
    if (home_feature_last) s = vault_song_by_id(home_last.vault_id);
    else if (!s) s = home.songs[HS_CHART];
    home.songs[HS_HERO] = s;
    home.branded = !s && !home_feature_last;
    const char *heading = daily ? (en ? "SONG OF THE DAY" : "SONG DES TAGES") :
        home_feature_last ? (en ? "LAST PLAYED" : "ZULETZT GEHÖRT") :
        s ? (en ? "TOP OF THE CHARTS" : "PLATZ 1 DER CHARTS") : "999 FOREVER";
    snprintf(home.heading, sizeof home.heading, "%s", heading);
    snprintf(home.title, sizeof home.title, "%s", daily ? daily->title : home_feature_last ? home_last.title :
             s ? s->title : "JuiceBox");
    const char *era = daily && *daily->era ? daily->era : s ? s->era : home_feature_last ? home_last.era : "";
    const char *artist = home_feature_last && !*home_last.vault_id ? "" : "Juice WRLD";
    snprintf(home.artist, sizeof home.artist, "%s%s%s", artist, *artist && *era ? " · " : "", era);
    int match = s ? vault_audio(s) : -1;
    const char *path = match >= 0 ? g_tracks[match].path : home_feature_last ? home_last.path : "";
    const char *ext = strrchr(path, '.');
    const char *format = ext && !strcasecmp(ext,".mp3") ? "MP3" : ext && !strcasecmp(ext,".wav") ? "WAV" : "";
    const char *duration = s ? s->duration : "";
    const char *kind = s && s->categories & (1u << VAULT_RELEASED) ? "Released" :
                       s && s->categories & (1u << VAULT_UNRELEASED) ? "Unreleased" : "";
    snprintf(home.meta, sizeof home.meta, "%s%s%s%s%s", duration, *duration && *format ? " · " : "",
             format, (*duration || *format) && *kind ? " · " : "", kind);
    *home.stats = 0;
    if (g.home_all_total) snprintf(home.stats, sizeof home.stats, en ? "%d tracks" : "%d Titel", g.home_all_total);
    for (int i = 0; i < HOME_SHORTCUTS; i++) {
        home.quick[i] = T(k_tab_ids[k_home_tabs[i]]);
        home.details[i] = i == 1 && !en ? "Veröffentlicht" : T(k_home_details[i]);
    }
    if ((g.home_quick == H_RESUME && !resume) ||
        (g.home_quick >= H_CHART && g.home_quick <= H_ALL &&
         (!home.charts || (g.home_quick != H_ALL && g.home_quick >= H_CHART+home.charts))) ||
        (g.home_quick >= H_RECENT && g.home_quick < H_CHART && g.home_quick >= H_RECENT+home.recent))
        g.home_quick = H_QUICK;
    if (home.branded && (g.home_quick == H_PLAY || g.home_quick == H_COVER)) g.home_quick = H_LIBRARY;
    if (!g.home_rail_count && (g.home_quick == H_LIST || g.home_quick == H_PREVIEW)) g.home_quick = H_TABS;
    ++home.revision;
}

static void home_open_track(int details)
{
    const VaultSong *s = home_selection();
    if (home_feature_last && (g.home_quick == H_PLAY || g.home_quick == H_COVER) && (!details || !s)) {
        const ApiTrack *current = now_playing_track();
        if (current && !strcmp(current->path, home_last.path)) { remote_send("toggle"); return; }
        for (int i = 0; i < g_track_count; ++i)
            if (!strcmp(home_last.path, g_tracks[i].path)) { play_index(i); return; }
        for (int i = 0; i < g.saved_count; ++i)
            if (!strcmp(home_last.path, g.saved[i].path)) { play_saved(i); return; }
    }
    if (s) open_home_song(s, details);
    else toast(T(S_HOME_NO_AUDIO));
}

static void home_input(unsigned pressed, int dx, int dy)
{
    int f = g.home_quick, ok = !!(pressed & ORBIS_PAD_BUTTON_CROSS);
    int band = home.recent ? H_RECENT : home.charts ? H_CHART : H_TABS;
    int hero = home.branded ? H_LIBRARY : H_PLAY;
    if (pressed & ORBIS_PAD_BUTTON_CIRCLE) { g.focus = F_NAV; return; }
    if (pressed & ORBIS_PAD_BUTTON_L2) f = H_QUICK;
    else if (pressed & ORBIS_PAD_BUTTON_R2) {
        f = g.home_rail_count ? H_LIST : H_TABS;
        g.home_sel = g.home_rail_count ? 0 : -1;
    } else if ((pressed & ORBIS_PAD_BUTTON_TRIANGLE) && home_selection()) {
        home_open_track(1); return;
    } else if (ok) {
        if (f == H_LEVEL) { extras_select(EXTRA_LEVEL); extras_enter(g_tracks, g_archive_count); }
        else if (f == H_RESUME) { if (home.paused) remote_send("toggle"); }
        else if (f == H_LIBRARY) f = H_TABS;
        else if (f == H_TABS && g.home_rail_count) { f = H_LIST; g.home_sel = 0; }
        else if (f >= H_QUICK && f < H_RECENT) set_tab(k_home_tabs[f-H_QUICK], 0);
        else if (f == H_ALL) set_tab(TAB_CHARTS, 0);
        else if (f != H_TABS) home_open_track(f == H_COVER || f == H_PREVIEW);
    } else if (f == H_LEVEL || f == H_RESUME) {
        if (dy > 0) f = hero;
        else if (dx > 0) f = H_LEVEL;
        else if (dx < 0 && f == H_LEVEL && home.paused) f = H_RESUME;
        else if (dx < 0) g.focus = F_NAV;
    } else if (f <= H_COVER) {
        if (dy < 0) f = H_LEVEL;
        else if (dy > 0 || (dx > 0 && (home.branded || f == H_COVER))) f = H_QUICK;
        else if (dx < 0 && f == hero) g.focus = F_NAV;
        else f += dx;
    } else if (f < H_RECENT) {
        if (dy < 0) f = hero;
        else if (dy > 0) f = band;
        else if (dx < 0 && f == H_QUICK) g.focus = F_NAV;
        else if (dx > 0 && f == H_RECENT-1) f = home.charts ? H_CHART : band;
        else f += dx;
    } else if (f < H_CHART) {
        if (dy < 0) f = H_QUICK+(f-H_RECENT)*HOME_SHORTCUTS/HOME_NEW;
        else if (dy > 0) f = H_TABS;
        else if (dx < 0 && f == H_RECENT) g.focus = F_NAV;
        else if (dx > 0 && f+1 >= H_RECENT+home.recent) f = home.charts ? H_CHART : H_TABS;
        else f += dx;
    } else if (f <= H_ALL) {
        if (dx < 0) f = home.recent ? H_RECENT+home.recent-1 : H_RECENT-1;
        else if (dy < 0) f = f == H_ALL ? H_CHART+home.charts-1 : f == H_CHART ? H_RECENT-1 : f-1;
        else if (dy > 0) f = f == H_ALL ? H_TABS : f+1 == H_CHART+home.charts ? H_ALL : f+1;
    } else if (f == H_TABS) {
        if (dy < 0) f = home.recent ? H_RECENT : home.charts ? H_ALL : H_QUICK;
        else if (dy > 0 && g.home_rail_count) { f = H_LIST; g.home_sel = 0; }
        else if (dx < 0 && !g.home_category) g.focus = F_NAV;
        else if (dx && g.home_category+dx < VAULT_CATEGORIES) {
            g.home_category += dx;
            g.home_page = 0;
            g.home_sel = -1;
            rebuild_home();
        }
    } else if (dx > 0) f = H_PREVIEW;
    else if (dx < 0 && f == H_PREVIEW) f = H_LIST;
    else if (dx < 0 && !g.home_page) g.focus = F_NAV;
    else if (dx < 0 || dy) {
        int n = g.home_page+g.home_sel+(dx < 0 ? -HOME_RAIL : dy);
        if (n < 0 && dy < 0) { f = H_TABS; g.home_sel = -1; }
        else if (n < g.home_total) {
            if (n < 0) n = 0;
            if (n < g.home_page || n >= g.home_page+g.home_rail_count) {
                g.home_page = n < g.home_page ? n : n-HOME_RAIL+1;
                rebuild_home();
            }
            g.home_sel = n-g.home_page;
        }
    }
    g.home_quick = f;
}

static void draw_home_tab(void)
{
    home_update();
    home.now = sceKernelGetProcessTime();
    home.still = emblem_reduced_motion();
    home.playing = ST->state == PLAYER_PLAYING && !ST->buffering;
    home.focus = g.focus == F_HOME ? g.home_quick : -1;
    home.category = g.home_category;
    home.row = g.home_sel;
    home.count = g.home_rail_count;
    home.textures = g.visible_covers;
    home.covers = g.cover_revision;
    ui_home(&home);
}
