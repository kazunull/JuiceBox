/* Home-only compositor. Coordinates stay in the app's logical 1280x720
 * space. The scroll surface extends below the viewport by exactly one band. */
#include "home.h"
#define HA 0x4BE09BFFu
#define HT 0xEBEBEBFFu
#define HM 0xA0A0A0FFu
#define HF 0x888888FFu
#define HP 0x0A0A0AFFu
#define HE 0x101010FFu
#define HB 0x242424FFu
enum { HX=242, HR=1258, HW=HR-HX, HY=138, HH=202, HQ=354, HN=420, HBOT=608,
       HC=1020, HSHIFT=284, HSCROLL=426, HLEFT=333, HTOP=96, HEND=934 };
static uint32_t hpage[SCREEN_H+HSCROLL][SCREEN_W];
static uint32_t hband[405][1524];
static uint32_t hhero[HH*3/2][HW*3/2];
static uint32_t hprev[302][360];
static uint32_t hlarge[512*512], hmedium[8][256*256], hsmall[12][128*128];
typedef struct { char key[600]; unsigned used; } HomeSlot;
static HomeSlot hslots[21];
static unsigned huse;
static struct {
    unsigned visit;
    int init, focus, prior, scrolled, still;
    float start_scroll, scroll;
    uint64_t entered, changed, moved, last, spinning, preview, charts_at;
    int charts;
    char previous[125];
} hm;

static float hclamp(float f) { return f < 0 ? 0 : f > 1 ? 1 : f; }
static float hease(float t) { t = 1-hclamp(t); return 1-t*t*t; }
static float helapsed(uint64_t at) { return (hm.last-at)/1000.f; }
static float hfocus(int f, int ms)
{
    float a = hease(helapsed(hm.changed)/(hm.still ? 120 : ms));
    return f == hm.focus ? a : f == hm.prior ? 1-a : 0;
}
static uint32_t halpha(uint32_t c, float a) { return (c & ~255u) | (unsigned)(255*hclamp(a)+.5f); }
static void hring(float x, float y, float w, float h, float r, float k)
{
    if (k > 0) ui_round_outline(x-2,y-2,w+4,h+4,r+2,1.34f,halpha(HA,k));
}
static void hpanel(float x, float y, float w, float h, float r, uint32_t color)
{
    ui_round_rect(x,y,w,h,r,color);
    ui_round_outline(x,y,w,h,r,.67f,HB);
}

/* Fixed-size LRU pools, independent of the decoding worker's lifetimes.
 * Copies are keyed by cover ID, never by recycled pixel addresses. */
static const uint32_t *hart(const HomeView *v, int slot, int n)
{
    const UiTexture *t = &v->textures[slot];
    if (!t->px || t->w <= 0 || t->h <= 0) return NULL;
    const char *key = v->songs[slot] ? v->songs[slot]->cover_key : v->title;
    int first = n == 512 ? 0 : n == 256 ? 1 : 9, end = n == 512 ? 1 : n == 256 ? 9 : 21;
    int k = first;
    for (int i = first; i < end; i++) {
        if (hslots[i].used && !strcmp(key,hslots[i].key)) { k=i; break; }
        if (hslots[i].used < hslots[k].used) k=i;
    }
    uint32_t *pixels = !k ? hlarge : k < 9 ? hmedium[k-1] : hsmall[k-9];
    if (!hslots[k].used || strcmp(key,hslots[k].key)) {
        scale_bilinear(t->px,t->w,t->h,pixels,n,n);
        snprintf(hslots[k].key,sizeof hslots[k].key,"%s",key);
    }
    hslots[k].used = ++huse;
    return pixels;
}

