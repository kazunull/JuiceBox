/* Deterministic input frames. Network, engine, pad and USB are host doubles. */
static void check_switches(void)
{
    static const int modes[] = {EXTRA_QUIZ, EXTRA_CUP, EXTRA_CARDS, EXTRA_LEVEL,
        EXTRA_SPACE, EXTRA_PARTY, -TAB_PLAYER, -TAB_LIBRARY,
        -TAB_CHARTS, -TAB_DOWNLOADS};
    static const unsigned keys[] = {0, PAD_BUTTON_UP, PAD_BUTTON_DOWN,
        PAD_BUTTON_LEFT, PAD_BUTTON_RIGHT, PAD_BUTTON_CROSS,
        PAD_BUTTON_SQUARE, PAD_BUTTON_CIRCLE};
    unsigned seed = 242;
    stress_offline = 1;
    check_chat();
    test_elapsed += 2100000;
    chat_tick(1);
    assert(running_chat);
    chat_leave();
    leave_modes();
    assert(!running_chat && !chat.count && !text_input_active());
    int exports = export_calls;
    for (int visit = 0; visit < 1980; visit++) {
        int mode = modes[visit % (sizeof(modes)/sizeof(modes[0]))];
        profile_queue_count = g.local_queue = 0;
        S = (EngineStatus){.state=PLAYER_PLAYING,.count=g_track_count,.index=0};
        sync_playing();
        set_tab(mode >= 0 ? TAB_EXTRAS : -mode, 0);
        if (mode >= 0) {
            extras_select(mode);
            press(PAD_BUTTON_CROSS);
            if (mode == EXTRA_QUIZ) assert(quiz_active() && clip_status == CLIP_PLAYING);
            else if (mode == EXTRA_CUP) assert(cup_active());
            else if (mode == EXTRA_CARDS) assert(cards_active());
            else assert(extras_active() == mode);
            if (mode == EXTRA_PARTY) assert(listening);
        } else if (g.tab == TAB_DOWNLOADS || (g.tab == TAB_PLAYER && !show_lyrics))
            press(PAD_BUTTON_TRIANGLE);
        for (int f = 0; f < 8; f++) {
            test_elapsed += 16667;
            seed = seed * 1664525u + 1013904223u;
            chat_tick(0);
            charts_poll();
            cards_poll(g.tab == TAB_EXTRAS);
            if (clip_status == CLIP_PLAYING && f == 3)
                clip_status = seed & 256 ? CLIP_FAILED : CLIP_DONE;
            if (f && (! (mode >= 0) || extras_active() || quiz_active() || cup_active() || cards_active()))
                press(keys[seed >> 29]);
            lyrics_poll(now_playing_track(), (g.tab == TAB_PLAYER && show_lyrics), f);
            (void)frame_signature();
            if (!quiz_active()) assert(!clip_status);
            if (extras_active() != EXTRA_PARTY) assert(!listening);
        }
        if (visit & 1) press(PAD_BUTTON_CIRCLE);
        leave_modes();
        assert(!listening && !*party_key && !clip_status && !running_chat);
        assert(!light_value && !motor_value && !extras_active() && !quiz_active() && !cup_active() && !cards_active());
    }
    assert(export_calls - exports == 198);
    chat_shutdown();
    charts_shutdown();
    lyrics_shutdown();
    export_shutdown();
    stress_offline = show_lyrics = 0;
    set_tab(TAB_HOME, 0);
    puts("[preview] 15840 input frames, 1980 visits, offline and cleanup OK");
}

static int nav_patient;
static void nav_frame(unsigned key)
{
    test_elapsed += 16667;
    for (int i = 0; nav_patient && i < 2000 && (busy_exploring() || tracker_loading() || discover_loading()); i++) {
        Sleep(1);
        discover_poll(); explore_poll(); tracker_poll();
    }
    discover_poll(); explore_poll(); tracker_poll(); charts_poll();
    if (key) press(key);
    (void)frame_signature();
}

static const char *nav_name(void) { static char t[64]; snprintf(t, sizeof(t), "tab %d focus %d", g.tab, g.focus); return t; }

