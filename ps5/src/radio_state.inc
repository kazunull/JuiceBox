static int fm_on(void) { return ST->radio || fm.started || fm.waiting; }

/* Nur was nach Meldungen auf der Sperrliste des Servers steht; "Remix" im Titel allein sperrt nichts. */
static int fm_live_unwanted(void)
{
    return ST->radio && g_radio.status == 1 && !g_radio.ad && *g_radio.title &&
           cloud_blocked(g_radio.title);
}

/* Nur auf dieser Konsole stumm, bis der Sender weiterspringt. */
static int fm_live_muted(void)
{
    return ST->radio && *fm.muted && !strcmp(fm.muted, g_radio.title);
}

static void fm_report_enter(void)
{
    static const char *const reasons[FR_REASONS] = {"remix", "ai", "artist", "info", "sound"};
    if (fm.report_row == FR_MUTE)
        snprintf(fm.muted, sizeof(fm.muted), "%s", !strcmp(fm.muted, fm.report_title) ? "" : fm.report_title);
    else if (fm.report_row < FR_REASONS) {
        const int again = !strcmp(fm.reported, fm.report_title);
        const int sent = !again && cloud_report(fm.report_title, fm.report_artist, reasons[fm.report_row]);
        if (sent) snprintf(fm.reported, sizeof(fm.reported), "%s", fm.report_title);
        toast(again ? KZ_TR("Dieses Lied hast du schon gemeldet", "You already reported this song") :
              sent ? KZ_TR("Meldung wird gesendet …", "Sending report …") : KZ_TR("Kein Server eingerichtet", "No server configured"));
    }
    fm.menu = 0;
}

static const ApiTrack *fm_lyrics_track(int next)
{
    static ApiTrack live[2];
    if (!ST->radio) {
        if (!fm.started) return NULL;
        return next ? (fm.count ? &g_tracks[fm.queue[0]] : NULL) : &fm.track;
    }
    const char *title = next ? g_radio.next_title : g_radio.title;
    const char *id = next ? g_radio.next_id : g_radio.id;
    if ((!next && g_radio.ad) || (!*title && !*id)) return NULL;
    const ApiTrack *match = next || *id ? NULL : mini_song();
    if (match && *match->vault_id) return match;
    ApiTrack *track = &live[next];
    if (strcmp(track->title, title)) snprintf(track->title, sizeof(track->title), "%s", title);
    if (strcmp(track->vault_id, id)) snprintf(track->vault_id, sizeof(track->vault_id), "%s", id);
    return track;
}

static NpLyrics fm_lyrics;
static int fm_line = -1;

/* Der Sender meldet die Position um diesen Wert weiter, als der Ton im Stream ist
 * (22.12.2026: vier Aufnahmen gegen die Songdateien, 0,25 bis 0,42 s). */
#define FM_SERVER_LEAD .35
/* Feinabgleich der Live-Lyrics (Viereck frueher, Dreieck spaeter). Neue Datei: alte Werte
 * glichen auch den Vorlauf aus und zaehlten in halben Sekunden. */
#define FM_OFFSET_STEP .25
#define FM_OFFSET_FILE JB_DATA_DIR "/lyrics_sync2.txt"
static int fm_offset_steps = -999;

static double fm_offset(void)
{
    if (fm_offset_steps == -999) {
        fm_offset_steps = 0;
        FILE *f = fopen(FM_OFFSET_FILE, "rb");
        if (f) {
            int v;
            if (fscanf(f, "%d", &v) == 1 && v >= -20 && v <= 20) fm_offset_steps = v;
            fclose(f);
        }
    }
    return fm_offset_steps * FM_OFFSET_STEP;
}

static double fm_lyrics_pos(void) { return radio_lyric_pos() - FM_SERVER_LEAD + fm_offset(); }

static void fm_nudge(int step)
{
    fm_offset();
    if (fm_offset_steps + step < -20 || fm_offset_steps + step > 20) return;
    fm_offset_steps += step;
    FILE *f = fopen(FM_OFFSET_FILE, "wb");
    if (f) { fprintf(f, "%d\n", fm_offset_steps); fclose(f); }
    else kz_log("[radio] lyrics offset not saved");
    char text[64];
    snprintf(text, sizeof(text), "Lyrics %+.2f s", fm_offset_steps * FM_OFFSET_STEP);
    toast(text);
    fm.revision++;
}

