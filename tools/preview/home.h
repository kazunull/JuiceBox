/* Deterministic clock and fixtures exercise the production controller, chart
 * parser, disk cache, render path and existing packaged cover decoder. */
static void home_walk(void)
{
    assert(g.home_rail_count==HOME_RAIL && home.recent==HOME_NEW);
    press(PAD_BUTTON_L2); assert(g.home_quick==H_QUICK);
    press(PAD_BUTTON_RIGHT); assert(g.home_quick==H_QUICK+1);
    press(PAD_BUTTON_CROSS); assert(grid_active());
    press(PAD_BUTTON_CIRCLE); assert(!grid_active() && g.tab==TAB_HOME);
    press(PAD_BUTTON_R2); assert(g.home_quick==H_LIST && g.home_sel==0);
    press(PAD_BUTTON_RIGHT); assert(g.home_quick==H_PREVIEW);
    press(PAD_BUTTON_LEFT); assert(g.home_quick==H_LIST);
    press(PAD_BUTTON_UP); assert(g.home_quick==H_TABS);
    press(PAD_BUTTON_RIGHT); assert(g.home_category==VAULT_UNRELEASED);
    press(PAD_BUTTON_R2);
    for (int i=0;i<HOME_RAIL;i++) press(PAD_BUTTON_DOWN);
    assert(g.home_page==1 && g.home_sel==HOME_RAIL-1);
    for (int i=0;i<HOME_RAIL;i++) press(PAD_BUTTON_UP);
    assert(g.home_page==0 && g.home_sel==0);
    press(PAD_BUTTON_UP);
    press(PAD_BUTTON_LEFT);
    assert(g.home_category==VAULT_ALL);
    press(PAD_BUTTON_R2);
}

/* Karte auf der Startseite: wechseln, neueste Nachricht, roter Punkt, Sprung ins Radio, Neustart. */
static void home_chat_poll(const char *page)
{
    mock_reply=page;
    test_elapsed+=15100000;
    chat_follow(); chat_follow();
}

