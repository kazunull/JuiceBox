#pragma once
#include <stdint.h>
#define ORBIS_VIDEO_USER_MAIN 0xFF
#define ORBIS_VIDEO_OUT_BUS_MAIN 0
#define ORBIS_VIDEO_OUT_FLIP_VSYNC 1
typedef struct { int32_t format,tmode,aspect; uint32_t width,height,pixelPitch; uint64_t reserved[2]; } OrbisVideoOutBufferAttribute;
typedef struct { uint64_t num,ptime,stime; int64_t flipArg; uint64_t reserved[2]; int32_t a,b,c; uint32_t d; } OrbisVideoOutFlipStatus;
int32_t sceVideoOutOpen(int32_t, int32_t, int32_t, const void *);
int32_t sceVideoOutClose(int32_t);
int32_t sceVideoOutRegisterBuffers(int32_t, int32_t, void * const *, int32_t, const OrbisVideoOutBufferAttribute *);
int32_t sceVideoOutSubmitFlip(int32_t, int32_t, uint32_t, int64_t);
void sceVideoOutSetBufferAttribute(void *, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t);
int32_t sceVideoOutSetFlipRate(int32_t, int32_t);
int32_t sceVideoOutAddFlipEvent(OrbisKernelEqueue, int32_t, void *);
int32_t sceVideoOutGetFlipStatus(int32_t, OrbisVideoOutFlipStatus *);
