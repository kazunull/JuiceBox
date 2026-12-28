#include "catalog.h"
#include "json_scan.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int main(void)
{
    const char sample[] = "[{\"title\":\"A\",\"id\":\"1\"},{\"title\":\"B\",\"id\":\"2\"}]";
    VaultSong pair[2];
    for (size_t i = 1; i < sizeof(sample); ++i) {
        char *buf = malloc(i);
        assert(buf);
        memcpy(buf, sample, i);
        int n = catalog_parse(buf, buf+i, pair, 0, 2);
        assert(n == (i == sizeof(sample)-1 ? 2 : -1));
        free(buf);
    }
    assert(catalog_parse(sample, sample+strlen(sample), pair, 0, 1) == -1);
    const char *invalid[] = {"[", "[{},]", "[{]]", "[{},", "[{", "[1", "[1,", "[1,]"};
    for (size_t i = 0; i < sizeof(invalid)/sizeof(*invalid); ++i) {
        size_t len = strlen(invalid[i]);
        char *buf = malloc(len);
        assert(buf);
        memcpy(buf, invalid[i], len);
        assert(catalog_parse(buf, buf+len, pair, 0, 2) == -1);
        const char *it = js_list_first(buf, buf+len);
        if (it) assert(!js_list_next(it, buf+len));
        free(buf);
    }
    char deep[260];
    memset(deep, '[', 130);
    memset(deep+130, ']', 130);
    assert(!js_skip_value(deep, deep+sizeof(deep)));
    FILE *f = fopen("assets/images/vault-home.json", "rb");
    assert(f && !fseek(f, 0, SEEK_END));
    long size = ftell(f);
    assert(size > 0 && size <= 3*1024*1024);
    rewind(f);
    char *data = malloc((size_t)size);
    VaultSong *songs = calloc(8000, sizeof(*songs));
    assert(data && songs && fread(data, 1, (size_t)size, f) == (size_t)size);
    fclose(f);
    int n = catalog_parse(js_ws(data, data+size), data+size, songs, 0, 8000);
    assert(n == 3363);
    qsort(songs, n, sizeof(*songs), catalog_date_order);
    for (int i = 0; i < n; ++i) {
        assert(songs[i].id[0] && songs[i].title[0] && (songs[i].categories & 1));
        if (i) assert(catalog_date_order(songs+i-1, songs+i) <= 0);
    }
    printf("1.50 catalog OK: %d songs, bounds and truncation tests passed\n", n);
    free(data);
    free(songs);
    return 0;
}
