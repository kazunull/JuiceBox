/* PC-Test: beschaedigte Serverantworten und Bilder duerfen nur abgelehnt werden, nie abstuerzen.
 * Start ueber tests/run.sh; Aufruf: parse_host <Runden> <Startwert> <vault.json> <index.json> <bild>... */
#include <pthread.h>
#include "../src/music_api.c"
#include "catalog.h"
#include "radio.h"
#include <time.h>
#define STB_IMAGE_IMPLEMENTATION
#define STB_IMAGE_STATIC
#define STBI_NO_THREAD_LOCALS
#define STBI_NO_FAILURE_STRINGS
#define STBI_ONLY_JPEG
#define STBI_ONLY_PNG
#define STBI_MAX_DIMENSIONS 4096
#include <stb/stb_image.h>
#undef assert
#define assert(x) ((x) ? (void)0 : (fprintf(stderr, "Zeile %d: %s\n", __LINE__, #x), exit(3)))

void kz_log(const char *f, ...) { (void)f; }
uint64_t sceKernelGetProcessTime(void) { return 0; }
int kz_thread_start(pthread_t *o, void *(*f)(void *), void *a, size_t s, int d) { (void)o; (void)f; (void)a; (void)s; (void)d; return -1; }
int net_get(const char *u, char **o, size_t *l, size_t m) { (void)u; (void)o; (void)l; (void)m; return -1; }
void net_url_encode(const char *in, char *out, size_t size) { snprintf(out, size, "%s", in); }

typedef struct { unsigned char *data; size_t size; } Blob;
static int rounds;
static Blob images[16];
static int image_count;
static volatile LONG decoded;
static unsigned rnd(unsigned *s) { return (*s = *s * 1664525u + 1013904223u) >> 8; }

static Blob load(const char *name, size_t limit)
{
    Blob b;
    FILE *f = fopen(name, "rb");
    assert(f);
    b.data = malloc(limit + 1);
    b.size = fread(b.data, 1, limit, f);
    fclose(f);
    return b;
}
/* Exakt grosser Block: ASan meldet jedes gelesene Byte dahinter. Wie net_get mit Null am Ende. */
static Blob damage(Blob from, unsigned *s, int json)
{
    static const char odd[] = "\"\\{}[],:u0-9e. \n";
    Blob b = { NULL, rnd(s) % 3 ? from.size : rnd(s) % (from.size + 1) };
    b.data = malloc(b.size + 1);
    memcpy(b.data, from.data, b.size);
    b.data[b.size] = 0;
    for (int i = rnd(s) % 12; i > 0 && b.size; i--)
        b.data[rnd(s) % b.size] = json && rnd(s) % 4 ? odd[rnd(s) % (sizeof(odd) - 1)] : (char)rnd(s);
    return b;
}
static void *image_thread(void *arg)
{
    unsigned seed = (unsigned)(size_t)arg;
    for (int i = 0; i < rounds; i++) {
        Blob b = damage(images[rnd(&seed) % image_count], &seed, 0);
        int w, h, n;
        if (stbi_info_from_memory(b.data, (int)b.size, &w, &h, &n)) {
            unsigned char *px = stbi_load_from_memory(b.data, (int)b.size, &w, &h, &n, 4);
            if (px) { InterlockedIncrement(&decoded); assert(px[0] + px[(size_t)w * h * 4 - 1] >= 0); }
            stbi_image_free(px);
        }
        free(b.data);
    }
    return NULL;
}

int main(int argc, char **argv)
{
    assert(argc > 5);
    rounds = atoi(argv[1]);
    unsigned seed = atoi(argv[2]);
    Blob vault = load(argv[3], 6000), index = load(argv[4], 6000);
    static const char live[] = "{\"is_live\":true,\"now_playing\":{\"id\":\"a\",\"title\":\"T\\u00e9 \\ud83d\\ude00\",\"artist\":\"J\",\"album\":\"B\","
        "\"type\":\"song\",\"elapsed_ms\":1200,\"duration_ms\":200000},\"up_next\":{\"title\":\"N\",\"artist\":\"A\"},\"queue_preview\":[\"J \\u2014 N\",\"B\"],\"total_listeners\":12}";
    Blob radio = { (unsigned char *)live, sizeof(live) - 1 };
    for (int i = 5; i < argc && image_count < 16; i++) images[image_count++] = load(argv[i], 4 << 20);
    static VaultSong songs[64];
    int good = 0;
    for (int i = 0; i < rounds * 3; i++) {
        Blob b = damage(i % 3 == 0 ? vault : i % 3 == 1 ? index : radio, &seed, 1);
        char *p = (char *)b.data;
        if (i % 3 == 0) { int n = catalog_parse(p, p + b.size, songs, 0, 64); assert(n <= 64); good += n > 0; }
        else if (i % 3 == 1) { ApiTrack *t = NULL; int n = parse_catalog(p, b.size, &t); assert(n <= API_MAX_TRACKS); free(t); good += n > 0; }
        else { RadioInfo r; good += radio_parse(p, b.size, &r) == 0 && r.title[0]; }
        free(b.data);
    }
    pthread_t t[3];                             /* wie in der App: drei Cover-Threads zugleich */
    for (int i = 0; i < 3; i++) pthread_create(&t[i], NULL, image_thread, (void *)(size_t)(seed + i));
    for (int i = 0; i < 3; i++) pthread_join(t[i], NULL);
    assert(good && decoded);
    printf("parse_host: OK (%d Antworten, davon %d lesbar; %d Bilder, davon %ld lesbar)\n", rounds * 3, good, rounds * 3, decoded);
    return 0;
}
