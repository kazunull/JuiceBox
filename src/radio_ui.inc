
static const uint32_t fm_accent = 0x4be09bff, fm_text = 0xeaeaeaff, fm_dim = 0xa2a2a2ff;
static const uint32_t fm_muted = 0x9d9d9dff, fm_panel = 0x0a0a0aff, fm_border = 0x1c1c1cff;

static int fm_has_focus(int item) { return g.focus == F_RADIO && fm.focus == item; }

static void fm_ring(float x, float y, float w, float h, float radius, int item)
{
    if (fm_has_focus(item)) ui_round_outline(x-3, y-3, w+6, h+6, radius+3, 1.5f, fm_accent);
}

static void fm_button(const char *label, float x, float y, float w, int item, int primary)
{
    int on = fm_has_focus(item);
    uint32_t fill = primary ? fm_accent : on ? 0x222222ff : 0x121212ff;
    ui_round_rect(x, y, w, 27, 8, fill);
    fm_ring(x, y, w, 27, 8, item);
    ui_text_centered(label, x+w/2, y+5, 12, primary ? 0x080808ff :
                     fm_focusable(item) ? fm_text : fm_muted);
}

static void fm_clock(char *out, size_t size, double seconds)
{
    int sec = (int)fmax(0, fmin(seconds, 35999));
    snprintf(out, size, "%d:%02d", sec/60, sec%60);
}

static void fm_age(char *out, size_t size, int64_t played)
{
    int64_t n = time(NULL)-played;
    if (n < 60) snprintf(out, size, KZ_TR("Gerade eben", "Just now"));
    else if (n < 3600) snprintf(out, size, KZ_TR("vor %lld Min", "%lld min ago"), (long long)(n/60));
    else if (n < 86400) snprintf(out, size, KZ_TR("vor %lld Std", "%lld hr ago"), (long long)(n/3600));
    else snprintf(out, size, KZ_TR("vor %lld Tg", "%lld d ago"), (long long)(n/86400));
}

static float fm_motion(uint64_t now, uint64_t since, unsigned duration)
{
    return now > since ? fminf(1, (now-since)/(float)duration) : 0;
}

static void fm_lyric(double pos, float x, float y, float w, int still)
{
    if (fm_line < 0) return;
    const NpLine *line = &fm_lyrics.lines[fm_line];
    double ms = pos*1000;
    float alpha = fm_lyrics.synced ? fminf(1, fmaxf(0, (ms-line->start)/(still ? 120 : 180))) : 1;
    unsigned opacity = (unsigned)(255*alpha);
    ui_text(line->text, x, y, 16, 0x9e9e9e00|opacity, w);
    if (!line->words || ui_text_width(line->text, 16) > w) return;
    unsigned end = 0;
    for (unsigned i = 0; i < line->words; i++) {
        const NpWord *word = &fm_lyrics.words[line->word+i];
        if (word->start > ms) break;
        end = word->to;
    }
    if (end && end < sizeof(line->text)) {
        char prefix[sizeof(line->text)];
        memcpy(prefix, line->text, end);
        prefix[end] = 0;
        ui_text(prefix, x, y, 16, 0x4be09b00|opacity, w);
    }
}

static void fm_cover(const UiTexture *cover, float x, float y, float size)
{
    if (cover && cover->px) ui_texture(cover, x, y, size, size, 1);
    else {
        ui_round_rect(x, y, size, size, 6, 0x161616ff);
        ui_icon(UI_ICON_NOTE, x+size*.3f, y+size*.3f, size*.4f, fm_muted);
    }
}

static void fm_row(float x, float y, float w, float h, int item, const UiTexture *art,
                   const char *title, const char *subtitle, const char *right, int first)
{
    ui_rect(x, y+h, w, 1, fm_border);
    if (first) ui_rect(x, y+3, 2, h-6, fm_accent);
    float size = h-8, tx = x+size+14;
    if (item >= RF_QUEUE && item < RF_RECENT) {
        char number[] = {'0', '1'+item-RF_QUEUE, 0};
        ui_text(number, x+8, y+13, 10, fm_muted, 17);
        tx += 23;
    }
    fm_cover(art, tx-size-6, y+4, size);
    float rw = ui_text_width(right, 10);
    ui_text(title, tx, y+(subtitle ? 4 : 7), 12, fm_text, x+w-tx-rw-16);
    if (subtitle) ui_text(subtitle, tx, y+18, 10, fm_dim, x+w-tx-rw-16);
    ui_text_right(right, x+w-7, y+8, 10, fm_muted);
}

