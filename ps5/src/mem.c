/* Grosse Speicherbloecke ueber eigene Seiten: Der Heap einer PS5-App ist klein, drei Zeichenflaechen
 * (24 MB) plus Katalog passen dort nicht sicher hinein. Der Linker leitet malloc & Co. hierher (--wrap). */
#include <errno.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#ifndef MEM_HOST_TEST
#include <sys/mman.h>
size_t malloc_usable_size(const void *p);
#endif

void  *__real_malloc(size_t size);
void  *__real_calloc(size_t count, size_t size);
void  *__real_realloc(void *old, size_t size);
void   __real_free(void *p);

enum { BIG = 256 * 1024, HEAD = 64, PAGE = 16384 };
#define MAGIC 0x4A42424947424C4Bull
typedef struct { uint64_t magic; size_t total; } Head;

static Head *big_head(void *p)
{
    if (((uintptr_t)p & (PAGE - 1)) != HEAD) return NULL;
    Head *head = (Head *)((char *)p - HEAD);            /* dieselbe Seite wie p, also lesbar */
    return head->magic == (MAGIC ^ (uintptr_t)p) ? head : NULL;
}

static void *big_alloc(size_t size)
{
    if (size > SIZE_MAX - HEAD - PAGE) { errno = ENOMEM; return NULL; }
    size_t total = (size + HEAD + PAGE - 1) & ~(size_t)(PAGE - 1);
    void *base = mmap(NULL, total, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON, -1, 0);
    if (base == MAP_FAILED) { errno = ENOMEM; return NULL; }
    if ((uintptr_t)base & (PAGE - 1)) { munmap(base, total); errno = ENOMEM; return NULL; }
    void *p = (char *)base + HEAD;
    *(Head *)base = (Head){ MAGIC ^ (uintptr_t)p, total };
    return p;
}

void *__wrap_malloc(size_t size)
{
    void *p = size >= BIG ? big_alloc(size) : NULL;
    return p ? p : __real_malloc(size);
}

void *__wrap_calloc(size_t count, size_t size)
{
    if (size && count > SIZE_MAX / size) { errno = ENOMEM; return NULL; }
    void *p = count * size >= BIG ? big_alloc(count * size) : NULL;   /* neue Seiten sind genullt */
    return p ? p : __real_calloc(count, size);
}

void __wrap_free(void *p)
{
    Head *head = big_head(p);
    if (!head) { __real_free(p); return; }
    head->magic = 0;
    munmap(head, head->total);
}

void *__wrap_realloc(void *old, size_t size)
{
    Head *head = big_head(old);
    if (!old) return __wrap_malloc(size);
    if (!head && size < BIG) return __real_realloc(old, size);
    size_t had = head ? head->total - HEAD : malloc_usable_size(old);
    if (head && size && size <= had && size >= had / 2) return old;
    if (!size) { __wrap_free(old); return NULL; }
    void *p = __wrap_malloc(size);
    if (!p) return NULL;
    memcpy(p, old, had < size ? had : size);
    __wrap_free(old);
    return p;
}
