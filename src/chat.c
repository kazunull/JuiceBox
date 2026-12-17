#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <orbis/Pad.h>
#include <orbis/libkernel.h>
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
#define CHAT_DIR "/data/juicebox/"
#endif
#define ACCOUNT CHAT_DIR "chat_account.txt"
#define SERVER CHAT_DIR "chat_server.txt"
#define CT(de,en) (i18n_lang()==LANG_DE ? (de) : (en))

typedef struct { long long id; int level; char name[17], text[641]; } ChatLine;
enum ChatOp { IDLE, REGISTER_NAME, FETCH, SEND_TEXT, REPORT };
static struct {
    char origin[272], token[65], muted[50][17];
    ChatLine rows[50];
    int count, selected, mute_count, keyboard;
    int key, shift, registered, selecting;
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
        if (lv<1 || lv>50 || !literal(&p,",\"text\":") ||
            !quoted(&p,m->text,sizeof(m->text),160) || !*m->text || !literal(&p,"}")) return 0;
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

static void read_account(void)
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
    if (strcmp(text,chat.origin) || !valid_token(token)) return;
    strcpy(chat.token,token);
    if (!sealed) write_account(chat.origin,chat.token);
}

static int save_chat(void)
{
    return write_account(job.origin,job.token);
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

void chat_enter(void)
{
    memset(&chat,0,sizeof(chat));
    if (!cloud_origin(chat.origin,sizeof(chat.origin))) return;
    read_account();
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
    if (running_chat) { discard_chat=1; net_chat_cancel(); }
    memset(&chat,0,sizeof(chat));
}

void chat_shutdown(void)
{
    if (running_chat) {
        net_chat_cancel();
        pthread_join(chat_thread,NULL);
        running_chat=0;
    }
}

static int chat_muted(const char *name)
{
    for (int i=0;i<chat.mute_count;i++) if (!strcmp(chat.muted[i],name)) return 1;
    return 0;
}

static void receive_chat(void)
{
    revision++;
    if (job.status==401) {
        *chat.token=0;
        chat.count=chat.pending=0;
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
        } else {
            chat_notice(job.op==REPORT ? CT("Gemeldet","Reported") : CT("Gesendet","Sent"));
        }
    } else if (job.status==409) chat_notice(CT("Name bereits vergeben.","Name already taken."));
    else if (job.status==429) chat_notice(CT("Limit erreicht. Später erneut versuchen.","Rate limit reached. Try later."));
    else if (job.status==400) chat_notice(CT("Eingabe abgelehnt.","Input rejected."));
    else chat_notice(job.op==FETCH ? CT("Verbindung fehlgeschlagen. Neuer Versuch …","Connection failed. Retrying …")
                                   : CT("Aktion fehlgeschlagen. Bitte erneut versuchen.","Action failed. Please retry."));
}

static void compose_chat(const char *text);

/* Eigene Bildschirmtastatur: die PS4-Tastatur liess sich hier nicht bedienen. */
static const char *const kb_de[] = {
    "1","2","3","4","5","6","7","8","9","0",
    "q","w","e","r","t","z","u","i","o","p",
    "a","s","d","f","g","h","j","k","l","ä",
    "y","x","c","v","b","n","m","ö","ü","ß",
    ".",",","!","?","-","_",":","'","(",")"};
static const char *const kb_en[] = {
    "1","2","3","4","5","6","7","8","9","0",
    "q","w","e","r","t","y","u","i","o","p",
    "a","s","d","f","g","h","j","k","l","'",
    "z","x","c","v","b","n","m",",",".","?",
    "!","-","_",":",";","(",")","&","\"","+"};
#define kb_keys (i18n_lang()==LANG_DE ? kb_de : kb_en)
enum { KB_COLS = 10, KB_CHARS = 50, KB_SHIFT = KB_CHARS, KB_SPACE, KB_DELETE, KB_DONE, KB_COUNT };

static const char *kb_label(int key, char out[5])
{
    snprintf(out,5,"%s",kb_keys[key]);
    if (chat.shift) {
        unsigned char *c=(unsigned char *)out;
        if (*c>='a' && *c<='z') *c-=32;
        else if (c[0]==0xc3 && c[1]>=0xa4 && c[1]!=0x9f) c[1]-=32;   /* ä ö ü */
    }
    return out;
}

