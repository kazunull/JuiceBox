/* Deterministic clock and fixtures exercise the production controller, chart
 * parser, disk cache, render path and existing packaged cover decoder. */
static void home_walk(void)
{
    assert(g.home_rail_count==HOME_RAIL && home.recent==HOME_NEW);
    press(ORBIS_PAD_BUTTON_L2); assert(g.home_quick==H_QUICK);
    press(ORBIS_PAD_BUTTON_RIGHT); assert(g.home_quick==H_QUICK+1);
    press(ORBIS_PAD_BUTTON_L2);
    press(ORBIS_PAD_BUTTON_CROSS); assert(g.tab==TAB_PLAYER);
    set_tab(TAB_HOME,0);
    press(ORBIS_PAD_BUTTON_R2); assert(g.home_quick==H_LIST && g.home_sel==0);
    press(ORBIS_PAD_BUTTON_RIGHT); assert(g.home_quick==H_PREVIEW);
    press(ORBIS_PAD_BUTTON_LEFT); assert(g.home_quick==H_LIST);
    press(ORBIS_PAD_BUTTON_UP); assert(g.home_quick==H_TABS);
    press(ORBIS_PAD_BUTTON_RIGHT); assert(g.home_category==VAULT_UNRELEASED);
    press(ORBIS_PAD_BUTTON_R2);
    for (int i=0;i<HOME_RAIL;i++) press(ORBIS_PAD_BUTTON_DOWN);
    assert(g.home_page==1 && g.home_sel==HOME_RAIL-1);
    for (int i=0;i<HOME_RAIL;i++) press(ORBIS_PAD_BUTTON_UP);
    assert(g.home_page==0 && g.home_sel==0);
    press(ORBIS_PAD_BUTTON_UP);
    press(ORBIS_PAD_BUTTON_LEFT);
    assert(g.home_category==VAULT_ALL);
    press(ORBIS_PAD_BUTTON_R2);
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
    press(ORBIS_PAD_BUTTON_UP); assert(g.home_quick==H_LEVEL);
    press(ORBIS_PAD_BUTTON_CROSS); assert(extras_active()==EXTRA_LEVEL);
    press(ORBIS_PAD_BUTTON_CIRCLE); assert(!extras_active());
    press(ORBIS_PAD_BUTTON_DOWN); assert(g.home_quick==H_PLAY);
    press(ORBIS_PAD_BUTTON_RIGHT); assert(g.home_quick==H_LIBRARY);
    press(ORBIS_PAD_BUTTON_RIGHT); assert(g.home_quick==H_COVER);
    press(ORBIS_PAD_BUTTON_DOWN); assert(g.home_quick==H_QUICK);
    press(ORBIS_PAD_BUTTON_DOWN); assert(g.home_quick==H_RECENT);
    for (int i=0;i<HOME_NEW;i++) press(ORBIS_PAD_BUTTON_RIGHT);
    assert(g.home_quick==H_CHART);
    for (int i=0;i<HOME_TOP;i++) press(ORBIS_PAD_BUTTON_DOWN);
    assert(g.home_quick==H_ALL);
    press(ORBIS_PAD_BUTTON_DOWN); assert(g.home_quick==H_TABS);
    press(ORBIS_PAD_BUTTON_DOWN); assert(g.home_quick==H_LIST);
    press(ORBIS_PAD_BUTTON_RIGHT); assert(g.home_quick==H_PREVIEW);
    press(ORBIS_PAD_BUTTON_CIRCLE); assert(g.focus==F_NAV);
    press(ORBIS_PAD_BUTTON_RIGHT); assert(g.focus==F_HOME);
    S.state=PLAYER_PAUSED;
    g.home_quick=H_LEVEL;
    press(ORBIS_PAD_BUTTON_LEFT); assert(g.home_quick==H_RESUME);
    press(ORBIS_PAD_BUTTON_CROSS); assert(!strcmp(last_command,"toggle"));
    S.state=PLAYER_PLAYING;
    g.home_quick=H_QUICK;
    home_update();
    puts("[home] Focus walk, level, resume, back to sidebar OK");
}

static void home_frame(const UiTexture *current, const char *const *tabs)
{
    ambient_for_screen();
    ui_begin_frame(THEME_BG);
    ui_draw_shell(TAB_HOME,0,tabs,TAB_DISCOVER,g.home_all_total);
    ui_draw_profile_icon(0,profile_active()!=0);
    draw_home_tab();
    ui_home_footer(focus_hints(),extra_hints());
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
    assert(fwrite(g_bufs[g_last],4,1920*1080,f)==1920*1080);
    fclose(f);
}

static void home_capture(const UiTexture *current,const char *const *tabs)
{
    preview_now=sceKernelGetProcessTime()+1000000ULL;
    ++home.visit;
    uint64_t start=preview_now;
    home_shot(current,tabs,H_QUICK,"home_default",1);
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
    preview_now+=1000000;
    home.now=preview_now;
    ui_begin_frame(THEME_BG); ui_home(&home); ui_end_frame();
    unsigned still_hash=engine_hash(g_bufs[g_last],1920*1080*4,0);
    preview_now+=12340000;
    home.now=preview_now;
    ui_begin_frame(THEME_BG); ui_home(&home); ui_end_frame();
    assert(still_hash==engine_hash(g_bufs[g_last],1920*1080*4,0));
    puts("[home] Reduced-motion frames identical over 12.34s");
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
               n,right,gap,home_rail_bottom(),934-home_rail_bottom(),1035-home_rail_bottom());
        assert(n<=8 && n>0 && right<=1686 && gap>0 && 1035-home_rail_bottom()>=24);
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
