/*
 * net.c - HTTP(S)-Client auf Basis von sceHttp (PS4).
 *
 * Medien-Anfragen (Chat nutzt separat TLS-Pruefung ohne Redirects):
 *  - Das Server-Zertifikat wird geprueft (siehe tls_check_disabled).
 *  - sceHttp folgt Redirects standardmaessig. Falls ein 3xx trotzdem
 *    ankommt, wird "Location" manuell verfolgt (max. 5 Spruenge).
 */
#include <stdio.h>
#include <stdlib.h>
#include <ctype.h>
#include <string.h>
#include <strings.h>
#include <stdbool.h>

#include <ps5.h>

#include "net.h"
#include "update.h"
#include "chat_net.h"
#ifndef KZ_BGM_MODULE
#include "explore.h"
#include "cloud.h"
#include "party_server.h"
#include <errno.h>
#include <unistd.h>
#include <fcntl.h>
#endif
#include "log.h"
#include "music_api.h"
#include "radio.h"

#define NET_USER_AGENT       "JuiceBox (PlayStation 4)"
#define NET_POOL_SIZE        (32 * 1024)
#define NET_SSL_POOL_SIZE    (256 * 1024)
#define NET_HTTP_POOL_SIZE   (512 * 1024)
#define NET_HEADER_OVERWRITE 0           /* SCE_HTTP_HEADER_OVERWRITE */
#define NET_HTTPS_FLAG_SERVER_VERIFY 0x01u
#define NET_MAX_REDIRECTS    5
#define NET_HEADER_MAX       (32 * 1024)          /* ab Werk 5000 Bytes, GitHub schickt beim Download ueber 5700 */
#define NET_URL_MAX          2048
#define RESPONSE_LIMIT       (64u * 1024 * 1024)        /* Obergrenze fuer Antworten im Speicher */
#define DOWNLOAD_LIMIT       (1024LL * 1024 * 1024)     /* groesste Datei, die gespeichert wird */

static int  s_net_mem_id  = -1;
static int  s_ssl_ctx_id  = -1;
static int  s_http_ctx_id = -1;
static bool s_inited      = false;

/* Zertifikate werden geprueft. Nur wer selbst die Datei anlegt, kann das fuer
 * Musik und Cover abschalten (falls eine Konsole eine Kette nicht kennt). */
static int tls_check_disabled(void)
{
    static int state = -1;
    if (state < 0) {
        FILE *f = fopen("/data/juicebox/tls_off.txt", "rb");
        state = f != NULL;
        if (f) fclose(f);
        if (state) kz_log("[net] Zertifikatspruefung per tls_off.txt abgeschaltet");
    }
    return state;
}

static int32_t skip_ssl_verify(int32_t ssl_ctx, uint32_t verify_err, void *const certs[], int32_t cert_num, void *arg)
{
    (void)ssl_ctx; (void)verify_err; (void)certs; (void)cert_num; (void)arg;
    return 1;
}

int net_init(void)
{
    int ret;
    if (s_inited)
        return 0;

    /* Im Companion sind diese Module meist schon geladen; ein Fehler hier
     * ist daher nicht fatal, die eigentliche Pruefung machen sceNet/sceSsl/sceHttp. */
    int m1 = sceSysmoduleLoadModuleInternal(SYSMODULE_NET);
    int m2 = sceSysmoduleLoadModuleInternal(SYSMODULE_SSL);
    int m3 = sceSysmoduleLoadModuleInternal(SYSMODULE_HTTP);
    if (m1 < 0 || m2 < 0 || m3 < 0)
        kz_log("[net] sysmodule: net=0x%X ssl=0x%X http=0x%X (wird ignoriert)", m1, m2, m3);

    sceNetInit();
#ifdef KZ_BGM_MODULE
    ret = sceNetPoolCreate("kazuBgmNet", NET_POOL_SIZE, 0);
#else
    ret = sceNetPoolCreate("kazuNetPool", NET_POOL_SIZE, 0);
#endif
    if (ret < 0) { kz_log("[net] sceNetPoolCreate 0x%08X", ret); return -4; }
    s_net_mem_id = ret;

    ret = sceSslInit(NET_SSL_POOL_SIZE);
    if (ret < 0) { kz_log("[net] sceSslInit 0x%08X", ret); sceNetPoolDestroy(s_net_mem_id); return -5; }
    s_ssl_ctx_id = ret;

    ret = sceHttpInit(s_net_mem_id, s_ssl_ctx_id, NET_HTTP_POOL_SIZE);
    if (ret < 0) { kz_log("[net] sceHttpInit 0x%08X", ret); sceSslTerm(s_ssl_ctx_id); sceNetPoolDestroy(s_net_mem_id); return -6; }
    s_http_ctx_id = ret;

    s_inited = true;
    return 0;
}

