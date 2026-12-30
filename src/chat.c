#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <ps5.h>
#include "chat.h"
#include "chat_net.h"
#include "cloud.h"
#include "i18n.h"
#include "level.h"
#include "log.h"
#include "theme.h"
#include "ui.h"

#ifdef KZ_PREVIEW
#define CHAT_DIR "build/preview/"
#else
#define CHAT_DIR JB_DATA_DIR "/"
#endif
#define ACCOUNT CHAT_DIR "chat_account.txt"
#define SERVER CHAT_DIR "chat_server.txt"
#define SEEN CHAT_DIR "chat_seen.txt"
#define CT(de,en) KZ_TR(de,en)

typedef struct { long long id, stamp; int level; char name[17], text[641]; int crown; } ChatLine;
enum ChatOp { IDLE, REGISTER_NAME, FETCH, SEND_TEXT, REPORT };
static struct ChatState {
    char origin[272], token[65], muted[50][17];
    ChatLine rows[50];
    int count, selected, mute_count, keyboard;
    int key, shift, registered, selecting;
    int page, spaced, word;    /* Tastenseite; Leerzeichen kam vom Vorschlag; Beginn des letzten Worts */
    int suggest_count;
    char suggest[3][24];
    unsigned revision;
    long long anchor;          /* unterste Nachricht beim Zurueckblaettern, 0 = neueste */
    int older;                 /* oberhalb ist noch etwas verborgen */
    char input[641];
    enum ChatOp pending;
    char body[1401];
    const char *notice;
    uint64_t next, notice_until;
} chat;

/* Only the worker touches this snapshot between start and join. */
static struct {
    enum ChatOp op;
    char origin[272], token[65], body[1401], response[40000];
    ChatLine rows[50];
    int count, status;
} job;
/* Ueberlebt den Wechsel zwischen Radio und Startseite, chat selbst wird dabei geleert. */
static struct {
    ChatLine line;             /* neueste Nachricht, auf eine Zeile gekuerzt; id 0 = keine */
    long long seen, stored;    /* im Radio gelesen bis hier; stored steht in der Datei, -1 = keine Datei, -2 = nicht geladen */
    long long shown;           /* auf der Startseite gezeigt bis hier */
    int unread, loaded;
    int full, more;            /* full: Antwort mit den letzten 50, es koennen mehr sein; more: alle davon neu */
} latest = {.stored=-2};
static pthread_t chat_thread;
static int running_chat, discard_chat, chat_done;
static unsigned revision;

static int valid_name(const char *s)
{
    size_t n = strlen(s);
    return n>=3 && n<=16 && strspn(s,CHAT_NAME_CHARS)==n;
}

static int valid_token(const char *s)
{
    return strlen(s)==64 && strspn(s,"0123456789abcdef")==64;
}

/* Return bytes in a single printable UTF-8 scalar, or zero on invalid input. */
static int scalar(const char *s)
{
    unsigned c = (unsigned char)*s;
    if (c<128) return c>=32 && c!=127;
    if (c<194 || c>244) return 0;
    int n = c<224 ? 2 : c<240 ? 3 : 4;
    unsigned cp = c & (127u>>n);
    for (int i=1;i<n;i++) {
        unsigned b = (unsigned char)s[i];
        if ((b&192)!=128) return 0;
        cp = cp*64+(b&63);
    }
    if (cp<160 || (n==3 && cp<2048) || (n==4 && cp<65536) || cp>0x10ffff ||
        (cp>=0xd800 && cp<=0xdfff) || (cp>=0x2028 && cp<=0x202e) ||
        (cp>=0x2066 && cp<=0x2069)) return 0;
    return n;
}

/* The paired server emits compact UTF-8 JSON with fixed field order. Reject
 * unknown encodings and incomplete pages before replacing any visible data. */
static int literal(const char **p, const char *s)
{
    size_t n = strlen(s);
    if (strncmp(*p,s,n)) return 0;
    *p += n;
    return 1;
}

static int quoted(const char **p, char *out, size_t cap, int limit)
{
    if (!literal(p,"\"")) return 0;
    while (**p!='"') {
        if (**p=='\\') {
            (*p)++;
            if (!**p || !strchr("\"\\/",**p)) return 0;
        }
        int n = scalar(*p);
        if (!n || n>=cap || !limit--) return 0;
        memcpy(out,*p,n);
        out += n;
        cap -= n;
        *p += n;
    }
    *out = 0;
    (*p)++;
    return 1;
}

static long long positive(const char **p)
{
    long long value = 0;
    if (**p=='0') return 0;
    while (**p>='0' && **p<='9') {
        int d = *(*p)++-'0';
        if (value>(INT64_MAX-d)/10) return 0;
        value = value*10+d;
    }
    return value;
}

static int parse_chat(void)
{
    const char *p = job.response;
    if (job.op==REGISTER_NAME)
        return literal(&p,"{\"token\":") && quoted(&p,job.token,65,64) &&
               valid_token(job.token) && !strcmp(p,"}");
    if (job.op==SEND_TEXT) return literal(&p,"{\"id\":") && positive(&p) && !strcmp(p,"}");
    if (job.op==REPORT) return !strcmp(p,"{}");
    if (!literal(&p,"{\"messages\":[")) return 0;
    job.count = 0;
    long long last = 0;
    while (*p!=']') {
        if (job.count==50 || (job.count && !literal(&p,","))) return 0;
        ChatLine *m = &job.rows[job.count++];
        if (!literal(&p,"{\"id\":") || (m->id=positive(&p))<=last ||
            !literal(&p,",\"name\":") || !quoted(&p,m->name,sizeof(m->name),16) ||
            !valid_name(m->name) || !literal(&p,",\"level\":")) return 0;
        long long lv = positive(&p);
        if (lv<1 || lv>50) return 0;
        /* Aeltere Server senden keinen Zeitstempel. */
        m->stamp = literal(&p,",\"stamp\":") ? positive(&p) : 0;
        if (!literal(&p,",\"text\":") ||
            !quoted(&p,m->text,sizeof(m->text),160) || !*m->text) return 0;
        /* Wochensieger; Server ohne Turnier senden das Feld nicht. */
        m->crown = literal(&p,",\"crown\":1");
        if (!m->crown) literal(&p,",\"crown\":0");
        if (!literal(&p,"}")) return 0;
        m->level = (int)lv;
        last = m->id;
    }
    return !strcmp(p,"]}");
}

