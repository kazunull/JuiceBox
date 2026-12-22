#ifndef KAZU_LOG_H
#define KAZU_LOG_H

#ifndef KZ_LOG_DIR
#define KZ_LOG_DIR "/data/testlogs"
#endif
#define KZ_LOG_FILE KZ_LOG_DIR "/diagnostics.log"
#ifndef KZ_LOG_FALLBACK
#define KZ_LOG_FALLBACK "/data/kazumusic.log"
#endif

#include <pthread.h>
#include <stddef.h>

void kz_log_init(void);
void kz_log_init_file(const char *path);
void kz_log_close(void);
const char *kz_log_path(void);

/* Threads immer mit explizitem Stack anlegen: der Standard-Stack der PS4 ist
 * klein, HTTPS (SSL-Handshake in sceHttp) braucht deutlich mehr. */
#ifndef KZ_THREAD_STACK
#define KZ_THREAD_STACK (1024 * 1024)
#endif
int kz_thread_start(pthread_t *out, void *(*fn)(void *), void *arg, size_t stack, int detach);

/* Dateigroesse ueber fopen/fseek (stat() ist hier nicht nutzbar: OpenOrbis
 * deklariert die musl-struct stat, libkernel befuellt die FreeBSD-Variante).
 * Rueckgabe: Groesse in Bytes oder -1, wenn die Datei fehlt. */
long kz_file_size(const char *path);
void kz_log(const char *fmt, ...) __attribute__((format(printf, 1, 2)));

#endif