void net_term(void)
{
    if (!s_inited)
        return;
    sceHttpTerm(s_http_ctx_id);
    sceSslTerm(s_ssl_ctx_id);
    sceNetPoolDestroy(s_net_mem_id);
    s_inited = false;
}

void net_close(NetStream *s)
{
    if (!s) return;
    if (s->req  > 0) sceHttpDeleteRequest(s->req);
    if (s->conn > 0) sceHttpDeleteConnection(s->conn);
    if (s->tpl  > 0) sceHttpDeleteTemplate(s->tpl);
    s->req = s->conn = s->tpl = 0;
}

void net_abort(int req_id)
{
    if (req_id > 0)
        sceHttpAbortRequest(req_id);
}

/* Sucht einen Header (case-insensitive) im Roh-Header-Block. */
static int find_header(const char *hdr, size_t hdr_len, const char *name, char *out, size_t out_size)
{
    size_t name_len = strlen(name);
    const char *p = hdr, *end = hdr + hdr_len;

    while (p < end) {
        const char *eol = memchr(p, '\n', (size_t)(end - p));
        const char *line_end = eol ? eol : end;
        if ((size_t)(line_end - p) > name_len && strncasecmp(p, name, name_len) == 0 && p[name_len] == ':') {
            const char *v = p + name_len + 1;
            while (v < line_end && (*v == ' ' || *v == '\t')) v++;
            size_t n = (size_t)(line_end - v);
            while (n > 0 && (v[n - 1] == '\r' || v[n - 1] == ' ')) n--;
            if (n >= out_size) n = out_size - 1;
            memcpy(out, v, n);
            out[n] = '\0';
            return 1;
        }
        if (!eol) break;
        p = eol + 1;
    }
    return 0;
}

/* Macht aus einem relativen Location-Header eine absolute URL. */
static void resolve_location(const char *base, const char *loc, char *out, size_t out_size)
{
    if (strncmp(loc, "http://", 7) == 0 || strncmp(loc, "https://", 8) == 0) {
        snprintf(out, out_size, "%s", loc);
        return;
    }
    const char *scheme_end = strstr(base, "://");
    const char *host_end = scheme_end ? strchr(scheme_end + 3, '/') : NULL;
    size_t origin_len = host_end ? (size_t)(host_end - base) : strlen(base);
    if (loc[0] == '/') {
        snprintf(out, out_size, "%.*s%s", (int)origin_len, base, loc);
    } else {
        const char *last_slash = strrchr(base, '/');
        size_t dir_len = (last_slash && last_slash > base + origin_len) ? (size_t)(last_slash - base + 1) : origin_len;
        snprintf(out, out_size, "%.*s%s%s", (int)dir_len, base, (dir_len == origin_len) ? "/" : "", loc);
    }
}

