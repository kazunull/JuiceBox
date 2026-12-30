#include <stdint.h>
#include <string.h>
#include <wchar.h>
#include <orbis/ImeDialog.h>
#include <orbis/Sysmodule.h>
#include "text_input.h"

static int user_id, loaded, active;
static wchar_t buffer[512];

/* The console keyboard supports Unicode. Preserve UTF-8 catalogue paths. */
static void to_wide(const unsigned char *src, wchar_t *dst, size_t size)
{
    size_t n = 0;
    while (*src && n + 1 < size) {
        unsigned cp = *src++;
        if (cp >= 0xC0) {
            int count = cp >= 0xF0 ? 3 : (cp >= 0xE0 ? 2 : 1);
            cp &= 0x7Fu >> (count + 1);
            while (count-- && (*src & 0xC0u) == 0x80u) cp = (cp << 6) | (*src++ & 0x3Fu);
        }
        if (sizeof(wchar_t) == 2 && cp >= 0x10000) {
            if (n + 2 >= size) break;
            dst[n++] = (wchar_t)(0xD800 + ((cp - 0x10000) >> 10));
            cp = 0xDC00 + ((cp - 0x10000) & 0x3FF);
        }
        dst[n++] = (wchar_t)cp;
    }
    dst[n] = 0;
}

static void from_wide(const wchar_t *src, char *dst, size_t size)
{
    size_t n = 0;
    while (*src) {
        unsigned cp = (unsigned)*src++;
        if (cp >= 0xD800 && cp <= 0xDBFF && *src >= 0xDC00 && *src <= 0xDFFF)
            cp = 0x10000 + ((cp - 0xD800) << 10) + ((unsigned)*src++ - 0xDC00);
        unsigned char bytes[4];
        int count;
        if (cp < 0x80) { bytes[0] = (unsigned char)cp; count = 1; }
        else {
            count = cp < 0x800 ? 2 : (cp < 0x10000 ? 3 : 4);
            for (int i = count - 1; i > 0; i--) {
                bytes[i] = 0x80 | (cp & 0x3F);
                cp >>= 6;
            }
            bytes[0] = (0xFFu << (8 - count)) | cp;
        }
        if (n + (size_t)count >= size) break;
        memcpy(dst + n, bytes, (size_t)count);
        n += (size_t)count;
    }
    dst[n] = '\0';
}


int text_input_init(int user) { user_id = user; return 0; }
int text_input_active(void) { return active; }

int text_input_open(const char *initial)
{
    if (active) return 0;
    if (!loaded) loaded = sceSysmoduleLoadModule(ORBIS_SYSMODULE_IME_DIALOG) >= 0;
    if (!loaded) return 0;
    size_t slots = sizeof(buffer) / sizeof(buffer[0]);
    to_wide((const unsigned char *)initial, buffer, slots);
    OrbisImeDialogSetting settings = {0};
    settings.userId = (unsigned)user_id;
    settings.inputTextBuffer = buffer;
    settings.maxTextLength = slots - 1;
    /* Ohne Ankerpunkt sass die Tastatur halb ausserhalb oben links. */
    settings.posx = 960;
    settings.posy = 540;
    settings.horizontalAlignment = ORBIS_H_CENTER;
    settings.verticalAlignment = ORBIS_V_CENTER;
    static const wchar_t title[] = { 'J','u','i','c','e','B','o','x',0 };
    settings.title = title;
    active = sceImeDialogInit(&settings, NULL) >= 0;
    return active;
}

int text_input_poll(char *text, size_t size)
{
    if (!active) return -1;
    if (sceImeDialogGetStatus() != ORBIS_DIALOG_STATUS_STOPPED) return 0;
    OrbisDialogResult result = {0};
    int accepted = sceImeDialogGetResult(&result) >= 0 && result.endstatus == ORBIS_DIALOG_OK;
    if (accepted) from_wide(buffer, text, size);
    text_input_close();
    return accepted ? 1 : -1;
}

void text_input_close(void)
{
    if (active) sceImeDialogTerm();
    active = 0;
}
