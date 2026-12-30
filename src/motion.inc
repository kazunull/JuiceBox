/* Bewegter Hintergrund: Schleier, Nebel und Funken, als Licht auf das fertige Hintergrundbild addiert.
 * layer (Startseite): deckende Karten lassen nur ein Fuenftel durch. Bildzeile j liegt auf Schirmzeile j-shift. */
#include <emmintrin.h>
enum { VEIL_LINES = 5, VEIL_REACH = 46, SPARKS = 34 };
static int s_motion, s_motion_home;
static uint16_t s_mist[AMB_GH + 1][AMB_GW + 1];         /* Staerke 0..255 in 8.8 */
static float s_veil[VEIL_LINES][AMB_GW + 1], s_veil_power[AMB_GW + 1];

void ui_set_motion(int kind) { s_motion = kind; }
int ui_motion(void) { return s_motion; }
void ui_motion_home(int on) { s_motion_home = on; }

static float wave(double seconds, float period) { return (float)(fmod(seconds, period) / period * 6.283185307); }

static inline uint32_t add_light(uint32_t d, const int *c, int v)       /* v: 0..65535 */
{
    int r = (int)((d >> 16) & 255) + ((c[0] * v) >> 16), g = (int)((d >> 8) & 255) + ((c[1] * v) >> 16);
    int b = (int)(d & 255) + ((c[2] * v) >> 16);
    return 0xFF000000u | (uint32_t)(r > 255 ? 255 : r) << 16 | (uint32_t)(g > 255 ? 255 : g) << 8 | (uint32_t)(b > 255 ? 255 : b);
}

/* Dasselbe fuer acht Bildpunkte nebeneinander, v wie oben als acht 16-Bit-Werte. */
static inline void add_light8(uint32_t *dst, const uint32_t *layer, const __m128i *c, __m128i v)
{
    if (layer) {
        const __m128i a = _mm_packs_epi32(_mm_srli_epi32(_mm_loadu_si128((const __m128i *)layer), 24),
                                          _mm_srli_epi32(_mm_loadu_si128((const __m128i *)(layer + 4)), 24));
        v = _mm_mulhi_epu16(v, _mm_sub_epi16(_mm_set1_epi16(-1), _mm_mullo_epi16(a, _mm_set1_epi16(205))));
    }
    const __m128i bg = _mm_or_si128(_mm_mulhi_epu16(v, c[2]), _mm_slli_epi16(_mm_mulhi_epu16(v, c[1]), 8));
    const __m128i r = _mm_mulhi_epu16(v, c[0]);
    __m128i *out = (__m128i *)dst;
    _mm_storeu_si128(out, _mm_adds_epu8(_mm_loadu_si128(out), _mm_unpacklo_epi16(bg, r)));
    _mm_storeu_si128(out + 1, _mm_adds_epu8(_mm_loadu_si128(out + 1), _mm_unpackhi_epi16(bg, r)));
}

static inline __m128i motion_dither(int y)
{
    const uint8_t *b = bayer[y & 3];
    return _mm_slli_epi16(_mm_setr_epi16(b[0], b[1], b[2], b[3], b[0], b[1], b[2], b[3]), 4);
}

static float veil_middle(float u, const float *p)       /* u: 0..1 ueber die Breite, Ergebnis in Pixeln */
{
    return 640 - 250*(u-.5f) + 105*sinf(u*6.1f - p[0]) + 46*sinf(u*11.3f + p[1]);
}