static int open_once(NetStream *s, const char *url, int64_t range_start, const char *body,
                     char *redirect, size_t redirect_size)
{
    int ret;
    int32_t status = 0;
    int32_t len_type = 0;
    size_t  clen = 0;

    s->tpl = sceHttpCreateTemplate(s_http_ctx_id, NET_USER_AGENT, HTTP_VERSION_1_1, 1);
    if (s->tpl < 0) { s->tpl = 0; return -10; }

    if (tls_check_disabled()) {
        sceHttpsSetSslCallback(s->tpl, skip_ssl_verify, NULL);
        sceHttpsDisableOption(s->tpl, NET_HTTPS_FLAG_SERVER_VERIFY);
    } else if (sceHttpsEnableOption(s->tpl, NET_HTTPS_FLAG_SERVER_VERIFY) < 0) return -10;
    /* Recover a stalled radio request before the decoder consumes its reserve. */
    int stream = !strcmp(url, RADIO_STREAM_URL);
    int station = stream || !strcmp(url, RADIO_LIVE_URL);
    sceHttpSetConnectTimeOut(s->tpl, station ? 3500000 : 15000000);
    sceHttpSetResolveTimeOut(s->tpl, station ? 3000000 : 10000000);
    sceHttpSetSendTimeOut(s->tpl, station ? 3000000 : 15000000);
    sceHttpSetRecvTimeOut(s->tpl, (uint32_t)(station ? (stream ? 6000000 : 4000000) : 20000000));

    ret = sceHttpSetResponseHeaderMaxSize(s->tpl, NET_HEADER_MAX);
    if (ret < 0) kz_log("[net] header limit 0x%08X", ret);

    s->conn = sceHttpCreateConnectionWithURL(s->tpl, url, true);
    if (s->conn < 0) { s->conn = 0; return -11; }

    size_t body_size = body ? strlen(body) : 0;
    s->req = sceHttpCreateRequestWithURL(s->conn, body ? HTTP_POST : HTTP_GET, url, body_size);
    if (s->req < 0) { s->req = 0; return -12; }

    sceHttpSetAutoRedirect(s->req, 0);
    if (body) {
        sceHttpAddRequestHeader(s->req, "Content-Type", "application/json", NET_HEADER_OVERWRITE);
    }
    if (range_start > 0) {
        char range[64];
        snprintf(range, sizeof(range), "bytes=%lld-", (long long)range_start);
        sceHttpAddRequestHeader(s->req, "Range", range, NET_HEADER_OVERWRITE);
    }
    sceHttpAddRequestHeader(s->req, "Accept", "*/*", NET_HEADER_OVERWRITE);

    ret = sceHttpSendRequest(s->req, body, body_size);
    if (ret < 0) { kz_log("[net] send 0x%08X offset=%lld", ret, (long long)range_start); return -13; }

    ret = sceHttpGetStatusCode(s->req, &status);
    if (ret < 0) return -14;
    s->status = status;

    s->content_length = -1;
    if (sceHttpGetResponseContentLength(s->req, &len_type, &clen) >= 0 && len_type == HTTP_LENGTH_KNOWN)
        s->content_length = (int64_t)clen;

    char  *hdr = NULL;
    size_t hdr_size = 0;
    char   value[NET_URL_MAX];
    int    have_hdr = sceHttpGetAllResponseHeaders(s->req, &hdr, &hdr_size) >= 0 && hdr && hdr_size > 0;

    if (status >= 300 && status < 400) {
        if (have_hdr && find_header(hdr, hdr_size, "Location", value, sizeof(value))) {
            resolve_location(url, value, redirect, redirect_size);
            return 1; /* Redirect */
        }
        return -15;
    }

    s->total_length = -1;
    s->range_start  = 0;
    if (status == 206) {
        s->range_start = range_start;
        if (have_hdr && find_header(hdr, hdr_size, "Content-Range", value, sizeof(value))) {
            /* "bytes 100-999/1000" */
            const char *slash = strchr(value, '/');
            const char *sp = strchr(value, ' ');
            if (sp) s->range_start = strtoll(sp + 1, NULL, 10);
            if (slash && slash[1] != '*') s->total_length = strtoll(slash + 1, NULL, 10);
        }
    } else if (status >= 200 && status < 300) {
        s->total_length = s->content_length;
    } else {
        kz_log("[net] HTTP %d offset=%lld", status, (long long)range_start);
        return -status; /* -404 etc. */
    }
    return 0;
}

