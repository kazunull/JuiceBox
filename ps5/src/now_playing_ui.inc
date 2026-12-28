/* Included in ui.c to share its backbuffer, fonts, mask and pixel primitives. */
enum { NP_BOTTOM=936, NP_TOP=88, NP_BASE=870 };
#define NP_GREEN (THEME_ACCENT >> 8)
static float np_unit(float x) { return x<0 ? 0 : x>1 ? 1 : x; }
static float np_ease(float x) { x=1-np_unit(x); return 1-x*x*x; }
#include "now_playing_type.inc"
#include "now_playing_art.inc"

static struct {
    uint64_t opened, moved, changed, last_tick;
    unsigned serial, art_id;
    const uint32_t *pixels;
    int paused, focus, liked, old, active, dx, dy, settled, manual, still, instant, loading, toast;
    int last_fill[2], last_row, last_opacity, last_offset, last_manual, last_anchor;
    float start, target, offset;
    char title[384], meta[320];
} np_ui;

void np_begin(const NowPlaying *v)
{
    s_frame++;
    if (v->opened!=np_ui.opened) {
        memcpy(np_under,s_back,sizeof np_under);
        memset(&np_ui,0,sizeof np_ui);
        np_ui.opened=v->opened;
        np_ui.paused=np_ui.active=np_ui.old=-1;
    }
}

static void np_chrome(const NowPlaying *v,float alpha,float text,int rise)
{
    unsigned a=(unsigned)(255*alpha);
    np_print(&np_brow,24,35,0,1,0xffffff,(unsigned)(142*alpha),0,0);
    np_print(&np_brand,24,56,0,1,NP_GREEN,a,0,0);
    int hover=v->focus==NP_CLOSE;
    ui_circle(1868/1.5f,32,14,0xffffff00u|(unsigned)(20*alpha));
    if (hover) round_outline(1846/1.5f,26/1.5f,44/1.5f,44/1.5f,14,1.5f,(NP_GREEN<<8)|a);
    uint32_t c=0xffffff00u|(unsigned)((hover ? 255 : 182)*alpha);
    fill_px(1862,41,1876,43,c);
    fill_px(1874,41,1876,55,c);
    for (int j=0;j<14;j++) fill_px(1873-j,42+j,1876-j,43+j,c);
    a=(unsigned)(255*text);
    int y=642+rise;
    np_print(&np_title,414,y,0,1,0xffffff,a,0,0);
    if (np_title.split) np_print(&np_title,414,y+37,1,1,0xffffff,a,0,0);
    np_print(&np_meta,414,y+32+(np_title.split ? 37 : 0),0,1,0xffffff,(unsigned)(171*text),0,0);
    if (v->focus==NP_HEART) round_outline(795/1.5f,(y-28)/1.5f,24,24,12,1.5f,(NP_GREEN<<8)|a);
    /* Same implicit heart as the mini-player, at 20 device pixels. */
    for (int j=-11;j<=11;j++) for (int i=-11;i<=11;i++) {
        int hits=0;
        for (int b=0;b<3;b++) for (int u=0;u<3;u++) {
            float x=(i+u/3.f)*.124f,h=.14f-(j+b/3.f)*.124f;
            float p=x*x+h*h-1,q=p+.40f,k=x*x*h*h*h;
            hits+=p*p*p<=k && (v->liked || q*q*q>k*.77f);
        }
        uint32_t *d=s_back+(y-10+j)*SCREEN_W+813+i;
        *d=blend(*d,0xffffff,hits*a/(v->liked ? 9 : 13));
    }
}

static void np_blank(int loading,float alpha)
{
    if (loading) {
        for (int i=0;i<6;i++) {
            int w=i%2 ? 420 : 546, y=210+i*82;
            fill_round_px(958,y,958+w,y+24,6,0xffffff00u|(unsigned)(20*alpha));
            round_outline(958/1.5f,y/1.5f,w/1.5f,16,4,2.f/3,0x2A221B00u|(unsigned)(255*alpha));
        }
    } else {
        for (int i=0;i<4;i++) {
            float r=i==0 ? 28 : i==1 ? 21 : i==2 ? 16 : 7;
            round_outline((1329-r)/1.5f,(445-r)/1.5f,2*r/1.5f,2*r/1.5f,r/1.5f,1.3f,
                          0xffffff00u|(unsigned)((i==1 || i==2 ? 62 : 140)*alpha));
        }
        np_print(&np_empty,1329-(int)(np_empty.width[0]/2),508,0,1,0xffffff,(unsigned)(158*alpha),0,0);
    }
}