static void hcover(const HomeView *v, int slot, float x, float y, float size, int radius)
{
    int n = slot == HS_HERO ? 512 : slot >= HS_CHART || size < 40 ? 128 : 256;
    const uint32_t *src = hart(v,slot,n);
    if (!src) {
        hpanel(x,y,size,size,radius/1.5f,HE);
        ui_circle(x+size/2,y+size/2,size*.38f,0x292929FFu);
        ui_circle(x+size/2,y+size/2,size*.15f,0x515151FFu);
        ui_circle(x+size/2,y+size/2,size*.035f,HP);
        return;
    }
    int w=to_px(size), dx=to_px(x), dy=to_px(y), samples[512];
    for (int i=0;i<w;i++) samples[i]=(2*i+1)*n/(2*w);
    for (int j=0;j<w;j++) {
        float a = radius-fminf(j+.5f,w-j-.5f);
        int inset = a > 0 ? (int)(radius-sqrtf(radius*radius-a*a)+.5f) : 0;
        uint32_t *dst = s_back+(dy+j)*SCREEN_W+dx;
        const uint32_t *row = src+samples[j]*n;
        for (int i=inset;i<w-inset;i++) dst[i]=row[samples[i]] | 0xFF000000u;
    }
    ui_round_outline(x,y,size,size,radius/1.5f,.67f,0xFFFFFF2Eu);
}

/* Blur a 48x48 cover sample for a low-frequency tint behind the sleeve.
 * Compose the portrait and vignette only on artwork changes. */
static void hbackdrop(const HomeView *v)
{
    enum { W=HW*3/2, H=HH*3/2 };
    static char last[256];
    static int loaded=-1;
    const uint32_t *art = hart(v,HS_HERO,512);
    const char *key = v->songs[HS_HERO] ? v->songs[HS_HERO]->cover_key : v->title;
    if (loaded != !!art || strcmp(last,key)) {
        loaded=!!art;
        snprintf(last,sizeof last,"%s",key);
        uint32_t sample[48][48]={0}, blur[48][48]={0};
        if (art) {
            scale_bilinear(art,512,512,&sample[0][0],48,48);
            for (int y=0;y<48;y++) for (int x=0;x<48;x++) {
                int r=0,g=0,b=0,c=0;
                for (int j=y-6;j<=y+6;j++) for (int i=x-6;i<=x+6;i++) {
                    if ((unsigned)i>=48 || (unsigned)j>=48) continue;
                    uint32_t p=sample[j][i]; r+=(p>>16)&255; g+=(p>>8)&255; b+=p&255; c++;
                }
                blur[y][x]=(r/c<<16)|(g/c<<8)|(b/c);
            }
        }
        for (int y=0;y<H;y++) for (int x=0;x<W;x++) {
            float u=(x-W*.5f)/(W*.5f), t=(y-H*.5f)/(H*.5f);
            uint32_t p=0xFF0D0E10u;
            /* The supplied wide portrait has its face at 76% of its width. */
            if (s_welcome.px && x>640 && x<1180) {
                int sx=(int)((.762f+(x-914.f)/(3*H))*s_welcome.w);
                int sy=y*s_welcome.h/H;
                float mix=hclamp((x-640)/160.f)*hclamp((1180-x)/65.f);
                p=blend(p,s_welcome.px[sy*s_welcome.w+sx]&0xFFFFFF,(unsigned)(255*mix));
            }
            float a=(x-1270.f)/267, b=(y-H*.5f)/232;
            if (art && x>990) {
                float glow=hclamp(1.45f-a*a-b*b);
                p=blend(p,blur[y*48/H][(x-990)*48/(W-990)],(unsigned)(41*glow));
                float sx=fmaxf(0,fabsf(x-1270.f)-121), sy=fmaxf(0,fabsf(y-H*.5f-16)-121);
                float shadow=hclamp(1-(sx*sx+sy*sy)/2401);
                p=blend(p,0,(unsigned)(153*shadow*shadow));
            }
            p=blend(p,0,(unsigned)(51*hclamp((u*u+t*t)*.65f)));
            float ex=14-fminf(x+.5f,W-x-.5f), ey=14-fminf(y+.5f,H-y-.5f);
            hhero[y][x]=ex>0 && ey>0 && ex*ex+ey*ey>196 ? 0u : p;
        }
    }
    for (int y=0;y<H;y++) {
        uint32_t *d=s_back+(to_px(HY)+y)*SCREEN_W+to_px(HX);
        for (int x=0;x<(int)(sizeof hhero[0]/4);x++)
            if (hhero[y][x]) d[x]=hhero[y][x];    /* 0 = Ecke: Hintergrund bleibt sichtbar */
    }
    float angle=v->still ? 0 : (v->now%14000000ULL)*6.2831853f/14000000.f;
    ui_glow(688+28*sinf(angle),HY+98+5*cosf(angle),94,0x4BE09B19u);
    ui_glow(985+15*cosf(angle),HY+96,90,0x4BE09B16u);
    ui_round_outline(HX,HY,HW,HH,9.33f,.67f,0x303134FFu);
    if (!v->still) {
        float sweep=((v->now-hm.entered)%6000000ULL)/600000.f;
        if (sweep < 1) {
            int left=to_px(HX)+16, right=to_px(HR)-16, top=to_px(HY);
            int center=left-110+(int)((right-left+220)*sweep);
            for (int dx=-110;dx<=110;dx++) if (center+dx>=left && center+dx<right)
                fill_px(center+dx,top,center+dx+1,top+2,halpha(HA,.15f*(1-abs(dx)/110.f)));
        }
    }
}