static int audio_path_allowed(const char *encoded, size_t length, int (*allowed)(const char *))
{
    char path[sizeof(((ApiTrack *)0)->path)];
    size_t written = 0;
    for (size_t i = 0; i < length && written + 1 < sizeof(path); i++) {
        unsigned char c = (unsigned char)encoded[i];
        if (c == '%') {
            if (i + 2 >= length || !isxdigit((unsigned char)encoded[i + 1]) ||
                !isxdigit((unsigned char)encoded[i + 2])) return 0;
            char hex[] = {encoded[i + 1], encoded[i + 2], 0};
            c = (unsigned char)strtoul(hex, NULL, 16);
            i += 2;
        }
        if (!c) return 0;
        path[written++] = (char)c;
        if (i + 1 == length) {
            path[written] = 0;
            return allowed(path);
        }
    }
    return 0;
}

static int net_url_allowed(const char *url, const char *target, int64_t range_start, const char *body, const char *origin)
{
    if (origin) return !range_start && !strcmp(url,target) && chat_target(origin,url,body!=NULL);
    if (!strncmp(url, "https://lrclib.net/api/", sizeof("https://lrclib.net/api/") - 1))
        return !body && !range_start && !strcmp(url, target) && !strpbrk(url, " \r\n\t#\\") &&
               !strstr(url, "/../");
    if (!strcmp(url, UPDATE_URL)) return !body && !range_start && !strcmp(url, target);
    if (!strncmp(url, UPDATE_PKG_URL, sizeof(UPDATE_PKG_URL) - 1)) {     /* GitHub leitet auf seinen Dateispeicher um */
        static const char store[] = "https://release-assets.githubusercontent.com/";
        const char *path = url + sizeof(UPDATE_PKG_URL) - 1;
        return !body && !range_start && !tls_check_disabled() && !strstr(path, "..") &&
               !path[strspn(path, "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789._-/")] &&
               (!strcmp(url, target) || (!strncmp(target, store, sizeof(store) - 1) && !strpbrk(target, " \r\n")));
    }
    if (!strcmp(url, RADIO_STREAM_URL) || !strcmp(url, RADIO_LIVE_URL))
        return !body && range_start == 0 && !strcmp(url, target);
    if (!strcmp(url, MUSIC_LIST_URL))
        return !body && range_start == 0 && !strcmp(url, target);
    int cover = !strncmp(url, MUSIC_COVER_URL, sizeof(MUSIC_COVER_URL) - 1);
    if (cover || !strncmp(url, MUSIC_AUDIO_URL, sizeof(MUSIC_AUDIO_URL) - 1)) {
        const char *path = url + (cover ? sizeof(MUSIC_COVER_URL) - 1 : sizeof(MUSIC_AUDIO_URL) - 1);
        size_t length = strcspn(path, "&");
        int archive = !cover && !strncmp(path, "Cover%20Arts/", sizeof("Cover%20Arts/") - 1);
        return !body && !strcmp(url, target) && !strpbrk(path, "\r\n#") &&
               ((cover || archive) ? range_start == 0 && !strcmp(path + length, MUSIC_COVER_SMALL) : !path[length]) &&
               (archive || audio_path_allowed(path, length, music_track_path));
    }
    if (!strncmp(url, MUSIC_SNIPPET_URL, sizeof(MUSIC_SNIPPET_URL) - 1)) {
        const char *path = url + sizeof(MUSIC_SNIPPET_URL) - 1;
        return !body && !strcmp(url, target) && !strpbrk(path, "&\r\n#") && audio_path_allowed(path, strlen(path), music_snippet_path);
    }
#ifndef KZ_BGM_MODULE
    if (explore_url(url)) return !body && !range_start && !strcmp(url, target);
#endif
    return !strncmp(target, "https://juicewrld.io/", sizeof("https://juicewrld.io/") - 1) &&
           !strpbrk(target, "\r\n");
}