static float np_scroll(const NowPlaying *v,int reset)
{
    int manual=v->manual_until!=0;
    int i=manual || !v->lyrics.synced ? v->scroll : v->anchor;
    if (i<0) i=0;
    float target=v->lyrics.count ? np_rows[i].y : 0;
    if (!v->lyrics.synced) {
        float max=np_height-(NP_BASE-NP_TOP-128);
        target=fminf(target,fmaxf(0,max));
    }
    if (reset || v->still) {
        np_ui.start=np_ui.target=np_ui.offset=target;
        np_ui.moved=v->now;
    } else if (target!=np_ui.target || manual!=np_ui.manual) {
        np_ui.start=np_ui.offset;
        np_ui.target=target;
        np_ui.moved=v->now;
    }
    np_ui.manual=manual;
    np_ui.offset=np_ui.start+(np_ui.target-np_ui.start)*np_ease((v->now-np_ui.moved)/300000.f);
    if (reset || v->active!=np_ui.active) {
        np_ui.instant=reset || v->still;
        np_ui.old=reset ? -1 : np_ui.active;
        np_ui.active=v->active;
        np_ui.changed=v->now;
    } else if (v->paused && np_ui.last_tick) np_ui.changed+=v->now-np_ui.last_tick;
    np_ui.last_tick=v->now;
    return np_ui.instant || v->still ? 1 : np_unit((v->now-np_ui.changed)/240000.f);
}

static void np_panel(const NowPlaying *v,float opacity,float age,int reset,int full)
{
    if (!v->lyrics.count) { if (full) np_blank(v->lyrics.loading,opacity); return; }
    float blend_in=np_scroll(v,reset);
    int f0=0,f1=0;
    if (v->active>=0) {
        f0=(int)np_fill(v,v->active,0);
        if (np_rows[v->active].split) f1=(int)np_fill(v,v->active,1);
    }
    int manual=v->manual_until ? v->scroll+1 : 0;
    int offset=(int)lrintf(np_ui.offset);
    if (!full && np_ui.last_row==v->active && np_ui.last_anchor==v->anchor &&
        np_ui.last_offset==offset && np_ui.last_manual==manual &&
        np_ui.last_fill[0]==f0 && np_ui.last_fill[1]==f1 &&
        np_ui.last_opacity==(int)(blend_in*255)) return;
    np_ui.last_fill[0]=f0; np_ui.last_fill[1]=f1;
    np_ui.last_offset=offset; np_ui.last_manual=manual;
    np_ui.last_opacity=(int)(blend_in*255); np_ui.last_row=v->active; np_ui.last_anchor=v->anchor;
    if (!full) for (int y=NP_TOP;y<=NP_BASE;y++)
        memcpy(s_back+y*SCREEN_W+946,np_bg[y+np_ui.dy]+np_ui.dx+946,810*4);
    int base=v->lyrics.synced ? NP_TOP+(int)((NP_BASE-NP_TOP)*.34f)+9 : NP_TOP+86;
    int visible=0;
    for (int i=0;i<v->lyrics.count;i++) {
        const NpRow *r=&np_rows[i];
        int y=base+r->y-offset;
        if (y+50<NP_TOP) continue;
        if (y-34>NP_BASE) break;
        float show=opacity;
        if (!v->still && !v->closing) {
            int delay=visible<10 ? 20*visible : 200;
            show*=np_unit((age-delay)/100);
            visible++;
        }
        float weight=i==v->active ? blend_in : i==np_ui.old ? 1-blend_in : 0;
        if (r->label) weight=0;
        /* Contrast floor on the dark scrim. A literal 24% sRGB white
         * would fail 3:1 even against pure black. */
        float dim=r->label ? .52f : !v->lyrics.synced ? .72f : i<v->anchor ? .38f : .36f;
        unsigned a=(unsigned)(255*show*(dim+(.92f-dim)*weight));
        for (int part=0;part<=!!r->split;part++)
            np_print(r,958,y+part*40,part,.98f+.02f*weight,0xffffff,a,np_fill(v,i,part),1);
    }
    if (v->manual_until) {
        int y=NP_TOP+(NP_BASE-NP_TOP-46)*v->scroll/(v->lyrics.count>1 ? v->lyrics.count-1 : 1);
        fill_px(1747,y,1750,y+46,(NP_GREEN<<8)|(unsigned)(208*opacity));
    }
}