/* Kontodatei: "JBX1", 12 Byte Nonce, dann verschluesselt "Adresse\nToken\n".
 * Alte Klartextdateien werden noch gelesen und beim naechsten Start ersetzt. */
static int write_account(const char *origin, const char *token)
{
    uint8_t blob[16+350];
    int n = snprintf((char *)blob+16, sizeof(blob)-16, "%s\n%s\n", origin, token);
    if (n<=0 || n>=(int)sizeof(blob)-16) return 0;
    uint64_t stamp = sceKernelGetProcessTime();
    uint32_t when = (uint32_t)time(NULL);
    memcpy(blob,"JBX1",4);
    memcpy(blob+4,&stamp,8);
    memcpy(blob+12,&when,4);
    cloud_seal(blob+4,blob+16,(size_t)n);
    FILE *f = fopen(ACCOUNT ".tmp","wb");
    if (!f) return 0;
    int ok = fwrite(blob,1,16+(size_t)n,f)==16+(size_t)n;
    if (fclose(f)) ok=0;
#ifdef KZ_PREVIEW
    if (ok) ok=MoveFileExA(ACCOUNT ".tmp",ACCOUNT,MOVEFILE_REPLACE_EXISTING);
#else
    if (ok) ok=!rename(ACCOUNT ".tmp",ACCOUNT);
#endif
    if (!ok) remove(ACCOUNT ".tmp");
    return ok;
}

static void read_account(const char *origin, char out[65], int migrate)
{
    uint8_t blob[16+350];
    FILE *f = fopen(ACCOUNT,"rb");
    if (!f) return;
    size_t size = fread(blob,1,sizeof(blob)-1,f);
    fclose(f);
    int sealed = size>16 && !memcmp(blob,"JBX1",4);
    char *text = (char *)blob + (sealed ? 16 : 0);
    if (sealed) cloud_seal(blob+4,blob+16,size-16);
    blob[size] = 0;
    char *token = strchr(text,'\n');
    if (!token) return;
    *token++ = 0;
    token[strcspn(token,"\r\n")] = 0;
    text[strcspn(text,"\r")] = 0;
    if (strcmp(text,origin) || !valid_token(token)) return;
    strcpy(out,token);
    if (!sealed && migrate) write_account(origin,token);
}

int chat_credentials(char origin[272], char token[65])
{
    *token = 0;
    if (!cloud_origin(origin,272)) { *origin = 0; return 0; }
    read_account(origin,token,0);
    if (!*token && !strcmp(chat.origin,origin)) strcpy(token,chat.token);   /* Konto nur fuer diese Sitzung */
    return *token != 0;
}

static int save_chat(void)
{
    return write_account(job.origin,job.token);
}

/* Access checks run independently of the radio tab and its cancellable requests. */
static struct {
    char origin[272], token[65];
    pthread_t thread;
    int running, done, status;
    uint64_t next, last_ok;
} access_check;

static void *check_access(void *unused)
{
    (void)unused;
    char reply[16];
    access_check.status=net_chat(access_check.origin,"/access",access_check.token,NULL,reply,sizeof(reply));
    if (access_check.status==200 && strcmp(reply,"{}")) access_check.status=0;
    __atomic_store_n(&access_check.done,1,__ATOMIC_RELEASE);
    return NULL;
}

static int app_banned;
/* Eigener Zustand fuer eine zu alte Client-Version: dauerhaft, kein Timeout wie chat.notice,
 * und unabhaengig von app_banned, da ein anderer Grund (Update noetig statt Sperre). */
static int app_outdated;

int chat_app_access(void)
{
    if (app_banned) return -1;
    uint64_t now=sceKernelGetProcessTime();
    if (access_check.running && __atomic_load_n(&access_check.done,__ATOMIC_ACQUIRE)) {
        pthread_join(access_check.thread,NULL);
        access_check.running=0;
        if (access_check.status==423) return -1;
        if (access_check.status==200 || access_check.status==401)
            access_check.last_ok=now;
        access_check.next=now+(access_check.last_ok==now ? 30000000 : 5000000);
    }
    if (!access_check.running && now>=access_check.next) {
        access_check.next=now+5000000;
        access_check.token[0]=0;
        if (cloud_origin(access_check.origin,sizeof(access_check.origin)))
            read_account(access_check.origin,access_check.token,0);
        if (!access_check.token[0] && chat.token[0] && !strcmp(chat.origin,access_check.origin))
            strcpy(access_check.token,chat.token);
        if (access_check.origin[0]) {
            access_check.done=0;
            access_check.running=kz_thread_start(&access_check.thread,check_access,NULL,KZ_THREAD_STACK,0)==0;
        }
    }

    /* Ohne laufende Anfrage (kein Server, Fehlversuch) gibt es nichts abzuwarten. */
    return !access_check.running || (access_check.last_ok && now-access_check.last_ok<90000000);
}

static void *chat_worker(void *arg)
{
    (void)arg;
    const char *paths[] = {"","/register",CHAT_READ,"/send","/report"};
    job.status = net_chat(job.origin,paths[job.op],job.token,job.op==FETCH ? NULL : job.body,
                          job.response,sizeof(job.response));
    if (job.status==200 && !parse_chat()) job.status=0;
    if (job.status==200 && job.op==REGISTER_NAME && !save_chat()) job.status=-1;
    __atomic_store_n(&chat_done,1,__ATOMIC_RELEASE);
    return NULL;
}

static void chat_notice(const char *msg)
{
    chat.notice=msg;
    revision++;
    chat.notice_until=sceKernelGetProcessTime()+4500000;
}

/* Stummgeschaltete bleiben es, bis die App endet. */
static void chat_clear(void)
{
    const int mutes=chat.mute_count;
    memset(&chat,0,offsetof(struct ChatState,muted));
    memset(chat.rows,0,sizeof(chat)-offsetof(struct ChatState,rows));
    chat.mute_count=mutes;
}

static void latest_load(void)
{
    if (latest.stored>-2) return;
    latest.stored=-1;
    FILE *f=fopen(SEEN,"rb");
    if (f && (fscanf(f,"%18lld",&latest.stored)!=1 || latest.stored<0)) latest.stored=-1;
    if (f) fclose(f);
    latest.seen=latest.shown=latest.stored;
}

static void latest_store(void)
{
    if (latest.seen<=latest.stored) return;
    FILE *f=fopen(SEEN,"wb");
    if (!f) return;
    if (fprintf(f,"%lld\n",latest.seen)>0) latest.stored=latest.seen;
    fclose(f);
}

