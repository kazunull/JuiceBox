/* PC-Test der Tonwiedergabe mit dem echten Player, der echten Warteschlange und dem echten Log.
 * Start: powershell -File tests/run.ps1. Netz und Tongeraet sind nachgebildet und koennen ausfallen. */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <math.h>
#include <pthread.h>
#include <ps5.h>
#include "engine.h"
#include "download.h"
#include "log.h"
#include "net.h"
#include "music_api.h"
#include "player.h"
#include "radio.h"
#include "remote.h"
#include "i18n.h"

#undef assert
#define assert(x) ((x) ? (void)0 : (fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #x), fflush(stderr), _exit(3)))

static volatile LONG blocks, loud, device_fails, open_fails, net_mode, net_opens, ports_open;
static int paced, seam;             /* seam: hoerbare Luecke in Bloecken */
static int watch_gap, max_gap, slow_open;     /* Millisekunden ohne Ausgabe; so lange braucht der Server */
static volatile LONG both, quiet_run, only_a, only_b;
/* Goertzel: wie stark steckt der Ton f in einem Block? */
static double tone(const int16_t *pcm, double f)
{
    double k = 2*cos(2*3.14159265358979*f/48000), a = 0, b = 0;
    for (int i = 0; i < 256; i++) { double c = pcm[i*2] + k*a - b; b = a; a = c; }
    return sqrt(fabs(a*a + b*b - k*a*b))/128;
}
enum { NET_OK, NET_REFUSED, NET_DROPS, NET_DEAD, NET_SHORT, NET_HANGS };

uint64_t sceKernelGetProcessTime(void) { return GetTickCount64() * 1000; }
int sceKernelUsleep(unsigned us) { Sleep(us / 1000); return 0; }
int party_online(void) { return 0; }
int sceUserServiceGetInitialUser(int *u) { *u = 1; return 0; }
int sceKernelLoadStartModule(const char *p, size_t n, const void *a, uint32_t f, void *o, int *r) { (void)p; (void)n; (void)a; (void)f; (void)o; (void)r; return -1; }
int sceKernelDlsym(int h, const char *n, void **p) { (void)h; (void)n; (void)p; return -1; }
int sceSystemServiceLoadExec(const char *p, char *const *a) { (void)p; (void)a; _exit(4); }
int sceAudioOutInit(void) { return 0; }
int sceAudioOutOpen(int user, int type, int index, uint32_t frames, uint32_t rate, uint32_t format)
{
    (void)user; (void)type; (void)index; (void)format;
    assert(frames == 256 && rate == 48000);
    if (open_fails) return -1;
    InterlockedIncrement(&ports_open);
    return 7;
}
int sceAudioOutClose(int port) { assert(port == 7 && InterlockedDecrement(&ports_open) >= 0); return 0; }
int sceAudioOutOutput(int port, const void *samples)
{
    const int16_t *pcm = samples;
    assert(port == 7 && pcm);
    if (device_fails) { InterlockedDecrement(&device_fails); return -71; }
    InterlockedIncrement(&blocks);
    for (int i = 0; i < 512; i++) if (pcm[i]) { InterlockedIncrement(&loud); break; }
    if (seam) {
        const double a = tone(pcm, 440), b = tone(pcm, 3000);
        if (a > 300 && b > 300) both++; else if (a > 300) only_a++; else if (b > 300) only_b++;
        quiet_run = a < 300 && b < 300 ? quiet_run+1 : 0;
        if (quiet_run > seam) seam = quiet_run;
    }
    static ULONGLONG last;
    const ULONGLONG now = GetTickCount64();
    if (watch_gap && last && (int)(now-last) > max_gap) max_gap = (int)(now-last);
    last = now;
    if (paced && blocks % paced == 0) Sleep(1);
    return 0;
}

