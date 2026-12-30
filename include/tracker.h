#ifndef JUICEBOX_TRACKER_H
#define JUICEBOX_TRACKER_H
#include "api.h"
#include "ui.h"

#define TRACKER_PAGE_SIZE 8

enum { TRACKER_STAY, TRACKER_BACK, TRACKER_PLAY, TRACKER_SONG_MENU };
void tracker_enter(void);
void tracker_poll(void);
void tracker_shutdown(void);
int tracker_input(unsigned pressed, unsigned repeat);
int tracker_audio_index(const ApiTrack *tracks, int count);
const char *tracker_song_id(void);
unsigned tracker_revision(void);
int tracker_loading(void);
int tracker_cover_paths(char paths[][128], const char **out);
void tracker_draw(int focused, int playable, const UiTexture *covers);

#endif