void np_draw(const NowPlaying *v)
{
    float age=(v->now-v->opened)/1000.f;
    float open=v->closing ? (v->closing-v->opened)/1000.f : age;
    float exit=v->closing ? np_unit((v->now-v->closing)/(v->still ? 120000.f : 200000.f)) : 0;
    float alpha=np_unit(open/(v->still ? 120 : 220))*(1-exit);
    float text=np_unit(open/(v->still ? 120 : 200))*(1-exit);
    float flip=v->still ? 1 : np_ease(open/260)*(1-exit*exit*exit);
    int settled=!v->closing && age>=(v->still ? 120 : 300);
    const uint32_t *px=v->cover ? v->cover->px : NULL;
    int art=np_ui.pixels!=px || np_ui.art_id!=v->cover_id || np_ui.paused!=v->paused;
    int layout=np_ui.serial!=v->lyrics.serial || np_ui.loading!=v->lyrics.loading || strcmp(np_ui.title,v->title) ||
               strcmp(np_ui.meta,v->subtitle) || np_ui.paused<0;
    if (art) np_prepare_art(v);
    if (layout) {
        np_typeset(v);
        snprintf(np_ui.title,sizeof np_ui.title,"%s",v->title);
        snprintf(np_ui.meta,sizeof np_ui.meta,"%s",v->subtitle);
        np_ui.serial=v->lyrics.serial;
        np_ui.loading=v->lyrics.loading;
    }
    float phase=(v->now%50000000ULL)*6.283185307f/50000000.f;
    int dx=6+(v->still ? 0 : (int)lrintf(6*sinf(phase)));
    int dy=6+(v->still ? 0 : (int)lrintf(6*cosf(phase)));
    int full=art || layout || !np_ui.settled || !settled || np_ui.dx!=dx || np_ui.dy!=dy ||
             np_ui.focus!=v->focus || np_ui.liked!=v->liked || np_ui.still!=v->still;
    int strip=v->toast || np_ui.toast ? NP_BASE+1 : NP_BOTTOM-20;   /* so hoch reicht der Schein des Spulbalkens */
    np_ui.pixels=px; np_ui.art_id=v->cover_id; np_ui.paused=v->paused;
    np_ui.focus=v->focus; np_ui.liked=v->liked; np_ui.still=v->still; np_ui.toast=v->toast;
    np_ui.dx=dx; np_ui.dy=dy; np_ui.settled=settled;
    /* s_back persists across flips. Erase only the lyrics panel between
     * drift steps. The footer and mini-player are repainted by their owners. */
    if (full) {
        for (int y=0;y<NP_BOTTOM;y++) {
            uint32_t *dst=s_back+y*SCREEN_W;
            const uint32_t *bg=np_bg[y+dy]+dx;
            if (alpha>=1) memcpy(dst,bg,SCREEN_W*4);
            else for (int x=0;x<SCREEN_W;x++)
                dst[x]=np_mix(np_under[y][x],bg[x],(unsigned)(alpha*256));
        }
        int d=(int)lrintf(69+351*flip);
        np_cover((int)lrintf(27+387*flip),(int)lrintf(954-784*flip),d,
                 v->still ? alpha : 1,alpha*flip,v->focus==NP_COVER);
        np_chrome(v,alpha,text,v->still ? 0 : (int)(12*(1-text)));
    } else for (int y=strip;y<NP_BOTTOM;y++)
        memcpy(s_back+y*SCREEN_W,np_bg[y+dy]+dx,SCREEN_W*4);
    np_panel(v,alpha,age,layout || v->jumped,full);
}
