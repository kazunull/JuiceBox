#include <pthread.h>
#include <stdlib.h>
#include <string.h>
#include <ps5.h>
#include "json_scan.h"
#include "log.h"
#include "net.h"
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

int update_find(const char *json, const char *current, char out[16])
{
    const char *end = json + strlen(json), *list = js_ws(json, end);
    char best[16] = "", name[96];
    if (list >= end || *list != '[' || js_skip_value(list, end) == NULL) return -1;
    for (const char *r = js_list_first(list, end); r && *r != ']'; r = js_list_next(r, end)) {
        const char *draft = js_field(r, end, "draft"), *beta = js_field(r, end, "prerelease");
        if (!draft || !beta || *draft != 'f' || *beta != 'f') continue;
        for (const char *a = js_list_first(js_field(r, end, "assets"), end); a && *a != ']'; a = js_list_next(a, end)) {
            const char *field = js_field(a, end, "name"), *version = name + sizeof(UPDATE_FILE) - 1;
            if (!field || !js_string(field, end, name, sizeof(name)) || strncmp(name, UPDATE_FILE, sizeof(UPDATE_FILE) - 1)) continue;
            size_t n = strspn(version, "0123456789.");
            while (n && version[n-1] == '.') n--;           /* der Punkt vor der Dateiendung */
            if (!n || n >= sizeof(best) || *version == '.') continue;
            name[version - name + n] = 0;
            if (update_newer(version, *best ? best : current)) memcpy(best, version, n + 1);
        }
    }
    memcpy(out, best, sizeof(best));
    return *best != 0;
}

static pthread_t worker;
static int running, finished, result, state = UPDATE_NONE;
static char found[16], available[16];                       /* found gehoert bis zum Join dem Thread */
static uint64_t next_check;

static void *check(void *unused)
{
    (void)unused;
    char *text = NULL;
    result = net_get(UPDATE_URL, &text, NULL, 512*1024) >= 0 && text ? update_find(text, KZ_VERSION, found) : -1;
    free(text);
    __atomic_store_n(&finished, 1, __ATOMIC_RELEASE);
    return NULL;
}

void update_check(void)
{
    if (running) return;
    finished = 0;
    next_check = sceKernelGetProcessTime() + 6*3600*1000000ULL;
    running = kz_thread_start(&worker, check, NULL, KZ_THREAD_STACK, 0) == 0;
    state = running ? UPDATE_BUSY : UPDATE_FAILED;
}

void update_tick(void)
{
    if (running) {
        if (!__atomic_load_n(&finished, __ATOMIC_ACQUIRE)) return;
        pthread_join(worker, NULL);
        running = 0;
        state = result > 0 ? UPDATE_FOUND : result ? UPDATE_FAILED : UPDATE_CURRENT;
        if (result >= 0) memcpy(available, found, sizeof(available));
        kz_log("[update] state=%d version=%s", state, available);
        return;
    }
    const uint64_t now = sceKernelGetProcessTime();
    if (!next_check) next_check = now + 20*1000000ULL;      /* der Start gehoert der Musik */
    else if (now >= next_check) update_check();
}

int update_state(void) { return state; }
const char *update_version(void) { return available; }