static void motion_step(double t)
{
    const float p[5] = {wave(t, 19), wave(t, 31), wave(t, 47), wave(t, 23), wave(t, 61)};
    const int veil = s_motion == MOTION_VEIL || s_motion == MOTION_ALL;
    const float at = .5f + .30f*sinf(p[2]);                 /* der Schleier zieht langsam hin und her */
    static float table[1024];
    if (!table[1]) for (int i = 0; i < 1024; i++) table[i] = sinf(i * 6.2831853f / 1024);
    for (int i = 0; i <= AMB_GW; i++) {
        const float u = i * 8.f / SCREEN_W, base = veil_middle(u, p);
        if (veil) {
            const float d = (u - at) / .46f, open = 15 + 11*sinf(u*8 + p[3]), e = (u - at) / .52f;
            const float power = e > -1 && e < 1 ? 62*(1 - e*e)*(1 - e*e) : 0;
            s_veil_power[i] = d > -1 && d < 1 ? (1 - d*d)*(1 - d*d) : 0;
            for (int n = 0; n < VEIL_LINES; n++)
                s_veil[n][i] = base + (n - 2)*open + 9*sinf(u*(13 + 2*n) + p[1] + n);
            for (int j = 0; j <= AMB_GH; j++) {
                const float w = (j*8.f - base - 20) / 150;
                s_mist[j][i] = w > -1 && w < 1 ? (uint16_t)(power*(1 - w*w)*(1 - w*w)*256) : 0;
            }
        } else {
            const float a = 1.4f*sinf(u*5.3f + p[0]) + p[4], b = u*4 - 1.7f*sinf(u*9.1f - p[2]) - p[3];
            for (int j = 0; j <= AMB_GH; j++) {
                const float w = j * 8.f / SCREEN_H * 162.97466f;                   /* 1024 / 2 pi */
                const float v = .5f + .25f*table[(int)(w*6.7f + a*162.97466f + 8192) & 1023] +
                                .25f*table[(int)(w*10.3f + b*162.97466f + 8192) & 1023];
                s_mist[j][i] = (uint16_t)(92*v*v*v*256);
            }
        }
    }
}

static void motion_mist(uint32_t *row, const uint32_t *layer, int y, const __m128i *c)
{
    const uint16_t *top = s_mist[y >> 3], *bot = s_mist[(y >> 3) + 1];
    const int fy = y & 7;
    const __m128i ramp = _mm_setr_epi16(0, 1, 2, 3, 4, 5, 6, 7), dither = motion_dither(y);
    for (int gx = 0; gx < SCREEN_W / 8; gx++) {
        const int l = top[gx]*(8-fy) + bot[gx]*fy, r = top[gx+1]*(8-fy) + bot[gx+1]*fy;
        if (l + r < 512) continue;
        const __m128i v = _mm_add_epi16(_mm_set1_epi16((short)(l / 8)), _mm_mullo_epi16(ramp, _mm_set1_epi16((short)((r - l) / 64))));
        add_light8(row + gx*8, layer ? layer + gx*8 : NULL, c, _mm_add_epi16(v, dither));
    }
}

