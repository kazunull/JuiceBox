#ifndef JUICEBOX_DISCOVER_H
#define JUICEBOX_DISCOVER_H

#include <stddef.h>

void discover_enter(const char *song_id);
enum { DISCOVER_CHARTS, DISCOVER_PROJECTS, DISCOVER_SEARCH };
void discover_open(int entry);
void discover_poll(void);
void discover_shutdown(void);
int discover_input(unsigned pressed, unsigned repeat);
unsigned discover_revision(void);
int discover_loading(void);
const char *discover_profile_song(char *title, size_t size);
void discover_draw(int focused);

#endif
