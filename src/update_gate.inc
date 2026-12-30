/* Pflicht-Update: liegt ueber allem und nimmt alle Tasten, waehrend die App dahinter weiterlaedt. */
static void update_gate_input(int now, unsigned pressed)
{
    if (now == UPDATE_READY && (pressed & PAD_BUTTON_CROSS)) {
        remote_send("stop");
        remote_tick();
        app_quit();
    }
    if (now == UPDATE_BROKEN && (pressed & PAD_BUTTON_CROSS)) update_retry();
    else if (now == UPDATE_BROKEN && (pressed & PAD_BUTTON_CIRCLE)) update_skip();
}

static void update_gate_draw(int now, int percent)
{
    const float w = 720, h = 330, x = 640-w/2, y = 360-h/2, in = x+36, iw = w-72;
    char text[160];
    ui_rect(0, 0, UI_W, UI_H, THEME_BG);
    if (now == UPDATE_BUSY) {
        ui_text_centered(KZ_TR("Suche nach Updates …", "Checking for updates …"), 640, 345, 20, THEME_TEXT_DIM);
        return;
    }
    ui_round_rect(x, y, w, h, 18, THEME_PANEL);
    ui_round_outline(x, y, w, h, 18, 1.5f, THEME_FOCUS);
    snprintf(text, sizeof(text), KZ_TR("JuiceBox %s ist da", "JuiceBox %s is here"), update_version());
    ui_text(text, in, y+28, 30, THEME_TEXT, iw);
    float ty = y+76;
    if (now == UPDATE_LOADING) {
        ty = options_text(KZ_TR("Dieses Update ist Pflicht. Es wird gerade in den PKG-Ordner geladen.", "This update is required. It is being downloaded to the PKG folder."), in, ty, iw, 18, THEME_TEXT_DIM);
        ui_round_rect(in, ty+34, iw, 12, 6, THEME_DIVIDER);
        if (percent > 1) ui_round_rect(in, ty+34, iw*percent/100, 12, 6, THEME_ACCENT);
        snprintf(text, sizeof(text), "%d %%", percent);
        ui_text_centered(text, 640, ty+62, 20, THEME_ACCENT);
    } else if (now == UPDATE_READY) {
        ty = options_text(KZ_TR("Dieses Update ist Pflicht. Es ist geladen und geprüft.", "This update is required. It is downloaded and verified."), in, ty, iw, 18, THEME_TEXT_DIM)+14;
        ty = options_text(KZ_TR("1. JuiceBox mit X schließen", "1. Close JuiceBox with X"), in, ty, iw, 18, THEME_TEXT)+4;
        ty = options_text(KZ_TR("2. Den Package Installer öffnen", "2. Open the Package Installer"), in, ty, iw, 18, THEME_TEXT)+4;
        char file[48];
        snprintf(file, sizeof(file), UPDATE_FILE "%s.pkg", update_version());
        snprintf(text, sizeof(text), KZ_TR("3. %s installieren", "3. Install %s"), file);
        options_text(text, in, ty, iw, 18, THEME_ACCENT);
        ui_key_hints(KZ_TR("X  JuiceBox schließen", "X  Close JuiceBox"), in, y+h-42, x+w-20);
    } else {
        ty = options_text(KZ_TR("Das Update ließ sich nicht laden. Prüfe die Internetverbindung und den freien Speicher der PS4.", "The update could not be downloaded. Check the internet connection and the free space on the PS4."), in, ty, iw, 18, THEME_TEXT)+10;
        options_text(KZ_TR("Es liegt auch unter " UPDATE_PAGE, "It is also at " UPDATE_PAGE), in, ty, iw, 16, THEME_TEXT_DIM);
        ui_key_hints(KZ_TR("X  Nochmal laden   O  Diesmal ohne Update", "X  Try again   O  Skip this time"), in, y+h-42, x+w-20);
    }
}
