/* Optionen: Einstellungen, ihre Datei und die Seite dazu. Gehoert zu main.c. */
enum { O_BACKGROUND, O_SLEEP, O_RESUME, O_SEEK, O_FADE, O_ADMUTE, O_STOP, O_DESIGN, O_MOTION, O_STILL, O_LANG, O_START, O_DIM,
       O_CATALOG, O_CACHE, O_BACKUP, O_RESTORE, O_DLNA, O_NET, O_BUG, O_REPORT, O_UPDATE, O_RESET, SETTINGS_ITEMS };
enum { OPT_GROUPS = 5, RESUME_EVERY = 15000000 };
static const int opt_first[OPT_GROUPS+1] = {O_BACKGROUND, O_DESIGN, O_LANG, O_CATALOG, O_NET, SETTINGS_ITEMS};
static const int opt_sleep[] = {0, 15, 30, 45, 60, 90}, opt_dim[] = {0, 2, 5, 10}, opt_seek[] = {5, 10, 30}, opt_fade[] = {0, 2, 4, 6, 8};
#define OPT_COUNT(a) ((int)(sizeof(a)/sizeof(*(a))))
#ifdef KZ_PREVIEW
#define OPTIONS_FILE "build/preview/options.txt"
#define RESUME_FILE  "build/preview/resume.txt"
#else
#define OPTIONS_FILE JB_DATA_DIR "/options.txt"
#define RESUME_FILE  JB_DATA_DIR "/resume.txt"
#endif

typedef struct { int resume, seek, admute, start, dim, design, motion, fade, card; } Options;       /* Stufen, keine Werte; card: Startseite zeigt den Live-Chat */
static const Options opt_default = {1, 1, 1, 0, 0, 0, MOTION_VEIL, 2, 0};
static Options opt = {1, 1, 1, 0, 0, 0, MOTION_VEIL, 2, 0};
static struct {
    char from[128], found[160];                                 /* O_RESTORE: Ort und Datum der Sicherung */
    int sleep, bug, typing, armed;                   /* armed: Zeile, die auf das zweite X wartet */
    uint64_t sleep_at, input_at, saved_at;
    char path[sizeof(((ApiTrack *)0)->path)], title[sizeof(((ApiTrack *)0)->title)];
    double pos, seek_to;                /* seek_to > 0: nach dem Start dorthin springen */
} opt_state = {.armed = -1};
static struct {
    pthread_mutex_t lock;
    int row;                                    /* O_NET, O_CACHE, O_BACKUP, O_RESTORE oder O_REPORT */
    _Atomic int busy, done, ms[2], result;      /* ms: -1 = keine Verbindung, result: geloeschte Bilder oder Fehler */
    char path[160], own[3][200];                /* own: Profile, Statistik, Level */
    EngineStatus status;
} opt_job = {.lock = PTHREAD_MUTEX_INITIALIZER};

static int options_write(const char *path, const char *text)
{
    char tmp[160];
    snprintf(tmp, sizeof(tmp), "%s.tmp", path);
    FILE *f = fopen(tmp, "wb");
    int ok = f && fputs(text, f) >= 0;
    if (f && fclose(f)) ok = 0;
#ifdef KZ_PREVIEW
    if (ok) remove(path);
#endif
    if (ok && !rename(tmp, path)) return 1;
    remove(tmp);
    kz_log("[options] %s nicht gespeichert", path);
    return 0;
}

static void options_save(void)
{
    char text[96];
    snprintf(text, sizeof(text), "4 %d %d %d %d %d %d %d %d %d\n", opt.resume, opt.seek, opt.admute, opt.start, opt.dim, opt.design, opt.motion, opt.fade, opt.card);
    options_write(OPTIONS_FILE, text);
    remote_send("fade %d", opt_fade[opt.fade]);
}

static void options_look(void)
{
    home.chat = opt.card;
    theme_set(opt.design);
    ui_set_motion(emblem_reduced_motion() ? MOTION_OFF : opt.motion);
}

/* Die Karte rechts oben: Willkommen oder Live-Chat. Viereck wechselt, wenn sie ausgewaehlt ist. */
static int home_card_switch(void)
{
    if (g.home_quick != H_LEVEL && g.home_quick != H_RESUME && g.home_quick != H_COVER) return 0;
    home.chat = opt.card = !opt.card;
    g.home_quick = H_LEVEL;
    options_save();
    return 1;
}

static void options_load(void)
{
    Options o = opt_default;
    int volume, form, n;
    FILE *f = fopen(OPTIONS_FILE, "rb");
    if (f) {
        n = fscanf(f, "%d %d %d %d %d %d %d %d %d %d", &form, &o.resume, &o.seek, &o.admute, &o.start, &o.dim, &o.design, &o.motion, &o.fade, &o.card);
        if (((n == 6 && form == 1) || (n == 8 && form == 2) || (n == 9 && form == 3) || (n == 10 && form == 4)) &&      /* 1: ohne Design, 2: ohne Uebergang, 3: ohne Karte */
            (o.card == 0 || o.card == 1) &&
            o.fade >= 0 && o.fade < OPT_COUNT(opt_fade) &&
            o.design >= 0 && o.design < THEME_COUNT && o.motion >= 0 && o.motion < MOTION_COUNT &&
            (o.resume == 0 || o.resume == 1) && (o.admute == 0 || o.admute == 1) && o.seek >= 0 && o.seek < OPT_COUNT(opt_seek) &&
            o.start >= 0 && o.start < NAV_COUNT && o.dim >= 0 && o.dim < OPT_COUNT(opt_dim)) opt = o;
        fclose(f);
    }
    options_look();
    remote_send("fade %d", opt_fade[opt.fade]);
    opt_state.input_at = sceKernelGetProcessTime();
    if (!opt.resume || !(f = fopen(RESUME_FILE, "rb"))) return;
    if (fscanf(f, "1 %lf %d ", &opt_state.pos, &volume) == 2 && opt_state.pos >= 0 && opt_state.pos < 86400 &&
        volume >= 0 && volume <= 32768 && fgets(opt_state.path, sizeof(opt_state.path), f) &&
        fgets(opt_state.title, sizeof(opt_state.title), f)) {
        opt_state.path[strcspn(opt_state.path, "\r\n")] = opt_state.title[strcspn(opt_state.title, "\r\n")] = 0;
        remote_send("volume %d", volume);
    }
    if (!*opt_state.title) *opt_state.path = 0;
    fclose(f);
}

