#pragma once
#include <stddef.h>
#include <stdint.h>
/* HMAC-SHA256 fuer die Song-Codes des Turniers. key hoechstens 64 Byte, sonst 0. */
int hmac_sha256(const char *key, const char *text, uint8_t out[32]);
