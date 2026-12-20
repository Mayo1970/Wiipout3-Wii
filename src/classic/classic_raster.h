#ifndef SHIP_CLASSIC_RASTER_H
#define SHIP_CLASSIC_RASTER_H

#include "wipe/gpu.h"

/* Borrow the display worker's decoded VRAM, not the simulation GPU's VRAM.
 * Rasterize the new OT into its native display page, preserving texture reads
 * from previous pages. The caller owns the VRAM and RGB row storage. */
void classic_raster_begin(uint16_t *pixels, ColourMode mode);
void classic_raster_words(const uint32_t *words, unsigned count);
/* Wii: brings the VRAM rectangle up to date from the GX copies before the CPU reads it. */
void classic_raster_sync(int x, int y, int width, int height);
/* Wii: a NULL out leaves the picture with the GX path (src/wii/gpu_gx.h). */
void classic_raster_rgb(uint8_t *out, int pitch, int x, int y, int width, int height);

#endif
