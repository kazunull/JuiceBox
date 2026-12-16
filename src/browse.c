/*
 * browse.c - Ordner-/Albumnavigation ueber die flachen API-Pfade (siehe browse.h).
 *
 * list-all liefert die Tracks in Ordnerreihenfolge, darum ergibt ein einfacher
 * Durchlauf bereits eine natuerliche Sortierung (Unterordner in Erst-Auftritts-
 * Reihenfolge, danach die Dateien). Fuer die erwarteten Groessen (ein Album hat
 * Dutzende Tracks, ein Ordner einige Unterordner) ist der lineare Scan pro
 * Navigationsschritt schnell genug.
 */
#include <string.h>
#include <stdio.h>

#include "browse.h"
#include "download.h"

/* Natuerlicher Vergleich: Zahlen als Zahlen ("2. X" vor "10. Y"), sonst ohne Gross/Klein. */
static int natural_cmp(const char *a, const char *b)
{
    while (*a && *b) {
        if (*a >= '0' && *a <= '9' && *b >= '0' && *b <= '9') {
            unsigned long x = 0, y = 0;
            while (*a >= '0' && *a <= '9') x = x * 10 + (unsigned long)(*a++ - '0');
            while (*b >= '0' && *b <= '9') y = y * 10 + (unsigned long)(*b++ - '0');
            if (x != y) return x < y ? -1 : 1;
            continue;
        }
        int ca = (unsigned char)*a, cb = (unsigned char)*b;
        if (ca >= 'A' && ca <= 'Z') ca += 32;
        if (cb >= 'A' && cb <= 'Z') cb += 32;
        if (ca != cb) return ca < cb ? -1 : 1;
        a++; b++;
    }
    return (unsigned char)*a - (unsigned char)*b;
}

void browse_parent(const char *prefix, char *out, int out_size)
{
    int n = (int)strlen(prefix);
    if (n > 0 && prefix[n - 1] == '/') n--;        /* abschliessenden '/' ignorieren */
    while (n > 0 && prefix[n - 1] != '/') n--;     /* bis zum vorigen '/' zurueck */
    if (n < 0) n = 0;
    snprintf(out, (size_t)out_size, "%.*s", n, prefix);
}

int browse_list(const ApiTrack *tracks, int count, const char *prefix,
                BrowseEntry *out, int max)
{
    size_t pl = strlen(prefix);
    int n = 0;

    /* 1) Unterordner (Alben) sammeln, Duplikate vermeiden */
    for (int i = 0; i < count && n < max; i++) {
        const char *relative = download_relative_path(tracks[i].path);
        if (strncmp(relative, prefix, pl) != 0) continue;
        const char *rest = relative + pl;
        const char *slash = strchr(rest, '/');
        if (!slash) continue;                       /* Datei, nicht Ordner */
        size_t len = (size_t)(slash - rest);
        if (len == 0 || len >= sizeof(out[0].name)) continue;

        int dup = -1;
        for (int j = 0; j < n; j++)
            if (out[j].is_dir && strncmp(out[j].name, rest, len) == 0 && out[j].name[len] == '\0') {
                dup = j; break;
            }
        if (dup >= 0) { out[dup].count++; continue; }

        BrowseEntry *e = &out[n++];
        e->is_dir = 1;
        e->track = -1;
        e->count = 1;
        memcpy(e->name, rest, len);
        e->name[len] = '\0';
        snprintf(e->path, sizeof(e->path), "%.*s%.*s/", (int)pl, prefix, (int)len, rest);
    }

    /* Ordner natuerlich sortieren (1, 2, ... 10 statt 1, 10, 11, 2) */
    for (int i = 1; i < n; i++) {
        BrowseEntry key = out[i];
        int j = i - 1;
        while (j >= 0 && natural_cmp(out[j].name, key.name) > 0) { out[j + 1] = out[j]; j--; }
        out[j + 1] = key;
    }

    /* 2) Tracks, die direkt in diesem Ordner liegen */
    for (int i = 0; i < count && n < max; i++) {
        const char *relative = download_relative_path(tracks[i].path);
        if (strncmp(relative, prefix, pl) != 0) continue;
        const char *rest = relative + pl;
        if (strchr(rest, '/')) continue;            /* liegt in einem Unterordner */

        BrowseEntry *e = &out[n++];
        e->is_dir = 0;
        e->track = i;
        e->count = 0;
        snprintf(e->name, sizeof(e->name), "%s", tracks[i].title);
        snprintf(e->path, sizeof(e->path), "%s", tracks[i].path);
    }

    return n;
}
