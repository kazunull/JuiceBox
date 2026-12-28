#ifndef JUICEBOX_GALLERY_H
#define JUICEBOX_GALLERY_H

#define GALLERY_PAGE_SIZE 10
#define GALLERY_HOME_SIZE 5

typedef struct {
    char title[224];
    char credit[144];
    char url[384];
    char song_id[128];
    int official;
} GalleryCover;

typedef enum { GALLERY_ALL, GALLERY_COMMUNITY, GALLERY_OFFICIAL } GalleryFilter;

void gallery_start(void);
void gallery_enter(void);
void gallery_poll(void);
void gallery_shutdown(void);
void gallery_rescan(void);
void gallery_page(int direction);
void gallery_set_filter(int direction);
const GalleryCover *gallery_home_entries(int *count);
const GalleryCover *gallery_entries(int *count);
int gallery_page_offset(void);
int gallery_total(void);
GalleryFilter gallery_filter(void);
/* 1 while loading, 0 when ready, negative on failure. */
int gallery_status(int home);
unsigned gallery_revision(void);

#endif
