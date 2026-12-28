#pragma once
#include "api.h"
#include <stdint.h>
#define QR_SIDE 33
int qr_encode(const char *text, uint8_t out[QR_SIDE][QR_SIDE]);
void party_enter(const ApiTrack *tracks, int n, int current);
void party_leave(void);
int party_online(void);
void party_draw(const char *title, double pos, double dur);
int party_next(int fallback, const char **path);