void chat_enter(void)
{
    chat_clear();
    latest_load();
    if (!cloud_origin(chat.origin,sizeof(chat.origin))) return;
    read_account(chat.origin,chat.token,1);
}

int chat_preview(int back, const char **name, const char **text)
{
    if (!*chat.origin || !*chat.token) return 0;
    if (back>=0 && back<chat.count) {
        *name = chat.rows[chat.count-1-back].name;
        *text = chat.rows[chat.count-1-back].text;
        return 1+chat.count-back;
    }
    return 1;
}

void chat_leave(void)
{
    if (running_chat) { discard_chat=1; net_chat_cancel(NET_CHAT); }
    latest_store();
    chat_clear();
}

void chat_shutdown(void)
{
    if (access_check.running) {
        pthread_join(access_check.thread,NULL);
        access_check.running=0;
    }
    if (running_chat) {
        net_chat_cancel(NET_CHAT);
        pthread_join(chat_thread,NULL);
        running_chat=0;
    }
}

static int chat_muted(const char *name)
{
    for (int i=0;i<chat.mute_count;i++) if (!strcmp(chat.muted[i],name)) return 1;
    return 0;
}

static void latest_update(void);
static void receive_chat(void)
{
    revision++;
    if (job.status==401) {
        *chat.token=0;
        chat.count=chat.pending=0;
        latest_update();
        chat.keyboard=0;
        chat_notice(CT("Zugang ungültig oder gesperrt.","Access invalid or banned."));
    } else if (job.status==200 || job.status==-1) {
        if (job.op==REGISTER_NAME) {
            strcpy(chat.token,job.token);
            chat.next=0;
            chat.registered=job.status==200;
            if (job.status==-1) chat_notice(CT("Konto nur für diese Sitzung.","Account available for this session only."));
        } else if (job.op==FETCH) {
            long long keep = chat.selected+1<chat.count ? chat.rows[chat.selected].id : 0;
            chat.count=0;
            chat.selected=-1;
            for (int i=0;i<job.count;i++) {
                if (chat_muted(job.rows[i].name)) continue;
                if (job.rows[i].id==keep) chat.selected=chat.count;
                chat.rows[chat.count++]=job.rows[i];
            }
            if (chat.selected<0) chat.selected=chat.count ? chat.count-1 : 0;
            latest.full=job.count==(int)(sizeof(job.rows)/sizeof(*job.rows));
            if (latest.seen<0) latest.seen=latest.shown=job.count ? job.rows[job.count-1].id : 0;     /* erster Start: Altes gilt nicht als neu */
            latest_update();
        } else {
            chat_notice(job.op==REPORT ? CT("Gemeldet","Reported") : CT("Gesendet","Sent"));
        }
    } else if (job.status==480) {} /* dauerhafter Hinweis kommt aus app_outdated, siehe chat_panel_draw() */
    else if (job.status==409) chat_notice(CT("Name bereits vergeben.","Name already taken."));
    else if (job.status==429) chat_notice(CT("Limit erreicht. Später erneut versuchen.","Rate limit reached. Try later."));
    else if (job.status==400) chat_notice(CT("Eingabe abgelehnt.","Input rejected."));
    else chat_notice(job.op==FETCH ? CT("Verbindung fehlgeschlagen. Neuer Versuch …","Connection failed. Retrying …")
                                   : CT("Aktion fehlgeschlagen. Bitte erneut versuchen.","Action failed. Please retry."));
}

static void compose_chat(const char *text);

/* Eigene Bildschirmtastatur: die Systemtastatur liess sich hier nicht bedienen. */
#include "chat_words.inc"

enum { KB_COLS = 10, KB_CHARS = 30, KB_PAGE = KB_CHARS, KB_STICKER, KB_COMMA, KB_SPACE, KB_DOT, KB_ASK, KB_DONE, KB_COUNT };
enum { PAGE_ABC, PAGE_123, PAGE_STICKER };
static const char *const kb_de[KB_CHARS] = {
    "q","w","e","r","t","z","u","i","o","p",
    "a","s","d","f","g","h","j","k","l","ß",
    "y","x","c","v","b","n","m","ä","ö","ü"};
static const char *const kb_en[KB_CHARS] = {
    "q","w","e","r","t","y","u","i","o","p",
    "a","s","d","f","g","h","j","k","l","'",
    "z","x","c","v","b","n","m","!","-",":"};
static const char *const kb_123[KB_CHARS] = {
    "1","2","3","4","5","6","7","8","9","0",
    "!","-","_",":",";","'","\"","(",")","/",
    "&","+","*","=","#","%","@","<",">","~"};
#define kb_keys (chat.page==PAGE_123 ? kb_123 : i18n_lang()==LANG_DE ? kb_de : kb_en)
/* Untere Reihe: Startspalte und Breite in Spalten. */
static const int kb_low_col[]={0,1,2,3,6,7,8}, kb_low_width[]={1,1,1,3,1,1,2};

static void kb_upper(char *text)
{
    unsigned char *c=(unsigned char *)text;
    if (*c>='a' && *c<='z') *c-=32;
    else if (c[0]==0xc3 && c[1]>=0xa4 && c[1]<=0xbc) c[1]-=32;   /* ä ö ü, nicht ß (0x9f) */
}

static const char *kb_label(int key, char out[5])
{
    snprintf(out,5,"%s",key==KB_COMMA ? "," : key==KB_DOT ? "." : key==KB_ASK ? "?" : key==KB_SPACE ? " " : kb_keys[key]);
    if (chat.shift) kb_upper(out);
    return out;
}

static int kb_slots(void)
{
    int n=0;
    if (chat.page!=PAGE_STICKER) return KB_CHARS;
    while (n<KB_CHARS && emoji_code(n,50)) n++;
    return n;
}

static int kb_allowed(int key)
{
    if (key<KB_CHARS && chat.page==PAGE_STICKER) return emoji_code(key,level_current())!=NULL;
    if (chat.keyboard!=REGISTER_NAME) return 1;
    if (key>=KB_CHARS) return key==KB_PAGE || key==KB_DONE;
    return strlen(kb_keys[key])==1 && strchr(CHAT_NAME_CHARS,kb_keys[key][0]);
}

static int kb_length(void)
{
    int n=0;
    for (const char *p=chat.input;*p;p++) n+=((unsigned char)*p&0xc0)!=0x80;
    return n;
}

