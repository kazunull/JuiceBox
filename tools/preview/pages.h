/* Bereiche ohne eigene Pruefung: einmal so zeichnen, wie main.c es tut. */
enum { PAGE_GRID = 30, PAGE_GRID_FX, PAGE_GRID_OVER, PAGE_LIBRARY, PAGE_ALBUMS, PAGE_ALBUM, PAGE_TRACKER, PAGE_CHARTS,
       PAGE_DISCOVER, PAGE_SEARCH, PAGE_DOWNLOADS, PAGE_OPT_PLAY, PAGE_OPT_LOOK, PAGE_OPT_VIEW, PAGE_OPT_DATA, PAGE_OPT_SYS, PAGE_NAV, PAGE_MINI, PAGE_REPORT, PAGE_EXPLORE, PAGE_DIM, PAGE_UPDATE_LOAD, PAGE_UPDATE, PAGE_UPDATE_FAIL };

/* Antworten der API: echte aus dem Ordner JB_API, sonst kleine eigene. */
static int explore_mock(const char *url, char **out)
{
    static const struct { const char *route, *file, *body; } mock[] = {
        {"news/", "news", "{\"count\":2,\"results\":[{\"title\":\"Neue Version\",\"summary\":\"Kurz gesagt\",\"body\":\"## Titel\\n\\n- **Neu** ein [Link](https://example.com) [1].\\n\",\"author\":\"saint\",\"published_at\":\"2026-11-07T14:26:57Z\"},{\"title\":\"Zweite\",\"body\":\"Text\",\"published_at\":\"2026-10-01\"}]}"},
        {"lore/events/", "events", "{\"count\":3,\"results\":[{\"date\":\"1998-12-02\",\"precision\":\"day\",\"text\":\"Born in Chicago.\"},{\"date\":\"2015\",\"precision\":\"year\",\"text\":\"First song.\"},{\"date\":\"2018-05-23\",\"text\":\"Debut album.\"}]}"},
        {"lore/", "lore", "{\"title\":\"Juice WRLD\",\"body\":\"Intro [1][2].\\n\\n## Early life\\n\\nHe grew up in Chicago [3].\\n\\n### Later\\n\\nMore.\",\"chapters\":[{\"title\":\"Early life\"},{\"title\":\"Later\"}]}"},
        {"songs/", "songs", NULL},
        {"eras/", "eras", "{\"count\":2,\"results\":[{\"name\":\"GB&GR\",\"description\":\"Goodbye & Good Riddance\",\"time_frame\":\"2017 - 2018\",\"play_count\":43442},{\"name\":\"DRFL\",\"description\":\"Death Race For Love\"}]}"},
        {"plays/top-songs/", "topsongs", "{\"songs\":[{\"name\":\"10 Feet\",\"era_name\":\"DRFL\",\"category\":\"released\",\"length\":\"3:14\",\"plays\":1890,\"listeners\":177,\"rank\":1,\"previous_rank\":4}]}"},
        {"plays/top-albums/", "topalbums", "{\"albums\":[{\"title\":\"Death Race for Love\",\"type\":\"Album\",\"plays\":101,\"listeners\":52,\"rank\":1,\"previous_rank\":1}]}"},
        {"plays/top-producers/", "topproducers", "{\"producers\":[{\"name\":\"Nick Mira\",\"plays\":3548,\"songs\":327,\"listeners\":1365,\"rank\":1}]}"},
        {"snippets/", "snippets", "{\"count\":2,\"results\":[{\"path\":\"Snippets/10. Outsiders/Racks/A.mov\",\"title\":\"A\",\"era_folder\":\"10. Outsiders\",\"duration_s\":63.9,\"view_count\":1520,\"song\":{\"name\":\"10 Feet\",\"category\":\"released\"}},{\"path\":\"Snippets/x/B.mov\",\"title\":\"B\",\"song\":null}]}"},
        {"covers/", "covers", "{\"count\":1,\"results\":[{\"path\":\"Cover Arts/Carson/A.jpg\",\"artist\":\"Carson\",\"title\":\"A\",\"width\":4320,\"height\":4320,\"song\":{\"name\":\"10 Feet\",\"category\":\"released\"}}]}"},
        {"groupbuys/", "groupbuys", "{\"count\":1,\"results\":[{\"title\":\"Calm Down\",\"goal_usd\":20000,\"raised_usd\":15000,\"started_on\":\"2026-10-24\",\"outcome\":\"finished\",\"songs\":[{\"name\":\"Calm Down\",\"category\":\"unreleased\"}]}]}"},
        {"comments?", "comments", "{\"data\":[{\"id\":1,\"atMs\":83000,\"text\":\"Best song\\never\",\"createdAt\":\"2026-12-28T10:56:30.129Z\",\"author\":{\"name\":\"Trolly\"},\"likes\":3,\"song\":{\"title\":\"10 Feet\",\"status\":\"released\",\"era\":\"DRFL\"}},{\"id\":2,\"text\":\"\U0001F525\U0001F525\",\"author\":null,\"song\":null}],\"meta\":{\"limit\":24,\"nextBefore\":\"1798444221398.11572\"}}"},
        {"files?", "files", "{\"data\":[{\"name\":\"10 Feet [OG]\",\"filename\":\"10 Feet.mp3\",\"type\":\"MP3\",\"tag\":\"og\",\"tagLabel\":\"OG file\",\"sizeText\":\"10 MB\",\"holds\":\"\",\"where\":\"This version\",\"songTitle\":\"10 Feet\",\"era\":\"DRFL\",\"status\":\"released\"},{\"name\":\"Stems\",\"type\":\"ZIP\",\"tagLabel\":null}],\"meta\":{\"total\":60}}"},
        {"leaderboard?", "lb", "{\"data\":[{\"place\":1,\"name\":\"hourglass\",\"handle\":\"hourglass\",\"level\":956,\"xp\":445370,\"value\":445370,\"plays\":null}],\"meta\":{\"board\":\"xp\",\"total\":1116}}"},
        {"stats/", "stats", "{\"total_songs\":2798,\"categories\":{\"released\":327,\"unreleased\":1539,\"unsurfaced\":409,\"recording_session\":523},\"eras\":[{\"name\":\"DRFL\",\"total\":377,\"released\":20}],\"people\":{\"total\":961}}"}};
    explore_calls++;
    if (strstr(url, "/xp-event")) {                 /* laeuft mit der Rangliste mit und darf fehlen */
        *out = stress_offline ? NULL : _strdup("{\"data\":{\"name\":\"3x XP\",\"multiplier\":3,\"endsAt\":\"2027-01-02T00:00:00Z\",\"live\":true}}");
        return *out ? 0 : -1;
    }
    snprintf(explore_last, sizeof(explore_last), "%s", url);
    *out = NULL;
    if (stress_offline) return -1;
    const size_t base = strncmp(url, EXPLORE_URL, sizeof(EXPLORE_URL)-1) ? sizeof(TRACKER_BASE_URL) : sizeof(EXPLORE_URL)-1;
    for (size_t i = 0; i < sizeof(mock)/sizeof(*mock); i++) {
        if (strncmp(url+base, mock[i].route, strlen(mock[i].route))) continue;
        char path[300];
        const char *dir = getenv("JB_API");
        snprintf(path, sizeof(path), "%s/%s.json", dir ? dir : "", mock[i].file);
        FILE *f = dir ? fopen(path, "rb") : NULL;
        if (f) {
            fseek(f, 0, SEEK_END); long n = ftell(f); rewind(f);
            *out = calloc(1, (size_t)n+1); fread(*out, 1, (size_t)n, f); fclose(f);
        } else if (mock[i].body) *out = _strdup(mock[i].body);
        else {
            char *b = *out = malloc(16384); int n = sprintf(b, "{\"count\":60,\"results\":[");
            for (int k = 0; k < (strstr(url, "page=3") ? 12 : 24); k++) n += sprintf(b+n, "%s{\"name\":\"%s\",\"category\":\"released\",\"era\":{\"name\":\"DRFL\"},\"path\":\"\",\"length\":\"3:14\",\"bpm\":\"100\"}", k ? "," : "", k ? "Song" : "10 Feet");
            sprintf(b+n, "]}");
        }
        return 0;
    }
    return -404;
}

