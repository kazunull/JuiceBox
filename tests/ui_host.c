/* Exercise the console's real artwork resolver and Discover input routing on Windows. */
#include <assert.h>
#include "../src/cover.c"
#include "../src/discover.c"

Lang i18n_lang(void) { return LANG_EN; }
const char *i18n_pick(const char *de, const char *en) { return en; }
int text_input_open(const char *text) { return 1; }
int text_input_poll(char *text, size_t size) { return 0; }
void api_cover_cache_path(const char *key, char *out, unsigned size) { assert(0); }
int net_download_file(const char *url, const char *path) { assert(0); return -1; }
uint64_t sceKernelGetProcessTime(void) { return 1000000; }
void sceKernelUsleep(unsigned delay) {}
int pthread_join(pthread_t thread, void **out) { return 0; }
void kz_log(const char *format, ...) {}
int kz_thread_start(pthread_t *thread, void *(*run)(void *), void *arg, size_t stack, int detach)
{
    *thread = NULL;
    run(arg);
    return 0;
}

int net_get(const char *url, char **out, size_t *len, size_t max)
{
    const char *json;
    if (strstr(url, "/songs?limit=200&offset=200"))
        json = "{\"data\":[{\"id\":\"refresh-last\",\"title\":\"Refresh last\"}],\"meta\":{\"next\":null}}";
    else if (strstr(url, "/songs?limit=200"))
        json = "{\"data\":[{\"id\":\"refresh-first\",\"title\":\"Refresh first\"}],"
               "\"meta\":{\"next\":\"https://juicewrld.io/api/v1/songs?limit=200&offset=200\"}}";
    else json = strstr(url, "/songs?") ?
        "{\"data\":[{\"id\":\"one\",\"title\":\"One\"},{\"id\":\"two\",\"title\":\"Two\"}],"
        "\"meta\":{\"next\":\"https://juicewrld.io/api/v1/songs?offset=2\"}}" :
        "{\"data\":{\"id\":\"two\",\"title\":\"Two\"}}";
    *out = _strdup(json);
    if (len) *len = strlen(json);
    return *out ? 0 : -1;
}

void ui_panel(float x, float y, float w, float h) {}
void ui_glow(float x, float y, float r, uint32_t color) {}
void ui_icon(UiIcon icon, float x, float y, float size, uint32_t color) {}
void ui_round_rect(float x, float y, float w, float h, float r, uint32_t color) {}
void ui_round_outline(float x, float y, float w, float h, float r, float t, uint32_t color) {}
float ui_text(const char *text, float x, float y, int size, uint32_t color, float width) { return 0; }
void ui_text_centered(const char *text, float x, float y, int size, uint32_t color) {}
void ui_text_right(const char *text, float x, float y, int size, uint32_t color) {}

static void check_artwork(const char *index_path)
{
    char first[2048], second[2048];
    cover_index_init(index_path);
    assert(cover_index_lookup("Compilation/2. Unreleased Discography/Era/Karate Kid.mp3",
                              first, sizeof(first)) == COVER_COMMUNITY);
    assert(cover_index_lookup("Compilation/2. Unreleased Discography/Era/Uncanny.mp3",
                              second, sizeof(second)) == COVER_COMMUNITY);
    assert(strcmp(first, second));
    assert(cover_index_lookup("@id:golden-x-get-away-3-aff", first, sizeof(first)) == COVER_COMMUNITY);
    assert(strstr(first, "fa00408e"));
    assert(cover_index_lookup("@radio:10 Feet (v3)", first, sizeof(first)) != COVER_NONE);
    assert(strstr(first, "97e45539"));
    if (cover_index_lookup("@radio:My Bad", first, sizeof(first))) assert(cover_art_url(first));
    assert(cover_has_bundled("@id:713-out"));
    assert(cover_index_lookup("@id:i-swear-jute", first, sizeof(first)) != COVER_NONE);
}

static void check_navigation(void)
{
    discover_enter(NULL);
    discover_input(PAD_BUTTON_CROSS, 0);
    discover_poll();
    assert(feature == SONGS && result_focus && row_count == 2 && trusted_url(next_url));
    discover_input(0, PAD_BUTTON_DOWN);
    discover_input(PAD_BUTTON_SQUARE, 0);
    discover_poll();
    assert(feature == DETAIL && category == SONG && !strcmp(song_id, "two"));
    discover_input(PAD_BUTTON_CIRCLE, 0);
    assert(feature == SONGS && result_focus && row_at == 1 && trusted_url(next_url));
    discover_input(PAD_BUTTON_LEFT, 0);
    discover_input(PAD_BUTTON_R2, 0);
    assert(!result_focus && category == ARCHIVE && feature == SNIPPETS);
    assert(discover_input(PAD_BUTTON_LEFT, 0) == 1);
    discover_shutdown();
}

int main(int argc, char **argv)
{
    assert(argc == 4);

    cover_pack_init(argv[2]); check_artwork(argv[1]);
    int count = vault_init(argv[3]);
    assert(count >= 3000);
    for (int offset = 0; offset < count; offset += VAULT_VISIBLE) {
        const VaultSong *page[VAULT_VISIBLE];
        int total = 0;
        int n = vault_cover_page(VAULT_ALL, offset, page, VAULT_VISIBLE, &total);
        assert(total == count && n == (count-offset < VAULT_VISIBLE ? count-offset : VAULT_VISIBLE));
        for (int k = 0; k < n; k++) assert(cover_has_bundled(page[k]->cover_key));
    }
    printf("Verified all %d Vault entries have bundled artwork\n", count);
    for (int category = 0; category < VAULT_CATEGORIES; category++) {
        const VaultSong *visible[VAULT_VISIBLE];
        int historic, total;
        int shown = vault_make_page(category, 0, visible, &historic, &total);
        assert(total > 0 && shown > 0 && shown <= VAULT_VISIBLE);
        printf("Vault category %d: %d songs, %d visible\n", category, total, shown);
    }
    unsigned char *image = NULL;
    int size = 0;
    assert(cover_read_bundled("@radio:10 Feet (v3)", &image, &size) == COVER_ORIGINAL);
    assert(size > 2 && image[0] == 0xff && image[1] == 0xd8);
    free(image);
    check_navigation();
    assert(!vault_song_by_id("refresh-first"));
    vault_refresh_start();
    assert(vault_refresh_poll() > 0);
    assert(vault_song_by_id("refresh-first") && vault_song_by_id("refresh-last"));
    assert(vault_refresh_poll() == 0);
    vault_refresh_shutdown();
    assert(!vault_song_by_id("refresh-first"));
    assert(vault_init(argv[3]) == count);
    vault_refresh_shutdown();
    return 0;
}