static void kb_type(const char *text)
{
    int limit=chat.keyboard==REGISTER_NAME ? 16 : 160;
    size_t n=strlen(chat.input);
    /* "Hallo " + "," wird "Hallo," */
    if (chat.spaced && n && !text[1] && strchr(".,!?;:)",*text)) chat.input[n-1]=0;
    chat.spaced=0;
    n=strlen(chat.input);
    if (n+strlen(text)>=sizeof(chat.input)) return;
    strcat(chat.input,text);
    if (kb_length()>limit) chat.input[n]=0;       /* Sticker zaehlen mit allen Zeichen */
}

static void kb_erase(void)
{
    size_t n=strlen(chat.input);
    chat.spaced=0;
    for (int i=0;emoji_code(i,50);i++) {
        size_t len=strlen(emoji_code(i,50));
        if (n>=len && !strcmp(chat.input+n-len,emoji_code(i,50))) { chat.input[n-len]=0; return; }
    }
    while (n && ((unsigned char)chat.input[--n]&0xc0)==0x80) {}
    chat.input[n]=0;
}

/* Gross/klein und Umlautpunkte zaehlen beim Suchen nicht: "fur" findet "für". */
static int kb_fold(const char **p)
{
    int c=(unsigned char)*(*p)++;
    if (c>='A' && c<='Z') return c+32;
    if (c!=0xc3 || !**p) return c;
    c=(unsigned char)*(*p)++ | 0x20;
    return c==0xa4 ? 'a' : c==0xb6 ? 'o' : c==0xbc ? 'u' : 256+c;
}

static int kb_starts(const char *word, const char *prefix)
{
    while (*prefix) if (!*word || kb_fold(&word)!=kb_fold(&prefix)) return 0;
    return 1;
}

static int kb_same(const char *a, const char *b) { return kb_starts(a,b) && kb_starts(b,a); }

/* Woerter mit diesem Anfang uebernehmen; mit prev nur solche, die auf prev folgen ("" = Satzanfang). */
static void kb_scan(const char *p, const char *prev, const char *prefix)
{
    char last[24]="", word[24];
    while (*p && chat.suggest_count<3) {
        size_t n=strcspn(p," |.,!?;()\"");
        if (!n) { if (*p!=' ') *last=0; p++; continue; }
        const char *start=p;
        p+=n;
        if (n>=sizeof(word) || memchr(start,':',n)) { *last=0; continue; }   /* zu lang oder Sticker */
        memcpy(word,start,n);
        word[n]=0;
        int hit=(!prev || kb_same(last,prev)) && kb_starts(word,prefix);
        strcpy(last,word);
        if (!hit) continue;
        if (chat.shift || (*prefix>='A' && *prefix<='Z')) kb_upper(word);
        if (!strcmp(word,prefix)) continue;
        for (int i=0;hit && i<chat.suggest_count;i++) hit=!kb_same(word,chat.suggest[i]);
        if (hit) strcpy(chat.suggest[chat.suggest_count++],word);
    }
}

static void kb_scan_chat(const char *prefix)
{
    for (int i=chat.count-1;i>=0;i--) {
        kb_scan(chat.rows[i].text,NULL,prefix);
        kb_scan(chat.rows[i].name,NULL,prefix);
    }
}

static void kb_suggest(void)
{
    static const char ends[]=" .,!?;:()\"/";
    char prev[24]="";
    int de=i18n_lang()==LANG_DE, end=(int)strlen(chat.input);
    chat.suggest_count=0;
    if (chat.keyboard!=SEND_TEXT) return;
    while (end && !strchr(ends,chat.input[end-1])) end--;
    chat.word=end;
    const char *prefix=chat.input+end;
    while (end && chat.input[end-1]==' ') end--;
    int from=end;
    while (from && !strchr(ends,chat.input[from-1])) from--;
    if (end-from<(int)sizeof(prev)) { memcpy(prev,chat.input+from,end-from); prev[end-from]=0; }
    kb_scan(de ? kb_talk_de : kb_talk_en,prev,prefix);
    if (strlen(prefix)>2) kb_scan_chat(prefix);
    kb_scan(de ? kb_words_de : kb_words_en,NULL,prefix);
    if (*prefix) kb_scan_chat(prefix);
    if (*prefix && !chat.suggest_count) {          /* Wort ist fertig: gleich das naechste anbieten */
        chat.word=(int)strlen(chat.input);
        kb_scan(de ? kb_talk_de : kb_talk_en,prefix,"");
    }
}

static void kb_accept(int i)
{
    if (i>=chat.suggest_count) return;
    char old[sizeof(chat.input)];
    strcpy(old,chat.input);
    size_t n=chat.word;
    int gap=n && !old[n] && !strchr(" (\"",old[n-1]);      /* "Hi," + "was" */
    snprintf(chat.input+n,sizeof(chat.input)-n,"%s%s ",gap ? " " : "",chat.suggest[i]);
    chat.spaced=1;
    if (kb_length()>160) { strcpy(chat.input,old); chat.spaced=0; }
}

static void kb_page(int page)
{
    chat.page=page;
    if (chat.key<KB_CHARS && chat.key>=kb_slots()) chat.key=kb_slots()-1;
}

static void kb_open(enum ChatOp mode)
{
    chat.keyboard=mode;
    if (mode==REGISTER_NAME) chat.input[0]=0;     /* angefangene Nachrichten bleiben */
    chat.key=KB_COLS+4;     /* "g": kurze Wege in alle Richtungen */
    chat.shift=chat.page=chat.spaced=0;
    kb_suggest();
}

static void kb_done(void)
{
    if (chat.keyboard==SEND_TEXT) {
        size_t n=strlen(chat.input);
        while (n && chat.input[n-1]==' ') chat.input[--n]=0;
        compose_chat(chat.input);
    } else if (valid_name(chat.input)) {
        snprintf(chat.body,sizeof(chat.body),"{\"name\":\"%s\"}",chat.input);
        chat.pending=REGISTER_NAME;
    } else { chat_notice(CT("Mindestens 3 Zeichen.","At least 3 characters.")); return; }
    chat.keyboard=0;
    chat.input[0]=0;
}

