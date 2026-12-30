#ifndef JUICEBOX_TEXT_INPUT_H
#define JUICEBOX_TEXT_INPUT_H
#include <stddef.h>

int text_input_init(int user);        /* immer 0: das Modul laedt erst beim Oeffnen */
int text_input_active(void);
int text_input_open(const char *initial);
/* 1 accepted, 0 running, -1 cancelled. Only the owner polls. */
int text_input_poll(char *text, size_t size);
void text_input_close(void);

#endif
