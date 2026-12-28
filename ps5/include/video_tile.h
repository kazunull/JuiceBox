#ifndef JB_VIDEO_TILE_H
#define JB_VIDEO_TILE_H
/* Kachel-Layout des PS5-Bildspeichers. Formel aus dem PS5-Port von SDL2
 * (SDL_ps5tilemap.c, Copyright (C) 1997-2026 Sam Lantinga und Mitwirkende, zlib-Lizenz);
 * hier veraendert: immer volles Bild, Rot/Blau-Tausch beim Kopieren. */
#include <stddef.h>
#include <stdint.h>
#include <immintrin.h>

enum { TILE_W = 512, TILE_H = 128, TILE_PIXELS = TILE_W * TILE_H };

static uint32_t tile_offset(uint32_t x, uint32_t y)
{
    return (x & 1) | (x >> 1 & 1) << 1 | (y & 1) << 2 | (y >> 1 & 1) << 3 | (y >> 2 & 1) << 4 | (x >> 2 & 1) << 5 |
           ((x >> 3 ^ y >> 3) & 1) << 6 | ((x >> 4 ^ y >> 4) & 1) << 7 | ((x >> 6 ^ y >> 5) & 1) << 8 |
           ((x >> 5 ^ y >> 6) & 1) << 9 | (y >> 3 & 1) << 10 | (x >> 4 & 1) << 11 | (y >> 6 & 1) << 12 |
           (x >> 6 & 1) << 13 | (x >> 7 & 1) << 14 | (x >> 8 & 1) << 15;
}

static size_t tile_buffer_pixels(uint32_t width, uint32_t height)
{
    return (size_t)((height - 1) / TILE_H) * TILE_H * width + ((width - 1) / TILE_W + 1) * TILE_PIXELS;
}

/* width durch 4, height durch 8 teilbar; tiled 16-Byte-ausgerichtet. */
__attribute__((target("ssse3")))
static void tile_frame(const uint32_t *argb, uint32_t *tiled, uint32_t width, uint32_t height)
{
    const __m128i swap = _mm_setr_epi8(2,1,0,3, 6,5,4,7, 10,9,8,11, 14,13,12,15);
    for (uint32_t y = 0; y < height; y += 8) {
        uint32_t *band = tiled + (size_t)(y / TILE_H) * TILE_H * width;
        uint32_t row = tile_offset(0, y % TILE_H);
        for (uint32_t x = 0; x < width; x += 4) {
            const uint32_t *src = argb + (size_t)y * width + x;
            uint32_t *dst = band + (x / TILE_W) * TILE_PIXELS + (tile_offset(x % TILE_W, 0) ^ row);
            for (int k = 0; k < 8; k++, src += width, dst += 4)
                _mm_stream_si128((__m128i *)dst, _mm_shuffle_epi8(_mm_loadu_si128((const __m128i *)src), swap));
        }
    }
    _mm_sfence();
}
#endif
