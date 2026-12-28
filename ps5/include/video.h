#ifndef JB_VIDEO_H
#define JB_VIDEO_H
#include <stdint.h>
enum { VIDEO_W = 1920, VIDEO_H = 1080 };
int  video_open(void);                       /* 0 = bereit, sonst < 0 */
void video_present(const uint32_t *argb);    /* zeigt VIDEO_W*VIDEO_H Pixel, wartet auf den Flip */
void video_close(void);
#endif