/* One worker each for chat, tournament and card collection. Serialize abort with unpublishing the request ID before deletion. */
static pthread_mutex_t chat_lock = PTHREAD_MUTEX_INITIALIZER;
static struct { int req, cancelled; } chat_slot[NET_SLOTS];

void net_chat_prepare(int slot)
{
    pthread_mutex_lock(&chat_lock);
    chat_slot[slot].cancelled = 0;
    pthread_mutex_unlock(&chat_lock);
}

void net_chat_cancel(int slot)
{
    pthread_mutex_lock(&chat_lock);
    chat_slot[slot].cancelled = 1;
    net_abort(chat_slot[slot].req);
    pthread_mutex_unlock(&chat_lock);
}

#ifndef KZ_BGM_MODULE
static pthread_mutex_t install_lock = PTHREAD_MUTEX_INITIALIZER;
static char installation[33];

static int installation_ready(void)
{
    const char *path = JB_DATA_DIR "/installation.id";
    char id[33] = {0};
    pthread_mutex_lock(&install_lock);
    if (!installation[0]) {
        FILE *f = fopen(path,"rb");
        if (f) {
            if (fread(id,1,33,f)==32 && strspn(id,"0123456789abcdef")==32)
                memcpy(installation,id,33);
            fclose(f);
        } else if (errno==ENOENT && party_random_id(id)) {
            int fd = open(JB_DATA_DIR "/installation.tmp",O_WRONLY|O_CREAT|O_TRUNC,0600);
            if (fd>=0) {
                int ok = write(fd,id,32)==32 && fsync(fd)==0;
                if (close(fd)==0 && ok && rename(JB_DATA_DIR "/installation.tmp",path)==0)
                    memcpy(installation,id,33);
            }
        }
    }
    int ok = installation[0]!=0;
    pthread_mutex_unlock(&install_lock);
    return ok;
}
#endif