static void check_home_chat(void)
{
    static const char next[]="{\"messages\":[{\"id\":14,\"name\":\"Wave\",\"level\":5,\"stamp\":1700000014,\"text\":\"alt\"},"
        "{\"id\":15,\"name\":\"Nova\",\"level\":7,\"stamp\":1700000015,\"text\":\"kurz :world:\"},"
        "{\"id\":16,\"name\":\"Skyline\",\"level\":10,\"stamp\":1700000016,\"text\":\"10 Feet ist einfach zeitlos, den höre ich seit Tagen rauf und runter und noch viel länger :heartbreak:\"}]}";
    char token[65]; memset(token,'b',64); token[64]=0;
    remove(SEEN); remove(ACCOUNT); remove(SERVER);
    memset(&latest,0,sizeof(latest)); latest.stored=-2; opt.card=home.chat=0; mock_status=200;
    chat_follow();
    assert(!chat_card_joined() && !chat_card_news());
    FILE *f=fopen(SERVER,"wb"); assert(f); fputs("https://chat.example",f); fclose(f);
    assert(write_account("https://chat.example",token));
    set_tab(TAB_RADIO,0); chat_follow(); assert(chat_card_joined() && !chat_card_news());   /* noch keine Antwort: kein Punkt */
    chat_poll_test("{\"messages\":[]}"); assert(!latest.seen);
    chat_poll_test(next); assert(chat_card_news() && latest.unread==3);       /* leer begonnen: die erste ist neu */
    latest.seen=latest.shown=-1; latest.stored=-1;
    chat_poll_test(mock_page);
    assert(chat.count==4 && latest.seen==14 && !chat_card_news());        /* erster Start: nichts gilt als neu */
    fm.menu=FM_MENU_BLOCK;
    set_tab(TAB_HOME,0); chat_follow(); assert(!fm.menu); /* gelesen steht in der Datei */
    f=fopen(SEEN,"rb"); assert(f); long long id=0; assert(fscanf(f,"%lld",&id)==1 && id==14); fclose(f);
    home_chat_poll(mock_page); assert(!chat_card_news());
    home_chat_poll(next);
    assert(chat_card_joined() && chat_card_news() && latest.unread==2 && latest.seen==14);
    size_t n=strlen(latest.line.text);                   /* gekuerzt, eine Zeile, kein zerteiltes Zeichen */
    assert(n<strlen(chat.rows[2].text) && !strcmp(latest.line.text+n-4," …") && ui_text_width(latest.line.text,CARD_TEXT_PX)<=CARD_TEXT_W);
    int calls=calls_chat; test_elapsed+=5100000; chat_follow(); assert(calls_chat==calls);   /* Karte zu: selten */
    g.focus=F_HOME; g.home_quick=H_QUICK; *last_command=0;
    press(PAD_BUTTON_SQUARE); assert(!opt.card && *last_command);         /* nicht ausgewaehlt: Viereck bleibt „voriges Lied“ */
    g.home_quick=H_COVER; g.cat_error=-1;                /* wechselt auch ohne Katalog */
    press(PAD_BUTTON_SQUARE); assert(g.cat_error==-1); g.cat_error=0;
    assert(opt.card && g.home_quick==H_LEVEL);
    opt=opt_default; options_load(); assert(opt.card);   /* Ansicht ueberlebt den Neustart */
    press(PAD_BUTTON_RIGHT); assert(g.home_quick==H_LEVEL);   /* kein verdecktes Cover */
    press(PAD_BUTTON_DOWN); assert(g.home_quick==H_QUICK+2);
    press(PAD_BUTTON_UP); assert(g.home_quick==H_LEVEL);
    test_elapsed+=5100000; chat_follow(); chat_follow(); assert(calls_chat>calls);
    chat_card_draw(669,174,568); assert(!chat_card_news() && latest.unread==2);
    app_outdated=1; latest.shown=14; assert(!chat_card_news()); app_outdated=0; latest.shown=16;
    mock_status=503; home_chat_poll("{}"); assert(latest.line.id==16); mock_status=200;
    f=fopen(OPTIONS_FILE,"wb"); assert(f); fputs("3 1 1 1 0 0 0 1 2\n",f); fclose(f);        /* Datei der vorigen Fassung */
    opt=opt_default; opt.card=1; options_load(); assert(!opt.card && opt.fade==2);
    home.chat=opt.card=1; options_save();
    press(PAD_BUTTON_CROSS); assert(g.tab==TAB_RADIO && g.focus==F_RADIO && fm.focus==RF_CHAT);
    chat_follow(); chat_poll_test(next);
    chat.anchor=15; chat_mark_read(); assert(latest.seen==14 && latest.unread==2);   /* zurueckgeblaettert */
    chat.anchor=0; chat_mark_read(); assert(latest.seen==16 && latest.stored==16 && !latest.unread);
    latest.full=1; latest.seen=1; latest_update(); chat_leave(); chat_mark_read(); assert(latest.more && latest.unread==3); latest.full=0;   /* Plus bleibt beim Wechsel */
    chat_enter(); chat_poll_test(next); chat_mark_read(); assert(!latest.more);
    chat.selecting=1; chat.selected=2; chat_panel_input(PAD_BUTTON_TRIANGLE,0);
    assert(latest.line.id==15); chat.mute_count=0; chat_panel_input(PAD_BUTTON_CIRCLE,0);
    set_tab(TAB_HOME,0); chat_follow();
    home_chat_poll("{\"messages\":[]}"); assert(!latest.line.id && !chat_card_news());
    chat_leave(); memset(&latest,0,sizeof(latest)); latest.stored=-2; chat_enter(); assert(latest.seen==16);
    puts("[home] Chat card switch, latest line, news dot, jump and storage OK");
    /* JB_CARD: 1 Punkt auf Willkommen, 2 Chat, 3 ohne Konto, 4 Willkommen mit Weiterhoeren */
    int shot=getenv("JB_CARD") ? atoi(getenv("JB_CARD")) : 0;
    home.chat=opt.card=shot==2 || shot==3;
    latest.seen=latest.shown=14;
    if (shot==1 || shot==2) home_chat_poll(next);
    if (shot==3) { remove(ACCOUNT); chat_leave(); chat_enter(); }
    if (!shot) { remove(ACCOUNT); remove(SERVER); chat_leave(); chat_enter(); options_save(); }
    remove(SEEN);
    g.focus=F_HOME; g.home_quick=shot ? H_LEVEL : H_PLAY;
}

