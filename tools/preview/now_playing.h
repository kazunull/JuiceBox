/* Offline fixtures only. Playback and API metadata identify the existing
 * bundled cover. All text and timestamps below are invented for the test. */
static const char np_sample[]=
    "{\"data\":{\"synced\":true,\"lines\":["
    "{\"startMs\":40000,\"text\":\"Auf dem Dach stehen sieben Antennen\"},"
    "{\"startMs\":42000,\"text\":\"Die Stadt probiert ein neues Blau\"},"
    "{\"startMs\":44000,\"text\":\"[Refrain]\"},"
    "{\"startMs\":45000,\"text\":\"Die Ampel zählt die leeren Straßen\"},"
    "{\"startMs\":47000,\"text\":\"Ein Komet streift den Balkon\"},"
    "{\"startMs\":49000,\"text\":\"Wir falten Licht zu Papierfliegern\",\"words\":["
    "{\"word\":\"Wir\",\"startMs\":49000},{\"word\":\"falten\",\"startMs\":49300},"
    "{\"word\":\"Licht\",\"startMs\":49600},{\"word\":\"zu\",\"startMs\":49900},"
    "{\"word\":\"Papierfliegern\",\"startMs\":50200}]},"
    "{\"startMs\":51000,\"text\":\"Sie drehen Runden um den Turm\"},"
    "{\"startMs\":53000,\"text\":\"Und jede Kurve malt ein Fenster\"},"
    "{\"startMs\":55000,\"text\":\"Der Morgen stellt die Uhren vor\"},"
    "{\"startMs\":57000,\"text\":\"[Strophe 2]\"},"
    "{\"startMs\":58000,\"text\":\"Ich hebe einen Funken auf\"},"
    "{\"startMs\":60000,\"text\":\"Die letzte Bahn trägt eine Krone\"},"
    "{\"startMs\":62000,\"text\":\"Sie winkt uns aus der Ferne zu\"},"
    "{\"startMs\":64000,\"text\":\"Im Briefkasten schläft das Meer\"}]}}";

static void np_load_test(const ApiTrack *t,const ApiTrack *next,const char *reply)
{
    preview_now+=1200000;
    lyric_reply=reply;
    lyrics_poll(t,0,0);
    lyrics_prefetch(t,next);
    lyrics_poll(t,0,0);
}

static void np_bar_test(const ApiTrack *t,const UiTexture *art)
{
    ui_draw_footer(focus_hints(),extra_hints());
    ui_draw_miniplayer(art,t->title,t->era,S.state==PLAYER_PLAYING,S.pos,S.dur,0,0,0,mini_focus(),mini_liked());
}

static void np_frame_test(const ApiTrack *t,const UiTexture *art)
{
    np_update(t,art,t->title,S.pos);
    np_begin(&np);
    np_bar_test(t,art);
    np_draw(&np);
    draw_toast();
}

static void np_write(const char *name);

