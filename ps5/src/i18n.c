/*
 * i18n.c - Deutsch/Englisch (siehe i18n.h).
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include <ps5.h>

#include "i18n.h"
#include "engine.h"
#include "log.h"

#define I18N_DE(id, de, en) de,
#define I18N_EN(id, de, en) en,
static const char *const k_de[S_COUNT] = { I18N_LIST(I18N_DE) };
static const char *const k_en[S_COUNT] = { I18N_LIST(I18N_EN) };
#undef I18N_DE
#undef I18N_EN

/* Englisch, Franzoesisch, Spanisch, Russisch. Sortiert nach dem englischen Text (tools/i18n_check.py prueft das). */
static const char *const k_more[][4] = {
#include "i18n_table.inc"
};

static const char *const k_codes[LANG_COUNT] = {"de", "en", "fr", "es", "ru"};
static Lang s_lang = LANG_DE;

static const char *more(const char *en)
{
    int lo = 0, hi = (int)(sizeof(k_more)/sizeof(*k_more));
    while (lo < hi) {
        const int mid = (lo+hi)/2, c = strcmp(en, k_more[mid][0]);
        if (!c) return k_more[mid][s_lang-LANG_EN];
        if (c < 0) hi = mid; else lo = mid+1;
    }
    return en;
}

const char *i18n_pick(const char *de, const char *en) { return s_lang == LANG_DE ? de : s_lang == LANG_EN ? en : more(en); }

const char *i18n_name(Lang lang)
{
    static const char *const names[LANG_COUNT] = {"Deutsch", "English", "Français", "Español", "Русский"};
    return names[lang];
}

static void settings_path(char *out, size_t size)
{
    snprintf(out, size, "%s/settings.txt", KZ_DIR);
}

void i18n_init(void)
{
    char path[160], line[64];
    settings_path(path, sizeof(path));

    FILE *f = fopen(path, "rb");
    if (f) {
        while (fgets(line, sizeof(line), f))
            for (int i = 0; i < LANG_COUNT; i++)
                if (!strncmp(line, "lang=", 5) && !strncmp(line+5, k_codes[i], 2)) { s_lang = (Lang)i; fclose(f); return; }
        fclose(f);
    }

    /* Keine Einstellung gespeichert: Systemsprache der PS5 */
    int sys = -1;
    if (sceSystemServiceParamGetInt(SYSTEM_PARAM_LANG, &sys) == 0)
        s_lang = sys == SYSTEM_LANG_GERMAN ? LANG_DE : sys == 2 || sys == 22 ? LANG_FR : sys == 3 || sys == 20 ? LANG_ES : sys == 8 ? LANG_RU : LANG_EN;
    kz_log("[i18n] Systemsprache %d -> %s", sys, k_codes[s_lang]);
}

Lang i18n_lang(void) { return s_lang; }

void i18n_set(Lang lang)
{
    char path[160];
    s_lang = lang >= 0 && lang < LANG_COUNT ? lang : LANG_DE;
    settings_path(path, sizeof(path));
    FILE *f = fopen(path, "wb");
    if (f) {
        fprintf(f, "lang=%s\n", k_codes[s_lang]);
        fclose(f);
        kz_make_public(path, 0);
    }
}

const char *T(StrId id)
{
    if ((int)id < 0 || id >= S_COUNT) return "";
    return i18n_pick(k_de[id], k_en[id]);
}

const char *i18n_status(const char *code, char *buf, int size)
{
    int n = 0;
    if (!code || code[0] != '@') {
        snprintf(buf, (size_t)size, "%s", code ? code : "");
        return buf;
    }
    if      (!strcmp(code, "@connecting"))           snprintf(buf, (size_t)size, "%s", T(S_P_CONNECTING));
    else if (sscanf(code, "@http %d", &n) == 1)      snprintf(buf, (size_t)size, T(S_P_HTTP), n);
    else if (sscanf(code, "@conn %d", &n) == 1)      snprintf(buf, (size_t)size, T(S_P_CONN), n);
    else if (!strcmp(code, "@wav"))                  snprintf(buf, (size_t)size, "%s", T(S_P_WAV));
    else if (!strcmp(code, "@failed"))               snprintf(buf, (size_t)size, "%s", T(S_P_FAILED));
    else if (!strcmp(code, "@noaudio"))              snprintf(buf, (size_t)size, "%s", T(S_P_NOAUDIO));
    else                                             snprintf(buf, (size_t)size, "%s", code + 1);
    return buf;
}

const char *i18n_phase(const char *phase)
{
    if (!phase || !phase[0])          return T(S_PH_NONE);
    if (!strcmp(phase, "start"))      return T(S_PH_START);
    if (!strcmp(phase, "netz"))       return T(S_PH_NET);
    if (!strcmp(phase, "bereit"))     return T(S_PH_READY);
    return phase;
}
