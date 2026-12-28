#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <pthread.h>
#include <ps5.h>
#include "chat_net.h"
#include "cloud.h"
#include "log.h"

#if !defined(KZ_PREVIEW) && __has_include("server_secret.h")   /* Tests nie gegen den echten Server */
#include "server_secret.h"
#else
#define KZ_SERVER_LEN 0
#define KZ_SERVER_BYTES 0
#define KZ_APPKEY_LEN 0
#define KZ_APPKEY_BYTES 0
#endif

#define BLOCK_MAX 2000
#ifdef KZ_PREVIEW
#define SERVER_FILE "build/preview/chat_server.txt"
#else
#define SERVER_FILE "/data/juicebox/chat_server.txt"
#endif

int cloud_app_key(char *out, size_t cap)
{
    static const unsigned char hidden[] = {KZ_APPKEY_BYTES};
    if (!cap) return 0;
    out[0] = 0;
    if (KZ_APPKEY_LEN <= 0 || (size_t)KZ_APPKEY_LEN >= cap) return 0;
    for (int i = 0; i < KZ_APPKEY_LEN; i++) out[i] = (char)(hidden[i] ^ (0xC3 + i*11));
    out[KZ_APPKEY_LEN] = 0;
    return 1;
}

int cloud_origin(char *out, size_t cap)
{
    static const unsigned char hidden[] = {KZ_SERVER_BYTES};
    if (!cap) return 0;
    out[0] = 0;
    if (KZ_SERVER_LEN > 0 && (size_t)KZ_SERVER_LEN < cap) {
        for (int i = 0; i < KZ_SERVER_LEN; i++) out[i] = (char)(hidden[i] ^ (0x5A + i*7));
        out[KZ_SERVER_LEN] = 0;
    } else {                                    /* ohne eingebaute Adresse: wie bisher per Datei */
        FILE *f = fopen(SERVER_FILE, "rb");
        if (f) {
            if (!fgets(out, (int)cap, f)) out[0] = 0;
            fclose(f);
            out[strcspn(out, "\r\n")] = 0;
        }
    }
    if (!chat_origin(out)) out[0] = 0;
    return out[0] != 0;
}

/* ChaCha20. Der Schluessel steckt in der App: die Datei ist damit nicht mehr lesbar,
 * wer das PKG zerlegt, kann ihn aber finden. */
#define ROT(v,n) (((v) << (n)) | ((v) >> (32-(n))))
#define QR(a,b,c,d) (a+=b, d=ROT(d^a,16), c+=d, b=ROT(b^c,12), a+=b, d=ROT(d^a,8), c+=d, b=ROT(b^c,7))
void cloud_seal(const uint8_t nonce[12], uint8_t *data, size_t size)
{
    static const uint32_t key[8] = {0x8c1f4a7du,0x2b96e05cu,0x51d3c8a9u,0xf07b1e36u,
                                    0x6ea4950bu,0xc92d7f18u,0x047a63e5u,0xb3586dc1u};
    uint32_t in[16] = {0x61707865u,0x3320646eu,0x79622d32u,0x6b206574u};
    memcpy(in+4, key, sizeof(key));
    memcpy(in+13, nonce, 12);
    for (uint32_t block = 0; size; block++) {
        uint32_t x[16];
        in[12] = block;
        memcpy(x, in, sizeof(x));
        for (int i = 0; i < 10; i++) {
            QR(x[0],x[4],x[8],x[12]);  QR(x[1],x[5],x[9],x[13]);
            QR(x[2],x[6],x[10],x[14]); QR(x[3],x[7],x[11],x[15]);
            QR(x[0],x[5],x[10],x[15]); QR(x[1],x[6],x[11],x[12]);
            QR(x[2],x[7],x[8],x[13]);  QR(x[3],x[4],x[9],x[14]);
        }
        for (int i = 0; i < 16; i++) x[i] += in[i];
        const uint8_t *stream = (const uint8_t *)x;
        for (int i = 0; i < 64 && size; i++, size--) *data++ ^= stream[i];
    }
}

static void song_key(const char *title, char *out, size_t cap)
{
    size_t n = 0;
    for (const unsigned char *p = (const unsigned char *)title; *p && n+1 < cap; p++)
        if (isalnum(*p) || *p >= 128) out[n++] = (char)tolower(*p);
    out[n] = 0;
}

