/* Bildausgabe der PS5: zwei gekachelte ABGR-Puffer, Flip mit VSync. Ablauf wie im PS5-Port von SDL2. */
#include <string.h>
#include <ps5.h>
#include "video.h"
#include "video_tile.h"
#include "log.h"

enum { VIDEO_MEMORY = 0x4000000, VIDEO_ALIGN = 0x20000 };
static int         s_handle = -1, s_current;
static void       *s_queue, *s_memory;
static intptr_t    s_physical;
static int         s_allocated, s_pending;
static VideoBuffer s_buffers[2];
static int64_t     s_flip;

static int fail(const char *step, int rc)
{
    kz_log("[video] %s rc=0x%08X", step, (unsigned)rc);
    video_close();
    return -1;
}

int video_open(void)
{
    VideoAttribute attribute = {{0}};
    int rc;
    _Static_assert(VIDEO_W % 4 == 0 && VIDEO_H % 8 == 0, "Kachelraster");
    if (tile_buffer_pixels(VIDEO_W, VIDEO_H) * 4 > VIDEO_MEMORY / 2) return fail("Puffer zu klein", 0);

    sceSystemServiceHideSplashScreen();
    if ((s_handle = sceVideoOutOpen(USER_SYSTEM, 0, 0, NULL)) < 0) return fail("Open", s_handle);
    if ((rc = sceKernelAllocateMainDirectMemory(VIDEO_MEMORY, VIDEO_ALIGN, 3, &s_physical))) return fail("Speicher", rc);
    s_allocated = 1;
    if ((rc = sceKernelMapDirectMemory(&s_memory, VIDEO_MEMORY, 0x33, 0, s_physical, VIDEO_ALIGN))) return fail("Map", rc);
    memset(s_memory, 0, VIDEO_MEMORY);
    memset(s_buffers, 0, sizeof(s_buffers));
    s_buffers[0].data = s_memory;
    s_buffers[1].data = (char *)s_memory + VIDEO_MEMORY / 2;

    if ((rc = sceKernelCreateEqueue(&s_queue, "juicebox flip"))) { s_queue = NULL; return fail("Equeue", rc); }
    if ((rc = sceVideoOutAddFlipEvent(s_queue, s_handle, NULL))) return fail("FlipEvent", rc);
    if ((rc = sceVideoOutSetFlipRate(s_handle, 0))) return fail("FlipRate", rc);
    sceVideoOutSetBufferAttribute2(&attribute, VIDEO_FORMAT_ABGR8888, 0, VIDEO_W, VIDEO_H, 0, 0, 0);
    if ((rc = sceVideoOutRegisterBuffers2(s_handle, 0, 0, s_buffers, 2, &attribute, 0, NULL))) return fail("RegisterBuffers2", rc);
    kz_log("[video] bereit %dx%d", VIDEO_W, VIDEO_H);
    return 0;
}

/* Wartet auf den eingereichten Flip. Solange er aussteht, wird kein Puffer beschrieben.
 * Geht nur die Meldung verloren, sagt IsFlipPending trotzdem, dass das Bild steht. */
static int wait_flip(void)
{
    struct kevent event;
    int got = 0;
    uint32_t timeout = 100000;          /* nie endlos blockieren */
    int rc = sceKernelWaitEqueue(s_queue, &event, 1, &got, &timeout);
    int event_seen = !rc && got == 1;
    if (event_seen || sceVideoOutIsFlipPending(s_handle) == 0) {
        if (!event_seen) {              /* verspaetete Meldung wegwerfen, sie gilt nicht dem naechsten Bild */
            timeout = 0;
            sceKernelWaitEqueue(s_queue, &event, 1, &got, &timeout);
        }
        s_pending = 0;
        s_flip++;
        s_current ^= 1;
        return 0;
    }
    sceKernelUsleep(16000);             /* auch bei sofortigem Fehler bremsen */
    return rc ? rc : -1;
}

void video_present(const uint32_t *argb)
{
    static int reported;
    if (s_handle < 0) return;
    int rc = s_pending ? wait_flip() : 0;
    if (!s_pending) {
        tile_frame(argb, s_buffers[s_current].data, VIDEO_W, VIDEO_H);
        rc = sceVideoOutSubmitFlip(s_handle, s_current, 1, s_flip);
        if (!rc) { s_pending = 1; rc = wait_flip(); }
        else sceKernelUsleep(16000);    /* ohne Flip kein VSync: Schleife trotzdem bremsen */
    }
    if (rc && reported < 20) { reported++; kz_log("[video] Flip rc=0x%08X", (unsigned)rc); }
    if (s_flip == 1 && !rc) kz_log("[video] erstes Bild angezeigt");
}

void video_close(void)
{
    if (s_queue && s_handle >= 0) sceVideoOutDeleteFlipEvent(s_queue, s_handle);
    if (s_handle >= 0) sceVideoOutClose(s_handle);
    if (s_queue) sceKernelDeleteEqueue(s_queue);
    if (s_allocated) sceKernelReleaseDirectMemory(s_physical, VIDEO_MEMORY);
    s_handle = -1; s_queue = s_memory = NULL; s_allocated = s_pending = 0;
}
