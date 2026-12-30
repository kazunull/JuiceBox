#ifndef JUICEBOX_PROFILE_H
#define JUICEBOX_PROFILE_H

#include "api.h"

enum { PROFILE_MAX = 8, PROFILE_LIST_MAX = 64, PROFILE_TRACK_MAX = 1024, PROFILE_NAME_SIZE = 80 };

typedef struct {
    char name[PROFILE_NAME_SIZE];
    unsigned owner;
} ProfileList;

typedef struct {
    char path[sizeof(((ApiTrack *)0)->path)];
    char title[sizeof(((ApiTrack *)0)->title)];
    unsigned owner;
    unsigned list;
} ProfileTrack;

/* List 0 is Favorites. Other IDs are the physical playlist index + 1. */
int profile_load(const char *file);
const char *profile_file(void);
unsigned profile_active(void);
unsigned profile_count(void);
const char *profile_name(unsigned id);
int profile_rename(const char *name);
int profile_create(const char *name);
int profile_switch(unsigned id);
unsigned profile_list_count(void);
const ProfileList *profile_list(unsigned id);
int profile_create_list(const char *name);
unsigned profile_track_count(void);
const ProfileTrack *profile_track(unsigned index);
int profile_toggle_track(unsigned list, const ApiTrack *track, int toggle);
int profile_remove_track(unsigned index);

#endif
