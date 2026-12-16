#include "../src/party.c"
#define TEST_HOST "192.168.1.99:8999"
#define TEST_KEY "0123456789abcdef0123456789abcdef"
#define HOST_LINE " HTTP/1.1\r\nHost: " TEST_HOST "\r\n"
#define POST_END HOST_LINE "Content-Length: 0\r\n\r\n"
static int listening;
int party_address(char host[24], char key[33]) {
    strcpy(host,TEST_HOST);
    strcpy(key,TEST_KEY);
    return 1;
}
int party_listen(void) { assert(!listening); return listening = 1; }
int party_close(void) { assert(listening); listening = 0; return 1; }

static char response[PARTY_REPLY];
static int simulate(const char *s, uint32_t ip)
{
    char input[PARTY_LIMIT+1];
    size_t n = strlen(s);
    assert(n <= PARTY_LIMIT);
    memcpy(input,s,n+1);
    int size = party_request(input,n,ip,response);
    assert(size > 0 && size < PARTY_REPLY);
    if (!strncmp(response,"HTTP/1.1 404 Not Found\r\n",24)) return 0;
    return size;
}

static void check_party(void)
{
    uint32_t ip = 0xc0a80105;
    assert(party_private(0x0affffff) && party_private(0xac100000) && party_private(0xac1fffff));
    assert(!party_private(0xac200000) && !party_private(0x7f000001) && !party_private(0xa9fe0001));
    profile_queue_count = g.local_queue = 0;
    S = (EngineStatus){.state=PLAYER_PLAYING,.count=g_track_count,.index=0};
    sync_playing();
    set_tab(TAB_EXTRAS,0);
    g.focus = F_EXTRAS;
    extras_select(EXTRA_PARTY);
    press(ORBIS_PAD_BUTTON_CROSS);
    assert(listening && extras_active() == EXTRA_PARTY && frame_signature() != frame_signature());
    press(ORBIS_PAD_BUTTON_CIRCLE);
    assert(!listening && !*party_key && !extras_active());
    press(ORBIS_PAD_BUTTON_CROSS);
    assert(listening);
    /* Full 33x33 straight matrix independently decoded with OpenCV
     * QRCodeDetector for http:// TEST_HOST / TEST_KEY, v4-L mask 0. */
    static const uint64_t reference[33] = {
        0x1fc99337fULL, 0x104773341ULL, 0x175dd555dULL,
        0x174ee335dULL, 0x17444335dULL, 0x104882241ULL,
        0x1fd55557fULL, 0x001ddee00ULL, 0x1df67ccc4ULL,
        0x14866cc6dULL, 0x15e891041ULL, 0x07921991aULL,
        0x0c511df41ULL, 0x0b939dce5ULL, 0x1bfb4009bULL,
        0x0f89ffefaULL, 0x0cd25de63ULL, 0x04965dc65ULL,
        0x08489980bULL, 0x1cae3ba0aULL, 0x08651de6bULL,
        0x0a079dc69ULL, 0x11cb4883fULL, 0x0a81cce2aULL,
        0x16da5dff8ULL, 0x00125551fULL, 0x1fd89575fULL,
        0x105608b18ULL, 0x175d1ddf8ULL, 0x174395699ULL,
        0x175f44491ULL, 0x1051eedfaULL, 0x1fde59923ULL,
    };
    for (int y=0;y<33;y++) {
        uint64_t row = 0;
        for (int x=0;x<33;x++) row = row*2 + matrix[y][x];
        assert(row == reference[y]);
    }
    uint8_t scratch[33][33];
    char long_text[80];
    memset(long_text,'x',79);
    long_text[79]=0;
    assert(!qr_encode(long_text,scratch));
    long_text[78]=0;
    assert(qr_encode(long_text,scratch));
    const char *get = "GET /" TEST_KEY HOST_LINE "\r\n";
    assert(!simulate(get,0x08080808));
    assert(simulate(get,ip) && strstr(response,"200 OK"));
    const char *bad[] = {
        "GET /" HOST_LINE "\r\n", "GET /" TEST_KEY "0" HOST_LINE "\r\n",
        "POST /0123456789abcdef0123456789abcdee/1/0" POST_END,
        "GET /" TEST_KEY "/1/0" HOST_LINE "\r\n",
        "POST /" TEST_KEY "/1/4" POST_END, "POST /" TEST_KEY "/1/-1" POST_END,
        "POST /" TEST_KEY "/1/1x" POST_END, "POST /" TEST_KEY "/1/01" POST_END,
        "POST /" TEST_KEY "/1/2" HOST_LINE "Transfer-Encoding: chunked\r\n\r\n",
        "POST /" TEST_KEY "/1/2" HOST_LINE "Content-Length: 99\r\n\r\n",
        "POST /" TEST_KEY "/1/2" POST_END "x", "POST /" TEST_KEY "/1/2" POST_END "GET /\r\n\r\n",
        "POST /" TEST_KEY "/1/2 HTTP/1.1\r\nHost: example.org\r\nContent-Length: 0\r\n\r\n",
        "POST /" TEST_KEY "/1/2" HOST_LINE "Content-Length: 0\r\nContent-Length: 0\r\n\r\n",
        "POST /" TEST_KEY "/1/2" HOST_LINE "Content-Length: 0\r\n", "GET /\n\n",
        "POST /" TEST_KEY "/1/2" HOST_LINE "Content-Length: 0\r\n\rX: bad\r\n\r\n"
    };
    for (unsigned i=0; i<sizeof(bad)/sizeof(*bad); i++) assert(!simulate(bad[i],ip));
    char big[PARTY_LIMIT+2];
    int prefix = snprintf(big,sizeof(big),"POST /" TEST_KEY "/1/0" HOST_LINE "Content-Length: 0\r\nX: ");
    memset(big+prefix,'a',PARTY_LIMIT+1-prefix);
    memcpy(big+PARTY_LIMIT-3,"\r\n\r\n",4);
    assert(party_request(big,PARTY_LIMIT+1,ip,response) && strstr(response,"404 Not Found"));
    memcpy(big+PARTY_LIMIT-4,"\r\n\r\n",4);
    big[prefix] = 0;
    assert(party_request(big,PARTY_LIMIT,ip,response) && strstr(response,"404 Not Found") && !ballot.used);
    big[prefix] = 'a';
    assert(party_request(big,PARTY_LIMIT,ip,response) && ballot.votes[0]==1);
    assert(simulate("POST /" TEST_KEY "/1/3" POST_END,ip) && !ballot.votes[3]);
    strcpy(ballot.names[0],"<b>\"'&");
    assert(simulate(get,ip) && strstr(response,"&lt;b&gt;&quot;&#39;&amp;") && strstr(response,"disabled"));
    for (int i=1;i<=2;i++) assert(simulate("POST /" TEST_KEY "/1/3" POST_END,ip+i));
    int winner = picks[3];
    const char *path = NULL;
    assert(party_next(1,&path)==winner && !strcmp(path,g_tracks[winner].path));
    assert(!simulate("POST /" TEST_KEY "/1/3" POST_END,ip) && !ballot.used);
    assert(party_next(1,&path)==-1 && ballot.number==3);
    for (int i=0;i<12;i++) {
        char vote[200];
        snprintf(vote,sizeof(vote),"POST /" TEST_KEY "/3/%d" POST_END,i<3 ? 0 : i<9 ? 1 : i<11 ? 2 : 3);
        assert(simulate(vote,ip+i));
    }
    assert(ballot.used==12 && ballot.votes[1]==6);
    puts("[preview] Party: QR reference, LAN, session, framing, 2048-byte limit, escaping, one vote, EOF and exit OK");
}