int net_chat(const char *origin, const char *path, const char *token, const char *body,
             char *out, size_t cap)
{
    char url[384], auth[80];
    NetStream s = {0};
    int status = 0, redirect = 1;
    size_t used = 0, len = body ? strlen(body) : 0;
    const int slot = !strncmp(path,"/cup",4) ? NET_CUP : !strncmp(path,"/cards",6) ? NET_CARDS : NET_CHAT;
    const int chat = strcmp(path,"/songreport") && strcmp(path,"/bugreport") && strcmp(path,"/blocked") && strcmp(path,"/access");
    int n = snprintf(url,sizeof(url),"%s%s",origin,path);
    if (!s_inited || n<0 || n>=sizeof(url) || len>1400 || cap<2 ||
        !net_url_allowed(url,url,0,body,origin)) return 0;

    /* Fresh template: use platform trust and hostname checks, never the media callback. */
    s.tpl = sceHttpCreateTemplate(s_http_ctx_id,NET_USER_AGENT,HTTP_VERSION_1_1,0);
    if (s.tpl<=0 || (!strncmp(origin,"https:",6) &&
        sceHttpsEnableOption(s.tpl,NET_HTTPS_FLAG_SERVER_VERIFY)<0)) goto done;
    if (sceHttpSetConnectTimeOut(s.tpl,3000000)<0 || sceHttpSetResolveTimeOut(s.tpl,3000000)<0 ||
        sceHttpSetSendTimeOut(s.tpl,3000000)<0) goto done;
    sceHttpSetRecvTimeOut(s.tpl,3000000);
    s.conn = sceHttpCreateConnectionWithURL(s.tpl,url,false);
    if (s.conn<=0) goto done;
    s.req = sceHttpCreateRequestWithURL(s.conn,body ? HTTP_POST : HTTP_GET,url,len);
    if (s.req<=0) goto done;
    sceHttpSetAutoRedirect(s.req,0);
    if (sceHttpGetAutoRedirect(s.req,&redirect)<0 || redirect) goto done;
    if (body && sceHttpAddRequestHeader(s.req,"Content-Type","application/json",NET_HEADER_OVERWRITE)<0) goto done;
    if (sceHttpAddRequestHeader(s.req,"X-JuiceBox-Version",KZ_VERSION,NET_HEADER_OVERWRITE)<0) goto done;
#ifndef KZ_BGM_MODULE
    if (!installation_ready() || sceHttpAddRequestHeader(s.req,"X-JuiceBox-Installation",installation,NET_HEADER_OVERWRITE)<0) goto done;
    char app_key[80];
    if (body && cloud_app_key(app_key,sizeof(app_key)) &&
        sceHttpAddRequestHeader(s.req,"X-JuiceBox-App",app_key,NET_HEADER_OVERWRITE)<0) goto done;
#endif
    if (*token) {
        if (strlen(token)!=64 || strspn(token,"0123456789abcdef")!=64) goto done;
        snprintf(auth,sizeof(auth),"Bearer %s",token);
        if (sceHttpAddRequestHeader(s.req,"Authorization",auth,NET_HEADER_OVERWRITE)<0) goto done;
    }
    pthread_mutex_lock(&chat_lock);
    int stop = chat && chat_slot[slot].cancelled;
    if (chat && !stop) chat_slot[slot].req = s.req;
    pthread_mutex_unlock(&chat_lock);
    if (stop || sceHttpSendRequest(s.req,body,len)<0 || sceHttpGetStatusCode(s.req,&status)<0) {
        status = 0;
        goto done;
    }
    if (status==200) {
        uint64_t start = sceKernelGetProcessTime();
        status = 0;
        while (used+1<cap && sceKernelGetProcessTime()-start<5000000) {
            int got = sceHttpReadData(s.req,out+used,cap-used-1);
            if (got<0) break;
            if (!got) { out[used]=0; status=200; break; }
            if (memchr(out+used,0,got)) break;
            used += got;
        }
    }
done:
    if (chat) {
        pthread_mutex_lock(&chat_lock);
        chat_slot[slot].req = 0;
        pthread_mutex_unlock(&chat_lock);
    }
    net_close(&s);
    return status;
}

static int net_open_request(NetStream *s, const char *url, int64_t range_start, const char *body)
{
    char cur[NET_URL_MAX];
    char next[NET_URL_MAX];

    if (!s_inited || !s || !url || strlen(url) >= sizeof(cur))
        return -1;
    memset(s, 0, sizeof(*s));
    snprintf(cur, sizeof(cur), "%s", url);

    for (int hop = 0; hop <= NET_MAX_REDIRECTS; hop++) {
        if (!net_url_allowed(url, cur, range_start, body, NULL)) {
            kz_log("[net] URL rejected (redirect=%d, range=%lld)", hop, (long long)range_start);
            return -22;
        }
        next[0] = '\0';
        int ret = open_once(s, cur, range_start, body, next, sizeof(next));
        if (ret == 0)
            return 0;
        int status = s->status;
        net_close(s);
        if (ret != 1)
            return ret;
        if (body)
            return -status;
        memset(s, 0, sizeof(*s));
        s->status = status;
        snprintf(cur, sizeof(cur), "%s", next);
    }
    return -20;
}

int net_open(NetStream *s, const char *url, int64_t range_start)
{
    return net_open_request(s, url, range_start, NULL);
}

int net_read(NetStream *s, void *buf, uint32_t size)
{
    if (!s || s->req <= 0)
        return -1;
    return sceHttpReadData(s->req, buf, size);
}