static void home_fixture(void)
{
    const char *daily="build/preview/home-daily.json", *charts="build/preview/home-charts.json";
    remove(daily);
    remove(charts);
    mock_feed=1;
    test_elapsed+=1900000000ULL;
    charts_enter(); charts_poll();
    assert(feed_calls==2 && charts_home(-1) && charts_home(2));
    test_elapsed+=1900000000ULL;
    charts_enter(); charts_poll();
    assert(feed_calls==2 && charts_home(-1) && charts_home(2));
    FILE *f=fopen(daily,"wb"); assert(f);
    fputs("JB1 1 4\njunk",f); fclose(f);
    test_elapsed+=1900000000ULL;
    charts_enter(); charts_poll();
    assert(feed_calls==3 && charts_home(-1));
    puts("[home] Cache hit and independent expired daily refresh OK");
    g.focus=F_HOME;
    g.home_quick=H_PLAY;
    g.home_sel=0;
    xp=17000;
    S=(EngineStatus){.state=PLAYER_PLAYING,.pos=49,.dur=194,.count=g_track_count,
                     .index=music_match_title(g_tracks,g_track_count,"10 Feet",1)};
    sync_playing();
    home_update();
    ui_begin_frame(THEME_BG);
    level_bar(700,36,516,1);
    assert(!strcmp(home.xp,reward_xp) && level_current()==21);
    press(PAD_BUTTON_RIGHT); assert(g.home_quick==H_LIBRARY);
    press(PAD_BUTTON_RIGHT); assert(g.home_quick==H_LEVEL);
    press(PAD_BUTTON_CROSS); assert(extras_active()==EXTRA_LEVEL);
    press(PAD_BUTTON_CIRCLE); assert(!extras_active());
    press(PAD_BUTTON_RIGHT); assert(g.home_quick==H_COVER);
    press(PAD_BUTTON_UP); assert(g.focus==F_NAV && g.nav==0);
    press(PAD_BUTTON_UP); assert(g.focus==F_PROFILE_ICON);
    g.head=0;
    press(PAD_BUTTON_RIGHT); assert(g.head==1);
    press(PAD_BUTTON_LEFT); assert(!g.head);
    press(PAD_BUTTON_DOWN); assert(g.focus==F_NAV);
    for (int i=1;i<=NAV_COUNT;i++) {
        press(PAD_BUTTON_RIGHT);
        assert(g.focus==F_NAV && g.nav==i%NAV_COUNT && g.tab==k_nav[i%NAV_COUNT].tab);
        press(PAD_BUTTON_DOWN); assert(g.focus==default_focus(g.tab));
        if (g.tab==TAB_HOME) g.home_quick=H_PLAY;
        for (int k=0;k<2000 && g.focus!=F_NAV;k++) { if (tracker_loading()) { tracker_poll(); Sleep(1); } press(PAD_BUTTON_UP); }
        assert(g.focus==F_NAV);
    }
    press(PAD_BUTTON_DOWN); assert(g.focus==F_HOME);
    g.home_quick=H_COVER;
    press(PAD_BUTTON_DOWN); assert(g.home_quick==H_CHART);
    for (int i=0;i<HOME_TOP;i++) press(PAD_BUTTON_DOWN);
    assert(g.home_quick==H_ALL);
    press(PAD_BUTTON_LEFT); assert(g.home_quick==H_CHART-1);
    for (int i=1;i<HOME_NEW;i++) press(PAD_BUTTON_LEFT);
    assert(g.home_quick==H_RECENT);
    press(PAD_BUTTON_UP); assert(g.home_quick==H_QUICK);
    press(PAD_BUTTON_DOWN); assert(g.home_quick==H_RECENT);
    press(PAD_BUTTON_DOWN); assert(g.home_quick==H_TABS);
    press(PAD_BUTTON_DOWN); assert(g.home_quick==H_LIST);
    press(PAD_BUTTON_RIGHT); assert(g.home_quick==H_PREVIEW);
    press(PAD_BUTTON_CIRCLE); assert(g.focus==F_NAV);
    press(PAD_BUTTON_CROSS); assert(g.focus==F_HOME);
    S.state=PLAYER_PAUSED;
    home_update();
    g.home_quick=H_LEVEL;
    press(PAD_BUTTON_DOWN); assert(g.home_quick==H_RESUME);
    press(PAD_BUTTON_CROSS); assert(!strcmp(last_command,"toggle"));
    press(PAD_BUTTON_L3); assert(g.focus==F_MINI);
    press(PAD_BUTTON_DOWN); assert(g.mini_sel==NP_SEEK);
    press(PAD_BUTTON_RIGHT); assert(!strncmp(last_command,"seek",4));
    press(PAD_BUTTON_UP); assert(g.focus==F_MINI && g.mini_sel==2);
    press(PAD_BUTTON_UP); assert(g.focus==F_HOME);
    S.state=PLAYER_PLAYING;
    g.home_quick=H_QUICK;
    home_update();
    puts("[home] Focus walk, level, resume, header, ten sections and seek bar OK");
    check_home_chat();
}

