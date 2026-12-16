#pragma once
#include <stdint.h>
#include <stddef.h>
#include <sys/types.h>
typedef uint64_t OrbisKernelEqueue; typedef struct { int x; } OrbisKernelEvent; typedef uint32_t OrbisKernelUseconds;
int32_t sceKernelCreateEqueue(OrbisKernelEqueue*, const char*);
size_t sceKernelGetDirectMemorySize(void);
int32_t sceKernelAllocateDirectMemory(off_t, off_t, size_t, size_t, int32_t, off_t*);
int32_t sceKernelMapDirectMemory(void**, size_t, int32_t, int32_t, off_t, size_t);
int32_t sceKernelReleaseDirectMemory(off_t, size_t);
int32_t sceKernelWaitEqueue(OrbisKernelEqueue, OrbisKernelEvent*, int32_t, int32_t*, OrbisKernelUseconds*);
static inline int sceKernelUsleep(unsigned u){return 0;}
uint64_t sceKernelGetProcessTime(void);
#include <direct.h>
#define mkdir(p,m) _mkdir(p)
