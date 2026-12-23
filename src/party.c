#include <stdio.h>
#include <string.h>
#include <pthread.h>
#include "party.h"
#include "party_server.h"
#include "music_api.h"
#include "theme.h"
#include "ui.h"
#include "i18n.h"
#include "log.h"

typedef struct {
    unsigned number, votes[4], used;
    uint32_t voters[256];
    char names[4][256];
} Ballot;
static Ballot ballot;
static pthread_mutex_t ballot_lock = PTHREAD_MUTEX_INITIALIZER;
static char party_host[24], party_key[33];
static uint8_t matrix[QR_SIDE][QR_SIDE];
/* Catalogue and indices belong exclusively to the app thread. */
static const ApiTrack *catalogue;
static int catalogue_size, picks[4], online, unavailable, join_failed;
static unsigned cursor;

static int new_ballot(int current)
{
    Ballot b = {.number = ballot.number + 1};
    int used = 0;
    for (int i = 0; i < catalogue_size && used < 4; i++) {
        int idx = cursor++ % catalogue_size;
        const ApiTrack *t = &catalogue[idx];
        if (idx == current || !*t->title || !memchr(t->title, 0, sizeof(t->title)) ||
            !memchr(t->path, 0, sizeof(t->path)) || !music_track_path(t->path)) continue;
        int j = 0;
        while (j < used && strcmp(b.names[j], t->title)) j++;
        if (j != used) continue;
        picks[used] = idx;
        strcpy(b.names[used++], t->title);
    }
    ballot = b;
    return used == 4;
}

int party_online(void) { return online; }

void party_leave(void)
{
    if (online && !party_close()) {
        join_failed = 1;
        kz_log("[party] join failed");
    }
    online = 0;
    catalogue = NULL;
    if (!join_failed) {
        memset(&ballot, 0, sizeof(ballot));
        memset(party_key, 0, sizeof(party_key));
        memset(matrix, 0, sizeof(matrix));
    }
}

void party_enter(const ApiTrack *tracks, int n, int current)
{
    party_leave();
    unavailable = S_PARTY_SONG;
    if (!tracks || current < 0 || current >= n || n < 5 || n > API_MAX_TRACKS || join_failed) return;
    catalogue = tracks;
    catalogue_size = n;
    cursor = current + 1;
    if (!new_ballot(current)) return;
    unavailable = S_PARTY_ERROR;
    char url[80];
    if (party_address(party_host, party_key)) {
        snprintf(url, sizeof(url), "http://%s/%s", party_host, party_key);
        if (qr_encode(url, matrix)) online = party_listen();
    }
    if (!online) {
        kz_log("[party] LAN session unavailable");
        party_leave();
    }
}

/* Called only at natural EOF. Ties go to the first card, abstention
 * preserves the player's ordinary next track. */
int party_next(int fallback, const char **path)
{
    if (!online) return -1;
    pthread_mutex_lock(&ballot_lock);
    int best = 0;
    for (int i = 1; i < 4; i++)
        if (ballot.votes[i] > ballot.votes[best]) best = i;
    int index = ballot.used ? picks[best] : -1;
    if (index >= 0) *path = catalogue[index].path;
    int ready = new_ballot(index >= 0 ? index : fallback);
    pthread_mutex_unlock(&ballot_lock);
    if (!ready) party_leave();
    return index;
}

int party_private(uint32_t ip)
{
    return ip >> 24 == 10 || ip >> 20 == 0xac1 || ip >> 16 == 0xc0a8;
}

static void escape_title(char *out, const char *s)
{
    /* At most 255 bytes, each expands to at most six bytes. */
    while (*s) {
        const char *e = *s == '<' ? "&lt;" : *s == '>' ? "&gt;" : *s == '&' ? "&amp;" :
                        *s == '"' ? "&quot;" : *s == '\'' ? "&#39;" : NULL;
        if (e) { strcpy(out, e); out += strlen(e); }
        else *out++ = *s;
        s++;
    }
    *out = 0;
}