static const char *options_bug(int kind, int code)
{
    static const char *const codes[] = {"crash", "sound", "picture", "network", "other"};
    const char *const names[] = {KZ_TR("Absturz", "Crash"), KZ_TR("Ton", "Sound"), KZ_TR("Bild", "Picture"),
                                 KZ_TR("Internet", "Network"), KZ_TR("Sonstiges", "Other")};
    return code ? codes[kind] : names[kind];
}

/* Text von der Tastatur der Konsole, geht mit der Art an den eigenen Server. */
static void options_typed(void)
{
    char text[300];
    int rc = opt_state.typing ? text_input_poll(text, sizeof(text)) : 0;
    if (!rc) return;
    opt_state.typing = 0;
    if (rc < 0 || strlen(text) < 3) return;
    kz_log("[bug] %s: %s", options_bug(opt_state.bug, 1), text);
    toast(cloud_bug(options_bug(opt_state.bug, 1), text) ? KZ_TR("Meldung wird gesendet …", "Sending report …")
          : KZ_TR("Nicht gesendet. Dein Text steht im Diagnosebericht.", "Not sent. Your text is in the diagnostic report."));
}

static int options_seek_step(void) { return opt_seek[opt.seek]; }

/* Titel aus der letzten Sitzung, solange noch nichts laeuft. */
static const char *options_resume_title(void)
{
    return opt.resume && *opt_state.path && !fm_on() ? opt_state.title : NULL;
}

static int options_catalog(const char *path)
{
    for (int i = 0; *path && i < g_track_count; i++) if (!strcmp(path, g_tracks[i].path)) return i;
    return -1;
}

static void options_resume_play(void)
{
    int i = options_catalog(opt_state.path);
    if (i < 0) { toast(T(S_PROFILE_UNAVAILABLE)); return; }
    opt_state.seek_to = opt_state.pos;
    play_index(i);
}

static void options_stop(void)
{
    if (fm_on()) fm_power(); else remote_send("stop");
}

/* Sicherung ist geprueft und liegt bereit. Statistik und Level nur, wenn dort mehr drin steht als hier. */
static int options_restore(void)
{
    char file[200], fresh[208];
    int result = BACKUP_OK;
    snprintf(file, sizeof(file), "%s", profile_file());
    int swapped = backup_swap(file);
    if (swapped < 0) result = BACKUP_FAILED;
    if (swapped > 0 && !profile_load(file)) {
        int back = backup_unswap(file);
        kz_log("[backup] Profile unbrauchbar, alter Stand zurueck: %d %d", back, profile_load(file));
        result = back ? BACKUP_BROKEN : BACKUP_FAILED;
    }
    if (swapped > 0) profile_queue_owner = (unsigned)-1;             /* die laufende Playlist gibt es so nicht mehr */
    profile_menu.page = PROFILE_HOME;
    profile_menu.list = 0;
    profile_menu.revision++;
    uint32_t seconds = 0;
    snprintf(file, sizeof(file), "%s", stats_file());
    snprintf(fresh, sizeof(fresh), "%s.neu", file);
    stats_flush();
    if (result == BACKUP_OK && stats_check(fresh, &seconds) && seconds > stats_seconds()) {
        if (backup_swap(file) > 0) stats_load(file); else result = BACKUP_FAILED;
    } else remove(fresh);
    snprintf(fresh, sizeof(fresh), "%s.neu", level_file());
    if (result == BACKUP_OK && level_read(fresh) > level_xp()) {
        if (backup_swap(level_file()) > 0) level_reload(); else result = BACKUP_FAILED;
    } else remove(fresh);
    return result;
}

static void options_sleep(uint64_t now)
{
    if (!opt_state.sleep_at || now < opt_state.sleep_at) return;
    opt_state.sleep = 0;
    opt_state.sleep_at = 0;
    options_stop();
    toast(KZ_TR("Einschlaf-Timer: Wiedergabe beendet", "Sleep timer: playback stopped"));
}

