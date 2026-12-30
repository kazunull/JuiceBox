/*
 * USB-Export. Brick-Schutz: es wird ausschliesslich in <USB>/Music geschrieben (die Sicherung in <USB>/JuiceBox),
 * und nur wenn unter /mnt/usbN wirklich ein eigener Datentraeger eingehaengt ist.
 * Vorhandene Dateien werden nie ueberschrieben oder geloescht.
 */
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

#include "download.h"
#include "export.h"
#include "log.h"

#ifndef KZ_MNT_DIR
#define KZ_MNT_DIR "/mnt"
#endif
#define PART_SUFFIX ".juicebox-part"
enum { COPY_BUFFER = 64 * 1024, NAME_MAX_BYTES = 180 };

static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_t worker;
static int started, cancel;
static ExportStatus status;

ExportStatus export_status(void)
{
    pthread_mutex_lock(&lock);
    ExportStatus s = status;
    pthread_mutex_unlock(&lock);
    return s;
}

static void publish(const ExportStatus *s)
{
    pthread_mutex_lock(&lock);
    status = *s;
    pthread_mutex_unlock(&lock);
}

static int cancelled(void)
{
    pthread_mutex_lock(&lock);
    int c = cancel;
    pthread_mutex_unlock(&lock);
    return c;
}

/* Nur ein echter Mount zaehlt: anderes Geraet als das Elternverzeichnis. */
static int find_usb(char *root, size_t size, dev_t *device)
{
    struct stat parent, st;
    if (stat(KZ_MNT_DIR, &parent)) {
        kz_log("[export] %s nicht lesbar errno=%d", KZ_MNT_DIR, errno);
        return 0;
    }
    for (int i = 0; i < 8; i++) {
        snprintf(root, size, "%s/usb%d", KZ_MNT_DIR, i);
        if (stat(root, &st) || !S_ISDIR(st.st_mode)) continue;
#ifndef KZ_EXPORT_TEST
        if (st.st_dev == parent.st_dev) continue;
#endif
        *device = st.st_dev;
        return 1;
    }
    return 0;
}

int export_usb(char *root, size_t size)
{
    dev_t device;
    return find_usb(root, size, &device);
}

static int on_device(const char *path, dev_t device)
{
    struct stat st;
    return !stat(path, &st) && st.st_dev == device;
}

/* Flacher, FAT-tauglicher Name: "Album - Titel.mp3". */
static void usb_name(const char *path, char *out, size_t size)
{
    const char *rel = download_relative_path(path);
    size_t n = 0;
    unsigned hash = 2166136261u;
    for (const char *p = rel; *p; p++) hash = (hash ^ (unsigned char)*p) * 16777619u;
    size_t stem = strlen(rel);
    if (stem >= 4) stem -= 4; /* ".mp3" */
    size_t i = 0;
    for (; i < stem && n + 4 < NAME_MAX_BYTES && n + 16 < size; i++) {
        unsigned char c = (unsigned char)rel[i];
        if (c == '/') { memcpy(out + n, " - ", 3); n += 3; continue; }
        out[n++] = (c < 32 || strchr("\\:*?\"<>|", c)) ? '_' : (char)c;
    }
    if (i < stem) { /* gekuerzt: kein halbes UTF-8-Zeichen, Hash gegen Namensgleichheit */
        while (i > 0 && ((unsigned char)rel[i] & 0xC0) == 0x80) { i--; n--; }
        n += (size_t)snprintf(out + n, size - n, " ~%08x", hash);
    }
    snprintf(out + n, size - n, ".mp3");
}

