#pragma once

enum { VAULT_ALL, VAULT_UNRELEASED, VAULT_STEMS, VAULT_SESSIONS, VAULT_RELEASED,
       VAULT_REMASTERS, VAULT_MISC, VAULT_CATEGORIES };
enum { VAULT_RECENT = 6, VAULT_RAIL = 7, VAULT_RAIL_END = VAULT_RECENT + VAULT_RAIL,
       VAULT_VISIBLE = VAULT_RAIL_END + 3 };

typedef struct {
    char id[120], title[192], era[32], date[11], recorded[11], released[11], previewed[11], updated[11];
    char cover_key[125], duration[24];
    unsigned categories;
} VaultSong;

/* Append one array to a staging buffer. Discard the buffer on error. */
int catalog_parse(const char *p, const char *end, VaultSong *list, int count, int capacity);
int catalog_date_order(const void *a, const void *b);
