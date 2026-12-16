#pragma once
#include <stdint.h>
#include "api.h"

int quiz_active(void);
void quiz_enter(const ApiTrack *tracks, int count);
void quiz_leave(void);
void quiz_input(uint32_t pressed, uint32_t repeat);
void quiz_draw(void);
