#pragma once
#define ORBIS_SYSTEM_SERVICE_PARAM_ID_LANG 1
#define ORBIS_SYSTEM_PARAM_LANG_GERMAN 4
static inline int sceSystemServiceHideSplashScreen(void){return 0;}
static inline int sceSystemServiceParamGetInt(int id,int*v){*v=4;return 0;}
