#include <errno.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ps5.h>
#include "grid.h"
#include "grid_pieces.h"
#include "grid_rules.h"
#include "i18n.h"
#include "level.h"
#include "log.h"
#include "theme.h"
#include "ui.h"

#ifdef KZ_PREVIEW
#include <windows.h>
#define GRID_FILE "build/preview/grid.txt"
#else
#define GRID_FILE JB_DATA_DIR "/grid.txt"
#endif

enum { GRID_PLAY, GRID_CONFIRM, GRID_OVER };
enum { CELL = 46, BOARD_X = 410, BOARD_Y = 58, BOARD_W = CELL*GRID_SIZE, SMALL = 18 };
enum { MOST_POINTS = 1000000, MOST_LINES = 20*3*GRID_TRAYS };      /* mehr schafft keine Runde: Datei beschaedigt */
enum { GOAL_LINES = 5, CLEAR_TIME = 520000, NOTE_TIME = 1300000, DENY_TIME = 350000, SPARKS = 60 };

static struct {
    int active, view, slot, rot, row, col, best, new_best, save_error, gained, combo, fits[3];
    int keep;                           /* alter Stand liess sich weder lesen noch sichern: nicht ueberschreiben */
    unsigned seed;
    uint8_t piece[3], cleared[100], color[100];
    uint64_t cleared_at, denied_at;
    GridBoard board;
} grid;

static const char *i18n_number(int value, char out[16])
{
    if (value < 1000) snprintf(out, 16, "%d", value);
    else snprintf(out, 16, KZ_TR("%d.%03d", "%d,%03d"), value/1000%10000, value%1000);
    return out;
}

static UiTexture grid_block[4], grid_mini[4];
static const uint32_t grid_hues[4] = {0x9C8B7A, 0xB86A5C, 0x8E6BB0, 0xE6B14A};

/* ---- Stand --------------------------------------------------------------- */

/* Ein unlesbarer alter Stand bleibt als Kopie liegen. 0: er liess sich nicht sichern, also nicht ueberschreiben. */
static int grid_set_aside(void)
{
    errno = 0;
    FILE *old = fopen(GRID_FILE, "rb");
    int error = errno;
    if (!old) {
        if (error && error != ENOENT) kz_log("[grid] alter Stand nicht lesbar (%d)", error);
        return !error || error == ENOENT;
    }
    fclose(old);
#ifdef KZ_PREVIEW
    return MoveFileExA(GRID_FILE, GRID_FILE ".alt", MOVEFILE_REPLACE_EXISTING) != 0;
#else
    return rename(GRID_FILE, GRID_FILE ".alt") == 0;
#endif
}

static void grid_save(void)
{
    const GridBoard *b = &grid.board;
    if (grid.keep) grid.keep = !grid_set_aside();          /* vielleicht geht es inzwischen */
    if (grid.keep) { grid.save_error = 1; return; }
    FILE *f = fopen(GRID_FILE ".tmp", "wb");
    int ok = f && fprintf(f, "1 %d %u %d %d %d %d %d %d %d %d %d %d ", grid.best, grid.seed, b->used, b->tray, b->combo, b->score,
                          b->lines, b->gold_lines, b->best_combo, grid.piece[0], grid.piece[1], grid.piece[2]) > 0;
    for (int i = 0; ok && i < 100; i++) ok = fputc('0'+b->cell[i], f) != EOF;
    if (f && fclose(f)) ok = 0;
#ifdef KZ_PREVIEW
    if (ok) ok = MoveFileExA(GRID_FILE ".tmp", GRID_FILE, MOVEFILE_REPLACE_EXISTING);
#else
    if (ok) ok = rename(GRID_FILE ".tmp", GRID_FILE) == 0;
#endif
    if (!ok) { remove(GRID_FILE ".tmp"); kz_log("[grid] save failed"); }
    grid.save_error = !ok;
}

