#pragma once
#include <stdint.h>
typedef struct { uint8_t r,g,b,a; } OrbisPadColor;
typedef struct { uint8_t lgMotor,smMotor; } OrbisPadVibeParam;
int scePadSetLightBar(int handle, OrbisPadColor *color);
int scePadResetLightBar(int handle);
int scePadSetVibration(int handle, const OrbisPadVibeParam *param);
enum { ORBIS_PAD_BUTTON_OPTIONS=0x8, ORBIS_PAD_BUTTON_R3=0x4, ORBIS_PAD_BUTTON_L3=0x2, ORBIS_PAD_BUTTON_UP=0x10, ORBIS_PAD_BUTTON_RIGHT=0x20, ORBIS_PAD_BUTTON_DOWN=0x40, ORBIS_PAD_BUTTON_LEFT=0x80,
 ORBIS_PAD_BUTTON_L2=0x100, ORBIS_PAD_BUTTON_R2=0x200, ORBIS_PAD_BUTTON_L1=0x400, ORBIS_PAD_BUTTON_R1=0x800, ORBIS_PAD_BUTTON_TRIANGLE=0x1000,
 ORBIS_PAD_BUTTON_CIRCLE=0x2000, ORBIS_PAD_BUTTON_CROSS=0x4000, ORBIS_PAD_BUTTON_SQUARE=0x8000, ORBIS_PAD_BUTTON_TOUCH_PAD=0x100000 };
typedef struct { uint32_t buttons; uint8_t connected;
    struct { uint8_t x,y; } leftStick;
 } OrbisPadData;
static inline int scePadInit(void){return 0;} static inline int scePadOpen(int a,int b,int c,void*d){return 1;}
static OrbisPadData preview_pad;
static int preview_pad_error;
static inline int scePadReadState(int h, OrbisPadData*d){*d=preview_pad;return preview_pad_error;}
