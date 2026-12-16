#pragma once
#include "ui.h"

int extras_selection(void);
#include "api.h"
enum { EXTRA_NONE, EXTRA_QUIZ, EXTRA_DNA, EXTRA_LEVEL, EXTRA_SPACE, EXTRA_PARTY, EXTRA_CHAT, EXTRA_COUNT };
void extras_move(int dx, int dy);
int universe_paths(const char **paths, int capacity, UiTexture *covers);
void extras_select(int index);
int extras_active(void);
void extras_enter(const ApiTrack *tracks, int n);
void extras_leave(void);
void extras_draw_live(const char *title,
                      double pos, double dur, int playing, uint64_t now);
void dna_reset(void);
void dna_draw(const char *title, double pos, double dur, float bass, float level, int playing);
void universe_enter(const ApiTrack *tracks, int n);
void universe_move(int dx, int dy);
void universe_stick(int x, int y, uint64_t now);
int universe_size(void);
int universe_album_count(const ApiTrack *tracks, int n, int *index);
void universe_result(int ok);
int universe_queue(const ApiTrack *tracks, int n, ApiTrack *out, int capacity);
void universe_draw(double time);
uint32_t universe_hue(void);
typedef struct {
    const UiTexture *cover;
    uint32_t hue;
    int album, albums;
    uint64_t elapsed_us;
} ExtrasMenu;
ExtrasMenu extras_menu_state(void);
void extras_draw(int focused);