/* 0: keine oder beschaedigte Datei. Der Bestwert zaehlt nur zusammen mit einem gueltigen Stand. */
static int grid_load(void)
{
    GridBoard b = {0};
    unsigned seed;
    int best, used, p[3];
    char cells[102] = "";
    FILE *f = fopen(GRID_FILE, "rb");
    if (!f) return 0;
    int n = fscanf(f, "1 %d %u %d %d %d %d %d %d %d %d %d %d %101s", &best, &seed, &used, &b.tray, &b.combo, &b.score,
                   &b.lines, &b.gold_lines, &b.best_combo, p, p+1, p+2, cells);
    fclose(f);
    if (n != 13 || strlen(cells) != 100 || best < 0 || best > MOST_POINTS || used < 0 || used > 6 || b.tray < 0 || b.tray > GRID_TRAYS ||
        b.combo < 0 || b.combo > GRID_COMBO || b.best_combo < b.combo || b.best_combo > GRID_COMBO ||
        b.score < 0 || b.score > MOST_POINTS || b.lines < 0 || b.lines > MOST_LINES || b.gold_lines < 0 || b.gold_lines > b.lines) return 0;
    for (int i = 0; i < 3; i++) if (p[i] < 0 || p[i] >= GRID_SHAPES*4) return 0;
    for (int i = 0; i < 100; i++) {
        if (cells[i] < '0' || cells[i] > '4') return 0;
        b.cell[i] = (uint8_t)(cells[i]-'0');
    }
    b.used = (uint8_t)used;
    for (int i = 0; i < 3; i++) grid.piece[i] = (uint8_t)p[i];
    grid.board = b;
    grid.best = best;
    grid.seed = seed;
    return 1;
}

int grid_best(void)
{
    static int loaded;
    if (!loaded && !grid.best && !grid.active) grid_load();    /* grid_enter faengt ohnehin neu an */
    loaded = 1;
    return grid.best;
}

static void grid_clamp(void)
{
    int8_t at[9][2];
    int h, w;
    grid_shape(grid.piece[grid.slot]/4, grid.rot, at, &h, &w);
    if (grid.row > GRID_SIZE-h) grid.row = GRID_SIZE-h;
    if (grid.col > GRID_SIZE-w) grid.col = GRID_SIZE-w;
    if (grid.row < 0) grid.row = 0;
    if (grid.col < 0) grid.col = 0;
}

/* Nach jedem Zug: naechsten freien Platz waehlen und merken, welche Bloecke noch passen. */
static void grid_ready(void)
{
    for (int i = 0; i < 3; i++) {
        GridBoard one = grid.board;
        one.used = (uint8_t)(7 & ~(1<<i));
        grid.fits[i] = !(grid.board.used & 1<<i) && !grid_stuck(&one, grid.piece);
    }
    grid.slot = 0;
    for (int i = 2; i >= 0; i--) if (!(grid.board.used & 1<<i)) grid.slot = i;
    for (int i = 2; i >= 0; i--) if (grid.fits[i]) grid.slot = i;
    grid.rot = 0;
    grid_clamp();
    if (grid_stuck(&grid.board, grid.piece)) grid.view = GRID_OVER;
}

static void grid_deal(void)
{
    for (int i = 0; i < 3; i++) grid.piece[i] = grid_draw_piece(&grid.seed);
}

static void grid_new(void)
{
    memset(&grid.board, 0, sizeof(grid.board));
    grid.view = GRID_PLAY;
    grid.new_best = 0;
    grid.cleared_at = grid.denied_at = 0;
    grid.row = grid.col = 4;
    grid_deal();
    grid_ready();
    grid_save();
}

static void grid_put(void)
{
    GridBoard old = grid.board;
    uint8_t cleared[100], color[100];
    memcpy(color, old.cell, sizeof(color));
    int8_t at[9][2];
    int h, w, piece = grid.piece[grid.slot], n = grid_shape(piece/4, grid.rot, at, &h, &w);
    if (!grid_place(&grid.board, grid.piece, grid.slot, grid.rot, grid.row, grid.col, cleared)) {
        grid.denied_at = sceKernelGetProcessTime();
        return;
    }
    for (int i = 0; i < n; i++) color[(grid.row+at[i][0])*GRID_SIZE+grid.col+at[i][1]] = (uint8_t)(piece%4+1);
    if (grid.board.lines > old.lines) {
        memcpy(grid.cleared, cleared, sizeof(cleared));
        memcpy(grid.color, color, sizeof(color));
        grid.cleared_at = sceKernelGetProcessTime();
        grid.gained = grid.board.score-old.score;
        grid.combo = grid.board.combo;
    }
    if (grid.board.tray != old.tray && grid.board.tray < GRID_TRAYS) grid_deal();
    if (grid.board.score > grid.best) { grid.best = grid.board.score; grid.new_best = 1; }
    grid_ready();
    grid_save();
}

/* ---- Bedienung ----------------------------------------------------------- */

int grid_active(void) { return grid.active; }

static void grid_art(void);