static void hvinyl(int cx,int cy)
{
    float a=(hm.spinning%20000000ULL)*6.2831853f/20000000.f, co=cosf(a), si=sinf(a);
    for (int y=-90;y<90;y++) for (int x=42;x<90;x++) {
        int d=x*x+y*y;
        if (d>=8100) continue;
        float r=sqrtf((float)d), beam=(co*x+si*y)/r;
        beam*=beam; beam*=beam; beam*=beam;
        int k = r>88 ? 44 : 10+((int)(r*2)%7<2 ? 7 : 0)+(int)(beam*33);
        s_back[(cy+y)*SCREEN_W+cx+x]=0xFF000000u+k*0x010101u;
    }
}

/* Preserve the lettering baked by the existing rewards renderer. */
static void hbadge(int level)
{
    static int cached;
    static uint32_t badge[68][68];
    if (level != cached) {
        static uint32_t scratch[111][111];
        badge_labeled(level,0,0);
        for (int i=0;i<111;i++) {
            memcpy(scratch[i],hpage[i],sizeof scratch[i]);
            memset(hpage[i],0,sizeof scratch[i]);
        }
        scale_bilinear(&scratch[0][0],111,111,&badge[0][0],68,68);
        cached=level;
    }
    for (int j=0;j<68;j++) for (int i=0;i<68;i++) {
        uint32_t p=badge[j][i], *d=&hpage[120+j][1401+i];
        if (p>>24) *d=blend(*d,p&0xFFFFFF,p>>24);
    }
}

static void hheader(const HomeView *v)
{
    ui_text(v->date,HX,82,13,HF,460);
    ui_text(v->english ? "Welcome back" : "Willkommen zurück",HX,97,26,HT,460);
    float x=HR-326;
    hpanel(x,80,326,46,8,HP);
    hring(x,80,326,46,8,hfocus(H_LEVEL,160));
    hbadge(v->level);
    ui_text(v->level_text,x+51,84,15,HT,118);
    ui_text_right(v->xp,HR-12,85,13,HT);
    ui_round_rect(x+52,103,156,2.67f,1.34f,0x404040FFu);
    float k = v->still ? 1 : hease(helapsed(hm.entered)/400);
    if (k*v->progress > .001f) ui_round_rect(x+52,103,156*k*v->progress,2.67f,1.34f,HA);
    ui_text(v->next,x+51,110,10,HF,174);
    ui_text_right("999 LEVEL SYSTEM",HR-12,109,10,HF);
    if (v->paused) {
        hpanel(x-226,88,212,30,15,HE);
        hring(x-226,88,212,30,15,hfocus(H_RESUME,160));
        ui_text(v->resume,x-216,97,11,HM,191);
    }
}

