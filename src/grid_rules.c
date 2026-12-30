#include <string.h>
#include "grid_rules.h"

static const char *const grid_shapes[GRID_SHAPES] = {
    "X", "XX", "XXX", "XXXX", "XXXXX", "XX/XX", "XXX/XXX/XXX", "X./XX", "X../X../XXX",
    "X../XXX", "..X/XXX", ".X./XXX", ".XX/XX.", "XX./.XX"
};

int grid_shape(int shape, int rot, int8_t out[9][2], int *h, int *w)
{
    int n = 0, row = 0, col = 0, width = 0;
    for (const char *p = grid_shapes[shape]; *p; p++) {
        if (*p == '/') { row++; col = 0; continue; }
        if (*p == 'X') { out[n][0] = (int8_t)row; out[n++][1] = (int8_t)col; }
        if (++col > width) width = col;
    }
    int height = row+1;
    for (; rot > 0; rot--) {                    /* (Zeile, Spalte) -> (Spalte, Hoehe-1-Zeile) */
        for (int i = 0; i < n; i++) {
            int8_t old = out[i][0];
            out[i][0] = out[i][1];
            out[i][1] = (int8_t)(height-1-old);
        }
        int swap = height; height = width; width = swap;
    }
    *h = height;
    *w = width;
    return n;
}

int grid_fits(const GridBoard *b, int shape, int rot, int row, int col)
{
    int8_t at[9][2];
    int h, w;
    if (shape < 0 || shape >= GRID_SHAPES || rot < 0 || rot > 3 || row < 0 || col < 0 || row >= GRID_SIZE || col >= GRID_SIZE) return 0;
    int n = grid_shape(shape, rot, at, &h, &w);
    if (row+h > GRID_SIZE || col+w > GRID_SIZE) return 0;
    for (int i = 0; i < n; i++)
        if (b->cell[(row+at[i][0])*GRID_SIZE+col+at[i][1]]) return 0;
    return 1;
}

int grid_place(GridBoard *b, const uint8_t pieces[3], int slot, int rot, int row, int col, uint8_t *cleared)
{
    int8_t at[9][2];
    uint8_t gone[GRID_SIZE*GRID_SIZE] = {0};
    int h, w, lines = 0;
    if (b->tray >= GRID_TRAYS || slot < 0 || slot > 2 || (b->used & 1<<slot) || !grid_fits(b, pieces[slot]/4, rot, row, col)) return 0;
    int n = grid_shape(pieces[slot]/4, rot, at, &h, &w);
    for (int i = 0; i < n; i++) b->cell[(row+at[i][0])*GRID_SIZE+col+at[i][1]] = (uint8_t)(pieces[slot]%4+1);
    b->score += 10*n;
    /* Reihen und Spalten gemeinsam bestimmen, erst danach leeren. */
    for (int k = 0; k < 2*GRID_SIZE; k++) {
        int first = k < GRID_SIZE ? k*GRID_SIZE : k-GRID_SIZE, step = k < GRID_SIZE ? 1 : GRID_SIZE;
        int full = 1, gold = 0;
        for (int i = 0; i < GRID_SIZE; i++) {
            full &= b->cell[first+i*step] != 0;
            gold |= b->cell[first+i*step] == GRID_GOLD+1;
        }
        if (!full) continue;
        lines++;
        b->gold_lines += gold;
        for (int i = 0; i < GRID_SIZE; i++) gone[first+i*step] = 1;
    }
    b->lines += lines;
    b->combo = !lines ? 0 : b->combo < GRID_COMBO ? b->combo+1 : GRID_COMBO;
    if (b->combo > b->best_combo) b->best_combo = b->combo;
    b->score += 100*lines*lines*b->combo;
    for (int i = 0; i < GRID_SIZE*GRID_SIZE; i++) {
        if (!gone[i]) continue;
        if (b->cell[i] == GRID_GOLD+1) b->score += 50;
        b->cell[i] = 0;
    }
    if (cleared) memcpy(cleared, gone, sizeof(gone));
    b->used |= (uint8_t)(1<<slot);
    if (b->used == 7) { b->used = 0; b->tray++; }
    return 1;
}

int grid_stuck(const GridBoard *b, const uint8_t pieces[3])
{
    for (int slot = 0; slot < 3 && b->tray < GRID_TRAYS; slot++) {
        if (b->used & 1<<slot) continue;
        for (int at = 0; at < 4*GRID_SIZE*GRID_SIZE; at++)
            if (grid_fits(b, pieces[slot]/4, at/100, at/10%10, at%10)) return 0;
    }
    return 1;
}
