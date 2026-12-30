#pragma once
/* Nur PC-Tests */
#include <ps5.h>
int sceKernelLoadStartModule(const char *, size_t, const void *, uint32_t, void *, int *);
int sceKernelDlsym(int, const char *, void **);