/* Je Linie ein heller Strich und darunter ein auslaufender Schleier. Lage in Sechzehntelpixeln. */
static void motion_veil(uint32_t *dst, const uint32_t *layer, int shift, int from, int to, const __m128i *c)
{
    const __m128i ramp = _mm_setr_epi16(0, 1, 2, 3, 4, 5, 6, 7), zero = _mm_setzero_si128();
    if (from < shift) from = shift;
    if (to > shift + SCREEN_H) to = shift + SCREEN_H;
    for (int i = 0; i < VEIL_LINES; i++) for (int gx = 0; gx < SCREEN_W / 8; gx++) {
        const float power = (s_veil_power[gx] + s_veil_power[gx+1]) * (i == 2 ? .5f : .31f);
        if (power < .02f) continue;
        const float a = s_veil[i][gx], b = s_veil[i][gx+1], slope = (b - a) / 8, wide = 1.1f*sqrtf(1 + slope*slope) + .5f;
        const __m128i middle = _mm_add_epi16(_mm_set1_epi16((short)(a*16)), _mm_mullo_epi16(ramp, _mm_set1_epi16((short)lrintf(slope*16))));
        const __m128i width = _mm_set1_epi16((short)(wide*16)), line = _mm_set1_epi16((short)(int)(power*150*256/(wide*16)));
        const __m128i reach = _mm_set1_epi16(VEIL_REACH*16), tail = _mm_set1_epi16((short)(int)(power*14867));
        int first = (int)(fminf(a, b) - wide) - 1 + shift, last = (int)fmaxf(a, b) + VEIL_REACH + 2 + shift;
        if (first < from) first = from;
        if (last > to) last = to;
        for (int j = first; j < last; j++) {
            const size_t at = (size_t)j*SCREEN_W + (size_t)gx*8;
            const __m128i d = _mm_sub_epi16(_mm_set1_epi16((short)((j - shift)*16 + 8)), middle);
            const __m128i near = _mm_subs_epu16(width, _mm_max_epi16(d, _mm_sub_epi16(zero, d)));
            __m128i far = _mm_and_si128(_mm_subs_epu16(reach, d), _mm_cmpgt_epi16(d, zero));
            far = _mm_srli_epi16(far, 2);
            const __m128i v = _mm_adds_epu16(_mm_mullo_epi16(near, line), _mm_mulhi_epu16(_mm_mullo_epi16(far, far), tail));
            add_light8(dst + at, layer ? layer + at : NULL, c, _mm_adds_epu16(v, motion_dither(j - shift)));
        }
    }
}

static inline int behind(const uint32_t *layer, size_t at, int v)
{
    return layer ? v * (255 - (int)(layer[at] >> 24) * 4 / 5) >> 8 : v;
}

static void motion_sparks(uint32_t *dst, const uint32_t *layer, int shift, int from, int to, double t, const int *c)
{
    uint32_t seed = 999;
    for (int n = 0; n < SPARKS; n++) {
        float r[4];
        for (int k = 0; k < 4; k++) { seed = seed*1664525u + 1013904223u; r[k] = ((seed >> 8) & 0xFFFF) / 65536.f; }
        const float life = 14 + 16*r[0], age = (float)(fmod(t + 40*r[1], life) / life);
        const float px = (r[2] + .05f*sinf(age*6 + 9*r[3]))*SCREEN_W, py = (1.02f - age*(.55f + .45f*r[3]))*SCREEN_H;
        const float power = sinf(age*3.1415927f) * (.65f + .35f*sinf(wave(t, 2 + 3*r[0]) + 6*r[1])), reach = 7 + 8*r[3];
        for (int y = (int)(py - reach); y <= py + reach; y++) for (int x = (int)(px - reach); x <= px + reach; x++) {
            const int j = y + shift;
            if (j < from || j >= to || y < 0 || y >= SCREEN_H || x < 0 || x >= SCREEN_W) continue;
            const float dx = x + .5f - px, dy = y + .5f - py, d = sqrtf(dx*dx + dy*dy), far = 1 - d/reach, core = 2 + r[3] - d;
            if (far <= 0) continue;
            const float v = power * (120*far*far*far + (core > 0 ? 190*fminf(core, 1) : 0));
            const size_t at = (size_t)j * SCREEN_W + (size_t)x;
            dst[at] = add_light(dst[at], c, behind(layer, at, (int)(fminf(v, 255)*256)));
        }
    }
}

