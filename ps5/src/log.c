#include <stdio.h>
#include <stdarg.h>
#include <pthread.h>
#include <sys/stat.h>
#include <time.h>
#include <string.h>

#include <ps5.h>
#ifndef _WIN32
#include <unistd.h>
#endif
#include "log.h"
#include "engine.h"
#include "download.h"

static FILE *s_log = NULL;
static pthread_mutex_t s_log_lock;
static int s_log_ready = 0;
static char s_path[192];

const char *kz_log_path(void) { return s_path; }

/* Preserve the previous session, including failures immediately before exit. */
static void rotate_log(void)
{
    char previous[208];
    snprintf(previous, sizeof(previous), "%s.old", s_path);
    fclose(s_log);
    rename(s_path, previous);
    s_log = fopen(s_path, "ab");
}

void kz_log_init_file(const char *path)
{
    if (s_log_ready) return;
    pthread_mutex_init(&s_log_lock, NULL);
    snprintf(s_path, sizeof(s_path), "%s", path);
    s_log = fopen(s_path, "ab");
    s_log_ready = 1;
}

void kz_log_init(void)
{
    if (s_log_ready) return;
    mkdir(KZ_LOG_DIR, 0777);
    kz_log_init_file(KZ_LOG_FILE);
    if (!s_log) {
        snprintf(s_path, sizeof(s_path), "%s", KZ_LOG_FALLBACK);
        s_log = fopen(s_path, "ab");
        if (!s_log) s_path[0] = '\0';
        kz_log("[log] %s unavailable, fallback %s", KZ_LOG_FILE, s_log ? "open" : "failed");
    }
}

/* Fehlt der PS5 eine Funktion, steht in ihrem Platz 0 und der erste Aufruf stuerzt ab.
 * Deshalb beim Start alle Plaetze melden. Name zum Platz: tools/check_eboot.py --platz. */
int kz_missing_imports(void)
{
#ifdef __PROSPERO__
    extern void *__got_start[], *__got_end[];
    int count = 0;
    for (void *volatile *slot = __got_start; slot < (void *volatile *)__got_end; slot++)
        if (!*slot) { kz_log("[start] Funktion fehlt, Platz %d", (int)(slot - (void *volatile *)__got_start)); count++; }
    return count;
#else
    return 0;
#endif
}

int storage_init(void)
{
    static const char *const dirs[] = { JB_DATA_DIR, JB_DATA_DIR "/cache", KZ_DIR_DEFAULT, KZ_MUSIC_DIR };
    int all = 1;
    for (unsigned i = 0; i < sizeof(dirs) / sizeof(*dirs); i++) {
        char probe[128];
        mkdir(dirs[i], 0777);
        snprintf(probe, sizeof(probe), "%s/.write-probe", dirs[i]);
        FILE *f = fopen(probe, "wb");
        int ok = f && fputc('1', f) != EOF;
        if (f && fclose(f)) ok = 0;
        if (f) remove(probe);
        kz_log("[storage] %s %s", dirs[i], ok ? "beschreibbar" : "NICHT beschreibbar");
        all &= ok;
    }
    return all;
}

/* assert() aus den stb-Bibliotheken: das PS5-System hat diese Funktion nicht. */
void __assert(const char *function, const char *file, int line, const char *text)
{
    kz_log("[assert] %s:%d %s: %s", file, line, function, text);
    app_quit();
}

void app_quit(void)
{
    static int leaving;
    if (__sync_lock_test_and_set(&leaving, 1)) for (;;) sceKernelUsleep(1000000);
    /* Nicht auf Netz- oder Audio-Threads warten: Das kann haengen. Das System raeumt beim Prozessende auf. */
    int rc = sceSystemServiceLoadExec("exit", NULL);
    kz_log("[main] Ende rc=0x%08X", (unsigned)rc);
    for (;;) sceKernelUsleep(1000000);
}

void kz_log_close(void)
{
    if (!s_log_ready) return;
    pthread_mutex_lock(&s_log_lock);
    if (s_log) fclose(s_log);
    s_log = NULL;
    pthread_mutex_unlock(&s_log_lock);
    pthread_mutex_destroy(&s_log_lock);
    s_log_ready = 0;
}

int kz_thread_start(pthread_t *out, void *(*fn)(void *), void *arg, size_t stack, int detach)
{
    pthread_t t;
    pthread_attr_t attr;
    pthread_attr_init(&attr);
    pthread_attr_setstacksize(&attr, stack);
    int rc = pthread_create(&t, &attr, fn, arg);
    pthread_attr_destroy(&attr);
    if (rc != 0) {
        kz_log("[thread] pthread_create fehlgeschlagen (%d)", rc);
        return rc;
    }
    if (detach) pthread_detach(t);
    if (out) *out = t;
    return 0;
}

long kz_file_size(const char *path)
{
    FILE *f = fopen(path, "rb");
    if (!f) return -1;
    long sz = -1;
    if (fseek(f, 0, SEEK_END) == 0) sz = ftell(f);
    fclose(f);
    return sz;
}

/* Aus der Sandbox kommt nur das Kernel-Log nach aussen, /download0 ist ueber FTP nicht sichtbar. */
static void klog_line(const char *line)
{
    char out[540];
    snprintf(out, sizeof(out), "[JuiceBox] %s\n", line);
    sceKernelDebugOutText(0, out);
}

void kz_log(const char *fmt, ...)
{
    char line[512];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(line, sizeof(line), fmt, ap);
    va_end(ap);

    klog_line(line);                    /* vor der Sperre: haelt nie andere Threads auf */
    if (!s_log_ready) return;
    pthread_mutex_lock(&s_log_lock);
    if (s_log) {
        if (ftell(s_log) >= 512 * 1024) rotate_log();
        if (s_log) {
            fprintf(s_log, "%lld %s\n", (long long)time(NULL), line);
            fflush(s_log);
            static int synced;          /* Start sofort auf den Speicher: uebersteht auch einen Konsolenabsturz */
            if (synced < 300) { synced++; fsync(fileno(s_log)); }
        }
    }
    pthread_mutex_unlock(&s_log_lock);
}
