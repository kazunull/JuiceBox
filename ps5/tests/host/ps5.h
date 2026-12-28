#pragma once
/* Nur PC-Tests: ersetzt include/ps5.h. */
#include <stdint.h>
#include <stddef.h>
#include <sys/types.h>
#include <direct.h>
#include <io.h>
#include <windows.h>
#define mkdir(p,m) _mkdir(p)
#define fsync _commit
#define chmod(p,m) ((void)(p))
#define rename(a,b) (MoveFileExA(a, b, MOVEFILE_REPLACE_EXISTING) ? 0 : -1)
enum { AUDIO_PORT_MAIN = 0, AUDIO_FORMAT_S16_STEREO = 1, USER_SYSTEM = 0xFF };
uint64_t sceKernelGetProcessTime(void);
int sceKernelUsleep(unsigned us);
#define sceKernelDebugOutText(channel, text) fputs(text, stdout)
int sceAudioOutInit(void);
int sceAudioOutOpen(int, int, int, uint32_t, uint32_t, uint32_t);
int sceAudioOutOutput(int, const void *);
int sceAudioOutClose(int);
int sceUserServiceGetForegroundUser(int *);
int sceSystemServiceLoadExec(const char *, char *const *);
int sceHttpAbortRequest(int);
