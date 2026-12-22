/* Testdoppel fuer die DLNA-Ankuendigung (src/dlna.c): der PC-Vorschaubau
 * baut kein echtes Heimnetz-Geraet auf, merkt sich nur, was die App melden
 * wuerde. Siehe include/dlna.h. */
static int dlna_test_enabled;
static char dlna_test_title[256], dlna_test_artist[128], dlna_test_url[512];

int dlna_enabled(void) { return dlna_test_enabled; }
void dlna_set_enabled(int on) { dlna_test_enabled = !!on; }

void dlna_now_playing(const char *title, const char *artist, const char *url)
{
    snprintf(dlna_test_title, sizeof(dlna_test_title), "%s", title ? title : "");
    snprintf(dlna_test_artist, sizeof(dlna_test_artist), "%s", artist ? artist : "");
    snprintf(dlna_test_url, sizeof(dlna_test_url), "%s", url ? url : "");
}

void dlna_shutdown(void) {}