void grid_enter(void)
{
    if (grid.save_error) { grid.active = 1; grid_save(); return; }      /* Stand steht nur im Speicher */
    memset(&grid, 0, sizeof(grid));
    grid.active = 1;
    grid_art();
    grid.row = grid.col = 4;
    grid.keep = 0;
    if (grid_load()) { grid_ready(); return; }
    grid.keep = !grid_set_aside();
#ifdef KZ_PREVIEW
    grid.seed = 999;
#else
    grid.seed = (unsigned)sceKernelGetProcessTime();
#endif
    grid_new();
}

void grid_leave(void) { grid.active = 0; }      /* der Stand liegt nach jedem Zug in der Datei */

void grid_input(uint32_t pressed, uint32_t repeat)
{
    if (grid.view == GRID_CONFIRM) {
        if (pressed & PAD_BUTTON_CIRCLE) grid.view = GRID_PLAY;
        else if (pressed & PAD_BUTTON_CROSS) grid_new();
        return;
    }
    if (pressed & PAD_BUTTON_CIRCLE) { grid_leave(); return; }
    if (grid.view == GRID_OVER) {
        if (pressed & PAD_BUTTON_CROSS) grid_new();
        return;
    }
    if (pressed & PAD_BUTTON_TRIANGLE) { grid.view = GRID_CONFIRM; return; }
    if (pressed & PAD_BUTTON_SQUARE)
        do grid.slot = (grid.slot+1)%3; while (grid.board.used & 1<<grid.slot);
    if (pressed & PAD_BUTTON_R1) grid.rot = (grid.rot+1)%4;
    if (pressed & PAD_BUTTON_L1) grid.rot = (grid.rot+3)%4;
    grid.row += ((repeat & PAD_BUTTON_DOWN) != 0) - ((repeat & PAD_BUTTON_UP) != 0);
    grid.col += ((repeat & PAD_BUTTON_RIGHT) != 0) - ((repeat & PAD_BUTTON_LEFT) != 0);
    grid_clamp();
    if (pressed & PAD_BUTTON_CROSS) grid_put();
}

/* ---- Bilder -------------------------------------------------------------- */

static float grid_side(float v) { return v < 0 ? 0 : v > 1 ? 1 : v; }

/* Geschliffener Stein: vier schraege Kanten, innen eine ruhige Flaeche mit einem Lichtstreifen. */
static void grid_stone(uint32_t hue, UiTexture *out)
{
    enum { N = CELL*3/2, GAP = 2, EDGE = 9, ROUND = 7 };
    unsigned char *rgba = malloc(N*N*4), *p = rgba;
    if (!rgba) return;
    for (int y = 0; y < N; y++)
        for (int x = 0; x < N; x++, p += 4) {
            float fx = x+.5f-GAP, fy = y+.5f-GAP, size = N-2*GAP;
            float left = fx, top = fy, right = size-fx, bottom = size-fy;
            float edge = fminf(fminf(left, right), fminf(top, bottom)), light, white = 0;
            if (edge >= EDGE) {
                light = 1.02f-.22f*fy/size;
                float band = fabsf(fx+fy-size*.62f);
                white = band < 9 ? .13f*(1-band/9) : 0;
                if (edge < EDGE+1.2f) light *= edge == top || edge == left ? .8f : 1.25f;
            } else light = edge == top ? 1.5f : edge == left ? 1.22f : edge == right ? .72f : .52f;
            float cx = fmaxf(ROUND-fminf(left, right), 0), cy = fmaxf(ROUND-fminf(top, bottom), 0);
            float alpha = grid_side(ROUND+.5f-sqrtf(cx*cx+cy*cy)) * grid_side(edge+.5f);
            for (int k = 0; k < 3; k++) {
                float c = (float)(hue>>(16-8*k) & 255)*light;
                p[k] = (unsigned char)fminf(255, c+(255-c)*white);
            }
            p[3] = (unsigned char)(255*alpha);
        }
    ui_texture_from_rgba(rgba, N, N, out);
    free(rgba);
}

static void grid_art(void)
{
    for (int i = 0; i < 4; i++) {
        if (!grid_block[i].px) grid_stone(grid_hues[i], &grid_block[i]);
        if (!grid_mini[i].px) ui_texture_shrink(&grid_block[i], SMALL*3/2, SMALL*3/2, &grid_mini[i]);
    }
}

void grid_shutdown(void)
{
    grid_leave();
    for (int i = 0; i < 4; i++) { ui_texture_free(&grid_block[i]); ui_texture_free(&grid_mini[i]); }
}

