#include "../src/chat.c"

static const char *mock_page =
    "{\"messages\":[{\"id\":11,\"name\":\"Nova\",\"level\":7,\"stamp\":1700000011,\"text\":\"Wer ist heute bei der WRLD Party dabei? :think:\"},"
    "{\"id\":12,\"name\":\"Skyline\",\"level\":3,\"stamp\":1700000012,\"text\":\"Ich bin dabei! :juice: Mein erster Song ist schon in der Warteschlange.\"},"
    "{\"id\":13,\"name\":\"Echo_99\",\"level\":10,\"stamp\":1700000013,\"text\":\"Ich starte gleich noch eine Runde im Quiz. Mir fehlen nur ein paar Punkte bis zum nächsten Level. Wer spielt mit? Wir starten in fünf Minuten. :heartbreak:\"},"
    "{\"id\":14,\"name\":\"Wave\",\"level\":5,\"stamp\":1700000014,\"text\":\"Bin bereit :world: :think:   Mein Tipp für die nächste Runde: Kopfhörer auf!\",\"crown\":1}]}";
static int mock_status=200, calls_chat, cancelled_chat;
static const char *mock_reply;
static char last_post[1500];
void net_chat_prepare(int slot) {}
void net_chat_cancel(int slot) { cancelled_chat++; }
static int mock_cup(const char *path, const char *token, const char *body, char *out, size_t cap);
static int mock_cards(const char *path, const char *token, const char *body, char *out, size_t cap);
int net_chat(const char *origin,const char *path,const char *token,const char *body,char *out,size_t cap)
{
    char url[384];
    snprintf(url,sizeof(url),"%s%s",origin,path);
    assert(chat_target(origin,url,body!=NULL));
    assert(!strcmp(origin,"https://chat.example"));
    if (!strncmp(path,"/cup",4)) return mock_cup(path,token,body,out,cap);
    if (!strncmp(path,"/cards",6)) return mock_cards(path,token,body,out,cap);
    calls_chat++;
    if (!strcmp(path,"/register")) {
        assert(!*token && !strcmp(body,"{\"name\":\"Wave\"}"));
        char fake[65];
        memset(fake,'a',64);
        fake[64]=0;
        snprintf(out,cap,"{\"token\":\"%s\"}",fake);
    } else {
        assert(valid_token(token));
        if (body) strcpy(last_post,body);
        snprintf(out,cap,"%s",body ? (!strcmp(path,"/send") ? "{\"id\":15}" : "{}") : mock_reply);
    }
    return mock_status;
}

static void chat_poll_test(const char *page)
{
    mock_reply=page;
    test_elapsed+=2100000;
    chat_tick(1);
    chat_tick(1);
}

static int kb_cell(int key) { return key<KB_CHARS ? key : KB_CHARS+kb_low_col[key-KB_CHARS]; }
static int kb_steps(int from, int to, int cols)
{
    int dx=abs(from%cols-to%cols);
    return (dx<cols-dx ? dx : cols-dx)+abs(from/cols-to/cols);
}