static int kb_allowed(int key)
{
    if (chat.keyboard!=REGISTER_NAME) return 1;
    if (key==KB_SPACE) return 0;
    return key>=KB_CHARS || (strlen(kb_keys[key])==1 && strchr(CHAT_NAME_CHARS,kb_keys[key][0]));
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
    if (kb_length()<limit && strlen(chat.input)+strlen(text)<sizeof(chat.input))
        strcat(chat.input,text);
}

static void kb_erase(void)
{
    size_t n=strlen(chat.input);
    for (int i=0;emoji_code(i,50);i++) {
        size_t len=strlen(emoji_code(i,50));
        if (n>=len && !strcmp(chat.input+n-len,emoji_code(i,50))) { chat.input[n-len]=0; return; }
    }
    while (n && ((unsigned char)chat.input[--n]&0xc0)==0x80) {}
    chat.input[n]=0;
}

static void kb_open(enum ChatOp mode)
{
    chat.keyboard=mode;
    chat.input[0]=0;
    chat.key=KB_COLS;       /* bei "q" */
    chat.shift=0;
}

static void kb_done(void)
{
    if (chat.keyboard==SEND_TEXT) {
        compose_chat(chat.input);
        chat.keyboard=0;
    } else if (valid_name(chat.input)) {
        snprintf(chat.body,sizeof(chat.body),"{\"name\":\"%s\"}",chat.input);
        chat.pending=REGISTER_NAME;
        chat.keyboard=0;
    } else chat_notice(CT("Mindestens 3 Zeichen.","At least 3 characters."));
}

static void kb_input(uint32_t pressed, uint32_t repeat)
{
    int dx=!!(repeat&ORBIS_PAD_BUTTON_RIGHT)-!!(repeat&ORBIS_PAD_BUTTON_LEFT);
    int dy=!!(repeat&ORBIS_PAD_BUTTON_DOWN)-!!(repeat&ORBIS_PAD_BUTTON_UP);
    /* Sondertasten unten: wo sie in Spalten beginnen. */
    static const int under[KB_COLS]={KB_SHIFT,KB_SHIFT,KB_SPACE,KB_SPACE,KB_SPACE,KB_SPACE,KB_DELETE,KB_DELETE,KB_DONE,KB_DONE};
    static const int above[4]={0,3,6,8};
    int stickers=0;
    while (chat.keyboard==SEND_TEXT && emoji_code(stickers,level_current())) stickers++;
    if (chat.key>=KB_COUNT) {
        int i=chat.key-KB_COUNT;
        if (dx) chat.key=KB_COUNT+(i+dx+stickers)%stickers;
        if (dy>0) chat.key=i*KB_COLS/18;                     /* Zahlenreihe darunter */
        if (dy<0) chat.key=under[i*KB_COLS/18];
    } else if (chat.key<KB_CHARS) {
        int col=chat.key%KB_COLS, row=chat.key/KB_COLS;
        col=(col+dx+KB_COLS)%KB_COLS;
        row+=dy;
        if (row<0 && stickers) chat.key=KB_COUNT+(col*18/KB_COLS<stickers ? col*18/KB_COLS : stickers-1);
        else if (row<0 || row>=KB_CHARS/KB_COLS) chat.key=under[col];
        else chat.key=row*KB_COLS+col;
    } else {
        int special=chat.key-KB_SHIFT;
        if (dx) chat.key=KB_SHIFT+(special+dx+4)%4;
        if (dy<0) chat.key=KB_CHARS-KB_COLS+above[special];
        if (dy>0) chat.key=stickers ? KB_COUNT+(above[special]*18/KB_COLS<stickers ? above[special]*18/KB_COLS : 0)
                                    : above[special];
    }
    if (pressed&ORBIS_PAD_BUTTON_OPTIONS) kb_done();
    else if (pressed&ORBIS_PAD_BUTTON_SQUARE) kb_erase();
    else if ((pressed&ORBIS_PAD_BUTTON_TRIANGLE) && kb_allowed(KB_SPACE)) kb_type(" ");
    else if (pressed&ORBIS_PAD_BUTTON_L1) chat.shift=!chat.shift;
    else if (pressed&ORBIS_PAD_BUTTON_CROSS) {
        char label[5];
        if (chat.key>=KB_COUNT) kb_type(emoji_code(chat.key-KB_COUNT,level_current()));
        else if (chat.key==KB_DONE) kb_done();
        else if (chat.key==KB_SHIFT) chat.shift=!chat.shift;
        else if (chat.key==KB_DELETE) kb_erase();
        else if (!kb_allowed(chat.key)) return;
        else if (chat.key==KB_SPACE) kb_type(" ");
        else kb_type(kb_label(chat.key,label));
    }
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
        if (open && !discard_chat) receive_chat();
        else if (open && job.op==REGISTER_NAME && job.status==200 && !strcmp(job.origin,chat.origin))
            strcpy(chat.token,job.token);
        memset(&job,0,sizeof(job));
    }
    if (!open || !*chat.origin) return;
    uint64_t now=sceKernelGetProcessTime();
    if (running_chat || (!chat.pending && (!*chat.token || now<chat.next))) return;
    job.op=chat.pending ? chat.pending : FETCH;
    chat.pending=IDLE;
    if (job.op==FETCH) chat.next=now+2000000;
    strcpy(job.origin,chat.origin);
    strcpy(job.token,chat.token);
    strcpy(job.body,chat.body);
    discard_chat=chat_done=0;
    net_chat_prepare();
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
    if (!*chat.origin || chat.pending) return;
    if (select) {
        if (*chat.token && chat.count) { chat.selecting=1; chat.selected=chat_bottom(); }
    } else kb_open(*chat.token ? SEND_TEXT : REGISTER_NAME);
}

