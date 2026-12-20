/* The race between G's updates: G's recorded scene, drawn by Classic through GX at any point in time. */
#ifndef SHIP_WII_SCENE_VIEW_H
#define SHIP_WII_SCENE_VIEW_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* One field's scene section. sample_ns is the field's place on the game's clock, or 0 to hold the picture.
 * NULL, or the reason that the scene cannot be shown. */
const char *scene_view_read(const uint8_t *section, size_t bytes, uint64_t sample_ns);
/* Whether the last field's picture is a Classic scene; else G drew the picture itself. */
bool scene_view_ready(void);
/* Counts the scenes, so a repeat of the same one can be seen. */
uint32_t scene_view_serial(void);
/* Draws the scene as it is at display_ns on the game's clock (0: as G drew it) and leaves its VRAM selected.
 * x and y are the picture's place there. False when it ran out of memory. */
bool scene_view_draw(uint64_t display_ns, int width, int height, int *x, int *y);

#endif
