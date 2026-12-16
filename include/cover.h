#ifndef JUICEBOX_COVER_H
#define JUICEBOX_COVER_H

/* Find a cached image or retrieve the artwork for a catalog or local path. */
typedef enum { COVER_NONE, COVER_ORIGINAL, COVER_ALBUM, COVER_COMMUNITY, COVER_FAMILY } CoverSource;
void cover_index_init(const char *path);
int cover_index_lookup(const char *path, char *url, unsigned size);
void cover_pack_init(const char *path);
int cover_has_bundled(const char *path);
CoverSource cover_read_bundled(const char *path, unsigned char **bytes, int *length);
CoverSource cover_find(const char *track_path, char *image_path, unsigned size);
int cover_art_url(const char *url);

#endif
