#ifndef KAZU_UI_H
#define KAZU_UI_H

#include <stdint.h>
#include "cover.h"

/*
 * Software-Rendering ueber sceVideoOut (siehe ui.c). Kein GL, keine Shader.
 * Zeichenfunktionen laufen im Hauptthread. Eigenständige Covertexturen
 * dürfen in einem Worker geladen und vor der Übergabe freigegeben werden.
 */

#include "emblem_fx.h"

typedef struct {
    uint32_t *px;      /* 0xAARRGGBB, NULL = ungueltig */
    int w, h;
    uint32_t *scaled;  /* intern: auf Zielgroesse skalierte Kopie */
    int sw, sh;
    CoverSource cover_source;
} UiTexture;

typedef enum {
    UI_ICON_PLAY, UI_ICON_PAUSE, UI_ICON_PREV, UI_ICON_NEXT,
    UI_ICON_SHUFFLE, UI_ICON_REPEAT, UI_ICON_NOTE, UI_ICON_HOME, UI_ICON_ALBUM,
    UI_ICON_FOLDER, UI_ICON_LIST, UI_ICON_SEARCH, UI_ICON_RADIO, UI_ICON_EXTRAS, UI_ICON_QUIZ, UI_ICON_LEVEL,
    UI_ICON_SLEEVES, UI_ICON_PARTY, UI_ICON_CHAT, UI_ICON_COUNT
} UiIcon;

int  ui_init(void);
void ui_shutdown(void);

/* Frame beginnt mit dem Farbschleier (ui_set_ambient), ohne Puffer mit clear_rgba. */
void ui_begin_frame(uint32_t clear_rgba);
/* Hintergrundschleier in der Farbe des Seiteninhalts (0xRRGGBB). */
void ui_set_ambient(uint32_t rgb, int stars);
uint32_t ui_ambient(void);
int ui_ambient_step(int still);      /* je Hauptschleife; 1 = neu zeichnen */
uint32_t ui_dominant(const uint32_t *argb_px, int count);
void ui_end_frame(void);

/* Primitive (logische Koordinaten 1280x720, Farben 0xRRGGBBAA mit Alpha) */
void ui_rect(float x, float y, float w, float h, uint32_t rgba);
void ui_rect_outline(float x, float y, float w, float h, float t, uint32_t rgba);
void ui_round_rect(float x, float y, float w, float h, float r, uint32_t rgba);
void ui_round_outline(float x, float y, float w, float h, float r, float t, uint32_t rgba);
void ui_panel(float x, float y, float w, float h);               /* Glas-Panel */
void ui_circle(float cx, float cy, float r, uint32_t rgba);
void ui_heart(float cx, float cy, float size, uint32_t ink);      /* size = halbe Breite */
void ui_glow(float cx, float cy, float r, uint32_t rgba);        /* weicher Lichtschein */
void ui_sheen(float x, float y, float w, float h, float r, float phase);   /* schraeger Lichtstreifen, ein Durchlauf je ganze phase */
void ui_info_panel(const char *title, const char *const *lines, int count);  /* Hinweisfenster ueber der Seite */

void ui_radio_backdrop(const UiTexture *cover, float x, float y, float w, float h, float fade);
void ui_extras_badge(int level, float x, float y);
int ui_emblem_load(const char *file, int size, Emblem *out);
void ui_emblem(const Emblem *e, float x, float y, float seconds);
void ui_emblem_dim(const Emblem *e, float x, float y, float opacity);
void ui_emblem_scaled(const Emblem *e, float x, float y, float size);
void ui_texture(const UiTexture *t, float x, float y, float w, float h, float opacity);
void ui_icon(UiIcon icon, float x, float y, float size, uint32_t rgba);

/* Text (UTF-8, mit weichem Schatten). Gibt die Breite zurueck. max_w > 0 kuerzt mit "...". */
float ui_text(const char *s, float x, float y, int px, uint32_t rgba, float max_w);
float ui_text_width(const char *s, int px);
/* Wie ui_text, aber mit senkrechtem Farbverlauf von top nach bottom. */
float ui_text_gradient(const char *s, float x, float y, int px, uint32_t top, uint32_t bottom, float max_w);
void  ui_text_centered(const char *s, float cx, float y, int px, uint32_t rgba);
void  ui_text_right(const char *s, float right_x, float y, int px, uint32_t rgba);

/* Bilder */
int  ui_texture_from_file(const char *file, UiTexture *out);
int  ui_texture_shrink(const UiTexture *source, int w, int h, UiTexture *out);   /* Mittelwert je Zielpixel, w und h in echten Pixeln */
int  ui_texture_from_cover_file(const char *file, UiTexture *out);
int  ui_texture_from_cover_bytes(const unsigned char *bytes, int length, UiTexture *out);
int  ui_texture_from_rgba(const unsigned char *rgba, int w, int h, UiTexture *out);
void ui_texture_free(UiTexture *t);

/* Komponenten. "focused" = hat den Controller-Fokus. */
void ui_draw_sidebar(int active_tab, int focused, const char *const *tabs, int tab_count);
/* Top-Navigation (ersetzt die Sidebar): waagerechte Reiter oben. */
void ui_draw_shell(int active_tab, int focused, const char *const *tabs, int tab_count, int track_count);
void ui_draw_profile_icon(int focused, int signed_in);
/* Persistenter Mini-Player unten (ueber allen Tabs). */
void ui_draw_miniplayer_lyric(const char *line);
void ui_draw_miniplayer(const UiTexture *cover, const char *title, const char *sub,
                        int playing, double pos, double dur, int is_radio,
                        int shuffle, int repeat, int selected, int liked);
void ui_draw_footer(const char *hints, const char *extra);
void ui_key_hints(const char *hints, float x, float y, float right);   /* "L1  Text   O  Text" mit Tastensymbolen */
/* Kleine Statuszeile unten in der Sidebar. state: 1 aktiv, 0 Hinweis, 2 startet */
void ui_draw_sidebar_status(const char *label, int state);
void ui_album_cover(UiTexture *t, float x, float y, float size, float opacity);
void ui_draw_cover(const UiTexture *cover, float x, float y, float size);
void ui_draw_welcome_art(float x, float y, float w, float h);
void ui_draw_track_cover(const UiTexture *cover, const char *title, const char *subtitle,
                         float x, float y, float size);
void ui_draw_progress(float x, float y, float w, double pos, double dur, int focused);
/* selected: 0..4 (Prev, Play, Next, Shuffle, Repeat) mit Fokus, -1 = kein Fokus */
void ui_draw_controls(float x, float y, int playing, int shuffle, int repeat, int selected);
int ui_tracklist_window(float height, int count, int selected, int *scroll);
void ui_draw_tracklist(float x, float y, float w, float h,
                       const char *const *titles, const char *const *subtitles, int count,
                       int selected, int playing_index, int *scroll_io, int focused,
                       const UiTexture *covers);
void ui_draw_volume(float x, float y, float w, int volume, int focused);

void ui_format_time(double sec, char *out, int out_size);

#endif
