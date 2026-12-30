/* Hintergrundleuchten ohne GPU.
 * Ein grobes Gitter (8-px-Raster) wird weich auf 1080p vergroessert, mit Raster und Korn gegen
 * Streifen. Neu gerechnet wird in Scheiben, alle zwei Sekunden. */
#define AMB_GW (SCREEN_W/8 + 1)
#define AMB_GH (SCREEN_H/8 + 1)
#define AMB_ROWS 36

static int32_t (*s_grid)[3];            /* 8.16 Festkomma je Kanal */
static uint32_t *s_next;
static unsigned s_bg_serial = 1;        /* zaehlt mit jedem neuen Hintergrundbild */
static int s_ambient_stars, s_stars_shown = -1, s_row = -1, s_grid_still, s_design;
static uint64_t s_pass_at;

static void ambient_grid(int still)
{
    uint32_t lobe[AMB_LOBES];
    for (int n = 0; n < AMB_LOBES; n++) lobe[n] = theme_surface(ambient_lobes[n].rgb);
    const uint32_t base = theme_surface(AMB_BASE), lift = theme_surface(AMB_LIFT_RGB);
    float t = still ? 0 : (float)((sceKernelGetProcessTime() % 3600000000ULL) / 1000000.0);
    float drift = sinf(t * 6.2831853f * AMB_DRIFT_HZ) * AMB_DRIFT * SCREEN_W;
    for (int j = 0; j < AMB_GH; j++) {
        float py = j * 8.f;
        for (int i = 0; i < AMB_GW; i++) {
            float px = i * 8.f;
            float c[3] = {base >> 16, (base >> 8) & 255, base & 255};
            float u = px / SCREEN_W * 2 - 1, v = py / SCREEN_H * 2 - 1;
            float mid = smooth01(1 - sqrtf(u*u + v*v));
            for (int k = 0; k < 3; k++)
                c[k] += (((lift >> (16 - 8*k)) & 255) - c[k]) * AMB_LIFT * mid;
            for (int n = 0; n < AMB_LOBES; n++) {
                const AmbientLobe *l = &ambient_lobes[n];
                float dx = px - (l->x * SCREEN_W + (l->layer ? -drift : drift));
                float dy = py - l->y * SCREEN_H;
                float fall = smooth01(1 - sqrtf(dx*dx + dy*dy) / (l->radius * SCREEN_W));
                if (fall <= 0) continue;
                for (int k = 0; k < 3; k++)
                    c[k] += (((lobe[n] >> (16 - 8*k)) & 255) - c[k]) * l->power * fall;
            }
            float shade = 1 - AMB_VIGNETTE * smooth01((sqrtf(u*u + v*v) - .55f) / .85f);
            for (int k = 0; k < 3; k++)
                s_grid[j*AMB_GW + i][k] = (int32_t)(fminf(255, fmaxf(0, c[k] * shade)) * 65536.f);
        }
    }
    s_grid_still = still;
}

static void ambient_rows(uint32_t *dst, int from, int count)
{
    for (int y = from; y < from + count && y < SCREEN_H; y++) {
        const int32_t (*top)[3] = s_grid + (y >> 3) * AMB_GW, (*bot)[3] = top + AMB_GW;
        int fy = y & 7;
        uint32_t *out = dst + (size_t)y * SCREEN_W;
        for (int gx = 0; gx < SCREEN_W / 8; gx++) {
            int32_t v[3], step[3];
            for (int k = 0; k < 3; k++) {
                int32_t l = top[gx][k] + ((bot[gx][k] - top[gx][k]) * fy) / 8;
                int32_t r = top[gx+1][k] + ((bot[gx+1][k] - top[gx+1][k]) * fy) / 8;
                v[k] = l; step[k] = (r - l) / 8;
            }
            for (int n = 0; n < 8; n++) {
                int x = gx*8 + n;
                unsigned h = (unsigned)x * 73856093u ^ (unsigned)y * 19349663u;
                /* geordnetes Raster (0..15/16 Stufe) plus festes, schwaches Korn */
                int32_t noise = bayer[y&3][x&3] * 4096 + ((int)((h >> 13) & 255) - 128) * 256 * AMB_GRAIN;
                uint32_t pixel = 0xFF000000u;
                for (int k = 0; k < 3; k++) {
                    int c = (v[k] + noise) >> 16;
                    pixel |= (uint32_t)(c < 0 ? 0 : c > 255 ? 255 : c) << (16 - 8*k);
                    v[k] += step[k];
                }
                out[x] = pixel;
            }
        }
    }
}

static void ambient_stars(uint32_t *dst)
{
    uint32_t seed = 999;
    for (int n = 0; n < 160; n++) {                          /* nur im Universum, ruhig */
        seed = seed*1664525u + 1013904223u;
        int x = (seed >> 8) % (SCREEN_W - 2);
        seed = seed*1664525u + 1013904223u;
        int y = (seed >> 8) % (SCREEN_H - 2);
        uint32_t c = n % 7 ? 0xFF4A5256u : 0xFF98A6AAu;
        dst[(size_t)y*SCREEN_W + x] = c;
        if (!(n % 7)) dst[(size_t)y*SCREEN_W + x + 1] = c;
    }
}

static int load_background(void)
{
    uint32_t *bg = malloc(FB_SIZE);
    uint32_t *next = malloc(FB_SIZE);
    int32_t (*grid)[3] = malloc(sizeof(*grid) * AMB_GW * AMB_GH);
    if (!bg || !next || !grid) {
        free(grid);
        free(next);
        free(bg);
        return -2;
    }
    s_bg = bg;
    s_next = next;
    s_grid = grid;
    ambient_grid(0);
    ambient_rows(s_bg, 0, SCREEN_H);
    s_stars_shown = 0;
    s_row = -1;
    s_pass_at = sceKernelGetProcessTime();
    return 0;
}

static void under_wait(void);

/* Einmal je Hauptschleife. 1 = neues Hintergrundbild liegt bereit. */
int ui_ambient_step(int still)
{
    if (!s_bg || !s_next || !s_grid) return 0;
    if (s_design != theme_get()) {      /* neues Design: ganzes Bild auf einmal */
        s_design = theme_get();
        under_wait();
        ambient_grid(still);
        ambient_rows(s_bg, 0, SCREEN_H);
        if (s_ambient_stars) ambient_stars(s_bg);
        s_bg_serial++;
        s_row = -1;
        s_pass_at = sceKernelGetProcessTime();
        return 1;
    }
    if (s_row < 0) {
        uint64_t now = sceKernelGetProcessTime();
        int stars_changed = s_stars_shown != s_ambient_stars;
        if (!stars_changed && ((still && s_grid_still) || now - s_pass_at < 2000000)) return 0;
        ambient_grid(still);
        s_pass_at = now;
        s_row = 0;
        return 0;                       /* Gitter und Zeilen auf zwei Durchlaeufe verteilen */
    }
    ambient_rows(s_next, s_row, AMB_ROWS);
    s_row += AMB_ROWS;
    if (s_row < SCREEN_H) return 0;
    if (s_ambient_stars) ambient_stars(s_next);
    s_stars_shown = s_ambient_stars;
    under_wait();
    memcpy(s_bg, s_next, FB_SIZE);
    s_bg_serial++;
    s_row = -1;
    return 1;
}
