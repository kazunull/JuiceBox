#ifndef JUICEBOX_JSON_SCAN_H
#define JUICEBOX_JSON_SCAN_H
#include <stddef.h>

const char *js_ws(const char *p, const char *end);
const char *js_string(const char *p, const char *end, char *out, size_t size);
const char *js_skip_value(const char *p, const char *end);
/* Finds an exact key at the top level of an object. */
const char *js_field(const char *object, const char *end, const char *key);

#endif