static void explore_wait(void)
{
    for (int i = 0; i < 400; i++) { preview_now += 300000; explore_poll(); if (!busy_exploring()) return; Sleep(5); }
    assert(!"Entdecken laedt nicht");
}

/* Vom Bereich in der Leiste zu Bereich n. */
static void explore_go(int n)
{
    for (int i = 0; i < 4 && g.focus != F_NAV; i++) press(PAD_BUTTON_CIRCLE);
    press(PAD_BUTTON_DOWN);
    while (g.focus == F_EXPLORE) press(PAD_BUTTON_UP);
    press(PAD_BUTTON_DOWN);
    for (int i = 0; i < n; i++) press(PAD_BUTTON_DOWN);
    explore_wait();
}

/* Hoerstatistik fuettern: ein Aufruf je halbe Sekunde. */
static uint64_t mine_clock = 1000000;
static void hear_song(const ApiTrack *track, int seconds, int radio)
{
    stats_tick(track, 0, 0, 0, mine_clock);
    for (int i = 0; i < seconds*2; i++) stats_tick(track, 1, radio, i/2., mine_clock += 500000);
    stats_tick(track, 0, 0, seconds, mine_clock += 500000);
}

static void check_stats(void)
{
    const char *file = "build/preview/stats.dat";
    remove(file);
    assert(stats_load(file) && !stats_count() && !stats_seconds());
    hear_song(&g_tracks[1], 40, 0); hear_song(&g_tracks[2], 100, 0); hear_song(&g_tracks[1], 20, 0); hear_song(NULL, 10, 1);
    assert(stats_count() == 2 && stats_seconds() == 170 && stats_radio_seconds() == 10 && stats_plays() == 2 && stats_day(0) == 170);
    assert(!strcmp(stats_song(0)->path, g_tracks[2].path) && stats_song(1)->seconds == 60 && stats_song(1)->plays == 1);
    stats_tick(&g_tracks[1], 1, 0, 60, mine_clock += 3600000000ULL);              /* Ruhemodus zaehlt nicht */
    assert(stats_seconds() == 170);
    hear_song(&g_tracks[1], 1, 0);
    assert(stats_load(file) && stats_count() == 2 && stats_seconds() == 171);
    uint32_t seconds = 0;
    assert(stats_check(file, &seconds) && seconds == 171);
    FILE *f = fopen(file, "ab"); fputc('x', f); fclose(f);                    /* beschaedigt: beiseite, neu anfangen */
    assert(!stats_check(file, &seconds) && !stats_load(file) && !stats_count() && fopen("build/preview/stats.dat.alt", "rb"));
    ApiTrack many = g_tracks[1];
    for (int i = 0; i < STATS_SONGS+20; i++) { snprintf(many.path, sizeof(many.path), "Compilation/x/%d.mp3", i); hear_song(&many, 1, 0); }
    assert(stats_count() == STATS_SONGS && stats_seconds() == STATS_SONGS+20);
    remove(file); stats_load(file);
    for (int turn = 0; turn < 3; turn++)                                      /* Wiederholung: drei Wiedergaben */
        for (int i = 0; i < 80; i++) stats_tick(&g_tracks[1], 1, 0, i/2., mine_clock += 500000);
    assert(stats_plays() == 3 && stats_song(0)->plays == 3);
    stats_tick(&g_tracks[2], 1, 0, 0, mine_clock += 900000);                  /* kurz angespielt: kein Eintrag */
    stats_tick(&g_tracks[3], 1, 0, 0, mine_clock += 900000);
    stats_tick(&g_tracks[1], 1, 0, 0, mine_clock += 100000);
    assert(stats_count() == 1);
    stats_flush(); remove(file); stats_load(file);
    static const int long_ago[] = {5400, 2700, 1300, 800, 420, 300, 200, 90, 45, 20};
    for (int i = 0; i < 10; i++) hear_song(&g_tracks[10+i*37], long_ago[i], 0);
    puts("[preview] stats OK");
}

