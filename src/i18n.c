/*
 * i18n.c - Deutsch/Englisch (siehe i18n.h).
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include <orbis/SystemService.h>

#include "i18n.h"
#include "engine.h"
#include "log.h"

#define I18N_DE(id, de, en) de,
#define I18N_EN(id, de, en) en,
static const char *const k_de[S_COUNT] = { I18N_LIST(I18N_DE) };
static const char *const k_en[S_COUNT] = { I18N_LIST(I18N_EN) };
#undef I18N_DE
#undef I18N_EN

static Lang s_lang = LANG_DE;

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
        while (fgets(line, sizeof(line), f)) {
            if (!strncmp(line, "lang=en", 7)) { s_lang = LANG_EN; fclose(f); return; }
            if (!strncmp(line, "lang=de", 7)) { s_lang = LANG_DE; fclose(f); return; }
        }
        fclose(f);
    }

    /* Keine Einstellung gespeichert: Systemsprache der PS4 */
    int sys = -1;
    if (sceSystemServiceParamGetInt(ORBIS_SYSTEM_SERVICE_PARAM_ID_LANG, &sys) == 0)
        s_lang = (sys == ORBIS_SYSTEM_PARAM_LANG_GERMAN) ? LANG_DE : LANG_EN;
    kz_log("[i18n] Systemsprache %d -> %s", sys, s_lang == LANG_DE ? "de" : "en");
}

Lang i18n_lang(void) { return s_lang; }

void i18n_set(Lang lang)
{
    char path[160];
    s_lang = (lang == LANG_EN) ? LANG_EN : LANG_DE;
    settings_path(path, sizeof(path));
    FILE *f = fopen(path, "wb");
    if (f) {
        fprintf(f, "lang=%s\n", s_lang == LANG_EN ? "en" : "de");
        fclose(f);
        kz_make_public(path, 0);
    }
}

const char *T(StrId id)
{
    if ((int)id < 0 || id >= S_COUNT) return "";
    return (s_lang == LANG_EN ? k_en : k_de)[id];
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
