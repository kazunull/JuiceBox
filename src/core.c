/*
 * core.c - CustomMusicCore-Anmeldung ("customcore") beim SceMusicCoreServer.
 * Nach dem Credential-Patch (patch_creds) verbindet sich die App per IPMI mit dem
 * Audio-Server, der daraufhin unseren Companion (eboot2.bin) als customcore startet.
 */
#include <stdio.h>
#include <orbis/Sysmodule.h>
#include "log.h"
#include "core.h"

typedef void (*core_event_fn)(const char *, const char *, const char *);
int sceMusicCoreServerRegistEventCallback(const char *, core_event_fn, uint32_t, uint64_t, const char *);
int sceMusicCoreServerTriggerEvent(const char *, const char *);
int sceMusicCoreServerTriggerEventSync(const char *, const char *);
int sceMusicCoreServerCheckCoreStatus(const char *);

static void on_core_event(const char *type, const char *name, const char *payload)
{
    kz_log("[core] event type=%.96s name=%.96s payload=%d",
           type ? type : "?", name ? name : "?", payload != NULL);
}

int core_bg_enabled(void)
{
    FILE *f = fopen("/data/kazumusic_cred_patch.txt", "rb");
    if (f) { fclose(f); return 1; }
    return 0;
}

void core_bg_set(int enable)
{
    if (enable) {
        FILE *f = fopen("/data/kazumusic_cred_patch.txt", "wb");
        if (f) { fclose(f); kz_log("[core] Hintergrundwiedergabe aktiviert (Flag-Datei angelegt)"); }
        else kz_log("[core] Flag-Datei konnte nicht angelegt werden");
    } else {
        remove("/data/kazumusic_cred_patch.txt");
        kz_log("[core] Hintergrundwiedergabe deaktiviert (Flag-Datei entfernt)");
    }
}

void core_register_customcore(void)
{
    int rc = sceSysmoduleLoadModule(0xf8);   /* libSceCustomMusicService */
    kz_log("[core] loadmodule 0xF8 rc=0x%08X", (unsigned)rc);

    rc = sceMusicCoreServerRegistEventCallback("customcore", on_core_event, 700, 0x20000, "KazuMusic");
    kz_log("[core] regist rc=0x%08X", (unsigned)rc);
    if (rc < 0) return;

    int st = sceMusicCoreServerCheckCoreStatus("customcore");
    int pg = sceMusicCoreServerTriggerEventSync("Internal", "{\"cmd\":0}");
    kz_log("[core] status 0x%08X ping 0x%08X", (unsigned)st, (unsigned)pg);

    /* WICHTIG: "start" IMMER ausloesen (auch bei 0x80FD0009) — genau das bewirkt im bgtest,
       dass der Core sich verbindet (Status geht danach auf 0x00000000). */
    rc = sceMusicCoreServerTriggerEvent("start", "{}");
    kz_log("[core] start rc=0x%08X", (unsigned)rc);
}
