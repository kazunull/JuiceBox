#ifndef JUICEBOX_VAULT_H
#define JUICEBOX_VAULT_H

#include <stddef.h>
#include "api.h"
void vault_audio_map(const ApiTrack *tracks, int n);

#include "catalog.h"

int vault_init(const char *path);
void vault_refresh_start(void);
int vault_refresh_poll(void);
void vault_refresh_shutdown(void);
int vault_make_page(int category, int rail_page, const VaultSong **out, int *historic, int *total);
int vault_cover_page(int category, int offset, const VaultSong **out, int capacity, int *total);
const VaultSong *vault_song_by_id(const char *id);
const char *vault_historic_date(const VaultSong *song);
int vault_get(const char *url, char **out, size_t *length, size_t limit);
void vault_cache_init(void);

#endif
