#pragma once
#include <stdint.h>
/* Ziehung fuer die Uebung ohne Server. Im Spiel um XP zieht spaeter der Server mit denselben Anteilen. */
static inline unsigned grid_random(unsigned *seed, unsigned n)
{
    *seed = *seed * 1664525u + 1013904223u;
    return (unsigned)(((uint64_t)*seed * n) >> 32);
}

static inline uint8_t grid_draw_piece(unsigned *seed)
{
    static const uint8_t shape[] = {4, 6, 9, 8, 5, 9, 4, 9, 5, 9, 9, 9, 7, 7}, color[] = {60, 25, 11, 4};   /* je 100 */
    int s = 0, c = 0, at = (int)grid_random(seed, 100);
    while (at >= shape[s]) at -= shape[s++];
    at = (int)grid_random(seed, 100);
    while (at >= color[c]) at -= color[c++];
    return (uint8_t)(s*4+c);
}
