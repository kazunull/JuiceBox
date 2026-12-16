#ifndef JUICEBOX_LOCAL_AUDIO_H
#define JUICEBOX_LOCAL_AUDIO_H
#include "api.h"

#ifndef KZ_MUSIC_DIR
#define KZ_MUSIC_DIR "/data/music"
#endif

void download_init(void);
const char *download_target_dir(void);
/* Scans local MP3 and WAV files. The caller owns the returned array. */
int download_list_saved(ApiTrack **tracks);
const char *download_relative_path(const char *path);

#endif