static const char *online_file = "tone.mp3";
static FILE *net_file;
static volatile LONG aborted;
int net_open(NetStream *s, const char *url, int64_t offset)
{
    (void)url;
    InterlockedIncrement(&net_opens);
    if (net_mode == NET_REFUSED) return -13;
    if (slow_open) Sleep(slow_open);
    assert(!net_file);                          /* nie zwei Verbindungen gleichzeitig */
    net_file = fopen(online_file, "rb");
    assert(net_file);
    fseek(net_file, 0, SEEK_END);
    s->total_length = ftell(net_file);
    fseek(net_file, (long)offset, SEEK_SET);
    s->range_start = offset;
    s->req = 1;
    aborted = 0;
    return 0;
}
int net_read(NetStream *s, void *buf, uint32_t n)
{
    static unsigned calls;
    assert(s->req == 1 && net_file);
    if (net_mode == NET_HANGS) { while (!aborted) Sleep(1); return -1; }
    if (net_mode == NET_DEAD || aborted) return -1;
    if (net_mode == NET_DROPS && ++calls % 7 == 0) return calls & 1 ? 0 : -1;
    if (net_mode == NET_SHORT && n > 13) n = 13;
    return (int)fread(buf, 1, n, net_file);
}
void net_abort(int req) { assert(req == 1); InterlockedExchange(&aborted, 1); }
void net_close(NetStream *s) { fclose(net_file); net_file = NULL; s->req = 0; }
int net_get(const char *u, char **o, size_t *l, size_t m) { (void)u; (void)o; (void)l; (void)m; return -1; }
void net_url_encode(const char *in, char *out, size_t size) { snprintf(out, size, "%s", in); }
int party_next(int fallback, const char **path) { (void)path; return fallback; }
const char *T(StrId id) { (void)id; return ""; }

#define ONLINE API_RELEASED_ROOT "1. Album/Song.mp3"
#define LOCAL(n) KZ_MUSIC_DIR "/" n

static ApiTrack queue[3];
static void use(const char *a, const char *b)
{
    snprintf(queue[0].path, sizeof(queue[0].path), "%s", a);
    snprintf(queue[1].path, sizeof(queue[1].path), "%s", b);
    remote_set_queue(queue, 2);
    remote_send("queue");
}
/* Wartet, bis der Player haelt oder die Frist ablaeuft. */
static int settle(int ms)
{
    ULONGLONG end = GetTickCount64() + ms;
    do {
        Sleep(1);
        if (player_get_state() == PLAYER_STOPPED) return 1;
    } while (GetTickCount64() < end);
    return 0;
}
static int hear(int ms)
{
    LONG from = loud;
    ULONGLONG end = GetTickCount64() + ms;
    while (loud - from < 4 && GetTickCount64() < end) Sleep(1);
    return loud - from >= 4;
}
static void put(const char *name, const unsigned char *data, size_t n)
{
    FILE *f = fopen(name, "wb");
    assert(f && fwrite(data, 1, n, f) == n && !fclose(f));
}
static unsigned char *load(const char *name, size_t *n)
{
    FILE *f = fopen(name, "rb");
    assert(f);
    fseek(f, 0, SEEK_END); *n = (size_t)ftell(f); rewind(f);
    unsigned char *d = malloc(*n);
    assert(d && fread(d, 1, *n, f) == *n);
    fclose(f);
    return d;
}

static void basics(void)
{
    char part[160];
    paced = 1;
    use(LOCAL("tone.wav"), LOCAL("tone.mp3"));
    remote_send("play 0");
    assert(hear(3000));
    remote_send("pause"); Sleep(30);
    LONG quiet = blocks; Sleep(60);
    assert(blocks == quiet && remote_status()->state == PLAYER_PAUSED);
    remote_send("seek 3"); remote_send("resume");
    assert(hear(3000)); remote_tick();
    assert(remote_status()->pos >= 3 && remote_status()->pos < 6);
    remote_send("next"); assert(hear(3000)); remote_tick();
    assert(remote_status()->index == 1 && remote_status()->dur > 19 && remote_status()->dur < 21);
    paced = 0;                                    /* Trackende: springt zum anderen Titel */
    int moved = 0;
    for (int i = 0; i < 5000 && !moved; i++) { Sleep(1); remote_tick(); moved = remote_status()->index == 0; }
    assert(moved);
    remote_send("stop"); assert(settle(1000));
    assert(!remote_export_report(remote_status(), part, sizeof(part)));
    puts("ok: abspielen, Pause, Springen, naechster Titel, Bericht");
}

static void device(void)
{
    use(LOCAL("tone.wav"), LOCAL("tone.mp3"));
    paced = 1;
    device_fails = 1; remote_send("play 0"); assert(hear(3000)); assert(ports_open == 1);
    device_fails = 1; while (device_fails) Sleep(1);            /* zweite Unterbrechung im selben Lied */
    assert(hear(3000) && ports_open == 1 && player_get_state() == PLAYER_PLAYING);
    remote_send("stop"); assert(settle(1000));
    paced = 0;
    device_fails = 1000000; remote_send("play 0"); assert(settle(3000)); remote_tick();
    assert(!strcmp(remote_status()->msg, "@noaudio"));
    device_fails = 1; open_fails = 1; remote_send("play 0"); assert(settle(3000)); assert(!ports_open);
    device_fails = 0; open_fails = 0; remote_send("play 0"); assert(hear(3000)); assert(ports_open == 1);
    remote_send("stop"); assert(settle(1000));
    puts("ok: Tongeraet faellt aus, kommt wieder, bleibt weg");
}

