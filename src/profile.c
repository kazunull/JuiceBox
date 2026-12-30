#include "profile.h"
#include "log.h"
#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#ifdef _WIN32
#include <windows.h>
#include <direct.h>
#define mkdir(path, mode) _mkdir(path)
#else
#include <unistd.h>
#endif

static char file_path[320];
static char names[PROFILE_MAX][PROFILE_NAME_SIZE];
static ProfileList lists[PROFILE_LIST_MAX];
static ProfileTrack tracks[PROFILE_TRACK_MAX];
static uint32_t users, list_count, track_count, active;
static const char file_magic[] = "JBOXPRO1";
static int writable;

static int save(void)
{
    if (!writable) return 0;
    char temp[sizeof(file_path) + 4];
    snprintf(temp, sizeof(temp), "%s.tmp", file_path);
    FILE *f = fopen(temp, "wb");
    if (!f) {
        char dir[sizeof(file_path)];
        snprintf(dir, sizeof(dir), "%s", file_path);
        char *slash = strrchr(dir, '/');
        if (slash && slash != dir) { *slash = 0; mkdir(dir, 0777); }
        f = fopen(temp, "wb");
    }
    if (!f) {
        kz_log("[profile] open temporary save failed: %s errno=%d", temp, errno);
        return 0;
    }
    uint32_t header[] = {users, list_count, track_count, active};
    int ok = fwrite(file_magic, sizeof(file_magic), 1, f) == 1 &&
             fwrite(header, sizeof(header), 1, f) == 1 &&
             fwrite(names, sizeof(names[0]), users, f) == users &&
             fwrite(lists, sizeof(lists[0]), list_count, f) == list_count &&
             fwrite(tracks, sizeof(tracks[0]), track_count, f) == track_count;
#ifndef _WIN32
    if (ok && (fflush(f) || fsync(fileno(f)))) ok = 0;               /* erst auf die Platte, dann austauschen */
#endif
    if (fclose(f) != 0) ok = 0;
#ifdef _WIN32
    /* PC-Vorschau: Virenscanner halten die neue Datei manchmal kurz fest. */
    for (int i = 0; ok && i < 50; i++) {
        if (MoveFileExA(temp, file_path, MOVEFILE_REPLACE_EXISTING)) return 1;
        fprintf(stderr, "[profile] replace retry, error %lu\n", GetLastError());
        Sleep(10);
    }
#else
    if (ok && rename(temp, file_path) == 0) return 1;
#endif
    kz_log("[profile] write/replace failed: %s errno=%d", file_path, errno);
    remove(temp);
    return 0;
}

static int unreadable(const char *reason)
{
    kz_log("[profile] %s: %s", reason, file_path);
    return 0;
}

int profile_load(const char *file)
{
    users = list_count = track_count = active = 0;
    writable = 0;
    if (strlen(file) >= sizeof(file_path)) return 0;
    strcpy(file_path, file);
    FILE *f = fopen(file_path, "rb");
    if (!f) {
        struct stat there;
        if (!stat(file_path, &there)) return unreadable("cannot open");          /* da, aber gerade nicht lesbar: nie ueberschreiben */
        /* Noch keine Datei: neu anlegen. errno ist hier nicht verlaesslich. */
        kz_log("[profile] no profile file yet: %s errno=%d", file_path, errno);
        return writable = 1;
    }
    char magic[sizeof(file_magic)];
    uint32_t h[4];
    int ok = fread(magic, sizeof(magic), 1, f) == 1 && !memcmp(magic, file_magic, sizeof(magic)) &&
             fread(h, sizeof(h), 1, f) == 1 && h[0] <= PROFILE_MAX && h[1] <= PROFILE_LIST_MAX &&
             h[2] <= PROFILE_TRACK_MAX && h[3] <= h[0] &&
             fread(names, sizeof(names[0]), h[0], f) == h[0] &&
             fread(lists, sizeof(lists[0]), h[1], f) == h[1] &&
             fread(tracks, sizeof(tracks[0]), h[2], f) == h[2] &&
             fgetc(f) == EOF && !ferror(f);
    fclose(f);
    if (!ok) return unreadable("unreadable");

    for (unsigned i = 0; i < h[0]; i++)
        if (!names[i][0] || !memchr(names[i], 0, sizeof(names[i]))) return unreadable("bad name");
    for (unsigned i = 0; i < h[1]; i++)
        if (!lists[i].owner || lists[i].owner > h[0] ||
            !lists[i].name[0] || !memchr(lists[i].name, 0, sizeof(lists[i].name))) return unreadable("bad list");
    for (unsigned i = 0; i < h[2]; i++) {
        const ProfileTrack *t = &tracks[i];
        if (!t->owner || t->owner > h[0] || t->list > h[1] ||
            (t->list && lists[t->list - 1].owner != t->owner) ||
            !t->path[0] || !memchr(t->path, 0, sizeof(t->path)) ||
            strpbrk(t->path, "\r\n") || !memchr(t->title, 0, sizeof(t->title))) return unreadable("bad track");
    }
    users = h[0]; list_count = h[1]; track_count = h[2]; active = h[3];
    return writable = 1;
}

