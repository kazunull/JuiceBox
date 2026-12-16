#include <stdio.h>
#include <stdarg.h>
#include <pthread.h>
#include <sys/stat.h>
#include <time.h>
#include <string.h>

#include "log.h"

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

void kz_log(const char *fmt, ...)
{
    char line[512];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(line, sizeof(line), fmt, ap);
    va_end(ap);

    if (!s_log_ready) { printf("%s\n", line); return; }
    pthread_mutex_lock(&s_log_lock);
    printf("%s\n", line);
    if (s_log) {
        if (ftell(s_log) >= 512 * 1024) rotate_log();
        if (s_log) {
            fprintf(s_log, "%lld %s\n", (long long)time(NULL), line);
            fflush(s_log);
        }
    }
    pthread_mutex_unlock(&s_log_lock);
}
