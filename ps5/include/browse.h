#ifndef KAZU_BROWSE_H
#define KAZU_BROWSE_H

#include "api.h"

/*
 * Baut aus den flachen Track-Pfaden (list-all) eine navigierbare Ordner-/
 * Albumstruktur. Die API liefert Pfade wie
 *   Compilation/1. Released Discography/1. JUICED UP THE EP/I SWEAR.mp3
 * browse_list() zeigt den Inhalt eines Ordners: zuerst die Unterordner (Alben),
 * danach die Tracks, die direkt darin liegen.
 */

typedef struct {
    int  is_dir;        /* 1 = Ordner/Album, 0 = Track */
    int  track;         /* Index im Katalog (nur fuer Tracks) */
    int  count;         /* Anzahl Eintraege im Ordner (nur fuer Ordner) */
    char name[200];     /* Anzeigename (Ordnername bzw. Track-Titel) */
    char path[512];     /* Ordner: Prefix inkl. "/"; Track: voller API-Pfad */
} BrowseEntry;

/* Fuellt out mit dem Inhalt von "prefix" ("" = Wurzel). Gibt die Anzahl zurueck. */
int browse_list(const ApiTrack *tracks, int count, const char *prefix,
                BrowseEntry *out, int max);

/* Elternordner von prefix nach out schreiben ("" wenn schon Wurzel). */
void browse_parent(const char *prefix, char *out, int out_size);

#endif
