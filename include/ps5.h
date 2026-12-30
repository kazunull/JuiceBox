#ifndef JB_PS5_H
#define JB_PS5_H
/* Systemaufrufe der PS4 fuer die Oberflaeche, gelinkt gegen OpenOrbis. Die Datei heisst wie in der
 * PS5-Fassung, damit deren Seiten hier unveraendert uebersetzen. Nicht zusammen mit <orbis/...>
 * einbinden; Bild, Tastatur und Hintergrundwiedergabe benutzen die Orbis-Dateien direkt. */
#include <stddef.h>
#include <stdint.h>
#include <sys/types.h>
#include <wchar.h>

_Static_assert(sizeof(wchar_t) == 2, "PS4-Dialoge erwarten 16-Bit-Zeichen");

/* Kernel */
uint64_t sceKernelGetProcessTime(void);
int sceKernelUsleep(unsigned microseconds);
int sceKernelOpen(const char *path, int flags, int mode);
int sceKernelClose(int fd);
ssize_t sceKernelRead(int fd, void *data, size_t size);

/* System und Benutzer */
enum { SYSTEM_PARAM_LANG = 1, SYSTEM_PARAM_TIME_ZONE = 4, SYSTEM_PARAM_SUMMERTIME = 5, SYSTEM_LANG_GERMAN = 4 };
int sceSystemServiceHideSplashScreen(void);
int sceSystemServiceLoadExec(const char *path, char *const argv[]);
int sceSystemServiceParamGetInt(int id, int *value);
int sceSystemServiceGetStatus(void *status);
int sceUserServiceInitialize(void *params);
int sceUserServiceGetForegroundUser(int *user);
int sceUserServiceGetInitialUser(int *user);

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
_Static_assert(offsetof(PadData, connected) == 76, "PadData passt nicht zum PS4-Layout");
int scePadInit(void);
int scePadOpen(int user, int type, int index, void *params);
int scePadClose(int handle);
int scePadGetHandle(int user, int type, int index);
int scePadReadState(int handle, PadData *data);

/* Netzwerk */
enum { SYSMODULE_NET = 0x8000001C, SYSMODULE_HTTP = 0x8000000A, SYSMODULE_SSL = 0x8000000B };
int sceSysmoduleLoadModuleInternal(uint32_t id);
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
int sceHttpGetAutoRedirect(int id, int *enable);
int sceHttpSetConnectTimeOut(int id, uint32_t microseconds);
int sceHttpSetResolveTimeOut(int id, uint32_t microseconds);
int sceHttpSetSendTimeOut(int id, uint32_t microseconds);
int sceHttpSetRecvTimeOut(int id, uint32_t microseconds);
int sceHttpSetResponseHeaderMaxSize(int id, size_t bytes);
int sceHttpsEnableOption(int id, uint32_t flags);
int sceHttpsDisableOption(int id, uint32_t flags);
int sceHttpsSetSslCallback(int id, int (*callback)(int, unsigned, void *const *, int, void *), void *argument);
#endif
