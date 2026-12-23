/* Deterministic input frames. Network, engine, pad and USB are host doubles. */
static void check_switches(void)
{
    static const int modes[] = {EXTRA_QUIZ, EXTRA_CUP, EXTRA_CARDS, EXTRA_LEVEL,
        EXTRA_SPACE, EXTRA_PARTY, -TAB_PLAYER, -TAB_LIBRARY,
        -TAB_CHARTS, -TAB_DOWNLOADS};
    static const unsigned keys[] = {0, ORBIS_PAD_BUTTON_UP, ORBIS_PAD_BUTTON_DOWN,
        ORBIS_PAD_BUTTON_LEFT, ORBIS_PAD_BUTTON_RIGHT, ORBIS_PAD_BUTTON_CROSS,
        ORBIS_PAD_BUTTON_SQUARE, ORBIS_PAD_BUTTON_CIRCLE};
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
            press(ORBIS_PAD_BUTTON_CROSS);
            if (mode == EXTRA_QUIZ) assert(quiz_active() && clip_status == CLIP_PLAYING);
            else if (mode == EXTRA_CUP) assert(cup_active());
            else if (mode == EXTRA_CARDS) assert(cards_active());
            else assert(extras_active() == mode);
            if (mode == EXTRA_PARTY) assert(listening);
        } else if (g.tab == TAB_DOWNLOADS || (g.tab == TAB_PLAYER && !show_lyrics))
            press(ORBIS_PAD_BUTTON_TRIANGLE);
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
        if (visit & 1) press(ORBIS_PAD_BUTTON_CIRCLE);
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