const char *profile_file(void) { return file_path; }
unsigned profile_active(void) { return active; }
unsigned profile_count(void) { return users; }
const char *profile_name(unsigned id) { return id && id <= users ? names[id - 1] : ""; }
unsigned profile_list_count(void) { return list_count; }
const ProfileList *profile_list(unsigned id) { return id && id <= list_count ? &lists[id - 1] : NULL; }
unsigned profile_track_count(void) { return track_count; }
const ProfileTrack *profile_track(unsigned i) { return i < track_count ? &tracks[i] : NULL; }

static int valid_name(const char *name)
{
    return name && strspn(name, " \t\r\n") < strlen(name) &&
           strlen(name) < PROFILE_NAME_SIZE && !strpbrk(name, "\t\r\n");
}

/* Names are local labels. Only accept characters from the on-screen keyboard. */
static int name_key(const char *name, char key[PROFILE_NAME_SIZE])
{
    if (!valid_name(name)) return 0;
    int n = 0;
    for (const char *p = name; *p; ++p) {
        char c = *p;
        if (c == ' ' || c == '-' || c == '_' || c == '.') continue;
        if (c >= 'A' && c <= 'Z') c += 'a'-'A';
        if (!(c >= 'a' && c <= 'z') && !(c >= '0' && c <= '9')) return 0;
        key[n++] = c;
    }
    key[n] = 0;
    return n > 0;
}

static int allowed_profile(const char *name, unsigned except)
{
    char key[PROFILE_NAME_SIZE], other[PROFILE_NAME_SIZE], role[PROFILE_NAME_SIZE];
    if (!name_key(name, key)) return 0;
    strcpy(role, key);
    for (char *p = role; *p; ++p) {
        if (*p == '0') *p = 'o';
        else if (*p == '1') *p = 'i';
        else if (*p == '4') *p = 'a';
        else if (*p == '3') *p = 'e';
        else if (*p == '5') *p = 's';
    }
    const char *roles[] = {"admin","root","moderator","system","support","staff","owner",
                            "superuser","official","entwickler","developer","kazunull","juicebox"};
    for (unsigned i = 0; i < sizeof(roles)/sizeof(*roles); ++i)
        if (!strncmp(role, roles[i], strlen(roles[i]))) return 0;
    if (!strcmp(role, "mod") || !strcmp(role, "dev") || !strcmp(role, "sysadmin")) return 0;
    for (unsigned i = 0; i < users; i++)
        if (i+1 != except && name_key(names[i], other) && !strcmp(key,other)) return 0;
    return 1;
}

int profile_rename(const char *name)
{
    if (!active || !allowed_profile(name, active)) return 0;
    char old[PROFILE_NAME_SIZE];
    strcpy(old, names[active-1]);
    strcpy(names[active-1], name);
    if (save()) return 1;
    strcpy(names[active-1], old);
    return 0;
}

int profile_create(const char *name)
{
    if (users == PROFILE_MAX || !allowed_profile(name, 0)) return 0;
    for (unsigned i = 0; i < users; i++)
        if (!strcmp(names[i], name)) return 0;
    unsigned previous = active;
    snprintf(names[users], sizeof(names[users]), "%s", name);
    active = ++users;
    if (save()) return 1;
    users--;
    active = previous;
    return 0;
}

int profile_switch(unsigned id)
{
    if (!id || id > users) return 0;
    unsigned previous = active;
    active = id;
    if (save()) return 1;
    active = previous;
    return 0;
}

int profile_create_list(const char *name)
{
    if (!active || list_count == PROFILE_LIST_MAX || !valid_name(name)) return 0;
    for (unsigned i = 0; i < list_count; i++)
        if (lists[i].owner == active && !strcmp(lists[i].name, name)) return 0;
    ProfileList *list = &lists[list_count++];
    snprintf(list->name, sizeof(list->name), "%s", name);
    list->owner = active;
    if (save()) return (int)list_count;
    list_count--;
    return 0;
}

int profile_remove_track(unsigned i)
{
    if (!active || i >= track_count || tracks[i].owner != active) return 0;
    ProfileTrack entry = tracks[i];
    track_count--;
    memmove(&tracks[i], &tracks[i + 1], (track_count - i) * sizeof(tracks[0]));
    if (save()) return 1;
    memmove(&tracks[i + 1], &tracks[i], (track_count - i) * sizeof(tracks[0]));
    tracks[i] = entry;
    track_count++;
    return 0;
}

/* 1 added, 2 removed, 3 already present, 0 failed. */
int profile_toggle_track(unsigned list, const ApiTrack *track, int toggle)
{
    if (!active || !track || !track->path[0] || strpbrk(track->path, "\r\n") ||
        list > list_count || (list && lists[list - 1].owner != active)) return 0;
    for (unsigned i = 0; i < track_count; i++) {
        if (tracks[i].owner == active && tracks[i].list == list && !strcmp(tracks[i].path, track->path))
            return toggle ? 2 * profile_remove_track(i) : 3;
    }
    if (track_count == PROFILE_TRACK_MAX) return 0;
    ProfileTrack *entry = &tracks[track_count++];
    entry->owner = active;
    entry->list = list;
    snprintf(entry->path, sizeof(entry->path), "%s", track->path);
    snprintf(entry->title, sizeof(entry->title), "%s", track->title);
    if (save()) return 1;
    track_count--;
    return 0;
}
