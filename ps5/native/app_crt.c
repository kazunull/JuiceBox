/*
 * Startcode einer nativen PS5-App, nach C uebertragen aus app_crt.cpp von ps5-native-app-boilerplate.
 * Copyright (C) 2026 BlackBearReloaded, SPDX-License-Identifier: GPL-3.0-or-later
 */
#include <stdint.h>

typedef void (*Function)(void);
void _init_env(void *parameters);
int  atexit(Function callback);
void exit(int status) __attribute__((noreturn));
int  main(void);

extern Function __preinit_array_start[] __attribute__((weak)), __preinit_array_end[] __attribute__((weak));
extern Function __init_array_start[] __attribute__((weak)),    __init_array_end[] __attribute__((weak));
extern Function __fini_array_start[] __attribute__((weak)),    __fini_array_end[] __attribute__((weak));

static void run_forward(Function *first, Function *last)
{
    while (first && last && first != last) (*first++)();
}

void _init(void)
{
    run_forward(__preinit_array_start, __preinit_array_end);
    run_forward(__init_array_start, __init_array_end);
}

void _fini(void)
{
    Function *first = __fini_array_start, *last = __fini_array_end;
    while (first && last && last != first) (*--last)();
}

__attribute__((noreturn, visibility("default"))) void _start(void *parameters, Function loader_teardown)
{
    _init_env(parameters);
    if (loader_teardown) atexit(loader_teardown);
    atexit(_fini);
    _init();
    exit(main());
}