static void motion_draw(uint32_t *dst, const uint32_t *layer, int shift, int from, int to)
{
    if (!s_motion) return;
    const double t = sceKernelGetProcessTime() / 1000000.0;
    const uint32_t veil = theme_bar(0) >> 8, spark = theme_bar(1) >> 8;
    const int glow[3] = {(int)(veil >> 16), (int)(veil >> 8 & 255), (int)(veil & 255)};
    const int ember[3] = {(int)(spark >> 16), (int)(spark >> 8 & 255), (int)(spark & 255)};
    if (s_motion != MOTION_SPARKS) {
        __m128i mist[3], line[3];
        for (int k = 0; k < 3; k++) {
            mist[k] = _mm_set1_epi16((short)glow[k]);
            line[k] = _mm_set1_epi16((short)(k ? (glow[k]*3 + 255)/4 : (glow[k] + 255)/2));
        }
        motion_step(t);
        for (int j = from; j < to; j++)
            if (j >= shift && j - shift < SCREEN_H)
                motion_mist(dst + (size_t)j*SCREEN_W, layer ? layer + (size_t)j*SCREEN_W : NULL, j - shift, mist);
        if (s_motion != MOTION_MIST) motion_veil(dst, layer, shift, from, to, line);
    }
    if (s_motion == MOTION_SPARKS || s_motion == MOTION_ALL) motion_sparks(dst, layer, shift, from, to, t, ember);
}

/* Der Hintergrund des naechsten Bildes entsteht auf einem zweiten Kern, waehrend dieses gezeichnet wird.
 * Startet der Thread nicht, malt ui_begin_frame() ihn wie frueher selbst. */
static struct {
    pthread_t thread;
    pthread_mutex_t lock;
    pthread_cond_t wake;
    uint32_t *px;
    int on, busy, quit, ready, motion, home, design;    /* ab motion: womit px gemalt wurde */
} s_under;

static void under_paint(uint32_t *dst)
{
    memcpy(dst, s_bg, FB_SIZE);
    if (!s_motion_home) motion_draw(dst, NULL, 0, 0, SCREEN_H);
}

static void *under_run(void *arg)
{
    (void)arg;
    pthread_mutex_lock(&s_under.lock);
    for (;;) {
        while (!s_under.busy && !s_under.quit) pthread_cond_wait(&s_under.wake, &s_under.lock);
        if (s_under.quit) break;
        pthread_mutex_unlock(&s_under.lock);
        under_paint(s_under.px);
        pthread_mutex_lock(&s_under.lock);
        s_under.busy = 0;
        pthread_cond_broadcast(&s_under.wake);
    }
    pthread_mutex_unlock(&s_under.lock);
    return NULL;
}

/* Vor jedem Zugriff auf px und jedem Schreiben in s_bg. */
static void under_wait(void)
{
    if (!s_under.on) return;
    pthread_mutex_lock(&s_under.lock);
    while (s_under.busy) pthread_cond_wait(&s_under.wake, &s_under.lock);
    pthread_mutex_unlock(&s_under.lock);
}

static void under_start(void)
{
    if (!s_bg || !(s_under.px = malloc(FB_SIZE))) return;
    pthread_mutex_init(&s_under.lock, NULL);
    pthread_cond_init(&s_under.wake, NULL);
    s_under.quit = s_under.busy = s_under.ready = 0;
    s_under.on = !kz_thread_start(&s_under.thread, under_run, NULL, 256 * 1024, 0);
}

static void under_stop(void)
{
    under_wait();
    if (s_under.on) {
        pthread_mutex_lock(&s_under.lock);
        s_under.quit = 1;
        pthread_cond_broadcast(&s_under.wake);
        pthread_mutex_unlock(&s_under.lock);
        pthread_join(s_under.thread, NULL);
    }
    s_under.on = 0;
    free(s_under.px);
    s_under.px = NULL;
}

static void under_frame(void)
{
    if (!s_under.on) { under_paint(s_back); return; }
    under_wait();
    if (s_under.ready && s_under.motion == s_motion && s_under.home == s_motion_home && s_under.design == theme_get()) {
        uint32_t *done = s_under.px;
        s_under.px = s_back;
        s_back = done;
    } else under_paint(s_back);
    s_under.ready = 1;
    s_under.motion = s_motion;
    s_under.home = s_motion_home;
    s_under.design = theme_get();
    pthread_mutex_lock(&s_under.lock);
    s_under.busy = 1;
    pthread_cond_broadcast(&s_under.wake);
    pthread_mutex_unlock(&s_under.lock);
}
