#ifndef JUICEBOX_UPDATE_H
#define JUICEBOX_UPDATE_H
#include <stddef.h>

#define UPDATE_URL "https://api.github.com/repos/kazunull/JuiceBox/releases/latest"
#define UPDATE_PAGE "github.com/kazunull/JuiceBox/releases"

enum { UPDATE_NONE, UPDATE_FOUND, UPDATE_CURRENT, UPDATE_FAILED };
void update_tick(const char *current);  /* Hauptschleife: prueft beim Start und alle sechs Stunden */
void update_check(void);                /* sofort pruefen, meldet auch "aktuell" und Fehler */
int  update_result(void);               /* einmalig je Ergebnis, sonst UPDATE_NONE */
const char *update_version(void);       /* neuere Version oder "" */
void update_shutdown(void);
int  update_parse(const char *json, size_t length, char out[16]);
int  update_newer(const char *latest, const char *current);

#endif