/* Schreibt Saetze mit echten Tastendruecken und zaehlt sie gegen die Tastatur aus 1.01. */
static void check_keyboard(void)
{
    static const char old_de[]="1234567890qwertzuiopasdfghjkl\1yxcvbnm\2\3\4.,!?-_:'()";
    static const char old_en[]="1234567890qwertyuiopasdfghjkl'zxcvbnm,.?";
    static const char *const say[2][5]={
        {"Hallo, wie heißt der Song?","Ich finde das neue Album richtig stark.","Wer kommt heute Abend noch online?","Bin müde, bis morgen.","Kannst du bitte die Lyrics schreiben?"},
        {"Hello, what is this song called?","I think the new album is really good.","Who is still awake tonight?","I'm tired, see you tomorrow.","Can you write the lyrics please?"}};
    int lang=i18n_lang();
    memset(&chat,0,sizeof(chat));
    for (int l=0;l<2;l++) {
        int before=0, now=0;
        i18n_set(l ? LANG_EN : LANG_DE);
        for (int s=0;s<5;s++) {
            const char *want=say[l][s];
            int old_key=10;
            for (const char *p=want;*p;p++) {
                char c=*p;
                if (c==' ') { before++; continue; }
                if ((unsigned char)c==0xc3) { p++; c=(unsigned char)*p==0xa4 ? 1 : (unsigned char)*p==0xb6 ? 2 : (unsigned char)*p==0xbc ? 3 : 4; }
                if (c>='A' && c<='Z') { c+=32; before+=2; }              /* L1 an und wieder aus */
                const char *at=strchr(l ? old_en : old_de,c);
                assert(at);
                int key=(int)(at-(l ? old_en : old_de));
                before+=kb_steps(old_key,key,10)+1;
                old_key=key;
            }
            chat.input[0]=0;
            kb_open(SEND_TEXT);
            while (strcmp(chat.input,want)) {
                size_t n=strlen(chat.input);
                uint32_t button=0;
                for (int i=0;i<chat.suggest_count && !button;i++) {
                    size_t len=strlen(chat.suggest[i]);
                    int gap=chat.word && !chat.input[chat.word] && chat.input[chat.word-1]!=' ';
                    if (!strncmp(want+chat.word+gap,chat.suggest[i],len) && strchr(" ,.?",want[chat.word+gap+len]))
                        button=i==0 ? ORBIS_PAD_BUTTON_L2 : i==1 ? ORBIS_PAD_BUTTON_R1 : ORBIS_PAD_BUTTON_R2;
                }
                if (!button && chat.spaced && want[n-1]!=' ') n--;         /* Satzzeichen ersetzt das Leerzeichen */
                if (!button && want[n]==' ') button=ORBIS_PAD_BUTTON_TRIANGLE;
                if (!button) {
                    char label[5], next[5]={want[n],(unsigned char)want[n]>=0xc0 ? want[n+1] : 0};
                    if (*next>='A' && *next<='Z') { chat_panel_input(ORBIS_PAD_BUTTON_L1,0); now++; }
                    int key=0;
                    while (key<KB_COUNT && (key==KB_PAGE || key==KB_STICKER || key==KB_DONE || strcmp(kb_label(key,label),next))) key++;
                    assert(key<KB_COUNT);
                    now+=kb_steps(kb_cell(chat.key),kb_cell(key),KB_COLS);
                    chat.key=key;
                    button=ORBIS_PAD_BUTTON_CROSS;
                }
                chat_panel_input(button,0);
                now++;
                assert(chat.spaced || !strncmp(chat.input,want,strlen(chat.input)));
                assert(strlen(chat.input)<=strlen(want)+1 && now<2000);
            }
        }
        printf("[preview] Chat keyboard %s: %d presses, 1.01 needed %d\n",l ? "EN" : "DE",now,before);
        assert(now*2<before);
    }
    i18n_set(LANG_DE);
    kb_open(SEND_TEXT);
    strcpy(chat.input,"fur");
    kb_suggest();
    assert(!strcmp(chat.suggest[0],"für"));                /* Umlaut ergaenzt */
    strcpy(chat.input,"Hi, Ich");                          /* fertiges Wort: naechstes Wort samt Leerzeichen */
    kb_suggest();
    assert(!strcmp(chat.suggest[0],"bin"));
    chat_panel_input(ORBIS_PAD_BUTTON_L2,0);
    assert(!strcmp(chat.input,"Hi, Ich bin "));
    strcpy(chat.input,"Sky");
    chat.count=1;
    strcpy(chat.rows[0].name,"Skyline_9");
    strcpy(chat.rows[0].text,":world: Papierflieger");
    kb_suggest();
    assert(!strcmp(chat.suggest[0],"Skyline_9"));          /* Namen und Woerter aus dem Chat */
    chat_panel_input(ORBIS_PAD_BUTTON_L2,0);
    assert(!strcmp(chat.input,"Skyline_9 "));
    chat_panel_input(ORBIS_PAD_BUTTON_CIRCLE,0);
    assert(!chat.keyboard);
    kb_open(SEND_TEXT);
    assert(!strcmp(chat.input,"Skyline_9 "));              /* Entwurf bleibt */
    memset(chat.input,'a',159);
    strcpy(chat.input+159," ");
    kb_suggest();
    chat_panel_input(ORBIS_PAD_BUTTON_L2,0);
    assert(kb_length()==160);
    memset(chat.input,'a',157);
    chat.input[157]=0;
    kb_type(":world:");                                    /* passt nicht mehr ganz: Text bleibt sendbar */
    assert(kb_length()==157);
    kb_type("ä");
    assert(kb_length()==158);
    for (int page=0;page<3;page++) {                       /* jede Taste in jede Richtung */
        kb_page(page);
        for (int key=0;key<KB_COUNT;key++) for (int d=0;d<9;d++) {
            if (key<KB_CHARS && key>=kb_slots()) continue;
            chat.key=key;
            kb_move(d%3-1,d/3-1);
            assert(chat.key>=0 && chat.key<KB_COUNT && (chat.key>=KB_CHARS || chat.key<kb_slots()));
        }
    }
    memset(&chat,0,sizeof(chat));
    i18n_set(lang);
}

