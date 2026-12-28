/* Startseite im Aufbau der Vorlage 2.0. Koordinaten logisch (1280x720), die Rollflaeche
 * reicht um HSCROLL Pixel tiefer. Alles, was stillsteht, liegt fertig gerechnet in hlayer. */
#include "home.h"
#define HA THEME_ACCENT
#define HT THEME_TEXT
#define HM THEME_TEXT_DIM
#define HF THEME_TEXT_FAINT
#define HP 0x2A231DFFu
#define HE 0x3A3129FFu
#define HB 0x54473AFFu
enum { HX=22, HR=1258, HW=HR-HX, HY=119, HH=216, HMID=632, HQ=353, HQH=54, HBOT=608,
       HC=1020, HV=450, HVS=120, HVP=166, HSCROLL=462, HTOP=151, HEND=934 };
static uint32_t hpage[SCREEN_H+HSCROLL][SCREEN_W];
static uint32_t hlayer[HEND+HSCROLL][SCREEN_W];  /* ARGB, Alpha 0 = Hintergrund; unter HEND immer leer */
static uint32_t hflat[HEND-HTOP][SCREEN_W];      /* Hintergrund plus hlayer */
static uint32_t hface[240*240], hprev[302][360];
enum { N_LARGE = 534, N_MEDIUM = 360, N_SMALL = 106 };      /* doppelte Zielgroesse: jeder Bildpunkt mittelt genau vier */
static uint32_t hlarge[N_LARGE*N_LARGE], hmedium[8][N_MEDIUM*N_MEDIUM], hsmall[12][N_SMALL*N_SMALL];
typedef struct { char key[600]; unsigned used; int wide; } HomeSlot;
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
    if (k <= 0) return;
    soft_glow(x,y,w,h,r,13,(THEME_GLOW & ~255u) | (unsigned)(150*k));
    ui_round_outline(x-1,y-1,w+2,h+2,r+1,2,halpha(HA,k));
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
    const char *key = v->songs[slot] ? v->songs[slot]->cover_key : "";
    if (!*key) key = slot == HS_HERO && v->hero_key ? v->hero_key : v->title;
    int first = n == N_LARGE ? 0 : n == N_MEDIUM ? 1 : 9, end = n == N_LARGE ? 1 : n == N_MEDIUM ? 9 : 21;
    int k = first;
    for (int i = first; i < end; i++) {
        if (hslots[i].used && !strcmp(key,hslots[i].key) && hslots[i].wide == t->w) { k=i; break; }
        if (hslots[i].used < hslots[k].used) k=i;
    }
    uint32_t *pixels = !k ? hlarge : k < 9 ? hmedium[k-1] : hsmall[k-9];
    if (!hslots[k].used || strcmp(key,hslots[k].key) || hslots[k].wide != t->w) {
        scale_bilinear(t->px,t->w,t->h,pixels,n,n);
        snprintf(hslots[k].key,sizeof hslots[k].key,"%s",key);
        hslots[k].wide = t->w;           /* das nachgeladene Original ersetzt die Miniatur */
    }
    hslots[k].used = ++huse;
    return pixels;
}

static void hcover(const HomeView *v, int slot, float x, float y, float size, int radius)
{
    int n = slot == HS_HERO ? N_LARGE : slot >= HS_CHART || size < 40 ? N_SMALL : N_MEDIUM;
    const uint32_t *src = hart(v,slot,n);
    if (!src) {
        hpanel(x,y,size,size,radius/1.5f,HE);
        ui_circle(x+size/2,y+size/2,size*.38f,0x4A3E33FFu);
        ui_circle(x+size/2,y+size/2,size*.15f,THEME_ROSE);
        ui_circle(x+size/2,y+size/2,size*.035f,HP);
        return;
    }
    int w=to_px(size), dx=to_px(x), dy=to_px(y), samples[512], next[512];
    for (int i=0;i<w;i++) { samples[i]=(4*i+1)*n/(4*w); next[i]=(4*i+3)*n/(4*w); }
    for (int j=0;j<w;j++) {
        float a = radius-fminf(j+.5f,w-j-.5f);
        int inset = a > 0 ? (int)(radius-sqrtf(radius*radius-a*a)+.5f) : 0;
        uint32_t *dst = s_back+(dy+j)*SCREEN_W+dx;
        const uint32_t *row = src+samples[j]*n, *low = src+next[j]*n;
        for (int i=inset;i<w-inset;i++)
            dst[i]=mix4(row[samples[i]],row[next[i]],low[samples[i]],low[next[i]]) | 0xFF000000u;
    }
    ui_round_outline(x,y,size,size,radius/1.5f,.67f,0xFFE4BC48u);
}

