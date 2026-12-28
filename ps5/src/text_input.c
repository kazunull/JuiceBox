#include <stdint.h>
#include <string.h>
#include <wchar.h>
#include <ps5.h>
#include "text_input.h"
#include "log.h"

static int user_id, active, ready;
static uint64_t opened;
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


/* Eigene Funktion: Der Compiler darf die Adressen nicht schon vor dem Laden des Moduls lesen. */
static __attribute__((noinline)) int unbound(void)
{
    /* Einzeln zuweisen: Aus einer Liste macht der Compiler eine eigene Adresstabelle statt der Plaetze, die die Aufrufe nutzen. */
    void *volatile f;
    int count = 0;
    f = (void *)sceImeDialogInit;      count += !f;
    f = (void *)sceImeDialogGetStatus; count += !f;
    f = (void *)sceImeDialogGetResult; count += !f;
    f = (void *)sceImeDialogTerm;      count += !f;
    return count;
}

int text_input_init(int user)
{
    user_id = user;
    int common = sceCommonDialogInitialize();       /* ohne sie stuerzt der Dialog ab; 0x80B80002 = schon bereit */
    int module = sceSysmoduleLoadModule(SYSMODULE_IME_DIALOG);
    int missing = unbound();
    ready = !missing && (common >= 0 || (unsigned)common == 0x80B80002u);
    kz_log("[ime] common=0x%08X modul=0x%08X fehlend=%d", (unsigned)common, (unsigned)module, missing);
    return missing;
}
int text_input_active(void) { return active; }

int text_input_open(const char *initial)
{
    if (active || !ready) return 0;
    size_t slots = sizeof(buffer) / sizeof(buffer[0]);
    to_wide((const unsigned char *)initial, buffer, slots);
    ImeDialogParam settings = {0};
    settings.user = user_id;
    settings.text = buffer;
    settings.max_length = slots - 1;
    /* Ohne Ankerpunkt sass die Tastatur halb ausserhalb oben links. */
    settings.x = 960;
    settings.y = 540;
    settings.halign = IME_ALIGN_CENTER;
    settings.valign = IME_ALIGN_CENTER;
    static const wchar_t title[] = { 'J','u','i','c','e','B','o','x',0 };
    settings.title = title;
    int rc = sceImeDialogInit(&settings, NULL);
    if (rc < 0) kz_log("[ime] init rc=0x%08X", (unsigned)rc);
    active = rc >= 0;
    opened = sceKernelGetProcessTime();
    return active;
}

int text_input_poll(char *text, size_t size)
{
    if (!active) return -1;
    int status = sceImeDialogGetStatus();
    if (status == IME_DIALOG_RUNNING || (status == 0 && sceKernelGetProcessTime() - opened < 3000000)) return 0;
    if (status != IME_DIALOG_FINISHED) { kz_log("[ime] status=0x%08X", (unsigned)status); text_input_close(); return -1; }
    ImeDialogResult result = {0};
    int accepted = sceImeDialogGetResult(&result) >= 0 && result.outcome == IME_DIALOG_OK;
    if (accepted) from_wide(buffer, text, size);
    text_input_close();
    return accepted ? 1 : -1;
}

void text_input_close(void)
{
    if (active) sceImeDialogTerm();
    active = 0;
}
