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
/* Frames that wait for their turn on screen. video_present blocks while there are two. */
uint32_t video_queued(void);
/* While on, every field must bring a new frame, and video_missed counts (and clears) those that did not. */
void video_steady(bool on);
uint32_t video_missed(void);
#ifdef WIIPOUT3_GX
/* Shows frame's picture, which is at x, y in the selected GX context's VRAM, with its menu rows on top. */
void video_present(const LinkFrame *frame, int x, int y, const LinkMenu *menu);
#else
/* rgb is the RGB24 picture of frame, or NULL to show the last one again. */
void video_present(const LinkFrame *frame, const uint8_t *rgb, const LinkMenu *menu);
#endif
void video_show_error_console(void);

#endif
