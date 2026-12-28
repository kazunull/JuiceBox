#pragma once
#include <stdint.h>
#include <string.h>

/* AudioOut requires a full stereo block even when the clip ends mid-block. */
static inline unsigned clip_trim(int16_t *pcm, unsigned frames, uint64_t sent, unsigned limit)
{
    if (!limit || sent + frames <= limit) return frames;
    unsigned valid = sent < limit ? limit - sent : 0;
    memset(pcm + 2 * valid, 0, (frames - valid) * 2 * sizeof(*pcm));
    return valid;
}