/* ---- Stehende Flaechen --------------------------------------------- */

typedef struct {
    float x, y, w, h, r;
    uint32_t c[4];                /* Ecken: oben links, oben rechts, unten links, unten rechts (0xRRGGBB) */
    uint32_t rim;                 /* 0xRRGGBBAA */
    float lit;                    /* goldene Lichtkante oben links und unten rechts */
} HCard;

static void hput(int x, int y, uint32_t rgb, float a)
{
    if ((unsigned)x >= SCREEN_W || (unsigned)y >= HEND || a <= 0) return;
    uint32_t *d = &hlayer[y][x], old = *d;
    float oa = (old>>24)/255.f;
    if (a > 1) a = 1;
    float na = a+oa*(1-a);
    uint32_t out = (uint32_t)(na*255+.5f)<<24;
    for (int k = 0; k <= 16; k += 8) {
        float c = (((rgb>>k)&255)*a+((old>>k)&255)*oa*(1-a))/na;
        out |= (uint32_t)(c+.5f)<<k;
    }
    *d = out;
}

/* Abstand zum abgerundeten Rechteck um die Mitte: innen negativ. */
static float hbox(float x, float y, float hw, float hh, float r)
{
    float ax = fabsf(x)-hw+r, ay = fabsf(y)-hh+r;
    float ox = fmaxf(ax,0), oy = fmaxf(ay,0);
    return sqrtf(ox*ox+oy*oy)+fminf(fmaxf(ax,ay),0)-r;
}

static void hcard(const HCard *c)
{
    const float x0=c->x*1.5f, y0=c->y*1.5f, w=c->w*1.5f, h=c->h*1.5f, r=c->r*1.5f;
    const int m=c->lit > 0 ? 24 : 2;
    const uint32_t rim=theme_surface(c->rim>>8);
    uint32_t tint[4];
    for (int i=0;i<4;i++) tint[i]=theme_surface(c->c[i]);
    for (int y=(int)y0-m; y<y0+h+m; y++) for (int x=(int)x0-m; x<x0+w+m; x++) {
        float u=(x+.5f-x0)/w, v=(y+.5f-y0)/h, d=hbox(x+.5f-x0-w/2,y+.5f-y0-h/2,w/2,h/2,r);
        float edge=0;
        if (c->lit > 0) {
            /* oben links und unten rechts, zur Mitte hin ohne Kante auslaufend */
            float a=(u-.27f)/.26f, b=(u-.70f)/.24f, l=fmaxf(u,0)/.05f, q=fmaxf(1-u,0)/.05f;
            edge = (expf(-a*a)+.3f*expf(-l*l))*hclamp(1-2*v)+(expf(-b*b)+.3f*expf(-q*q))*hclamp(2*v-1);
            edge *= c->lit;
        }
        if (d < .5f) {
            float uu=hclamp(u), vv=hclamp(v), noise=(bayer[y&3][x&3]+.5f)/16-.5f;
            uint32_t rgb=0;
            for (int k=0;k<=16;k+=8) {
                float top=((tint[0]>>k)&255)*(1-uu)+((tint[1]>>k)&255)*uu;
                float low=((tint[2]>>k)&255)*(1-uu)+((tint[3]>>k)&255)*uu;
                float value=top*(1-vv)+low*vv+noise+(k==16?26:k==8?17:7)*edge*expf(d/26);
                rgb|=(uint32_t)(hclamp(value/255)*255+.5f)<<k;
            }
            hput(x,y,rgb,hclamp(.5f-d));
        }
        float line=hclamp(1.2f-fabsf(d+.7f));
        if (line > 0) hput(x,y,rim,line*((c->rim&255)/255.f));
        if (edge > .02f) {
            hput(x,y,0xF6CE8C,line*edge);
            if (d > 0 && d < m) hput(x,y,0xE0A24C,.34f*edge*(1-d/m)*(1-d/m));
        }
    }
}