static void hfeature(const HomeView *v)
{
    hbackdrop(v);
    float x=HX+23;
    ui_text(v->heading,x,158,13,HA,390);
    ui_text(v->title,x,176,34,HT,475);
    ui_text(v->artist,x,216,15,HM,464);
    ui_text(v->meta,x,237,12,HF,460);
    float gx=x;
    if (!v->branded) {
        float f=hfocus(H_PLAY,160), y=263-(v->still ? 0 : 1.5f*f);
        ui_round_rect(x,y,108,30,15,HA);
        hring(x,y,108,30,15,f);
        ui_icon(UI_ICON_PLAY,x+12,y+7,16,HP);
        ui_text(v->english ? "Play" : "Abspielen",x+34,y+7,15,HP,71);
        gx+=120;
        float k=hfocus(H_COVER,180);
        float size=173.3333f*(1+(v->still ? 0 : .04f*k));
        float cx=HX+1270/1.5f, cy=HY+HH/2.f;
        hvinyl(to_px(cx)+86,to_px(cy));
        if (k>0) {
            for (int i=1;i<=5;i++)
                ui_round_outline(cx-size/2-i,cy-size/2-i,size+2*i,size+2*i,8+i,1,halpha(HA,k*(6-i)*.036f));
        }
        hcover(v,HS_HERO,cx-size/2,cy-size/2,size,12);
        hring(cx-size/2,cy-size/2,size,size,8,hfocus(H_COVER,160));
    }
    float k=hfocus(H_LIBRARY,160), gy=263-(v->still ? 0 : 1.5f*k);
    ui_round_rect(gx,gy,122,30,15,halpha(HA,.08f*k));
    ui_round_outline(gx,gy,122,30,15,1,0xFFFFFF2Eu);
    hring(gx,gy,122,30,15,k);
    ui_text_centered(v->english ? "Open library" : "Zur Mediathek",gx+61,gy+7,14,HT);
    ui_text(v->stats,x,307,12,HF,445);
}

/* Cache the large shaded panels. Focus and all text remain live. */
static void hpanels(const HomeView *v)
{
    static int mask=-1;
    int flags=!!(v->recent || v->loading) + 2*!!(v->charts || v->loading);
    if (mask!=flags) {
        mask=flags;
        if (flags&1) hpanel(HX,HN,HC-HX-14,HBOT-HN,9,HP);
        if (flags&2) hpanel(HC,HQ,HR-HC,HBOT-HQ,9,HP);
        for (int j=0;j<405;j++) memcpy(hband[j],hpage[531+j]+363,sizeof hband[j]);
    } else {
        for (int j=0;j<405;j++) memcpy(hpage[531+j]+363,hband[j],sizeof hband[j]);
    }
}

static void hquick(const HomeView *v)
{
    const UiIcon icons[] = {UI_ICON_PLAY,UI_ICON_ALBUM,UI_ICON_FOLDER};
    float w=(HC-HX-42)/3.f;
    for (int i=0;i<3;i++) {
        float k=hfocus(H_QUICK+i,160), x=HX+i*(w+14), y=HQ-(v->still ? 0 : 2*k);
        hpanel(x,y,w,52,9,HE);
        if (k>0) ui_round_rect(x,y,w,52,9,halpha(HA,.105f*k));
        hring(x,y,w,52,9,k);
        ui_round_rect(x+11,y+10,32,32,7,0xFFFFFF17u);
        ui_icon(icons[i],x+19,y+18,16,HT);
        ui_text(v->quick[i],x+53,y+8,17,HT,w-61);
        ui_text(v->details[i],x+53,y+29,12,HM,w-61);
    }
}