/* Hauptschleife, nach dem Status der Wiedergabe. */
static void options_tick(void)
{
    uint64_t now = sceKernelGetProcessTime();
    static int state;
    options_look();
    options_typed();
    options_sleep(now);
    const ApiTrack *track = ST->radio || fm.started ? NULL : now_playing_track();
    if (opt_state.seek_to > 0 && track && ST->state == PLAYER_PLAYING && ST->dur > 0) {
        if (!strcmp(track->path, opt_state.path) && opt_state.seek_to < ST->dur-5) remote_send("seek %.1f", opt_state.seek_to);
        opt_state.seek_to = 0;
        return;
    }
    if (opt.resume && track && *track->path && !strpbrk(track->title, "\r\n") && ST->state != PLAYER_STOPPED && opt_state.seek_to <= 0 &&
        (strcmp(track->path, opt_state.path) || (ST->state != state && ST->state == PLAYER_PAUSED) ||
         (ST->state == PLAYER_PLAYING && now-opt_state.saved_at > RESUME_EVERY)) &&
        options_catalog(track->path) >= 0) {                       /* Snippets lassen sich spaeter nicht fortsetzen */
        char text[sizeof(opt_state.path)+sizeof(opt_state.title)+64];
        snprintf(opt_state.path, sizeof(opt_state.path), "%s", track->path);
        snprintf(opt_state.title, sizeof(opt_state.title), "%s", track->title);
        opt_state.pos = ST->pos;
        opt_state.saved_at = now;
        snprintf(text, sizeof(text), "1 %.1f %d %s\n%s\n", ST->pos, ST->volume, track->path, track->title);
        options_write(RESUME_FILE, text);
    }
    state = ST->state;
    if (opt_job.done) {
        opt_job.done = 0;
        char text[256];
        if (opt_job.row == O_CACHE) {
            snprintf(text, sizeof(text), KZ_TR("%d Bilder gelöscht", "%d images deleted"), opt_job.result);
            toast(text);
        } else if (opt_job.row == O_BACKUP || opt_job.row == O_RESTORE) {
            const int back = opt_job.row == O_RESTORE;
            if (back && opt_job.result == BACKUP_OK) opt_job.result = options_restore();
            kz_log("[backup] %s: %d %s", back ? "zurueckholen" : "sichern", opt_job.result, opt_job.path);
            if (opt_job.result == BACKUP_OK) snprintf(text, sizeof(text), back ? KZ_TR("Sicherung zurückgeholt: %s", "Backup restored: %s") : KZ_TR("Gesichert: %s", "Backed up: %s"), opt_job.path);
            else snprintf(text, sizeof(text), "%s", opt_job.result == BACKUP_BROKEN ? KZ_TR("Die Sicherung ist beschädigt. Es wurde nichts geändert.", "The backup is damaged. Nothing was changed.") :
                          opt_job.result == BACKUP_FAILED ? KZ_TR("Speichern hat nicht geklappt. Ist genug Platz frei?", "Saving failed. Is there enough free space?") :
                          back ? KZ_TR("Keine Sicherung gefunden", "No backup found") : KZ_TR("Es gibt noch nichts zu sichern", "There is nothing to back up yet"));
            toast(text);
        } else if (opt_job.row == O_REPORT) {
            snprintf(text, sizeof(text), T(opt_job.result ? S_REPORT_FAILED : S_REPORT_SAVED), opt_job.path);
            toast(text);
        }
    }
}

/* 1: Bild ist abgedunkelt. Die erste Taste macht nur wieder hell. */
static int options_dimmed(uint32_t held)
{
    uint64_t now = sceKernelGetProcessTime();
    int dark = opt.dim && now-opt_state.input_at > opt_dim[opt.dim]*60000000ULL;
    static int waking;
    if (held) { opt_state.input_at = now; waking = dark || waking; } else waking = 0;
    return dark || waking;
}

static void *options_worker(void *unused)
{
    (void)unused;
    if (opt_job.row == O_CACHE) opt_job.result = api_cover_cache_clear();
    else if (opt_job.row == O_BACKUP || opt_job.row == O_RESTORE) {
        const char *const own[3] = {opt_job.own[0], opt_job.own[1], opt_job.own[2]};
        opt_job.result = opt_job.row == O_BACKUP ? backup_write(own, opt_job.path, sizeof(opt_job.path)) : backup_read(own, opt_job.path);
    }
    else if (opt_job.row == O_REPORT) opt_job.result = remote_export_report(&opt_job.status, opt_job.path, sizeof(opt_job.path));     /* ein USB-Stick kann langsam sein */
    else {
        static const char *const url[2] = {RADIO_LIVE_URL, TRACKER_BASE_URL "/daily?limit=1"};
        for (int i = 0; i < 2; i++) {
            char *data = NULL;
            size_t length = 0;
            uint64_t start = sceKernelGetProcessTime();
            int rc = net_get(url[i], &data, &length, 64*1024);
            free(data);
            opt_job.ms[i] = rc < 0 ? -1 : 1+(int)((sceKernelGetProcessTime()-start)/1000);
        }
        kz_log("[options] Verbindung: Musik %d ms, Songdaten %d ms", opt_job.ms[0], opt_job.ms[1]);
    }
    pthread_mutex_lock(&opt_job.lock);
    opt_job.done = 1;
    opt_job.busy = 0;
    pthread_mutex_unlock(&opt_job.lock);
    return NULL;
}

static void options_start(int row)
{
    pthread_mutex_lock(&opt_job.lock);
    int busy = opt_job.busy || opt_job.done;
    if (!busy) { opt_job.busy = 1; opt_job.row = row; opt_job.status = *ST; }
    pthread_mutex_unlock(&opt_job.lock);
    if (busy) { toast(KZ_TR("Einen Moment, die letzte Aufgabe läuft noch", "One moment, the last task is still running")); return; }
    if (row == O_NET) opt_job.ms[0] = opt_job.ms[1] = 0;
    if (row == O_BACKUP || row == O_RESTORE) {
        stats_flush();                              /* klappt das nicht, werden die Favoriten trotzdem gesichert */
        snprintf(opt_job.own[0], sizeof(opt_job.own[0]), "%s", profile_file());
        snprintf(opt_job.own[1], sizeof(opt_job.own[1]), "%s", stats_file());
        snprintf(opt_job.own[2], sizeof(opt_job.own[2]), "%s", level_file());
        /* Genau die Sicherung, die vor dem zweiten X angezeigt wurde */
        snprintf(opt_job.path, sizeof(opt_job.path), "%s", row == O_RESTORE ? opt_state.from : "");
    }
    if (kz_thread_start(NULL, options_worker, NULL, KZ_THREAD_STACK, 1)) {
        opt_job.busy = 0;
        toast(KZ_TR("Das hat nicht geklappt. Bitte noch einmal versuchen.", "That did not work. Please try again."));
    }
}