/* Weicher Schein oder Schatten um ein Quadrat. */
static void hhalo(float x, float y, float size, float reach, uint32_t rgb, float power)
{
    const float s=size*1.5f, m=reach*1.5f, x0=x*1.5f, y0=y*1.5f;
    for (int j=(int)(y0-m); j<y0+s+m; j++) for (int i=(int)(x0-m); i<x0+s+m; i++) {
        float d=hbox(i+.5f-x0-s/2,j+.5f-y0-s/2,s/2,s/2,12);
        if (d > -2 && d < m) hput(i,j,rgb,power*(1-fmaxf(d,0)/m)*(1-fmaxf(d,0)/m));
    }
}

/* Gedrehte Karte oder Block, nur innerhalb der Kachel. clip: x, y, w, h */
static void hslab(float cx, float cy, float w, float h, float r, float angle, uint32_t top, uint32_t low,
                  uint32_t rim, float alpha, const float *clip)
{
    const float co=cosf(angle), si=sinf(angle), reach=(w+h)*.75f;
    for (int y=(int)(cy-reach); y<cy+reach; y++) for (int x=(int)(cx-reach); x<cx+reach; x++) {
        float inside=hbox(x+.5f-clip[0]-clip[2]/2,y+.5f-clip[1]-clip[3]/2,clip[2]/2-1.5f,clip[3]/2-1.5f,16);
        if (inside > .5f) continue;
        float dx=x+.5f-cx, dy=y+.5f-cy, a=dx*co+dy*si, b=dy*co-dx*si, d=hbox(a,b,w/2,h/2,r);
        if (d > .5f) continue;
        float mix=hclamp(b/h+.5f), light=hclamp(1.3f-fabsf(d+.8f));
        uint32_t rgb=0;
        for (int k=0;k<=16;k+=8) {
            float value=((top>>k)&255)*(1-mix)+((low>>k)&255)*mix;
            value+=(((rim>>k)&255)-value)*light*.8f;
            rgb|=(uint32_t)(value+.5f)<<k;
        }
        hput(x,y,rgb,alpha*hclamp(.5f-d)*hclamp(.5f-inside));
    }
}

static const float htile[3][2] = {{22,296},{335,297},{648,355}};        /* x, Breite */