static void hrecent(const HomeView *v)
{
    if (!v->recent && !v->loading) return;
    float w=HC-HX-14;
    ui_text(v->english ? "New in the Vault" : "Neu im Vault",HX+12,HN+7,17,HT,350);
    int hover=hm.focus>=H_RECENT && hm.focus<H_CHART;
    if (hover) {
        if (hm.focus>H_RECENT) ui_icon(UI_ICON_PREV,HC-68,HN+10,12,HM);
        if (hm.focus+1<H_RECENT+v->recent) ui_icon(UI_ICON_NEXT,HC-44,HN+10,12,HM);
    }
    for (int i=0;i<(v->recent ? v->recent : HOME_NEW);i++) {
        const VaultSong *s=v->songs[HS_NEW+i];
        float f=hfocus(H_RECENT+i,160), k=v->still ? 0 : hfocus(H_RECENT+i,180);
        float tile=117.3333f*(1+.03f*k);
        float x=HX+12+i*(w-11)/5.f, y=HN+30;
        if (!s) { hpanel(x,y,117,117,7,HE); continue; }
        float left=x-1.76f*k, top=y-3.76f*k;
        hcover(v,HS_NEW+i,left,top,tile,10);
        hring(left,top,tile,tile,7,f);
        if (s->categories & (1u<<VAULT_UNRELEASED)) {
            ui_round_rect(left+4,top+tile-20,72,16,4,0x050505DAu);
            ui_text("UNRELEASED",left+9,top+tile-17,10,HT,64);
        }
        float a=hfocus(H_RECENT+i,120);
        if (a>0) {
            ui_circle(left+tile-17,top+tile-17,12,halpha(HA,a));
            ui_icon(UI_ICON_PLAY,left+tile-24,top+tile-24,14,halpha(HP,a));
        }
        ui_text(s->title,x,y+121,14,HT,127);
        ui_text(*s->date?s->date:s->era,x,y+138,11,HF,79);
        ui_text(s->duration,x+88,y+138,11,HF,36);
    }
}

static void hcharts(const HomeView *v)
{
    if (!v->charts && !v->loading) return;
    const int w=HR-HC;
    ui_text(v->english ? "Charts · Today" : "Charts · Heute",HC+14,HQ+11,17,HT,w-28);
    for (int i=0;i<(v->charts ? v->charts : HOME_TOP);i++) {
        float y=HQ+41+i*55;
        const VaultSong *s=v->songs[HS_CHART+i];
        if (!s) { hpanel(HC+11,y,w-22,46,6,HE); continue; }
        float k=hfocus(H_CHART+i,160);
        if (k>0) ui_round_rect(HC+8,y,w-16,46,6,halpha(HE,k));
        hring(HC+8,y,w-16,46,6,k);
        float age=helapsed(hm.charts_at)-(v->still?0:25*i);
        const char *rank=v->ranks[i];
        if (!v->still && age<300 && rank[0]>='1' && rank[0]<='3' && !rank[1]) {
            static const char *const numbers[]={"0","1","2","3"};
            rank=numbers[(int)lroundf(hease(age/300)*(rank[0]-'0'))];
        }
        ui_text(rank,HC+15,y+9,25,0x4BE09B92u,24);
        hcover(v,HS_CHART+i,HC+42,y+6,34,8);
        ui_text(s->title,HC+86,y+6,14,HT,w-100);
        ui_text(*v->plays[i]?v->plays[i]:s->era,HC+86,y+26,12,HF,w-100);
        float fade=hease(age/120);
        if (fade<1) fill_px(to_px(HC+4),to_px(y-2),to_px(HR-4),to_px(y+48),halpha(HP,1-fade));
        if (i<2) ui_rect(HC+12,y+49,w-24,2,0x141414FFu);
    }
    if (!v->charts) return;
    ui_rect(HC,HQ+211,w,.67f,HB);
    hring(HC+9,HQ+219,w-18,27,6,hfocus(H_ALL,160));
    ui_text_centered(v->english ? "All charts" : "Alle Charts",HC+w/2-9,HQ+225,14,HA);
    float ax=HC+w/2+37;
    ui_rect(ax,HQ+232,10,1,HA);
    for (int i=0;i<5;i++) {
        ui_rect(ax+9-i,HQ+232-i,1.3f,1.3f,HA);
        ui_rect(ax+9-i,HQ+232+i,1.3f,1.3f,HA);
    }
}

