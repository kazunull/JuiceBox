/* PC-Test des Pflicht-Updates: echte src/update.c und src/sha256.c, GitHub und der Download sind nachgestellt. */
#include <assert.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "ps5.h"
#include "log.h"
#include "net.h"
#include "sha256.h"
#include "update.h"

static uint64_t clock_us = 1;
static const char *reply;
static char sha[65];
static int downloads, download_rc, damaged;
static volatile LONG hold;                              /* haelt den Download an */

uint64_t sceKernelGetProcessTime(void) { return clock_us; }
int sceKernelUsleep(unsigned us) { Sleep(us/1000); return 0; }
void kz_log(const char *fmt, ...) { (void)fmt; }
long kz_file_size(const char *path) { FILE *f = fopen(path, "rb"); if (!f) return -1; fseek(f, 0, SEEK_END); long n = ftell(f); fclose(f); return n; }
int kz_thread_start(pthread_t *t, void *(*fn)(void *), void *arg, size_t stack, int detached) { (void)stack; (void)detached; return pthread_create(t, NULL, fn, arg); }
int net_get(const char *url, char **out, size_t *length, size_t max)
{
    (void)length; (void)max;
    assert(!strcmp(url, UPDATE_URL));
    *out = reply ? _strdup(reply) : NULL;
    return reply ? 0 : -13;
}
static void fill(const char *path, int bytes, int c) { FILE *f = fopen(path, "wb"); assert(f); for (int i = 0; i < bytes; i++) fputc(c, f); fclose(f); }
int net_download_file(const char *url, const char *dest)
{
    char part[128];
    downloads++;
    assert(!strcmp(url, UPDATE_PKG_URL "v2.10/JuiceBox-2.10.pkg") && !strcmp(dest, UPDATE_DIR "/JuiceBox-2.10.pkg"));
    snprintf(part, sizeof(part), "%s.part", dest);
    fill(part, 50000, 'a');
    while (hold) Sleep(1);
    if (download_rc) { remove(part); return download_rc; }
    fill(part, 100000, damaged ? 'b' : 'a');
    return rename(part, dest) ? -42 : 0;
}

#define HEAD "{\"draft\":false,\"prerelease\":false,\"assets\":["
static char json[4096];
static void release(const char *digest)
{
    snprintf(json, sizeof(json), "[{\"draft\":false,\"prerelease\":true,\"assets\":[{\"name\":\"JuiceBox-9.00.pkg\"}]},"
        HEAD "{\"name\":\"JuiceBox-2.10.pkg.sha256\",\"size\":90},{\"name\":\"JuiceBox-PS5-3.0.pkg\",\"size\":100000},"
        "{\"name\":\"JuiceBox-2.10.pkg\",\"size\":100000,\"digest\":%s,\"browser_download_url\":\"" UPDATE_PKG_URL "v2.10/JuiceBox-2.10.pkg\"}]},"
        HEAD "{\"name\":\"JuiceBox-2.09.pkg\",\"size\":100000}]}]", digest);
    reply = json;
}
static int wait_for(int want)
{
    for (int i = 0; i < 3000; i++) { update_tick(); if (update_state() == want) return 1; Sleep(1); }
    return 0;
}

int main(int argc, char **argv)
{
    UpdatePackage p;
    char digest[90];
    remove(UPDATE_DIR "/JuiceBox-2.10.pkg"); remove(UPDATE_AS);
    fill("same.bin", 100000, 'a'); assert(sha256_file("same.bin", sha)); remove("same.bin");
    assert(!strcmp(sha, "6d1cf22d7cc09b085dfc25ee1a1f3ae0265804c607bc2074ad253bcc82fd81ee"));
    snprintf(digest, sizeof(digest), "\"sha256:%s\"", sha);
    release(digest);
    assert(update_find(json, "2.00", &p) == 1 && !strcmp(p.version, "2.10") && !strcmp(p.sha, sha) && p.size == 100000);
    assert(!update_find(json, "2.10", &p) && !update_find("[]", "2.0", &p));
    assert(update_find("{\"message\":\"rate limit\"}", "2.0", &p) == -1 && update_find("", "2.0", &p) == -1 && update_find("[{\"dr", "2.0", &p) == -1);
    assert(update_newer("2.10", "2.9") && update_newer("2.01", "2.00") && !update_newer("2.0", "2.0.0"));
    assert(update_find("[" HEAD "{\"name\":\"JuiceBox-3.00.pkg\",\"size\":100000,\"browser_download_url\":\"https://example.com/x.pkg\"}]}]", "2.0", &p) == 1 && !*p.url);
    if (argc > 1) {                                             /* echte Antwort von GitHub */
        FILE *f = fopen(argv[1], "rb"); assert(f); static char real[512*1024]; real[fread(real, 1, sizeof(real)-1, f)] = 0; fclose(f);
        assert(update_find(real, "1.00", &p) == 1 && *p.url && *p.sha && p.size > 1 << 20);
        char newest[16]; strcpy(newest, p.version);
        assert(update_find(real, newest, &p) == 0 && update_find(real, "1.00", &p) == 1); printf("GitHub heute: %s %d Bytes\n", p.version, p.size);
    }

    assert(!update_gate());
    reply = NULL; update_start(); assert(update_gate() == UPDATE_BUSY);          /* offline: die App geht auf */
    assert(wait_for(UPDATE_FAILED) && !update_gate());

    release(digest); hold = 1; update_start(); assert(wait_for(UPDATE_LOADING) && update_gate() == UPDATE_LOADING);
    for (int i = 0; i < 2000 && update_percent() != 50; i++) Sleep(1);
    assert(update_percent() == 50 && !strcmp(update_version(), "2.10"));
    hold = 0; assert(wait_for(UPDATE_READY) && update_gate() == UPDATE_READY && downloads == 1);
    update_skip(); update_start(); assert(wait_for(UPDATE_READY) && downloads == 1);   /* liegt schon da: nicht nochmal laden */

    remove(UPDATE_DIR "/JuiceBox-2.10.pkg"); damaged = 1; update_start(); assert(wait_for(UPDATE_BROKEN) && update_gate() == UPDATE_BROKEN);
    assert(kz_file_size(UPDATE_DIR "/JuiceBox-2.10.pkg") < 0);                  /* Beschaedigtes bleibt nicht liegen */
    update_skip(); assert(!update_gate());
    damaged = 0; download_rc = -41; update_retry(); assert(wait_for(UPDATE_BROKEN) && update_gate());
    release("null"); downloads = 0; update_retry(); assert(wait_for(UPDATE_BROKEN) && !downloads);
    update_skip();

    release(digest); download_rc = 0; clock_us += 6*3600*1000000ULL + 1;        /* sechs Stunden spaeter: nur melden */
    assert(wait_for(UPDATE_FOUND) && !update_gate() && !downloads);
    update_check(); assert(wait_for(UPDATE_READY) && update_gate() && downloads == 1);

    FILE *f = fopen(UPDATE_AS, "wb"); fputs("2.10\n", f); fclose(f);
    update_check(); assert(wait_for(UPDATE_CURRENT) && !update_gate()); remove(UPDATE_AS);
    remove(UPDATE_DIR "/JuiceBox-2.10.pkg");
    puts("update_host: OK");
    return 0;
}