static void check_new_sections(int comments, int files, int board, int mine)
{
    const int own = !getenv("JB_API");
    explore_go(comments);
    press(PAD_BUTTON_CROSS);
    S.state = PLAYER_STOPPED;
    if (own) { press(PAD_BUTTON_CROSS); assert(!strncmp(last_command, "play ", 5)); }
    press(PAD_BUTTON_R2); explore_wait(); assert(strstr(explore_last, "/comments?limit=24&before=1"));
    press(PAD_BUTTON_L2); explore_wait(); assert(strstr(explore_last, "/comments?") && !strstr(explore_last, "before"));
    explore_go(files);
    press(PAD_BUTTON_CROSS);
    press(PAD_BUTTON_R2); explore_wait(); assert(strstr(explore_last, "/files?limit=24&offset=24&q="));
    press(PAD_BUTTON_SQUARE); explore_wait(); assert(strstr(explore_last, "offset=0") && strstr(explore_last, "&tag=og"));
    test_keyboard = "10 Feet"; press(PAD_BUTTON_TRIANGLE); explore_wait(); assert(strstr(explore_last, "q=10%20Feet&tag=og"));
    strcpy(last_command, ""); press(PAD_BUTTON_CROSS); if (own) assert(!strncmp(last_command, "play ", 5));
    explore_go(board);
    press(PAD_BUTTON_CROSS);
    for (int i = 0; i < 4; i++) { press(PAD_BUTTON_SQUARE); explore_wait(); }
    assert(strstr(explore_last, "board=xp"));
    press(PAD_BUTTON_RIGHT); press(PAD_BUTTON_CIRCLE);
    const int calls = explore_calls;
    explore_go(mine);
    const int before = explore_calls;
    press(PAD_BUTTON_CROSS); strcpy(last_command, ""); press(PAD_BUTTON_CROSS);
    assert(!strncmp(last_command, "play ", 5));
    press(PAD_BUTTON_SQUARE); explore_poll();
    ui_begin_frame(THEME_BG); draw_shell(); draw_tab(); ui_end_frame();
    press(PAD_BUTTON_SQUARE); explore_poll();
    assert(explore_calls == before && before >= calls);                       /* eigene Statistik fragt niemanden */
    S.state = PLAYER_PLAYING;
}

