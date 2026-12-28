#pragma once
#include <stdint.h>
/* 999 GRID: Block-Puzzle im 999-Bereich. Laeuft ganz auf der Konsole, ohne Server und ohne XP. */
int grid_active(void);
void grid_enter(void);
void grid_leave(void);
void grid_input(uint32_t pressed, uint32_t repeat);
void grid_draw(const char *song);       /* laufender Titel oder NULL */
void grid_shutdown(void);
int grid_best(void);                    /* fuers Menue */
void grid_menu_icon(float x, float y);  /* 26 x 26 */