/* Herz, Playlist und Download: sichtbar ausgewaehlt, mit Meldung, auch aus dem Radio und aus dem Player. */
static void np_buttons_test(const ApiTrack *t,const UiTexture *art)
{
    int focus=g.focus, index=S.index;
    np.still=1; np.closing=0; g.toast_frames=0;
    preview_now+=600000; np_frame_test(t,art); ui_end_frame();
    np_frame_test(t,art); ui_end_frame();
    unsigned clean=engine_hash(g_bufs[g_last],1920*934*4,0);
    g.focus=F_RADIO;
    while (np.focus!=5) press(ORBIS_PAD_BUTTON_RIGHT);
    assert(mini_focus()==5 && strstr(focus_hints(),KZ_TR("Favoriten","favorites")));
    int liked=mini_liked();
    press(ORBIS_PAD_BUTTON_CROSS);
    assert(profile_active() && np.opened && mini_liked()==!liked && g.toast_frames);
    np_frame_test(t,art); np_write("liked");
    assert(clean!=engine_hash(g_bufs[g_last],1920*934*4,0));
    press(ORBIS_PAD_BUTTON_CROSS);
    assert(mini_liked()==liked);
    press(ORBIS_PAD_BUTTON_RIGHT); press(ORBIS_PAD_BUTTON_RIGHT);
    assert(mini_focus()==7);
    g.toast_frames=0; transfer.running=1;               /* laeuft schon: nur die Meldung pruefen */
    press(ORBIS_PAD_BUTTON_CROSS);
    transfer.running=0;
    assert(g.toast_frames && np.opened);
    np_frame_test(t,art); ui_end_frame();
    g.toast_frames=0;
    while (np.focus!=2) press(ORBIS_PAD_BUTTON_LEFT);
    np_frame_test(t,art); ui_end_frame();
    np_frame_test(t,art); ui_end_frame();
    assert(clean==engine_hash(g_bufs[g_last],1920*934*4,0));    /* Meldung hinterlaesst nichts */
    while (np.focus!=6) press(ORBIS_PAD_BUTTON_RIGHT);
    press(ORBIS_PAD_BUTTON_CROSS);
    assert(!np.opened && g.focus==F_PROFILE && profile_menu.adding);
    profile_open(0);
    g.focus=F_VOLUME;                                   /* Player-Reiter: unter der Lautstaerke */
    press(ORBIS_PAD_BUTTON_DOWN);
    assert(g.focus==F_MINI && mini_focus()==5);
    press(ORBIS_PAD_BUTTON_UP);
    assert(g.focus==F_VOLUME);
    g.toast_frames=0; g.focus=focus; S.index=index;
    puts("[np] Like, playlist and download with message, from radio and player OK");
}

static void np_write(const char *name)
{
    char path[128];
    snprintf(path,sizeof path,"build/preview/np_%s.bgra",name);
    ui_end_frame();
    FILE *f=fopen(path,"wb");
    assert(f && fwrite(g_bufs[g_last],4,1920*1080,f)==1920*1080);
    fclose(f);
}

static int np_cmp_ms(const void *a,const void *b)
{
    double x=*(const double *)a,y=*(const double *)b;
    return (x>y)-(x<y);
}

static void np_measure(const ApiTrack *t,const UiTexture *art)
{
    LARGE_INTEGER freq,a,b,c,d;
    QueryPerformanceFrequency(&freq);
    double total[300],overlay[300],mean=0,all=0;
    /* Prime the stock bar's changing time labels and a full active-line change. */
    for (int i=0;i<7;i++) {
        preview_now+=1000000; S.pos=47+i;
        np_frame_test(t,art);
    }
    S.pos=47.5;
    preview_now+=1000000;
    np_frame_test(t,art);
    home_allocations=0;
    for (int i=0;i<300;i++) {
        preview_now+=16667;
        S.pos+=.016667;
        QueryPerformanceCounter(&a);
        np_update(t,art,t->title,S.pos);
        np_begin(&np);
        QueryPerformanceCounter(&b);
        np_bar_test(t,art);
        QueryPerformanceCounter(&c);
        np_draw(&np);
        QueryPerformanceCounter(&d);
        total[i]=(d.QuadPart-a.QuadPart)*1000./freq.QuadPart;
        overlay[i]=total[i]-(c.QuadPart-b.QuadPart)*1000./freq.QuadPart;
        mean+=overlay[i]; all+=total[i];
        ui_end_frame();
    }
    unsigned allocs=home_allocations;
    qsort(total,300,sizeof *total,np_cmp_ms);
    qsort(overlay,300,sizeof *overlay,np_cmp_ms);
    printf("[np] 300 frames CPU incl. bar and follow, excl. present: mean %.3f ms p95 %.3f ms; "
           "overlay alone mean %.3f ms p95 %.3f ms; %u allocations; %.2f MiB new textures\n",
           all/300,total[284],mean/300,overlay[284],allocs,np_texture_bytes()/1048576.);
}

