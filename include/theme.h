#ifndef KAZU_THEME_H
#define KAZU_THEME_H

/*
 * Farben im Format 0xRRGGBBAA. Das letzte Byte ist die Deckkraft.
 * JuiceBox: Türkis, Schwarz und Grau passend zum App-Icon.
 */
#define THEME_ACCENT      0x2BF9DAFFu
#define THEME_GLOW        0x0CC89F00u
#define THEME_BG          0x070B0CFFu
/* Akzentfarben für die Kopfzeile und aktive Bedienelemente. */
#define THEME_BRAND       0x8CFFEDFFu

#define THEME_PANEL       0x11191BE6u
#define THEME_PANEL_SOFT  0x1B2628ECu
#define THEME_SIDEBAR     0x090F10D4u
#define THEME_CARD        0x11191BE6u   /* leichte Aufhellung */
#define THEME_CARD_SEL    0x103C36F2u
#define THEME_CARD_SEL_DIM 0x172A29E6u  /* Auswahl ohne Fokus */
#define THEME_FOCUS       0x2BF9DAFFu   /* Fokusrahmen */

#define THEME_TEXT        0xEEF7F6FFu
#define THEME_TEXT_DIM    0xAFC3C1FFu
#define THEME_TEXT_FAINT  0x7C9290FFu
#define THEME_TRACK_BG    0x2A383AFFu   /* Rest des Fortschrittsbalkens */
#define THEME_DIVIDER     0x233335FFu
#define THEME_SHADOW      0x00000000u   /* Textschatten */

/* Logisches Layout (1280x720). Gerendert wird in 1920x1080 und skaliert. */
#define UI_W              1280
#define NAV_H             68
#define MINI_H            67
#define UI_H              720
#define UI_SIDEBAR_W      222
#define UI_FOOTER_H       30
#define UI_PAD            24
#define UI_RADIUS         12

/* Schriftgroessen in logischen Pixeln */
#define FONT_SMALL        16
#define FONT_NORMAL       20
#define FONT_LARGE        28
#define FONT_TITLE        34

#endif
