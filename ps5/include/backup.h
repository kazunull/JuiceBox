#ifndef JUICEBOX_BACKUP_H
#define JUICEBOX_BACKUP_H
#include <stddef.h>
#include <time.h>

/* Sicherung von Profilen (Favoriten, Playlists), Hoerstatistik und Level in einer Datei. */
/* shortcut: ein Name fuer alle PS5-Benutzer, damit die Datei auch auf einer anderen Konsole gefunden wird;
   je Benutzer trennen, wenn zwei Personen JuiceBox auf derselben PS5 sichern */
#define BACKUP_NAME "JuiceBox-Sicherung.jbk"
#ifdef KZ_PREVIEW
#define BACKUP_DIR "build/preview/backup"
#else
#define BACKUP_DIR "/data/JuiceBox"                 /* bleibt liegen, wenn die App geloescht wird */
#endif
enum { BACKUP_OK, BACKUP_FAILED, BACKUP_NONE, BACKUP_BROKEN };

/* Beide duerfen in einem Thread laufen, fassen die Daten der App aber nur ueber ihre Dateien an. */
int backup_write(const char *const files[3], char *where, size_t size);
/* Prueft genau diese Sicherung und legt ihre Teile als <Datei>.neu bereit */
int backup_read(const char *const files[3], const char *file);
/* 1: Ort und Zeit der Sicherung, USB-Stick zuerst */
int backup_find(char *where, size_t size, time_t *when);
/* Hauptschleife: tauscht <Datei>.neu ein, eine Kopie der bisherigen liegt danach als <Datei>.vorher da.
   <Datei> selbst fehlt dabei nie, auch nicht bei Stromausfall. 1: getauscht, 0: nichts bereitgelegt, -1: Fehler, alles wie vorher. */
int backup_swap(const char *file);
int backup_unswap(const char *file);
#endif