/* Weicher Uebergang: beide Toene zugleich, keine Luecke, auch waehrend der neue Titel erst verbindet. */
static void fade(void)
{
    paced = 3;
    remote_send("fade 1");
    use(LOCAL("tone.wav"), LOCAL("high.wav"));
    seam = 1; both = only_a = only_b = quiet_run = 0;
    remote_send("play 0");
    for (ULONGLONG end = GetTickCount64() + 30000; GetTickCount64() < end && only_b < 200; Sleep(1)) remote_tick();
    printf("Uebergang: %ld Bloecke nur alt, %ld gemischt, %ld nur neu, groesste Luecke %d\n", only_a, both, only_b, seam);
    assert(both > 140 && both < 190 && only_a > 850 && only_a < 1000 && only_b >= 200 && seam < 4 && remote_status()->index == 1);
    seam = 0;
    remote_send("play 0"); assert(hear(3000));      /* von Hand gewechselt: sofort, ohne Mischung */
    seam = 1; both = 0; remote_send("play 1"); Sleep(150); assert(!both); seam = 0;
    /* Netz und Pause mitten im Uebergang */
    use(ONLINE, LOCAL("tone.wav"));
    remote_send("fade 8"); paced = 1;                /* der ganze Titel passt in den Vorrat */
    remote_send("play 1"); assert(hear(3000));
    slow_open = 300; watch_gap = 1; max_gap = 0;
    int moved = 0;
    for (int i = 0; i < 9000 && !moved; i++) { Sleep(1); remote_tick(); moved = remote_status()->index == 0; }
    assert(moved);
    for (int i = 0; i < 1000 && (!remote_status()->pos || remote_status()->index); i++) { Sleep(1); remote_tick(); }
    watch_gap = slow_open = 0;
    printf("Langsamer Server: laengste Stille %d ms\n", max_gap);
    assert(max_gap < 100 && remote_status()->pos > 0);
    remote_send("pause"); Sleep(60);
    LONG still = blocks; Sleep(80); assert(blocks == still);
    remote_send("resume"); assert(hear(3000));
    remote_send("stop"); assert(settle(1000));
    paced = 3; remote_send("fade 2");
    use(LOCAL("tone.wav"), LOCAL("fehlt.wav"));     /* der naechste Titel fehlt: der alte klingt aus */
    seam = 1; only_a = 0; remote_send("play 0");
    for (ULONGLONG end = GetTickCount64() + 12000; GetTickCount64() < end && strcmp(remote_status()->msg, "@failed"); Sleep(1)) remote_tick();
    assert(!strcmp(remote_status()->msg, "@failed") && only_a > 1100);
    seam = 0;
    remote_send("fade 0"); paced = 0;
    puts("ok: weicher Uebergang, Pause darin, fehlender Titel");
}

static void network(void)
{
    use(ONLINE, LOCAL("tone.wav"));
    static const int modes[] = { NET_OK, NET_SHORT, NET_DROPS };
    for (int i = 0; i < 3; i++) {
        net_mode = modes[i]; remote_send("play 0"); assert(hear(5000));
        remote_send("seek 10"); assert(hear(5000));
        remote_send("stop"); assert(settle(2000));
    }
    static const int bad[] = { NET_REFUSED, NET_DEAD };
    for (int i = 0; i < 2; i++) { net_mode = bad[i]; remote_send("play 0"); assert(settle(5000)); }
    net_mode = NET_HANGS; remote_send("play 0"); Sleep(50);
    remote_send("play 1"); assert(hear(3000));    /* haengende Verbindung blockiert den Wechsel nicht */
    net_mode = NET_OK; remote_send("radio"); assert(hear(5000));
    /* Sender faellt aus: die Anzeige bleibt ruhig, danach kommt der Ton von selbst wieder. */
    net_mode = NET_REFUSED;
    int steady = 0, flips = 0;
    for (ULONGLONG end = GetTickCount64() + 8000; GetTickCount64() < end && steady < 180; Sleep(1)) {   /* rund 3 s ab dem Ausfall */
        remote_tick();
        const EngineStatus *st = remote_status();
        const int down = st->radio && st->state == PLAYER_PLAYING && st->buffering && !strcmp(st->msg, "@failed");
        if (down) steady++; else if (steady) flips++;
    }
    printf("Senderausfall: %d ruhige Messungen, %d Wechsel\n", steady, flips);
    assert(steady == 180 && !flips);
    net_mode = NET_OK;
    LONG from = loud;
    for (ULONGLONG end = GetTickCount64() + 14000; GetTickCount64() < end && (loud - from < 4 || remote_status()->buffering); Sleep(1)) remote_tick();
    assert(loud - from >= 4 && !remote_status()->buffering && strcmp(remote_status()->msg, "@failed"));
    net_mode = NET_DEAD; Sleep(100); remote_send("stop"); assert(settle(3000));
    remote_tick(); assert(remote_status()->state == PLAYER_STOPPED && !remote_status()->radio);
    net_mode = NET_OK;
    puts("ok: Netz normal, stueckweise, abreissend, verweigert, haengend, Radio");
}