/* Cache a flattened previous preview, never a pointer into recycled tiles. */
static void hlibrary(const HomeView *v)
{
    static const char *const labels[][VAULT_CATEGORIES]={
        {"Alle Titel","Unreleased","Stems","Studio-Sessions","Released","Remasters","Sonstiges"},
        {"All tracks","Unreleased","Stems","Studio sessions","Released","Remasters","Other"}};
    ui_text(v->english ? "Library" : "Mediathek",HX,342,25,HT,360);
    ui_text_right("juicewrld.io",HR,354,12,HM);
    float tx=HX;
    for (int i=0;i<VAULT_CATEGORIES;i++) {
        const char *name=labels[v->english][i];
        float w=ui_text_width(name,13)+18;
        ui_text(name,tx+6,378,13,i==v->category?HT:HM,0);
        if (i==v->category) {
            ui_rect(tx+6,397,w-11,2,HA);
            hring(tx,372,w,29,6,hfocus(H_TABS,160));
        }
        tx+=w+11;
    }
    if (!v->count) { ui_text(T(S_HOME_EMPTY),HX,428,15,HM,HW); return; }
    int row=v->row>=0 && v->row<v->count ? v->row : 0;
    for (int i=0;i<v->count;i++) {
        float y=410+34*i;
        ui_round_rect(HX,y,HW-260,31,6,i==row && v->row>=0 ? 0x112A20FFu : HE);
        if (i==row) hring(HX,y,HW-260,31,6,hfocus(H_LIST,160));
        hcover(v,i,HX+7,y+3,25,5);
        ui_text(v->songs[i]->title,HX+44,y+6,14,HT,HW-318);
    }
    const VaultSong *s=v->songs[row];
    float left=HR-240;
    uint32_t *p=s_back+615*SCREEN_W+to_px(left);
    if (strcmp(s->cover_key,hm.previous)) {
        hm.preview=*hm.previous ? hm.last : 0;
        snprintf(hm.previous,sizeof hm.previous,"%s",s->cover_key);
    }
    hpanel(left,410,240,201,10,HE);
    hcover(v,row,left+47,418,146,10);
    ui_text(s->title,left+12,567,15,HT,216);
    ui_text(v->position,left+12,588,11,HM,216);
    float a=hm.preview ? hease(helapsed(hm.preview)/(v->still?120:180)) : 1;
    for (int y=0;y<302;y++,p+=SCREEN_W) {
        if (a<1) {
            for (int x=0;x<360;x++) p[x]=blend(hprev[y][x],p[x]&0xFFFFFF,(unsigned)(a*255));
        } else memcpy(hprev[y],p,sizeof hprev[y]);
    }
    hring(left,410,240,201,10,hfocus(H_PREVIEW,160));
}

static int hshift;

static void henter(int x,int y,int right,int bottom,int order)
{
    float k=hease((helapsed(hm.entered)-(hm.still?0:30*order))/(hm.still?120:40));
    if (k>=1) return;
    int dy=hm.still?0:(int)lroundf(8*(1-k));
    for (int j=to_px(bottom)-1;j>=to_px(y);--j) {
        uint32_t *dst=hpage[j], *src=hpage[j-dy];
        for (int i=to_px(x);i<to_px(right);i++)
            dst[i]=blend(j-hshift>=0 && j-hshift<SCREEN_H ? s_bg[(size_t)(j-hshift)*SCREEN_W+i] : 0xFF070B0Du,
                         src[i]&0xFFFFFF,(unsigned)(k*255));
    }
}