int cloud_marked(const char *title)
{
    static const char *const marks[] = {"remix","remixed","rmx","nightcore","mashup","slowed","reverb"};
    int depth = 0;
    char previous[16] = "";
    for (const char *p = title; *p; ) {
        if (*p == '(' || *p == '[') depth++;
        if ((*p == ')' || *p == ']') && depth) depth--;
        if (!isalnum((unsigned char)*p)) { p++; continue; }
        char word[16];
        size_t n = 0;
        while (isalnum((unsigned char)*p)) {
            if (n+1 < sizeof(word)) word[n++] = (char)tolower((unsigned char)*p);
            p++;
        }
        word[n] = 0;
        for (size_t i = 0; i < sizeof(marks)/sizeof(marks[0]); i++)
            if (!strcmp(word, marks[i])) return 1;
        if (!strcmp(previous,"sped") && !strcmp(word,"up")) return 1;
        /* "AI" nur in Klammern oder als "AI cover", damit normale Titel durchgehen. */
        if (!strcmp(word,"ai") && depth) return 1;
        if (!strcmp(previous,"ai") && (!strcmp(word,"cover") || !strcmp(word,"version") ||
                                       !strcmp(word,"generated") || !strcmp(word,"song"))) return 1;
        snprintf(previous, sizeof(previous), "%s", word);
    }
    return 0;
}

static char blocked[BLOCK_MAX][64];
static int blocked_count;

/* Erwartet {"blocked":["key",...]} mit Schluesseln aus Buchstaben und Ziffern. */
void cloud_blocklist_set(const char *json)
{
    const char *p = strstr(json, "\"blocked\":[");
    if (!p) return;
    p += 11;
    int count = 0;
    while (*p == '"' && count < BLOCK_MAX) {
        const char *end = strchr(++p, '"');
        if (!end) return;
        size_t n = (size_t)(end-p);
        if (n && n < sizeof(blocked[0])) {
            memcpy(blocked[count], p, n);
            blocked[count++][n] = 0;
        }
        p = end+1;
        if (*p == ',') { p++; while (*p == ' ') p++; }
    }
    blocked_count = count;
}

int cloud_blocked(const char *title)
{
    char key[64];
    song_key(title, key, sizeof(key));
    for (int i = 0; key[0] && i < blocked_count; i++)
        if (!strcmp(blocked[i], key)) return 1;
    return 0;
}

/* Ein Auftrag zur Zeit; der Thread sieht nur "job". */
static struct {
    char origin[272], body[900], response[140000];
    const char *report;                 /* Adresse der Meldung oder NULL: Sperrliste */
    int status;
} job;
static pthread_t worker;
static int busy, finished, report_result, report_bug;
static const char *report_waiting;
static char report_body[900];
static uint64_t next_list;

static void *cloud_worker(void *arg)
{
    (void)arg;
    job.status = net_chat(job.origin, job.report ? job.report : "/blocked", "",
                          job.report ? job.body : NULL, job.response, sizeof(job.response));
    __atomic_store_n(&finished, 1, __ATOMIC_RELEASE);
    return NULL;
}

static int escape(const char *s, char *out, size_t cap)
{
    size_t n = 0;
    for (; *s && n+3 < cap; s++) {
        if ((unsigned char)*s < 32) continue;
        if (*s == '"' || *s == '\\') out[n++] = '\\';
        out[n++] = *s;
    }
    out[n] = 0;
    return n > 0;
}

int cloud_bug(const char *kind, const char *text)
{
    char origin[272], t[601];
    if (report_waiting || !cloud_origin(origin, sizeof(origin)) || !escape(text, t, sizeof(t))) return 0;
    snprintf(report_body, sizeof(report_body), "{\"kind\":\"%s\",\"text\":\"%s\"}", kind, t);
    report_waiting = "/bugreport";
    return 1;
}

int cloud_report(const char *title, const char *artist, const char *reason)
{
    char origin[272], t[401], a[401] = "";
    if (report_waiting || !cloud_origin(origin, sizeof(origin)) || !escape(title, t, sizeof(t))) return 0;
    escape(artist, a, sizeof(a));
    snprintf(report_body, sizeof(report_body), "{\"title\":\"%s\",\"artist\":\"%s\",\"reason\":\"%s\"}", t, a, reason);
    report_waiting = "/songreport";
    return 1;
}

int cloud_report_done(int *bug)
{
    int result = report_result;
    *bug = report_bug;
    report_result = 0;
    return result;
}

void cloud_tick(void)
{
    if (busy) {
        if (!__atomic_load_n(&finished, __ATOMIC_ACQUIRE)) return;
        pthread_join(worker, NULL);
        busy = 0;
        if (job.report) { report_result = job.status == 200 ? 1 : -1; report_bug = !strcmp(job.report, "/bugreport"); }
        else if (job.status == 200) cloud_blocklist_set(job.response);
    }
    uint64_t now = sceKernelGetProcessTime();
    if ((!report_waiting && now < next_list) || !cloud_origin(job.origin, sizeof(job.origin))) return;
    job.report = report_waiting;
    if (report_waiting) strcpy(job.body, report_body);
    else next_list = now + 300000000ull;        /* Sperrliste alle fuenf Minuten */
    finished = 0;
    if (!kz_thread_start(&worker, cloud_worker, NULL, KZ_THREAD_STACK, 0)) {
        busy = 1;
        report_waiting = 0;
    }
}

void cloud_shutdown(void)
{
    if (busy) pthread_join(worker, NULL);
    busy = 0;
}