static void hammer(void)
{
    static const char *const commands[] = { "play 0", "play 1", "next", "prev", "toggle", "seek 5", "seek 19", "stop",
        "radio", "fade 3", "fade 0", "fade 8", "pause", "resume", "seek 0", "volume 12000", "shuffle 1", "repeat 1", "shuffle 0", "queue", "play 99" };
    use(ONLINE, LOCAL("tone.wav"));
    for (int i = 0; i < 3000; i++) {
        if (i % 50 == 0) net_mode = rand() % 6;
        if (i % 90 == 0) device_fails = rand() % 3;
        remote_send("%s", commands[rand() % (sizeof(commands) / sizeof(*commands))]);
        if (i % 3 == 0) Sleep(rand() % 4);
        remote_tick();
    }
    net_mode = NET_OK; device_fails = 0;
    remote_send("stop"); assert(settle(5000));
    remote_send("play 1"); assert(hear(3000));
    remote_send("stop"); assert(settle(1000));
    puts("ok: 3000 schnelle Befehle mit wechselnden Ausfaellen");
}

static void broken_files(int rounds)
{
    size_t n[2];
    unsigned char *seed[2] = { load("tone.mp3", &n[0]), load("tone.wav", &n[1]) };
    use(LOCAL("bad.bin"), ONLINE);
    online_file = LOCAL("bad.bin");
    for (int i = 0; i < rounds; i++) {
        int kind = i & 1;
        size_t len = rand() % 5 ? 2000 + rand() % 60000 : rand() % 200;
        unsigned char *d = malloc(len + 1);
        for (size_t k = 0; k < len; k++) d[k] = seed[kind][k % n[kind]];
        int hits = rand() % 60;
        for (int k = 0; k < hits && len; k++)
            d[rand() % 2 ? rand() % len : rand() % (len < 64 ? len : 64)] = (unsigned char)rand();
        put(LOCAL("bad.bin"), d, len);
        free(d);
        remote_send("play %d", (i >> 1) & 1);
        if (rand() % 4 == 0) remote_send("seek %d", rand() % 30);
        assert(settle(8000));
    }
    online_file = "tone.mp3";
    free(seed[0]); free(seed[1]);
    printf("ok: %d beschaedigte MP3- und WAV-Dateien\n", rounds);
}

int main(int argc, char **argv)
{
    int rounds = argc > 1 ? atoi(argv[1]) : 1500;
    srand(argc > 2 ? atoi(argv[2]) : 1);
    setvbuf(stdout, NULL, _IONBF, 0);
    kz_log_init_file("audio.log");
    kz_set_dir("queue");
    assert(remote_init() == REMOTE_LOCAL);
    const char *part = argc > 3 ? argv[3] : "abc";                  /* Teile laufen in run.sh nebeneinander */
    if (strchr(part, 'a')) { basics(); device(); fade(); }
    if (strchr(part, 'b')) { network(); hammer(); }
    if (strchr(part, 'c')) broken_files(rounds);
    net_mode = NET_HANGS; remote_send("play 1"); Sleep(20);
    ULONGLONG start = GetTickCount64();
    engine_shutdown();
    assert(GetTickCount64() - start < 2000 && !ports_open && !net_file);
    kz_log_close();
    puts("audio_host: OK");
    return 0;
}