static void hstatic(int charts, int cover, int vault, int chat)
{
    memset(hlayer,0,sizeof hlayer);
    hcard(&(HCard){HX,HY,HMID-HX,HH,14,{0x5A4933,0x46382A,0x3F3225,0x54422E},0xC79A5CA0u,1});
    hcard(&(HCard){648,HY,HR-648,HH,14,{0x2C2620,0x2B2520,0x2A231D,0x3A2E24},0x7A66503Cu,0});
    if (!chat) hcard(&(HCard){669,228,346,63,8,{0x47342D,0x44302B,0x4A352D,0x46312B},0x9A6D5C8Cu,0});
    hhalo(385,148,159,20,0x120C07,.55f);
    if (cover && !chat) hhalo(1062,138,178,17,0xC98C44,.42f);
    for (int i=0;i<3;i++) {
        const float *t=htile[i];
        hcard(&(HCard){t[0],HQ,t[1],HQH,10,{0x332B23,0x2C251F,0x2E2720,0x332A21},0x8A73586Cu,0});
        hcard(&(HCard){t[0]+11,HQ+11,32,32,7,{i?0x5E423C:0x7A6143,i?0x553A35:0x6B5439,i?0x4C3430:0x5F4A32,i?0x523A34:0x6A5338},0xE3B26C50u,0});
    }
    /* Kartenfaecher */
    const float one[]={htile[0][0]*1.5f,HQ*1.5f,htile[0][1]*1.5f,HQH*1.5f};
    static const uint32_t fan[4][2]={{0x8C6A48,0x5C452F},{0x9A6A55,0x674536},{0xA87358,0x744B3A},{0xBE8960,0x8A6143}};
    for (int i=0;i<4;i++) hslab(408+i*20,588+i*(i<2?-1:1)*1.5f,42,70,7,-.30f+i*.17f,fan[i][0],fan[i][1],0xF0C68A,.94f,one);
    /* Blockfeld, leicht gekippt */
    const float two[]={htile[1][0]*1.5f,HQ*1.5f,htile[1][1]*1.5f,HQH*1.5f};
    static const char blocks[5][7]={"..g...","..g.g.",".gr.gr",".r.g..","...rg."};
    for (int j=0;j<5;j++) for (int i=0;i<6;i++) {
        float a=(i-2.5f)*20.5f, b=(j-2)*20.5f;
        char k=blocks[j][i];
        hslab(886+a*.985f-b*.12f,570+b*.985f+a*.12f,18,18,3.5f,.12f,k=='g'?0xE9C683:k=='r'?0xA8655A:theme_surface(0x3B3129),
              k=='g'?0xB98B4A:k=='r'?0x7E4840:theme_surface(0x302821),k=='g'?0xFFE7B4:k=='r'?0xCB8A7C:theme_surface(0x54483B),k=='.'?.8f:1,two);
    }
    if (charts) {
        hcard(&(HCard){HC,HQ,HR-HC,HBOT-HQ,12,{0x332B23,0x30281F,0x3A2F25,0x46372A},0x8A73585Cu,0});
        for (int i=0;i<3;i++) for (int x=(int)((i<2?1034:1021)*1.5f); x<(i<2?1244:1257)*1.5f; x++)
            hput(x,(int)((i<2?443.5f+55*i:564)*1.5f),0xFFE4BC,.13f);
    }
    for (int i=0;i<vault;i++) hhalo(HX+i*HVP,HV,HVS,9,0xC98C44,.30f);
    if (s_welcome.px) {           /* das mitgelieferte Portrait, quadratisch um das Gesicht */
        static uint32_t cut[600*600];
        int left=(int)(.762f*s_welcome.w)-300, top=60;
        if (left+600<=s_welcome.w && top+600<=s_welcome.h) {
            for (int y=0;y<600;y++) memcpy(cut+y*600,s_welcome.px+(size_t)(top+y)*s_welcome.w+left,600*4);
            UiTexture whole={.px=cut,.w=600,.h=600}, small={0};
            if (!ui_texture_shrink(&whole,240,240,&small)) {
                memcpy(hface,small.px,sizeof hface);
                ui_texture_free(&small);
            }
        }
    }
}

static void hcompose(uint32_t *out, const uint32_t *back, const uint32_t *layer)
{
    for (int x=0;x<SCREEN_W;x++) {
        uint32_t p=layer[x];
        unsigned a=p>>24;
        out[x]=!a ? back[x] : a==255 ? p : blend(back[x],p&0xFFFFFF,a);
    }
}

/* Grund der Seite: nur bei neuem Hintergrund oder neuem Inhalt neu gerechnet. */
static void hground(const HomeView *v, int shift)
{
    static int flags=-1, design;
    static unsigned serial;
    int want=!!(v->charts || v->loading)+2*!v->branded+4*(v->recent ? v->recent : v->loading ? HOME_NEW : 0)+64*v->chat;
    int fresh=flags!=want || design!=theme_get();
    design=theme_get();
    if (fresh) { hstatic(want&1,want&2,want>>2&15,want>>6); flags=want; }
    if (!shift) {
        if (fresh || serial!=s_bg_serial)
            for (int j=HTOP;j<HEND;j++) hcompose(hflat[j-HTOP],s_bg+(size_t)j*SCREEN_W,hlayer[j]);
        serial=s_bg_serial;
        memcpy(hpage[HTOP],hflat,sizeof hflat);
        motion_draw(&hpage[0][0],&hlayer[0][0],0,HTOP,HEND);
        return;
    }
    /* Beim Rollen bleibt der Hintergrund stehen, die Seite laeuft darueber. */
    for (int j=HTOP+shift;j<HEND+shift;j++) {
        const uint32_t *back=s_bg+(size_t)(j-shift)*SCREEN_W;
        if (j<HEND) hcompose(hpage[j],back,hlayer[j]);
        else memcpy(hpage[j],back,sizeof hpage[j]);
    }
    motion_draw(&hpage[0][0],&hlayer[0][0],shift,HTOP+shift,HEND+shift);
}

