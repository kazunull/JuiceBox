#include "../src/cup.c"

/* Kleiner Nachbau des Servers. Die Beispielseiten in tools/preview/cup_*.json stammen von server/cup.py. */
static struct { int status, lost, calls, seq, round, is_long, missed, score, played, late, foreign, left; char last_reply[200]; } cup_mock;
static char cup_page_text[8000], cup_start_text[2000];

static void cup_fixture(const char *file, char *out, size_t cap)
{
    FILE *f = fopen(file, "rb");
    assert(f);
    size_t n = fread(out, 1, cap-1, f);
    assert(n > 50 && n < cap-1 && !fclose(f));
    out[n] = 0;
}

static int mock_cup(const char *path, const char *token, const char *body, char *out, size_t cap)
{
    cup_mock.calls++;
    assert(strlen(token) == 64);
    *out = 0;
    if (cup_mock.status != 200) return cup_mock.status;
    if (!strcmp(path, "/cup")) {
        assert(!body);
        if (!cup_mock.played) snprintf(out, cap, "%s", cup_page_text);
        else snprintf(out, cap, "{\"name\":\"Wave\",\"day\":\"2026-12-23\",\"left\":388800,\"round\":%d,\"score\":%d,\"week\":%d,"
                      "\"rank\":1,\"medals\":[[2500,500],[3500,500],[4300,1000]],\"weeks\":[[\"2026-12-14\",0,0],[\"2026-12-21\",%d,%d]],"
                      "\"days\":[[\"2026-12-22\",950,1],[\"2026-12-23\",%d,%d]],\"table\":[[1,\"Wave\",%d]],\"champions\":[]}",
                      cup_mock.round, cup_mock.score, 1900+cup_mock.score, 1900+cup_mock.score, 1900+cup_mock.score >= 2500,
                      cup_mock.score, cup_mock.round == 10, 1900+cup_mock.score);
    } else if (!strcmp(path, "/cup/start")) {
        int level, end = 0;
        assert(sscanf(body, "{\"level\":%d}%n", &level, &end) == 1 && end && !body[end] && level == level_current());
        cup_mock.played = 1;
        if (cup_mock.lost) { cup_mock.lost = 0; return 0; }
        int n = snprintf(out, cap, "{\"day\":\"2026-12-23\",\"seq\":%d,\"round\":%d,\"long\":%d,\"missed\":%d,\"score\":%d,\"left\":%d,\"question\":[",
                         cup_mock.seq, cup_mock.round, cup_mock.is_long, cup_mock.missed, cup_mock.score, cup_mock.left ? cup_mock.left : 60);
        if (cup_mock.round < 10) {
            char text[700];
            uint8_t mac[32];
            assert(cup_job.song_count > 1000);
            snprintf(text, sizeof(text), "2026-12-23\nWave\n%d\n%s", cup_mock.round, cup_job.songs[cup_mock.round*11].path);
            assert(hmac_sha256(cup_mock.foreign ? "falsch" : "", text, mac));
            n += snprintf(out+n, cap-n, "\"");
            for (int i = 0; i < 16; i++) n += snprintf(out+n, cap-n, "%02x", mac[i]);
            const char *const *a = cup_mock.round % 2 ? (const char *const[]){"Robbery", "Lucid Dreams", "Wishing Well", "Hide"}
                                                      : (const char *const[]){"All Girls Are The Same", "Righteous", "Black & White", "Conversations"};
            n += snprintf(out+n, cap-n, "\",[\"%s\",\"%s\",\"%s\",\"%s\"]", a[0], a[1], a[2], a[3]);
        }
        snprintf(out+n, cap-n, "]}");
    } else {
        int seq, round, pick, correct = cup_mock.round*3%4, end = 0;
        assert(sscanf(body, "{\"day\":\"2026-12-23\",\"seq\":%d,\"round\":%d,\"pick\":%d}%n", &seq, &round, &pick, &end) == 3 && !body[end]);
        if (seq == cup_mock.seq+1) {
            assert(round == cup_mock.round && (pick < 0 || cup_mock.late || pick != cup_mock.missed));
            const char *result = "long";
            int shown = -1;
            cup_mock.seq = seq;
            if (pick == -2 || cup_mock.late) {
                result = "late"; shown = correct; cup_mock.late = 0;
                cup_mock.round++; cup_mock.is_long = 0; cup_mock.missed = -1;
            } else if (pick < 0) { assert(!cup_mock.is_long); cup_mock.is_long = 1; }
            else if (pick != correct && !cup_mock.is_long) { result = "retry"; cup_mock.is_long = 1; cup_mock.missed = pick; }
            else {
                result = pick == correct ? "right" : "wrong";
                shown = correct;
                if (pick == correct) cup_mock.score += cup_mock.is_long ? 50 : 100;
                cup_mock.round++; cup_mock.is_long = 0; cup_mock.missed = -1;
            }
            snprintf(cup_mock.last_reply, sizeof(cup_mock.last_reply),
                     "{\"seq\":%d,\"result\":\"%s\",\"correct\":%d,\"score\":%d,\"round\":%d}",
                     seq, result, shown, cup_mock.score, cup_mock.round);
        } else assert(seq == cup_mock.seq);
        if (cup_mock.lost) { cup_mock.lost = 0; return 0; }
        snprintf(out, cap, "%s", cup_mock.last_reply);
    }
    return 200;
}

