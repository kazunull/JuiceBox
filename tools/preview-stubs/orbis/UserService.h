#pragma once
#define ORBIS_KERNEL_PRIO_FIFO_LOWEST 0x2FF
#define ORBIS_USER_SERVICE_USER_ID_SYSTEM 0xFF
typedef struct { unsigned priority; } OrbisUserServiceInitializeParams;
static inline int sceUserServiceInitialize(void*p){return 0;} static inline int sceUserServiceGetInitialUser(int*u){*u=1;return 0;}