void chat_panel_input(uint32_t pressed, uint32_t repeat)
{
    revision++;
    if (pressed & ORBIS_PAD_BUTTON_CIRCLE) {
        chat.keyboard=chat.selecting=0;
        return;
    }
    if (chat.keyboard) { kb_input(pressed,repeat); return; }
    if (!chat.count || chat.pending) { chat.selecting=chat.count>0; return; }
    int delta=!!(repeat&ORBIS_PAD_BUTTON_DOWN)-!!(repeat&ORBIS_PAD_BUTTON_UP);
    if (chat.selected+delta>=0 && chat.selected+delta<chat.count) chat.selected+=delta;
    ChatLine *m=&chat.rows[chat.selected];
    if (pressed&ORBIS_PAD_BUTTON_TRIANGLE && chat.mute_count<50) {
        strcpy(chat.muted[chat.mute_count++],m->name);
        int k=0;
        for (int i=0;i<chat.count;i++)
            if (!chat_muted(chat.rows[i].name)) chat.rows[k++]=chat.rows[i];
        chat.count=k;
        chat.selected=k ? k-1 : 0;
        chat.selecting=k>0;
        chat_notice(CT("Stumm für diese Sitzung.","Muted for this session."));
    } else if (pressed&ORBIS_PAD_BUTTON_SQUARE) {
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

void chat_panel_draw(float x, float y, float w, float h, int focused)
{
    const float in=11, iw=w-2*in;
    const int joined=*chat.origin && *chat.token;
    ui_round_rect(x,y,w,h,8,0x0A0A0AFFu);
    ui_round_outline(x,y,w,h,8,1,focused||chat_panel_active() ? THEME_ACCENT : 0x1C1C1CFFu);
    ui_text("Live-Chat",x+in,y+8,15,THEME_TEXT,iw-70);
    const char *status=!*chat.origin ? "Offline" : "Online";
    float pill=ui_text_width(status,10)+14;
    ui_round_rect(x+w-in-pill,y+8,pill,16,8,0x1C1C1CFFu);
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
            char level[16];
            snprintf(level,sizeof(level),"LVL %d",m->level);
            float lw=ui_text_width(level,10);
            ui_text(m->name,tx,ly,12,THEME_ACCENT,tw-lw-6);
            ui_text_right(level,x+w-in,ly+1,10,THEME_TEXT_DIM);
            draw_body(m,tx,tw,ly+16,1,13);
            ly-=5;
        }
        chat.older=first>0;
        if (focused && !chat.selecting && (chat.older || chat.anchor))
            ui_text(CT("Hoch/Runter: Blättern","Up/Down: Scroll"),x+in+74,y+10,10,THEME_TEXT_DIM,iw-130);
    }

    const float iy=y+h-36;
    const char *action=chat.notice && sceKernelGetProcessTime()<chat.notice_until ? chat.notice :
        !*chat.origin ? CT("Offline","Offline") :
        chat.selecting ? CT("Viereck Melden · Dreieck Stumm","Square Report · Triangle Mute") :
        chat.pending==REGISTER_NAME ? CT("Anmeldung läuft …","Signing in …") :
        !joined ? CT("X  Mitmachen","X  Join") :
        focused ? CT("X Schreiben · Viereck Auswahl","X Write · Square Select") : CT("Nachricht schreiben …","Write a message …");
    ui_round_outline(x+in,iy,iw,27,8,1,focused ? THEME_ACCENT : 0x1C1C1CFFu);
    ui_text(action,x+in+9,iy+7,11,focused||chat.selecting ? THEME_TEXT : THEME_TEXT_DIM,iw-16);
}

