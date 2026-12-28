static void grid_open(void)
{
    set_tab(TAB_EXTRAS, 0);
    extras_select(EXTRA_GRID);
    press(PAD_BUTTON_CROSS);
    assert(grid_active() && !cards_active() && !quiz_active() && frame_signature() != frame_signature());
}

static void grid_give(int a, int b, int c)
{
    grid.piece[0] = (uint8_t)a; grid.piece[1] = (uint8_t)b; grid.piece[2] = (uint8_t)c;
    grid_ready();
}

static void check_grid(int mode)
{
    remove(GRID_FILE);
    grid_open();
    assert(grid.view == GRID_PLAY && !grid.board.score && !grid.board.used && grid.fits[0] && grid.fits[1] && grid.fits[2]);

    /* Am Rand bleibt der Block im Feld, auch beim Drehen. L1 und R1 wechseln hier keinen Bereich. */
    grid_give(4*4, 0, 5*4+1);
    for (int i = 0; i < 12; i++) press(PAD_BUTTON_RIGHT);
    for (int i = 0; i < 12; i++) press(PAD_BUTTON_DOWN);
    assert(grid.row == 9 && grid.col == 5);
    press(PAD_BUTTON_R1);
    assert(grid.rot == 1 && grid.row == 5 && grid.col == 5 && g.tab == TAB_EXTRAS && grid_active());
    press(PAD_BUTTON_L1);
    assert(grid.rot == 0);
    for (int i = 0; i < 12; i++) { press(PAD_BUTTON_UP); press(PAD_BUTTON_LEFT); }
    assert(!grid.row && !grid.col);

    /* Legen, belegtes Feld, benutzten Platz ueberspringen. */
    press(PAD_BUTTON_CROSS);
    assert(grid.board.score == 50 && grid.board.used == 1 && grid.slot == 1);
    press(PAD_BUTTON_CROSS);
    assert(grid.board.score == 50 && grid.denied_at);
    press(PAD_BUTTON_SQUARE);
    assert(grid.slot == 2);
    press(PAD_BUTTON_SQUARE);
    assert(grid.slot == 1);

    /* Verlassen und wiederkommen: gleicher Stand. */
    GridBoard before = grid.board;
    press(PAD_BUTTON_CIRCLE);
    assert(!grid_active() && g.tab == TAB_EXTRAS && extras_selection() == EXTRA_GRID);
    grid_open();
    assert(!memcmp(&before, &grid.board, sizeof(before)) && grid.piece[0] == 16 && grid.piece[2] == 21 && grid.best == 50);

    /* Neue Runde nur nach Rueckfrage, Bestwert bleibt. */
    press(PAD_BUTTON_TRIANGLE);
    press(PAD_BUTTON_CIRCLE);
    assert(grid_active() && grid.view == GRID_PLAY && grid.board.score == 50);
    press(PAD_BUTTON_TRIANGLE);
    press(PAD_BUTTON_CROSS);
    assert(grid.view == GRID_PLAY && !grid.board.score && grid.best == 50);

    /* Volle Reihe mit Gold: 10 + 100 + 50. */
    for (int i = 1; i < 10; i++) grid.board.cell[i] = 1;
    grid_give(3, 0, 0);
    grid.row = grid.col = 0;
    press(PAD_BUTTON_CROSS);
    assert(grid.board.score == 160 && grid.board.gold_lines == 1 && grid.cleared_at && grid.gained == 160 && !grid.board.cell[5]);

    /* Kaputte Dateien ergeben eine neue Runde. */
    static const char *const bad[] = {"", "2 0", "1 -5 1 0 0 0 0 0 0 0 0 0 0 0", "1 5 1 0 0 0 0 0 0 0 0 0 99 00", "text",
        "1 5 1 0 0 0 2147483640 0 0 0 0 0 0 0000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000"};
    for (int i = 0; i < 6; i++) {
        grid_leave();
        FILE *f = fopen(GRID_FILE, "wb"); assert(f); fputs(bad[i], f); fclose(f);
        grid_open();
        assert(grid.view == GRID_PLAY && !grid.board.score && !grid.best && !grid.save_error);
    }

    /* Nicht gespeichert: der Stand bleibt beim Verlassen im Speicher. */
    press(PAD_BUTTON_CROSS);
    before = grid.board;
    grid.save_error = 1;
    remove(GRID_FILE);
    grid_leave();
    grid_open();
    assert(!memcmp(&before, &grid.board, sizeof(before)) && before.score && !grid.save_error);

    /* Ganze Runden: enden immer, spaetestens nach 30 Gruppen, und der Stand bleibt ladbar. */
    int full = 0;
    for (int round = 0; round < 40; round++) {
        int moves = 0;
        while (grid.view == GRID_PLAY) {
            int found = 0;
            if (round%2) { memset(grid.board.cell, 0, 100); grid_ready(); }
            for (int at = 0; at < 400 && !found; at++)
                if (grid_fits(&grid.board, grid.piece[grid.slot]/4, at/100, at/10%10, at%10)) {
                    grid.rot = at/100; grid.row = at/10%10; grid.col = at%10; found = 1;
                }
            assert(found);
            press(PAD_BUTTON_CROSS);
            assert(++moves <= 3*GRID_TRAYS);
        }
        full += grid.board.tray == GRID_TRAYS;
        assert(grid.best >= grid.board.score);
        grid_leave();
        grid_open();
        assert(grid.view == GRID_OVER);
        if (round < 39) press(PAD_BUTTON_CROSS);
    }
    assert(full == 20);
    puts("[preview] GRID: move, rotate, place, resume, damaged save, clear, 40 full rounds OK");

    /* Bild */
    if (mode == 2) { grid.board.score = grid.best = 9120; grid.new_best = 1; return; }
    static const char board[] = "...1......" ".00221..3." ".00112.3.3" ".........." ".........."
                                "0.12.1.3.." "0022.1122." "0131102330" "0002200213" "..........";
    memset(&grid.board, 0, sizeof(grid.board));
    for (int i = 0; i < 100; i++) grid.board.cell[i] = board[i] == '.' ? 0 : (uint8_t)(board[i]-'0'+1);
    grid.board.score = 4850; grid.board.tray = 13; grid.board.lines = 14; grid.board.gold_lines = 3;
    grid.board.combo = 3; grid.board.best_combo = 3;
    grid.best = 8940; grid.new_best = 0; grid.view = GRID_PLAY;
    grid_give(9*4+2, 5*4+1, 11*4+3);
    grid.row = 3; grid.col = 6; grid.cleared_at = grid.denied_at = 0;
    if (mode == 1) {
        for (int i = 0; i < 10; i++) { grid.cleared[30+i] = grid.cleared[90+i] = 1; grid.color[30+i] = grid.color[90+i] = (uint8_t)(1+i%4); }
        preview_now = 5000000;                  /* Uhr anhalten, damit das Bild mitten im Effekt entsteht */
        grid.cleared_at = preview_now-130000;
        grid.gained = 1240; grid.combo = 3;
    }
    if (mode == 3) { grid.row = 1; grid.col = 2; }
}