/* Einmal durch alle Bereiche: laden, lesen, blaettern, filtern, abspielen, Fehler, zurueck in die Leiste. */
static void check_explore(void)
{
    check_stats();
    char fancy[64] = "\U0001D56F\U0001D58A\U0001D59B \U0001F525\u00e9\u0416 \U0001D7D7?\xF0\x9F";
    ui_printable(fancy);
    assert(!strcmp(fancy, "Dev \u00e9\u0416 9?"));
    assert(explore_url(EXPLORE_URL "news/?page=1") && !explore_url(EXPLORE_URL "files/list-all/") && !explore_url(EXPLORE_URL "news/../x") &&
           !explore_url("https://example.com/news/") && !explore_url(EXPLORE_URL "lore/ x"));
    assert(music_snippet_path("Snippets/a/b.mov") && !music_snippet_path("Snippets/../b.mov") && !music_track_path("Snippets/a/b.mov"));
    char url[256];
    music_file_url("Snippets/a b/c.mov", url, sizeof(url), MUSIC_AUDIO);
    assert(!strcmp(url, MUSIC_SNIPPET_URL "Snippets/a%20b/c.mov"));
    enum { S_COMMENTS = 3, S_SONGS = 4, S_ERAS = 5, S_FILES = 6, S_BOARD = 10, S_SNIPS = 11, S_MINE = 15, S_ALL = 17 };
    for (int i = 0; i < S_ALL; i++) {
        explore_wait();
        ui_begin_frame(THEME_BG); draw_shell(); draw_tab(); ui_end_frame();
        const char *paths[COVER_SLOTS]; char tmp[COVER_SLOTS][128];
        assert(visible_paths(paths, tmp) <= COVER_SLOTS && *focus_hints());
        if (i < S_ALL-1) {
            press(PAD_BUTTON_RIGHT); press(PAD_BUTTON_RIGHT);             /* Liste, Details */
            for (int k = 0; k < 4; k++) press(PAD_BUTTON_DOWN);
            ui_begin_frame(THEME_BG); draw_shell(); draw_tab(); ui_end_frame();
            if (g.focus != F_EXPLORE) g.focus = F_EXPLORE;                /* unten fuehrt Runter in den Mini-Player */
            press(PAD_BUTTON_LEFT); press(PAD_BUTTON_CIRCLE);
            assert(g.focus == F_EXPLORE);
            press(PAD_BUTTON_DOWN);
        }
    }
    press(PAD_BUTTON_DOWN); assert(g.focus == F_MINI);                    /* unterer Rand */
    press(PAD_BUTTON_CIRCLE); assert(g.focus == F_EXPLORE);
    press(PAD_BUTTON_CROSS); assert(g.tab == TAB_DISCOVER);               /* Song-Archiv und zurueck */
    press(PAD_BUTTON_CIRCLE); assert(g.tab == TAB_EXPLORE && g.focus == F_EXPLORE);
    for (int i = 0; i < S_ALL-1-S_SNIPS; i++) press(PAD_BUTTON_UP);
    explore_wait();
    press(PAD_BUTTON_CROSS); press(PAD_BUTTON_CROSS);
    if (!getenv("JB_API")) assert(profile_queue_count == 2 && !strcmp(last_command, "play 0") && !strcmp(profile_queue[0].path, "Snippets/10. Outsiders/Racks/A.mov"));
    profile_queue_count = 0;
    press(PAD_BUTTON_CIRCLE);
    for (int i = 0; i < S_SNIPS-S_ERAS; i++) press(PAD_BUTTON_UP);
    explore_wait();
    press(PAD_BUTTON_CROSS); press(PAD_BUTTON_CROSS);                     /* Songs einer Aera */
    explore_wait();
    assert(strstr(explore_last, "songs/?page=1") && strstr(explore_last, "&era="));
    if (!getenv("JB_API")) {
        assert(strstr(explore_last, "era=GB%26GR"));
        press(PAD_BUTTON_R2); explore_wait(); assert(strstr(explore_last, "page=2&"));
        press(PAD_BUTTON_UP); explore_wait(); assert(strstr(explore_last, "page=1&"));   /* oben: letzte Zeile der Seite davor */
        press(PAD_BUTTON_DOWN); explore_wait(); assert(strstr(explore_last, "page=2&"));
        press(PAD_BUTTON_R2); explore_wait(); press(PAD_BUTTON_R2); explore_wait(); assert(strstr(explore_last, "page=3&"));
        press(PAD_BUTTON_SQUARE); explore_wait(); assert(strstr(explore_last, "page=1&") && strstr(explore_last, "category=released"));
        S.state = PLAYER_STOPPED;
        press(PAD_BUTTON_CROSS); assert(!strncmp(last_command, "play ", 5));
        S.state = PLAYER_PLAYING;
        test_keyboard = "10 Feet"; press(PAD_BUTTON_TRIANGLE); explore_wait(); assert(strstr(explore_last, "search=10%20Feet&era=&"));
        stress_offline = 1;
        press(PAD_BUTTON_SQUARE); explore_wait();
        ui_begin_frame(THEME_BG); draw_shell(); draw_tab(); ui_end_frame();
        assert(explore_failed());
        stress_offline = 0;
        press(PAD_BUTTON_CROSS); explore_wait(); assert(!explore_failed());
    }
    for (int i = 0; i < 3 && g.focus != F_NAV; i++) press(PAD_BUTTON_CIRCLE);
    check_new_sections(S_COMMENTS, S_FILES, S_BOARD, S_MINE);
    for (int i = 0; i < 3 && g.focus != F_NAV; i++) press(PAD_BUTTON_CIRCLE);      /* mit Aera ueber die Aeren zurueck */
    assert(g.focus == F_NAV);
    press(PAD_BUTTON_DOWN); assert(g.focus == F_EXPLORE);
    const char *want = getenv("JB_SECTION");
    int section = want ? atoi(want) : 0;
    while (g.focus == F_EXPLORE) press(PAD_BUTTON_UP);                    /* oben hinaus in die Leiste, mit Runter zurueck */
    assert(g.focus == F_NAV);
    press(PAD_BUTTON_DOWN);
    for (int i = 0; i < section; i++) press(PAD_BUTTON_DOWN);
    explore_wait();
    press(PAD_BUTTON_RIGHT);
    puts("[preview] discover page OK");
}

