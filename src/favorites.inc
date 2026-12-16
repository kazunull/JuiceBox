/* Seite "Favoriten": die mit dem Herz gemerkten Titel des aktiven Profils. */
static const char *fav_titles[PROFILE_TRACK_MAX], *fav_subs[PROFILE_TRACK_MAX];
static char fav_sub_text[PROFILE_TRACK_MAX][48];

static void fav_refresh(void)
{
    unsigned owner = profile_active();
    fav_n = 0;
    for (unsigned i = 0; owner && i < profile_track_count(); i++) {
        const ProfileTrack *song = profile_track(i);
        if (song->owner != owner || song->list != 0) continue;
        fav_index[fav_n] = (int)i;
        fav_titles[fav_n] = song->title;
        const char *era = "";
        if (!strncmp(song->path, "@id:", 4)) {
            int at = vault_audio(vault_song_by_id(song->path+4));
            if (at >= 0) era = g_tracks[at].era;
        }
        snprintf(fav_sub_text[fav_n], sizeof(fav_sub_text[0]), "%s", era);
        fav_subs[fav_n] = fav_sub_text[fav_n];
        fav_n++;
    }
    if (fav_sel >= fav_n) fav_sel = fav_n ? fav_n-1 : 0;
}

static void draw_favorites_tab(void)
{
    char info[48];
    fav_refresh();
    snprintf(info, sizeof(info), KZ_TR("%d Titel", "%d tracks"), fav_n);
    draw_header(KZ_TR("Favoriten", "Favorites"), info);
    if (!fav_n) {
        ui_round_rect(CONTENT_X, 144, CONTENT_R-CONTENT_X, 210, 16, THEME_CARD);
        ui_text(profile_active() ? KZ_TR("Noch keine Favoriten", "No favorites yet")
                                 : KZ_TR("Noch kein Profil", "No profile yet"),
                CONTENT_X+32, 188, 26, THEME_TEXT, 800);
        ui_text(profile_active()
                    ? KZ_TR("Tippe beim Hören auf das Herz unten in der Leiste oder im Radio auf Merken.",
                            "Use the heart in the player bar or Save on the radio.")
                    : KZ_TR("Drücke X, um ein Profil anzulegen. Favoriten werden pro Profil gespeichert.",
                            "Press X to create a profile. Favorites are saved per profile."),
                CONTENT_X+32, 236, 17, THEME_TEXT_DIM, CONTENT_R-CONTENT_X-64);
        return;
    }
    ui_draw_tracklist(CONTENT_X, 144, CONTENT_R-CONTENT_X, LIBRARY_LIST_H+38, fav_titles, fav_subs,
                      fav_n, fav_sel, -1, &fav_scroll, g.focus == F_FAVORITES, g.visible_covers);
}

static void favorites_input(uint32_t pressed, int move, int cross, int circle)
{
    fav_refresh();
    if (circle) { g.focus = F_NAV; return; }
    if (move < 0 && fav_sel > 0) fav_sel--;
    if (move > 0 && fav_sel+1 < fav_n) fav_sel++;
    if (cross && !profile_active()) { profile_open(0); profile_edit(EDIT_PROFILE); return; }
    if (!fav_n) return;
    if (cross) {                               /* alle Favoriten als Warteschlange abspielen */
        profile_menu.list = 0;
        profile_play((unsigned)fav_index[fav_sel]);
    } else if (pressed & ORBIS_PAD_BUTTON_SQUARE) {
        int ok = profile_remove_track((unsigned)fav_index[fav_sel]);
        profile_menu.revision++;
        toast(T(ok ? S_PROFILE_REMOVED : S_PROFILE_SAVE_ERROR));
        fav_refresh();
    }
}
