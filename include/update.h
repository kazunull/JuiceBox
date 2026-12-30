#ifndef JUICEBOX_UPDATE_H
#define JUICEBOX_UPDATE_H
#include <stddef.h>

/* Fragt bei jedem Start GitHub. Eine neuere PS4-Fassung ist Pflicht: Das Paket landet geprueft im PKG-Ordner,
 * installiert wird es von Hand (die PS4 vertraegt es nicht, wenn eine laufende App sich selbst ersetzt). */
#define UPDATE_URL     "https://api.github.com/repos/kazunull/JuiceBox/releases?per_page=10"
#define UPDATE_PKG_URL "https://github.com/kazunull/JuiceBox/releases/download/"
#define UPDATE_PAGE    "github.com/kazunull/JuiceBox"
#define UPDATE_FILE    "JuiceBox-"              /* so heisst die PS4-Datei jeder Veroeffentlichung: JuiceBox-<Version>.pkg */
#ifndef UPDATE_DIR
#define UPDATE_DIR     "/data/pkg"
#endif
#ifndef UPDATE_AS
#define UPDATE_AS      "/data/juicebox/update_as.txt"   /* nur zum Testen: so tun, als waere diese Version installiert */
#endif

/* FOUND: nur bekannt, geladen wird beim naechsten Start. FAILED: GitHub nicht erreicht. BROKEN: Paket liess sich nicht laden. */
enum { UPDATE_NONE, UPDATE_BUSY, UPDATE_CURRENT, UPDATE_FOUND, UPDATE_FAILED, UPDATE_LOADING, UPDATE_READY, UPDATE_BROKEN };
typedef struct { char version[16], url[200], sha[65]; int size; } UpdatePackage;

void update_start(void);                        /* beim Start: prueft und laedt, das Fenster wartet kurz auf die Antwort */
void update_check(void);                        /* von Hand: ebenso, ohne zu warten */
void update_tick(void);                         /* Hauptschleife; fragt ausserdem alle sechs Stunden nach, ohne zu laden */
int  update_state(void);
const char *update_version(void);               /* neuere Version oder "" */
int  update_percent(void);

int  update_gate(void);                         /* Zustand, solange das Fenster die App sperrt, sonst 0 */
void update_retry(void);
void update_skip(void);                         /* nur nach BROKEN: diesmal ohne Update weiter */

int  update_newer(const char *latest, const char *current);
int  update_find(const char *json, const char *current, UpdatePackage *out);   /* 1 neuer, 0 aktuell, -1 unlesbar */

#endif
