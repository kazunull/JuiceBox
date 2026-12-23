#include "../src/cards.c"

/* Beispielantworten aus server/cards.py: tools/preview/cards_page.json und cards_open.json */
static struct { int status, lost, calls, opens; char last[120]; } cards_mock;
static char cards_page_text[20000], cards_open_text[400], cards_page_now[20000];

static int mock_cards(const char *path, const char *token, const char *body, char *out, size_t cap)
{
    int value, end = 0;
    cards_mock.calls++;
    assert(strlen(token) == 64 && body);
    *out = 0;
    snprintf(cards_mock.last, sizeof(cards_mock.last), "%s %s", path, body);
    if (cards_mock.status != 200) return cards_mock.status;
    if (!strcmp(path, "/cards")) {
        assert(sscanf(body, "{\"level\":%d}%n", &value, &end) == 1 && end && !body[end] && value == level_current());
        snprintf(out, cap, "%s", cards_page_now);
    } else if (!strcmp(path, "/cards/open")) {
        cards_mock.opens++;
        if (cards_mock.lost) { cards_mock.lost = 0; return 0; }
        snprintf(out, cap, "%s", cards_open_text);
    } else {
        assert(sscanf(body, "{\"card\":%d}%n", &value, &end) == 1 && end && !body[end]);
        if (!strcmp(path, "/cards/craft")) snprintf(out, cap, "{\"shards\":13}");
        else snprintf(out, cap, "{\"favorite\":%d}", value);
    }
    return 200;
}

static void cards_settle(void) { for (int i = 0; i < 4; i++) cards_poll(1); }
static void cards_press(uint32_t button) { press(button); cards_settle(); }

static void cards_load_covers(void)
{
    const char *paths[COVER_SLOTS];
    char keys[COVER_SLOTS][128];
    int n = visible_paths(paths, keys);
    for (int i = 0; i < COVER_SLOTS; i++) ui_texture_free(&g.visible_covers[i]);
    for (int i = 0; i < n; i++) if (*paths[i]) assert(bundled_texture(paths[i], &g.visible_covers[i]));
}

static void cards_render(void)
{
    ambient_for_screen();
    ui_begin_frame(THEME_BG);
    cards_draw(g.visible_covers);
    ui_end_frame();
}

static void cards_open_page(void)
{
    set_tab(TAB_EXTRAS, 0);
    extras_select(EXTRA_CARDS);
    press(ORBIS_PAD_BUTTON_CROSS);
    assert(cards_active() && frame_signature() != frame_signature());
    cards_settle();
}

/* Menue und Turnierseite zeigen Stand und Lieblingskarte. */
static void cards_prefetch(void)
{
    cup_fixture("tools/preview/cards_page.json", cards_page_text, sizeof(cards_page_text));
    strcpy(cards_page_now, cards_page_text);
    char token[65];
    memset(token, 'c', 64);
    token[64] = 0;
    FILE *f = fopen(SERVER, "wb");
    assert(f && fputs("https://chat.example", f) >= 0 && !fclose(f) && write_account("https://chat.example", token));
    cards_mock.status = 200;
    cards.asked_at = 0;
    cards_settle();
    if (getenv("JB_CARDS_NONE")) cards.page.pack_count = 0;
    assert(cards_summary().known);
    remove(SERVER); remove(ACCOUNT);
}

