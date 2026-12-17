#include "../src/chat.c"

static const char *mock_page =
    "{\"messages\":[{\"id\":11,\"name\":\"Nova\",\"level\":7,\"text\":\"Wer ist heute bei der WRLD Party dabei? :think:\"},"
    "{\"id\":12,\"name\":\"Skyline\",\"level\":3,\"text\":\"Ich bin dabei! :juice: Mein erster Song ist schon in der Warteschlange.\"},"
    "{\"id\":13,\"name\":\"Echo_99\",\"level\":10,\"text\":\"Ich starte gleich noch eine Runde im Quiz. Mir fehlen nur ein paar Punkte bis zum nächsten Level. Wer spielt mit? Wir starten in fünf Minuten. :heartbreak:\"},"
    "{\"id\":14,\"name\":\"Wave\",\"level\":5,\"text\":\"Bin bereit :world: :think:   Mein Tipp für die nächste Runde: Kopfhörer auf!\"}]}";
static int mock_status=200, calls_chat, cancelled_chat;
static const char *mock_reply;
static char last_post[1500];
void net_chat_prepare(void) {}
void net_chat_cancel(void) { cancelled_chat++; }
int net_chat(const char *origin,const char *path,const char *token,const char *body,char *out,size_t cap)
{
    char url[384];
    snprintf(url,sizeof(url),"%s%s",origin,path);
    assert(chat_target(origin,url,body!=NULL));
    assert(!strcmp(origin,"https://chat.example"));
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

static void check_chat(void)
{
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
    /* Tasten: gross "w", "a"; L1/R1 wechseln dabei nicht den Bereich */
    handle_input(0,ORBIS_PAD_BUTTON_RIGHT,0);
    handle_input(ORBIS_PAD_BUTTON_L1,0,0);
    handle_input(ORBIS_PAD_BUTTON_CROSS,0,0);
    handle_input(ORBIS_PAD_BUTTON_L1,0,0);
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
    chat_tick(1);
    assert(calls_chat==2);
    chat_poll_test("{\"messages\":[}");
    assert(chat.count==4 && chat.notice);
    char huge[8000];
    snprintf(huge,sizeof(huge),"{\"messages\":[{\"id\":1,\"name\":\"Fox\",\"level\":1,\"text\":\"%07000d\"}]}",1);
    chat_poll_test(huge);
    assert(chat.count==4);
    chat_poll_test("{\"messages\":[{\"id\":1,\"name\":\"Fox\",\"level\":1,\"text\":\"%n%s\\\"\"}]}");
    assert(chat.count==1 && !strcmp(chat.rows[0].text,"%n%s\""));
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
    handle_input(0,ORBIS_PAD_BUTTON_UP,0);             /* von q zu den Zahlen */
    handle_input(0,ORBIS_PAD_BUTTON_UP,0);             /* weiter zur Sticker-Reihe */
    assert(chat.key==KB_COUNT);
    for (int i=0;i<14;i++) handle_input(0,ORBIS_PAD_BUTTON_RIGHT,0);
    assert(chat.key==KB_COUNT);                        /* Level 1: nur :world: */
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
    remove(SERVER);
    remove(ACCOUNT);
    puts("[preview] Chat origin, login, polling, JSON, 401, mute, report and input OK");
}