static void option_job(int row)
{
    if (row == O_RESTORE) options_found();
    options_start(row);
    for (int i = 0; i < 400 && (opt_job.busy || opt_job.done); i++) { Sleep(5); options_tick(); }
    assert(!opt_job.busy && !opt_job.done);
}

/* Sichern, etwas aendern, zurueckholen; beschaedigte Sicherung aendert nichts. */
static void check_backup(void)
{
    const char *keep = "build/preview/profil-sicherung.dat", *copy = BACKUP_DIR "/" BACKUP_NAME;
    char old[200];
    snprintf(old, sizeof(old), "%s", profile_file());
    remove(keep); remove(copy); remove("build/preview/stats.dat"); remove(level_file()); level_reload();
    assert(profile_load(keep));
    stats_load("build/preview/stats.dat");
    option_job(O_BACKUP); assert(opt_job.result == BACKUP_NONE);
    option_job(O_RESTORE); assert(opt_job.result == BACKUP_NONE);
    assert(profile_create("Tester") && profile_create_list("Liste") == 1 && profile_toggle_track(0, &g_tracks[3], 0) == 1 && profile_toggle_track(1, &g_tracks[4], 0) == 1);
    hear_song(&g_tracks[3], 50, 0); assert(level_award(500));
    option_job(O_BACKUP); assert(opt_job.result == BACKUP_OK && !strcmp(opt_job.path, copy));
    assert(profile_remove_track(0) && profile_remove_track(0) && profile_track_count() == 0 && level_award(100));
    hear_song(&g_tracks[5], 90, 0);
    option_job(O_RESTORE); assert(opt_job.result == BACKUP_OK);
    assert(profile_track_count() == 2 && !strcmp(profile_track(1)->path, g_tracks[4].path) && profile_track(1)->list == 1);
    assert(level_xp() == 600 && stats_seconds() == 140);                     /* hier steht mehr: bleibt */
    remove(stats_file()); stats_load("build/preview/stats.dat"); remove(level_file()); level_reload(); remove(keep); profile_load(keep);
    option_job(O_RESTORE); assert(opt_job.result == BACKUP_OK && profile_track_count() == 2 && level_xp() == 500 && stats_seconds() == 50);
    /* Tauschen schlaegt fehl (Kopie laesst sich nicht anlegen): nichts geht verloren, Fehler wird gemeldet */
    assert(profile_remove_track(0));
    _mkdir("build/preview/profil-sicherung.dat.vorher.tmp");
    option_job(O_RESTORE); assert(opt_job.result == BACKUP_FAILED && profile_track_count() == 1 && level_xp() == 500);
    _rmdir("build/preview/profil-sicherung.dat.vorher.tmp");
    option_job(O_RESTORE); assert(opt_job.result == BACKUP_OK && profile_track_count() == 2);
    /* Stick steckt, seine Sicherung ist kaputt: nicht stillschweigend die der Konsole nehmen */
    const char *stick = "build/preview/JuiceBox/" BACKUP_NAME;
    test_usb = "build/preview";
    options_found(); assert(strstr(opt_state.found, "Konsole") || strstr(opt_state.found, "onsol"));
    option_job(O_BACKUP); assert(opt_job.result == BACKUP_OK && !strcmp(opt_job.path, stick));
    options_found(); assert(strstr(opt_state.found, "USB") && strstr(opt_state.found, "202"));
    options_write(stick, "abgebrochen");
    assert(profile_remove_track(0));
    option_job(O_RESTORE); assert(opt_job.result == BACKUP_BROKEN && profile_track_count() == 1);
    /* angezeigt war der Stick, dann gezogen: es kommt nicht die der Konsole */
    options_found(); remove(stick); options_start(O_RESTORE);
    for (int i = 0; i < 400 && (opt_job.busy || opt_job.done); i++) { Sleep(5); options_tick(); }
    assert(opt_job.result == BACKUP_NONE && profile_track_count() == 1);
    test_usb = NULL;
    option_job(O_RESTORE); assert(opt_job.result == BACKUP_OK && profile_track_count() == 2);
    FILE *f = fopen(copy, "r+b"); fseek(f, 400, SEEK_SET); fputc(0x55, f); fclose(f);
    assert(profile_remove_track(0));
    option_job(O_RESTORE); assert(opt_job.result == BACKUP_BROKEN && profile_track_count() == 1 && level_xp() == 500);
    f = fopen("build/preview/xp.txt", "wb"); fputs("5000junk", f); fclose(f);
    assert(!level_read("build/preview/xp.txt")); remove("build/preview/xp.txt");
    /* gueltige Pruefsumme, aber kein Profil darin: der alte Stand kommt zurueck */
    const char *const odd[3] = {"build/preview/kein-profil.txt", "build/preview/fehlt1", "build/preview/fehlt2"};
    options_write(odd[0], "kein Profil"); char where[160]; assert(backup_write(odd, where, sizeof(where)) == BACKUP_OK);
    option_job(O_RESTORE); assert(opt_job.result == BACKUP_BROKEN && profile_track_count() == 1);
    remove(copy); remove(keep); remove(odd[0]); remove(level_file()); level_reload();
    profile_load(old); g.toast_frames = 0;
    puts("[preview] backup OK");
}

