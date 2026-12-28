#ifndef JUICEBOX_JSON_SCAN_H
#define JUICEBOX_JSON_SCAN_H
#include <stddef.h>

const char *js_ws(const char *p, const char *end);
const char *js_string(const char *p, const char *end, char *out, size_t size);
const char *js_skip_value(const char *p, const char *end);
/* Finds an exact key at the top level of an object. */
const char *js_field(const char *object, const char *end, const char *key);
/* Listen: erstes und naechstes Element, am Ende der Zeiger auf ']', NULL bei kaputten Daten. */
const char *js_list_first(const char *p, const char *end);
const char *js_list_next(const char *p, const char *end);
/* 1 nur bei einer ganzen Zahl von min bis max / einem nicht leeren Text. */
int js_int(const char *p, int min, int max, int *out);
int js_text(const char *p, const char *end, char *out, size_t size);

#endif