/* Kleine Tastatur unten in der Mitte; das Chatfenster rechts bleibt frei. */
void chat_overlay_draw(void)
{
    if (!chat.keyboard) return;
    const int name=chat.keyboard==REGISTER_NAME;
    const float left=352, top=name ? 462 : 428;
    ui_rect(0,690,1280,30,0x07090AFFu);          /* alte Fusszeile abdecken */
    ui_round_rect(left-14,top,604,716-top,16,0x0E1214FAu);
    ui_round_outline(left-14,top,604,716-top,16,1,THEME_ACCENT);
    ui_text(name ? CT("Dein Name  ·  „Fertig“ nimmt die Regeln an","Your name  ·  „Done“ accepts the rules")
                 : CT("Deine Nachricht","Your message"),left,top+7,11,THEME_TEXT_DIM,500);
    char count[16];
    snprintf(count,sizeof(count),"%d / %d",kb_length(),name ? 16 : 160);
    ui_text_right(count,left+576,top+7,11,THEME_TEXT_DIM);

    /* Eingabe mit Stickern als Bild; lange Texte zeigen nur das Ende. */
    ui_round_rect(left,top+24,576,32,8,THEME_CARD);
    ChatLine typed={0,50,"",""};
    const char *tail=chat.input;
    for (;;) {
        snprintf(typed.text,sizeof(typed.text),"%s",tail);
        if (!*tail || draw_body(&typed,0,540,0,0,16)<=28) break;
        const char *end=*tail==':' ? strchr(tail+1,':') : NULL;
        if (end && end-tail<14) tail=end+1;
        else { tail++; while (((unsigned char)*tail&0xc0)==0x80) tail++; }
    }
    float line=draw_body(&typed,left+12,540,0,0,16);
    draw_body(&typed,left+12,540,top+40-line/2,1,16);

    float y0=top+62;
    if (!name) {                                  /* Sticker-Reihe */
        for (int i=0;emoji_code(i,50);i++) {
            float ex=left+i*32;
            const int focus=chat.key==KB_COUNT+i, open=emoji_code(i,level_current())!=NULL;
            ui_round_rect(ex,y0,30,32,6,focus ? THEME_CARD_SEL : THEME_PANEL_SOFT);
            if (focus) ui_round_outline(ex,y0,30,32,6,2,THEME_FOCUS);
            if (open) emoji_small_focus(i,(int)ex+15,(int)y0+16,focus);
            else ui_text_centered("?",ex+15,y0+9,12,THEME_TEXT_DIM);
        }
        y0+=36;
    }
    for (int i=0;i<KB_COUNT;i++) {
        float x,y,w=54;
        if (i<KB_CHARS) { x=left+(i%KB_COLS)*58; y=y0+(i/KB_COLS)*29; }
        else {
            static const float sx[4]={0,116,348,464}, sw[4]={112,228,112,112};
            x=left+sx[i-KB_SHIFT]; w=sw[i-KB_SHIFT]; y=y0+5*29+2;
        }
        const int focus=i==chat.key, on=kb_allowed(i);
        ui_round_rect(x,y,w,26,6,focus ? THEME_ACCENT : i==KB_DONE || (i==KB_SHIFT && chat.shift) ? THEME_CARD_SEL : THEME_CARD);
        char label[5];
        const char *text=i==KB_SHIFT ? CT("Groß (L1)","Shift (L1)") : i==KB_SPACE ? CT("Leerzeichen","Space") :
                         i==KB_DELETE ? CT("Löschen","Delete") : i==KB_DONE ? (name ? CT("Fertig","Done") : CT("Senden","Send")) :
                         kb_label(i,label);
        ui_text_centered(text,x+w/2,y+(i<KB_CHARS ? 5 : 6),i<KB_CHARS ? 14 : 12,
                         focus ? THEME_BG : on ? THEME_TEXT : 0xFFFFFF33u);
    }
    ui_text_centered(CT("X Taste   Viereck Löschen   Dreieck Leerzeichen   L1 Groß   OPTIONS Senden   O Zu",
                        "X Key   Square Delete   Triangle Space   L1 Shift   OPTIONS Send   O Close"),
                     left+288,702,10,THEME_TEXT_DIM);
}
