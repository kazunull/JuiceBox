#ifndef JB_PS5_H
#define JB_PS5_H
/* Systemaufrufe der PS5, gelinkt gegen ps5-payload-dev/sdk (native x86_64-sie-ps5 ELF).
 * Signaturen und Strukturen folgen dem PS5-Port von SDL2 und websrv; dort laufen sie
 * auf echten Konsolen. Aufrufe mit unbelegter Strukturgroesse stehen hier nicht. */
#include <stddef.h>
#include <stdint.h>
#include <sys/types.h>
#include <sys/event.h>
#include <wchar.h>

_Static_assert(sizeof(wchar_t) == 2, "PS5-Dialoge erwarten 16-Bit-Zeichen");

/* Kernel */
uint64_t sceKernelGetProcessTime(void);
int sceKernelUsleep(unsigned microseconds);
int sceKernelDebugOutText(int channel, const char *text);   /* Kernel-Log, am PC ueber Port 3232 lesbar */
int sceKernelOpen(const char *path, int flags, int mode);
int sceKernelClose(int fd);
ssize_t sceKernelRead(int fd, void *data, size_t size);
int sceKernelAllocateMainDirectMemory(size_t size, size_t align, int type, intptr_t *physical);
int sceKernelMapDirectMemory(void **address, size_t size, int protection, int flags, intptr_t physical, size_t align);
int sceKernelReleaseDirectMemory(intptr_t physical, size_t size);
int sceKernelCreateEqueue(void **queue, const char *name);
int sceKernelDeleteEqueue(void *queue);
int sceKernelWaitEqueue(void *queue, struct kevent *event, int count, int *got, uint32_t *timeout);

/* System und Benutzer */
enum { SYSTEM_PARAM_LANG = 1, SYSTEM_PARAM_TIME_ZONE = 4, SYSTEM_PARAM_SUMMERTIME = 5, SYSTEM_LANG_GERMAN = 4 };
int sceSystemServiceHideSplashScreen(void);
int sceSystemServiceLoadExec(const char *path, char *const argv[]);
int sceSystemServiceParamGetInt(int id, int *value);
int sceSystemServiceGetStatus(void *status);
int sceUserServiceInitialize(void *params);
int sceUserServiceGetForegroundUser(int *user);
int sceUserServiceGetInitialUser(int *user);

/* Bildausgabe */
typedef struct { void *data; uint64_t reserved[3]; } VideoBuffer;
typedef struct { uint8_t reserved[80]; } VideoAttribute;
#define VIDEO_FORMAT_ABGR8888 0x8000000022000000ull
int sceVideoOutOpen(int user, int bus, int index, const void *params);
int sceVideoOutClose(int handle);
int sceVideoOutSetFlipRate(int handle, int rate);
int sceVideoOutIsFlipPending(int handle);
int sceVideoOutAddFlipEvent(void *queue, int handle, void *data);
int sceVideoOutDeleteFlipEvent(void *queue, int handle);
int sceVideoOutSubmitFlip(int handle, int buffer, unsigned mode, int64_t argument);
void sceVideoOutSetBufferAttribute2(VideoAttribute *attribute, uint64_t format, uint32_t tiling, uint32_t width,
                                    uint32_t height, uint64_t option, uint32_t dcc_control, uint64_t dcc_color);
int sceVideoOutRegisterBuffers2(int handle, int set, int first, VideoBuffer *buffers, int count,
                                VideoAttribute *attribute, int category, void *option);

/* Tonausgabe */
enum { AUDIO_PORT_MAIN = 0, AUDIO_FORMAT_S16_STEREO = 1, USER_SYSTEM = 0xFF };
int sceAudioOutInit(void);
int sceAudioOutOpen(int user, int type, int index, uint32_t frames, uint32_t rate, uint32_t format);
int sceAudioOutOutput(int handle, const void *samples);
int sceAudioOutClose(int handle);