static void fm_lyrics_tick(void)
{
    const ApiTrack *track = fm_lyrics_track(0);
    fm_lyrics = lyrics_overlay(track);
    fm_line = -1;
    if (fm_lyrics.count) {
        int anchor;
        fm_line = fm_lyrics.synced ? lyrics_at(fm_lyrics.lines, fm_lyrics.count,
                    ST->radio ? fm_lyrics_pos() : ST->pos, &anchor) : 0;
    }
}

static const char *fm_mini_lyric(void)
{
    return ST->state == PLAYER_PLAYING && fm_on() && fm_line >= 0
           ? fm_lyrics.lines[fm_line].text : NULL;
}

static uint64_t fm_key(const ApiTrack *track)
{
    return radio_track_key(*track->vault_id ? track->vault_id : track->path);
}

static void fm_pool(void)
{
    fm.pool_count = 0;
    fm.count = 0;
    if (fm.station == RADIO_CHARTS) {
        fm.pool_count = charts_radio_indices(g_tracks, g_archive_count, fm.pool, API_MAX_TRACKS);
        return;
    }
    for (int i = 0; fm.station != RADIO_LIVE && i < g_archive_count; i++) {
        const ApiTrack *track = &g_tracks[i];
        if (!music_track_path(track->path)) continue;
        if (fm.station != RADIO_ALL) {
            const VaultSong *song = *track->vault_id ? vault_song_by_id(track->vault_id) : NULL;
            int category = fm.station == RADIO_SESSIONS ? VAULT_SESSIONS : VAULT_UNRELEASED;
            if (!song || !(song->categories & (1u << category))) continue;
        }
        fm.pool[fm.pool_count++] = i;
    }
}

static void fm_fill(void)
{
    uint64_t used[RADIO_QUEUE];
    for (int i = 0; i < fm.count; i++) used[i] = fm_key(&g_tracks[fm.queue[i]]);
    if (!fm.pool_count) return;
    if (!fm.rng) fm.rng = (unsigned)time(NULL)|1u;
    fm.rng = fm.rng*1664525u+1013904223u;
    int index = (int)((fm.rng >> 8) % (unsigned)fm.pool_count);
    for (int n = 0; n < fm.pool_count && fm.count < RADIO_QUEUE; n++) {
        int choice = fm.pool[index];
        if (++index == fm.pool_count) index = 0;
        const ApiTrack *track = &g_tracks[choice];
        if (!music_track_path(track->path) || cloud_blocked(track->title)) continue;
        uint64_t key = fm_key(track);
        if (radio_excluded(key) || (fm.started && key == fm_key(&fm.track)) || key == fm.live.key)
            continue;
        int duplicate = 0;
        for (int i = 0; i < fm.count; i++) duplicate |= key == used[i];
        if (duplicate) continue;
        used[fm.count] = key;
        fm.queue[fm.count++] = choice;
    }
}

static void fm_push(RadioHistory *entry)
{
    entry->played = time(NULL);
    radio_history_push(entry);
    fm.inserted = sceKernelGetProcessTime();
    fm.revision++;
}

static void fm_finish_local(void)
{
    if (!fm.started) return;
    RadioHistory entry = {.key = fm_key(&fm.track)};
    snprintf(entry.title, sizeof(entry.title), "%s", fm.track.title);
    snprintf(entry.subtitle, sizeof(entry.subtitle), "Juice WRLD · %s", fm.track.era);
    snprintf(entry.cover, sizeof(entry.cover), "%s", fm.track.path);
    fm_push(&entry);
    fm.started = 0;
}

/* Laufender Titel, sichtbare Vorschau und Reserve fuer die Zeit, in der ein Spiel die App ersetzt. */
enum { FM_AHEAD = 40 };
static int fm_send(void)
{
    const char *paths[FM_AHEAD] = {fm.track.path};
    int n = 1;
    for (int i = 0; i < fm.count; i++) paths[n++] = g_tracks[fm.queue[i]].path;
    for (int tries = 0; fm.pool_count && tries < 10*FM_AHEAD && n < FM_AHEAD; tries++) {
        fm.rng = fm.rng*1664525u+1013904223u;
        const ApiTrack *track = &g_tracks[fm.pool[(fm.rng >> 8) % (unsigned)fm.pool_count]];
        if (!music_track_path(track->path) || cloud_blocked(track->title) || radio_excluded(fm_key(track))) continue;
        int i = 0;
        while (i < n && strcmp(paths[i], track->path)) i++;
        if (i == n) paths[n++] = track->path;
    }
    fm.followed = 1;
    return remote_radio_play(paths, n, fm.track.title);
}

