/* Count C allocation calls in all preview translation units during drawing. */
#pragma once
#include <stdlib.h>
#include <string.h>
extern unsigned home_allocations;
static inline void *home_malloc(size_t n) { ++home_allocations; return malloc(n); }
static inline void *home_calloc(size_t n,size_t s) { ++home_allocations; return calloc(n,s); }
static inline void *home_realloc(void *p,size_t n) { ++home_allocations; return realloc(p,n); }
#define malloc home_malloc
#define calloc home_calloc
#define realloc home_realloc
#ifndef UPDATE_DIR
#define UPDATE_DIR "build/preview/pkgs"
#endif
