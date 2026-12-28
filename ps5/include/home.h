#pragma once
#include "ui.h"
#include "vault.h"

/* Stable slots in the existing cover worker pool. No borrowed pointers across
 * a vault refresh. The six library rows keep their original indices. */
enum { HOME_RAIL = 6, HOME_SHORTCUTS = 3, HOME_NEW = 5, HOME_TOP = 3,
       HS_HERO = HOME_RAIL, HS_NEW, HS_CHART = HS_NEW + HOME_NEW, HS_COUNT = HS_CHART + HOME_TOP };
enum { H_PLAY, H_LIBRARY, H_COVER, H_QUICK, H_RECENT = H_QUICK + HOME_SHORTCUTS,
       H_CHART = H_RECENT + HOME_NEW, H_ALL = H_CHART + HOME_TOP,
       H_TABS, H_LIST, H_PREVIEW, H_LEVEL, H_RESUME, H_COUNT };
typedef struct {
    char id[120], title[256], era[96], day[32];
    int released, has_audio, rank, previous, plays, has_plays;
} HomeEntry;
const HomeEntry *charts_home(int slot); /* -1 daily, 0..2 charts, UI thread */
int charts_loading(void);

typedef struct {
    int focus, category, row, count, recent, charts, loading, level, playing, paused, resumable;
    int still, lang, branded;
    int chat;                     /* Karte rechts oben zeigt den Live-Chat */
    int listeners;                /* 0 = unbekannt */
    unsigned revision, covers, visit;
    float progress, fill;         /* im Level, von den gezeigten XP */
    uint64_t now;
    const VaultSong *songs[HS_COUNT];
    const UiTexture *textures;
    const char *hero_key;       /* Pfad des grossen Covers, wenn der Titel keinen Vault-Eintrag hat */
    char date[80], level_text[32], xp[48], next[80], resume[324];
    char heading[64], title[256], artist[160], meta[128], stats[80], position[48];
    char plays[HOME_TOP][40], ranks[HOME_TOP][16];
    char cup[32];                    /* Restzeit der Turnierwoche */
    const char *quick[HOME_SHORTCUTS], *details[HOME_SHORTCUTS];
} HomeView;

void ui_home(const HomeView *v);
#ifdef KZ_PREVIEW
size_t home_texture_bytes(void);
int home_hint_bounds(int *right, int *gap);
int home_rail_bottom(void);
#endif
