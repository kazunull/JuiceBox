#ifndef KAZU_THEME_H
#define KAZU_THEME_H

/*
 * Farben im Format 0xRRGGBBAA. Das letzte Byte ist die Deckkraft.
 * JuiceBox 2.0: warmes Braun, Bernstein und Creme, Kupfer als Zweitfarbe.
 */
#define THEME_ACCENT      0xE6B566FFu
#define THEME_ACCENT_DEEP 0xB98440FFu   /* Anfang von Verlaeufen */
#define THEME_ROSE        0xB87066FFu   /* Herz, Punkte, Schallplatte */
#define THEME_GLOW        0xD9983F00u
#define THEME_BG          0x1B1612FFu
#define THEME_BRAND       0xEBC37FFFu
#define THEME_INK         0x2A1E12FFu   /* Schrift auf Bernstein */

#define THEME_PANEL       0x2A231DE6u
#define THEME_PANEL_SOFT  0x3A3129ECu
#define THEME_CARD        0x2A231DE6u
#define THEME_CARD_SEL    0x5A4530F2u
#define THEME_CARD_SEL_DIM 0x43362AE6u  /* Auswahl ohne Fokus */
#define THEME_FOCUS       0xF0C47AFFu   /* Fokusrahmen */

#define THEME_TEXT        0xF7E9D8FFu
#define THEME_TEXT_DIM    0xC9BAA8FFu
#define THEME_TEXT_FAINT  0xA39482FFu
#define THEME_TRACK_BG    0x53483DFFu   /* Rest des Fortschrittsbalkens */
#define THEME_DIVIDER     0x4A3E33FFu
#define THEME_SHADOW      0x00000000u   /* Textschatten */

/* Farbdesigns (theme.c). Alle Werte oben gelten fuer Design 0, der Rest wird beim Zeichnen umgerechnet. */
#include <stdint.h>
enum { THEME_COUNT = 6 };
int theme_get(void);
void theme_set(int n);
const char *theme_name(int n);
uint32_t theme_tint(uint32_t rgba);         /* 0xRRGGBBAA, nur warme Flaechen, Linien und Texte */
uint32_t theme_surface(uint32_t rgb);       /* 0xRRGGBB, immer */
uint32_t theme_bar(int end);                /* Levelbalken: Anfang oder Ende */

/* Logisches Layout (1280x720). Gerendert wird in 1920x1080 und skaliert. */
#define UI_W              1280
#define UI_HEADER_H       62            /* Logo, Suche, Level */
#define UI_TOP            99            /* darunter beginnt die Seite */
#define MINI_H            66
#define UI_H              720
#define UI_FOOTER_H       30
#define UI_PAD            24
#define UI_RADIUS         12

/* Schriftgroessen in logischen Pixeln */
#define FONT_SMALL        16
#define FONT_NORMAL       20
#define FONT_LARGE        28
#define FONT_TITLE        34

#endif