static int options_group(void)
{
    int n = 0;
    while (g.settings_sel >= opt_first[n+1]) n++;
    return n;
}

/* Vor dem zweiten X zeigen, welche Sicherung gleich kommt: auf dem Stick kann eine alte liegen. */
static void options_found(void)
{
    char *where = opt_state.from, date[32] = "";
    time_t when;
    if (!backup_find(where, sizeof(opt_state.from), &when)) {
        *where = 0;
        snprintf(opt_state.found, sizeof(opt_state.found), "%s", KZ_TR("Keine Sicherung gefunden", "No backup found"));
        return;
    }
    struct tm *t = localtime(&when);
    if (t) strftime(date, sizeof(date), KZ_TR("%d.%m.%Y %H:%M", "%Y-%m-%d %H:%M"), t);
    snprintf(opt_state.found, sizeof(opt_state.found), strncmp(where, BACKUP_DIR, sizeof(BACKUP_DIR)-1) ? KZ_TR("Sicherung vom USB-Stick, Stand %s", "Backup on the USB drive, from %s")
                                                                                                      : KZ_TR("Sicherung auf der Konsole, Stand %s", "Backup on the console, from %s"), date);
}

static int options_cycle(int value, int step, int count) { return (value+step+count)%count; }

/* step: -1 / 1 aendert den Wert, press: X */
static void options_change(int row, int step, int press)
{
    if (press && (row == O_CACHE || row == O_RESTORE || row == O_RESET) && opt_state.armed != row) {
        opt_state.armed = row;
        if (row == O_RESTORE) options_found();
        return;
    }
    opt_state.armed = -1;
    const int by = press ? 1 : step;
    switch (row) {
    case O_BACKGROUND:                                              /* eigene Datei, seit 1.03 dieselbe */
        core_bg_set(!core_bg_enabled());
        toast(core_bg_enabled() ? KZ_TR("Hintergrundwiedergabe an. Bitte JuiceBox einmal neu starten.", "Background playback on. Please restart JuiceBox once.")
                                : KZ_TR("Hintergrundwiedergabe aus. Bitte JuiceBox einmal neu starten.", "Background playback off. Please restart JuiceBox once."));
        return;
    case O_DLNA: dlna_set_enabled(!dlna_enabled()); return;
    case O_SLEEP:
        opt_state.sleep = options_cycle(opt_state.sleep, by, OPT_COUNT(opt_sleep));
        opt_state.sleep_at = opt_state.sleep ? sceKernelGetProcessTime()+opt_sleep[opt_state.sleep]*60000000ULL : 0;
        return;
    case O_RESUME:
        opt.resume = !opt.resume;
        if (!opt.resume) { remove(RESUME_FILE); *opt_state.path = 0; }
        break;
    case O_SEEK:   opt.seek = options_cycle(opt.seek, by, OPT_COUNT(opt_seek)); break;
    case O_FADE:   opt.fade = options_cycle(opt.fade, by, OPT_COUNT(opt_fade)); break;
    case O_ADMUTE: opt.admute = !opt.admute; break;
    case O_BUG:
        if (!press) opt_state.bug = options_cycle(opt_state.bug, by, 5);
        else if (!(opt_state.typing = text_input_open("") != 0)) toast(KZ_TR("Die Tastatur lässt sich nicht öffnen", "The keyboard cannot be opened"));
        return;
    case O_DESIGN: opt.design = options_cycle(opt.design, by, THEME_COUNT); break;
    case O_MOTION: opt.motion = options_cycle(opt.motion, by, MOTION_COUNT); break;
    case O_LANG:   i18n_set((Lang)options_cycle(i18n_lang(), by, LANG_COUNT)); return;
    case O_START:  opt.start = options_cycle(opt.start, by, NAV_COUNT); break;
    case O_DIM:    opt.dim = options_cycle(opt.dim, by, OPT_COUNT(opt_dim)); break;
    case O_STILL:  emblem_set_reduced_motion(!emblem_reduced_motion()); return;
    default:
        if (!press) return;
    }
    if (row < O_CATALOG && row != O_STOP) { options_save(); return; }
    switch (row) {
    case O_STOP:    options_stop(); toast(T(S_T_STOPPED)); break;
    case O_CATALOG: catalog_start(); vault_refresh_start(); toast(T(S_T_CAT_RELOADING)); break;
    case O_CACHE: case O_BACKUP: case O_RESTORE: case O_NET: case O_REPORT: options_start(row); break;
    case O_UPDATE:  update_check(); break;
    case O_RESET:
        opt = opt_default;
        opt_state.sleep = 0;
        opt_state.sleep_at = 0;
        emblem_set_reduced_motion(0);
        options_save();
        toast(KZ_TR("Optionen zurückgesetzt", "Settings reset"));
        break;
    }
}

static void options_input(uint32_t pressed, int dx, int dy)
{
    int row = g.settings_sel, group = options_group();
    if (pressed & PAD_BUTTON_CIRCLE) {
        if (opt_state.armed >= 0) opt_state.armed = -1; else g.focus = F_NAV;
        return;
    }
    if (pressed & PAD_BUTTON_L2) row = opt_first[(group+OPT_GROUPS-1)%OPT_GROUPS];
    else if (pressed & PAD_BUTTON_R2) row = opt_first[(group+1)%OPT_GROUPS];
    else if (dy && row+dy >= 0 && row+dy < SETTINGS_ITEMS) row += dy;
    if (row != g.settings_sel) { g.settings_sel = row; opt_state.armed = -1; return; }
    if (pressed & PAD_BUTTON_CROSS) options_change(row, 0, 1);
    else if (dx) options_change(row, dx, 0);
}

