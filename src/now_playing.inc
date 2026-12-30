/* Modal input belongs to F_MINI. The tab and its return_focus stay intact. */
static NowPlaying np;

static void np_open(void)
{
    np=(NowPlaying){.opened=sceKernelGetProcessTime(),.focus=2,
                    .still=emblem_reduced_motion(),.active=-1,.anchor=-1};
    g.mini_sel=2;
}

static void np_input(int dx,int dy,int cross,int back,uint32_t pressed)
{
    if (np.closing) return;
    uint64_t now=sceKernelGetProcessTime();
    if (back || (cross && np.focus==NP_CLOSE)) { np.closing=now; return; }
    if (dy && np.lyrics.count) {
        if (!np.manual_until && np.lyrics.synced) np.scroll=np.anchor<0 ? 0 : np.anchor;
        np.scroll+=dy;
        if (np.scroll<0) np.scroll=0;
        if (np.scroll>=np.lyrics.count) np.scroll=np.lyrics.count-1;
        np.manual_until=now+3000000;
    }
    if (pressed & PAD_BUTTON_L3) np.focus=np.focus==NP_COVER ? 2 : NP_COVER;
    if (dx) {
        static const int order[]={NP_CLOSE,NP_HEART,NP_COVER,0,1,2,3,4,5,6,7,8};
        int n=(int)(sizeof order/sizeof *order);
        for (int i=0;i<n;i++) if (np.focus==order[i]) {
            np.focus=order[(i+dx+n)%n];
            break;
        }
    }
    g.mini_sel=np.focus<=8 ? np.focus : -1;
    if (!cross) return;
    if (np.focus==NP_COVER || np.focus==2) {
        if (ST->state!=PLAYER_STOPPED) remote_send("toggle");
    } else if (np.focus==NP_HEART || np.focus==5 || np.focus==6) {
        mini_save(np.focus==6);
        if (g.focus==F_PROFILE) { np.opened=0; g.mini_sel=NP_MINI; }
    } else if (np.focus==7) mini_download();
    else if (np.focus==8) { np.opened=0; open_queue(); }
    else if (np.focus==1) play_prev();
    else if (np.focus==3) play_next();
    else if (np.focus==0 || np.focus==4) control_activate(np.focus ? 4 : 3);
}

static const ApiTrack *np_next(void)
{
    if (!now_playing_track() || ST->repeat || ST->count<2) return NULL;
    int i=(ST->index+1)%ST->count;
    if (profile_queue_count) return i<profile_queue_count ? &profile_queue[i] : NULL;
    if (g.local_queue) return i<g.saved_count ? &g.saved[i] : NULL;
    return i<g_track_count ? &g_tracks[i] : NULL;
}

static void np_update(const ApiTrack *t,const UiTexture *art,const char *title,double position)
{
    static char last_id[120],last_category[80];
    uint64_t now=sceKernelGetProcessTime();
    NpLyrics lyrics=lyrics_overlay(t);
    int changed=!np.now || lyrics.serial!=np.lyrics.serial;
    int seek=!changed && (position<np.position-.04 ||
             position>np.position+(now-np.now)/1000000.0+.20);
    np.now=now;
    np.jumped=changed || seek;
    np.paused=ST->state==PLAYER_PAUSED;
    np.radio=ST->radio;
    np.toast=g.toast_frames>0;
    np.cover=art;
    np.cover_id=g.playing_cover_id;
    np.title=title;
    np.liked=mini_liked();
    np.lyrics=lyrics;
    if (!np.paused || np.jumped) np.position=position;
    if (np.jumped) np.manual_until=np.scroll=0;
    if (np.manual_until && now>=np.manual_until) np.manual_until=0;
    np.anchor=np.active=-1;
    if (lyrics.synced)
        np.active=lyrics_at(lyrics.lines,lyrics.count,np.position,&np.anchor);
    const char *artist=ST->radio ? g_radio.artist : t ? "Juice WRLD" : "";
    const char *category=ST->radio ? "999 FM" : t ? t->era : "";
    if (t && *t->vault_id && !ST->radio) {
        static Lang last_lang;
        if (strcmp(last_id,t->vault_id) || last_lang!=i18n_lang()) {
            last_lang=i18n_lang();
            strcpy(last_id,t->vault_id);
            const VaultSong *s=vault_song_by_id(last_id);
            const char *names[]={"",KZ_TR("Unveröffentlicht", "Unreleased"),"Stems","Sessions",KZ_TR("Veröffentlicht", "Released"),"Remasters",KZ_TR("Sonstiges", "Miscellaneous")};
            *last_category=0;
            for (int i=1;s && i<VAULT_CATEGORIES;i++) if (s->categories & (1u<<i)) {
                snprintf(last_category,sizeof last_category,"%s",names[i]);
                break;
            }
        }
        if (*last_category) category=last_category;
    } else if (t && !ST->radio) {
        const char *sep=strstr(title," - ");
        if (sep && sep!=title) {
            snprintf(np.subtitle,sizeof np.subtitle,"%.*s%s%s",(int)(sep-title),title,
                     *category ? " · " : "",category);
            np.title=sep+3;
            return;
        }
        if (g.local_queue) artist="";
    }
    snprintf(np.subtitle,sizeof np.subtitle,"%s%s%s",artist,*artist && *category ? " · " : "",category);
}

static void np_finish_close(void)
{
    if (!np.closing || sceKernelGetProcessTime()-np.closing<(np.still ? 120000 : 200000)) return;
    np=(NowPlaying){0};
    if (g.focus != F_RADIO) { g.focus=F_MINI; g.mini_sel=NP_MINI; }
}

static void draw_toast(void)
{
    if (g.toast_frames <= 0) return;
    float w = ui_text_width(g.toast, FONT_SMALL) + 40;
    float tx = UI_W - UI_PAD - w, ty = UI_H - UI_FOOTER_H - MINI_H - (np.opened ? 42 : 51);
    ui_round_rect(tx, ty, w, 40, 12, 0x2A221BF2u);
    ui_round_outline(tx, ty, w, 40, 12, 1, 0xFFE4BC60u);
    if (!np.opened) ui_glow(tx + 10, ty + 20, 24, (THEME_GLOW & 0xFFFFFF00u) | 0x50);   /* ragt sonst in die Lyrics */
    ui_text(g.toast, tx + 20, ty + 10, FONT_SMALL, THEME_TEXT, 0);
}