/* Der Companion hat ohne die App weitergeschaltet, oder die App startet neben laufendem Auto-DJ. */
static void fm_follow(void)
{
    char path[sizeof(fm.track.path)];
    int pos = remote_radio_active();
    if (!pos) fm.followed = 0;
    if (!pos || pos == fm.followed || !g_archive_count) return;
    fm.followed = pos;
    if (!remote_radio_path(pos-1, path, sizeof(path))) return;
    int index = 0;
    while (index < g_archive_count && strcmp(g_tracks[index].path, path)) index++;
    if (index == g_archive_count) return;
    fm_finish_local();
    if (fm.station == RADIO_LIVE) fm.station = RADIO_ALL;
    if (!fm.pool_count) fm_pool();
    for (int i = 0; i < fm.count; i++)
        if (fm.queue[i] == index) {
            fm.count -= i+1;
            memmove(fm.queue, fm.queue+i+1, (size_t)fm.count*sizeof(fm.queue[0]));
            break;
        }
    fm.track = g_tracks[index];
    fm.started = 1;
    fm.waiting = 0;
    fm_fill();
    fm.changed = sceKernelGetProcessTime();
    fm.revision++;
}

static void fm_advance(void)
{
    int was_local = fm.started;
    fm_finish_local();
    fm.waiting = 0;
    fm.menu = 0;
    if (fm.station == RADIO_LIVE) {
        remote_send("radio");
    } else {
        fm_fill();
        if (!fm.count) {
            if (was_local || ST->radio) remote_send("stop");
            toast(KZ_TR("Keine weiteren Titel verfügbar", "No more tracks available"));
        } else {
            fm.track = g_tracks[fm.queue[0]];
            memmove(fm.queue, fm.queue+1, (size_t)(--fm.count)*sizeof(fm.queue[0]));
            fm.started = 1;                             /* fm_fill laesst den laufenden Titel aus */
            fm_fill();
            fm.started = fm_send();
        }
    }
    fm.changed = sceKernelGetProcessTime();
    fm.revision++;
}

static void fm_tick(int catalog_changed)
{
    static unsigned audio, chart;
    if (catalog_changed || audio != audio_revision ||
        (fm.station == RADIO_CHARTS && chart != charts_revision())) {
        audio = audio_revision;
        chart = charts_revision();
        fm_pool();
        fm_fill();
        fm.revision++;
    }
    static char live_id[sizeof(g_radio.id)];
    static unsigned live_catalog;
    int live_track = ST->radio && g_radio.status == 1 && !g_radio.ad && *g_radio.title;
    int ended = fm.live.key && (!ST->radio || (live_track && other_song(fm.live.title, live_id, &g_radio)));
    if (ended) {
        fm_push(&fm.live);
        fm.live = (RadioHistory){0};
    }
    int started = 0;
    if (live_track && !fm.live.key) {
        started = 1;
        snprintf(fm.live.title, sizeof(fm.live.title), "%s", g_radio.title);
        snprintf(fm.live.subtitle, sizeof(fm.live.subtitle), "%s · %s", g_radio.artist, g_radio.album);
        fm.changed = sceKernelGetProcessTime();
        fm.revision++;
        *live_id = 0;
    }
    if (started || (live_track && (strcmp(live_id, g_radio.id) || live_catalog != audio_revision))) {     /* ID oder Katalog kommen manchmal erst nach */
        live_catalog = audio_revision;
        const ApiTrack *track = mini_song();
        fm.live.key = track ? fm_key(track) : radio_track_key(g_radio.title);
        radio_art(fm.live.cover, sizeof(fm.live.cover));
        snprintf(live_id, sizeof(live_id), "%s", g_radio.id);
    }
    static char announced[sizeof(g_radio.next_title)];
    if (live_track && g_archive_count && strcmp(announced, g_radio.next_title)) {
        snprintf(announced, sizeof(announced), "%s", g_radio.next_title);
        const int next = *announced ? music_match_radio(g_tracks, g_archive_count, announced, "") : -1;
        if (next >= 0 && track_liked(&g_tracks[next])) {
            char text[sizeof(g.toast)];
            snprintf(text, sizeof(text), KZ_TR("Gleich im Radio, dein Favorit: %s", "Up next on the radio, your favorite: %s"), announced);
            toast(text);
        }
    }
    fm_follow();
    if (fm.started && !remote_radio_active()) fm_finish_local();
    else if (fm.started && (ST->state == PLAYER_STOPPED || ST->wait)) fm_advance();
    if (fm.waiting && (fm.count || g.cat_error < 0 ||
                       (g_archive_count && (fm.station != RADIO_CHARTS || !charts_loading()))))
        fm_advance();
}