static void home_frame(const UiTexture *current, const char *const *tabs)
{
    ambient_for_screen();
    ui_begin_frame(THEME_BG);
    draw_shell();
    draw_home_tab();
    ui_draw_footer(focus_hints(),extra_hints());
    ui_draw_miniplayer(current,"10 Feet","Juice WRLD · Death Race for Love",
                       S.state==PLAYER_PLAYING,49,194,0,0,0,-1,0);
}

static void home_shot(const UiTexture *current,const char *const *tabs,int focus,const char *name,int settle)
{
    g.home_quick=focus;
    if (settle) {
        home_frame(current,tabs);
        preview_now+=500000;
    }
    home_frame(current,tabs);
    ui_end_frame();
    char path[128];
    snprintf(path,sizeof path,"build/preview/%s.bgra",name);
    FILE *f=fopen(path,"wb"); assert(f);
    assert(fwrite(preview_frame,4,1920*1080,f)==1920*1080);
    fclose(f);
}

/* Das Original ersetzt die Miniatur, danach nie umgekehrt. JB_COVER=Bilddatei. */
static void home_sharp_cover(void)
{
    UiTexture *slot=&g.visible_covers[HS_HERO], sharp={0}, thumb={0}, none={0};
    const char *key=home.songs[HS_HERO] ? home.songs[HS_HERO]->cover_key : NULL;
    char file[600];
    if (!getenv("JB_COVER") || !key) return;
    assert(cover_has_bundled(key) && slot->w>0 && slot->w<=200);
    assert(load_cover_sharp(key,file,sizeof file,&sharp) && sharp.w>slot->w && sharp.w<=512 && sharp.h<=512);
    int side=sharp.w;
    printf("[home] sharp cover %dx%d instead of %d\n",side,sharp.h,slot->w);
    cover_take(slot,&sharp);
    assert(slot->w==side && !sharp.px && bundled_texture(key,&thumb));
    cover_take(slot,&thumb);
    cover_take(slot,&none);
    assert(slot->w==side && !thumb.px);
}