static int phone_page(const Ballot *b, int voted, char *out)
{
    char titles[4][256*6];
    for (int i = 0; i < 4; i++) escape_title(titles[i], b->names[i]);
    int n = snprintf(out, PARTY_REPLY,
        "HTTP/1.1 200 OK\r\nContent-Type: text/html; charset=utf-8\r\nConnection: close\r\n"
        "Cache-Control: no-store\r\nReferrer-Policy: no-referrer\r\n"
        "Content-Security-Policy: default-src 'none'; style-src 'unsafe-inline'; form-action 'self'; frame-ancestors 'none'\r\n\r\n"
        "<!doctype html><meta name=viewport content='width=device-width,initial-scale=1'>"
        "<meta http-equiv=refresh content=8><title>WRLD Party</title>"
        "<style>body{background:#070b0c;color:#eef7f6;font:18px system-ui;max-width:32em;margin:8vh auto;padding:1em}"
        "h1,b{color:#2bf9da}button{display:block;width:100%%;background:#11191b;color:inherit;text-align:left;"
        "font:inherit;padding:1em;border:1px solid #2a383a;border-radius:12px;margin:12px 0;overflow-wrap:anywhere}"
        "button:enabled:active{border-color:#2bf9da}b{float:right}</style>"
        "<h1>WRLD Party</h1><p>%s %u · %s</p><form method=post><fieldset style='border:0;padding:0' %s>"
        "<button formaction='/%s/%u/0'><b>%u</b>%s</button>"
        "<button formaction='/%s/%u/1'><b>%u</b>%s</button>"
        "<button formaction='/%s/%u/2'><b>%u</b>%s</button>"
        "<button formaction='/%s/%u/3'><b>%u</b>%s</button></fieldset></form>",
        T(S_PARTY_ROUND), b->number, T(voted ? S_PARTY_SENT : S_PARTY_VOTE), voted ? "disabled" : "",
        party_key,b->number,b->votes[0],titles[0], party_key,b->number,b->votes[1],titles[1],
        party_key,b->number,b->votes[2],titles[2], party_key,b->number,b->votes[3],titles[3]);
    return n > 0 && n < PARTY_REPLY ? n : 0;
}

static int header_is(const char *a, const char *b)
{
    while (*a && *b) {
        char c = *a++;
        if (c >= 'A' && c <= 'Z') c += 32;
        if (c != *b++) return 0;
    }
    return !*a && !*b;
}

/* One complete, bodyless HTTP/1.1 request per connection. Caller reserves
 * one extra byte. Only the exact four POST targets can change state. */
static int route_request(char *req, size_t n, uint32_t ip, char *out)
{
    if (!party_private(ip) || !*party_key || n < 4 || n > PARTY_LIMIT ||
        memchr(req, 0, n) || memcmp(req+n-4, "\r\n\r\n", 4)) return 0;
    req[n] = 0;
    if (strstr(req, "\r\n\r\n") != req+n-4) return 0;
    char *end = strstr(req, "\r\n");
    *end = 0;
    int host = 0, length = 0;
    for (char *h = end+2; h != req+n-2; h = end+2) {
        end = strstr(h, "\r\n");
        if (!end) return 0;
        *end = 0;
        char *v = strchr(h, ':');
        if (!v || v == h) return 0;
        *v++ = 0;
        if (h[strspn(h, "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-")]) return 0;
        while (*v == ' ') v++;
        for (char *p = v; *p; p++) if ((unsigned char)*p < 32 || *p == 127) return 0;
        if (header_is(h,"host") && (host++ || strcmp(v,party_host))) return 0;
        if (header_is(h,"content-length") && (length++ || strcmp(v,"0"))) return 0;
        if (header_is(h,"transfer-encoding") || header_is(h,"expect")) return 0;
    }
    if (!host) return 0;
    char route[96];
    snprintf(route,sizeof(route),"GET /%s HTTP/1.1",party_key);
    int post = strcmp(req,route) != 0;
    pthread_mutex_lock(&ballot_lock);
    unsigned j = 0;
    while (j < ballot.used && ballot.voters[j] != ip) j++;
    if (post) {
        int i;
        for (i = 0; i < 4; i++) {
            snprintf(route,sizeof(route),"POST /%s/%u/%d HTTP/1.1",party_key,ballot.number,i);
            if (!strcmp(req,route)) break;
        }
        if (i == 4 || !length || j == 256) { pthread_mutex_unlock(&ballot_lock); return 0; }
        if (j == ballot.used) {
            ballot.voters[ballot.used++] = ip;
            ballot.votes[i]++;
        }
    }
    Ballot b = ballot;
    pthread_mutex_unlock(&ballot_lock);
    if (post) return snprintf(out,PARTY_REPLY,"HTTP/1.1 303 See Other\r\nLocation: /%s\r\n"
        "Cache-Control: no-store\r\nReferrer-Policy: no-referrer\r\nConnection: close\r\nContent-Length: 0\r\n\r\n",party_key);
    return phone_page(&b, j < b.used, out);
}