static void kb_move(int dx, int dy)
{
    int slots=kb_slots(), rows=(slots+KB_COLS-1)/KB_COLS, low=chat.key-KB_CHARS;
    if (low>=0) {
        if (dx) low=(low+dx+KB_COUNT-KB_CHARS)%(KB_COUNT-KB_CHARS);
        chat.key=KB_CHARS+low;
        if (!dy) return;
        chat.key=(dy<0 ? rows-1 : 0)*KB_COLS+kb_low_col[low]+kb_low_width[low]/2;
        if (chat.key>=slots) chat.key=slots-1;
        return;
    }
    int row=chat.key/KB_COLS, col=chat.key%KB_COLS;
    int width=row==rows-1 ? slots-row*KB_COLS : KB_COLS;
    col=(col+dx+width)%width;
    row+=dy;
    if (row<0 || row>=rows) {
        for (low=0;col>=kb_low_col[low]+kb_low_width[low];low++) {}
        chat.key=KB_CHARS+low;
        return;
    }
    chat.key=row*KB_COLS+col;
    if (chat.key>=slots) chat.key=slots-1;
}

static void kb_press(void)
{
    char label[5];
    if (!kb_allowed(chat.key)) return;
    switch (chat.key) {
    case KB_PAGE:    kb_page(chat.page==PAGE_123 ? PAGE_ABC : PAGE_123); break;
    case KB_STICKER: kb_page(chat.page==PAGE_STICKER ? PAGE_ABC : PAGE_STICKER); break;
    case KB_DONE:    kb_done(); break;
    default:
        if (chat.key<KB_CHARS && chat.page==PAGE_STICKER) kb_type(emoji_code(chat.key,level_current()));
        else {
            kb_type(kb_label(chat.key,label));
            if (chat.key<KB_CHARS && chat.shift==1) chat.shift=0;      /* 1 = nur der naechste Buchstabe, 2 = dauerhaft */
        }
    }
}

static void kb_input(uint32_t pressed, uint32_t repeat)
{
    int dx=!!(repeat&PAD_BUTTON_RIGHT)-!!(repeat&PAD_BUTTON_LEFT);
    int dy=!!(repeat&PAD_BUTTON_DOWN)-!!(repeat&PAD_BUTTON_UP);
    if (dx || dy) kb_move(dx,dy);
    int pick=pressed&PAD_BUTTON_L2 ? 0 : pressed&PAD_BUTTON_R1 ? 1 : pressed&PAD_BUTTON_R2 ? 2 : -1;
    if (pressed&PAD_BUTTON_OPTIONS) kb_done();
    else if ((pressed|repeat)&PAD_BUTTON_SQUARE) kb_erase();
    else if (pressed&PAD_BUTTON_TRIANGLE) { if (kb_allowed(KB_SPACE)) kb_type(" "); }
    else if (pressed&PAD_BUTTON_L1) chat.shift=(chat.shift+1)%3;
    else if (pressed&PAD_BUTTON_L3) kb_page((chat.page+1)%(chat.keyboard==REGISTER_NAME ? 2 : 3));
    else if (pick>=0) { kb_accept(pick); if (chat.shift==1) chat.shift=0; }
    else if (pressed&PAD_BUTTON_CROSS) kb_press();
    else return;
    kb_suggest();
}

static void compose_chat(const char *text)
{
    char escaped[1281], *out=escaped;
    int count=0;
    while (*text) {
        int n=scalar(text);
        if (!n || ++count>160) {
            chat_notice(CT("Max. 160 Zeichen, keine Steuerzeichen.","Up to 160 characters, no controls."));
            return;
        }
        if (*text=='"' || *text=='\\') *out++='\\';
        memcpy(out,text,n);
        out+=n;
        text+=n;
    }
    if (!count) return;
    *out=0;
    snprintf(chat.body,sizeof(chat.body),"{\"level\":%d,\"text\":\"%s\"}",level_current(),escaped);
    chat.pending=SEND_TEXT;
}

void chat_tick(int open)
{
    if (running_chat && __atomic_load_n(&chat_done,__ATOMIC_ACQUIRE)) {
        if (pthread_join(chat_thread,NULL)) return;
        running_chat=0;
        if (job.status==423) app_banned=1;
        if (job.status==480) app_outdated=1;
        if (open && !discard_chat) receive_chat();
        else if (open && job.op==REGISTER_NAME && job.status==200 && !strcmp(job.origin,chat.origin))
            strcpy(chat.token,job.token);
        memset(&job,0,sizeof(job));
    }
    if (!open || !*chat.origin || app_outdated) return;
    uint64_t now=sceKernelGetProcessTime();
    /* Startseite: nach 15 s wieder nachsehen, mit offener Karte nach 5 s, im Radio nach 2 s. */
    const uint64_t longer=!chat.next ? 0 : open==CHAT_PEEK ? 13000000 : open==CHAT_CARD ? 3000000 : 0;
    if (running_chat || (!chat.pending && (!*chat.token || now<chat.next+longer))) return;
    job.op=chat.pending ? chat.pending : FETCH;
    chat.pending=IDLE;
    if (job.op==FETCH) chat.next=now+2000000;
    strcpy(job.origin,chat.origin);
    strcpy(job.token,chat.token);
    strcpy(job.body,chat.body);
    discard_chat=chat_done=0;
    net_chat_prepare(NET_CHAT);
    running_chat=1;
    if (kz_thread_start(&chat_thread,chat_worker,NULL,KZ_THREAD_STACK,0)) {
        running_chat=0;
        chat_notice(CT("Chat-Thread nicht verfügbar.","Chat thread unavailable."));
    }
}

int chat_registered(void)
{
    int was=chat.registered;
    chat.registered=0;
    return was;
}

int chat_panel_active(void) { return chat.keyboard || chat.selecting; }
unsigned chat_revision(void) { return revision; }

/* Unterste sichtbare Nachricht; aeltere Anker bleiben an der ersten haengen. */
static int chat_bottom(void)
{
    if (chat.anchor)
        for (int i=0;i<chat.count;i++) if (chat.rows[i].id>=chat.anchor) return i;
    return chat.count-1;
}

int chat_scroll(int delta)
{
    if (!*chat.token || !chat.count) return 0;
    int i=chat_bottom();
    if (delta<0 ? !chat.older || !i : !chat.anchor) return 0;
    i+=delta<0 ? -1 : 1;
    chat.anchor=i>=chat.count-1 ? 0 : chat.rows[i].id;
    revision++;
    return 1;
}

void chat_panel_open(int select)
{
    revision++;
    if (!*chat.origin || chat.pending || app_outdated) return;
    if (select) {
        if (*chat.token && chat.count) { chat.selecting=1; chat.selected=chat_bottom(); }
    } else kb_open(*chat.token ? SEND_TEXT : REGISTER_NAME);
}