static void cup_settle(void) { cup_poll(); cup_poll(); cup_poll(); }
static void cup_press(uint32_t button) { press(button); cup_settle(); }

static void cup_pick(int answer)
{
    clip_status = CLIP_DONE;
    choose_answer(answer);
    assert(game.phase == CHECKING && clip_status == CLIP_IDLE);
    cup_settle();
}

static void cup_open(void)
{
    set_tab(TAB_EXTRAS, 0);
    extras_select(EXTRA_CUP);
    press(ORBIS_PAD_BUTTON_CROSS);
    assert(cup_active());
    cup_settle();
}

static void cup_render(void)
{
    ambient_for_screen();
    ui_begin_frame(THEME_BG);
    cup_draw(NULL, NULL);
    ui_end_frame();
}

static void check_cup(int mode)
{
    static CupPage page;
    CupRound round;
    cup_fixture("tools/preview/cup_page.json", cup_page_text, sizeof(cup_page_text));
    cup_fixture("tools/preview/cup_start.json", cup_start_text, sizeof(cup_start_text));
    const char *end = cup_page_text+strlen(cup_page_text);
    assert(read_page(cup_page_text, end, &page) && page.table_count == 10 && page.champion_count == 3);
    assert(!strcmp(page.champion[0].names, "Nova, Wave") && page.weeks[0].medals == 2 && page.day_count == 6 && page.wins == 2 && !page.review);
    assert(page.table[0].level == 50 && page.table[1].level == 19 && !page.table[9].level);
    assert(day_number("2026-12-21")-day_number("2026-12-14") == 7 && day_number("2028-03-01")-day_number("2028-02-28") == 2 &&
           day_number("2027-01-01")-day_number("2026-12-31") == 1);
    assert(read_round(cup_start_text, cup_start_text+strlen(cup_start_text), &round) && !round.round && round.missed == -1 && round.left == 60);
    /* Bekannte Pruefsummen, danach ein Code aus server/cup.py: genau ein Song passt, sein Titel steht in den Antworten */
    uint8_t mac[32];
    const uint8_t want[4] = {0x5b,0xdc,0xc1,0x46};           /* RFC 4231, Fall 2 */
    assert(hmac_sha256("Jefe", "what do ya want for nothing?", mac) && !memcmp(mac, want, 4) && mac[31] == 0x43);
    assert(!hmac_sha256("0123456789012345678901234567890123456789012345678901234567890123x", "", mac));
    cup_job.song_count = music_load_bundled(CUP_CATALOG, &cup_job.songs);
    assert(cup_job.song_count > 1000 && !find_song(&round, "Nova") && find_song(&round, "Wave"));
    int listed = 0;
    for (int i = 0; i < cup_job.song_count; i++)
        if (!strcmp(cup_job.songs[i].path, round.q.path))
            for (int k = 0; k < 4; k++) listed += !strcmp(cup_job.songs[i].title, round.q.answer[k]);
    assert(listed == 1);
    free(cup_job.songs);
    cup_job.songs = NULL;
    /* Abgeschnitten an jeder Stelle: nie angenommen, nie abgestuerzt */
    static char cut[sizeof(cup_start_text)];
    for (int kind = 0; kind < 2; kind++) {
        const char *full = kind ? cup_start_text : cup_page_text;
        for (size_t n = 1; n < strlen(full); n++) {
            memcpy(cut, full, n);
            cut[n] = 0;
            assert(js_skip_value(cut, cut+n) != cut+n);
            if (kind) read_round(cut, cut+n, &round); else read_page(cut, cut+n, &page);
        }
    }
    const char *bad[] = {"", "{}", "[]", "{\"name\":\"Wave\",\"day\":\"../../../x\"}", "{\"name\":\"Wave\",\"day\":\"2026-12-23\",\"left\":-1}"};
    for (int i = 0; i < 5; i++) assert(!read_page(bad[i], bad[i]+strlen(bad[i]), &page) && !read_round(bad[i], bad[i]+strlen(bad[i]), &round));

    remove(SERVER); remove(ACCOUNT); remove(CUP_FILE); remove(XP_FILE);
    xp = -1;
    cup_mock.status = 200;
    cup_mock.missed = -1;
    cup_open();
    assert(cup.error == CUP_NO_SERVER && !cup_mock.calls);
    cup_press(ORBIS_PAD_BUTTON_CROSS);
    assert(cup_active() && !cup_mock.calls);
    cup_press(ORBIS_PAD_BUTTON_CIRCLE);
    assert(!cup_active());
    FILE *f = fopen(SERVER, "wb");
    assert(f && fputs("https://chat.example", f) >= 0 && !fclose(f));
    cup_open();
    assert(cup.error == CUP_NO_ACCOUNT);
    cup_render();
    cup_press(ORBIS_PAD_BUTTON_CROSS);                    /* Anmeldung im Live-Chat */
    assert(!cup_active() && g.tab == TAB_RADIO && fm.focus == RF_CHAT);
    char token[65];
    memset(token, 'b', 64);
    token[64] = 0;
    assert(write_account("https://chat.example", token));

    const int codes[] = {0, 401, 423, 429, 480, 503};
    for (int i = 0; i < 6; i++) {
        cup_mock.status = codes[i];
        cup_open();
        assert(cup.error == (codes[i] ? codes[i] : CUP_OFFLINE) && !cup.loaded && load_xp() == 0);
        cup_render();
        cup_press(ORBIS_PAD_BUTTON_CIRCLE);
        assert(!cup_active());
    }

    /* Vorwoche 4 x 900, diese Woche 2 x 950, zwei Medaillen der Vorwoche: genau einmal */
    cup_mock.status = 200;
    cup_open();
    assert(cup.loaded && cup.gained == 3600+1900+1000 && load_xp() == 6500);
    cup_render();
    cup_press(ORBIS_PAD_BUTTON_CIRCLE);
    cup_open();
    assert(!cup.gained && load_xp() == 6500);
    f = fopen(CUP_FILE, "wb");
    assert(f && fputs("kaputt 2026 9", f) >= 0 && !fclose(f));
    CupLedger ledger;
    ledger_read(&ledger);
    assert(!*ledger.day && !ledger.medals[0]);
    f = fopen(CUP_FILE, "wb");
    assert(f && fputs("2026-12-22 2026-12-14 2 2026-12-21 0\n", f) >= 0 && !fclose(f));

    /* Steuerkreuz: alle fuenf Karten erreichbar, an den Raendern bleibt die Auswahl stehen */
    const struct { uint32_t key; int focus; } way[] = {
        {ORBIS_PAD_BUTTON_LEFT, FOCUS_TODAY}, {ORBIS_PAD_BUTTON_UP, FOCUS_TODAY}, {ORBIS_PAD_BUTTON_DOWN, FOCUS_DAYS}, {ORBIS_PAD_BUTTON_DOWN, FOCUS_DAYS},
        {ORBIS_PAD_BUTTON_RIGHT, FOCUS_TABLE}, {ORBIS_PAD_BUTTON_DOWN, FOCUS_TABLE}, {ORBIS_PAD_BUTTON_RIGHT, FOCUS_PRIZES}, {ORBIS_PAD_BUTTON_RIGHT, FOCUS_PRIZES},
        {ORBIS_PAD_BUTTON_DOWN, FOCUS_WINNERS}, {ORBIS_PAD_BUTTON_DOWN, FOCUS_WINNERS}, {ORBIS_PAD_BUTTON_LEFT, FOCUS_TABLE},
        {ORBIS_PAD_BUTTON_RIGHT, FOCUS_PRIZES}, {ORBIS_PAD_BUTTON_DOWN, FOCUS_WINNERS}, {ORBIS_PAD_BUTTON_UP, FOCUS_PRIZES}, {ORBIS_PAD_BUTTON_DOWN, FOCUS_WINNERS}};
    for (size_t i = 0; i < sizeof(way)/sizeof(*way); i++) { cup_press(way[i].key); assert(cup.focus == way[i].focus && cup.view == VIEW_PAGE); cup_render(); }
    cup_press(ORBIS_PAD_BUTTON_CROSS);
    assert(cup.view == VIEW_WINNERS && !cup_mock.played);
    cup_press(ORBIS_PAD_BUTTON_LEFT);
    assert(cup.focus == FOCUS_WINNERS);                   /* hinter dem Fenster bewegt sich nichts */
    cup_render();
    cup_press(ORBIS_PAD_BUTTON_CIRCLE);
    cup_press(ORBIS_PAD_BUTTON_LEFT);
    cup_press(ORBIS_PAD_BUTTON_CROSS);
    assert(cup.view == VIEW_RULES && !cup_mock.played);
    cup_press(ORBIS_PAD_BUTTON_CIRCLE);
    cup_press(ORBIS_PAD_BUTTON_LEFT);
    assert(cup.focus == FOCUS_TODAY);
    cup_press(ORBIS_PAD_BUTTON_TRIANGLE);
    assert(cup.view == VIEW_RULES);
    cup_render();
    cup_press(ORBIS_PAD_BUTTON_CIRCLE);
    assert(cup_active() && cup.view == VIEW_PAGE);
    cup_press(ORBIS_PAD_BUTTON_CROSS);
    assert(cup.view == VIEW_CONFIRM && !cup_mock.played);
    cup_render();
    cup_press(ORBIS_PAD_BUTTON_CIRCLE);
    assert(!cup_mock.played);
    /* Zweites Konto auf derselben PS4, unbekannter Song-Code */
    cup_press(ORBIS_PAD_BUTTON_CROSS);
    cup_mock.status = 409;
    cup_press(ORBIS_PAD_BUTTON_CROSS);
    assert(!quiz_active() && cup.error == 409);
    cup_render();
    cup_mock.status = 200;
    cup_press(ORBIS_PAD_BUTTON_CROSS);
    assert(!cup.error);
    cup_mock.foreign = 1;
    cup_press(ORBIS_PAD_BUTTON_CROSS);
    cup_press(ORBIS_PAD_BUTTON_CROSS);
    assert(!quiz_active() && cup.error == 480);
    cup_mock.foreign = cup_mock.played = 0;
    cup_press(ORBIS_PAD_BUTTON_CIRCLE);
    cup_open();
    cup_press(ORBIS_PAD_BUTTON_CROSS);
    cup_press(ORBIS_PAD_BUTTON_CROSS);
    assert(quiz_active() && game.cup && clip_seconds == 1 && game.missed == -1 && *game.questions[0].path);

    /* Frage 1: Antwort geht auf dem Rueckweg verloren und wird mit derselben Nummer wiederholt */
    cup_mock.lost = 1;
    cup_pick(0);
    assert(game.phase == CHECKING && game.unsent && cup_mock.score == 100 && !game.score);
    cup_render();
    cup_press(ORBIS_PAD_BUTTON_CROSS);
    assert(game.phase == REVEAL && game.score == 100 && cup_mock.score == 100 && cup_mock.seq == 1);
    /* Die naechste Frage geht unterwegs verloren: X laedt sie noch einmal, die Serie bleibt */
    cup_mock.lost = 1;
    cup_press(ORBIS_PAD_BUTTON_CROSS);
    assert(game.phase == CHECKING && game.unsent && game.round == 1);
    cup_render();
    cup_press(ORBIS_PAD_BUTTON_CROSS);
    assert(game.phase == ASK && game.round == 1 && game.streak == 1 && game.score == 100);
    /* Frage 2: falsch, App verlaesst die Runde, Fortsetzen mit 3 Sekunden */
    cup_pick(3^1);
    assert(game.phase == ASK && game.missed == 2 && clip_seconds == 3);
    cup_press(ORBIS_PAD_BUTTON_CIRCLE);
    assert(cup_active() && !quiz_active() && cup.page.round == 1 && load_xp() == 6500);
    cup_render();
    cup_press(ORBIS_PAD_BUTTON_CROSS);                    /* ohne neue Rueckfrage */
    assert(quiz_active() && game.round == 1 && game.missed == 2 && game.pick == 3 && clip_seconds == 3 && game.score == 100);
    cup_pick(3);
    assert(game.phase == REVEAL && game.score == 150);
    cup_press(ORBIS_PAD_BUTTON_CROSS);
    /* Frage 3: 3 Sekunden hoeren meldet die App vorher, danach falsch */
    cup_press(ORBIS_PAD_BUTTON_SQUARE);
    assert(cup_mock.is_long && game.phase == ASK && clip_seconds == 3);
    int calls = cup_mock.calls;
    cup_press(ORBIS_PAD_BUTTON_SQUARE);                   /* nochmal hoeren kostet keine Anfrage */
    assert(cup_mock.calls == calls);
    cup_pick(0);
    assert(game.phase == REVEAL && game.score == 150 && game.questions[2].correct == 2);
    cup_press(ORBIS_PAD_BUTTON_CROSS);
    /* Frage 4: Song laedt zweimal nicht, Antwort ist trotzdem moeglich */
    clip_status = CLIP_FAILED;
    press(ORBIS_PAD_BUTTON_CROSS);
    assert(game.phase == ASK && clip_status == CLIP_PLAYING);
    clip_status = CLIP_FAILED;
    choose_answer(1);
    cup_settle();
    assert(game.phase == REVEAL && game.score == 250);
    if (mode == 26) {
        cup_press(ORBIS_PAD_BUTTON_CROSS);
        clip_status = CLIP_PLAYING;
        remove(SERVER); remove(ACCOUNT); remove(CUP_FILE); remove(XP_FILE);
        return;
    }
    cup_press(ORBIS_PAD_BUTTON_CROSS);
    /* Verlassen waehrend der Pruefung: die Antwort zaehlt auf dem Server, "start" bringt den Stand */
    clip_status = CLIP_DONE;
    choose_answer(0);
    cup_poll();
    assert(cup_job.running);
    int cancelled = cancelled_chat;
    leave_modes();
    assert(!cup_active() && !quiz_active() && !cup_job.running && cancelled_chat == cancelled+1);
    cup_open();
    cup_press(ORBIS_PAD_BUTTON_CROSS);
    assert(game.round == 5 && game.score == 350);
    for (int i = 5; i < 10; i++) {
        if (i == 5) test_elapsed += 59000000;                /* knapp vor Schluss */
        cup_poll();
        assert(game.phase == ASK);
        cup_render();
        cup_pick(i*3%4);
        assert(game.phase == REVEAL && game.score == 100*i-50);
        cup_press(ORBIS_PAD_BUTTON_CROSS);
    }
    /* 850 Punkte und Bronze (1900+850 >= 2500) */
    assert(cup_active() && !quiz_active() && cup.page.round == 10 && cup.gained == 850+500 && load_xp() == 7850);
    cup_render();
    cup_press(ORBIS_PAD_BUTTON_CROSS);
    assert(!quiz_active() && !cup.view);
    cup_press(ORBIS_PAD_BUTTON_CIRCLE);
    cup_open();
    assert(load_xp() == 7850);
    /* Tag ist waehrend der Runde abgelaufen: zurueck zur Seite statt haengen bleiben */
    cup_mock.round = 9;
    cup_press(ORBIS_PAD_BUTTON_CIRCLE);
    cup_open();
    cup_press(ORBIS_PAD_BUTTON_CROSS);
    assert(quiz_active());
    cup_mock.status = 409;
    clip_status = CLIP_DONE;
    choose_answer(3);
    cup_poll(); cup_mock.status = 200;
    cup_settle();
    assert(!quiz_active() && cup_active() && cup.loaded && !cup.error);
    cup_leave();
    /* Zeit laeuft ab: die App meldet es, die Loesung wird gezeigt, danach geht es weiter */
    cup_mock = (typeof(cup_mock)){.status = 200, .missed = -1, .left = 25};
    cup_open();
    cup_press(ORBIS_PAD_BUTTON_CROSS);
    cup_press(ORBIS_PAD_BUTTON_CROSS);
    test_elapsed += 24000000;
    cup_settle();
    assert(game.phase == ASK);
    test_elapsed += 1100000;
    cup_settle();
    assert(game.phase == REVEAL && game.late && !game.score && !game.streak && cup_mock.round == 1 && clip_status == CLIP_IDLE);
    cup_render();
    cup_press(ORBIS_PAD_BUTTON_CROSS);
    /* Antwort kommt beim Server zu spaet an */
    assert(game.phase == ASK && game.round == 1 && !game.late);
    cup_mock.late = 1;
    cup_pick(3);
    assert(game.phase == REVEAL && game.late && !game.score);
    /* Verlassen, waehrend die naechste Frage laedt */
    press(ORBIS_PAD_BUTTON_CROSS);
    cup_poll();
    press(ORBIS_PAD_BUTTON_CIRCLE);
    cup_settle();
    assert(cup_active() && !quiz_active() && cup.loaded && !cup.error);
    cup_leave();
    cup_settle();
    assert(!cup_job.songs);
    /* Level 50: Runde startet, XP zaehlen ueber dem Maximum weiter */
    cup_mock = (typeof(cup_mock)){.status = 200, .missed = -1};
    remove(CUP_FILE);
    xp = 98550;
    cup_open();
    assert(level_current() == 50 && cup.gained == 6500 && load_xp() == 105050);
    cup_press(ORBIS_PAD_BUTTON_CROSS);
    cup_press(ORBIS_PAD_BUTTON_CROSS);
    assert(quiz_active() && clip_status == CLIP_PLAYING && clip_seconds == 1);
    cup_pick(0);
    assert(game.score == 100);
    leave_modes();
    remove(CUP_FILE);
    xp = 7850;
    cup_mock = (typeof(cup_mock)){.status = 200, .missed = -1};
    if (getenv("JB_CUP_FAR")) cup_fixture("tools/preview/cup_far.json", cup_page_text, sizeof(cup_page_text));
    if (getenv("JB_CUP_EN")) i18n_set(LANG_EN);
    if (getenv("JB_CUP_DONE")) {
        cup_mock.played = 1;
        cup_mock.round = 10;
        cup_mock.score = 850;
        remove(CUP_FILE);
    }
    cup_open();
    if (getenv("JB_CUP_WEEK")) cup.page.week = atoi(getenv("JB_CUP_WEEK"));
    if (getenv("JB_CUP_FOCUS")) cup.focus = atoi(getenv("JB_CUP_FOCUS"));
    if (getenv("JB_CUP_VIEW")) cup.view = atoi(getenv("JB_CUP_VIEW"));
    remove(SERVER); remove(ACCOUNT); remove(CUP_FILE); remove(XP_FILE);
    puts("[preview] Cup: replies, errors, lost answer, resume, broken audio, expiry and XP once OK");
}