/* Jede Seite: Kreis fuehrt immer zur oberen Leiste, Hoch und Runter kommen an beiden Enden heraus. */
static void check_navigation(int online)
{
    static const unsigned keys[] = {PAD_BUTTON_UP, PAD_BUTTON_DOWN, PAD_BUTTON_LEFT, PAD_BUTTON_RIGHT, PAD_BUTTON_CROSS,
        PAD_BUTTON_SQUARE, PAD_BUTTON_TRIANGLE, PAD_BUTTON_L2, PAD_BUTTON_R2, PAD_BUTTON_L3, PAD_BUTTON_R3, PAD_BUTTON_TOUCH_PAD,
        PAD_BUTTON_DOWN, PAD_BUTTON_DOWN, PAD_BUTTON_UP, PAD_BUTTON_RIGHT};
    enum { PAGES = NAV_COUNT+3 };                             /* dazu die Seiten ohne eigenen Knopf */
    int tabs[PAGES] = {[NAV_COUNT] = TAB_PLAYER, TAB_SEARCH, TAB_DISCOVER};
    for (int i = 0; i < NAV_COUNT; i++) tabs[i] = k_nav[i].tab;
    unsigned seed = 999, presses = 0;
    int bad = 0;
    stress_offline = !online;
    nav_online = online;
    for (int round = 0; round < 60; round++) {
        nav_patient = !(round & 1);
        for (int n = 0; n < PAGES; n++) {
            leave_modes();
            S = (EngineStatus){.state=PLAYER_PLAYING,.count=g_track_count,.index=0};
            sync_playing();
            set_tab(tabs[n], 1);
            g.focus = F_NAV;
            nav_frame(PAD_BUTTON_DOWN);
            if (g.focus == F_NAV) { printf("[nav] %s: Runter oeffnet die Seite nicht\n", nav_name()); bad++; continue; }
            if (!round) {
                int down = 0, up = 0;
                while (g.focus != F_MINI && down < 4000) { nav_frame(PAD_BUTTON_DOWN); down++; }
                if (g.focus != F_MINI) { printf("[nav] %s: Runter kommt nie zum Mini-Player\n", nav_name()); bad++; }
                nav_frame(PAD_BUTTON_CIRCLE);
                if (g.focus == F_MINI || g.focus == F_NAV) { printf("[nav] %s: Mini-Player fuehrt nicht zurueck\n", nav_name()); bad++; }
                while (g.focus != F_NAV && up < 4000) { nav_frame(PAD_BUTTON_UP); up++; }
                if (g.focus != F_NAV) { printf("[nav] %s: Hoch kommt nie zur Leiste\n", nav_name()); bad++; }
                presses += down+up;
                nav_frame(PAD_BUTTON_DOWN);
            }
            unsigned trail[40];
            int steps = 5 + round % 36;
            for (int i = 0; i < steps; i++) {
                seed = seed*1664525u + 1013904223u;
                trail[i] = keys[seed >> 28];
                nav_frame(trail[i]);
                presses++;
            }
            int back = 0;
            while ((g.focus != F_NAV || np.opened || cup_active() || cards_active() || quiz_active() || grid_active() ||
                    extras_active() || chat_panel_active()) && back < 14) {
                if (text_input_active()) { text_input_close(); }
                nav_frame(PAD_BUTTON_CIRCLE);
                test_elapsed += 400000;
                back++;
            }
            if (g.focus != F_NAV) {
                printf("[nav] Start %d, %s: Kreis kommt nicht zur Leiste, Weg:", tabs[n], nav_name());
                for (int i = 0; i < steps; i++) printf(" %x", trail[i]);
                puts("");
                bad++;
            }
        }
    }
    leave_modes();
    nav_online = nav_patient = stress_offline = 0;
    set_tab(TAB_HOME, 0);
    printf("[nav] %s: %d Seiten, %u Tasten, %d Fehler\n", online ? "mit Daten" : "ohne Netz", PAGES, presses, bad);
    fflush(stdout);
    assert(!bad);
}