static void draw_radio_tab(void)
{
    const float x = CONTENT_X, w = CONTENT_R-x, y = 139, h = 263;
    const float sw = w-262;             /* rechts daneben steht der Chat in voller Hoehe */
    int on = fm_on(), live = ST->radio, still = emblem_reduced_motion();
    int live_mode = fm.station == RADIO_LIVE;
    int queue = live_mode ? !!(*g_radio.next || *g_radio.next_title) : fm.count;
    uint64_t now = sceKernelGetProcessTime();
    float time = (now%100000000)/1000000.f;
    float pulse = still ? 1 : .65f+.35f*cosf(time*6.2831853f/1.8f);
    const ApiTrack *track = fm.started ? &fm.track : NULL;
    const VaultSong *meta = track && *track->vault_id ? vault_song_by_id(track->vault_id) : NULL;
    const UiTexture *art = g.visible_covers[0].px ? &g.visible_covers[0] : NULL;
    if (on && g.cover.px && !strcmp(g.cover_for, live ? g_radio_art : track ? g.playing_path : ""))
        art = &g.cover;

    ui_text("999 FM", x, 63, 24, fm_text, 120);
    ui_round_rect(x+110, 67, 75, 20, 10, 0x151515ff);
    ui_circle(x+122, 77, 2.5f, (fm_accent&~255u)|(unsigned)(255*pulse));
    ui_text(live_mode ? "LIVE" : "AUTO DJ", x+130, 70, 10, fm_text, 53);

    float power = x+w-134;
    fm_ring(power-5, 65, 138, 24, 9, RF_POWER);
    ui_round_rect(power, 69, 30, 16, 8, on ? fm_accent : 0x303030ff);
    ui_circle(power+(on ? 22 : 8), 77, 5.5f, on ? 0x101010ff : fm_text);
    ui_text(on ? KZ_TR("Sendung läuft", "On air") : KZ_TR("Radio aus", "Radio off"), power+39, 70, 11, fm_dim, 95);

    for (int i = 0; i < 2; i++) {
        float mx = x+i*86;
        int active = i == live_mode;
        ui_round_rect(mx, 102, 80, 24, 12, active ? 0x12251cff : 0x101010ff);
        if (active) ui_round_outline(mx, 102, 80, 24, 12, 1, fm_accent);
        fm_ring(mx, 102, 80, 24, 12, RF_AUTO+i);
        ui_text_centered(i ? "Live" : "Auto-DJ", mx+40, 106, 13, active ? fm_accent : fm_dim);
    }
    ui_rect(x+178, 101, 1, 26, fm_border);
    float sx = x+191;
    if (live_mode) {
        char label[64];
        snprintf(label, sizeof(label), KZ_TR("Server-Warteschlange · %d Titel", "Server queue: %d"), queue);
        ui_text(label, sx, 107, 11, fm_muted, 340);
    } else for (int i = 0; i < RADIO_STATIONS-1; i++) {
        const char *station = RADIO_ALL+i == RADIO_ALL ? KZ_TR("Alle", "All") : radio_stations[i];
        float sw = ui_text_width(station, 13)+22;
        int active = RADIO_ALL+i == fm.station;
        fm_ring(sx, 102, sw, 24, 7, RF_STATION+i);
        ui_text(station, sx+11, 106, 13, active ? fm_accent : fm_dim, sw-20);
        if (active) ui_rect(sx+8, 123, sw-16, 2, fm_accent);
        sx += sw+8;
    }

    ui_round_rect(x, y, sw, h, 11, fm_panel);
    if (on) ui_radio_backdrop(art, x+3, y+8, sw-6, h-16,
                              fm_motion(now, fm.changed, still ? 120000 : 240000));
    if (on) {
        float drift = still ? 0 : sinf(time*.27f);
        ui_glow(x+365+14*drift, y+94, 65, 0x57494b23);
        ui_glow(x+sw-98+12*drift, y+121+9*drift, 81,
                (((cover_hue ? cover_hue : 0x4be09b))<<8)|45);
    }
    ui_round_outline(x, y, sw, h, 11, 1, fm_border);
    float cy = y+46, ax = x+29;
    int buffering = on && (fm.waiting || ST->buffering || (live && !g_radio.status));
    if (!on) {
        if (art && art->px) ui_texture(art, ax, cy, 200, 200, .4f);
        ui_text_centered(KZ_TR("Radio aus", "Radio off"), x+sw/2, y+92, 24, fm_dim);
        fm_button(KZ_TR("999 FM starten", "Start 999 FM"), x+sw/2-68, y+144, 136, RF_ACTION, 1);
    } else {
        if (buffering) ui_round_rect(ax, cy, 200, 200, 8, 0x212121ff);
        else {
            ui_circle(ax+169, cy+100, 72, 0x080808ff);
            ui_circle(ax+169, cy+100, 63, 0x1c1c1cff);
            ui_circle(ax+169, cy+100, 61, 0x0b0b0bff);
            ui_circle(ax+169, cy+100, 54, 0x171717ff);
            ui_circle(ax+169, cy+100, 52, 0x0b0b0bff);
            float cover_size = fm_has_focus(RF_ACTION) && !still
                             ? 200+4*fm_motion(now, fm.changed, 180000) : 200;
            fm_cover(art, ax-(cover_size-200)/2, cy-(cover_size-200)/2, cover_size);
            ui_round_outline(ax-(cover_size-200)/2, cy-(cover_size-200)/2,
                             cover_size, cover_size, 8, 1, 0x363636ff);
        }
        float tx = x+257, tw = sw-267;
        double pos = live ? radio_elapsed() : ST->pos, duration = live ? g_radio.duration : ST->dur;
        const char *title = live ? g_radio.ad ? KZ_TR("Werbepause", "Ad break") : g_radio.title : track ? track->title : "";
        ui_text(KZ_TR("JETZT AUF SENDUNG", "NOW ON AIR"), tx, y+31, 11, fm_accent, tw);
        if (buffering) {
            for (int i = 0; i < 4; i++)
                ui_round_rect(tx, y+61+i*26, (i ? .48f+i*.08f : .89f)*tw, i ? 9 : 15, 4, 0x212121ff);
        } else {
            char subtitle[400], info[100], played[24], remaining[24], total[24];
            snprintf(subtitle, sizeof(subtitle), "%s%s%s", live ? g_radio.artist : "Juice WRLD",
                     live ? *g_radio.album ? " · " : "" : track && *track->era ? " · " : "",
                     live ? g_radio.album : track ? track->era : "");
            ui_text(title && *title ? title : "999 FM", tx, y+52, 27, fm_text, tw);
            ui_text(subtitle, tx, y+90, 14, fm_dim, tw);
            fm_clock(total, sizeof(total), duration);
            char quality[24] = "";
            const char *ext = track ? strrchr(track->path, '.') : NULL;
            if (ext && !strcmp(ext, ".mp3") && duration > 0 && track->size_bytes > 0)
                snprintf(quality, sizeof(quality), "MP3 %.0f kbps \u00b7 ",
                         track->size_bytes*8.0/duration/1000);
            snprintf(info, sizeof(info), "%s%s%s%s", duration > 0 ? total : "",
                     duration > 0 ? " · " : "", quality, live ? "Livestream" :
                     meta && (meta->categories & (1u<<VAULT_SESSIONS)) ? "Sessions" :
                     meta && (meta->categories & (1u<<VAULT_UNRELEASED)) ? "Unreleased" : KZ_TR("Katalog", "Catalog"));
            ui_text(info, tx, y+112, 11, fm_muted, tw);
            float bar = fminf(253, tw);
            float fill = duration > 0 ? bar*(float)fmin(1, fmax(0, pos/duration)) : 0;
            ui_round_rect(tx, y+143, bar, 3, 1, 0x343434ff);
            if (fill > 0) ui_round_rect(tx, y+143, fill, 3, 1, fm_accent);
            fm_clock(played, sizeof(played), pos);
            fm_clock(remaining+1, sizeof(remaining)-1, duration-pos);
            remaining[0] = '-';
            ui_text(played, tx, y+150, 10, fm_dim, 42);
            if (duration > 0) ui_text_right(remaining, tx+bar, y+150, 10, fm_dim);
            if (!g_radio.ad || !live)
                fm_lyric(live ? fm_lyrics_pos() : pos, tx, y+175, tw, still);
            if (fm_live_unwanted())
                ui_text(KZ_TR("Gesperrt: Remix/KI · stumm bis zum nächsten Titel",
                              "Blocked: remix/AI · muted until the next track"), tx, y+197, 11, 0xff8a65ff, tw);
        }
        fm_button(ST->state == PLAYER_PAUSED ? KZ_TR("Weiter", "Resume") : KZ_TR("Anhalten", "Pause"),
                  tx, y+218, 91, RF_ACTION, 1);
        fm_button(ST->radio ? KZ_TR("Kein Original?", "Not original?") : KZ_TR("Überspringen", "Skip"),
                  tx+99, y+218, 105, RF_SKIP, 0);
        fm_button(mini_liked() ? KZ_TR("Gemerkt", "Saved") : KZ_TR("Merken", "Save"), tx+212, y+218, 70, RF_LIKE, 0);
        fm_button("Lyrics", tx+290, y+218, 64, RF_LYRICS, 0);
        fm_button(KZ_TR("Laden", "Download"), tx+362, y+218, 72, RF_SAVE, 0);
        fm_button("...", tx+440, y+218, 36, RF_MORE, 0);
        if (live) ui_text(KZ_TR("Lyrics-Takt:  Viereck früher  ·  Dreieck später", "Lyrics timing:  Square earlier  ·  Triangle later"),
                          tx, y+251, 10, fm_muted, 330);
        if (fm.menu)
            fm_button(KZ_TR("Nicht mehr spielen", "Don't play again"), tx+255, y+191, 141, RF_MORE, 0);

    }
    chat_panel_draw(x+w-256, y, 256, 480, fm_has_focus(RF_CHAT));

    float row_y = 414, left = sw*.545f, right = sw-left-16;
    float rx = x+left+16;
    if (on) {
        ui_round_rect(x, row_y, left, 205, 10, fm_panel);
        ui_round_outline(x, row_y, left, 205, 10, 1, fm_border);
        ui_text(KZ_TR("Als Nächstes", "Up next"), x+13, row_y+11, 17, fm_text, left-26);
        if (!live_mode) {
            char count[24];
            snprintf(count, sizeof(count), "%d / %d", queue, RADIO_QUEUE);
            ui_text_right(count, x+left-14, row_y+14, 11, fm_muted);
        }
        if (!queue) ui_text(live_mode ? KZ_TR("Server-Warteschlange ist leer", "Server queue is empty") : KZ_TR("Keine Titel vorgemerkt", "No tracks queued"),
                            x+13, row_y+52, 13, fm_muted, left-26);
        for (int i = 0; i < queue; i++) {
            const ApiTrack *next = live_mode ? NULL : &g_tracks[fm.queue[i]];
            const VaultSong *song = next && *next->vault_id ? vault_song_by_id(next->vault_id) : NULL;
            char subtitle[110];
            if (next) snprintf(subtitle, sizeof(subtitle), "Juice WRLD · %s", next->era);
            float rise = still ? 0 : 4*(1-fm_motion(now, fm.changed+i*25000, 200000));
            fm_row(x+11, row_y+38+i*44+rise, left-22, 42, RF_QUEUE+i, &g.visible_covers[1+i],
                   next ? next->title : *g_radio.next ? g_radio.next : g_radio.next_title,
                   next ? subtitle : NULL, song ? song->duration : "", !i);
        }
    } else { rx = x; right = sw; }
    float expanded = fm_motion(now, fm.expanded_at, still ? 120000 : 200000);
    if (!fm.expanded) expanded = 1-expanded;
    ui_round_rect(rx, row_y, right, 205, 10, fm_panel);
    ui_round_outline(rx, row_y, right, 205, 10, 1, fm_border);
    ui_text(KZ_TR("Zuletzt gespielt", "Recently played"), rx+13, row_y+6, 16, fm_text, right-26);
    int count = radio_history_count();
    if (!count) ui_text(KZ_TR("Noch nichts gespielt", "Nothing played yet"), rx+13, row_y+56, 12, fm_dim, right-26);
    if (count) {
        const char *label = fm.expanded ? KZ_TR("Weniger anzeigen", "Show less") : KZ_TR("Alles anzeigen", "Show all");
        float bx = rx+right-120;
        fm_ring(bx-4, row_y+5, 112, 16, 5, RF_HISTORY);
        ui_text(label, bx, row_y+6, 11, fm_accent, 108);
    }
    if (fm.expanded || expanded > 0) {
        unsigned alpha = (unsigned)(255*expanded);
        for (int i = 0; i < count; i++) {
            const RadioHistory *entry = radio_history_at(i);
            char age[40];
            fm_age(age, sizeof(age), entry->played);
            float ry = row_y+25+i*11.7f;
            ui_text(entry->title, rx+13, ry, 10, (fm_text&~255u)|alpha, right-114);
            ui_text_right(age, rx+right-13, ry, 9, (fm_muted&~255u)|alpha);
        }
    }
    if (!fm.expanded && expanded == 0) {
        for (int i = 0; i < count && i < FM_HISTORY_COVERS; i++) {
            const RadioHistory *entry = radio_history_at(i);
            char age[40];
            fm_age(age, sizeof(age), entry->played);
            float shift = i ? 0 : 4*(1-fm_motion(now, fm.inserted, still ? 120000 : 200000));
            fm_row(rx+11, row_y+32+i*31+shift, right-22, 28, RF_RECENT+i,
                   &g.visible_covers[1+RADIO_QUEUE+i], entry->title, NULL, age, 0);
        }
    }
}