static int read_response(const char *url, const char *body, char **out, size_t *out_len, size_t max_bytes)
{
    NetStream s;
    size_t cap, len = 0;
    char *buf;
    int ret = net_open_request(&s, url, 0, body);

    *out = NULL;
    if (out_len) *out_len = 0;
    if (!max_bytes) max_bytes = RESPONSE_LIMIT;
    if (ret < 0)
        return ret;
    if (max_bytes && s.content_length > 0 && (uint64_t)s.content_length > max_bytes) {
        net_close(&s);
        return -32;
    }

    cap = (s.content_length > 0) ? (size_t)s.content_length + 1 : 256 * 1024;
    buf = malloc(cap);
    if (!buf) { net_close(&s); return -30; }

    for (;;) {
        if (cap - len < 64 * 1024 + 1) {
            /* Auch bei winzigem oder falschem Content-Length muss der naechste Block passen. */
            size_t ncap = cap * 2 > len + 64 * 1024 + 1 ? cap * 2 : len + 64 * 1024 + 1;
            char *nb = realloc(buf, ncap);
            if (!nb) { free(buf); net_close(&s); return -30; }
            buf = nb; cap = ncap;
        }
        int r = net_read(&s, buf + len, 64 * 1024);
        if (r < 0) { free(buf); net_close(&s); return -31; }
        if (r == 0) break;
        len += (size_t)r;
        if (max_bytes && len > max_bytes) { free(buf); net_close(&s); return -32; }
    }
    net_close(&s);

    buf[len] = '\0';
    *out = buf;
    if (out_len) *out_len = len;
    return 0;
}

int net_get(const char *url, char **out, size_t *out_len, size_t max_bytes)
{
    return read_response(url, NULL, out, out_len, max_bytes);
}

int net_request_json(const char *url, const char *body, char **out, size_t max_bytes)
{
    return read_response(url, body, out, NULL, max_bytes);
}

int net_download_response(const char *url, const char *body, const char *dest)
{
    NetStream s;
    char tmp[600];
    unsigned char *chunk;
    int ok = 0;
    int64_t written = 0;

    if (strlen(dest) + sizeof(".part") > sizeof(tmp)) return -40;
    int ret = net_open_request(&s, url, 0, body);
    if (ret < 0)
        return ret;

    snprintf(tmp, sizeof(tmp), "%s.part", dest);
    FILE *f = fopen(tmp, "wb");
    if (!f) { net_close(&s); return -40; }
    chunk = malloc(64 * 1024);
    if (!chunk) { fclose(f); net_close(&s); remove(tmp); return -43; }

    for (;;) {
        int r = net_read(&s, chunk, 64 * 1024);
        if (r < 0) break;
        if (r == 0) { ok = written > 0 && (s.content_length <= 0 || written == s.content_length); break; }
        written += r;
        if (written > DOWNLOAD_LIMIT) break;
        if (fwrite(chunk, 1, (size_t)r, f) != (size_t)r) break;
    }
    free(chunk);
    if (fclose(f) != 0) ok = 0;
    net_close(&s);

    if (!ok) { remove(tmp); return -41; }
    if (rename(tmp, dest) != 0) { remove(tmp); return -42; }
    return 0;
}

int net_download_file(const char *url, const char *dest)
{
    return net_download_response(url, NULL, dest);
}

void net_url_encode(const char *in, char *out, size_t out_size)
{
    static const char hex[] = "0123456789ABCDEF";
    size_t o = 0;
    if (out_size == 0) return;
    for (const unsigned char *p = (const unsigned char *)in; *p; p++) {
        unsigned char c = *p;
        int safe = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') ||
                   c == '-' || c == '_' || c == '.' || c == '~' || c == '/';
        if (safe) {
            if (o + 1 >= out_size) break;
            out[o++] = (char)c;
        } else {
            if (o + 3 >= out_size) break;
            out[o++] = '%';
            out[o++] = hex[c >> 4];
            out[o++] = hex[c & 15];
        }
    }
    out[o] = '\0';
}
