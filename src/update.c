/* Fragt GitHub nach der neuesten Veroeffentlichung. Nur ein Hinweis: es wird nichts
 * heruntergeladen oder installiert. */
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <orbis/libkernel.h>
#include "json_scan.h"
#include "log.h"
#include "net.h"
#include "update.h"

/* "v1.03" -> "1.03". Andere Formen (Text, Beta-Zusatz) werden ignoriert. */
int update_parse(const char *json, size_t length, char out[16])
{
    char tag[32] = "";
    const char *end = json + length;
    const char *field = js_field(js_ws(json, end), end, "tag_name");
    out[0] = 0;
    if (!field || !js_string(field, end, tag, sizeof(tag))) return 0;
    const char *version = tag + (*tag == 'v');
    size_t n = strlen(version);
    if (!n || n >= 16 || strspn(version, "0123456789.") != n || *version == '.') return 0;
    memcpy(out, version, n + 1);
    return 1;
}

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

static pthread_t worker;
static int busy, finished, wanted, result;
static uint64_t next_check;
static char fetched[16], available[16];      /* fetched gehoert bis zum Join dem Thread */

static void *check(void *arg)
{
    (void)arg;
    char *json = NULL;
    size_t length = 0;
    int rc = net_get(UPDATE_URL, &json, &length, 256 * 1024);
    fetched[0] = 0;
    if (rc >= 0) update_parse(json, length, fetched);
    kz_log("[update] rc=%d latest=%s", rc, *fetched ? fetched : "-");
    free(json);
    __atomic_store_n(&finished, 1, __ATOMIC_RELEASE);
    return NULL;
}

void update_tick(const char *current)
{
    uint64_t now = sceKernelGetProcessTime();
    if (busy) {
        if (!__atomic_load_n(&finished, __ATOMIC_ACQUIRE)) return;
        pthread_join(worker, NULL);
        busy = 0;
        next_check = now + (*fetched ? 21600000000ull : 600000000ull);
        if (!*fetched) { if (wanted) result = UPDATE_FAILED; }
        else if (update_newer(fetched, current)) {
            /* Dieselbe Version nicht alle sechs Stunden erneut melden. */
            if (wanted || strcmp(available, fetched)) result = UPDATE_FOUND;
            strcpy(available, fetched);
        } else {
            available[0] = 0;
            if (wanted) result = UPDATE_CURRENT;
        }
        wanted = 0;
        return;
    }
    if (!wanted && now < next_check) return;
    next_check = now + 600000000ull;
    finished = 0;
    busy = kz_thread_start(&worker, check, NULL, KZ_THREAD_STACK, 0) == 0;
    if (!busy && wanted) { result = UPDATE_FAILED; wanted = 0; }
}

void update_check(void) { wanted = 1; }
const char *update_version(void) { return available; }

int update_result(void)
{
    int value = result;
    result = UPDATE_NONE;
    return value;
}

void update_shutdown(void)
{
    if (busy) pthread_join(worker, NULL);
    busy = 0;
}