/* Controller */
enum {
    PAD_BUTTON_L3 = 0x2, PAD_BUTTON_R3 = 0x4, PAD_BUTTON_OPTIONS = 0x8, PAD_BUTTON_UP = 0x10,
    PAD_BUTTON_RIGHT = 0x20, PAD_BUTTON_DOWN = 0x40, PAD_BUTTON_LEFT = 0x80, PAD_BUTTON_L2 = 0x100,
    PAD_BUTTON_R2 = 0x200, PAD_BUTTON_L1 = 0x400, PAD_BUTTON_R1 = 0x800, PAD_BUTTON_TRIANGLE = 0x1000,
    PAD_BUTTON_CIRCLE = 0x2000, PAD_BUTTON_CROSS = 0x4000, PAD_BUTTON_SQUARE = 0x8000, PAD_BUTTON_TOUCH_PAD = 0x100000
};
typedef struct {
    uint32_t buttons;
    struct { uint8_t x, y; } leftStick, rightStick;
    struct { uint8_t l2, r2; } analog;
    uint16_t padding;
    float orientation[4], velocity[3], acceleration[3];
    struct { uint8_t fingers, pad[7]; struct { uint16_t x, y; uint8_t finger, pad[3]; } touch[2]; } touch;
    uint8_t connected;
    uint64_t timestamp;
    uint8_t extension[16], count, unknown[15];
    uint8_t reserve[256];   /* Luft, falls die Firmware mehr schreibt */
} PadData;
_Static_assert(offsetof(PadData, connected) == 76, "PadData passt nicht zum PS5-Layout");
int scePadInit(void);
int scePadOpen(int user, int type, int index, void *params);
int scePadClose(int handle);
int scePadGetHandle(int user, int type, int index);
int scePadReadState(int handle, PadData *data);

/* Bildschirmtastatur */
typedef struct {
    int user, type;
    uint64_t languages;
    int enter_label, input_method;
    void *filter;
    uint32_t option, max_length;
    wchar_t *text;
    float x, y;
    int halign, valign;
    const wchar_t *placeholder, *title;
    int8_t reserved[16];
} ImeDialogParam;
typedef struct { int outcome; int8_t reserved[12]; } ImeDialogResult;
enum { IME_DIALOG_RUNNING = 1, IME_DIALOG_FINISHED = 2, IME_DIALOG_OK = 0, IME_ALIGN_CENTER = 1 };
enum { SYSMODULE_IME_DIALOG = 0x0096 };
int sceSysmoduleLoadModule(uint16_t id);
int sceCommonDialogInitialize(void);
/* Diese vier sind leer (Adresse 0), bis die App das Modul geladen hat: nur ueber text_input.c benutzen. */
int sceImeDialogInit(const ImeDialogParam *param, void *extended);
int sceImeDialogGetStatus(void);
int sceImeDialogGetResult(ImeDialogResult *result);
int sceImeDialogTerm(void);

/* Netzwerk */
int sceNetInit(void);
int sceNetPoolCreate(const char *name, int size, int flags);
int sceNetPoolDestroy(int pool);

enum { HTTP_GET = 0, HTTP_POST = 1, HTTP_VERSION_1_1 = 2, HTTP_LENGTH_KNOWN = 0 };
int sceSslInit(size_t pool);
int sceSslTerm(int context);
int sceHttpInit(int net_pool, int ssl_context, size_t pool);
int sceHttpTerm(int context);
int sceHttpCreateTemplate(int context, const char *agent, int version, int proxy);
int sceHttpDeleteTemplate(int id);
int sceHttpCreateConnectionWithURL(int id, const char *url, int keep_alive);
int sceHttpDeleteConnection(int id);
int sceHttpCreateRequestWithURL(int id, int method, const char *url, uint64_t length);
int sceHttpDeleteRequest(int id);
int sceHttpAbortRequest(int id);
int sceHttpAddRequestHeader(int id, const char *name, const char *value, uint32_t mode);
int sceHttpSendRequest(int id, const void *body, size_t size);
int sceHttpGetStatusCode(int id, int *status);
int sceHttpGetAllResponseHeaders(int id, char **header, size_t *size);
int sceHttpGetResponseContentLength(int id, int *kind, uint64_t *length);
int sceHttpReadData(int id, void *data, size_t size);
int sceHttpSetAutoRedirect(int id, int enable);
int sceHttpSetResponseHeaderMaxSize(int id, size_t bytes);
int sceHttpGetAutoRedirect(int id, int *enable);
int sceHttpSetConnectTimeOut(int id, uint32_t microseconds);
int sceHttpSetResolveTimeOut(int id, uint32_t microseconds);
int sceHttpSetSendTimeOut(int id, uint32_t microseconds);
int sceHttpSetRecvTimeOut(int id, uint32_t microseconds);
int sceHttpsEnableOption(int id, uint32_t flags);
int sceHttpsDisableOption(int id, uint32_t flags);
int sceHttpsSetSslCallback(int id, int (*callback)(int, unsigned, void *const *, int, void *), void *argument);
#endif
