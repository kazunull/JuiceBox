/* One worker for all lyric consumers. Jobs own a copy of the key, never
 * a pointer into a queue that may be replaced during a network request. */
#ifdef KZ_PREVIEW
#define NP_DIR "build/preview/lyrics-"
#else
#define NP_DIR JB_DATA_DIR "/lyrics-"
#endif
enum { NP_SLOTS=8, NP_TTL=86400 };
typedef struct {
    char key[258];
    uint64_t used, until;
    unsigned serial;
    Page data;
} LyricSlot;
static LyricSlot slots[NP_SLOTS];
static char job_key[258];
static int prefetch_job;
static unsigned sequence;
static uint64_t job_ttl;

static void lyric_key(const ApiTrack *t,char *out)
{
    *out=0;
    if (!t) return;
    if (*t->vault_id && !strpbrk(t->vault_id,"/\\?#\r\n")) snprintf(out,258,"@%s",t->vault_id);
    else if (*t->title && !strpbrk(t->title,"/\\@\r\n"))
        snprintf(out,258,"?%s",t->title);
}

static LyricSlot *lookup(const char *key)
{
    if (!*key) return NULL;
    uint64_t now=sceKernelGetProcessTime();
    for (int i=0;i<NP_SLOTS;i++) {
        if (slots[i].until>now && !strcmp(slots[i].key,key)) {
            slots[i].used=now;
            return &slots[i];
        }
    }
    return NULL;
}

static void publish(void)
{
    int k=0;
    for (int i=0;i<NP_SLOTS;i++) {
        if (!strcmp(slots[i].key,job_key)) { k=i; break; }
        if (slots[i].used<slots[k].used) k=i;
    }
    LyricSlot *s=&slots[k];
    strcpy(s->key,job_key);
    s->data=pending;
    s->used=sceKernelGetProcessTime();
    s->until=s->used+(pending.state==ERROR_FETCH ? 60000000ULL : job_ttl);
    s->serial=++sequence;
}

static void lyric_path(const char *key,char path[96])
{
    uint64_t hash=1469598103934665603ULL;
    for (const unsigned char *p=(const unsigned char *)key; *p; ++p)
        hash=(hash^*p)*1099511628211ULL;
    snprintf(path,96,NP_DIR "%016llx.json",(unsigned long long)hash);
}

static void save_lyrics(const char *json,size_t size)
{
    char path[96];
    const char *tmp=NP_DIR "write.tmp";
    time_t now=time(NULL);
    if (now<=0 || !size || size>MAX_BODY) return;
    lyric_path(job_key,path);
    FILE *f=fopen(tmp,"wb");
    if (!f) return;
    int ok=fprintf(f,"NP1 %lld %u\n",(long long)now,(unsigned)size)>0 &&
           fwrite(json,1,size,f)==size;
    if (fclose(f)) ok=0;
#ifdef KZ_PREVIEW
    if (ok) remove(path);
#endif
    if (!ok || rename(tmp,path)) remove(tmp);
}

static enum State decode_reply(char *json,size_t size)
{
    if (!json || !size || size>MAX_BODY) return ERROR_FETCH;
    char *buf=malloc(size+1);
    pending.count=pending.word_count=0;
    enum State state=buf ? parse(&pending,json,json+size,buf) : ERROR_FETCH;
    free(buf);
    return state;
}

static int read_lyrics(void)
{
    char path[96],header[64];
    lyric_path(job_key,path);
    FILE *f=fopen(path,"rb");
    if (!f) return 0;
    long long stamp;
    unsigned size;
    time_t now=time(NULL);
    int ok=0;
    if (fgets(header,sizeof header,f) &&
        sscanf(header,"NP1 %18lld %8u",&stamp,&size)==2 && size && size<=MAX_BODY &&
        stamp>0 && stamp<=now && now-stamp<NP_TTL) {
        char *data=malloc(size);
        if (data && fread(data,1,size,f)==size && fgetc(f)==EOF && !ferror(f)) {
            pending.state=decode_reply(data,size);
            ok=pending.state!=ERROR_FETCH;
            job_ttl=(NP_TTL-(now-stamp))*1000000ULL;
        }
        free(data);
    }
    fclose(f);
    return ok;
}

static void normalize(char *s)
{
    char *d=s;
    for (unsigned char *p=(unsigned char *)s; *p; ++p)
        if (*p>=128 || isalnum(*p)) *d++=(char)tolower(*p);
    *d=0;
}