int party_request(char *req, size_t n, uint32_t ip, char *out)
{
    int size = route_request(req,n,ip,out);
    if (size) return size;
    return snprintf(out,PARTY_REPLY,
        "HTTP/1.1 404 Not Found\r\nConnection: close\r\nContent-Length: 0\r\n\r\n");
}

void party_draw(const char *title, double pos, double dur)
{
    ui_text("WRLD Party", 62, 42, 42, THEME_ACCENT, 550);
    if (!online) {
        ui_text_centered(T(unavailable), 640, 320, 25, THEME_TEXT);
        ui_draw_footer(T(S_QUIZ_EXIT), "");
        return;
    }
    pthread_mutex_lock(&ballot_lock);
    Ballot b = ballot;
    pthread_mutex_unlock(&ballot_lock);
    ui_round_rect(62, 127, 386, 478, 20, THEME_CARD);
    ui_rect(91, 156, 328, 328, THEME_TEXT);
    for (int y = 0; y < QR_SIDE; y++) for (int x = 0; x < QR_SIDE; x++)
        if (matrix[y][x]) ui_rect(123+x*8,188+y*8,8,8,THEME_BG);
    ui_text_centered(T(S_PARTY_SCAN),255,506,23,THEME_BRAND);
    ui_text_centered(party_host,255,548,19,THEME_TEXT_DIM);
    char line[100];
    snprintf(line,sizeof(line),"%s   /   %s %u",T(S_PARTY_NEXT),T(S_PARTY_ROUND),b.number);
    ui_text(line,502,62,24,THEME_BRAND,680);
    for (int i = 0; i < 4; i++) {
        int y = 127+i*101;
        ui_round_rect(502,y,714,88,12,THEME_CARD);
        snprintf(line,sizeof(line),"0%d",i+1);
        ui_text(line,524,y+24,25,THEME_ACCENT,60);
        ui_text(b.names[i],591,y+23,26,THEME_TEXT,520);
        snprintf(line,sizeof(line),"%u",b.votes[i]);
        ui_text_centered(line,1164,y+22,28,THEME_BRAND);
        ui_rect(524,y+72,670,4,THEME_TRACK_BG);
        if (b.used) ui_rect(524,y+72,670.f*b.votes[i]/b.used,4,THEME_ACCENT);
    }
    ui_text(T(S_PARTY_VOTE),502,548,21,THEME_TEXT_DIM,710);
    ui_text(title && *title ? title : T(S_PARTY_SONG),62,627,21,THEME_TEXT,1154);
    ui_rect(62,666,1154,4,THEME_TRACK_BG);
    if (dur > 0 && pos > 0 && pos <= dur) ui_rect(62,666,1154*pos/dur,4,THEME_ACCENT);
    ui_draw_footer(T(S_PARTY_KEYS),"");
}
