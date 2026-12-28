#ifndef JUICEBOX_UPDATE_H
#define JUICEBOX_UPDATE_H
#include <stddef.h>

/* Sieht auf GitHub nach einer neueren PS5-Fassung. Nur Hinweis: Die App liegt schreibgeschuetzt unter /app0. */
#define UPDATE_URL  "https://api.github.com/repos/kazunull/JuiceBox/releases?per_page=10"
#define UPDATE_PAGE "github.com/kazunull/JuiceBox"
#define UPDATE_FILE "JuiceBox-PS5-"             /* so heisst die PS5-Datei jeder Veroeffentlichung, dahinter die Version */

enum { UPDATE_NONE, UPDATE_BUSY, UPDATE_CURRENT, UPDATE_FOUND, UPDATE_FAILED };
void update_tick(void);                         /* Hauptschleife: kurz nach dem Start und alle sechs Stunden */
void update_check(void);                        /* sofort */
int  update_state(void);
const char *update_version(void);               /* neuere Version oder "" */
int  update_newer(const char *latest, const char *current);
int  update_find(const char *json, const char *current, char out[16]);   /* 1 neuer, 0 aktuell, -1 unlesbar */

#endif
