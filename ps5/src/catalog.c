#include <ctype.h>
#include <stdio.h>
#include <string.h>
#include "catalog.h"
#include "json_scan.h"

static void copy_field(const char *obj, const char *end, const char *key, char *out, size_t size)
{
    const char *value = js_field(obj, end, key);
    if (value) js_string(value, end, out, size);
}

static int contains_word(const char *label, const char *word)
{
    size_t n = strlen(word);
    for (; *label; label++) {
        size_t i = 0;
        while (i < n && label[i] && tolower((unsigned char)label[i]) == word[i]) i++;
        if (i == n) return 1;
    }
    return 0;
}

static unsigned categories_for(const char *status, const char *label)
{
    unsigned result = 1u << VAULT_ALL;
    if (!strcmp(status, "released")) result |= 1u << VAULT_RELEASED;
    if (!strcmp(status, "leaked") || !strcmp(status, "unsurfaced")) result |= 1u << VAULT_UNRELEASED;
    if (!strcmp(status, "session")) result |= 1u << VAULT_SESSIONS;
    if (!strcmp(status, "misc")) result |= 1u << VAULT_MISC;
    if (contains_word(label, "stem")) result |= 1u << VAULT_STEMS;
    if (contains_word(label, "remaster")) result |= 1u << VAULT_REMASTERS;
    return result;
}

static void read_date(const char *dates, const char *end, const char *key, char *out)
{
    const char *part = js_field(dates, end, key);
    if (part) copy_field(part, end, "date", out, 11);
}

int catalog_date_order(const void *a, const void *b)
{
    const VaultSong *first = a, *second = b;
    int newer = strcmp(second->updated[0] ? second->updated : second->date,
                       first->updated[0] ? first->updated : first->date);
    return newer ? newer : strcmp(first->id, second->id);
}

int catalog_parse(const char *p, const char *end, VaultSong *list, int count, int capacity)
{
    if (!p || !end || !list || count < 0 || count > capacity) return -1;
    p = js_list_first(p, end);
    while (p && *p != ']') {
        if (*p != '{' || count == capacity) return -1;
        const char *next = js_skip_value(p, end);
        if (!next) return -1;
        VaultSong *song = &list[count];
        char status[32] = "", label[128] = "", surfaced[11] = "";
        memset(song, 0, sizeof(*song));
        copy_field(p, next, "id", song->id, sizeof(song->id));
        copy_field(p, next, "title", song->title, sizeof(song->title));
        copy_field(p, next, "era", song->era, sizeof(song->era));
        const char *duration = js_field(p, next, "duration");
        if (duration) copy_field(duration, next, "text", song->duration, sizeof(song->duration));
        copy_field(p, next, "status", status, sizeof(status));
        copy_field(p, next, "versionLabel", label, sizeof(label));
        song->categories = categories_for(status, label);
        const char *remaster = js_field(p, next, "remaster");
        if ((remaster && next - remaster >= 4 && !strncmp(remaster, "true", 4)) ||
            contains_word(song->title, " remaster"))
            song->categories |= 1u << VAULT_REMASTERS;
        if (contains_word(song->title, "(stem)") || contains_word(song->title, "[stem]"))
            song->categories |= 1u << VAULT_STEMS;
        const char *dates = js_field(p, next, "dates");
        if (dates) {
            read_date(dates, next, "surfaced", surfaced);
            read_date(dates, next, "released", song->released);
            read_date(dates, next, "recorded", song->recorded);
            read_date(dates, next, "previewed", song->previewed);
        }
        snprintf(song->date, sizeof(song->date), "%s",
                 strcmp(surfaced, song->released) > 0 ? surfaced : song->released);
        if (song->id[0] && song->title[0]) {
            snprintf(song->cover_key, sizeof(song->cover_key), "@id:%s", song->id);
            count++;
        }
        p = js_ws(next, end);
        if (p >= end) return -1;
        if (*p == ']') break;
        if (*p != ',') return -1;
        p = js_ws(p + 1, end);
        if (p >= end || *p != '{') return -1;
    }
    return p ? count : -1;
}
