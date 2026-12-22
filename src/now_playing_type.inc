/* Physical pixels. Build the glyph atlas at layout time, never rasterize
 * a newly visible line during a scroll. Figtree's em is the CSS font size. */
enum { NP_GLYPHS=1024, NP_GW=44, NP_GH=44 };
typedef struct {
    uint32_t cp;
    int style, x, y, w, h;
    float advance;
    uint8_t mask[NP_GW*NP_GH];
} NpGlyph;
typedef struct { unsigned short glyph, byte; float x; } NpLetter;
typedef struct {
    NpLetter letters[388];
    int n, split, label, y;
    float width[2], fit[2];
} NpRow;
static NpGlyph np_glyph[NP_GLYPHS];
static int np_ng;
static NpRow np_rows[NP_LIMIT], np_title, np_meta, np_brand, np_brow, np_empty;
static int np_height;

static int np_get_glyph(uint32_t cp,int style)
{
    for (int i=0;i<np_ng;i++)
        if (np_glyph[i].cp==cp && np_glyph[i].style==style) return i;
    if (np_ng==NP_GLYPHS) return 0;
    int id=np_ng++;
    NpGlyph *g=&np_glyph[id];
    g->cp=cp; g->style=style;
    const stbtt_fontinfo *f=style==30 || style==14 || style==11 ?
        (s_display_data ? &s_display : &s_font) : (s_medium_data ? &s_medium : &s_font);
    int adv,lsb,x1,y1;
    float scale=stbtt_ScaleForMappingEmToPixels(f,(float)style);
    stbtt_GetCodepointHMetrics(f,(int)cp,&adv,&lsb);
    g->advance=scale*adv+(style==11 ? 1.32f : style==12 ? 1.f : 0);
    stbtt_GetCodepointBitmapBox(f,(int)cp,scale,scale,&g->x,&g->y,&x1,&y1);
    g->w=x1-g->x; g->h=y1-g->y;
    if (g->w>NP_GW || g->h>NP_GH) g->w=g->h=0;
    if (g->w && g->h)
        stbtt_MakeCodepointBitmap(f,g->mask,g->w,g->h,NP_GW,scale,scale,(int)cp);
    return id;
}

static void np_shape(NpRow *r,const char *s,int style,int cap,int wrap)
{
    int space_at=0;
    const char *p=s;
    r->n=r->split=0;
    r->fit[0]=r->fit[1]=1;
    r->width[0]=r->width[1]=0;
    r->label=style==12;
    while (*p && r->n<384) {
        int byte=(int)(p-s);
        uint32_t cp=utf8_next(&p);
        if (r->label && cp>='a' && cp<='z') cp-=32;
        int idx=np_get_glyph(cp,style);
        NpGlyph *g=&np_glyph[idx];
        if (cp==' ') space_at=r->n+1;
        if (!r->split && wrap && r->width[0]+g->advance>cap) {
            r->split=space_at>0 && space_at<=r->n ? space_at : r->n;
            float base=r->split<r->n ? r->letters[r->split].x : r->width[0];
            r->width[1]=r->width[0]-base;
            r->width[0]=base;
            for (int i=r->split;i<r->n;i++) r->letters[i].x-=base;
        }
        int part=!!r->split;
        r->letters[r->n++]=(NpLetter){(unsigned short)idx,(unsigned short)byte,r->width[part]};
        r->width[part]+=g->advance;
    }
    if (style==30 && r->width[1]>cap) {
        int dots=np_get_glyph(0x2026,style);
        while (r->n>r->split && r->width[1]+np_glyph[dots].advance>cap)
            r->width[1]=r->letters[--r->n].x;
        r->letters[r->n++]=(NpLetter){(unsigned short)dots,0,r->width[1]};
        r->width[1]+=np_glyph[dots].advance;
    }
    for (int i=0;i<2;i++) if (r->width[i]>cap) r->fit[i]=cap/r->width[i];
}

static void np_typeset(const NowPlaying *v)
{
    np_ng=0;
    if (!s_font_ok) return;
    np_get_glyph('?',26);
    np_shape(&np_brow,"NOW PLAYING",11,220,0);
    np_shape(&np_brand,"JuiceBox",14,220,0);
    np_shape(&np_empty,KZ_TR("Keine Lyrics für diesen Titel", "No lyrics for this track"),14,650,0);
    np_shape(&np_title,v->title,30,380,1);
    np_shape(&np_meta,v->subtitle,13,420,0);
    np_height=0;
    for (int i=0;i<v->lyrics.count;i++) {
        const char *s=v->lyrics.lines[i].text;
        int label=*s=='[' && s[strlen(s)-1]==']';
        NpRow *r=&np_rows[i];
        np_shape(r,s,label ? 12 : 26,700,1);
        r->y=np_height;
        np_height+=(label ? 46 : 72)+(r->split ? 40 : 0);
    }
}

/* At most two visual rows. Byte positions survive wrapping and UTF-8. */
static void np_print(const NpRow *r,int x,int baseline,int part,float scale,
                     uint32_t ink,unsigned opacity,float fill,int panel)
{
    int first=part ? r->split : 0, end=part || !r->split ? r->n : r->split;
    float sx=scale*r->fit[part];
    int boundary=x+(int)(fill*sx);
    for (int k=first;k<end;k++) {
        const NpGlyph *g=&np_glyph[r->letters[k].glyph];
        if (!g->w || !g->h) continue;
        int left=x+(int)lrintf((r->letters[k].x+g->x)*sx);
        int top=baseline+(int)lrintf(g->y*scale);
        int w=(int)lrintf(g->w*sx),h=(int)lrintf(g->h*scale);
        if (left<0 || left+w>SCREEN_W || top<0 || top+h>NP_BOTTOM || !w || !h) continue;
        for (int j=0;j<h;j++) {
            int y=top+j;
            unsigned alpha=opacity;
            if (panel) {
                int edge=y-NP_TOP < NP_BASE-y ? y-NP_TOP : NP_BASE-y;
                if (edge<=0) continue;
                if (edge<64) alpha=alpha*edge/64;
            }
            const uint8_t *mask=g->mask+(j*g->h/h)*NP_GW;
            uint32_t *dst=s_back+y*SCREEN_W+left;
            for (int i=0;i<w;i++) {
                unsigned a=mask[w==g->w ? i : i*g->w/w];
                if (a) dst[i]=blend(dst[i],left+i<boundary ? NP_GREEN : ink,(a*alpha+127)/255);
            }
        }
    }
}

static float np_fill(const NowPlaying *v,int row,int part)
{
    if (v->still || row!=v->active) return 0;
    const NpLine *l=&v->lyrics.lines[row];
    const NpRow *r=&np_rows[row];
    int first=part ? r->split : 0,end=part || !r->split ? r->n : r->split;
    /* Radio-Position ist Server-geschaetzt, nie exakt genug fuer Wort-fuer-Wort:
     * aktive Zeile beim Live-Hoeren komplett markieren statt wortweise einzufaerben. */
    if (v->radio) return r->width[part];
    float fill=0;
    int k=first;
    for (int i=0;i<l->words;i++) {
        const NpWord *word=&v->lyrics.words[l->word+i];
        double age=v->position*1000-word->start;
        if (age<0) break;
        while (k<end && r->letters[k].byte<word->from) ++k;
        if (k==end) break;
        if (r->letters[k].byte>=word->to) continue;
        float start=r->letters[k].x;
        while (k<end && r->letters[k].byte<word->to) ++k;
        float stop=k==end ? r->width[part] : r->letters[k].x;
        fill=start+(stop-start)*np_unit((float)age/80);
    }
    return fill;
}
