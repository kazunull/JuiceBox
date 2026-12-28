/* Winzige Test-App vor JuiceBox: prueft jede Zutat einzeln und zeigt je Schritt ein Feld (gruen = gut, rot = Fehler).
 * Jeder Schritt steht vor UND nach der Ausfuehrung im Log, damit ein Absturz seinen Schritt verraet.
 * Kreis beendet die App; ohne Taste endet sie nach 60 Sekunden von selbst. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <pthread_np.h>
#include <ps5.h>
#include "log.h"
#include "net.h"
#include "video.h"

static uint32_t *screen;
static int shown, user = -1, pad = -1;

static void show(int ok)
{
    int x0 = 100 + shown % 5 * 350, y0 = 300 + shown / 5 * 260;
    for (int y = y0; y < y0 + 200; y++)
        for (int x = x0; x < x0 + 300; x++) screen[y * VIDEO_W + x] = ok ? 0xFF20B050u : 0xFFD03030u;
    shown++;
    video_present(screen);
    video_present(screen);
}

static int assets(void) { return kz_file_size(JB_APP_DIR "/assets/fonts/figtree-600.ttf") > 1000; }
static int storage(void)
{
    char back[8] = "";
    int ok = storage_init();
    remove(JB_DATA_DIR "/probe.txt");           /* sonst zaehlt eine alte Datei als Erfolg */
    FILE *f = fopen(JB_DATA_DIR "/probe.txt", "wb");
    if (!f) return 0;
    int wrote = fputs("ok", f) >= 0;
    if (fclose(f) || !wrote) return 0;
    f = fopen(JB_DATA_DIR "/probe.txt", "rb");
    if (f) { if (!fgets(back, sizeof(back), f)) back[0] = 0; fclose(f); }
    return ok && !strcmp(back, "ok");
}
/* volatile: sonst streicht der Compiler malloc, Schreiben und Lesen ersatzlos. */
static volatile char *filled(size_t size, char value)
{
    volatile char *p = malloc(size);
    for (size_t i = 0; p && i < size; i += 4096) p[i] = value;
    return p;
}
static int intact(volatile char *p, size_t size, char value)
{
    size_t i = 0;
    while (p && i < size && p[i] == value) i += 4096;
    int ok = p && i >= size;
    free((void *)p);
    return ok;
}
static int memory(void)                         /* so viel wie JuiceBox: 3 x 8 MB, 12 MB, 8 MB */
{
    static const int mb[] = { 8, 8, 8, 12, 8 };
    volatile char *p[5];
    int ok = 1;
    for (int i = 0; i < 5; i++) p[i] = filled((size_t)mb[i] << 20, (char)(i + 1));
    for (int i = 0; i < 5; i++) {
        int good = intact(p[i], (size_t)mb[i] << 20, (char)(i + 1));
        kz_log("[probe] Block %d MB %s", mb[i], good ? "gut" : "FEHLT");
        ok &= good;
    }
    return ok;
}
static void *count(void *arg)
{
    int *n = arg;
    char value = (char)((uintptr_t)arg >> 2);
    for (int i = 0; i < 200; i++) *n += intact(filled(300 * 1024, value), 300 * 1024, value);
    return NULL;
}
static int threads(void)
{
    pthread_t t[4];
    int n[4] = {0}, started = 0;
    while (started < 4 && !kz_thread_start(&t[started], count, &n[started], KZ_THREAD_STACK, 0)) started++;
    for (int i = 0; i < started; i++) pthread_join(t[i], NULL);
    return started == 4 && n[0] + n[1] + n[2] + n[3] == 800;
}
static int audio(void)                          /* eine halbe Sekunde Stille */
{
    static int16_t silence[512];
    int rc = sceAudioOutInit();
    int port = sceAudioOutOpen(USER_SYSTEM, AUDIO_PORT_MAIN, 0, 256, 48000, AUDIO_FORMAT_S16_STEREO);
    kz_log("[probe] audio init=0x%08X port=0x%08X", (unsigned)rc, (unsigned)port);
    if (port <= 0) return 0;
    for (int i = 0; i < 94 && rc >= 0; i++) rc = sceAudioOutOutput(port, silence);
    sceAudioOutClose(port);
    return rc >= 0;
}
static int controller(void)
{
    int rc = scePadInit();
    pad = scePadOpen(user, 0, 0, NULL);
    if (pad < 0) pad = scePadGetHandle(user, 0, 0);
    kz_log("[probe] pad init=0x%08X handle=0x%08X", (unsigned)rc, (unsigned)pad);
    PadData d = {0};
    rc = pad >= 0 ? scePadReadState(pad, &d) : -1;
    kz_log("[probe] pad read=0x%08X verbunden=%d", (unsigned)rc, d.connected);
    return rc >= 0 && d.connected;
}
static int network(void) { return net_init() == 0; }

int main(void)
{
    static const struct { const char *name; int (*run)(void); } steps[] = {
        { "app0", assets }, { "download0", storage }, { "speicher", memory }, { "threads", threads },
        { "controller", controller }, { "ton", audio }, { "netz", network }
    };
    kz_log_init();
    kz_log("[probe] Start, Log %s", kz_log_path());
    size_t stack = 0;                           /* Platz des Hauptthreads: JuiceBox braucht hoechstens rund 100 KB */
    pthread_attr_t attr;
    pthread_attr_init(&attr);
    if (!pthread_attr_get_np(pthread_self(), &attr)) pthread_attr_getstacksize(&attr, &stack);
    pthread_attr_destroy(&attr);
    kz_log("[probe] Stack des Hauptthreads %u KB", (unsigned)(stack >> 10));
    sceUserServiceInitialize(NULL);
    kz_log("[probe] Benutzer rc=0x%08X", (unsigned)sceUserServiceGetForegroundUser(&user));
    screen = calloc((size_t)VIDEO_W * VIDEO_H, 4);
    if (!screen || video_open() < 0) { kz_log("[probe] kein Bild"); app_quit(); }
    kz_log("[probe] Bild offen");
    video_present(screen);
    for (unsigned i = 0; i < sizeof(steps) / sizeof(*steps); i++) {
        kz_log("[probe] %s beginnt", steps[i].name);
        int ok = steps[i].run();
        kz_log("[probe] %s %s", steps[i].name, ok ? "GUT" : "FEHLER");
        show(ok);
        if (!ok) break;                         /* Fehler: nichts Weiteres anfassen */
    }
    int circle = 0;
    uint64_t end = sceKernelGetProcessTime() + 60000000;
    while (sceKernelGetProcessTime() < end) {
        PadData d = {0};
        if (pad >= 0 && !scePadReadState(pad, &d) && d.buttons & PAD_BUTTON_CIRCLE) { circle = 1; break; }
        video_present(screen);
    }
    kz_log("[probe] beende (%s)", circle ? "Kreis" : "Zeit abgelaufen");
    app_quit();
}