void chat_panel_input(uint32_t pressed, uint32_t repeat)
{
    revision++;
    if (pressed & PAD_BUTTON_CIRCLE) {
        chat.keyboard=chat.selecting=0;
        return;
    }
    if (chat.keyboard) { kb_input(pressed,repeat); return; }
    if (!chat.count || chat.pending) { chat.selecting=chat.count>0; return; }
    int delta=!!(repeat&PAD_BUTTON_DOWN)-!!(repeat&PAD_BUTTON_UP);
    if (chat.selected+delta>=0 && chat.selected+delta<chat.count) chat.selected+=delta;
    ChatLine *m=&chat.rows[chat.selected];
    if (pressed&PAD_BUTTON_TRIANGLE && chat.mute_count<50) {
        strcpy(chat.muted[chat.mute_count++],m->name);
        int k=0;
        for (int i=0;i<chat.count;i++)
            if (!chat_muted(chat.rows[i].name)) chat.rows[k++]=chat.rows[i];
        chat.count=k;
        latest_update();
        chat.selected=k ? k-1 : 0;
        chat.selecting=k>0;
        chat_notice(CT("Stumm für diese Sitzung.","Muted for this session."));
    } else if (pressed&PAD_BUTTON_SQUARE) {
        snprintf(chat.body,sizeof(chat.body),"{\"id\":%lld}",m->id);
        chat.pending=REPORT;
        chat.selecting=0;
    }
}

/* Umbrochene Nachricht; liefert die Hoehe, zeichnet nur mit draw!=0. */
static float draw_body(const ChatLine *m, float left, float width, float y, int draw, int px)
{
    const char *p=m->text;
    const float icon_size=px+7;
    float x=left, line=px+4;
    for (int i=0;emoji_code(i,m->level);i++)
        if (strstr(m->text,emoji_code(i,m->level))) line=icon_size;
    float height=line;
    while (*p) {
        int icon=-1;
        const char *code=NULL;
        if (*p==':')
            for (int i=0;(code=emoji_code(i,m->level));i++)
                if (!strncmp(p,code,strlen(code))) { icon=i; break; }
        char glyph[5]={0};
        int n=icon>=0 ? (int)strlen(code) : scalar(p);
        if (!n) break;
        if (icon<0) memcpy(glyph,p,n);
        float w=icon>=0 ? icon_size : ui_text_width(glyph,px);
        /* Woerter zusammenhalten, sehr lange an Zeichengrenzen trennen. */
        if (*p==' ' && x>left) {
            float end=x+w;
            const char *q=p+1;
            while (*q && *q!=' ' && *q!=':' && end<=left+width) {
                char next[5]={0};
                int bytes=scalar(q);
                if (!bytes) break;
                memcpy(next,q,bytes);
                end+=ui_text_width(next,px);
                q+=bytes;
            }
            if (end>left+width) { x=left; y+=line; height+=line; p++; continue; }
        }
        if (x+w>left+width) { x=left; y+=line; height+=line; }
        if (draw) {
            if (icon>=0) emoji_sized(icon,x,y+(line-icon_size)/2,icon_size);
            else ui_text(glyph,x,y+(line-px-4)/2,px,THEME_TEXT,0);
        }
        x+=w;
        p+=n;
    }
    return height;
}

/* "22.12. 14:05" in der Zeitzone der Konsole; leer bei Nachrichten ohne echten Zeitstempel. */
static void stamp_text(long long stamp, char *out, size_t cap)
{
    static int offset, known;
    *out=0;
    if (stamp<1000000000 || stamp>4102444800LL) return;                 /* Server meldet Altbestand als 1 */
    if (!known) {
        int zone=0, summer=0;                     /* Minuten zu UTC, Sommerzeit 0/1 */
        int zr=sceSystemServiceParamGetInt(SYSTEM_PARAM_TIME_ZONE,&zone);
        int sr=sceSystemServiceParamGetInt(SYSTEM_PARAM_SUMMERTIME,&summer);
        kz_log("[chat] time zone rc=0x%08X min=%d summer rc=0x%08X value=%d",(unsigned)zr,zone,(unsigned)sr,summer);
        if (!zr && zone>=-840 && zone<=840) offset=zone*60+(!sr && summer==1 ? 3600 : 0);
        known=1;
    }
    time_t local=(time_t)(stamp+offset);
    struct tm *t=gmtime(&local);
    if (t) strftime(out,cap,CT("%d.%m. %H:%M","%m/%d %H:%M"),t);
}

