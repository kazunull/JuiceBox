/* clang -O2 -Iinclude tests/tile_host.c -o build/tile_host.exe */
#include <assert.h>
#include <malloc.h>
#include <stdio.h>
#include <string.h>
#include "video_tile.h"
int main(void)
{
    enum { W = 1920, H = 1080, HALF = 0x4000000 / 2 / 4 };
    assert(tile_buffer_pixels(W, H) <= HALF);
    uint32_t *in = _aligned_malloc(W * H * 4, 32), *out = _aligned_malloc((size_t)HALF * 4, 32);
    for (uint32_t i = 0; i < W * H; i++) in[i] = i;             /* jedes Pixel eindeutig */
    memset(out, 0xFF, (size_t)HALF * 4);
    tile_frame(in, out, W, H);
    size_t written = 0;
    for (size_t i = 0; i < HALF; i++) written += out[i] != 0xFFFFFFFFu;
    assert(written == W * H);                                   /* nichts doppelt, nichts verloren */
    for (uint32_t y = 0; y < H; y++) for (uint32_t x = 0; x < W; x++) {
        uint32_t v = y * W + x, want = (v & 0xFF00FF00u) | (v >> 16 & 255) | (v & 255) << 16;
        size_t at = (size_t)(x / TILE_W) * TILE_PIXELS + (size_t)(y / TILE_H) * TILE_H * W +
                    (tile_offset(x % TILE_W, 0) ^ tile_offset(0, y % TILE_H));
        assert(out[at] == want);
    }
    puts("tile_host: OK");
    return 0;
}
