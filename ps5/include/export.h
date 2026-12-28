#ifndef JUICEBOX_EXPORT_H
#define JUICEBOX_EXPORT_H
#include <stddef.h>

/* Kopiert lokale MP3s auf einen USB-Stick (Ordner "Music") fuer Sonys USB Music Player. */
enum { EXPORT_IDLE, EXPORT_RUNNING, EXPORT_DONE, EXPORT_NO_USB, EXPORT_NO_FILES, EXPORT_ABORTED };
typedef struct { int state, total, copied, skipped, failed; } ExportStatus;

void export_start(void);            /* ohne Wirkung, solange ein Export laeuft */
ExportStatus export_status(void);
int  export_usb(char *root, size_t size);       /* 1: Stick steckt, root = sein Ordner */
void export_shutdown(void);         /* bricht sauber ab und wartet */

#endif