/* 0 kopiert, 1 schon vorhanden, -1 Fehler, -2 Stick weg oder voll */
static int copy_file(const char *from, const char *to, dev_t device, char *buffer)
{
    struct stat existing, opened;
    const long size = kz_file_size(from);           /* st_size liegt in der Toolchain an der falschen Stelle */
    if (size < 0) return -1;
    if (!stat(to, &existing)) return kz_file_size(to) == size ? 1 : -1;

    char part[1024];
    if ((size_t)snprintf(part, sizeof(part), "%s%s", to, PART_SUFFIX) >= sizeof(part)) return -1;
    int in = open(from, O_RDONLY);
    if (in < 0) return -1;
    unlink(part); /* nur die eigene, unfertige Datei eines frueheren Laufs */
    int out = open(part, O_WRONLY | O_CREAT | O_EXCL, 0666);
    if (out < 0) { close(in); return -1; }

    int rc = 0;
    if (fstat(out, &opened) || opened.st_dev != device) rc = -2;
    off_t total = 0;
    while (!rc) {
        ssize_t got = read(in, buffer, COPY_BUFFER);
        if (!got) break;
        if (got < 0) { rc = -1; break; }
        for (ssize_t done = 0; done < got;) {
            ssize_t put = write(out, buffer + done, (size_t)(got - done));
            if (put <= 0) { kz_log("[export] write errno=%d", errno); rc = -2; break; }
            done += put;
        }
        total += got;
        if (!rc && cancelled()) rc = -2;
    }
    if (!rc && total != size) rc = -1;
    if (!rc && fsync(out)) rc = -2;
    close(in);
    if (close(out) && !rc) rc = -2;
    if (!rc && rename(part, to)) rc = -1;
    if (rc) unlink(part);
    return rc;
}

static void *export_run(void *arg)
{
    (void)arg;
    ExportStatus s = { .state = EXPORT_RUNNING };
    char root[64], dir[96];
    dev_t device;
    ApiTrack *files = NULL;
    char *buffer = NULL;

    if (!find_usb(root, sizeof(root), &device)) { s.state = EXPORT_NO_USB; goto end; }
    int count = download_list_saved(&files);
    for (int i = 0; i < count; i++) {
        const char *ext = strrchr(files[i].path, '.');
        if (ext && !strcasecmp(ext, ".mp3")) s.total++; /* Sonys Player kann kein WAV */
    }
    if (!s.total) { s.state = EXPORT_NO_FILES; goto end; }
    snprintf(dir, sizeof(dir), "%s/Music", root);
    mkdir(dir, 0777);
    buffer = malloc(COPY_BUFFER);
    if (!buffer || !on_device(dir, device)) { s.state = EXPORT_ABORTED; goto end; }
    publish(&s);
    kz_log("[export] %d MP3 nach %s", s.total, dir);

    for (int i = 0; i < count; i++) {
        const char *ext = strrchr(files[i].path, '.');
        if (!ext || strcasecmp(ext, ".mp3")) continue;
        /* Stick vor jeder Datei erneut pruefen, sonst landet sie auf der Konsole. */
        if (cancelled() || !on_device(dir, device)) { s.state = EXPORT_ABORTED; goto end; }
        char name[256], to[384];
        usb_name(files[i].path, name, sizeof(name));
        snprintf(to, sizeof(to), "%s/%s", dir, name);
        int rc = copy_file(files[i].path, to, device, buffer);
        if (rc == 0) s.copied++;
        else if (rc == 1) s.skipped++;
        else s.failed++;
        if (rc == -2) { s.state = EXPORT_ABORTED; goto end; }
        publish(&s);
    }
    s.state = EXPORT_DONE;
end:
    kz_log("[export] ende state=%d copied=%d skipped=%d failed=%d", s.state, s.copied, s.skipped, s.failed);
    free(buffer);
    free(files);
    publish(&s);
    return NULL;
}

void export_start(void)
{
    if (export_status().state == EXPORT_RUNNING) return;
    if (started) pthread_join(worker, NULL);
    ExportStatus s = { .state = EXPORT_RUNNING };
    publish(&s);
    started = kz_thread_start(&worker, export_run, NULL, KZ_THREAD_STACK, 0) == 0;
    if (!started) { s.state = EXPORT_ABORTED; publish(&s); }
}

void export_shutdown(void)
{
    pthread_mutex_lock(&lock);
    cancel = 1;
    pthread_mutex_unlock(&lock);
    if (started) pthread_join(worker, NULL);
    started = 0;
}