void grid_menu_icon(float x, float y)
{
    static const int8_t color[9] = {1, 1, -1, -1, 2, 3, 0, 2, 2};
    for (int i = 0; i < 9; i++)
        ui_round_rect(x+i%3*9, y+i/3*9, 8, 8, 2, color[i] < 0 ? 0x3B3129FFu : grid_hues[color[i]]<<8 | 255);
}

static void grid_stone_at(int color, float x, float y, float opacity)
{
    ui_texture(&grid_block[color], x, y, CELL, CELL, opacity);
    if (color == GRID_GOLD) ui_text_centered("999", x+CELL/2.f, y+15, 13, 0x5A3A00FFu & (0xFFFFFF00u | (unsigned)(255*opacity)));
}

static void grid_field(uint64_t now)
{
    int still = emblem_reduced_motion();
    ui_glow(640, 288, 330, THEME_GLOW | 30);
    ui_round_rect(BOARD_X-9, BOARD_Y-9, BOARD_W+18, BOARD_W+18, 16, 0x1A1410F2u);
    ui_round_outline(BOARD_X-9, BOARD_Y-9, BOARD_W+18, BOARD_W+18, 16, 2, 0xE6B56666u);
    for (int i = 0; i < 100; i++) {
        float x = BOARD_X+i%10*CELL, y = BOARD_Y+i/10*CELL;
        ui_round_rect(x+1.5f, y+1.5f, CELL-3, CELL-3, 5, 0x2E251DFFu);
        if (grid.board.cell[i]) grid_stone_at(grid.board.cell[i]-1, x, y, 1);
    }
    uint64_t age = now-grid.cleared_at;
    if (grid.cleared_at && age < CLEAR_TIME) {
        float t = age/(float)CLEAR_TIME, fade = 1-t;
        int spark = 0;
        for (int i = 0; i < 100; i++) {
            if (!grid.cleared[i]) continue;
            float x = BOARD_X+i%10*CELL, y = BOARD_Y+i/10*CELL;
            if (!grid.board.cell[i]) grid_stone_at(grid.color[i]-1, x, y, fade*fade);
            if (still) continue;
            ui_round_rect(x+2, y+2, CELL-4, CELL-4, 6, 0xFFFFFF00u | (unsigned)(190*fade*fade*fade));
            for (int k = 0; k < 2 && spark < SPARKS; k++, spark++) {
                float angle = (i*37+k*173)%360*.0174533f, reach = 14+(i*13+k*29)%46;
                float size = 5*fade;
                ui_rect(x+CELL/2.f+cosf(angle)*reach*t*1.6f, y+CELL/2.f+sinf(angle)*reach*t*1.6f+26*t*t, size, size,
                        (k ? 0xFFFFFF00u : grid_hues[grid.color[i]-1]<<8) | (unsigned)(230*fade));
            }
        }
    }
    if (grid.view != GRID_PLAY) return;
    int8_t at[9][2];
    int h, w, piece = grid.piece[grid.slot], n = grid_shape(piece/4, grid.rot, at, &h, &w);
    int ok = grid_fits(&grid.board, piece/4, grid.rot, grid.row, grid.col);
    float shake = grid.denied_at && now-grid.denied_at < DENY_TIME && !still ? 4*sinf((now-grid.denied_at)/22000.f) : 0;
    for (int i = 0; i < n; i++) {
        float x = BOARD_X+(grid.col+at[i][1])*CELL+shake, y = BOARD_Y+(grid.row+at[i][0])*CELL;
        if (ok) grid_stone_at(piece%4, x, y, .72f);
        else {                                  /* auch ohne Farbsehen erkennbar: Kreuz statt Stein */
            ui_round_rect(x+2, y+2, CELL-4, CELL-4, 6, 0x7A1F2BD0u);
            ui_text_centered("x", x+CELL/2.f, y+8, 24, 0xFFD5D9FFu);
        }
        ui_round_outline(x+1, y+1, CELL-2, CELL-2, 6, 2, ok ? 0xFFFFFFE0u : 0xFF6B7AFFu);
    }
}

static void grid_note(uint64_t now)
{
    uint64_t age = now-grid.cleared_at;
    if (!grid.cleared_at || age >= NOTE_TIME || grid.view != GRID_PLAY) return;
    float t = age/(float)NOTE_TIME;
    unsigned alpha = (unsigned)(255*grid_side(3*(1-t)));
    char line[64], number[16];
    snprintf(line, sizeof(line), grid.combo > 1 ? "+%s   COMBO x%d" : "+%s", i18n_number(grid.gained, number), grid.combo);
    float width = ui_text_width(line, 26)+44, y = BOARD_Y+BOARD_W/2.f-24-(emblem_reduced_motion() ? 0 : 26*t);
    ui_round_rect(640-width/2, y, width, 46, 23, 0x1A141000u | alpha*220/255);
    ui_text_centered(line, 640, y+8, 26, 0xFFD98A00u | alpha);
}

