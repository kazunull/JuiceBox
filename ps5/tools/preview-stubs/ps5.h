#pragma once
/* Nur PC-Vorschau: ersetzt include/ps5.h. */
#include <stdint.h>
#include <stddef.h>
#include <sys/types.h>
#include <direct.h>
#define mkdir(p,m) _mkdir(p)
static inline int sceKernelUsleep(unsigned u){(void)u;return 0;}
static inline int sceKernelDebugOutText(int c,const char*t){(void)c;(void)t;return 0;}
uint64_t sceKernelGetProcessTime(void);
enum { SYSTEM_PARAM_LANG = 1, SYSTEM_PARAM_TIME_ZONE = 4, SYSTEM_PARAM_SUMMERTIME = 5, SYSTEM_LANG_GERMAN = 4, USER_SYSTEM = 0xFF };
static inline int sceSystemServiceParamGetInt(int id,int*v){*v=id==4?60:id==5?0:4;return 0;}
int sceSystemServiceGetStatus(void *);
static inline int sceUserServiceInitialize(void*p){(void)p;return 0;}
static inline int sceUserServiceGetForegroundUser(int*u){*u=1;return 0;}
static inline int sceUserServiceGetInitialUser(int*u){*u=1;return 0;}
typedef struct { uint8_t r,g,b,a; } PadColor;
typedef struct { uint8_t lgMotor,smMotor; } PadVibration;
enum { PAD_BUTTON_OPTIONS=0x8, PAD_BUTTON_R3=0x4, PAD_BUTTON_L3=0x2, PAD_BUTTON_UP=0x10, PAD_BUTTON_RIGHT=0x20, PAD_BUTTON_DOWN=0x40, PAD_BUTTON_LEFT=0x80,
 PAD_BUTTON_L2=0x100, PAD_BUTTON_R2=0x200, PAD_BUTTON_L1=0x400, PAD_BUTTON_R1=0x800, PAD_BUTTON_TRIANGLE=0x1000,
 PAD_BUTTON_CIRCLE=0x2000, PAD_BUTTON_CROSS=0x4000, PAD_BUTTON_SQUARE=0x8000, PAD_BUTTON_TOUCH_PAD=0x100000 };
typedef struct { uint32_t buttons; uint8_t connected; struct { uint8_t x,y; } leftStick; } PadData;
static inline int scePadInit(void){return 0;}
static inline int scePadOpen(int a,int b,int c,void*d){(void)a;(void)b;(void)c;(void)d;return 1;}
static inline int scePadGetHandle(int a,int b,int c){(void)a;(void)b;(void)c;return 1;}
static inline int scePadClose(int h){(void)h;return 0;}
static PadData preview_pad;
static int preview_pad_error;
static inline int scePadReadState(int h, PadData*d){(void)h;*d=preview_pad;return preview_pad_error;}