void chat_panel_draw(float x, float y, float w, float h, int focused)
{
    const float in=11, iw=w-2*in;
    const int joined=*chat.origin && *chat.token;
    ui_round_rect(x,y,w,h,8,THEME_PANEL);
    ui_round_outline(x,y,w,h,8,1,focused||chat_panel_active() ? THEME_ACCENT : THEME_DIVIDER);
    ui_text(KZ_TR("Live-Chat", "Live chat"),x+in,y+8,15,THEME_TEXT,iw-70);
    const char *status=!*chat.origin ? KZ_TR("Offline", "Offline") : KZ_TR("Online", "Online");
    float pill=ui_text_width(status,10)+14;
    ui_round_rect(x+w-in-pill,y+8,pill,16,8,THEME_DIVIDER);
    ui_text_centered(status,x+w-in-pill/2,y+10,10,*chat.origin ? THEME_ACCENT : THEME_TEXT_DIM);

    const float top=y+30, bottom=y+h-40;
    chat.older=0;
    if (!*chat.origin) ui_text(CT("Chat ist nicht eingerichtet.","Chat is not set up."),x+in,top+8,12,THEME_TEXT_DIM,iw);
    else if (!*chat.token) {
        ui_text(CT("Rede mit beim Radio","Chat along with the radio"),x+in,top+6,14,THEME_TEXT,iw);
        ui_text(CT("• Sei respektvoll","• Be respectful"),x+in,top+34,11,THEME_TEXT_DIM,iw);
        ui_text(CT("• Kein Spam, keine Links","• No spam, no links"),x+in,top+52,11,THEME_TEXT_DIM,iw);
        ui_text(CT("• Nichts Privates","• Nothing private"),x+in,top+70,11,THEME_TEXT_DIM,iw);
    } else if (!chat.count) {
        ui_text(CT("Noch ist es ruhig hier.","It is quiet here."),x+in,top+8,12,THEME_TEXT_DIM,iw);
    } else {
        /* von der neuesten (oder gewaehlten) Nachricht nach oben fuellen */
        int last=chat.selecting ? chat.selected : chat_bottom();
        int first=last+1;
        float ly=bottom;
        const float tx=x+in+30, tw=iw-30;
        for (int i=last;i>=0;i--) {
            const ChatLine *m=&chat.rows[i];
            float height=16+draw_body(m,tx,tw,0,0,13);
            if (height<34) height=34;
            if (ly-height<top) break;
            ly-=height;
            first=i;
            if (chat.selecting && i==chat.selected)
                ui_round_rect(x+5,ly-2,w-10,height+2,5,THEME_CARD_SEL);
            badge_sized(m->level,x+in,ly+2,24);
            char level[32], time_buf[16];
            stamp_text(m->stamp,time_buf,sizeof(time_buf));
            if (*time_buf) snprintf(level,sizeof(level),"%s · LVL %d",time_buf,m->level);
            else snprintf(level,sizeof(level),"LVL %d",m->level);
            float lw=ui_text_width(level,12);
            float nw=ui_text(m->name,tx,ly-1,13,THEME_ACCENT,tw-lw-6-(m->crown ? 20 : 0));
            if (m->crown) emoji_crown(tx+nw+4,ly-1,15);
            ui_text_right(level,x+w-in,ly,12,THEME_TEXT_DIM);
            draw_body(m,tx,tw,ly+16,1,13);
            ly-=5;
        }
        chat.older=first>0;
        if (focused && !chat.selecting && (chat.older || chat.anchor))
            ui_text(CT("Hoch/Runter: Blättern","Up/Down: Scroll"),x+in+74,y+10,10,THEME_TEXT_DIM,iw-130);
    }

    const float iy=y+h-36;
    const char *action=app_outdated ? CT("Update nötig, um am Live-Chat teilzunehmen.","Update required to join the live chat.") :
        chat.notice && sceKernelGetProcessTime()<chat.notice_until ? chat.notice :
        !*chat.origin ? CT("Offline","Offline") :
        chat.selecting ? CT("Viereck Melden · Dreieck Stumm","Square Report · Triangle Mute") :
        chat.pending==REGISTER_NAME ? CT("Anmeldung läuft …","Signing in …") :
        !joined ? CT("X  Mitmachen","X  Join") :
        focused ? CT("X Schreiben · Viereck Auswahl","X Write · Square Select") : CT("Nachricht schreiben …","Write a message …");
    ui_round_outline(x+in,iy,iw,27,8,1,focused ? THEME_ACCENT : THEME_DIVIDER);
    ui_text(action,x+in+9,iy+7,11,focused||chat.selecting ? THEME_TEXT : THEME_TEXT_DIM,iw-16);
}

enum { CARD_TEXT_W=494, CARD_TEXT_PX=17 };
/* Auf eine Zeile kuerzen, ohne Zeichen oder Sticker zu zerteilen. */
static void latest_cut(ChatLine *m)
{
    const float end=ui_text_width(" …",CARD_TEXT_PX);
    float x=0;
    size_t fit=0;
    for (const char *p=m->text;*p;) {
        const char *code=NULL;
        if (*p==':')
            for (int i=0;(code=emoji_code(i,m->level));i++) if (!strncmp(p,code,strlen(code))) break;
        char glyph[5]={0};
        int n=code ? (int)strlen(code) : scalar(p);
        if (!n) { m->text[p-m->text]=0; return; }
        if (!code) memcpy(glyph,p,n);
        x+=code ? CARD_TEXT_PX+7 : ui_text_width(glyph,CARD_TEXT_PX);
        if (x>CARD_TEXT_W) { snprintf(m->text+fit,sizeof(m->text)-fit," …"); return; }
        p+=n;
        if (x+end<=CARD_TEXT_W && (size_t)(p-m->text)+sizeof(" …")<=sizeof(m->text)) fit=p-m->text;
    }
}

static void latest_update(void)
{
    latest.loaded=1;
    latest.unread=latest.more=0;
    if (!chat.count) { latest.line=(ChatLine){0}; return; }
    const ChatLine *m=&chat.rows[chat.count-1];
    for (int i=0;i<chat.count;i++) latest.unread+=chat.rows[i].id>latest.seen;
    latest.more=latest.full && latest.unread==chat.count;
    latest.line=*m;
    latest_cut(&latest.line);
}

void chat_mark_read(void)
{
    if (!chat.count || chat.anchor || chat.selecting) return;
    if (chat.rows[chat.count-1].id>latest.seen) latest.seen=latest.shown=chat.rows[chat.count-1].id;
    latest.unread=0;
    latest_store();            /* die Konsole beendet die App ohne Vorwarnung */
}

int chat_card_joined(void) { return *chat.token!=0; }
int chat_card_news(void) { return *chat.token && !app_outdated && latest.line.id && latest.line.id>latest.shown; }

void chat_card_draw(float x, float y, float w)
{
    const ChatLine *m=&latest.line;
    const int failed=chat.notice && sceKernelGetProcessTime()<chat.notice_until;
    if (*chat.origin && *chat.token && !app_outdated && m->id) {
        if (m->id>latest.shown) latest.shown=m->id;
        ui_text(CT("NEUESTE NACHRICHT","LATEST MESSAGE"),x,y,12,THEME_ACCENT,w);
        badge_sized(m->level,x,y+22,48);
        char level[32], when[16];
        stamp_text(m->stamp,when,sizeof(when));
        snprintf(level,sizeof(level),"%s%sLVL %d",when,*when ? " · " : "",m->level);
        float lw=ui_text_width(level,13);
        float nw=ui_text(m->name,x+61,y+22,18,THEME_ACCENT,w-61-lw-34);
        if (m->crown) emoji_crown(x+61+nw+5,y+23,18);
        ui_text_right(level,x+w,y+26,13,THEME_TEXT_DIM);
        draw_body(m,x+61,CARD_TEXT_W+1,y+47,1,CARD_TEXT_PX);
        if (latest.unread>1) {
            char more[96];
            snprintf(more,sizeof(more),CT("Weitere neue Nachrichten: %d%s","More new messages: %d%s"),latest.unread-1,
                     latest.more ? "+" : "");
            ui_text(more,x+61,y+75,13,THEME_TEXT_DIM,w-61);
        }
        return;
    }
    const char *line=!*chat.origin ? CT("Chat ist nicht eingerichtet.","Chat is not set up.") :
        app_outdated ? CT("Update nötig, um am Live-Chat teilzunehmen.","Update required to join the live chat.") :
        !*chat.token ? CT("Rede mit beim Radio","Chat along with the radio") :
        latest.loaded ? CT("Noch ist es ruhig hier.","It is quiet here.") :
        failed ? CT("Verbindung fehlgeschlagen. Neuer Versuch …","Connection failed. Retrying …") : CT("Lädt …","Loading …");
    ui_text(line,x,y+26,20,THEME_TEXT,w);
    if (*chat.origin && !*chat.token && !app_outdated)
        ui_text(CT("Such dir im Radio einen Namen aus, dann siehst du hier die neueste Nachricht.","Pick a name in Radio to see the latest message here."),x,y+56,13,THEME_TEXT_DIM,w);
}

