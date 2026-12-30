#ifndef JUICEBOX_UPDATE_H
#define JUICEBOX_UPDATE_H
#include <stddef.h>

/* Sieht auf GitHub nach einer neueren PS5-Fassung und laedt sie nebenher in den PKG-Ordner. Die App bleibt dabei
 * benutzbar, installiert wird von Hand: /app0 ist schreibgeschuetzt. */
#define UPDATE_URL     "https://api.github.com/repos/kazunull/JuiceBox/releases?per_page=10"
#define UPDATE_PKG_URL "https://github.com/kazunull/JuiceBox/releases/download/"
#define UPDATE_PAGE    "github.com/kazunull/JuiceBox"
#define UPDATE_FILE    "JuiceBox-PS5-"          /* so heisst die PS5-Datei jeder Veroeffentlichung: JuiceBox-PS5-<Version>.pkg */
#ifndef UPDATE_DIR
#define UPDATE_DIR     "/data/pkgs"            /* hier und in /data/<Name>/pkgs sucht der Package Installer von nexHEN */
#endif

/* FAILED: GitHub nicht erreicht. BROKEN: neue Fassung bekannt, liess sich aber nicht laden. */
enum { UPDATE_NONE, UPDATE_BUSY, UPDATE_CURRENT, UPDATE_FAILED, UPDATE_LOADING, UPDATE_READY, UPDATE_BROKEN };
typedef struct { char version[16], url[200], sha[65]; int size; } UpdatePackage;

void update_tick(void);                         /* Hauptschleife: kurz nach dem Start und alle sechs Stunden */
void update_check(void);                        /* sofort: prueft und laedt */
int  update_state(void);
const char *update_version(void);               /* neuere Version oder "" */
int  update_percent(void);

int  update_newer(const char *latest, const char *current);
int  update_find(const char *json, const char *current, UpdatePackage *out);   /* 1 neuer, 0 aktuell, -1 unlesbar */

#endif
