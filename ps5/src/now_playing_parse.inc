/* Shared with Player and Show. Do not retain pointers into the HTTP body. */
static const char *array_item(const char *p, const char *end, const char **next)
{
    if (!p || p>=end || (*p!='[' && *p!=',')) return NULL;
    p=js_ws(p+1,end);
    if (p>=end || *p!='{') return NULL;
    *next=js_skip_value(p,end);
    return *next && (*next)[-1]=='}' ? p : NULL;
}

static int read_words(Page *p, Line *line, const char *a, const char *end, char *buf)
{
    const char *next, *w;
    int start=-1, last=-1, build=!*line->text;
    size_t cursor=0;
    line->word=p->word_count;
    while (p->word_count<NP_WORDS && (w=array_item(a,end,&next))) {
        a=js_ws(next,end);
        int t=millis(w,next,"startMs");
        const char *s=js_field(w,next,"text");
        if (!s) s=js_field(w,next,"word");
        if (t<0 || t<last || !s || !js_string(s,next,buf,next-s)) continue;
        char *token=buf;
        while (space(*token)) ++token;
        size_t n=strlen(token);
        while (n && space(token[n-1])) token[--n]=0;
        if (!n) continue;
        if (build) {
            if (cursor+n+1>=sizeof line->text) break;
            if (cursor) line->text[cursor++]=' ';
            memcpy(line->text+cursor,token,n+1);
        } else {
            const char *at=strstr(line->text+cursor,token);
            if (!at) continue;
            cursor=(size_t)(at-line->text);
        }
        if (start<0) start=t;
        p->words[p->word_count++]=(NpWord){t,(unsigned short)cursor,(unsigned short)(cursor+n)};
        ++line->words;
        last=t;
        cursor+=n;
    }
    return start;
}

static void add_section(Page *p,const char *s,const char *end,int time)
{
    char name[96], label[100];
    if (!s || !js_string(s,end,name,sizeof name) || !*name) return;
    if (*name=='[') snprintf(label,sizeof label,"%s",name);
    else snprintf(label,sizeof label,"[%s]",name);
    append(p,label,time,0);
}

static int parse_rows(Page *p,const char *a,const char *end,char *buf,int timed)
{
    const char *next,*row;
    int real=0;
    while (p->count<LIMIT && (row=array_item(a,end,&next))) {
        a=js_ws(next,end);
        int t=millis(row,next,"startMs");
        const char *s=js_field(row,next,"text");
        const char *words=js_field(row,next,"words");
        if (!words) words=js_field(row,next,"wordTimings");
        if (timed && t<0 && !words) continue;
        int n=p->count;
        if (s && js_string(s,next,buf,next-s)) append(p,buf,0,0);
        if (n==p->count && words) p->lines[p->count++]=(Line){0};
        if (n==p->count) continue;
        Line *line=&p->lines[n];
        int wt=read_words(p,line,words,next,buf);
        if (t<0) t=wt;
        if (!*line->text || (timed && t<0)) { p->count=n; continue; }
        line->start=timed ? t : 0;
        int finish=millis(row,next,"endMs");
        line->end=finish>line->start ? finish : 0;
        const char *section=js_field(row,next,"section");
        if (section && p->count<LIMIT) {
            add_section(p,section,next,line->start);
            if (p->count>n+1) {
                Line tmp=*line;
                *line=p->lines[n+1];
                p->lines[n+1]=tmp;
            }
        }
        ++real;
    }
    return real;
}

static int structured(Page *p,const char *obj,const char *end,char *buf,int timed)
{
    p->count=p->word_count=0;
    const char *sections=js_field(obj,end,"sections");
    const char *rows=js_field(obj,end,"lines");
    int n=parse_rows(p,rows,end,buf,timed);
    const char *part,*next;
    while (p->count<LIMIT && (part=array_item(sections,end,&next))) {
        sections=js_ws(next,end);
        int t=millis(part,next,"startMs"), before=p->count;
        const char *label=js_field(part,next,"name");
        if (!label) label=js_field(part,next,"label");
        if (!label) label=js_field(part,next,"title");
        if (n && !js_field(part,next,"lines") && timed && t<0) continue;
        add_section(p,label,next,t>0 && timed ? t : 0);
        int first_row=p->count;
        if (!rows)
            n+=parse_rows(p,js_field(part,next,"lines"),next,buf,timed);
        if (timed && t<0 && before<first_row && first_row<p->count)
            p->lines[before].start=p->lines[first_row].start;
    }
    if (!n) p->count=0;
    return n;
}

static enum State vault_lines(Page *p,const char *obj,const char *stop,char *buf)
{
    const char *end=js_skip_value(obj,stop);
    if (!end) return ERROR_FETCH;
    if (*obj=='"') {
        if (!js_string(obj,end,buf,end-obj+1)) return ERROR_FETCH;
        split(p,buf,1);
        if (p->count) return SYNCED;
        js_string(obj,end,buf,end-obj+1);
        split(p,buf,0);
        return p->count ? PLAIN : EMPTY;
    }
    if (*obj!='{') return EMPTY;
    int plain=js_field(obj,end,"synced") && !flag(obj,end,"synced");
    if (structured(p,obj,end,buf,1) && (!plain || p->word_count)) return SYNCED;
    p->count=p->word_count=0;
    const char *s=js_field(obj,end,"lrc");
    if (!s) s=js_field(obj,end,"syncedLyrics");
    if (s && js_string(s,end,buf,end-s)) split(p,buf,1);
    if (p->count) return SYNCED;
    s=js_field(obj,end,"plain");
    if (!s) s=js_field(obj,end,"text");
    if (s && js_string(s,end,buf,end-s)) split(p,buf,1);
    if (p->count) return SYNCED;
    if (structured(p,obj,end,buf,0)) return PLAIN;
    if (s && js_string(s,end,buf,end-s)) split(p,buf,0);
    return p->count ? PLAIN : EMPTY;
}
