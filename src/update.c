#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <ps5.h>
#include "json_scan.h"
#include "log.h"
#include "net.h"
#include "sha256.h"
#include "update.h"
#ifdef KZ_PREVIEW
#define KZ_VERSION "2.0"
#endif

int update_newer(const char *latest, const char *current)
{
    while (*latest || *current) {
        char *a, *b;
        unsigned long l = strtoul(latest, &a, 10), c = strtoul(current, &b, 10);
        if (l != c) return l > c;
        latest = *a == '.' ? a + 1 : "";
        current = *b == '.' ? b + 1 : "";
    }
    return 0;
}

int update_find(const char *json, const char *current, UpdatePackage *out)
{
    const char *end = json + strlen(json), *list = js_ws(json, end);
    char name[96], digest[80];
    memset(out, 0, sizeof(*out));
    if (list >= end || *list != '[' || js_skip_value(list, end) == NULL) return -1;
    for (const char *r = js_list_first(list, end); r && *r != ']'; r = js_list_next(r, end)) {
        const char *draft = js_field(r, end, "draft"), *beta = js_field(r, end, "prerelease");
        if (!draft || !beta || *draft != 'f' || *beta != 'f') continue;
        for (const char *a = js_list_first(js_field(r, end, "assets"), end); a && *a != ']'; a = js_list_next(a, end)) {
            const char *field = js_field(a, end, "name"), *version = name + sizeof(UPDATE_FILE) - 1;
            if (!field || !js_string(field, end, name, sizeof(name)) || strncmp(name, UPDATE_FILE, sizeof(UPDATE_FILE) - 1)) continue;
            size_t n = strspn(version, "0123456789.");
            if (n < 2 || n > sizeof(out->version) || *version == '.' || strcmp(version + n - 1, ".pkg")) continue;
            name[version - name + n - 1] = 0;
            if (!update_newer(version, *out->version ? out->version : current)) continue;
            memset(out, 0, sizeof(*out));
            strcpy(out->version, version);
            /* Ohne Pruefsumme von GitHub bleibt die Adresse leer, dann wird nichts geladen. */
            if (js_int(js_field(a, end, "size"), 1 << 16, 512 << 20, &out->size) &&
                js_text(js_field(a, end, "digest"), end, digest, sizeof(digest)) && strlen(digest) == 71 &&
                !strncmp(digest, "sha256:", 7) && strspn(digest + 7, "0123456789abcdef") == 64 &&
                js_text(js_field(a, end, "browser_download_url"), end, out->url, sizeof(out->url)) &&
                !strncmp(out->url, UPDATE_PKG_URL, sizeof(UPDATE_PKG_URL) - 1)) strcpy(out->sha, digest + 7);
            else out->url[0] = 0;
        }
    }
    return *out->version != 0;
}

/* Das Paket gehoert dem Thread, bis state (mit Release) auf LOADING steht oder der Thread fertig ist; danach nur noch lesen. */
static pthread_t worker;
static int running, finished, result, loads, skipped, state = UPDATE_NONE;
static UpdatePackage package;
static uint64_t next_check, wait_until;

static void package_path(char out[96]) { snprintf(out, 96, UPDATE_DIR "/" UPDATE_FILE "%s.pkg", package.version); }

static int package_ok(const char *path)
{
    char sha[65];
    return sha256_file(path, sha) && !strcmp(sha, package.sha);
}

static int load(void)
{
    char path[96];
    package_path(path);
    if (!*package.url) { kz_log("[update] %s has no usable package", package.version); return UPDATE_BROKEN; }
    mkdir(UPDATE_DIR, 0777);
    if (package_ok(path)) { kz_log("[update] %s already there", path); return UPDATE_READY; }
    int rc = net_download_file(package.url, path), ok = rc == 0 && package_ok(path);
    kz_log("[update] %s rc=%d ok=%d", path, rc, ok);
    if (rc == 0 && !ok) remove(path);
    return ok ? UPDATE_READY : UPDATE_BROKEN;
}

static void *work(void *unused)
{
    (void)unused;
    char *text = NULL, as[16] = "";
    FILE *f = fopen(UPDATE_AS, "rb");
    if (f) { if (fscanf(f, "%15[0-9.]", as) != 1) *as = 0; fclose(f); }
    int found = net_get(UPDATE_URL, &text, NULL, 512*1024) >= 0 && text ? update_find(text, *as ? as : KZ_VERSION, &package) : -1;
    free(text);
    result = found > 0 ? UPDATE_FOUND : found ? UPDATE_FAILED : UPDATE_CURRENT;
    if (found > 0 && loads) {
        __atomic_store_n(&state, UPDATE_LOADING, __ATOMIC_RELEASE);
        result = load();
    }
    __atomic_store_n(&finished, 1, __ATOMIC_RELEASE);
    return NULL;
}

static void begin(int load_it)
{
    if (running) return;
    finished = skipped = 0;
    loads = load_it;
    next_check = sceKernelGetProcessTime() + 6*3600*1000000ULL;
    state = UPDATE_BUSY;
    running = kz_thread_start(&worker, work, NULL, KZ_THREAD_STACK, 0) == 0;
    if (!running) state = UPDATE_FAILED;
}

void update_start(void) { wait_until = sceKernelGetProcessTime() + 8000000; begin(1); }
void update_check(void) { wait_until = 0; begin(1); }
void update_retry(void) { wait_until = UINT64_MAX; begin(1); }
void update_skip(void)  { skipped = 1; }

void update_tick(void)
{
    if (running) {
        if (!__atomic_load_n(&finished, __ATOMIC_ACQUIRE)) return;
        pthread_join(worker, NULL);
        running = 0;
        state = result;
        kz_log("[update] state=%d version=%s", state, package.version);
    } else if (next_check && state != UPDATE_READY && sceKernelGetProcessTime() >= next_check) {
        wait_until = 0;
        begin(0);
    }
}

int update_state(void) { return __atomic_load_n(&state, __ATOMIC_ACQUIRE); }
const char *update_version(void) { return update_state() == UPDATE_BUSY ? "" : package.version; }

int update_gate(void)
{
    const int now = update_state();
    if (now == UPDATE_BUSY) return sceKernelGetProcessTime() < wait_until ? now : 0;
    return now >= UPDATE_LOADING && !skipped ? now : 0;
}

int update_percent(void)
{
    char path[96], part[104];
    if (update_state() != UPDATE_LOADING || !package.size) return 0;
    package_path(path);
    snprintf(part, sizeof(part), "%s.part", path);              /* so nennt net.c die halbe Datei */
    long have = kz_file_size(part);
    if (have < 0) have = kz_file_size(path);                    /* fertig, wird gerade geprueft */
    return have <= 0 ? 0 : have >= package.size ? 100 : (int)(have * 100LL / package.size);
}