/* Warteschlange des Senders: Titel, dazu der Kuenstler. Ohne Liste bleibt der eine naechste Titel. */
static int fm_live_queue(void) { return g_radio.queued ? g_radio.queued : *g_radio.next_title || *g_radio.next; }

static const char *fm_live_title(int i, char *artist, size_t size)
{
    *artist = 0;
    if (i >= g_radio.queued) return *g_radio.next_title ? g_radio.next_title : g_radio.next;
    const char *text = g_radio.queue[i], *gap = strstr(text, " \u2014 ");
    if (!gap || !gap[5]) return text;
    snprintf(artist, size, "%.*s", (int)(gap-text), text);
    return gap+5;
}

static int fm_paths(const char **paths)
{
    paths[0] = fm.started ? fm.track.path : g_radio_art;
    for (int i = 0; i < RADIO_PREVIEW; i++)
        paths[1+i] = !ST->radio && i < fm.count ? g_tracks[fm.queue[i]].path : "";
    for (int i = 0; ST->radio && i < fm_live_queue(); i++) {
        char artist[128];
        snprintf(next_radio_art[i], sizeof(next_radio_art[i]), "@radio:%s", fm_live_title(i, artist, sizeof(artist)));
        paths[1+i] = next_radio_art[i];
    }
    for (int i = 0; i < FM_HISTORY_COVERS; i++) {
        const RadioHistory *entry = radio_history_at(i);
        paths[1+RADIO_PREVIEW+i] = entry ? entry->cover : "";
    }
    return 1+RADIO_PREVIEW+FM_HISTORY_COVERS;
}

static void fm_power(void)
{
    int on = fm_on();
    if (on) {
        fm.waiting = fm.menu = 0;
        fm_finish_local();
        remote_send("stop");
    } else if (fm.station != RADIO_LIVE && ((!g_archive_count && g.cat_error >= 0) ||
                (fm.station == RADIO_CHARTS && !fm.count && charts_loading()))) {
        fm.waiting = 1;
    } else {
        if (fm.station != RADIO_LIVE && !fm.pool_count) { fm_pool(); fm_fill(); }
        fm_advance();
    }
    kz_log("[radio] X: %s -> %s", on ? "on" : "off", fm_on() ? "on" : "off");
    fm.revision++;
}

static int fm_focusable(int item)
{
    if (item >= RF_POWER && item <= RF_LIVE) return 1;
    if (item < RF_ACTION) return fm.station != RADIO_LIVE;
    if (item == RF_ACTION) return 1;
    if (item == RF_SKIP) return fm.started || (ST->radio && !g_radio.ad && *g_radio.title);
    if (item == RF_MORE) return fm.started;
    if (item == RF_LYRICS) return (fm.started || ST->radio);
    if (item == RF_SAVE) return fm.started || (ST->radio && mini_song());
    if (item == RF_LIKE) return fm.started || (ST->radio && mini_song());
    if (item == RF_CHAT) return 1;
    return item == RF_HISTORY && radio_history_count() != 0;
}

