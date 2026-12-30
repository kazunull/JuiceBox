#pragma once
/* Nur PC-Tests: Ordnereintraege wie auf der PS5 (FreeBSD). */
#include <stdint.h>
struct dirent { uint32_t d_fileno; uint16_t d_reclen; uint8_t d_type, d_namlen; char d_name[256]; };
enum { DT_UNKNOWN = 0, DT_DIR = 4, DT_REG = 8, DT_LNK = 10 };
int getdents(int fd, char *block, int size);