static void page_show(int page, UiTexture *current)
{
    static const int tabs[] = {TAB_LIBRARY, TAB_ALBUMS, TAB_ALBUMS, TAB_TRACKER, TAB_CHARTS, TAB_DISCOVER, TAB_SEARCH, TAB_DOWNLOADS,
                               TAB_SETTINGS, TAB_SETTINGS, TAB_SETTINGS, TAB_SETTINGS, TAB_SETTINGS, TAB_HOME, TAB_LIBRARY, TAB_RADIO, TAB_EXPLORE, TAB_HOME, TAB_HOME, TAB_HOME, TAB_HOME};
    int index = music_match_title(g_tracks, g_archive_count, "10 Feet", 1);
    preview_now = sceKernelGetProcessTime();        /* ab hier steht die Uhr */
    S = (EngineStatus){.state = PLAYER_PLAYING, .pos = 49.4, .dur = 194, .index = index, .count = g_track_count, .volume = 24000};
    g.playing = index;
    mock_feed = 1;
    if (page <= PAGE_GRID_OVER) check_grid(page-PAGE_GRID);
    else set_tab(tabs[page-PAGE_LIBRARY], 0);
    if (page == PAGE_LIBRARY) for (int i = 0; i < 3; i++) press(PAD_BUTTON_DOWN);
    if (page == PAGE_ALBUM) press(PAD_BUTTON_CROSS);
    if (page == PAGE_SEARCH) {
        open_search_editor();
        for (int i = 0; i < 19; i++) press(PAD_BUTTON_RIGHT);
        press(PAD_BUTTON_CROSS);
        press(PAD_BUTTON_OPTIONS);
    }
    if (page >= PAGE_OPT_PLAY && page <= PAGE_OPT_SYS) {
        g.settings_sel = 0;
        for (int i = PAGE_OPT_PLAY; i < page; i++) press(PAD_BUTTON_R2);
        assert(g.settings_sel == opt_first[page-PAGE_OPT_PLAY]);
        press(PAD_BUTTON_L2); press(PAD_BUTTON_R2);
        if (page == PAGE_OPT_PLAY) {                 /* Hintergrundwiedergabe: X oder Pfeil schaltet um, Zuruecksetzen laesst sie in Ruhe */
            assert(!core_bg_enabled());
            press(PAD_BUTTON_CROSS); assert(core_bg_enabled());
            press(PAD_BUTTON_LEFT); assert(!core_bg_enabled());
            press(PAD_BUTTON_RIGHT); assert(core_bg_enabled());
            options_change(O_RESET, 0, 1); options_change(O_RESET, 0, 1);
            assert(core_bg_enabled());
            press(PAD_BUTTON_DOWN);
            press(PAD_BUTTON_RIGHT); press(PAD_BUTTON_RIGHT);
            assert(opt_sleep[opt_state.sleep] == 30 && opt_state.sleep_at);
            press(PAD_BUTTON_LEFT);
            assert(opt_sleep[opt_state.sleep] == 15);
            preview_now += 15*60000000ULL + 1;
            options_tick();
            assert(!strcmp(last_command, "stop") && !opt_state.sleep_at);
            press(PAD_BUTTON_RIGHT);
            press(PAD_BUTTON_UP); assert(g.settings_sel == O_BACKGROUND);
            g.toast_frames = 0;
        }
        if (page == PAGE_OPT_LOOK) {
            const Options was = opt;
            for (int i = 0; i < THEME_COUNT; i++) { press(PAD_BUTTON_RIGHT); assert(theme_name(opt.design)); }
            assert(opt.design == was.design);
            press(PAD_BUTTON_LEFT); options_tick();
            assert(theme_get() == opt.design && theme_get() != was.design);
            press(PAD_BUTTON_RIGHT);
            press(PAD_BUTTON_DOWN); press(PAD_BUTTON_CROSS); options_tick();
            assert(ui_motion() == opt.motion && opt.motion == (was.motion+1)%MOTION_COUNT);
            press(PAD_BUTTON_UP); opt = was; options_look();
            remove(OPTIONS_FILE);
        }
        if (page == PAGE_OPT_VIEW) {                 /* speichern, laden, kaputte Datei, Abdunkeln */
            Options was;
            press(PAD_BUTTON_DOWN); press(PAD_BUTTON_LEFT); press(PAD_BUTTON_DOWN); press(PAD_BUTTON_RIGHT); press(PAD_BUTTON_RIGHT);
            assert(opt.start == NAV_COUNT-1 && opt.dim == 2);
            was = opt; opt = opt_default; options_load();
            assert(!memcmp(&was, &opt, sizeof(opt)));
            options_write(OPTIONS_FILE, "1 0 2 0 3 1\n"); opt = opt_default; options_load();      /* Datei der ersten 2.0 */
            assert(!opt.resume && opt.seek == 2 && opt.start == 3 && opt.dim == 1 && opt.motion == opt_default.motion);
            options_write(OPTIONS_FILE, "2 1 1 1 0 0 99 1\n"); opt = opt_default; opt.dim = 1; options_load();
            assert(opt.design == 0 && opt.dim == 1);
            options_write(OPTIONS_FILE, "2 1 2 1 0 0 1 1\n"); opt = opt_default; options_load();     /* Datei der 2.0 ohne Uebergang */
            assert(opt.seek == 2 && opt.design == 1 && opt.fade == opt_default.fade && !strcmp(last_command, "fade 4"));
            options_write(OPTIONS_FILE, "3 1 2 1 0 0 1 1 9\n"); opt = opt_default; options_load();
            assert(!memcmp(&opt_default, &opt, sizeof(opt)));
            options_write(OPTIONS_FILE, "1 1 99 1 0 0"); opt = opt_default; options_load();
            assert(!memcmp(&opt_default, &opt, sizeof(opt)));
            opt.dim = 2; options_dimmed(PAD_BUTTON_UP); preview_now += 1;
            assert(!options_dimmed(0));
            preview_now += 5*60000000ULL + 1;
            assert(options_dimmed(0) && options_dimmed(PAD_BUTTON_CROSS) && options_dimmed(PAD_BUTTON_CROSS));
            assert(!options_dimmed(0) && !options_dimmed(PAD_BUTTON_CROSS));
            remove(OPTIONS_FILE);
        }
        if (page == PAGE_OPT_DATA) {                 /* Loeschen erst nach dem zweiten X; Weiterhoeren */
            press(PAD_BUTTON_DOWN); press(PAD_BUTTON_CROSS);
            assert(opt_state.armed == O_CACHE && !opt_job.busy);
            remove(RESUME_FILE); *opt_state.path = 0; opt = opt_default;
            S.pos = 73; options_tick();
            assert(!strcmp(opt_state.path, g_tracks[index].path));
            *opt_state.path = 0; opt_state.pos = 0; options_load();
            assert(!strcmp(opt_state.path, g_tracks[index].path) && opt_state.pos == 73 && options_resume_title());
            S.state = PLAYER_STOPPED; S.dur = 0; options_resume_play();
            S.state = PLAYER_PLAYING; S.pos = 0; options_tick();
            assert(opt_state.seek_to == 73);
            S.dur = 194; options_tick();
            assert(!strcmp(last_command, "seek 73.0") && !opt_state.seek_to);
            profile_queue[0] = g_tracks[index];              /* ein Snippet verdraengt das gemerkte Lied nicht */
            snprintf(profile_queue[0].path, sizeof(profile_queue[0].path), "Snippets/x/y.mov");
            profile_queue_count = 1; S.count = 1; S.index = 0; sync_playing();
            test_elapsed += 60000000; preview_now += 60000000; options_tick();
            assert(!strcmp(now_playing_track()->path, "Snippets/x/y.mov") && !strcmp(opt_state.path, g_tracks[index].path));
            profile_queue_count = 0; S.count = g_track_count; S.index = index; sync_playing();
            check_backup();
            options_start(O_REPORT);                         /* laeuft nebenher und raeumt sich auf */
            for (int i = 0; i < 400 && (opt_job.busy || opt_job.done); i++) { Sleep(5); options_tick(); }
            assert(!opt_job.busy && !opt_job.done && opt_job.result == -1);
            remove(RESUME_FILE);
        }
        if (page == PAGE_OPT_SYS) {
            press(PAD_BUTTON_DOWN); press(PAD_BUTTON_RIGHT); press(PAD_BUTTON_RIGHT);
            assert(g.settings_sel == O_BUG && !strcmp(options_bug(opt_state.bug, 1), "picture"));
            test_keyboard = "Das Bild flackert"; press(PAD_BUTTON_CROSS);
            assert(opt_state.typing);
            options_tick();
            assert(!opt_state.typing && !test_keyboard && g.toast_frames > 0);
            g.toast_frames = 0;
        }
        puts("[preview] options page OK");
    }
    if (page == PAGE_REPORT) {                       /* Grund waehlen, Abbrechen, nur hier stumm */
        S = (EngineStatus){.state = PLAYER_PLAYING, .radio = 1, .index = -1, .volume = 24000};
        g_radio = (RadioInfo){.title = "Lost (Fan Edit)", .artist = "Juice WRLD", .status = 1, .duration = 200, .elapsed = 40};
        fm.station = RADIO_LIVE;
        g.focus = F_RADIO; fm.focus = RF_SKIP;
        press(PAD_BUTTON_CROSS); assert(fm.menu == FM_MENU_REPORT && fm.report_row == FR_CANCEL);
        press(PAD_BUTTON_CROSS); assert(!fm.menu && !*fm.reported && !fm_live_muted());
        press(PAD_BUTTON_CROSS); press(PAD_BUTTON_UP); press(PAD_BUTTON_CROSS); assert(fm_live_muted() && !fm.menu);
        strcpy(g_radio.title, "Next Song"); assert(!fm_live_muted());
        press(PAD_BUTTON_CROSS); press(PAD_BUTTON_CIRCLE); assert(!fm.menu && g.focus == F_RADIO);
        press(PAD_BUTTON_CROSS); press(PAD_BUTTON_DOWN); assert(!fm.report_row);
        puts("[preview] report window OK");
    }
    if (page == PAGE_EXPLORE) check_explore();
    if (page == PAGE_NAV) { g.home_quick = H_PLAY; g.focus = F_NAV; }
    if (page == PAGE_MINI) { press(PAD_BUTTON_L3); press(PAD_BUTTON_DOWN); assert(g.mini_sel == NP_SEEK); }
    charts_poll(); tracker_poll(); discover_poll();
    if (page < PAGE_LIBRARY || g.tab != TAB_HOME) {
        const char *paths[COVER_SLOTS];
        char tmp[COVER_SLOTS][128];
        int n = visible_paths(paths, tmp);
        for (int i = 0; i < n; i++) {
            ui_texture_free(&g.visible_covers[i]);
            if (paths[i] && *paths[i]) bundled_texture(paths[i], &g.visible_covers[i]);
        }
    }
    ambient_for_screen();
    if (page == PAGE_NAV) { ui_begin_frame(THEME_BG); draw_tab(); ui_end_frame(); preview_now += 2000000; }
    if (getenv("JB_MOTION") && page <= PAGE_GRID_OVER) {        /* nur zum Messen */
        LARGE_INTEGER from, to, rate;
        ui_set_motion(atoi(getenv("JB_MOTION")));
        QueryPerformanceFrequency(&rate);
        QueryPerformanceCounter(&from);
        for (int i = 0; i < 200; i++) { ui_begin_frame(THEME_BG); grid_draw("10 Feet"); }
        QueryPerformanceCounter(&to);
        printf("[messung] mittel %.2f ms\n", (to.QuadPart-from.QuadPart)*5.0/rate.QuadPart);
    }
    ui_begin_frame(THEME_BG);
    if (page <= PAGE_GRID_OVER) grid_draw("10 Feet");
    else {
        draw_shell();
        draw_tab();
        ui_draw_footer(focus_hints(), extra_hints());
        ui_draw_miniplayer(current, "10 Feet", "Juice WRLD · Death Race for Love", 1, S.pos, S.dur, 0, 0, 0, mini_focus(), 0);
        if (fm.menu == FM_MENU_REPORT) fm_report_draw();
        if (page >= PAGE_UPDATE_LOAD) {
            update_check();
            for (int i = 0; i < 1000 && update_state() != UPDATE_BROKEN; i++) { Sleep(1); update_tick(); }
            assert(update_gate() == UPDATE_BROKEN && !strcmp(update_version(), "2.10"));    /* ohne Pruefsumme wird nichts geladen */
            update_gate_draw(page == PAGE_UPDATE_LOAD ? UPDATE_LOADING : page == PAGE_UPDATE ? UPDATE_READY : UPDATE_BROKEN, 64);
            update_gate_input(UPDATE_BROKEN, PAD_BUTTON_CIRCLE);
            assert(!update_gate());
        }
    }
    ui_end_frame();
}

