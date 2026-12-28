#ifndef JUICEBOX_LYRICS_H
#define JUICEBOX_LYRICS_H
#include "api.h"

void lyrics_poll(const ApiTrack *track, int visible, double position);
void lyrics_scroll(int delta);
int lyrics_scrollable(void);
unsigned lyrics_revision(void);
void lyrics_draw(float x, float y, float w, float h, int focused);
void lyrics_shutdown(void);
#endif
