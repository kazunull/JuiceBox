#pragma once
#include <stdint.h>
/* Regeln von 999 GRID. server/grid_rules.py rechnet dasselbe, tools/grid_vectors.py vergleicht beide. */
enum { GRID_SIZE = 10, GRID_SHAPES = 14, GRID_GOLD = 3, GRID_COMBO = 5,
       GRID_TRAYS = 30 };          /* danach ist die Runde geschafft: gute Spieler verlieren sonst nie */

typedef struct {
    uint8_t cell[GRID_SIZE*GRID_SIZE];      /* 0 leer, sonst Farbe + 1 */
    uint8_t used;                           /* benutzte Plaetze der Dreiergruppe als Bits */
    int tray, combo, score, lines, gold_lines, best_combo;
} GridBoard;

/* Ein Block ist Form*4 + Farbe. Drehung 0 bis 3 im Uhrzeigersinn, Zeile und Spalte der linken oberen Ecke. */
int grid_shape(int shape, int rot, int8_t out[9][2], int *h, int *w);   /* Zahl der Felder, out = {Zeile, Spalte} */
int grid_fits(const GridBoard *b, int shape, int rot, int row, int col);
/* 0: nicht erlaubt, Stand unveraendert. cleared: 100 Felder, 1 = gerade geloest, oder NULL. */
int grid_place(GridBoard *b, const uint8_t pieces[3], int slot, int rot, int row, int col, uint8_t *cleared);
/* 1: Runde zu Ende, weil nichts mehr passt oder alle Gruppen gelegt sind. */
int grid_stuck(const GridBoard *b, const uint8_t pieces[3]);