static void fm_select_station(int station)
{
    if (fm.station == station) return;
    int on = fm_on();
    fm.station = station;
    if (station == RADIO_CHARTS) charts_enter();
    fm.waiting = 0;
    fm.changed = sceKernelGetProcessTime();
    fm_pool();
    fm_fill();
    if (on) {
        if (ST->radio && station != RADIO_LIVE) remote_send("stop");
        if (station != RADIO_LIVE && !fm.count &&
            ((!g_archive_count && g.cat_error >= 0) || (station == RADIO_CHARTS && charts_loading())))
            fm.waiting = 1;
        else fm_advance();
    }
}

static void fm_expand(int expanded)
{
    fm.expanded = expanded;
    fm.expanded_at = sceKernelGetProcessTime();
}

static int fm_move(int item, int dx, int dy)
{
    static const int rows[] = {RF_POWER, RF_ACTION, RF_CHAT, RF_HISTORY, RF_HISTORY+1};
    int row = 0;
    while (item >= rows[row+1]) row++;
    if (dy) {
        for (int r = row+dy; r >= 0 && r < (int)(sizeof(rows)/sizeof(rows[0]))-1; r += dy)
            if (dy < 0 && rows[r] == RF_CHAT) continue;   /* Chat liegt daneben, nicht darueber */
            else for (int n = rows[r]; n < rows[r+1]; n++)
                if (fm_focusable(n)) return n;
        if (dy < 0) g.focus = F_NAV;
        else { g.return_focus = F_RADIO; g.mini_sel = 2; g.focus = F_MINI; }
    } else {
        for (int n = item+dx; n >= rows[row] && n < rows[row+1]; n += dx)
            if (fm_focusable(n)) return n;
        /* Das Chatfenster sitzt rechts neben den Aktionen. */
        if (dx > 0 && rows[row] == RF_ACTION) return RF_CHAT;
        if (dx < 0 && item == RF_CHAT)
            for (int n = RF_CHAT-1; n >= RF_ACTION; n--)
                if (fm_focusable(n)) return n;
    }
    return item;
}

static void fm_input(int dx, int dy, int enter, int back)
{
    int item = fm_focusable(fm.focus) ? fm.focus : RF_ACTION;
    if (fm.menu == FM_MENU_REPORT) {
        if (back) fm.menu = 0;
        else if (enter) fm_report_enter();
        else if (dy) fm.report_row = (fm.report_row+dy+FR_ROWS)%FR_ROWS;
        fm.revision++;
        return;
    }
    if (back) {
        if (fm.menu) fm.menu = 0;
        else if (fm.expanded) fm_expand(0);
        else g.focus = F_NAV;
    } else if (fm.menu && enter) {
        if (fm.started && radio_block(fm_key(&fm.track))) fm_advance();
        else toast(KZ_TR("Sperrliste konnte nicht gespeichert werden", "Could not save the block list"));
        fm.menu = 0;
    } else if (enter) {
        if (item == RF_POWER) {
            int on = fm_on();
            fm_power();
            if (!on && fm_on()) item = RF_ACTION;
        } else if (item == RF_AUTO) {
            if (fm.station == RADIO_LIVE) fm_select_station(RADIO_ALL);
        } else if (item == RF_LIVE) fm_select_station(RADIO_LIVE);
        else if (item < RF_ACTION) fm_select_station(RADIO_ALL+item-RF_STATION);
        else if (item == RF_ACTION) {
            if (fm.started && ST->state == PLAYER_PAUSED) remote_send("toggle");
            else fm_power();
        } else if (item == RF_SKIP && ST->radio) {
            fm.menu = FM_MENU_REPORT;                       /* erst der Grund, dann die Meldung */
            fm.report_row = FR_CANCEL;
            snprintf(fm.report_title, sizeof(fm.report_title), "%s", g_radio.title);
            snprintf(fm.report_artist, sizeof(fm.report_artist), "%s", g_radio.artist);
        } else if (item == RF_SKIP) fm_advance();
        else if (item == RF_LIKE) mini_save(0);
        else if (item == RF_LYRICS) np_open();
        else if (item == RF_SAVE) mini_download();
        else if (item == RF_MORE) fm.menu = FM_MENU_BLOCK;
        else if (item == RF_HISTORY) fm_expand(!fm.expanded);
    } else if (dx || dy) {
        fm.menu = 0;
        if (!(item == RF_CHAT && dy && chat_scroll(dy))) item = fm_move(item, dx, dy);
    }
    fm.focus = item;
    if (enter || back || dx || dy) fm.revision++;
}