void ui_home(const HomeView *v)
{
    uint32_t *screen=s_back;
    int lower=v->focus>=H_TABS && v->focus<=H_PREVIEW;
    if (!hm.init || hm.visit!=v->visit) {
        hm.init=1; hm.visit=v->visit; hm.entered=hm.changed=hm.last=hm.moved=v->now;
        hm.focus=v->focus; hm.prior=-1;
        hm.start_scroll=hm.scroll=hm.scrolled=lower;
        hm.charts_at=v->now;
        *hm.previous=0;
    }
    if (v->playing && !v->still) hm.spinning+=v->now-hm.last;
    hm.last=v->now;
    if (v->charts && !hm.charts) hm.charts_at=v->now;
    hm.charts=v->charts;
    hm.still=v->still;
    if (hm.focus!=v->focus) {
        hm.prior=hm.focus;
        hm.focus=v->focus;
        hm.changed=v->now;
    }
    if (v->focus>=0 && lower!=hm.scrolled) {
        hm.scrolled=lower;
        hm.start_scroll=hm.scroll;
        hm.moved=v->now;
    }
    float t=v->still ? 1 : hease(helapsed(hm.moved)/220);
    hm.scroll=hm.start_scroll+(hm.scrolled-hm.start_scroll)*t;
    int shift=(int)lroundf(HSCROLL*hm.scroll);
    s_back=&hpage[0][0];
    hshift=shift;          /* der Hintergrund bleibt stehen, die Seite scrollt darueber */
    for (int j=HTOP+shift;j<HEND+shift;j++)
        memcpy(hpage[j]+HLEFT,s_bg+(size_t)(j-shift)*SCREEN_W+HLEFT,(SCREEN_W-HLEFT)*4);
    if (shift<to_px(HY+HH)-HTOP) {
        hheader(v);
        hfeature(v);
    }
    hpanels(v);
    hquick(v);
    hrecent(v);
    hcharts(v);
    for (int y=612;y<622;y+=6) for (int x=1150;x<1262;x+=6)
        fill_px(to_px(x),to_px(y),to_px(x)+1,to_px(y)+1,0xFFFFFF08u);
    if (shift) {
        s_back=&hpage[HSCROLL][0];
        hlibrary(v);
    }
    s_back=screen;
    if (helapsed(hm.entered)<220) {
        henter(235,73,920,133,0);
        henter(920,73,1265,133,1);
        henter(235,133,1265,347,2);
        henter(235,347,497,413,3);
        henter(497,347,754,413,4);
        henter(754,347,1013,413,5);
        henter(235,413,1013,612,6);
        henter(1013,347,1265,612,6);
    }
    for (int y=HTOP;y<HEND;y++)
        memcpy(screen+y*SCREEN_W+HLEFT,hpage[y+shift]+HLEFT,(SCREEN_W-HLEFT)*4);
}

static int hint_count, hint_right, hint_gap;
void ui_home_footer(const char *hints,const char *extra)
{
    float y=UI_H-UI_FOOTER_H, x=UI_PAD;
    ui_rect(0,y,UI_W,UI_FOOTER_H,THEME_BG);
    ui_rect(0,y,UI_W,1,THEME_DIVIDER);
    const char *sources[]={hints,extra};
    hint_count=hint_right=0;
    hint_gap=SCREEN_W;
    for (int row=0;row<2;row++) {
        const char *p=sources[row];
        while (p && *p && hint_count<8) {
            while (*p==' ') p++;
            if (!*p) break;
            const char *end=strstr(p,"   ");
            if (!end) end=p+strlen(p);
            size_t n=end-p;
            char item[160];
            if (n>=sizeof item) break;
            memcpy(item,p,n); item[n]=0;
            p=end;
            float w=ui_text_width(item,10)+(strstr(item," / ") || strstr(item," + ") ? 55 : 28);
            if (x+w>UI_W-156) break;
            int left=to_px(x);
            if (left-hint_right<hint_gap) hint_gap=left-hint_right;
            footer_row(item,x,y+8,14,x+w,10,HM);
            hint_right=to_px(x+w);
            hint_count++;
            x+=w+8;
        }
    }
    s_wordmark_mode=1;
    ui_text_right("Player by KazuNull",UI_W-21,y+6,16,THEME_BRAND);
    s_wordmark_mode=0;
}
#ifdef KZ_PREVIEW
size_t home_texture_bytes(void)
{
    return sizeof hpage+sizeof hband+sizeof hprev+sizeof hhero+sizeof hlarge+sizeof hmedium+sizeof hsmall+
           4ull*s_welcome.w*s_welcome.h;
}
int home_hint_bounds(int *right,int *gap) { *right=hint_right; *gap=hint_gap; return hint_count; }
int home_rail_bottom(void) { return to_px(HBOT); }
#endif