static void check_chat(void)
{
    check_keyboard();
    assert(chat_origin("http://10.0.0.1:8765") && chat_origin("http://172.31.255.1"));
    assert(chat_origin("http://192.168.1.1") && chat_origin("https://chat.example:443"));
    const char *bad[]={"http://8.8.8.8","http://localhost","http://172.32.0.1","http://010.1.1.1",
        "https://good@bad","https://bad/path","https://bad:65536","https://bad\n","http://10.1.1.1.evil"};
    for (size_t i=0;i<sizeof(bad)/sizeof(*bad);i++) assert(!chat_origin(bad[i]));
    assert(!chat_target("https://chat.example","https://chat.example.evil/send",1));
    assert(!chat_target("https://chat.example","https://chat.example:444/send",1));
    remove(SERVER);
    remove(ACCOUNT);
    /* Alles laeuft im Radio: X auf dem Chatfenster oeffnet die Tastatur. */
    set_tab(TAB_RADIO,0);
    g.focus=F_RADIO;
    fm.focus=RF_CHAT;
    chat_enter();
    handle_input(ORBIS_PAD_BUTTON_CROSS,0,0);
    assert(!chat_panel_active() && !calls_chat);       /* ohne Server passiert nichts */
    FILE *f=fopen(SERVER,"wb");
    assert(f);
    fputs("https://chat.example\r\n",f);
    fclose(f);
    chat_enter();
    chat_tick(1);
    assert(!calls_chat && !*chat.token);
    handle_input(ORBIS_PAD_BUTTON_CROSS,0,0);
    assert(chat.keyboard==REGISTER_NAME && !extras_active() && g.tab==TAB_RADIO);
    /* Tasten: gross "w" (L1 gilt fuer einen Buchstaben), "a"; L1/R1 wechseln dabei nicht den Bereich */
    chat.key=0;
    handle_input(0,ORBIS_PAD_BUTTON_RIGHT,0);
    handle_input(ORBIS_PAD_BUTTON_L1,0,0);
    handle_input(ORBIS_PAD_BUTTON_CROSS,0,0);
    handle_input(ORBIS_PAD_BUTTON_R1,0,0);
    assert(g.tab==TAB_RADIO && chat.keyboard);
    handle_input(0,ORBIS_PAD_BUTTON_LEFT,0);
    handle_input(0,ORBIS_PAD_BUTTON_DOWN,0);
    handle_input(ORBIS_PAD_BUTTON_CROSS,0,0);
    handle_input(ORBIS_PAD_BUTTON_TRIANGLE,0,0);      /* Leerzeichen im Namen: nichts */
    assert(!strcmp(chat.input,"Wa"));
    strcat(chat.input,"vex");
    handle_input(ORBIS_PAD_BUTTON_SQUARE,0,0);
    assert(!strcmp(chat.input,"Wave"));
    handle_input(ORBIS_PAD_BUTTON_OPTIONS,0,0);
    assert(!chat_panel_active());
    mock_reply=mock_page;
    chat_tick(1);
    chat_tick(1);
    chat_tick(1);
    assert(chat.count==4 && valid_token(chat.token) && calls_chat==2 && chat_registered() && !chat_registered());
    assert(chat.rows[0].stamp==1700000011);
    char when[16];
    stamp_text(1700000011,when,sizeof(when));          /* 22:13 UTC, Konsole auf UTC+1 */
    assert(!strcmp(when,CT("14.11. 23:13","11/14 23:13")));
    stamp_text(1,when,sizeof(when));
    assert(!*when);
    chat_tick(1);
    assert(calls_chat==2);
    chat_poll_test("{\"messages\":[}");
    assert(chat.count==4 && chat.notice);
    char huge[8000];
    snprintf(huge,sizeof(huge),"{\"messages\":[{\"id\":1,\"name\":\"Fox\",\"level\":1,\"stamp\":1,\"text\":\"%07000d\"}]}",1);
    chat_poll_test(huge);
    assert(chat.count==4);
    chat_poll_test("{\"messages\":[{\"id\":1,\"name\":\"Fox\",\"level\":1,\"stamp\":1,\"text\":\"%n%s\\\"\"}]}");
    assert(chat.count==1 && !strcmp(chat.rows[0].text,"%n%s\"") && chat.rows[0].stamp==1);
    chat_poll_test("{\"messages\":[{\"id\":1,\"name\":\"Fox\",\"level\":1,\"text\":\"alt\"}]}");
    assert(chat.count==1 && !strcmp(chat.rows[0].text,"alt") && !chat.rows[0].stamp);
    chat_poll_test("{\"messages\":[{\"id\":1,\"name\":\"Fox\",\"level\":1,\"stamp\":1,\"text\":\"a\",\"crown\":1},"
                   "{\"id\":2,\"name\":\"Owl\",\"level\":1,\"stamp\":1,\"text\":\"b\",\"crown\":0}]}");
    assert(chat.count==2 && chat.rows[0].crown && !chat.rows[1].crown);
    chat_poll_test("{\"messages\":[{\"id\":3,\"name\":\"Fox\",\"level\":1,\"stamp\":1,\"text\":\"a\",\"crown\":2}]}");
    assert(chat.count==2);
    chat_poll_test(mock_page);
    chat.older=1;                                      /* setzt sonst das Zeichnen */
    handle_input(0,ORBIS_PAD_BUTTON_UP,0);
    handle_input(0,ORBIS_PAD_BUTTON_UP,0);
    assert(fm.focus==RF_CHAT && chat.anchor==12);
    handle_input(0,ORBIS_PAD_BUTTON_DOWN,0);
    handle_input(0,ORBIS_PAD_BUTTON_DOWN,0);
    assert(fm.focus==RF_CHAT && !chat.anchor);
    handle_input(ORBIS_PAD_BUTTON_SQUARE,0,0);         /* Auswahl */
    assert(chat.selecting);
    handle_input(0,ORBIS_PAD_BUTTON_UP,0);
    handle_input(ORBIS_PAD_BUTTON_SQUARE,0,0);         /* melden */
    chat_tick(1); chat_tick(1);
    assert(!strcmp(last_post,"{\"id\":13}") && !chat_panel_active());
    handle_input(ORBIS_PAD_BUTTON_SQUARE,0,0);
    handle_input(ORBIS_PAD_BUTTON_TRIANGLE,0,0);       /* stumm */
    handle_input(ORBIS_PAD_BUTTON_CIRCLE,0,0);
    chat_poll_test(mock_page);
    assert(chat.count==3);
    xp=0;
    handle_input(ORBIS_PAD_BUTTON_CROSS,0,0);
    assert(chat.keyboard==SEND_TEXT);
    chat.key=KB_CHARS-1;
    handle_input(ORBIS_PAD_BUTTON_L3,0,0);
    handle_input(ORBIS_PAD_BUTTON_L3,0,0);             /* Sticker-Seite, Auswahl bleibt auf einem Sticker */
    assert(chat.page==PAGE_STICKER && chat.key==kb_slots()-1);
    handle_input(ORBIS_PAD_BUTTON_CROSS,0,0);          /* Level 1: gesperrt */
    assert(!*chat.input);
    chat.key=0;
    handle_input(ORBIS_PAD_BUTTON_CROSS,0,0);
    assert(!strcmp(chat.input,":world:"));
    handle_input(ORBIS_PAD_BUTTON_SQUARE,0,0);         /* Sticker am Stueck loeschen */
    assert(!*chat.input);
    handle_input(ORBIS_PAD_BUTTON_CROSS,0,0);
    handle_input(ORBIS_PAD_BUTTON_OPTIONS,0,0);
    chat_tick(1); chat_tick(1);
    assert(strstr(last_post,":world:"));
    handle_input(ORBIS_PAD_BUTTON_CROSS,0,0);
    strcpy(chat.input,"Test \"\\");
    handle_input(ORBIS_PAD_BUTTON_OPTIONS,0,0);
    chat_tick(1); chat_tick(1);
    assert(strstr(last_post,"Test \\\"\\\\"));
    mock_status=401;
    chat_poll_test("{}");
    assert(!*chat.token && !chat.count);
    int before=calls_chat;
    chat_poll_test("{}");
    assert(before==calls_chat);
    f=fopen(SERVER,"wb"); assert(f); fputs("https://other.example",f); fclose(f);
    chat_enter(); chat_tick(1); assert(!*chat.token && before==calls_chat); chat_leave();
    f=fopen(SERVER,"wb"); assert(f); fputs("https://chat.example",f); fclose(f);
    mock_status=200;
    chat_enter();
    chat_poll_test(mock_page);
    assert(chat.count==4);
    mock_status=503;
    chat_poll_test("{}");
    assert(chat.count==4 && chat.notice);
    mock_status=200;
    chat_poll_test("{\"messages\":[]}");
    assert(!chat.count);
    test_elapsed+=2100000;
    mock_reply=mock_page;
    chat_tick(1);
    assert(running_chat);
    before=calls_chat;
    chat_leave();
    chat_tick(0);
    assert(cancelled_chat && !running_chat && !chat.count && calls_chat==before);
    chat_enter();
    chat_poll_test(mock_page);
    assert(chat.count==4);
    /* Zu alte Version: dauerhaft gesperrt, kein weiteres Polling, Tastatur bleibt zu. */
    mock_status=480;
    chat_poll_test("{}");
    assert(app_outdated);
    before=calls_chat;
    chat_tick(1);
    assert(calls_chat==before);
    handle_input(ORBIS_PAD_BUTTON_CROSS,0,0);
    assert(!chat_panel_active());
    app_outdated=0;   /* check_chat() laeuft mehrfach im selben Prozess, Flag nicht ueberleben lassen */
    remove(SERVER);
    remove(ACCOUNT);
    puts("[preview] Chat origin, login, polling, JSON, 401, mute, report, input and version gate OK");
}