/* ---- Bewegliche Teile ----------------------------------------------- */

static void hvinyl(int cx,int cy)
{
    float a=(hm.spinning%20000000ULL)*6.2831853f/20000000.f, co=cosf(a), si=sinf(a);
    const uint32_t label=theme_get() ? mix4(theme_bar(0)>>8,theme_bar(0)>>8,0xA87062,0x909090) & 0xFFFFFF : 0xA87062;
    for (int y=-108;y<108;y++) for (int x=0;x<108;x++) {
        int d=x*x+y*y;
        if (d>=11664) continue;
        float r=sqrtf((float)d);
        uint32_t *p=&s_back[(cy+y)*SCREEN_W+cx+x];
        if (r<36) {
            float beam=(co*x+si*y)/(r+1);
            int k=(int)(10*beam)+(r>33 ? -26 : 0);
            *p = r<5 ? 0xFF2A1E18u : 0xFF000000u|(uint32_t)((label>>16&255)+k)<<16|(uint32_t)((label>>8&255)+k)<<8|(uint32_t)((label&255)+k);
            continue;
        }
        float beam=(co*x+si*y)/r;
        beam*=beam; beam*=beam; beam*=beam;
        int k = r>106 ? 52 : 15+((int)(r*2)%7<2 ? 8 : 0)+(int)(beam*40);
        uint32_t c=0xFF000000u|(uint32_t)k<<16|(uint32_t)(k*.95f)<<8|(uint32_t)(k*.9f);
        *p = r>107 ? blend(*p,c&0xFFFFFF,128) : c;
    }
}

/* Preserve the lettering baked by the existing rewards renderer. */
static void hbadge(int level, int bx, int by)
{
    static int cached;
    static uint32_t badge[66][66];
    if (level != cached) {
        static uint32_t scratch[111][111];
        for (int i=0;i<111;i++) memset(hpage[i],0,sizeof scratch[i]);
        badge_labeled(level,0,0);
        for (int i=0;i<111;i++) {
            memcpy(scratch[i],hpage[i],sizeof scratch[i]);
            memset(hpage[i],0,sizeof scratch[i]);
        }
        scale_bilinear(&scratch[0][0],111,111,&badge[0][0],66,66);
        cached=level;
    }
    for (int j=0;j<66;j++) for (int i=0;i<66;i++) {
        uint32_t p=badge[j][i], *d=&hpage[by+j][bx+i];
        if (p>>24) *d=blend(*d,p&0xFFFFFF,p>>24);
    }
}

static void hfeature(const HomeView *v)
{
    const float x=43;
    const char *title=v->title;
    int size=ui_text_width(title,37)<=332 ? 37 : 28;
    ui_text(v->heading,x,156,14,HA,330);
    ui_text(title,x,size==37 ? 170 : 176,size,HT,332);
    ui_text(v->artist,x,213,18,HM,332);
    char meta[224];
    snprintf(meta,sizeof meta,"%s%s%s",v->meta,*v->meta && *v->stats ? " • " : "",v->stats);
    ui_text(meta,x,237,14,HM,332);
    float gx=x;
    if (!v->branded) {
        float f=hfocus(H_PLAY,160);
        soft_glow(x,267,108,30,15,11,(THEME_GLOW & ~255u)|70);
        ui_round_rect(x,267,108,30,15,HA);
        hring(x,267,108,30,15,f);
        ui_icon(UI_ICON_PLAY,x+13,274.5f,15,THEME_INK);
        ui_text(KZ_TR("Abspielen", "Play"),x+34,273,16,THEME_INK,72);
        gx+=122;
    }
    float k=hfocus(H_LIBRARY,160);
    if (k>0) ui_round_rect(gx,267,117,30,15,halpha(HA,.16f*k));
    ui_round_outline(gx,267,117,30,15,1,0xFFE4BC50u);
    hring(gx,267,117,30,15,k);
    ui_text_centered(KZ_TR("Zur Mediathek", "Open library"),gx+58.5f,273,16,HT);
    hvinyl(to_px(542),to_px(227.5f));
    for (int j=0;j<240;j++) {
        float a=12-fminf(j+.5f,240-j-.5f);
        int inset=a>0 ? (int)(12-sqrtf(144-a*a)+.5f) : 0;
        uint32_t *d=s_back+(222+j)*SCREEN_W+577;
        for (int i=inset;i<240-inset;i++) d[i]=hface[j*240+i]|0xFF000000u;
    }
    ui_round_outline(384.7f,148,160,160,8,.67f,0x7FE0C850u);
}

