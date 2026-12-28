/* PC-Test der Speicherverwaltung (src/mem.c): clang -O1 tests/mem_host.c -o build/mem_host.exe */
#include <assert.h>
#include <malloc.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <windows.h>
#define PROT_READ 1
#define PROT_WRITE 2
#define MAP_PRIVATE 2
#define MAP_ANON 4096
#define MAP_FAILED ((void *)-1)
static int mapped, refuse;
static void *mmap(void *a, size_t n, int p, int f, int fd, long long o)
{
    (void)a; (void)p; (void)f; (void)fd; (void)o;
    void *r = refuse ? NULL : VirtualAlloc(NULL, n, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    if (r) InterlockedIncrement((volatile LONG *)&mapped);
    return r ? r : MAP_FAILED;
}
static int munmap(void *p, size_t n) { (void)n; InterlockedDecrement((volatile LONG *)&mapped); return !VirtualFree(p, 0, MEM_RELEASE); }
#define __real_malloc malloc
#define __real_calloc calloc
#define __real_realloc realloc
#define __real_free free
#define malloc_usable_size(p) _msize((void *)(p))
#define MEM_HOST_TEST
#include "../src/mem.c"

static void fill(unsigned char *p, size_t n) { for (size_t i = 0; i < n; i++) p[i] = (unsigned char)(i * 31 + i / 251); }
static void check(const unsigned char *p, size_t n) { for (size_t i = 0; i < n; i++) assert(p[i] == (unsigned char)(i * 31 + i / 251)); }

static DWORD WINAPI hammer(void *arg)       /* App: mehrere Threads holen und geben zugleich */
{
    unsigned s = (unsigned)(size_t)arg;
    for (int i = 0; i < 4000; i++) {
        s = s * 1103515245u + 12345u;
        size_t n = 1000 + (s >> 8) % 700000;
        unsigned char *p = __wrap_malloc(n);
        assert(p);
        memset(p, (int)(size_t)arg, n);
        p = __wrap_realloc(p, n * 2);
        assert(p && p[0] == (unsigned char)(size_t)arg && p[n - 1] == p[0]);
        __wrap_free(p);
    }
    return 0;
}

int main(void)
{
    HANDLE t[4];
    for (size_t i = 0; i < 4; i++) t[i] = CreateThread(NULL, 0, hammer, (void *)(i + 1), 0, NULL);
    assert(WaitForMultipleObjects(4, t, TRUE, 60000) == WAIT_OBJECT_0);
    assert(!mapped);
    __wrap_free(NULL);
    unsigned char *p = __wrap_malloc(1000); assert(!mapped); fill(p, 1000);
    p = __wrap_realloc(p, 300000); assert(mapped == 1); check(p, 1000); fill(p, 300000);   /* klein -> gross */
    p = __wrap_realloc(p, 9000000); assert(mapped == 1); check(p, 300000);                 /* gross -> groesser */
    fill(p, 9000000); p = __wrap_realloc(p, 2000); assert(!mapped); check(p, 2000);        /* gross -> klein */
    __wrap_free(p);
    p = __wrap_calloc(3, 1000000); for (int i = 0; i < 3000000; i++) assert(!p[i]);
    __wrap_free(p); assert(!mapped);
    assert(!__wrap_calloc(SIZE_MAX / 2, 3) && !big_alloc(SIZE_MAX - 10));
    refuse = 1; p = __wrap_malloc(500000); assert(p && !mapped); fill(p, 500000);          /* mmap gesperrt: normaler Heap */
    refuse = 0; p = __wrap_realloc(p, 600000); check(p, 500000); __wrap_free(p); assert(!mapped);
    unsigned char *slot[64] = {0}; size_t size[64] = {0}; srand(1);
    for (int i = 0; i < 20000; i++) {
        int k = rand() % 64; size_t n = (size_t)(rand() % 40) * (rand() % 40) * 500 + 1;
        if (slot[k]) check(slot[k], size[k]);
        if (rand() % 3) { size_t keep = size[k] < n ? size[k] : n; slot[k] = __wrap_realloc(slot[k], n); check(slot[k], keep); fill(slot[k], n); size[k] = n; }
        else { __wrap_free(slot[k]); slot[k] = NULL; size[k] = 0; }
    }
    for (int k = 0; k < 64; k++) __wrap_free(slot[k]);
    assert(!mapped);
    puts("mem_host: OK");
    return 0;
}