static void home_capture(const UiTexture *current,const char *const *tabs)
{
    preview_now=sceKernelGetProcessTime()+1000000ULL;
    ++home.visit;
    uint64_t start=preview_now;
    home_sharp_cover();
    if (getenv("JB_CARD")) home.listeners=5;
    home_shot(current,tabs,getenv("JB_CARD") ? H_LEVEL : H_QUICK,"home_default",1);
    home_shot(current,tabs,H_COVER,"home_hero",1);
    home_shot(current,tabs,H_RECENT+1,"home_rail",1);
    home_shot(current,tabs,H_CHART,"home_charts",1);
    g.home_sel=3;
    home_shot(current,tabs,H_LIST,"home_library",1);
    g.home_quick=H_LIBRARY;
    home_frame(current,tabs);
    preview_now+=500000;
    home_frame(current,tabs);
    for (int i=0;i<24;i++) {
        char file[48];
        snprintf(file,sizeof file,"home_motion_%02d",i);
        preview_now=start+6000000ULL+i*26087;
        home_shot(current,tabs,H_COVER,file,0);
    }
    /* With motion reduced, advancing the clock cannot move a settled frame. */
    home.still=1;
    emblem_set_reduced_motion(1); options_look(); assert(!ui_motion());
    preview_now+=1000000;
    home.now=preview_now;
    ui_begin_frame(THEME_BG); ui_home(&home); ui_end_frame();
    unsigned still_hash=engine_hash(preview_frame,1920*1080*4,0);
    preview_now+=12340000;
    home.now=preview_now;
    ui_begin_frame(THEME_BG); ui_home(&home); ui_end_frame();
    assert(still_hash==engine_hash(preview_frame,1920*1080*4,0));
    puts("[home] Reduced-motion frames identical over 12.34s");
    emblem_set_reduced_motion(0); options_look();
    if (!getenv("JB_HOME_LAYOUT_ONLY")) {
        LARGE_INTEGER freq,before,after;
        QueryPerformanceFrequency(&freq);
        double times[300];
        /* Warm every changing row, cover, glyph and input label. */
        for (int i=-60;i<300;i++) {
            preview_now+=16667;
            int k=(i+60)%60;
            g.home_quick=k<15 ? H_COVER : k<30 ? H_TABS : k<45 ? H_LIST : H_RECENT;
            g.home_sel=(i+60)/5%6;
            if (!i) home_allocations=0;
            QueryPerformanceCounter(&before);
            home_frame(current,tabs);
            QueryPerformanceCounter(&after);
            if (i>=0) times[i]=(after.QuadPart-before.QuadPart)*1000.0/freq.QuadPart;
        }
        unsigned allocs=home_allocations;
        for (int i=1;i<300;i++) {
            int j=i; double v=times[j];
            while (j>0 && times[j-1]>v) { times[j]=times[j-1]; j--; }
            times[j]=v;
        }
        size_t bytes=home_texture_bytes();
        for (int i=0;i<HS_COUNT;i++) bytes+=4ull*g.visible_covers[i].w*g.visible_covers[i].h;
        int right,gap,n=home_hint_bounds(&right,&gap);
        printf("[home] Full CPU render incl. scroll p95=%.3f ms, 300 frames, %u allocations, textures %.2f MiB, XP %s\n",
               times[284],allocs,bytes/1048576.,home.xp);
        printf("[home] %d hints right=%d gap=%d credit reserved from 1686, rail bottom=%d, player gap=%d, footer gap=%d\n",
               n,right,gap,home_rail_bottom(),936-home_rail_bottom(),1035-home_rail_bottom());
        assert(n<=9 && n>0 && right<=1686 && gap>0 && 1035-home_rail_bottom()>=24);
    }
    mock_feed=2;
    remove("build/preview/home-daily.json");
    preview_now+=1900000000ULL;
    charts_enter(); charts_poll();
    home_update();
    assert(!charts_home(-1) && home_feature_last && !strcmp(home.title,"10 Feet"));
    ui_texture_free(&g.visible_covers[HS_HERO]);
    bundled_texture(home.songs[HS_HERO]->cover_key,&g.visible_covers[HS_HERO]);
    S.state=PLAYER_PAUSED;
    home_shot(current,tabs,H_PLAY,"home_fallback",1);
    home_last=(ApiTrack){0}; home_last_id++;
    S.state=PLAYER_STOPPED;
    home_update();
    assert(home.songs[HS_HERO]==home.songs[HS_CHART]);
    remove("build/preview/home-charts.json");
    mock_feed=0;
    preview_now+=1900000000ULL;
    charts_enter(); charts_poll();
    home_update(); assert(home.branded && !home.charts);
    puts("[home] Daily -> last played -> charts -> branding OK");
}