/* Umschalter der Karte; der Tastenhinweis nur, wenn Viereck hier auch wirkt. */
static void htoggle(const HomeView *v)
{
    const char *const name[2]={KZ_TR("Willkommen", "Welcome"),KZ_TR("Live-Chat", "Live chat")};
    const float w[2]={ui_text_width(name[0],14)+30,ui_text_width(name[1],14)+38};
    float x=669;
    ui_round_rect(x,128,w[0]+w[1],26,13,0x3E342CFFu);
    ui_round_outline(x,128,w[0]+w[1],26,13,1,0xFFE4BC40u);
    for (int i=0;i<2;x+=w[i++]) {
        const int on=i==v->chat;
        if (on) ui_round_rect(x,128,w[i],26,13,HA);
        ui_text(name[i],x+15,133,14,on ? THEME_INK : HT,0);
        if (i && !on && chat_card_news()) ui_round_rect(x+w[i]-17,137,8,8,4,0xCD463CFFu);
    }
    if (v->focus==H_LEVEL || v->focus==H_RESUME || v->focus==H_COVER)
        ui_key_hints(KZ_TR("Viereck  Wechseln", "Square  Switch"),x+12,133,1040);
}

static void hchat(const HomeView *v)
{
    const float x=669, w=568, y=289;
    chat_card_draw(x,174,w);
    if (v->listeners && chat_card_joined()) {
        char label[64];
        snprintf(label,sizeof label,KZ_TR("Hören gerade zu: %d", "Listening now: %d"),v->listeners);
        ui_text_right(label,x+w,133,13,HM);
        ui_circle(x+w-ui_text_width(label,13)-9,142,3,HA);
    }
    ui_round_rect(x,y,w,32,8,0x3E342CFFu);
    ui_round_outline(x,y,w,32,8,1,0xFFE4BC40u);
    hring(x,y,w,32,8,hfocus(H_LEVEL,160));
    ui_text(chat_card_joined() ? KZ_TR("Zum Live-Chat im Radio", "Open live chat in Radio") : KZ_TR("Im Radio mitmachen", "Join in Radio"),x+14,y+8,14,HT,480);
    ui_icon(UI_ICON_RIGHT,x+w-27,y+9,14,HA);
}

static void hwelcome(const HomeView *v)
{
    htoggle(v);
    if (v->chat) { hchat(v); return; }
    const float x=669;
    ui_text(v->date,x,163,14,HM,370);
    ui_text(KZ_TR("Willkommen zurück", "Welcome back"),x,177,33,HT,380);
    hbadge(v->level,to_px(678),to_px(237));
    ui_text(v->level_text,x+62,236,17,HT,130);
    ui_text_right(v->xp,1002,237,14,HT);
    ui_round_rect(x+62,259,271,5,2.5f,0x6B5548FFu);
    float k=v->still ? 1 : hease(helapsed(hm.entered)/400);
    if (k*v->fill > .001f) mini_seek_fill(x+62,259,271,5,k*v->fill,theme_bar(0),theme_bar(1));
    ui_text(v->next,x+62,267,12,HM,170);
    ui_text_right("999 LEVEL SYSTEM",1002,267,12,HM);
    hring(x,228,346,63,8,hfocus(H_LEVEL,160));
    if (v->resumable) {
        float f=hfocus(H_RESUME,160);
        ui_round_rect(x,300,346,26,13,halpha(0xFFE9CC00u,.08f+.08f*f));
        ui_round_outline(x,300,346,26,13,1,0xFFE4BC40u);
        hring(x,300,346,26,13,f);
        ui_icon(UI_ICON_PLAY,x+13,307,12,HA);
        ui_text(v->resume,x+32,305,14,HT,302);
    }
    if (v->branded) return;                         /* ohne Bild zeichnet hcover die Platte */
    float f=hfocus(H_COVER,180), size=178*(1+(v->still ? 0 : .03f*f)), cx=1151, cy=227;
    hcover(v,HS_HERO,cx-size/2,cy-size/2,size,12);
    hring(cx-size/2,cy-size/2,size,size,8,f);
}