/* Tastatur unten; alles ausser dem Chatfenster rechts tritt dunkel zurueck. */
void chat_overlay_draw(void)
{
    if (!chat.keyboard) return;
    const int name=chat.keyboard==REGISTER_NAME;
    const float left=262, width=696, top=name ? 398 : 348;
    ui_rect(0,UI_TOP+1,997,UI_H-UI_TOP-1,0x0F0B08D0u);      /* alles abdunkeln ausser dem Chatfenster */
    ui_rect(997,UI_TOP+1,UI_W-997,137-UI_TOP-1,0x0F0B08D0u);
    ui_rect(1259,137,UI_W-1259,483,0x0F0B08D0u);
    ui_rect(997,620,UI_W-997,UI_H-620,0x0F0B08D0u);
    ui_round_rect(left-16,top,width+32,714-top,18,0x241D17FFu);
    ui_round_outline(left-16,top,width+32,714-top,18,1,THEME_DIVIDER);

    /* Eingabe mit Stickern als Bild; lange Texte zeigen nur das Ende. */
    ui_round_rect(left,top+14,width,44,10,THEME_PANEL_SOFT);
    ChatLine typed={0,0,50,"",""};
    const char *tail=chat.input;
    for (;;) {
        snprintf(typed.text,sizeof(typed.text),"%s",tail);
        if (!*tail || draw_body(&typed,0,width-100,0,0,20)<=30) break;
        const char *end=*tail==':' ? strchr(tail+1,':') : NULL;
        if (end && end-tail<14) tail=end+1;
        else { tail++; while (((unsigned char)*tail&0xc0)==0x80) tail++; }
    }
    if (*typed.text) {
        float line=draw_body(&typed,left+14,width-100,0,0,20);
        draw_body(&typed,left+14,width-100,top+36-line/2,1,20);
    } else ui_text(name ? CT("Dein Name  ·  „Fertig“ nimmt die Regeln an","Your name  ·  “Done” accepts the rules")
                        : CT("Nachricht schreiben …","Write a message …"),left+14,top+26,16,THEME_TEXT_FAINT,width-100);
    char count[16];
    snprintf(count,sizeof(count),"%d / %d",kb_length(),name ? 16 : 160);
    ui_text_right(count,left+width-12,top+30,11,THEME_TEXT_FAINT);

    float y=top+68;
    if (!name) {                                  /* Wortvorschlaege, je eine Taste */
        static const char *const button[3]={"L2","R1","R2"};
        for (int i=0;i<chat.suggest_count;i++) {
            const float x=left+i*(width+6)/3, w=(width+6)/3-6;
            ui_round_outline(x,y,w,38,10,1,THEME_ACCENT);
            ui_text(button[i],x+12,y+12,12,THEME_ACCENT,0);
            ui_text_centered(chat.suggest[i],x+w/2+8,y+9,18,THEME_TEXT);
        }
        y+=50;
    }
    const int slots=kb_slots();
    for (int i=0;i<KB_COUNT;i++) {
        const int low=i-KB_CHARS, focus=i==chat.key, on=kb_allowed(i);
        if ((low<0 && i>=slots) || (name && low>=0 && !on)) continue;
        const float kx=left+(low<0 ? i%KB_COLS : kb_low_col[low])*70;
        const float ky=y+(low<0 ? i/KB_COLS*50 : 154);
        const float w=(low<0 ? 1 : kb_low_width[low])*70-4;
        const int sticker=low<0 && chat.page==PAGE_STICKER;
        /* Umlaute und ß als eigene Gruppe erkennbar. */
        const int umlaut=low<0 && chat.page==PAGE_ABC && (unsigned char)kb_keys[i][0]>=0xc0;
        ui_round_rect(kx,ky,w,46,9,focus ? sticker ? THEME_CARD_SEL_DIM : THEME_ACCENT : i==KB_DONE ? THEME_CARD_SEL_DIM : THEME_PANEL_SOFT);
        if (focus && sticker) ui_round_outline(kx,ky,w,46,9,3,THEME_FOCUS);
        if ((sticker && on) || (i==KB_STICKER && chat.page!=PAGE_STICKER)) {
            emoji_sized(sticker ? i : 0,kx+w/2-19,ky+4,38);
            continue;
        }
        char label[5];
        const char *text=sticker ? "?" : i==KB_PAGE ? (chat.page==PAGE_123 ? "ABC" : "123") : i==KB_STICKER ? "ABC" :
            i==KB_SPACE ? CT("Leerzeichen","Space") : i==KB_DONE ? (name ? CT("Fertig","Done") : CT("Senden","Send")) : kb_label(i,label);
        const int word=i==KB_PAGE || i==KB_STICKER || i==KB_SPACE || i==KB_DONE;
        ui_text_centered(text,kx+w/2,ky+(word ? 14 : 9),word ? 15 : 24,
                         focus ? THEME_BG : !on ? 0xFFFFFF33u : umlaut || i==KB_DONE ? THEME_ACCENT : THEME_TEXT);
    }
    const char *shift=chat.shift==2 ? CT("GROSS an","CAPS on") : chat.shift ? CT("Groß an","Shift on") : CT("Groß","Shift");
    char hints[160];
    if (name) snprintf(hints,sizeof(hints),CT("Viereck  Löschen   L1  %s   OPTIONS  Fertig   O  Schließen",
                                              "Square  Delete   L1  %s   OPTIONS  Done   O  Close"),shift);
    else snprintf(hints,sizeof(hints),CT("Viereck  Löschen   Dreieck  Leerzeichen   L1  %s   OPTIONS  Senden   O  Schließen",
                                         "Square  Delete   Triangle  Space   L1  %s   OPTIONS  Send   O  Close"),shift);
    ui_key_hints(hints,left+4,y+210,left+width);
}