/* Radio aus: nichts blinkt, und beim Titelwechsel bleibt das alte Bild bis zum neuen stehen. */
static void check_radio_idle(void)
{
    const int motion = ui_motion();
    ui_set_motion(MOTION_OFF);
    set_tab(TAB_RADIO, 0);
    S = (EngineStatus){.index=-1};
    fm.started = fm.waiting = 0;
    fm.station = RADIO_LIVE;
    fm.changed = 1;
    assert(!fm_on());
    unsigned first = 0;
    for (int i = 0; i < 8; i++) {
        preview_now = 50000000+i*260000;
        ui_begin_frame(THEME_BG);
        draw_radio_tab();
        ui_end_frame();
        const unsigned hash = engine_hash(preview_frame, 1920*1080*4, 0);
        if (!i) first = hash;
        assert(hash == first);
    }
    snprintf(g_radio_art, sizeof(g_radio_art), "@radio:10 Feet");
    sync_visible_covers();
    ui_texture_free(&g.visible_covers[0]);
    assert(bundled_texture("@radio:10 Feet", &g.visible_covers[0]));
    g.cover_checked[0] = 1;
    const void *before = g.visible_covers[0].px;
    snprintf(g_radio_art, sizeof(g_radio_art), "@radio:I SWEAR");
    sync_visible_covers();
    assert(g.visible_covers[0].px == before && g_tile_pending[0]);
    assert(bundled_texture("@radio:I SWEAR", &g_tile_results[0].texture));
    g_tile_results[0].ready = 1;
    sync_visible_covers();
    assert(g.visible_covers[0].px && g.visible_covers[0].px != before);
    snprintf(g_radio_art, sizeof(g_radio_art), "@radio:Ohne Bild");
    sync_visible_covers();
    assert(g.visible_covers[0].px);
    g_tile_results[0].ready = 1;                                /* kein Bild gefunden: kein falsches zeigen */
    sync_visible_covers();
    assert(!g.visible_covers[0].px);
    g_radio_art[0] = 0;
    preview_now = 0;
    ui_set_motion(motion);
    puts("[preview] radio off: still picture, cover swap without a gap OK");
}