static void check_cards(int mode)
{
    static CardPage page;
    static char ids[CARD_COUNT][120], cut[sizeof(cards_page_text)];
    CardDraw drawn[3];
    int shards, wrong = 0;
    cup_fixture("tools/preview/cards_page.json", cards_page_text, sizeof(cards_page_text));
    cup_fixture("tools/preview/cards_open.json", cards_open_text, sizeof(cards_open_text));
    strcpy(cards_page_now, cards_page_text);
    size_t length = strlen(cards_page_text);
    assert(cards_read_page(cards_page_text, cards_page_text+length, &page, ids));
    assert(page.tiers[0] == 160 && page.serial[291] == 4 && page.serial[3] == -1 && page.shards == 18 && page.favorite == 292 && page.pack_count == 4);
    /* Jede Karte ist in der App bekannt, hat ein Cover und laesst sich abspielen. */
    for (int i = 0; i < CARD_COUNT; i++) {
        CardSong song;
        char key[128];
        card_song(ids[i], &song);
        snprintf(key, sizeof(key), "@id:%s", ids[i]);
        int fine = *song.title && (*song.year || *song.length) && *song.era && cover_has_bundled(key) && vault_audio(vault_song_by_id(ids[i])) >= 0;
        if (!fine) fprintf(stderr, "[cards] %d %s: '%s' '%s' '%s' '%s' cover=%d audio=%d\n", i+1, ids[i], song.title, song.year, song.length, song.era,
                          cover_has_bundled(key), vault_audio(vault_song_by_id(ids[i])));
        wrong += !fine;
        assert(song.title[strlen(song.title)-1] != ' ' && !strpbrk(song.title+1, "(*["));
    }
    assert(!wrong);
    for (size_t n = 1; n < length; n += n < length-900 ? 97 : 1) {
        memcpy(cut, cards_page_text, n);
        cut[n] = 0;
        assert(js_skip_value(cut, cut+n) != cut+n);
        cards_read_page(cut, cut+n, &page, ids);
    }
    const char *bad[] = {"", "{}", "[]", "{\"cards\":[]}", "{\"cards\":[[1,1,0,0],[301,1,0,0],[2,1,0,0]],\"shards\":1}", "{\"cards\":[[1,1,0,0]],\"shards\":1}"};
    for (int i = 0; i < 6; i++)
        assert(!cards_read_page(bad[i], bad[i]+strlen(bad[i]), &page, ids) && !cards_read_pack(bad[i], bad[i]+strlen(bad[i]), drawn, &shards));

    remove(SERVER); remove(ACCOUNT); remove(XP_FILE);
    xp = 7850;
    memset(&chat, 0, sizeof(chat));
    cards_mock.status = 200;
    cards_open_page();                                      /* kein Server eingerichtet */
    assert(cards.error == CARDS_NO_SERVER && !cards.loaded && card_art.ready);
    cards_render();
    cards_press(ORBIS_PAD_BUTTON_CROSS);
    assert(cards_active() && !cards_mock.calls);
    cards_press(ORBIS_PAD_BUTTON_CIRCLE);
    assert(!cards_active() && g.tab == TAB_EXTRAS);
    { FILE *f = fopen(SERVER, "wb"); assert(f); fputs("https://chat.example", f); fclose(f); }
    chat_enter();
    chat_leave();
    cards_open_page();                                      /* ohne Namen: X fuehrt zur Anmeldung */
    assert(cards.error == CARDS_NO_ACCOUNT);
    cards_render();
    cards_press(ORBIS_PAD_BUTTON_CROSS);
    assert(!cards_active() && g.tab == TAB_RADIO);
    char token[65];
    memset(token, 'c', 64);
    token[64] = 0;
    assert(write_account("https://chat.example", token));
    const int codes[] = {0, 401, 423, 429, 480, 503};
    for (int i = 0; i < 6; i++) {
        cards_mock.status = codes[i];
        cards_open_page();
        assert(!cards.loaded && cards.error == (codes[i] ? codes[i] : CARDS_OFFLINE));
        cards_render();
        cards_press(ORBIS_PAD_BUTTON_CIRCLE);
    }
    cards_mock.status = 200;
    snprintf(cards_page_now, 100, "%s", cards_page_text);   /* kaputte Antwort */
    cards_open_page();
    assert(!cards.loaded && cards.error == CARDS_OFFLINE);
    strcpy(cards_page_now, cards_page_text);
    cards_press(ORBIS_PAD_BUTTON_CROSS);
    assert(cards.loaded && !cards.error && cards_summary().packs == 4 && cards_summary().owned == cards.page.owned);
    cards_load_covers();
    cards_render();

    /* Album: Raender, Stufen, letzte Reihe */
    cards_press(ORBIS_PAD_BUTTON_LEFT); cards_press(ORBIS_PAD_BUTTON_UP);
    assert(cards.selected == 1 && !cards.top);
    cards_press(ORBIS_PAD_BUTTON_L1);
    assert(cards.selected == 1);
    const int starts[] = {161, 251, 291, 291};
    for (int i = 0; i < 4; i++) {
        cards_press(ORBIS_PAD_BUTTON_R1);
        assert(cards.selected == starts[i] && (cards.selected-1)/7 >= cards.top && (cards.selected-1)/7 < cards.top+3);
        cards_load_covers();
        cards_render();
    }
    for (int i = 0; i < 5; i++) cards_press(ORBIS_PAD_BUTTON_DOWN);
    assert(cards.selected == 298 && cards.top == 40);
    cards_select(293);
    cards_press(ORBIS_PAD_BUTTON_RIGHT);
    cards_press(ORBIS_PAD_BUTTON_DOWN);
    assert(cards.selected == 300);
    cards_press(ORBIS_PAD_BUTTON_L1);
    assert(cards.selected == 291);
    cards_press(ORBIS_PAD_BUTTON_L1);
    assert(cards.selected == 251);

    /* Eigene Karte: abspielen und Lieblingskarte */
    cards_select(1);
    cards_press(ORBIS_PAD_BUTTON_CROSS);
    assert(cards.view == CARDS_DETAIL);
    last_command[0] = 0;
    cards_press(ORBIS_PAD_BUTTON_CROSS);
    int track = -1;
    assert(sscanf(last_command, "play %d", &track) == 1 && !strcmp(g_tracks[track].vault_id, cards.song[0].id) && cards_active());
    cards_press(ORBIS_PAD_BUTTON_DOWN);
    cards_press(ORBIS_PAD_BUTTON_CROSS);
    assert(cards.page.favorite == 1);
    int calls = cards_mock.calls;
    cards_press(ORBIS_PAD_BUTTON_CROSS);
    assert(cards_mock.calls == calls);
    cards_press(ORBIS_PAD_BUTTON_CIRCLE);
    assert(cards.view == CARDS_ALBUM);
    /* Fehlende Karte: Rueckfrage, Preis, zu wenig Punkte */
    cards_select(4);
    cards_press(ORBIS_PAD_BUTTON_CROSS);
    cards_press(ORBIS_PAD_BUTTON_CROSS);
    assert(cards.confirm && cards_mock.calls == calls);
    cards_render();
    cards_press(ORBIS_PAD_BUTTON_CIRCLE);
    assert(!cards.confirm && cards.view == CARDS_DETAIL);
    int owned = cards.page.owned;
    cards_press(ORBIS_PAD_BUTTON_CROSS); cards_press(ORBIS_PAD_BUTTON_CROSS);
    assert(cards.page.serial[3] == 0 && cards.page.owned == owned+1 && cards.page.shards == 13 && !strcmp(cards_mock.last, "/cards/craft {\"card\":4}"));
    cards_press(ORBIS_PAD_BUTTON_CIRCLE);
    cards_select(300);
    cards_press(ORBIS_PAD_BUTTON_CROSS);
    calls = cards_mock.calls;
    cards_press(ORBIS_PAD_BUTTON_CROSS); cards_press(ORBIS_PAD_BUTTON_CROSS);
    assert(!cards.confirm && cards_mock.calls == calls);
    cards_press(ORBIS_PAD_BUTTON_CIRCLE);
    cards_press(ORBIS_PAD_BUTTON_TRIANGLE);
    assert(cards.view == CARDS_HELP);
    cards_render();
    cards_press(ORBIS_PAD_BUTTON_CIRCLE);

    /* Pack: verlorene Antwort, Animation, einzeln aufdecken */
    cards_press(ORBIS_PAD_BUTTON_SQUARE);
    assert(cards.view == CARDS_PACK && !cards.opened);
    cards_mock.lost = 1;
    cards_press(ORBIS_PAD_BUTTON_CROSS);
    assert(!cards.opened && cards.error == CARDS_OFFLINE && cards.page.pack_count == 4);
    cards_render();
    cards_press(ORBIS_PAD_BUTTON_CROSS);
    assert(cards.opened && !cards.error && cards_mock.opens == 2 && cards.page.pack_count == 3 && !strncmp(cards.page.packs[0], "cup:", 4));
    assert(!strcmp(cards_mock.last, "/cards/open {\"source\":\"day:2026-12-23\"}"));
    cards_press(ORBIS_PAD_BUTTON_CROSS);
    assert(!cards.revealed);                                /* waehrend das Pack reisst */
    for (int i = 0; i < 8; i++) { test_elapsed += 160000; cards_render(); }
    cards_load_covers();
    for (int i = 0; i < 3; i++) {
        cards_press(ORBIS_PAD_BUTTON_CROSS);
        assert(cards.revealed == i+1);
        for (int k = 0; k < 6; k++) { test_elapsed += 90000; cards_render(); }
    }
    assert(cards.page.serial[290] == cards.drawn[2].serial && cards.drawn[2].serial == 1);
    cards_press(ORBIS_PAD_BUTTON_CROSS);                    /* naechstes Pack */
    assert(cards.view == CARDS_PACK && !cards.opened);
    cards_mock.status = 409;                                /* Tag vorbei: Stand neu holen */
    press(ORBIS_PAD_BUTTON_CROSS);
    cards_poll(0);
    cards_mock.status = 200;
    cards_settle();
    assert(!cards.opened && !cards.error && cards.page.pack_count == 4 && !strncmp(cards_mock.last, "/cards {", 8));
    cards_press(ORBIS_PAD_BUTTON_CROSS);
    cards_press(ORBIS_PAD_BUTTON_CIRCLE);                   /* ueberspringen */
    assert(cards.opened && cards.revealed == 3);
    cards_render();
    cards_press(ORBIS_PAD_BUTTON_CIRCLE);
    assert(cards.view == CARDS_ALBUM && cards.page.pack_count == 4);
    /* App geht waehrend des Oeffnens in den Hintergrund: Karten zaehlen, die Seite ist sauber */
    cards_press(ORBIS_PAD_BUTTON_SQUARE);
    press(ORBIS_PAD_BUTTON_CROSS);
    leave_modes();
    cards_settle();
    assert(!cards_active() && cards.page.pack_count == 3);
    /* Menue holt den Stand hoechstens alle zehn Minuten */
    calls = cards_mock.calls;
    cards_settle();
    assert(cards_mock.calls == calls);
    test_elapsed += 601000000;
    cards_settle();
    assert(cards_mock.calls == calls+1);
    cards_refresh();                                        /* nach dem Turnier sofort */
    cards_settle();
    assert(cards_mock.calls == calls+2);
    xp = 17000;                                             /* neue Fuenferstufe: Level-Pack */
    cards_settle();
    cards_settle();
    assert(cards_mock.calls == calls+3);
    xp = 7850;
    /* Eigener Menuepunkt: gleich zur Pack-Seite, O fuehrt zurueck ins Menue und holt den Stand */
    set_tab(TAB_EXTRAS, 0);
    extras_select(EXTRA_PACKS);
    press(ORBIS_PAD_BUTTON_CROSS);
    cards_render();
    cards_settle();
    assert(cards_active() && cards.view == CARDS_PACK && cards.page.pack_count == 4);
    cards_press(ORBIS_PAD_BUTTON_CROSS);
    assert(cards.opened);
    cards_press(ORBIS_PAD_BUTTON_CIRCLE);
    assert(cards_active() && cards.revealed == 3);
    calls = cards_mock.calls;
    cards_press(ORBIS_PAD_BUTTON_CIRCLE);
    assert(!cards_active() && !cards.opened && g.tab == TAB_EXTRAS && g.focus == F_EXTRAS && extras_selection() == EXTRA_PACKS);
    cards_settle();
    assert(cards_mock.calls == calls+1);
    cards_open_page();                                      /* die Sammlung beginnt weiter im Album */
    assert(cards.view == CARDS_ALBUM);
    leave_modes();
    /* Unbekannter Song: nur die Nummer, kein Absturz, kein Abspielen */
    cards_open_page();
    card_song("gibt-es-nicht", &cards.song[0]);
    cards_select(1);
    cards_render();
    cards_press(ORBIS_PAD_BUTTON_CROSS);
    last_command[0] = 0;
    cards_press(ORBIS_PAD_BUTTON_CROSS);
    assert(!*last_command && g.toast_frames);
    g.toast_frames = 0;
    memset(cards.song, 0, sizeof(cards.song));
    leave_modes();

    if (getenv("JB_CUP_EN")) i18n_set(LANG_EN);
    cards_open_page();
    int number = getenv("JB_CARD") ? atoi(getenv("JB_CARD")) : 1;
    cards_select(number);
    if (getenv("JB_CARDS_VIEW")) cards.view = atoi(getenv("JB_CARDS_VIEW"));
    if (getenv("JB_CARDS_FULL")) {
        for (int i = 0; i < CARD_COUNT; i++) if (cards.page.serial[i] < 0) cards_own(i+1, i > 289 ? i : 0);
    }
    if (getenv("JB_CARDS_NONE")) cards.page.pack_count = 0;
    if (mode == 28) cards.view = CARDS_PACK;
    if (mode == 29) {
        cards.view = CARDS_PACK;
        cards_press(ORBIS_PAD_BUTTON_CROSS);
        test_elapsed += 2000000;
        if (getenv("JB_CARDS_T")) test_elapsed += (uint64_t)atoi(getenv("JB_CARDS_T"))-2000000;
        else cards.revealed = getenv("JB_CARD") ? number : 2;
        cards_select(1);
    }
    cards_load_covers();
    remove(SERVER); remove(ACCOUNT); remove(XP_FILE);
    puts("[preview] Cards: replies, errors, album, play, favorite, craft, lost pack, reveal, midnight and unknown song OK");
}
