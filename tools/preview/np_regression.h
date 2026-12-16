/* Capture the actual library tab (distinct from the Home library rail)
 * and a fixed animation phase of the 999 menu, before and after the patch. */
static void np_regression(const UiTexture *art, const char *const *tabs)
{
    for (int i=0; i<2; ++i) {
        set_tab(i ? TAB_EXTRAS : TAB_LIBRARY, 0);
        preview_now=12000000000ULL;
        menu_opened=preview_now-2000000;
        ambient_for_screen();
        ui_begin_frame(THEME_BG);
        ui_draw_shell(g.tab,0,tabs,TAB_DISCOVER,g.home_all_total);
        ui_draw_profile_icon(0,profile_active()!=0);
        if (i) extras_draw(1);
        else {
            char count[64];
            snprintf(count,sizeof count,"%d / %d",g.sel+1,g_track_count);
            draw_header(T(S_TAB_LIBRARY),count);
            ui_draw_tracklist(CONTENT_X,182,CONTENT_R-CONTENT_X,LIBRARY_LIST_H,
                g_titles,g_eras,g_track_count,g.sel,g.playing,&g.scroll_library,1,g.visible_covers);
        }
        ui_draw_footer(focus_hints(),extra_hints());
        ui_draw_miniplayer(art,"10 Feet","Juice WRLD",1,49,194,0,0,0,-1,0);
        ui_end_frame();
        FILE *f=fopen(i ? "build/preview/np_999.bgra" : "build/preview/np_library.bgra","wb");
        assert(f && fwrite(g_bufs[g_last],4,1920*1080,f)==1920*1080);
        fclose(f);
    }
}