static int match_id(const char *json,size_t size,char id[120],int loose)
{
    const char *end=json+size,*obj=js_ws(json,end);
    const char *stop=js_skip_value(obj,end);
    if (!stop || js_ws(stop,end)!=end || *obj!='{') return -1;
    const char *a=js_field(obj,stop,"data"), *row, *next;
    if (a && *a=='{') {
        const char *songs=js_field(a,stop,"songs");
        a=songs ? songs : js_field(a,stop,"results");
    }
    char wanted[258];
    char wanted_raw[258];
    strcpy(wanted,job_key+1);
    strcpy(wanted_raw,wanted);
    normalize(wanted);
    if (!*wanted) return 0;
    while ((row=array_item(a,stop,&next))) {
        a=js_ws(next,stop);
        const char *item=js_field(row,next,"song");
        if (!item) item=row;
        const char *t=js_field(item,next,"title"), *v=js_field(item,next,"id");
        char title[512],candidate[121];
        if (!t || !v || !js_string(t,next,title,sizeof title) ||
            !js_string(v,next,candidate,sizeof candidate)) continue;
        normalize(title);
        if (strcmp(title,wanted) && loose) {                 /* zweiter Versuch ohne Klammerzusaetze */
            char bare[258];
            strcpy(bare,wanted_raw);
            bare[strcspn(bare,"([")]=0;
            normalize(bare);
            char other[512];
            if (!js_string(t,next,other,sizeof other)) continue;
            other[strcspn(other,"([")]=0;
            normalize(other);
            if (*bare && !strcmp(bare,other)) snprintf(title,sizeof title,"%s",wanted);
        }
        if (strcmp(title,wanted) || !*candidate || strlen(candidate)>=120 ||
            strpbrk(candidate,"/\\?#\r\n")) continue;
        strcpy(id,candidate);
        return 1;
    }
    return 0;
}

static int resolve_id(char id[120])
{
    char query[780],url[860],*json=NULL;
    size_t size=0;
    net_url_encode(job_key+1,query,sizeof query);
    snprintf(url,sizeof url,TRACKER_BASE_URL "/search?q=%s",query);
    int rc=net_get(url,&json,&size,MAX_BODY);
    int found=rc==-404 ? 0 : rc || !json || !size ? -1 : match_id(json,size,id,0);
    if (!found && json) found=match_id(json,size,id,1);
    free(json);
    return found;
}

static void fetch_lyrics(uint64_t *deadline)
{
    static const char empty[]="{\"data\":null}";
    char id[120],quoted[364];
    job_ttl=NP_TTL*1000000ULL;
    if (pending.vault && read_lyrics()) return;
    job_ttl=NP_TTL*1000000ULL;
    *deadline=sceKernelGetProcessTime()+1000000;
    if (pending.vault && job_key[0]=='?') {
        int found=resolve_id(id);
        if (found<=0) {
            pending.state=found<0 ? ERROR_FETCH : EMPTY;
            if (!found) save_lyrics(empty,sizeof empty-1);
            return;
        }
        net_url_encode(id,quoted,sizeof quoted);
        snprintf(request,sizeof request,TRACKER_BASE_URL "/songs/%s/lyrics",quoted);
        uint64_t now=sceKernelGetProcessTime();
        if (now<*deadline) sceKernelUsleep((unsigned)(*deadline-now));
        *deadline=sceKernelGetProcessTime()+1000000;
    }
    char *json=NULL;
    size_t size=0;
    int rc=net_get(request,&json,&size,MAX_BODY);
    pending.state=rc==-404 || (!rc && !size) ? EMPTY :
                  rc ? ERROR_FETCH : decode_reply(json,size);
    if (pending.vault) {
        if (pending.state==EMPTY) save_lyrics(empty,sizeof empty-1);
        else if (pending.state==SYNCED || pending.state==PLAIN) save_lyrics(json,size);
    }
    free(json);
}

NpLyrics lyrics_overlay(const ApiTrack *t)
{
    char key[258];
    lyric_key(t,key);
    LyricSlot *s=lookup(key);
    if (!s) return (NpLyrics){.loading=!!*key};
    Page *p=&s->data;
    int n=p->state==SYNCED || p->state==PLAIN ? p->count : 0;
    return (NpLyrics){p->lines,p->words,s->serial,n,p->state==SYNCED,0};
}
