#ifndef JUICEBOX_EXPLORE_H
#define JUICEBOX_EXPLORE_H
#include "api.h"
#include "ui.h"

/* Entdecken: Neuigkeiten, Geschichte, Songs, Listen, Snippets, Cover und Zahlen von juicewrldapi.com. */
#define EXPLORE_URL "https://juicewrldapi.com/juicewrld/"

enum { EXPLORE_STAY, EXPLORE_BACK, EXPLORE_PLAY, EXPLORE_SNIPPET, EXPLORE_ARCHIVE };
void explore_enter(void);
void explore_poll(void);
int  explore_input(unsigned pressed, unsigned repeat);
void explore_draw(int focused, const UiTexture *covers);
int  explore_cover_paths(const char **out);         /* sichtbare Zeilen, dahinter das grosse Bild */
const char *explore_hints(void);
unsigned explore_revision(void);
int  explore_url(const char *url);                  /* 1: einer der gelesenen Wege dieser API */
/* EXPLORE_PLAY: Titel und, wenn bekannt, der genaue Pfad im Katalog. */
const char *explore_song(const char **path, int *released);
/* EXPLORE_SNIPPET: alle Snippets der Seite, start = das gewaehlte. */
int  explore_snippets(ApiTrack *out, int cap, int *start);
#ifdef KZ_PREVIEW
int  busy_exploring(void);
int  explore_failed(void);
#endif

#endif
