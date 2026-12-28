#ifndef JUICEBOX_CHARTS_H
#define JUICEBOX_CHARTS_H
#include "api.h"
#include "ui.h"

enum { CHARTS_STAY, CHARTS_BACK, CHARTS_PLAY };
void charts_enter(void);
void charts_poll(void);
void charts_shutdown(void);
unsigned charts_revision(void);
int charts_input(unsigned pressed, unsigned repeat);
int charts_audio_index(const ApiTrack *tracks, int count);
int charts_radio_indices(const ApiTrack *tracks, int count, int *out, int capacity);
int charts_cover_paths(char paths[][128], const char **out);
const char *charts_hints(void);
void charts_draw(int focused, const UiTexture *covers);
#endif