static void hquick(const HomeView *v)
{
    const UiIcon icons[]={UI_ICON_CARDS,UI_ICON_GRID,UI_ICON_CROWN};
    for (int i=0;i<3;i++) {
        const float x=htile[i][0], w=htile[i][1], k=hfocus(H_QUICK+i,160);
        if (k>0) {
            ui_round_rect(x,HQ,w,HQH,10,halpha(0xB98242FFu,.36f*k));
            hring(x,HQ,w,HQH,10,k);
        }
        ui_icon(icons[i],x+18,HQ+18,18,0xF0CB8CFFu);
        ui_text(v->quick[i],x+54,HQ+8.5f,17,HT,i==2 ? 170 : 160);
        ui_text(v->details[i],x+54,HQ+28.5f,13,HM,i==2 ? 190 : 152);
        if (i==2 && *v->cup) {
            float cw=ui_text_width(v->cup,13)+16;
            ui_round_rect(x+w-12-cw,HQ+17,cw,20,10,0xC9964C38u);
            ui_round_outline(x+w-12-cw,HQ+17,cw,20,10,1,0xE6B56690u);
            ui_text_centered(v->cup,x+w-12-cw/2,HQ+19,13,HT);
        }
    }
}

static void hrecent(const HomeView *v)
{
    if (!v->recent && !v->loading) return;
    ui_icon(UI_ICON_STAR,HX,423,15,HA);
    ui_text(KZ_TR("Neu im Vault", "New in the Vault"),HX+21,420,17,HT,350);
    for (int i=0;i<(v->recent ? v->recent : HOME_NEW);i++) {
        const VaultSong *s=v->songs[HS_NEW+i];
        float f=hfocus(H_RECENT+i,160), k=v->still ? 0 : hfocus(H_RECENT+i,180);
        float tile=HVS*(1+.03f*k), x=HX+i*HVP, y=HV;
        if (!s) { hpanel(x,y,HVS,HVS,7,HE); continue; }
        float left=x-1.8f*k, top=y-1.8f*k;
        hcover(v,HS_NEW+i,left,top,tile,10);
        hring(left,top,tile,tile,7,f);
        if (s->categories & (1u<<VAULT_UNRELEASED)) {
            ui_round_rect(left+5,top+tile-20,65,15,4,0x2A211AE8u);
            ui_text_centered("UNRELEASED",left+37.5f,top+tile-19,10,HT);
        }
        float a=hfocus(H_RECENT+i,120);
        if (a>0) {
            ui_circle(left+tile-17,top+tile-17,12,halpha(HA,a));
            ui_icon(UI_ICON_PLAY,left+tile-23,top+tile-24,14,halpha(THEME_INK,a));
        }
        char line[80];
        const char *day=*s->date ? s->date : s->era;
        snprintf(line,sizeof line,"%s%s%s",day,*day && *s->duration ? " · " : "",s->duration);
        ui_text(s->title,x,573,14,HT,HVP-12);
        ui_text(line,x,589,12,HM,HVP-12);
    }
}

