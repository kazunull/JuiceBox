#ifndef KAZU_LOG_H
#define KAZU_LOG_H

#ifndef KZ_LOG_DIR
#define KZ_LOG_DIR "/data/testlogs"
#endif
#define KZ_LOG_FILE KZ_LOG_DIR "/diagnostics.log"
#ifndef KZ_LOG_FALLBACK
#define KZ_LOG_FALLBACK "/data/kazumusic.log"
#endif

/* /app0 ist das Paket (nur lesen). Dieselben Ordner wie bis 1.04, damit alle Daten bleiben. */
#define JB_APP_DIR  "/app0"
#define JB_ROOT_DIR "/data"
#define JB_DATA_DIR JB_ROOT_DIR "/juicebox"

#include <pthread.h>
#include <stddef.h>

void kz_log_init(void);
int  storage_init(void);              /* 1 = Speicher beschreibbar */
void kz_log_init_file(const char *path);
void app_quit(void) __attribute__((noreturn));
void kz_log_close(void);
const char *kz_log_path(void);

/* Threads immer mit explizitem Stack anlegen: der Standard-Stack der PS4 ist
 * klein, HTTPS (SSL-Handshake in sceHttp) braucht deutlich mehr. */
#ifndef KZ_THREAD_STACK
#define KZ_THREAD_STACK (1024 * 1024)
#endif
int kz_thread_start(pthread_t *out, void *(*fn)(void *), void *arg, size_t stack, int detach);

/* Rueckgabe: Groesse in Bytes oder -1, wenn die Datei fehlt. */
long kz_file_size(const char *path);
void kz_log(const char *fmt, ...) __attribute__((format(printf, 1, 2)));

#endif
