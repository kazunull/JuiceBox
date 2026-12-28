#pragma once
#include <stdint.h>

int level_current(void);
enum { BADGE_TEXT_CAP = sizeof("LVL 50+ MAX") };
void badge_text(int level, char out[BADGE_TEXT_CAP]);
#ifdef KZ_PREVIEW
int badge_label_fits(int level, int device_size);
#endif
int level_award(int points);
const char *level_file(void);
int level_xp(void);
void level_reload(void);             /* nach dem Zurueckholen einer Sicherung */
int  level_read(const char *file);                  /* Punkte in einer Datei, 0 wenn sie nichts taugt */
float level_progress(void);
float level_fill(void);              /* Balken passend zur Anzeige "17000 / 18480 XP" */
void level_bar(float x, float y, float width, int details);
const char *emoji_code(int index, int level);
void emoji_small(int index, int x, int y);
/* Verkleinert, ohne Animation (Chatverlauf). */
void emoji_sized(int index, float x, float y, float size);
void emoji_crown(float x, float y, float size);
void badge_sized(int level, float x, float y, float size);
void emoji_overview(void);
void emoji_unlocks(int previous);
void badge_large(int level, float cx, float cy);    /* 116 x 116, animiert */
void level_badge(int level, float cx, float cy, uint64_t since);
void emoji_small_focus(int index, int x, int y, int focused);
void emblems_input(uint32_t pressed, uint32_t repeat);
int emblem_reduced_motion(void);
void emblem_set_reduced_motion(int on);        /* setzen und speichern */
uint32_t emblem_current_hue(void);
void badge_small(int level, float x, float y);
void badge_labeled(int level, float x, float y);   /* 74 x 74 */