static void hcharts(const HomeView *v)
{
    if (!v->charts && !v->loading) return;
    const int w=HR-HC;
    ui_text(KZ_TR("Charts · Heute", "Charts · Today"),HC+14,HQ+11,17,HT,w-28);
    for (int i=0;i<(v->charts ? v->charts : HOME_TOP);i++) {
        float y=394+i*55;
        const VaultSong *s=v->songs[HS_CHART+i];
        if (!s) { hpanel(HC+11,y,w-22,46,6,HE); continue; }
        float k=hfocus(H_CHART+i,160);
        if (k>0) ui_round_rect(HC+7,y,w-14,46,7,halpha(0xB98242FFu,.32f*k));
        hring(HC+7,y,w-14,46,7,k);
        float age=helapsed(hm.charts_at)-(v->still?0:25*i);
        const char *rank=v->ranks[i];
        if (!v->still && age<300 && rank[0]>='1' && rank[0]<='3' && !rank[1]) {
            static const char *const numbers[]={"0","1","2","3"};
            rank=numbers[(int)lroundf(hease(age/300)*(rank[0]-'0'))];
        }
        ui_text(rank,HC+14,y+8,25,HA,28);
        hcover(v,HS_CHART+i,HC+41,y+5.5f,35,8);
        ui_text(s->title,HC+86,y+5,14,HT,w-98);
        ui_text(*v->plays[i]?v->plays[i]:s->era,HC+86,y+23.5f,13,HM,w-98);
    }
    if (!v->charts) return;
    float k=hfocus(H_ALL,160);
    if (k>0) ui_round_rect(HC+8,569,w-16,32,8,halpha(0xB98242FFu,.32f*k));
    hring(HC+8,569,w-16,32,8,k);
    const char *all=KZ_TR("Alle Charts", "All charts");
    float tw=ui_text_width(all,14), ax=HC+w/2+tw/2+2;
    ui_text(all,HC+w/2-tw/2-9,577,14,HA,0);
    ui_rect(ax,585.3f,10,1.3f,HA);
    for (int i=0;i<8;i++) {
        ui_rect(ax+9-i*.5f,585.3f-i*.5f,1.3f,1.3f,HA);
        ui_rect(ax+9-i*.5f,585.3f+i*.5f,1.3f,1.3f,HA);
    }
}

/* Cache a flattened previous preview, never a pointer into recycled tiles. */
static void hlibrary(const HomeView *v)
{
    const char *const labels[VAULT_CATEGORIES]={KZ_TR("Alle Titel", "All tracks"),"Unreleased","Stems",KZ_TR("Studio-Sessions", "Studio sessions"),
        KZ_TR("Released", "Released"),"Remasters",KZ_TR("Sonstiges", "Other")};
    ui_text(KZ_TR("Mediathek", "Library"),HX,342,25,HT,360);
    ui_text_right("juicewrld.io",HR,354,12,HM);
    float tx=HX;
    for (int i=0;i<VAULT_CATEGORIES;i++) {
        const char *name=labels[i];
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
        ui_round_rect(HX,y,HW-260,31,6,i==row && v->row>=0 ? 0x5A4530FFu : HE);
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
    hpanel(left,410,240,201,10,HP);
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
            dst[i]=blend(j-hshift>=0 && j-hshift<SCREEN_H ? s_bg[(size_t)(j-hshift)*SCREEN_W+i] : 0xFF000000u|theme_surface(THEME_BG>>8),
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
    hshift=shift;
    hground(v,shift);
    if (shift<to_px(HY+HH)-HTOP) {
        hfeature(v);
        hwelcome(v);
    }
    hquick(v);
    hrecent(v);
    hcharts(v);
    if (shift) {
        s_back=&hpage[HSCROLL][0];
        hlibrary(v);
    }
    s_back=screen;
    if (helapsed(hm.entered)<220) {
        henter(0,104,640,344,0);
        henter(640,104,1280,344,1);
        henter(0,344,326,414,2);
        henter(326,344,640,414,3);
        henter(640,344,1011,414,4);
        henter(0,414,1011,608,5);
        henter(1011,344,1280,614,5);
    }
    for (int y=HTOP;y<HEND;y++)
        memcpy(screen+(size_t)y*SCREEN_W,hpage[y+shift],SCREEN_W*4);
}

#ifdef KZ_PREVIEW
size_t home_texture_bytes(void)
{
    return sizeof hpage+sizeof hlayer+sizeof hflat+sizeof hprev+sizeof hface+sizeof hlarge+sizeof hmedium+sizeof hsmall+
           4ull*s_welcome.w*s_welcome.h;
}
int home_hint_bounds(int *right,int *gap) { *right=hint_right; *gap=hint_gap; return hint_right > 0; }
int home_rail_bottom(void) { return to_px(HBOT); }
#endif
