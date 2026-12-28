/* Ordner lesen ohne opendir: verteilte Bloecke, geloeschte Eintraege, Unterordner, kaputte Laenge, Lesefehler. */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <ps5.h>
#include <dirent.h>
#define O_DIRECTORY 0
#define S_ISDIR(m) ((m) == 1)
#define S_ISREG(m) ((m) == 2)
#define strcasecmp _stricmp
#define KZ_DOWNLOAD_LIST "dir_host_list.txt"
static int opened, calls, broken, hidden, no_stat;
static int fake_open(const char *p, int f) { (void)f; if (strstr(p, "zu")) return -1; opened++; calls = 0; return strstr(p, "Album") ? 2 : 1; }
static int fake_close(int fd) { (void)fd; opened--; return 0; }
static int fake_stat(const char *p, struct stat *s) { if (no_stat || strstr(p, "geloescht")) return -1; s->st_mode = strstr(p, ".") ? 2 : 1; return 0; }
#define open fake_open
#define close fake_close
#define stat(p, s) fake_stat(p, s)
#include "../src/download.c"
void kz_log(const char *f, ...) { (void)f; }
static int typed;
static int put(char *b, int at, const char *name, unsigned id)
{
    struct dirent *e = (struct dirent *)(b + at);
    int n = (int)strlen(name);
    e->d_type = typed ? strchr(name, '.') ? DT_REG : DT_DIR : DT_UNKNOWN;
    e->d_fileno = id; e->d_namlen = (uint8_t)n; e->d_reclen = (uint16_t)((8 + n + 1 + 3) & ~3);
    memcpy(e->d_name, name, (size_t)n + 1);
    return at + e->d_reclen;
}
int getdents(int fd, char *b, int size)
{
    static int main_block;
    assert(size == 65536);
    if (hidden) return 0;
    if (fd == 2) return calls++ ? 0 : put(b, put(b, 0, "..", 9), "c.mp3", 5);
    if (broken == 1) return -1;
    main_block = main_block % 3 + 1;
    if (main_block == 1) return put(b, put(b, put(b, 0, ".", 1), "b.MP3", 2), "weg.mp3", 0);
    if (main_block == 2) {
        int at = put(b, put(b, put(b, put(b, 0, "Album", 3), "zu", 8), "text.txt", 6), "a.wav", 4);
        if (broken == 2) { ((struct dirent *)b)->d_reclen = 0; }
        return at;
    }
    return 0;
}
int main(void)
{
    ApiTrack *t;
    remove(KZ_DOWNLOAD_LIST);
    assert(download_list_saved(&t) == 3 && opened == 0);
    assert(!strcmp(t[0].title, "c") && !strcmp(t[0].era, "Album") && !strcmp(t[1].title, "a") && !strcmp(t[2].title, "b"));
    free(t);
    broken = 2; assert(download_list_saved(&t) == 1 && opened == 0); free(t);
    broken = 1; assert(download_list_saved(&t) == -1 && !t && opened == 0);
    broken = 0;
    /* Die PS5 liefert den Typ mit, stat darf dafuer nicht noetig sein. */
    typed = no_stat = 1; assert(download_list_saved(&t) == 3); free(t);
    typed = 0; assert(download_list_saved(&t) == 0); free(t);
    no_stat = 0;
    /* Fehler vom 28.12.2026: Datei gespeichert, Ordner zeigt nichts. */
    hidden = 1;
    assert(download_list_saved(&t) == 0); free(t);
    download_note(KZ_MUSIC_DIR "/Lied [1a2b3c4d].mp3");
    download_note(KZ_MUSIC_DIR "/Lied [1a2b3c4d].mp3");
    download_note(KZ_MUSIC_DIR "/geloescht.mp3");
    download_note("/woanders/x.mp3");
    download_note(KZ_MUSIC_DIR "/wo... bist du_ _3 [00c0ffee].mp3");      /* echte Titel haben Punkte */
    { FILE *f = fopen(KZ_DOWNLOAD_LIST, "ab"); fputs("../fremd.mp3\nAlbum/../../fremd.mp3\nhalbe Zei", f); fclose(f); }
    download_note(KZ_MUSIC_DIR "/b.MP3");
    assert(download_list_saved(&t) == 3 && !strcmp(t[0].title, "Lied") && !t[0].era[0] && !strcmp(t[1].title, "b") && !strcmp(t[2].title, "wo... bist du_ _3"));
    free(t);
    /* Ordner geht wieder: b.MP3 steht in beiden, erscheint aber nur einmal. */
    hidden = 0; assert(download_list_saved(&t) == 5 && opened == 0); free(t);
    /* Ordner unlesbar: Gemerktes bleibt sichtbar. */
    broken = 1; assert(download_list_saved(&t) == 3 && opened == 0); free(t);
    remove(KZ_DOWNLOAD_LIST);
    puts("dir_host: OK");
}