/* ---- Seite ---------------------------------------------------------- */

/* Text mit Umbruch an Woertern; liefert die Hoehe darunter. */
static float options_text(const char *text, float x, float y, float w, float size, uint32_t color)
{
    char line[256] = "";
    while (*text) {
        size_t n = strcspn(text, " "), used = strlen(line);
        char longer[256];
        snprintf(longer, sizeof(longer), "%s%s%.*s", line, used ? " " : "", (int)n, text);
        if (used && ui_text_width(longer, size) > w) {
            ui_text(line, x, y, size, color, 0);
            y += size*1.4f;
            *line = 0;
            continue;
        }
        strcpy(line, longer);
        text += n;
        while (*text == ' ') text++;
    }
    if (*line) { ui_text(line, x, y, size, color, 0); y += size*1.4f; }
    return y;
}

static const char *options_motion(int kind)
{
    const char *const names[MOTION_COUNT] = {KZ_TR("Aus", "Off"), KZ_TR("Schleier", "Veil"), KZ_TR("Nebel", "Mist"),
        KZ_TR("Funken", "Sparks"), KZ_TR("Schleier & Funken", "Veil & sparks")};
    return names[kind];
}

static void options_value(int row, char *out, size_t size)
{
    const char *on = KZ_TR("An", "On"), *off = KZ_TR("Aus", "Off");
    int minutes = row == O_SLEEP ? opt_sleep[opt_state.sleep] : opt_dim[opt.dim];
    *out = 0;
    switch (row) {
    case O_SLEEP: case O_DIM:
        if (minutes) snprintf(out, size, KZ_TR("%d Min.", "%d min"), minutes); else snprintf(out, size, "%s", off);
        break;
    case O_BACKGROUND: snprintf(out, size, "%s", core_bg_enabled() ? on : off); break;
    case O_DLNA:   snprintf(out, size, "%s", dlna_enabled() ? on : off); break;
    case O_RESUME: snprintf(out, size, "%s", opt.resume ? on : off); break;
    case O_SEEK:   snprintf(out, size, KZ_TR("%d Sek.", "%d sec"), opt_seek[opt.seek]); break;
    case O_FADE:
        if (opt.fade) snprintf(out, size, KZ_TR("%d Sek.", "%d sec"), opt_fade[opt.fade]); else snprintf(out, size, "%s", off);
        break;
    case O_ADMUTE: snprintf(out, size, "%s", opt.admute ? on : off); break;
    case O_BUG:    snprintf(out, size, "%s", options_bug(opt_state.bug, 0)); break;
    case O_DESIGN: snprintf(out, size, "%s", theme_name(opt.design)); break;
    case O_MOTION: snprintf(out, size, "%s", options_motion(opt.motion)); break;
    case O_LANG:   snprintf(out, size, "%s", i18n_name(i18n_lang())); break;
    case O_START:  snprintf(out, size, "%s", T(k_tab_ids[k_nav[opt.start].tab])); break;
    case O_STILL:  snprintf(out, size, "%s", emblem_reduced_motion() ? on : off); break;
    }
}