static void np_capture(const UiTexture *art)
{
    printf("[np] Existing cover source %dx%d\n",art->w,art->h);
    ApiTrack t={.title="10 Feet",.vault_id="10-feet-drfl",.era="Death Race for Love"};
    ApiTrack next={.title="Lange Reise zwischen den Häusern der Stadt und den Lichtern am Hafen",
                   .vault_id="np-wrap",.era="Studio"};
    ApiTrack missing={.title="Ohne Treffer"}, exact={.title="Nacht & Post"};
    np_test_evict("@10-feet-drfl",1); np_test_evict("@np-wrap",1);
    np_test_evict("?Ohne Treffer",1); np_test_evict("?Nacht & Post",1);
    S=(EngineStatus){.state=PLAYER_PLAYING,.pos=49.65,.dur=194,.count=g_track_count,
                     .index=music_match_title(g_tracks,g_track_count,"10 Feet",1)};
    g.playing=S.index;
    g.focus=F_EXTRAS;
    np_load_test(&t,&next,np_sample);
    assert(lyrics_overlay(&t).synced && lyric_requests==1);
    np_load_test(&t,&next,"{\"data\":{\"sections\":[{\"name\":\"Brücke\",\"lines\":["
        "{\"text\":\"Ein blauer Drachen steigt am Rand der Stadt und überquert die stillen Gärten hinter dem Bahnhof\",\"startMs\":49000},"
        "{\"text\":\"Eine Wolke hält die Leiter fest\",\"startMs\":52000}]}]}}");
    assert(lyrics_overlay(&next).count==3 && lyric_requests==2);
    np_test_evict("@10-feet-drfl",0);
    np_load_test(&t,NULL,NULL);
    assert(lyrics_overlay(&t).count==14 && lyric_requests==2);
    np_load_test(&t,&next,NULL);
    assert(lyric_requests==2);
    puts("[np] Disk and memory hits, prefetched current + next, nested sections OK");
    press(ORBIS_PAD_BUTTON_L3);
    for (int i=0;i<3;i++) press(ORBIS_PAD_BUTTON_LEFT);
    assert(g.focus==F_MINI && g.mini_sel==NP_MINI);
    last_command[0]=0;
    np_bar_test(&t,art);
    press(ORBIS_PAD_BUTTON_CROSS);
    assert(np.opened && np.focus==2 && !*last_command);
    np.still=0; /* The second pass below explicitly exercises reduced motion. */
    for (int i=0;i<24;i++) {
        char file[32];
        snprintf(file,sizeof file,"open_%02d",i);
        preview_now=np.opened+i*13044;
        np_frame_test(&t,art);
        np_write(file);
    }
    preview_now+=400000;
    np_frame_test(&t,art);
    assert(np.active==5 && np.lyrics.lines[5].words==5);
    np_write("default");
    unsigned bar=engine_hash((uint32_t *)g_bufs[g_last]+934*1920,1920*(1080-934)*4,0);
    ui_begin_frame(THEME_BG);
    np_bar_test(&t,art);
    ui_end_frame();
    assert(bar==engine_hash((uint32_t *)g_bufs[g_last]+934*1920,1920*(1080-934)*4,0));
    puts("[np] Bar + footer identical x=0..1919 y=934..1079");
    press(ORBIS_PAD_BUTTON_L3);
    assert(np.focus==NP_COVER);
    press(ORBIS_PAD_BUTTON_CROSS);
    assert(!strcmp(last_command,"toggle"));
    S.state=PLAYER_PAUSED;
    preview_now+=300000;
    np_frame_test(&t,art); np_write("paused");
    S.pos+=.02; preview_now+=700000;
    np_frame_test(&t,art);
    assert(np.position==49.65 && np.active==5);
    S.state=PLAYER_PLAYING;
    press(ORBIS_PAD_BUTTON_L3);
    for (int i=0;i<3;i++) {
        int ms=47000+i*2000;
        S.pos=(ms-500)/1000.;
        preview_now+=20000; np_frame_test(&t,art);
        int delta=-1;
        for (int k=0;k<40;k++) {
            preview_now+=16667; S.pos+=.016667;
            np_update(&t,art,t.title,S.pos);
            if (np.active==4+i) { delta=(int)lrint(S.pos*1000)-ms; break; }
        }
        printf("[np] 10 Feet synthetic clock %.3f s -> row %d at %d ms, deviation %d ms\n",
               S.pos,np.active+1,ms,delta);
        assert(delta>=0 && delta<=150);
    }
    press(ORBIS_PAD_BUTTON_DOWN); press(ORBIS_PAD_BUTTON_DOWN);
    assert(np.scroll==8 && np.manual_until);
    preview_now+=2999999; S.pos+=2.999999;
    np_frame_test(&t,art); assert(np.manual_until);
    preview_now++; np_frame_test(&t,art); assert(!np.manual_until);
    S.pos=45.01; preview_now+=10000; np_frame_test(&t,art);
    assert(np.active==3 && np.jumped);
    S.pos=49.65; preview_now+=10000; np_frame_test(&next,art); np_write("long");
    preview_now+=10000; np_frame_test(&missing,art); np_write("loading");
    search_reply="{\"data\":{\"songs\":[{\"title\":\"Ohne Treffer Zwei\",\"id\":\"near\"}]}}";
    np_load_test(&missing,NULL,NULL);
    np_frame_test(&missing,art); np_write("empty");
    assert(!np.lyrics.count && !np.lyrics.loading && search_requests==1 && lyric_requests==2);
    np_load_test(&missing,NULL,NULL);
    assert(search_requests==1);
    search_reply="{\"data\":[{\"title\":\"nacht post\",\"id\":\"sample-match\"}]}";
    np_load_test(&exact,NULL,"{\"data\":{\"lrc\":\"[00:04.25]Papierstern\\n[00:07.00]Testfenster\"}}");
    assert(search_requests==2 && strstr(lyric_url,"/songs/sample-match/lyrics"));
    assert(lyrics_overlay(&exact).synced && lyrics_overlay(&exact).lines[0].start==4250);
    ApiTrack plain={.title="Test",.vault_id="np-plain"};
    np_test_evict("@np-plain",1);
    np_load_test(&plain,NULL,"{\"data\":{\"plain\":\"[Teil A]\\nKleine Feder\\nPapiermond\"}}");
    np_frame_test(&plain,art);
    assert(!np.lyrics.synced && np.lyrics.count==3);
    press(ORBIS_PAD_BUTTON_DOWN);
    preview_now+=3100000; np_frame_test(&plain,art);
    assert(!np.manual_until && np.scroll==1);
    last_command[0]=0;
    press(ORBIS_PAD_BUTTON_CIRCLE);
    preview_now+=199999; np_finish_close(); assert(np.opened);
    preview_now++; np_finish_close();
    assert(!np.opened && !*last_command && g.focus==F_MINI && g.mini_sel==NP_MINI);
    press(ORBIS_PAD_BUTTON_CROSS); np.still=1;
    preview_now+=120000; np_frame_test(&t,art); ui_end_frame();
    unsigned still=engine_hash(g_bufs[g_last],1920*934*4,0);
    preview_now+=7100000; np_frame_test(&t,art); ui_end_frame();
    assert(still==engine_hash(g_bufs[g_last],1920*934*4,0));
    press(ORBIS_PAD_BUTTON_L3); press(ORBIS_PAD_BUTTON_LEFT); press(ORBIS_PAD_BUTTON_LEFT);
    assert(np.focus==NP_CLOSE);
    press(ORBIS_PAD_BUTTON_CROSS); preview_now+=120000; np_finish_close();
    assert(!np.opened && !*last_command && g.mini_sel==NP_MINI);
    puts("[np] Input, pause, seek, 3s follow, exact search, LRC, plain, reduced motion and both exits OK");
    press(ORBIS_PAD_BUTTON_CROSS);
    preview_now+=600000;
    if (!getenv("JB_NP_LAYOUT_ONLY")) np_measure(&t,art);
    np_buttons_test(&t,art);
}
