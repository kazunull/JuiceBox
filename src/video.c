/* Bildausgabe der PS4: zwei lineare Puffer, Flip mit VSync. Ablauf unveraendert aus ui.c bis 1.04. */
#include <string.h>
#include <orbis/libkernel.h>
#include <orbis/Sysmodule.h>
#include <orbis/SystemService.h>
#include <orbis/VideoOut.h>
#include "video.h"
#include "log.h"

#define FB_COUNT          2
#define FB_ALIGN          0x200000
#define FB_SIZE           ((size_t)VIDEO_W * VIDEO_H * 4)
#define FB_SIZE_ALIGNED   ((FB_SIZE + FB_ALIGN - 1) / FB_ALIGN * FB_ALIGN)
#define VIDEO_PIXEL_FMT   0x80000000u       /* A8R8G8B8_SRGB */

static int                s_video = -1;
static OrbisKernelEqueue  s_flip_queue;
static void              *s_vmem;
static off_t              s_vmem_off;
static size_t             s_vmem_size;
static uint32_t          *s_fb[FB_COUNT];
static int                s_fb_cur;
static int64_t            s_flip_arg;
static OrbisVideoOutBufferAttribute s_attr;

int video_open(void)
{
    int rc;
    sceSysmoduleLoadModuleInternal(ORBIS_SYSMODULE_INTERNAL_SYSTEM_SERVICE);
    s_video = sceVideoOutOpen(ORBIS_VIDEO_USER_MAIN, ORBIS_VIDEO_OUT_BUS_MAIN, 0, NULL);
    if (s_video < 0) { kz_log("[video] sceVideoOutOpen 0x%08X", s_video); return -1; }

    rc = sceKernelCreateEqueue(&s_flip_queue, "kazu flip queue");
    if (rc < 0) { kz_log("[video] sceKernelCreateEqueue 0x%08X", rc); return -2; }
    sceVideoOutAddFlipEvent(s_flip_queue, s_video, NULL);

    size_t size = FB_SIZE_ALIGNED * FB_COUNT;
    rc = sceKernelAllocateDirectMemory(0, (off_t)sceKernelGetDirectMemorySize(), size, FB_ALIGN, 3, &s_vmem_off);
    if (rc < 0) { kz_log("[video] sceKernelAllocateDirectMemory 0x%08X", rc); return -3; }
    s_vmem_size = size;

    rc = sceKernelMapDirectMemory(&s_vmem, s_vmem_size, 0x33, 0, s_vmem_off, FB_ALIGN);
    if (rc < 0) { kz_log("[video] sceKernelMapDirectMemory 0x%08X", rc); return -4; }
    for (int i = 0; i < FB_COUNT; i++) {
        s_fb[i] = (uint32_t *)((uint8_t *)s_vmem + FB_SIZE_ALIGNED * i);
        memset(s_fb[i], 0, FB_SIZE);
    }

    sceVideoOutSetBufferAttribute(&s_attr, VIDEO_PIXEL_FMT, 1, 0, VIDEO_W, VIDEO_H, VIDEO_W);
    rc = sceVideoOutRegisterBuffers(s_video, 0, (void *const *)s_fb, FB_COUNT, &s_attr);
    if (rc != 0) { kz_log("[video] sceVideoOutRegisterBuffers 0x%08X", rc); return -5; }
    sceVideoOutSetFlipRate(s_video, 0); /* 60 Hz */
    return 0;
}

static void wait_flip(int64_t arg)
{
    OrbisKernelEvent evt;
    int count = 0;
    for (int guard = 0; guard < 10; guard++) {
        OrbisVideoOutFlipStatus st;
        memset(&st, 0, sizeof(st));
        sceVideoOutGetFlipStatus(s_video, &st);
        if (st.flipArg >= arg) return;
        OrbisKernelUseconds timeout = 100000; /* nie endlos blockieren */
        if (sceKernelWaitEqueue(s_flip_queue, &evt, 1, &count, &timeout) != 0) return;
    }
}

void video_present(const uint32_t *argb)
{
    static int shown;
    if (s_video < 0) return;
    memcpy(s_fb[s_fb_cur], argb, FB_SIZE);
    s_flip_arg++;
    int rc = sceVideoOutSubmitFlip(s_video, s_fb_cur, ORBIS_VIDEO_OUT_FLIP_VSYNC, s_flip_arg);
    if (rc < 0 && s_flip_arg % 300 == 1) kz_log("[video] sceVideoOutSubmitFlip 0x%08X", rc);
    wait_flip(s_flip_arg); /* blockiert bis VSync -> 60 FPS */
    s_fb_cur = (s_fb_cur + 1) % FB_COUNT;
    if (!shown) {
        sceSystemServiceHideSplashScreen();
        shown = 1;
        kz_log("[video] erster Frame angezeigt");
    }
}

void video_close(void)
{
    if (s_video >= 0) sceVideoOutClose(s_video);
    s_video = -1;
    if (s_vmem_size) sceKernelReleaseDirectMemory(s_vmem_off, s_vmem_size);
    s_vmem_size = 0;
}