static void draw_settings_tab(void)
{
    static const int icons[OPT_GROUPS] = {UI_ICON_NOTE, UI_ICON_STAR, UI_ICON_SCREEN, UI_ICON_DISK, UI_ICON_INFO};
    const char *const groups[OPT_GROUPS][2] = {
        {KZ_TR("Wiedergabe", "Playback"), KZ_TR("Hintergrund, Timer, Radio", "Background, timer, radio")},
        {KZ_TR("Design", "Design"), KZ_TR("Farben und Animation", "Colors and animation")},
        {KZ_TR("Allgemein", "General"), KZ_TR("Sprache, Start, Bild", "Language, start, screen")},
        {KZ_TR("Musik & Speicher", "Music & storage"), KZ_TR("Songliste und Bilder", "Song list and images")},
        {KZ_TR("System & Hilfe", "System & help"), KZ_TR("Verbindung, Bericht", "Connection, report")}};
    const char *const rows[SETTINGS_ITEMS][3] = {        /* Name, kurz, Erklaerung */
        {KZ_TR("Hintergrundwiedergabe", "Background playback"), KZ_TR("Musik spielt im Spiel weiter", "Music keeps playing in games"),
         KZ_TR("Die Musik läuft weiter, wenn du ein Spiel oder eine andere App öffnest. Braucht GoldHEN. Die Änderung gilt nach dem nächsten Start von JuiceBox. Solange sie an ist, gibt es keinen weichen Übergang.",
               "The music keeps playing when you open a game or another app. Needs GoldHEN. The change applies at the next start of JuiceBox. There is no crossfade while it is on.")},
        {KZ_TR("Einschlaf-Timer", "Sleep timer"), KZ_TR("Musik geht von selbst aus", "Music stops on its own"),
         KZ_TR("Nach der gewählten Zeit endet die Wiedergabe, auch im Radio. Der Timer gilt nur für heute und nicht nach einem Neustart.",
               "Playback ends after the chosen time, the radio too. The timer does not survive a restart.")},
        {KZ_TR("Letztes Lied merken", "Remember last song"), KZ_TR("Beim nächsten Start weiterhören", "Continue at the next start"),
         KZ_TR("Lied, Stelle und Lautstärke werden gemerkt. Auf der Startseite steht dann „Weiterhören“. Es startet nichts von selbst.",
               "Song, position and volume are kept. The home page then shows “Resume”. Nothing starts on its own.")},
        {KZ_TR("Spulschritt", "Seek step"), KZ_TR("Sprung beim Vor- und Zurückspulen", "Jump when seeking"),
         KZ_TR("So weit springt das Lied mit Links und Rechts auf dem Fortschrittsbalken.",
               "How far Left and Right jump on the progress bar.")},
        {KZ_TR("Weicher Übergang", "Crossfade"), KZ_TR("Lieder gehen ineinander über", "Songs blend into each other"),
         KZ_TR("Das Ende eines Liedes wird leiser, während das nächste schon beginnt. Gilt für die Warteschlange und den Auto-DJ, nicht für das Live-Radio und nicht, wenn du selbst weiterschaltest.",
               "The end of a song fades out while the next one starts. Works for the queue and the Auto-DJ, not for the live radio and not when you skip yourself.")},
        {KZ_TR("Radiowerbung stumm", "Mute radio ads"), KZ_TR("Ton aus, solange Werbung läuft", "No sound while ads play"),
         KZ_TR("Das Live-Radio meldet Werbung selbst. Danach ist der Ton sofort wieder da.",
               "The live radio marks its ads. The sound returns right after them.")},
        {KZ_TR("Wiedergabe stoppen", "Stop playback"), KZ_TR("Musik oder Radio ganz beenden", "End music or radio"),
         KZ_TR("Beendet das laufende Lied oder das Radio sofort.", "Ends the current song or the radio right away.")},
        {KZ_TR("Farbdesign", "Color design"), KZ_TR("Farben der ganzen App", "Colors of the whole app"),
         KZ_TR("Sechs Designs zur Auswahl. Die Änderung ist sofort auf allen Seiten zu sehen.",
               "Six designs to choose from. The change shows on all pages right away.")},
        {KZ_TR("Hintergrund-Animation", "Background animation"), KZ_TR("Bewegung hinter den Karten", "Motion behind the cards"),
         KZ_TR("Schleier zieht weiche Lichtwellen über das Bild, Nebel wabert langsam, Funken steigen auf. „Bewegung reduzieren“ schaltet alles davon ab.",
               "Veil draws soft waves of light across the screen, mist drifts slowly, sparks rise. “Reduce motion” turns all of it off.")},
        {KZ_TR("Bewegung reduzieren", "Reduce motion"), KZ_TR("Ruhige Seiten ohne Animation", "Calm pages without animation"),
         KZ_TR("Schaltet Bewegungen und Effekte ab. Hilft bei Schwindel oder wenn es dich ablenkt.",
               "Turns off motion and effects. Helps with dizziness or distraction.")},
        {KZ_TR("Sprache", "Language"), KZ_TR("Texte in der App", "Texts in the app"),
         KZ_TR("Deutsch, Englisch, Französisch, Spanisch oder Russisch. Die Änderung gilt sofort.", "German, English, French, Spanish or Russian. The change applies right away.")},
        {KZ_TR("Startbereich", "Start section"), KZ_TR("Hier öffnet sich die App", "Where the app opens"),
         KZ_TR("Dieser Bereich ist nach dem Start als Erstes offen.", "This section is open first after the start.")},
        {KZ_TR("Bild abdunkeln", "Dim the screen"), KZ_TR("Schützt den Fernseher beim Hören", "Protects the TV while listening"),
         KZ_TR("Ohne Tastendruck wird das Bild nach dieser Zeit fast schwarz, die Musik läuft weiter. Eine beliebige Taste macht es wieder hell.",
               "Without input the picture turns almost black after this time while the music plays on. Any button brings it back.")},
        {KZ_TR("Songliste neu laden", "Reload song list"), KZ_TR("Neue Titel und Songdaten holen", "Get new songs and data"),
         KZ_TR("Lädt die Liste und die Angaben zu den Songs neu. Deine Favoriten bleiben erhalten.",
               "Loads the list and song details again. Your favorites are kept.")},
        {KZ_TR("Bilder-Speicher leeren", "Clear image cache"), KZ_TR("Gespeicherte Cover entfernen", "Remove stored covers"),
         KZ_TR("Löscht nur heruntergeladene Cover. Sie kommen beim Ansehen neu aus dem Internet. Musik und Favoriten bleiben.",
               "Deletes downloaded covers only. They load again when needed. Music and favorites stay.")},
        {KZ_TR("Sicherung anlegen", "Create backup"), KZ_TR("Favoriten und Playlists sichern", "Save favorites and playlists"),
         KZ_TR("Sichert Profile, Favoriten, Playlists, deine Hörstatistik und dein Level. Mit USB-Stick auf den Stick, sonst nur auf die Konsole unter /data/JuiceBox.",
               "Saves profiles, favorites, playlists, your listening stats and your level. To a USB drive if one is plugged in, otherwise only to the console under /data/JuiceBox.")},
        {KZ_TR("Sicherung zurückholen", "Restore backup"), KZ_TR("Ersetzt Favoriten und Playlists", "Replaces favorites and playlists"),
         KZ_TR("Holt die Sicherung vom USB-Stick oder von der Konsole. Deine jetzigen Favoriten und Playlists werden dabei ersetzt. Statistik und Level ändern sich nur, wenn in der Sicherung mehr steht.",
               "Takes the backup from the USB drive or the console. Your current favorites and playlists are replaced. Stats and level only change if the backup holds more.")},
        {KZ_TR("Netzwerk-Server", "Network server"), KZ_TR("Für den Media Player der PS4", "For the PS4 Media Player"),
         KZ_TR("Zeigt das laufende Lied im Media Player der PS4 unter „JuiceBox“ an. Ungetestet und normalerweise nicht nötig.",
               "Shows the current song in the PS4 Media Player under “JuiceBox”. Untested and normally not needed.")},
        {KZ_TR("Verbindung testen", "Test connection"), KZ_TR("Musik-Server und Songdaten prüfen", "Check music server and song data"),
         KZ_TR("Fragt beide Server einmal ab und zeigt, wie schnell sie antworten.",
               "Asks both servers once and shows how fast they answer.")},
        {KZ_TR("Fehler melden", "Report a problem"), KZ_TR("Links / Rechts Art wählen, X schreiben", "Left / Right pick a type, X to write"),
         KZ_TR("Beschreib kurz, was passiert ist. Gesendet werden nur dein Text, die Art und die App-Version, kein Name und keine Musikdaten.",
               "Describe briefly what happened. Only your text, the type and the app version are sent, no name and no music data.")},
        {KZ_TR("Diagnosebericht speichern", "Save diagnostic report"), KZ_TR("Hilft bei der Fehlersuche", "Helps with troubleshooting"),
         KZ_TR("Schreibt die letzten Meldungen der App in eine Datei, am liebsten auf einen USB-Stick.",
               "Writes the latest app messages to a file, preferably on a USB drive.")},
        {KZ_TR("Nach Update suchen", "Check for update"), KZ_TR("Gibt es eine neue PS4-Version?", "Is there a new PS4 version?"),
         KZ_TR("JuiceBox sieht bei jedem Start selbst nach. Eine neue Version ist Pflicht und wird in den PKG-Ordner geladen. Installieren musst du sie selbst.",
               "JuiceBox looks at every start. A new version is required and is downloaded to the PKG folder. You install it yourself.")},
        {KZ_TR("Optionen zurücksetzen", "Reset settings"), KZ_TR("Alles auf Anfang", "Back to defaults"),
         KZ_TR("Stellt alle Optionen auf den Ausgangswert. Sprache, Favoriten, Profile und Level bleiben.",
               "Restores all settings. Language, favorites, profiles and level stay.")}};
    char text[160];
    const int group = options_group(), sel = g.settings_sel, focused = g.focus == F_SETTINGS;
    draw_header(T(S_TAB_SETTINGS), NULL);

    /* links: Gruppen */
    const float gx = UI_PAD, gw = 232, top = 146;
    ui_panel(gx, top, gw, 470);
    for (int i = 0; i < OPT_GROUPS; i++) {
        float y = top+12+i*72;
        if (i == group) ui_round_rect(gx+10, y, gw-20, 62, 10, THEME_CARD_SEL);
        ui_icon((UiIcon)icons[i], gx+24, y+20, 22, i == group ? THEME_ACCENT : THEME_TEXT_DIM);
        ui_text(groups[i][0], gx+60, y+11, 17, i == group ? THEME_TEXT : THEME_TEXT_DIM, gw-76);
        ui_text(groups[i][1], gx+60, y+34, 13, THEME_TEXT_FAINT, gw-76);
    }
    ui_key_hints(KZ_TR("L2 / R2  Gruppe", "L2 / R2  Group"), gx+24, top+434, gx+gw);

    /* Mitte: die Zeilen der Gruppe */
    const float x = gx+gw+16, w = 580;
    const int many = opt_first[group+1]-opt_first[group];
    const float pitch = many > 6 ? 67.5f : many > 5 ? 79 : 95, h = pitch-(many > 6 ? 5 : many > 5 ? 8 : 11), in_y = many > 6 ? -10 : many > 5 ? -6 : 0;
    for (int i = opt_first[group]; i < opt_first[group+1]; i++) {
        const float y = top+(i-opt_first[group])*pitch;
        const int on = i == sel, armed = opt_state.armed == i;
        char value[64];
        ui_round_rect(x, y, w, h, 12, on ? THEME_CARD_SEL : THEME_PANEL);
        if (on && focused) ui_round_outline(x, y, w, h, 12, 2, THEME_FOCUS);
        else ui_round_outline(x, y, w, h, 12, 1, THEME_DIVIDER);
        ui_text(rows[i][0], x+22, y+in_y+18, 20, THEME_TEXT, 330);
        if (armed) ui_key_hints(KZ_TR("X  Ja, ausführen   O  Abbrechen", "X  Yes, run it   O  Cancel"), x+22, y+in_y+46, x+360);
        else ui_text(rows[i][1], x+22, y+in_y+47, 15, THEME_TEXT_DIM, 330);
        options_value(i, value, sizeof(value));
        const char *label = *value ? value : armed ? KZ_TR("Bestätigen", "Confirm") :
            (opt_job.busy && i == opt_job.row) || (i == O_UPDATE && update_state() == UPDATE_BUSY) ? KZ_TR("Läuft …", "Running …") :
            i == O_UPDATE ? KZ_TR("Suchen", "Check") : i == O_BUG ? KZ_TR("Schreiben", "Write") : KZ_TR("Ausführen", "Run");
        const float vw = 176, vx = x+w-vw-20, vy = y+(h-36)/2;
        const int lit = *value && strcmp(value, KZ_TR("Aus", "Off"));
        ui_round_rect(vx, vy, vw, 36, 18, armed ? THEME_ACCENT : 0x1B161299u);
        if (!armed) ui_round_outline(vx, vy, vw, 36, 18, 1, on ? 0xFFE4BC60u : 0xFFE4BC28u);
        ui_text_centered(label, vx+vw/2, vy+9, 16, armed ? THEME_INK : lit ? THEME_ACCENT : THEME_TEXT_DIM);
        for (int side = 0; *value && on && side < 2; side++)           /* Pfeile: Links / Rechts aendert den Wert */
            ui_icon(side ? UI_ICON_RIGHT : UI_ICON_LEFT, side ? vx+vw-28 : vx+10, vy+9, 18, THEME_ACCENT);
    }

    /* rechts: Erklaerung zur gewaehlten Zeile und passende Angaben */
    const float rx = x+w+16, rw = UI_W-UI_PAD-rx, in = rx+22, iw = rw-44;
    ui_panel(rx, top, rw, 470);
    float y = options_text(rows[sel][0], in, top+20, iw, 22, THEME_TEXT)+8;
    y = options_text(rows[sel][2], in, y, iw, 16, THEME_TEXT_DIM)+12;
    if (sel == O_DESIGN) {
        for (int i = 0; i < THEME_COUNT; i++) {             /* Farbfelder, das gewaehlte mit Rahmen */
            const float sx = in+(i%3)*(iw/3), sy = y+(i/3)*62;
            ui_design_swatch(i, sx+4, sy+4, iw/3-14, 34);
            if (i == opt.design) ui_round_outline(sx, sy, iw/3-6, 42, 10, 2, THEME_FOCUS);
        }
    } else if (sel == O_MOTION && emblem_reduced_motion()) {
        options_text(KZ_TR("Gerade aus, weil „Bewegung reduzieren“ an ist.", "Off right now because “Reduce motion” is on."), in, y, iw, 15, THEME_ACCENT);
    } else if (sel == O_SLEEP && opt_state.sleep_at) {
        int left = (int)((opt_state.sleep_at-sceKernelGetProcessTime())/1000000);
        snprintf(text, sizeof(text), KZ_TR("Noch %d:%02d Minuten", "%d:%02d minutes left"), left/60, left%60);
        ui_text(text, in, y, 18, THEME_ACCENT, iw);
    } else if (sel == O_RESTORE && opt_state.armed == O_RESTORE) {
        options_text(opt_state.found, in, y, iw, 17, THEME_ACCENT);
    } else if (sel == O_RESUME && *opt_state.path) {
        ui_text(KZ_TR("Gemerkt", "Remembered"), in, y, 14, THEME_TEXT_FAINT, iw);
        ui_text(opt_state.title, in, y+20, 18, THEME_ACCENT, iw);
    } else if (sel == O_UPDATE && update_state() != UPDATE_NONE) {
        const int found = *update_version() && update_state() >= UPDATE_FOUND && update_state() != UPDATE_FAILED;
        if (found) snprintf(text, sizeof(text), KZ_TR("Version %s ist da. Du hast %s.", "Version %s is out. You have %s."), update_version(), KZ_VERSION);
        else snprintf(text, sizeof(text), "%s", update_state() == UPDATE_BUSY ? KZ_TR("GitHub wird gefragt …", "Asking GitHub …") :
                      update_state() == UPDATE_FAILED ? KZ_TR("GitHub ist gerade nicht erreichbar.", "GitHub cannot be reached right now.") :
                      KZ_TR("Du hast die neueste Version.", "You have the latest version."));
        y = options_text(text, in, y, iw, 17, THEME_ACCENT)+6;
        if (found) options_text(KZ_TR("X lädt es jetzt, sonst geschieht das beim nächsten Start.", "X downloads it now, otherwise it happens at the next start."), in, y, iw, 15, THEME_TEXT_DIM);
    } else if (sel == O_NET && ((opt_job.busy && opt_job.row == O_NET) || opt_job.ms[0])) {
        const char *const names[2] = {KZ_TR("Musik und Radio", "Music and radio"), KZ_TR("Songdaten", "Song data")};
        for (int i = 0; i < 2; i++) {
            int ms = opt_job.ms[i];
            if (ms > 0) snprintf(text, sizeof(text), "%d ms", ms);
            else snprintf(text, sizeof(text), "%s", ms ? KZ_TR("Nicht erreichbar", "Unreachable") : "…");
            ui_text(names[i], in, y+i*30, 16, THEME_TEXT_DIM, iw);
            ui_text_right(text, in+iw, y+i*30, 16, ms < 0 ? THEME_ROSE : THEME_ACCENT);
        }
    }
    /* unten: feste Angaben */
    pthread_mutex_lock(&g_cat_lock);
    int busy = g_cat_busy;
    pthread_mutex_unlock(&g_cat_lock);
    char count[32], version[24];
    snprintf(count, sizeof(count), "%d%s", g_track_count, busy ? " …" : "");
    snprintf(version, sizeof(version), "%s", KZ_VERSION);
    const char *const facts[][2] = {
        {KZ_TR("JuiceBox-Version", "JuiceBox version"), version}, {KZ_TR("Songs im Katalog", "Songs in catalog"), count},
        {KZ_TR("Musik von", "Music from"), "juicewrld.io"}, {KZ_TR("Eigene Dateien", "Local files"), download_target_dir()},
        {KZ_TR("Protokoll", "Log file"), *kz_log_path() ? kz_log_path() : T(S_APP_LOG_FAILED)}};
    ui_rect(in, top+470-158, iw, 1, THEME_DIVIDER);
    for (int i = 0; i < 5; i++) {
        float fy = top+470-146+i*27;
        ui_text(facts[i][0], in, fy, 14, THEME_TEXT_FAINT, 0);
        float left = ui_text_width(facts[i][0], 14)+12, wide = ui_text_width(facts[i][1], 14);
        if (wide > iw-left) ui_text(facts[i][1], in+left, fy, 14, THEME_TEXT_DIM, iw-left);
        else ui_text_right(facts[i][1], in+iw, fy, 14, THEME_TEXT_DIM);
    }
}