static void grid_tray(void)
{
    ui_panel(BOARD_X-9, 540, BOARD_W+18, 128);
    for (int slot = 0; slot < 3; slot++) {
        float left = BOARD_X+3+slot*152, mid = left+75;
        int on = slot == grid.slot && grid.view == GRID_PLAY;
        if (grid.board.tray >= GRID_TRAYS || (grid.board.used & 1<<slot)) { ui_round_rect(mid-14, 602, 28, 3, 1, THEME_DIVIDER); continue; }
        ui_round_rect(left, 550, 150, 108, 12, on ? THEME_CARD_SEL : 0x211A15FFu);
        if (on) ui_round_outline(left, 550, 150, 108, 12, 2, THEME_FOCUS);
        int8_t at[9][2];
        int h, w, piece = grid.piece[slot], n = grid_shape(piece/4, on ? grid.rot : 0, at, &h, &w);
        for (int i = 0; i < n; i++)
            ui_texture(&grid_mini[piece%4], mid-w*SMALL/2.f+at[i][1]*SMALL, 604-h*SMALL/2.f+at[i][0]*SMALL, SMALL, SMALL,
                       grid.fits[slot] ? 1 : .3f);
    }
}

static void grid_value(const char *name, const char *value, float y, int px, uint32_t ink)
{
    ui_text(name, 932, y, 15, THEME_TEXT_DIM, 280);
    ui_text(value, 932, y+20, px, ink, 280);
}

static void grid_panels(const char *song)
{
    char line[96], number[16];
    const GridBoard *b = &grid.board;
    ui_panel(48, 49, 322, 619);
    ui_text("999 GRID", 72, 70, 34, THEME_TEXT, 280);
    ui_text(KZ_TR("Block-Puzzle", "Block puzzle"), 72, 112, 16, THEME_TEXT_DIM, 280);
    if (song) {
        ui_icon(UI_ICON_NOTE, 72, 142, 16, THEME_ACCENT);
        ui_text(song, 96, 141, 15, THEME_TEXT_DIM, 250);
    }
    ui_rect(72, 176, 274, 1, THEME_DIVIDER);
    ui_text(KZ_TR("RUNDENZIEL", "ROUND GOAL"), 72, 194, 15, 0xFFD98AFFu, 280);
    const int target = GOAL_LINES, reached = b->gold_lines;
    snprintf(line, sizeof(line), KZ_TR("Löse %d Linien mit Gold", "Clear %d lines with gold"), target);
    ui_text(line, 72, 218, 19, THEME_TEXT, 280);
    int done = reached < target ? reached : target;
    ui_round_rect(72, 254, 274, 10, 5, THEME_TRACK_BG);
    if (done) ui_round_rect(72, 254, 274.f*done/target, 10, 5, 0xFFC94AFFu);
    snprintf(line, sizeof(line), done == target ? KZ_TR("Geschafft!", "Done!") : KZ_TR("%d von %d", "%d of %d"), done, target);
    ui_text(line, 72, 274, 15, done == target ? 0xFFD98AFFu : THEME_TEXT_DIM, 280);
    ui_rect(72, 310, 274, 1, THEME_DIVIDER);
    ui_text(KZ_TR("SO GEHT'S", "HOW TO PLAY"), 72, 328, 15, THEME_ACCENT, 280);
    const char *const help[] = {
        KZ_TR("Fülle Reihen oder Spalten,", "Fill rows or columns to"), KZ_TR("dann verschwinden sie.", "clear them."),
        KZ_TR("Mehrere auf einmal oder direkt", "Clear several at once or in a"), KZ_TR("hintereinander bringen mehr.", "row for many more points."),
        KZ_TR("Goldene Felder: +50 Punkte.", "Gold squares: +50 points."),
        KZ_TR("Die Runde endet nach 30", "The round ends after 30"), KZ_TR("Gruppen oder ohne Platz.", "sets or without space.")};
    static const int gap[] = {0, 0, 8, 8, 16, 24, 24};
    for (int i = 0; i < 7; i++) ui_text(help[i], 72, 354+i*21+gap[i], 16, THEME_TEXT_DIM, 280);
    ui_round_rect(72, 604, 274, 42, 10, 0x211A15FFu);
    ui_text_centered(grid.save_error ? KZ_TR("Speichern fehlgeschlagen", "Could not save") :
                     KZ_TR("Spielstand wird gespeichert", "Progress is saved"), 209, 614, 16, THEME_TEXT_DIM);

    ui_panel(910, 49, 322, 619);
    grid_value(KZ_TR("PUNKTE", "SCORE"), i18n_number(b->score, number), 70, 46, THEME_TEXT);
    snprintf(line, sizeof(line), "x%d", b->combo ? b->combo : 1);
    grid_value("COMBO", line, 164, 32, b->combo > 1 ? 0xFFD98AFFu : THEME_TEXT);
    grid_value(KZ_TR("BESTWERT", "BEST"), i18n_number(grid.best, number), 242, 32, THEME_TEXT);
    ui_rect(932, 322, 278, 1, THEME_DIVIDER);
    ui_text(KZ_TR("GRUPPE", "SET"), 932, 340, 15, THEME_TEXT_DIM, 160);
    snprintf(line, sizeof(line), "%d / %d", b->tray < GRID_TRAYS ? b->tray+1 : GRID_TRAYS, GRID_TRAYS);
    ui_text_right(line, 1210, 338, 18, THEME_TEXT);
    ui_round_rect(932, 368, 278, 8, 4, THEME_TRACK_BG);
    if (b->tray) ui_round_rect(932, 368, 278.f*b->tray/GRID_TRAYS, 8, 4, THEME_ACCENT);
    const char *const names[] = {KZ_TR("Linien", "Lines"), KZ_TR("davon mit Gold", "with gold"), KZ_TR("Beste Combo", "Best combo")};
    const int counts[] = {b->lines, b->gold_lines, b->best_combo};
    for (int i = 0; i < 3; i++) {
        snprintf(line, sizeof(line), "%d", counts[i]);
        ui_text(names[i], 932, 402+i*32, 17, THEME_TEXT_DIM, 200);
        ui_text_right(line, 1210, 402+i*32, 17, THEME_TEXT);
    }
}

