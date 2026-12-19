/* Wii video: VI setup, the GX path that shows the Classic picture, and the error console. */
#ifndef SHIP_WII_VIDEO_H
#define SHIP_WII_VIDEO_H

#include <stdbool.h>

#include "../../include/wipe/link.h"

void video_init(void);
/* False when the FIFO or texture memory cannot be had; nothing is drawn then. */
bool video_start_gx(void);
/* True for the 60 Hz VI standards (NTSC, MPAL, EURGB60); the window's mode is fixed at video_init. */
bool video_is_60hz(void);
/* True until the last picture reaches the screen; the other XFB is still shown then. */
bool video_flip_pending(void);
/* rgb is the RGB24 picture of frame, or NULL to show the last one again. */
void video_present(const LinkFrame *frame, const uint8_t *rgb);
void video_show_error_console(void);

#endif