static void grid_box(const char *title, const char *line, const char *note)
{
    ui_rect(BOARD_X, BOARD_Y, BOARD_W, BOARD_W, 0x0F0B08B8u);
    ui_round_rect(BOARD_X+30, 198, BOARD_W-60, 180, 18, 0x2A221BFAu);
    ui_round_outline(BOARD_X+30, 198, BOARD_W-60, 180, 18, 2, THEME_FOCUS);
    ui_text_centered(title, 640, 220, 28, THEME_TEXT);
    ui_text_centered(line, 640, 270, 24, THEME_ACCENT);
    ui_text_centered(note, 640, 326, 16, THEME_TEXT_DIM);
}

void grid_draw(const char *song)
{
    uint64_t now = sceKernelGetProcessTime();
    char line[96], number[16];
    grid_field(now);
    grid_note(now);
    grid_tray();
    grid_panels(song);
    if (grid.view == GRID_CONFIRM) {
        grid_box(KZ_TR("Neue Runde?", "New round?"), KZ_TR("Diese Runde geht verloren.", "This round will be lost."),
                 KZ_TR("Dein Bestwert bleibt.", "Your best score stays."));
        ui_draw_footer(KZ_TR("X  Neu beginnen     O  Weiterspielen", "X  Start over     O  Keep playing"), "");
    } else if (grid.view == GRID_OVER) {
        snprintf(line, sizeof(line), KZ_TR("%s Punkte", "%s points"), i18n_number(grid.board.score, number));
        grid_box(grid.board.tray >= GRID_TRAYS ? KZ_TR("Runde geschafft!", "Round complete!") : KZ_TR("Kein Platz mehr", "No space left"),
                 line, grid.new_best ? KZ_TR("Neuer Bestwert!", "New best score!") : KZ_TR("Noch eine Runde?", "Another round?"));
        ui_draw_footer(KZ_TR("X  Neue Runde     O  Zurück", "X  New round     O  Back"), "");
    } else ui_draw_footer(KZ_TR("Steuerkreuz  Bewegen     X  Legen     L1 / R1  Drehen     Viereck  Block wechseln     Dreieck  Neue Runde     O  Zurück",
                                "D-pad  Move     X  Place     L1 / R1  Rotate     Square  Next block     Triangle  New round     O  Back"), "");
}
